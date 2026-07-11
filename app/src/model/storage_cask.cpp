#include "model/storage_cask.hpp"

#include "nse/geometry/csg.hpp"

#include <exception>

namespace nse::app
{

namespace
{

using nse::geometry::Axis;
using nse::geometry::Shape;
using nse::geometry::ShapeHandle;

const nse::data::Material *find_material(const PresetMaterials &materials,
                                         const std::string &name)
{
  for(const PresetMaterials::Entry &e : materials.materials())
    if(e.name == name)
      return &e.material;
  return nullptr;
}

} // namespace

StorageCask make_storage_cask(const PresetMaterials &materials)
{
  // Representative (not certified) spent-fuel cask proportions, in cm.
  // Each shell is taller than the one inside it, so the ends are shielded
  // too, and each cell is cylinder_i minus cylinder_{i-1}.
  StorageCask cask;
  cask.cells = {
      {"Source cavity", "Air", nullptr, 1.0, 40.0, 90.0, {0.55f, 0.75f, 0.95f}},
      {"Steel liner", "Steel", nullptr, 1.0, 45.0, 95.0, {0.65f, 0.65f, 0.70f}},
      {"Lead gamma shield",
       "Lead",
       nullptr,
       2.0,
       55.0,
       105.0,
       {0.45f, 0.50f, 0.65f}},
      {"Borated resin",
       "Borated resin",
       nullptr,
       4.0,
       70.0,
       120.0,
       {0.45f, 0.80f, 0.45f}},
      {"Steel outer shell",
       "Steel",
       nullptr,
       8.0,
       73.0,
       123.0,
       {0.65f, 0.65f, 0.70f}},
      {"Detector shell",
       "Air",
       nullptr,
       16.0,
       100.0,
       150.0,
       {0.95f, 0.80f, 0.35f}},
  };

  bool complete = true;
  for(StorageCask::Cell &c : cask.cells)
  {
    c.material = find_material(materials, c.material_name);
    if(c.material == nullptr)
      complete = false;
  }
  if(!complete)
    return cask; // renders and lists fine; no engine geometry without data

  try
  {
    nse::geometry::CsgGeometryBuilder builder;
    ShapeHandle previous;
    for(const StorageCask::Cell &c : cask.cells)
    {
      ShapeHandle cyl = Shape::cylinder(Axis::z, {0, 0, 0}, c.outer_radius_cm,
                                        c.half_height_cm);
      builder.add_cell(previous ? Shape::difference_of(cyl, previous) : cyl,
                       c.material);
      previous = std::move(cyl);
    }
    cask.compiled = builder.compile();
  }
  catch(const std::exception &)
  {
    // Defensive: a bad preset must not take the window down. The panel
    // simply shows the cask as not compiled.
    cask.compiled.reset();
  }
  return cask;
}

} // namespace nse::app
