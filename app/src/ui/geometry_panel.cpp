#include "ui/geometry_panel.hpp"

#include "run_controller.hpp"
#include "storage_cask.hpp"

#include <imgui.h>

namespace nse::app
{

bool GeometryPanel::draw(const StorageCask &cask,
                         const RunController &controller)
{
  if(!ImGui::Begin("Geometry"))
  {
    ImGui::End();
    return false;
  }

  // ASCII only: ImGui's default font has no glyphs beyond Latin-1.
  ImGui::TextWrapped("Scenario '%s' - nested cylinders (cm). "
                     "Read-only; editing arrives in stage G5d.",
                     cask.scenario.name.c_str());

  // THE APP'S ONE COMPILED RUN, and it is the controller's (G5-D5). Before the
  // first Run there is none, and the panel says so rather than drawing counts
  // from a second compile of its own. The three numbers come off a CORE
  // function with a case in tests/app/, not out of the engine's geometry: a
  // panel may format, lay out and call, and it may not derive.
  const RunShape shape = controller.shape();
  if(shape.compiled)
  {
    ImGui::Text("Engine geometry: %d cells, %zu surfaces, %zu materials.",
                shape.cells, shape.surfaces, shape.materials);
  }
  else
  {
    ImGui::TextWrapped("Not compiled yet - press Run. The wireframe below "
                       "comes from the scenario file and needs no data.");
    if(!cask.error.empty())
      ImGui::TextWrapped("Scenario: %s", cask.error.c_str());
    if(!controller.message().empty())
      ImGui::TextWrapped("Reason: %s", controller.message().c_str());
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
      if(shape.compiled)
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
  return true;
}

} // namespace nse::app
