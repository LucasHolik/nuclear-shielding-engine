#include "heatmap_view.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace nse::app
{
namespace
{

// THE RAMP'S ANCHORS, and the properties they were chosen for. Near-black to
// pale yellow through purple, magenta and orange - the shape a shielding map is
// read in, where the eye follows brightness and the hue only says roughly where
// on the ramp it is. Luminance rises at every anchor, which is the whole of
// G6-D7's monotonicity requirement, and because luminance is a fixed LINEAR
// combination of the channels, linear interpolation between two anchors
// interpolates the luminance between theirs. The table is therefore monotone by
// construction; the case checks the construction held rather than trusting the
// numbers.
struct ColorAnchor
{
  float position;
  std::array<float, 3> color;
};
constexpr ColorAnchor kAnchors[] = {
    {0.00f, {0.00f, 0.00f, 0.02f}}, {0.25f, {0.28f, 0.07f, 0.38f}},
    {0.50f, {0.68f, 0.18f, 0.36f}}, {0.75f, {0.96f, 0.49f, 0.09f}},
    {1.00f, {0.99f, 0.99f, 0.75f}},
};

std::array<float, 3> lerp(const std::array<float, 3> &a,
                          const std::array<float, 3> &b, float t)
{
  return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t,
          a[2] + (b[2] - a[2]) * t};
}

std::vector<std::array<float, 3>> build_table()
{
  std::vector<std::array<float, 3>> table(kHeatmapColorEntries);
  const float last = static_cast<float>(kHeatmapColorEntries - 1);
  for(std::size_t n = 0; n < kHeatmapColorEntries; ++n)
  {
    const float p = static_cast<float>(n) / last;
    // THE ENDS ARE THE ANCHORS THEMSELVES, exactly: a legend labelling its two
    // ends must not be a rounding away from the colour the picture draws there.
    if(n == 0)
    {
      table[n] = kAnchors[0].color;
      continue;
    }
    if(n + 1 == kHeatmapColorEntries)
    {
      table[n] = kAnchors[std::size(kAnchors) - 1].color;
      continue;
    }
    std::size_t segment = 0;
    while(segment + 2 < std::size(kAnchors) &&
          p > kAnchors[segment + 1].position)
      ++segment;
    const ColorAnchor &a = kAnchors[segment];
    const ColorAnchor &b = kAnchors[segment + 1];
    table[n] =
        lerp(a.color, b.color, (p - a.position) / (b.position - a.position));
  }
  return table;
}

// The two off-ramp colours (E-D8). Kept a stated distance from every table
// entry, which is a case rather than an eye judgement: a "no value" grey that
// happened to sit on the ramp would read as a measurement.
constexpr std::array<float, 3> kNoValueColor{0.22f, 0.22f, 0.24f};
constexpr std::array<float, 3> kUnderRangeColor{0.20f, 0.35f, 0.55f};

double log_position(double value, double lo, double hi)
{
  const double span = std::log10(hi) - std::log10(lo);
  if(!(span > 0.0) || !std::isfinite(span))
    return 0.0;
  return (std::log10(value) - std::log10(lo)) / span;
}

} // namespace

std::span<const std::array<float, 3>> heatmap_color_table()
{
  static const std::vector<std::array<float, 3>> table = build_table();
  return {table.data(), table.size()};
}

std::array<float, 3> heatmap_color(float position)
{
  const std::span<const std::array<float, 3>> table = heatmap_color_table();
  // A POSITION THAT IS NOT A NUMBER READS AS ZERO. No caller in this app can
  // produce one - `HeatmapSample` only carries a position for the `value` kind,
  // and that one is clamped - and a viewer that aborted mid-frame over it would
  // be an outage where a wrong colour is a finding.
  if(!std::isfinite(position) || position <= 0.0f)
    return table.front();
  if(position >= 1.0f)
    return table.back();
  const long index = std::lround(static_cast<double>(position) *
                                 static_cast<double>(table.size() - 1));
  return table[static_cast<std::size_t>(index)];
}

float heatmap_luminance(const std::array<float, 3> &color)
{
  return 0.2126f * color[0] + 0.7152f * color[1] + 0.0722f * color[2];
}

std::array<float, 3> heatmap_no_value_color() { return kNoValueColor; }
std::array<float, 3> heatmap_under_range_color() { return kUnderRangeColor; }

const char *heatmap_scale_name(HeatmapScale scale)
{
  return scale == HeatmapScale::log ? "logarithmic" : "linear";
}

HeatmapRange heatmap_auto_range(std::span<const double> values, bool measured,
                                HeatmapScale scale)
{
  HeatmapRange range;
  range.scale = scale;
  if(!measured)
  {
    range.note = "no history has merged into this picture yet, so there is "
                 "nothing to scale a colour against";
    return range;
  }
  bool any = false;
  double lo = 0.0, hi = 0.0;
  for(double value : values)
  {
    if(!std::isfinite(value))
      continue;
    // UNDER A LOG SCALE, ZERO AND BELOW ARE NOT IN THE RANGE. They are real
    // measurements - an unvisited voxel scores exactly zero - and they are
    // drawn as an under-range colour rather than being given an invented
    // positive value (E-D8).
    if(scale == HeatmapScale::log && !(value > 0.0))
      continue;
    lo = any ? std::min(lo, value) : value;
    hi = any ? std::max(hi, value) : value;
    any = true;
  }
  if(!any)
  {
    range.note = scale == HeatmapScale::log
                     ? "no voxel in this picture has a positive value, and a "
                       "logarithmic scale has no place for zero or below"
                     : "no voxel in this picture has a finite value";
    return range;
  }
  range.available = true;
  range.lo = lo;
  range.hi = hi;
  range.constant = lo == hi;
  if(range.constant)
    range.note = "every voxel in this picture has the same value, so the "
                 "colour says nothing about where a voxel sits in it";
  return range;
}

HeatmapRange heatmap_manual_range(double lo, double hi, HeatmapScale scale)
{
  HeatmapRange range;
  range.scale = scale;
  range.lo = lo;
  range.hi = hi;
  if(!std::isfinite(lo) || !std::isfinite(hi))
  {
    range.available = false;
    range.note = "range unavailable: an endpoint is not a number";
    return range;
  }
  if(scale == HeatmapScale::log && !(lo > 0.0))
  {
    range.available = false;
    range.note = "range unavailable: a logarithmic scale's bottom must be "
                 "above zero";
    return range;
  }
  if(hi < lo)
  {
    range.available = false;
    range.note = "range unavailable: the top of the range is below its bottom";
    return range;
  }
  range.available = true;
  range.constant = lo == hi;
  if(range.constant)
    range.note = "the range's two ends are the same number, so the colour says "
                 "nothing about where a voxel sits in it";
  return range;
}

HeatmapSample heatmap_sample(const HeatmapRange &range, double value,
                             bool measured)
{
  HeatmapSample sample;
  if(!measured || !range.available || !std::isfinite(value))
    return sample; // no_value: there is no position to give it
  if(range.scale == HeatmapScale::log && !(value > 0.0))
  {
    sample.kind = HeatmapSampleKind::under_range;
    return sample;
  }
  sample.kind = HeatmapSampleKind::value;
  if(range.constant)
  {
    // THE MIDDLE OF THE RAMP, because nothing in the picture is higher or lower
    // than anything else. An endpoint would read as "all maximum".
    sample.position = 0.5f;
    return sample;
  }
  const double at = range.scale == HeatmapScale::log
                        ? log_position(value, range.lo, range.hi)
                        : (value - range.lo) / (range.hi - range.lo);
  if(!std::isfinite(at))
  {
    sample.kind = HeatmapSampleKind::no_value;
    return sample;
  }
  // CLAMPED, AND THE CLAMP IS THE POINT OF A MANUAL RANGE: a user narrowing the
  // range to see structure at the bottom is asking for everything above it to
  // saturate.
  sample.position = static_cast<float>(std::clamp(at, 0.0, 1.0));
  return sample;
}

double heatmap_value_at(const HeatmapRange &range, double position)
{
  if(!range.available)
    return 0.0;
  if(range.constant)
    return range.lo;
  const double t =
      std::clamp(std::isfinite(position) ? position : 0.0, 0.0, 1.0);
  if(range.scale != HeatmapScale::log)
    return range.lo + t * (range.hi - range.lo);
  const double lo = std::log10(range.lo);
  return std::pow(10.0, lo + t * (std::log10(range.hi) - lo));
}

std::vector<HeatmapTick> heatmap_ticks(const HeatmapRange &range,
                                       std::size_t count)
{
  std::vector<HeatmapTick> ticks;
  if(!range.available)
    return ticks;
  if(range.constant)
  {
    // ONE TICK, because a constant range has one value and a ladder of five
    // copies of it is a legend that looks like a scale and is not one.
    ticks.push_back({range.lo, 0.5f, format_value({range.lo, true}, 3)});
    return ticks;
  }
  const std::size_t n = std::max<std::size_t>(count, 2);
  ticks.reserve(n);
  for(std::size_t a = 0; a < n; ++a)
  {
    const double t = static_cast<double>(a) / static_cast<double>(n - 1);
    // THE ENDS ARE THE RANGE'S OWN TWO NUMBERS EXACTLY, not a round trip
    // through the scale: a legend whose top label is the maximum plus an ulp is
    // a legend that disagrees with the table beside it.
    const double value = a == 0       ? range.lo
                         : a + 1 == n ? range.hi
                                      : heatmap_value_at(range, t);
    ticks.push_back(
        {value, static_cast<float>(t), format_value({value, true}, 3)});
  }
  return ticks;
}

const char *heatmap_error_name(HeatmapErrorKind kind)
{
  switch(kind)
  {
  case HeatmapErrorKind::voxel_relative_error:
    return "relative error";
  case HeatmapErrorKind::worst_contributing_bin:
    return "worst contributing bin's relative error";
  case HeatmapErrorKind::none:
    break;
  }
  return "";
}

const char *mesh_species_name(sim::MeshSpecies species)
{
  switch(species)
  {
  case sim::MeshSpecies::photon:
    return "photon";
  case sim::MeshSpecies::neutron:
    return "neutron";
  case sim::MeshSpecies::electron:
    return "electron (and positron)";
  case sim::MeshSpecies::any:
    break;
  }
  return "any species";
}

const char *heatmap_picture_name(HeatmapPicture picture)
{
  switch(picture)
  {
  case HeatmapPicture::no_run:
    return "no run";
  case HeatmapPicture::failed:
    return "failed";
  case HeatmapPicture::no_mesh:
    return "no mesh";
  case HeatmapPicture::waiting:
    return "waiting";
  case HeatmapPicture::out_of_range:
    return "out of range";
  case HeatmapPicture::unmeasured:
    return "unmeasured";
  case HeatmapPicture::empty:
    return "empty";
  case HeatmapPicture::shown:
    break;
  }
  return "shown";
}

namespace
{

// THE HUMAN SENTENCE, FROM THE INVARIANTS' OWN FIELDS (E-D9). No unit is
// invented: `mesh_quantity` is the machine name and travels verbatim beside
// this, and the Results panel's "folded with %s" is the precedent for naming
// the TABLE rather than a unit nobody stored.
std::string describe_mesh(const RunInvariants &invariants)
{
  std::string text = mesh_species_name(invariants.mesh_species);
  text += invariants.mesh_energy_binned
              ? ", energy binned (one accumulator per voxel per bin)"
              : ", response weighted (one accumulator per voxel)";
  if(!invariants.mesh_dose_table.empty())
  {
    text += ", folded with the ";
    text += invariants.mesh_dose_table;
    text += " table";
  }
  return text;
}

void fill_selected(HeatmapVoxelView &into, const RunInvariants &invariants,
                   const MeshSliceSnapshot &slice, const HeatmapRange &range,
                   bool measured)
{
  const MeshVoxelSnapshot &voxel = slice.selected;
  if(!voxel.available)
    return;
  into.available = true;
  into.row = voxel.row;
  into.col = voxel.col;
  into.i = voxel.i;
  into.j = voxel.j;
  into.k = voxel.k;
  into.centre_cm = {voxel.x_cm, voxel.y_cm, voxel.z_cm};
  into.value = {voxel.value, measured};
  into.relative_error = {voxel.relative_error, measured};
  // WHICH NUMBER IT IS, AS DATA (E-D7). In mode B the number beside a voxel is
  // the worst relative error among the bins that CONTRIBUTED to the fold, which
  // is not a bound on the folded value's own error; in mode A it is the voxel's
  // own.
  into.error_kind = invariants.mesh_energy_binned
                        ? HeatmapErrorKind::worst_contributing_bin
                        : HeatmapErrorKind::voxel_relative_error;
  into.error_label = heatmap_error_name(into.error_kind);
  into.sample = heatmap_sample(range, voxel.value, measured);
  into.within_range = range.available && std::isfinite(voxel.value) &&
                      voxel.value >= range.lo && voxel.value <= range.hi;

  // WAS IT SHOWN, AND WHAT IS DRAWN OVER IT (E-D6). The sampler may have
  // skipped it; the cell covering it then shows a NEARBY voxel's value, and
  // both facts travel so a panel can say so.
  const std::size_t cell_row = nearest_shown(slice.row_index, voxel.row);
  const std::size_t cell_col = nearest_shown(slice.col_index, voxel.col);
  if(cell_row < slice.row_index.size() && cell_col < slice.col_index.size())
  {
    into.cell_available = true;
    into.cell_row = cell_row;
    into.cell_col = cell_col;
    into.shown = slice.row_index[cell_row] == voxel.row &&
                 slice.col_index[cell_col] == voxel.col;
    const std::size_t at = cell_row * slice.shown_cols + cell_col;
    if(at < slice.value.size())
    {
      into.cell_value = {slice.value[at], measured};
      into.cell_sample = heatmap_sample(range, slice.value[at], measured);
    }
  }

  into.spectrum_available = voxel.spectrum_available;
  into.spectrum_note = voxel.spectrum_note;
  if(voxel.spectrum_available)
    // THROUGH THE ONE BUILDER the Results panel's spectra go through, so the
    // staircase, the bin centre and the +inf error-bar rule are said once.
    into.spectrum =
        make_spectrum_series(invariants.mesh_edges_MeV, voxel.spectrum,
                             voxel.spectrum_relative_error);
}

} // namespace

HeatmapView heatmap_view(RunState state, const RunInvariants *invariants,
                         const RunSnapshot *frame,
                         const SnapshotRequest &request,
                         const HeatmapDisplay &display)
{
  HeatmapView view;
  view.state = state;
  view.state_name = run_state_name(state);
  // THE REQUEST'S PLANE UNTIL A FRAME NAMES ANOTHER. With no frame to read
  // there is nothing else it could be, and the plane a panel labels before the
  // first callback is the one the controls are standing on.
  view.axis = request.mesh_axis;
  view.axis_name = mesh_axis_name(request.mesh_axis);
  view.index = request.mesh_index;
  view.requested_axis = request.mesh_axis;
  view.requested_axis_name = view.axis_name;
  view.requested_index = request.mesh_index;
  view.budget = request.max_display_voxels;
  view.range.scale = display.scale;

  if(state == RunState::failed)
  {
    view.picture = HeatmapPicture::failed;
    view.note = "The run failed, so there is no heatmap to show.";
    return view;
  }
  if(invariants == nullptr || frame == nullptr)
  {
    view.note = "No run yet - press Run to fill a mesh.";
    return view;
  }

  view.available = true;
  view.measured = frame->progress.histories_done > 0;
  if(!invariants->has_mesh)
  {
    view.picture = HeatmapPicture::no_mesh;
    view.note = "This scenario has no mesh tally - switch one on in the "
                "Tallies panel and run again.";
    return view;
  }

  view.quantity = invariants->mesh_quantity;
  view.description = describe_mesh(*invariants);
  view.species = invariants->mesh_species;
  view.species_name = mesh_species_name(invariants->mesh_species);
  view.energy_binned = invariants->mesh_energy_binned;
  view.bins = invariants->mesh_bins;
  view.dose_table = invariants->mesh_dose_table;
  view.planes = mesh_planes(*invariants, request.mesh_axis);

  const MeshSliceSnapshot &slice = frame->mesh;
  if(!slice.available)
  {
    view.plane =
        mesh_plane_geometry(*invariants, request.mesh_axis, request.mesh_index);
    // TWO REASONS A SLICE IS NOT THERE, AND THEY ARE DIFFERENT SENTENCES
    // (E-D8): a plane that does not exist, and a plane that has not been filled
    // into this frame yet (a master mid-fold is not always readable, and the
    // fill answers that with an unavailable slice rather than throwing).
    const bool out_of_range =
        view.planes == 0 || request.mesh_index >= view.planes;
    view.picture =
        out_of_range ? HeatmapPicture::out_of_range : HeatmapPicture::waiting;
    view.note = out_of_range
                    ? "This mesh has no such plane along the selected axis."
                    : "The mesh has not been read into a frame yet.";
    return view;
  }

  // THE PLANE THESE NUMBERS ARE OF, WHICH IS THE FRAME'S AND NOT THE REQUEST'S.
  // The publisher fills for the request standing at its last callback and a
  // plane control moves on the UI thread, so for a frame or two the slice in
  // hand is the PREVIOUS plane's - the "valid slice of the wrong plane"
  // `SnapshotRequest` names. Its values, its extents and its selected voxel are
  // all that plane's, so everything derived from them below is named for it and
  // placed in its rectangle; the plane still on its way is carried beside them.
  // Reading the request here instead would paint one plane's values inside
  // another's box and label one plane's voxel with the other's index, which is
  // exactly the pairing `mesh_picture_geometry` refuses.
  view.pending =
      slice.axis != request.mesh_axis || slice.index != request.mesh_index;
  view.axis = slice.axis;
  view.axis_name = mesh_axis_name(slice.axis);
  view.index = slice.index;
  view.planes = mesh_planes(*invariants, slice.axis);
  view.plane = mesh_plane_geometry(*invariants, slice.axis, slice.index);

  view.rows = slice.rows;
  view.cols = slice.cols;
  view.shown_rows = slice.shown_rows;
  view.shown_cols = slice.shown_cols;
  view.sampled = slice.sampled;
  view.shown_voxels = slice.shown_rows * slice.shown_cols;
  view.plane_voxels = slice.rows * slice.cols;
  view.cells = mesh_picture_geometry(view.plane, slice);

  view.range =
      display.auto_range
          ? heatmap_auto_range(slice.value, view.measured, display.scale)
          : heatmap_manual_range(display.manual_lo, display.manual_hi,
                                 display.scale);

  view.samples.assign(slice.value.size(), HeatmapSample{});
  for(std::size_t at = 0; at < slice.value.size(); ++at)
    view.samples[at] =
        heatmap_sample(view.range, slice.value[at], view.measured);

  fill_selected(view.selected, *invariants, slice, view.range, view.measured);

  if(view.shown_voxels == 0)
  {
    view.picture = HeatmapPicture::empty;
    view.note = "The display budget is zero, so this picture shows no voxels. "
                "The plane and the selected voxel are still there.";
  }
  else if(!view.measured)
  {
    view.picture = HeatmapPicture::unmeasured;
    view.note = "No history has merged yet - every voxel reads as a mean of "
                "zero with no spread, which is not a measurement of zero.";
  }
  else
  {
    view.picture = HeatmapPicture::shown;
    view.note = view.sampled
                    ? "This is a sampled picture: each cell is an actual "
                      "voxel's value, and a feature between two sampled voxels "
                      "is not in it at all."
                    : "Every voxel of this plane is shown.";
  }
  // AND THE SECOND SENTENCE WHEN THE FRAME IS BEHIND THE CONTROLS, added rather
  // than replacing the first: what is on screen is still a real picture of a
  // real plane, and the only thing wrong with it is that it is not the one just
  // asked for. A panel prints this; it does not work out that the two differ.
  //
  // IT STATES WHERE THE REQUESTED PLANE IS NOT, AND PROMISES NOTHING. "It
  // arrives with the next frame" would be a claim this function cannot make: a
  // plane the mesh does not have is a legal thing to ask for and never arrives
  // at all - the next fill answers it with an unavailable slice and the
  // `out_of_range` picture above.
  if(view.pending)
  {
    view.note += " This frame still carries the ";
    view.note += view.axis_name;
    view.note += " plane ";
    view.note += std::to_string(view.index);
    view.note += " - the ";
    view.note += view.requested_axis_name;
    view.note += " plane ";
    view.note += std::to_string(view.requested_index);
    view.note += " you asked for is not in it.";
  }
  return view;
}

// --- the picture as vertex data (Phase 9 F-D1, F-D2) ------------------------

float heatmap_sample_kind_attribute(HeatmapSampleKind kind)
{
  switch(kind)
  {
  case HeatmapSampleKind::no_value:
    return 1.0f;
  case HeatmapSampleKind::under_range:
    return 2.0f;
  case HeatmapSampleKind::value:
    break;
  }
  return 0.0f;
}

namespace
{

// How many cells the picture is, and whether its two halves agree. A picture
// whose cell grid and value array disagree is not drawn in part: both builders
// refuse it whole, the way a track buffer with one unrepresentable vertex is
// refused whole.
struct PictureShape
{
  bool drawable = false; // there is a picture, and it is coherent
  bool coherent = true;  // the grid and the values describe the same picture
  std::size_t rows = 0, cols = 0;
};

PictureShape picture_shape(const HeatmapView &view)
{
  PictureShape shape;
  if(!view.plane.available || !view.cells.available)
    return shape; // nothing to draw - an EMPTY buffer, which clears the picture
  shape.rows = view.cells.rows.size();
  shape.cols = view.cells.cols.size();
  // `mesh_picture_geometry` builds its spans from the slice's own index arrays
  // and `heatmap_view` fills `samples` from the same slice's values, so these
  // agree by construction. Checked rather than assumed, because "by
  // construction" is what this part's two predecessors each said about
  // something a review then found a hole in.
  shape.coherent = shape.rows == view.shown_rows &&
                   shape.cols == view.shown_cols &&
                   view.samples.size() == shape.rows * shape.cols;
  shape.drawable = shape.coherent && shape.rows > 0 && shape.cols > 0;
  return shape;
}

constexpr const char *kIncoherent =
    "Heatmap unavailable: this picture's cell grid and its values describe "
    "different pictures, so none of it is drawn.";

} // namespace

HeatmapPositions build_heatmap_positions(const HeatmapView &view,
                                         const RenderMapping &mapping)
{
  HeatmapPositions out;
  const PictureShape shape = picture_shape(view);
  if(!shape.coherent)
  {
    out.valid = false;
    out.message = kIncoherent;
    return out;
  }
  if(!shape.drawable)
    return out;

  out.cells = shape.rows * shape.cols;
  out.vertices.reserve(out.cells * kHeatmapVerticesPerCell);
  // Each cell's four corners are converted once and used by its two triangles.
  std::array<std::array<float, 3>, 4> corner{};
  for(const MeshCellSpan &row : view.cells.rows)
    for(const MeshCellSpan &col : view.cells.cols)
    {
      const double row_at[2] = {row.lo_cm, row.hi_cm};
      const double col_at[2] = {col.lo_cm, col.hi_cm};
      for(std::size_t a = 0; a < 4; ++a)
      {
        const auto p = render_position(
            mesh_plane_point(view.plane, row_at[a / 2], col_at[a % 2]),
            mapping);
        if(!p)
        {
          // REFUSE THE WHOLE BUFFER, never the representable prefix (F-D1).
          out.vertices.clear();
          out.cells = 0;
          out.valid = false;
          out.message =
              "Heatmap unavailable: a cell corner cannot be represented under "
              "this scene's coordinate mapping. The whole picture is cleared "
              "rather than drawn in part.";
          return out;
        }
        corner[a] = *p;
      }
      // (lo,lo) (lo,hi) (hi,hi), then (lo,lo) (hi,hi) (hi,lo).
      constexpr std::array<std::size_t, kHeatmapVerticesPerCell> kWinding{
          0, 1, 3, 0, 3, 2};
      for(const std::size_t a : kWinding)
        out.vertices.push_back(corner[a]);
    }
  return out;
}

HeatmapScalars build_heatmap_scalars(const HeatmapView &view)
{
  HeatmapScalars out;
  const PictureShape shape = picture_shape(view);
  if(!shape.coherent)
  {
    out.valid = false;
    out.message = kIncoherent;
    return out;
  }
  if(!shape.drawable)
    return out;

  out.cells = shape.rows * shape.cols;
  out.vertices.reserve(out.cells * kHeatmapVerticesPerCell);
  for(std::size_t row = 0; row < shape.rows; ++row)
    for(std::size_t col = 0; col < shape.cols; ++col)
    {
      // The slice snapshot's own row-major order, which is
      // `sim::write_mesh_slice_csv`'s i-outer order - the one order this app
      // names a voxel in.
      const HeatmapSample &sample = view.samples[row * shape.cols + col];
      const HeatmapScalarVertex vertex{
          sample.kind == HeatmapSampleKind::value ? sample.position : 0.0f,
          heatmap_sample_kind_attribute(sample.kind)};
      for(std::size_t a = 0; a < kHeatmapVerticesPerCell; ++a)
        out.vertices.push_back(vertex);
    }
  return out;
}

HeatmapDisplayCost heatmap_display_cost(const HeatmapView &view)
{
  HeatmapDisplayCost cost;
  const PictureShape shape = picture_shape(view);
  if(!shape.drawable)
    return cost;
  cost.cells = shape.rows * shape.cols;
  cost.vertices = cost.cells * kHeatmapVerticesPerCell;
  cost.staging_bytes = cost.vertices * (sizeof(std::array<float, 3>) +
                                        sizeof(HeatmapScalarVertex));
  cost.gpu_bytes = cost.staging_bytes;
  return cost;
}

bool heatmap_visible(const SceneSelection &selection, const RunSnapshot *frame)
{
  if(!selection.overlays_allowed || selection.run_id == 0 || frame == nullptr)
    return false;
  // THE RUN IDENTITY IS THE FENCE (G6-D2), read exactly as `visible_tracks`
  // reads it: a slice from another run would put yesterday's dose inside a
  // different shield.
  return frame->run_id == selection.run_id;
}

HeatmapAim heatmap_aim(const HeatmapView &view, const HeatmapDisplay &display,
                       bool shown)
{
  HeatmapAim aim;
  // `picture_shape` IS THE DEFINITION OF "THERE IS A PICTURE", and it is the
  // one both buffer builders and the display cost already use. A second
  // spelling here would let the streams and the click disagree about what is on
  // screen, which is the whole defect this value exists to close.
  aim.drawn = shown && display.visible && picture_shape(view).drawable;
  aim.plane = view.plane;
  return aim;
}

bool heatmap_pickable(const HeatmapAim &aim, sim::MeshAxis requested_axis)
{
  // THE AXIS, NOT THE PLANE (heatmap_view.hpp says why). An index that is one
  // frame - or one chunk - behind is still the same two grid axes, so the pair
  // a click produces means the same thing in either plane; an AXIS that is
  // behind changes what `row` and `col` ARE. The axis compared is the DRAWN
  // plane's own, which is what makes this the picture's question rather than
  // the current view's.
  return aim.drawn && aim.plane.axis == requested_axis;
}

bool HeatmapPositionKey::update(std::uint64_t run_id, bool visible,
                                const MeshPlaneGeometry &plane,
                                const MeshPictureGeometry &cells,
                                const RenderMapping &mapping)
{
  if(!initial_ && run_id == run_id_ && visible == visible_ && plane == plane_ &&
     cells == cells_ && mapping == mapping_)
    return false;
  run_id_ = run_id;
  visible_ = visible;
  plane_ = plane;
  cells_ = cells;
  mapping_ = mapping;
  initial_ = false;
  return true;
}

bool HeatmapScalarKey::update(std::uint64_t run_id, bool visible,
                              std::span<const HeatmapSample> samples)
{
  if(!initial_ && run_id == run_id_ && visible == visible_ &&
     std::equal(samples.begin(), samples.end(), samples_.begin(),
                samples_.end()))
    return false;
  run_id_ = run_id;
  visible_ = visible;
  samples_.assign(samples.begin(), samples.end());
  initial_ = false;
  return true;
}

} // namespace nse::app
