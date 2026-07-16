#include "app.hh"

#include "android_platform.hh" // engine seam impls (from the submodule)
#include "canvas.hh"
#include "font.hh"             // curve font (FreeType) — fallback text path
#include "msdf.hh"             // MSDF atlas font — the quality text path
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
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

// Platform seam objects must outlive the Renderer that references them.
static AndroidSurfaceProvider* g_surface  = nullptr;
static AndroidAssetReader*     g_assets   = nullptr;
static Renderer*               g_renderer = nullptr;
static std::vector<float>      g_curves;
static std::vector<float>      g_msdf_quads;

// Fonts persist across window recreations (app switch): metrics stay valid,
// only the GPU atlas upload must be redone per Renderer (see init_fonts).
static Font     g_font;            // curve path: real vector glyphs
static bool     g_font_ok = false;
static MsdfFont g_msdf;            // atlas path: crisp text at any size
static bool     g_msdf_ok = false;

static constexpr const char* kFontRegular = "fonts/NewCMSans10-Regular.otf";
static constexpr const char* kFontBold    = "fonts/NewCMSans10-Bold.otf";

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

// Build (or re-hydrate) the fonts and hand the MSDF atlas to the renderer.
// First launch bakes the atlas from the OTFs (FreeType + msdfgen) and caches
// it in the app's private data dir; later launches load the cache in ms.
static void init_fonts(android_app* state)
{
    if (!g_font_ok) {
        std::vector<uint8_t> bytes;
        if (g_assets->read(kFontRegular, bytes))
            g_font_ok = g_font.loadFromMemory(bytes.data(), bytes.size());
        if (!g_font_ok)
            LOGE("curve font load failed (%s) — using stroke fallback", kFontRegular);
    }

    std::string cache = std::string(state->activity->internalDataPath) +
                        "/msdf_cache.bin";

    if (!g_msdf.valid()) {
        if (g_msdf.generate(*g_assets, kFontRegular, cache.c_str())) {
            bool added = false;
            if (!g_msdf.hasStyle(FontStyle::Bold)) {
                g_msdf.ensureAtlasLoaded(cache.c_str()); // no-op after a fresh bake
                added = g_msdf.addStyle(*g_assets, kFontBold, FontStyle::Bold);
            }
            if (added)
                g_msdf.saveCache(cache.c_str());
        } else {
            LOGE("MSDF atlas generation failed — text stays on the curve path");
        }
    } else {
        // Window was recreated: metrics survived, but the CPU pixels were
        // released after the previous upload — re-read them for initMsdf.
        g_msdf.ensureAtlasLoaded(cache.c_str());
    }

    g_msdf_ok = g_msdf.valid() && g_msdf.atlasResident();
    if (g_msdf_ok) {
        g_renderer->initMsdf(g_msdf);
        g_msdf.releaseAtlasPixels(); // ~MBs; the GPU has it now
        // If the pipeline didn't come up (e.g. missing msdf shaders), keep
        // text on the curve path instead of routing it into a dead end.
        g_msdf_ok = g_renderer->msdfReady();
        LOGI("MSDF atlas %s (%ux%u)", g_msdf_ok ? "ready" : "UNAVAILABLE",
             g_msdf.atlasW(), g_msdf.atlasH());
    }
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
    float W = static_cast<float>(g_renderer->width());
    float H = static_cast<float>(g_renderer->height());

    // System-bar insets: the glue keeps contentRect at the window area NOT
    // covered by the status/navigation bars (APP_CMD_CONTENT_RECT_CHANGED).
    // An empty rect means "no report yet" — assume no insets.
    const ARect& cr = state_->contentRect;
    float insetT = 0, insetB = 0, insetL = 0, insetR = 0;
    if (cr.right > cr.left && cr.bottom > cr.top) {
        insetL = static_cast<float>(cr.left);
        insetT = static_cast<float>(cr.top);
        insetR = W - static_cast<float>(cr.right);
        insetB = H - static_cast<float>(cr.bottom);
    }

    g_curves.clear();
    g_msdf_quads.clear();

    Canvas canvas(g_curves, g_renderer->width(), g_renderer->height(),
                  g_font_ok ? &g_font : nullptr, insetT, insetB, insetL, insetR);
    if (g_msdf_ok)
        canvas.useMsdf(&g_msdf, &g_msdf_quads);

    canvas.clear(col::bg);

    // Everything lays out inside the safe content area (canvas.left/top/w/h),
    // recomputed every frame — bars can never overlap the UI.
    float x = canvas.left(), y = canvas.top();
    float w = canvas.w(),    h = canvas.h();

    // Header bar.
    canvas.rect(x, y, w, h * 0.08f, col::panel);
    canvas.textStyled("SCANERSITO", x + w * 0.05f, y + h * 0.025f, h * 0.03f,
                      col::text, FontStyle::Bold);

    // Item list area placeholder.
    canvas.text("SIN VENTA ACTIVA", x + w * 0.05f, y + h * 0.45f, h * 0.025f,
                col::text);

    // Total bar at the bottom — the number goes through core::Money.
    core::Money total = core::Money::from_minor(0);
    std::string line  = "TOTAL  S/ " + total.to_string();
    canvas.rect(x, canvas.bottom() - h * 0.10f, w, h * 0.10f, col::panel);
    canvas.textStyled(line, x + w * 0.05f, canvas.bottom() - h * 0.07f,
                      h * 0.035f, col::text, FontStyle::Bold);

    g_renderer->draw(g_curves, /*overlay_rotation_deg=*/0,
                     /*images=*/{}, /*foregroundImages=*/{}, g_msdf_quads);
}

void App::init_vulkan()
{
    g_surface  = new AndroidSurfaceProvider(state_->window);
    g_assets   = new AndroidAssetReader(state_->activity->assetManager);
    g_renderer = new Renderer(*g_surface, *g_assets);
    pin_frame_rate(state_->window);
    init_fonts(state_);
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
