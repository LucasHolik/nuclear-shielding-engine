#include "ui/run_panel.hpp"

#include "budget.hpp"
#include "edit_model.hpp"
#include "run_controller.hpp"
#include "ui/edit_widgets.hpp"
#include "ui/theme.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <thread>

namespace nse::app
{

namespace
{

enum class StepStatus
{
  pending,
  active,
  done,
  warning,
  failed
};

struct PhaseSteps
{
  StepStatus compile = StepStatus::pending;
  StepStatus transport = StepStatus::pending;
  StepStatus finalise = StepStatus::pending;
};

PhaseSteps derive_steps(const LiveRunView &live, bool has_invariants)
{
  PhaseSteps s;
  switch(live.state)
  {
  case RunState::idle:
    break;
  case RunState::compiling:
    s.compile = StepStatus::active;
    break;
  case RunState::running:
    s.compile = StepStatus::done;
    s.transport = StepStatus::active;
    break;
  case RunState::cancelling:
    if(live.compiling)
    {
      s.compile = StepStatus::warning;
    }
    else
    {
      s.compile = StepStatus::done;
      s.transport = StepStatus::warning;
    }
    break;
  case RunState::finished:
    s.compile = StepStatus::done;
    s.transport = live.cancelled ? StepStatus::warning : StepStatus::done;
    s.finalise = StepStatus::done;
    break;
  case RunState::failed:
    if(!has_invariants)
    {
      s.compile = StepStatus::failed;
    }
    else
    {
      s.compile = StepStatus::done;
      s.transport = StepStatus::failed;
    }
    break;
  }
  return s;
}

ImVec2 measure_step_badge(const char *label, StepStatus status,
                          const UiFonts &fonts)
{
  const bool bold =
      status == StepStatus::active || status == StepStatus::warning;
  ImFont *font = (bold && fonts.semibold != nullptr) ? fonts.semibold : nullptr;
  if(font != nullptr)
    ImGui::PushFont(font);
  const ImVec2 text_sz = ImGui::CalcTextSize(label);
  if(font != nullptr)
    ImGui::PopFont();
  const float scale = ui_scale();
  const ImVec2 pad(6.0f * scale, 3.0f * scale);
  return ImVec2(text_sz.x + pad.x * 2.0f,
                std::max(ImGui::GetFrameHeight(), text_sz.y + pad.y * 2.0f));
}

void draw_step_badge(const char *label, StepStatus status, const UiFonts &fonts)
{
  const ThemeColors &c = theme_colors();
  ImVec4 fg = c.muted_text;
  ImVec4 bg(0.16f, 0.175f, 0.21f, 0.70f);
  ImVec4 border = c.border_subtle;
  const bool bold =
      status == StepStatus::active || status == StepStatus::warning;
  switch(status)
  {
  case StepStatus::pending:
    break;
  case StepStatus::active:
    fg = ImVec4(0.95f, 0.97f, 1.0f, 1.0f);
    bg = ImVec4(c.accent.x, c.accent.y, c.accent.z, 0.35f);
    border = c.accent;
    break;
  case StepStatus::done:
    fg = c.ok_green;
    bg = ImVec4(c.ok_green.x, c.ok_green.y, c.ok_green.z, 0.16f);
    border = ImVec4(c.ok_green.x, c.ok_green.y, c.ok_green.z, 0.65f);
    break;
  case StepStatus::warning:
    fg = c.warning_amber;
    bg = ImVec4(c.warning_amber.x, c.warning_amber.y, c.warning_amber.z, 0.22f);
    border = c.warning_amber;
    break;
  case StepStatus::failed:
    fg = c.error_red;
    bg = ImVec4(c.error_red.x, c.error_red.y, c.error_red.z, 0.22f);
    border = c.error_red;
    break;
  }

  ImFont *font = (bold && fonts.semibold != nullptr) ? fonts.semibold : nullptr;
  if(font != nullptr)
    ImGui::PushFont(font);
  const ImVec2 text_sz = ImGui::CalcTextSize(label);
  const float font_size = ImGui::GetFontSize();
  if(font != nullptr)
    ImGui::PopFont();

  const float scale = ui_scale();
  const ImVec2 pad(6.0f * scale, 3.0f * scale);
  const ImVec2 pos = ImGui::GetCursorScreenPos();
  const ImVec2 box_sz(
      text_sz.x + pad.x * 2.0f,
      std::max(ImGui::GetFrameHeight(), text_sz.y + pad.y * 2.0f));
  ImDrawList *dl = ImGui::GetWindowDrawList();
  if(dl != nullptr)
  {
    const float rounding = ImGui::GetStyle().FrameRounding;
    dl->AddRectFilled(pos, ImVec2(pos.x + box_sz.x, pos.y + box_sz.y),
                      ImGui::ColorConvertFloat4ToU32(bg), rounding);
    dl->AddRect(pos, ImVec2(pos.x + box_sz.x, pos.y + box_sz.y),
                ImGui::ColorConvertFloat4ToU32(border), rounding);
    const ImVec2 text_pos(pos.x + pad.x, pos.y + (box_sz.y - text_sz.y) * 0.5f);
    dl->AddText(font, font != nullptr ? font_size : 0.0f, text_pos,
                ImGui::ColorConvertFloat4ToU32(fg), label);
  }
  ImGui::Dummy(box_sz);
}

void draw_phase_stepper(const LiveRunView &live, bool has_invariants,
                        const UiFonts &fonts)
{
  const PhaseSteps steps = derive_steps(live, has_invariants);
  const ThemeColors &c = theme_colors();
  const float kGap = 4.0f * ui_scale();
  const float line_max_x =
      ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  const float arrow_w = ImGui::CalcTextSize("->").x;

  draw_step_badge("Compile", steps.compile, fonts);

  const float transport_w =
      measure_step_badge("Transport", steps.transport, fonts).x;
  if(ImGui::GetItemRectMax().x + kGap * 2.0f + arrow_w + transport_w <=
     line_max_x)
  {
    ImGui::SameLine(0.0f, kGap);
  }
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(c.muted_text, "->");
  ImGui::SameLine(0.0f, kGap);
  draw_step_badge("Transport", steps.transport, fonts);

  const float finalise_w =
      measure_step_badge("Finalise", steps.finalise, fonts).x;
  if(ImGui::GetItemRectMax().x + kGap * 2.0f + arrow_w + finalise_w <=
     line_max_x)
  {
    ImGui::SameLine(0.0f, kGap);
  }
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(c.muted_text, "->");
  ImGui::SameLine(0.0f, kGap);
  draw_step_badge("Finalise", steps.finalise, fonts);
}

void draw_dual_progress_bar(float sim_fraction, float merged_fraction,
                            const char *overlay, const UiFonts &fonts)
{
  const ThemeColors &c = theme_colors();
  const ImGuiStyle &style = ImGui::GetStyle();
  const float scale = ui_scale();
  const float width = std::max(40.0f * scale, ImGui::GetContentRegionAvail().x);
  const float height = ImGui::GetFrameHeight();
  const ImVec2 pos = ImGui::GetCursorScreenPos();
  const ImVec2 end(pos.x + width, pos.y + height);

  const float sim_clamped = std::clamp(sim_fraction, 0.0f, 1.0f);
  const float merged_clamped =
      std::clamp(std::min(merged_fraction, sim_clamped), 0.0f, 1.0f);

  ImDrawList *dl = ImGui::GetWindowDrawList();
  if(dl != nullptr)
  {
    dl->AddRectFilled(pos, end, ImGui::GetColorU32(ImGuiCol_FrameBg),
                      style.FrameRounding);

    if(sim_clamped > 0.0f)
    {
      const ImVec4 sim_col(c.stale_blue.x, c.stale_blue.y, c.stale_blue.z,
                           0.45f);
      dl->AddRectFilled(pos, ImVec2(pos.x + width * sim_clamped, end.y),
                        ImGui::ColorConvertFloat4ToU32(sim_col),
                        style.FrameRounding);
    }
    if(merged_clamped > 0.0f)
    {
      const ImVec4 merged_col(c.run_green.x, c.run_green.y, c.run_green.z,
                              0.92f);
      dl->AddRectFilled(pos, ImVec2(pos.x + width * merged_clamped, end.y),
                        ImGui::ColorConvertFloat4ToU32(merged_col),
                        style.FrameRounding);
    }
    dl->AddRect(pos, end, ImGui::ColorConvertFloat4ToU32(c.border_subtle),
                style.FrameRounding);

    if(overlay != nullptr && *overlay != '\0')
    {
      ImFont *font = fonts.mono;
      if(font != nullptr)
        ImGui::PushFont(font);
      const ImVec2 text_sz = ImGui::CalcTextSize(overlay);
      const ImVec2 text_pos(
          pos.x + std::max(4.0f * scale, (width - text_sz.x) * 0.5f),
          pos.y + (height - text_sz.y) * 0.5f);
      dl->PushClipRect(pos, end, true);
      dl->AddText(font, ImGui::GetFontSize(), text_pos,
                  ImGui::GetColorU32(ImGuiCol_Text), overlay);
      dl->PopClipRect();
      if(font != nullptr)
        ImGui::PopFont();
    }
  }
  ImGui::Dummy(ImVec2(width, height));
}

} // namespace

bool RunPanel::has_input_errors(const EditModel &model)
{
  const BoxScope boxes(boxes_, model);
  return boxes.any_error();
}

bool RunPanel::draw(EditModel &model, RunController &controller,
                    const UiFonts &fonts, bool *open_settings_requested,
                    bool *p_open)
{
  if(p_open != nullptr && !*p_open)
    return false;
  if(!ImGui::Begin("Run", p_open))
  {
    ImGui::End();
    return false;
  }

  const BoxScope boxes(boxes_, model);
  const ThemeColors &c = theme_colors();
  const LiveRunView live = controller.live_view(model.scenario());
  const bool busy = controller.busy();

  // Concise error banner on failure.
  if(!controller.message().empty())
  {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.28f, 0.11f, 0.11f, 0.72f));
    ImGui::PushStyleColor(ImGuiCol_Border, c.error_red);
    ImGui::BeginChild("##run_error_banner", ImVec2(-1.0f, 0.0f),
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    text_wrapped_colored(c.error_red, "%s", controller.message().c_str());
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
    ImGui::Spacing();
  }

  // General scenario issues (name, histories) not tied to a specific tab.
  const std::vector<std::string> general_problems =
      model.section_problems(ScenarioSection::general);
  draw_validation_banner(general_problems);

  // Missing nuclear data libraries on this installation.
  if(!model.unavailable().empty())
  {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.26f, 0.19f, 0.09f, 0.70f));
    ImGui::PushStyleColor(ImGuiCol_Border, c.warning_amber);
    ImGui::BeginChild("##run_unavailable", ImVec2(-1.0f, 0.0f),
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    ImGui::TextColored(c.warning_amber, "Missing nuclear data:");
    for(const std::string &missing : model.unavailable())
      ImGui::TextWrapped("- %s", missing.c_str());
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
    ImGui::Spacing();
  }

  ImGui::SeparatorText("Execution");
  draw_phase_stepper(live, controller.invariants() != nullptr, fonts);
  ImGui::Spacing();

  // Dual-layer progress bar: simulated (background fill) + merged (foreground).
  const bool has_requested = live.counts.histories_requested > 0;
  const std::uint64_t denom = has_requested ? live.counts.histories_requested
                                            : model.scenario().histories;
  const float sim_fraction =
      (!has_requested || live.state == RunState::compiling)
          ? 0.0f
          : static_cast<float>(live.simulated_rates.fraction);
  const float merged_fraction =
      (!has_requested || live.state == RunState::compiling)
          ? 0.0f
          : static_cast<float>(live.merged_rates.fraction);

  char overlay[64];
  if(live.state == RunState::compiling ||
     (live.state == RunState::cancelling && live.compiling))
  {
    std::snprintf(overlay, sizeof(overlay), "Compiling scenario...");
  }
  else
  {
    std::snprintf(
        overlay, sizeof(overlay), "%llu / %llu",
        static_cast<unsigned long long>(live.counts.histories_simulated),
        static_cast<unsigned long long>(denom));
  }
  draw_dual_progress_bar(sim_fraction, merged_fraction, overlay, fonts);
  ImGui::SetItemTooltip("Light fill: simulated histories in flight.\n"
                        "Green fill: merged histories folded into tallies.");

  if(fonts.mono != nullptr)
    ImGui::PushFont(fonts.mono);
  ImGui::TextWrapped(
      "%llu / %llu simulated \xc2\xb7 %llu / %llu chunks merged \xc2\xb7 %u "
      "worker%s",
      static_cast<unsigned long long>(live.counts.histories_simulated),
      static_cast<unsigned long long>(denom),
      static_cast<unsigned long long>(live.counts.chunks_merged),
      static_cast<unsigned long long>(live.counts.chunks_total),
      live.counts.active_workers, live.counts.active_workers == 1 ? "" : "s");
  if(fonts.mono != nullptr)
    ImGui::PopFont();

  if(live.state == RunState::cancelling)
  {
    if(live.compiling)
    {
      text_wrapped_colored(c.warning_amber, "%s",
                           live.apply_pending
                               ? "Restarting after compilation stops..."
                               : "Stopping compilation...");
    }
    else if(live.apply_pending)
    {
      text_wrapped_colored(c.warning_amber,
                           "Restarting with the edited scenario...");
    }
    else
    {
      text_wrapped_colored(
          c.warning_amber,
          "Stopping at next history boundary (keeping completed chunks)...");
    }
  }
  else if(live.state == RunState::finished && live.cancelled)
  {
    text_wrapped_colored(c.warning_amber, "%s",
                         live.counts.histories_merged > 0
                             ? "Stopped short - completed chunks kept."
                             : "Stopped before the first chunk completed.");
  }

  ImGui::Spacing();
  if(ImGui::BeginTable("##run_metrics", 3, ImGuiTableFlags_SizingStretchSame))
  {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextColored(c.muted_text, "Elapsed");
    ImGui::TableNextColumn();
    ImGui::TextColored(c.muted_text, "Rate");
    ImGui::TableNextColumn();
    ImGui::TextColored(c.muted_text, "ETA");

    ImGui::TableNextRow();
    if(fonts.mono != nullptr)
      ImGui::PushFont(fonts.mono);
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(format_duration(live.live_elapsed_seconds).c_str());
    ImGui::TableNextColumn();
    const RunRates &rate_src = live.simulated_rates.rate_available
                                   ? live.simulated_rates
                                   : live.merged_rates;
    if(rate_src.rate_available)
      ImGui::Text("%.1f /s", rate_src.histories_per_second);
    else
      ImGui::TextUnformatted("-");
    ImGui::TableNextColumn();
    if(live.simulated_rates.eta_available)
      ImGui::TextUnformatted(
          format_duration(live.simulated_rates.eta_seconds).c_str());
    else
      ImGui::TextUnformatted("-");
    if(fonts.mono != nullptr)
      ImGui::PopFont();
    ImGui::EndTable();
  }

  ImGui::SeparatorText("Run settings");
  const unsigned hw_cores = std::max(1u, std::thread::hardware_concurrency());
  if(begin_form_table("##run_params"))
  {
    form_label("Histories",
               "Total source particle histories to simulate in this run.");
    u64_box(boxes, "##run_histories", model.edit().histories, fonts.mono,
            "Histories");

    form_label("Threads",
               "Worker threads for parallel simulation (0 = Auto, uses all "
               "detected hardware cores).");
    ImGui::BeginDisabled(busy);
    unsigned_box(boxes, "##run_threads", controller.parameters().threads,
                 fonts.mono, "Threads");
    ImGui::EndDisabled();
    if(controller.parameters().threads == 0)
      text_wrapped_disabled("Auto (%u cores)", hw_cores);

    form_label("Seed",
               "Deterministic random-number seed. Each history uses an "
               "independent substream, so results stay identical across "
               "thread counts.");
    u64_box(boxes, "##seed", model.edit().seed, fonts.mono, "Seed");

    form_label("Chunk",
               "Histories per work chunk. Defines the fixed left-fold "
               "summation order; different chunk sizes can alter the "
               "least-significant digits of tallies and uncertainties. "
               "Default 1024 matches the CLI.");
    ImGui::BeginDisabled(busy);
    u64_box(boxes, "##chunk", controller.parameters().chunk, fonts.mono,
            "Chunk");
    ImGui::EndDisabled();

    ImGui::EndTable();
  }

  ImGui::SeparatorText("Memory Budget");
  const sim::RunFootprint footprint =
      sim::run_footprint(model.scenario(), controller.options());
  const double ceiling = controller.budget().ceiling_bytes;
  const double ratio = ceiling > 0.0 ? footprint.total_bytes / ceiling : 0.0;
  const ImVec4 mem_color = ratio >= 1.0   ? c.error_red
                           : ratio >= 0.8 ? c.warning_amber
                                          : c.ok_green;
  const std::string mem_overlay =
      format_bytes(footprint.total_bytes) + " / " + format_bytes(ceiling);
  ImGui::PushStyleColor(ImGuiCol_PlotHistogram, mem_color);
  ImGui::ProgressBar(std::clamp(static_cast<float>(ratio), 0.0f, 1.0f),
                     ImVec2(-1.0f, ImGui::GetFrameHeight()),
                     mem_overlay.c_str());
  ImGui::PopStyleColor();
  ImGui::SetItemTooltip("Estimated run memory across worker tally copies and "
                        "the track recorder buffer.");

  if(footprint.total_bytes > 0.0)
  {
    text_wrapped_disabled("Estimated across %llu worker/master %s",
                          static_cast<unsigned long long>(footprint.copies),
                          footprint.copies == 1 ? "copy" : "copies");
  }
  if(ImGui::SmallButton("Settings..."))
  {
    if(open_settings_requested != nullptr)
      *open_settings_requested = true;
  }
  ImGui::SetItemTooltip("Configure memory budget and application settings.");
  const std::string over_budget = controller.refuse_footprint(model.scenario());
  if(!over_budget.empty())
    text_wrapped_colored(c.error_red, "%s", over_budget.c_str());
  if(!controller.budget().message.empty())
    text_wrapped_colored(c.warning_amber, "%s",
                         controller.budget().message.c_str());

  ImGui::End();
  return true;
}

} // namespace nse::app
