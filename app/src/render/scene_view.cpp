#include "render/scene_view.hpp"

#include <cmath>
#include <stdexcept>

namespace nse::app {

namespace {

// Tiny local mat4 helpers (column-major, OpenGL convention). Deliberately
// NOT a math library: the engine's own vector/matrix types arrive on the
// engine side in a later phase, and the renderer must not seed a second
// math ecosystem.
struct Mat4 {
    float m[16]; // column-major: m[col * 4 + row]
};

Mat4 mat4_multiply(const Mat4& a, const Mat4& b) {
    Mat4 r{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += a.m[k * 4 + row] * b.m[col * 4 + k];
            }
            r.m[col * 4 + row] = sum;
        }
    }
    return r;
}

Mat4 mat4_rotate_y(float radians) {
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

Mat4 mat4_translate_z(float z) {
    Mat4 r{};
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    r.m[14] = z;
    return r;
}

Mat4 mat4_perspective(float fovy_radians, float aspect, float z_near,
                      float z_far) {
    const float f = 1.0f / std::tan(fovy_radians / 2.0f);
    Mat4 r{};
    r.m[0] = f / aspect;
    r.m[5] = f;
    r.m[10] = (z_far + z_near) / (z_near - z_far);
    r.m[11] = -1.0f;
    r.m[14] = 2.0f * z_far * z_near / (z_near - z_far);
    return r;
}

const char* kVertexSrc = R"glsl(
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

const char* kFragmentSrc = R"glsl(
#version 330 core
in vec3 v_color;
out vec4 frag_color;
void main() {
    frag_color = vec4(v_color, 1.0);
}
)glsl";

// Interleaved position (xyz) + colour (rgb).
constexpr float kTriangle[] = {
    // clang-format off
     0.0f,  0.6f, 0.0f,  1.0f, 0.2f, 0.2f,
    -0.6f, -0.5f, 0.0f,  0.2f, 1.0f, 0.2f,
     0.6f, -0.5f, 0.0f,  0.2f, 0.4f, 1.0f,
    // clang-format on
};

} // namespace

SceneView::SceneView() : shader_(kVertexSrc, kFragmentSrc) {
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kTriangle), kTriangle,
                 GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                          reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                          reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);

    glGenFramebuffers(1, &fbo_);
    glGenTextures(1, &color_tex_);
    glGenRenderbuffers(1, &depth_rbo_);
    resize(1, 1);
}

SceneView::~SceneView() {
    glDeleteRenderbuffers(1, &depth_rbo_);
    glDeleteTextures(1, &color_tex_);
    glDeleteFramebuffers(1, &fbo_);
    glDeleteBuffers(1, &vbo_);
    glDeleteVertexArrays(1, &vao_);
}

void SceneView::resize(int width, int height) {
    width_ = width;
    height_ = height;

    glBindTexture(GL_TEXTURE_2D, color_tex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);

    glBindRenderbuffer(GL_RENDERBUFFER, depth_rbo_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width,
                          height);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);

    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, color_tex_, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                              GL_RENDERBUFFER, depth_rbo_);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        throw std::runtime_error("scene FBO incomplete");
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void SceneView::render(int width, int height, double time_seconds) {
    if (width < 1) width = 1;
    if (height < 1) height = 1;
    if (width != width_ || height != height_) {
        resize(width, height);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glViewport(0, 0, width_, height_);
    glClearColor(0.10f, 0.11f, 0.13f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    // No face culling: the triangle should stay visible from both sides
    // while it spins.
    glDisable(GL_CULL_FACE);

    const float aspect =
        static_cast<float>(width_) / static_cast<float>(height_);
    const Mat4 model =
        mat4_rotate_y(static_cast<float>(time_seconds) * 1.5f);
    const Mat4 view = mat4_translate_z(-2.0f);
    const Mat4 proj =
        mat4_perspective(45.0f * 3.14159265f / 180.0f, aspect, 0.1f, 100.0f);
    const Mat4 mvp = mat4_multiply(proj, mat4_multiply(view, model));

    shader_.use();
    shader_.set_mat4("u_mvp", mvp.m);
    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

} // namespace nse::app
