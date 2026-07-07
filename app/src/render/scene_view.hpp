#pragma once

#include <glad/gl.h>

#include "render/shader.hpp"

namespace nse::app {

// Our own 3D scene renderer. Draws into an FBO whose colour texture the
// UI displays in the Viewport panel — the same pattern the Phase 5/9
// interactive container view will use; this module grows, it is not a
// throwaway. Phase 1 content: a spinning triangle.
class SceneView {
public:
    SceneView();
    ~SceneView();

    SceneView(const SceneView&) = delete;
    SceneView& operator=(const SceneView&) = delete;

    // Renders the scene at the given pixel size (re-allocating the FBO
    // attachments on resize) with a time-based model rotation.
    void render(int width, int height, double time_seconds);

    GLuint texture() const { return color_tex_; }

private:
    void resize(int width, int height);

    GLuint fbo_ = 0;
    GLuint color_tex_ = 0;
    GLuint depth_rbo_ = 0;
    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    int width_ = 0;
    int height_ = 0;
    Shader shader_;
};

} // namespace nse::app
