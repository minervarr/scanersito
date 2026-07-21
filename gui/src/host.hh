#pragma once
// The platform seam of the GUI itself: gui_main.cc is the portable skeleton
// (backend, controllers, frame loop, drawing); an AppHost is the per-OS skin
// (windows, monitors, event pump, beep). One implementation per platform in
// os/ — os/win32_host.cc and os/wayland_host.cc — each defining make_host().
//
// Contract mirrors the engine's event-driven loop: the skeleton calls
// input.beginFrame() and then pump(timeout), which sleeps until events/wake/
// timeout and feeds ONLY the salesman window's input into the FrameInput
// (the customer display is a mirror, never a control surface).

#include "frame_input.hh"
#include "platform.hh"
#include "renderer.hh"

#include <memory>

namespace gui {

class AppHost {
public:
    virtual ~AppHost() = default;

    // Creates the salesman window + its Renderer. False = fatal (no display).
    virtual bool init() = 0;

    virtual AssetReader& assets() = 0;

    virtual Renderer* salesman() = 0;
    virtual Renderer* customer() = 0;          // null while hidden

    // Create/destroy the customer display (idempotent). Placement is the
    // host's business: second monitor when there is one, side-by-side else.
    virtual bool show_customer(bool on) = 0;

    // Sleep up to timeout_ms for window-system events, dispatch them into
    // `input`. Call input.beginFrame() before this, every frame.
    virtual void pump(int timeout_ms, FrameInput& input) = 0;

    // The salesman window was closed by the system (compositor/user).
    virtual bool quit_requested() = 0;

    // True once when the window system wants a repaint (resize/expose).
    virtual bool take_dirty() = 0;

    // Audible refusal cue (the scanner beeps its own successes).
    virtual void beep() = 0;
};

std::unique_ptr<AppHost> make_host();   // defined by the platform skin in os/

} // namespace gui
