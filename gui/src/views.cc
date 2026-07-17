#include "views.hh"

#include "msdf.hh" // FontStyle

#include <cstdio>

namespace gui {

namespace {

std::string money(const core::Money& m)
{
    return "S/ " + m.to_string();
}

Color status_color(SaleController::StatusKind kind)
{
    switch (kind) {
        case SaleController::StatusKind::Ok:    return col::green;
        case SaleController::StatusKind::Warn:  return col::yellow;
        case SaleController::StatusKind::Error: return col::red;
        default:                                return col::dim;
    }
}

} // namespace

void draw_salesman(Canvas& c, const SaleController& ctl,
                   const std::string& scan_buffer, bool scanner_ok,
                   const std::string& backend_label, std::vector<Hit>& hits)
{
    float w = c.w(), h = c.h();
    c.clear(col::bg);

    // Header: title + backend + scanner state + in-app exit (kiosk mode:
    // there is no title bar to close from).
    c.rect(0, 0, w, h * 0.07f, col::panel);
    c.textStyled("SCANERSITO — CAJA", w * 0.03f, h * 0.020f, h * 0.028f,
                 col::text, FontStyle::Bold);
    c.textRight(backend_label, w * 0.72f, h * 0.028f, h * 0.016f, col::dim);
    c.textRight(scanner_ok ? "USB OK" : "USB --", w * 0.86f, h * 0.028f,
                h * 0.016f, scanner_ok ? col::green : col::dim);

    float ebw = w * 0.09f, ebh = h * 0.042f;
    float ebx = w * 0.885f, eby = h * 0.014f;
    c.button(ebx, eby, ebw, ebh, "SALIR", col::btnRec, col::text, w * 0.008f);
    hits.push_back({ Rect{ebx, eby, ebw, ebh}, ActExit });

    // Status strip.
    c.text(ctl.status(), w * 0.03f, h * 0.085f, h * 0.020f,
           status_color(ctl.status_kind()));

    // Cart rows: [-] and [+] zones at the right of each row.
    float rowH  = h * 0.055f;
    float listY = h * 0.13f;
    const auto& lines = ctl.cart().lines();
    size_t max_rows = 10;
    size_t first    = lines.size() > max_rows ? lines.size() - max_rows : 0;
    for (size_t i = first; i < lines.size(); ++i) {
        const auto& l  = lines[i];
        float       ry = listY + (i - first) * rowH;
        c.rect(w * 0.02f, ry, w * 0.96f, rowH * 0.90f, col::panel2, w * 0.008f);

        c.text(l.product_name.substr(0, 28), w * 0.045f, ry + rowH * 0.16f,
               rowH * 0.34f, col::text);
        char sub[64];
        std::snprintf(sub, sizeof(sub), "%lld x %s",
                      static_cast<long long>(l.quantity),
                      money(l.unit_price).c_str());
        c.text(sub, w * 0.045f, ry + rowH * 0.56f, rowH * 0.26f, col::dim);

        c.textRight(money(l.line_total()), w * 0.78f, ry + rowH * 0.28f,
                    rowH * 0.34f, col::text);

        int idx = static_cast<int>(i);
        c.button(w * 0.81f, ry + rowH * 0.10f, w * 0.07f, rowH * 0.70f, "-",
                 col::btnIdle, col::text, w * 0.008f);
        hits.push_back({ Rect{w * 0.81f, ry + rowH * 0.10f, w * 0.07f,
                              rowH * 0.70f}, ActDecBase + idx });
        c.button(w * 0.895f, ry + rowH * 0.10f, w * 0.07f, rowH * 0.70f, "+",
                 col::btnIdle, col::text, w * 0.008f);
        hits.push_back({ Rect{w * 0.895f, ry + rowH * 0.10f, w * 0.07f,
                              rowH * 0.70f}, ActIncBase + idx });
    }
    if (lines.empty())
        c.text("Escanea o escribe un codigo y pulsa Enter...", w * 0.045f,
               listY + h * 0.02f, h * 0.022f, col::dim);

    // The barcode being typed.
    if (!scan_buffer.empty())
        c.text("> " + scan_buffer, w * 0.03f, h * 0.70f, h * 0.024f, col::accent);

    // Payment / cancel buttons.
    struct Btn { const char* label; Color bg; Color fg; int action; };
    const Btn btns[5] = {
        { "EFECTIVO", col::green,  col::bg,   ActPayCash },
        { "YAPE",     col::accent, col::text, ActPayYape },
        { "PLIN",     col::track,  col::text, ActPayPlin },
        { "TARJETA",  col::track,  col::text, ActPayCard },
        { "CANCELAR", col::btnRec, col::text, ActCancel },
    };
    float gap = w * 0.02f;
    float bw  = (w - w * 0.06f - 4 * gap) / 5.0f;
    float by  = h * 0.755f;
    float bh  = h * 0.09f;
    for (int i = 0; i < 5; ++i) {
        float bx = w * 0.03f + i * (bw + gap);
        c.button(bx, by, bw, bh, btns[i].label, btns[i].bg, btns[i].fg,
                 w * 0.01f);
        hits.push_back({ Rect{bx, by, bw, bh}, btns[i].action });
    }

    // TOTAL bar.
    c.rect(0, h * 0.88f, w, h * 0.12f, col::panel);
    c.textStyled("TOTAL", w * 0.03f, h * 0.915f, h * 0.035f, col::text,
                 FontStyle::Bold);
    c.textRight(money(ctl.cart().total()), w * 0.97f, h * 0.905f, h * 0.050f,
                col::text);
}

void draw_client(Canvas& c, const SaleController& ctl)
{
    float w = c.w(), h = c.h();
    c.clear(col::bg);

    if (ctl.thanks_active()) {
        // Post-sale banner: what was charged, big and friendly.
        c.textStyled("GRACIAS POR SU COMPRA", w * 0.5f - w * 0.32f, h * 0.38f,
                     h * 0.05f, col::green, FontStyle::Bold);
        c.textCentered(money(ctl.thanks_total()), w * 0.5f, h * 0.50f,
                       h * 0.07f, col::text);
        return;
    }

    c.rect(0, 0, w, h * 0.09f, col::panel);
    c.textStyled("SU COMPRA", w * 0.04f, h * 0.028f, h * 0.035f, col::text,
                 FontStyle::Bold);

    float rowH  = h * 0.065f;
    float listY = h * 0.13f;
    const auto& lines = ctl.cart().lines();
    size_t max_rows = 9;
    size_t first    = lines.size() > max_rows ? lines.size() - max_rows : 0;
    for (size_t i = first; i < lines.size(); ++i) {
        const auto& l  = lines[i];
        float       ry = listY + (i - first) * rowH;
        char line[96];
        std::snprintf(line, sizeof(line), "%lld x %s",
                      static_cast<long long>(l.quantity),
                      l.product_name.substr(0, 26).c_str());
        c.text(line, w * 0.06f, ry, rowH * 0.42f, col::text);
        c.textRight(money(l.line_total()), w * 0.94f, ry, rowH * 0.42f,
                    col::text);
    }
    if (lines.empty())
        c.text("Bienvenido", w * 0.06f, h * 0.45f, h * 0.04f, col::dim);

    c.rect(0, h * 0.85f, w, h * 0.15f, col::panel);
    c.textStyled("TOTAL", w * 0.06f, h * 0.895f, h * 0.045f, col::text,
                 FontStyle::Bold);
    c.textRight(money(ctl.cart().total()), w * 0.94f, h * 0.885f, h * 0.065f,
                col::green);
}

} // namespace gui
