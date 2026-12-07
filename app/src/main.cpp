#include <glad/gl.h>

#include "budget.hpp"
#include "data_loader.hpp"
#include "edit_model.hpp"
#include "file_model.hpp"
#include "frame_stats.hpp"
#include "heatmap_view.hpp"
#include "mesh_plane.hpp"
#include "nse/version.hpp"
#include "platform/window.hpp"
#include "preset_materials.hpp"
#include "render/camera_smoke.hpp"
#include "render/scene_view.hpp"
#include "run_controller.hpp"
#include "settings.hpp"
#include "storage_cask.hpp"
#include "track_view.hpp"
#include "ui/ui.hpp"
#include "viewport_guides.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{

int usage(const char *argv0)
{
  std::fprintf(
      stderr,
      "usage: %s [--frames N] [--autorun N] [--data-dir PATH] "
      "[--scenario FILE] [--camera-smoke] [--require-drawn]\n"
      "  --frames N      render exactly N frames then exit "
      "(headless smoke-test hook)\n"
      "  --autorun N     start a run of N histories once the window "
      "is up (scripted pass)\n"
      "  --data-dir PATH nuclear-data directory (contains "
      "processed/photon.bin)\n"
      "  --scenario FILE .nse scenario to open (default: "
      "examples/cask.nse)\n"
      "  --camera-smoke  bounded camera content check (requires --frames)\n"
      "  --require-drawn exit 1 unless tracks AND a dose slice were drawn "
      "(requires --frames)\n",
      argv0);
  return 2;
}

// A history count off the command line, with the SAME THREE REFUSALS
// `--frames` makes - too large for the type, empty, not a number - plus two
// this flag needs and that one does not (see below).
//
// IT IS THE APP'S OWN READER AND HAS TO BE. `nse_app` does not link
// `nse_cli_io`, so the CLI's `parse_u64` is not reachable from here, and the
// alternative - widening a library so two front ends can share nine lines - is
// a seam nobody asked for. What is NOT negotiable is the refusals: strtoull
// substitutes ULLONG_MAX for a number too large, returns 0 for one it could not
// read at all, and cheerfully WRAPS a leading minus sign, so "-1" would arrive
// as 18446744073709551615 histories. Never guess, hard-error instead.
bool parse_histories(const char *text, unsigned long long &out)
{
  if(text == nullptr || *text == '\0')
    return false;
  // Rejected before strtoull sees it, because strtoull's own answer for a
  // negative is a very large positive.
  if(*text == '-')
    return false;
  char *end = nullptr;
  errno = 0;
  const unsigned long long value = std::strtoull(text, &end, 10);
  if(end == nullptr || end == text || *end != '\0' || errno == ERANGE)
    return false;
  // AND ZERO IS REFUSED RATHER THAN IGNORED. `--autorun 0` would otherwise
  // start no run at all and say nothing, which is the accepted-and-silently-
  // ignored shape this project refuses everywhere else in its flag handling -
  // and validate() rules a run of no histories out in any case.
  if(value == 0)
    return false;
  out = value;
  return true;
}

// Resolve the data directory: --data-dir wins, then the NSE_DATA_DIR env
// var, then the compile-time NSE_DATA_DIR default (the repo's data/, set in
// app/CMakeLists.txt — the same pattern the tests use for NSE_TEST_DATA_DIR).
std::filesystem::path resolve_data_dir(const char *cli_data_dir)
{
  if(cli_data_dir != nullptr)
    return cli_data_dir;
  // std::getenv is the portable read-only lookup; MSVC deprecates it in
  // favour of _dupenv_s and (under /WX) errors on C4996. Silence it just
  // here rather than defining _CRT_SECURE_NO_WARNINGS across the build.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
  const char *env = std::getenv("NSE_DATA_DIR");
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
  if(env != nullptr)
  {
    return env;
  }
#ifdef NSE_DATA_DIR
  return NSE_DATA_DIR;
#else
  return "data";
#endif
}

// Resolve the scenario to open: --scenario wins, then NSE_SCENARIO env, then
// the compile-time default (the repo's examples/cask.nse) - the same
// three-step resolution as the data directory.
std::filesystem::path resolve_scenario(const char *cli_scenario)
{
  if(cli_scenario != nullptr)
    return cli_scenario;
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
  const char *env = std::getenv("NSE_SCENARIO");
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
  if(env != nullptr)
    return env;
#ifdef NSE_SCENARIO_FILE
  return NSE_SCENARIO_FILE;
#else
  return "examples/cask.nse";
#endif
}

// The environment, read the one way this file already reads it. MSVC
// deprecates std::getenv in favour of _dupenv_s and (under /WX) errors on
// C4996; silenced just here rather than defining _CRT_SECURE_NO_WARNINGS
// across the build.
const char *env_or_null(const char *name)
{
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
  const char *const value = std::getenv(name);
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
  return value != nullptr && *value != '\0' ? value : nullptr;
}

// Where the app's per-user config files (settings.cfg, recent) live (Phase 9
// G5e-D7, FW-9).
//
// THE THREE PLATFORM BRANCHES LIVE HERE, AND THAT IS THE WHOLE POINT OF THEM
// BEING HERE. `nse_app_core` depends on `nse::engine` and the standard library
// and nothing else (G5-D1), so platform directory lookup stays in `main()` and
// the core receives resolved paths as values.
//
// AN EMPTY RESULT MEANS IN-MEMORY ONLY, which is what a machine with none of
// these variables set gets, and it is the same value a HEADLESS run is handed
// on purpose (G5e-D6).
std::filesystem::path resolve_config_dir()
{
#if defined(_WIN32)
  if(const char *appdata = env_or_null("APPDATA"))
    return std::filesystem::path(appdata) / "nse";
#elif defined(__APPLE__)
  if(const char *home = env_or_null("HOME"))
    return std::filesystem::path(home) / "Library" / "Application Support" /
           "nse";
#else
  if(const char *config = env_or_null("XDG_CONFIG_HOME"))
    return std::filesystem::path(config) / "nse";
  if(const char *home = env_or_null("HOME"))
    return std::filesystem::path(home) / ".config" / "nse";
#endif
  return {};
}

// THE MOST THIS PASS EVER DREW, in vertices, one number per overlay (Phase 9
// G6g-D3). A PEAK and not a final reading, because a suppressed picture builds
// EMPTY buffers rather than none - that is what clears the last run's tracks
// and slice after a New or an Open (G6d-D4, G6f-D2) - so the last frame's
// counts would answer a question about the last frame rather than about the
// pass.
//
// WHY VERTICES AND NOT UPLOADS: `SceneView`'s four upload counters count a
// REFUSAL as an upload (that is what they are for), so a pass whose every
// buffer was cleared would satisfy them. Read only the counts recorded by
// `render()` beside the draw calls, after its refusal and visibility checks.
struct DrawnPeak
{
  long track_vertices = 0;
  long heatmap_vertices = 0;

  void observe(const nse::app::SceneView &scene)
  {
    track_vertices = std::max(track_vertices,
                              static_cast<long>(scene.drawn_track_vertices()));
    heatmap_vertices = std::max(
        heatmap_vertices, static_cast<long>(scene.drawn_heatmap_vertices()));
  }
};

// WHAT THE SCRIPTED PASS LEAVES BEHIND (G5-D8). One line per panel with how
// many frames it drew, plus the run's terminal state - printed at exit, to
// stdout, because it is a report rather than a complaint (the GL error count
// and the coverage failures keep stderr).
//
// BOTH NUMBERS ARE PRINTED, and their difference is the point: a panel that was
// never the selected tab has `calls` frames and no `bodies`, which is
// indistinguishable from "not drawn at all" if only one of them is reported.
// Both count frames IN THE DOCKED LAYOUT, which is every frame but the first
// (ui.hpp says why), so `calls` reads one short of the frame budget.
// The report is printed FIRST AND IN FULL, so a red run still shows the whole
// table; `report_uncovered` below is the assertion over it.
void report_coverage(const nse::app::Ui &ui, long frames,
                     const nse::app::FrameStats &frame_stats,
                     const nse::app::RunController &controller,
                     const DrawnPeak &drawn)
{
  std::printf("frame coverage over %ld frame(s), the first not counted:\n",
              frames);
  for(const nse::app::Ui::PanelCoverage &panel : ui.coverage())
  {
    std::printf("  panel %-12s calls %ld bodies %ld\n", panel.name, panel.calls,
                panel.bodies);
  }
  // THE FRAME TIME (G5f-D2), from an accumulator in the core with a case, not
  // from arithmetic here. Three figures: the whole pass, the worst frame, and
  // the steady state over the last hundred - which is the one a pass that
  // starts a run mid-way is about. WHAT IT MEANS depends on where it ran: under
  // xvfb this is the software rasteriser's figure, and the measurement G5f-D2
  // defines is the DIFFERENCE between two passes on one machine, with and
  // without `--autorun` (docs/edge_cases.txt says so, because every hosted
  // smoke prints this line).
  std::printf("frame time: mean %.2f ms, max %.2f ms, last-%zu mean %.2f ms "
              "over %zu frames\n",
              1e3 * frame_stats.mean_seconds(), 1e3 * frame_stats.max_seconds(),
              frame_stats.last_window_count(),
              1e3 * frame_stats.last_window_mean_seconds(),
              frame_stats.count());
  // THE RUN'S TERMINAL STATE, so a run the frame budget cut short says so
  // rather than passing in silence. It is not a failure and the exit code
  // stays 0: on the committed cask a 200-history run is ~5 s of transport
  // against a 200-frame budget a headless llvmpipe loop can spend faster, and
  // a check whose greenness depended on which of the two won would be a flake.
  std::printf(
      "run %s: %llu / %llu histories\n",
      nse::app::run_state_name(controller.state()),
      static_cast<unsigned long long>(controller.progress().histories_done),
      static_cast<unsigned long long>(
          controller.progress().histories_requested));
  if(!controller.message().empty())
    std::printf("run message: %s\n", controller.message().c_str());
  // AND WHAT WAS DRAWN, PRINTED WHETHER OR NOT ANYTHING ASKED FOR IT
  // (G6g-D4). The assertion below is opt-in - only the integration arm
  // declares that a result must arrive - but the numbers are free and a
  // failure that can be read off the log beats one that can only be read off
  // an exit code. Both are zero in every arm that never publishes a result,
  // which is most of them (docs/edge_cases.txt, "THE SCRIPTED PASS'S RUN
  // USUALLY DOES NOT FINISH").
  std::printf("drawn: peak track vertices %ld, peak heatmap vertices %ld\n",
              drawn.track_vertices, drawn.heatmap_vertices);
}

// THE COVERAGE ASSERTION, AND IT IS THE BINARY'S (Phase 9 G5f-D1, V-P9j). In
// a scripted pass every panel that exists must have run its body in the
// docked layout at least once; one line to stderr per panel that did not, and
// the caller exits 1 - the code a GL error exits with, from the same block,
// and distinct from usage's 2. Returns true when something was uncovered.
//
// HERE RATHER THAN IN THE FOUR JOB BODIES that run the pass (ci.yml and the
// three runners that hold one), because a shell grep over the printed lines
// would be four copies of one rule in two dialects plus a fifth spelling of
// the panel count that no static_assert reaches - and `ci parity` reads job
// names, never a body, so a copy that drifted would be caught by nothing. The
// binary already holds both numbers per panel and already knows it is a
// scripted pass. The two platforms that smoke BY HAND (macOS, Windows) get the
// assertion for free the same way.
//
// WHAT IT DOES NOT ASSERT: that the run finished (see report_coverage). And an
// interactive session never reaches this - it never cycles, so a tab the user
// did not open is not a failure.
bool report_uncovered(const nse::app::Ui &ui)
{
  bool uncovered = false;
  for(const nse::app::Ui::PanelCoverage &panel : ui.coverage())
  {
    if(panel.bodies > 0)
      continue;
    uncovered = true;
    std::fprintf(stderr,
                 "panel %s never drew in the docked layout (calls %ld, "
                 "bodies %ld)\n",
                 panel.name, panel.calls, panel.bodies);
  }
  return uncovered;
}

} // namespace

int main(int argc, char **argv)
{
  long frames = -1; // < 0: run until the window is closed
  bool camera_smoke = false;
  // THE INTEGRATION ARM'S DECLARATION (Phase 9 G6g-D4). Off by default and off
  // in the three existing arms, whose contract is that the exit code stays
  // independent of which of the transport and the frame budget won (G5-D8).
  // This is the arm that says a result MUST have arrived and been drawn, and
  // fails when the budget beat it - the same shape as the camera smoke's
  // "frame budget ended before the camera exercise completed", and kept apart
  // from the others by being asked for rather than inherited.
  bool require_drawn = false;
  // 0: start no run. The scripted pass sets it; nothing else does.
  unsigned long long autorun = 0;
  const char *data_dir_arg = nullptr;
  const char *scenario_arg = nullptr;
  for(int i = 1; i < argc; ++i)
  {
    if(std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc)
    {
      const char *text = argv[++i];
      char *end = nullptr;
      errno = 0;
      frames = std::strtol(text, &end, 10);
      // ERANGE and "no conversion" too, not just a bad tail. strtol
      // SUBSTITUTES LONG_MAX for a number too large and returns 0 for a value
      // it could not read at all, so `--frames 99999999999999999999` used to
      // be accepted as ~9.2e18 frames and `--frames ""` as zero - neither the
      // number the user wrote, and nothing said so. This flag IS the headless
      // smoke hook, the only thing that makes the app terminate, so a silent
      // substitution here costs a whole CI job to a timeout. Same rule as the
      // scenario reader's: never guess, hard-error instead.
      if(end == nullptr || end == text || *end != '\0' || errno == ERANGE ||
         frames < 0)
      {
        return usage(argv[0]);
      }
    }
    else if(std::strcmp(argv[i], "--autorun") == 0 && i + 1 < argc)
    {
      if(!parse_histories(argv[++i], autorun))
        return usage(argv[0]);
    }
    else if(std::strcmp(argv[i], "--data-dir") == 0 && i + 1 < argc)
    {
      data_dir_arg = argv[++i];
    }
    else if(std::strcmp(argv[i], "--scenario") == 0 && i + 1 < argc)
    {
      scenario_arg = argv[++i];
    }
    else if(std::strcmp(argv[i], "--camera-smoke") == 0)
      camera_smoke = true;
    else if(std::strcmp(argv[i], "--require-drawn") == 0)
      require_drawn = true;
    else
    {
      return usage(argv[0]);
    }
  }

  if(camera_smoke && frames < 0)
    return usage(argv[0]);
  // FOR THE SAME REASON `--camera-smoke` does: the assertion is made after the
  // loop, and without a frame budget the loop only ends when a user closes the
  // window. A flag whose check could never run is refused rather than accepted
  // and ignored.
  if(require_drawn && frames < 0)
    return usage(argv[0]);

  // Scripted --frames passes receive empty config paths so they never read or
  // write user settings or the recent-file list (G5e-D6, FW-9).
  const bool scripted = frames >= 0;
  const std::filesystem::path config_dir =
      scripted ? std::filesystem::path{} : resolve_config_dir();
  const std::filesystem::path settings_file = config_dir.empty()
                                                  ? std::filesystem::path{}
                                                  : config_dir / "settings.cfg";
  const std::filesystem::path default_recent_file =
      config_dir.empty() ? std::filesystem::path{} : config_dir / "recent";

  const nse::app::SettingsLoadResult loaded_settings =
      nse::app::load_settings(settings_file);
  if(!loaded_settings.ok || !loaded_settings.message.empty())
    std::fprintf(stderr, "settings: %s\n", loaded_settings.message.c_str());
  nse::app::AppSettings settings = loaded_settings.settings;
  const nse::app::EffectiveSettings effective_settings =
      nse::app::resolve_effective_settings(settings, default_recent_file);
  if(!effective_settings.memory_budget.message.empty())
  {
    std::fprintf(stderr, "budget: %s\n",
                 effective_settings.memory_budget.message.c_str());
  }
  if(!effective_settings.recent_file_note.empty() &&
     !effective_settings.recent_file_overridden)
  {
    std::fprintf(stderr, "recent: %s\n",
                 effective_settings.recent_file_note.c_str());
  }

  // THE ONE WORKING SCENARIO (G5d-D1), and it starts EMPTY: the file model
  // below is what puts a scenario in it, because the startup load and a load a
  // user asks for an hour later are the same operation and there is one of
  // them (G5e-D2). Data starts null while AsyncDataLoader verifies nuclear data
  // in the background after the window opens (D-007).
  nse::app::EditModel model(nullptr, nse::sim::Scenario{});

  // THE ONE OWNER OF THE ONE COMPILED RUN (G5-D5). It holds no scenario of its
  // own since G5d: start() takes the model's.
  nse::app::RunController controller(nullptr);
  controller.set_budget(effective_settings.memory_budget);

  // THE FILE MODEL, AND THE RECENT LIST IS A VALUE IT IS HANDED (G5e-D7).
  // A headless scripted pass is handed no path at all (G5e-D6).
  nse::app::FileModel files(scripted ? std::filesystem::path{}
                                     : effective_settings.recent_file);

  // The scenario the app opens with - examples/cask.nse by default (Phase 9
  // G1-D11, the ONE cask shared with the tests and nse_cli), or whatever
  // --scenario / NSE_SCENARIO names. THROUGH THE FILE MODEL'S OWN `open`
  // (G5e-D2), so a file that will not parse is the same message here as it is
  // an hour later: non-fatal, carrying its line number, and the window opens
  // anyway (G1-D2). Nothing is compiled - the shells, their colours and their
  // labels come out of the file and need no nuclear data at all.
  if(!files.open(resolve_scenario(scenario_arg), model, controller))
    std::fprintf(stderr, "scenario: %s\n", files.message().c_str());

  try
  {
    const std::string title =
        "Nuclear Shielding Engine " + std::string(nse::version());
    nse::app::Window window(1280, 720, title.c_str());
    const std::filesystem::path exe_dir =
        (argc > 0 && argv[0] != nullptr)
            ? std::filesystem::path(argv[0]).parent_path()
            : std::filesystem::path{};
    nse::app::Ui ui(window.handle(), exe_dir);
    nse::app::SceneView scene;
    // Start background nuclear-data loading AFTER creating the window so the
    // 3D geometry preview appears immediately (D-007).
    nse::app::AsyncDataLoader data_loader(resolve_data_dir(data_dir_arg));
    std::unique_ptr<nse::app::PresetMaterials> materials;

    // Preview and compiled pictures are independent. Only the selected plain
    // cylinder buffer crosses the render seam; no engine arrays reach a frame.
    std::vector<nse::sim::ShellSpec> preview_shells;
    nse::app::SceneGeometry preview;
    nse::app::CylinderUploadKey upload_key;
    // THE TRACK BUFFER IS REBUILT WHEN THIS KEY MOVES AND AT NO OTHER TIME
    // (G6d-D4): the payload's identity, the run it belongs to and the render
    // mapping. A progress-only callback, a camera gesture, a fade and an
    // intensity change all leave it alone.
    nse::app::TrackUploadKey track_key;
    // AND THE HEATMAP'S TWO KEYS (G6f-D2), which move for different reasons:
    // the positions with the plane, the cell grid and the render mapping, the
    // scalars with the values and the scale. A camera gesture, an opacity
    // change and a progress-only callback move neither.
    nse::app::HeatmapPositionKey heatmap_position_key;
    nse::app::HeatmapScalarKey heatmap_scalar_key;
    nse::app::Camera camera;
    nse::app::ViewportState viewport_state;
    nse::app::ResolvedViewport resolved_viewport;
    // AND WHAT THE LAST FRAME ACTUALLY PUT ON SCREEN, which is what a click is
    // aimed at. It is retained for the same reason `resolved_viewport` is: the
    // image a user clicks on was rendered at the END of the previous frame,
    // while `controller.poll()` swaps the newest snapshot in at the START of
    // this one - so the plane in hand when the click is answered can be one
    // that has never been drawn.
    nse::app::HeatmapAim aimed_heatmap;
    nse::app::CameraSmoke smoke;
    bool smoke_resized = false;
    DrawnPeak drawn_peak;

    // THE SCRIPTED PASS'S RUN, started once the window is up (G5-D8). It goes
    // through the same start() the button does, so a scripted pass exercises
    // the wiring rather than a path of its own - and a failure to start is a
    // message on the controller, which the Run panel then draws, rather than
    // anything that stops the pass.
    if(autorun > 0)
    {
      // Wait deterministically for background nuclear-data loading before
      // starting the --frames countdown so scripted --autorun passes stay
      // 100% deterministic (D-007).
      materials = data_loader.wait();
      if(materials != nullptr)
      {
        model.set_data(materials->data_handle());
        controller.set_data(materials->data_handle());
      }
      // ON THE MODEL, because `histories` is a SCENARIO field (G5d-D2) and this
      // flag reaches it through no box at all - which is the case
      // `refuse_parameters` is still the fence for.
      model.edit().histories = autorun;
      controller.start(model.scenario());
    }

    long rendered = 0;
    double last_time = window.time();
    bool wait_for_events = false;
    double wait_timeout_seconds = 0.0;
    int last_fb_width = 0;
    int last_fb_height = 0;
    // Complete frame durations, including event handling and buffer swap,
    // for the exit report (G5f-D2). The Stats panel's inter-frame interval
    // stays separate: it would omit the final frame's rendering.
    nse::app::FrameStats frame_stats;
    // THE CLOSE REQUEST IS ANSWERED, NOT OBSERVED (G5e-D5). `close_confirmed()`
    // is the guard's answer, so the loop runs one more frame after Save or
    // Discard and the modal is drawn out rather than vanishing with the window.
    //
    // AND THE FRAME BUDGET IS NOT A CLOSE REQUEST (G5-D8): `--frames` ends the
    // loop by its own clause, which is what makes the headless pass terminate
    // and what a guard must never be able to intercept - that would be a CI
    // timeout. (`--autorun` writes `histories` into the model at startup, so
    // the scripted pass is DIRTY from its first frame and would meet the guard
    // on the way out if the two were ever wired together.)
    while(!ui.close_confirmed() && (frames < 0 || rendered < frames))
    {
      if(camera_smoke && smoke.resize_due() && !smoke_resized)
      {
        window.set_size(1040, 820);
        smoke_resized = true;
      }
      if(wait_for_events)
        window.wait_events_timeout(wait_timeout_seconds);
      else
        window.poll_events();

      const auto frame_start_steady = std::chrono::steady_clock::now();
      const double frame_started = window.time();

      if(window.should_close())
      {
        // Clean, and the loop ends. Dirty, and GLFW's sticky flag is put back
        // down and the guard is raised beside the menu bar - the one block that
        // runs every frame, which a docked panel's body does not.
        if(!model.dirty())
          break;
        window.clear_close_request();
        ui.request_close_guard();
      }

      const bool data_loading = data_loader.loading();
      bool data_arrived = false;
      if(materials == nullptr)
      {
        if(auto loaded_materials = data_loader.poll())
        {
          materials = std::move(loaded_materials);
          model.set_data(materials->data_handle());
          controller.set_data(materials->data_handle());
          data_arrived = true;
        }
      }

      // AT FRAME START, BEFORE ANYTHING DRAWS: collect a run that has ended and
      // swap in the newest published snapshot, which the panels then own for
      // this frame (G5-D3). It never throws - that is the whole of G5-D4.
      controller.poll();
      // AND THE SCENARIO IS RE-VALIDATED, every frame and with no cache
      // (G5d-D4): the panels then draw two message lists that are this frame's
      // answer rather than one taken when something last remembered to ask.
      model.refresh();
      if(model.scenario().shells != preview_shells)
      {
        preview_shells = model.scenario().shells;
        preview = nse::app::preview_scene(model.scenario());
      }
      const double now = window.time();
      const double frame_seconds = now - last_time;
      const float frame_time = static_cast<float>(frame_seconds);
      last_time = now;

      ui.begin_frame();
      // A HEADLESS PASS TOUCHES NOTHING, so without this it would draw exactly
      // one of the three panels sharing a tab bar and the coverage counter
      // would come back green over panels that never ran (G5-D8). Interactive
      // sessions are left alone: stealing focus from a user five times a second
      // is not a diagnostic, it is a bug.
      if(frames >= 0)
        ui.cycle_focus();
      if(camera_smoke && rendered >= 70)
        ui.focus_viewport();
      // THE FADE'S CLOCK IS PRESENTATION TIME, advanced before the panel draws
      // so the panel and the picture agree about where the sweep is. It is not
      // the run's clock and it is not a time base for anything (G2-O7).
      nse::app::advance_track_fade(ui.track_display(), frame_seconds);
      const int refresh_hz = scripted ? 0 : window.current_monitor_refresh_hz();
      ui.draw(scene.texture(), scene.limits(), frame_time, data_loading,
              materials.get(), preview, model, controller, files, settings,
              settings_file, default_recent_file, refresh_hz, scripted);

      int fb_width = 0;
      int fb_height = 0;
      window.framebuffer_size(fb_width, fb_height);
      // New/Open and editing/preview selection may have changed during UI
      // construction. Select and render that scene in this very frame.
      if(model.scenario().shells != preview_shells)
      {
        preview_shells = model.scenario().shells;
        preview = nse::app::preview_scene(model.scenario());
      }
      auto selected = controller.scene_selection(preview);
      // WHICH PAYLOAD THIS FRAME MAY DRAW, decided in the core (G6d-D4): a
      // working preview suppresses overlays, a payload belonging to another run
      // is not this picture's, and no run at all draws nothing - which is what
      // clears the tracks after a New or an Open.
      auto payload = nse::app::visible_tracks(selected, controller.frame());
      nse::app::TrackIntensityRange intensity;
      if(const nse::app::RunInvariants *inv = controller.invariants())
        intensity = nse::app::track_intensity_range(inv->source_top_MeV,
                                                    inv->energy_cutoff_MeV);
      if(camera_smoke)
      {
        selected = smoke.selection();
        payload = smoke.tracks();
        intensity = smoke.intensity();
      }
      // WHAT THE HEATMAP MAY DRAW, decided by the same three-clause fence the
      // tracks go through (G6f, F-R9): a working preview suppresses overlays, a
      // frame belonging to another run is not this picture's, and no run at all
      // draws nothing - which is what clears the last run's dose slice after a
      // New or an Open rather than leaving it inside the geometry being edited.
      //
      // THE VIEW IS THE PANEL'S, DERIVED ONCE (F-D5). main reads it; it never
      // builds a second copy, which would let the legend and the picture
      // disagree by a frame.
      const nse::app::HeatmapView *heatmap = &ui.heatmap_view();
      nse::app::HeatmapDisplay heatmap_display = ui.heatmap_display();
      bool heatmap_shown =
          nse::app::heatmap_visible(selected, controller.frame());
      if(camera_smoke)
      {
        heatmap = &smoke.heatmap();
        heatmap_display = smoke.heatmap_display();
        heatmap_shown = smoke.heatmap_shown();
      }

      auto request = ui.viewport_request(window.focused());
      if(camera_smoke && rendered >= 70)
        smoke.input(request);
      if(fb_width <= 0 || fb_height <= 0)
        request.visible = false;
      if(const auto preset = ui.take_camera_preset())
      {
        const double aspect =
            (request.rect.width > 0.0 && request.rect.height > 0.0)
                ? request.rect.width / request.rect.height
                : 1.0;
        camera.apply_preset(*preset, selected.framing, aspect);
        request.input.preset = *preset;
      }
      // THE POSE THE CLICK WAS AIMED AT IS THE PREVIOUS FRAME'S (F-D6, E-R10).
      // The UI is drawn first and the camera resolved afterwards, so the value
      // `resolve` is about to overwrite is the one the image the user clicked
      // on was rendered with. Answering a pick against the new pose would be
      // answering against a camera the click never saw.
      const nse::app::ResolvedViewport aimed = resolved_viewport;
      // THE FRAMING BOUNDS ARE THE SELECTION'S, AND THEY ARE A PER-RUN CONSTANT
      // (G6d-D5). `resolve` treats any bounds change as a presentation change -
      // it refits, cancels the drag in flight and drops the user's pose - so a
      // payload arriving, growing or being re-taken must never reach here.
      resolved_viewport = viewport_state.resolve(
          camera,
          nse::app::presentation_id(selected.run_id, model.generation()),
          selected.framing, request);
      // THE CLICK, ANSWERED AGAINST THE PLANE THAT WAS ON SCREEN (F-D6). Not
      // the request's - the picture can be one plane behind the controls, and
      // the view already names the plane its numbers are of (the G6e review's
      // rule) - and not this frame's either, which is the
      // review-of-the-review's correction: the plane the click was aimed at is
      // the PREVIOUS frame's, for the same reason and in the same breath as the
      // pose, because a callback landing in `poll()` above replaces the plane
      // before the click it precedes is answered. `pick_mesh_voxel` answers all
      // six misses, so a click that hits nothing changes nothing, and the
      // answer goes through the controller's NAMED call rather than any
      // publisher setter (C-D1, D-D7).
      //
      // AND WHETHER THE CLICK MAY BE RECORDED AT ALL IS THE CORE'S ANSWER (the
      // G6f review): a pick is answered against the plane on SCREEN and
      // recorded against the plane the request names, so it counts only while
      // those two index the same grid axes - and only while there was a picture
      // to aim at. `heatmap_pickable` is that rule, with its own case.
      if(resolved_viewport.click.happened &&
         nse::app::heatmap_pickable(aimed_heatmap, heatmap->requested_axis))
      {
        if(const auto ray = nse::app::viewport_ray(
               aimed, resolved_viewport.click.x, resolved_viewport.click.y))
        {
          const nse::app::MeshPick pick =
              nse::app::pick_mesh_voxel(aimed_heatmap.plane, *ray);
          if(pick.hit)
          {
            controller.select_mesh_voxel(pick.row, pick.col);
            if(!camera_smoke)
              ui.focus_heatmap();
          }
        }
      }
      if(request.visible && request.target.valid)
      {
        const auto &frame = resolved_viewport.camera;
        if(upload_key.update(selected.geometry->cylinders, frame.mapping))
          scene.set_cylinders(selected.geometry->cylinders, frame.mapping);
        if(track_key.update(payload, selected.run_id, frame.mapping))
          scene.set_track_segments(nse::app::build_track_segments(
              payload ? *payload : nse::app::TracksSnapshot{}, frame.mapping,
              intensity));
        scene.set_track_visible(ui.track_display().visible);
        scene.set_track_fade(nse::app::track_fade_uniform(
            ui.track_display(), payload ? payload->tracks.size() : 0));
        // THE SLICE'S TWO STREAMS, EACH REBUILT ONLY WHEN ITS OWN KEY MOVED
        // (G6f-D2). A suppressed picture builds EMPTY buffers rather than none,
        // which is what clears the last run's slice; the key carries the
        // visibility decision for exactly that reason.
        const nse::app::HeatmapView empty_heatmap;
        const nse::app::HeatmapView &drawn =
            heatmap_shown ? *heatmap : empty_heatmap;
        if(heatmap_position_key.update(selected.run_id, heatmap_shown,
                                       drawn.plane, drawn.cells, frame.mapping))
          scene.set_heatmap_positions(
              nse::app::build_heatmap_positions(drawn, frame.mapping));
        if(heatmap_scalar_key.update(selected.run_id, heatmap_shown,
                                     drawn.samples))
          scene.set_heatmap_scalars(nse::app::build_heatmap_scalars(drawn));
        // VISIBILITY AND OPACITY ARE UNIFORMS (F-D3): neither rebuilds a
        // buffer, and hiding the slice is a control rather than a tab.
        scene.set_heatmap_display(heatmap_display.visible,
                                  heatmap_display.opacity);
        // AND WHAT THIS DRAW PUT ON SCREEN IS WHAT THE NEXT FRAME'S CLICK WAS
        // AIMED AT. Recorded here, beside the draw it describes and from the
        // same three values, so the picture a pick is answered against cannot
        // drift from the picture that was drawn.
        aimed_heatmap =
            nse::app::heatmap_aim(*heatmap, heatmap_display, heatmap_shown);
        if(camera_smoke)
          scene.set_guides(nse::app::ViewportGuides{});
        else
          scene.set_guides(nse::app::build_viewport_guides(
              model.scenario(), controller.working_preview(),
              controller.invariants(), controller.frame(), frame.mapping));
        scene.render(request.target, frame);
        // Observe the completed render: a refused draw reports zero even when
        // both buffers still contain vertices.
        drawn_peak.observe(scene);
        if(camera_smoke && rendered >= 70)
          smoke.check(scene, resolved_viewport, request);
        // FOUR MESSAGES, IN THE ORDER A USER NEEDS THEM. A track or slice
        // buffer that could not be represented must not blank the shields, and
        // a shield that could not must not be reported as either - so the
        // renderer keeps them apart and this picks the most specific one.
        ui.viewport_message(
            !selected.geometry->message.empty() ? selected.geometry->message
            : !scene.message().empty()          ? scene.message()
            : !scene.track_message().empty()    ? scene.track_message()
                                                : scene.heatmap_message());
      }
      else
      {
        // NO IMAGE WAS DRAWN AT ALL this frame - a viewport that is not
        // visible, or a target the graphics limits refuse - so there is nothing
        // for the next frame's click to have been aimed at.
        aimed_heatmap = {};
      }
      const bool fb_resized =
          (fb_width != last_fb_width || fb_height != last_fb_height);
      last_fb_width = fb_width;
      last_fb_height = fb_height;
      const bool track_fade_active =
          !ui.track_display().paused &&
          nse::app::track_fade_uniform(ui.track_display(),
                                       payload ? payload->tracks.size() : 0)
              .active;
      const bool ui_input_active = ui.has_input_activity();
      const bool active = rendered < 3 || data_loading || data_arrived ||
                          controller.busy() || viewport_state.dragging() ||
                          ui_input_active || track_fade_active || fb_resized;
      const nse::app::FramePacingDecision pacing =
          nse::app::resolve_frame_pacing(settings, refresh_hz, active,
                                         scripted);
      window.set_vsync(pacing.vsync);
      wait_for_events = pacing.wait_for_events;
      wait_timeout_seconds = pacing.wait_timeout_seconds;

      glViewport(0, 0, fb_width, fb_height);
      glClearColor(0.06f, 0.06f, 0.07f, 1.0f);
      glClear(GL_COLOR_BUFFER_BIT);
      ui.end_frame();

      window.swap_buffers();
      if(pacing.target_frame_seconds > 0.0)
      {
        const auto deadline =
            frame_start_steady +
            std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                std::chrono::duration<double>(pacing.target_frame_seconds));
        std::this_thread::sleep_until(deadline);
      }
      frame_stats.add(window.time() - frame_started);
      ++rendered;
    }

    // THE FRAME BUDGET IS THE HARD BOUND AND `--autorun` NEVER EXTENDS IT
    // (G5-D8). A GUI job that hangs costs a whole runner, so `--frames` ends
    // the loop whether the run finished or not; the controller's destructor
    // cancels and joins on the way out. That is not a failure and the exit code
    // stays 0 - what the report below adds is the run's TERMINAL STATE, so a
    // run that did not finish says so rather than passing in silence.
    controller.poll();
    report_coverage(ui, rendered, frame_stats, controller, drawn_peak);

    // THE TWO THINGS A SCRIPTED PASS CAN FAIL ON, both reported before either
    // returns, so a run that did both says both. The coverage assertion is
    // made only under `--frames` - the same condition that turned the focus
    // cycle on - because it is the cycle it checks.
    bool failed = false;
    if(camera_smoke && !smoke.complete())
    {
      std::fprintf(stderr, "camera smoke: frame budget ended before the camera "
                           "exercise completed\n");
      failed = true;
    }
    if(frames >= 0 && report_uncovered(ui))
      failed = true;
    // THE INTEGRATION ARM'S ONE ASSERTION (G6g-D3, G6g-D4). Both overlays, or
    // this pass proved nothing about the glue it exists to exercise: a run
    // whose result never landed leaves `visible_tracks` and `heatmap_visible`
    // answering "nothing to draw" in every frame, which is the state the three
    // ordinary arms sit in and pass. The counts are on the report line above,
    // so a red run says which half was missing without a second run.
    if(require_drawn &&
       (drawn_peak.track_vertices == 0 || drawn_peak.heatmap_vertices == 0))
    {
      std::fprintf(stderr,
                   "require-drawn: the pass ended without drawing a result "
                   "(peak track vertices %ld, peak heatmap vertices %ld). "
                   "Check run completion, viewport selection, and hidden or "
                   "refused overlays.\n",
                   drawn_peak.track_vertices, drawn_peak.heatmap_vertices);
      failed = true;
    }
    if(nse::app::Window::gl_error_count() > 0)
    {
      std::fprintf(stderr, "%d GL error(s) reported during the run\n",
                   nse::app::Window::gl_error_count());
      failed = true;
    }
    if(failed)
      return 1;
  }
  catch(const std::exception &e)
  {
    std::fprintf(stderr, "fatal: %s\n", e.what());
    return 1;
  }
  return 0;
}
