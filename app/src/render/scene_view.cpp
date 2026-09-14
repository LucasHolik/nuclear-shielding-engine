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
constexpr int kCircleSegments = 64;
constexpr int kVerticalLines = 8;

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

SceneView::SceneView() : shader_(kVertexSrc, kFragmentSrc)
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
  if(vertices.size() / 6 >
         static_cast<std::size_t>(std::numeric_limits<GLsizei>::max()) ||
     vertices.size() >
         static_cast<std::size_t>(std::numeric_limits<GLsizeiptr>::max()) /
             sizeof(float))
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
  message_.clear();
  if(!target.valid || target.width < 1 || target.height < 1 ||
     target.width > limits_.width || target.height > limits_.height)
  {
    message_ = "Viewport unavailable: target exceeds the graphics limits.";
    return false;
  }
  if(target.width != width_ || target.height != height_)
    resize(target.width, target.height);
  // Preserve all state touched here before ImGui submits its draw commands.
  GLint framebuffer = 0, viewport[4]{}, program = 0, vao = 0;
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
  glGetIntegerv(GL_VIEWPORT, viewport);
  glGetIntegerv(GL_CURRENT_PROGRAM, &program);
  glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
  const GLboolean depth = glIsEnabled(GL_DEPTH_TEST);
  const GLboolean blend = glIsEnabled(GL_BLEND);
  const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
  glViewport(0, 0, width_, height_);
  glDisable(GL_SCISSOR_TEST);
  glDisable(GL_BLEND);
  glEnable(GL_DEPTH_TEST);
  glClearColor(0.10f, 0.11f, 0.13f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  if(!frame.valid || !geometry_valid_)
    message_ =
        "Viewport unavailable: camera or full geometry cannot be represented.";
  else if(line_vertex_count_ > 0)
  {
    shader_.use();
    shader_.set_mat4("u_mvp", frame.mvp.data());
    glBindVertexArray(vao_);
    glDrawArrays(GL_LINES, 0, line_vertex_count_);
  }
  glBindVertexArray(static_cast<GLuint>(vao));
  glUseProgram(static_cast<GLuint>(program));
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
