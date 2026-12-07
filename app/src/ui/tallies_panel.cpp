#include "ui/tallies_panel.hpp"

#include "ui/edit_widgets.hpp"
#include "ui/theme.hpp"

#include "nse/sim/scenario.hpp"
#include "nse/transport/particle.hpp"

#include <imgui.h>

#include <string>
#include <vector>

namespace nse::app
{

namespace
{

void flux_tally(const BoxScope &boxes, const char *name, const char *edge_id,
                transport::ParticleType species, sim::FluxTallySpec &spec,
                EdgeGeneratorState &gen, ImFont *mono_font,
                const char *inactive_warning)
{
  const float scale = ui_scale();
  const ThemeColors &c = theme_colors();
  ImGui::PushID(name);
  ImGui::Checkbox(name, &spec.enabled);
  if(spec.enabled && inactive_warning != nullptr && *inactive_warning != '\0')
  {
    ImGui::Indent(14.0f * scale);
    text_wrapped_colored(c.warning_amber, "%s", inactive_warning);
    ImGui::Unindent(14.0f * scale);
  }
  ImGui::BeginDisabled(!spec.enabled);
  ImGui::Indent(14.0f * scale);
  if(begin_form_table("##flux_row"))
  {
    form_label("Dose table");
    dose_table_picker("##dose_table", spec.dose_table, species);
    ImGui::EndTable();
  }
  edges_editor(boxes, edge_id, "Energy edges", spec.edges_MeV, gen, mono_font);
  ImGui::Unindent(14.0f * scale);
  ImGui::EndDisabled();
  ImGui::PopID();
}

} // namespace

bool TalliesPanel::has_input_errors(const EditModel &model)
{
  const BoxScope boxes(boxes_, model);
  return boxes.any_error();
}

bool TalliesPanel::draw(EditModel &model, const UiFonts &fonts, bool *p_open)
{
  if(p_open != nullptr && !*p_open)
    return false;
  if(!ImGui::Begin("Tallies", p_open))
  {
    ImGui::End();
    return false;
  }

  const BoxScope boxes(boxes_, model);

  const std::vector<std::string> problems = model.cell_tally_problems();
  draw_validation_banner(problems);

  sim::TallySpec &tallies = model.edit().tallies;
  const bool neutrons_active = model.scenario().physics.neutrons;
  const bool electrons_active = sim::transports_electrons(model.scenario());

  ImGui::SeparatorText("Per-cell tallies");
  ImGui::Checkbox("Energy deposition", &tallies.deposition);
  flux_tally(boxes, "Photon flux", "photon", transport::ParticleType::photon,
             tallies.photon, photon_gen_, fonts.mono, nullptr);
  flux_tally(boxes, "Neutron flux", "neutron",
             transport::ParticleType::neutron, tallies.neutron, neutron_gen_,
             fonts.mono,
             neutrons_active
                 ? nullptr
                 : "Neutron transport is off in Physics & VR - this tally will "
                   "score zero.");
  flux_tally(boxes, "Electron flux", "electron",
             transport::ParticleType::electron, tallies.electron, electron_gen_,
             fonts.mono,
             electrons_active
                 ? nullptr
                 : "Coupling is Kerma in Physics & VR (and source is not "
                   "electron/positron) - this tally will score zero.");

  ImGui::Spacing();
  text_wrapped_disabled(
      "Spatial mesh tallies live in Heatmap; particle track recording lives in "
      "Tracks.");

  ImGui::End();
  return true;
}

} // namespace nse::app
