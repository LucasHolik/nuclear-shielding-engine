#include "ui/physics_panel.hpp"

#include "ui/edit_widgets.hpp"

#include "nse/transport/transport_loop.hpp"

#include <imgui.h>

#include <cmath>
#include <limits>
#include <string>

namespace nse::app
{

namespace
{

constexpr Choice<sim::CouplingMode> kCoupling[] = {
    {sim::CouplingMode::kerma, "kerma (charged secondaries deposit locally)"},
    {sim::CouplingMode::coupled, "coupled (electrons are transported)"},
};

constexpr Choice<transport::MsModel> kMsModels[] = {
    {transport::MsModel::goudsmit_saunderson, "Goudsmit-Saunderson"},
    {transport::MsModel::highland, "Highland"},
};

// A value that is either OFF (+inf) or a number, as a checkbox and a box.
//
// THE CHECKBOX IS THE HONEST CONTROL and the reason the reader refuses a typed
// "inf" everywhere: `w_cut`, `k_cut` and `electron_s_max` are the only three
// fields a scenario file may carry a non-finite in, and in all three +inf means
// "no restriction" rather than a magnitude. So the mode is a switch and the
// number is a number - and switching it off REMEMBERS nothing, which is the one
// thing to know: turning it back on starts from the default below rather than
// from what was there before, because a scenario file has nowhere to keep the
// value of a switch that is off.
void optional_cut(const BoxScope &boxes, const char *label, double &field,
                  double when_switched_on)
{
  bool restricted = std::isfinite(field);
  if(ImGui::Checkbox(label, &restricted))
  {
    field =
        restricted ? when_switched_on : std::numeric_limits<double>::infinity();
  }
  if(!restricted)
  {
    ImGui::SameLine();
    ImGui::TextDisabled("(off: no restriction)");
    return;
  }
  ImGui::SameLine();
  double_box(boxes, (std::string("##") + label).c_str(), field);
}

} // namespace

bool PhysicsPanel::draw(EditModel &model, bool *p_open)
{
  if(p_open != nullptr && !*p_open)
    return false;
  if(!ImGui::Begin("Physics & VR", p_open))
  {
    ImGui::End();
    return false;
  }

  // THE BOXES THIS PANEL IS DRAWING, TIED TO THE SCENARIO THEY BELONG TO
  // (G5e-D3). Building the scope is what drops a refused entry and its message
  // when a Revert, a New or an Open has replaced every field at once; it is
  // also the only way to reach a box, so this is a rule a panel cannot forget.
  const BoxScope boxes(boxes_, model);

  sim::PhysicsSpec &physics = model.edit().physics;

  ImGui::SeparatorText("Transport");
  ImGui::Checkbox("photon cascade", &physics.photon_cascade);
  ImGui::SetItemTooltip("Atomic relaxation after a photoelectric absorption. "
                        "Needs relaxation.bin.");
  enum_combo("coupling", kCoupling, physics.coupling);
  ImGui::Checkbox("neutron transport", &physics.neutrons);
  ImGui::SetItemTooltip("Off by default in the cask preset (N5-D8(b)). A "
                        "neutron source with this off is a contradiction the "
                        "Run panel lists rather than a run that quietly does "
                        "nothing.");
  double_box(boxes, "energy cutoff (MeV)", physics.energy_cutoff_MeV);
  double_box(boxes, "production cutoff (MeV)", physics.production_cutoff_MeV);

  // THE ELECTRON SET, UNDER ITS OWN HEADER because it is consumed only when the
  // run actually transports charged particles - a coupled run, or an
  // electron/positron source (docs/scenario_format.md 3.5). Shown always, since
  // the file carries the keys always and a user setting them up before flipping
  // the coupling is doing something reasonable.
  if(ImGui::CollapsingHeader("Electron switches (advanced)"))
  {
    sim::ElectronSwitches &e = physics.electrons;

    // D13'S ONE CLICK. The action is a core function with a case that asserts
    // it field by field; this is the button, and the label beside it is the
    // model's own answer rather than a flag this panel keeps.
    if(ImGui::Button("Recommended production set"))
      apply_recommended_electron_switches(model.edit());
    ImGui::SetItemTooltip("w_cut = k_cut = 0.01 MeV, Goudsmit-Saunderson with "
                          "the mixed split at mu_cut = 0.9, exact boundaries, "
                          "straggling and in-flight annihilation. The ENGINE "
                          "defaults are deliberately not this, so every "
                          "committed regression keeps its meaning.");
    ImGui::SameLine();
    if(has_recommended_electron_switches(model.scenario()))
      ImGui::TextDisabled("(in force)");
    else
      ImGui::TextDisabled("(not in force)");

    optional_cut(boxes, "restrict w_cut", e.w_cut_MeV, 0.01);
    optional_cut(boxes, "restrict k_cut", e.k_cut_MeV, 0.01);
    double_box(boxes, "f_max", e.f_max);
    ImGui::Checkbox("multiple scattering", &e.ms);
    ImGui::BeginDisabled(!e.ms);
    enum_combo("MS model", kMsModels, e.ms_model);
    // THE THIRD FIELD THAT ADMITS +INF, and it gets the same control as the two
    // above rather than a plain box: +inf here is "no step cap" and is the
    // third key the file format spells as `inf` (scenario_validate.cpp, and
    // this file's own header says so). `read_double` refuses a typed "inf"
    // everywhere, so a plain box could show a scenario that arrived with no
    // step cap and could never put one back once the number had been touched -
    // a value the format carries that the app could read and not write. What it
    // starts from when switched on is the ENGINE's default, read rather than
    // transcribed.
    //
    // IN TRANSPORT MEAN FREE PATHS AND NOT IN cm, which is what the label said
    // until the second review pass. `electron_s_max` is "the maximum path
    // length per step in transport mean-free-path units" (transport_loop.hpp,
    // and docs/scenario_format.md 3.5 says the same in its own row) -
    // equivalently a cap on <1 - cos theta> per step. A length unit on it
    // invites a user to type the thickness of their shield into a box that
    // means something else entirely, and 0.3 is the engine's default because it
    // is a THIRD of a transport mfp, not three millimetres.
    optional_cut(boxes, "restrict s_max (transport mfp)", e.s_max,
                 sim::ElectronSwitches{}.s_max);
    double_box(boxes, "mu_cut", e.mu_cut);
    ImGui::SetItemTooltip("-1 is the documented 'off'. Above it, the elastic "
                          "channel splits into a condensed soft cone and hard "
                          "single scatters - which needs Goudsmit-Saunderson "
                          "and a coupled run; the Run panel says so if not.");
    ImGui::Checkbox("exact boundaries", &e.exact_boundaries);
    ImGui::EndDisabled();
    ImGui::Checkbox("straggling", &e.straggling);
    ImGui::Checkbox("in-flight annihilation", &e.in_flight_annihilation);
  }

  ImGui::SeparatorText("Variance reduction");
  sim::VrSpec &vr = model.edit().vr;
  ImGui::Checkbox("implicit capture", &vr.implicit_capture);
  ImGui::Checkbox("roulette", &vr.roulette);
  ImGui::BeginDisabled(!vr.roulette);
  double_box(boxes, "roulette weight", vr.roulette_weight);
  double_box(boxes, "roulette survival", vr.roulette_survival);
  ImGui::EndDisabled();
  double_box(boxes, "weight cutoff", vr.weight_cutoff);
  ImGui::TextDisabled("Per-cell importances are edited in Geometry, where a "
                      "user thinks about them.");

  ImGui::End();
  return true;
}

} // namespace nse::app
