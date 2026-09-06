#pragma once

#include "ui/attenuation_panel.hpp"
#include "ui/geometry_panel.hpp"
#include "ui/run_panel.hpp"

#include <array>

struct GLFWwindow;

namespace nse::app
{

class PresetMaterials;
class RunController;
struct StorageCask;

// ImGui + ImPlot lifetime and the application's panels: the Viewport
// (3D scene texture), Stats (frame-time readout + rolling ImPlot graph),
// the Run panel over the controller, the Attenuation baseline panel, the
// read-only Geometry (cask) panel, and the demo windows behind a Debug menu.
class Ui
{
public:
  explicit Ui(GLFWwindow *window);
  ~Ui();

  Ui(const Ui &) = delete;
  Ui &operator=(const Ui &) = delete;

  void begin_frame();

  // Builds all panels. `scene_texture` is the scene FBO's colour texture,
  // shown in the Viewport panel; `materials` feeds the Attenuation panel;
  // `cask` feeds the Geometry panel and the scene; `controller` feeds the Run
  // panel and is the ONE thing here that is not const - the Run and Stop
  // buttons call into it, and it converts every engine failure into a state
  // and a message rather than an exception (G5-D4).
  void draw(unsigned int scene_texture, float frame_time_seconds,
            const PresetMaterials &materials, const StorageCask &cask,
            RunController &controller);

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

  RunPanel run_panel_;
  AttenuationPanel attenuation_panel_;
  GeometryPanel geometry_panel_;

  // Rolling frame-time history (milliseconds).
  std::array<float, 512> frame_times_ms_{};
  int history_offset_ = 0;
  int history_count_ = 0;
};

} // namespace nse::app
