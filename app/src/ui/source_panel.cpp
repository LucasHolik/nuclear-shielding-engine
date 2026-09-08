#include "ui/source_panel.hpp"

#include "ui/edit_widgets.hpp"

#include "nse/transport/particle.hpp"

#include <imgui.h>

#include <cstddef>

namespace nse::app
{

namespace
{

constexpr Choice<sim::SourceKind> kKinds[] = {
    {sim::SourceKind::point_isotropic, "point isotropic"},
    {sim::SourceKind::pencil_beam, "pencil beam"},
};

constexpr Choice<transport::ParticleType> kSpecies[] = {
    {transport::ParticleType::photon, "photon"},
    {transport::ParticleType::electron, "electron"},
    {transport::ParticleType::positron, "positron"},
    {transport::ParticleType::neutron, "neutron"},
};

constexpr Choice<sim::SpectrumKind> kSpectra[] = {
    {sim::SpectrumKind::mono, "monoenergetic"},
    {sim::SpectrumKind::watt, "Watt fission spectrum"},
};

} // namespace

bool SourcePanel::draw(EditModel &model)
{
  if(!ImGui::Begin("Source"))
  {
    ImGui::End();
    return false;
  }

  sim::SourceSpec &source = model.edit().source;

  enum_combo("kind", kKinds, source.kind);
  enum_combo("species", kSpecies, source.species);
  ImGui::SetItemTooltip("A neutron source needs neutron transport switched on "
                        "in Physics, and neutron.bin loaded - the Run panel "
                        "lists both if they are missing.");
  enum_combo("spectrum", kSpectra, source.spectrum);

  ImGui::SeparatorText("Energy");
  if(source.spectrum == sim::SpectrumKind::mono)
  {
    double_box(boxes_, "energy (MeV)", source.energy_MeV);
  }
  else
  {
    // The three Watt parameters, consumed only by this spectrum - the file
    // carries them either way, so this hides a control and not a value.
    double_box(boxes_, "Watt a (MeV)", source.watt_a_MeV);
    double_box(boxes_, "Watt b (1/MeV)", source.watt_b_per_MeV);
    double_box(boxes_, "Watt e_max (MeV)", source.watt_e_max_MeV);
    ImGui::SetItemTooltip("The sampling ceiling. Raising it costs nothing but "
                          "rejections; lowering it below the spectrum's tail "
                          "changes the source.");
  }

  ImGui::SeparatorText("Position (cm)");
  double_box(boxes_, "x##pos", source.position.x);
  double_box(boxes_, "y##pos", source.position.y);
  double_box(boxes_, "z##pos", source.position.z);

  if(source.kind == sim::SourceKind::pencil_beam)
  {
    ImGui::SeparatorText("Direction");
    double_box(boxes_, "x##dir", source.direction.x);
    double_box(boxes_, "y##dir", source.direction.y);
    double_box(boxes_, "z##dir", source.direction.z);
    ImGui::TextDisabled("Normalised by compile(); a zero vector is refused.");
  }

  ImGui::End();
  return true;
}

} // namespace nse::app
