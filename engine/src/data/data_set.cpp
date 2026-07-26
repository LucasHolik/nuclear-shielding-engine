#include "nse/data/data_set.hpp"

#include <exception>
#include <stdexcept>
#include <utility>

namespace nse::data
{

namespace
{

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
    error = ex.what();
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
  // each pairs with its library under one try: a library that opens but whose
  // directory is malformed leaves BOTH null, never a live library with a dead
  // view.
  open_library(processed / "relaxation.bin", relaxation_library_,
               relaxation_error_);
  if(relaxation_library_)
  {
    try
    {
      relaxation_ = std::make_unique<RelaxationData>(*relaxation_library_);
    }
    catch(const std::exception &ex)
    {
      relaxation_.reset();
      relaxation_library_.reset();
      relaxation_error_ = ex.what();
    }
  }

  open_library(processed / "neutron.bin", neutron_library_, neutron_error_);
  if(neutron_library_)
  {
    try
    {
      neutron_ = std::make_unique<NeutronData>(*neutron_library_);
    }
    catch(const std::exception &ex)
    {
      neutron_.reset();
      neutron_library_.reset();
      neutron_error_ = ex.what();
    }
  }

  open_library(processed / "neutron_thermal.bin", neutron_thermal_library_,
               neutron_thermal_error_);
  if(neutron_thermal_library_)
  {
    try
    {
      neutron_thermal_ =
          std::make_unique<NeutronThermalData>(*neutron_thermal_library_);
    }
    catch(const std::exception &ex)
    {
      neutron_thermal_.reset();
      neutron_thermal_library_.reset();
      neutron_thermal_error_ = ex.what();
    }
  }
}

DataSet::~DataSet() = default;

void DataSet::bind(Material &mat, const BindRequest &request) const
{
  // EVERY availability question is asked BEFORE the first binding is applied,
  // in the order the bindings themselves run, so a request that names a
  // library this DataSet does not have leaves `mat` exactly as it was. Asking
  // them one at a time - the shape this started as - still threw, but only
  // after photon (and possibly neutron) binding had already been written into
  // the caller's Material: "binds everything it asked for or throws" was true
  // of the CALL and false of the ARGUMENT. Both current callers happen to
  // discard such a Material, which is precisely why the discipline had to
  // stop being theirs to remember.
  //
  // Restricted thresholds need the subshell binding energies relaxation data
  // supplies (Material::bind_electron's contract). Passing a null relaxation
  // with finite thresholds is the caller's error; checked here so the message
  // names the FILE rather than the internal precondition.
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

  // Order is load-bearing: photon, then neutron (+ thermal law), then
  // electron. Lifted verbatim from the Phase 8 cask harness so no binding
  // shifts under a material that used to be assembled by hand.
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
