#include "ui/heatmap_panel.hpp"

#include "budget.hpp"
#include "mesh_plane.hpp"
#include "results_view.hpp"
#include "run_controller.hpp"
#include "ui/edit_widgets.hpp"
#include "ui/spectrum_plot.hpp"

#include <imgui.h>

#include <cstddef>
#include <string>

namespace nse::app
{

namespace
{

constexpr Choice<sim::MeshAxis> kAxes[] = {
    {sim::MeshAxis::x, "x"},
    {sim::MeshAxis::y, "y"},
    {sim::MeshAxis::z, "z"},
};

constexpr Choice<HeatmapScale> kScales[] = {
    {HeatmapScale::linear, "linear"},
    {HeatmapScale::log, "logarithmic"},
};

ImVec4 swatch(const std::array<float, 3> &color)
{
  return ImVec4(color[0], color[1], color[2], 1.0f);
}

// THE LEGEND IS THE PICTURE'S OWN TABLE, read directly rather than copied
// (E-D4): one entry per rectangle, in the table's own order, so the bar beside
// the slice and the slice are the same 256 colours.
void draw_color_bar(const HeatmapRange &range)
{
  const auto table = heatmap_color_table();
  const float height = ImGui::GetTextLineHeight() * 1.2f;
  const float width = ImGui::GetContentRegionAvail().x;
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImDrawList *list = ImGui::GetWindowDrawList();
  if(width > 4.0f && list != nullptr)
  {
    const float step = width / static_cast<float>(table.size());
    for(std::size_t n = 0; n < table.size(); ++n)
    {
      const float x = origin.x + static_cast<float>(n) * step;
      // One texel wider than the step, so rounding leaves no seam between two
      // neighbouring entries.
      list->AddRectFilled({x, origin.y}, {x + step + 1.0f, origin.y + height},
                          ImGui::ColorConvertFloat4ToU32(swatch(table[n])));
    }
  }
  ImGui::Dummy(ImVec2(width, height));

  // THE TICKS INVERT THE SAME RULE the picture places a value with, with the
  // range's own two numbers at the ends (E-D4). A panel prints them.
  const std::vector<HeatmapTick> ticks = heatmap_ticks(range, 5);
  bool first = true;
  for(const HeatmapTick &tick : ticks)
  {
    if(!first)
      ImGui::SameLine();
    first = false;
    ImGui::TextDisabled("%s", tick.label.c_str());
  }
  if(ticks.empty())
    ImGui::TextDisabled("no range to label");
}

void draw_off_ramp_key()
{
  ImGui::TextColored(swatch(heatmap_no_value_color()), "no value");
  ImGui::SetItemTooltip("No history measured this voxel, or the number is not "
                        "finite. Not a position on the ramp, and not a "
                        "measurement of zero.");
  ImGui::SameLine();
  ImGui::TextColored(swatch(heatmap_under_range_color()), "at or below zero");
  ImGui::SetItemTooltip("A real measurement with no place on a logarithmic "
                        "axis - an unvisited voxel scores exactly zero. No "
                        "positive dose is invented for it.");
}

void draw_selected(const HeatmapView &view)
{
  const HeatmapVoxelView &voxel = view.selected;
  if(!voxel.available)
  {
    ImGui::TextDisabled("no voxel selected - click the slice in the Viewport");
    return;
  }
  ImGui::Text("voxel (i, j, k) = (%zu, %zu, %zu), in-plane (%zu, %zu)", voxel.i,
              voxel.j, voxel.k, voxel.row, voxel.col);
  ImGui::Text("centre: (%.4g, %.4g, %.4g) cm", voxel.centre_cm.x,
              voxel.centre_cm.y, voxel.centre_cm.z);
  ImGui::Text("%s: %s", view.quantity.c_str(),
              format_value(voxel.value, 6).c_str());
  // THE DIAGNOSTIC KEEPS ITS NAME, AS DATA (E-D7): in mode B the number is the
  // worst relative error among the bins that CONTRIBUTED to the fold, which is
  // not a bound on the folded value's own error. A panel prints the label it is
  // handed and decides nothing.
  ImGui::Text("%s: %s", voxel.error_label,
              format_value(voxel.relative_error, 4).c_str());

  // WHAT IS DRAWN OVER IT, WHEN THAT IS NOT ITS OWN VALUE (E-D6). On a sampled
  // picture the cell covering this voxel shows a NEARBY voxel's value, so the
  // drawn colour and the picked value may legitimately differ - a labelled
  // property of a reduced picture, not a defect to hide.
  if(!voxel.shown && voxel.cell_available)
  {
    ImGui::TextDisabled("the sampler skipped this voxel; the cell drawn over "
                        "it shows %s",
                        format_value(voxel.cell_value, 6).c_str());
  }
  if(!voxel.within_range && view.range.available)
    ImGui::TextDisabled("this voxel's value is outside the drawn range, so its "
                        "colour would sit at an end of the ramp");

  // MODE B ONLY, and mode A says so in the words the snapshot already carries
  // rather than as an empty plot (F-D10).
  if(!voxel.spectrum_available)
  {
    ImGui::TextDisabled("%s", voxel.spectrum_note.c_str());
    return;
  }
  ImGui::SeparatorText("This voxel's spectrum");
  // THE ONE STAIRCASE, under the MESH's own quantity rather than the flux label
  // the Results panel uses: what this is a spectrum of is the tally's.
  if(begin_spectrum_plot("##voxel_spectrum", view.quantity.c_str(), false,
                         false))
  {
    plot_spectrum_series("selected voxel", voxel.spectrum);
    end_spectrum_plot();
  }
}

} // namespace

bool HeatmapPanel::draw(EditModel &model, RunController &controller,
                        bool *p_open)
{
  // BEFORE `Begin`, ALL OF IT (F-D5). A deselected tab must still leave a
  // picture behind it, and the budget must still be asked for.
  //
  // THE CEILING, ASKED FOR IDEMPOTENTLY (F-R1). `request_display_budget` is a
  // named controller call that publishes the whole standing request and notes
  // that a refresh is owed, so it is asked only when the standing request is
  // not already the ceiling - which also re-asserts it after anything that
  // resets the request.
  if(controller.request().max_display_voxels != kDisplayVoxelCeiling)
    controller.request_display_budget(kDisplayVoxelCeiling);
  view_ = heatmap_view(controller.state(), controller.invariants(),
                       controller.frame(), controller.request(), display_);

  if(p_open != nullptr && !*p_open)
    return false;

  if(!ImGui::Begin("Heatmap", p_open))
  {
    ImGui::End();
    return false;
  }

  const BoxScope boxes(boxes_, model);

  ImGui::SeparatorText("Picture");
  ImGui::Text("%s", heatmap_picture_name(view_.picture));
  ImGui::TextWrapped("%s", view_.note.c_str());

  ImGui::SeparatorText("Slice");
  // THE SAME TWO CONTROLLER CALLS THE TALLIES PANEL USED (F-D7), moved rather
  // than re-spelled. TWO calls because they are two statements: an AXIS turns
  // the mesh a different way up and a PLANE is a choice that stops the default
  // being resolved (G5d-D8). A G6c review pass fixed that once; a move must not
  // quietly undo it.
  SnapshotRequest request = controller.request();
  if(enum_combo("slice axis", kAxes, request.mesh_axis))
    controller.request_mesh_axis(request.mesh_axis);
  if(size_box(boxes, "slice index", request.mesh_index))
    controller.request_mesh_slice(request.mesh_axis, request.mesh_index);
  ImGui::Checkbox("show the slice", &display_.visible);
  ImGui::SetItemTooltip("A control rather than a tab (F-D3): a user who wants "
                        "the shells clear must not have to leave the panel "
                        "that says what they are looking at. Hiding the slice "
                        "rebuilds no buffer - and it is not clickable while "
                        "hidden, because a click through it would move the "
                        "selection with nothing on screen to aim at.");
  ImGui::SliderFloat("opacity", &display_.opacity, 0.05f, 1.0f, "%.2f");

  if(!view_.available)
  {
    ImGui::End();
    return true;
  }

  ImGui::SeparatorText("What this map is of");
  // THE MACHINE NAME, VERBATIM, and the human sentence beside it - no unit is
  // invented here (E-D9).
  ImGui::Text("%s", view_.quantity.c_str());
  ImGui::TextWrapped("%s", view_.description.c_str());
  if(!view_.dose_table.empty())
    ImGui::SetItemTooltip("folded with %s", view_.dose_table.c_str());

  ImGui::SeparatorText("Where it is");
  // THE PLANE THESE NUMBERS ARE OF, with the one asked for beside it. The view
  // carries both; this panel prints two fields rather than comparing two
  // sources (the G6e review's rule).
  ImGui::Text("showing %s:%zu of %zu plane%s", view_.axis_name, view_.index,
              view_.planes, view_.planes == 1 ? "" : "s");
  if(view_.pending)
    ImGui::TextDisabled("asked for %s:%zu", view_.requested_axis_name,
                        view_.requested_index);
  // AND A REFUSED CLICK SAYS SO RATHER THAN DOING NOTHING (the G6f review).
  // While the drawn axis is not the requested one, `row` and `col` index
  // different grid axes in the two planes, so a pick cannot be recorded where
  // it was aimed and `heatmap_pickable` declines it. A live run holds that
  // state until its next callback - tens of seconds on the committed cask - so
  // a silent refusal would read as a broken click.
  if(view_.axis != view_.requested_axis)
    ImGui::TextDisabled("clicking the slice selects nothing until the axis "
                        "drawn is the one asked for");
  if(view_.sampled)
  {
    ImGui::TextDisabled("sampled: %zu x %zu of %zu x %zu voxels",
                        view_.shown_rows, view_.shown_cols, view_.rows,
                        view_.cols);
    ImGui::SetItemTooltip("Each drawn cell is an ACTUAL voxel's value and R - "
                          "nothing is averaged - and a feature between two "
                          "sampled voxels is not in the picture at all. The "
                          "extrema below are the shown voxels', never the "
                          "plane's.");
  }
  else
  {
    ImGui::TextDisabled("%zu x %zu voxels, all shown", view_.rows, view_.cols);
  }
  if(view_.budget == kNoDisplayCap)
    ImGui::TextDisabled("display budget: no cap");
  else
    ImGui::TextDisabled("display budget: %zu voxel(s)", view_.budget);

  ImGui::SeparatorText("Colour");
  // A SCALE CHANGE READS NO TALLY (E-D3). It rebuilds the scalar stream from
  // numbers already copied, which is why it is a display control here rather
  // than a field of `SnapshotRequest` - and why changing it re-uploads the
  // scalars alone and never the positions (F-D2).
  enum_combo("scale", kScales, display_.scale);
  ImGui::Checkbox("range from the shown voxels", &display_.auto_range);
  ImGui::BeginDisabled(display_.auto_range);
  double_box(boxes, "range bottom", display_.manual_lo);
  double_box(boxes, "range top", display_.manual_hi);
  ImGui::EndDisabled();
  if(view_.range.available)
    ImGui::Text("%s, %s to %s", heatmap_scale_name(view_.range.scale),
                format_value({view_.range.lo, true}, 4).c_str(),
                format_value({view_.range.hi, true}, 4).c_str());
  if(!view_.range.note.empty())
    ImGui::TextDisabled("%s", view_.range.note.c_str());
  draw_color_bar(view_.range);
  draw_off_ramp_key();

  ImGui::SeparatorText("What the picture costs to draw");
  // NAMED DISPLAY COST (D-D6's rule, inherited): the mesh's own footprint is
  // the ENGINE's reservation and is on the Tallies and Run panels.
  const HeatmapDisplayCost cost = heatmap_display_cost(view_);
  ImGui::Text("%zu cell(s), %zu vertices: %s staged, %s on the GPU", cost.cells,
              cost.vertices,
              format_bytes(static_cast<double>(cost.staging_bytes)).c_str(),
              format_bytes(static_cast<double>(cost.gpu_bytes)).c_str());
  ImGui::SetItemTooltip("The display's own cost, and not the mesh tally's - "
                        "that figure is on the Tallies panel, beside the pool "
                        "copies that multiply it.");

  ImGui::SeparatorText("Selected voxel");
  draw_selected(view_);

  ImGui::End();
  return true;
}

} // namespace nse::app
