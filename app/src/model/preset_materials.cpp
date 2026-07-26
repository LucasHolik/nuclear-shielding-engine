#include "model/preset_materials.hpp"

#include "nse/data/presets.hpp"

#include <exception>
#include <utility>

namespace nse::app
{

PresetMaterials::PresetMaterials(const std::filesystem::path &data_dir)
    : data_(std::make_unique<nse::data::DataSet>(data_dir))
{
  if(!data_->has_photon())
  {
    // Photon cross sections are what the Attenuation panel plots, so without
    // them there is nothing to list. Non-fatal: the window opens and the panel
    // shows this string.
    error_ = data_->photon_error();
    return;
  }

  // Bind each catalogue entry: photon always, neutron when the library loaded
  // (with whatever thermal law the composition declares). DataSet owns the
  // ORDER; this loop owns nothing but the request.
  //
  // Bind into a scratch list and commit only when every preset succeeded, so a
  // failure never leaves some Materials viewing a library we are about to give
  // up on.
  try
  {
    std::vector<Entry> bound;
    bound.reserve(nse::data::presets().size());
    for(const nse::data::MaterialComposition &composition :
        nse::data::presets())
    {
      nse::data::BindRequest request;
      request.photon = true;
      request.neutron = data_->has_neutron();
      if(request.neutron && data_->has_neutron_thermal())
        request.thermal_law = composition.thermal_law;
      nse::data::Material material = nse::data::make_material(composition);
      data_->bind(material, request);
      bound.push_back({composition.name, std::move(material)});
    }
    entries_ = std::move(bound);
  }
  catch(const std::exception &ex)
  {
    entries_.clear();
    error_ = ex.what();
  }
}

} // namespace nse::app
