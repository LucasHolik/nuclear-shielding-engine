#pragma once

// MeshPlane (Phase 9 G6e-D2, S11): where a voxel IS - every statement this app
// makes about the geometry of a mesh slice, in one file.
//
// WHY IT IS ITS OWN FILE, AND WHY IT IS THIS ONE. The plane-to-grid mapping was
// already spelled three times when G6e began: `plane_to_grid` inside
// run_snapshot.cpp's anonymous namespace, `fill_mesh_slice`'s own in-plane
// EXTENT switch a few hundred lines below it, and the engine's
// `sim::write_mesh_slice_csv`. All three say the same sentence - for axis x the
// in-plane pair is (j, k), for y it is (i, k), for z it is (i, j), row
// outermost - and G6e/G6f add a quad, a picking ray and a cell grid that need
// it too. The engine's copy stays where it is, because the engine cannot depend
// on the app; inside the app this becomes ONE definition BEFORE two more
// callers exist. That is the G6c review's own lesson - "one private definition,
// not a third spelling" - applied one seam over, and it is cheap only while it
// is still three.
//
// AND IT ADDS THE HALF NOTHING STATED. Which WORLD axis a row and a column run
// along is a fact no file in this project wrote down, and it is exactly the
// fact a transposed or mirrored heatmap gets wrong. It is here, with a case.
//
// IT IS SEPARATE FROM THE VALUES AND THE COLOURS for the reason `MeshGrid` is a
// separate class from `MeshTally`: its failure mode is a wrong voxel or a lost
// centimetre, and that is the only failure mode it has.
//
// NOTHING HERE READS A TALLY, AN ENGINE OBJECT OR A FRAME'S NUMBERS. It reads
// the copied invariants and, for the picture's cell grid, the copied slice's
// own index arrays. Every function is pure, answers rather than throws, and has
// a case in tests/app/test_mesh_plane.cpp.

#include "camera.hpp"
#include "run_snapshot.hpp"

#include "nse/core/vec3.hpp"
#include "nse/sim/scenario.hpp"

#include <cstddef>
#include <span>
#include <vector>

namespace nse::app
{

// --- the one mapping (E-D2) -------------------------------------------------

// (row, col) IN THE PLANE -> the grid's (i, j, k).
// `sim::write_mesh_slice_csv`'s own mapping, inherited rather than re-derived:
// x cuts (ny, nz), y cuts (nx, nz), z cuts (nx, ny), row outermost.
struct MeshGridIndex
{
  std::size_t i = 0, j = 0, k = 0;

  friend bool operator==(const MeshGridIndex &,
                         const MeshGridIndex &) = default;
};
MeshGridIndex plane_to_grid(sim::MeshAxis axis, std::size_t index,
                            std::size_t row, std::size_t col);

// THE OTHER HALF OF THE SAME SENTENCE, and it travels with it so the two cannot
// disagree: how many planes there are along `axis`, and what the in-plane
// extents of one of them are.
//
// IT TAKES COUNTS RATHER THAN AN OBJECT, deliberately, because its two callers
// must keep reading the counts they read today: `fill_mesh_slice` bounds its
// walk with the GRID's own counts (an index out of range there is a throw
// inside the merge critical section, and an index taken from the object being
// indexed cannot be the one that is wrong), and `mesh_planes` answers from the
// invariants because a panel needs the number when there is no tally to ask.
struct MeshPlaneExtent
{
  std::size_t planes = 0;
  std::size_t rows = 0;
  std::size_t cols = 0;

  friend bool operator==(const MeshPlaneExtent &,
                         const MeshPlaneExtent &) = default;
};
MeshPlaneExtent plane_extent(sim::MeshAxis axis, std::size_t nx, std::size_t ny,
                             std::size_t nz);

// WHICH WORLD AXIS A ROW, A COLUMN AND THE SLICE NORMAL RUN ALONG (E-R2): the
// fact nothing in this project stated, and the one a transposed picture gets
// wrong. It follows from the mapping above - for an x slice the row index is
// `j`, which is the y axis - and it is written out rather than re-derived at
// each drawing site.
struct MeshPlaneAxes
{
  sim::MeshAxis row = sim::MeshAxis::x;
  sim::MeshAxis col = sim::MeshAxis::y;
  sim::MeshAxis normal = sim::MeshAxis::z;

  friend bool operator==(const MeshPlaneAxes &,
                         const MeshPlaneAxes &) = default;
};
MeshPlaneAxes plane_axes(sim::MeshAxis axis);

// One world axis' component of a point, and the name a label prints. Here
// because "which axis" is this file's subject; a panel that spelled the switch
// itself would be the fourth spelling.
double axis_component(const core::Vec3 &point, sim::MeshAxis axis);
const char *mesh_axis_name(sim::MeshAxis axis);

// --- the plane in the world -------------------------------------------------

// ONE VALUE, PRODUCED BY ONE FUNCTION, that every later placement question is
// answered from: the quad's corners, a voxel's centre, the cell grid and the
// picking ray.
//
// IT READS `invariants.scene` AND NOT THE MIRRORED COUNTS BESIDE IT (E-R1,
// E-D2). The mesh's world box and its counts are filled together, from one grid
// at one site, in `read_run_scene`; `RunInvariants` also carries
// `mesh_nx/ny/nz` of its own, filled by `read_invariants` from the same grid.
// Two readers of two copies is how the axis rule drifted at G6c, so this file
// names ONE of them and a case asserts the other equals it.
struct MeshPlaneGeometry
{
  // False when there is no mesh, when the box is unavailable or degenerate, or
  // when the requested plane does not exist. A state a panel draws, never a
  // throw - this runs in a frame.
  bool available = false;
  sim::MeshAxis axis = sim::MeshAxis::z;
  std::size_t index = 0;
  MeshPlaneExtent extent;
  MeshPlaneAxes axes;

  // The plane's world rectangle, in the row and column axes' own coordinates,
  // and the world span of ONE ORIGINAL voxel along each. The rectangle's edges
  // are the grid box's own corners rather than `lo + n * span`, so the picture
  // ends exactly where the mesh does.
  double row_lo_cm = 0.0, row_hi_cm = 0.0;
  double col_lo_cm = 0.0, col_hi_cm = 0.0;
  double row_voxel_cm = 0.0, col_voxel_cm = 0.0;

  // Where the slab sits along its normal, and the coordinate a flat quad is
  // drawn at - the slab's mid-plane, which is also where every voxel centre in
  // it lies.
  double normal_lo_cm = 0.0, normal_hi_cm = 0.0, normal_centre_cm = 0.0;

  // COMPARABLE BECAUSE AN UPLOAD KEY COMPARES IT (Phase 9 F-D2). The heatmap's
  // position stream moves with the plane, and `CylinderUploadKey`'s shape -
  // retain the values and compare them - is the one that needs no new
  // controller surface (F-R11). Defaulted, so a field added here joins the key
  // rather than being silently left out of it.
  friend bool operator==(const MeshPlaneGeometry &,
                         const MeshPlaneGeometry &) = default;
};
MeshPlaneGeometry mesh_plane_geometry(const RunInvariants &invariants,
                                      sim::MeshAxis axis, std::size_t index);

// A point of the plane, from its two in-plane coordinates. The normal
// coordinate is the mid-plane's, so this is the one place the third number
// comes from.
core::Vec3 mesh_plane_point(const MeshPlaneGeometry &plane, double row_cm,
                            double col_cm);

// An ORIGINAL voxel's centre. Equal to `MeshGrid::voxel_centre` of the (i, j,
// k) `plane_to_grid` names for the same (row, col) - which is a case, not a
// claim.
core::Vec3 mesh_voxel_centre(const MeshPlaneGeometry &plane, std::size_t row,
                             std::size_t col);

// --- the picture's cell grid (E-D5) -----------------------------------------

// A SAMPLED PICTURE IS DRAWN AT ITS VOXELS' TRUE POSITIONS, which is why the
// picture is a GRID OF CELLS and not one stretched quad. `sampled_index`
// spreads the shown indices as `at * (total - 1) / (shown - 1)`, so 100 rows
// shown as 3 are rows 0, 49 and 99 - the plane's two EDGE voxels and its
// middle, NOT the centres of three equal bands. A quad with uniformly spaced
// texels would paint row 0's value across the first third of the plane.
//
// Each cell is the block between the MIDPOINTS of neighbouring shown indices,
// clipped to the plane box. The common unsampled case falls out of the same
// arithmetic as exactly one cell per voxel, with no special path.
struct MeshCellSpan
{
  std::size_t index = 0; // the ORIGINAL in-plane index this cell shows
  double lo_cm = 0.0, hi_cm = 0.0;

  friend bool operator==(const MeshCellSpan &, const MeshCellSpan &) = default;
};

// `shown` is a slice snapshot's `row_index` or `col_index`: strictly
// increasing original indices. An empty one is an empty picture; a single one
// covers the whole box, because one voxel shown is all there is to stand for
// it.
std::vector<MeshCellSpan> mesh_cell_spans(double lo_cm, double hi_cm,
                                          double voxel_cm,
                                          std::span<const std::size_t> shown);

struct MeshPictureGeometry
{
  // False when the plane is unavailable, or when the slice describes a
  // DIFFERENT plane from the geometry - a coherence check, because a picture
  // placed with one plane's rectangle and another plane's indices is a picture
  // of nowhere.
  bool available = false;
  std::vector<MeshCellSpan> rows;
  std::vector<MeshCellSpan> cols;

  // Comparable for `MeshPlaneGeometry`'s reason, one struct up: the position
  // stream's upload key retains this and compares it (Phase 9 F-D2).
  friend bool operator==(const MeshPictureGeometry &,
                         const MeshPictureGeometry &) = default;
};
MeshPictureGeometry mesh_picture_geometry(const MeshPlaneGeometry &plane,
                                          const MeshSliceSnapshot &slice);

// WHICH DRAWN CELL COVERS AN ORIGINAL INDEX, by the same midpoint rule the
// spans are built from - so "the cell you are looking at" and "the cell that
// contains this voxel" are one answer. Ties (an index exactly between two shown
// ones) go to the LOWER cell. Returns `shown.size()` when there is no cell at
// all, which is the empty picture.
std::size_t nearest_shown(std::span<const std::size_t> shown,
                          std::size_t original);

// --- picking (E-D6) ---------------------------------------------------------

// A ray hits the plane, and the answer is an ORIGINAL voxel - never a drawn
// cell. The grid's own uniform arithmetic decides it, so a sampled picture
// changes nothing about which voxel a click selects; what a sampled picture
// changes is the colour drawn over that point, which the view model carries
// beside the selection rather than hiding.
struct MeshPick
{
  bool hit = false;
  std::size_t row = 0, col = 0;
  core::Vec3 point_cm{}; // where the ray met the mid-plane
};

// ANSWERED, NEVER THROWN, for every way this can fail: no mesh, a degenerate
// box, a plane out of range, a ray parallel to the plane, a plane behind the
// eye, and a click outside the rectangle. This runs in a frame.
MeshPick pick_mesh_voxel(const MeshPlaneGeometry &plane, const CameraRay &ray);

} // namespace nse::app
