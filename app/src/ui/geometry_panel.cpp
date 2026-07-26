#include "ui/geometry_panel.hpp"

#include "model/storage_cask.hpp"

#include <imgui.h>

namespace nse::app
{

void GeometryPanel::draw(const StorageCask &cask)
{
  if(!ImGui::Begin("Geometry"))
  {
    ImGui::End();
    return;
  }

  // ASCII only: ImGui's default font has no glyphs beyond Latin-1.
  ImGui::TextWrapped("Scenario '%s' - nested cylinders (cm). "
                     "Read-only; editing arrives in stage G5.",
                     cask.scenario.name.c_str());

  if(cask.complete())
  {
    ImGui::Text("Engine geometry: %d cells, %zu surfaces, %zu materials.",
                cask.setup->geometry().num_cells(),
                cask.setup->geometry().num_surfaces(),
                cask.setup->material_count());
  }
  else
  {
    ImGui::TextWrapped("Engine geometry not compiled; the wireframe below is "
                       "display-only.");
    if(!cask.error.empty())
      ImGui::TextWrapped("Reason: %s", cask.error.c_str());
  }
  ImGui::Separator();

  const ImGuiTableFlags flags = ImGuiTableFlags_Borders |
                                ImGuiTableFlags_RowBg |
                                ImGuiTableFlags_SizingStretchProp;
  if(ImGui::BeginTable("cask_cells", 5, flags))
  {
    ImGui::TableSetupColumn("Cell");
    ImGui::TableSetupColumn("Material");
    ImGui::TableSetupColumn("r_out");
    ImGui::TableSetupColumn("half-h");
    ImGui::TableSetupColumn("Importance");
    ImGui::TableHeadersRow();
    for(const StorageCask::Cell &c : cask.cells)
    {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextColored(ImVec4(c.color[0], c.color[1], c.color[2], 1.0f), "%s",
                         c.name.c_str());
      ImGui::TableNextColumn();
      if(cask.complete())
      {
        ImGui::TextUnformatted(c.material_name.c_str());
      }
      else
      {
        ImGui::TextDisabled("%s (not bound)", c.material_name.c_str());
      }
      ImGui::TableNextColumn();
      ImGui::Text("%.0f", c.outer_radius_cm);
      ImGui::TableNextColumn();
      ImGui::Text("%.0f", c.half_height_cm);
      ImGui::TableNextColumn();
      ImGui::Text("%.0f", c.importance);
    }
    ImGui::EndTable();
  }

  ImGui::End();
}

} // namespace nse::app
