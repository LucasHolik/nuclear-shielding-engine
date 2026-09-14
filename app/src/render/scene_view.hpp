#pragma once

#include "viewport_input.hpp"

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
// z-cylinders it is given. The core checks conversion to CylinderSpecs.
// Dimensions arrive in cm and are normalised before upload. Camera policy
// belongs to the core; this object only consumes its completed frame.
class SceneView
{
public:
  using CylinderSpec = SceneCylinder;

  SceneView();
  ~SceneView();

  SceneView(const SceneView &) = delete;
  SceneView &operator=(const SceneView &) = delete;

  // Replace the drawn geometry (uploads a fresh wireframe vertex buffer).
  bool set_cylinders(const std::vector<CylinderSpec> &specs,
                     const RenderMapping &mapping);

  // Texture name stays stable, including storage resize after UI construction.
  // An invalid frame clears the picture. Hidden targets do no allocation.
  bool render(ViewportTarget target, const CameraFrame &frame);
  GraphicsLimits limits() const { return limits_; }
  const std::string &message() const { return message_; }
  // Bounded windowed smoke instrument, never used by headless Catch cases.
  std::vector<unsigned char> read_pixels() const;
  std::size_t uploads() const { return uploads_; }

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
  GraphicsLimits limits_;
  bool geometry_valid_ = true;
  std::string message_;
  std::size_t uploads_ = 0;
  Shader shader_;
};

} // namespace nse::app
