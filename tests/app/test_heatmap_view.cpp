// HeatmapView (Phase 9 G6e S10), driven with no window, no GL and - for the
// colour and scale halves - no run at all.
//
// WHAT IS PINNED HERE:
//
//   * THE COLOUR TABLE IS ONE TABLE with exact endpoints and a luminance that
//     rises all the way. Monotonicity is G6-D7's definition - normalised
//     position and LUMINANCE, never per RGB channel - so the case also asserts
//     that a channel DOES fall somewhere, which is what makes the definition
//     the right one rather than a weaker version of a stronger claim;
//   * THE TWO OFF-RAMP COLOURS ARE NOT ON THE RAMP, by a measured distance
//     rather than an eye judgement: a "no value" grey sitting on the ramp would
//     read as a measurement;
//   * THE SCALE RULE ANSWERS EVERY DEGENERATE INPUT (E-D8): all-zero, constant,
//     extreme, non-finite, unmeasured, a log scale's zero and a range nothing
//     can be placed on. None of them is a throw and none of them invents a
//     positive dose;
//   * THE FIVE EMPTINESSES ARE FIVE SENTENCES, each with its own picture state;
//   * A FRAME THAT IS BEHIND THE CONTROLS NAMES THE PLANE ITS NUMBERS ARE OF
//     and carries the requested one beside it, rather than labelling one
//     plane's values with another plane's index;
//   * THE DIAGNOSTIC KEEPS ITS NAME AS DATA (E-D7) - mode A's own relative
//     error and mode B's worst contributing bin are different numbers with
//     different meanings, and which one a panel is holding cannot be a tooltip
//     it writes;
//   * THE SELECTED VOXEL IS EXACT AND MAY DIFFER FROM THE CELL DRAWN OVER IT
//     (E-D6, E-R4), including the case where it falls outside the range the
//     SHOWN voxels set - the one a legend gets wrong by assuming containment;
//   * AND MODE B'S SPECTRUM GOES THROUGH THE SAME BUILDER the Results panel's
//     spectra go through, so the staircase and the +inf error-bar rule are one
//     definition.

#include "heatmap_view.hpp"

#include "app_run_fixture.hpp"

#include "nse/sim/report.hpp"
#include "nse/tally/mesh_tally.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using nse::app::fill_snapshot;
using nse::app::heatmap_auto_range;
using nse::app::heatmap_color;
using nse::app::heatmap_color_table;
using nse::app::heatmap_luminance;
using nse::app::heatmap_manual_range;
using nse::app::heatmap_no_value_color;
using nse::app::heatmap_sample;
using nse::app::heatmap_ticks;
using nse::app::heatmap_under_range_color;
using nse::app::heatmap_value_at;
using nse::app::heatmap_view;
using nse::app::HeatmapDisplay;
using nse::app::HeatmapErrorKind;
using nse::app::HeatmapPicture;
using nse::app::HeatmapRange;
using nse::app::HeatmapSampleKind;
using nse::app::HeatmapScale;
using nse::app::HeatmapView;
using nse::app::kHeatmapColorEntries;
using nse::app::read_invariants;
using nse::app::RunInvariants;
using nse::app::RunSnapshot;
using nse::app::RunState;
using nse::app::SnapshotRequest;
using nse::sim::MeshAxis;

namespace
{

constexpr double kInfinity = std::numeric_limits<double>::infinity();

// A run of the committed cask with whatever mesh the caller wants, snapshotted
// from its finished tallies - the shape test_run_snapshot.cpp uses, because
// `fill_snapshot` is written for the observer's parameters and does not care
// that the run is over.
struct HeatmapRun
{
  std::unique_ptr<nse::sim::RunSetup> setup;
  RunInvariants invariants;
  RunSnapshot snapshot;
  nse::app::MeshFillWorkspace work;
  nse::sim::RunProgress progress;
};

HeatmapRun run_with(const nse::sim::Scenario &scenario,
                    const SnapshotRequest &request)
{
  HeatmapRun out;
  out.setup = nse_test_app::compile_cask(scenario);
  const nse::sim::RunResult result =
      nse::sim::make_simulation(*out.setup).run(scenario.histories);
  out.invariants = read_invariants(*out.setup, scenario.histories, 1024);
  out.progress.histories_done = result.histories;
  out.progress.histories_requested = scenario.histories;
  out.progress.seconds = result.seconds;
  fill_snapshot(out.snapshot, out.invariants, out.progress,
                out.setup->tallies().view(), request, out.work);
  return out;
}

double distance(const std::array<float, 3> &a, const std::array<float, 3> &b)
{
  return std::sqrt(static_cast<double>((a[0] - b[0]) * (a[0] - b[0]) +
                                       (a[1] - b[1]) * (a[1] - b[1]) +
                                       (a[2] - b[2]) * (a[2] - b[2])));
}

} // namespace

TEST_CASE("heatmap: one colour table, exact ends, luminance all the way up",
          "[app][heatmap]")
{
  const std::span<const std::array<float, 3>> table = heatmap_color_table();
  REQUIRE(table.size() == kHeatmapColorEntries);

  // THE ENDS ARE EXACT, which is what lets a legend label them without a
  // special case, and the lookup is CLAMPED rather than wrapped.
  CHECK(heatmap_color(0.0f) == table.front());
  CHECK(heatmap_color(1.0f) == table.back());
  CHECK(heatmap_color(-4.0f) == table.front());
  CHECK(heatmap_color(9.0f) == table.back());
  CHECK(heatmap_color(std::numeric_limits<float>::quiet_NaN()) ==
        table.front());

  // MONOTONE IN LUMINANCE, STRICTLY, from one end to the other.
  float previous = -1.0f;
  bool channel_falls = false;
  for(std::size_t n = 0; n < table.size(); ++n)
  {
    const float luminance = heatmap_luminance(table[n]);
    CHECK(luminance > previous);
    previous = luminance;
    if(n > 0)
      for(std::size_t channel = 0; channel < 3; ++channel)
        if(table[n][channel] < table[n - 1][channel])
          channel_falls = true;
  }
  // AND NOT MONOTONE PER CHANNEL - asserted rather than merely permitted,
  // because a table that happened to be monotone per channel would be a
  // greyscale ramp and the definition in G6-D7 would be untested.
  CHECK(channel_falls);
  CHECK(heatmap_luminance(table.front()) < 0.05f);
  CHECK(heatmap_luminance(table.back()) > 0.90f);

  // THE TWO OFF-RAMP COLOURS SIT OFF THE RAMP. Measured on this tree: the "no
  // value" grey is 0.175 from the nearest entry and the under-range blue 0.337,
  // so 0.15 is a floor with room rather than a number fitted to the answer.
  double nearest_no_value = 1e9, nearest_under = 1e9;
  for(const std::array<float, 3> &entry : table)
  {
    nearest_no_value =
        std::min(nearest_no_value, distance(heatmap_no_value_color(), entry));
    nearest_under =
        std::min(nearest_under, distance(heatmap_under_range_color(), entry));
  }
  CHECK(nearest_no_value > 0.15);
  CHECK(nearest_under > 0.15);
  CHECK(distance(heatmap_no_value_color(), heatmap_under_range_color()) > 0.15);
}

TEST_CASE("heatmap: the scale places a value and answers every degenerate one",
          "[app][heatmap]")
{
  const std::vector<double> values{1.0, 10.0, 100.0};
  const HeatmapRange linear =
      heatmap_auto_range(values, true, HeatmapScale::linear);
  REQUIRE(linear.available);
  CHECK(linear.lo == 1.0);
  CHECK(linear.hi == 100.0);
  CHECK_FALSE(linear.constant);
  // THE ENDS ARE EXACTLY 0 AND 1, so the legend's ends are the picture's.
  CHECK(heatmap_sample(linear, 1.0, true).position == 0.0f);
  CHECK(heatmap_sample(linear, 100.0, true).position == 1.0f);
  CHECK(heatmap_sample(linear, 50.5, true).position == Catch::Approx(0.5f));
  // CLAMPED OUTSIDE, which is the point of a manual range: everything above it
  // saturates rather than falling off the table.
  CHECK(heatmap_sample(linear, 1e6, true).position == 1.0f);
  CHECK(heatmap_sample(linear, -5.0, true).position == 0.0f);

  const HeatmapRange log = heatmap_auto_range(values, true, HeatmapScale::log);
  REQUIRE(log.available);
  CHECK(heatmap_sample(log, 1.0, true).position == 0.0f);
  CHECK(heatmap_sample(log, 100.0, true).position == 1.0f);
  CHECK(heatmap_sample(log, 10.0, true).position == Catch::Approx(0.5f));

  // A LOG SCALE'S ZERO IS AN UNDER-RANGE VALUE AND NEVER AN INVENTED POSITIVE
  // DOSE (E-D8). Zero flux in an unvisited voxel is a real measurement.
  CHECK(heatmap_sample(log, 0.0, true).kind == HeatmapSampleKind::under_range);
  CHECK(heatmap_sample(log, -1.0, true).kind == HeatmapSampleKind::under_range);
  // Under a LINEAR scale the same zero is an ordinary value.
  CHECK(heatmap_sample(linear, 0.0, true).kind == HeatmapSampleKind::value);

  // FOUR WAYS TO HAVE NO POSITION AT ALL.
  CHECK(heatmap_sample(linear, 1.0, false).kind == HeatmapSampleKind::no_value);
  CHECK(heatmap_sample(linear, std::numeric_limits<double>::quiet_NaN(), true)
            .kind == HeatmapSampleKind::no_value);
  CHECK(heatmap_sample(linear, kInfinity, true).kind ==
        HeatmapSampleKind::no_value);
  CHECK(heatmap_sample(HeatmapRange{}, 1.0, true).kind ==
        HeatmapSampleKind::no_value);

  // A CONSTANT PLANE IS DRAWN AT THE MIDDLE OF THE RAMP and says so, because an
  // endpoint would read as "all maximum".
  const std::vector<double> flat{4.0, 4.0, 4.0};
  const HeatmapRange constant =
      heatmap_auto_range(flat, true, HeatmapScale::linear);
  REQUIRE(constant.available);
  CHECK(constant.constant);
  CHECK_FALSE(constant.note.empty());
  CHECK(heatmap_sample(constant, 4.0, true).position == 0.5f);

  // AN ALL-ZERO PLANE IS CONSTANT UNDER A LINEAR SCALE AND HAS NO LOG RANGE AT
  // ALL - two different answers to the same array, both with a note.
  const std::vector<double> zeros{0.0, 0.0};
  CHECK(heatmap_auto_range(zeros, true, HeatmapScale::linear).constant);
  const HeatmapRange no_log =
      heatmap_auto_range(zeros, true, HeatmapScale::log);
  CHECK_FALSE(no_log.available);
  CHECK_FALSE(no_log.note.empty());

  // NON-FINITE ENTRIES ARE IGNORED BY THE RANGE rather than poisoning it, and a
  // run of no histories has no range whatever the numbers say.
  const std::vector<double> mixed{
      2.0, kInfinity, std::numeric_limits<double>::quiet_NaN(), 8.0};
  const HeatmapRange skipped =
      heatmap_auto_range(mixed, true, HeatmapScale::linear);
  REQUIRE(skipped.available);
  CHECK(skipped.lo == 2.0);
  CHECK(skipped.hi == 8.0);
  CHECK_FALSE(
      heatmap_auto_range(values, false, HeatmapScale::linear).available);
  CHECK_FALSE(heatmap_auto_range({}, true, HeatmapScale::linear).available);

  // EXTREME RANGES ARE PLACED RATHER THAN OVERFLOWED.
  const HeatmapRange huge = heatmap_auto_range(
      std::vector<double>{1e-300, 1e300}, true, HeatmapScale::log);
  REQUIRE(huge.available);
  CHECK(heatmap_sample(huge, 1.0, true).position == Catch::Approx(0.5f));

  // A TYPED RANGE IS REFUSED WITH A NOTE, never thrown and never silently
  // swapped end for end.
  CHECK_FALSE(heatmap_manual_range(1.0, 0.0, HeatmapScale::linear).available);
  CHECK_FALSE(heatmap_manual_range(0.0, 1.0, HeatmapScale::log).available);
  CHECK_FALSE(
      heatmap_manual_range(kInfinity, 1.0, HeatmapScale::linear).available);
  CHECK(heatmap_manual_range(2.0, 2.0, HeatmapScale::linear).constant);
  const HeatmapRange typed =
      heatmap_manual_range(0.0, 4.0, HeatmapScale::linear);
  REQUIRE(typed.available);
  CHECK(heatmap_sample(typed, 1.0, true).position == Catch::Approx(0.25f));

  CHECK(nse::app::heatmap_scale_name(HeatmapScale::linear) ==
        std::string("linear"));
  CHECK(nse::app::heatmap_scale_name(HeatmapScale::log) ==
        std::string("logarithmic"));
}

TEST_CASE("heatmap: the legend's ticks are the range's own numbers",
          "[app][heatmap]")
{
  const HeatmapRange linear =
      heatmap_manual_range(2.0, 6.0, HeatmapScale::linear);
  const std::vector<nse::app::HeatmapTick> ticks = heatmap_ticks(linear, 5);
  REQUIRE(ticks.size() == 5);
  CHECK(ticks.front().position == 0.0f);
  CHECK(ticks.back().position == 1.0f);
  // EXACTLY the range's ends, not a round trip through the scale: a top label
  // one ulp above the maximum is a legend that disagrees with its picture.
  CHECK(ticks.front().value == linear.lo);
  CHECK(ticks.back().value == linear.hi);
  CHECK(ticks[2].value == Catch::Approx(4.0));
  for(const nse::app::HeatmapTick &tick : ticks)
    CHECK_FALSE(tick.label.empty());

  const HeatmapRange log = heatmap_manual_range(1.0, 1000.0, HeatmapScale::log);
  const std::vector<nse::app::HeatmapTick> decades = heatmap_ticks(log, 4);
  REQUIRE(decades.size() == 4);
  CHECK(decades[1].value == Catch::Approx(10.0));
  CHECK(decades[2].value == Catch::Approx(100.0));
  CHECK(heatmap_value_at(log, 0.5) == Catch::Approx(std::sqrt(1000.0)));

  // Fewer than two ticks is two; a constant range is ONE, because a ladder of
  // five copies of one number looks like a scale and is not one; an unavailable
  // range has none.
  CHECK(heatmap_ticks(linear, 0).size() == 2);
  CHECK(heatmap_ticks(heatmap_manual_range(3.0, 3.0, HeatmapScale::linear), 5)
            .size() == 1);
  CHECK(heatmap_ticks(HeatmapRange{}, 5).empty());
  CHECK(heatmap_value_at(HeatmapRange{}, 0.5) == 0.0);
}

TEST_CASE("heatmap: five emptinesses are five sentences", "[app][heatmap]")
{
  const SnapshotRequest request;
  const HeatmapDisplay display;

  // 1. NO RUN.
  const HeatmapView none =
      heatmap_view(RunState::idle, nullptr, nullptr, request, display);
  CHECK_FALSE(none.available);
  CHECK(none.picture == HeatmapPicture::no_run);
  CHECK_FALSE(none.note.empty());

  // A run that THREW is labelled failed, with no picture claimed for it.
  const HeatmapView failed =
      heatmap_view(RunState::failed, nullptr, nullptr, request, display);
  CHECK(failed.picture == HeatmapPicture::failed);

  // 2. NO MESH - the scenario asked for none, which is not the same as a mesh
  // with nothing in it.
  nse::sim::Scenario off = nse_test_app::cask_scenario(4);
  off.tallies.mesh.enabled = false;
  const HeatmapRun no_mesh = run_with(off, request);
  const HeatmapView without =
      heatmap_view(RunState::finished, &no_mesh.invariants, &no_mesh.snapshot,
                   request, display);
  CHECK(without.available);
  CHECK(without.picture == HeatmapPicture::no_mesh);

  // 3. A PLANE THAT DOES NOT EXIST.
  SnapshotRequest far_away;
  far_away.mesh_axis = MeshAxis::z;
  far_away.mesh_index = 4000;
  const HeatmapRun run = run_with(nse_test_app::cask_scenario(4), far_away);
  const HeatmapView beyond = heatmap_view(RunState::finished, &run.invariants,
                                          &run.snapshot, far_away, display);
  CHECK(beyond.picture == HeatmapPicture::out_of_range);
  CHECK(beyond.planes == run.invariants.mesh_nz);

  // 4. A RUN OF NO HISTORIES - every voxel a dash, because a mean of zero with
  // an R of zero is a pair of numbers no history produced.
  HeatmapRun empty_run = run_with(nse_test_app::cask_scenario(4), request);
  empty_run.progress.histories_done = 0;
  fill_snapshot(empty_run.snapshot, empty_run.invariants, empty_run.progress,
                empty_run.setup->tallies().view(), request, empty_run.work);
  const HeatmapView unmeasured =
      heatmap_view(RunState::finished, &empty_run.invariants,
                   &empty_run.snapshot, request, display);
  CHECK(unmeasured.picture == HeatmapPicture::unmeasured);
  CHECK_FALSE(unmeasured.measured);
  CHECK_FALSE(unmeasured.range.available);
  for(const nse::app::HeatmapSample &sample : unmeasured.samples)
    CHECK(sample.kind == HeatmapSampleKind::no_value);

  // 5. A DISPLAY BUDGET OF ZERO - an empty picture, with the plane and the
  // selected voxel still there.
  SnapshotRequest nothing;
  nothing.max_display_voxels = 0;
  nothing.voxel = {true, 1, 1};
  const HeatmapRun budgeted = run_with(nse_test_app::cask_scenario(4), nothing);
  const HeatmapView drawn_nothing =
      heatmap_view(RunState::finished, &budgeted.invariants, &budgeted.snapshot,
                   nothing, display);
  CHECK(drawn_nothing.picture == HeatmapPicture::empty);
  CHECK(drawn_nothing.shown_voxels == 0);
  CHECK(drawn_nothing.samples.empty());
  CHECK(drawn_nothing.plane.available);
  CHECK(drawn_nothing.selected.available);

  // EACH PICTURE HAS A NAME a panel and a headless report can print.
  CHECK(nse::app::heatmap_picture_name(HeatmapPicture::no_run) ==
        std::string("no run"));
  CHECK(nse::app::heatmap_picture_name(HeatmapPicture::no_mesh) ==
        std::string("no mesh"));
  CHECK(nse::app::heatmap_picture_name(HeatmapPicture::out_of_range) ==
        std::string("out of range"));
  CHECK(nse::app::heatmap_picture_name(HeatmapPicture::unmeasured) ==
        std::string("unmeasured"));
  CHECK(nse::app::heatmap_picture_name(HeatmapPicture::shown) ==
        std::string("shown"));
}

TEST_CASE("heatmap: a frame of another plane is named, not mislabelled",
          "[app][heatmap]")
{
  // THE FRAME IS FILLED FOR THE REQUEST THAT WAS STANDING AT THE PUBLISHER'S
  // LAST CALLBACK, and a plane control moves on the UI thread - so for a frame
  // or two the numbers in hand are the PREVIOUS plane's. They are still a real
  // picture of a real plane and stay on screen (S12's own rule), so what the
  // view must not do is put them in the REQUESTED plane's rectangle or label
  // them with its index.
  SnapshotRequest filled;
  filled.mesh_axis = MeshAxis::z;
  filled.mesh_index = 0;
  filled.voxel = {true, 5, 6};
  const HeatmapRun run = run_with(nse_test_app::cask_scenario(8), filled);

  SnapshotRequest moved = filled;
  moved.mesh_index = 4;
  const HeatmapView view = heatmap_view(RunState::finished, &run.invariants,
                                        &run.snapshot, moved, HeatmapDisplay{});

  // THE PICTURE IS THE FRAME'S PLANE AND SAYS SO, with the plane on its way
  // named beside it rather than in place of it.
  CHECK(view.pending);
  CHECK(view.index == 0);
  CHECK(view.requested_index == 4);
  CHECK(view.note.find("you asked for") != std::string::npos);

  // AND IT IS PLACED WHERE ITS OWN NUMBERS ARE. Built against the requested
  // plane instead, the geometry and the slice describe different planes,
  // `mesh_picture_geometry` refuses the pairing - and a picture with no cells
  // to draw it in was reported as `shown` with nothing saying why.
  REQUIRE(view.plane.available);
  CHECK(view.plane.index == 0);
  REQUIRE(view.cells.available);
  CHECK(view.cells.rows.size() == view.shown_rows);
  CHECK(view.cells.cols.size() == view.shown_cols);

  // THE SELECTED VOXEL BELONGS TO THE PLANE THE VIEW NAMES, which is the same
  // sentence one level down: it is the frame's, so its label must be too.
  const nse::tally::MeshTally *mesh = run.setup->tallies().mesh();
  REQUIRE(mesh != nullptr);
  REQUIRE(view.selected.available);
  CHECK(view.selected.k == 0);
  CHECK(view.selected.centre_cm.z == mesh->grid().voxel_centre(5, 6, 0).z);

  // A FRAME THAT HAS CAUGHT UP IS NOT PENDING, and nothing else about it moves.
  const HeatmapView current =
      heatmap_view(RunState::finished, &run.invariants, &run.snapshot, filled,
                   HeatmapDisplay{});
  CHECK_FALSE(current.pending);
  CHECK(current.index == 0);
  CHECK(current.requested_index == 0);
  CHECK(current.note == view.note.substr(0, current.note.size()));
}

TEST_CASE("heatmap: the legend names what the engine names and no unit",
          "[app][heatmap]")
{
  SnapshotRequest request;
  request.mesh_axis = MeshAxis::z;
  request.mesh_index = 3;
  const nse::sim::Scenario scenario = nse_test_app::cask_scenario(4);
  const HeatmapRun run = run_with(scenario, request);
  const HeatmapView view =
      heatmap_view(RunState::finished, &run.invariants, &run.snapshot, request,
                   HeatmapDisplay{});

  // THE MACHINE NAME IS THE ENGINE'S, VERBATIM - the same string the summary
  // CSV carries, so a screenshot and a file agree.
  CHECK(view.quantity == nse::sim::mesh_quantity(*run.setup));
  // AND THE HUMAN SENTENCE IS BUILT FROM THE INVARIANTS' OWN FIELDS. No unit is
  // invented: the TABLE is named, the way the Results panel names a fold.
  CHECK(view.species == scenario.tallies.mesh.species);
  CHECK(view.species_name == std::string("photon"));
  CHECK(view.dose_table == scenario.tallies.mesh.dose_table);
  CHECK(view.description.find("photon") != std::string::npos);
  CHECK(view.description.find("response weighted") != std::string::npos);
  CHECK(view.description.find(scenario.tallies.mesh.dose_table) !=
        std::string::npos);
  CHECK_FALSE(view.energy_binned);
  // THE CORE'S OWN FOUR SPECIES NAMES, which a legend reads instead of the
  // Tallies panel's widget table.
  CHECK(nse::app::mesh_species_name(nse::sim::MeshSpecies::any) ==
        std::string("any species"));
  CHECK(nse::app::mesh_species_name(nse::sim::MeshSpecies::neutron) ==
        std::string("neutron"));
  CHECK(nse::app::mesh_species_name(nse::sim::MeshSpecies::electron) ==
        std::string("electron (and positron)"));

  // WHERE IT IS: the plane geometry a click is answered against is the same
  // value the picture is placed with.
  CHECK(view.axis == MeshAxis::z);
  CHECK(view.axis_name == std::string("z"));
  CHECK(view.index == 3);
  CHECK(view.planes == run.invariants.mesh_nz);
  REQUIRE(view.plane.available);
  CHECK(view.plane.index == 3);
  REQUIRE(view.cells.available);
  CHECK(view.cells.rows.size() == view.shown_rows);
  CHECK(view.cells.cols.size() == view.shown_cols);
}

TEST_CASE("heatmap: the drawn stream is the slice's own values",
          "[app][heatmap]")
{
  SnapshotRequest request;
  request.mesh_axis = MeshAxis::x;
  request.mesh_index = 2;
  const HeatmapRun run = run_with(nse_test_app::cask_scenario(8), request);
  const HeatmapView view =
      heatmap_view(RunState::finished, &run.invariants, &run.snapshot, request,
                   HeatmapDisplay{});
  REQUIRE(view.picture == HeatmapPicture::shown);
  REQUIRE(view.range.available);

  const nse::app::MeshSliceSnapshot &slice = run.snapshot.mesh;
  REQUIRE(view.samples.size() == slice.value.size());
  CHECK(view.rows == slice.rows);
  CHECK(view.shown_rows == slice.shown_rows);
  CHECK(view.plane_voxels == slice.rows * slice.cols);
  CHECK_FALSE(view.sampled);

  // EVERY DRAWN POSITION IS THAT VOXEL'S OWN VALUE PLACED ON THE RANGE - no
  // averaging, no re-derivation, and the same rule the legend's ticks invert.
  for(std::size_t at = 0; at < view.samples.size(); ++at)
    CHECK(view.samples[at] ==
          heatmap_sample(view.range, slice.value[at], view.measured));
  // The range is the SHOWN voxels' own extrema.
  const auto [lo, hi] =
      std::minmax_element(slice.value.begin(), slice.value.end());
  CHECK(view.range.lo == *lo);
  CHECK(view.range.hi == *hi);

  // A SCALE CHANGE REBUILDS THE STREAM AND READS NO TALLY (E-D3): the same
  // frame, a different display, different positions.
  HeatmapDisplay logarithmic;
  logarithmic.scale = HeatmapScale::log;
  const HeatmapView on_log = heatmap_view(RunState::finished, &run.invariants,
                                          &run.snapshot, request, logarithmic);
  CHECK(on_log.range.scale == HeatmapScale::log);
  CHECK(on_log.samples.size() == view.samples.size());
}

TEST_CASE(
    "heatmap: the selected voxel is exact and keeps its diagnostic's name",
    "[app][heatmap]")
{
  SnapshotRequest request;
  request.mesh_axis = MeshAxis::z;
  request.mesh_index = 4;
  request.voxel = {true, 5, 6};
  const HeatmapRun run = run_with(nse_test_app::cask_scenario(8), request);
  const HeatmapView view =
      heatmap_view(RunState::finished, &run.invariants, &run.snapshot, request,
                   HeatmapDisplay{});
  REQUIRE(view.selected.available);
  CHECK(view.selected.row == 5);
  CHECK(view.selected.col == 6);

  // THE TALLY'S OWN NUMBER, not the picture's: exactly what the mesh holds for
  // that voxel, which is what `write_mesh_slice_csv` would print for it.
  const nse::tally::MeshTally *mesh = run.setup->tallies().mesh();
  REQUIRE(mesh != nullptr);
  const std::size_t voxel = mesh->grid().index(5, 6, 4);
  CHECK(view.selected.value.value == mesh->voxel_flux(voxel));
  CHECK(view.selected.value.measured);
  CHECK(view.selected.relative_error.value ==
        mesh->voxel_relative_error(voxel));
  const nse::core::Vec3 centre = mesh->grid().voxel_centre(voxel);
  CHECK(view.selected.centre_cm.x == centre.x);
  CHECK(view.selected.centre_cm.z == centre.z);

  // MODE A's NUMBER IS THE VOXEL'S OWN RELATIVE ERROR, and the name travels as
  // data rather than as a tooltip a panel writes.
  CHECK(view.selected.error_kind == HeatmapErrorKind::voxel_relative_error);
  CHECK(view.selected.error_label == std::string("relative error"));
  CHECK_FALSE(view.selected.spectrum_available);
  CHECK_FALSE(view.selected.spectrum_note.empty());

  // UNSAMPLED: the voxel IS in the picture, and the cell drawn over it is its
  // own.
  CHECK(view.selected.shown);
  REQUIRE(view.selected.cell_available);
  CHECK(view.selected.cell_value.value == view.selected.value.value);
  CHECK(view.selected.within_range);
}

TEST_CASE("heatmap: a sampled picture draws a neighbour and selects the voxel",
          "[app][heatmap]")
{
  // A budget of four over the committed 8x8 plane shows rows and columns 0 and
  // 7, so voxel (5, 6) is one the sampler did NOT show - and the gate's own
  // sentence is that selecting it still answers with IT.
  SnapshotRequest request;
  request.mesh_axis = MeshAxis::z;
  request.mesh_index = 4;
  request.max_display_voxels = 4;
  request.voxel = {true, 5, 6};
  const HeatmapRun run = run_with(nse_test_app::cask_scenario(8), request);
  const HeatmapView view =
      heatmap_view(RunState::finished, &run.invariants, &run.snapshot, request,
                   HeatmapDisplay{});
  REQUIRE(view.sampled);
  REQUIRE(view.shown_voxels == 4);
  CHECK(view.plane_voxels == 64);
  CHECK(view.note.find("sampled") != std::string::npos);

  REQUIRE(view.selected.available);
  const nse::tally::MeshTally *mesh = run.setup->tallies().mesh();
  REQUIRE(mesh != nullptr);
  // EXACT, whatever the sampler showed.
  CHECK(view.selected.value.value ==
        mesh->voxel_flux(mesh->grid().index(5, 6, 4)));
  CHECK_FALSE(view.selected.shown);
  // AND THE CELL DRAWN OVER IT IS A DIFFERENT VOXEL'S, which is a labelled
  // property of a reduced picture rather than a defect to hide.
  REQUIRE(view.selected.cell_available);
  CHECK(view.selected.cell_row == 1);
  CHECK(view.selected.cell_col == 1);
  const std::size_t at =
      view.selected.cell_row * view.shown_cols + view.selected.cell_col;
  CHECK(view.selected.cell_value.value == run.snapshot.mesh.value[at]);
  CHECK(view.selected.cell_value.value != view.selected.value.value);

  // THE RANGE IS THE SHOWN VOXELS' AND THE SELECTION CAN FALL OUTSIDE IT. That
  // is the containment a legend gets wrong by assuming; the view carries the
  // answer either way.
  const bool inside = view.selected.value.value >= view.range.lo &&
                      view.selected.value.value <= view.range.hi;
  CHECK(view.selected.within_range == inside);
}

TEST_CASE(
    "heatmap: mode B carries a per-bin spectrum and the worst bin's error",
    "[app][heatmap]")
{
  nse::sim::Scenario scenario = nse_test_app::cask_scenario(8);
  scenario.tallies.mesh.mode = nse::tally::MeshMode::EnergyBinned;
  SnapshotRequest request;
  request.mesh_axis = MeshAxis::z;
  request.mesh_index = 4;
  request.voxel = {true, 3, 3};
  const HeatmapRun run = run_with(scenario, request);
  const HeatmapView view =
      heatmap_view(RunState::finished, &run.invariants, &run.snapshot, request,
                   HeatmapDisplay{});
  CHECK(view.energy_binned);
  CHECK(view.bins == run.invariants.mesh_bins);
  CHECK(view.description.find("energy binned") != std::string::npos);

  REQUIRE(view.selected.available);
  // THE NUMBER BESIDE A MODE-B VOXEL IS THE WORST CONTRIBUTING BIN'S and is
  // NAMED as one: it is a real error bar of a real quantity, and not a bound on
  // the folded value's own error.
  CHECK(view.selected.error_kind == HeatmapErrorKind::worst_contributing_bin);
  CHECK(view.selected.error_label ==
        std::string("worst contributing bin's relative error"));

  // THE SPECTRUM GOES THROUGH THE ONE BUILDER, so it is a staircase over the
  // mesh's own edges with the zero-length bar for a non-finite R.
  REQUIRE(view.selected.spectrum_available);
  const nse::app::SpectrumSeries &series = view.selected.spectrum;
  CHECK(series.edges_MeV == run.invariants.mesh_edges_MeV);
  CHECK(series.flux == run.snapshot.mesh.selected.spectrum);
  CHECK(series.relative_error ==
        run.snapshot.mesh.selected.spectrum_relative_error);
  CHECK(series.stair_flux.size() == series.flux.size() + 1);
  CHECK(series.centre_MeV.size() == series.flux.size());
  for(std::size_t bin = 0; bin < series.flux.size(); ++bin)
  {
    CHECK(series.centre_MeV[bin] > series.edges_MeV[bin]);
    CHECK(series.centre_MeV[bin] < series.edges_MeV[bin + 1]);
    if(!std::isfinite(series.relative_error[bin]))
      CHECK(series.flux_error[bin] == 0.0);
    else
      CHECK(series.flux_error[bin] ==
            Catch::Approx(series.flux[bin] * series.relative_error[bin]));
  }
}

TEST_CASE(
    "heatmap: a mode-B picture draws the values the mesh slice CSV writes",
    "[app][heatmap][mesh][committed]")
{
  // THE IDENTITY G6e HANDED TO THE PANEL THAT SHOWS IT (G6f's test list). Mode
  // A's version of this lives one file over, against the SNAPSHOT; this one is
  // mode B's, at the VIEW, and it compares against `sim::write_mesh_slice_csv`
  // - the engine's own writer - rather than against a re-derivation. The fold,
  // its order, its edges and its worst-contributing rule are then pinned to the
  // file a user exports beside the picture, so a voxel clicked in the app and a
  // row read in the CSV cannot be different numbers under one name.
  nse::sim::Scenario scenario = nse_test_app::cask_scenario(16);
  scenario.tallies.mesh.mode = nse::tally::MeshMode::EnergyBinned;
  scenario.tallies.mesh.nx = 5;
  scenario.tallies.mesh.ny = 4;
  scenario.tallies.mesh.nz = 3;

  const MeshAxis axis = GENERATE(MeshAxis::x, MeshAxis::y, MeshAxis::z);
  SnapshotRequest request;
  request.mesh_axis = axis;
  request.mesh_index = 1;
  request.voxel = {true, 2, 1};
  const HeatmapRun run = run_with(scenario, request);
  const HeatmapView view =
      heatmap_view(RunState::finished, &run.invariants, &run.snapshot, request,
                   HeatmapDisplay{});
  REQUIRE(view.picture == HeatmapPicture::shown);
  REQUIRE(view.energy_binned);
  REQUIRE(view.cells.available);

  // The writer's own rows, keyed by the `i,j` columns - which ARE the in-plane
  // indices the view names a voxel by.
  std::ostringstream csv;
  nse::sim::write_mesh_slice_csv(csv, *run.setup, axis, request.mesh_index);
  std::map<std::pair<std::size_t, std::size_t>, std::vector<double>> rows;
  {
    std::istringstream in(csv.str());
    std::string line;
    REQUIRE(std::getline(in, line)); // the header
    while(std::getline(in, line))
    {
      std::vector<std::string> fields;
      std::string field;
      std::istringstream row(line);
      while(std::getline(row, field, ','))
        fields.push_back(field);
      REQUIRE(fields.size() == 9);
      rows[{std::stoull(fields[0]), std::stoull(fields[1])}] = {
          std::stod(fields[4]), std::stod(fields[5]), std::stod(fields[6]),
          std::stod(fields[7]), std::stod(fields[8])};
    }
  }
  REQUIRE(rows.size() == view.rows * view.cols);

  // EVERY DRAWN CELL IS A ROW OF THAT FILE, and the sample drawn over it is
  // that row's own value placed by the scale rule the legend inverts.
  double total = 0.0;
  for(std::size_t a = 0; a < view.shown_rows; ++a)
    for(std::size_t b = 0; b < view.shown_cols; ++b)
    {
      const auto found =
          rows.find({view.cells.rows[a].index, view.cells.cols[b].index});
      REQUIRE(found != rows.end());
      const double value = found->second[3];
      total += value;
      CHECK(view.samples[a * view.shown_cols + b] ==
            heatmap_sample(view.range, value, view.measured));
    }
  // NOT A PLANE OF ZEROS: an identity over an untouched plane would hold for
  // any arithmetic at all.
  CHECK(total > 0.0);

  // AND THE SELECTED VOXEL IS THE SAME FILE'S ROW - its centre, its folded
  // value and the diagnostic beside it.
  const auto selected = rows.find({2, 1});
  REQUIRE(selected != rows.end());
  REQUIRE(view.selected.available);
  CHECK(view.selected.centre_cm.x == selected->second[0]);
  CHECK(view.selected.centre_cm.y == selected->second[1]);
  CHECK(view.selected.centre_cm.z == selected->second[2]);
  CHECK(view.selected.value.value == selected->second[3]);
  CHECK(view.selected.relative_error.value == selected->second[4]);
  CHECK(view.selected.error_kind == HeatmapErrorKind::worst_contributing_bin);
}
