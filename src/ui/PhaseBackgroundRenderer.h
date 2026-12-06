#pragma once

namespace phaser {

class PhaseBackgroundRenderer {
public:
    PhaseBackgroundRenderer() = default;
    ~PhaseBackgroundRenderer();

    bool Initialize();
    void Shutdown();
    void Render(int width, int height, float time_seconds, bool light_theme, int module_idx);

private:
    unsigned int program_ = 0;
    unsigned int vao_ = 0;
    unsigned int vbo_ = 0;
    int loc_res_ = -1;
    int loc_time_ = -1;
    int loc_light_ = -1;
    int loc_mode_ = -1;
};

} // namespace phaser
