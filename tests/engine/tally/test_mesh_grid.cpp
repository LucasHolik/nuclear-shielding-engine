// MeshGrid: the mesh tally's pure geometry (plan G3 M1, G3-D1/G3-D2). Index
// arithmetic, the slab clip, and the Amanatides-Woo walk — driven by property
// tests over pseudo-random segments and by the degenerate cases one at a time.
// No transport, no physics, no accumulators anywhere in this file: if the mesh
// is wrong, these cases say the GEOMETRY is what is wrong.

#include "nse/random/rng.hpp"
#include "nse/tally/mesh_grid.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstddef>
#include <limits>
#include <stdexcept>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using nse::core::Vec3;
using nse::random::Rng;
using nse::tally::MeshGrid;
using nse::tally::MeshSegmentClip;

namespace
{

// What a walk emitted, so a case can assert on the whole visit sequence rather
// than on a total that hides where the length went (G3-O6's lesson, applied
// here where the geometry is still testable on its own).
struct Visit
{
  std::size_t voxel;
  double length;
};

std::vector<Visit> walk_of(const MeshGrid &g, const Vec3 &origin,
                           const Vec3 &direction, double length)
{
  std::vector<Visit> out;
  g.walk(origin, direction, length,
         [&](std::size_t v, double l) { out.push_back({v, l}); });
  return out;
}

double total_length(const std::vector<Visit> &visits)
{
  double sum = 0.0;
  for(const Visit &v : visits)
    sum += v.length;
  return sum;
}

// The 4 x 4 x 4 grid over the unit-ish box every positional case below uses:
// voxel edges are exactly 0.25 cm, so face and corner coordinates are exactly
// representable and "exactly on a face" means exactly.
MeshGrid unit_grid()
{
  return MeshGrid({0.0, 0.0, 0.0}, {1.0, 1.0, 1.0}, 4, 4, 4);
}

} // namespace

// ===========================================================================
// Construction: the box and the counts
// ===========================================================================

TEST_CASE("MeshGrid refuses a box it cannot lay voxels over", "[tally][mesh]")
{
  const double inf = std::numeric_limits<double>::infinity();
  const double nan = std::numeric_limits<double>::quiet_NaN();

  REQUIRE_THROWS_AS(MeshGrid({0, 0, 0}, {inf, 1, 1}, 2, 2, 2),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(MeshGrid({nan, 0, 0}, {1, 1, 1}, 2, 2, 2),
                    std::invalid_argument);
  // Inverted on one axis only — the case a `lo != hi` check would let through.
  REQUIRE_THROWS_AS(MeshGrid({0, 0, 0}, {1, -1, 1}, 2, 2, 2),
                    std::invalid_argument);
  // Zero extent on one axis: a mesh with no volume, not a thin one.
  REQUIRE_THROWS_AS(MeshGrid({0, 0, 0}, {1, 1, 0}, 2, 2, 2),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(MeshGrid({0, 0, 0}, {1, 1, 1}, 0, 2, 2),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(MeshGrid({0, 0, 0}, {1, 1, 1}, 2, 0, 2),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(MeshGrid({0, 0, 0}, {1, 1, 1}, 2, 2, 0),
                    std::invalid_argument);
  // A count product that would wrap std::size_t rather than allocate.
  const std::size_t huge = static_cast<std::size_t>(1) << 40;
  REQUIRE_THROWS_AS(MeshGrid({0, 0, 0}, {1, 1, 1}, huge, huge, 2),
                    std::invalid_argument);
  // A positive extent too small to divide: the voxel edge underflows to zero.
  REQUIRE_THROWS_AS(MeshGrid({0, 0, 0}, {5e-324, 1, 1}, 4, 4, 4),
                    std::invalid_argument);
  // AND THE OTHER END OF THE SAME RULE, which the corner check above does NOT
  // reach: both corners are finite and hi > lo on every axis, and the EXTENT
  // still overflows. Accepted, this is the silent failure the whole file is
  // about - voxel_volume() would be +inf, so every voxel_flux() reads exactly
  // 0.0 however much was scored, and every voxel_centre() is +inf, so no row
  // a reader is handed can be placed.
  const double big = std::numeric_limits<double>::max();
  REQUIRE_THROWS_AS(MeshGrid({-big, 0, 0}, {big, 1, 1}, 2, 2, 2),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(MeshGrid({0, -big, 0}, {1, big, 1}, 2, 2, 2),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(MeshGrid({0, 0, -big}, {1, 1, big}, 2, 2, 2),
                    std::invalid_argument);
  // ... and one voxel per axis does not save it: the count only divides.
  REQUIRE_THROWS_AS(MeshGrid({-big, -big, -big}, {big, big, big}, 1, 1, 1),
                    std::invalid_argument);
  // Just under it is legal, and is the boundary the rule sits on.
  REQUIRE_NOTHROW(MeshGrid({-big / 2, 0, 0}, {big / 2, 1, 1}, 2, 2, 2));

  // AND THE VOLUME, which is neither of the two clauses above and was reachable
  // past both of them. voxel_flux() divides by cell.x * cell.y * cell.z, and a
  // PRODUCT of three edges that are each finite and strictly positive overflows
  // to +inf on its own - so this box has three legal edges and every voxel
  // would still read exactly 0.0 however much was scored into it.
  REQUIRE_THROWS_AS(
      MeshGrid({-1e150, -1e150, -1e150}, {1e150, 1e150, 1e150}, 2, 2, 2),
      std::invalid_argument);
  // ... and the mirror, which is WORSE than the zeros: the product underflows
  // to 0, so every voxel reads NaN rather than a number a reader can dismiss.
  REQUIRE_THROWS_AS(MeshGrid({0, 0, 0}, {1e-120, 1e-120, 1e-120}, 1, 1, 1),
                    std::invalid_argument);
  // Neither is the edge rule in disguise: one axis stretched to the same place
  // is fine, because the OTHER two keep the product in range. That is what
  // makes this a third clause and not a restatement.
  REQUIRE_NOTHROW(MeshGrid({-1e150, -1, -1}, {1e150, 1, 1}, 2, 2, 2));
  REQUIRE_NOTHROW(MeshGrid({0, 0, 0}, {1e-120, 1, 1}, 1, 1, 1));

  // 1 x 1 x 1 is legal and useful: it is the whole-geometry degenerate mesh
  // the total-length identity is easiest to read against.
  REQUIRE_NOTHROW(MeshGrid({0, 0, 0}, {1, 1, 1}, 1, 1, 1));
}

TEST_CASE("MeshGrid index arithmetic round-trips with i outermost",
          "[tally][mesh]")
{
  const MeshGrid g({-1.0, -2.0, -3.0}, {1.0, 2.0, 3.0}, 2, 3, 5);
  REQUIRE(g.voxels() == 30);
  REQUIRE_THAT(g.voxel_volume(),
               WithinRel(1.0 * (4.0 / 3.0) * (6.0 / 5.0), 1e-15));

  std::vector<bool> seen(g.voxels(), false);
  for(std::size_t i = 0; i < g.nx(); ++i)
    for(std::size_t j = 0; j < g.ny(); ++j)
      for(std::size_t k = 0; k < g.nz(); ++k)
      {
        const std::size_t v = g.index(i, j, k);
        REQUIRE(v < g.voxels());
        REQUIRE_FALSE(seen[v]);
        seen[v] = true;
        std::size_t bi = 0, bj = 0, bk = 0;
        g.ijk(v, bi, bj, bk);
        REQUIRE(bi == i);
        REQUIRE(bj == j);
        REQUIRE(bk == k);
      }
  // k fastest, i outermost — the ordering the slice export walks.
  REQUIRE(g.index(0, 0, 1) == 1);
  REQUIRE(g.index(0, 1, 0) == 5);
  REQUIRE(g.index(1, 0, 0) == 15);

  const Vec3 c = g.voxel_centre(0, 0, 0);
  REQUIRE_THAT(c.x, WithinRel(-0.5, 1e-15));
  REQUIRE_THAT(c.y, WithinRel(-2.0 + (4.0 / 3.0) / 2.0, 1e-15));
  REQUIRE_THAT(c.z, WithinRel(-3.0 + (6.0 / 5.0) / 2.0, 1e-15));
  REQUIRE(g.voxel_centre(g.index(1, 2, 4)) == g.voxel_centre(1, 2, 4));
}

// ===========================================================================
// The properties, over pseudo-random segments (a fixed seed, so a failure is
// reproducible and a green run means the same thing every time)
// ===========================================================================

TEST_CASE("MeshGrid conserves path length over random segments",
          "[tally][mesh]")
{
  const MeshGrid g({-1.5, -0.75, 0.25}, {2.5, 1.25, 3.25}, 7, 5, 11);
  Rng rng(20260823u, 1u);

  int inside_cases = 0, clipped_cases = 0, missed_cases = 0;
  for(int trial = 0; trial < 4000; ++trial)
  {
    // Origins from the mesh's box grown by 1 cm on every side, and lengths
    // of the same order as a voxel edge: the mix that reaches all three
    // populations the assertions at the foot of this case require.
    const Vec3 origin{-2.5 + 6.0 * rng.next_double(),
                      -1.75 + 4.0 * rng.next_double(),
                      -0.75 + 5.0 * rng.next_double()};
    const Vec3 dir = rng.isotropic_direction();
    const double length = 0.01 + 2.0 * rng.next_double();

    const std::vector<Visit> visits = walk_of(g, origin, dir, length);
    const MeshSegmentClip c = g.clip(origin, dir, length);

    if(!c.hit || !(c.exit > c.enter))
    {
      REQUIRE(visits.empty());
      ++missed_cases;
      continue;
    }
    const double clipped = c.exit - c.enter;
    // Rounding accumulates once per boundary crossed, and the walk crosses at
    // most nx + ny + nz of them, so a few ulps per crossing is the honest
    // bound. It is nowhere near loose enough to hide a lost voxel.
    REQUIRE_THAT(total_length(visits), WithinRel(clipped, 1e-12));

    if(c.enter == 0.0 && c.exit == length)
      ++inside_cases;
    else
      ++clipped_cases;
  }
  // The sweep is only a property test if it actually reached all three
  // populations; without this a change to the box could quietly make it a
  // 4000-fold assertion about misses.
  REQUIRE(inside_cases > 100);
  REQUIRE(clipped_cases > 100);
  REQUIRE(missed_cases > 100);
}

TEST_CASE("MeshGrid emits in-range, face-adjacent voxels", "[tally][mesh]")
{
  const MeshGrid g({-1.5, -0.75, 0.25}, {2.5, 1.25, 3.25}, 7, 5, 11);
  Rng rng(20260823u, 2u);

  std::size_t longest = 0;
  for(int trial = 0; trial < 4000; ++trial)
  {
    const Vec3 origin{-2.5 + 6.0 * rng.next_double(),
                      -1.75 + 4.0 * rng.next_double(),
                      -0.75 + 5.0 * rng.next_double()};
    const Vec3 dir = rng.isotropic_direction();
    const double length = 0.01 + 6.0 * rng.next_double();

    const std::vector<Visit> visits = walk_of(g, origin, dir, length);
    longest = std::max(longest, visits.size());
    // The walk crosses at most one boundary per voxel per axis.
    REQUIRE(visits.size() <= g.nx() + g.ny() + g.nz());

    bool have_previous = false;
    std::size_t pi = 0, pj = 0, pk = 0;
    for(const Visit &v : visits)
    {
      REQUIRE(v.voxel < g.voxels());
      REQUIRE(v.length >= 0.0);
      std::size_t i = 0, j = 0, k = 0;
      g.ijk(v.voxel, i, j, k);
      if(have_previous)
      {
        const std::size_t moved =
            (i != pi ? 1u : 0u) + (j != pj ? 1u : 0u) + (k != pk ? 1u : 0u);
        REQUIRE(moved == 1);
        REQUIRE(std::max(i, pi) - std::min(i, pi) <= 1);
        REQUIRE(std::max(j, pj) - std::min(j, pj) <= 1);
        REQUIRE(std::max(k, pk) - std::min(k, pk) <= 1);
      }
      pi = i;
      pj = j;
      pk = k;
      have_previous = true;
    }
  }
  // Again: the assertions above are vacuous over one-voxel walks, so the
  // sweep has to have produced long ones.
  REQUIRE(longest > 8);
}

// ===========================================================================
// Axis-parallel segments — the classic DDA division-by-zero trap, at all
// three axes and both signs
// ===========================================================================

TEST_CASE("MeshGrid walks a single row for an axis-parallel segment",
          "[tally][mesh]")
{
  const MeshGrid g = unit_grid();

  struct Axis
  {
    Vec3 dir;
    int axis;
  };
  const Axis axes[] = {{{1, 0, 0}, 0},  {{-1, 0, 0}, 0}, {{0, 1, 0}, 1},
                       {{0, -1, 0}, 1}, {{0, 0, 1}, 2},  {{0, 0, -1}, 2}};

  for(const Axis &a : axes)
  {
    // Start well outside on the entering side, cross the whole box.
    const Vec3 centre{0.5, 0.5, 0.5};
    const Vec3 origin = centre - a.dir * 2.0;
    const std::vector<Visit> visits = walk_of(g, origin, a.dir, 4.0);

    REQUIRE(visits.size() == 4);
    REQUIRE_THAT(total_length(visits), WithinRel(1.0, 1e-14));

    // Only the travelled axis' index moves; the other two are pinned to the
    // row the segment lies in (index 2 of 4, since 0.5 is in [0.5, 0.75)).
    std::size_t first_i = 0, first_j = 0, first_k = 0;
    g.ijk(visits.front().voxel, first_i, first_j, first_k);
    for(const Visit &v : visits)
    {
      std::size_t i = 0, j = 0, k = 0;
      g.ijk(v.voxel, i, j, k);
      REQUIRE_THAT(v.length, WithinRel(0.25, 1e-14));
      if(a.axis != 0)
        REQUIRE(i == first_i);
      if(a.axis != 1)
        REQUIRE(j == first_j);
      if(a.axis != 2)
        REQUIRE(k == first_k);
    }
    // And it moved monotonically in the direction of travel.
    std::size_t last_i = 0, last_j = 0, last_k = 0;
    g.ijk(visits.back().voxel, last_i, last_j, last_k);
    const std::size_t firsts[3] = {first_i, first_j, first_k};
    const std::size_t lasts[3] = {last_i, last_j, last_k};
    const double d[3] = {a.dir.x, a.dir.y, a.dir.z};
    if(d[a.axis] > 0.0)
    {
      REQUIRE(firsts[a.axis] == 0);
      REQUIRE(lasts[a.axis] == 3);
    }
    else
    {
      REQUIRE(firsts[a.axis] == 3);
      REQUIRE(lasts[a.axis] == 0);
    }
  }
}

// ===========================================================================
// The degenerate and edge cases, one assertion each
// ===========================================================================

TEST_CASE("MeshGrid scores nothing for a zero-length segment", "[tally][mesh]")
{
  const MeshGrid g = unit_grid();
  REQUIRE(walk_of(g, {0.5, 0.5, 0.5}, {1, 0, 0}, 0.0).empty());
  REQUIRE(walk_of(g, {0.5, 0.5, 0.5}, {1, 0, 0}, -1.0).empty());
}

TEST_CASE("MeshGrid scores nothing for a segment entirely outside",
          "[tally][mesh]")
{
  const MeshGrid g = unit_grid();
  // Past the box along the direction of travel.
  REQUIRE(walk_of(g, {-5.0, 0.5, 0.5}, {-1, 0, 0}, 3.0).empty());
  // Alongside it, never entering.
  REQUIRE(walk_of(g, {-0.5, 2.0, 0.5}, {1, 0, 0}, 3.0).empty());
  // Too short to reach it.
  REQUIRE(walk_of(g, {-2.0, 0.5, 0.5}, {1, 0, 0}, 1.0).empty());
}

TEST_CASE("MeshGrid handles a segment that starts exactly on a face",
          "[tally][mesh]")
{
  const MeshGrid g = unit_grid();

  // On the OUTER face, heading in: the whole box is walked.
  const std::vector<Visit> in = walk_of(g, {0.0, 0.5, 0.5}, {1, 0, 0}, 1.0);
  REQUIRE(in.size() == 4);
  REQUIRE_THAT(total_length(in), WithinRel(1.0, 1e-15));
  std::size_t i = 0, j = 0, k = 0;
  g.ijk(in.front().voxel, i, j, k);
  REQUIRE(i == 0);

  // On the outer face, heading OUT: nothing is inside, so nothing is emitted.
  REQUIRE(walk_of(g, {0.0, 0.5, 0.5}, {-1, 0, 0}, 1.0).empty());

  // On an INTERIOR face, heading in the +x direction: the voxel entered is the
  // one the face opens onto, and the one behind is not touched.
  const std::vector<Visit> interior =
      walk_of(g, {0.25, 0.5, 0.5}, {1, 0, 0}, 0.25);
  REQUIRE(interior.size() == 1);
  g.ijk(interior.front().voxel, i, j, k);
  REQUIRE(i == 1);
  REQUIRE_THAT(interior.front().length, WithinRel(0.25, 1e-15));

  // The same face heading -x: the voxel BEHIND it, reached through a
  // zero-length visit to the voxel the coordinate nominally indexes.
  const std::vector<Visit> back =
      walk_of(g, {0.25, 0.5, 0.5}, {-1, 0, 0}, 0.25);
  REQUIRE_THAT(total_length(back), WithinRel(0.25, 1e-15));
  REQUIRE(back.back().length > 0.0);
  g.ijk(back.back().voxel, i, j, k);
  REQUIRE(i == 0);
}

TEST_CASE("MeshGrid handles a segment that ends exactly on a face",
          "[tally][mesh]")
{
  const MeshGrid g = unit_grid();
  // Ends on the outer face: the last voxel is the last one inside, and the
  // length is the full box crossing with nothing beyond it.
  const std::vector<Visit> v = walk_of(g, {0.5, 0.5, 0.5}, {1, 0, 0}, 0.5);
  REQUIRE(v.size() == 2);
  REQUIRE_THAT(total_length(v), WithinRel(0.5, 1e-15));
  std::size_t i = 0, j = 0, k = 0;
  g.ijk(v.back().voxel, i, j, k);
  REQUIRE(i == 3);

  // Ends exactly on an interior face: no phantom zero-length visit past it.
  const std::vector<Visit> w = walk_of(g, {0.1, 0.5, 0.5}, {1, 0, 0}, 0.15);
  REQUIRE(w.size() == 1);
  REQUIRE_THAT(total_length(w), WithinRel(0.15, 1e-15));
}

TEST_CASE("MeshGrid handles a segment running along a voxel boundary",
          "[tally][mesh]")
{
  const MeshGrid g = unit_grid();
  // y is exactly on the 0.5 face for the whole flight: the walk picks one
  // side (the upper, by the floor rule) and stays in it — it must not
  // double-score by visiting both.
  const std::vector<Visit> v = walk_of(g, {0.0, 0.5, 0.3}, {1, 0, 0}, 1.0);
  REQUIRE(v.size() == 4);
  REQUIRE_THAT(total_length(v), WithinRel(1.0, 1e-15));
  std::size_t i = 0, j = 0, k = 0;
  g.ijk(v.front().voxel, i, j, k);
  REQUIRE(j == 2);
  for(const Visit &visit : v)
  {
    std::size_t vi = 0, vj = 0, vk = 0;
    g.ijk(visit.voxel, vi, vj, vk);
    REQUIRE(vj == 2);
    REQUIRE(vk == 1);
  }
}

TEST_CASE("MeshGrid steps one axis at a time through an exact corner",
          "[tally][mesh]")
{
  const MeshGrid g = unit_grid();
  // The diagonal through the box hits the (0.25, 0.25, 0.25) corner and its
  // successors exactly. The walk must still be face-adjacent, which means an
  // intervening voxel per coincident boundary — emitted with length 0.
  const double s = 1.0 / std::sqrt(3.0);
  const std::vector<Visit> v = walk_of(g, {0, 0, 0}, {s, s, s}, std::sqrt(3.0));

  REQUIRE_THAT(total_length(v), WithinRel(std::sqrt(3.0), 1e-12));
  // Four voxels carry length (the diagonal ones), and the zero-length steps
  // between them are what keeps the sequence face-adjacent.
  int carrying = 0;
  for(const Visit &visit : v)
    if(visit.length > 0.0)
      ++carrying;
  REQUIRE(carrying == 4);
  REQUIRE(v.size() > 4);

  bool have_previous = false;
  std::size_t pi = 0, pj = 0, pk = 0;
  for(const Visit &visit : v)
  {
    std::size_t i = 0, j = 0, k = 0;
    g.ijk(visit.voxel, i, j, k);
    if(have_previous)
      REQUIRE((i != pi) + (j != pj) + (k != pk) == 1);
    pi = i;
    pj = j;
    pk = k;
    have_previous = true;
  }
}

TEST_CASE("MeshGrid clips a segment that starts inside and leaves",
          "[tally][mesh]")
{
  const MeshGrid g = unit_grid();
  const std::vector<Visit> v = walk_of(g, {0.6, 0.5, 0.5}, {1, 0, 0}, 5.0);
  REQUIRE(v.size() == 2); // 0.6 -> 0.75 -> 1.0, then out
  REQUIRE_THAT(total_length(v), WithinRel(0.4, 1e-14));
  std::size_t i = 0, j = 0, k = 0;
  g.ijk(v.back().voxel, i, j, k);
  REQUIRE(i == 3);
}

TEST_CASE("MeshGrid clips a segment that starts outside and enters",
          "[tally][mesh]")
{
  const MeshGrid g = unit_grid();
  // Enters at x = 0 after 2 cm of flight and stops at x = 0.4.
  const std::vector<Visit> v = walk_of(g, {-2.0, 0.5, 0.5}, {1, 0, 0}, 2.4);
  REQUIRE(v.size() == 2);
  REQUIRE_THAT(total_length(v), WithinRel(0.4, 1e-14));
  std::size_t i = 0, j = 0, k = 0;
  g.ijk(v.front().voxel, i, j, k);
  REQUIRE(i == 0);
  REQUIRE_THAT(v.front().length, WithinRel(0.25, 1e-14));
  REQUIRE_THAT(v.back().length, WithinRel(0.15, 1e-13));
}

TEST_CASE("MeshGrid clips a segment through a corner of the box",
          "[tally][mesh]")
{
  const MeshGrid g = unit_grid();
  // Aimed just inside the (1, 1, z) edge: it enters near one corner and
  // leaves almost at once, which is the case a slab test with the wrong
  // inequality reports as a miss.
  const Vec3 dir = Vec3{1.0, 1.0, 0.0}.normalised();
  const std::vector<Visit> v = walk_of(g, {0.0, 0.98, 0.5}, dir, 2.0);
  REQUIRE_FALSE(v.empty());
  const MeshSegmentClip c = g.clip({0.0, 0.98, 0.5}, dir, 2.0);
  REQUIRE(c.hit);
  REQUIRE_THAT(total_length(v), WithinRel(c.exit - c.enter, 1e-12));
  for(const Visit &visit : v)
    REQUIRE(visit.voxel < g.voxels());
}

TEST_CASE("MeshGrid emits one exact length for a segment inside one voxel",
          "[tally][mesh]")
{
  const MeshGrid g = unit_grid();
  // The un-clipped, un-crossed case is the one that is EXACT rather than
  // tight: nothing is subtracted, so the mesh's length is the loop's own `d`
  // bit for bit (G3-D2's payoff at its simplest).
  const std::vector<Visit> v =
      walk_of(g, {0.30, 0.30, 0.30}, Vec3{1, 2, 3}.normalised(), 0.05);
  REQUIRE(v.size() == 1);
  REQUIRE(v.front().length == 0.05);
}
