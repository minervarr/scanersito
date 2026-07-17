#include "views.hh"

#include "msdf.hh" // FontStyle

#include <cstdio>

namespace gui {

namespace {

// ── "papel y tinta" — the typeset-receipt palette ───────────────────────────
// White paper, warm ink, hairline rules; one deep money-green accent (the
// tone of banknotes and stamped seals); sealing-wax red for destructive acts.
namespace pal {
constexpr Color paper    = { 0.988f, 0.984f, 0.973f, 1.0f }; // #FCFBF8
constexpr Color ink      = { 0.090f, 0.082f, 0.059f, 1.0f }; // #17150F
constexpr Color faint    = { 0.540f, 0.520f, 0.480f, 1.0f }; // annotations
constexpr Color hairline = { 0.890f, 0.878f, 0.839f, 1.0f }; // rules
constexpr Color verde    = { 0.090f, 0.360f, 0.247f, 1.0f }; // #175C3F money
constexpr Color lacre    = { 0.549f, 0.169f, 0.169f, 1.0f }; // #8C2B2B cancel
constexpr Color ambar    = { 0.604f, 0.415f, 0.000f, 1.0f }; // dark warning
} // namespace pal

std::string money(const core::Money& m)
{
    return "S/ " + m.to_string();
}

Color status_color(SaleController::StatusKind kind)
{
    switch (kind) {
        case SaleController::StatusKind::Ok:    return pal::verde;
        case SaleController::StatusKind::Warn:  return pal::ambar;
        case SaleController::StatusKind::Error: return pal::lacre;
        default:                                return pal::faint;
    }
}

// A 1px-ish rule — the structural element of the whole design.
void rule(Canvas& c, float x, float y, float w, float px)
{
    c.rect(x, y, w, px, pal::hairline);
}

// Outlined button: hairline border (outer rect + inset paper rect), serif
// label. `fill`/`label_color` invert it for the single primary action.
void outlined_button(Canvas& c, Rect r, std::string_view label, float text_h,
                     Color border, Color fill, Color label_color)
{
    float bw = r.h * 0.045f + 1.0f; // border weight scales gently
    c.rect(r.x, r.y, r.w, r.h, border);
    c.rect(r.x + bw, r.y + bw, r.w - 2 * bw, r.h - 2 * bw, fill);
    c.textCentered(label, r.x + r.w / 2, r.y + (r.h - text_h) / 2, text_h,
                   label_color);
}

} // namespace

void draw_salesman(Canvas& c, const SaleController& ctl,
                   const std::string& scan_buffer, bool scanner_ok,
                   const std::string& backend_label, std::vector<Hit>& hits)
{
    float w = c.w(), h = c.h();
    c.clear(pal::paper);

    float mx = w * 0.05f;       // page margin
    float cw = w - 2 * mx;      // content width

    // Masthead: the shop's name set like a book title, annotations beside.
    c.textStyled("Scanersito", mx, h * 0.030f, h * 0.034f, pal::ink,
                 FontStyle::Bold);
    c.text("caja", mx + w * 0.185f, h * 0.042f, h * 0.018f, pal::faint);
    c.textRight(backend_label, w * 0.70f, h * 0.042f, h * 0.014f, pal::faint);
    c.textStyled(scanner_ok ? "escaner listo" : "escaner —", w * 0.72f,
                 h * 0.042f, h * 0.014f, scanner_ok ? pal::verde : pal::faint,
                 FontStyle::Italic);

    Rect exit{ w * 0.88f, h * 0.028f, w * 0.07f, h * 0.036f };
    outlined_button(c, exit, "salir", h * 0.016f, pal::lacre, pal::paper,
                    pal::lacre);
    hits.push_back({ exit, ActExit });

    rule(c, mx, h * 0.085f, cw, h * 0.0022f);

    // Status: an italic marginal note under the masthead.
    c.textStyled(ctl.status(), mx, h * 0.098f, h * 0.019f,
                 status_color(ctl.status_kind()), FontStyle::Italic);

    // The ledger: hairline-separated rows, prices right-aligned.
    float listY = h * 0.145f;
    float rowH  = h * 0.058f;
    const auto& lines = ctl.cart().lines();
    size_t max_rows = 10;
    size_t first    = lines.size() > max_rows ? lines.size() - max_rows : 0;
    for (size_t i = first; i < lines.size(); ++i) {
        const auto& l  = lines[i];
        float       ry = listY + (i - first) * rowH;

        c.text(l.product_name.substr(0, 30), mx, ry + rowH * 0.10f,
               rowH * 0.36f, pal::ink);
        char sub[64];
        std::snprintf(sub, sizeof(sub), "%lld x %s",
                      static_cast<long long>(l.quantity),
                      money(l.unit_price).c_str());
        c.text(sub, mx, ry + rowH * 0.54f, rowH * 0.24f, pal::faint);

        c.textRight(money(l.line_total()), mx + cw * 0.76f, ry + rowH * 0.22f,
                    rowH * 0.34f, pal::ink);

        // Quantity controls: quiet outlined squares at the row's far right.
        int   idx = static_cast<int>(i);
        float bs  = rowH * 0.62f;
        Rect  dec{ mx + cw * 0.82f, ry + rowH * 0.12f, bs, bs };
        Rect  inc{ mx + cw * 0.82f + bs * 1.35f, ry + rowH * 0.12f, bs, bs };
        outlined_button(c, dec, "-", bs * 0.42f, pal::hairline, pal::paper, pal::ink);
        outlined_button(c, inc, "+", bs * 0.42f, pal::hairline, pal::paper, pal::ink);
        hits.push_back({ dec, ActDecBase + idx });
        hits.push_back({ inc, ActIncBase + idx });

        rule(c, mx, ry + rowH * 0.94f, cw, h * 0.0016f);
    }
    if (lines.empty())
        c.textStyled("Escanee un producto, o escriba el codigo y pulse Enter.",
                     mx, listY + h * 0.02f, h * 0.021f, pal::faint,
                     FontStyle::Italic);

    // The barcode being typed, like a pencil note in the margin.
    if (!scan_buffer.empty())
        c.text("codigo:  " + scan_buffer, mx, h * 0.715f, h * 0.022f, pal::verde);

    // Payments: one ink-filled primary (cash — the shop's real default),
    // the rest outlined and quiet; cancel in sealing-wax red.
    struct Btn { const char* label; bool primary; Color tone; int action; };
    const Btn btns[5] = {
        { "EFECTIVO", true,  pal::ink,   ActPayCash },
        { "YAPE",     false, pal::ink,   ActPayYape },
        { "PLIN",     false, pal::ink,   ActPayPlin },
        { "TARJETA",  false, pal::ink,   ActPayCard },
        { "CANCELAR", false, pal::lacre, ActCancel },
    };
    float gap = cw * 0.02f;
    float bw  = (cw - 4 * gap) / 5.0f;
    float by  = h * 0.765f;
    float bh  = h * 0.075f;
    for (int i = 0; i < 5; ++i) {
        Rect r{ mx + i * (bw + gap), by, bw, bh };
        if (btns[i].primary)
            outlined_button(c, r, btns[i].label, h * 0.022f, pal::ink,
                            pal::ink, pal::paper);
        else
            outlined_button(c, r, btns[i].label, h * 0.022f, btns[i].tone,
                            pal::paper, btns[i].tone);
        hits.push_back({ r, btns[i].action });
    }

    // The sum, ruled like the foot of a receipt: one thin line, one thick.
    rule(c, mx, h * 0.875f, cw, h * 0.0022f);
    c.rect(mx, h * 0.882f, cw, h * 0.0044f, pal::ink);
    c.textStyled("TOTAL", mx, h * 0.915f, h * 0.034f, pal::ink, FontStyle::Bold);
    c.textRight(money(ctl.cart().total()), mx + cw, h * 0.905f, h * 0.052f,
                pal::verde);
}

void draw_client(Canvas& c, const SaleController& ctl)
{
    float w = c.w(), h = c.h();
    c.clear(pal::paper);

    float mx = w * 0.10f; // wider margins: this window is the receipt itself
    float cw = w - 2 * mx;

    if (ctl.thanks_active()) {
        c.textCentered("Gracias por su compra", w * 0.5f, h * 0.36f, h * 0.045f,
                       pal::ink); // curve-metric centering is exact for Roman
        rule(c, w * 0.38f, h * 0.455f, w * 0.24f, h * 0.0022f);
        c.textCentered(money(ctl.thanks_total()), w * 0.5f, h * 0.50f,
                       h * 0.075f, pal::verde);
        return;
    }

    c.textStyled("Su compra", mx, h * 0.045f, h * 0.036f, pal::ink,
                 FontStyle::Italic);
    rule(c, mx, h * 0.105f, cw, h * 0.0022f);

    float rowH  = h * 0.070f;
    float listY = h * 0.140f;
    const auto& lines = ctl.cart().lines();
    size_t max_rows = 9;
    size_t first    = lines.size() > max_rows ? lines.size() - max_rows : 0;
    for (size_t i = first; i < lines.size(); ++i) {
        const auto& l  = lines[i];
        float       ry = listY + (i - first) * rowH;
        char qty[16];
        std::snprintf(qty, sizeof(qty), "%lld x",
                      static_cast<long long>(l.quantity));
        c.text(qty, mx, ry, rowH * 0.38f, pal::faint);
        c.text(l.product_name.substr(0, 24), mx + cw * 0.12f, ry, rowH * 0.38f,
               pal::ink);
        c.textRight(money(l.line_total()), mx + cw, ry, rowH * 0.38f, pal::ink);
        rule(c, mx, ry + rowH * 0.72f, cw, h * 0.0014f);
    }
    if (lines.empty())
        c.textStyled("Bienvenido", mx, h * 0.45f, h * 0.045f, pal::faint,
                     FontStyle::Italic);

    // Receipt foot: thin rule, thick rule, the amount that matters.
    rule(c, mx, h * 0.835f, cw, h * 0.0022f);
    c.rect(mx, h * 0.843f, cw, h * 0.005f, pal::ink);
    c.textStyled("TOTAL", mx, h * 0.885f, h * 0.042f, pal::ink, FontStyle::Bold);
    c.textRight(money(ctl.cart().total()), mx + cw, h * 0.872f, h * 0.068f,
                pal::verde);
}

} // namespace gui
