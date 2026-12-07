#include "ui/tracks_panel.hpp"

#include "budget.hpp"
#include "results_view.hpp"
#include "run_controller.hpp"
#include "ui/edit_widgets.hpp"
#include "ui/theme.hpp"

#include <imgui.h>

#include <cstddef>
#include <string>

namespace nse::app
{

namespace
{

ImVec4 swatch(const std::array<float, 3> &color)
{
  return ImVec4(color[0], color[1], color[2], 1.0f);
}

void draw_legend()
{
  const float line_max_x =
      ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  const float spacing = ImGui::GetStyle().ItemSpacing.x;
  bool first = true;
  for(const TrackSpeciesColor &entry : track_species_colors())
  {
    const float item_w = ImGui::CalcTextSize(entry.name).x;
    if(!first && ImGui::GetItemRectMax().x + spacing + item_w <= line_max_x)
      ImGui::SameLine();
    first = false;
    ImGui::TextColored(swatch(entry.color), "%s", entry.name);
  }
}

void draw_rows(const TracksView &view, const UiFonts &fonts)
{
  const float scale = ui_scale();
  constexpr ImGuiTableFlags kFlags =
      ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
      ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX |
      ImGuiTableFlags_ScrollY;
  if(!ImGui::BeginTable("tracks", 8, kFlags, ImVec2(0.0f, 220.0f * scale)))
    return;
  ImGui::TableSetupColumn("#");
  ImGui::TableSetupColumn("History");
  ImGui::TableSetupColumn("Species");
  ImGui::TableSetupColumn("Start (MeV)");
  ImGui::TableSetupColumn("Weight");
  ImGui::TableSetupColumn("Vertices");
  ImGui::TableSetupColumn("Ended");
  ImGui::TableSetupColumn("Truncated");
  ImGui::TableSetupScrollFreeze(0, 1);
  ImGui::TableHeadersRow();
  for(std::size_t i = 0; i < view.rows.size(); ++i)
  {
    const TrackRow &row = view.rows[i];
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    if(fonts.mono != nullptr)
      ImGui::PushFont(fonts.mono);
    ImGui::Text("%zu", i);
    ImGui::TableNextColumn();
    ImGui::Text("%llu", static_cast<unsigned long long>(row.history));
    if(fonts.mono != nullptr)
      ImGui::PopFont();

    ImGui::TableNextColumn();
    ImGui::TextColored(swatch(row.color), "%s", row.species_name);

    ImGui::TableNextColumn();
    if(fonts.mono != nullptr)
      ImGui::PushFont(fonts.mono);
    ImGui::TextUnformatted(
        format_value({row.start_energy_MeV, true}, 4).c_str());
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(format_value({row.start_weight, true}, 4).c_str());
    ImGui::TableNextColumn();
    ImGui::Text("%zu", row.vertices);
    if(fonts.mono != nullptr)
      ImGui::PopFont();

    ImGui::TableNextColumn();
    ImGui::TextUnformatted(row.end_reason);
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(row.truncated ? "yes" : "no");
  }
  ImGui::EndTable();
}

} // namespace

bool TracksPanel::draw(EditModel &model, RunController &controller,
                       const UiFonts &fonts, bool *p_open)
{
  if(p_open != nullptr && !*p_open)
    return false;
  if(!ImGui::Begin("Tracks", p_open))
  {
    ImGui::End();
    return false;
  }

  const BoxScope boxes(boxes_, model);
  const ThemeColors &c = theme_colors();
  const LiveRunView live = controller.live_view(model.scenario());
  const TracksView view =
      tracks_view(controller.state(), controller.invariants(),
                  controller.frame(), controller.request());

  if(live.stale)
  {
    draw_stale_banner(
        "Tracks are out of date - scenario has changed since this run.");
  }

  const bool in_flight = live.state == RunState::compiling ||
                         live.state == RunState::running ||
                         live.state == RunState::cancelling;
  if(in_flight && (view.picture == TrackPicture::waiting ||
                   view.picture == TrackPicture::arriving || !view.available))
  {
    text_wrapped_colored(c.accent,
                         "Simulation running - track recording status");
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
  ImGui::TextWrapped("%s", track_picture_name(view.picture));
  ImGui::TextWrapped("%s", view.note.c_str());

  ImGui::SeparatorText("Display");
  SnapshotRequest request = controller.request();
  if(begin_form_table("##tracks_display"))
  {
    form_label("Show tracks",
               "Show or hide particle tracks in the 3D viewport without "
               "rebuilding GPU buffers.");
    ImGui::Checkbox("##show_tracks", &display_.visible);

    form_label("Max tracks shown",
               "Display limit in ascending history order. Separate from the "
               "simulation recorder caps configured in Tallies.");
    if(size_box(boxes, "##max_tracks", request.max_tracks, fonts.mono,
                "Max tracks shown"))
      controller.request_track_budget(request.max_tracks);
    ImGui::EndTable();
  }

  if(!view.available)
  {
    ImGui::End();
    return true;
  }

  ImGui::SeparatorText("Recording summary");
  if(fonts.mono != nullptr)
    ImGui::PushFont(fonts.mono);
  ImGui::TextWrapped("History gate: %llu",
                     static_cast<unsigned long long>(view.history_gate));
  ImGui::TextWrapped("Caps: %zu vtx/track, %zu total",
                     view.max_vertices_per_track, view.max_vertices);
  ImGui::TextWrapped("Recorded: %zu tracks, %zu vertices", view.tracks_recorded,
                     view.vertices_recorded);
  ImGui::TextWrapped("Displayed: %zu tracks, %zu vertices", view.tracks_shown,
                     view.vertices_shown);
  if(fonts.mono != nullptr)
    ImGui::PopFont();

  if(view.tracks_omitted > 0)
    text_wrapped_disabled("Display limit omitted %zu track(s).",
                          view.tracks_omitted);
  if(view.tracks_dropped > 0 || view.vertices_dropped > 0)
  {
    ImGui::TextColored(c.warning_amber, "Recorder caps reached");
    help_marker("Tracks or vertices dropped during simulation because the "
                "recorder caps in Tallies were reached.");
    text_wrapped_colored(c.warning_amber,
                         "Dropped %zu track(s) and %zu vertex(es).",
                         view.tracks_dropped, view.vertices_dropped);
  }

  ImGui::SeparatorText("Appearance");
  draw_legend();
  ImGui::TextDisabled("Intensity ramp");
  help_marker("Segment brightness reflects the endpoint particle energy on a "
              "logarithmic scale.");
  if(view.intensity.available)
  {
    ImGui::TextWrapped(
        "%s MeV (bright) to %s MeV (dim)",
        format_value({view.intensity.top_MeV, true}, 4).c_str(),
        format_value({view.intensity.bottom_MeV, true}, 4).c_str());
  }
  else
  {
    text_wrapped_disabled("%s - every segment drawn at full intensity",
                          view.intensity.note.c_str());
  }

  const float scale = ui_scale();
  ImGui::Checkbox("Animate sweep over track order", &display_.fade);
  ImGui::BeginDisabled(!display_.fade);
  ImGui::Indent(14.0f * scale);
  ImGui::Checkbox("Pause", &display_.paused);
  ImGui::SameLine();
  if(ImGui::SmallButton("Reset"))
    display_.seconds = 0.0;
  if(begin_form_table("##tracks_fade"))
  {
    form_label("Sweep duration (s)");
    double_box(boxes, "##sweep_seconds", display_.sweep_seconds, fonts.mono,
               "Sweep duration");
    ImGui::EndTable();
  }
  ImGui::Unindent(14.0f * scale);
  ImGui::EndDisabled();

  ImGui::SeparatorText("Display memory");
  ImGui::TextDisabled("Buffer usage");
  help_marker("Display buffer memory only; simulation recorder memory is "
              "counted in the Run panel.");
  ImGui::TextWrapped(
      "%zu segments (%s staged, %s GPU)", view.cost.segments,
      format_bytes(static_cast<double>(view.cost.staging_bytes)).c_str(),
      format_bytes(static_cast<double>(view.cost.gpu_bytes)).c_str());

  ImGui::SeparatorText("Tracks");
  draw_rows(view, fonts);

  ImGui::End();
  return true;
}

} // namespace nse::app
