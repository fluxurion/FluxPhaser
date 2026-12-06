#include "PhaseBackgroundRenderer.h"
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
uniform float uMode;

float hexDist(vec2 p) {
    p = abs(p);
    float c = dot(p, normalize(vec2(1.0, 1.7320508)));
    return max(c, p.x);
}

float hash21(vec2 p) {
    p = fract(p * vec2(127.1, 311.7));
    p += dot(p, p + 34.5);
    return fract(p.x * p.y);
}

void main() {
    vec2 aspect = vec2(uResolution.x / max(uResolution.y, 1.0), 1.0);
    vec2 uv = vUv;
    vec2 p = (uv - 0.5) * aspect;

    // Mode-reactive dual-tone aurora palette
    vec3 accentA = vec3(0.18, 0.72, 0.85); // Cyan
    vec3 accentB = vec3(0.62, 0.36, 0.96); // Violet
    if (uMode > 0.5 && uMode < 1.5) {
        accentA = vec3(0.16, 0.78, 0.58);  // Emerald
        accentB = vec3(0.22, 0.65, 0.92);  // Azure
    } else if (uMode >= 1.5 && uMode < 2.5) {
        accentA = vec3(0.95, 0.58, 0.22);  // Amber
        accentB = vec3(0.25, 0.70, 0.88);  // Teal
    } else if (uMode >= 2.5 && uMode < 4.5) {
        accentA = vec3(0.35, 0.56, 0.98);  // Indigo
        accentB = vec3(0.20, 0.84, 0.72);  // Mint
    } else if (uMode >= 4.5) {
        accentA = vec3(0.86, 0.36, 0.68);  // Rose
        accentB = vec3(0.45, 0.42, 0.96);  // Electric purple
    }

    // Flowing aurora waves
    float wave1 = sin(p.x * 2.4 + uTime * 0.28 + cos(p.y * 1.8 - uTime * 0.19) * 1.2);
    float wave2 = cos(p.x * 1.7 - uTime * 0.21 + sin(p.y * 2.6 + uTime * 0.16) * 1.1);
    float aurora = smoothstep(-0.4, 1.0, wave1 * 0.5 + wave2 * 0.5) * exp(-abs(p.y + 0.08 * wave1) * 1.8);

    // Drifting radial phase rift glows
    vec2 c1 = vec2(-0.38 + 0.10 * sin(uTime * 0.22), 0.26 + 0.08 * cos(uTime * 0.17));
    vec2 c2 = vec2(0.40 + 0.09 * cos(uTime * 0.18), -0.28 + 0.08 * sin(uTime * 0.20));
    float d1 = exp(-dot(p - c1, p - c1) * 2.1);
    float d2 = exp(-dot(p - c2, p - c2) * 1.9);

    vec3 darkBase = vec3(0.022, 0.031, 0.048);
    vec3 darkCol = darkBase
        + accentA * (0.11 * d1 + 0.075 * aurora)
        + accentB * (0.10 * d2 + 0.055 * aurora);

    // Subtle animated hex phase lattice
    vec2 gridUv = p * 8.5 + vec2(uTime * 0.03, -uTime * 0.02);
    vec2 id = floor(gridUv);
    vec2 gv = fract(gridUv) - 0.5;
    float rnd = hash21(id);
    float hexBorder = smoothstep(0.44, 0.48, hexDist(gv));
    darkCol += mix(accentA, accentB, rnd) * hexBorder * 0.014;

    if (rnd > 0.74) {
        vec2 off = vec2(sin(uTime * 0.45 + rnd * 14.0), cos(uTime * 0.38 + rnd * 11.0)) * 0.18;
        float hd = hexDist(gv + off);
        float mask = 1.0 - smoothstep(0.14, 0.18, hd);
        float pulse = 0.5 + 0.5 * sin(uTime * 1.1 + rnd * 24.0);
        darkCol += mix(accentA, accentB, fract(rnd * 6.1)) * mask * (0.042 * pulse);
    }

    // Soft vignette
    float vig = 1.0 - smoothstep(0.45, 1.35, length(p));
    darkCol *= mix(0.76, 1.0, vig);

    vec3 lightBase = vec3(0.968, 0.974, 0.984);
    vec3 lightCol = lightBase
        - (vec3(1.0) - accentA) * (0.045 * d1 + 0.02 * aurora)
        - (vec3(1.0) - accentB) * (0.040 * d2);

    vec3 col = mix(darkCol, lightCol, uLight);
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

PhaseBackgroundRenderer::~PhaseBackgroundRenderer() { Shutdown(); }

bool PhaseBackgroundRenderer::Initialize() {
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
    loc_mode_ = glGetUniformLocation(program_, "uMode");

    const float verts[] = { -1.0f, -1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f, 1.0f };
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

void PhaseBackgroundRenderer::Shutdown() {
    if (vbo_) { glDeleteBuffers(1, &vbo_); vbo_ = 0; }
    if (vao_) { glDeleteVertexArrays(1, &vao_); vao_ = 0; }
    if (program_) { glDeleteProgram(program_); program_ = 0; }
}

void PhaseBackgroundRenderer::Render(int width, int height, float time_seconds, bool light_theme, int module_idx) {
    if (!program_) return;
    glViewport(0, 0, width, height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);

    glUseProgram(program_);
    glUniform2f(loc_res_, static_cast<float>(width), static_cast<float>(height));
    glUniform1f(loc_time_, time_seconds);
    glUniform1f(loc_light_, light_theme ? 1.0f : 0.0f);
    glUniform1f(loc_mode_, static_cast<float>(module_idx));

    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
    glUseProgram(0);
}

} // namespace phaser
