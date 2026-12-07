#include "ui/heatmap_panel.hpp"

#include "budget.hpp"
#include "mesh_plane.hpp"
#include "results_view.hpp"
#include "run_controller.hpp"
#include "ui/edit_widgets.hpp"
#include "ui/spectrum_plot.hpp"
#include "ui/theme.hpp"

#include <imgui.h>

#include <cstddef>
#include <string>

namespace nse::app
{

namespace
{

constexpr Choice<sim::MeshAxis> kAxes[] = {
    {sim::MeshAxis::x, "X"},
    {sim::MeshAxis::y, "Y"},
    {sim::MeshAxis::z, "Z"},
};

constexpr Choice<HeatmapScale> kScales[] = {
    {HeatmapScale::linear, "Linear"},
    {HeatmapScale::log, "Logarithmic"},
};

ImVec4 swatch(const std::array<float, 3> &color)
{
  return ImVec4(color[0], color[1], color[2], 1.0f);
}

void draw_color_bar(const HeatmapRange &range, const UiFonts &fonts)
{
  const auto table = heatmap_color_table();
  const float height = ImGui::GetTextLineHeight() * 1.2f;
  const float width = ImGui::GetContentRegionAvail().x;
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImDrawList *list = ImGui::GetWindowDrawList();
  const float scale = ui_scale();
  if(width > 4.0f * scale && list != nullptr)
  {
    const float step = width / static_cast<float>(table.size());
    for(std::size_t n = 0; n < table.size(); ++n)
    {
      const float x = origin.x + static_cast<float>(n) * step;
      list->AddRectFilled({x, origin.y}, {x + step + 1.0f, origin.y + height},
                          ImGui::ColorConvertFloat4ToU32(swatch(table[n])));
    }
  }
  ImGui::Dummy(ImVec2(width, height));

  const std::vector<HeatmapTick> ticks = heatmap_ticks(range, 3);
  if(fonts.mono != nullptr)
    ImGui::PushFont(fonts.mono);
  const float line_max_x =
      ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  const float spacing = ImGui::GetStyle().ItemSpacing.x;
  bool first = true;
  for(const HeatmapTick &tick : ticks)
  {
    const float w = ImGui::CalcTextSize(tick.label.c_str()).x;
    if(!first && ImGui::GetItemRectMax().x + spacing + w <= line_max_x)
      ImGui::SameLine();
    first = false;
    ImGui::TextDisabled("%s", tick.label.c_str());
  }
  if(fonts.mono != nullptr)
    ImGui::PopFont();
  if(ticks.empty())
    text_wrapped_disabled("No range to label");
}

void draw_off_ramp_key()
{
  const float line_max_x =
      ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  const float spacing = ImGui::GetStyle().ItemSpacing.x;
  ImGui::TextColored(swatch(heatmap_no_value_color()), "No value");
  ImGui::SetItemTooltip("No history scored in this voxel, or the value is "
                        "not finite.");
  const float second_w = ImGui::CalcTextSize("At or below zero").x;
  if(ImGui::GetItemRectMax().x + spacing + second_w <= line_max_x)
    ImGui::SameLine();
  ImGui::TextColored(swatch(heatmap_under_range_color()), "At or below zero");
  ImGui::SetItemTooltip("Zero measurement cannot be placed on a logarithmic "
                        "colour scale.");
}

void draw_selected(const HeatmapView &view, const UiFonts &fonts, bool &log_x,
                   bool &log_y)
{
  const HeatmapVoxelView &voxel = view.selected;
  if(!voxel.available)
  {
    text_wrapped_disabled(
        "No voxel selected - click the slice in the Viewport.");
    return;
  }
  if(fonts.mono != nullptr)
    ImGui::PushFont(fonts.mono);
  ImGui::TextWrapped("Voxel (i, j, k) = (%zu, %zu, %zu), plane (%zu, %zu)",
                     voxel.i, voxel.j, voxel.k, voxel.row, voxel.col);
  ImGui::TextWrapped("Centre: (%.4g, %.4g, %.4g) cm", voxel.centre_cm.x,
                     voxel.centre_cm.y, voxel.centre_cm.z);
  ImGui::TextWrapped("%s: %s", view.quantity.c_str(),
                     format_value(voxel.value, 6).c_str());
  ImGui::TextWrapped("%s: %s", voxel.error_label,
                     format_value(voxel.relative_error, 4).c_str());
  if(fonts.mono != nullptr)
    ImGui::PopFont();

  if(!voxel.shown && voxel.cell_available)
  {
    text_wrapped_disabled("Downsampled view: displayed cell shows nearby "
                          "voxel value %s.",
                          format_value(voxel.cell_value, 6).c_str());
  }
  if(!voxel.within_range && view.range.available)
    text_wrapped_disabled("Value lies outside the displayed colour range.");

  if(!voxel.spectrum_available)
  {
    text_wrapped_disabled("%s", voxel.spectrum_note.c_str());
    return;
  }

  ImGui::SeparatorText("Selected voxel spectrum");
  ImGui::Checkbox("log x##voxel_spec", &log_x);
  ImGui::SameLine();
  ImGui::Checkbox("log y##voxel_spec", &log_y);
  if(begin_spectrum_plot("##voxel_spectrum", view.quantity.c_str(), log_x,
                         log_y, 240.0f * ui_scale()))
  {
    plot_spectrum_series("Selected voxel", voxel.spectrum);
    end_spectrum_plot();
  }
}

} // namespace

bool HeatmapPanel::draw(EditModel &model, RunController &controller,
                        const UiFonts &fonts, bool *p_open)
{
  // HARD INVARIANT: derive `view_` and assert display budget BEFORE `Begin`
  // so a deselected tab still drives the 3D viewport overlay.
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
  const ThemeColors &c = theme_colors();
  const LiveRunView live = controller.live_view(model.scenario());

  if(live.stale)
  {
    draw_stale_banner(
        "Heatmap is out of date - scenario has changed since this run.");
  }

  const bool in_flight = live.state == RunState::compiling ||
                         live.state == RunState::running ||
                         live.state == RunState::cancelling;
  if(in_flight &&
     (view_.picture == HeatmapPicture::waiting ||
      view_.picture == HeatmapPicture::unmeasured || !view_.available))
  {
    text_wrapped_colored(c.accent,
                         "Simulation running - awaiting mesh slice updates...");
    if(fonts.mono != nullptr)
      ImGui::PushFont(fonts.mono);
    ImGui::TextWrapped(
        "%llu / %llu simulated \xc2\xb7 %llu / %llu chunks merged \xc2\xb7 %u "
        "worker%s",
        static_cast<unsigned long long>(live.counts.histories_simulated),
        static_cast<unsigned long long>(live.counts.histories_requested),
        static_cast<unsigned long long>(live.counts.chunks_merged),
        static_cast<unsigned long long>(live.counts.chunks_total),
        live.counts.active_workers, live.counts.active_workers == 1 ? "" : "s");
    if(fonts.mono != nullptr)
      ImGui::PopFont();
    ImGui::Spacing();
  }

  ImGui::SeparatorText("Status");
  ImGui::TextWrapped("%s", heatmap_picture_name(view_.picture));
  ImGui::TextWrapped("%s", view_.note.c_str());

  ImGui::SeparatorText("Slice");
  SnapshotRequest request = controller.request();
  if(begin_form_table("##heatmap_slice"))
  {
    form_label("Axis");
    if(enum_combo("##slice_axis", kAxes, request.mesh_axis))
      controller.request_mesh_axis(request.mesh_axis);

    form_label("Index");
    if(size_box(boxes, "##slice_index", request.mesh_index, fonts.mono,
                "Slice index"))
      controller.request_mesh_slice(request.mesh_axis, request.mesh_index);

    form_label("Show slice",
               "Show or hide the mesh slice in the 3D viewport without "
               "rebuilding GPU buffers. Picking is disabled while hidden.");
    ImGui::Checkbox("##show_slice", &display_.visible);

    form_label("Opacity");
    ImGui::SliderFloat("##opacity", &display_.opacity, 0.05f, 1.0f, "%.2f");
    ImGui::EndTable();
  }

  if(!view_.available)
  {
    ImGui::End();
    return true;
  }

  ImGui::SeparatorText("Quantity");
  ImGui::TextWrapped("%s", view_.quantity.c_str());
  ImGui::TextWrapped("%s", view_.description.c_str());
  if(!view_.dose_table.empty())
    ImGui::SetItemTooltip("Folded with %s", view_.dose_table.c_str());

  ImGui::SeparatorText("Plane");
  ImGui::TextWrapped("Showing %s:%zu of %zu plane%s", view_.axis_name,
                     view_.index, view_.planes, view_.planes == 1 ? "" : "s");
  if(view_.pending)
    text_wrapped_disabled("Requested: %s:%zu", view_.requested_axis_name,
                          view_.requested_index);
  if(view_.axis != view_.requested_axis)
    text_wrapped_disabled(
        "Voxel picking pauses until the requested axis arrives.");
  if(view_.sampled)
  {
    ImGui::TextDisabled("Sampling active");
    help_marker(
        "Each displayed cell shows an individual sampled voxel value "
        "without averaging. Auto-range bounds use the displayed voxels.");
    text_wrapped_disabled("Downsampled: %zu x %zu of %zu x %zu voxels",
                          view_.shown_rows, view_.shown_cols, view_.rows,
                          view_.cols);
  }
  else
  {
    text_wrapped_disabled("%zu x %zu voxels (full resolution)", view_.rows,
                          view_.cols);
  }
  if(view_.budget == kNoDisplayCap)
    text_wrapped_disabled("Display cap: unlimited");
  else
    text_wrapped_disabled("Display cap: %zu voxels", view_.budget);

  ImGui::SeparatorText("Colour scale");
  if(begin_form_table("##heatmap_colour"))
  {
    form_label("Scale");
    enum_combo("##scale", kScales, display_.scale);

    form_label("Auto range");
    ImGui::Checkbox("##auto_range", &display_.auto_range);

    ImGui::BeginDisabled(display_.auto_range);
    form_label("Range min");
    double_box(boxes, "##range_lo", display_.manual_lo, fonts.mono,
               "Range min");
    form_label("Range max");
    double_box(boxes, "##range_hi", display_.manual_hi, fonts.mono,
               "Range max");
    ImGui::EndDisabled();
    ImGui::EndTable();
  }
  if(view_.range.available)
  {
    if(fonts.mono != nullptr)
      ImGui::PushFont(fonts.mono);
    ImGui::TextWrapped("%s: %s to %s", heatmap_scale_name(view_.range.scale),
                       format_value({view_.range.lo, true}, 4).c_str(),
                       format_value({view_.range.hi, true}, 4).c_str());
    if(fonts.mono != nullptr)
      ImGui::PopFont();
  }
  if(!view_.range.note.empty())
    text_wrapped_disabled("%s", view_.range.note.c_str());
  draw_color_bar(view_.range, fonts);
  draw_off_ramp_key();

  ImGui::SeparatorText("Display memory");
  ImGui::TextDisabled("Buffer usage");
  help_marker("Display buffer memory only; simulation tally memory is shown "
              "in the Tallies and Run panels.");
  const HeatmapDisplayCost cost = heatmap_display_cost(view_);
  ImGui::TextWrapped(
      "%zu cells, %zu vertices (%s staged, %s GPU)", cost.cells, cost.vertices,
      format_bytes(static_cast<double>(cost.staging_bytes)).c_str(),
      format_bytes(static_cast<double>(cost.gpu_bytes)).c_str());

  ImGui::SeparatorText("Selected voxel");
  draw_selected(view_, fonts, spectrum_log_x_, spectrum_log_y_);

  ImGui::End();
  return true;
}

} // namespace nse::app
