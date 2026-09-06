#include "preset_materials.hpp"

#include "nse/data/presets.hpp"

#include <cstddef>
#include <exception>
#include <span>
#include <string>
#include <utility>

namespace nse::app
{

namespace
{
// The neutron-stage reason when stage 1 never got off the ground. Says which
// stage failed, so the panel does not report a photon problem as a neutron
// one while still honouring "empty means bound".
std::string no_presets(const std::string &photon_error)
{
  return "no preset materials are bound at all (the photon stage failed): " +
         photon_error;
}
} // namespace

PresetMaterials::PresetMaterials(const std::filesystem::path &data_dir)
    : data_(std::make_shared<const nse::data::DataSet>(data_dir))
{
  if(!data_->has_photon())
  {
    // Photon cross sections are what the Attenuation panel plots, so without
    // them there is nothing to list. Non-fatal: the window opens and the panel
    // shows this string.
    error_ = data_->photon_error();
    // neutron_error_ too, and this is not belt and braces: the header promises
    // it is empty ONLY when the presets really are neutron-bound, and on this
    // path nothing is bound at all. Leaving it empty made a total failure read
    // as a clean neutron stage to anyone who asked that question rather than
    // ok(); the G5 panels are exactly the consumer that will.
    neutron_error_ = no_presets(error_);
    return;
  }

  // TWO INDEPENDENT STAGES, because they fail independently. The Attenuation
  // panel plots photon cross sections and nothing else, so a neutron problem
  // must not cost it its curves - the pre-Phase-9 contract, and the reason
  // `error_` and `neutron_error_` are separate strings.
  //
  // Each stage binds into a scratch list and commits only when every preset
  // succeeded, so a failure never leaves some Materials viewing data we are
  // about to give up on.

  // Stage 1: photon. Without this there is nothing to list at all.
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
    neutron_error_ = no_presets(error_); // same reason as above
    return;
  }

  // Stage 2: neutron, on COPIES of the photon-bound Materials (the binding is
  // additive, so there is no second photon bind). A failure here leaves the
  // photon-bound entries in place and only sets neutron_error_.
  neutron_error_ = data_->neutron_error();
  if(!data_->has_neutron())
    return;
  try
  {
    std::vector<Entry> bound;
    bound.reserve(entries_.size());
    // entries_ was built from presets() in order, so the indices line up.
    const std::span<const nse::data::MaterialComposition> catalogue =
        nse::data::presets();
    for(std::size_t i = 0; i < entries_.size(); ++i)
    {
      nse::data::BindRequest request;
      request.photon = false; // already bound in stage 1
      request.neutron = true;
      // The declared law is requested UNCONDITIONALLY. Skipping it when
      // neutron_thermal.bin is absent would bind Water, Concrete and Borated
      // resin without their S(alpha,beta) law and still report success, which
      // is the silent degradation this project refuses elsewhere (it is what
      // validate() R14 reports as a problem, and what the pre-Phase-9 code
      // reported by failing the whole neutron stage). Asking for it makes
      // DataSet::bind say so, and the catch below keeps it non-fatal.
      request.thermal_law = catalogue[i].thermal_law;
      nse::data::Material material = entries_[i].material;
      data_->bind(material, request);
      bound.push_back({entries_[i].name, std::move(material)});
    }
    entries_ = std::move(bound);
    neutron_error_.clear();
  }
  catch(const std::exception &ex)
  {
    // The photon-bound entries_ from stage 1 stand; only the neutron half is
    // lost, and the panel says which.
    neutron_error_ = ex.what();
  }
}

} // namespace nse::app
