#include "platform/window.hpp"

#include <glad/gl.h>
// glad must come first: it supplies the GL declarations GLFW would
// otherwise try to pull in from the system.
#include <GLFW/glfw3.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace nse::app
{

namespace
{

std::atomic<int> g_gl_error_count{0};

// The last code GLFW reported, kept so a failed window can say WHY rather
// than only that it failed. glfwCreateWindow returns a bare null pointer;
// the reason arrives here and nowhere else.
std::atomic<int> g_last_glfw_error{GLFW_NO_ERROR};

void glfw_error_callback(int error, const char *description)
{
  g_last_glfw_error.store(error, std::memory_order_relaxed);
  std::fprintf(stderr, "[glfw] error %d: %s\n", error, description);
}

// Did the window fail for want of a usable OpenGL, as opposed to anything
// else glfwCreateWindow can refuse for? Three codes mean "the GL you asked
// for is not obtainable here": no OpenGL at all (API_UNAVAILABLE), an
// OpenGL older than the 3.3 core we request (VERSION_UNAVAILABLE), and no
// matching pixel format (FORMAT_UNAVAILABLE). A PLATFORM_ERROR is a
// different problem and must not collect a driver hint.
bool failed_for_want_of_gl(int code)
{
  return code == GLFW_API_UNAVAILABLE || code == GLFW_VERSION_UNAVAILABLE ||
         code == GLFW_FORMAT_UNAVAILABLE;
}

void APIENTRY gl_debug_callback(GLenum /*source*/, GLenum type, GLuint id,
                                GLenum severity, GLsizei /*length*/,
                                const GLchar *message, const void * /*user*/)
{
  std::fprintf(stderr, "[gl] %s (id=%u, severity=0x%x): %s\n",
               type == GL_DEBUG_TYPE_ERROR ? "ERROR" : "message", id, severity,
               message);
  if(type == GL_DEBUG_TYPE_ERROR)
  {
    ++g_gl_error_count;
  }
}

} // namespace

Window::Window(int width, int height, const char *title)
{
  glfwSetErrorCallback(glfw_error_callback);
  if(!glfwInit())
  {
    throw std::runtime_error("glfwInit failed");
  }

  glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
  glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
  glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
  // Required on macOS for a core profile; harmless elsewhere.
  glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#ifndef NDEBUG
  glfwWindowHint(GLFW_OPENGL_DEBUG_CONTEXT, GLFW_TRUE);
#endif

  window_ = glfwCreateWindow(width, height, title, nullptr, nullptr);
  if(!window_)
  {
    const int code = g_last_glfw_error.load(std::memory_order_relaxed);
    glfwTerminate();
    std::string msg = "glfwCreateWindow failed (OpenGL 3.3 core)";
    if(failed_for_want_of_gl(code))
    {
      // Say what to DO. The [glfw] line above this one carries a numeric
      // code and a driver-worded description, which together identify the
      // cause exactly and suggest no remedy at all; someone meeting it has
      // no reason to know that Windows on ARM ships no vendor OpenGL, that
      // a virtualised GPU exposes Direct3D instead, or that Microsoft
      // publishes a mapping layer for precisely this. Confirmed to fix it
      // on Windows on ARM in a VM (docs/edge_cases.txt).
      msg += ": no usable OpenGL driver was found.";
#if defined(_WIN32)
      msg += "\n  On Windows on ARM, and inside virtual machines, there is "
             "usually no\n  OpenGL driver at all. Installing Microsoft's "
             "\"OpenCL and OpenGL\n  Compatibility Pack\" from the Microsoft "
             "Store supplies OpenGL 3.3 on\n  top of Direct3D 12 and resolves "
             "this.";
#endif
      msg += "\n  Only the GUI needs OpenGL: nse_cli, the test suite and the "
             "acceptance\n  drivers run with no display and no GL driver.";
    }
    throw std::runtime_error(msg);
  }
  glfwMakeContextCurrent(window_);
  // NO VSYNC, AND THAT IS A DECISION RATHER THAN AN OMISSION (FW-10, Lucas,
  // 2026-09-17). Asking to sync with the display costs the viewport its
  // smoothness on macOS: on an M5 MacBook Pro, panning hitched badly at
  // interval 1 and did not at 0, while the same build on Windows with an
  // RTX 4080 showed neither. The app's own work is not what a pan costs -
  // driving the camera every frame moves the whole CPU side of a frame from
  // 0.60 ms to 0.75 ms and the scene draw from 0.09 ms to 0.15 ms - so the
  // frame was being spent waiting to be shown. WHY macOS and not Windows is
  // not diagnosed, and FW-10 says so rather than guessing.
  //
  // WHAT THIS LEAVES OWED, named here because it is the cost of the line
  // above: the loop is now UNCAPPED, so an idle window redraws a wireframe
  // that did not move as fast as the machine allows. The frame cap that
  // answers that, and the two boxes that make both settable, are the rest of
  // FW-10 and wait on FW-9's settings surface.
  // Default vsync OFF per FW-10; set_vsync() toggles glfwSwapInterval on
  // change.
  glfwSwapInterval(0);
  vsync_ = false;

  if(!gladLoadGL(glfwGetProcAddress))
  {
    glfwDestroyWindow(window_);
    glfwTerminate();
    throw std::runtime_error("gladLoadGL failed");
  }

  // Surface GL errors as they happen instead of requiring glGetError
  // polling. Quality of the output depends on the driver and on whether
  // the context is a debug context (Debug builds request one).
  if(GLAD_GL_KHR_debug && glDebugMessageCallback)
  {
    glEnable(GL_DEBUG_OUTPUT);
    glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    glDebugMessageCallback(gl_debug_callback, nullptr);
    glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE,
                          GL_DEBUG_SEVERITY_NOTIFICATION, 0, nullptr, GL_FALSE);
  }
}

Window::~Window()
{
  if(window_)
  {
    glfwDestroyWindow(window_);
  }
  glfwTerminate();
}

bool Window::should_close() const { return glfwWindowShouldClose(window_); }

bool Window::focused() const
{
  return glfwGetWindowAttrib(window_, GLFW_FOCUSED) != 0;
}

void Window::clear_close_request()
{
  glfwSetWindowShouldClose(window_, GLFW_FALSE);
}

void Window::poll_events() { glfwPollEvents(); }

void Window::wait_events_timeout(double seconds)
{
  if(std::isfinite(seconds) && seconds > 0.0)
    glfwWaitEventsTimeout(seconds);
}

void Window::swap_buffers() { glfwSwapBuffers(window_); }

void Window::set_vsync(bool enabled)
{
  if(enabled == vsync_)
    return;
  vsync_ = enabled;
  glfwSwapInterval(enabled ? 1 : 0);
}

int Window::current_monitor_refresh_hz() const
{
  if(window_ == nullptr)
    return 0;

  if(GLFWmonitor *fullscreen = glfwGetWindowMonitor(window_))
  {
    const GLFWvidmode *mode = glfwGetVideoMode(fullscreen);
    return (mode != nullptr && mode->refreshRate > 0) ? mode->refreshRate : 0;
  }

  int wx = 0;
  int wy = 0;
  int ww = 0;
  int wh = 0;
  glfwGetWindowPos(window_, &wx, &wy);
  glfwGetWindowSize(window_, &ww, &wh);
  const int cx = wx + ww / 2;
  const int cy = wy + wh / 2;

  int count = 0;
  GLFWmonitor **monitors = glfwGetMonitors(&count);
  if(monitors != nullptr && count > 0)
  {
    for(int i = 0; i < count; ++i)
    {
      GLFWmonitor *mon = monitors[i];
      if(mon == nullptr)
        continue;
      int mx = 0;
      int my = 0;
      glfwGetMonitorPos(mon, &mx, &my);
      const GLFWvidmode *mode = glfwGetVideoMode(mon);
      if(mode == nullptr)
        continue;
      if(cx >= mx && cx < mx + mode->width && cy >= my &&
         cy < my + mode->height)
      {
        return mode->refreshRate > 0 ? mode->refreshRate : 0;
      }
    }
  }

  if(GLFWmonitor *primary = glfwGetPrimaryMonitor())
  {
    const GLFWvidmode *mode = glfwGetVideoMode(primary);
    if(mode != nullptr && mode->refreshRate > 0)
      return mode->refreshRate;
  }
  return 0;
}

void Window::framebuffer_size(int &width, int &height) const
{
  glfwGetFramebufferSize(window_, &width, &height);
}

double Window::time() const { return glfwGetTime(); }

int Window::gl_error_count() { return g_gl_error_count.load(); }

void Window::set_size(int width, int height)
{
  glfwSetWindowSize(window_, width, height);
}

} // namespace nse::app
