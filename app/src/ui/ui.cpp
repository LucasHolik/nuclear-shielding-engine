#include "ui/ui.hpp"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <imgui_internal.h> // DockBuilder API (default dock layout)
#include <implot.h>

#include <algorithm>
#include <cstdint>

namespace nse::app
{

Ui::Ui(GLFWwindow *window)
{
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImPlot::CreateContext();

  ImGuiIO &io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
  ImGui::StyleColorsDark();

  ImGui_ImplGlfw_InitForOpenGL(window, true);
  ImGui_ImplOpenGL3_Init("#version 330");
}

Ui::~Ui()
{
  ImGui_ImplOpenGL3_Shutdown();
  ImGui_ImplGlfw_Shutdown();
  ImPlot::DestroyContext();
  ImGui::DestroyContext();
}

void Ui::begin_frame()
{
  ImGui_ImplOpenGL3_NewFrame();
  ImGui_ImplGlfw_NewFrame();
  ImGui::NewFrame();
}

void Ui::draw(unsigned int scene_texture, float frame_time_seconds,
              const PresetMaterials &materials, const StorageCask &cask,
              const std::vector<StorageCask::Cell> &cells, EditModel &model,
              RunController &controller)
{
  const ImGuiID dockspace_id = ImGui::DockSpaceOverViewport();

  if(!dock_layout_checked_)
  {
    dock_layout_checked_ = true;
    // Default layout on first run only: an imgui.ini from a previous
    // session restores a non-empty dock node and is left alone.
    ImGuiDockNode *root = ImGui::DockBuilderGetNode(dockspace_id);
    if(root == nullptr || root->IsEmpty())
    {
      ImGui::DockBuilderRemoveNode(dockspace_id);
      ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_DockSpace);
      ImGui::DockBuilderSetNodeSize(dockspace_id,
                                    ImGui::GetMainViewport()->WorkSize);
      ImGuiID center = dockspace_id;
      const ImGuiID right = ImGui::DockBuilderSplitNode(
          center, ImGuiDir_Right, 0.32f, nullptr, &center);
      // THE RUN PANEL GETS A NODE OF ITS OWN, and that is a layout choice with
      // a consequence at A6: ImGui SKIPS a docked window that is not the
      // selected tab (Begin returns false and the body never runs), so a panel
      // sharing a tab bar draws only when it is selected. Run is the one panel
      // a user watches while something else is happening, so it sits above the
      // tab bar rather than in it.
      ImGuiID right_top = right;
      const ImGuiID right_bottom = ImGui::DockBuilderSplitNode(
          right, ImGuiDir_Down, 0.62f, nullptr, &right_top);
      ImGui::DockBuilderDockWindow("Viewport", center);
      // RESULTS SHARES THE CENTRE WITH THE VIEWPORT rather than joining the
      // right column's tab bar, and that is a layout choice with a reason: it
      // draws two tables and a spectrum, and the right column is a third of
      // the window. It is a TAB of the centre node, so it draws when it is
      // selected - which the scripted pass's focus cycle reaches, exactly as
      // it does for the three sharing the column below.
      ImGui::DockBuilderDockWindow("Results", center);
      ImGui::DockBuilderDockWindow("Run", right_top);
      // Stats, Attenuation and the four editing panels share the rest of the
      // column as tabs. Six tabs in one node is a lot, and the alternative is
      // worse: a second column would take the Viewport below a third of the
      // window, and the panels a user edits in are the ones they open one at a
      // time. The scripted pass's focus cycle reaches every one of them, which
      // is what A14's coverage assertion rests on.
      ImGui::DockBuilderDockWindow("Stats", right_bottom);
      ImGui::DockBuilderDockWindow("Attenuation", right_bottom);
      ImGui::DockBuilderDockWindow("Geometry", right_bottom);
      ImGui::DockBuilderDockWindow("Source", right_bottom);
      ImGui::DockBuilderDockWindow("Physics & VR", right_bottom);
      ImGui::DockBuilderDockWindow("Tallies", right_bottom);
      ImGui::DockBuilderFinish(dockspace_id);
    }
  }

  if(ImGui::BeginMainMenuBar())
  {
    if(ImGui::BeginMenu("Debug"))
    {
      ImGui::MenuItem("ImGui demo", nullptr, &show_imgui_demo_);
      ImGui::MenuItem("ImPlot demo", nullptr, &show_implot_demo_);
      ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
  }

  const bool viewport_body = ImGui::Begin("Viewport");
  count(kViewport, viewport_body);
  if(viewport_body)
  {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    viewport_width_ = std::max(1, static_cast<int>(avail.x));
    viewport_height_ = std::max(1, static_cast<int>(avail.y));
    // Flip V: FBO textures are bottom-up relative to ImGui's UV space.
    ImGui::Image(static_cast<ImTextureID>(scene_texture),
                 ImVec2(static_cast<float>(viewport_width_),
                        static_cast<float>(viewport_height_)),
                 ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f));
  }
  ImGui::End();

  frame_times_ms_[static_cast<size_t>(history_offset_)] =
      frame_time_seconds * 1000.0f;
  history_offset_ =
      (history_offset_ + 1) % static_cast<int>(frame_times_ms_.size());
  history_count_ =
      std::min(history_count_ + 1, static_cast<int>(frame_times_ms_.size()));

  const bool stats_body = ImGui::Begin("Stats");
  count(kStats, stats_body);
  if(stats_body)
  {
    ImGui::Text("frame time: %.2f ms (%.0f FPS)",
                static_cast<double>(frame_time_seconds) * 1000.0,
                frame_time_seconds > 0.0f
                    ? 1.0 / static_cast<double>(frame_time_seconds)
                    : 0.0);
    if(ImPlot::BeginPlot("##frame_times", ImVec2(-1.0f, -1.0f)))
    {
      ImPlot::SetupAxes("frame", "ms", ImPlotAxisFlags_AutoFit,
                        ImPlotAxisFlags_AutoFit);
      ImPlotSpec spec;
      spec.Offset = history_count_ == static_cast<int>(frame_times_ms_.size())
                        ? history_offset_
                        : 0;
      ImPlot::PlotLine("frame time", frame_times_ms_.data(), history_count_,
                       1.0, 0.0, spec);
      ImPlot::EndPlot();
    }
  }
  ImGui::End();

  // THE PANELS REPORT THEIR OWN BODIES, because only they know: each calls
  // Begin itself, and Begin's answer is the thing being counted.
  count(kRun, run_panel_.draw(model, controller));
  count(kResults, results_panel_.draw(controller));
  count(kAttenuation, attenuation_panel_.draw(materials));
  count(kGeometry, geometry_panel_.draw(model, cells, cask, controller));
  count(kSource, source_panel_.draw(model));
  count(kPhysics, physics_panel_.draw(model));
  count(kTallies, tallies_panel_.draw(model, controller));

  if(show_imgui_demo_)
  {
    ImGui::ShowDemoWindow(&show_imgui_demo_);
  }
  if(show_implot_demo_)
  {
    ImPlot::ShowDemoWindow(&show_implot_demo_);
  }
}

void Ui::end_frame()
{
  ImGui::Render();
  ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

void Ui::count(Panel panel, bool body)
{
  PanelCoverage &entry = coverage_[static_cast<std::size_t>(panel)];
  ++entry.calls;
  if(body)
    ++entry.bodies;
}

void Ui::cycle_focus()
{
  // SetWindowFocus by NAME selects a docked window's TAB, which is exactly what
  // this has to do: since G5c there are TWO tab bars - Viewport and Results
  // share the centre node, and since G5d SIX windows share the right column's
  // lower one (Stats, Attenuation and the four editing panels) - and only the
  // selected tab of each runs its body.
  // Focusing the one panel that has a node to itself costs nothing and keeps
  // the walk uniform.
  const int panel =
      (focus_frame_ / kFocusDwellFrames) % static_cast<int>(kPanelCount);
  if(focus_frame_ % kFocusDwellFrames == 0)
    ImGui::SetWindowFocus(coverage_[static_cast<std::size_t>(panel)].name);
  ++focus_frame_;
}

} // namespace nse::app
