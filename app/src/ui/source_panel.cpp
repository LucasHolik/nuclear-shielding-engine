#include "ui/source_panel.hpp"

#include "ui/edit_widgets.hpp"
#include "ui/theme.hpp"

#include "nse/transport/particle.hpp"

#include <imgui.h>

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

} // namespace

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

    form_label("Spectrum");
    enum_combo("##spectrum", kSpectra, source.spectrum);
    ImGui::EndTable();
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
      form_label("Watt a (MeV)");
      double_box(boxes, "##watt_a", source.watt_a_MeV, fonts.mono, "Watt a");

      form_label("Watt b (1/MeV)");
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
    text_wrapped_disabled(
        "Normalised automatically when compiled; a zero vector is invalid.");
  }

  ImGui::End();
  return true;
}

} // namespace nse::app
