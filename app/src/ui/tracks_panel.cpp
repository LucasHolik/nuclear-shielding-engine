#include "ui/tracks_panel.hpp"

#include "budget.hpp"
#include "results_view.hpp"
#include "run_controller.hpp"
#include "ui/edit_widgets.hpp"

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

// THE LEGEND AND THE UPLOADED VERTICES COME FROM ONE FUNCTION (D-D3), so the
// two cannot come to disagree about what a colour means.
void draw_legend()
{
  bool first = true;
  for(const TrackSpeciesColor &entry : track_species_colors())
  {
    if(!first)
      ImGui::SameLine();
    first = false;
    ImGui::TextColored(swatch(entry.color), "%s", entry.name);
  }
}

// ASCII only, like every other panel in this app: ImGui's default font is built
// with GetGlyphRangesDefault() (0x20-0xFF).
void draw_rows(const TracksView &view)
{
  constexpr ImGuiTableFlags kFlags =
      ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
      ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollX |
      ImGuiTableFlags_ScrollY;
  if(!ImGui::BeginTable("tracks", 8, kFlags, ImVec2(0.0f, 220.0f)))
    return;
  ImGui::TableSetupColumn("#");
  ImGui::TableSetupColumn("history");
  ImGui::TableSetupColumn("species");
  ImGui::TableSetupColumn("start MeV");
  ImGui::TableSetupColumn("weight");
  ImGui::TableSetupColumn("vertices");
  ImGui::TableSetupColumn("ended");
  ImGui::TableSetupColumn("truncated");
  ImGui::TableSetupScrollFreeze(0, 1);
  ImGui::TableHeadersRow();
  for(std::size_t i = 0; i < view.rows.size(); ++i)
  {
    const TrackRow &row = view.rows[i];
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::Text("%zu", i);
    ImGui::TableNextColumn();
    ImGui::Text("%llu", static_cast<unsigned long long>(row.history));
    ImGui::TableNextColumn();
    ImGui::TextColored(swatch(row.color), "%s", row.species_name);
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(
        format_value({row.start_energy_MeV, true}, 4).c_str());
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(format_value({row.start_weight, true}, 4).c_str());
    ImGui::TableNextColumn();
    ImGui::Text("%zu", row.vertices);
    // THE ONE SPELLING OF AN END REASON (`transport::track_end_name`), never a
    // second table here and never guessed from the final energy (D-D6).
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(row.end_reason);
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(row.truncated ? "yes" : "no");
  }
  ImGui::EndTable();
}

} // namespace

bool TracksPanel::draw(EditModel &model, RunController &controller,
                       bool *p_open)
{
  if(p_open != nullptr && !*p_open)
    return false;
  if(!ImGui::Begin("Tracks", p_open))
  {
    ImGui::End();
    return false;
  }

  const BoxScope boxes(boxes_, model);
  const TracksView view =
      tracks_view(controller.state(), controller.invariants(),
                  controller.frame(), controller.request());

  ImGui::SeparatorText("Picture");
  ImGui::Text("%s", track_picture_name(view.picture));
  ImGui::TextWrapped("%s", view.note.c_str());

  ImGui::SeparatorText("Budget");
  // THROUGH THE CONTROLLER'S REQUEST (C-D1): a live run is answered by the
  // publisher on its next callback and a finished one by `poll()`'s refresh.
  SnapshotRequest request = controller.request();
  if(size_box(boxes, "tracks shown at most", request.max_tracks))
    controller.request_track_budget(request.max_tracks);
  ImGui::SetItemTooltip("How many TRACKS the picture may show, in the "
                        "recorder's own ascending-history order. A history is "
                        "several tracks, so a budget can cut one in half - the "
                        "totals beside it are what say so.");

  if(!view.available)
  {
    ImGui::End();
    return true;
  }

  // THE QUANTITIES STAY DISTINCT AND NONE IS DERIVED FROM ANOTHER (G4-D7's
  // rule, inherited): a cap that cost the picture vertices and a budget that
  // showed fewer tracks are two different sentences.
  ImGui::SeparatorText("What this picture is a part of");
  ImGui::Text("history gate: %llu (the recorder records histories below it)",
              static_cast<unsigned long long>(view.history_gate));
  ImGui::Text("caps: %zu vertices per track, %zu in total",
              view.max_vertices_per_track, view.max_vertices);
  ImGui::Text("recorded: %zu tracks, %zu vertices", view.tracks_recorded,
              view.vertices_recorded);
  ImGui::Text("shown: %zu tracks, %zu vertices", view.tracks_shown,
              view.vertices_shown);
  if(view.tracks_omitted > 0)
    ImGui::TextDisabled("the display budget omitted %zu track(s)",
                        view.tracks_omitted);
  if(view.tracks_dropped > 0 || view.vertices_dropped > 0)
  {
    ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.45f, 1.0f),
                       "the caps dropped %zu track(s) and %zu vertex(es)",
                       view.tracks_dropped, view.vertices_dropped);
    ImGui::SetItemTooltip("A DIFFERENT SENTENCE from the budget's: the drop "
                          "counters cannot see which tracks went, and the "
                          "budget cannot see a track that was never recorded.");
  }

  ImGui::SeparatorText("Appearance");
  draw_legend();
  if(view.intensity.available)
    ImGui::Text("intensity: %s MeV (full) down to %s MeV (dim)",
                format_value({view.intensity.top_MeV, true}, 4).c_str(),
                format_value({view.intensity.bottom_MeV, true}, 4).c_str());
  else
    ImGui::TextDisabled("%s - every segment drawn at full intensity",
                        view.intensity.note.c_str());
  ImGui::SetItemTooltip("A SEGMENT'S energy is its END vertex's, so nothing is "
                        "interpolated across a collision. Intensity is "
                        "presentation: it carries no unit and no error bar, "
                        "and a segment outside the range is clamped.");
  ImGui::Checkbox("fade over track order", &display_.fade);
  ImGui::SetItemTooltip("A display animation over PRESENTATION time - the "
                        "recorder stores no physical time and none is "
                        "invented. Off by default, so a frozen set stays "
                        "readable throughout a long run.");
  ImGui::BeginDisabled(!display_.fade);
  ImGui::SameLine();
  ImGui::Checkbox("pause", &display_.paused);
  ImGui::SameLine();
  if(ImGui::SmallButton("reset"))
    display_.seconds = 0.0;
  double_box(boxes, "sweep seconds", display_.sweep_seconds);
  ImGui::EndDisabled();

  ImGui::SeparatorText("What the picture costs to draw");
  // NAMED DISPLAY COST, never conflated with `transport::track_reserved_bytes`,
  // which is the ENGINE's reservation and is on the Run panel (D-D6).
  ImGui::Text(
      "%zu segment(s): %s staged, %s on the GPU", view.cost.segments,
      format_bytes(static_cast<double>(view.cost.staging_bytes)).c_str(),
      format_bytes(static_cast<double>(view.cost.gpu_bytes)).c_str());
  ImGui::SetItemTooltip("The display's own cost, and not the recorder's "
                        "reservation - that figure is on the Run panel, beside "
                        "the thread count that multiplies it.");

  ImGui::SeparatorText("Tracks");
  draw_rows(view);

  ImGui::End();
  return true;
}

} // namespace nse::app
