#pragma once

#include "ui/attenuation_panel.hpp"
#include "ui/geometry_panel.hpp"
#include "ui/physics_panel.hpp"
#include "ui/results_panel.hpp"
#include "ui/run_panel.hpp"
#include "ui/source_panel.hpp"
#include "ui/tallies_panel.hpp"

#include <array>
#include <cstddef>
#include <vector>

struct GLFWwindow;

namespace nse::app
{

class EditModel;
class PresetMaterials;
class RunController;
struct StorageCask;

// ImGui + ImPlot lifetime and the application's panels: the Viewport
// (3D scene texture), Stats (frame-time readout + rolling ImPlot graph),
// the Run panel over the controller, the Results panel over the view-model,
// the Attenuation baseline panel, and - since G5d - the four EDITING panels
// over the edit model (Geometry, Source, Physics & VR, Tallies), plus the demo
// windows behind a Debug menu.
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
  // `cells` are the shells as the Geometry table and the scene view need them,
  // re-derived by the frame loop when the model's shells move (G5d-D9);
  // `model` is THE scenario the
  // app is editing (G5d-D1), which the Run panel's two scenario boxes write to;
  // `controller` feeds the Run and Results panels. The last two are the only
  // things here that are not const - the Run, Stop, Apply and Export buttons
  // call into the controller, and it converts every engine failure into a state
  // and a message rather than an exception (G5-D4).
  void draw(unsigned int scene_texture, float frame_time_seconds,
            const PresetMaterials &materials,
            const std::vector<StorageCask::Cell> &cells, EditModel &model,
            RunController &controller);

  // Renders the accumulated draw data to the current framebuffer.
  void end_frame();

  // Pixel size the Viewport panel wants the scene rendered at (from the
  // last drawn frame; always >= 1).
  int viewport_width() const { return viewport_width_; }
  int viewport_height() const { return viewport_height_; }

  // --- the scripted pass's two hooks (Phase 9 G5-D8) ------------------------

  // Focus one panel per turn, so a headless pass that touches nothing does not
  // leave every non-selected tab undrawn. Call once per frame, between
  // begin_frame() and draw(), and only in a scripted pass.
  void cycle_focus();

  // What each panel did over the run, so far.
  //
  // TWO NUMBERS AND NOT ONE, and the difference between them is the whole
  // reason this exists. ImGui SKIPS a docked window that is not the selected
  // tab: `Begin` returns false and the BODY never runs. A counter of draw()
  // CALLS would therefore come back green over panels that drew nothing, which
  // is this project's oldest refusal wearing a new hat - so `bodies` counts the
  // frames in which Begin returned true, and both are reported. Their
  // difference is what tells a reader whether a zero means "not drawn" or "not
  // reached".
  struct PanelCoverage
  {
    const char *name = "";
    long calls = 0;
    long bodies = 0;
  };
  static constexpr std::size_t kPanelCount = 9;
  const std::array<PanelCoverage, kPanelCount> &coverage() const
  {
    return coverage_;
  }

private:
  // The order the panels are counted in, and the order cycle_focus() walks -
  // the same order coverage_ is initialised in, and kPanelCount above is its
  // length (static_assert below, because two lists that must agree should say
  // so at compile time rather than by inspection).
  enum Panel
  {
    kViewport,
    kStats,
    kRun,
    kResults,
    kAttenuation,
    kGeometry,
    kSource,
    kPhysics,
    kTallies,
    kPanelEnumCount
  };
  static_assert(static_cast<std::size_t>(kPanelEnumCount) == kPanelCount);
  void count(Panel panel, bool body);
  int viewport_width_ = 800;
  int viewport_height_ = 600;
  bool show_imgui_demo_ = false;
  bool show_implot_demo_ = false;
  bool dock_layout_checked_ = false;

  RunPanel run_panel_;
  ResultsPanel results_panel_;
  AttenuationPanel attenuation_panel_;
  GeometryPanel geometry_panel_;
  SourcePanel source_panel_;
  PhysicsPanel physics_panel_;
  TalliesPanel tallies_panel_;

  // Rolling frame-time history (milliseconds).
  std::array<float, 512> frame_times_ms_{};
  int history_offset_ = 0;
  int history_count_ = 0;

  std::array<PanelCoverage, kPanelCount> coverage_{{{"Viewport", 0, 0},
                                                    {"Stats", 0, 0},
                                                    {"Run", 0, 0},
                                                    {"Results", 0, 0},
                                                    {"Attenuation", 0, 0},
                                                    {"Geometry", 0, 0},
                                                    {"Source", 0, 0},
                                                    {"Physics & VR", 0, 0},
                                                    {"Tallies", 0, 0}}};
  // Frames spent on each panel before the focus moves on. Long enough that a
  // panel is genuinely the selected tab for a few frames, short enough that a
  // 200-frame budget walks the whole set several times.
  static constexpr int kFocusDwellFrames = 5;
  int focus_frame_ = 0;
};

} // namespace nse::app
