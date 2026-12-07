#include "ui/ui.hpp"

#include "budget.hpp"
#include "edit_model.hpp"
#include "file_model.hpp"
#include "layout.hpp"
#include "preset_materials.hpp"
#include "run_controller.hpp"
#include "settings.hpp"
#include "ui/edit_widgets.hpp"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <imgui_internal.h> // DockBuilder API and BeginViewportSideBar
#include <implot.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace nse::app
{

namespace
{

constexpr const char *kLayoutSettingsType = "NseLayout";

void layout_settings_clear(ImGuiContext *, ImGuiSettingsHandler *handler)
{
  *static_cast<Ui::PersistedLayoutState *>(handler->UserData) =
      Ui::PersistedLayoutState{};
}

void *layout_settings_read_open(ImGuiContext *, ImGuiSettingsHandler *handler,
                                const char *)
{
  return handler->UserData;
}

void layout_settings_read_line(ImGuiContext *, ImGuiSettingsHandler *,
                               void *entry, const char *line)
{
  auto *state = static_cast<Ui::PersistedLayoutState *>(entry);
  int version = 0;
  char preset_buf[64] = {};
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
  if(std::sscanf(line, "Version=%d", &version) == 1)
    state->version = version;
  else if(std::sscanf(line, "Preset=%63s", preset_buf) == 1)
    state->preset = parse_layout_preset(preset_buf);
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
}

void layout_settings_write_all(ImGuiContext *, ImGuiSettingsHandler *handler,
                               ImGuiTextBuffer *out)
{
  const auto *state =
      static_cast<const Ui::PersistedLayoutState *>(handler->UserData);
  out->appendf("[%s][Data]\nVersion=%d\nPreset=%s\n\n", handler->TypeName,
               layout_version_to_store(state->version),
               layout_preset_key(state->preset));
}

void copy_text_to_buf(std::string_view text, std::array<char, 1024> &buf)
{
  const std::size_t n = std::min(text.size(), buf.size() - 1);
  std::copy_n(text.begin(), n, buf.begin());
  buf[n] = '\0';
}

const char *shortcut_label(const char *mac_label, const char *other_label)
{
  return ImGui::GetIO().ConfigMacOSXBehaviors ? mac_label : other_label;
}

void draw_spinner(float radius, ImU32 color, float scale)
{
  const ImVec2 pos = ImGui::GetCursorScreenPos();
  const float line_h = ImGui::GetFrameHeight();
  const ImVec2 centre(pos.x + radius + 1.0f * scale, pos.y + line_h * 0.5f);
  ImDrawList *draw_list = ImGui::GetWindowDrawList();
  const float t = static_cast<float>(ImGui::GetTime()) * 6.0f;
  constexpr int kSegments = 18;
  constexpr float kArcSpan = 4.2f;
  draw_list->PathClear();
  for(int i = 0; i <= kSegments; ++i)
  {
    const float a = t + (static_cast<float>(i) / kSegments) * kArcSpan;
    draw_list->PathLineTo(ImVec2(centre.x + std::cos(a) * radius,
                                 centre.y + std::sin(a) * radius));
  }
  draw_list->PathStroke(color, ImDrawFlags_None, 2.0f * scale);
  ImGui::Dummy(ImVec2(radius * 2.0f + 3.0f * scale, line_h));
}

std::string status_state_label(const LiveRunView &live)
{
  switch(live.state)
  {
  case RunState::idle:
    return "Idle";
  case RunState::compiling:
    return "Compiling...";
  case RunState::running:
    if(live.counts.active_workers > 0)
    {
      return "Running (" + std::to_string(live.counts.active_workers) +
             " threads)";
    }
    return "Running";
  case RunState::cancelling:
    return live.apply_pending ? "Restarting..." : "Stopping...";
  case RunState::finished:
    return live.cancelled ? "Stopped" : "Done";
  case RunState::failed:
    return "Failed";
  }
  return "Unknown";
}

ImVec4 status_state_color(const LiveRunView &live, const ThemeColors &c)
{
  switch(live.state)
  {
  case RunState::idle:
    return c.muted_text;
  case RunState::compiling:
    return c.accent;
  case RunState::running:
    return c.ok_green;
  case RunState::cancelling:
    return c.warning_amber;
  case RunState::finished:
    return live.cancelled ? c.warning_amber : c.ok_green;
  case RunState::failed:
    return c.error_red;
  }
  return c.muted_text;
}

std::string truncate_label(const std::string &text, std::size_t max_chars)
{
  if(text.size() <= max_chars || max_chars < 4)
    return text;
  return text.substr(0, max_chars - 3) + "...";
}

} // namespace

Ui::Ui(GLFWwindow *window, const std::filesystem::path &exe_dir)
{
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImPlot::CreateContext();

  ImGuiIO &io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;

  ImGuiSettingsHandler layout_handler;
  layout_handler.TypeName = kLayoutSettingsType;
  layout_handler.TypeHash = ImHashStr(kLayoutSettingsType);
  layout_handler.ClearAllFn = layout_settings_clear;
  layout_handler.ReadOpenFn = layout_settings_read_open;
  layout_handler.ReadLineFn = layout_settings_read_line;
  layout_handler.WriteAllFn = layout_settings_write_all;
  layout_handler.UserData = &persisted_layout_;
  ImGui::AddSettingsHandler(&layout_handler);

  ImGui_ImplGlfw_InitForOpenGL(window, true);
  ImGui_ImplOpenGL3_Init("#version 330");

  const float raw_scale = ImGui_ImplGlfw_GetContentScaleForWindow(window);
  const float ui_scale = (std::isfinite(raw_scale) && raw_scale > 0.0f)
                             ? std::clamp(raw_scale, 1.0f, 3.0f)
                             : 1.0f;
  apply_theme(ImGui::GetStyle());
  if(ui_scale > 1.0f)
  {
    ImGui::GetStyle().ScaleAllSizes(ui_scale);
    ImPlotStyle &plot = ImPlot::GetStyle();
    plot.PlotPadding.x *= ui_scale;
    plot.PlotPadding.y *= ui_scale;
    plot.LabelPadding.x *= ui_scale;
    plot.LabelPadding.y *= ui_scale;
    plot.LegendPadding.x *= ui_scale;
    plot.LegendPadding.y *= ui_scale;
    plot.LegendInnerPadding.x *= ui_scale;
    plot.LegendInnerPadding.y *= ui_scale;
  }
  fonts_ = load_fonts(io, ui_scale, exe_dir);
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

void Ui::ensure_dock_layout(unsigned int dockspace_id, bool scripted)
{
  if(dock_layout_checked_ && !reset_layout_requested_)
    return;

  ImGuiDockNode *root = ImGui::DockBuilderGetNode(dockspace_id);
  const LayoutDecision decision =
      layout_decision(root == nullptr || root->IsEmpty(),
                      persisted_layout_.version, reset_layout_requested_);
  dock_layout_checked_ = true;
  reset_layout_requested_ = false;
  if(!decision.rebuild)
    return;

  panel_open_.fill(true);
  persisted_layout_.version = kLayoutVersion;
  ImGui::MarkIniSettingsDirty();
  ImGui::DockBuilderRemoveNode(dockspace_id);
  ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_DockSpace);
  ImGui::DockBuilderSetNodeSize(dockspace_id,
                                ImGui::GetMainViewport()->WorkSize);

  float left_ratio = 0.25f;
  float right_ratio_of_total = 0.25f;
  if(persisted_layout_.preset == LayoutPreset::focus_3d)
  {
    left_ratio = 0.18f;
    right_ratio_of_total = 0.20f;
  }
  const float right_ratio_of_rest =
      right_ratio_of_total / std::max(0.05f, 1.0f - left_ratio);

  ImGuiID rest = dockspace_id;
  const ImGuiID left = ImGui::DockBuilderSplitNode(dockspace_id, ImGuiDir_Left,
                                                   left_ratio, nullptr, &rest);
  ImGuiID centre = rest;
  const ImGuiID right = ImGui::DockBuilderSplitNode(
      rest, ImGuiDir_Right, right_ratio_of_rest, nullptr, &centre);

  ImGuiID right_top = right;
  const ImGuiID right_bottom = ImGui::DockBuilderSplitNode(
      right, ImGuiDir_Down, 0.65f, nullptr, &right_top);

  // Left zone (~25%): Scenario Builder.
  ImGui::DockBuilderDockWindow("Geometry", left);
  ImGui::DockBuilderDockWindow("Source", left);
  ImGui::DockBuilderDockWindow("Physics & VR", left);
  ImGui::DockBuilderDockWindow("Tallies", left);

  // Centre zone (~50%): Workspace.
  if(persisted_layout_.preset == LayoutPreset::split_analysis)
  {
    ImGuiID centre_top = centre;
    const ImGuiID centre_bottom = ImGui::DockBuilderSplitNode(
        centre, ImGuiDir_Down, 0.42f, nullptr, &centre_top);
    ImGui::DockBuilderDockWindow("Viewport", centre_top);
    ImGui::DockBuilderDockWindow("Results", centre_bottom);
  }
  else
  {
    ImGui::DockBuilderDockWindow("Viewport", centre);
    ImGui::DockBuilderDockWindow("Results", centre);
  }

  // Right zone (~25%): Run on top (35%), 3D Overlays below (65%).
  ImGui::DockBuilderDockWindow("Run", right_top);
  ImGui::DockBuilderDockWindow("Heatmap", right_bottom);
  ImGui::DockBuilderDockWindow("Tracks", right_bottom);

  ImGui::DockBuilderFinish(dockspace_id);
  if(!scripted)
    pending_default_tabs_focus_ = true;
}

bool Ui::has_any_input_errors(const EditModel &model)
{
  const BoxScope toolbar_scope(toolbar_boxes_, model);
  return toolbar_scope.any_error() || run_panel_.has_input_errors(model) ||
         geometry_panel_.has_input_errors(model) ||
         source_panel_.has_input_errors(model) ||
         physics_panel_.has_input_errors(model) ||
         tallies_panel_.has_input_errors(model) ||
         heatmap_panel_.has_input_errors(model) ||
         tracks_panel_.has_input_errors(model);
}

PrimaryRunControl
Ui::compute_primary_run_control(bool data_loading, const EditModel &model,
                                const RunController &controller)
{
  const std::string over_budget = controller.refuse_footprint(model.scenario());
  return resolve_primary_run_control(
      data_loading, model.runnable(), over_budget.empty(), over_budget,
      has_any_input_errors(model), controller.busy(),
      controller.apply_pending(), controller.invariants() != nullptr,
      controller.results_stale(model.scenario()));
}

void Ui::trigger_primary_run(bool data_loading, EditModel &model,
                             RunController &controller)
{
  const PrimaryRunControl ctl =
      compute_primary_run_control(data_loading, model, controller);
  if(!ctl.enabled)
    return;
  if(ctl.action == PrimaryRunAction::restart)
    apply_confirm_requested_ = true;
  else
    controller.start(model.scenario());
}

void Ui::draw(unsigned int scene_texture, GraphicsLimits limits,
              float frame_time_seconds, bool data_loading,
              const PresetMaterials *materials, const SceneGeometry &preview,
              EditModel &model, RunController &controller, FileModel &files,
              AppSettings &settings, const std::filesystem::path &settings_file,
              const std::filesystem::path &default_recent_file,
              int monitor_refresh_hz, bool scripted)
{
  // Persistent chrome is submitted in vertical order before
  // DockSpaceOverViewport so BeginViewportSideBar accumulates non-overlapping
  // insets cleanly.
  draw_menu_bar(data_loading, model, controller, files, settings);
  draw_top_toolbar(data_loading, model, controller, files);
  draw_bottom_status_bar(data_loading, materials, model, controller);

  const ImGuiID dockspace_id =
      ImGui::DockSpaceOverViewport(0, nullptr, ImGuiDockNodeFlags_None);
  ensure_dock_layout(dockspace_id, scripted);

  handle_shortcuts(data_loading, model, controller, files, settings);
  run_file_command(files, model, controller);
  draw_fallback_path_modal(files);
  draw_apply_confirm(model, controller);
  draw_quit_busy_confirm();
  draw_error_notice();
  draw_close_guard(files, model, controller);
  settings_modal_.draw(settings, settings_file, default_recent_file,
                       monitor_refresh_hz, scripted, controller, files,
                       file_dialog_, fonts_);

  const PrimaryRunControl run_ctl =
      compute_primary_run_control(data_loading, model, controller);

  bool preview_mode = controller.working_preview();
  bool show_tracks = tracks_panel_.display().visible;
  bool show_heatmap = heatmap_panel_.display().visible;
  const RunInvariants *inv = controller.invariants();
  ViewportOverlayControls viewport_controls{
      &preview_mode,
      &show_tracks,
      &show_heatmap,
      inv != nullptr && inv->has_tracks,
      inv != nullptr && inv->has_mesh,
      &pending_camera_preset_,
  };
  count(kViewport,
        viewport_panel_.draw(scene_texture, limits, &panel_open_[kViewport],
                             &viewport_controls));
  if(preview_mode != controller.working_preview())
    controller.show_working_preview(preview_mode);
  tracks_panel_.display().visible = show_tracks;
  heatmap_panel_.display().visible = show_heatmap;

  bool open_settings_requested = false;
  count(kRun, run_panel_.draw(model, controller, fonts_,
                              &open_settings_requested, &panel_open_[kRun]));
  if(open_settings_requested)
    settings_modal_.open(settings);

  bool export_csv_requested = false;
  bool results_run_requested = false;
  bool results_focus_tallies = false;
  const char *stale_run_label = run_ctl.action == PrimaryRunAction::restart
                                    ? "Restart with edits"
                                    : "Re-run";
  count(kResults,
        results_panel_.draw(model, controller, fonts_, &export_csv_requested,
                            &panel_open_[kResults], &results_run_requested,
                            run_ctl.enabled, stale_run_label,
                            &results_focus_tallies));
  if(export_csv_requested)
    trigger_export_csv(files, controller);
  if(results_focus_tallies)
    focus_panel(kTallies);

  bool geometry_run_requested = false;
  count(kGeometry,
        geometry_panel_.draw(model, preview, controller, fonts_,
                             &panel_open_[kGeometry], &geometry_run_requested,
                             run_ctl.enabled, run_ctl.label));
  count(kSource, source_panel_.draw(model, fonts_, &panel_open_[kSource]));
  bool physics_focus_geometry = false;
  count(kPhysics, physics_panel_.draw(model, fonts_, &panel_open_[kPhysics],
                                      &physics_focus_geometry));
  if(physics_focus_geometry)
    focus_panel(kGeometry);

  bool heatmap_run_requested = false;
  bool tracks_run_requested = false;
  count(kTallies, tallies_panel_.draw(model, fonts_, &panel_open_[kTallies]));
  count(kHeatmap,
        heatmap_panel_.draw(model, controller, fonts_, &panel_open_[kHeatmap],
                            &heatmap_run_requested));
  count(kTracks,
        tracks_panel_.draw(model, controller, fonts_, &panel_open_[kTracks],
                           &tracks_run_requested));
  if(results_run_requested || geometry_run_requested || heatmap_run_requested ||
     tracks_run_requested)
  {
    trigger_primary_run(data_loading, model, controller);
  }

  if(deferred_shortcut_save_)
  {
    deferred_shortcut_save_ = false;
    trigger_save(files, model);
  }
  if(deferred_shortcut_save_as_)
  {
    deferred_shortcut_save_as_ = false;
    trigger_save_as(files, model);
  }

  if(pending_default_tabs_focus_ && !scripted)
  {
    ImGui::SetWindowFocus("Geometry");
    ImGui::SetWindowFocus("Heatmap");
    ImGui::SetWindowFocus("Viewport");
    pending_default_tabs_focus_ = false;
  }
  if(pending_focus_panel_ != nullptr)
  {
    ImGui::SetWindowFocus(pending_focus_panel_);
    pending_focus_panel_ = nullptr;
  }

  frame_times_ms_[static_cast<size_t>(history_offset_)] =
      frame_time_seconds * 1000.0f;
  history_offset_ =
      (history_offset_ + 1) % static_cast<int>(frame_times_ms_.size());
  history_count_ =
      std::min(history_count_ + 1, static_cast<int>(frame_times_ms_.size()));

  if(show_stats_)
    draw_stats_window(frame_time_seconds);
  if(show_attenuation_)
    attenuation_panel_.draw(materials, &model, fonts_, &show_attenuation_);

#ifndef NDEBUG
  if(show_imgui_demo_)
    ImGui::ShowDemoWindow(&show_imgui_demo_);
  if(show_implot_demo_)
    ImPlot::ShowDemoWindow(&show_implot_demo_);
#endif
  ++frames_drawn_;
}

void Ui::draw_menu_bar(bool data_loading, EditModel &model,
                       RunController &controller, FileModel &files,
                       const AppSettings &settings)
{
  if(!ImGui::BeginMainMenuBar())
    return;

  const bool any_box_error = has_any_input_errors(model);

  if(ImGui::BeginMenu("File"))
  {
    if(ImGui::MenuItem("New", shortcut_label("Cmd+N", "Ctrl+N")))
    {
      request_dirty_action(PendingDirtyAction::create, {}, model, files,
                           controller);
    }
    if(ImGui::MenuItem("Open...", shortcut_label("Cmd+O", "Ctrl+O")))
    {
      request_dirty_action(PendingDirtyAction::open_dialog, {}, model, files,
                           controller);
    }

    if(ImGui::BeginMenu("Open Recent"))
    {
      if(files.recent().empty())
      {
        ImGui::MenuItem("(empty)", nullptr, false, false);
      }
      else
      {
        for(std::size_t i = 0; i < files.recent().size(); ++i)
        {
          const std::filesystem::path &recent = files.recent()[i];
          ImGui::PushID(static_cast<int>(i));
          const std::string label = path_text(recent.filename());
          if(ImGui::MenuItem(label.c_str()))
          {
            request_dirty_action(PendingDirtyAction::open_path, recent, model,
                                 files, controller);
          }
          ImGui::SetItemTooltip("%s", path_text(recent).c_str());
          ImGui::PopID();
        }
        ImGui::Separator();
        if(ImGui::MenuItem("Clear Recent"))
          files.clear_recent();
      }
      ImGui::EndMenu();
    }

    ImGui::Separator();
    if(ImGui::MenuItem("Save", shortcut_label("Cmd+S", "Ctrl+S"), false,
                       !any_box_error))
    {
      trigger_save(files, model);
    }
    if(any_box_error)
      ImGui::SetItemTooltip("Fix invalid numeric input before saving.");

    if(ImGui::MenuItem("Save As...",
                       shortcut_label("Shift+Cmd+S", "Shift+Ctrl+S"), false,
                       !any_box_error))
    {
      trigger_save_as(files, model);
    }
    if(any_box_error)
      ImGui::SetItemTooltip("Fix invalid numeric input before saving.");

    const bool can_revert = model.dirty() && !files.path().empty();
    if(ImGui::MenuItem("Revert to Saved", nullptr, false, can_revert))
    {
      request_dirty_action(PendingDirtyAction::revert, {}, model, files,
                           controller);
    }

    ImGui::Separator();
    if(ImGui::MenuItem("Export Results CSV...", nullptr, false,
                       controller.can_export()))
      trigger_export_csv(files, controller);

    ImGui::Separator();
    if(ImGui::MenuItem("Quit", shortcut_label("Cmd+Q", "Ctrl+Q")))
      trigger_quit(model, controller);

    ImGui::EndMenu();
  }

  if(ImGui::BeginMenu("View"))
  {
    for(std::size_t i = 0; i < kPanelCount; ++i)
      ImGui::MenuItem(coverage_[i].name, nullptr, &panel_open_[i]);

    ImGui::Separator();
    if(ImGui::BeginMenu("Layout Preset"))
    {
      for(const LayoutPreset preset :
          {LayoutPreset::standard, LayoutPreset::split_analysis,
           LayoutPreset::focus_3d})
      {
        const bool selected = persisted_layout_.preset == preset;
        if(ImGui::MenuItem(layout_preset_name(preset), nullptr, selected))
        {
          persisted_layout_.preset = preset;
          reset_layout_requested_ = true;
          ImGui::MarkIniSettingsDirty();
        }
      }
      ImGui::EndMenu();
    }
    if(ImGui::MenuItem("Reset Layout"))
      reset_layout_requested_ = true;
    ImGui::SetItemTooltip("Restore all panels to the active preset layout.");

    ImGui::Separator();
    ImGui::MenuItem("Performance Stats", nullptr, &show_stats_);
    ImGui::EndMenu();
  }

  if(ImGui::BeginMenu("Run"))
  {
    const PrimaryRunControl run_ctl =
        compute_primary_run_control(data_loading, model, controller);
    if(ImGui::MenuItem(run_ctl.label,
                       shortcut_label("F5 / Cmd+R", "F5 / Ctrl+R"), false,
                       run_ctl.enabled))
    {
      trigger_primary_run(data_loading, model, controller);
    }
    ImGui::SetItemTooltip("%s", run_ctl.tooltip.c_str());

    if(ImGui::MenuItem("Stop", shortcut_label("Cmd+.", "Ctrl+."), false,
                       controller.busy()))
    {
      controller.request_stop();
    }
    ImGui::SetItemTooltip("Stop simulation at the next history boundary, "
                          "keeping completed chunks.");
    ImGui::EndMenu();
  }

  if(ImGui::BeginMenu("Tools"))
  {
    ImGui::MenuItem("Attenuation Calculator", nullptr, &show_attenuation_);
    if(ImGui::MenuItem("Settings...", shortcut_label("Cmd+,", "Ctrl+,")))
      settings_modal_.open(settings);
    ImGui::EndMenu();
  }

#ifndef NDEBUG
  if(ImGui::BeginMenu("Debug"))
  {
    ImGui::MenuItem("ImGui Demo", nullptr, &show_imgui_demo_);
    ImGui::MenuItem("ImPlot Demo", nullptr, &show_implot_demo_);
    ImGui::EndMenu();
  }
#endif

  ImGui::EndMainMenuBar();
}

void Ui::draw_top_toolbar(bool data_loading, EditModel &model,
                          RunController &controller, const FileModel &files)
{
  ImGuiViewport *viewport = ImGui::GetMainViewport();
  const ImGuiStyle &style = ImGui::GetStyle();
  const ThemeColors &c = theme_colors();
  const float scale = ui_scale();
  const float toolbar_height =
      ImGui::GetFrameHeight() + style.FramePadding.y * 2.0f + 2.0f * scale;

  constexpr ImGuiWindowFlags kBarFlags =
      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNavFocus;

  ImGui::PushStyleColor(ImGuiCol_WindowBg, c.toolbar_bg);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                      ImVec2(style.WindowPadding.x, style.FramePadding.y));
  const bool open =
      ImGui::BeginViewportSideBar("##TopSimulationToolbar", viewport,
                                  ImGuiDir_Up, toolbar_height, kBarFlags);
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();

  if(!open)
  {
    ImGui::End();
    return;
  }

  // Scenario filename + dirty badge + editable scenario name popover.
  const std::string full_path =
      files.path().empty() ? std::string() : path_text(files.path());
  const std::string short_name =
      files.path().empty()
          ? std::string("Untitled")
          : truncate_label(path_text(files.path().filename()), 22);
  if(fonts_.semibold != nullptr)
    ImGui::PushFont(fonts_.semibold);
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(short_name.c_str());
  if(fonts_.semibold != nullptr)
    ImGui::PopFont();
  if(full_path.empty())
    ImGui::SetItemTooltip("Untitled scenario (not saved yet)");
  else
    ImGui::SetItemTooltip("%s", full_path.c_str());

  if(model.dirty())
  {
    ImGui::SameLine(0.0f, 3.0f * scale);
    ImGui::TextColored(c.warning_amber, "*");
    ImGui::SetItemTooltip("Unsaved changes");
  }

  ImGui::SameLine();
  const std::string display_scen_name =
      model.scenario().name.empty() ? std::string("<unnamed>")
                                    : truncate_label(model.scenario().name, 20);
  const bool name_invalid = model.scenario().name.empty();
  if(name_invalid)
    ImGui::PushStyleColor(ImGuiCol_Text, c.error_red);
  if(ImGui::Button((display_scen_name + "##edit_scenario_name").c_str()))
    ImGui::OpenPopup("##scenario_name_popover");
  if(name_invalid)
    ImGui::PopStyleColor();
  ImGui::SetItemTooltip("Scenario name: %s (click to edit)",
                        model.scenario().name.empty()
                            ? "<unnamed>"
                            : model.scenario().name.c_str());

  const BoxScope boxes(toolbar_boxes_, model);
  if(ImGui::BeginPopup("##scenario_name_popover"))
  {
    ImGui::TextUnformatted("Scenario name");
    ImGui::SetNextItemWidth(260.0f * scale);
    string_box(boxes, "##toolbar_scenario_name", model.edit().name);
    const std::vector<std::string> general =
        model.section_problems(ScenarioSection::general);
    if(!general.empty())
      draw_validation_banner(general);
    ImGui::EndPopup();
  }

  ImGui::SameLine();
  ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
  ImGui::SameLine();

  const PrimaryRunControl run_ctl =
      compute_primary_run_control(data_loading, model, controller);
  const bool busy = controller.busy();

  // State-aware primary action (Run / Re-run / Restart with edits).
  ImGui::BeginDisabled(!run_ctl.enabled);
  const bool is_run = run_ctl.action == PrimaryRunAction::run;
  ImGui::PushStyleColor(ImGuiCol_Button, is_run ? c.run_green : c.accent);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                        is_run ? c.run_green_hover : c.accent_hover);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                        is_run ? c.run_green_active : c.accent_active);
  if(ImGui::Button(run_ctl.label))
    trigger_primary_run(data_loading, model, controller);
  ImGui::PopStyleColor(3);
  ImGui::EndDisabled();
  if(run_ctl.enabled && run_ctl.action != PrimaryRunAction::restart)
  {
    ImGui::SetItemTooltip("%s (%s)", run_ctl.tooltip.c_str(),
                          shortcut_label("F5 / Cmd+R", "F5 / Ctrl+R"));
  }
  else
  {
    ImGui::SetItemTooltip("%s", run_ctl.tooltip.c_str());
  }

  // Stop (amber / red).
  ImGui::SameLine();
  ImGui::BeginDisabled(!busy);
  const bool stopping = controller.state() == RunState::cancelling;
  ImGui::PushStyleColor(ImGuiCol_Button, stopping ? c.stop_red : c.stop_amber);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                        stopping ? c.stop_red_hover : c.stop_amber_hover);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, c.stop_red);
  if(ImGui::Button("Stop"))
    controller.request_stop();
  ImGui::PopStyleColor(3);
  ImGui::EndDisabled();
  ImGui::SetItemTooltip(
      "Stop simulation at the next history boundary, keeping completed "
      "chunks (%s)",
      shortcut_label("Cmd+.", "Ctrl+."));

  ImGui::SameLine();
  ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
  ImGui::SameLine();

  // Compact quick controls: Histories & Threads using shared edit_widgets.
  ImGui::TextUnformatted("Histories");
  ImGui::SameLine(0.0f, 4.0f * scale);
  compact_u64_box(boxes, "##toolbar_histories", 110.0f * scale,
                  model.edit().histories, fonts_.mono, "Histories",
                  "Number of histories to simulate");

  ImGui::SameLine();
  ImGui::TextUnformatted("Threads");
  ImGui::SameLine(0.0f, 4.0f * scale);
  ImGui::BeginDisabled(busy);
  const unsigned hw_cores = std::max(1u, std::thread::hardware_concurrency());
  const std::string threads_tip =
      "Worker threads (0 = Auto, " + std::to_string(hw_cores) + " cores)";
  compact_unsigned_box(boxes, "##toolbar_threads", 48.0f * scale,
                       controller.parameters().threads, fonts_.mono, "Threads",
                       threads_tip.c_str());
  ImGui::EndDisabled();
  if(controller.parameters().threads == 0 &&
     ImGui::GetContentRegionAvail().x >= 68.0f * scale)
  {
    ImGui::SameLine(0.0f, 4.0f * scale);
    ImGui::TextColored(c.muted_text, "Auto (%u)", hw_cores);
  }

  // Inline live progress strip (stage badge + slim bar; clock lives in Status
  // Bar). Omit gracefully when the window is too narrow.
  const LiveRunView live = controller.live_view(model.scenario());
  if(ImGui::GetContentRegionAvail().x >= 72.0f * scale)
  {
    ImGui::SameLine();
    ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
    ImGui::SameLine();

    if(busy)
    {
      draw_spinner(6.5f * scale,
                   ImGui::ColorConvertFloat4ToU32(status_state_color(live, c)),
                   scale);
      ImGui::SameLine(0.0f, 6.0f * scale);
    }

    const char *stage_badge = "Idle";
    if(live.state == RunState::compiling)
      stage_badge = "Compiling";
    else if(live.state == RunState::running)
      stage_badge = "Running";
    else if(live.state == RunState::cancelling)
      stage_badge = live.apply_pending ? "Restarting" : "Stopping";
    else if(live.state == RunState::finished)
      stage_badge = live.cancelled ? "Stopped" : "Done";
    else if(live.state == RunState::failed)
      stage_badge = "Failed";

    ImGui::TextColored(status_state_color(live, c), "%s", stage_badge);

    const float bar_w = std::min(
        140.0f * scale, ImGui::GetContentRegionAvail().x - 12.0f * scale);
    if(bar_w >= 40.0f * scale)
    {
      ImGui::SameLine();
      const float fraction =
          (live.state == RunState::compiling ||
           live.counts.histories_requested == 0)
              ? 0.0f
              : static_cast<float>(live.simulated_rates.fraction);
      const float bar_h = ImGui::GetFrameHeight() * 0.65f;
      const float offset_y = (ImGui::GetFrameHeight() - bar_h) * 0.5f;
      ImGui::SetCursorPosY(ImGui::GetCursorPosY() + offset_y);
      ImGui::ProgressBar(fraction, ImVec2(bar_w, bar_h), "");
      ImGui::SameLine();
      ImGui::SetCursorPosY(ImGui::GetCursorPosY() - offset_y);
      ImGui::Dummy(ImVec2(0.0f, 0.0f));
    }
  }

  ImGui::End();
}

void Ui::draw_bottom_status_bar(bool data_loading,
                                const PresetMaterials *materials,
                                const EditModel &model,
                                const RunController &controller)
{
  ImGuiViewport *viewport = ImGui::GetMainViewport();
  const ImGuiStyle &style = ImGui::GetStyle();
  const ThemeColors &c = theme_colors();
  const float scale = ui_scale();
  const float status_height =
      ImGui::GetFrameHeight() + style.FramePadding.y * 1.5f + 2.0f * scale;

  constexpr ImGuiWindowFlags kBarFlags =
      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNavFocus;

  ImGui::PushStyleColor(ImGuiCol_WindowBg, c.status_bar_bg);
  ImGui::PushStyleVar(
      ImGuiStyleVar_WindowPadding,
      ImVec2(style.WindowPadding.x, style.FramePadding.y * 0.75f));
  const bool open = ImGui::BeginViewportSideBar(
      "##BottomStatusBar", viewport, ImGuiDir_Down, status_height, kBarFlags);
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();

  if(!open)
  {
    ImGui::End();
    return;
  }

  ImGui::AlignTextToFramePadding();

  // 1. Nuclear data status.
  if(data_loading)
  {
    ImGui::TextColored(c.accent, "Loading data");
    ImGui::SameLine(0.0f, 6.0f * scale);
    const float phase =
        0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 3.5f);
    const float bar_h = ImGui::GetFrameHeight() * 0.6f;
    const float offset_y = (ImGui::GetFrameHeight() - bar_h) * 0.5f;
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + offset_y);
    ImGui::ProgressBar(phase, ImVec2(90.0f * scale, bar_h), "");
    ImGui::SameLine();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - offset_y);
    ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
    ImGui::SameLine();
  }
  else if(materials == nullptr || !materials->ok())
  {
    const char *err = materials != nullptr && !materials->error().empty()
                          ? materials->error().c_str()
                          : "Nuclear data failed to load.";
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.45f, 0.25f, 0.10f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                          ImVec4(0.58f, 0.33f, 0.14f, 1.0f));
    if(ImGui::SmallButton("Data Warning"))
    {
      data_error_text_ = err;
      data_error_open_requested_ = true;
    }
    ImGui::PopStyleColor(2);
    ImGui::SetItemTooltip("%s", err);
    ImGui::SameLine();
    ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
    ImGui::SameLine();
  }

  // 2. Live run state, simulated / requested histories, elapsed, ETA.
  const LiveRunView live = controller.live_view(model.scenario());
  const std::string state_text = status_state_label(live);
  ImGui::TextColored(status_state_color(live, c), "%s", state_text.c_str());
  ImGui::SameLine();

  const std::uint64_t denom = live.counts.histories_requested > 0
                                  ? live.counts.histories_requested
                                  : model.scenario().histories;
  if(fonts_.mono != nullptr)
    ImGui::PushFont(fonts_.mono);
  ImGui::Text("%llu / %llu",
              static_cast<unsigned long long>(live.counts.histories_simulated),
              static_cast<unsigned long long>(denom));
  if(fonts_.mono != nullptr)
    ImGui::PopFont();

  ImGui::SameLine();
  ImGui::TextColored(
      c.muted_text, "Elapsed %s | ETA %s",
      format_duration(live.live_elapsed_seconds).c_str(),
      live.simulated_rates.eta_available
          ? format_duration(live.simulated_rates.eta_seconds).c_str()
          : "-");

  ImGui::SameLine();
  ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
  ImGui::SameLine();

  // 3. Memory footprint pill.
  const sim::RunFootprint footprint =
      sim::run_footprint(model.scenario(), controller.options());
  const double ceiling = controller.budget().ceiling_bytes;
  const double ratio = ceiling > 0.0 ? footprint.total_bytes / ceiling : 0.0;
  const ImVec4 mem_color = ratio >= 1.0   ? c.error_red
                           : ratio >= 0.8 ? c.warning_amber
                                          : c.ok_green;
  ImGui::TextColored(mem_color, "%s / %s",
                     format_bytes(footprint.total_bytes).c_str(),
                     format_bytes(ceiling).c_str());
  ImGui::SetItemTooltip("Estimated run footprint (%llu copies) vs configured "
                        "memory budget.",
                        static_cast<unsigned long long>(footprint.copies));

  ImGui::SameLine();
  ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
  ImGui::SameLine();

  // 4. Clickable validation-issues pill (cycles broken sections).
  const std::size_t n_issues = model.problems().size();
  const std::size_t n_unavailable = model.unavailable().size();
  const std::string issues_label = n_issues == 1
                                       ? std::string("1 issue")
                                       : std::to_string(n_issues) + " issues";
  if(n_issues == 0)
  {
    ImGui::TextColored(n_unavailable > 0 ? c.warning_amber : c.ok_green, "%s",
                       issues_label.c_str());
    if(n_unavailable > 0)
    {
      ImGui::SetItemTooltip(
          "Scenario validation passed; %zu nuclear-data availability issue%s "
          "(see Run panel).",
          n_unavailable, n_unavailable == 1 ? "" : "s");
    }
    else
    {
      ImGui::SetItemTooltip("Scenario validation passed.");
    }
  }
  else
  {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.45f, 0.16f, 0.16f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                          ImVec4(0.60f, 0.22f, 0.22f, 1.0f));
    if(ImGui::SmallButton(issues_label.c_str()))
    {
      std::vector<Panel> targets;
      if(!model.section_problems(ScenarioSection::geometry).empty())
        targets.push_back(kGeometry);
      if(!model.section_problems(ScenarioSection::source).empty())
        targets.push_back(kSource);
      if(!model.section_problems(ScenarioSection::physics).empty())
        targets.push_back(kPhysics);
      if(!model.cell_tally_problems().empty())
        targets.push_back(kTallies);
      if(!model.mesh_problems().empty())
        targets.push_back(kHeatmap);
      if(!model.tracks_problems().empty())
        targets.push_back(kTracks);
      if(!model.section_problems(ScenarioSection::general).empty())
        targets.push_back(kRun);
      if(targets.empty())
        targets.push_back(kRun);
      focus_panel(targets[issue_cycle_cursor_ % targets.size()]);
      ++issue_cycle_cursor_;
    }
    ImGui::PopStyleColor(2);
    if(ImGui::BeginItemTooltip())
    {
      const std::size_t shown = std::min<std::size_t>(n_issues, 4);
      for(std::size_t i = 0; i < shown; ++i)
        ImGui::Text("- %s", model.problems()[i].c_str());
      if(n_issues > shown)
        ImGui::TextDisabled("... and %zu more (click to cycle panels)",
                            n_issues - shown);
      if(n_unavailable > 0)
      {
        ImGui::Separator();
        ImGui::TextColored(c.warning_amber,
                           "%zu nuclear-data availability issue%s (see Run):",
                           n_unavailable, n_unavailable == 1 ? "" : "s");
        const std::size_t shown_u = std::min<std::size_t>(n_unavailable, 2);
        for(std::size_t i = 0; i < shown_u; ++i)
          ImGui::Text("- %s", model.unavailable()[i].c_str());
      }
      ImGui::EndTooltip();
    }
  }

  // 5. Stale-results pill.
  if(live.stale && ImGui::GetContentRegionAvail().x >= 110.0f * scale)
  {
    ImGui::SameLine();
    ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
    ImGui::SameLine();
    ImGui::TextColored(c.stale_blue, "Results out of date");
    ImGui::SetItemTooltip("Working scenario differs from the compiled run. "
                          "Click Re-run or Restart with edits.");
  }

  // 6. Brief CSV export confirmation notice.
  if(!export_notice_text_.empty() && ImGui::GetTime() >= export_notice_until_)
  {
    export_notice_text_.clear();
    export_notice_full_path_.clear();
  }
  if(!export_notice_text_.empty() &&
     ImGui::GetContentRegionAvail().x >= 120.0f * scale)
  {
    ImGui::SameLine();
    ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
    ImGui::SameLine();
    ImGui::TextColored(c.ok_green, "%s", export_notice_text_.c_str());
    if(!export_notice_full_path_.empty())
      ImGui::SetItemTooltip("%s", export_notice_full_path_.c_str());
    ImGui::SameLine(0.0f, 4.0f * scale);
    if(ImGui::SmallButton("x##dismiss_export"))
    {
      export_notice_text_.clear();
      export_notice_full_path_.clear();
    }
  }

  if(data_error_open_requested_)
  {
    ImGui::OpenPopup("Nuclear Data Error");
    data_error_open_requested_ = false;
  }
  if(ImGui::BeginPopupModal("Nuclear Data Error", nullptr,
                            ImGuiWindowFlags_AlwaysAutoResize))
  {
    ImGui::TextWrapped("%s", data_error_text_.c_str());
    if(ImGui::Button("OK"))
      ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }

  ImGui::End();
}

void Ui::handle_shortcuts(bool data_loading, EditModel &model,
                          RunController &controller, FileModel &files,
                          const AppSettings &settings)
{
  if(ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId |
                                     ImGuiPopupFlags_AnyPopupLevel))
    return;

  constexpr ImGuiInputFlags kGlobalActive =
      ImGuiInputFlags_RouteGlobal | ImGuiInputFlags_RouteOverActive;
  const bool text_active = ImGui::GetIO().WantTextInput;
  const auto release_text_focus = [text_active]() {
    if(text_active)
      ImGui::ClearActiveID();
  };

  if(ImGui::Shortcut(ImGuiMod_Shortcut | ImGuiKey_N, kGlobalActive))
  {
    release_text_focus();
    request_dirty_action(PendingDirtyAction::create, {}, model, files,
                         controller);
  }
  else if(ImGui::Shortcut(ImGuiMod_Shortcut | ImGuiKey_O, kGlobalActive))
  {
    release_text_focus();
    request_dirty_action(PendingDirtyAction::open_dialog, {}, model, files,
                         controller);
  }
  else if(ImGui::Shortcut(ImGuiMod_Shortcut | ImGuiMod_Shift | ImGuiKey_S,
                          kGlobalActive))
  {
    release_text_focus();
    if(text_active)
      deferred_shortcut_save_as_ = true;
    else
      trigger_save_as(files, model);
  }
  else if(ImGui::Shortcut(ImGuiMod_Shortcut | ImGuiKey_S, kGlobalActive))
  {
    release_text_focus();
    if(text_active)
      deferred_shortcut_save_ = true;
    else
      trigger_save(files, model);
  }
  else if(ImGui::Shortcut(ImGuiMod_Shortcut | ImGuiKey_Q, kGlobalActive))
  {
    release_text_focus();
    trigger_quit(model, controller);
  }
  else if(ImGui::Shortcut(ImGuiMod_Shortcut | ImGuiKey_Comma, kGlobalActive))
  {
    release_text_focus();
    settings_modal_.open(settings);
  }
  else if(ImGui::Shortcut(ImGuiKey_F5, kGlobalActive) ||
          ImGui::Shortcut(ImGuiMod_Shortcut | ImGuiKey_R, kGlobalActive))
  {
    release_text_focus();
    trigger_primary_run(data_loading, model, controller);
  }
  else if(ImGui::Shortcut(ImGuiMod_Shortcut | ImGuiKey_Period, kGlobalActive))
  {
    if(controller.busy())
      controller.request_stop();
  }
  else if(!text_active && !ImGui::IsAnyItemActive() &&
          heatmap_panel_.view().selected.available)
  {
    const ImGuiIO &io = ImGui::GetIO();
    if(!io.KeyCtrl && !io.KeyShift && !io.KeyAlt && !io.KeySuper &&
       ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
      controller.clear_mesh_voxel();
    }
  }
}

void Ui::request_dirty_action(PendingDirtyAction action,
                              const std::filesystem::path &path,
                              EditModel &model, FileModel &files,
                              RunController & /*controller*/)
{
  if(!model.dirty())
  {
    switch(action)
    {
    case PendingDirtyAction::none:
      break;
    case PendingDirtyAction::create:
      queued_file_request_ = {FileCommand::create, {}};
      break;
    case PendingDirtyAction::open_dialog:
      trigger_open(files);
      break;
    case PendingDirtyAction::open_path:
      queued_file_request_ = {FileCommand::open, path};
      break;
    case PendingDirtyAction::revert:
      model.revert();
      break;
    case PendingDirtyAction::quit:
      close_confirmed_ = true;
      break;
    }
    return;
  }

  pending_dirty_action_ = action;
  pending_dirty_path_ = path;
  close_guard_open_ = true;
}

void Ui::trigger_open(const FileModel &files)
{
  const std::filesystem::path default_dir = files.path().empty()
                                                ? std::filesystem::path{}
                                                : files.path().parent_path();
  const DialogResult res = file_dialog_.open_scenario(default_dir);
  if(res.chosen)
  {
    queued_file_request_ = {FileCommand::open, res.path};
    return;
  }
  if(res.unavailable)
  {
    fallback_mode_ = FallbackPathMode::open;
    copy_text_to_buf(path_text(files.path()), fallback_path_buf_);
    fallback_open_requested_ = true;
  }
}

void Ui::trigger_save(FileModel &files, EditModel &model)
{
  if(has_any_input_errors(model))
  {
    error_notice_title_ = "Invalid Numeric Input";
    error_notice_text_ =
        "Fix the highlighted invalid numeric input fields before saving, or "
        "press Esc in an active field to revert it.";
    error_notice_open_requested_ = true;
    return;
  }
  if(files.path().empty())
  {
    trigger_save_as(files, model);
    return;
  }
  if(!files.save(model))
  {
    error_notice_title_ = "Save Failed";
    error_notice_text_ = files.message();
    error_notice_open_requested_ = true;
  }
}

void Ui::trigger_save_as(const FileModel &files, const EditModel &model)
{
  if(has_any_input_errors(model))
  {
    error_notice_title_ = "Invalid Numeric Input";
    error_notice_text_ =
        "Fix the highlighted invalid numeric input fields before saving, or "
        "press Esc in an active field to revert it.";
    error_notice_open_requested_ = true;
    return;
  }
  const std::filesystem::path default_dir = files.path().empty()
                                                ? std::filesystem::path{}
                                                : files.path().parent_path();
  const std::string default_name =
      files.path().empty()
          ? (model.scenario().name.empty() ? std::string("untitled.nse")
                                           : model.scenario().name + ".nse")
          : path_text(files.path().filename());
  const DialogResult res =
      file_dialog_.save_scenario(default_dir, default_name);
  if(res.chosen)
  {
    queued_file_request_ = {FileCommand::save_as, res.path};
    return;
  }
  if(res.unavailable)
  {
    fallback_mode_ = FallbackPathMode::save_as;
    copy_text_to_buf(path_text(files.path()), fallback_path_buf_);
    fallback_open_requested_ = true;
  }
}

void Ui::trigger_export_csv(const FileModel &files,
                            const RunController &controller)
{
  if(!controller.can_export())
    return;
  const std::filesystem::path default_dir = files.path().empty()
                                                ? std::filesystem::path{}
                                                : files.path().parent_path();
  const DialogResult res = file_dialog_.pick_export_folder(default_dir);
  if(res.chosen)
  {
    queued_file_request_ = {FileCommand::export_csv, res.path};
    return;
  }
  if(res.unavailable)
  {
    fallback_mode_ = FallbackPathMode::export_csv;
    copy_text_to_buf(path_text(default_dir), fallback_path_buf_);
    fallback_open_requested_ = true;
  }
}

void Ui::trigger_quit(const EditModel &model, const RunController &controller)
{
  if(model.dirty())
  {
    pending_dirty_action_ = PendingDirtyAction::quit;
    pending_dirty_path_.clear();
    request_close_guard();
  }
  else if(controller.busy())
  {
    quit_busy_confirm_requested_ = true;
  }
  else
  {
    close_confirmed_ = true;
  }
}

void Ui::run_file_command(FileModel &files, EditModel &model,
                          RunController &controller)
{
  FileRequest asked = std::move(queued_file_request_);
  queued_file_request_ = FileRequest{};

  if((asked.command == FileCommand::create ||
      asked.command == FileCommand::open) &&
     controller.busy())
  {
    pending_file_request_ = std::move(asked);
    asked = FileRequest{};
    ImGui::OpenPopup("Discard the run?");
  }

  if(pending_file_request_.command != FileCommand::none &&
     !ImGui::IsPopupOpen("Discard the run?"))
    pending_file_request_ = FileRequest{};

  if(ImGui::BeginPopupModal("Discard the run?", nullptr,
                            ImGuiWindowFlags_AlwaysAutoResize))
  {
    ImGui::TextWrapped("A run is in flight. Loading another scenario stops it "
                       "and discards the histories run so far - a result "
                       "belongs to one scenario. Nothing is started in its "
                       "place.");
    if(ImGui::Button("Discard the run"))
    {
      asked = std::move(pending_file_request_);
      pending_file_request_ = FileRequest{};
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if(ImGui::Button("Keep running"))
    {
      pending_file_request_ = FileRequest{};
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }

  switch(asked.command)
  {
  case FileCommand::none:
    break;
  case FileCommand::create:
    files.create(model, controller);
    break;
  case FileCommand::open:
    if(!files.open(asked.path, model, controller))
    {
      error_notice_title_ = "Open Failed";
      error_notice_text_ = files.message();
      error_notice_open_requested_ = true;
    }
    break;
  case FileCommand::save:
    if(!files.save(model))
    {
      error_notice_title_ = "Save Failed";
      error_notice_text_ = files.message();
      error_notice_open_requested_ = true;
    }
    break;
  case FileCommand::save_as:
    if(!files.save_as(asked.path, model))
    {
      error_notice_title_ = "Save As Failed";
      error_notice_text_ = files.message();
      error_notice_open_requested_ = true;
    }
    break;
  case FileCommand::export_csv: {
    const CsvExport wrote = controller.export_results(asked.path);
    if(!wrote.ok)
    {
      error_notice_title_ = "Export CSV Failed";
      error_notice_text_ = wrote.message;
      error_notice_open_requested_ = true;
    }
    else
    {
      const std::string full = path_text(wrote.directory);
      export_notice_full_path_ = full;
      export_notice_text_ = "CSV exported: " + truncate_label(full, 30);
      export_notice_until_ = ImGui::GetTime() + 8.0;
    }
    break;
  }
  }
}

void Ui::draw_fallback_path_modal(const FileModel &files)
{
  if(fallback_open_requested_)
  {
    ImGui::OpenPopup("Choose Path");
    fallback_open_requested_ = false;
  }
  bool modal_open = true;
  if(!ImGui::BeginPopupModal("Choose Path", &modal_open,
                             ImGuiWindowFlags_AlwaysAutoResize))
    return;

  const bool had_active_item = ImGui::IsAnyItemActive();
  const char *prompt = "Enter scenario path:";
  const char *hint = "path/to/scenario.nse";
  const char *confirm_label = "Open";
  if(fallback_mode_ == FallbackPathMode::save_as)
  {
    prompt = "Enter path to save scenario:";
    hint = "path/to/scenario.nse";
    confirm_label = "Save";
  }
  else if(fallback_mode_ == FallbackPathMode::export_csv)
  {
    prompt = "Enter folder path for CSV export:";
    hint = "path/to/export_folder";
    confirm_label = "Export";
  }

  ImGui::TextUnformatted(prompt);
  const float scale = ui_scale();
  ImGui::SetNextItemWidth(420.0f * scale);
  const bool enter_pressed = ImGui::InputTextWithHint(
      "##fallback_path", hint, fallback_path_buf_.data(),
      fallback_path_buf_.size(), ImGuiInputTextFlags_EnterReturnsTrue);

  const auto submit_path = [&](const std::filesystem::path &chosen) {
    if(fallback_mode_ == FallbackPathMode::open)
      queued_file_request_ = {FileCommand::open, chosen};
    else if(fallback_mode_ == FallbackPathMode::save_as)
      queued_file_request_ = {FileCommand::save_as, chosen};
    else if(fallback_mode_ == FallbackPathMode::export_csv)
      queued_file_request_ = {FileCommand::export_csv, chosen};
    fallback_mode_ = FallbackPathMode::none;
    ImGui::CloseCurrentPopup();
  };

  if(ImGui::Button(confirm_label) || enter_pressed)
  {
    submit_path(path_from_text(fallback_path_buf_.data()));
  }
  if(file_dialog_.available())
  {
    ImGui::SameLine();
    if(ImGui::Button("Browse...##fallback_browse"))
    {
      const std::filesystem::path default_dir =
          files.path().empty() ? std::filesystem::path{}
                               : files.path().parent_path();
      DialogResult picked;
      if(fallback_mode_ == FallbackPathMode::open)
        picked = file_dialog_.open_scenario(default_dir);
      else if(fallback_mode_ == FallbackPathMode::save_as)
        picked = file_dialog_.save_scenario(default_dir, "untitled.nse");
      else if(fallback_mode_ == FallbackPathMode::export_csv)
        picked = file_dialog_.pick_export_folder(default_dir);
      if(picked.chosen)
        submit_path(picked.path);
    }
  }
  ImGui::SameLine();
  if(ImGui::Button("Cancel") || !modal_open ||
     (!had_active_item && !ImGui::IsAnyItemActive() &&
      ImGui::IsKeyPressed(ImGuiKey_Escape, false)))
  {
    fallback_mode_ = FallbackPathMode::none;
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

void Ui::draw_apply_confirm(EditModel &model, RunController &controller)
{
  if(apply_confirm_requested_)
  {
    ImGui::OpenPopup("Restart with edits?");
    apply_confirm_requested_ = false;
  }
  bool modal_open = true;
  if(!ImGui::BeginPopupModal("Restart with edits?", &modal_open,
                             ImGuiWindowFlags_AlwaysAutoResize))
    return;

  ImGui::TextWrapped("Stop the run in flight and restart with the edited "
                     "scenario? The histories simulated so far are discarded - "
                     "a result belongs to one scenario.");
  if(ImGui::Button("Restart"))
  {
    controller.request_apply(model.scenario());
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if(ImGui::Button("Cancel") || !modal_open ||
     ImGui::IsKeyPressed(ImGuiKey_Escape, false))
  {
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

void Ui::draw_quit_busy_confirm()
{
  if(quit_busy_confirm_requested_)
  {
    ImGui::OpenPopup("Quit while running?");
    quit_busy_confirm_requested_ = false;
  }
  bool modal_open = true;
  if(!ImGui::BeginPopupModal("Quit while running?", &modal_open,
                             ImGuiWindowFlags_AlwaysAutoResize))
    return;

  ImGui::TextWrapped("A simulation is still running. Discard the run in "
                     "flight and quit, or keep running?");
  if(ImGui::Button("Discard & Quit"))
  {
    close_confirmed_ = true;
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if(ImGui::Button("Keep running") || !modal_open ||
     ImGui::IsKeyPressed(ImGuiKey_Escape, false))
  {
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

void Ui::draw_error_notice()
{
  if(error_notice_open_requested_)
  {
    ImGui::OpenPopup("Operation Notice");
    error_notice_open_requested_ = false;
  }
  bool modal_open = true;
  if(!ImGui::BeginPopupModal("Operation Notice", &modal_open,
                             ImGuiWindowFlags_AlwaysAutoResize))
    return;

  if(!error_notice_title_.empty())
  {
    ImGui::TextColored(theme_colors().error_red, "%s",
                       error_notice_title_.c_str());
    ImGui::Separator();
  }
  ImGui::TextWrapped("%s", error_notice_text_.c_str());
  if(ImGui::Button("OK") || !modal_open ||
     ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

void Ui::request_close_guard()
{
  if(pending_dirty_action_ == PendingDirtyAction::none)
    pending_dirty_action_ = PendingDirtyAction::quit;
  close_guard_open_ = true;
}

void Ui::draw_close_guard(FileModel &files, EditModel &model,
                          const RunController &controller)
{
  if(close_guard_open_ && !ImGui::IsPopupOpen("Unsaved changes"))
  {
    close_guard_save_failed_ = false;
    copy_text_to_buf(path_text(files.path()), close_guard_path_buf_);
    ImGui::OpenPopup("Unsaved changes");
  }
  bool modal_open = true;
  if(!ImGui::BeginPopupModal("Unsaved changes", &modal_open,
                             ImGuiWindowFlags_AlwaysAutoResize))
    return;

  const bool had_active_item = ImGui::IsAnyItemActive();
  const bool is_revert = pending_dirty_action_ == PendingDirtyAction::revert;

  if(is_revert)
  {
    ImGui::TextWrapped("Discard unsaved changes and revert %s to the last "
                       "saved version?",
                       path_text(files.path()).c_str());
  }
  else if(files.path().empty())
  {
    ImGui::TextWrapped("This scenario has never been saved. Choose a path to "
                       "save it to, or discard it.");
  }
  else
  {
    ImGui::TextWrapped("%s has unsaved changes.",
                       path_text(files.path()).c_str());
  }

  const auto complete_pending_action = [&]() {
    const PendingDirtyAction action = pending_dirty_action_;
    const std::filesystem::path target = pending_dirty_path_;
    pending_dirty_action_ = PendingDirtyAction::none;
    pending_dirty_path_.clear();
    close_guard_open_ = false;
    ImGui::CloseCurrentPopup();

    switch(action)
    {
    case PendingDirtyAction::none:
      break;
    case PendingDirtyAction::create:
      queued_file_request_ = {FileCommand::create, {}};
      break;
    case PendingDirtyAction::open_dialog:
      trigger_open(files);
      break;
    case PendingDirtyAction::open_path:
      queued_file_request_ = {FileCommand::open, target};
      break;
    case PendingDirtyAction::revert:
      model.revert();
      break;
    case PendingDirtyAction::quit:
      if(controller.busy())
        quit_busy_confirm_requested_ = true;
      else
        close_confirmed_ = true;
      break;
    }
  };

  const bool any_box_error = has_any_input_errors(model);
  bool enter_save = false;
  if(!is_revert && files.path().empty())
  {
    const float scale = ui_scale();
    ImGui::SetNextItemWidth(340.0f * scale);
    enter_save = ImGui::InputTextWithHint(
        "##close_guard_path", "path to save this scenario to",
        close_guard_path_buf_.data(), close_guard_path_buf_.size(),
        ImGuiInputTextFlags_EnterReturnsTrue);
    if(file_dialog_.available())
    {
      ImGui::SameLine();
      ImGui::BeginDisabled(any_box_error);
      if(ImGui::Button("Browse..."))
      {
        const std::string default_name = model.scenario().name.empty()
                                             ? std::string("untitled.nse")
                                             : model.scenario().name + ".nse";
        const DialogResult picked =
            file_dialog_.save_scenario({}, default_name);
        if(picked.chosen)
        {
          copy_text_to_buf(path_text(picked.path), close_guard_path_buf_);
          if(files.save_as(picked.path, model))
          {
            close_guard_save_failed_ = false;
            complete_pending_action();
            ImGui::EndDisabled();
            ImGui::EndPopup();
            return;
          }
          close_guard_save_failed_ = true;
        }
      }
      ImGui::EndDisabled();
    }
  }

  if(!is_revert)
  {
    ImGui::BeginDisabled(any_box_error);
    const bool save_clicked = ImGui::Button("Save");
    if(!any_box_error && (save_clicked || enter_save))
    {
      const bool saved =
          files.path().empty()
              ? files.save_as(path_from_text(close_guard_path_buf_.data()),
                              model)
              : files.save(model);
      close_guard_save_failed_ = !saved;
      if(saved)
        complete_pending_action();
    }
    ImGui::EndDisabled();
    if(any_box_error)
      ImGui::SetItemTooltip("Fix invalid numeric input before saving.");
    ImGui::SameLine();
  }

  if(ImGui::Button(is_revert ? "Discard & Revert" : "Discard"))
    complete_pending_action();
  ImGui::SameLine();
  if(ImGui::Button("Cancel") || !modal_open ||
     (!had_active_item && !ImGui::IsAnyItemActive() &&
      ImGui::IsKeyPressed(ImGuiKey_Escape, false)))
  {
    pending_dirty_action_ = PendingDirtyAction::none;
    pending_dirty_path_.clear();
    close_guard_open_ = false;
    ImGui::CloseCurrentPopup();
  }

  if(close_guard_save_failed_ && !files.message().empty())
  {
    ImGui::TextColored(theme_colors().error_red, "%s", files.message().c_str());
  }
  ImGui::EndPopup();
}

void Ui::draw_stats_window(float frame_time_seconds)
{
  if(ImGui::Begin("Performance Stats", &show_stats_))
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
}

void Ui::focus_panel(Panel panel)
{
  const std::size_t idx = static_cast<std::size_t>(panel);
  panel_open_[idx] = true;
  ImGui::SetWindowFocus(coverage_[idx].name);
}

void Ui::end_frame()
{
  ImGui::Render();
  ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

bool Ui::has_input_activity() const
{
  const ImGuiIO &io = ImGui::GetIO();
  if(io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)
    return true;
  if(io.MouseWheel != 0.0f || io.MouseWheelH != 0.0f)
    return true;
  if(io.InputQueueCharacters.Size > 0)
    return true;
  for(bool down : io.MouseDown)
  {
    if(down)
      return true;
  }
  for(int button = 0; button < ImGuiMouseButton_COUNT; ++button)
  {
    if(ImGui::IsMouseReleased(button))
      return true;
  }
  for(int i = 0; i < ImGuiKey_NamedKey_COUNT; ++i)
  {
    const ImGuiKey key = static_cast<ImGuiKey>(ImGuiKey_NamedKey_BEGIN + i);
    if(ImGui::IsKeyDown(key) || ImGui::IsKeyPressed(key, false) ||
       ImGui::IsKeyReleased(key))
      return true;
  }
  return ImGui::IsAnyItemActive();
}

void Ui::count(Panel panel, bool body)
{
  if(frames_drawn_ == 0)
    return;
  PanelCoverage &entry = coverage_[static_cast<std::size_t>(panel)];
  ++entry.calls;
  if(body)
    ++entry.bodies;
}

void Ui::cycle_focus()
{
  const int panel =
      (focus_frame_ / kFocusDwellFrames) % static_cast<int>(kPanelCount);
  panel_open_[static_cast<std::size_t>(panel)] = true;
  ImGui::SetWindowFocus(coverage_[static_cast<std::size_t>(panel)].name);
  ++focus_frame_;
}

void Ui::focus_viewport() { ImGui::SetWindowFocus("Viewport"); }

void Ui::focus_heatmap()
{
  panel_open_[kHeatmap] = true;
  pending_focus_panel_ = coverage_[kHeatmap].name;
}

std::optional<CameraPreset> Ui::take_camera_preset()
{
  const auto preset = pending_camera_preset_;
  pending_camera_preset_.reset();
  return preset;
}

} // namespace nse::app
