// ============================================================================
// scanersito_gui — the dual-display sale point (Phase 3).
//
// One process, two windows: salesman (cart + actions, receives all input)
// and client display (read-only mirror with the total) — both rendering the
// SAME SaleController state. Backend selection follows the CLI's convention
// (config table: server_url/token from `scanersito connect`, else local DB),
// so the GUI works against the LAN server or standalone, unchanged.
//
// Flags: --db <path> --local --keyboard --pid <hex> --selftest
// ============================================================================

#include "intake_controller.hh"
#include "sale_controller.hh"
#include "view_anim.hh"
#include "views.hh"

#include "win32_platform.hh" // engine Win32 seams (from the submodule)

#include "canvas.hh"
#include "font.hh"
#include "frame_input.hh"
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
#include <memory>
#include <string>
#include <vector>

namespace {

bool        g_running = true;
bool        g_dirty   = true; // event-driven rendering: draw only when set
HWND        g_salesman_hwnd = nullptr;
FrameInput  g_input;

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    // Only the salesman window drives the app; the client display ignores
    // input entirely (it's a mirror, not a control surface).
    if (hwnd == g_salesman_hwnd && win32_translate_input(hwnd, msg, wp, lp, g_input)) {
        g_dirty = true; // any input can change what's on screen
        return 0;
    }

    switch (msg) {
        case WM_CLOSE:
        case WM_DESTROY:
            // Only the salesman window owns the app's life: the customer
            // display is created/destroyed by its toggle without quitting.
            if (hwnd == g_salesman_hwnd) {
                g_running = false;
                PostQuitMessage(0);
            }
            return 0;
        case WM_SIZE:
        case WM_PAINT:
        case WM_SHOWWINDOW:
            // Resize/expose: repaint on the next loop pass (DefWindowProc
            // validates the paint region so WM_PAINT doesn't loop forever).
            g_dirty = true;
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

HWND make_window(const wchar_t* title, int x, int y, int w, int h)
{
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc   = wnd_proc;
        wc.hInstance     = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"scanersito_gui";
        wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
        RegisterClassW(&wc);
        registered = true;
    }
    // Kiosk style: borderless popup — no title bar, no min/max/close. The
    // app is exited from inside (SALIR button / ESC), like a real POS.
    return CreateWindowExW(0, L"scanersito_gui", title,
                           WS_POPUP | WS_VISIBLE, x, y, w, h,
                           nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
}

// Salesman on the PRIMARY monitor (where the seller works, keyboard focus,
// taskbar); client display on a secondary monitor when there is one, else
// side by side on the primary. Enumeration order is NOT guaranteed to put
// the primary first, so each monitor is asked explicitly.
struct Placement { int ax, ay, aw, ah, bx, by, bw, bh; };

struct MonitorRect {
    RECT rect;
    bool primary;
};

Placement place_windows()
{
    std::vector<MonitorRect> monitors;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR mon, HDC, LPRECT, LPARAM p) -> BOOL {
            MONITORINFO info{};
            info.cbSize = sizeof(info);
            GetMonitorInfoW(mon, &info);
            // rcMonitor (not rcWork): fullscreen kiosk covers the taskbar.
            reinterpret_cast<std::vector<MonitorRect>*>(p)->push_back(
                { info.rcMonitor, (info.dwFlags & MONITORINFOF_PRIMARY) != 0 });
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&monitors));

    // Primary = seller. First non-primary = customer.
    const MonitorRect* seller   = &monitors[0];
    const MonitorRect* customer = nullptr;
    for (const MonitorRect& m : monitors) {
        if (m.primary)         seller = &m;
        else if (!customer)    customer = &m;
    }

    Placement   pl{};
    const RECT& m0 = seller->rect;
    int w0 = m0.right - m0.left, h0 = m0.bottom - m0.top;

    if (customer) {
        // Each window fills its whole monitor.
        const RECT& m1 = customer->rect;
        pl = { m0.left, m0.top, w0, h0,
               m1.left, m1.top, m1.right - m1.left, m1.bottom - m1.top };
    } else {
        // One monitor: two borderless halves filling the screen.
        pl = { m0.left,          m0.top, w0 / 2, h0,
               m0.left + w0 / 2, m0.top, w0 / 2, h0 };
    }
    return pl;
}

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
void init_fonts(FileAssetReader& assets, const std::string& cache)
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

// ── one window's rendering bundle ───────────────────────────────────────────

struct View {
    std::unique_ptr<Win32SurfaceProvider> surface;
    std::unique_ptr<Renderer>             renderer;
    std::vector<float>                    curves;
    std::vector<float>                    msdf_quads;

    View(HWND hwnd, FileAssetReader& assets)
        : surface(std::make_unique<Win32SurfaceProvider>(hwnd))
    {
        renderer = std::make_unique<Renderer>(*surface, assets);
    }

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

    // ── windows + engine. The customer display is DYNAMIC: created and
    // destroyed by the header toggle (seller-only by default — at unsafe
    // hours a glowing second screen is an invitation). ────────────────────
    Placement pl = place_windows();
    g_salesman_hwnd = make_window(L"scanersito — caja", pl.ax, pl.ay, pl.aw, pl.ah);
    if (!g_salesman_hwnd) {
        std::fprintf(stderr, "[x] window creation failed\n");
        return 1;
    }
    SetForegroundWindow(g_salesman_hwnd); // keyboard (and wedge scans) go here

    FileAssetReader assets;
    View salesman(g_salesman_hwnd, assets);
    // Cache name is per-face-set: switching fonts must not reuse old bakes.
    const std::string msdf_cache = db_path + ".msdf-serif.cache";
    init_fonts(assets, msdf_cache);
    upload_msdf(*salesman.renderer, msdf_cache);

    HWND                  customer_hwnd = nullptr;
    std::unique_ptr<View> customer;

    auto show_customer = [&](bool on) {
        if (on && !customer) {
            Placement p = place_windows(); // monitors may have changed
            customer_hwnd = make_window(L"scanersito — cliente", p.bx, p.by,
                                        p.bw, p.bh);
            if (!customer_hwnd)
                return;
            customer = std::make_unique<View>(customer_hwnd, assets);
            upload_msdf(*customer->renderer, msdf_cache);
            SetForegroundWindow(g_salesman_hwnd); // focus stays at the caja
        } else if (!on && customer) {
            customer.reset(); // renderer/surface down before the window
            DestroyWindow(customer_hwnd);
            customer_hwnd = nullptr;
        }
        g_dirty = true;
    };
    show_customer(customer_start);

    // ── scanner (raw USB, same class as CLI/phone) ──────────────────────────
    std::unique_ptr<scanner::UsbScanner> usb;
    bool scanner_ok  = false;
    int  usb_retry   = 0;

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
            MessageBeep(MB_ICONWARNING);
        else
            scroll_back = 0; // a new item always snaps the ledger to newest
        g_dirty = true;
    };

    while (g_running) {
        // Event-driven: sleep until a message arrives or the wake timeout
        // fires. Animations need ~60fps while live; otherwise the timeout
        // just polls the USB scanner / expires the GRACIAS banner.
        DWORD wake_ms = (anim.active() || ctl.thanks_active())
                            ? 16
                            : (keyboard ? 250 : 50);
        MsgWaitForMultipleObjects(0, nullptr, FALSE, wake_ms, QS_ALLINPUT);

        g_input.beginFrame();
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) g_running = false;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!g_running) break;

        bool was_thanks = ctl.thanks_active();

        auto  now = std::chrono::steady_clock::now();
        float dt  = std::chrono::duration<float>(now - last).count();
        last      = now;
        ctl.tick(dt);

        // Keyboard: digits build the barcode, Enter submits, ESC quits.
        for (char ch : g_input.typedChars)
            if (ch >= '0' && ch <= '9')
                scan_buffer.push_back(ch);
        if (g_input.keyWentDown(VK_BACK) && !scan_buffer.empty())
            scan_buffer.pop_back();
        if (g_input.keyWentDown(VK_RETURN) && !scan_buffer.empty()) {
            std::string code;
            code.swap(scan_buffer);
            scan_with_feedback(code);
        }
        if (g_input.keyWentDown(VK_ESCAPE))
            break;

        // Wheel: look back through a long ticket (up = older rows).
        if (g_input.wheelDelta != 0.0f) {
            const auto& lines = ctl.cart().lines();
            size_t max_back = lines.size() > gui::kSellerRows
                                  ? lines.size() - gui::kSellerRows : 0;
            int step = g_input.wheelDelta > 0 ? 1 : -1;
            if (step > 0 && scroll_back < max_back)      ++scroll_back;
            else if (step < 0 && scroll_back > 0)        --scroll_back;
            if (scroll_back > max_back) scroll_back = max_back;
            anim.on_wheel();
            g_dirty = true;
        }

        // Mouse: test this frame's click against last frame's hit zones
        // (one frame of lag is invisible at 60fps).
        if (g_input.pointerWentDown) {
            for (const gui::Hit& hit : hits) {
                if (!hit.rect.contains(g_input.pointerX, g_input.pointerY))
                    continue;
                if (hit.action == gui::ActExit)         { g_running = false; }
                else if (hit.action == gui::ActToggleCustomer)
                    show_customer(!customer);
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
                else             g_dirty = true; // "USB OK" indicator
            }
            if (scanner_ok && usb) {
                std::string code, error;
                auto st = usb->read_barcode(code, 5, error);
                if (st == scanner::ReadStatus::Ok && !code.empty()) {
                    scan_with_feedback(code);
                } else if (st == scanner::ReadStatus::Error) {
                    scanner_ok = false;
                    usb.reset();
                    g_dirty = true; // "USB --" indicator
                }
            }
        }

        // Animations: observe controller changes, advance, keep frames
        // coming while anything is in motion (incl. the GRACIAS fade).
        anim.observe(ctl);
        anim.update(dt);
        if (anim.active() || ctl.thanks_active() ||
            was_thanks != ctl.thanks_active())
            g_dirty = true;

        if (!g_dirty)
            continue; // nothing changed — no rendering, GPU stays idle

        g_dirty = false;

        gui::PointerState ptr{ g_input.pointerX, g_input.pointerY,
                               g_input.pointerDown };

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
