#include "ui/physics_panel.hpp"

#include "ui/edit_widgets.hpp"
#include "ui/theme.hpp"

#include "nse/transport/transport_loop.hpp"

#include <imgui.h>

#include <algorithm>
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

bool PhysicsPanel::has_input_errors(const EditModel &model)
{
  const BoxScope boxes(boxes_, model);
  return boxes.any_error();
}

bool PhysicsPanel::draw(EditModel &model, const UiFonts &fonts, bool *p_open,
                        bool *focus_geometry_requested)
{
  if(p_open != nullptr && !*p_open)
    return false;
  if(!ImGui::Begin("Physics & VR", p_open))
  {
    ImGui::End();
    return false;
  }

  const BoxScope boxes(boxes_, model);
  const ThemeColors &c = theme_colors();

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

    form_label("Coupling",
               "Kerma deposits charged-particle energy locally; Coupled "
               "transports secondary electrons and positrons.");
    enum_combo("##coupling", kCoupling, physics.coupling);

    form_label("Neutron transport",
               "Enable neutron transport and secondary photon production. "
               "Required when using a neutron source.");
    ImGui::Checkbox("##neutrons", &physics.neutrons);

    form_label("Energy cutoff (MeV)",
               "Particles falling below this kinetic energy are absorbed "
               "locally.");
    double_box(boxes, "##energy_cutoff", physics.energy_cutoff_MeV, fonts.mono,
               "Energy cutoff");

    form_label("Production cutoff (MeV)",
               "Minimum kinetic energy for emitting secondary delta rays and "
               "bremsstrahlung photons in coupled mode.");
    double_box(boxes, "##production_cutoff", physics.production_cutoff_MeV,
               fonts.mono, "Production cutoff");

    ImGui::EndTable();
  }

  const bool electrons_active = sim::transports_electrons(model.scenario());
  if(ImGui::CollapsingHeader("Electron transport options (advanced)"))
  {
    if(!electrons_active)
    {
      text_wrapped_colored(
          c.warning_amber,
          "Inactive in Kerma mode (switch Coupling to Coupled or select an "
          "electron/positron source).");
    }

    sim::ElectronSwitches &e = physics.electrons;

    if(ImGui::Button("Apply recommended settings"))
    {
      apply_recommended_electron_switches(model.edit());
      boxes.erase_prefix("##val_");
      boxes.erase_prefix("##mu_cut");
    }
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

      form_label("Multiple scattering",
                 "Condensed-history multiple scattering along charged-particle "
                 "steps. Disabling clears exact boundaries and mixed elastic "
                 "split.");
      if(ImGui::Checkbox("##ms", &e.ms) && !e.ms)
      {
        e.exact_boundaries = false;
        e.mu_cut = -1.0;
        boxes.erase_prefix("##mu_cut");
      }

      ImGui::BeginDisabled(!e.ms);
      form_label("MS model",
                 "Goudsmit-Saunderson (exact angular distribution; supports "
                 "mixed elastic split) or Highland (Gaussian approximation).");
      if(enum_combo("##ms_model", kMsModels, e.ms_model) &&
         e.ms_model != transport::MsModel::goudsmit_saunderson)
      {
        e.mu_cut = -1.0;
        boxes.erase_prefix("##mu_cut");
      }

      optional_cut_row(
          boxes, "Restrict s_max (mfp)", e.s_max, sim::ElectronSwitches{}.s_max,
          fonts.mono, "Maximum step length in transport mean-free-path units.");

      const bool gs_active =
          e.ms && e.ms_model == transport::MsModel::goudsmit_saunderson;
      bool mixed_split = std::isfinite(e.mu_cut) && e.mu_cut > -1.0;
      ImGui::BeginDisabled(!gs_active);
      form_label("Mixed elastic split",
                 "Split elastic scattering into condensed soft deflections and "
                 "discrete hard events (requires Goudsmit-Saunderson).");
      if(ImGui::Checkbox("##mixed_split", &mixed_split))
      {
        e.mu_cut = mixed_split ? 0.9 : -1.0;
        boxes.erase_prefix("##mu_cut");
      }
      ImGui::EndDisabled();

      form_label("mu_cut",
                 "Polar cosine threshold in (-1, 1) separating condensed soft "
                 "scattering from discrete hard elastic events.");
      if(gs_active && mixed_split)
      {
        double_box(boxes, "##mu_cut", e.mu_cut, fonts.mono, "mu_cut");
      }
      else
      {
        ImGui::TextDisabled(gs_active ? "Off (condensed MS only)"
                                      : "Off (Goudsmit-Saunderson only)");
      }

      form_label("Exact boundaries",
                 "Step exactly to material boundaries before resampling "
                 "multiple scattering.");
      ImGui::Checkbox("##exact_boundaries", &e.exact_boundaries);
      ImGui::EndDisabled();

      form_label("Energy straggling",
                 "Enable Landau/Vavilov energy-loss fluctuations along CSDA "
                 "steps.");
      ImGui::Checkbox("##straggling", &e.straggling);

      form_label("In-flight annihilation",
                 "Allow positrons to annihilate in flight as well as at rest.");
      ImGui::Checkbox("##annihilation", &e.in_flight_annihilation);

      ImGui::EndTable();
    }
  }

  ImGui::SeparatorText("Variance reduction");
  sim::VrSpec &vr = model.edit().vr;
  if(begin_form_table("##physics_vr"))
  {
    form_label("Implicit capture",
               "Survive absorption by reducing particle weight instead of "
               "terminating history on capture.");
    ImGui::Checkbox("##implicit_capture", &vr.implicit_capture);

    form_label("Russian roulette",
               "Play Russian roulette on low-weight particles to prevent "
               "tracking negligible weights.");
    ImGui::Checkbox("##roulette", &vr.roulette);

    ImGui::BeginDisabled(!vr.roulette);
    form_label("Roulette weight",
               "Weight threshold below which Russian roulette is triggered.");
    double_box(boxes, "##roulette_weight", vr.roulette_weight, fonts.mono,
               "Roulette weight");
    form_label("Roulette survival",
               "Probability that a particle survives Russian roulette with "
               "weight boosted by 1 / survival.");
    double_box(boxes, "##roulette_survival", vr.roulette_survival, fonts.mono,
               "Roulette survival");
    ImGui::EndDisabled();

    form_label("Weight cutoff",
               "Deterministic weight floor; particles below this weight are "
               "terminated and their remaining energy deposited locally.");
    double_box(boxes, "##weight_cutoff", vr.weight_cutoff, fonts.mono,
               "Weight cutoff");
    ImGui::EndTable();
  }

  const auto &shells = model.scenario().shells;
  if(shells.empty())
  {
    text_wrapped_disabled("Shell importances: no shells defined.");
  }
  else
  {
    double min_imp = shells.front().importance;
    double max_imp = shells.front().importance;
    for(const sim::ShellSpec &s : shells)
    {
      min_imp = std::min(min_imp, s.importance);
      max_imp = std::max(max_imp, s.importance);
    }
    text_wrapped_disabled(
        "Shell importances (%zu %s): min %.4g, max %.4g", shells.size(),
        shells.size() == 1 ? "shell" : "shells", min_imp, max_imp);
  }
  if(ImGui::SmallButton("Edit in Geometry") &&
     focus_geometry_requested != nullptr)
  {
    *focus_geometry_requested = true;
  }

  ImGui::End();
  return true;
}

} // namespace nse::app
