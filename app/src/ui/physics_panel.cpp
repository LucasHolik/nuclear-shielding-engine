#include "ui/physics_panel.hpp"

#include "ui/edit_widgets.hpp"
#include "ui/theme.hpp"

#include "nse/transport/transport_loop.hpp"

#include <imgui.h>

#include <cfloat>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

namespace nse::app
{

namespace
{

constexpr Choice<sim::CouplingMode> kCoupling[] = {
    {sim::CouplingMode::kerma, "Kerma (local charged-particle deposition)"},
    {sim::CouplingMode::coupled, "Coupled (transport secondary electrons)"},
};

constexpr Choice<transport::MsModel> kMsModels[] = {
    {transport::MsModel::goudsmit_saunderson, "Goudsmit-Saunderson"},
    {transport::MsModel::highland, "Highland"},
};

void optional_cut_row(const BoxScope &boxes, const char *label, double &field,
                      double when_switched_on, ImFont *mono_font,
                      const char *tooltip = nullptr)
{
  form_label(label, tooltip);
  bool restricted = std::isfinite(field);
  if(ImGui::Checkbox((std::string("##chk_") + label).c_str(), &restricted))
  {
    field =
        restricted ? when_switched_on : std::numeric_limits<double>::infinity();
  }
  ImGui::SameLine();
  if(!restricted)
  {
    ImGui::TextDisabled("Unrestricted");
    return;
  }
  ImGui::SetNextItemWidth(-FLT_MIN);
  double_box(boxes, (std::string("##val_") + label).c_str(), field, mono_font,
             label);
}

} // namespace

bool PhysicsPanel::draw(EditModel &model, const UiFonts &fonts, bool *p_open)
{
  if(p_open != nullptr && !*p_open)
    return false;
  if(!ImGui::Begin("Physics & VR", p_open))
  {
    ImGui::End();
    return false;
  }

  const BoxScope boxes(boxes_, model);

  const std::vector<std::string> problems =
      model.section_problems(ScenarioSection::physics);
  draw_validation_banner(problems);

  sim::PhysicsSpec &physics = model.edit().physics;

  ImGui::SeparatorText("Transport");
  if(begin_form_table("##physics_transport"))
  {
    form_label("Photon cascade",
               "Model atomic relaxation (fluorescence and Auger electrons) "
               "after photoelectric absorption.");
    ImGui::Checkbox("##photon_cascade", &physics.photon_cascade);

    form_label("Coupling");
    enum_combo("##coupling", kCoupling, physics.coupling);

    form_label("Neutron transport",
               "Enable neutron transport and secondary photon production. "
               "Required when using a neutron source.");
    ImGui::Checkbox("##neutrons", &physics.neutrons);

    form_label("Energy cutoff (MeV)");
    double_box(boxes, "##energy_cutoff", physics.energy_cutoff_MeV, fonts.mono,
               "Energy cutoff");

    form_label("Production cutoff (MeV)");
    double_box(boxes, "##production_cutoff", physics.production_cutoff_MeV,
               fonts.mono, "Production cutoff");

    ImGui::EndTable();
  }

  if(ImGui::CollapsingHeader("Electron transport options (advanced)"))
  {
    sim::ElectronSwitches &e = physics.electrons;

    if(ImGui::Button("Apply recommended settings"))
      apply_recommended_electron_switches(model.edit());
    help_marker("Sets restricted cuts (0.01 MeV), Goudsmit-Saunderson multiple "
                "scattering with mixed elastic split (mu_cut = 0.9), exact "
                "boundary crossing, straggling, and in-flight annihilation. "
                "Step-size limits (f_max, s_max) are preserved.");
    text_wrapped_disabled(has_recommended_electron_switches(model.scenario())
                              ? "Recommended switches: active"
                              : "Recommended switches: custom");

    if(begin_form_table("##physics_electrons"))
    {
      optional_cut_row(boxes, "Restrict w_cut (MeV)", e.w_cut_MeV, 0.01,
                       fonts.mono,
                       "Restricted collision stopping-power cutoff.");
      optional_cut_row(boxes, "Restrict k_cut (MeV)", e.k_cut_MeV, 0.01,
                       fonts.mono,
                       "Restricted radiative bremsstrahlung cutoff.");

      form_label("f_max", "Maximum fractional energy loss per step.");
      double_box(boxes, "##f_max", e.f_max, fonts.mono, "f_max");

      form_label("Multiple scattering");
      ImGui::Checkbox("##ms", &e.ms);

      ImGui::BeginDisabled(!e.ms);
      form_label("MS model");
      enum_combo("##ms_model", kMsModels, e.ms_model);

      optional_cut_row(
          boxes, "Restrict s_max (mfp)", e.s_max, sim::ElectronSwitches{}.s_max,
          fonts.mono, "Maximum step length in transport mean-free-path units.");

      form_label("mu_cut",
                 "-1 disables the mixed elastic split. Values in (-1, 1) "
                 "split elastic scattering into condensed soft deflections and "
                 "discrete hard events (requires Goudsmit-Saunderson in "
                 "coupled mode).");
      double_box(boxes, "##mu_cut", e.mu_cut, fonts.mono, "mu_cut");

      form_label("Exact boundaries");
      ImGui::Checkbox("##exact_boundaries", &e.exact_boundaries);
      ImGui::EndDisabled();

      form_label("Energy straggling");
      ImGui::Checkbox("##straggling", &e.straggling);

      form_label("In-flight annihilation");
      ImGui::Checkbox("##annihilation", &e.in_flight_annihilation);

      ImGui::EndTable();
    }
  }

  ImGui::SeparatorText("Variance reduction");
  sim::VrSpec &vr = model.edit().vr;
  if(begin_form_table("##physics_vr"))
  {
    form_label("Implicit capture");
    ImGui::Checkbox("##implicit_capture", &vr.implicit_capture);

    form_label("Russian roulette");
    ImGui::Checkbox("##roulette", &vr.roulette);

    ImGui::BeginDisabled(!vr.roulette);
    form_label("Roulette weight");
    double_box(boxes, "##roulette_weight", vr.roulette_weight, fonts.mono,
               "Roulette weight");
    form_label("Roulette survival");
    double_box(boxes, "##roulette_survival", vr.roulette_survival, fonts.mono,
               "Roulette survival");
    ImGui::EndDisabled();

    form_label("Weight cutoff");
    double_box(boxes, "##weight_cutoff", vr.weight_cutoff, fonts.mono,
               "Weight cutoff");
    ImGui::EndTable();
  }
  text_wrapped_disabled(
      "Per-cell importances are edited in the Geometry panel.");

  ImGui::End();
  return true;
}

} // namespace nse::app
