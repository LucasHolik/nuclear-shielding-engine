#pragma once

struct GLFWwindow;

namespace nse::app
{

// RAII owner of the GLFW library, the application window, and the OpenGL
// context (3.3 core), including GL function loading for our renderer.
class Window
{
public:
  Window(int width, int height, const char *title);
  ~Window();

  Window(const Window &) = delete;
  Window &operator=(const Window &) = delete;

  bool should_close() const;
  bool focused() const;

  // Put GLFW's close flag back down (Phase 9 G5e-D5). The flag is STICKY - a
  // click on the window's close box raises it and nothing lowers it - so a
  // guard that asks "save first?" has to be able to answer the request rather
  // than only observe it. The frame loop calls this when the scenario is dirty
  // and the guard has not been answered yet.
  void clear_close_request();

  void poll_events();
  void wait_events_timeout(double seconds);
  void swap_buffers();
  void set_vsync(bool enabled);
  int current_monitor_refresh_hz() const;
  void framebuffer_size(int &width, int &height) const;
  void set_size(int width, int height); // logical units, windowed smoke resize

  // Seconds since GLFW init.
  double time() const;

  GLFWwindow *handle() const { return window_; }

  // Number of GL_DEBUG_TYPE_ERROR messages seen via KHR_debug so far
  // (0 if the extension is unavailable). The --frames smoke run turns a
  // non-zero count into a non-zero exit code.
  static int gl_error_count();

private:
  GLFWwindow *window_ = nullptr;
  bool vsync_ = false;
};

} // namespace nse::app
