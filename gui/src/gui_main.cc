// ============================================================================
// scanersito_gui — the dual-display sale point (Phase 3).
//
// One process, two windows: salesman (cart + actions, receives all input)
// and client display (read-only mirror with the total) — both rendering the
// SAME SaleController state. Backend selection follows the CLI's convention
// (config table: server_url/token from `scanersito connect`, else local DB),
// so the GUI works against the LAN server or standalone, unchanged.
//
// This file is the PORTABLE skeleton: controllers, frame loop, drawing.
// Everything platform-specific (windows, monitors, event pump) sits behind
// host.hh, implemented per OS in os/win32_host.cc and os/wayland_host.cc.
//
// Flags: --db <path> --local --keyboard --pid <hex> --selftest
// ============================================================================

#include "host.hh"
#include "intake_controller.hh"
#include "sale_controller.hh"
#include "view_anim.hh"
#include "views.hh"

#include "canvas.hh"
#include "font.hh"
#include "frame_input.hh"
#include "keys.hh"
#include "msdf.hh"
#include "renderer.hh"

#include "core/backend_local.hpp"
#include "core/db/migrator.hpp"
#include "core/repos/config_repository.hpp"
#include "core/repos/device_repository.hpp"
#include "core/version.hpp"
#include "net/remote_backend.hpp"
#include "scanner/usb_scanner.hpp"

#include "../../cli/src/os/paths.hpp" // shared desktop-data-dir logic

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace {

// ── fonts (same pipeline as the phone: curve font + cached MSDF atlas) ──────

Font     g_font;
bool     g_font_ok = false;
MsdfFont g_msdf;
bool     g_msdf_ok = false;

// NewComputerModern SERIF — the typeset-receipt look ("papel y tinta").
// Book (not Regular) as the text face: slightly darker strokes, reads better
// on a white ground. Italic carries the human moments (status, GRACIAS).
constexpr const char* kFontRegular = "fonts/NewCM10-Book.otf";
constexpr const char* kFontBold    = "fonts/NewCM10-Bold.otf";
constexpr const char* kFontItalic  = "fonts/NewCM10-BookItalic.otf";

// Bake/load the fonts once (no GPU upload here — windows come and go).
void init_fonts(AssetReader& assets, const std::string& cache)
{
    std::vector<uint8_t> bytes;
    if (assets.read(kFontRegular, bytes))
        g_font_ok = g_font.loadFromMemory(bytes.data(), bytes.size());

    if (g_msdf.generate(assets, kFontRegular, cache.c_str())) {
        bool added = false;
        if (!g_msdf.hasStyle(FontStyle::Bold)) {
            g_msdf.ensureAtlasLoaded(cache.c_str());
            added |= g_msdf.addStyle(assets, kFontBold, FontStyle::Bold);
        }
        if (!g_msdf.hasStyle(FontStyle::Italic)) {
            g_msdf.ensureAtlasLoaded(cache.c_str());
            added |= g_msdf.addStyle(assets, kFontItalic, FontStyle::Italic);
        }
        if (added)
            g_msdf.saveCache(cache.c_str());
        g_msdf_ok = g_msdf.valid();
    }
    if (!g_msdf_ok)
        std::fprintf(stderr, "[!] MSDF unavailable — curve/stroke text only\n");
}

// Upload the atlas to one renderer (re-hydrating the pixel bytes from the
// cache — they are released after every upload). Called per window, so the
// customer display can be created at any moment.
void upload_msdf(Renderer& r, const std::string& cache)
{
    if (!g_msdf_ok)
        return;
    g_msdf.ensureAtlasLoaded(cache.c_str());
    r.initMsdf(g_msdf);
    g_msdf.releaseAtlasPixels();
}

// ── one window's rendering bundle (renderer owned by the host) ──────────────

struct View {
    Renderer*          renderer;
    std::vector<float> curves;
    std::vector<float> msdf_quads;

    explicit View(Renderer* r) : renderer(r) {}

    Canvas begin()
    {
        curves.clear();
        msdf_quads.clear();
        Canvas c(curves, renderer->width(), renderer->height(),
                 g_font_ok ? &g_font : nullptr, 0, 0, 0, 0);
        if (g_msdf_ok)
            c.useMsdf(&g_msdf, &msdf_quads);
        return c;
    }

    void end() { renderer->draw(curves, 0, {}, {}, msdf_quads); }
};

} // namespace

int main(int argc, char** argv)
{
    std::string db_path;
    bool        local = false, keyboard = false, selftest = false;
    bool        customer_start = false; // safety default: seller-only
    bool        lean = false;           // weak hardware: no animations
    uint16_t    pid = scanner::UsbScanner::DEFAULT_PID;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--db" && i + 1 < argc)       db_path  = argv[++i];
        else if (a == "--local")               local    = true;
        else if (a == "--keyboard")            keyboard = true;
        else if (a == "--selftest")            selftest = true;
        else if (a == "--customer")            customer_start = true;
        else if (a == "--lean")                lean     = true;
        else if (a == "--pid" && i + 1 < argc)
            pid = static_cast<uint16_t>(std::strtoul(argv[++i], nullptr, 16));
        else if (a == "--version") {
            std::printf("scanersito-gui %s\n", core::kVersion);
            return 0;
        }
    }
    if (db_path.empty())
        db_path = cli::default_db_path();

    // ── backend selection: identical convention to the CLI ─────────────────
    auto conn = core::db::open_sqlite(db_path);
    core::db::migrate(*conn);
    core::ConfigRepository config(*conn);

    std::unique_ptr<core::Backend> backend;
    std::string backend_label;
    auto server_url = config.get("server_url");
    if (server_url && !local) {
        backend = std::make_unique<net::RemoteBackend>(
            *server_url, config.get("server_token").value_or(""));
        backend_label = *server_url;
    } else {
        core::DeviceRepository devices(*conn);
        std::optional<int64_t> device_id;
        if (auto name = config.get("device_name")) {
            if (auto d = devices.find_by_name(*name))
                device_id = d->id;
        }
        if (!device_id) { // silent default — the GUI never console-prompts
            core::db::Transaction tx(*conn);
            device_id = devices.create("caja-1", core::Device::Role::SalePoint);
            config.set("device_name", "caja-1");
            tx.commit();
        }
        backend       = std::make_unique<core::LocalBackend>(*conn, device_id);
        backend_label = "local: " + db_path;
    }

    gui::SaleController ctl(*backend);

    // ── selftest: the full wiring without pixels (CI-able) ─────────────────
    if (selftest) {
        std::string stamp = std::to_string(
            std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());

        // Leg 1 — VENTA: register, scan, pay; the thanks banner proves it.
        std::string sale_bc = "999" + stamp;
        backend->register_product("SELFTEST", "", "", 0, "", sale_bc,
                                  core::Money::from_minor(123));
        ctl.scan(sale_bc);
        ctl.pay("cash");
        bool sale_ok = ctl.thanks_active() && ctl.thanks_total().minor() == 123 &&
                       ctl.cart().empty();

        // Leg 2 — INGRESO: register an unknown inline, count a box by typing
        // "11", confirm with a supplier; stock must reflect exactly 11.
        std::string in_bc = "888" + stamp;
        gui::IntakeController intake(*backend);
        intake.scan(in_bc); // unknown -> needs registration
        intake.register_and_add("SELFTEST-INGRESO", "MarcaX", "CatX", 0, "",
                                core::Money::from_minor(200));
        intake.type_digit('1');
        intake.type_digit('1');
        intake.commit_count(); // count the box by hand: 11
        intake.set_supplier("Proveedor Selftest");
        intake.confirm();
        auto stocked = backend->lookup_product(in_bc);
        bool intake_ok = intake.rows().empty() && stocked.has_value() &&
                         stocked->stock_cached == 11 &&
                         stocked->brand == "MarcaX";

        bool ok = sale_ok && intake_ok;
        std::printf("GUI SELFTEST %s (venta:%s ingreso:%s, backend: %s)\n",
                    ok ? "OK" : "FAIL", sale_ok ? "ok" : "FAIL",
                    intake_ok ? "ok" : "FAIL", backend_label.c_str());
        return ok ? 0 : 1;
    }

    // ── windows + engine, behind the platform host. The customer display is
    // DYNAMIC: created and destroyed by the header toggle (seller-only by
    // default — at unsafe hours a glowing second screen is an invitation). ──
    std::unique_ptr<gui::AppHost> host = gui::make_host();
    if (!host->init()) {
        std::fprintf(stderr, "[x] window creation failed\n");
        return 1;
    }

    // Cache name is per-face-set: switching fonts must not reuse old bakes.
    const std::string msdf_cache = db_path + ".msdf-serif.cache";
    init_fonts(host->assets(), msdf_cache);
    upload_msdf(*host->salesman(), msdf_cache);

    View                  salesman(host->salesman());
    std::unique_ptr<View> customer;

    auto show_customer = [&](bool on) {
        if (on && !customer) {
            if (!host->show_customer(true))
                return;
            upload_msdf(*host->customer(), msdf_cache);
            customer = std::make_unique<View>(host->customer());
        } else if (!on && customer) {
            customer.reset();
            host->show_customer(false);
        }
    };
    show_customer(customer_start);

    // ── scanner (raw USB, same class as CLI/phone) ──────────────────────────
    std::unique_ptr<scanner::UsbScanner> usb;
    bool scanner_ok  = false;
    int  usb_retry   = 0;

    bool                  running = true;
    bool                  dirty   = true; // event-driven: draw only when set
    FrameInput            input;
    std::string           scan_buffer;
    std::vector<gui::Hit> hits;         // rebuilt every frame by draw_salesman
    gui::ViewAnim         anim;
    anim.enabled = !lean;
    size_t                scroll_back = 0; // rows scrolled back into history
    auto                  last = std::chrono::steady_clock::now();

    // Scan + audible refusal: the scanner beeps its own success, so only
    // refusals (unknown/retired/unpriced — no cart change) get a sound.
    auto scan_with_feedback = [&](const std::string& code) {
        uint64_t before = ctl.revision();
        ctl.scan(code);
        if (ctl.revision() == before)
            host->beep();
        else
            scroll_back = 0; // a new item always snaps the ledger to newest
        dirty = true;
    };

    while (running) {
        // Event-driven: sleep until an event arrives or the wake timeout
        // fires. Animations need ~60fps while live; otherwise the timeout
        // just polls the USB scanner / expires the GRACIAS banner.
        int wake_ms = (anim.active() || ctl.thanks_active())
                          ? 16
                          : (keyboard ? 250 : 50);

        input.beginFrame();
        host->pump(wake_ms, input);
        if (host->quit_requested()) break;
        if (host->take_dirty()) dirty = true;

        bool was_thanks = ctl.thanks_active();

        auto  now = std::chrono::steady_clock::now();
        float dt  = std::chrono::duration<float>(now - last).count();
        last      = now;
        ctl.tick(dt);

        // Keyboard: digits build the barcode, Enter submits, ESC quits.
        for (char ch : input.typedChars)
            if (ch >= '0' && ch <= '9')
                scan_buffer.push_back(ch);
        if (input.keyWentDown(key::Backspace) && !scan_buffer.empty())
            scan_buffer.pop_back();
        if (input.keyWentDown(key::Enter) && !scan_buffer.empty()) {
            std::string code;
            code.swap(scan_buffer);
            scan_with_feedback(code);
        }
        if (input.keyWentDown(key::Escape))
            break;

        // Wheel: look back through a long ticket (up = older rows).
        if (input.wheelDelta != 0.0f) {
            const auto& lines = ctl.cart().lines();
            size_t max_back = lines.size() > gui::kSellerRows
                                  ? lines.size() - gui::kSellerRows : 0;
            int step = input.wheelDelta > 0 ? 1 : -1;
            if (step > 0 && scroll_back < max_back)      ++scroll_back;
            else if (step < 0 && scroll_back > 0)        --scroll_back;
            if (scroll_back > max_back) scroll_back = max_back;
            anim.on_wheel();
            dirty = true;
        }

        // Mouse: test this frame's click against last frame's hit zones
        // (one frame of lag is invisible at 60fps).
        if (input.pointerWentDown) {
            for (const gui::Hit& hit : hits) {
                if (!hit.rect.contains(input.pointerX, input.pointerY))
                    continue;
                if (hit.action == gui::ActExit)         { running = false; }
                else if (hit.action == gui::ActToggleCustomer) {
                    show_customer(!customer);
                    dirty = true;
                }
                else if (hit.action == gui::ActPayCash) ctl.pay("cash");
                else if (hit.action == gui::ActPayYape) ctl.pay("yape");
                else if (hit.action == gui::ActPayPlin) ctl.pay("plin");
                else if (hit.action == gui::ActPayCard) ctl.pay("card");
                else if (hit.action == gui::ActCancel)  ctl.cancel();
                else if (hit.action >= gui::ActDecBase)
                    ctl.dec_line(static_cast<size_t>(hit.action - gui::ActDecBase) + 1);
                else if (hit.action >= gui::ActIncBase)
                    ctl.inc_line(static_cast<size_t>(hit.action - gui::ActIncBase) + 1);
                break;
            }
        }

        // Raw-USB scanner: auto-connect, poll, feed scans to the controller.
        if (!keyboard) {
            if (!scanner_ok && --usb_retry <= 0) {
                usb_retry = 40; // ~2s at the 50ms wake cadence
                usb       = std::make_unique<scanner::UsbScanner>(false);
                std::string error;
                scanner_ok = usb->open(pid, error);
                if (!scanner_ok) usb.reset();
                else             dirty = true; // "USB OK" indicator
            }
            if (scanner_ok && usb) {
                std::string code, error;
                auto st = usb->read_barcode(code, 5, error);
                if (st == scanner::ReadStatus::Ok && !code.empty()) {
                    scan_with_feedback(code);
                } else if (st == scanner::ReadStatus::Error) {
                    scanner_ok = false;
                    usb.reset();
                    dirty = true; // "USB --" indicator
                }
            }
        }

        // Animations: observe controller changes, advance, keep frames
        // coming while anything is in motion (incl. the GRACIAS fade).
        anim.observe(ctl);
        anim.update(dt);
        if (anim.active() || ctl.thanks_active() ||
            was_thanks != ctl.thanks_active())
            dirty = true;

        if (!dirty)
            continue; // nothing changed — no rendering, GPU stays idle

        dirty = false;

        gui::PointerState ptr{ input.pointerX, input.pointerY,
                               input.pointerDown };

        // ── render: ONE controller, one or two windows ─────────────────────
        hits.clear();
        {
            Canvas c = salesman.begin();
            gui::draw_salesman(c, ctl, scan_buffer, scanner_ok,
                               customer != nullptr, backend_label, ptr, anim,
                               scroll_back, hits);
            salesman.end();
        }
        if (customer) {
            Canvas c = customer->begin();
            gui::draw_client(c, ctl,
                             lean ? 1.0f : gui::ViewAnim::thanks_alpha(ctl));
            customer->end();
        }
    }
    return 0;
}
