#pragma once

namespace phaser {

class BackgroundRenderer {
public:
    BackgroundRenderer() = default;
    ~BackgroundRenderer();

    bool Initialize();
    void Shutdown();
    void Render(int width, int height, float time_seconds, bool light_theme, bool welcome_mode);

private:
    unsigned int program_ = 0;
    unsigned int vao_ = 0;
    unsigned int vbo_ = 0;
    int loc_res_ = -1;
    int loc_time_ = -1;
    int loc_light_ = -1;
    int loc_welcome_ = -1;
};

} // namespace phaser
