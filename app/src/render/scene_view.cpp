#include "render/scene_view.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace nse::app
{

namespace
{

// Tiny local mat4 helpers (column-major, OpenGL convention). Deliberately
// NOT a math library: the engine's own vector/matrix types arrive on the
// engine side in a later phase, and the renderer must not seed a second
// math ecosystem.
struct Mat4
{
  float m[16]; // column-major: m[col * 4 + row]
};

Mat4 mat4_multiply(const Mat4 &a, const Mat4 &b)
{
  Mat4 r{};
  for(int col = 0; col < 4; ++col)
  {
    for(int row = 0; row < 4; ++row)
    {
      float sum = 0.0f;
      for(int k = 0; k < 4; ++k)
      {
        sum += a.m[k * 4 + row] * b.m[col * 4 + k];
      }
      r.m[col * 4 + row] = sum;
    }
  }
  return r;
}

Mat4 mat4_rotate_y(float radians)
{
  const float c = std::cos(radians);
  const float s = std::sin(radians);
  Mat4 r{};
  r.m[0] = c;
  r.m[2] = -s;
  r.m[5] = 1.0f;
  r.m[8] = s;
  r.m[10] = c;
  r.m[15] = 1.0f;
  return r;
}

Mat4 mat4_rotate_x(float radians)
{
  const float c = std::cos(radians);
  const float s = std::sin(radians);
  Mat4 r{};
  r.m[0] = 1.0f;
  r.m[5] = c;
  r.m[6] = s;
  r.m[9] = -s;
  r.m[10] = c;
  r.m[15] = 1.0f;
  return r;
}

Mat4 mat4_translate_z(float z)
{
  Mat4 r{};
  r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
  r.m[14] = z;
  return r;
}

Mat4 mat4_perspective(float fovy_radians, float aspect, float z_near,
                      float z_far)
{
  const float f = 1.0f / std::tan(fovy_radians / 2.0f);
  Mat4 r{};
  r.m[0] = f / aspect;
  r.m[5] = f;
  r.m[10] = (z_far + z_near) / (z_near - z_far);
  r.m[11] = -1.0f;
  r.m[14] = 2.0f * z_far * z_near / (z_near - z_far);
  return r;
}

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
void main() {
    frag_color = vec4(v_color, 1.0);
}
)glsl";

constexpr float kPi = 3.14159265f;
constexpr float kTwoPi = 2.0f * kPi;

// The scene is drawn in engine coordinates: z is the cylinder axis. The
// view tips the cask toward the camera so the nesting reads at a glance.
constexpr float kTiltRadians = 0.45f;
constexpr int kCircleSegments = 64;
constexpr int kVerticalLines = 8;

void push_vertex(std::vector<float> &out, float x, float y, float z,
                 const std::array<float, 3> &color)
{
  out.push_back(x);
  out.push_back(y);
  out.push_back(z);
  out.push_back(color[0]);
  out.push_back(color[1]);
  out.push_back(color[2]);
}

// Wireframe for one upright cylinder: two rim circles plus a cage of
// vertical lines, all as GL_LINES segments.
void append_cylinder(std::vector<float> &out,
                     const SceneView::CylinderSpec &spec)
{
  for(int rim = 0; rim < 2; ++rim)
  {
    const float z = rim == 0 ? -spec.half_height : spec.half_height;
    for(int i = 0; i < kCircleSegments; ++i)
    {
      const float a0 = kTwoPi * static_cast<float>(i) / kCircleSegments;
      const float a1 = kTwoPi * static_cast<float>(i + 1) / kCircleSegments;
      push_vertex(out, spec.radius * std::cos(a0), spec.radius * std::sin(a0),
                  z, spec.color);
      push_vertex(out, spec.radius * std::cos(a1), spec.radius * std::sin(a1),
                  z, spec.color);
    }
  }
  for(int i = 0; i < kVerticalLines; ++i)
  {
    const float a = kTwoPi * static_cast<float>(i) / kVerticalLines;
    const float x = spec.radius * std::cos(a);
    const float y = spec.radius * std::sin(a);
    push_vertex(out, x, y, -spec.half_height, spec.color);
    push_vertex(out, x, y, spec.half_height, spec.color);
  }
}

} // namespace

SceneView::SceneView() : shader_(kVertexSrc, kFragmentSrc)
{
  glGenVertexArrays(1, &vao_);
  glGenBuffers(1, &vbo_);
  glBindVertexArray(vao_);
  glBindBuffer(GL_ARRAY_BUFFER, vbo_);
  // Interleaved position (xyz) + colour (rgb); data arrives via
  // set_cylinders.
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                        reinterpret_cast<void *>(0));
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                        reinterpret_cast<void *>(3 * sizeof(float)));
  glEnableVertexAttribArray(1);
  glBindVertexArray(0);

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

void SceneView::set_cylinders(const std::vector<CylinderSpec> &specs)
{
  std::vector<float> vertices;
  float bound = 1.0f;
  for(const CylinderSpec &spec : specs)
  {
    append_cylinder(vertices, spec);
    bound = std::max({bound, spec.radius, spec.half_height});
  }
  bounding_radius_ = bound;
  line_vertex_count_ = static_cast<GLsizei>(vertices.size() / 6);
  glBindBuffer(GL_ARRAY_BUFFER, vbo_);
  glBufferData(GL_ARRAY_BUFFER,
               static_cast<GLsizeiptr>(vertices.size() * sizeof(float)),
               vertices.data(), GL_STATIC_DRAW);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void SceneView::resize(int width, int height)
{
  width_ = width;
  height_ = height;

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
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void SceneView::render(int width, int height, double time_seconds)
{
  if(width < 1)
    width = 1;
  if(height < 1)
    height = 1;
  if(width != width_ || height != height_)
  {
    resize(width, height);
  }

  glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
  glViewport(0, 0, width_, height_);
  glClearColor(0.10f, 0.11f, 0.13f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  glEnable(GL_DEPTH_TEST);

  const float aspect = static_cast<float>(width_) / static_cast<float>(height_);
  // Spin slowly about the cask axis, tip toward the camera, and back off
  // far enough that the whole bounding radius fits the 45-degree frustum.
  const float distance = bounding_radius_ * 3.2f;
  // Stand the z-up cask upright in the y-up view, spin it about its own
  // axis, then tip it toward the camera.
  const Mat4 upright = mat4_rotate_x(-0.5f * kPi);
  const Mat4 spin = mat4_rotate_y(static_cast<float>(time_seconds) * 0.5f);
  const Mat4 model =
      mat4_multiply(mat4_rotate_x(kTiltRadians), mat4_multiply(spin, upright));
  const Mat4 view = mat4_translate_z(-distance);
  const Mat4 proj = mat4_perspective(45.0f * kPi / 180.0f, aspect,
                                     0.1f * distance, 10.0f * distance);
  const Mat4 mvp = mat4_multiply(proj, mat4_multiply(view, model));

  if(line_vertex_count_ > 0)
  {
    shader_.use();
    shader_.set_mat4("u_mvp", mvp.m);
    glBindVertexArray(vao_);
    glDrawArrays(GL_LINES, 0, line_vertex_count_);
    glBindVertexArray(0);
  }

  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

} // namespace nse::app
