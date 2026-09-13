#include "run_scene.hpp"

#include "nse/geometry/csg.hpp"
#include "nse/sim/run_setup.hpp"
#include "nse/tally/mesh_tally.hpp"

#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <utility>

namespace nse::app
{
namespace
{

bool drawable_extent(double value)
{
  // The current float projection multiplies near and far distances. Reserve
  // room for its 3.2x framing and 10x far plane as well as the vertices.
  // G6b's common camera transform can replace this display-only restriction.
  const double maximum = std::sqrt(std::numeric_limits<float>::max()) / 64.0;
  return std::isfinite(value) && value >= std::numeric_limits<float>::min() &&
         value <= maximum;
}

std::string describe_token(const geometry::CsgToken &token,
                           const geometry::CompiledGeometry &geometry)
{
  using Op = geometry::CsgToken::Op;
  switch(token.op)
  {
  case Op::op_and:
    return "AND (combine the last two results)";
  case Op::op_or:
    return "OR (combine the last two results)";
  case Op::op_not:
    return "NOT (invert the last result)";
  case Op::surface_neg:
  case Op::surface_pos:
    break;
  }
  const auto &surface = geometry.surfaces.at(token.surface);
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::setprecision(17) << "surface " << token.surface << ": ";
  const char axis = "xyz"[static_cast<unsigned>(surface.axis)];
  switch(surface.kind)
  {
  case geometry::Surface::Kind::plane:
    out << "plane " << axis << " = " << surface.offset << " cm";
    break;
  case geometry::Surface::Kind::sphere:
    out << "sphere centre (" << surface.center.x << ", " << surface.center.y
        << ", " << surface.center.z << ") cm, radius " << surface.radius
        << " cm";
    break;
  case geometry::Surface::Kind::cylinder:
    out << "infinite cylinder along " << axis << ", centre ("
        << surface.center.x << ", " << surface.center.y << ", "
        << surface.center.z << ") cm, radius " << surface.radius << " cm";
    break;
  }
  out << (token.op == Op::surface_neg ? ", negative side (f < 0)"
                                      : ", positive side (f >= 0)");
  return out.str();
}

} // namespace

SceneGeometry preview_scene(const sim::Scenario &scenario)
{
  SceneGeometry result;
  result.shells = scenario_cells(scenario);
  double radius = 0.0;
  double height = 0.0;
  for(const auto &shell : result.shells)
  {
    if(!drawable_extent(shell.outer_radius_cm) ||
       !drawable_extent(shell.half_height_cm) ||
       shell.outer_radius_cm <= radius || shell.half_height_cm <= height)
    {
      result.message = "Wireframe unavailable: shell extents must be finite, "
                       "positive, nested and within the graphics range.";
      result.cylinders.clear();
      return result;
    }
    radius = shell.outer_radius_cm;
    height = shell.half_height_cm;
    result.cylinders.push_back(
        {static_cast<float>(radius), static_cast<float>(height), shell.color});
  }
  if(!result.shells.empty())
    result.bounds = {
        true, {-radius, -radius, -height}, {radius, radius, height}};
  return result;
}

RunScene read_run_scene(const sim::RunSetup &setup, std::uint64_t id)
{
  RunScene result;
  result.id = id;
  result.name = setup.scenario().name;
  result.geometry = preview_scene(setup.scenario());
  const auto &geometry = setup.geometry();
  result.unique_surfaces = geometry.num_surfaces();
  result.materials = setup.material_count();
  for(std::size_t i = 0; i < geometry.cells.size(); ++i)
  {
    const auto &cell = geometry.cells[i];
    CompiledCellView view;
    view.label = setup.scenario().shells.at(i).label;
    view.material = setup.cell_material(i).name();
    view.volume_cm3 = setup.cell_volumes().at(i);
    view.bounds = {true, cell.aabb_min, cell.aabb_max};
    view.unique_surfaces = cell.surface_end - cell.surface_begin;
    for(auto t = cell.token_begin; t < cell.token_end; ++t)
      view.expression.push_back(
          describe_token(geometry.tokens.at(t), geometry));
    result.cells.push_back(std::move(view));
  }
  if(const auto *mesh = setup.tallies().mesh())
  {
    const auto &grid = mesh->grid();
    result.mesh_bounds = {true, grid.lo(), grid.hi()};
    result.mesh_nx = grid.nx();
    result.mesh_ny = grid.ny();
    result.mesh_nz = grid.nz();
  }
  return result;
}

SceneSelection select_scene(const RunScene *run, const SceneGeometry &preview,
                            bool working_preview)
{
  if(run != nullptr && !working_preview)
    return {&run->geometry, run->id, run->geometry.message.empty()};
  return {&preview, 0, false};
}

} // namespace nse::app
