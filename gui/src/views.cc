#include "views.hh"

#include "view_anim.hh"
// palette / TypeScale / money / status_color / rule / paper_button come from
// theme.hh (via views.hh) — shared with the Android client.

#include "text_util.hh" // truncateToWidth

#include <cstdio>

namespace gui {

namespace {

Color status_color(SaleController::StatusKind kind)
{
    return gui::status_color(static_cast<int>(kind));
}

} // namespace

void draw_salesman(Canvas& c, const SaleController& ctl,
                   const std::string& scan_buffer, bool scanner_ok,
                   bool customer_on, const std::string& backend_label,
                   const PointerState& ptr, const ViewAnim& anim,
                   size_t scroll_back_rows, std::vector<Hit>& hits)
{
    float w = c.w(), h = c.h();
    const TypeScale ts(h);
    c.clear(pal::paper);

    float mx = w * 0.05f;
    float cw = w - 2 * mx;

    // Masthead.
    c.textStyled("Scanersito", mx, h * 0.030f, ts.title, pal::ink,
                 FontStyle::Bold);
    c.text("caja", mx + w * 0.185f, h * 0.042f, ts.small, pal::faint);
    c.textRight(backend_label, w * 0.58f, h * 0.042f, ts.caption, pal::faint);
    c.textStyled(scanner_ok ? "escaner listo" : "escaner —", w * 0.60f,
                 h * 0.042f, ts.caption, scanner_ok ? pal::verde : pal::faint,
                 FontStyle::Italic);

    // The customer display is OPT-IN: at unsafe hours a lit second screen
    // facing the street is an invitation — off by default, one tap away.
    Rect cust{ w * 0.72f, h * 0.028f, w * 0.14f, h * 0.036f };
    paper_button(c, cust, customer_on ? "cliente: si" : "cliente: no",
                 ts.caption, customer_on ? pal::verde : pal::hairline,
                 pal::paper, customer_on ? pal::verde : pal::faint, ptr);
    hits.push_back({ cust, ActToggleCustomer });

    Rect exit{ w * 0.88f, h * 0.028f, w * 0.07f, h * 0.036f };
    paper_button(c, exit, "salir", ts.caption + h * 0.002f, pal::lacre,
                    pal::paper, pal::lacre, ptr);
    hits.push_back({ exit, ActExit });

    rule(c, mx, h * 0.085f, cw, h * 0.0022f);

    // Status: an italic marginal note.
    c.textStyled(ctl.status(), mx, h * 0.098f, ts.small + h * 0.001f,
                 status_color(ctl.status_kind()), FontStyle::Italic);

    // The ledger.
    float listY = h * 0.145f;
    float rowH  = h * 0.058f;
    const auto& lines = ctl.cart().lines();

    size_t max_back = lines.size() > kSellerRows ? lines.size() - kSellerRows : 0;
    size_t back     = scroll_back_rows > max_back ? max_back : scroll_back_rows;
    size_t first    = max_back - back;

    for (size_t i = first; i < lines.size() && i < first + kSellerRows; ++i) {
        const auto& l  = lines[i];
        float       ry = listY + (i - first) * rowH;

        // Row settle: the freshly scanned line arrives on green-tinted paper
        // that fades back to white — the eye lands where the scan landed.
        if (ctl.last_added_line() == i + 1 && anim.row_settle.value() > 0.001f)
            c.rect(mx - w * 0.008f, ry, cw + w * 0.016f, rowH * 0.94f,
                   mix(pal::paper, pal::settle,
                       anim.row_settle.value()));

        std::string name = truncateToWidth(c, l.product_name, cw * 0.55f,
                                           rowH * 0.36f, FontStyle::Roman);
        c.text(name, mx, ry + rowH * 0.10f, rowH * 0.36f, pal::ink);
        char sub[64];
        std::snprintf(sub, sizeof(sub), "%lld x %s",
                      static_cast<long long>(l.quantity),
                      money(l.unit_price).c_str());
        c.text(sub, mx, ry + rowH * 0.54f, rowH * 0.24f, pal::faint);

        c.textRight(money(l.line_total()), mx + cw * 0.74f, ry + rowH * 0.22f,
                    rowH * 0.34f, pal::ink);

        // Quantity controls: comfortable square targets.
        int   idx = static_cast<int>(i);
        float bs  = rowH * 0.80f;
        Rect  dec{ mx + cw * 0.79f, ry + rowH * 0.06f, bs, bs };
        Rect  inc{ mx + cw * 0.79f + bs * 1.30f, ry + rowH * 0.06f, bs, bs };
        paper_button(c, dec, "-", bs * 0.40f, pal::hairline, pal::paper,
                        pal::ink, ptr);
        paper_button(c, inc, "+", bs * 0.40f, pal::hairline, pal::paper,
                        pal::ink, ptr);
        hits.push_back({ dec, ActDecBase + idx });
        hits.push_back({ inc, ActIncBase + idx });

        rule(c, mx, ry + rowH * 0.94f, cw, h * 0.0016f);
    }
    if (lines.empty())
        c.textStyled("Escanee un producto, o escriba el codigo y pulse Enter.",
                     mx, listY + h * 0.02f, ts.body, pal::faint,
                     FontStyle::Italic);

    // Scroll thumb: a hairline that appears while scrolling, then fades.
    if (lines.size() > kSellerRows && anim.thumb.value() > 0.001f) {
        float trackH = kSellerRows * rowH;
        float thumbH = trackH * (static_cast<float>(kSellerRows) / lines.size());
        float t      = max_back > 0 ? 1.0f - static_cast<float>(back) / max_back : 1.0f;
        float ty     = listY + (trackH - thumbH) * t;
        c.rect(mx + cw + w * 0.012f, ty, w * 0.004f, thumbH,
               with_alpha(pal::faint, anim.thumb.value()));
    }

    if (!scan_buffer.empty())
        c.text("codigo:  " + scan_buffer, mx, h * 0.715f, ts.body, pal::verde);

    // Payments: one ink-filled primary, the rest quiet.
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
            paper_button(c, r, btns[i].label, ts.body, pal::ink, pal::ink,
                            pal::paper, ptr);
        else
            paper_button(c, r, btns[i].label, ts.body, btns[i].tone,
                            pal::paper, btns[i].tone, ptr);
        hits.push_back({ r, btns[i].action });
    }

    // The sum: thin rule, then the thick rule DRAWS IN when the total
    // changes — a hand ruling the sum under the column.
    rule(c, mx, h * 0.875f, cw, h * 0.0022f);
    c.rect(mx, h * 0.882f, cw * anim.total_rule.value(), h * 0.0044f, pal::ink);
    c.textStyled("TOTAL", mx, h * 0.915f, ts.title, pal::ink, FontStyle::Bold);
    c.textRight(money(ctl.cart().total()), mx + cw, h * 0.905f, ts.display,
                pal::verde);
}

void draw_client(Canvas& c, const SaleController& ctl, float thanks_alpha)
{
    float w = c.w(), h = c.h();
    const TypeScale ts(h);
    c.clear(pal::paper);

    float mx = w * 0.10f;
    float cw = w - 2 * mx;

    if (ctl.thanks_active()) {
        float a = thanks_alpha;
        textCenteredStyled(c, "Gracias por su compra", 0, w, h * 0.36f,
                           h * 0.045f, with_alpha(pal::ink, a),
                           FontStyle::Italic);
        rule(c, w * 0.38f, h * 0.455f, w * 0.24f, h * 0.0022f,
             with_alpha(pal::hairline, a));
        textCenteredStyled(c, money(ctl.thanks_total()), 0, w, h * 0.50f,
                           h * 0.075f, with_alpha(pal::verde, a),
                           FontStyle::Bold);
        return;
    }

    c.textStyled("Su compra", mx, h * 0.045f, ts.title + h * 0.002f, pal::ink,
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
        std::string name = truncateToWidth(c, l.product_name, cw * 0.58f,
                                           rowH * 0.38f, FontStyle::Roman);
        c.text(name, mx + cw * 0.12f, ry, rowH * 0.38f, pal::ink);
        c.textRight(money(l.line_total()), mx + cw, ry, rowH * 0.38f, pal::ink);
        rule(c, mx, ry + rowH * 0.72f, cw, h * 0.0014f);
    }
    if (lines.empty())
        c.textStyled("Bienvenido", mx, h * 0.45f, h * 0.045f, pal::faint,
                     FontStyle::Italic);

    rule(c, mx, h * 0.835f, cw, h * 0.0022f);
    c.rect(mx, h * 0.843f, cw, h * 0.005f, pal::ink);
    c.textStyled("TOTAL", mx, h * 0.885f, h * 0.042f, pal::ink, FontStyle::Bold);
    c.textRight(money(ctl.cart().total()), mx + cw, h * 0.872f, h * 0.068f,
                pal::verde);
}

} // namespace gui

