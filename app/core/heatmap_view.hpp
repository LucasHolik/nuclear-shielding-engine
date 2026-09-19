#pragma once

// HeatmapView (Phase 9 G6e, S10): the numbers and the colours a heatmap needs
// - and, since G6f (S12), the two flat vertex streams a renderer uploads them
// as. Still nothing drawn: the drawing is app/src/render's.
//
// WHAT THIS FILE IS FOR. G6f is what a user sees; this is what G6f is not
// allowed to work out for itself. A voxel's value becomes a NORMALISED POSITION
// here and a colour is looked up from ONE table here, so that the legend beside
// the picture and the picture itself cannot disagree about what a colour means
// - which is the one drift no test can catch cheaply once it is in two
// languages (E-D3, E-D4).
//
// THE SHADER DERIVES NOTHING. It reads a position in [0, 1] in the shared table
// and stops. The rejected alternative was raw values in the buffer with the
// normalisation in GLSL: it makes a scale change a uniform, and it puts the one
// rule the legend and the picture must agree about into two languages. Two
// consequences of doing it this way are wanted rather than tolerated - a scale
// change (linear/log, range) rebuilds the scalar stream and never re-reads the
// engine, and a camera gesture rebuilds nothing.
//
// COLOURS DO NOT REPLACE NUMBERS (G6-D7). No unit is invented here: the machine
// name is `sim::mesh_quantity`'s, quoted verbatim, and the human sentence is
// built from the invariants' own fields - the mode, the dose table's NAME and
// the mesh's species - the way the Results panel already names a fold. The
// history count, the uncertainty and the diagnostic's own name travel as data
// beside every value.
//
// FIVE THINGS MEAN "NOTHING TO SHOW" AND THEY ARE NOT THE SAME THING (E-D8, on
// G5c-D8's precedent). All five are answered here and none in a panel:
//   * no run, no mesh, or a compile that failed - unavailable;
//   * a plane request out of range - the existing unavailable slice;
//   * a run of no histories - `measured == false`, every voxel a dash, because
//     a mean of 0 with an R of 0 is a pair of numbers no history produced;
//   * an R of +inf - a REAL answer ("this estimate is untrustworthy"), kept and
//     labelled, never a colour that implies precision;
//   * under a LOG scale, a value of zero or below - a labelled UNDER-RANGE
//     colour, never an invented positive dose. Zero flux in an unvisited voxel
//     is a real measurement, and it has no place on a log axis.

#include "mesh_plane.hpp"
#include "results_view.hpp"
#include "run_snapshot.hpp"
#include "run_state.hpp"

#include "nse/core/vec3.hpp"
#include "nse/sim/scenario.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace nse::app
{

// --- the colour table, which is DATA (E-D4) ---------------------------------

// ONE TABLE, HANDED TO THE LEGEND, THE PICTURE AND ANY LATER PER-VOXEL READOUT
// ALIKE. A second table is the defect, not a feature. The species table in
// `track_view` was written to this rule before this file existed and says so in
// its own header.
//
// MONOTONICITY IS G6-D7's DEFINITION: monotone in NORMALISED POSITION and in
// LUMINANCE, never per RGB channel - no usable colormap is monotone per
// channel, and requiring it would leave only greyscale. Luminance is a fixed
// LINEAR combination of the channels, so interpolating RGB between two anchors
// interpolates the luminance between theirs: the table is monotone by
// construction rather than by luck, and the case checks the construction held.
inline constexpr std::size_t kHeatmapColorEntries = 256;

// Entry n is the colour at position n / (kHeatmapColorEntries - 1). The two
// ends are exact, which is what lets a legend label them without a special
// case.
std::span<const std::array<float, 3>> heatmap_color_table();

// The table entry NEAREST `position`, clamped into [0, 1]. Nearest rather than
// interpolated on purpose: this is the table the shader samples, so a legend
// swatch drawn from it is the colour the picture uses and not a colour beside
// it. A position that is not a number reads as 0 - a viewer that aborts
// mid-frame is an outage, a wrong colour is a finding.
std::array<float, 3> heatmap_color(float position);

// Rec.709 luminance, the quantity the monotonicity above is stated in.
float heatmap_luminance(const std::array<float, 3> &color);

// THE TWO COLOURS THAT ARE NOT ON THE RAMP, and must not be mistaken for a
// position on it: a voxel with no value to show, and a value below a log
// scale's floor. They are kept a stated distance away from every table entry,
// which is a case rather than an eye judgement.
std::array<float, 3> heatmap_no_value_color();
std::array<float, 3> heatmap_under_range_color();

// --- the scale rule (E-D3) --------------------------------------------------

enum class HeatmapScale
{
  linear,
  log,
};
const char *heatmap_scale_name(HeatmapScale scale);

// What a voxel becomes. `position` is meaningful only for `value`.
enum class HeatmapSampleKind
{
  value,
  // Nothing to show: no run measured it, or the number is not finite. A NaN
  // has no position on any ramp, and pretending otherwise is how a broken
  // number acquires a plausible colour.
  no_value,
  // A log scale's floor: zero or negative, which is a real measurement with no
  // place on a logarithmic axis (E-D8).
  under_range,
};

struct HeatmapSample
{
  HeatmapSampleKind kind = HeatmapSampleKind::no_value;
  float position = 0.0f;

  friend bool operator==(const HeatmapSample &,
                         const HeatmapSample &) = default;
};

// The two ends of the colour ramp, and how a value is placed between them.
struct HeatmapRange
{
  bool available = false;
  HeatmapScale scale = HeatmapScale::linear;
  double lo = 0.0, hi = 0.0;
  // lo == hi: every value in the picture is the same one. Drawn at the MIDDLE
  // of the ramp, because nothing in the picture is higher or lower than
  // anything else - and said out loud, because a constant map drawn at an
  // endpoint reads as "all maximum" or "all minimum".
  bool constant = false;
  std::string note;
};

// The range over the SHOWN voxels (E-R4): a selected voxel the sampler skipped
// can legitimately fall outside it, which the view model says rather than
// hides. Non-finite entries are ignored; under a log scale so are values at or
// below zero, and a picture with no positive value at all leaves the range
// unavailable with a note rather than inventing a floor.
HeatmapRange heatmap_auto_range(std::span<const double> values, bool measured,
                                HeatmapScale scale);

// A range the user typed. Refused - with a note, never a throw - when an
// endpoint is not finite, when the top is BELOW the bottom, or when a log
// scale's bottom is not above zero. Two ends that are the same number are
// ACCEPTED and marked `constant`, the same answer a constant picture gets from
// `heatmap_auto_range`: it is a degenerate range rather than an unusable one,
// and refusing it would make a user typing one number twice indistinguishable
// from a user typing nonsense.
HeatmapRange heatmap_manual_range(double lo, double hi, HeatmapScale scale);

// Where one value sits on it. `measured` is the run's own answer to "did any
// history produce this", carried per call rather than baked into the value.
HeatmapSample heatmap_sample(const HeatmapRange &range, double value,
                             bool measured);

// The value at a normalised position - the inverse of the above, for a legend's
// tick labels. Meaningless for an unavailable range, which returns 0.
double heatmap_value_at(const HeatmapRange &range, double position);

// One legend tick: where it sits on the ramp, what value it is, and the text.
struct HeatmapTick
{
  double value = 0.0;
  float position = 0.0f;
  std::string label;
};

// `count` evenly spaced ticks in POSITION, endpoints included, so the first and
// last are exactly the range's own two numbers. Fewer than two is two; an
// unavailable range has none.
std::vector<HeatmapTick> heatmap_ticks(const HeatmapRange &range,
                                       std::size_t count);

// --- what the number beside a voxel IS (E-D7) -------------------------------

// THE DIAGNOSTIC KEEPS ITS NAME, AS DATA. In mode A the number beside a voxel
// is that voxel's own relative error; in mode B it is the worst relative error
// among the BINS THAT CONTRIBUTED to the fold - a real error bar of a real
// quantity, but not a bound on the folded value's own error, because a
// spectrum's bins are correlated and the tally keeps no covariances. Which of
// the two it is cannot be a tooltip a panel writes: a panel prints the label it
// is handed and decides nothing.
enum class HeatmapErrorKind
{
  none,
  voxel_relative_error,
  worst_contributing_bin,
};
const char *heatmap_error_name(HeatmapErrorKind kind);

// --- what the map is OF (E-D9) ----------------------------------------------

// The core's ONE spelling of the four mesh species. The Tallies panel's
// `kMeshSpecies` is a widget's label table for an EDIT control and stays where
// it is; anything that NAMES a compiled run's mesh reads this.
const char *mesh_species_name(sim::MeshSpecies species);

// --- the derived view state -------------------------------------------------

// Which picture this is. Each has a case, and each is one of E-D8's five
// senses of empty or the one sense that is not empty at all.
enum class HeatmapPicture
{
  no_run,       // before the first Run, or after a compile that failed
  failed,       // the run threw
  no_mesh,      // the scenario asked for no mesh tally
  waiting,      // a mesh, and no readable slice in this frame yet
  out_of_range, // the requested plane does not exist
  unmeasured,   // a plane, and no history has merged into it
  empty,        // a display budget of zero: a picture of no voxels
  shown,
};
const char *heatmap_picture_name(HeatmapPicture picture);

// The ONE voxel the request named, as the view shows it - copied exactly by the
// publisher and independent of the sampled picture (C-D4).
struct HeatmapVoxelView
{
  bool available = false;
  std::size_t row = 0, col = 0;    // in-plane, the CSV's own (i, j) pair
  std::size_t i = 0, j = 0, k = 0; // in the grid
  core::Vec3 centre_cm{};          // the tally's own voxel centre
  Value value;
  Value relative_error;
  HeatmapErrorKind error_kind = HeatmapErrorKind::none;
  const char *error_label = "";
  // Where this voxel's own value sits on the ramp, which is not necessarily
  // where the CELL covering it sits.
  HeatmapSample sample;
  // Is it inside the drawn range at all? A sampled picture takes its extrema
  // from the SHOWN voxels, so a selected voxel the sampler skipped can be the
  // hottest thing in the plane and still sit off the top of the legend. A
  // legend that assumed containment would draw it at an endpoint and imply it
  // is the extreme.
  bool within_range = false;

  // WAS IT SHOWN, AND WHAT IS DRAWN OVER IT (E-D6). On a sampled picture the
  // cell covering this voxel shows a NEARBY voxel's value, so the drawn colour
  // and the picked value may legitimately differ. Both facts travel, and a
  // panel can say so; that is a labelled property of a reduced picture on
  // C-D3's own rule, not a defect to hide.
  bool shown = false;
  bool cell_available = false;
  std::size_t cell_row = 0, cell_col = 0; // indices into the SHOWN picture
  Value cell_value;
  HeatmapSample cell_sample;

  // MODE B ONLY, through the same builder the Results panel's spectra go
  // through (`make_spectrum_series`). Mode A holds no spectrum and says so in
  // words: the engine's `voxel_spectrum` throws for a response-weighted tally
  // by design, and that refusal is ANSWERED here rather than provoked.
  bool spectrum_available = false;
  std::string spectrum_note;
  SpectrumSeries spectrum;
};

// What a Heatmap panel draws, and what a quad's scalar stream is uploaded from.
struct HeatmapView
{
  // Is there a run to talk about at all? False before the first Run and after a
  // compile that failed - the same reading `TracksView::available` has one file
  // over. A run WITH no mesh is available and says so.
  bool available = false;
  HeatmapPicture picture = HeatmapPicture::no_run;
  std::string note; // one sentence, in the user's terms
  RunState state = RunState::idle;
  const char *state_name = "idle";
  // Did any history merge? False makes every value a dash rather than an
  // accumulator's zeros (E-D8).
  bool measured = false;

  // WHAT THE MAP IS OF, and no unit is invented (E-D9).
  std::string quantity;    // `sim::mesh_quantity`, verbatim
  std::string description; // the human sentence, from the invariants' fields
  sim::MeshSpecies species = sim::MeshSpecies::any;
  const char *species_name = "";
  bool energy_binned = false;
  std::size_t bins = 1;
  std::string dose_table; // empty: not folded

  // WHERE IT IS, AND IT IS THE PLANE THESE NUMBERS ARE OF. The plane's geometry
  // is the same value picking uses, so the quad and the click cannot be placed
  // by two different rules.
  //
  // IT IS THE FRAME'S PLANE AND NOT THE REQUEST'S, and the difference is the
  // whole of `pending` below. A frame is filled for the request that was
  // standing when the publisher last ran, and a plane control moves on the UI
  // thread - so for a frame or two the numbers in hand are the PREVIOUS plane's
  // (`run_snapshot.hpp` says so at `SnapshotRequest`: "a valid slice of the
  // wrong plane"). Naming the request here would place the previous plane's
  // values in the requested plane's rectangle and label the previous plane's
  // selected voxel with the requested plane's index, which is the picture of
  // nowhere `mesh_picture_geometry` refuses the pairing over. The slice carries
  // its own axis and index for exactly this reason, and this reads them.
  sim::MeshAxis axis = sim::MeshAxis::z;
  const char *axis_name = "z";
  std::size_t index = 0, planes = 0;
  MeshPlaneGeometry plane;
  MeshPictureGeometry cells;

  // WHAT THE UI HAS ASKED FOR. `pending` is true only when there IS a picture
  // and it is of another plane - the one or two frames after a plane control
  // moves. A frame with no readable slice is `waiting` or `out_of_range` above
  // and says so on its own; nothing is mislabelled there, because nothing is
  // drawn. A panel labels the plane it is showing and names the one asked for
  // (S12's own sentence); it does not have to work out that they differ.
  bool pending = false;
  sim::MeshAxis requested_axis = sim::MeshAxis::z;
  const char *requested_axis_name = "z";
  std::size_t requested_index = 0;

  // HOW MUCH OF IT (C-D3). `sampled` true means the extrema below are the
  // SHOWN voxels' and never the plane's, and a narrow feature between two
  // sampled rows is not in the picture at all.
  std::size_t rows = 0, cols = 0;
  std::size_t shown_rows = 0, shown_cols = 0;
  bool sampled = false;
  std::size_t shown_voxels = 0, plane_voxels = 0;
  std::size_t budget = 0;

  HeatmapRange range;
  // Row-major [shown_row * shown_cols + shown_col], the slice snapshot's own
  // order - which is `sim::write_mesh_slice_csv`'s i-outer order. THIS is the
  // scalar stream a texture is uploaded from; the shader looks each position up
  // in `heatmap_color_table()` and does nothing else.
  std::vector<HeatmapSample> samples;

  HeatmapVoxelView selected;
};

// The picture's controls, which are DISPLAY and never travel to the publisher.
//
// DELIBERATELY NOT IN `SnapshotRequest` (C-D1). That struct is what the UI asks
// the FILL for - a plane, a budget, a voxel - and every field of it costs a
// re-read of the tally inside the merge critical section. A scale change reads
// no tally at all: it rebuilds the scalar stream from numbers already copied,
// which is exactly what E-D3 requires. Putting it in the request would send a
// display-only control across a thread boundary for nothing.
struct HeatmapDisplay
{
  HeatmapScale scale = HeatmapScale::linear;
  bool auto_range = true;
  double manual_lo = 0.0, manual_hi = 1.0;

  // OPACITY AND VISIBILITY ARE A UNIFORM AND A DRAW DECISION, NEVER BUFFER
  // CONTENTS (Phase 9 F-D3). They are here beside the scale because neither
  // reads a tally either, and hiding the slice is a CONTROL rather than a tab:
  // a user who wants the shells clear must not have to leave the panel that
  // says what they are looking at.
  bool visible = true;
  float opacity = 0.75f;
};

// Build it from the four things a result picture is made of - the run's state,
// what its numbers MEAN, the frame that carries them, and what the UI asked for
// - plus the display controls above, which the other two view models have no
// equivalent of because a spectrum's axes are the tally's own.
HeatmapView heatmap_view(RunState state, const RunInvariants *invariants,
                         const RunSnapshot *frame,
                         const SnapshotRequest &request,
                         const HeatmapDisplay &display);

// --- the picture as vertex data (Phase 9 F-D1, S12) -------------------------
//
// THE PICTURE IS VERTEX DATA AND THE ONLY TEXTURE IS THE COLOUR TABLE, and
// that is a decision about `GL_MAX_TEXTURE_SIZE` rather than about taste
// (F-R3). `choose_mesh_display` documents and implements a 1 x 4,000,000 plane
// coming back as ONE ROW of sampled columns, so `shown_cols` can be 65,536 with
// `shown_rows` 1 - and a `shown_cols` x `shown_rows` texture would then exceed
// the limit on every driver this project runs on, which is a failure exactly
// where the display budget has just done its job. A vertex ARRAY has no such
// limit: its only bound is the pair of GL size conversions the renderer already
// states for its two existing buffers.
//
// TWO STREAMS, BECAUSE THEY MOVE FOR DIFFERENT REASONS (F-D2). POSITIONS move
// with the plane, the cell grid and the render mapping; SCALARS move with the
// values and the scale. A camera gesture, a fade, an opacity change and a
// progress-only callback move NEITHER, and a live run re-uploads the scalars
// alone - which is E-D3's requirement expressed as a buffer rather than as a
// promise. The two upload keys below are what make that a counted fact.
//
// A SAMPLED PICTURE IS A GRID OF CELLS AT ITS VOXELS' TRUE POSITIONS (E-D5), so
// this walks `MeshPictureGeometry`'s own spans and places nothing itself: the
// renderer receives corners, and the one rule that says where a voxel is stays
// in mesh_plane.hpp.

// Which of `HeatmapSampleKind`'s three answers a vertex carries, as its OWN
// attribute. NEVER a sentinel position: "no value" and "under range" are not
// points on the ramp - the two off-ramp colours exist precisely so they are not
// - and two meanings in one float is how one of them acquires a plausible
// colour (F-D1).
float heatmap_sample_kind_attribute(HeatmapSampleKind kind);

// The scalar stream's vertex. Two floats, asserted below, so the vector is
// handed to `glBufferData` whole.
struct HeatmapScalarVertex
{
  float position = 0.0f; // on the ramp, meaningful only for `value`
  float kind = 0.0f;     // `heatmap_sample_kind_attribute`
};
static_assert(sizeof(HeatmapScalarVertex) == 2 * sizeof(float),
              "the scalar vertex is uploaded as a flat float array");

// Six vertices per cell - two triangles, the corners in the plane's own row and
// column order. `GL_TRIANGLES` rather than a strip for `build_track_segments`'s
// reason one file over: a strip joins cells that must not be joined, and a
// degenerate-vertex strip is a shape whose correctness is an argument.
inline constexpr std::size_t kHeatmapVerticesPerCell = 6;

struct HeatmapPositions
{
  std::vector<std::array<float, 3>> vertices; // render units, 6 per cell
  std::size_t cells = 0;
  // False when a cell corner could not be represented under the mapping. The
  // WHOLE buffer is then cleared, never the representable prefix - B-D3's rule,
  // which `set_cylinders` and `build_track_segments` already keep.
  bool valid = true;
  std::string message;
};

struct HeatmapScalars
{
  std::vector<HeatmapScalarVertex> vertices; // 6 per cell
  std::size_t cells = 0;
  bool valid = true;
  std::string message;
};

// Build them from the view as it stands. An unavailable picture builds an EMPTY
// buffer rather than none at all, which is what CLEARS the last run's slice
// after a New, an Open or a plane that does not exist.
HeatmapPositions build_heatmap_positions(const HeatmapView &view,
                                         const RenderMapping &mapping);
HeatmapScalars build_heatmap_scalars(const HeatmapView &view);

// What the picture costs to draw, from the view alone - the same arithmetic the
// builders do, said once so the panel and the buffers cannot disagree. NAMED
// DISPLAY COST, never conflated with the mesh's own footprint, which is the
// ENGINE's reservation and is on the Tallies and Run panels (D-D6's rule).
struct HeatmapDisplayCost
{
  std::size_t cells = 0;
  std::size_t vertices = 0;
  std::size_t staging_bytes = 0; // both streams, staged on the CPU
  std::size_t gpu_bytes = 0;     // both streams, in GL buffers
};
HeatmapDisplayCost heatmap_display_cost(const HeatmapView &view);

// --- what a frame may DRAW (F-R9, G6-D2) ------------------------------------

// The same three-clause draw-time fence `visible_tracks` keeps, and the heatmap
// is the one overlay it had not been applied to: a working preview suppresses
// overlays (pending edits must never relocate a recorded result), a frame whose
// run is not the selected scene's belongs to another picture, and no run at all
// draws nothing. False builds an EMPTY buffer, which is what clears the last
// run's dose slice rather than leaving it floating inside the geometry being
// edited.
bool heatmap_visible(const SceneSelection &selection, const RunSnapshot *frame);

// --- and what a click may SELECT (the G6f review, corrected by the next) -----

// THE PICTURE A CLICK WAS AIMED AT, which is the one that was DRAWN and not the
// one in hand while the click is answered. Those are two different values, for
// exactly the reason the camera POSE is two different values (F-D6, E-R10): the
// image a user clicks on was rendered at the END of the previous frame, and
// `controller.poll()` swaps the newest snapshot in at the START of this one -
// so a callback landing in between leaves main holding a plane that has never
// been on screen. main already keeps the pose the click was aimed at; it keeps
// this beside it, because a ray is an answer only when both halves are the
// picture the user pointed at.
struct HeatmapAim
{
  // WAS THERE ANYTHING TO AIM AT? The draw's own three clauses: this frame may
  // draw the picture at all (F-R9), the user has not hidden it (F-D3), and it
  // HAS cells - a plane whose slice has not been read into a frame yet has a
  // perfectly good rectangle in space and draws nothing at all, so a click
  // through it would move the selection with an empty viewport to aim at.
  bool drawn = false;
  // WHICH PLANE, carrying its own axis and index. `pick_mesh_voxel` is answered
  // against exactly this value, so the rectangle a ray is tested against is the
  // rectangle whose picture the user clicked on.
  MeshPlaneGeometry plane;
};

// Taken from the view that was drawn, beside the draw it describes - never
// re-derived at the click, which is the drift this value exists to stop.
HeatmapAim heatmap_aim(const HeatmapView &view, const HeatmapDisplay &display,
                       bool shown);

// AND WHETHER A CLICK ON IT MAY BE RECORDED AT ALL. A pick is answered against
// the plane that was on SCREEN and recorded against the plane the REQUEST
// names, so it counts only while those two index the SAME grid axes. That is
// G6c's own rule one seam further on: `row` and `col` index (y, z) on x and
// (x, y) on z, and `fill_selected_voxel` reads the pair with the axis of the
// slice it is FILLING - the requested one. For as long as the two differ, which
// during a LIVE run is until the next publisher callback and on the committed
// cask is tens of seconds, a click would have recorded a voxel the user never
// pointed at, in a plane they were not looking at: the one combination C-D1
// exists to make unreachable. Answered as a MISS, because a click that cannot
// be recorded where it was aimed changes nothing (F-D6's own rule for the other
// six misses).
//
// THE INDEX MAY DIFFER FREELY, and that half is deliberate: every plane of one
// stack indexes the same two grid axes, which is what lets a crosshair hold
// still while a user steps through them (`set_mesh_axis`'s rule).
bool heatmap_pickable(const HeatmapAim &aim, sim::MeshAxis requested_axis);

// --- the two upload keys (F-D2, F-R11) --------------------------------------
//
// VALUE COMPARISONS, WHICH IS `CylinderUploadKey`'s SHAPE AND NOT
// `TrackUploadKey`'s. A frame carries no generation of its own that answers
// "the numbers moved": `RunController::refreshes()` counts the finished-run
// re-fills and not the publisher's takes, `poll()`'s `take()` swaps a pointer
// while `refresh_frame()` re-fills the same object IN PLACE - so neither the
// pointer nor that counter is the key. Comparing the streams' inputs needs no
// new controller surface, and its per-frame cost is bounded by the very ceiling
// the Heatmap panel asks for (F-R1).

class HeatmapPositionKey
{
public:
  bool update(std::uint64_t run_id, bool visible,
              const MeshPlaneGeometry &plane, const MeshPictureGeometry &cells,
              const RenderMapping &mapping);

private:
  bool initial_ = true;
  std::uint64_t run_id_ = 0;
  bool visible_ = false;
  MeshPlaneGeometry plane_;
  MeshPictureGeometry cells_;
  RenderMapping mapping_;
};

class HeatmapScalarKey
{
public:
  bool update(std::uint64_t run_id, bool visible,
              std::span<const HeatmapSample> samples);

private:
  bool initial_ = true;
  std::uint64_t run_id_ = 0;
  bool visible_ = false;
  std::vector<HeatmapSample> samples_;
};

} // namespace nse::app
