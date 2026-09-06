#include "ui/run_panel.hpp"

#include "run_controller.hpp"

#include <imgui.h>

#include <cstdint>
#include <cstdio>
#include <string>

namespace nse::app
{

namespace
{

// A u64 box. ImGui's InputScalar writes through the pointer, which is exactly
// what `controller.parameters()` hands out, so nothing is copied back and forth
// and there is no second place a typed number can be lost.
void u64_input(const char *label, std::uint64_t *value, std::uint64_t step)
{
  ImGui::InputScalar(label, ImGuiDataType_U64, value, &step, nullptr, "%llu");
}

} // namespace

bool RunPanel::draw(RunController &controller)
{
  if(!ImGui::Begin("Run"))
  {
    ImGui::End();
    return false;
  }

  const bool busy = controller.busy();
  const RunRates rates = controller.rates();
  const sim::RunProgress &progress = controller.progress();

  // ASCII only: ImGui's default font is built with GetGlyphRangesDefault()
  // (0x20-0xFF), so anything above Latin-1 renders as the fallback glyph.
  ImGui::TextWrapped("Scenario '%s'", controller.scenario().name.c_str());
  ImGui::Text("State: %s", run_state_name(controller.state()));

  ImGui::Separator();

  // The four parameters. Two of them are SCENARIO fields and two are
  // RunOptions, which is why the seed box costs a recompile and the thread box
  // does not - a fact about the engine, stated at RunParameters. None of them
  // is editable while a run is in flight: the controller reads them once, at
  // start().
  ImGui::BeginDisabled(busy);
  RunParameters &parameters = controller.parameters();
  u64_input("histories", &parameters.histories, 1000);
  u64_input("seed", &parameters.seed, 1);
  int threads = static_cast<int>(parameters.threads);
  if(ImGui::InputInt("threads", &threads))
    parameters.threads = static_cast<unsigned>(threads < 0 ? 0 : threads);
  ImGui::SetItemTooltip("0 uses every core. Threads do not change the answer "
                        "(V-P9a) - only how long it takes.");
  u64_input("chunk", &parameters.chunk, 128);
  ImGui::SetItemTooltip("Histories per chunk. This SELECTS the summation "
                        "order: two runs at different chunk sizes differ in "
                        "the last ulps of every error bar.");
  ImGui::EndDisabled();

  ImGui::Separator();

  ImGui::BeginDisabled(busy);
  if(ImGui::Button("Run"))
    controller.start();
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::BeginDisabled(!busy);
  if(ImGui::Button("Stop"))
    controller.request_stop();
  ImGui::EndDisabled();
  ImGui::SetItemTooltip("A cancel is polled before each chunk claim, so the "
                        "run ends on the next chunk boundary rather than at "
                        "once.");

  // The bar and its own label, which is the counter rather than a percentage
  // the bar already draws.
  char overlay[64];
  std::snprintf(overlay, sizeof(overlay), "%llu / %llu histories",
                static_cast<unsigned long long>(progress.histories_done),
                static_cast<unsigned long long>(progress.histories_requested));
  ImGui::ProgressBar(static_cast<float>(rates.fraction), ImVec2(-1.0f, 0.0f),
                     overlay);

  ImGui::Text("elapsed: %s", format_duration(progress.seconds).c_str());
  ImGui::SameLine();
  // NOT AVAILABLE IS A STATE A PANEL DRAWS, not a zero it prints: a rate over
  // no histories or no seconds is not a slow run, it is no measurement.
  if(rates.rate_available)
    ImGui::Text("| %.1f histories/s", rates.histories_per_second);
  else
    ImGui::TextUnformatted("| rate: -");
  ImGui::SameLine();
  if(rates.eta_available)
    ImGui::Text("| eta %s", format_duration(rates.eta_seconds).c_str());
  else
    ImGui::TextUnformatted("| eta: -");

  if(controller.state() == RunState::cancelling)
  {
    ImGui::TextWrapped("Stopping - the run ends when the chunk in flight has "
                       "merged.");
  }

  if(!controller.message().empty())
  {
    ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.45f, 1.0f), "%s",
                       controller.message().c_str());
  }

  // The run's own numbers, which no observer is ever handed: the energy audit
  // is the DRIVER's, not any tally's, and it reaches the app on the RunResult
  // when the run ends. The rest of what a finished run has to say is the
  // Results panel's, at G5c.
  if(const auto &result = controller.result(); result.has_value())
  {
    ImGui::Separator();
    ImGui::Text("%llu histories in %s%s",
                static_cast<unsigned long long>(result->histories),
                format_duration(result->seconds).c_str(),
                result->cancelled ? " (stopped short)" : "");
    ImGui::Text("energy balance residual: %.3e MeV/history",
                result->energy_balance_residual());
  }

  ImGui::End();
  return true;
}

} // namespace nse::app
