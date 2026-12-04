#include "ui/ui.hpp"

#include "edit_model.hpp"
#include "file_model.hpp"
#include "layout.hpp"
#include "run_controller.hpp"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <imgui_internal.h> // DockBuilder API (default dock layout)
#include <implot.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <utility>

namespace nse::app
{

namespace
{

// THE LAYOUT VERSION'S FOUR CALLBACKS (Phase 9 G6f-D8). ImGui's settings
// handler is a C interface, so `UserData` is the int the handler reads into and
// the rule that decides what to do with it is `layout_decision` in the core -
// G5-D2's split, applied to a layout: the panel plumbs and the core decides.
constexpr const char *kLayoutSettingsType = "NseLayout";

void layout_settings_clear(ImGuiContext *, ImGuiSettingsHandler *handler)
{
  *static_cast<int *>(handler->UserData) = 0;
}

void *layout_settings_read_open(ImGuiContext *, ImGuiSettingsHandler *handler,
                                const char *)
{
  return handler->UserData;
}

void layout_settings_read_line(ImGuiContext *, ImGuiSettingsHandler *,
                               void *entry, const char *line)
{
  // Never guess: a line this does not recognise leaves the version alone, and
  // an ini with no `Version=` at all keeps the 0 that means "older than G6f".
  //
  // `std::sscanf` IS THE PORTABLE READ of a fixed literal this build itself
  // wrote (the write handler below is its only producer), so MSVC's "unsafe"
  // advice does not apply and the alternative - `sscanf_s`, which takes a
  // buffer size after the int and does not exist anywhere else - would be a
  // second spelling of one line, kept in step by hand. MSVC deprecates the
  // portable call anyway and (under /WX) errors on C4996, so it is silenced
  // JUST HERE rather than by defining _CRT_SECURE_NO_WARNINGS across the
  // build - the same local suppression budget.cpp and main.cpp make for
  // std::getenv.
  int version = 0;
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
  const int read = std::sscanf(line, "Version=%d", &version);
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
  if(read == 1)
    *static_cast<int *>(entry) = version;
}

void layout_settings_write_all(ImGuiContext *, ImGuiSettingsHandler *handler,
                               ImGuiTextBuffer *out)
{
  // NEVER BEHIND WHAT THE FILE ALREADY CARRIED, which is the core's rule and
  // not this function's (the G6f review). Writing this build's number
  // unconditionally left a LATER build's layout in place with its version
  // lowered, so that build rebuilt and lost the user's arrangement every time
  // the two were used in turn - the loop `layout_decision` refuses to enter,
  // re-entered one seam down. A rebuild is where the number legitimately comes
  // back to this build's, and `draw()` sets it there.
  out->appendf("[%s][Data]\nVersion=%d\n\n", handler->TypeName,
               layout_version_to_store(*static_cast<int *>(handler->UserData)));
}

} // namespace

Ui::Ui(GLFWwindow *window, const std::filesystem::path &exe_dir)
{
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImPlot::CreateContext();

  ImGuiIO &io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;

  // REGISTERED BEFORE THE FIRST `NewFrame`, which is when ImGui loads the ini
  // from disk - a handler added later would never see the file it is for.
  ImGuiSettingsHandler layout_handler;
  layout_handler.TypeName = kLayoutSettingsType;
  layout_handler.TypeHash = ImHashStr(kLayoutSettingsType);
  layout_handler.ClearAllFn = layout_settings_clear;
  layout_handler.ReadOpenFn = layout_settings_read_open;
  layout_handler.ReadLineFn = layout_settings_read_line;
  layout_handler.WriteAllFn = layout_settings_write_all;
  layout_handler.UserData = &stored_layout_version_;
  ImGui::AddSettingsHandler(&layout_handler);

  ImGui_ImplGlfw_InitForOpenGL(window, true);
  ImGui_ImplOpenGL3_Init("#version 330");

  // `ImGui_ImplGlfw_GetContentScaleForWindow` returns 1.0 on macOS and Wayland
  // (where `io.DisplayFramebufferScale` already handles Retina/HiDPI texture
  // density via `ImGuiBackendFlags_RendererHasTextures`) and the monitor scale
  // on Windows and X11. Scaling `ImGuiStyle` and `FontScaleDpi` by that
  // factor alone avoids double-scaling on Retina displays while keeping logical
  // coordinates exact.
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

void Ui::draw(unsigned int scene_texture, GraphicsLimits limits,
              float frame_time_seconds, const PresetMaterials *materials,
              const SceneGeometry &preview, EditModel &model,
              RunController &controller, FileModel &files)
{
  const ImGuiID dockspace_id = ImGui::DockSpaceOverViewport();

  // THE DECISION IS THE CORE'S AND THE PLUMBING IS HERE (Phase 9 G6f-D8). It
  // was "build the default layout when the dock root is empty", which is true
  // on a first run and false ever after - so every panel added since a user's
  // `imgui.ini` was written was invisible to that user, twice running. The rule
  // now also reads the VERSION the handler above parsed out of that ini, and
  // the Reset layout menu item forces it.
  //
  // ASKED ONCE PER SESSION PLUS ON EVERY RESET, not every frame: a freshly
  // built node holds no windows until they have been `Begin`ed, so an
  // unlatched "is the root empty" question would answer yes again on the next
  // frame and rebuild the layout for ever.
  if(!dock_layout_checked_ || reset_layout_requested_)
  {
    ImGuiDockNode *root = ImGui::DockBuilderGetNode(dockspace_id);
    const LayoutDecision decision =
        layout_decision(root == nullptr || root->IsEmpty(),
                        stored_layout_version_, reset_layout_requested_);
    dock_layout_checked_ = true;
    reset_layout_requested_ = false;
    if(decision.rebuild)
    {
      stored_layout_version_ = kLayoutVersion;
      ImGui::MarkIniSettingsDirty();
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
      // The tenth panel joins the same node (G5e-D4). Seven tabs is more than
      // six and the argument is unchanged: a second column would take the
      // Viewport below a third of the window, and these are panels a user opens
      // one at a time. The focus cycle walks the coverage array, so it reaches
      // this one with no edit at all - which is what A14's coverage assertion
      // rests on.
      ImGui::DockBuilderDockWindow("Files", right_bottom);
      // AND THE ELEVENTH (G6d). Eight tabs is more than seven and the argument
      // has not changed: the Tracks panel is a table and a legend a user opens
      // when they want to know what the picture in the Viewport is, one at a
      // time.
      ImGui::DockBuilderDockWindow("Tracks", right_bottom);
      // AND THE TWELFTH (G6f). Its own sentence, because the note that used to
      // stand here - "this panel is invisible to anyone with an existing
      // imgui.ini" - is what `kLayoutVersion` and the decision above answer:
      // adding a panel BUMPS the version, and an older stored layout is
      // rebuilt once. A panel added after this one has to bump it too, and
      // that is the whole of the contract.
      ImGui::DockBuilderDockWindow("Heatmap", right_bottom);
      ImGui::DockBuilderFinish(dockspace_id);
    }
  }

  // THE MENU BAR AND EVERYTHING RAISED BESIDE IT RUNS EVERY FRAME, which is
  // exactly why the close guard lives here and not in the Files panel
  // (G5e-D4): ImGui skips a docked window that is not the selected tab, so a
  // modal opened from a panel body would never appear on a frame that panel was
  // not showing.
  draw_menu_bar();
  run_file_command(files, model, controller);
  draw_close_guard(files, model);

  count(kViewport, viewport_panel_.draw(scene_texture, limits));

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
  count(kGeometry, geometry_panel_.draw(model, preview, controller));
  count(kSource, source_panel_.draw(model));
  count(kPhysics, physics_panel_.draw(model));
  count(kTallies, tallies_panel_.draw(model, controller));
  count(kFiles, files_panel_.draw(files, model, controller));
  count(kTracks, tracks_panel_.draw(model, controller));
  count(kHeatmap, heatmap_panel_.draw(model, controller));

  if(show_imgui_demo_)
  {
    ImGui::ShowDemoWindow(&show_imgui_demo_);
  }
  if(show_implot_demo_)
  {
    ImPlot::ShowDemoWindow(&show_implot_demo_);
  }
  ++frames_drawn_;
}

void Ui::draw_menu_bar()
{
  if(!ImGui::BeginMainMenuBar())
    return;
  if(ImGui::BeginMenu("File"))
  {
    // THE SAME FOUR COMMANDS THE PANEL CARRIES, and not a second
    // implementation of them: a menu item RECORDS the command the panel's
    // buttons record, and `run_file_command` below is the one place any of
    // them happens. A menu is where a user looks first; the panel is where the
    // path, the recent list and the messages are.
    if(ImGui::MenuItem("New"))
      files_panel_.request(FileCommand::create);
    if(ImGui::MenuItem("Open"))
      files_panel_.request(FileCommand::open);
    ImGui::SetItemTooltip("Opens the path in the Files panel's field.");
    // NOT GREYED ON `dirty()`, deliberately: the panel's Save button is not,
    // and one command behaving differently on two surfaces is the thing
    // recording a command rather than doing it exists to prevent. A Save with
    // nothing to save costs one verified write; a Save with no path is refused
    // with the sentence that says to use Save As.
    if(ImGui::MenuItem("Save"))
      files_panel_.request(FileCommand::save);
    if(ImGui::MenuItem("Save As"))
      files_panel_.request(FileCommand::save_as);
    ImGui::EndMenu();
  }
  if(ImGui::BeginMenu("View"))
  {
    // O7's OTHER HALF (Phase 9 G6f-D8). The version rule above rebuilds the
    // layout when the panel set has moved; this is the door for everything
    // else - a column dragged somewhere unusable, a panel closed and lost, a
    // layout inherited from a screen that is no longer attached. It records
    // the request and the rebuild happens in `draw()`, through the SAME
    // function the automatic decision goes through.
    if(ImGui::MenuItem("Reset layout"))
      reset_layout_requested_ = true;
    ImGui::SetItemTooltip("Put every panel back where this build's default "
                          "layout puts it. Your own arrangement is lost.");
    ImGui::EndMenu();
  }
  if(ImGui::BeginMenu("Debug"))
  {
    ImGui::MenuItem("ImGui demo", nullptr, &show_imgui_demo_);
    ImGui::MenuItem("ImPlot demo", nullptr, &show_implot_demo_);
    ImGui::EndMenu();
  }
  ImGui::EndMainMenuBar();
}

void Ui::run_file_command(FileModel &files, EditModel &model,
                          RunController &controller)
{
  // TAKEN BEFORE THE PANEL DRAWS, so a button pressed in the Files panel is
  // acted on at the START of the next frame and a menu item (drawn just above)
  // in this one. One frame either way is invisible, and what it buys is that
  // the command lands BEFORE the panels draw: an Open replaces the scenario,
  // which bumps the model's generation, and every box is then re-seeded from
  // the new file in the same frame rather than showing the old one once.
  const FileRequest asked = files_panel_.take_request();

  // NEW AND OPEN WITH A RUN IN FLIGHT RAISE THE SAME CONFIRM THE APPLY BUTTON
  // DOES (G5e-D8): the run is discarded, and a result belongs to one scenario.
  // What follows the confirm is G5-D5's sequence with its last step removed -
  // cancel, wait, replace, and stop there, because opening a file is not
  // asking for a run.
  //
  // THE WHOLE REQUEST IS HELD, NOT ONLY THE COMMAND, because a recent entry
  // names its own file (see `FileRequest`) and a confirm answered three frames
  // later must open THAT file - not whatever the field has been spelled with in
  // the meantime.
  FileRequest request = asked;
  if((asked.command == FileCommand::create ||
      asked.command == FileCommand::open) &&
     controller.busy())
  {
    pending_file_request_ = asked;
    request = FileRequest{};
    ImGui::OpenPopup("Discard the run?");
  }

  // A CONFIRM DISMISSED WITHOUT AN ANSWER IS A NO. Escape closes an ImGui
  // popup, and so does anything that moves the focus, so a request left
  // standing here would be one a later frame could pick up out of nowhere.
  // (`OpenPopup` above takes effect at once, so this cannot cancel the press
  // that raised it.)
  if(pending_file_request_.command != FileCommand::none &&
     !ImGui::IsPopupOpen("Discard the run?"))
    pending_file_request_ = FileRequest{};

  if(ImGui::BeginPopupModal("Discard the run?", nullptr,
                            ImGuiWindowFlags_AlwaysAutoResize))
  {
    ImGui::TextWrapped("A run is in flight. Loading another scenario stops it "
                       "and throws away the histories run so far - a result "
                       "belongs to one scenario. Nothing is started in its "
                       "place.");
    if(ImGui::Button("Discard the run"))
    {
      request = std::move(pending_file_request_);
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

  // THE FILE THE PRESS NAMED, or the field when it named none. A press that
  // carries a path carries the path ITSELF - never its spelling - so a recent
  // entry opens the file it lists rather than whatever a narrow conversion and
  // a 512-character buffer make of it. Read where it is USED and not once a
  // frame: the ordinary frame asks for no file at all.
  const auto target = [&] {
    return request.path.empty() ? files_panel_.typed_path() : request.path;
  };

  switch(request.command)
  {
  case FileCommand::none:
    break;
  case FileCommand::create:
    files.create(model, controller);
    files_panel_.set_path_field({});
    break;
  case FileCommand::open:
    if(files.open(target(), model, controller))
      files_panel_.set_path_field(files.path());
    break;
  case FileCommand::save:
    files.save(model);
    break;
  case FileCommand::save_as:
    if(files.save_as(target(), model))
      files_panel_.set_path_field(files.path());
    break;
  }
}

void Ui::request_close_guard() { close_guard_open_ = true; }

void Ui::draw_close_guard(FileModel &files, EditModel &model)
{
  if(close_guard_open_ && !ImGui::IsPopupOpen("Unsaved changes"))
  {
    // A FRESH GUARD SHOWS NO MESSAGE. `files.message()` is whatever the last
    // file operation left - which may be an unrelated refusal from ten minutes
    // ago - and a red line in a modal about closing would read as this guard's
    // complaint.
    close_guard_save_failed_ = false;
    ImGui::OpenPopup("Unsaved changes");
  }
  if(!ImGui::BeginPopupModal("Unsaved changes", nullptr,
                             ImGuiWindowFlags_AlwaysAutoResize))
    return;

  if(files.path().empty())
    ImGui::TextWrapped("This scenario has never been saved. Type a path to "
                       "save it to, or discard it.");
  else
    ImGui::TextWrapped("%s has unsaved changes.",
                       path_text(files.path()).c_str());

  // SAVE AS's FIELD WHEN THERE IS NO PATH YET (G5e-D5), over the same buffer
  // the Files panel edits - so what a user typed there is what this offers to
  // save to.
  if(files.path().empty())
  {
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint(
        "##close_guard_path", "path to save this scenario to",
        files_panel_.path_field().data(), files_panel_.path_field().size());
  }

  if(ImGui::Button("Save"))
  {
    // THE ORDINARY SAVE PATH, so a save that is REFUSED (G5e-D1) leaves the
    // window up with its message rather than quietly discarding what it could
    // not write.
    const bool saved = files.path().empty()
                           ? files.save_as(files_panel_.typed_path(), model)
                           : files.save(model);
    close_guard_save_failed_ = !saved;
    if(saved)
    {
      close_confirmed_ = true;
      close_guard_open_ = false;
      ImGui::CloseCurrentPopup();
    }
  }
  ImGui::SameLine();
  if(ImGui::Button("Discard"))
  {
    close_confirmed_ = true;
    close_guard_open_ = false;
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if(ImGui::Button("Cancel"))
  {
    close_guard_open_ = false;
    ImGui::CloseCurrentPopup();
  }

  if(close_guard_save_failed_ && !files.message().empty())
  {
    ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.45f, 1.0f), "%s",
                       files.message().c_str());
  }
  ImGui::EndPopup();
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
  // THE FIRST FRAME IS NOT COUNTED (G5f-D1): before the dock layout has placed
  // anything, ImGui runs every window's body, so a count that included it
  // would say "drew" about ten panels that were never selected. Both numbers
  // skip it, so `calls` remains the number of frames `bodies` is out of.
  if(frames_drawn_ == 0)
    return;
  PanelCoverage &entry = coverage_[static_cast<std::size_t>(panel)];
  ++entry.calls;
  if(body)
    ++entry.bodies;
}

void Ui::cycle_focus()
{
  // SetWindowFocus by NAME selects a docked window's TAB, which is exactly what
  // this has to do: since G5c there are TWO tab bars - Viewport and Results
  // share the centre node, and since G6f NINE windows share the right column's
  // lower one (Stats, Attenuation, the four editing panels, Files, Tracks and
  // Heatmap) - and only the selected tab of each runs its body.
  // Focusing the one panel that has a node to itself costs nothing and keeps
  // the walk uniform.
  //
  // NAMED ON EVERY FRAME OF THE DWELL, not on its first alone (G5f-D1). The
  // first call of all, on frame 0, names a window that does not yet exist and
  // is a no-op, so a cycle that spoke once per dwell lost the Viewport its
  // first turn and reached it only in the SECOND cycle - which a 100-frame
  // probe showed. Repeating the name costs nothing: focusing the tab that is
  // already selected changes nothing.
  const int panel =
      (focus_frame_ / kFocusDwellFrames) % static_cast<int>(kPanelCount);
  ImGui::SetWindowFocus(coverage_[static_cast<std::size_t>(panel)].name);
  ++focus_frame_;
}

void Ui::focus_viewport() { ImGui::SetWindowFocus("Viewport"); }

} // namespace nse::app
