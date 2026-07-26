#include <glad/gl.h>

#include "model/preset_materials.hpp"
#include "model/storage_cask.hpp"
#include "nse/version.hpp"
#include "platform/window.hpp"
#include "render/scene_view.hpp"
#include "ui/ui.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <string>
#include <vector>

namespace
{

int usage(const char *argv0)
{
  std::fprintf(stderr,
               "usage: %s [--frames N] [--data-dir PATH] [--scenario FILE]\n"
               "  --frames N      render exactly N frames then exit "
               "(headless smoke-test hook)\n"
               "  --data-dir PATH nuclear-data directory (contains "
               "processed/photon.bin)\n"
               "  --scenario FILE .nse scenario to open (default: "
               "examples/cask.nse)\n",
               argv0);
  return 2;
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

} // namespace

int main(int argc, char **argv)
{
  long frames = -1; // < 0: run until the window is closed
  const char *data_dir_arg = nullptr;
  const char *scenario_arg = nullptr;
  for(int i = 1; i < argc; ++i)
  {
    if(std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc)
    {
      char *end = nullptr;
      frames = std::strtol(argv[++i], &end, 10);
      if(end == nullptr || *end != '\0' || frames < 0)
      {
        return usage(argv[0]);
      }
    }
    else if(std::strcmp(argv[i], "--data-dir") == 0 && i + 1 < argc)
    {
      data_dir_arg = argv[++i];
    }
    else if(std::strcmp(argv[i], "--scenario") == 0 && i + 1 < argc)
    {
      scenario_arg = argv[++i];
    }
    else
    {
      return usage(argv[0]);
    }
  }

  // Load nuclear data before opening the window; failure is non-fatal so
  // the window still opens (the Attenuation panel shows the reason). This
  // keeps the headless smoke run green with or without data present.
  const nse::app::PresetMaterials materials(resolve_data_dir(data_dir_arg));

  // The storage cask, loaded from examples/cask.nse (Phase 9 G1-D11 - the ONE
  // cask, shared with the tests and nse_cli): rendered by the scene view,
  // listed by the Geometry panel, and compiled to a full RunSetup when the
  // data loaded. Non-fatal throughout - the shells still draw with no data.
  const nse::app::StorageCask cask =
      nse::app::make_storage_cask(materials, resolve_scenario(scenario_arg));
  if(!cask.error.empty())
    std::fprintf(stderr, "scenario: %s\n", cask.error.c_str());

  try
  {
    const std::string title =
        "Nuclear Shielding Engine " + std::string(nse::version());
    nse::app::Window window(1280, 720, title.c_str());
    nse::app::Ui ui(window.handle());
    nse::app::SceneView scene;

    std::vector<nse::app::SceneView::CylinderSpec> cylinders;
    cylinders.reserve(cask.cells.size());
    for(const nse::app::StorageCask::Cell &c : cask.cells)
    {
      cylinders.push_back({static_cast<float>(c.outer_radius_cm),
                           static_cast<float>(c.half_height_cm), c.color});
    }
    scene.set_cylinders(cylinders);

    long rendered = 0;
    double last_time = window.time();
    while(!window.should_close() && (frames < 0 || rendered < frames))
    {
      window.poll_events();

      const double now = window.time();
      const float frame_time = static_cast<float>(now - last_time);
      last_time = now;

      // FBO pass first, at the size the Viewport panel reported last
      // frame; the UI then displays the resulting texture.
      scene.render(ui.viewport_width(), ui.viewport_height(), now);

      ui.begin_frame();
      ui.draw(scene.texture(), frame_time, materials, cask);

      int fb_width = 0;
      int fb_height = 0;
      window.framebuffer_size(fb_width, fb_height);
      glViewport(0, 0, fb_width, fb_height);
      glClearColor(0.06f, 0.06f, 0.07f, 1.0f);
      glClear(GL_COLOR_BUFFER_BIT);
      ui.end_frame();

      window.swap_buffers();
      ++rendered;
    }

    if(nse::app::Window::gl_error_count() > 0)
    {
      std::fprintf(stderr, "%d GL error(s) reported during the run\n",
                   nse::app::Window::gl_error_count());
      return 1;
    }
  }
  catch(const std::exception &e)
  {
    std::fprintf(stderr, "fatal: %s\n", e.what());
    return 1;
  }
  return 0;
}
