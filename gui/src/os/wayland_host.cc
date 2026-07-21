// Wayland skin of the GUI (host.hh), on the engine's raw-Wayland backend
// (framework/vk_canvas/platform/linux/). Kiosk mapping:
//
//   two outputs  -> salesman fullscreen on outputs[0], customer on [1]
//   one output   -> both windows non-fullscreen; a tiling compositor (Sway)
//                   puts them side by side natively — no manual halves
//
// Input is routed ONLY from the salesman surface (WaylandDisplay::set_sink);
// the customer surface has no sink, so its clicks are dropped — same rule as
// the Win32 wnd_proc. Wayland clients cannot grab focus (there is no
// SetForegroundWindow): if the user focuses the mirror, keys are ignored
// until they refocus the caja — acceptable kiosk behavior.

#include "../host.hh"

#include "wayland_display.hh"
#include "wayland_platform.hh"
#include "wayland_window.hh"

#include <cstdio>
#include <memory>

namespace {

constexpr const char* kAppId = "io.nava.scanersito";

class WaylandHost : public gui::AppHost {
public:
    bool init() override
    {
        display_ = std::make_unique<WaylandDisplay>();
        if (!display_->valid()) {
            std::fprintf(stderr, "[x] no Wayland compositor "
                                 "(WAYLAND_DISPLAY / xdg_wm_base missing)\n");
            return false;
        }
        salesman_win_ = std::make_unique<WaylandWindow>(
            *display_, "scanersito — caja", kAppId, 1280, 800);
        if (!salesman_win_->valid())
            return false;
        if (!display_->outputs().empty())
            salesman_win_->set_fullscreen(display_->outputs()[0].output);
        salesman_win_->take_resized(); // initial size is not a resize
        salesman_prov_ = std::make_unique<WaylandSurfaceProvider>(
            *display_, *salesman_win_);
        // Desktop on MAILBOX: 3 swapchain images (see renderer.hh's ctor note).
        salesman_r_ = std::make_unique<Renderer>(*salesman_prov_, assets_, 3);
        return true;
    }

    AssetReader& assets() override { return assets_; }
    Renderer* salesman() override { return salesman_r_.get(); }
    Renderer* customer() override { return customer_r_.get(); }

    bool show_customer(bool on) override
    {
        const auto& outs = display_->outputs();
        if (on && !customer_r_) {
            customer_win_ = std::make_unique<WaylandWindow>(
                *display_, "scanersito — cliente", kAppId, 1280, 800);
            if (!customer_win_->valid()) {
                customer_win_.reset();
                return false;
            }
            if (outs.size() >= 2) {
                customer_win_->set_fullscreen(outs[1].output);
            } else {
                // One monitor: let the compositor tile both side by side.
                salesman_win_->unset_fullscreen();
            }
            customer_win_->take_resized();
            customer_prov_ = std::make_unique<WaylandSurfaceProvider>(
                *display_, *customer_win_);
            customer_r_ = std::make_unique<Renderer>(*customer_prov_, assets_, 3);
        } else if (!on && customer_r_) {
            customer_r_.reset();   // renderer/surface down before the window
            customer_prov_.reset();
            customer_win_.reset();
            if (outs.size() < 2 && !outs.empty())
                salesman_win_->set_fullscreen(outs[0].output); // reclaim
        }
        return true;
    }

    void pump(int timeout_ms, FrameInput& input) override
    {
        display_->set_sink(salesman_win_->surface(), &input);
        if (!display_->dispatch(timeout_ms))
            quit_ = true;   // connection died (compositor gone)

        if (salesman_win_->closed())
            quit_ = true;
        if (salesman_win_->take_resized()) {
            salesman_r_->notifyResized();
            dirty_ = true;
        }
        if (customer_win_ && customer_r_ && customer_win_->take_resized()) {
            customer_r_->notifyResized();
            dirty_ = true;
        }
    }

    bool quit_requested() override { return quit_; }
    bool take_dirty() override { bool d = dirty_; dirty_ = false; return d; }

    void beep() override
    {
        // No audio dependency for now: terminal bell when launched from one.
        std::fputc('\a', stderr);
        std::fflush(stderr);
    }

private:
    FileAssetReader assets_;
    std::unique_ptr<WaylandDisplay> display_;

    std::unique_ptr<WaylandWindow>          salesman_win_;
    std::unique_ptr<WaylandSurfaceProvider> salesman_prov_;
    std::unique_ptr<Renderer>               salesman_r_;

    std::unique_ptr<WaylandWindow>          customer_win_;
    std::unique_ptr<WaylandSurfaceProvider> customer_prov_;
    std::unique_ptr<Renderer>               customer_r_;

    bool quit_  = false;
    bool dirty_ = false;
};

} // namespace

namespace gui {
std::unique_ptr<AppHost> make_host() { return std::make_unique<WaylandHost>(); }
} // namespace gui
