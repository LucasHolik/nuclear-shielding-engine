#include "ui/tracks_panel.hpp"

#include "budget.hpp"
#include "results_view.hpp"
#include "run_controller.hpp"
#include "ui/edit_widgets.hpp"
#include "ui/theme.hpp"

#include "nse/sim/simulation.hpp"
#include "nse/transport/track_recorder.hpp"

#include <imgui.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>

namespace nse::app
{

namespace
{

constexpr Choice<TracksPanel::SpeciesFilter> kSpeciesFilters[] = {
    {TracksPanel::SpeciesFilter::all, "All"},
    {TracksPanel::SpeciesFilter::photon, "Photon"},
    {TracksPanel::SpeciesFilter::electron, "Electron"},
    {TracksPanel::SpeciesFilter::positron, "Positron"},
    {TracksPanel::SpeciesFilter::neutron, "Neutron"},
};

void sanitise_track_caps(transport::TrackCaps &caps)
{
  constexpr transport::TrackCaps kDefaults{};
  if(caps.max_histories == 0)
    caps.max_histories = kDefaults.max_histories;
  if(caps.max_vertices_per_track == 0)
    caps.max_vertices_per_track = kDefaults.max_vertices_per_track;
  if(caps.max_vertices == 0)
    caps.max_vertices = kDefaults.max_vertices;
}

double track_reserve_bytes(const transport::TrackCaps &caps)
{
  constexpr std::size_t kPerVertex =
      sizeof(transport::Track) + sizeof(transport::TrackVertex);
  if(caps.max_vertices <= std::numeric_limits<std::size_t>::max() / kPerVertex)
    return static_cast<double>(transport::track_reserved_bytes(caps));
  return static_cast<double>(caps.max_vertices) *
         static_cast<double>(kPerVertex);
}

bool row_matches_filter(const TrackRow &row, TracksPanel::SpeciesFilter filter)
{
  using SF = TracksPanel::SpeciesFilter;
  using PT = transport::ParticleType;
  switch(filter)
  {
  case SF::all:
    return true;
  case SF::photon:
    return row.species == PT::photon;
  case SF::electron:
    return row.species == PT::electron;
  case SF::positron:
    return row.species == PT::positron;
  case SF::neutron:
    return row.species == PT::neutron;
  }
  return true;
}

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

void draw_rows(const TracksView &view, const UiFonts &fonts,
               TracksPanel::SpeciesFilter filter,
               std::optional<std::size_t> &selected_row)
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
    if(!row_matches_filter(row, filter))
      continue;
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    const bool is_selected = selected_row.has_value() && *selected_row == i;
    if(fonts.mono != nullptr)
      ImGui::PushFont(fonts.mono);
    const std::string row_label =
        std::to_string(i) + "##track_row_" + std::to_string(i);
    if(ImGui::Selectable(row_label.c_str(), is_selected,
                         ImGuiSelectableFlags_SpanAllColumns))
    {
      if(is_selected)
        selected_row.reset();
      else
        selected_row = i;
    }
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

bool TracksPanel::has_input_errors(const EditModel &model)
{
  const BoxScope boxes(boxes_, model);
  return boxes.any_error();
}

bool TracksPanel::draw(EditModel &model, RunController &controller,
                       const UiFonts &fonts, bool *p_open, bool *run_requested)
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
  const bool can_start =
      model.runnable() && controller.refuse_footprint(model.scenario()).empty();

  if(selected_track_row_.has_value() &&
     *selected_track_row_ >= view.rows.size())
  {
    selected_track_row_.reset();
  }

  if(live.stale)
  {
    draw_stale_banner(
        "Tracks are out of date - scenario has changed since this run.",
        run_requested, "Re-run##tracks_stale_rerun", can_start);
  }

  // Scenario authoring section (always editable so zero caps cannot deadlock).
  ImGui::SeparatorText("Recording (scenario - requires Apply/Re-run)");
  draw_validation_banner(model.tracks_problems());

  sim::TrackSpec &tracks = model.edit().tracks;
  if(ImGui::Checkbox("Record particle tracks", &tracks.enabled) &&
     tracks.enabled)
  {
    sanitise_track_caps(tracks.caps);
    boxes.erase_prefix("##rec_cap_");
  }
  if(begin_form_table("##tracks_recording"))
  {
    form_label("Max histories");
    u64_box(boxes, "##rec_cap_hist", tracks.caps.max_histories, fonts.mono,
            "Max histories");
    form_label("Max vertices / track");
    size_box(boxes, "##rec_cap_v_track", tracks.caps.max_vertices_per_track,
             fonts.mono, "Max vertices per track");
    form_label("Max total vertices",
               "Preallocated per worker and master recorder. Total memory is "
               "checked against the configured memory budget before running.");
    size_box(boxes, "##rec_cap_v_total", tracks.caps.max_vertices, fonts.mono,
             "Max total vertices");
    ImGui::EndTable();
  }
  {
    const double per_copy = track_reserve_bytes(tracks.caps);
    const sim::RunFootprint run =
        sim::run_footprint(model.scenario(), controller.options());
    if(tracks.enabled)
    {
      text_wrapped_disabled("Reserved: %s/copy (%s across %llu copies)",
                            format_bytes(per_copy).c_str(),
                            format_bytes(run.track_bytes_per_copy *
                                         static_cast<double>(run.copies))
                                .c_str(),
                            static_cast<unsigned long long>(run.copies));
    }
    else
    {
      text_wrapped_disabled("Recorder off (would reserve %s/copy if enabled)",
                            format_bytes(per_copy).c_str());
    }
  }
  ImGui::Spacing();

  if(controller.working_preview() &&
     draw_working_preview_notice("##tracks_preview_notice"))
  {
    controller.show_working_preview(false);
  }

  // Clean empty state when recording is off and no recorded run exists.
  if(!model.scenario().tracks.enabled && !view.available)
  {
    ImGui::SeparatorText("Status");
    text_wrapped_disabled("Track recording is disabled for this scenario.");
    if(ImGui::Button("Enable track recording"))
    {
      tracks.enabled = true;
      sanitise_track_caps(tracks.caps);
      boxes.erase_prefix("##rec_cap_");
    }
    ImGui::End();
    return true;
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
  ImGui::TextWrapped(
      "%s", capitalise_label(track_picture_name(view.picture)).c_str());
  if(view.picture == TrackPicture::recording_off)
  {
    ImGui::TextWrapped(
        "%s", tracks.enabled
                  ? "The compiled run did not record tracks. Re-run to record."
                  : "The compiled run did not record tracks.");
  }
  else
  {
    ImGui::TextWrapped("%s", view.note.c_str());
  }
  if(view.picture == TrackPicture::no_run && tracks.enabled && !in_flight &&
     run_requested != nullptr)
  {
    ImGui::BeginDisabled(!can_start);
    if(ImGui::SmallButton("Run##tracks_empty_run"))
      *run_requested = true;
    ImGui::EndDisabled();
    if(!can_start)
      ImGui::SetItemTooltip("Fix validation or memory issues before running.");
  }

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
               "simulation recorder caps above.");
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
                "recorder caps above were reached.");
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
  if(display_.sweep_seconds <= 0.0)
  {
    text_wrapped_colored(c.warning_amber,
                         "Sweep duration must be greater than 0 s.");
  }
  ImGui::Unindent(14.0f * scale);
  ImGui::EndDisabled();

  ImGui::SeparatorText("Display memory");
  ImGui::TextDisabled("Buffer usage");
  help_marker("Display buffer memory only; simulation recorder memory is "
              "shown in Recording above and in the Run panel.");
  ImGui::TextWrapped(
      "%zu segments (%s staged, %s GPU)", view.cost.segments,
      format_bytes(static_cast<double>(view.cost.staging_bytes)).c_str(),
      format_bytes(static_cast<double>(view.cost.gpu_bytes)).c_str());

  ImGui::SeparatorText("Tracks");
  if(begin_form_table("##tracks_filter"))
  {
    form_label("Filter species");
    enum_combo("##species_filter", kSpeciesFilters, species_filter_);
    ImGui::EndTable();
  }
  if(species_filter_ != SpeciesFilter::all)
  {
    std::size_t matching = 0;
    for(const TrackRow &row : view.rows)
    {
      if(row_matches_filter(row, species_filter_))
        ++matching;
    }
    text_wrapped_disabled("Showing %zu of %zu tracks", matching,
                          view.rows.size());
  }
  draw_rows(view, fonts, species_filter_, selected_track_row_);
  if(selected_track_row_.has_value() && *selected_track_row_ < view.rows.size())
  {
    const TrackRow &sel = view.rows[*selected_track_row_];
    text_wrapped_disabled("Selected #%zu: history %llu (%s, %zu vertices, %s)",
                          *selected_track_row_,
                          static_cast<unsigned long long>(sel.history),
                          sel.species_name, sel.vertices, sel.end_reason);
    if(ImGui::SmallButton("Clear selection##tracks_clear_row"))
      selected_track_row_.reset();
  }

  ImGui::End();
  return true;
}

} // namespace nse::app
