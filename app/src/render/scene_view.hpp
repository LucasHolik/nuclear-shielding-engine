#pragma once

#include <glad/gl.h>

#include "render/shader.hpp"

#include <array>
#include <vector>

namespace nse::app
{

// Our own 3D scene renderer. Draws into an FBO whose colour texture the
// UI displays in the Viewport panel. Phase 5 content: the storage-cask
// cells as wireframe cylinders (replacing the Phase 1 spinning triangle,
// which was explicitly seeded for this); Phase 9 adds interaction.
//
// The renderer stays model-agnostic: it draws whatever axis-aligned
// z-cylinders it is given, and the caller (main) maps the cask cells onto
// CylinderSpecs. Dimensions are in engine units (cm); the camera frames
// the bounding radius automatically.
class SceneView
{
public:
  struct CylinderSpec
  {
    float radius = 1.0f;      // cm
    float half_height = 1.0f; // cm, along z
    std::array<float, 3> color{1.0f, 1.0f, 1.0f};
  };

  SceneView();
  ~SceneView();

  SceneView(const SceneView &) = delete;
  SceneView &operator=(const SceneView &) = delete;

  // Replace the drawn geometry (uploads a fresh wireframe vertex buffer).
  void set_cylinders(const std::vector<CylinderSpec> &specs);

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
  GLsizei line_vertex_count_ = 0;
  float bounding_radius_ = 1.0f; // for camera framing
  Shader shader_;
};

} // namespace nse::app
