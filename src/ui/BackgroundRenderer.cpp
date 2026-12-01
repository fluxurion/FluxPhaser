#include "BackgroundRenderer.h"
#include <RmlUi_Include_GL3.h>

namespace phaser {

namespace {

const char* kVertexShader = R"(
#version 330 core
layout(location = 0) in vec2 aPos;
out vec2 vUv;
void main() {
    vUv = aPos * 0.5 + 0.5;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

const char* kFragmentShader = R"(
#version 330 core
in vec2 vUv;
out vec4 FragColor;

uniform vec2 uResolution;
uniform float uTime;
uniform float uLight;
uniform float uWelcome;

float hexDist(vec2 p) {
    p = abs(p);
    float c = dot(p, normalize(vec2(1.0, 1.7320508)));
    return max(c, p.x);
}

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

void main() {
    vec2 aspect = vec2(uResolution.x / max(uResolution.y, 1.0), 1.0);
    vec2 p = (vUv - 0.5) * aspect;

    vec2 c1 = vec2(-0.35 + 0.08 * sin(uTime * 0.18), 0.30 + 0.06 * cos(uTime * 0.13));
    vec2 c2 = vec2(0.38 + 0.07 * cos(uTime * 0.15), -0.32 + 0.07 * sin(uTime * 0.16));
    vec2 c3 = vec2(0.06 * sin(uTime * 0.11), 0.05 * cos(uTime * 0.12));

    float d1 = exp(-dot(p - c1, p - c1) * 2.2);
    float d2 = exp(-dot(p - c2, p - c2) * 2.0);
    float d3 = exp(-dot(p - c3, p - c3) * 1.6);

    vec3 darkBase = vec3(0.0235, 0.0353, 0.0510);
    vec3 darkCol = darkBase
        + vec3(0.224, 0.816, 0.847) * (0.090 * d1)   // #39d0d8 cyan
        + vec3(0.345, 0.651, 1.000) * (0.085 * d2)   // #58a6ff blue
        + vec3(0.737, 0.549, 1.000) * (0.050 * d3);  // #bc8cff purple

    vec3 lightBase = vec3(0.972, 0.976, 0.980);
    vec3 lightCol = lightBase
        - vec3(0.05, 0.01, 0.00) * (0.30 * d1)
        - vec3(0.02, 0.04, 0.00) * (0.28 * d2);

    vec3 col = mix(darkCol, lightCol, uLight);

    if (uWelcome > 0.01 && uLight < 0.5) {
        vec2 gridUv = p * 7.5 + vec2(uTime * 0.035, -uTime * 0.025);
        vec2 id = floor(gridUv);
        vec2 gv = fract(gridUv) - 0.5;
        float rnd = hash21(id);
        if (rnd > 0.78) {
            vec2 offset = vec2(sin(uTime * 0.4 + rnd * 12.0), cos(uTime * 0.35 + rnd * 9.0)) * 0.18;
            float hd = hexDist(gv + offset);
            float hexMask = 1.0 - smoothstep(0.18, 0.21, hd);
            float pulse = 0.5 + 0.5 * sin(uTime * 0.9 + rnd * 20.0);
            vec3 hexCol = mix(vec3(0.224, 0.816, 0.847), vec3(0.345, 0.651, 1.0), fract(rnd * 7.3));
            col += hexCol * hexMask * (0.030 * pulse * uWelcome);
        }
    }

    FragColor = vec4(col, 1.0);
}
)";

unsigned int CompileShader(unsigned int type, const char* src) {
    unsigned int s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    int ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { glDeleteShader(s); return 0; }
    return s;
}

} // namespace

BackgroundRenderer::~BackgroundRenderer() { Shutdown(); }

bool BackgroundRenderer::Initialize() {
    unsigned int vs = CompileShader(GL_VERTEX_SHADER, kVertexShader);
    unsigned int fs = CompileShader(GL_FRAGMENT_SHADER, kFragmentShader);
    if (!vs || !fs) return false;
    program_ = glCreateProgram();
    glAttachShader(program_, vs);
    glAttachShader(program_, fs);
    glLinkProgram(program_);
    glDeleteShader(vs);
    glDeleteShader(fs);
    int ok = 0;
    glGetProgramiv(program_, GL_LINK_STATUS, &ok);
    if (!ok) { glDeleteProgram(program_); program_ = 0; return false; }

    loc_res_ = glGetUniformLocation(program_, "uResolution");
    loc_time_ = glGetUniformLocation(program_, "uTime");
    loc_light_ = glGetUniformLocation(program_, "uLight");
    loc_welcome_ = glGetUniformLocation(program_, "uWelcome");

    const float verts[] = { -1.f, -1.f, 1.f, -1.f, -1.f, 1.f, 1.f, 1.f };
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    glBindVertexArray(0);
    return true;
}

void BackgroundRenderer::Shutdown() {
    if (vbo_) { glDeleteBuffers(1, &vbo_); vbo_ = 0; }
    if (vao_) { glDeleteVertexArrays(1, &vao_); vao_ = 0; }
    if (program_) { glDeleteProgram(program_); program_ = 0; }
}

void BackgroundRenderer::Render(int width, int height, float time_seconds, bool light_theme, bool welcome_mode) {
    if (!program_) return;
    glViewport(0, 0, width, height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);

    glUseProgram(program_);
    glUniform2f(loc_res_, static_cast<float>(width), static_cast<float>(height));
    glUniform1f(loc_time_, time_seconds);
    glUniform1f(loc_light_, light_theme ? 1.0f : 0.0f);
    glUniform1f(loc_welcome_, welcome_mode ? 1.0f : 0.0f);

    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
    glUseProgram(0);
}

} // namespace phaser
