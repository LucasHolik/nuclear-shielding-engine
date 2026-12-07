#include "ui/geometry_panel.hpp"

#include "run_controller.hpp"
#include "storage_cask.hpp"
#include "ui/edit_widgets.hpp"
#include "ui/theme.hpp"

#include "nse/data/presets.hpp"

#include <imgui.h>

#include <cfloat>
#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace nse::app
{

namespace
{

void material_combo(sim::ShellSpec &shell, std::size_t index)
{
  if(shell.material.preset.empty())
  {
    ImGui::TextDisabled("%s (inline)", shell.material.inline_spec.name.c_str());
    ImGui::SetItemTooltip("Inline material composition defined in the "
                          "scenario file.");
    return;
  }

  const std::span<const data::MaterialComposition> catalogue = data::presets();
  const std::string id = "##material" + std::to_string(index);
  ImGui::SetNextItemWidth(-FLT_MIN);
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
                         RunController &controller, const UiFonts &fonts,
                         bool *p_open)
{
  if(p_open != nullptr && !*p_open)
    return false;
  if(!ImGui::Begin("Geometry", p_open))
  {
    ImGui::End();
    return false;
  }

  const BoxScope boxes(boxes_, model);
  const ThemeColors &c = theme_colors();

  const std::vector<std::string> problems =
      model.section_problems(ScenarioSection::geometry);
  draw_validation_banner(problems);

  bool working_preview = controller.working_preview();
  if(ImGui::Checkbox("Preview working geometry", &working_preview))
    controller.show_working_preview(working_preview);
  help_marker("Show working geometry edits immediately in the 3D viewport. "
              "Result overlays are hidden while preview is active.");

  const auto selected = controller.scene_selection(preview);
  text_wrapped_colored(c.muted_text, selected.run_id != 0
                                         ? "Showing: compiled run"
                                         : "Showing: working preview");
  if(!selected.geometry->message.empty())
    text_wrapped_colored(c.warning_amber, "%s",
                         selected.geometry->message.c_str());

  ImGui::SeparatorText("Shells (cm)");
  const auto &cells = preview.shells;
  const RunScene *run = controller.run_scene();

  std::size_t remove_index = model.scenario().shells.size();
  std::size_t swap_a = model.scenario().shells.size();
  std::size_t swap_b = model.scenario().shells.size();

  const float scale = ui_scale();
  constexpr ImGuiTableFlags kFlags =
      ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
      ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX;
  if(ImGui::BeginTable("cask_cells", 6, kFlags))
  {
    ImGui::TableSetupColumn("Cell", ImGuiTableColumnFlags_WidthFixed,
                            110.0f * scale);
    ImGui::TableSetupColumn("Material", ImGuiTableColumnFlags_WidthFixed,
                            140.0f * scale);
    ImGui::TableSetupColumn("Outer r (cm)", ImGuiTableColumnFlags_WidthFixed,
                            96.0f * scale);
    ImGui::TableSetupColumn("Half-h (cm)", ImGuiTableColumnFlags_WidthFixed,
                            96.0f * scale);
    ImGui::TableSetupColumn("Importance", ImGuiTableColumnFlags_WidthFixed,
                            88.0f * scale);
    ImGui::TableSetupColumn("Order", ImGuiTableColumnFlags_WidthFixed, 0.0f);
    ImGui::TableHeadersRow();

    const std::size_t count = model.scenario().shells.size();
    for(std::size_t i = 0; i < count; ++i)
    {
      sim::ShellSpec &shell = model.edit().shells[i];
      ImGui::PushID(static_cast<int>(i));
      ImGui::TableNextRow();

      ImGui::TableNextColumn();
      if(i < cells.size())
      {
        const StorageCask::Cell &cell = cells[i];
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(
            ImVec4(cell.color[0], cell.color[1], cell.color[2], 1.0f), "%zu",
            i + 1);
        ImGui::SameLine(0.0f, 4.0f * scale);
      }
      ImGui::SetNextItemWidth(-FLT_MIN);
      string_box(boxes, ("##label" + std::to_string(i)).c_str(), shell.label);

      ImGui::TableNextColumn();
      material_combo(shell, i);

      ImGui::TableNextColumn();
      ImGui::SetNextItemWidth(-FLT_MIN);
      double_box(boxes, ("##r_out" + std::to_string(i)).c_str(),
                 shell.outer_radius_cm, fonts.mono, "Outer radius");

      ImGui::TableNextColumn();
      ImGui::SetNextItemWidth(-FLT_MIN);
      double_box(boxes, ("##half_h" + std::to_string(i)).c_str(),
                 shell.half_height_cm, fonts.mono, "Half-height");

      ImGui::TableNextColumn();
      ImGui::SetNextItemWidth(-FLT_MIN);
      double_box(boxes, ("##importance" + std::to_string(i)).c_str(),
                 shell.importance, fonts.mono, "Importance");

      ImGui::TableNextColumn();
      ImGui::BeginDisabled(i == 0);
      if(ImGui::SmallButton("Up"))
      {
        swap_a = i;
        swap_b = i - 1;
      }
      ImGui::EndDisabled();
      ImGui::SameLine(0.0f, 3.0f * scale);
      ImGui::BeginDisabled(i + 1 >= count);
      if(ImGui::SmallButton("Down"))
      {
        swap_a = i;
        swap_b = i + 1;
      }
      ImGui::EndDisabled();
      ImGui::SameLine(0.0f, 3.0f * scale);
      if(ImGui::SmallButton("Remove"))
        remove_index = i;
      ImGui::PopID();
    }
    ImGui::EndTable();
  }

  if(ImGui::Button("Add shell"))
    add_shell(model.edit());
  help_marker("Appends an outermost shell outside the current geometry using "
              "the outer shell's material. Moving rows Up/Down swaps shell "
              "labels and materials while keeping radii and importances "
              "increasing outward.");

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

  ImGui::Spacing();
  if(ImGui::CollapsingHeader("Compiled CSG Inspector"))
  {
    if(run != nullptr)
    {
      ImGui::TextWrapped("Compiled geometry (run %llu): %s",
                         static_cast<unsigned long long>(run->id),
                         run->name.c_str());
      ImGui::TextWrapped("%zu cells, %zu unique surfaces, %zu materials",
                         run->cells.size(), run->unique_surfaces,
                         run->materials);
      text_wrapped_disabled("Postfix surface expressions evaluated bottom-up; "
                            "surface indices are zero-based.");
      for(std::size_t i = 0; i < run->cells.size(); ++i)
      {
        const auto &cell = run->cells[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::TextWrapped("Cell %zu: %s | %s | %.9g cm^3 | %zu surfaces",
                           i + 1, cell.label.c_str(), cell.material.c_str(),
                           cell.volume_cm3, cell.unique_surfaces);
        if(ImGui::TreeNode("Postfix expression"))
        {
          if(fonts.mono != nullptr)
            ImGui::PushFont(fonts.mono);
          for(const auto &step : cell.expression)
            ImGui::TextWrapped("%s", step.c_str());
          if(fonts.mono != nullptr)
            ImGui::PopFont();
          ImGui::TreePop();
        }
        ImGui::PopID();
      }
    }
    else
    {
      text_wrapped_disabled(
          "No compiled geometry yet. Press Run in the toolbar to compile.");
      if(!controller.message().empty())
        text_wrapped_colored(c.error_red, "%s", controller.message().c_str());
    }
  }

  ImGui::End();
  return true;
}

} // namespace nse::app
