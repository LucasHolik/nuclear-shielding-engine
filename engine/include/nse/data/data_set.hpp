#pragma once

// DataSet (Phase 9 G1-D2): the run's nuclear data, opened once and bound
// through one door.
//
// Before Phase 9 the five DataLibraries were opened in three places — the
// app's PresetMaterials, the cask harness's file-static accessors, and each
// standalone driver — each with its own idea of what was fatal. DataSet is the
// single owner: it resolves `<data_dir>/processed/*.bin`, opens each file
// INDEPENDENTLY and NON-FATALLY (the app's requirement — the window must still
// open with no data), keeps a per-file error string, and applies the bindings.
//
// SRP: it owns files and binding, not compositions (nse::data::presets) and not
// run assembly (nse::sim::compile). Binding POLICY is unchanged from the code
// it replaces — photon, then neutron (+ the declared thermal law), then
// electron, the cask harness's order — so a material that used to be assembled
// by hand is assembled the same way here. That order is provenance rather than
// a data dependency: the three bindings write disjoint state, and no order is
// observable from outside a bound Material (pinned by test, and by the comment
// at the binding itself).
//
// Lifetime: a bound Material holds views into these libraries (the Phase 2
// rule). DataSet is therefore NON-COPYABLE and NON-MOVABLE, and callers hold
// it by reference or unique_ptr — the rule is now enforced by the type rather
// than by a comment.

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/data/neutron_data.hpp"
#include "nse/data/neutron_tables.hpp"
#include "nse/data/relaxation_data.hpp"

#include <filesystem>
#include <memory>
#include <string>

namespace nse::data
{

// What one Material needs from the libraries. The defaults are a photon-only
// material — the cheapest binding, and the one every pre-Phase-8 run used.
struct BindRequest
{
  bool photon = true;
  bool neutron = false;
  bool electron = false;
  // Class II production thresholds; must match the run's LoopConfig
  // (Material owns the tables LoopConfig describes). Read only by the electron
  // binding: restricted thresholds with `electron = false` are refused, not
  // ignored.
  ElectronThresholds thresholds{};
  // Elastic multiple-scattering build config, or null for no MS tables.
  // Points at caller storage that need only outlive the bind() call. Read only
  // by the electron binding; non-null with `electron = false` is refused.
  const MsConfig *ms = nullptr;
  // The S(alpha,beta) law this material declares, or `none`. Read only by the
  // neutron binding; a declared law with `neutron = false` is refused.
  neutron::ThermalLaw thermal_law = neutron::ThermalLaw::none;
};

class DataSet
{
public:
  // Open every library under `data_dir/processed/`. NEVER throws: a file that
  // is missing or corrupt leaves its accessor null and its error string set.
  explicit DataSet(const std::filesystem::path &data_dir);
  ~DataSet();

  DataSet(const DataSet &) = delete;
  DataSet &operator=(const DataSet &) = delete;
  DataSet(DataSet &&) = delete;
  DataSet &operator=(DataSet &&) = delete;

  const std::filesystem::path &directory() const { return dir_; }

  bool has_photon() const { return photon_ != nullptr; }
  bool has_electron() const { return electron_ != nullptr; }
  bool has_relaxation() const { return relaxation_ != nullptr; }
  bool has_neutron() const { return neutron_ != nullptr; }
  bool has_neutron_thermal() const { return neutron_thermal_ != nullptr; }

  // Empty when the corresponding file opened cleanly; otherwise the exception
  // message, ALWAYS prefixed by the path it came from — including when the
  // failure came from a derived view (NeutronData and friends read an
  // already-open library and have no path of their own, so DataSet supplies
  // it). Reported verbatim by sim::validate() and by the app's preset panel,
  // so a user sees WHY a scenario cannot run AND which of the five binaries to
  // replace.
  const std::string &photon_error() const { return photon_error_; }
  const std::string &electron_error() const { return electron_error_; }
  const std::string &relaxation_error() const { return relaxation_error_; }
  const std::string &neutron_error() const { return neutron_error_; }
  const std::string &neutron_thermal_error() const
  {
    return neutron_thermal_error_;
  }

  // Null when the file is absent/corrupt. `relaxation()` is exactly the
  // pointer the photon/electron process factories take — they fall back to
  // the pure-kerma set on null, so "no relaxation.bin" degrades rather than
  // fails.
  const DataLibrary *photon() const { return photon_.get(); }
  const DataLibrary *electron() const { return electron_.get(); }
  const RelaxationData *relaxation() const { return relaxation_.get(); }
  const NeutronData *neutron() const { return neutron_.get(); }
  const NeutronThermalData *neutron_thermal() const
  {
    return neutron_thermal_.get();
  }

  // Apply `request` to `mat`, in the fixed order photon -> neutron -> electron.
  // Throws std::runtime_error naming the missing library (and quoting its
  // error string) when the request asks for data this DataSet does not have;
  // propagates FormatError from the bind itself.
  //
  // A request must not carry data for a binding it does not ask for:
  // `thermal_law` without `neutron`, and restricted `thresholds` or a non-null
  // `ms` without `electron`, are std::runtime_error rather than silently
  // dropped — the field is read only inside its own binding, so ignoring it
  // would hand back a material that is quietly not the one that was asked for.
  //
  // AVAILABILITY IS ALL-OR-NOTHING, and checked before the first binding is
  // applied: if any library the request names is absent, `mat` is untouched
  // when the throw arrives. A FormatError from a bind that was ATTEMPTED is
  // the one case that can still leave a partly bound Material - the library
  // was there and the material is what it could not serve - so a caller that
  // means to reuse `mat` after catching must bind onto a copy (which is what
  // the app's two-stage preset load does).
  void bind(Material &mat, const BindRequest &request) const;

private:
  std::filesystem::path dir_;
  std::unique_ptr<DataLibrary> photon_;
  std::unique_ptr<DataLibrary> electron_;
  std::unique_ptr<DataLibrary> relaxation_library_;
  std::unique_ptr<RelaxationData> relaxation_;
  std::unique_ptr<DataLibrary> neutron_library_;
  std::unique_ptr<NeutronData> neutron_;
  std::unique_ptr<DataLibrary> neutron_thermal_library_;
  std::unique_ptr<NeutronThermalData> neutron_thermal_;
  std::string photon_error_, electron_error_, relaxation_error_, neutron_error_,
      neutron_thermal_error_;
};

} // namespace nse::data
