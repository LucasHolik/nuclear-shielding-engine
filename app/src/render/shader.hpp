#pragma once

#include <glad/gl.h>

namespace nse::app
{

// Minimal GLSL program: compile a vertex/fragment pair from source
// strings, with compile/link logs surfaced on failure.
class Shader
{
public:
  Shader(const char *vertex_src, const char *fragment_src);
  ~Shader();

  Shader(const Shader &) = delete;
  Shader &operator=(const Shader &) = delete;

  void use() const;

  // `m` is a column-major 4x4 matrix.
  void set_mat4(const char *name, const float *m) const;
  void set_float(const char *name, float value) const;
  void set_vec3(const char *name, const float *v) const;
  // A sampler's texture UNIT, which is what a sampler uniform holds.
  void set_int(const char *name, int value) const;

private:
  GLuint program_ = 0;
};

} // namespace nse::app
