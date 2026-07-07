#include <glad/gl.h>

#include "nse/version.hpp"
#include "platform/window.hpp"
#include "render/scene_view.hpp"
#include "ui/ui.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

namespace {

int usage(const char* argv0) {
    std::fprintf(stderr,
                 "usage: %s [--frames N]\n"
                 "  --frames N  render exactly N frames then exit "
                 "(headless smoke-test hook)\n",
                 argv0);
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    long frames = -1; // < 0: run until the window is closed
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            char* end = nullptr;
            frames = std::strtol(argv[++i], &end, 10);
            if (end == nullptr || *end != '\0' || frames < 0) {
                return usage(argv[0]);
            }
        } else {
            return usage(argv[0]);
        }
    }

    try {
        const std::string title =
            "Nuclear Shielding Engine " + std::string(nse::version());
        nse::app::Window window(1280, 720, title.c_str());
        nse::app::Ui ui(window.handle());
        nse::app::SceneView scene;

        long rendered = 0;
        double last_time = window.time();
        while (!window.should_close() && (frames < 0 || rendered < frames)) {
            window.poll_events();

            const double now = window.time();
            const float frame_time = static_cast<float>(now - last_time);
            last_time = now;

            // FBO pass first, at the size the Viewport panel reported last
            // frame; the UI then displays the resulting texture.
            scene.render(ui.viewport_width(), ui.viewport_height(), now);

            ui.begin_frame();
            ui.draw(scene.texture(), frame_time);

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

        if (nse::app::Window::gl_error_count() > 0) {
            std::fprintf(stderr, "%d GL error(s) reported during the run\n",
                         nse::app::Window::gl_error_count());
            return 1;
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "fatal: %s\n", e.what());
        return 1;
    }
    return 0;
}
