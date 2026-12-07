#include "ui/tallies_panel.hpp"

#include "budget.hpp"
#include "run_controller.hpp"
#include "ui/edit_widgets.hpp"
#include "ui/theme.hpp"

#include "nse/sim/simulation.hpp"
#include "nse/tally/dose_tables.hpp"
#include "nse/tally/mesh_tally.hpp"

#include <imgui.h>

#include <cfloat>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace nse::app
{

namespace
{

constexpr Choice<sim::MeshSpecies> kMeshSpecies[] = {
    {sim::MeshSpecies::any, "Any species"},
    {sim::MeshSpecies::photon, "Photon"},
    {sim::MeshSpecies::neutron, "Neutron"},
    {sim::MeshSpecies::electron, "Electron (and positron)"},
};

constexpr Choice<tally::MeshMode> kMeshModes[] = {
    {tally::MeshMode::ResponseWeighted, "Response weighted (one per voxel)"},
    {tally::MeshMode::EnergyBinned, "Energy binned (one per voxel per bin)"},
};

void dose_table_combo(const char *label, std::string &field)
{
  const char *const shown =
      field.empty() ? "(none - not folded)" : field.c_str();
  if(!ImGui::BeginCombo(label, shown))
    return;
  if(ImGui::Selectable("(none - not folded)", field.empty()))
    field.clear();
  for(const std::string_view name : tally::dose_table_names())
  {
    const std::string text(name);
    const bool selected = text == field;
    if(ImGui::Selectable(text.c_str(), selected))
      field = text;
    if(selected)
      ImGui::SetItemDefaultFocus();
  }
  ImGui::EndCombo();
}

void edges_editor(const BoxScope &boxes, const char *id,
                  std::vector<double> &edges, ImFont *mono_font)
{
  ImGui::PushID(id);
  std::size_t remove_index = edges.size();
  if(!edges.empty() &&
     ImGui::BeginTable("##edges_table", 2, ImGuiTableFlags_SizingStretchProp))
  {
    ImGui::TableSetupColumn("Edge", ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 0.0f);
    for(std::size_t i = 0; i < edges.size(); ++i)
    {
      ImGui::PushID(static_cast<int>(i));
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::SetNextItemWidth(-FLT_MIN);
      double_box(boxes,
                 (std::string("##edge") + id + std::to_string(i)).c_str(),
                 edges[i], mono_font, "Energy edge");
      ImGui::TableNextColumn();
      if(ImGui::SmallButton("Remove"))
        remove_index = i;
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  if(ImGui::SmallButton("Add edge"))
    edges.push_back(edges.empty() ? 1.0 : edges.back() * 2.0);
  if(remove_index < edges.size())
  {
    edges.erase(edges.begin() + static_cast<std::ptrdiff_t>(remove_index));
    boxes.clear();
  }
  ImGui::PopID();
}

void flux_tally(const BoxScope &boxes, const char *name,
                sim::FluxTallySpec &spec, ImFont *mono_font)
{
  const float scale = ui_scale();
  ImGui::PushID(name);
  ImGui::Checkbox(name, &spec.enabled);
  ImGui::BeginDisabled(!spec.enabled);
  ImGui::Indent(14.0f * scale);
  if(begin_form_table("##flux_row"))
  {
    form_label("Dose table");
    dose_table_combo("##dose_table", spec.dose_table);
    ImGui::EndTable();
  }
  if(ImGui::TreeNode("Energy edges (MeV)"))
  {
    edges_editor(boxes, name, spec.edges_MeV, mono_font);
    ImGui::TreePop();
  }
  ImGui::Unindent(14.0f * scale);
  ImGui::EndDisabled();
  ImGui::PopID();
}

} // namespace

bool TalliesPanel::draw(EditModel &model, RunController &controller,
                        const UiFonts &fonts, bool *p_open)
{
  if(p_open != nullptr && !*p_open)
    return false;
  if(!ImGui::Begin("Tallies", p_open))
  {
    ImGui::End();
    return false;
  }

  const BoxScope boxes(boxes_, model);
  const ThemeColors &c = theme_colors();

  const std::vector<std::string> problems =
      model.section_problems(ScenarioSection::tallies);
  draw_validation_banner(problems);

  sim::TallySpec &tallies = model.edit().tallies;

  ImGui::SeparatorText("Per-cell");
  ImGui::Checkbox("Energy deposition", &tallies.deposition);
  flux_tally(boxes, "Photon flux", tallies.photon, fonts.mono);
  flux_tally(boxes, "Neutron flux", tallies.neutron, fonts.mono);
  flux_tally(boxes, "Electron flux", tallies.electron, fonts.mono);

  ImGui::SeparatorText("Mesh");
  sim::MeshTallySpec &mesh = tallies.mesh;
  ImGui::Checkbox("Enable mesh tally", &mesh.enabled);
  ImGui::BeginDisabled(!mesh.enabled);
  if(begin_form_table("##tallies_mesh"))
  {
    form_label("Species");
    enum_combo("##mesh_species", kMeshSpecies, mesh.species);

    form_label("Mode");
    enum_combo("##mesh_mode", kMeshModes, mesh.mode);

    form_label("Low corner X (cm)");
    double_box(boxes, "##lo_x", mesh.lo_cm.x, fonts.mono, "Mesh low X");
    form_label("Low corner Y (cm)");
    double_box(boxes, "##lo_y", mesh.lo_cm.y, fonts.mono, "Mesh low Y");
    form_label("Low corner Z (cm)");
    double_box(boxes, "##lo_z", mesh.lo_cm.z, fonts.mono, "Mesh low Z");

    form_label("High corner X (cm)");
    double_box(boxes, "##hi_x", mesh.hi_cm.x, fonts.mono, "Mesh high X");
    form_label("High corner Y (cm)");
    double_box(boxes, "##hi_y", mesh.hi_cm.y, fonts.mono, "Mesh high Y");
    form_label("High corner Z (cm)");
    double_box(boxes, "##hi_z", mesh.hi_cm.z, fonts.mono, "Mesh high Z");

    form_label("Voxels nx");
    size_box(boxes, "##nx", mesh.nx, fonts.mono, "nx");
    form_label("Voxels ny");
    size_box(boxes, "##ny", mesh.ny, fonts.mono, "ny");
    form_label("Voxels nz");
    size_box(boxes, "##nz", mesh.nz, fonts.mono, "nz");

    form_label("Max accumulators",
               "Upper limit on mesh accumulators per tally copy. One copy is "
               "allocated per worker thread plus the master.");
    size_box(boxes, "##max_acc", mesh.max_accumulators, fonts.mono,
             "Max accumulators");

    form_label("Dose table");
    dose_table_combo("##mesh_dose_table", mesh.dose_table);
    ImGui::EndTable();
  }

  if(ImGui::TreeNode("Mesh energy edges (MeV)"))
  {
    edges_editor(boxes, "mesh", mesh.edges_MeV, fonts.mono);
    ImGui::TreePop();
  }

  const sim::MeshFootprint footprint = sim::mesh_footprint(mesh);
  const sim::RunFootprint run =
      sim::run_footprint(model.scenario(), controller.options());
  if(!mesh.enabled)
  {
    text_wrapped_disabled("Mesh off (%zu accumulators when enabled)",
                          footprint.accumulators);
  }
  else if(!footprint.representable)
  {
    text_wrapped_colored(c.error_red,
                         "Mesh dimensions exceed addressable voxel count.");
  }
  else
  {
    ImGui::TextDisabled("Mesh footprint");
    help_marker("Response-weighted meshes store one accumulator per voxel "
                "regardless of energy edges. Total memory across worker copies "
                "is shown in the Run panel.");
    if(fonts.mono != nullptr)
      ImGui::PushFont(fonts.mono);
    ImGui::TextWrapped("%zu voxels x %zu bin%s = %zu accumulators (%s/copy)",
                       footprint.voxels, footprint.bins,
                       footprint.bins == 1 ? "" : "s", footprint.accumulators,
                       format_bytes(run.mesh_bytes_per_copy).c_str());
    if(fonts.mono != nullptr)
      ImGui::PopFont();
  }
  ImGui::EndDisabled();

  ImGui::SeparatorText("Track recorder");
  sim::TrackSpec &tracks = model.edit().tracks;
  ImGui::Checkbox("Record particle tracks", &tracks.enabled);
  ImGui::BeginDisabled(!tracks.enabled);
  if(begin_form_table("##tallies_tracks"))
  {
    form_label("Max histories");
    u64_box(boxes, "##max_hist", tracks.caps.max_histories, fonts.mono,
            "Max histories");
    form_label("Max vertices / track");
    size_box(boxes, "##max_v_track", tracks.caps.max_vertices_per_track,
             fonts.mono, "Max vertices per track");
    form_label("Max total vertices",
               "Preallocated per worker and master recorder. Total memory is "
               "checked against the configured memory budget before running.");
    size_box(boxes, "##max_v_total", tracks.caps.max_vertices, fonts.mono,
             "Max total vertices");
    ImGui::EndTable();
  }
  ImGui::EndDisabled();

  ImGui::End();
  return true;
}

} // namespace nse::app
