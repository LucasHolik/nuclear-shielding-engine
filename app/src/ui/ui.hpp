#pragma once

#include "ui/attenuation_panel.hpp"
#include "ui/files_panel.hpp"
#include "ui/geometry_panel.hpp"
#include "ui/heatmap_panel.hpp"
#include "ui/physics_panel.hpp"
#include "ui/results_panel.hpp"
#include "ui/run_panel.hpp"
#include "ui/source_panel.hpp"
#include "ui/tallies_panel.hpp"
#include "ui/theme.hpp"
#include "ui/tracks_panel.hpp"
#include "ui/viewport_panel.hpp"

#include <array>
#include <cstddef>
#include <filesystem>
#include <vector>

struct GLFWwindow;

namespace nse::app
{

class EditModel;
class FileModel;
class PresetMaterials;
class RunController;
struct StorageCask;

// ImGui + ImPlot lifetime and the application's panels: the Viewport
// (3D scene texture), Stats (frame-time readout + rolling ImPlot graph),
// the Run panel over the controller, the Results panel over the view-model,
// the Attenuation baseline panel, and - since G5d - the four EDITING panels
// over the edit model (Geometry, Source, Physics & VR, Tallies), and - since
// G5e - the Files panel with the File menu and the dirty-close guard beside it,
// plus the demo windows behind a Debug menu. G6d added the Tracks panel and
// G6f the Heatmap panel, the twelfth - and with it the View menu's Reset
// layout and the stored layout version that makes the THIRTEENTH somebody's
// easy case (G6f-D8).
class Ui
{
public:
  explicit Ui(GLFWwindow *window, const std::filesystem::path &exe_dir = {});
  ~Ui();

  Ui(const Ui &) = delete;
  Ui &operator=(const Ui &) = delete;

  void begin_frame();

  // Builds all panels. `scene_texture` is the scene FBO's colour texture,
  // shown in the Viewport panel; `materials` feeds the Attenuation panel;
  // `preview` describes the editable shells independently of the run scene,
  // re-derived by the frame loop when the model's shells move (G5d-D9);
  // `model` is THE scenario the
  // app is editing (G5d-D1), which the Run panel's two scenario boxes write to;
  // `controller` feeds the Run and Results panels. The last two are the only
  // things here that are not const - the Run, Stop, Apply and Export buttons
  // call into the controller, and it converts every engine failure into a state
  // and a message rather than an exception (G5-D4).
  void draw(unsigned int scene_texture, GraphicsLimits limits,
            float frame_time_seconds, const PresetMaterials *materials,
            const SceneGeometry &preview, EditModel &model,
            RunController &controller, FileModel &files);

  // Renders the accumulated draw data to the current framebuffer.
  void end_frame();

  // True when ImGui saw mouse, wheel, keyboard, or active-widget input this
  // frame (used for adaptive frame pacing).
  bool has_input_activity() const;

  const UiFonts &fonts() const { return fonts_; }

  ViewportRequest viewport_request(bool focused) const
  {
    return viewport_panel_.request(focused);
  }
  void viewport_message(const std::string &text)
  {
    viewport_panel_.message(text);
  }
  void focus_viewport(); // bounded windowed camera exercise

  // The Tracks panel's presentation state, which the frame loop advances and
  // hands to the renderer as uniforms (G6d-D4). The same shape
  // `viewport_request()` already has one accessor up: the panel owns the
  // control, main owns the clock and the draw.
  TrackDisplay &track_display() { return tracks_panel_.display(); }

  // THE HEATMAP'S DERIVED VIEW, ONCE PER FRAME AND SHARED (Phase 9 F-D5). The
  // panel derives it at the top of its `draw()` and retains it; main reads it
  // afterwards for the two vertex streams and for the pick. Two derivations
  // would let the legend and the picture disagree by a frame, which is what
  // this accessor exists to make impossible.
  const HeatmapView &heatmap_view() const { return heatmap_panel_.view(); }
  // The picture's two uniforms - visibility and opacity - which change no
  // buffer (F-D3).
  const HeatmapDisplay &heatmap_display() const
  {
    return heatmap_panel_.display();
  }

  // --- the scripted pass's two hooks (Phase 9 G5-D8) ------------------------

  // Focus one panel per turn, so a headless pass that touches nothing does not
  // leave every non-selected tab undrawn. Call once per frame, between
  // begin_frame() and draw(), and only in a scripted pass.
  void cycle_focus();

  // --- the dirty-close guard (Phase 9 G5e-D5) -------------------------------
  //
  // THE CLOSE REQUEST IS ANSWERED, NOT OBSERVED. GLFW's close flag is sticky
  // and the frame loop is what lowers it (`Window::clear_close_request`); this
  // is the other half - the modal that asks Save / Discard / Cancel, raised
  // from the MENU-BAR block rather than from a panel, because that block runs
  // every frame while a docked panel's body runs only when its tab is selected.
  // A guard that lived in the Files panel would cancel the close and draw
  // nothing: a window that will not shut and says nothing about why.

  // The user asked to close and the scenario is dirty. Idempotent - the frame
  // loop calls it on every frame the request is outstanding.
  void request_close_guard();

  // Has the guard been answered with Save or Discard? The frame loop's own
  // condition, so the modal is drawn out before the window goes.
  //
  // THE FRAME BUDGET IS NOT A CLOSE REQUEST AND THE GUARD NEVER SEES IT
  // (G5-D8): `--frames` ends the loop by its own clause, which is what makes
  // the headless pass terminate, and a guard that could intercept it would be
  // a CI timeout.
  bool close_confirmed() const { return close_confirmed_; }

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
  //
  // BOTH COUNT FRAMES IN THE DOCKED LAYOUT, WHICH EXCLUDES THE FIRST (Phase 9
  // G5f-D1). On its first frame ImGui runs EVERY window's body before the dock
  // layout has placed any of them - `--frames 1` reports `bodies 1` for all
  // ten panels, driven rather than reasoned - and only from the second frame
  // on does a docked tab that is not selected skip its body. So an assertion
  // of "drew at least once" over a count that included frame 0 would pass a
  // focus cycle that skipped a panel altogether, which is the one defect the
  // counter exists to catch. `count()` therefore ignores the first frame, for
  // both numbers alike, so `calls` stays the denominator `bodies` is read
  // against.
  struct PanelCoverage
  {
    const char *name = "";
    long calls = 0;
    long bodies = 0;
  };
  static constexpr std::size_t kPanelCount = 12;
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
    kFiles,
    kTracks,
    kHeatmap,
    kPanelEnumCount
  };
  static_assert(static_cast<std::size_t>(kPanelEnumCount) == kPanelCount);
  void count(Panel panel, bool body);
  // The File and Debug menus, on the one block that runs every frame.
  void draw_menu_bar();
  // ONE PLACE EXECUTES A FILE COMMAND, whichever surface asked for it, with the
  // run-in-flight confirm in front of it (G5e-D8) - so the confirm and the
  // refusals are written once rather than once per surface.
  void run_file_command(FileModel &files, EditModel &model,
                        RunController &controller);
  void draw_close_guard(FileModel &files, EditModel &model);
  ViewportPanel viewport_panel_;
  UiFonts fonts_;
  bool show_imgui_demo_ = false;
  bool show_implot_demo_ = false;
  bool dock_layout_checked_ = false;
  // THE LAYOUT VERSION, READ AND WRITTEN THROUGH ImGui's OWN SETTINGS SEAM
  // (Phase 9 G6f-D8, closing O7). A handler registered in the constructor -
  // before the first `NewFrame`, which is when ImGui loads the ini - parses a
  // `Version=` line into this int and writes it back out. It is an int rather
  // than an accessor pair because the handler is a C callback that takes a
  // `void *`, and this is the smallest thing that can be handed to one.
  //
  // 0 IS "AN INI THAT CARRIES NONE", which is every layout written before G6f
  // - and the reason the Files panel and the Tracks panel were each invisible
  // to an existing user in turn. `layout_decision` is the rule.
  int stored_layout_version_ = 0;
  bool reset_layout_requested_ = false;

  RunPanel run_panel_;
  FilesPanel files_panel_;
  ResultsPanel results_panel_;
  AttenuationPanel attenuation_panel_;
  GeometryPanel geometry_panel_;
  SourcePanel source_panel_;
  PhysicsPanel physics_panel_;
  TalliesPanel tallies_panel_;
  TracksPanel tracks_panel_;
  HeatmapPanel heatmap_panel_;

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
                                                    {"Tallies", 0, 0},
                                                    {"Files", 0, 0},
                                                    {"Tracks", 0, 0},
                                                    {"Heatmap", 0, 0}}};
  // Frames spent on each panel before the focus moves on. Long enough that a
  // panel is genuinely the selected tab for a few frames, short enough that a
  // 200-frame budget walks the whole set several times: one full cycle is
  // kFocusDwellFrames x kPanelCount frames after the first, the last panel is
  // first named on frame 50, and a budget that never reaches it fails the
  // coverage assertion in main() naming the panels it never reached (driven at
  // A14, when there were ten panels and the figures were 45 and 46: 50 frames
  // fails, 51 passes). NOT refused at the flag (G5f-D1): the
  // minimum is a product of two private constants of this class, and a refusal
  // would put a third copy of the arithmetic in main() for the sake of a pass
  // nobody runs short on purpose. G6d's eleventh panel moved the arithmetic
  // with it, and G6f's TWELFTH moves it again: one cycle is
  // kFocusDwellFrames x kPanelCount = 60 frames, the last panel is first named
  // on frame 55, and `--camera-smoke` takes the focus at frame 70 - so the
  // whole cycle still completes before the camera exercise begins, and the two
  // instruments still fit inside one another rather than one starving the
  // other.
  static constexpr int kFocusDwellFrames = 5;
  int focus_frame_ = 0;
  // How many frames draw() has completed. The first is the one the counter
  // ignores (see PanelCoverage).
  long frames_drawn_ = 0;

  // A New or an Open that is waiting for the "discard the run?" confirm - the
  // whole request, because a press that named a file has to still be about THAT
  // file when the confirm is answered a few frames later.
  FileRequest pending_file_request_;
  bool close_guard_open_ = false;
  bool close_confirmed_ = false;
  // Did a save PRESSED IN THE GUARD fail? The guard draws the file
  // model's message only then - `files.message()` is otherwise whatever
  // the last operation left, which is not this modal's to report.
  bool close_guard_save_failed_ = false;
};

} // namespace nse::app
