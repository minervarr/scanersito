// ============================================================================
// two_window_spike — the dual-display architecture proof.
//
// Question it answers: can ONE process drive TWO OS windows, each with its
// own engine Renderer (own VkInstance/device/swapchain), rendering ONE shared
// list model two ways (salesman view + client view)?
//
// Self-verifying: renders kFrames frames into both windows and exits 0
// printing "SPIKE OK ..." — or crashes/exits nonzero if the engine can't do
// it. Close a window or press ESC to end early (still OK if both windows
// presented at least one frame).
// ============================================================================

#include "win32_platform.hh"

#include "canvas.hh"
#include "renderer.hh"

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr int kFrames = 200;

bool g_running = true;

// The shared model — THE design rule made concrete: one list, two renderings.
struct Item {
    const char* name;
    int         qty;
    double      price;
};
const Item kSale[] = {
    { "Coca-Cola 350ml", 2, 5.00 },
    { "Pan frances",     6, 0.50 },
    { "Leche Gloria",    1, 4.80 },
};

double sale_total()
{
    double t = 0;
    for (const Item& it : kSale)
        t += it.qty * it.price;
    return t;
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) { g_running = false; }
            return 0;
        case WM_CLOSE:
        case WM_DESTROY:
            g_running = false;
            PostQuitMessage(0);
            return 0;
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
        wc.lpszClassName = L"scanersito_spike";
        wc.hCursor       = LoadCursor(nullptr, IDC_ARROW); // ANSI: UNICODE isn't defined
        RegisterClassW(&wc);
        registered = true;
    }
    HWND hwnd = CreateWindowExW(0, L"scanersito_spike", title,
                                WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                x, y, w, h, nullptr, nullptr,
                                GetModuleHandleW(nullptr), nullptr);
    return hwnd;
}

// One window's rendering bundle. The seam objects must outlive the Renderer.
struct View {
    std::unique_ptr<Win32SurfaceProvider> surface;
    std::unique_ptr<Renderer>             renderer;
    std::vector<float>                    curves;
    int                                   frames = 0;

    View(HWND hwnd, FileAssetReader& assets)
        : surface(std::make_unique<Win32SurfaceProvider>(hwnd))
    {
        renderer = std::make_unique<Renderer>(*surface, assets);
    }
};

std::string money(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), "S/ %.2f", v);
    return buf;
}

// Salesman view: rows + action hints. Client view: same rows, big total.
void draw_view(View& v, bool salesman)
{
    v.curves.clear();
    Canvas c(v.curves, v.renderer->width(), v.renderer->height(),
             /*font=*/nullptr, 0, 0, 0, 0);
    c.clear(col::bg);
    float w = c.w(), h = c.h();

    c.rect(0, 0, w, h * 0.10f, col::panel);
    c.text(salesman ? "CAJA — VENDEDOR" : "SU COMPRA", w * 0.04f, h * 0.035f,
           h * 0.035f, salesman ? col::yellow : col::text);

    float y = h * 0.16f;
    for (const Item& it : kSale) {
        char line[96];
        std::snprintf(line, sizeof(line), "%d x %-18s %s", it.qty, it.name,
                      money(it.qty * it.price).c_str());
        c.text(line, w * 0.06f, y, h * 0.030f, col::text);
        y += h * 0.07f;
    }

    if (salesman) {
        c.button(w * 0.06f, h * 0.68f, w * 0.38f, h * 0.09f, "COBRAR",
                 col::green, col::bg, w * 0.02f);
        c.button(w * 0.56f, h * 0.68f, w * 0.38f, h * 0.09f, "CANCELAR",
                 col::btnRec, col::text, w * 0.02f);
    }

    c.rect(0, h * 0.86f, w, h * 0.14f, col::panel);
    c.text("TOTAL", w * 0.06f, h * 0.90f, h * 0.035f, col::text);
    c.textRight(money(sale_total()), w * 0.94f, h * 0.89f,
                h * (salesman ? 0.04f : 0.055f), col::green);

    v.renderer->draw(v.curves, 0);
    v.frames++;
}

} // namespace

int main()
{
    HWND wndA = make_window(L"scanersito — vendedor", 80, 80, 640, 800);
    HWND wndB = make_window(L"scanersito — cliente", 760, 80, 640, 800);
    if (!wndA || !wndB) {
        std::fprintf(stderr, "SPIKE FAIL: window creation\n");
        return 1;
    }

    FileAssetReader assets; // shared: same shader files for both renderers

    View a(wndA, assets); // two full engine instances, one process —
    View b(wndB, assets); // the question this spike exists to answer

    MSG msg;
    while (g_running && (a.frames < kFrames || b.frames < kFrames)) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) g_running = false;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!g_running) break;
        draw_view(a, /*salesman=*/true);
        draw_view(b, /*salesman=*/false);
    }

    bool ok = a.frames > 0 && b.frames > 0;
    std::printf("SPIKE %s: vendedor=%d frames, cliente=%d frames\n",
                ok ? "OK" : "FAIL", a.frames, b.frames);
    return ok ? 0 : 1;
}
