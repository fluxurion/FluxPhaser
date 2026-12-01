#include "AppWindow.h"
#include "BackgroundRenderer.h"
#include "PhaserController.h"
#include "../platform/WinPlatform.h"

#include <RmlUi/Core.h>
#include <RmlUi_Platform_SDL.h>
#include <RmlUi_Renderer_GL3.h>
#include <RmlUi_Include_GL3.h>
#include <SDL.h>
#include <SDL_syswm.h>
#include <windows.h>

#include <filesystem>
#include <iostream>
#include <memory>

namespace phaser {

namespace {

class CountingSystemInterface : public SystemInterface_SDL {
public:
    int error_count = 0;
    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override {
        if (type == Rml::Log::LT_ERROR || type == Rml::Log::LT_ASSERT) {
            ++error_count;
            std::cerr << "[RmlUi ERROR] " << message << std::endl;
        } else if (type == Rml::Log::LT_WARNING) {
            std::cerr << "[RmlUi WARN] " << message << std::endl;
        }
        return true;
    }
};

void LoadWindowsFonts() {
    namespace fs = std::filesystem;
    auto try_load = [&](const char* f, bool fallback = false) {
        fs::path p = fs::path("C:/Windows/Fonts") / f;
        if (fs::exists(p)) Rml::LoadFontFace(p.string(), fallback);
    };
    try_load("segoeui.ttf");
    try_load("segoeuib.ttf");
    try_load("segoeuisb.ttf");
    try_load("segoeuii.ttf");
    try_load("consola.ttf");
    try_load("consolab.ttf");
    try_load("consolai.ttf");
    try_load("seguisym.ttf", true);
    try_load("arial.ttf", true);
}

} // namespace

int AppWindow::Run(bool smoke_test) {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER | SDL_INIT_EVENTS) != 0) {
        std::cerr << "SDL_Init failed: " << SDL_GetError() << std::endl;
        return 1;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);

    Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    if (smoke_test) flags |= SDL_WINDOW_HIDDEN;

    SDL_Window* window = SDL_CreateWindow(
        "FluxPhaser — HeronCore Phasing Editor",
        SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED,
        1400,
        860,
        flags);
    if (!window) {
        std::cerr << "SDL_CreateWindow failed: " << SDL_GetError() << std::endl;
        SDL_Quit();
        return 1;
    }
    SDL_SetWindowMinimumSize(window, 1000, 640);

    SDL_SysWMinfo wm{};
    SDL_VERSION(&wm.version);
    if (SDL_GetWindowWMInfo(window, &wm)) {
        HWND hwnd = wm.info.win.window;
        HICON hicon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
        if (!hicon) hicon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), L"IDI_ICON1", IMAGE_ICON, 0, 0, LR_DEFAULTSIZE));
        if (hicon) {
            SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hicon));
            SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hicon));
        }
    }

    SDL_GLContext gl_context = SDL_GL_CreateContext(window);
    if (!gl_context) {
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_GL_MakeCurrent(window, gl_context);
    SDL_GL_SetSwapInterval(1);

    Rml::String gl_msg;
    if (!RmlGL3::Initialize(&gl_msg)) {
        std::cerr << "RmlGL3::Initialize failed: " << gl_msg << std::endl;
        SDL_GL_DeleteContext(gl_context);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    auto sys_iface = std::make_unique<CountingSystemInterface>();
    sys_iface->SetWindow(window);
    auto render_iface = std::make_unique<RenderInterface_GL3>();

    Rml::SetSystemInterface(sys_iface.get());
    Rml::SetRenderInterface(render_iface.get());
    Rml::Initialise();
    LoadWindowsFonts();

    int win_w = 1400, win_h = 860;
    SDL_GL_GetDrawableSize(window, &win_w, &win_h);
    render_iface->SetViewport(win_w, win_h);

    Rml::Context* context = Rml::CreateContext("main", Rml::Vector2i(win_w, win_h));
    if (!context) {
        Rml::Shutdown();
        RmlGL3::Shutdown();
        SDL_GL_DeleteContext(gl_context);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    BackgroundRenderer bg;
    bg.Initialize();

    std::string ui_root = (std::filesystem::path(GetExeDir()) / "ui").string();
    if (!std::filesystem::exists(ui_root)) ui_root = "ui";

    auto controller = std::make_unique<PhaserController>(context, ui_root);
    if (!controller->Initialize()) {
        std::cerr << "Failed to initialize PhaserController" << std::endl;
        controller.reset();
        bg.Shutdown();
        Rml::Shutdown();
        RmlGL3::Shutdown();
        SDL_GL_DeleteContext(gl_context);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    if (smoke_test) {
        auto render_frame = [&](float t) {
            controller->Tick();
            context->Update();
            bg.Render(win_w, win_h, t, controller->IsLightTheme(), controller->IsWelcomeView());
            render_iface->BeginFrame();
            context->Render();
            render_iface->EndFrame();
            SDL_GL_SwapWindow(window);
        };
        render_frame(0.1f);
        controller->RunSmokeExercise();
        render_frame(0.5f);

        int errs = sys_iface->error_count;
        std::cout << "Smoke test completed. RmlUi errors: " << errs << std::endl;
        controller.reset();
        bg.Shutdown();
        Rml::Shutdown();
        RmlGL3::Shutdown();
        SDL_GL_DeleteContext(gl_context);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return errs == 0 ? 0 : 2;
    }

    bool running = true;
    uint64_t start_ticks = SDL_GetTicks64();

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                running = false;
                break;
            }
            if (ev.type == SDL_WINDOWEVENT) {
                if (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED || ev.window.event == SDL_WINDOWEVENT_RESIZED) {
                    SDL_GL_GetDrawableSize(window, &win_w, &win_h);
                    render_iface->SetViewport(win_w, win_h);
                    context->SetDimensions(Rml::Vector2i(win_w, win_h));
                }
            }
            if (ev.type == SDL_KEYDOWN) {
                bool ctrl = (ev.key.keysym.mod & KMOD_CTRL) != 0;
                if (controller->HandleGlobalKey(ev.key.keysym.sym, ctrl)) continue;
            }
            RmlSDL::InputEventHandler(context, ev);
        }

        controller->Tick();
        context->Update();

        float elapsed = static_cast<float>(SDL_GetTicks64() - start_ticks) / 1000.0f;
        bg.Render(win_w, win_h, elapsed, controller->IsLightTheme(), controller->IsWelcomeView());
        render_iface->BeginFrame();
        context->Render();
        render_iface->EndFrame();
        SDL_GL_SwapWindow(window);
    }

    controller.reset();
    bg.Shutdown();
    Rml::Shutdown();
    RmlGL3::Shutdown();
    SDL_GL_DeleteContext(gl_context);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}

} // namespace phaser
