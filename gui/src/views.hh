// The two renderings of the ONE SaleController state (the dual-display
// rule). Views draw and report tap targets; they decide nothing.
#pragma once

#include "sale_controller.hh"

#include "canvas.hh"

#include <string>
#include <vector>

namespace gui {

// Actions a click on the salesman window can trigger.
enum Action : int {
    ActPayCash = 1, ActPayYape, ActPayPlin, ActPayCard, ActCancel,
    ActExit, // kiosk windows have no title bar — exiting happens in-app
    ActIncBase = 100, // + line index
    ActDecBase = 300, // + line index
};

struct Hit {
    Rect rect;
    int  action;
};

// The cursor, for hover/pressed button states.
struct PointerState {
    float x = -1, y = -1;
    bool  down = false;
};

struct ViewAnim; // view_anim.hh

// Rows visible in the seller's ledger (scroll math lives with the host).
constexpr size_t kSellerRows = 10;

// Salesman window: cart rows with [-][+] zones, payment buttons, status
// strip, the scan buffer being typed. `scroll_back_rows` looks back into
// the list (0 = follow newest). Fills `hits` for this frame.
void draw_salesman(Canvas& c, const SaleController& ctl,
                   const std::string& scan_buffer, bool scanner_ok,
                   const std::string& backend_label, const PointerState& ptr,
                   const ViewAnim& anim, size_t scroll_back_rows,
                   std::vector<Hit>& hits);

// Client window: same rows, big total, GRACIAS banner after payment.
void draw_client(Canvas& c, const SaleController& ctl, float thanks_alpha);

} // namespace gui
