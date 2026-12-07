#include "render/scene_view.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace nse::app
{
namespace
{
const char *kVertexSrc = R"glsl(
#version 330 core
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_color;
uniform mat4 u_mvp;
out vec3 v_color;
void main() {
    v_color = a_color;
    gl_Position = u_mvp * vec4(a_pos, 1.0);
}
)glsl";
const char *kFragmentSrc = R"glsl(
#version 330 core
in vec3 v_color;
out vec4 frag_color;
void main() { frag_color = vec4(v_color, 1.0); }
)glsl";
// The track pass (Phase 9 G6d-D4). Flat GL_LINES: both ends of a segment carry
// the segment's own intensity and the ordinal of the track it belongs to, so
// the fade and the intensity ramp are UNIFORMS over a buffer that never moves.
//
// THE RAMP'S FLOOR IS NOT ZERO. A segment at the transport cutoff is still a
// path the particle took, and a picture that faded it to the background would
// be saying the track ended earlier than it did.
const char *kTrackVertexSrc = R"glsl(
#version 330 core
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_color;
layout(location = 2) in float a_intensity;
layout(location = 3) in float a_track;
uniform mat4 u_mvp;
uniform float u_fade;     // 0 off, 1 on
uniform float u_head;     // where the sweep is, in track ordinals
uniform float u_ordinals; // how many there are, for the wrap
uniform float u_span;     // how many ordinals behind the head stay lit
out vec4 v_color;
void main() {
    float alpha = 1.0;
    if(u_fade > 0.5 && u_span > 0.0 && u_ordinals > 0.0) {
        float age = u_head - a_track;
        if(age < 0.0) age += u_ordinals;
        alpha = clamp(1.0 - age / u_span, 0.15, 1.0);
    }
    v_color = vec4(a_color * mix(0.3, 1.0, clamp(a_intensity, 0.0, 1.0)), alpha);
    gl_Position = u_mvp * vec4(a_pos, 1.0);
}
)glsl";
const char *kTrackFragmentSrc = R"glsl(
#version 330 core
in vec4 v_color;
out vec4 frag_color;
void main() { frag_color = v_color; }
)glsl";
const char *kGuideVertexSrc = R"glsl(
#version 330 core
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec4 a_color;
uniform mat4 u_mvp;
out vec4 v_color;
void main() {
    v_color = a_color;
    gl_Position = u_mvp * vec4(a_pos, 1.0);
}
)glsl";
const char *kGuideFragmentSrc = R"glsl(
#version 330 core
in vec4 v_color;
out vec4 frag_color;
void main() { frag_color = v_color; }
)glsl";
// The heatmap pass (Phase 9 G6f-D1). Two streams into one VAO: the cell corners
// in render units, and the normalised ramp position plus which of the three
// sample kinds it is.
//
// THE SHADER DERIVES NOTHING (E-D3). It looks a POSITION up in the table the
// legend reads, and it does it by the SAME rule `heatmap_color()` uses - the
// NEAREST entry, `lround(position * 255)` - so a swatch beside the picture is
// the colour the picture draws and not a colour next to it. Normalisation,
// linear-versus-log and the range all happened in the core, which is what makes
// a scale change a buffer rebuild rather than a second copy of the one rule
// the legend and the picture must agree about.
//
// THE TWO OFF-RAMP COLOURS ARE UNIFORMS, NOT POSITIONS. "No value" and "under
// range" are not points on the ramp, and a sentinel position would be two
// meanings in one float.
const char *kHeatmapVertexSrc = R"glsl(
#version 330 core
layout(location = 0) in vec3 a_pos;
layout(location = 1) in float a_position;
layout(location = 2) in float a_kind;
uniform mat4 u_mvp;
out float v_position;
out float v_kind;
void main() {
    v_position = a_position;
    v_kind = a_kind;
    gl_Position = u_mvp * vec4(a_pos, 1.0);
}
)glsl";
const char *kHeatmapFragmentSrc = R"glsl(
#version 330 core
in float v_position;
in float v_kind;
uniform sampler2D u_ramp;
uniform float u_entries;
uniform vec3 u_no_value;
uniform vec3 u_under_range;
uniform float u_opacity;
out vec4 frag_color;
void main() {
    float entry = floor(clamp(v_position, 0.0, 1.0) * (u_entries - 1.0) + 0.5);
    vec3 color = texture(u_ramp, vec2((entry + 0.5) / u_entries, 0.5)).rgb;
    if(v_kind > 1.5) color = u_under_range;
    else if(v_kind > 0.5) color = u_no_value;
    frag_color = vec4(color, u_opacity);
}
)glsl";
constexpr int kCircleSegments = 64;
constexpr int kVerticalLines = 8;

// Would this many floats survive the two GL size conversions? The rule
// `set_cylinders` already keeps, lifted out so both buffers state it once.
bool representable_buffer(std::size_t vertices, std::size_t floats)
{
  return vertices <=
             static_cast<std::size_t>(std::numeric_limits<GLsizei>::max()) &&
         floats <=
             static_cast<std::size_t>(std::numeric_limits<GLsizeiptr>::max()) /
                 sizeof(float);
}

bool same_guide_line(const ViewportGuideLine &lhs, const ViewportGuideLine &rhs)
{
  return lhs.a == rhs.a && lhs.b == rhs.b && lhs.color == rhs.color;
}

bool append_guide_line(std::vector<float> &out, const ViewportGuideLine &line)
{
  for(float v : line.a)
    if(!std::isfinite(v))
      return false;
  for(float v : line.b)
    if(!std::isfinite(v))
      return false;
  for(float v : line.color)
    if(!std::isfinite(v))
      return false;
  out.insert(out.end(), line.a.begin(), line.a.end());
  out.insert(out.end(), line.color.begin(), line.color.end());
  out.insert(out.end(), line.b.begin(), line.b.end());
  out.insert(out.end(), line.color.begin(), line.color.end());
  return true;
}

bool append_cylinder(std::vector<float> &out, const SceneCylinder &spec,
                     const RenderMapping &mapping)
{
  if(!std::isfinite(spec.radius) || !std::isfinite(spec.half_height) ||
     spec.radius <= 0 || spec.half_height <= 0)
    return false;
  for(float colour : spec.color)
    if(!std::isfinite(colour))
      return false;
  const auto push = [&](double angle, double z) {
    const auto p = render_position(
        {spec.radius * std::cos(angle), spec.radius * std::sin(angle), z},
        mapping);
    if(!p)
      return false;
    out.insert(out.end(), p->begin(), p->end());
    out.insert(out.end(), spec.color.begin(), spec.color.end());
    return true;
  };
  for(int rim = 0; rim < 2; ++rim)
  {
    const double z = rim == 0 ? -spec.half_height : spec.half_height;
    for(int i = 0; i < kCircleSegments; ++i)
      if(!push(2.0 * std::numbers::pi * i / kCircleSegments, z) ||
         !push(2.0 * std::numbers::pi * (i + 1) / kCircleSegments, z))
        return false;
  }
  for(int i = 0; i < kVerticalLines; ++i)
  {
    const double a = 2.0 * std::numbers::pi * i / kVerticalLines;
    if(!push(a, -spec.half_height) || !push(a, spec.half_height))
      return false;
  }
  return true;
}
} // namespace

SceneView::SceneView()
    : shader_(kVertexSrc, kFragmentSrc),
      track_shader_(kTrackVertexSrc, kTrackFragmentSrc),
      guide_shader_(kGuideVertexSrc, kGuideFragmentSrc),
      heatmap_shader_(kHeatmapVertexSrc, kHeatmapFragmentSrc)
{
  GLint texture = 0, renderbuffer = 0, viewport[2]{};
  glGetIntegerv(GL_MAX_TEXTURE_SIZE, &texture);
  glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &renderbuffer);
  glGetIntegerv(GL_MAX_VIEWPORT_DIMS, viewport);
  limits_ = {std::min({texture, renderbuffer, viewport[0]}),
             std::min({texture, renderbuffer, viewport[1]})};
  glGenVertexArrays(1, &vao_);
  glGenBuffers(1, &vbo_);
  glBindVertexArray(vao_);
  glBindBuffer(GL_ARRAY_BUFFER, vbo_);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                        reinterpret_cast<void *>(0));
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                        reinterpret_cast<void *>(3 * sizeof(float)));
  glEnableVertexAttribArray(1);
  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  // The track buffer's own VAO: a different vertex layout (position, colour,
  // intensity, ordinal) over the same FBO, the same depth buffer and the same
  // MVP, which is why it lives in this object rather than in a second one that
  // would need the framebuffer handed out (D-R5).
  glGenVertexArrays(1, &track_vao_);
  glGenBuffers(1, &track_vbo_);
  glBindVertexArray(track_vao_);
  glBindBuffer(GL_ARRAY_BUFFER, track_vbo_);
  constexpr GLsizei stride = static_cast<GLsizei>(sizeof(TrackSegmentVertex));
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride,
                        reinterpret_cast<void *>(0));
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride,
                        reinterpret_cast<void *>(3 * sizeof(float)));
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, stride,
                        reinterpret_cast<void *>(6 * sizeof(float)));
  glEnableVertexAttribArray(2);
  glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, stride,
                        reinterpret_cast<void *>(7 * sizeof(float)));
  glEnableVertexAttribArray(3);
  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glGenVertexArrays(1, &guide_vao_);
  glGenBuffers(1, &guide_vbo_);
  glBindVertexArray(guide_vao_);
  glBindBuffer(GL_ARRAY_BUFFER, guide_vbo_);
  constexpr GLsizei guide_stride = static_cast<GLsizei>(7 * sizeof(float));
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, guide_stride,
                        reinterpret_cast<void *>(0));
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, guide_stride,
                        reinterpret_cast<void *>(3 * sizeof(float)));
  glEnableVertexAttribArray(1);
  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  // The heatmap's VAO draws from TWO buffers (Phase 9 F-D2):
  // `glVertexAttribPointer` captures whichever array buffer is bound when it is
  // called, so attribute 0 comes from the position stream and attributes 1 and
  // 2 from the scalar stream - which is what lets either be re-uploaded on its
  // own without touching the other.
  glGenVertexArrays(1, &heatmap_vao_);
  glGenBuffers(1, &heatmap_position_vbo_);
  glGenBuffers(1, &heatmap_scalar_vbo_);
  glBindVertexArray(heatmap_vao_);
  glBindBuffer(GL_ARRAY_BUFFER, heatmap_position_vbo_);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float),
                        reinterpret_cast<void *>(0));
  glEnableVertexAttribArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, heatmap_scalar_vbo_);
  constexpr GLsizei scalar_stride =
      static_cast<GLsizei>(sizeof(HeatmapScalarVertex));
  glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, scalar_stride,
                        reinterpret_cast<void *>(0));
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, scalar_stride,
                        reinterpret_cast<void *>(sizeof(float)));
  glEnableVertexAttribArray(2);
  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  // THE COLOUR TABLE, UPLOADED ONCE, and it is the core's own table rather than
  // a copy of it: a second table is the defect E-D4 names, not a feature.
  {
    const auto table = heatmap_color_table();
    glGenTextures(1, &heatmap_ramp_tex_);
    glBindTexture(GL_TEXTURE_2D, heatmap_ramp_tex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB32F,
                 static_cast<GLsizei>(table.size()), 1, 0, GL_RGB, GL_FLOAT,
                 table.data());
    // NEAREST, because the core's own lookup is nearest (heatmap_view.hpp says
    // why): a legend swatch must be the colour the picture uses.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
  }
  glGenFramebuffers(1, &fbo_);
  glGenTextures(1, &color_tex_);
  glGenRenderbuffers(1, &depth_rbo_);
  resize(1, 1);
}

SceneView::~SceneView()
{
  glDeleteRenderbuffers(1, &depth_rbo_);
  glDeleteTextures(1, &color_tex_);
  glDeleteFramebuffers(1, &fbo_);
  glDeleteBuffers(1, &vbo_);
  glDeleteVertexArrays(1, &vao_);
  glDeleteBuffers(1, &track_vbo_);
  glDeleteVertexArrays(1, &track_vao_);
  glDeleteBuffers(1, &guide_vbo_);
  glDeleteVertexArrays(1, &guide_vao_);
  glDeleteBuffers(1, &heatmap_position_vbo_);
  glDeleteBuffers(1, &heatmap_scalar_vbo_);
  glDeleteVertexArrays(1, &heatmap_vao_);
  glDeleteTextures(1, &heatmap_ramp_tex_);
}

bool SceneView::set_cylinders(const std::vector<CylinderSpec> &specs,
                              const RenderMapping &mapping)
{
  std::vector<float> vertices;
  geometry_valid_ = true;
  for(const auto &spec : specs)
    if(!append_cylinder(vertices, spec, mapping))
    {
      geometry_valid_ = false;
      break;
    }
  if(!representable_buffer(vertices.size() / 6, vertices.size()))
    geometry_valid_ = false;
  // Refuse the entire buffer, never show the representable subset as a shield.
  if(!geometry_valid_)
    vertices.clear();
  line_vertex_count_ = static_cast<GLsizei>(vertices.size() / 6);
  glBindBuffer(GL_ARRAY_BUFFER, vbo_);
  glBufferData(GL_ARRAY_BUFFER,
               static_cast<GLsizeiptr>(vertices.size() * sizeof(float)),
               vertices.data(), GL_STATIC_DRAW);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  ++uploads_;
  return geometry_valid_;
}

bool SceneView::set_track_segments(const TrackSegments &segments)
{
  track_message_ = segments.message;
  // The core has already refused a buffer holding a vertex it could not map,
  // and cleared it whole; this is the SAME rule applied to the two GL size
  // conversions, which the core cannot see (D-D4).
  const bool ok =
      segments.valid && representable_buffer(segments.vertices.size(),
                                             segments.vertices.size() * 8);
  if(!ok && track_message_.empty())
    track_message_ = "Track picture unavailable: the segment buffer is larger "
                     "than this machine's graphics interface can express. The "
                     "whole picture is cleared rather than drawn in part.";
  const std::size_t count = ok ? segments.vertices.size() : 0;
  track_vertex_count_ = static_cast<GLsizei>(count);
  glBindBuffer(GL_ARRAY_BUFFER, track_vbo_);
  glBufferData(GL_ARRAY_BUFFER,
               static_cast<GLsizeiptr>(count * sizeof(TrackSegmentVertex)),
               count > 0 ? segments.vertices.data() : nullptr, GL_STATIC_DRAW);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  ++track_uploads_;
  return ok;
}

bool SceneView::set_guides(const ViewportGuides &guides)
{
  if(guide_valid_ && guides.lines.size() == guide_lines_.size() &&
     std::equal(guides.lines.begin(), guides.lines.end(), guide_lines_.begin(),
                same_guide_line))
    return true;

  constexpr std::size_t kFloatsPerLine = 14;
  const std::size_t max_lines =
      std::numeric_limits<std::size_t>::max() / kFloatsPerLine;
  bool ok = guides.lines.size() <= max_lines &&
            representable_buffer(guides.lines.size() * 2,
                                 guides.lines.size() * kFloatsPerLine);
  std::vector<float> vertices;
  if(ok)
  {
    vertices.reserve(guides.lines.size() * kFloatsPerLine);
    for(const auto &line : guides.lines)
    {
      if(!append_guide_line(vertices, line))
      {
        ok = false;
        vertices.clear();
        break;
      }
    }
  }
  if(!ok)
  {
    guide_vertex_count_ = 0;
    guide_lines_.clear();
    guide_valid_ = false;
    glBindBuffer(GL_ARRAY_BUFFER, guide_vbo_);
    glBufferData(GL_ARRAY_BUFFER, 0, nullptr, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return false;
  }

  guide_vertex_count_ = static_cast<GLsizei>(vertices.size() / 7);
  guide_lines_ = guides.lines;
  guide_valid_ = true;
  glBindBuffer(GL_ARRAY_BUFFER, guide_vbo_);
  glBufferData(GL_ARRAY_BUFFER,
               static_cast<GLsizeiptr>(vertices.size() * sizeof(float)),
               vertices.empty() ? nullptr : vertices.data(), GL_STATIC_DRAW);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  return true;
}

bool SceneView::set_heatmap_positions(const HeatmapPositions &positions)
{
  heatmap_message_ = positions.message;
  // The same two GL size conversions the other two buffers state, and the same
  // rule: refuse the WHOLE buffer, never the representable prefix.
  const bool ok =
      positions.valid && representable_buffer(positions.vertices.size(),
                                              positions.vertices.size() * 3);
  if(!ok && heatmap_message_.empty())
    heatmap_message_ =
        "Heatmap unavailable: the slice's vertex buffer is larger than this "
        "machine's graphics interface can express. The whole picture is "
        "cleared rather than drawn in part.";
  const std::size_t count = ok ? positions.vertices.size() : 0;
  heatmap_position_count_ = static_cast<GLsizei>(count);
  glBindBuffer(GL_ARRAY_BUFFER, heatmap_position_vbo_);
  glBufferData(GL_ARRAY_BUFFER,
               static_cast<GLsizeiptr>(count * 3 * sizeof(float)),
               count > 0 ? positions.vertices.data() : nullptr, GL_STATIC_DRAW);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  ++heatmap_position_uploads_;
  return ok;
}

bool SceneView::set_heatmap_scalars(const HeatmapScalars &scalars)
{
  // THE SCALARS DO NOT OWN THE MESSAGE. A refusal a user needs to read is a
  // refusal about GEOMETRY - a corner that cannot be mapped, a buffer too large
  // - and the position stream is where both of those arise; a scalar stream
  // that could not be expressed would be the same failure one buffer over, so
  // it only SETS the message when it has one of its own to set.
  const bool ok =
      scalars.valid && representable_buffer(scalars.vertices.size(),
                                            scalars.vertices.size() * 2);
  if(!ok && !scalars.message.empty())
    heatmap_message_ = scalars.message;
  else if(!ok)
    heatmap_message_ =
        "Heatmap unavailable: the slice's value buffer is larger than this "
        "machine's graphics interface can express. The whole picture is "
        "cleared rather than drawn in part.";
  const std::size_t count = ok ? scalars.vertices.size() : 0;
  heatmap_scalar_count_ = static_cast<GLsizei>(count);
  glBindBuffer(GL_ARRAY_BUFFER, heatmap_scalar_vbo_);
  glBufferData(GL_ARRAY_BUFFER,
               static_cast<GLsizeiptr>(count * sizeof(HeatmapScalarVertex)),
               count > 0 ? scalars.vertices.data() : nullptr, GL_STATIC_DRAW);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  ++heatmap_scalar_uploads_;
  return ok;
}

void SceneView::resize(int width, int height)
{
  glBindTexture(GL_TEXTURE_2D, color_tex_);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA,
               GL_UNSIGNED_BYTE, nullptr);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glBindTexture(GL_TEXTURE_2D, 0);
  glBindRenderbuffer(GL_RENDERBUFFER, depth_rbo_);
  glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
  glBindRenderbuffer(GL_RENDERBUFFER, 0);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                         color_tex_, 0);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                            GL_RENDERBUFFER, depth_rbo_);
  if(glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
  {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    throw std::runtime_error("scene FBO incomplete");
  }
  width_ = width;
  height_ = height;
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

bool SceneView::render(ViewportTarget target, const CameraFrame &frame)
{
  drawn_track_vertices_ = 0;
  drawn_heatmap_vertices_ = 0;
  message_.clear();
  if(!target.valid || target.width < 1 || target.height < 1 ||
     target.width > limits_.width || target.height > limits_.height)
  {
    message_ = "Viewport unavailable: target exceeds the graphics limits.";
    return false;
  }
  if(target.width != width_ || target.height != height_)
    resize(target.width, target.height);
  // PRESERVE ALL STATE TOUCHED HERE before ImGui submits its draw commands -
  // and since G6f that list is complete rather than nearly complete (F-R4,
  // F-D4). The track pass set `glBlendFunc` and left it, which G6d's review
  // recorded as safe only because ImGui's backend sets its own each frame and
  // it happens to be the same function; the heatmap pass adds a depth write
  // mask and a texture binding with the same hole in the same list. So the hole
  // is closed by the part that would have widened it, and the rule is now
  // simply: everything this function touches, it puts back.
  GLint framebuffer = 0, viewport[4]{}, program = 0, vao = 0;
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
  glGetIntegerv(GL_VIEWPORT, viewport);
  glGetIntegerv(GL_CURRENT_PROGRAM, &program);
  glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
  const GLboolean depth = glIsEnabled(GL_DEPTH_TEST);
  const GLboolean blend = glIsEnabled(GL_BLEND);
  const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
  GLboolean depth_mask = GL_TRUE;
  glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_mask);
  GLint blend_src_rgb = GL_ONE, blend_dst_rgb = GL_ZERO;
  GLint blend_src_alpha = GL_ONE, blend_dst_alpha = GL_ZERO;
  glGetIntegerv(GL_BLEND_SRC_RGB, &blend_src_rgb);
  glGetIntegerv(GL_BLEND_DST_RGB, &blend_dst_rgb);
  glGetIntegerv(GL_BLEND_SRC_ALPHA, &blend_src_alpha);
  glGetIntegerv(GL_BLEND_DST_ALPHA, &blend_dst_alpha);
  // The texture binding is a property OF A UNIT, so the unit is saved first and
  // unit 0's binding read after selecting it - reading it under whichever unit
  // happened to be active and restoring it under another is how a save like
  // this quietly puts the wrong thing back.
  GLint active_texture = GL_TEXTURE0, texture_2d = 0;
  glGetIntegerv(GL_ACTIVE_TEXTURE, &active_texture);
  glActiveTexture(GL_TEXTURE0);
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture_2d);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
  glViewport(0, 0, width_, height_);
  glDisable(GL_SCISSOR_TEST);
  glDisable(GL_BLEND);
  glEnable(GL_DEPTH_TEST);
  glDepthMask(GL_TRUE);
  glClearColor(0.10f, 0.11f, 0.13f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  if(!frame.valid || !geometry_valid_)
    message_ =
        "Viewport unavailable: camera or full geometry cannot be represented.";
  else
  {
    if(line_vertex_count_ > 0)
    {
      shader_.use();
      shader_.set_mat4("u_mvp", frame.mvp.data());
      glBindVertexArray(vao_);
      glDrawArrays(GL_LINES, 0, line_vertex_count_);
    }
    // THE TRACK PASS NEEDS BLENDING, which the wireframe pass above
    // deliberately does not have. It is enabled here and put back with
    // everything else below, so ImGui still draws into the state it expects.
    if(track_visible_ && track_vertex_count_ > 0)
    {
      glEnable(GL_BLEND);
      glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
      track_shader_.use();
      track_shader_.set_mat4("u_mvp", frame.mvp.data());
      track_shader_.set_float("u_fade", fade_.active ? 1.0f : 0.0f);
      track_shader_.set_float("u_head", fade_.head);
      track_shader_.set_float("u_ordinals", fade_.ordinals);
      track_shader_.set_float("u_span", fade_.span);
      glBindVertexArray(track_vao_);
      glDrawArrays(GL_LINES, 0, track_vertex_count_);
      drawn_track_vertices_ = track_vertex_count_;
      glDisable(GL_BLEND);
    }
    if(guide_vertex_count_ > 0)
    {
      glEnable(GL_BLEND);
      glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
      guide_shader_.use();
      guide_shader_.set_mat4("u_mvp", frame.mvp.data());
      glBindVertexArray(guide_vao_);
      glDrawArrays(GL_LINES, 0, guide_vertex_count_);
      glDisable(GL_BLEND);
    }
    // THE SLICE IS DRAWN LAST, WITH DEPTH WRITES OFF (Phase 9 F-D4). Shells,
    // then tracks, then this: it is order-independent because there is exactly
    // ONE transparent surface and its cells are coplanar. A second would need
    // sorting, and this rule would then have to be REWRITTEN rather than
    // extended - which is why it is stated as a property and not as a list.
    //
    // THE TWO COUNTS MUST AGREE. The streams are uploaded independently, so a
    // refused position buffer leaves a stale scalar count beside it; drawing
    // the smaller of the two would be the representable-prefix picture every
    // buffer in this file refuses.
    if(heatmap_visible_ && heatmap_position_count_ > 0 &&
       heatmap_position_count_ == heatmap_scalar_count_)
    {
      glEnable(GL_BLEND);
      glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
      glDepthMask(GL_FALSE);
      heatmap_shader_.use();
      heatmap_shader_.set_mat4("u_mvp", frame.mvp.data());
      heatmap_shader_.set_int("u_ramp", 0);
      heatmap_shader_.set_float(
          "u_entries", static_cast<float>(heatmap_color_table().size()));
      const auto no_value = heatmap_no_value_color();
      const auto under_range = heatmap_under_range_color();
      heatmap_shader_.set_vec3("u_no_value", no_value.data());
      heatmap_shader_.set_vec3("u_under_range", under_range.data());
      heatmap_shader_.set_float("u_opacity", heatmap_opacity_);
      glActiveTexture(GL_TEXTURE0);
      glBindTexture(GL_TEXTURE_2D, heatmap_ramp_tex_);
      glBindVertexArray(heatmap_vao_);
      glDrawArrays(GL_TRIANGLES, 0, heatmap_position_count_);
      drawn_heatmap_vertices_ = heatmap_position_count_;
      glDepthMask(GL_TRUE);
      glDisable(GL_BLEND);
    }
  }
  glBindVertexArray(static_cast<GLuint>(vao));
  glUseProgram(static_cast<GLuint>(program));
  glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture_2d));
  glActiveTexture(static_cast<GLenum>(active_texture));
  glDepthMask(depth_mask);
  glBlendFuncSeparate(static_cast<GLenum>(blend_src_rgb),
                      static_cast<GLenum>(blend_dst_rgb),
                      static_cast<GLenum>(blend_src_alpha),
                      static_cast<GLenum>(blend_dst_alpha));
  if(!depth)
    glDisable(GL_DEPTH_TEST);
  if(blend)
    glEnable(GL_BLEND);
  if(scissor)
    glEnable(GL_SCISSOR_TEST);
  glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(framebuffer));
  glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
  return message_.empty();
}

std::vector<unsigned char> SceneView::read_pixels() const
{
  std::vector<unsigned char> pixels(static_cast<std::size_t>(width_) *
                                    static_cast<std::size_t>(height_) * 4);
  GLint previous = 0;
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previous);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
  glReadPixels(0, 0, width_, height_, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
  glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previous));
  return pixels;
}
} // namespace nse::app
