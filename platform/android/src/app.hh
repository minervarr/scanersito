// scanersito Android host: ALooper event loop, window lifecycle, input
// (touch + HID keys + raw-USB scanner) and the two screens of the phone
// client — Connect (register with the LAN server) and Sale (scan & charge).
#pragma once

#include <android_native_app_glue.h>

#include "theme.hh" // shared papel-y-tinta identity (gui/src)

#include "animated_float.hh"

#include "core/backend.hpp"
#include "core/cart.hpp"

#include <chrono>
#include <memory>
#include <string>
#include <vector>

class Canvas;

class App {
public:
    explicit App(android_app* state);
    ~App();

    void run();

private:
    // Sale = charge customers. Intake = build the inventory on the fly:
    // scan -> unknown products get registered (Form), known ones get stock
    // added (Qty). Form/Qty are intake sub-screens.
    enum class Screen { Connect, Sale, Intake, Form, Qty };

    // Tap-target actions. Digits use their own value (0-9).
    enum Action : int {
        ActDot = 10, ActColon, ActBackspace, ActConnect,
        ActPayCash, ActPayYape, ActCancelSale, ActUsb,
        ActMode,                      // toggle VENTA <-> INGRESO
        ActFieldName, ActFieldPrice,  // focus a form field
        ActFieldQty, ActFieldCost,    // focus a qty-screen field
        ActSave, ActFormCancel,       // form / qty confirm + abort
        ActQtyOk, ActReconnect,
        ActRowBase  = 100,  // + line index: decrement that cart line
        ActCharBase = 1000, // + ASCII char: on-screen keyboard key
    };

    struct Hit {
        float x, y, w, h;
        int   action;
        bool contains(float px, float py) const {
            return px >= x && px <= x + w && py >= y && py <= y + h;
        }
    };

    android_app* state_;

    Screen screen_ = Screen::Connect;

    // Connect screen state.
    std::string ip_input_;

    // Stored client identity (internalDataPath/client.cfg).
    std::string cfg_url_, cfg_token_, cfg_name_;
    std::unique_ptr<core::Backend> backend_;

    // Sale screen state.
    core::Cart  cart_;
    std::string scan_buffer_;   // digits typed/scanned, submitted on Enter

    // Intake state: the product being registered / stocked.
    std::string form_barcode_;
    std::string form_name_;
    std::string form_price_;
    bool        form_price_focused_ = false;
    std::string qty_input_;          // quantity prompt buffer ("" -> 1)
    std::string qty_cost_;           // purchase cost per unit ("" -> unknown)
    bool        qty_cost_focused_ = false;
    std::string qty_product_name_;
    std::vector<std::string> intake_log_; // newest first, capped

    // One-line status strip: what just happened, color-coded.
    std::string status_;
    int         status_kind_ = 0; // 0 dim, 1 ok/green, 2 warn/yellow, 3 error/red

    bool scanner_open_   = false; // poll_scanner() auto-retries while false
    bool reconnect_arm_  = false; // first tap arms, second tap changes server

    // Touch state for button press feedback + the two informational motions
    // (same as the desktop: scan settle + total-rule draw-in).
    gui::PointerState ptr_;
    AnimatedFloat     settle_{0.0f};
    AnimatedFloat     rule_anim_{1.0f};
    size_t            settle_line_ = 0;
    std::chrono::steady_clock::time_point last_frame_{};

    void bump_sale_anim(size_t line); // restart settle (line>0) + total rule

    std::vector<Hit> hits_; // rebuilt every frame by the draw code

    // lifecycle / loop
    void init_vulkan();
    void destroy_vulkan();
    void draw_frame();
    static void    handle_cmd(android_app* app, int32_t cmd);
    static int32_t handle_input(android_app* app, AInputEvent* event);

    // screens
    void draw_connect(Canvas& c);
    void draw_sale(Canvas& c);
    void draw_intake(Canvas& c);
    void draw_form(Canvas& c);
    void draw_qty(Canvas& c);
    void draw_header(Canvas& c);   // title + mode toggle + USB (Sale/Intake)
    void draw_numpad(Canvas& c, float y, float h_area); // digits+dot+DEL grid
    void add_hit(float x, float y, float w, float h, int action);

    // input
    void tap(float x, float y);
    void key(int keycode);
    void act(int action);

    // flows
    void try_connect();
    void submit_barcode(const std::string& code);
    void complete_sale(const char* payment_code);
    void form_char(char c);          // typed char -> focused field
    void save_form();                // register product, go to Qty
    void confirm_qty();              // intake the quantity, back to Intake
    void log_intake(const std::string& line);
    void try_open_scanner(bool user_initiated);
    void poll_scanner();

    // config + status
    bool load_config();
    void save_config();
    std::string config_path() const;
    void set_status(std::string message, int kind);
};
