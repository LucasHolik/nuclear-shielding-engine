#include "ui/source_panel.hpp"

#include "ui/edit_widgets.hpp"
#include "ui/theme.hpp"

#include "nse/transport/particle.hpp"

#include <imgui.h>

#include <cmath>
#include <string>
#include <vector>

namespace nse::app
{

namespace
{

constexpr Choice<sim::SourceKind> kKinds[] = {
    {sim::SourceKind::point_isotropic, "Point isotropic"},
    {sim::SourceKind::pencil_beam, "Pencil beam"},
};

constexpr Choice<transport::ParticleType> kSpecies[] = {
    {transport::ParticleType::photon, "Photon"},
    {transport::ParticleType::electron, "Electron"},
    {transport::ParticleType::positron, "Positron"},
    {transport::ParticleType::neutron, "Neutron"},
};

constexpr Choice<sim::SpectrumKind> kSpectra[] = {
    {sim::SpectrumKind::mono, "Monoenergetic"},
    {sim::SpectrumKind::watt, "Watt fission spectrum"},
};

struct WattPreset
{
  const char *label;
  double a_MeV;
  double b_per_MeV;
};

constexpr WattPreset kWattPresets[] = {
    {"Cf-252", 1.18, 1.034},
    {"U-235", 0.988, 2.249},
    {"Pu-239", 0.966, 2.842},
};

struct AxisPreset
{
  const char *label;
  double x;
  double y;
  double z;
};

constexpr AxisPreset kAxisPresets[] = {
    {"+X", 1.0, 0.0, 0.0},  {"-X", -1.0, 0.0, 0.0}, {"+Y", 0.0, 1.0, 0.0},
    {"-Y", 0.0, -1.0, 0.0}, {"+Z", 0.0, 0.0, 1.0},  {"-Z", 0.0, 0.0, -1.0},
};

} // namespace

bool SourcePanel::has_input_errors(const EditModel &model)
{
  const BoxScope boxes(boxes_, model);
  return boxes.any_error();
}

bool SourcePanel::draw(EditModel &model, const UiFonts &fonts, bool *p_open)
{
  if(p_open != nullptr && !*p_open)
    return false;
  if(!ImGui::Begin("Source", p_open))
  {
    ImGui::End();
    return false;
  }

  const BoxScope boxes(boxes_, model);
  const ThemeColors &c = theme_colors();

  const std::vector<std::string> problems =
      model.section_problems(ScenarioSection::source);
  draw_validation_banner(problems);

  sim::SourceSpec &source = model.edit().source;

  ImGui::SeparatorText("Emission");
  if(begin_form_table("##source_emission"))
  {
    form_label("Kind");
    enum_combo("##kind", kKinds, source.kind);

    form_label("Species",
               "A neutron source requires neutron transport to be enabled in "
               "the Physics & VR panel.");
    enum_combo("##species", kSpecies, source.species);

    form_label("Spectrum",
               "Watt fission spectrum: p(E) = C exp(-E / a) sinh(sqrt(b E))");
    enum_combo("##spectrum", kSpectra, source.spectrum);
    ImGui::EndTable();
  }

  if(source.species == transport::ParticleType::neutron &&
     !model.scenario().physics.neutrons)
  {
    text_wrapped_colored(
        c.warning_amber,
        "Neutron source requires neutron transport in Physics & VR.");
    if(ImGui::SmallButton("Enable neutron transport"))
      model.edit().physics.neutrons = true;
  }
  else if((source.species == transport::ParticleType::electron ||
           source.species == transport::ParticleType::positron) &&
          (!sim::transports_electrons(model.scenario()) ||
           model.scenario().physics.coupling == sim::CouplingMode::kerma))
  {
    text_wrapped_disabled(
        "Primary electrons/positrons are transported directly even when "
        "Coupling is Kerma (Kerma applies to photon secondaries).");
  }

  ImGui::SeparatorText("Energy");
  if(begin_form_table("##source_energy"))
  {
    if(source.spectrum == sim::SpectrumKind::mono)
    {
      form_label("Energy (MeV)");
      double_box(boxes, "##energy_mev", source.energy_MeV, fonts.mono,
                 "Energy");
    }
    else
    {
      form_label("Watt a (MeV)", "p(E) = C exp(-E / a) sinh(sqrt(b E))");
      double_box(boxes, "##watt_a", source.watt_a_MeV, fonts.mono, "Watt a");

      form_label("Watt b (1/MeV)", "p(E) = C exp(-E / a) sinh(sqrt(b E))");
      double_box(boxes, "##watt_b", source.watt_b_per_MeV, fonts.mono,
                 "Watt b");

      form_label("Watt E_max (MeV)",
                 "Upper energy bound for Watt rejection sampling. Lowering it "
                 "below the spectrum tail truncates sampled energies.");
      double_box(boxes, "##watt_emax", source.watt_e_max_MeV, fonts.mono,
                 "Watt E_max");
    }
    ImGui::EndTable();
  }
  if(source.spectrum == sim::SpectrumKind::watt)
  {
    ImGui::TextDisabled("Presets:");
    for(const WattPreset &preset : kWattPresets)
    {
      ImGui::SameLine();
      if(ImGui::SmallButton(preset.label))
      {
        source.watt_a_MeV = preset.a_MeV;
        source.watt_b_per_MeV = preset.b_per_MeV;
        boxes.erase_prefix("##watt_");
      }
      ImGui::SetItemTooltip("a = %.3g MeV, b = %.4g /MeV", preset.a_MeV,
                            preset.b_per_MeV);
    }
    if(std::isfinite(source.watt_a_MeV) && source.watt_a_MeV > 0.0 &&
       std::isfinite(source.watt_b_per_MeV) && source.watt_b_per_MeV >= 0.0)
    {
      const double e_mean = 1.5 * source.watt_a_MeV + 0.25 * source.watt_a_MeV *
                                                          source.watt_a_MeV *
                                                          source.watt_b_per_MeV;
      if(std::isfinite(e_mean))
        text_wrapped_disabled("Mean energy E_mean = %.4g MeV", e_mean);
    }
  }

  ImGui::SeparatorText("Position (cm)");
  if(begin_form_table("##source_pos"))
  {
    form_label("X (cm)");
    double_box(boxes, "##pos_x", source.position.x, fonts.mono, "Position X");
    form_label("Y (cm)");
    double_box(boxes, "##pos_y", source.position.y, fonts.mono, "Position Y");
    form_label("Z (cm)");
    double_box(boxes, "##pos_z", source.position.z, fonts.mono, "Position Z");
    ImGui::EndTable();
  }
  {
    const auto &shells = model.scenario().shells;
    if(shells.empty())
    {
      text_wrapped_disabled("No geometry shells defined.");
    }
    else if(std::isfinite(source.position.x) &&
            std::isfinite(source.position.y) &&
            std::isfinite(source.position.z))
    {
      const double r_xy = std::hypot(source.position.x, source.position.y);
      const double abs_z = std::abs(source.position.z);
      const double r_max = shells.back().outer_radius_cm;
      const double h_max = shells.back().half_height_cm;
      std::size_t enclosing = shells.size();
      for(std::size_t i = 0; i < shells.size(); ++i)
      {
        if(r_xy <= shells[i].outer_radius_cm &&
           abs_z <= shells[i].half_height_cm)
        {
          enclosing = i;
          break;
        }
      }
      if(enclosing < shells.size())
      {
        text_wrapped_disabled(
            "Inside shell %zu (%s); outer bounds r <= %.4g cm, |z| <= %.4g cm",
            enclosing + 1, shells[enclosing].label.c_str(), r_max, h_max);
      }
      else
      {
        text_wrapped_colored(
            c.warning_amber,
            "Outside outermost shell (r <= %.4g cm, |z| <= %.4g cm)", r_max,
            h_max);
      }
    }
  }

  if(source.kind == sim::SourceKind::pencil_beam)
  {
    ImGui::SeparatorText("Direction");
    if(begin_form_table("##source_dir"))
    {
      form_label("dX");
      double_box(boxes, "##dir_x", source.direction.x, fonts.mono,
                 "Direction X");
      form_label("dY");
      double_box(boxes, "##dir_y", source.direction.y, fonts.mono,
                 "Direction Y");
      form_label("dZ");
      double_box(boxes, "##dir_z", source.direction.z, fonts.mono,
                 "Direction Z");
      ImGui::EndTable();
    }
    for(std::size_t i = 0; i < std::size(kAxisPresets); ++i)
    {
      if(i > 0)
        ImGui::SameLine();
      const AxisPreset &axis = kAxisPresets[i];
      if(ImGui::SmallButton(axis.label))
      {
        source.direction = {axis.x, axis.y, axis.z};
        boxes.erase_prefix("##dir_");
      }
    }
    const double norm = std::sqrt(source.direction.x * source.direction.x +
                                  source.direction.y * source.direction.y +
                                  source.direction.z * source.direction.z);
    if(std::isfinite(norm) && norm > 0.0)
    {
      text_wrapped_disabled(
          "Normalised: (%.4g, %.4g, %.4g)", source.direction.x / norm,
          source.direction.y / norm, source.direction.z / norm);
    }
    else
    {
      text_wrapped_colored(c.error_red,
                           "Direction vector is zero or non-finite.");
    }
  }

  ImGui::End();
  return true;
}

} // namespace nse::app
