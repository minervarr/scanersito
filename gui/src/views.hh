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

// Salesman window: cart rows with [-][+] zones, payment buttons, status
// strip, the scan buffer being typed. Fills `hits` for this frame.
void draw_salesman(Canvas& c, const SaleController& ctl,
                   const std::string& scan_buffer, bool scanner_ok,
                   const std::string& backend_label, std::vector<Hit>& hits);

// Client window: same rows, big total, GRACIAS banner after payment.
void draw_client(Canvas& c, const SaleController& ctl);

} // namespace gui
