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

bool GeometryPanel::has_input_errors(const EditModel &model)
{
  const BoxScope boxes(boxes_, model);
  return boxes.any_error();
}

bool GeometryPanel::draw(EditModel &model, const SceneGeometry &preview,
                         RunController &controller, const UiFonts &fonts,
                         bool *p_open, bool *run_requested, bool can_run,
                         const char *run_label)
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
  const LiveRunView live = controller.live_view(model.scenario());

  const std::vector<std::string> problems =
      model.section_problems(ScenarioSection::geometry);
  draw_validation_banner(problems);

  bool working_preview = controller.working_preview();
  if(ImGui::Checkbox("Preview working geometry", &working_preview))
    controller.show_working_preview(working_preview);
  help_marker("Show working geometry edits immediately in the 3D viewport. "
              "Result overlays are hidden while preview is active.");

  const auto selected = controller.scene_selection(preview);
  if(controller.working_preview())
  {
    text_wrapped_colored(
        c.warning_amber,
        "Compiled vs Working: showing Working Preview (result overlays "
        "hidden).");
  }
  else if(selected.run_id != 0)
  {
    text_wrapped_colored(c.ok_green,
                         live.stale
                             ? "Compiled vs Working: showing Compiled Run "
                               "(working edits not yet run)."
                             : "Compiled vs Working: showing Compiled Run.");
  }
  else
  {
    text_wrapped_disabled(
        "Compiled vs Working: showing Working Preview (no compiled run yet).");
  }
  if(!selected.geometry->message.empty())
    text_wrapped_colored(c.warning_amber, "%s",
                         selected.geometry->message.c_str());

  ImGui::SeparatorText("Shells (cm)");
  const auto &cells = preview.shells;
  const RunScene *run = controller.run_scene();

  const std::size_t count = model.scenario().shells.size();
  if(count == 0)
  {
    text_wrapped_colored(
        c.error_red,
        "Geometry requires at least one shell - click Add shell below.");
  }

  std::size_t remove_index = count;
  std::size_t insert_index = count;
  std::size_t swap_a = count;
  std::size_t swap_b = count;

  const float scale = ui_scale();
  const bool wide = ImGui::GetContentRegionAvail().x >= 680.0f * scale;
  const ImGuiTableFlags kFlags =
      ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
      (wide ? ImGuiTableFlags_SizingStretchProp
            : (ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX));
  if(count > 0 && ImGui::BeginTable("cask_cells", 8, kFlags))
  {
    if(wide)
    {
      ImGui::TableSetupColumn("Cell", ImGuiTableColumnFlags_WidthStretch, 1.3f);
      ImGui::TableSetupColumn("Material", ImGuiTableColumnFlags_WidthStretch,
                              1.4f);
      ImGui::TableSetupColumn("Outer r (cm)",
                              ImGuiTableColumnFlags_WidthStretch, 0.9f);
      ImGui::TableSetupColumn("dr (cm)", ImGuiTableColumnFlags_WidthStretch,
                              0.65f);
      ImGui::TableSetupColumn("Half-h (cm)",
                              ImGuiTableColumnFlags_WidthStretch, 0.9f);
      ImGui::TableSetupColumn("dh (cm)", ImGuiTableColumnFlags_WidthStretch,
                              0.65f);
      ImGui::TableSetupColumn("Importance", ImGuiTableColumnFlags_WidthStretch,
                              0.8f);
      ImGui::TableSetupColumn("Order", ImGuiTableColumnFlags_WidthFixed, 0.0f);
    }
    else
    {
      ImGui::TableSetupColumn("Cell", ImGuiTableColumnFlags_WidthFixed,
                              96.0f * scale);
      ImGui::TableSetupColumn("Material", ImGuiTableColumnFlags_WidthFixed,
                              112.0f * scale);
      ImGui::TableSetupColumn("Outer r (cm)", ImGuiTableColumnFlags_WidthFixed,
                              74.0f * scale);
      ImGui::TableSetupColumn("dr (cm)", ImGuiTableColumnFlags_WidthFixed,
                              54.0f * scale);
      ImGui::TableSetupColumn("Half-h (cm)", ImGuiTableColumnFlags_WidthFixed,
                              74.0f * scale);
      ImGui::TableSetupColumn("dh (cm)", ImGuiTableColumnFlags_WidthFixed,
                              54.0f * scale);
      ImGui::TableSetupColumn("Importance", ImGuiTableColumnFlags_WidthFixed,
                              64.0f * scale);
      ImGui::TableSetupColumn("Order", ImGuiTableColumnFlags_WidthFixed, 0.0f);
    }
    ImGui::TableHeadersRow();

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
      if(fonts.mono != nullptr)
        ImGui::PushFont(fonts.mono);
      ImGui::AlignTextToFramePadding();
      ImGui::Text("%.4g", shell_radial_thickness_cm(model.scenario(), i));
      if(fonts.mono != nullptr)
        ImGui::PopFont();
      ImGui::SetItemTooltip("Radial thickness (r_out[i] - r_out[i-1]).");

      ImGui::TableNextColumn();
      ImGui::SetNextItemWidth(-FLT_MIN);
      double_box(boxes, ("##half_h" + std::to_string(i)).c_str(),
                 shell.half_height_cm, fonts.mono, "Half-height");

      ImGui::TableNextColumn();
      if(fonts.mono != nullptr)
        ImGui::PushFont(fonts.mono);
      ImGui::AlignTextToFramePadding();
      ImGui::Text("%.4g", shell_axial_thickness_cm(model.scenario(), i));
      if(fonts.mono != nullptr)
        ImGui::PopFont();
      ImGui::SetItemTooltip("Axial half-thickness (h[i] - h[i-1]).");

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
      ImGui::SetItemTooltip("Swap label and material inward (keeps radii and "
                            "importances increasing outward).");
      ImGui::SameLine(0.0f, 3.0f * scale);
      ImGui::BeginDisabled(i + 1 >= count);
      if(ImGui::SmallButton("Down"))
      {
        swap_a = i;
        swap_b = i + 1;
      }
      ImGui::EndDisabled();
      ImGui::SetItemTooltip("Swap label and material outward (keeps radii and "
                            "importances increasing outward).");
      ImGui::SameLine(0.0f, 3.0f * scale);
      if(ImGui::SmallButton("Insert"))
        insert_index = i;
      ImGui::SetItemTooltip("Insert a new shell after this row at midpoint "
                            "dimensions.");
      ImGui::SameLine(0.0f, 3.0f * scale);
      ImGui::BeginDisabled(count <= 1);
      if(ImGui::SmallButton("Remove"))
        remove_index = i;
      ImGui::EndDisabled();
      if(count <= 1)
        ImGui::SetItemTooltip("Geometry requires at least one shell.");
      else
        ImGui::SetItemTooltip("Remove this shell.");
      ImGui::PopID();
    }
    ImGui::EndTable();
  }

  if(ImGui::Button("Add shell"))
    add_shell(model.edit());
  help_marker("Appends an outermost shell outside the current geometry using "
              "the outer shell's material. Up/Down swaps shell labels and "
              "materials while keeping radii and importances fixed; Insert "
              "splits the gap after a shell.");

  if(remove_index < model.scenario().shells.size())
  {
    remove_shell(model.edit(), remove_index);
    boxes.clear();
  }
  else if(insert_index < model.scenario().shells.size())
  {
    insert_shell_after(model.edit(), insert_index);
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
      if(live.stale)
      {
        text_wrapped_colored(
            c.stale_blue,
            "Stale: compiled geometry differs from current working edits.");
      }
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
      text_wrapped_disabled("No compiled geometry yet.");
      if(run_requested != nullptr && run_label != nullptr)
      {
        ImGui::BeginDisabled(!can_run);
        if(ImGui::SmallButton(
               (std::string(run_label) + "##csg_run").c_str()))
        {
          *run_requested = true;
        }
        ImGui::EndDisabled();
      }
      if(!controller.message().empty())
        text_wrapped_colored(c.error_red, "%s", controller.message().c_str());
    }
  }

  ImGui::End();
  return true;
}

} // namespace nse::app
