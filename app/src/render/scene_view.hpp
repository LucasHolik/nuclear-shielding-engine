#pragma once

#include "track_view.hpp"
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

  // Replace the drawn TRACKS (Phase 9 G6d-D4). The buffer the core built is
  // uploaded whole, or - when the core refused it, or the GL size conversions
  // do - CLEARED whole and its message kept, exactly as `set_cylinders`
  // handles a shell it cannot represent.
  //
  // CALLED ONLY WHEN THE UPLOAD KEY MOVED (`app::TrackUploadKey`), which is
  // what keeps a progress-only callback, a camera gesture, a fade and an
  // intensity change off this function altogether - and `track_uploads()` is
  // how the cases assert that rather than argue it.
  bool set_track_segments(const TrackSegments &segments);

  // The fade, as UNIFORMS. Changing it rebuilds and re-uploads nothing.
  void set_track_fade(const TrackFadeUniform &fade) { fade_ = fade; }

  // Texture name stays stable, including storage resize after UI construction.
  // An invalid frame clears the picture. Hidden targets do no allocation.
  bool render(ViewportTarget target, const CameraFrame &frame);
  GraphicsLimits limits() const { return limits_; }
  const std::string &message() const { return message_; }
  // Why the track picture is not drawn, or empty. SEPARATE from `message()`
  // because they are separate pictures: a track buffer that could not be
  // represented must not blank the shields, and a shield that could not must
  // not be reported as a track failure.
  const std::string &track_message() const { return track_message_; }
  // Bounded windowed smoke instrument, never used by headless Catch cases.
  std::vector<unsigned char> read_pixels() const;
  std::size_t uploads() const { return uploads_; }
  std::size_t track_uploads() const { return track_uploads_; }

  GLuint texture() const { return color_tex_; }

private:
  void resize(int width, int height);

  GLuint fbo_ = 0;
  GLuint color_tex_ = 0;
  GLuint depth_rbo_ = 0;
  GLuint vao_ = 0;
  GLuint vbo_ = 0;
  GLuint track_vao_ = 0;
  GLuint track_vbo_ = 0;
  int width_ = 0;
  int height_ = 0;
  GLsizei line_vertex_count_ = 0;
  GLsizei track_vertex_count_ = 0;
  GraphicsLimits limits_;
  bool geometry_valid_ = true;
  std::string message_;
  std::string track_message_;
  std::size_t uploads_ = 0;
  std::size_t track_uploads_ = 0;
  TrackFadeUniform fade_;
  Shader shader_;
  Shader track_shader_;
};

} // namespace nse::app
