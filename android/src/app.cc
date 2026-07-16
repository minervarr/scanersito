#include "app.hh"

#include "android_platform.hh" // engine seam impls (from the submodule)
#include "canvas.hh"
#include "renderer.hh"

#include "core/backend.hpp"
#include "core/money.hpp"
#include "net/remote_backend.hpp"

#include <android/log.h>
#include <android/native_window.h>

#include <dlfcn.h>

#include <memory>
#include <string>
#include <vector>

#define LOG_TAG "scanersito"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  LOG_TAG, __VA_ARGS__)

// Platform seam objects must outlive the Renderer that references them.
static AndroidSurfaceProvider* g_surface  = nullptr;
static AndroidAssetReader*     g_assets   = nullptr;
static Renderer*               g_renderer = nullptr;
static std::vector<float>      g_curves;

// The connect screen (next milestone) creates the LAN client with this.
// Living here now proves the whole client stack — core, httplib, json —
// compiles and links for Android.
std::unique_ptr<core::Backend> make_remote_backend(const std::string& url,
                                                   const std::string& token)
{
    return std::make_unique<net::RemoteBackend>(url, token);
}

// Pin the window to 30fps (FIXED_SOURCE, seamless-only) so LTPO displays
// don't hunt refresh modes — same rationale as the engine's demo host.
static void pin_frame_rate(ANativeWindow* window)
{
    using WithStrategyFn = int32_t (*)(ANativeWindow*, float, int8_t, int8_t);
    auto fn_ex = reinterpret_cast<WithStrategyFn>(
        dlsym(RTLD_DEFAULT, "ANativeWindow_setFrameRateWithChangeStrategy"));
    if (fn_ex) {
        fn_ex(window, 30.0f, /*FIXED_SOURCE*/ 1, /*ONLY_IF_SEAMLESS*/ 0);
        return;
    }
    using SetFrameRateFn = int32_t (*)(ANativeWindow*, float, int8_t);
    auto fn = reinterpret_cast<SetFrameRateFn>(
        dlsym(RTLD_DEFAULT, "ANativeWindow_setFrameRate"));
    if (fn)
        fn(window, 30.0f, /*FIXED_SOURCE*/ 1);
}

App::App(android_app* state) : state_(state)
{
    state_->userData = this;
    state_->onAppCmd = handle_cmd;
}

App::~App()
{
    destroy_vulkan();
}

void App::run()
{
    while (true) {
        int                  events;
        android_poll_source* source;
        while (ALooper_pollOnce(g_renderer ? 0 : -1, nullptr, &events,
                                reinterpret_cast<void**>(&source)) >= 0) {
            if (source) source->process(state_, source);
            if (state_->destroyRequested) return;
        }
        if (g_renderer) draw_frame();
    }
}

void App::draw_frame()
{
    g_curves.clear();

    // Milestone scene: the sale screen's skeleton — header, empty item area,
    // TOTAL bar computed through core::Money (exact centavos, same code that
    // runs on the PC). Stroke-fallback text (no Font loaded yet).
    Canvas canvas(g_curves, g_renderer->width(), g_renderer->height(),
                  /*font=*/nullptr, 0.0f, 0.0f, 0.0f, 0.0f);
    canvas.clear(col::bg);

    float w = canvas.w(), h = canvas.h();

    // Header bar.
    canvas.rect(0.0f, 0.0f, w, h * 0.08f, col::panel);
    canvas.text("SCANERSITO", w * 0.05f, h * 0.025f, h * 0.03f, col::text);

    // Item list area placeholder.
    canvas.text("SIN VENTA ACTIVA", w * 0.05f, h * 0.45f, h * 0.025f, col::text);

    // Total bar at the bottom — the number goes through core::Money.
    core::Money total = core::Money::from_minor(0);
    std::string line  = "TOTAL  S/ " + total.to_string();
    canvas.rect(0.0f, h * 0.90f, w, h * 0.10f, col::panel);
    canvas.text(line.c_str(), w * 0.05f, h * 0.93f, h * 0.035f, col::text);

    g_renderer->draw(g_curves, /*overlay_rotation_deg=*/0);
}

void App::init_vulkan()
{
    g_surface  = new AndroidSurfaceProvider(state_->window);
    g_assets   = new AndroidAssetReader(state_->activity->assetManager);
    g_renderer = new Renderer(*g_surface, *g_assets);
    pin_frame_rate(state_->window);
    LOGI("scanersito canvas initialised (%ux%u)", g_renderer->width(),
         g_renderer->height());
}

void App::destroy_vulkan()
{
    delete g_renderer; g_renderer = nullptr;
    delete g_surface;  g_surface  = nullptr;
    delete g_assets;   g_assets   = nullptr;
}

void App::handle_cmd(android_app* app, int32_t cmd)
{
    auto* self = reinterpret_cast<App*>(app->userData);
    switch (cmd) {
        case APP_CMD_INIT_WINDOW:
            if (app->window) self->init_vulkan();
            break;
        case APP_CMD_TERM_WINDOW:
            self->destroy_vulkan();
            break;
        default:
            break;
    }
}
