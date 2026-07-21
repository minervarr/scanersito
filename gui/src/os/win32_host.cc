// Win32 skin of the GUI (host.hh): borderless kiosk windows, message-loop
// pump, monitor placement. This is the code that lived in gui_main.cc before
// the skeleton/skin split — behavior unchanged.

#include "../host.hh"

#include "win32_platform.hh" // engine Win32 seams (from the submodule)

#include <cstdio>
#include <string>
#include <vector>

namespace {

HWND        g_salesman_hwnd = nullptr;
FrameInput* g_input         = nullptr; // valid only inside pump()
bool        g_quit          = false;
bool        g_dirty         = false;

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    // Only the salesman window drives the app; the client display ignores
    // input entirely (it's a mirror, not a control surface).
    if (hwnd == g_salesman_hwnd && g_input &&
        win32_translate_input(hwnd, msg, wp, lp, *g_input)) {
        g_dirty = true; // any input can change what's on screen
        return 0;
    }

    switch (msg) {
        case WM_CLOSE:
        case WM_DESTROY:
            // Only the salesman window owns the app's life: the customer
            // display is created/destroyed by its toggle without quitting.
            if (hwnd == g_salesman_hwnd) {
                g_quit = true;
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

class Win32Host : public gui::AppHost {
public:
    bool init() override
    {
        Placement pl = place_windows();
        g_salesman_hwnd = make_window(L"scanersito — caja",
                                      pl.ax, pl.ay, pl.aw, pl.ah);
        if (!g_salesman_hwnd) {
            std::fprintf(stderr, "[x] window creation failed\n");
            return false;
        }
        SetForegroundWindow(g_salesman_hwnd); // keyboard (and wedge scans) here
        salesman_surface_ = std::make_unique<Win32SurfaceProvider>(g_salesman_hwnd);
        salesman_renderer_ = std::make_unique<Renderer>(*salesman_surface_, assets_);
        return true;
    }

    AssetReader& assets() override { return assets_; }
    Renderer* salesman() override { return salesman_renderer_.get(); }
    Renderer* customer() override { return customer_renderer_.get(); }

    bool show_customer(bool on) override
    {
        if (on && !customer_renderer_) {
            Placement p = place_windows(); // monitors may have changed
            customer_hwnd_ = make_window(L"scanersito — cliente", p.bx, p.by,
                                         p.bw, p.bh);
            if (!customer_hwnd_)
                return false;
            customer_surface_ = std::make_unique<Win32SurfaceProvider>(customer_hwnd_);
            customer_renderer_ = std::make_unique<Renderer>(*customer_surface_, assets_);
            SetForegroundWindow(g_salesman_hwnd); // focus stays at the caja
        } else if (!on && customer_renderer_) {
            customer_renderer_.reset(); // renderer/surface down before the window
            customer_surface_.reset();
            DestroyWindow(customer_hwnd_);
            customer_hwnd_ = nullptr;
        }
        return true;
    }

    void pump(int timeout_ms, FrameInput& input) override
    {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, (DWORD)timeout_ms,
                                  QS_ALLINPUT);
        g_input = &input;
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) g_quit = true;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        g_input = nullptr;
    }

    bool quit_requested() override { return g_quit; }
    bool take_dirty() override { bool d = g_dirty; g_dirty = false; return d; }
    void beep() override { MessageBeep(MB_ICONWARNING); }

private:
    FileAssetReader assets_;
    std::unique_ptr<Win32SurfaceProvider> salesman_surface_;
    std::unique_ptr<Renderer>             salesman_renderer_;
    HWND                                  customer_hwnd_ = nullptr;
    std::unique_ptr<Win32SurfaceProvider> customer_surface_;
    std::unique_ptr<Renderer>             customer_renderer_;
};

} // namespace

namespace gui {
std::unique_ptr<AppHost> make_host() { return std::make_unique<Win32Host>(); }
} // namespace gui
