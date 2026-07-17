// ============================================================================
// theme.hh — "papel y tinta", the ONE visual identity of scanersito.
//
// Shared by the desktop GUI (gui/src/views.cc) and the Android client
// (platform/android/src/app.cc) so both feel like the same app: white paper,
// warm ink, hairline rules, NewCM serif, one money-green accent, sealing-wax
// red for destructive acts. Header-only; engine types + core::Money only —
// no platform includes.
// ============================================================================
#pragma once

#include "canvas.hh"
#include "text_util.hh" // textCenteredStyled
#include "msdf.hh"      // FontStyle

#include "core/money.hpp"

#include <string>
#include <string_view>

namespace gui {

namespace pal {
constexpr Color paper    = { 0.988f, 0.984f, 0.973f, 1.0f }; // #FCFBF8
constexpr Color ink      = { 0.090f, 0.082f, 0.059f, 1.0f }; // #17150F
constexpr Color faint    = { 0.540f, 0.520f, 0.480f, 1.0f }; // annotations
constexpr Color hairline = { 0.890f, 0.878f, 0.839f, 1.0f }; // rules
constexpr Color hover    = { 0.949f, 0.941f, 0.914f, 1.0f }; // hover/press fill
constexpr Color settle   = { 0.878f, 0.933f, 0.898f, 1.0f }; // scan highlight
constexpr Color verde    = { 0.090f, 0.360f, 0.247f, 1.0f }; // money accent
constexpr Color lacre    = { 0.549f, 0.169f, 0.169f, 1.0f }; // cancel/exit
constexpr Color ambar    = { 0.604f, 0.415f, 0.000f, 1.0f }; // warnings
} // namespace pal

// One type scale — consistent rhythm on every screen and platform.
struct TypeScale {
    float display, title, body, small, caption;
    explicit TypeScale(float h)
        : display(h * 0.052f), title(h * 0.034f), body(h * 0.022f),
          small(h * 0.018f), caption(h * 0.014f) {}
};

// The cursor or finger, for hover/pressed button states. On touch there is
// no hover: x/y are only inside a rect while the finger is down on it.
struct PointerState {
    float x = -1, y = -1;
    bool  down = false;
};

inline std::string money(const core::Money& m)
{
    return "S/ " + m.to_string();
}

// kind: 0 info, 1 ok, 2 warn, 3 error (matches SaleController::StatusKind
// and the phone's status ints).
inline Color status_color(int kind)
{
    switch (kind) {
        case 1:  return pal::verde;
        case 2:  return pal::ambar;
        case 3:  return pal::lacre;
        default: return pal::faint;
    }
}

inline Color with_alpha(Color c, float a)
{
    c.a *= a;
    return c;
}

inline Color mix(Color a, Color b, float t)
{
    return { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t,
             a.b + (b.b - a.b) * t, 1.0f };
}

inline void rule(Canvas& c, float x, float y, float w, float px,
                 Color color = pal::hairline)
{
    c.rect(x, y, w, px, color);
}

// Outlined button with letterpress feedback: hover tints paper fills;
// pressing drops the inner face and label by one border-width, like type
// being pushed into paper.
inline void paper_button(Canvas& c, Rect r, std::string_view label,
                         float text_h, Color border, Color fill,
                         Color label_color, const PointerState& ptr)
{
    bool  inside  = r.contains(ptr.x, ptr.y);
    bool  pressed = inside && ptr.down;
    float bw      = r.h * 0.045f + 1.0f;
    float push    = pressed ? bw : 0.0f;

    if (inside && fill.r == pal::paper.r && fill.g == pal::paper.g)
        fill = pal::hover;

    c.rect(r.x, r.y, r.w, r.h, border);
    c.rect(r.x + bw, r.y + bw + push, r.w - 2 * bw, r.h - 2 * bw - push, fill);
    textCenteredStyled(c, std::string(label), r.x, r.w,
                       r.y + (r.h - text_h) / 2 + push, text_h, label_color,
                       FontStyle::Roman);
}

} // namespace gui
