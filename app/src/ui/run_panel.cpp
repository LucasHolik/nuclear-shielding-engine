#include "ui/run_panel.hpp"

#include "budget.hpp"
#include "edit_model.hpp"
#include "run_controller.hpp"
#include "ui/edit_widgets.hpp"

#include <imgui.h>

#include <cstdint>
#include <cstdio>
#include <string>

namespace nse::app
{

bool RunPanel::draw(EditModel &model, RunController &controller, bool *p_open)
{
  if(p_open != nullptr && !*p_open)
    return false;
  if(!ImGui::Begin("Run", p_open))
  {
    ImGui::End();
    return false;
  }

  // THE BOXES THIS PANEL IS DRAWING, TIED TO THE SCENARIO THEY BELONG TO
  // (G5e-D3). Building the scope is what drops a refused entry and its message
  // when a Revert, a New or an Open has replaced every field at once; it is
  // also the only way to reach a box, so this is a rule a panel cannot forget.
  const BoxScope boxes(boxes_, model);

  const bool busy = controller.busy();
  const RunRates rates = controller.rates();
  const sim::RunProgress &progress = controller.progress();

  // ASCII only: ImGui's default font is built with GetGlyphRangesDefault()
  // (0x20-0xFF), so anything above Latin-1 renders as the fallback glyph.
  ImGui::TextWrapped("Scenario '%s'%s", model.scenario().name.c_str(),
                     model.dirty() ? " *" : "");
  ImGui::Text("State: %s", run_state_name(controller.state()));

  ImGui::Separator();

  // THE FOUR PARAMETERS, AND TWO OF THEM ARE THE SCENARIO'S (G5d-D2).
  // `histories` and `seed` are fields of the model - the same fields the file
  // carries and the same two an edit writes - so the seed box costs a recompile
  // and the thread box does not. All four go through G5d-D3's reader: a typed
  // "-1" is refused at the box, never wrapped and never clamped.
  //
  // THE SCENARIO'S TWO STAY EDITABLE WHILE A RUN IS IN FLIGHT, because editing
  // during a run is what Apply is for (D11): the edit lands in the model, which
  // IS the pending scenario, and reaches nothing the worker is holding. The
  // RunOptions two are greyed, because the controller read them at start() and
  // a box that pretended otherwise would be a control that does nothing.
  u64_box(boxes, "histories", model.edit().histories);
  u64_box(boxes, "seed", model.edit().seed);
  ImGui::BeginDisabled(busy);
  RunParameters &parameters = controller.parameters();
  unsigned_box(boxes, "threads", parameters.threads);
  ImGui::SetItemTooltip("0 uses every core. Threads do not change the answer "
                        "(V-P9a) - only how long it takes.");
  u64_box(boxes, "chunk", parameters.chunk);
  ImGui::SetItemTooltip("Histories per chunk. This SELECTS the summation "
                        "order: two runs at different chunk sizes differ in "
                        "the last ulps of every error bar.");
  ImGui::EndDisabled();

  ImGui::Separator();

  // WHAT THIS RUN WILL COST, BEFORE IT IS STARTED (G5-D6, G5d-D6). Every figure
  // here is `sim::run_footprint`'s - the same function the CLI's pre-run block
  // prints from and the same one the refusal below is computed on, so the
  // number a user is told and the number they are refused with cannot differ.
  const sim::RunFootprint footprint =
      sim::run_footprint(model.scenario(), controller.options());
  if(footprint.total_bytes > 0.0)
  {
    ImGui::Text("footprint: %s across %llu copies",
                format_bytes(footprint.total_bytes).c_str(),
                static_cast<unsigned long long>(footprint.copies));
    ImGui::SetItemTooltip("The reduction holds one copy of every mesh and "
                          "recorder per pool slot as well as the master, so "
                          "the thread count multiplies what a mesh costs.");
  }
  // REFUSED, NOT WARNED: the button is greyed on the same function `start()`
  // fails with, so the affordance and the refusal cannot come apart.
  const std::string over_budget = controller.refuse_footprint(model.scenario());
  if(!over_budget.empty())
  {
    ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.45f, 1.0f), "%s",
                       over_budget.c_str());
  }
  if(!controller.budget().message.empty())
    ImGui::TextWrapped("%s", controller.budget().message.c_str());

  ImGui::Separator();

  // RUN IS GREYED ON THE SCENARIO'S OWN PROBLEMS AND NOT ON THE OTHER LIST
  // (G5d-D4): a rule the user can fix by typing blocks the button; a library
  // that did not load is a condition of this installation, and the refusal for
  // it comes from compile(), through the controller's message. It is greyed on
  // the memory ceiling too, which is the enforcement G3-O4 handed to the GUI.
  const bool runnable = model.runnable() && over_budget.empty();
  ImGui::BeginDisabled(busy || !runnable);
  if(ImGui::Button("Run"))
    controller.start(model.scenario());
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::BeginDisabled(!busy);
  if(ImGui::Button("Stop"))
    controller.request_stop();
  ImGui::EndDisabled();
  ImGui::SetItemTooltip("A cancel is polled before each chunk claim, so the "
                        "run ends on the next chunk boundary rather than at "
                        "once.");
  ImGui::SameLine();

  // APPLY, WITH THE CONFIRM D11 ASKS FOR. Results belong to exactly one
  // scenario, so restarting is the honest answer to an edit made mid-run - and
  // it throws away a run that is under way, which is what the popup is for. The
  // sequence after the confirm is the controller's (cancel, wait, replace,
  // restart, in that order, spread over frames rather than blocking one).
  ImGui::BeginDisabled(!busy || !runnable);
  if(ImGui::Button("Apply & restart"))
    ImGui::OpenPopup("Apply?");
  ImGui::EndDisabled();
  ImGui::SetItemTooltip("Stop this run and start again with the edited "
                        "scenario. The run in flight is discarded.");
  if(ImGui::BeginPopupModal("Apply?", nullptr,
                            ImGuiWindowFlags_AlwaysAutoResize))
  {
    ImGui::TextWrapped("Stop the run in flight and start again with the "
                       "edited scenario? The histories run so far are "
                       "discarded - a result belongs to one scenario.");
    if(ImGui::Button("Apply"))
    {
      controller.request_apply(model.scenario());
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if(ImGui::Button("Cancel"))
      ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }

  // The bar and its own label, which is the counter rather than a percentage
  // the bar already draws.
  //
  // BEFORE THE FIRST RUN THERE IS NO PROGRESS TO DRAW, and that is not the same
  // question `run_rates` answers. `histories_requested` is filled in by
  // `start()`, so a zero denominator here means "nothing has been asked for
  // yet" - where `run_rates` reads a zero denominator as a run OF no histories
  // and calls it complete (a case pins that, and it is right for a run). Drawn
  // straight through, the app opened on a full bar reading "0 / 0 histories".
  // So the denominator falls back to the box above it, which is the count a Run
  // would ask for, and the bar to empty. The controller held this number itself
  // until G5d-D2 retired `histories` from `RunParameters`.
  const bool asked = progress.histories_requested > 0;
  char overlay[64];
  std::snprintf(
      overlay, sizeof(overlay), "%llu / %llu histories",
      static_cast<unsigned long long>(progress.histories_done),
      static_cast<unsigned long long>(asked ? progress.histories_requested
                                            : model.scenario().histories));
  ImGui::ProgressBar(asked ? static_cast<float>(rates.fraction) : 0.0f,
                     ImVec2(-1.0f, 0.0f), overlay);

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
    ImGui::TextWrapped(
        "%s", controller.apply_pending()
                  ? "Restarting - the edited scenario starts when the chunk in "
                    "flight has merged."
                  : "Stopping - the run ends when the chunk in flight has "
                    "merged.");
  }

  if(!controller.message().empty())
  {
    ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.45f, 1.0f), "%s",
                       controller.message().c_str());
  }

  // THE TWO LISTS, DRAWN AS THE TWO DIFFERENT THINGS THEY ARE (G5d-D4). The
  // first is what a user can fix by typing and is what greys Run; the second is
  // what this installation cannot serve, and reads as the machine problem it
  // is. Both come off the model, which recomputes them every frame - the panel
  // lists them and decides nothing.
  if(!model.problems().empty())
  {
    ImGui::SeparatorText("Scenario problems");
    for(const std::string &problem : model.problems())
      ImGui::TextWrapped("- %s", problem.c_str());
  }
  if(!model.unavailable().empty())
  {
    ImGui::SeparatorText("Not available in this installation");
    for(const std::string &missing : model.unavailable())
      ImGui::TextWrapped("- %s", missing.c_str());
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
