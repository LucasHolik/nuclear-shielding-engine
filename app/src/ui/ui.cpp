#include "ui/ui.hpp"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <imgui_internal.h> // DockBuilder API (default dock layout)
#include <implot.h>

#include <algorithm>
#include <cstdint>

namespace nse::app {

Ui::Ui(GLFWwindow* window) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    ImGui::StyleColorsDark();

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 330");
}

Ui::~Ui() {
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
}

void Ui::begin_frame() {
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
}

void Ui::draw(unsigned int scene_texture, float frame_time_seconds,
              const PresetMaterials& materials) {
    const ImGuiID dockspace_id = ImGui::DockSpaceOverViewport();

    if (!dock_layout_checked_) {
        dock_layout_checked_ = true;
        // Default layout on first run only: an imgui.ini from a previous
        // session restores a non-empty dock node and is left alone.
        ImGuiDockNode* root = ImGui::DockBuilderGetNode(dockspace_id);
        if (root == nullptr || root->IsEmpty()) {
            ImGui::DockBuilderRemoveNode(dockspace_id);
            ImGui::DockBuilderAddNode(dockspace_id,
                                      ImGuiDockNodeFlags_DockSpace);
            ImGui::DockBuilderSetNodeSize(
                dockspace_id, ImGui::GetMainViewport()->WorkSize);
            ImGuiID center = dockspace_id;
            const ImGuiID right = ImGui::DockBuilderSplitNode(
                center, ImGuiDir_Right, 0.32f, nullptr, &center);
            ImGui::DockBuilderDockWindow("Viewport", center);
            // Stats and Attenuation share the right column as tabs.
            ImGui::DockBuilderDockWindow("Stats", right);
            ImGui::DockBuilderDockWindow("Attenuation", right);
            ImGui::DockBuilderFinish(dockspace_id);
        }
    }

    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("Debug")) {
            ImGui::MenuItem("ImGui demo", nullptr, &show_imgui_demo_);
            ImGui::MenuItem("ImPlot demo", nullptr, &show_implot_demo_);
            ImGui::EndMenu();
        }
        ImGui::EndMainMenuBar();
    }

    if (ImGui::Begin("Viewport")) {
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
    history_count_ = std::min(history_count_ + 1,
                              static_cast<int>(frame_times_ms_.size()));

    if (ImGui::Begin("Stats")) {
        ImGui::Text("frame time: %.2f ms (%.0f FPS)",
                    static_cast<double>(frame_time_seconds) * 1000.0,
                    frame_time_seconds > 0.0f
                        ? 1.0 / static_cast<double>(frame_time_seconds)
                        : 0.0);
        if (ImPlot::BeginPlot("##frame_times", ImVec2(-1.0f, -1.0f))) {
            ImPlot::SetupAxes("frame", "ms",
                              ImPlotAxisFlags_AutoFit,
                              ImPlotAxisFlags_AutoFit);
            ImPlotSpec spec;
            spec.Offset = history_count_ == static_cast<int>(
                                                frame_times_ms_.size())
                              ? history_offset_
                              : 0;
            ImPlot::PlotLine("frame time", frame_times_ms_.data(),
                             history_count_, 1.0, 0.0, spec);
            ImPlot::EndPlot();
        }
    }
    ImGui::End();

    attenuation_panel_.draw(materials);

    if (show_imgui_demo_) {
        ImGui::ShowDemoWindow(&show_imgui_demo_);
    }
    if (show_implot_demo_) {
        ImPlot::ShowDemoWindow(&show_implot_demo_);
    }
}

void Ui::end_frame() {
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

} // namespace nse::app
