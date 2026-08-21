#include "nse/data/data_set.hpp"

#include <exception>
#include <stdexcept>
#include <utility>

namespace nse::data
{

namespace
{

// Every error string this class publishes names the file it came from - the
// header's promise, and the only way a user learns which of five binaries to
// replace. The LIBRARY reader supplies that itself (data_library.cpp's fail()
// prefixes the path), but the DERIVED views do not: RelaxationData,
// NeutronData and NeutronThermalData are constructed from an already-open
// library and have no path to name, so a structurally valid file with a bad
// directory reports "neutron directory: ZA not ascending/unique" and nothing
// else. DataSet is the object that knows the path, so it supplies one when the
// message does not already carry it.
std::string with_path(const std::filesystem::path &path, const std::string &why)
{
  const std::string prefix = path.string();
  return why.starts_with(prefix) ? why : prefix + ": " + why;
}

// Open one library non-fatally: on any failure `out` stays null and `error`
// carries the reason. Each file is independent — a corrupt electron.bin must
// not cost a photon run its data.
void open_library(const std::filesystem::path &path,
                  std::unique_ptr<DataLibrary> &out, std::string &error)
{
  try
  {
    out = std::make_unique<DataLibrary>(DataLibrary::open(path));
  }
  catch(const std::exception &ex)
  {
    out.reset();
    error = with_path(path, ex.what());
  }
}

// Open a library AND the derived view that reads it, as one unit: the view can
// itself reject a structurally valid file, so a failure at either step leaves
// BOTH null and one error string behind — never a live library with a dead
// view. Written once rather than three times so that invariant holds by
// construction.
template <class View>
void open_view(const std::filesystem::path &path,
               std::unique_ptr<DataLibrary> &lib, std::unique_ptr<View> &view,
               std::string &error)
{
  open_library(path, lib, error);
  if(!lib)
    return;
  try
  {
    view = std::make_unique<View>(*lib);
  }
  catch(const std::exception &ex)
  {
    view.reset();
    lib.reset();
    error = with_path(path, ex.what());
  }
}

// A missing library requested by a bind is a hard error naming the FILE and
// quoting whatever went wrong when we tried to open it. The file name is the
// point: the two indirect requests - a declared thermal law and restricted
// electron thresholds - are reached through a Material's options rather than
// asked for by name, so "thermal neutron data is missing" leaves a user
// hunting for which of five binaries to fetch.
[[noreturn]] void missing(const char *what, const char *file,
                          const std::string &error)
{
  throw std::runtime_error(
      "DataSet: " + std::string(what) + " data (" + file + ") is not loaded" +
      (error.empty() ? std::string(" (file not opened)") : ": " + error));
}

} // namespace

DataSet::DataSet(const std::filesystem::path &data_dir) : dir_(data_dir)
{
  const std::filesystem::path processed = dir_ / "processed";

  open_library(processed / "photon.bin", photon_, photon_error_);
  open_library(processed / "electron.bin", electron_, electron_error_);

  // The derived views can themselves reject a structurally invalid file, so
  // each pairs with its library (open_view): a library that opens but whose
  // directory is malformed leaves BOTH null, never a live library with a dead
  // view.
  open_view(processed / "relaxation.bin", relaxation_library_, relaxation_,
            relaxation_error_);
  open_view(processed / "neutron.bin", neutron_library_, neutron_,
            neutron_error_);
  open_view(processed / "neutron_thermal.bin", neutron_thermal_library_,
            neutron_thermal_, neutron_thermal_error_);
}

DataSet::~DataSet() = default;

void DataSet::bind(Material &mat, const BindRequest &request) const
{
  // EVERY precondition is settled BEFORE the first binding is applied, so a
  // request this DataSet cannot serve leaves `mat` exactly as it was. Asking
  // them one at a time - the shape this started as - still threw, but only
  // after photon (and possibly neutron) binding had already been written into
  // the caller's Material: "binds everything it asked for or throws" was true
  // of the CALL and false of the ARGUMENT. Both current callers happen to
  // discard such a Material, which is precisely why the discipline had to
  // stop being theirs to remember.

  // First, COHERENCE: a request must not carry data for a binding it does not
  // ask for. thermal_law, thresholds and ms are read ONLY inside their own
  // binding, so `thermal_law = h_in_h2o` with `neutron = false` used to bind
  // cleanly and drop the law without a word - including when there was no
  // neutron_thermal.bin to honour it with, so the caller could not tell "no
  // law wanted" from "law wanted, silently unavailable". That is the stage's
  // own rule (accepted-and-refused beats ignored, as nse_cli's --data-dir on
  // `print` is; --threads was the example until G2c made it a working flag),
  // and a caller assembling a request from a MaterialComposition wholesale is
  // exactly who the silent arm catches out. Unrestricted (+inf) thresholds are
  // the DEFAULT and mean "no Class II channel", so they are not data a request
  // carries and are never refused.
  if(!request.neutron && request.thermal_law != neutron::ThermalLaw::none)
    throw std::runtime_error(
        "DataSet: the request declares a thermal S(alpha,beta) law but does "
        "not ask for the neutron binding, which is the only binding that "
        "honours it");
  if(!request.electron && request.thresholds.restricted())
    throw std::runtime_error(
        "DataSet: the request sets restricted electron production thresholds "
        "but does not ask for the electron binding, which is the only binding "
        "that reads them");
  if(!request.electron && request.ms != nullptr)
    throw std::runtime_error(
        "DataSet: the request supplies a multiple-scattering config but does "
        "not ask for the electron binding, which is the only binding that "
        "builds scattering tables");

  // Then AVAILABILITY, in the order the bindings themselves run. The two
  // INDIRECT questions are the ones that had to be lifted out: a declared
  // thermal law and restricted electron thresholds each name a second library
  // through an option rather than by asking for it. (Restricted thresholds
  // need the subshell binding energies relaxation data supplies -
  // Material::bind_electron's contract. Passing a null relaxation with finite
  // thresholds is the caller's error; checked here so the message names the
  // FILE rather than the internal precondition.)
  if(request.photon && !photon_)
    missing("photon", "photon.bin", photon_error_);
  if(request.neutron)
  {
    if(!neutron_)
      missing("neutron", "neutron.bin", neutron_error_);
    if(request.thermal_law != neutron::ThermalLaw::none && !neutron_thermal_)
      missing("thermal neutron", "neutron_thermal.bin", neutron_thermal_error_);
  }
  if(request.electron)
  {
    if(!electron_)
      missing("electron", "electron.bin", electron_error_);
    if(request.thresholds.restricted() && !relaxation_)
      missing("atomic relaxation", "relaxation.bin", relaxation_error_);
  }

  // Order: photon, then neutron (+ thermal law), then electron. Lifted
  // verbatim from the Phase 8 cask harness, so a material that used to be
  // assembled by hand is assembled the same way here.
  //
  // PROVENANCE, NOT A DATA DEPENDENCY. The three bindings write disjoint state
  // and each reads only composition state the factory wrote, so no order is
  // observable from outside a bound Material today - measured, not read: all
  // six permutations of the three bindings, over every preset and every
  // request arm, give bit-identical answers to every scalar the three halves
  // expose ("DataSet::bind's order is not observable from outside the
  // Material", tests/engine/data/test_data_set.cpp). Keeping the harness's
  // order is free and it is what the pre-Phase-9 runs did, so it stays; the
  // case is what catches a future binding that starts reading another's state,
  // which is the point at which this comment would have to change.
  if(request.photon)
    mat.bind(*photon_);

  if(request.neutron)
  {
    NeutronBindOptions options;
    if(request.thermal_law != neutron::ThermalLaw::none)
    {
      options.thermal_law = request.thermal_law;
      options.thermal = neutron_thermal_.get();
    }
    mat.bind_neutron(*neutron_, options);
  }

  if(request.electron)
    mat.bind_electron(*electron_, request.thresholds, relaxation_.get(),
                      request.ms);
}

} // namespace nse::data
