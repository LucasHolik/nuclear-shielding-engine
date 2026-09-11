#include "preset_materials.hpp"

#include "nse/data/presets.hpp"

#include <exception>
#include <string>
#include <utility>

namespace nse::app
{

PresetMaterials::PresetMaterials(const std::filesystem::path &data_dir)
    : data_(std::make_shared<const nse::data::DataSet>(data_dir))
{
  if(!data_->has_photon())
  {
    // Photon cross sections are what the Attenuation panel plots, so without
    // them there is nothing to list. Non-fatal: the window opens and the panel
    // shows this string.
    error_ = data_->photon_error();
    return;
  }

  // ONE STAGE SINCE G5f (G5f-D4): the photon bind, which is the only binding
  // anything here reads. It binds into a scratch list and commits only when
  // every preset succeeded, so a failure never leaves some Materials viewing
  // data the list is about to give up on.
  try
  {
    std::vector<Entry> bound;
    bound.reserve(nse::data::presets().size());
    for(const nse::data::MaterialComposition &composition :
        nse::data::presets())
    {
      nse::data::Material material = nse::data::make_material(composition);
      data_->bind(material, nse::data::BindRequest{}); // photon only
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
