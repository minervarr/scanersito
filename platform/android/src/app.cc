#include "app.hh"

#include "usb_host.hh"

#include "android_platform.hh" // engine seam impls (from the submodule)
#include "canvas.hh"
#include "font.hh"
#include "msdf.hh"
#include "renderer.hh"

#include "text_util.hh" // truncateToWidth

#include "core/barcode.hpp"
#include "core/money.hpp"
#include "net/remote_backend.hpp"
#include "scanner/usb_scanner.hpp"

#include <android/input.h>
#include <android/keycodes.h>
#include <android/log.h>
#include <android/native_window.h>

#include <dlfcn.h>

#include <cstdio>
#include <fstream>

#define LOG_TAG "scanersito"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

// ── rendering globals (must outlive the Renderer that references them) ──────
static AndroidSurfaceProvider* g_surface  = nullptr;
static AndroidAssetReader*     g_assets   = nullptr;
static Renderer*               g_renderer = nullptr;
static std::vector<float>      g_curves;
static std::vector<float>      g_msdf_quads;

static Font     g_font;
static bool     g_font_ok = false;
static MsdfFont g_msdf;
static bool     g_msdf_ok = false;

// The "papel y tinta" serif trio — identical to the desktop GUI.
static constexpr const char* kFontRegular = "fonts/NewCM10-Book.otf";
static constexpr const char* kFontBold    = "fonts/NewCM10-Bold.otf";
static constexpr const char* kFontItalic  = "fonts/NewCM10-BookItalic.otf";

// The LS2208 over USB OTG, driven with the SAME UsbScanner as the PC.
static std::unique_ptr<scanner::UsbScanner> g_scanner;

using gui::money;
using gui::paper_button;
using gui::rule;
namespace pal = gui::pal;

// Pin the window to 30fps (FIXED_SOURCE, seamless-only) so LTPO displays
// don't hunt refresh modes — same rationale as the engine's demo host.
static void pin_frame_rate(ANativeWindow* window)
{
    using WithStrategyFn = int32_t (*)(ANativeWindow*, float, int8_t, int8_t);
    auto fn_ex = reinterpret_cast<WithStrategyFn>(
        dlsym(RTLD_DEFAULT, "ANativeWindow_setFrameRateWithChangeStrategy"));
    if (fn_ex) {
        fn_ex(window, 30.0f, 1, 0);
        return;
    }
    using SetFrameRateFn = int32_t (*)(ANativeWindow*, float, int8_t);
    auto fn = reinterpret_cast<SetFrameRateFn>(
        dlsym(RTLD_DEFAULT, "ANativeWindow_setFrameRate"));
    if (fn)
        fn(window, 30.0f, 1);
}

// Build (or re-hydrate) the fonts and hand the MSDF atlas to the renderer.
// First launch bakes the atlas from the OTFs and caches it in the app's
// private dir; later launches load the cache in milliseconds.
static void init_fonts(android_app* state)
{
    if (!g_font_ok) {
        std::vector<uint8_t> bytes;
        if (g_assets->read(kFontRegular, bytes))
            g_font_ok = g_font.loadFromMemory(bytes.data(), bytes.size());
        if (!g_font_ok)
            LOGE("curve font load failed (%s) — stroke fallback", kFontRegular);
    }

    // Per-face-set cache name: the old sans bake must never be loaded.
    std::string cache = std::string(state->activity->internalDataPath) +
                        "/msdf_serif_cache.bin";

    if (!g_msdf.valid()) {
        if (g_msdf.generate(*g_assets, kFontRegular, cache.c_str())) {
            bool added = false;
            if (!g_msdf.hasStyle(FontStyle::Bold)) {
                g_msdf.ensureAtlasLoaded(cache.c_str());
                added |= g_msdf.addStyle(*g_assets, kFontBold, FontStyle::Bold);
            }
            if (!g_msdf.hasStyle(FontStyle::Italic)) {
                g_msdf.ensureAtlasLoaded(cache.c_str());
                added |= g_msdf.addStyle(*g_assets, kFontItalic, FontStyle::Italic);
            }
            if (added)
                g_msdf.saveCache(cache.c_str());
        } else {
            LOGE("MSDF atlas generation failed — curve text only");
        }
    } else {
        g_msdf.ensureAtlasLoaded(cache.c_str());
    }

    g_msdf_ok = g_msdf.valid() && g_msdf.atlasResident();
    if (g_msdf_ok) {
        g_renderer->initMsdf(g_msdf);
        g_msdf.releaseAtlasPixels();
        g_msdf_ok = g_renderer->msdfReady();
        LOGI("MSDF atlas %s (%ux%u)", g_msdf_ok ? "ready" : "UNAVAILABLE",
             g_msdf.atlasW(), g_msdf.atlasH());
    }
}

// ── App ─────────────────────────────────────────────────────────────────────

App::App(android_app* state) : state_(state)
{
    state_->userData     = this;
    state_->onAppCmd     = handle_cmd;
    state_->onInputEvent = handle_input;

    if (load_config()) {
        backend_ = std::make_unique<net::RemoteBackend>(cfg_url_, cfg_token_);
        screen_  = Screen::Sale;
        set_status("Conectado a " + cfg_url_ + " como " + cfg_name_, 0);
    } else {
        set_status("Ingresa la IP del servidor", 0);
    }
}

App::~App()
{
    g_scanner.reset();
    usbhost::release_device(state_);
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
        if (g_renderer) {
            poll_scanner();
            draw_frame();
        }
    }
}

// ── input plumbing ──────────────────────────────────────────────────────────

int32_t App::handle_input(android_app* app, AInputEvent* event)
{
    auto* self = reinterpret_cast<App*>(app->userData);
    int32_t type = AInputEvent_getType(event);

    if (type == AINPUT_EVENT_TYPE_MOTION) {
        int32_t action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
        float   x = AMotionEvent_getX(event, 0);
        float   y = AMotionEvent_getY(event, 0);
        // Track the finger for letterpress press feedback on buttons.
        if (action == AMOTION_EVENT_ACTION_DOWN ||
            action == AMOTION_EVENT_ACTION_MOVE) {
            self->ptr_ = { x, y, true };
        } else if (action == AMOTION_EVENT_ACTION_UP) {
            self->tap(x, y);
            self->ptr_ = { -1, -1, false }; // touch has no hover after lift
        } else if (action == AMOTION_EVENT_ACTION_CANCEL) {
            self->ptr_ = { -1, -1, false };
        }
        return 1;
    }

    if (type == AINPUT_EVENT_TYPE_KEY &&
        AKeyEvent_getAction(event) == AKEY_EVENT_ACTION_DOWN) {
        int32_t kc = AKeyEvent_getKeyCode(event);
        if (kc == AKEYCODE_BACK)
            return 0; // let the system close the app
        self->key(kc);
        return 1;
    }
    return 0;
}

void App::tap(float x, float y)
{
    for (const Hit& h : hits_)
        if (h.contains(x, y)) {
            act(h.action);
            return;
        }
}

// HID keys: works for OTG keyboards AND for scanners configured as keyboard
// wedge — the raw-USB LS2208 path arrives through poll_scanner() instead.
void App::key(int keycode)
{
    char c = 0;
    if (keycode >= AKEYCODE_0 && keycode <= AKEYCODE_9)
        c = static_cast<char>('0' + (keycode - AKEYCODE_0));
    else if (keycode >= AKEYCODE_NUMPAD_0 && keycode <= AKEYCODE_NUMPAD_9)
        c = static_cast<char>('0' + (keycode - AKEYCODE_NUMPAD_0));
    else if (keycode == AKEYCODE_PERIOD || keycode == AKEYCODE_NUMPAD_DOT)
        c = '.';
    else if (keycode == AKEYCODE_SEMICOLON)
        c = ':';

    // Letters, for the registration form via an OTG keyboard.
    if (!c && keycode >= AKEYCODE_A && keycode <= AKEYCODE_Z)
        c = static_cast<char>('A' + (keycode - AKEYCODE_A));
    if (!c && keycode == AKEYCODE_SPACE)
        c = ' ';

    bool enter = keycode == AKEYCODE_ENTER || keycode == AKEYCODE_NUMPAD_ENTER;
    bool del   = keycode == AKEYCODE_DEL;

    switch (screen_) {
        case Screen::Connect:
            if (c && (c == '.' || c == ':' || (c >= '0' && c <= '9')))
                ip_input_.push_back(c);
            if (del && !ip_input_.empty()) ip_input_.pop_back();
            if (enter) try_connect();
            break;
        case Screen::Form:
            if (c)     form_char(c);
            if (del) {
                std::string& f = form_price_focused_ ? form_price_ : form_name_;
                if (!f.empty()) f.pop_back();
            }
            if (enter) save_form();
            break;
        case Screen::Qty: {
            std::string& field = qty_cost_focused_ ? qty_cost_ : qty_input_;
            if ((c >= '0' && c <= '9') ||
                ((c == '.' || c == ',') && qty_cost_focused_))
                field.push_back(c);
            if (del && !field.empty()) field.pop_back();
            if (enter) confirm_qty();
            break;
        }
        default: // Sale & Intake: digits build the barcode, Enter submits
            if (c >= '0' && c <= '9') scan_buffer_.push_back(c);
            if (del && !scan_buffer_.empty()) scan_buffer_.pop_back();
            if (enter && !scan_buffer_.empty()) {
                std::string code;
                code.swap(scan_buffer_);
                submit_barcode(code);
            }
            break;
    }
}

void App::act(int action)
{
    if (screen_ == Screen::Connect) {
        if (action >= 0 && action <= 9)
            ip_input_.push_back(static_cast<char>('0' + action));
        else if (action == ActDot)   ip_input_.push_back('.');
        else if (action == ActColon) ip_input_.push_back(':');
        else if (action == ActBackspace && !ip_input_.empty())
            ip_input_.pop_back();
        else if (action == ActConnect)
            try_connect();
        return;
    }

    if (screen_ == Screen::Form) {
        if (action >= ActCharBase)         form_char(static_cast<char>(action - ActCharBase));
        else if (action == ActBackspace) {
            std::string& f = form_price_focused_ ? form_price_ : form_name_;
            if (!f.empty()) f.pop_back();
        }
        else if (action == ActFieldName)   form_price_focused_ = false;
        else if (action == ActFieldPrice)  form_price_focused_ = true;
        else if (action == ActSave)        save_form();
        else if (action == ActFormCancel) {
            screen_ = Screen::Intake;
            set_status("Registro cancelado", 2);
        }
        return;
    }

    if (screen_ == Screen::Qty) {
        std::string& field = qty_cost_focused_ ? qty_cost_ : qty_input_;
        if (action >= ActCharBase) {
            char c = static_cast<char>(action - ActCharBase);
            if ((c >= '0' && c <= '9') ||
                ((c == '.' || c == ',') && qty_cost_focused_))
                field.push_back(c);
        }
        else if (action == ActBackspace && !field.empty()) field.pop_back();
        else if (action == ActFieldQty)   qty_cost_focused_ = false;
        else if (action == ActFieldCost)  qty_cost_focused_ = true;
        else if (action == ActQtyOk)      confirm_qty();
        else if (action == ActFormCancel) {
            screen_ = Screen::Intake;
            set_status("Ingreso cancelado", 2);
        }
        return;
    }

    // Any action other than the second reconnect tap disarms it.
    if (action != ActReconnect)
        reconnect_arm_ = false;

    switch (action) {
        case ActMode:
            screen_ = (screen_ == Screen::Sale) ? Screen::Intake : Screen::Sale;
            set_status(screen_ == Screen::Sale
                           ? "Modo VENTA"
                           : "Modo INGRESO: escanea para registrar/abastecer", 0);
            return;
        case ActReconnect:
            if (!reconnect_arm_) {
                reconnect_arm_ = true;
                set_status("Toca el nombre otra vez para cambiar de servidor", 2);
            } else {
                // Note: re-registering later takes a NEW movil-N name; the
                // old device row stays on the server (cleanup = future work).
                std::remove(config_path().c_str());
                backend_.reset();
                cart_ = core::Cart{};
                cfg_url_.clear(); cfg_token_.clear(); cfg_name_.clear();
                ip_input_.clear();
                reconnect_arm_ = false;
                screen_ = Screen::Connect;
                set_status("Ingresa la IP del servidor", 0);
            }
            return;
        case ActPayCash:    complete_sale("cash"); break;
        case ActPayYape:    complete_sale("yape"); break;
        case ActCancelSale:
            if (!cart_.empty()) {
                cart_ = core::Cart{};
                set_status("Venta cancelada", 2);
            }
            break;
        case ActUsb:        try_open_scanner(true); break;
        default:
            if (action >= ActRowBase) {
                size_t line = static_cast<size_t>(action - ActRowBase) + 1;
                if (line <= cart_.lines().size()) {
                    int64_t q = cart_.lines()[line - 1].quantity;
                    if (q > 1) cart_.set_quantity(line, q - 1);
                    else       cart_.remove(line);
                    bump_sale_anim(0); // total changed; nothing new to settle
                }
            }
            break;
    }
}

void App::bump_sale_anim(size_t line)
{
    if (line > 0) {
        settle_line_ = line;
        settle_      = AnimatedFloat(1.0f);
        settle_.set(0.0f, 0.35f, easeInOutCubic);
    }
    rule_anim_ = AnimatedFloat(0.0f);
    rule_anim_.set(1.0f, 0.25f, easeInOutCubic);
}

// ── flows ───────────────────────────────────────────────────────────────────

void App::try_connect()
{
    if (ip_input_.empty()) {
        set_status("Escribe la IP del servidor (ej. 192.168.1.10)", 2);
        return;
    }
    std::string url = "http://" + ip_input_;
    if (ip_input_.find(':') == std::string::npos)
        url += ":7350";

    try {
        // First free name wins: movil-1, movil-2, ...
        for (int i = 1; i <= 9; ++i) {
            std::string name = "movil-" + std::to_string(i);
            auto creds = net::RemoteBackend::register_device(url, name, "sale_point");
            if (!creds)
                continue; // taken — try the next
            cfg_url_   = url;
            cfg_token_ = creds->token;
            cfg_name_  = name;
            save_config();
            backend_ = std::make_unique<net::RemoteBackend>(cfg_url_, cfg_token_);
            screen_  = Screen::Sale;
            set_status("Conectado como " + name, 1);
            return;
        }
        set_status("Todos los nombres movil-1..9 ocupados en ese servidor", 3);
    } catch (const core::BackendError& e) {
        set_status(e.what(), 3);
    }
}

void App::submit_barcode(const std::string& code)
{
    if (!backend_) return;
    try {
        auto product = backend_->lookup_product(code);

        if (screen_ == Screen::Intake) {
            // Building the inventory: unknown -> register it right here;
            // known -> straight to "how many arrived?".
            if (!product) {
                form_barcode_       = code;
                form_name_.clear();
                form_price_.clear();
                form_price_focused_ = false;
                screen_             = Screen::Form;
                set_status("Nuevo producto " + code, 0);
            } else {
                qty_product_name_ = product->name;
                form_barcode_     = code;
                qty_input_.clear();
                qty_cost_.clear();
                qty_cost_focused_ = false;
                screen_ = Screen::Qty;
                set_status("Stock actual: " +
                           std::to_string(product->stock_cached), 0);
            }
            return;
        }

        // Sale mode.
        if (!product) {
            set_status("No registrado: " + code + " (usa modo INGRESO)", 2);
            return;
        }
        if (!product->is_active) {
            set_status("Retirado del catalogo: " + product->name, 2);
            return;
        }
        if (!product->current_price) {
            set_status("Sin precio: " + product->name, 2);
            return;
        }
        auto out = cart_.add(*product, code);
        for (size_t i = 0; i < cart_.lines().size(); ++i)
            if (cart_.lines()[i].product_id == product->id)
                bump_sale_anim(i + 1); // settle highlight + total rule
        if (out.stock_warning)
            set_status(product->name + " — stock " +
                       std::to_string(product->stock_cached) + ", se vende igual", 2);
        else
            set_status("+ " + product->name, 1);
    } catch (const core::BackendError& e) {
        set_status(e.what(), 3);
    } catch (const std::exception& e) {
        set_status(e.what(), 3);
    }
}

void App::form_char(char c)
{
    if (form_price_focused_) {
        if ((c >= '0' && c <= '9') || c == '.' || c == ',')
            form_price_.push_back(c); // Money::parse takes both separators
    } else if (form_name_.size() < 40) {
        form_name_.push_back(c);
    }
}

void App::save_form()
{
    if (form_name_.empty()) {
        set_status("Falta el nombre", 2);
        return;
    }
    auto price = core::Money::parse(form_price_);
    if (!form_price_.empty() && !price) {
        set_status("Precio invalido (ej. 3.50)", 2);
        return;
    }
    try {
        backend_->register_product(form_name_, "", "", 0, "", form_barcode_, price);
        log_intake("REG  " + form_name_ +
                   (price ? "  " + money(*price) : "  (sin precio)"));
        qty_product_name_ = form_name_;
        qty_input_.clear();
        qty_cost_.clear();
        qty_cost_focused_ = false;
        screen_ = Screen::Qty;
        set_status("Registrado. Cuantos llegaron?", 1);
    } catch (const core::BackendError& e) {
        set_status(e.what(), 3);
    }
}

void App::confirm_qty()
{
    int64_t qty = qty_input_.empty() ? 1 : std::strtoll(qty_input_.c_str(), nullptr, 10);
    if (qty < 1) {
        set_status("Cantidad invalida", 2);
        return;
    }
    std::optional<core::Money> cost;
    if (!qty_cost_.empty()) {
        cost = core::Money::parse(qty_cost_);
        if (!cost) {
            set_status("Costo invalido (ej. 2.80)", 2);
            return;
        }
    }
    try {
        auto p = backend_->intake(form_barcode_, qty, "movil", cost);
        if (p) {
            log_intake("+" + std::to_string(qty) + "  " + p->name +
                       "  (stock " + std::to_string(p->stock_cached) + ")");
            set_status(p->name + ": stock " + std::to_string(p->stock_cached), 1);
        }
        screen_ = Screen::Intake;
    } catch (const core::BackendError& e) {
        set_status(e.what(), 3);
    }
}

void App::log_intake(const std::string& line)
{
    intake_log_.insert(intake_log_.begin(), line);
    if (intake_log_.size() > 10)
        intake_log_.resize(10);
}

void App::complete_sale(const char* payment_code)
{
    if (cart_.empty()) {
        set_status("Nada escaneado todavia", 2);
        return;
    }
    core::SaleRequest request;
    request.payment_code = payment_code;
    for (const auto& l : cart_.lines()) {
        core::SalesService::RecordedItem item;
        item.product_id   = l.product_id;
        item.product_name = l.product_name;
        item.quantity     = l.quantity;
        item.unit_price   = l.unit_price;
        request.items.push_back(std::move(item));
    }
    try {
        auto receipt = backend_->record_sale(request);
        cart_ = core::Cart{};
        set_status("VENTA #" + std::to_string(receipt.sale.id) + " COBRADA  " +
                   money(receipt.sale.total), 1);
    } catch (const core::BackendError& e) {
        set_status(e.what(), 3); // cart intact — retry or cancel
    }
}

void App::try_open_scanner(bool user_initiated)
{
    g_scanner.reset();
    usbhost::release_device(state_);
    scanner_open_ = false;

    auto fd = usbhost::acquire_device_fd(state_, scanner::UsbScanner::ZEBRA_VID);
    if (fd.need_permission) {
        set_status("Acepta el permiso USB y toca [USB] de nuevo", 2);
        return;
    }
    if (fd.fd < 0) {
        if (user_initiated)
            set_status("Escaner: " + fd.error, 2);
        return;
    }

    g_scanner = std::make_unique<scanner::UsbScanner>(false);
    std::string error;
    if (!g_scanner->open_fd(fd.fd, error)) {
        g_scanner.reset();
        set_status("Escaner: " + error.substr(0, error.find('\n')), 3);
        return;
    }
    scanner_open_ = true;
    set_status("Escaner USB conectado", 1);
}

void App::poll_scanner()
{
    // Scan-driven screens only — a trigger pull while typing in the Form/Qty
    // sub-screens must not yank the flow away.
    if (screen_ != Screen::Sale && screen_ != Screen::Intake)
        return;

    // Keep trying quietly (~every 2 s) until the scanner appears, so plugging
    // it in Just Works without tapping [USB].
    if (!scanner_open_) {
        static int cooldown = 0;
        if (--cooldown <= 0) {
            cooldown = 60; // frames @30fps
            try_open_scanner(false);
        }
        return;
    }
    if (!g_scanner)
        return;

    std::vector<uint8_t> packet;
    std::string          error;
    auto st = g_scanner->read_packet(packet, 5, error); // 5 ms per frame
    if (st == scanner::ReadStatus::Ok) {
        // Diagnostic trail: every packet, as hex, in logcat — and its size in
        // the status strip, so "scanner sends something unexpected" is
        // visible on the phone itself.
        char hex[3 * 64 + 1] = {};
        size_t n = packet.size() < 64 ? packet.size() : 64;
        for (size_t i = 0; i < n; ++i)
            std::snprintf(hex + i * 3, 4, "%02X ", packet[i]);
        LOGI("usb pkt %zu bytes: %s", packet.size(), hex);

        std::string code = barcode::extract_ascii(
            packet.data(), static_cast<int>(packet.size()));
        // Packets without an ASCII run are routine status/ack frames (e.g.
        // `04 10 83 ...` after our enable command) — logcat only, no UI noise.
        if (!code.empty())
            submit_barcode(code);
    } else if (st == scanner::ReadStatus::Error) {
        scanner_open_ = false;
        g_scanner.reset();
        usbhost::release_device(state_);
        set_status("Escaner desconectado", 2);
    }
}

// ── config + status ─────────────────────────────────────────────────────────

std::string App::config_path() const
{
    return std::string(state_->activity->internalDataPath) + "/client.cfg";
}

bool App::load_config()
{
    std::ifstream in(config_path());
    if (!in) return false;
    std::getline(in, cfg_url_);
    std::getline(in, cfg_token_);
    std::getline(in, cfg_name_);
    return !cfg_url_.empty() && !cfg_token_.empty();
}

void App::save_config()
{
    std::ofstream out(config_path(), std::ios::trunc);
    out << cfg_url_ << "\n" << cfg_token_ << "\n" << cfg_name_ << "\n";
}

void App::set_status(std::string message, int kind)
{
    status_      = std::move(message);
    status_kind_ = kind;
    LOGI("[status %d] %s", kind, status_.c_str());
}

// ── screens ─────────────────────────────────────────────────────────────────

void App::add_hit(float x, float y, float w, float h, int action)
{
    hits_.push_back(Hit{x, y, w, h, action});
}

void App::draw_connect(Canvas& c)
{
    float x = c.left(), y = c.top(), w = c.w(), h = c.h();
    float mx = x + w * 0.06f, cw = w * 0.88f;

    c.textStyled("Scanersito", mx, y + h * 0.030f, h * 0.032f, pal::ink,
                 FontStyle::Bold);
    c.textStyled("conectar al servidor", mx, y + h * 0.070f, h * 0.020f,
                 pal::faint, FontStyle::Italic);
    rule(c, mx, y + h * 0.100f, cw, h * 0.0022f);

    // The URL being typed; the default port is shown as a hint until typed.
    std::string shown = "http://" + ip_input_;
    if (ip_input_.find(':') == std::string::npos)
        shown += "_:7350";
    c.rect(mx, y + h * 0.125f, cw, h * 0.055f, pal::hairline);
    c.rect(mx + 2, y + h * 0.125f + 2, cw - 4, h * 0.055f - 4, pal::paper);
    c.text(shown, mx + w * 0.03f, y + h * 0.140f, h * 0.024f, pal::verde);

    c.textStyled(status_, mx, y + h * 0.200f, h * 0.019f,
                 gui::status_color(status_kind_), FontStyle::Italic);

    // Keypad: 1 2 3 / 4 5 6 / 7 8 9 / . 0 :  then  DEL | CONECTAR
    const char* keys[4][3] = { { "1", "2", "3" },
                               { "4", "5", "6" },
                               { "7", "8", "9" },
                               { ".", "0", ":" } };
    const int actions[4][3] = { { 1, 2, 3 },
                                { 4, 5, 6 },
                                { 7, 8, 9 },
                                { ActDot, 0, ActColon } };

    float gap = w * 0.04f;
    float bw  = (cw - 2 * gap) / 3.0f;
    float bh  = h * 0.095f;
    float ky  = y + h * 0.25f;

    for (int row = 0; row < 4; ++row) {
        for (int coln = 0; coln < 3; ++coln) {
            Rect r{ mx + coln * (bw + gap), ky + row * (bh + h * 0.018f),
                    bw, bh };
            paper_button(c, r, keys[row][coln], h * 0.026f, pal::hairline,
                         pal::paper, pal::ink, ptr_);
            add_hit(r.x, r.y, r.w, r.h, actions[row][coln]);
        }
    }

    float ry = ky + 4 * (bh + h * 0.018f);
    Rect del{ mx, ry, bw, bh };
    paper_button(c, del, "DEL", h * 0.020f, pal::hairline, pal::paper,
                 pal::faint, ptr_);
    add_hit(del.x, del.y, del.w, del.h, ActBackspace);

    Rect go{ mx + bw + gap, ry, cw - bw - gap, bh };
    paper_button(c, go, "CONECTAR", h * 0.022f, pal::ink, pal::ink,
                 pal::paper, ptr_);
    add_hit(go.x, go.y, go.w, go.h, ActConnect);
}

// Header shared by Sale and Intake: masthead, mode toggle, USB, status.
void App::draw_header(Canvas& c)
{
    float x = c.left(), y = c.top(), w = c.w(), h = c.h();
    float mx = x + w * 0.04f, cw = w * 0.92f;

    c.textStyled("Scanersito", mx, y + h * 0.018f, h * 0.026f, pal::ink,
                 FontStyle::Bold);

    // Device name — tap twice to change server (see ActReconnect).
    c.text(cfg_name_, x + w * 0.30f, y + h * 0.028f, h * 0.014f, pal::faint);
    add_hit(x + w * 0.28f, y, w * 0.22f, h * 0.065f, ActReconnect);

    bool sale = screen_ == Screen::Sale;
    Rect mode{ x + w * 0.52f, y + h * 0.014f, w * 0.24f, h * 0.040f };
    if (sale) // quiet outlined; INGRESO state inverts to ink like a stamp
        paper_button(c, mode, "VENTA", h * 0.017f, pal::ink, pal::paper,
                     pal::ink, ptr_);
    else
        paper_button(c, mode, "INGRESO", h * 0.017f, pal::ink, pal::ink,
                     pal::paper, ptr_);
    add_hit(mode.x, mode.y, mode.w, mode.h, ActMode);

    Rect usb{ x + w * 0.80f, y + h * 0.014f, w * 0.16f, h * 0.040f };
    paper_button(c, usb, scanner_open_ ? "usb listo" : "usb", h * 0.015f,
                 scanner_open_ ? pal::verde : pal::hairline, pal::paper,
                 scanner_open_ ? pal::verde : pal::faint, ptr_);
    add_hit(usb.x, usb.y, usb.w, usb.h, ActUsb);

    rule(c, mx, y + h * 0.066f, cw, h * 0.0022f);
    c.textStyled(status_, mx, y + h * 0.076f, h * 0.017f,
                 gui::status_color(status_kind_), FontStyle::Italic);
}

// A 4-row numeric pad (1-9 / . 0 DEL) used by the Qty screen.
void App::draw_numpad(Canvas& c, float py, float area_h)
{
    float x = c.left(), w = c.w();
    const char* keys[4][3]    = { { "1", "2", "3" }, { "4", "5", "6" },
                                  { "7", "8", "9" }, { ".", "0", "DEL" } };
    float gap = w * 0.04f;
    float bw  = (w - w * 0.12f - 2 * gap) / 3.0f;
    float bh  = area_h / 4.6f;
    for (int row = 0; row < 4; ++row)
        for (int coln = 0; coln < 3; ++coln) {
            const char* k = keys[row][coln];
            Rect r{ x + w * 0.06f + coln * (bw + gap), py + row * (bh * 1.15f),
                    bw, bh };
            paper_button(c, r, k, bh * 0.30f, pal::hairline, pal::paper,
                         k[1] ? pal::faint : pal::ink, ptr_);
            int action = (k[1] == 0 && k[0] == '.')
                             ? ActCharBase + '.'
                             : (k[1] == 0 ? ActCharBase + k[0] : ActBackspace);
            add_hit(r.x, r.y, r.w, r.h, action);
        }
}

void App::draw_sale(Canvas& c)
{
    float x = c.left(), y = c.top(), w = c.w(), h = c.h();
    float mx = x + w * 0.04f, cw = w * 0.92f;
    draw_header(c);

    // The ledger (tap a line to remove one unit).
    float listY = y + h * 0.115f;
    float rowH  = h * 0.052f;
    size_t max_rows = 11;
    const auto& lines = cart_.lines();
    size_t first = lines.size() > max_rows ? lines.size() - max_rows : 0;
    for (size_t i = first; i < lines.size(); ++i) {
        const auto& l  = lines[i];
        float       ry = listY + (i - first) * rowH;

        // Settle: the freshly scanned line fades from green-tinted paper.
        if (settle_line_ == i + 1 && settle_.value() > 0.001f)
            c.rect(mx - w * 0.01f, ry, cw + w * 0.02f, rowH * 0.94f,
                   gui::mix(pal::paper, pal::settle, settle_.value()));

        std::string name = truncateToWidth(c, l.product_name, cw * 0.58f,
                                           rowH * 0.38f, FontStyle::Roman);
        c.text(name, mx, ry + rowH * 0.10f, rowH * 0.38f, pal::ink);

        char qty[48];
        std::snprintf(qty, sizeof(qty), "%lld x %s",
                      static_cast<long long>(l.quantity),
                      money(l.unit_price).c_str());
        c.text(qty, mx, ry + rowH * 0.56f, rowH * 0.26f, pal::faint);
        c.textRight(money(l.line_total()), mx + cw, ry + rowH * 0.24f,
                    rowH * 0.38f, pal::ink);
        add_hit(mx - w * 0.01f, ry, cw + w * 0.02f, rowH * 0.92f,
                ActRowBase + static_cast<int>(i));

        rule(c, mx, ry + rowH * 0.94f, cw, h * 0.0014f);
    }
    if (lines.empty())
        c.textStyled("Escanee un producto...", mx, listY + h * 0.02f,
                     h * 0.022f, pal::faint, FontStyle::Italic);

    // Scan buffer (typed digits awaiting Enter).
    if (!scan_buffer_.empty())
        c.text("codigo:  " + scan_buffer_, mx, y + h * 0.685f, h * 0.022f,
               pal::verde);

    // Payments: EFECTIVO is the ink-filled primary, like the desktop.
    float gap = w * 0.03f;
    float bw  = (cw - 2 * gap) / 3.0f;
    float bh  = h * 0.080f;
    float by  = y + h * 0.735f;
    struct Btn { const char* label; bool primary; Color tone; int action; };
    const Btn btns[3] = {
        { "EFECTIVO", true,  pal::ink,   ActPayCash },
        { "YAPE",     false, pal::ink,   ActPayYape },
        { "CANCELAR", false, pal::lacre, ActCancelSale },
    };
    for (int i = 0; i < 3; ++i) {
        Rect r{ mx + i * (bw + gap), by, bw, bh };
        if (btns[i].primary)
            paper_button(c, r, btns[i].label, h * 0.021f, pal::ink, pal::ink,
                         pal::paper, ptr_);
        else
            paper_button(c, r, btns[i].label, h * 0.021f, btns[i].tone,
                         pal::paper, btns[i].tone, ptr_);
        add_hit(r.x, r.y, r.w, r.h, btns[i].action);
    }

    // The sum, ruled like a receipt foot; the thick rule draws in on change.
    rule(c, mx, c.bottom() - h * 0.118f, cw, h * 0.0022f);
    c.rect(mx, c.bottom() - h * 0.112f, cw * rule_anim_.value(), h * 0.0044f,
           pal::ink);
    c.textStyled("TOTAL", mx, c.bottom() - h * 0.082f, h * 0.030f, pal::ink,
                 FontStyle::Bold);
    c.textRight(money(cart_.total()), mx + cw, c.bottom() - h * 0.090f,
                h * 0.042f, pal::verde);
}

void App::draw_intake(Canvas& c)
{
    float x = c.left(), y = c.top(), w = c.w(), h = c.h();
    draw_header(c);

    float mx = x + w * 0.04f, cw = w * 0.92f;

    c.textStyled("Ingreso de mercaderia", mx, y + h * 0.125f, h * 0.026f,
                 pal::ambar, FontStyle::Bold);
    c.textStyled("nuevos se registran, conocidos suman stock", mx,
                 y + h * 0.165f, h * 0.016f, pal::faint, FontStyle::Italic);
    rule(c, mx, y + h * 0.195f, cw, h * 0.0016f);

    // Recent activity, newest first — ledger lines.
    float rowY = y + h * 0.225f;
    for (const std::string& line : intake_log_) {
        c.text(line, mx + w * 0.01f, rowY, h * 0.019f, pal::ink);
        rowY += h * 0.036f;
    }
    if (intake_log_.empty())
        c.textStyled("Sin movimientos todavia", mx + w * 0.01f, rowY,
                     h * 0.019f, pal::faint, FontStyle::Italic);

    if (!scan_buffer_.empty())
        c.text("codigo:  " + scan_buffer_, mx, y + h * 0.62f, h * 0.022f,
               pal::verde);
}

// Paper field: hairline box, ink border when focused, caret while focused.
static void paper_field(Canvas& c, App* self, Rect r, const std::string& text,
                        bool focused, int action)
{
    c.rect(r.x, r.y, r.w, r.h, focused ? gui::pal::ink : gui::pal::hairline);
    float bw = focused ? 2.5f : 1.5f;
    c.rect(r.x + bw, r.y + bw, r.w - 2 * bw, r.h - 2 * bw, gui::pal::paper);
    c.text(text + (focused ? "_" : ""), r.x + r.w * 0.04f,
           r.y + r.h * 0.26f, r.h * 0.44f, gui::pal::ink);
    (void)self;
}

void App::draw_form(Canvas& c)
{
    float x = c.left(), y = c.top(), w = c.w(), h = c.h();
    float mx = x + w * 0.05f, cw = w * 0.90f;

    c.textStyled("Nuevo producto", mx, y + h * 0.028f, h * 0.028f, pal::ink,
                 FontStyle::Bold);
    c.textRight(form_barcode_, mx + cw, y + h * 0.038f, h * 0.016f, pal::faint);
    rule(c, mx, y + h * 0.066f, cw, h * 0.0022f);
    c.textStyled(status_, mx, y + h * 0.075f, h * 0.016f,
                 gui::status_color(status_kind_), FontStyle::Italic);

    bool nameF = !form_price_focused_;
    c.text("nombre", mx, y + h * 0.102f, h * 0.015f, pal::faint);
    Rect nameR{ mx, y + h * 0.122f, cw, h * 0.050f };
    paper_field(c, this, nameR, form_name_, nameF, ActFieldName);
    add_hit(nameR.x, nameR.y, nameR.w, nameR.h, ActFieldName);

    c.text("precio (S/)", mx, y + h * 0.187f, h * 0.015f, pal::faint);
    Rect priceR{ mx, y + h * 0.207f, cw * 0.48f, h * 0.050f };
    paper_field(c, this, priceR, form_price_, form_price_focused_, ActFieldPrice);
    add_hit(priceR.x, priceR.y, priceR.w, priceR.h, ActFieldPrice);

    // Keyboard: QWERTY for the name, digits row included; price uses it too.
    const char* rows[4] = { "1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM." };
    float kbY  = y + h * 0.30f;
    float bh   = h * 0.062f;
    for (int r = 0; r < 4; ++r) {
        int   n   = static_cast<int>(std::string(rows[r]).size());
        float gap = w * 0.012f;
        float bw  = (w * 0.94f - (n - 1) * gap) / n;
        float bx0 = x + (w - (n * bw + (n - 1) * gap)) / 2.0f;
        for (int i = 0; i < n; ++i) {
            char        ch  = rows[r][i];
            std::string lab(1, ch);
            Rect kr{ bx0 + i * (bw + gap), kbY + r * (bh * 1.14f), bw, bh };
            paper_button(c, kr, lab, bh * 0.34f, pal::hairline, pal::paper,
                         pal::ink, ptr_);
            add_hit(kr.x, kr.y, kr.w, kr.h, ActCharBase + ch);
        }
    }
    // Space + DEL row.
    float ry = kbY + 4 * (bh * 1.14f);
    Rect space{ mx, ry, w * 0.60f, bh };
    paper_button(c, space, "espacio", bh * 0.28f, pal::hairline, pal::paper,
                 pal::faint, ptr_);
    add_hit(space.x, space.y, space.w, space.h, ActCharBase + ' ');
    Rect del{ x + w * 0.68f, ry, w * 0.27f, bh };
    paper_button(c, del, "DEL", bh * 0.28f, pal::hairline, pal::paper,
                 pal::faint, ptr_);
    add_hit(del.x, del.y, del.w, del.h, ActBackspace);

    // GUARDAR (primary) / CANCELAR.
    float by = c.bottom() - h * 0.105f;
    Rect save{ mx, by, w * 0.55f, h * 0.075f };
    paper_button(c, save, "GUARDAR", h * 0.021f, pal::ink, pal::ink,
                 pal::paper, ptr_);
    add_hit(save.x, save.y, save.w, save.h, ActSave);
    Rect cancel{ x + w * 0.64f, by, w * 0.31f, h * 0.075f };
    paper_button(c, cancel, "CANCELAR", h * 0.019f, pal::lacre, pal::paper,
                 pal::lacre, ptr_);
    add_hit(cancel.x, cancel.y, cancel.w, cancel.h, ActFormCancel);
}

void App::draw_qty(Canvas& c)
{
    float x = c.left(), y = c.top(), w = c.w(), h = c.h();
    float mx = x + w * 0.05f, cw = w * 0.90f;

    c.textStyled("Cantidad recibida", mx, y + h * 0.035f, h * 0.028f, pal::ink,
                 FontStyle::Bold);
    c.textStyled(qty_product_name_, mx, y + h * 0.082f, h * 0.021f, pal::verde,
                 FontStyle::Italic);
    rule(c, mx, y + h * 0.115f, cw, h * 0.0022f);
    c.textStyled(status_, mx, y + h * 0.125f, h * 0.016f,
                 gui::status_color(status_kind_), FontStyle::Italic);

    // CANTIDAD and COSTO side by side; tap to switch which one the pad edits.
    bool costF = qty_cost_focused_;
    c.text("cantidad", mx, y + h * 0.160f, h * 0.014f, pal::faint);
    Rect qtyR{ mx, y + h * 0.180f, cw * 0.46f, h * 0.060f };
    paper_field(c, this, qtyR, qty_input_.empty() ? "1" : qty_input_, !costF,
                ActFieldQty);
    add_hit(qtyR.x, qtyR.y, qtyR.w, qtyR.h, ActFieldQty);

    c.text("costo unit. (opcional)", mx + cw * 0.53f, y + h * 0.160f,
           h * 0.014f, pal::faint);
    Rect costR{ mx + cw * 0.53f, y + h * 0.180f, cw * 0.47f, h * 0.060f };
    paper_field(c, this, costR, qty_cost_.empty() ? "-" : "S/ " + qty_cost_,
                costF, ActFieldCost);
    add_hit(costR.x, costR.y, costR.w, costR.h, ActFieldCost);

    draw_numpad(c, y + h * 0.27f, h * 0.42f);

    float by = c.bottom() - h * 0.105f;
    Rect ok{ mx, by, w * 0.55f, h * 0.075f };
    paper_button(c, ok, "AGREGAR", h * 0.021f, pal::ink, pal::ink, pal::paper,
                 ptr_);
    add_hit(ok.x, ok.y, ok.w, ok.h, ActQtyOk);
    Rect cancel{ x + w * 0.64f, by, w * 0.31f, h * 0.075f };
    paper_button(c, cancel, "CANCELAR", h * 0.019f, pal::lacre, pal::paper,
                 pal::lacre, ptr_);
    add_hit(cancel.x, cancel.y, cancel.w, cancel.h, ActFormCancel);
}

// ── frame / lifecycle ───────────────────────────────────────────────────────

void App::draw_frame()
{
    float W = static_cast<float>(g_renderer->width());
    float H = static_cast<float>(g_renderer->height());

    // System-bar insets from the glue's contentRect (empty = no report yet).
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
    hits_.clear();

    // Advance the two informational motions (settle + total rule).
    auto now = std::chrono::steady_clock::now();
    if (last_frame_.time_since_epoch().count() != 0) {
        float dt = std::chrono::duration<float>(now - last_frame_).count();
        settle_.update(dt);
        rule_anim_.update(dt);
    }
    last_frame_ = now;

    Canvas canvas(g_curves, g_renderer->width(), g_renderer->height(),
                  g_font_ok ? &g_font : nullptr, insetT, insetB, insetL, insetR);
    if (g_msdf_ok)
        canvas.useMsdf(&g_msdf, &g_msdf_quads);

    canvas.clear(pal::paper);

    switch (screen_) {
        case Screen::Connect: draw_connect(canvas); break;
        case Screen::Sale:    draw_sale(canvas);    break;
        case Screen::Intake:  draw_intake(canvas);  break;
        case Screen::Form:    draw_form(canvas);    break;
        case Screen::Qty:     draw_qty(canvas);     break;
    }

    g_renderer->draw(g_curves, 0, {}, {}, g_msdf_quads);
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

