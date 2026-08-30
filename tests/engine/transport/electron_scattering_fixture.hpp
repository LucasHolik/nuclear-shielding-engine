#pragma once

// THE SYNTHETIC STRONG-SCATTERER, IN ONE PLACE (Phase 9 G3b M7, G4b T5).
//
// A condensed-history step with multiple scattering on is not a straight line:
// the random hinge splits it into two straight sub-moves with a rotation
// between them. TWO consumers now assert that the loop lays each sub-move
// where it was walked rather than laying the whole step along the chord - the
// mesh (test_mesh_transport.cpp, G3-D8) and the track recorder
// (test_track_electron.cpp, G4-D10) - and both need the same thing from their
// medium: deflections big enough to be visible in a voxel or in a vertex
// rather than in a sixth digit.
//
// Kept HERE rather than copied into the second file, on cask_harness.hpp's
// precedent: a fixture that says what "a strongly scattering material" means
// is a definition, and two of them are free to drift into two different media
// while both files go on claiming to test the same mechanics.
//
// Built synthetically rather than read from electron.bin for the reason the E3
// cases build theirs: the point is the transport mechanics, and a synthetic
// medium makes the step lengths a matter of arithmetic instead of a matter of
// data.

#include "nse/data/data_library.hpp"
#include "nse/data/electron_tables.hpp"
#include "nse/data/mapped_file.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/csg.hpp"
#include "nse/geometry/csg_navigator.hpp"
#include "nse/tally/mesh_grid.hpp"

#include "../data/nsdb_builder.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace nse::test
{

// Constant stopping powers plus an ISOTROPIC elastic law with a large cross
// section.
inline data::DataLibrary scattering_lib()
{
  namespace t = nse::data;
  const std::vector<double> grid = {1e-4, 1e-2, 1.0, 100.0};
  const std::vector<double> col(grid.size(), 3.0);
  const std::vector<double> rad(grid.size(), 1.0);
  const std::vector<double> el(grid.size(), 60.0);
  const std::vector<double> e_ang = {1e-3, 100.0};
  const std::vector<std::uint64_t> offs = {0, 2, 4};
  const std::vector<double> mu = {-1.0, 1.0, -1.0, 1.0};
  const std::vector<double> pdf = {0.5, 0.5, 0.5, 0.5}; // isotropic
  NsdbBuilder b;
  b.xs_table(1, t::electron_table_id(t::ElectronTable::collision_stopping),
             grid, col);
  b.xs_table(1, t::electron_table_id(t::ElectronTable::radiative_stopping),
             grid, rad);
  b.xs_table(1, t::electron_table_id(t::ElectronTable::elastic), grid, el);
  b.xs_table(1, t::electron_table_id(t::ElectronTable::elastic_large_angle),
             grid, el);
  b.angular_table(1, t::electron_table_id(t::ElectronTable::elastic_angular),
                  e_ang, offs, mu, pdf);
  return data::DataLibrary::from_file(
      data::MappedFile::from_buffer(b.build(), "<syn>"), data::VerifyHash::on);
}

inline data::MsConfig ms_config()
{
  data::MsConfig c;
  c.legendre_terms = 24; // isotropic reconstructs exactly at any order
  c.mu_bins = 128;
  c.path_bins = 48;
  return c;
}

// The electron geometry: one box, and a mesh box PADDED AROUND IT. The padding
// is not slack - a legacy-mode hinge can deflect the second sub-move across a
// face and land the electron outside its cell (the documented E3 straddle), so
// a mesh flush with the geometry would CLIP that sub-move and the length
// identities that use it would be measuring the clip instead of the walk.
inline constexpr double kBox = 4.0;
inline constexpr double kPad = 6.0;

inline geometry::CsgNavigator electron_box(const data::Material *mat)
{
  geometry::CsgGeometryBuilder b;
  b.add_cell(geometry::Shape::box({-kBox, -kBox, -kBox}, {kBox, kBox, kBox}),
             mat);
  return geometry::CsgNavigator(b.compile());
}

inline tally::MeshGrid padded_grid(std::size_t n)
{
  return tally::MeshGrid({-kPad, -kPad, -kPad}, {kPad, kPad, kPad}, n, n, n);
}

} // namespace nse::test
