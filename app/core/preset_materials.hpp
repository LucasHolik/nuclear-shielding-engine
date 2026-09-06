#pragma once

// PresetMaterials: the app's startup nuclear-data load.
//
// Since Phase 9 G1 this is a THIN ADAPTER (G1-D2). The compositions live in the
// engine (nse::data::presets) and the files, the per-file non-fatal open and
// the binding live in nse::data::DataSet; this class owns one DataSet, binds
// the catalogue against it, and presents the narrow list the Attenuation panel
// consumes — a vector of named, bound Materials. It no longer knows any
// composition, any file name, or any binding order.
//
// The non-fatal contract is unchanged and still load-bearing: a missing or
// corrupt library leaves the corresponding accessor empty with an error string,
// the window still opens, and the panel shows the reason. That is what keeps
// the headless --frames smoke run green with or without data present.
//
// It is also PER STAGE, not per object. Photon binding and neutron binding are
// separate passes with separate error strings, because the Attenuation panel
// needs only the first: a neutron library that opens but cannot bind a preset
// must leave the photon curves standing. Binding both in one pass and clearing
// the whole list on any exception is the bug this shape exists to prevent.
//
// It survives this stage rather than retiring because the Attenuation panel
// still consumes exactly this shape; full retirement waits for the G5 panels,
// which read a Scenario instead.
//
// Lifetime: the DataSet is heap-owned and non-movable, and every bound Material
// views its libraries — so it lives here, with them.
//
// AND SINCE G5b IT IS HANDED OUT AS A SHARED HANDLE (G5-D5). The RunController
// compiles RunSetups against this data, and every bound Material in one of
// those is a view into these libraries (the Phase 2 lifetime rule): before
// this, "the data outlives the run" was the ORDER two locals were declared in
// at the top of main(), with a comment asking the next reader to keep it. A
// `shared_ptr<const DataSet>` makes it a property of the types instead, which
// is the difference between a rule and an invariant.

#include "nse/data/data_set.hpp"
#include "nse/data/material.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace nse::app
{

class PresetMaterials
{
public:
  struct Entry
  {
    std::string name;
    nse::data::Material material;
  };

  // Open `data_dir` and bind the preset catalogue against it. Never throws: on
  // any failure the affected part is left empty with its error set.
  explicit PresetMaterials(const std::filesystem::path &data_dir);

  // The loaded libraries, for anything that needs to READ them.
  const nse::data::DataSet &data() const { return *data_; }

  // The libraries as a SHARED HANDLE, for anything that needs to compile a run
  // against them and outlive nothing in particular - which is the
  // RunController. Every bound Material in a compiled RunSetup views this
  // data, so a holder of the setup holds this too.
  std::shared_ptr<const nse::data::DataSet> data_handle() const
  {
    return data_;
  }

  bool ok() const { return error_.empty(); }
  const std::string &error() const { return error_; }
  const std::vector<Entry> &materials() const { return entries_; }

  // --- forwarding accessors, for the G5 panels -----------------------------
  //
  // NOTHING IN THE APP READS THESE TODAY, and saying so is the point: before
  // G1 the app assembled its own run and asked for each view by hand, and C10
  // moved that assembly into sim::compile(), which takes the DataSet and reads
  // the views itself. What is left here is the shape the G5 panels want -
  // "which of the five libraries do I have, and if not, why not" - answered
  // once, beside the list they already consume. They are kept rather than
  // retired because the invariants below are cheap to maintain now and
  // expensive to reconstruct later; they are documented as unused rather than
  // as feeding a caller, because a comment naming a caller that does not exist
  // is how a reader learns to distrust the rest of the file.

  // The atomic-relaxation views for the full photon cascade, or nullptr when
  // relaxation.bin was absent/corrupt. A consumer building a photon process
  // set passes exactly this pointer and gets pure kerma on null.
  const nse::data::RelaxationData *relaxation() const
  {
    return data_->relaxation();
  }
  const std::string &relaxation_error() const
  {
    return data_->relaxation_error();
  }

  // The neutron data views, or nullptr when the neutron binaries were
  // absent/corrupt. When present AND the neutron binding succeeded, every
  // preset Material is also neutron-bound.
  const nse::data::NeutronData *neutron() const { return data_->neutron(); }
  const nse::data::NeutronThermalData *neutron_thermal() const
  {
    return data_->neutron_thermal();
  }
  // Empty only when the presets really are neutron-bound — including when the
  // PHOTON stage failed, where nothing is bound at all and this carries that
  // reason rather than staying misleadingly empty. This is NOT just the
  // DataSet's open error: the library can open cleanly and the bind still
  // fail, and the two need telling apart. Both directions of that "only" are
  // driven, arm by arm, over the fifteen-way data matrix in the P10 findings.
  const std::string &neutron_error() const { return neutron_error_; }

private:
  // Heap-owned, non-movable and SHARED: the Materials below hold views into it,
  // and so does every RunSetup the controller compiles against it.
  std::shared_ptr<const nse::data::DataSet> data_;
  std::vector<Entry> entries_;
  // Photon failure (fatal to the list) and neutron failure (not) are separate
  // strings because they are separate stages — see the constructor.
  std::string error_;
  std::string neutron_error_;
};

} // namespace nse::app
