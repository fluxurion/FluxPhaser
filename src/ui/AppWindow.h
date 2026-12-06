#pragma once

struct SDL_Window;
namespace Rml { class Context; }

namespace phaser {

class AppWindow {
public:
    AppWindow() = default;
    ~AppWindow() = default;

    int Run(bool smoke_test);

private:
    void LoadFonts();
    void UpdateDpiScale(SDL_Window* window, Rml::Context* context);
};

} // namespace phaser
