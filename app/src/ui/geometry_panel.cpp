#include "ui/geometry_panel.hpp"

#include "run_controller.hpp"
#include "storage_cask.hpp"
#include "ui/edit_widgets.hpp"

#include "nse/data/presets.hpp"

#include <imgui.h>

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace nse::app
{

namespace
{

// The material combo, over the engine's own catalogue.
//
// PRESETS ONLY, AND AN INLINE COMPOSITION IS SHOWN RATHER THAN OFFERED
// (docs/scenario_format.md S13: exactly one of the two is in force). A shell
// carrying an inline composition has a whole material written into the file -
// elements, fractions, density, a thermal law - and a combo that replaced it
// with a preset name would delete all of that on one click, silently. Editing
// one is not in this stage; saying which shells have one is.
void material_combo(sim::ShellSpec &shell, std::size_t index)
{
  if(shell.material.preset.empty())
  {
    ImGui::TextDisabled("%s: inline composition (edit it in the file)",
                        shell.material.inline_spec.name.c_str());
    return;
  }

  const std::span<const data::MaterialComposition> catalogue = data::presets();
  const std::string id = "##material" + std::to_string(index);
  if(!ImGui::BeginCombo(id.c_str(), shell.material.preset.c_str()))
    return;
  for(const data::MaterialComposition &preset : catalogue)
  {
    const bool selected = preset.name == shell.material.preset;
    if(ImGui::Selectable(preset.name.c_str(), selected))
      shell.material.preset = preset.name;
    if(selected)
      ImGui::SetItemDefaultFocus();
  }
  ImGui::EndCombo();
}

} // namespace

bool GeometryPanel::draw(EditModel &model, const SceneGeometry &preview,
                         RunController &controller, bool *p_open)
{
  if(p_open != nullptr && !*p_open)
    return false;
  if(!ImGui::Begin("Geometry", p_open))
  {
    ImGui::End();
    return false;
  }

  // THE BOXES THIS PANEL IS DRAWING, TIED TO THE SCENARIO THEY BELONG TO
  // (G5e-D3). Building the scope is what drops a refused entry and its message
  // when a Revert, a New or an Open has replaced every field at once; it is
  // also the only way to reach a box, so this is a rule a panel cannot forget.
  const BoxScope boxes(boxes_, model);

  // ASCII only: ImGui's default font has no glyphs beyond Latin-1.
  ImGui::TextWrapped("Nested cylinders about the origin, in cm. Shell i is the "
                     "space inside cylinder i and outside cylinder i-1.");
  string_box(boxes, "scenario name", model.edit().name);

  bool working_preview = controller.working_preview();
  if(ImGui::Checkbox("Preview working geometry", &working_preview))
    controller.show_working_preview(working_preview);
  ImGui::TextWrapped("Result overlays are hidden in the working preview.");
  const auto selected = controller.scene_selection(preview);
  ImGui::TextUnformatted(selected.run_id != 0
                             ? "Viewport: compiled run geometry"
                             : "Viewport: working geometry preview");
  if(!selected.geometry->message.empty())
    ImGui::TextWrapped("%s", selected.geometry->message.c_str());

  const RunScene *run = controller.run_scene();
  if(run != nullptr)
  {
    ImGui::TextWrapped("Compiled geometry for run %llu: %s",
                       static_cast<unsigned long long>(run->id),
                       run->name.c_str());
    ImGui::TextWrapped("%zu cells, %zu unique surfaces, %zu materials.",
                       run->cells.size(), run->unique_surfaces, run->materials);
    ImGui::TextWrapped("These values belong to the run. The editable shells "
                       "below are working values; Apply starts a new run.");
    ImGui::TextWrapped(
        "Compiled postfix expressions, not the original builder "
        "tree. Read top to bottom; each surface pushes a result. "
        "Surface indices are zero-based.");
    for(std::size_t i = 0; i < run->cells.size(); ++i)
    {
      const auto &cell = run->cells[i];
      ImGui::PushID(static_cast<int>(i));
      ImGui::TextWrapped("Cell %zu: %s | %s | %.9g cm^3 | %zu unique surfaces",
                         i + 1, cell.label.c_str(), cell.material.c_str(),
                         cell.volume_cm3, cell.unique_surfaces);
      if(ImGui::TreeNode("Compiled expression"))
      {
        for(const auto &step : cell.expression)
          ImGui::TextWrapped("%s", step.c_str());
        ImGui::TreePop();
      }
      ImGui::PopID();
    }
  }
  else
  {
    ImGui::TextWrapped("No compiled geometry selected. Press Run to compile; "
                       "the working preview needs no nuclear data.");
    if(!controller.message().empty())
      ImGui::TextWrapped("Reason: %s", controller.message().c_str());
  }
  ImGui::Separator();
  ImGui::TextUnformatted("Working shells");
  const auto &cells = preview.shells;

  // THE EDITS ARE DEFERRED TO THE END OF THE FRAME, and that is not tidiness:
  // removing a row inside the loop that is drawing the rows invalidates the
  // iteration and re-indexes every button after it - which is exactly how a
  // press on one row comes to act on another (G5-O2 names the widget-to-field
  // mapping as the thing to look hardest at). So a button records WHAT to do
  // and the model is changed once, after the table.
  std::size_t remove_index = model.scenario().shells.size();
  std::size_t swap_a = model.scenario().shells.size();
  std::size_t swap_b = model.scenario().shells.size();

  const ImGuiTableFlags flags = ImGuiTableFlags_Borders |
                                ImGuiTableFlags_RowBg |
                                ImGuiTableFlags_SizingStretchProp;
  if(ImGui::BeginTable("cask_cells", 6, flags))
  {
    ImGui::TableSetupColumn("Cell");
    ImGui::TableSetupColumn("Material");
    ImGui::TableSetupColumn("r_out");
    ImGui::TableSetupColumn("half-h");
    ImGui::TableSetupColumn("Importance");
    ImGui::TableSetupColumn("Order");
    ImGui::TableHeadersRow();

    const std::size_t count = model.scenario().shells.size();
    for(std::size_t i = 0; i < count; ++i)
    {
      sim::ShellSpec &shell = model.edit().shells[i];
      ImGui::PushID(static_cast<int>(i));
      ImGui::TableNextRow();

      ImGui::TableNextColumn();
      // The colour is the DERIVED cell's, which is the same colour the
      // working preview draws that shell in. A model with
      // more shells than the picture was derived from for one frame simply
      // draws that row uncoloured.
      if(i < cells.size())
      {
        const StorageCask::Cell &cell = cells[i];
        ImGui::TextColored(
            ImVec4(cell.color[0], cell.color[1], cell.color[2], 1.0f), "%zu",
            i + 1);
        ImGui::SameLine();
      }
      string_box(boxes, ("##label" + std::to_string(i)).c_str(), shell.label);

      ImGui::TableNextColumn();
      material_combo(shell, i);
      if(i < cells.size() && run == nullptr)
        ImGui::TextDisabled("%s (not bound)", cells[i].material_name.c_str());

      ImGui::TableNextColumn();
      double_box(boxes, ("##r_out" + std::to_string(i)).c_str(),
                 shell.outer_radius_cm);

      ImGui::TableNextColumn();
      double_box(boxes, ("##half_h" + std::to_string(i)).c_str(),
                 shell.half_height_cm);

      ImGui::TableNextColumn();
      double_box(boxes, ("##importance" + std::to_string(i)).c_str(),
                 shell.importance);

      ImGui::TableNextColumn();
      ImGui::BeginDisabled(i == 0);
      if(ImGui::SmallButton("up"))
      {
        swap_a = i;
        swap_b = i - 1;
      }
      ImGui::EndDisabled();
      ImGui::SameLine();
      ImGui::BeginDisabled(i + 1 >= count);
      if(ImGui::SmallButton("down"))
      {
        swap_a = i;
        swap_b = i + 1;
      }
      ImGui::EndDisabled();
      ImGui::SameLine();
      if(ImGui::SmallButton("remove"))
        remove_index = i;
      ImGui::PopID();
    }
    ImGui::EndTable();
  }

  if(ImGui::Button("Add shell"))
    add_shell(model.edit());
  ImGui::SetItemTooltip("A new outermost shell, clear of the one inside it and "
                        "made of the same material - so it validates the "
                        "moment it appears.");
  ImGui::SameLine();
  ImGui::TextDisabled("up/down move a layer's MATERIAL, not its radii or its "
                      "importance");
  ImGui::SetItemTooltip("The radii are the nesting: carrying them along would "
                        "produce a stack that no longer increases outward, "
                        "which is not what moving a layer means. The "
                        "importance is a splitting schedule over depth, so it "
                        "belongs to the position as well - a rung that "
                        "travelled with its material would leave a ladder that "
                        "steps down on the way out, which nothing refuses and "
                        "nobody wants.");

  // AND THE BOXES ARE FORGOTTEN WHEN THE LIST CHANGES SHAPE, because they are
  // keyed by row: after a removal "##r_out2" is a different shell's box, and a
  // refused entry left in it would appear against its successor.
  if(remove_index < model.scenario().shells.size())
  {
    remove_shell(model.edit(), remove_index);
    boxes.clear();
  }
  else if(swap_a < model.scenario().shells.size() &&
          swap_b < model.scenario().shells.size())
  {
    swap_shell_contents(model.edit(), swap_a, swap_b);
    boxes.clear();
  }

  ImGui::End();
  return true;
}

} // namespace nse::app
