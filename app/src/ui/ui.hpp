#pragma once

#include <array>

struct GLFWwindow;

namespace nse::app {

// ImGui + ImPlot lifetime and the application's panels: the Viewport
// (3D scene texture), Stats (frame-time readout + rolling ImPlot graph),
// and the demo windows behind a Debug menu.
class Ui {
public:
    explicit Ui(GLFWwindow* window);
    ~Ui();

    Ui(const Ui&) = delete;
    Ui& operator=(const Ui&) = delete;

    void begin_frame();

    // Builds all panels. `scene_texture` is the scene FBO's colour texture,
    // shown in the Viewport panel.
    void draw(unsigned int scene_texture, float frame_time_seconds);

    // Renders the accumulated draw data to the current framebuffer.
    void end_frame();

    // Pixel size the Viewport panel wants the scene rendered at (from the
    // last drawn frame; always >= 1).
    int viewport_width() const { return viewport_width_; }
    int viewport_height() const { return viewport_height_; }

private:
    int viewport_width_ = 800;
    int viewport_height_ = 600;
    bool show_imgui_demo_ = false;
    bool show_implot_demo_ = false;
    bool dock_layout_checked_ = false;

    // Rolling frame-time history (milliseconds).
    std::array<float, 512> frame_times_ms_{};
    int history_offset_ = 0;
    int history_count_ = 0;
};

} // namespace nse::app
