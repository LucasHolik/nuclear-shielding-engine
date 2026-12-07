#pragma once

#include "heatmap_view.hpp"
#include "track_view.hpp"
#include "viewport_guides.hpp"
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

  // The fade and visibility, as UNIFORMS/draw decisions. Changing either
  // rebuilds and re-uploads nothing.
  void set_track_fade(const TrackFadeUniform &fade) { fade_ = fade; }
  void set_track_visible(bool visible) { track_visible_ = visible; }

  // Replace the heatmap slice's TWO STREAMS (Phase 9 G6f-D1, F-D2). They are
  // two buffers rather than one interleaved array because they move for
  // different reasons: the positions with the plane, the cell grid and the
  // render mapping, the scalars with the values and the scale. Each is
  // uploaded only when its own key moved, and the two upload counters below
  // are how the cases assert that rather than argue it.
  //
  // THE ONLY TEXTURE IN THIS PASS IS THE COLOUR TABLE. The scalars are VERTEX
  // ATTRIBUTES, because a `shown_cols` x `shown_rows` texture would exceed
  // `GL_MAX_TEXTURE_SIZE` on a 1 x 65,536 plane - a failure exactly where the
  // display budget has just done its job (F-R3).
  bool set_heatmap_positions(const HeatmapPositions &positions);
  bool set_heatmap_scalars(const HeatmapScalars &scalars);

  // Visibility and opacity are a DRAW DECISION and a UNIFORM (F-D3): changing
  // either rebuilds and re-uploads nothing.
  void set_heatmap_display(bool visible, float opacity)
  {
    heatmap_visible_ = visible;
    heatmap_opacity_ = opacity;
  }

  // Replace the optional 3D viewport guide lines (source marker, selected
  // voxel, mesh bounding box, XYZ axes triad). Unchanged guide buffers are not
  // re-uploaded, and guide vertices are excluded from track/heatmap counts.
  bool set_guides(const ViewportGuides &guides);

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
  // And the third picture's own message, for the same reason the second has
  // one: a slice this machine's graphics interface cannot express must not
  // blank the shields or the tracks.
  const std::string &heatmap_message() const { return heatmap_message_; }
  // Bounded windowed smoke instrument, never used by headless Catch cases.
  std::vector<unsigned char> read_pixels() const;
  std::size_t uploads() const { return uploads_; }
  std::size_t track_uploads() const { return track_uploads_; }
  std::size_t heatmap_position_uploads() const
  {
    return heatmap_position_uploads_;
  }
  std::size_t heatmap_scalar_uploads() const { return heatmap_scalar_uploads_; }

  // Vertices submitted by the last render(), not the uploaded buffer sizes.
  // Reset before every render, including early refusals. Hidden overlays and
  // mismatched streams submit nothing. Uploads alone do not change these
  // counts.
  GLsizei drawn_track_vertices() const { return drawn_track_vertices_; }
  GLsizei drawn_heatmap_vertices() const { return drawn_heatmap_vertices_; }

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
  GLuint guide_vao_ = 0;
  GLuint guide_vbo_ = 0;
  GLuint heatmap_vao_ = 0;
  GLuint heatmap_position_vbo_ = 0;
  GLuint heatmap_scalar_vbo_ = 0;
  // The 256-entry colour table, uploaded ONCE from `heatmap_color_table()` and
  // sampled by the fragment shader. One table, shared with the legend, which is
  // what keeps the picture and its key from being two agreeing copies (E-D4).
  GLuint heatmap_ramp_tex_ = 0;
  int width_ = 0;
  int height_ = 0;
  GLsizei drawn_track_vertices_ = 0;
  GLsizei drawn_heatmap_vertices_ = 0;
  GLsizei line_vertex_count_ = 0;
  GLsizei track_vertex_count_ = 0;
  GLsizei guide_vertex_count_ = 0;
  // COUNTED SEPARATELY, and the pass draws only when they AGREE: the two
  // streams are uploaded independently, so a refused position buffer must clear
  // the picture rather than let a stale scalar count decide how much to draw.
  GLsizei heatmap_position_count_ = 0;
  GLsizei heatmap_scalar_count_ = 0;
  GraphicsLimits limits_;
  bool geometry_valid_ = true;
  bool guide_valid_ = true;
  std::vector<ViewportGuideLine> guide_lines_;
  std::string message_;
  std::string track_message_;
  std::string heatmap_message_;
  std::size_t uploads_ = 0;
  std::size_t track_uploads_ = 0;
  std::size_t heatmap_position_uploads_ = 0;
  std::size_t heatmap_scalar_uploads_ = 0;
  bool track_visible_ = true;
  bool heatmap_visible_ = true;
  float heatmap_opacity_ = 0.75f;
  TrackFadeUniform fade_;
  Shader shader_;
  Shader track_shader_;
  Shader guide_shader_;
  Shader heatmap_shader_;
};

} // namespace nse::app
