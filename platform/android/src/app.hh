// scanersito Android host: ALooper event loop, window lifecycle, input
// (touch + HID keys + raw-USB scanner) and the two screens of the phone
// client — Connect (register with the LAN server) and Sale (scan & charge).
#pragma once

#include <android_native_app_glue.h>

#include "core/backend.hpp"
#include "core/cart.hpp"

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
    enum class Screen { Connect, Sale };

    // Tap-target actions. Digits use their own value (0-9).
    enum Action : int {
        ActDot = 10, ActColon, ActBackspace, ActConnect,
        ActPayCash, ActPayYape, ActCancelSale, ActUsb,
        ActRowBase = 100, // + line index: decrement that cart line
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

    // One-line status strip: what just happened, color-coded.
    std::string status_;
    int         status_kind_ = 0; // 0 dim, 1 ok/green, 2 warn/yellow, 3 error/red

    bool scanner_open_  = false;
    bool scanner_tried_ = false; // auto-open attempted once per Sale entry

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
    void add_hit(float x, float y, float w, float h, int action);

    // input
    void tap(float x, float y);
    void key(int keycode);
    void act(int action);

    // flows
    void try_connect();
    void submit_barcode(const std::string& code);
    void complete_sale(const char* payment_code);
    void try_open_scanner(bool user_initiated);
    void poll_scanner();

    // config + status
    bool load_config();
    void save_config();
    std::string config_path() const;
    void set_status(std::string message, int kind);
};
