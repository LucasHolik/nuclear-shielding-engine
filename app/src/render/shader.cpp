#include "render/shader.hpp"

#include <stdexcept>
#include <string>

namespace nse::app
{

namespace
{

GLuint compile(GLenum type, const char *src)
{
  GLuint shader = glCreateShader(type);
  glShaderSource(shader, 1, &src, nullptr);
  glCompileShader(shader);

  GLint ok = GL_FALSE;
  glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
  if(!ok)
  {
    GLint log_len = 0;
    glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &log_len);
    std::string log(static_cast<size_t>(log_len), '\0');
    glGetShaderInfoLog(shader, log_len, nullptr, log.data());
    glDeleteShader(shader);
    throw std::runtime_error(
        std::string(type == GL_VERTEX_SHADER ? "vertex" : "fragment") +
        " shader compile failed:\n" + log);
  }
  return shader;
}

} // namespace

Shader::Shader(const char *vertex_src, const char *fragment_src)
{
  GLuint vs = compile(GL_VERTEX_SHADER, vertex_src);
  GLuint fs = 0;
  try
  {
    fs = compile(GL_FRAGMENT_SHADER, fragment_src);
  }
  catch(...)
  {
    glDeleteShader(vs);
    throw;
  }

  program_ = glCreateProgram();
  glAttachShader(program_, vs);
  glAttachShader(program_, fs);
  glLinkProgram(program_);
  glDeleteShader(vs);
  glDeleteShader(fs);

  GLint ok = GL_FALSE;
  glGetProgramiv(program_, GL_LINK_STATUS, &ok);
  if(!ok)
  {
    GLint log_len = 0;
    glGetProgramiv(program_, GL_INFO_LOG_LENGTH, &log_len);
    std::string log(static_cast<size_t>(log_len), '\0');
    glGetProgramInfoLog(program_, log_len, nullptr, log.data());
    glDeleteProgram(program_);
    program_ = 0;
    throw std::runtime_error("shader program link failed:\n" + log);
  }
}

Shader::~Shader()
{
  if(program_)
  {
    glDeleteProgram(program_);
  }
}

void Shader::use() const { glUseProgram(program_); }

void Shader::set_mat4(const char *name, const float *m) const
{
  glUniformMatrix4fv(glGetUniformLocation(program_, name), 1, GL_FALSE, m);
}

void Shader::set_float(const char *name, float value) const
{
  glUniform1f(glGetUniformLocation(program_, name), value);
}

void Shader::set_vec3(const char *name, const float *v) const
{
  glUniform3fv(glGetUniformLocation(program_, name), 1, v);
}

void Shader::set_int(const char *name, int value) const
{
  glUniform1i(glGetUniformLocation(program_, name), value);
}

} // namespace nse::app
