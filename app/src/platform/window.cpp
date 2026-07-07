#include "platform/window.hpp"

#include <glad/gl.h>
// glad must come first: it supplies the GL declarations GLFW would
// otherwise try to pull in from the system.
#include <GLFW/glfw3.h>

#include <atomic>
#include <cstdio>
#include <stdexcept>

namespace nse::app {

namespace {

std::atomic<int> g_gl_error_count{0};

void glfw_error_callback(int error, const char* description) {
    std::fprintf(stderr, "[glfw] error %d: %s\n", error, description);
}

void APIENTRY gl_debug_callback(GLenum /*source*/, GLenum type, GLuint id,
                                GLenum severity, GLsizei /*length*/,
                                const GLchar* message, const void* /*user*/) {
    std::fprintf(stderr, "[gl] %s (id=%u, severity=0x%x): %s\n",
                 type == GL_DEBUG_TYPE_ERROR ? "ERROR" : "message", id,
                 severity, message);
    if (type == GL_DEBUG_TYPE_ERROR) {
        ++g_gl_error_count;
    }
}

} // namespace

Window::Window(int width, int height, const char* title) {
    glfwSetErrorCallback(glfw_error_callback);
    if (!glfwInit()) {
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
    if (!window_) {
        glfwTerminate();
        throw std::runtime_error("glfwCreateWindow failed (OpenGL 3.3 core)");
    }
    glfwMakeContextCurrent(window_);
    glfwSwapInterval(1); // vsync

    if (!gladLoadGL(glfwGetProcAddress)) {
        glfwDestroyWindow(window_);
        glfwTerminate();
        throw std::runtime_error("gladLoadGL failed");
    }

    // Surface GL errors as they happen instead of requiring glGetError
    // polling. Quality of the output depends on the driver and on whether
    // the context is a debug context (Debug builds request one).
    if (GLAD_GL_KHR_debug && glDebugMessageCallback) {
        glEnable(GL_DEBUG_OUTPUT);
        glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        glDebugMessageCallback(gl_debug_callback, nullptr);
        glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE,
                              GL_DEBUG_SEVERITY_NOTIFICATION, 0, nullptr,
                              GL_FALSE);
    }
}

Window::~Window() {
    if (window_) {
        glfwDestroyWindow(window_);
    }
    glfwTerminate();
}

bool Window::should_close() const { return glfwWindowShouldClose(window_); }

void Window::poll_events() { glfwPollEvents(); }

void Window::swap_buffers() { glfwSwapBuffers(window_); }

void Window::framebuffer_size(int& width, int& height) const {
    glfwGetFramebufferSize(window_, &width, &height);
}

double Window::time() const { return glfwGetTime(); }

int Window::gl_error_count() { return g_gl_error_count.load(); }

} // namespace nse::app
