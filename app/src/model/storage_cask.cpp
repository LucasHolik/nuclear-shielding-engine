#include "model/storage_cask.hpp"

#include "nse/sim/scenario_io.hpp"

#include <exception>

namespace nse::app
{

namespace
{

// Display colours, by shell index. A colour is a presentation choice, so it
// stays app-side and never enters the Scenario (which holds only what can be
// written to a scenario file). The palette runs cool-to-warm from the cavity
// outward and cycles if a scenario has more shells than entries.
constexpr std::array<float, 3> kPalette[] = {
    {0.55f, 0.75f, 0.95f}, // cavity
    {0.65f, 0.65f, 0.70f}, // steel-ish
    {0.45f, 0.50f, 0.65f}, // dense shield
    {0.45f, 0.80f, 0.45f}, // moderator
    {0.70f, 0.60f, 0.50f}, //
    {0.95f, 0.80f, 0.35f}, // detector / outermost
    {0.80f, 0.55f, 0.75f},
    {0.60f, 0.85f, 0.85f},
};
constexpr std::size_t kPaletteSize = std::size(kPalette);

} // namespace

StorageCask make_storage_cask(const PresetMaterials &materials,
                              const std::filesystem::path &scenario_path)
{
  StorageCask cask;

  try
  {
    cask.scenario = nse::sim::read_scenario_file(scenario_path);
  }
  catch(const std::exception &ex)
  {
    // No scenario means nothing to draw and nothing to list. The window still
    // opens; the panel shows this.
    cask.error = ex.what();
    return cask;
  }

  // Everything the renderer and the Geometry panel need, lifted out of the
  // scenario. Available with no nuclear data at all.
  cask.cells.reserve(cask.scenario.shells.size());
  for(std::size_t i = 0; i < cask.scenario.shells.size(); ++i)
  {
    const nse::sim::ShellSpec &shell = cask.scenario.shells[i];
    const nse::data::MaterialComposition *composition =
        nse::sim::resolve_material(shell.material);
    StorageCask::Cell cell;
    cell.name = shell.label;
    cell.material_name =
        composition != nullptr ? composition->name : shell.material.preset;
    cell.importance = shell.importance;
    cell.outer_radius_cm = shell.outer_radius_cm;
    cell.half_height_cm = shell.half_height_cm;
    cell.color = kPalette[i % kPaletteSize];
    cask.cells.push_back(std::move(cell));
  }

  // validate() first, so the reason is a sentence a user can act on rather
  // than an exception message — and so compile() never throws into the frame
  // loop (G1-O4). compile() is still wrapped: a bad bind is a library problem
  // validate() cannot see.
  const std::vector<std::string> problems =
      nse::sim::validate(cask.scenario, materials.data());
  if(!problems.empty())
  {
    cask.error = problems.front();
    return cask;
  }
  try
  {
    cask.setup = nse::sim::compile(cask.scenario, materials.data());
  }
  catch(const std::exception &ex)
  {
    cask.setup.reset();
    cask.error = ex.what();
  }
  return cask;
}

} // namespace nse::app
