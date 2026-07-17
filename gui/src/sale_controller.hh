// ============================================================================
// sale_controller.hh — every decision the desktop GUI makes, as pure logic.
//
// The render layer (views.cc) only DISPLAYS this state and forwards events
// (scan / line +- / pay / cancel) back here; it makes no decisions of its
// own. That keeps the whole GUI unit-testable without a window (see
// tests/sale_controller_test.cpp) and enforces the dual-display rule: both
// windows render THIS one object.
//
// Talks only to core::Backend — the GUI works identically on LocalBackend
// and RemoteBackend, like every other client.
// ============================================================================
#pragma once

#include "core/backend.hpp"
#include "core/cart.hpp"

#include <string>

namespace gui {

class SaleController {
public:
    enum class StatusKind { Info, Ok, Warn, Error };

    // How long the client window shows "GRACIAS" after a completed sale.
    static constexpr float kThanksSeconds = 3.0f;

    explicit SaleController(core::Backend& backend) : backend_(backend) {}

    // A barcode arrived (USB scanner or typed + Enter). Same policy as the
    // phone: unknown/retired/unpriced are refused with a message; stock
    // shortage warns but sells.
    void scan(const std::string& barcode);

    // Line numbers are 1-based, matching the rendered list.
    void inc_line(size_t line_number);
    void dec_line(size_t line_number); // removes the line at quantity 0

    // Completes the sale atomically through the backend. On failure the
    // cart stays intact (retry with another method, or cancel).
    void pay(const std::string& payment_code);

    void cancel();

    // Advance time-based state (the thanks banner). Call once per frame.
    void tick(float dt_seconds);

    // ---- view state (read-only) ----
    const core::Cart&  cart() const        { return cart_; }
    const std::string& status() const      { return status_; }
    StatusKind         status_kind() const { return status_kind_; }
    bool        thanks_active() const { return thanks_timer_ > 0.0f; }
    float       thanks_remaining() const { return thanks_timer_; }
    core::Money thanks_total() const  { return thanks_total_; }

    // ---- change signals (for view animations) ----
    // Bumped on every CART mutation (accepted scan, +/- line, pay, cancel);
    // refused scans only touch the status and do NOT bump it.
    uint64_t revision() const { return revision_; }
    // 1-based line the last accepted scan landed on; 0 = none/cart cleared.
    size_t last_added_line() const { return last_added_line_; }

private:
    void set_status(std::string message, StatusKind kind);

    core::Backend& backend_;
    core::Cart     cart_;
    std::string    status_ = "Escanea un producto";
    StatusKind     status_kind_ = StatusKind::Info;
    float          thanks_timer_ = 0.0f;
    core::Money    thanks_total_;
    uint64_t       revision_ = 0;
    size_t         last_added_line_ = 0;
};

} // namespace gui
