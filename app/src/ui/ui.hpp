#pragma once

#include "edit_model.hpp"
#include "layout.hpp"
#include "platform/file_dialog.hpp"
#include "ui/attenuation_panel.hpp"
#include "ui/geometry_panel.hpp"
#include "ui/heatmap_panel.hpp"
#include "ui/physics_panel.hpp"
#include "ui/results_panel.hpp"
#include "ui/run_panel.hpp"
#include "ui/settings_modal.hpp"
#include "ui/source_panel.hpp"
#include "ui/tallies_panel.hpp"
#include "ui/theme.hpp"
#include "ui/tracks_panel.hpp"
#include "ui/viewport_panel.hpp"

#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>

struct GLFWwindow;

namespace nse::app
{

struct AppSettings;
struct PrimaryRunControl;
class EditModel;
class FileModel;
class PresetMaterials;
class RunController;

// ImGui + ImPlot lifetime, persistent workstation chrome (menu bar, top
// simulation toolbar, bottom status bar), three-zone DockBuilder layout,
// global shortcuts, native/fallback file dialogs, Settings modal, and the
// nine primary docked panels plus toggleable tool windows.
class Ui
{
public:
  explicit Ui(GLFWwindow *window, const std::filesystem::path &exe_dir = {});
  ~Ui();

  Ui(const Ui &) = delete;
  Ui &operator=(const Ui &) = delete;

  void begin_frame();

  // Builds the menu bar, persistent top toolbar, persistent bottom status bar,
  // DockSpace, modals, primary panels, and toggleable tool windows.
  void draw(unsigned int scene_texture, GraphicsLimits limits,
            float frame_time_seconds, bool data_loading,
            const PresetMaterials *materials, const SceneGeometry &preview,
            EditModel &model, RunController &controller, FileModel &files,
            AppSettings &settings, const std::filesystem::path &settings_file,
            const std::filesystem::path &default_recent_file,
            int monitor_refresh_hz, bool scripted);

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
  void focus_heatmap();
  std::optional<CameraPreset> take_camera_preset();

  TrackDisplay &track_display() { return tracks_panel_.display(); }
  const HeatmapView &heatmap_view() const { return heatmap_panel_.view(); }
  const HeatmapDisplay &heatmap_display() const
  {
    return heatmap_panel_.display();
  }

  // --- the scripted pass's two hooks (Phase 9 G5-D8) ------------------------

  // Focus one primary docked panel per turn so a headless pass walks every
  // docked tab. Call once per frame between begin_frame() and draw(), and only
  // in a scripted pass.
  void cycle_focus();

  // --- the dirty-close guard (Phase 9 G5e-D5) -------------------------------

  // The user asked to close and the scenario is dirty. Idempotent - the frame
  // loop calls it on every frame the request is outstanding.
  void request_close_guard();

  // Has the guard been answered with Save or Discard (or File -> Quit on a
  // clean scenario)?
  bool close_confirmed() const { return close_confirmed_; }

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

  struct PersistedLayoutState
  {
    int version = 0;
    LayoutPreset preset = LayoutPreset::standard;
  };

private:
  enum Panel
  {
    kViewport,
    kResults,
    kRun,
    kGeometry,
    kSource,
    kPhysics,
    kTallies,
    kHeatmap,
    kTracks,
    kPanelEnumCount
  };
  static_assert(static_cast<std::size_t>(kPanelEnumCount) == kPanelCount);

  enum class FileCommand
  {
    none,
    create,
    open,
    save,
    save_as,
    export_csv
  };

  struct FileRequest
  {
    FileCommand command = FileCommand::none;
    std::filesystem::path path;
  };

  enum class FallbackPathMode
  {
    none,
    open,
    save_as,
    export_csv
  };

  enum class PendingDirtyAction
  {
    none,
    create,
    open_dialog,
    open_path,
    revert,
    quit
  };

  void count(Panel panel, bool body);
  void ensure_dock_layout(unsigned int dockspace_id, bool scripted);
  bool has_any_input_errors(const EditModel &model);
  PrimaryRunControl compute_primary_run_control(
      bool data_loading, const EditModel &model,
      const RunController &controller);
  void trigger_primary_run(bool data_loading, EditModel &model,
                           RunController &controller);
  void draw_menu_bar(bool data_loading, EditModel &model,
                     RunController &controller, FileModel &files,
                     const AppSettings &settings);
  void draw_top_toolbar(bool data_loading, EditModel &model,
                        RunController &controller, const FileModel &files);
  void draw_bottom_status_bar(bool data_loading,
                              const PresetMaterials *materials,
                              const EditModel &model,
                              const RunController &controller);
  void handle_shortcuts(bool data_loading, EditModel &model,
                        RunController &controller, FileModel &files,
                        const AppSettings &settings);
  void request_dirty_action(PendingDirtyAction action,
                            const std::filesystem::path &path,
                            EditModel &model, FileModel &files,
                            RunController &controller);
  void trigger_open(const FileModel &files);
  void trigger_save(FileModel &files, EditModel &model);
  void trigger_save_as(const FileModel &files, const EditModel &model);
  void trigger_export_csv(const FileModel &files,
                          const RunController &controller);
  void trigger_quit(const EditModel &model, const RunController &controller);
  void run_file_command(FileModel &files, EditModel &model,
                        RunController &controller);
  void draw_fallback_path_modal(const FileModel &files);
  void draw_apply_confirm(EditModel &model, RunController &controller);
  void draw_quit_busy_confirm();
  void draw_error_notice();
  void draw_close_guard(FileModel &files, EditModel &model,
                        const RunController &controller);
  void draw_stats_window(float frame_time_seconds);
  void focus_panel(Panel panel);

  ViewportPanel viewport_panel_;
  UiFonts fonts_;
  FileDialog file_dialog_;
  SettingsModal settings_modal_;

#ifndef NDEBUG
  bool show_imgui_demo_ = false;
  bool show_implot_demo_ = false;
#endif
  bool show_stats_ = false;
  bool show_attenuation_ = false;
  bool dock_layout_checked_ = false;
  bool reset_layout_requested_ = false;
  PersistedLayoutState persisted_layout_;
  bool pending_default_tabs_focus_ = false;
  const char *pending_focus_panel_ = nullptr;
  std::optional<CameraPreset> pending_camera_preset_;

  RunPanel run_panel_;
  ResultsPanel results_panel_;
  AttenuationPanel attenuation_panel_;
  GeometryPanel geometry_panel_;
  SourcePanel source_panel_;
  PhysicsPanel physics_panel_;
  TalliesPanel tallies_panel_;
  TracksPanel tracks_panel_;
  HeatmapPanel heatmap_panel_;

  NumberBoxes toolbar_boxes_;

  std::array<bool, kPanelCount> panel_open_{{
      true,
      true,
      true,
      true,
      true,
      true,
      true,
      true,
      true,
  }};

  // Rolling frame-time history (milliseconds).
  std::array<float, 512> frame_times_ms_{};
  int history_offset_ = 0;
  int history_count_ = 0;

  std::array<PanelCoverage, kPanelCount> coverage_{{
      {"Viewport", 0, 0},
      {"Results", 0, 0},
      {"Run", 0, 0},
      {"Geometry", 0, 0},
      {"Source", 0, 0},
      {"Physics & VR", 0, 0},
      {"Tallies", 0, 0},
      {"Heatmap", 0, 0},
      {"Tracks", 0, 0},
  }};

  // Minimum frames for one full coverage cycle:
  // kFocusDwellFrames * (kPanelCount - 1) + 1 = 5 * 8 + 1 = 41 frames,
  // completing well before --camera-smoke takes focus at frame 70.
  static constexpr int kFocusDwellFrames = 5;
  int focus_frame_ = 0;
  long frames_drawn_ = 0;

  FileRequest queued_file_request_;
  FileRequest pending_file_request_;
  FallbackPathMode fallback_mode_ = FallbackPathMode::none;
  bool fallback_open_requested_ = false;
  std::array<char, 1024> fallback_path_buf_{};
  bool apply_confirm_requested_ = false;
  bool data_error_open_requested_ = false;
  std::string data_error_text_;
  bool error_notice_open_requested_ = false;
  std::string error_notice_title_;
  std::string error_notice_text_;

  std::array<char, 1024> close_guard_path_buf_{};
  bool close_guard_open_ = false;
  bool close_confirmed_ = false;
  bool close_guard_save_failed_ = false;
  PendingDirtyAction pending_dirty_action_ = PendingDirtyAction::none;
  std::filesystem::path pending_dirty_path_;
  bool quit_busy_confirm_requested_ = false;
  bool deferred_shortcut_save_ = false;
  bool deferred_shortcut_save_as_ = false;
  std::size_t issue_cycle_cursor_ = 0;
  std::string export_notice_text_;
  std::string export_notice_full_path_;
  double export_notice_until_ = 0.0;
};

} // namespace nse::app
