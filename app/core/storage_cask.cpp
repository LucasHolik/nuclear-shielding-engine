#include "storage_cask.hpp"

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
    {0.80f, 0.55f, 0.75f}, {0.60f, 0.85f, 0.85f},
};
constexpr std::size_t kPaletteSize = std::size(kPalette);

} // namespace

StorageCask make_storage_cask(const std::filesystem::path &scenario_path)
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
  // scenario. Available with no nuclear data at all - and since G5d re-derived
  // by the frame loop whenever the model's shells move, which is why it is a
  // function of a Scenario rather than four lines of this one.
  cask.cells = scenario_cells(cask.scenario);

  // AND THAT IS ALL IT DOES SINCE G5b. validate() and compile() used to run
  // here; they belong to the RunController now (G5-D5), which owns the app's
  // one compiled run and reports what those two say through G5-D4's fence.
  return cask;
}

std::vector<StorageCask::Cell>
scenario_cells(const nse::sim::Scenario &scenario)
{
  std::vector<StorageCask::Cell> cells;
  cells.reserve(scenario.shells.size());
  for(std::size_t i = 0; i < scenario.shells.size(); ++i)
  {
    const nse::sim::ShellSpec &shell = scenario.shells[i];
    const nse::data::MaterialComposition *composition =
        nse::sim::resolve_material(shell.material);
    StorageCask::Cell cell;
    cell.name = shell.label;
    // An unknown preset name is drawn as the name the user typed - the panel
    // says the material is not bound and validate() says why, and neither is
    // this function's business.
    cell.material_name =
        composition != nullptr ? composition->name : shell.material.preset;
    cell.importance = shell.importance;
    cell.outer_radius_cm = shell.outer_radius_cm;
    cell.half_height_cm = shell.half_height_cm;
    cell.color = kPalette[i % kPaletteSize];
    cells.push_back(std::move(cell));
  }
  return cells;
}

} // namespace nse::app
