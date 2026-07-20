#include "core/csv_catalog.hpp"

#include "core/backend.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace core::csv {

namespace {

// ── CSV lexing ──────────────────────────────────────────────────────────────

// Parse the whole text into rows of fields. Semicolon-separated; a field may
// be double-quoted to hold ';', newlines, or '"' (escaped as "").
std::vector<std::vector<std::string>> parse_csv(const std::string& text)
{
    std::vector<std::vector<std::string>> rows;
    std::vector<std::string>              row;
    std::string                           field;
    bool in_quotes = false;
    bool row_started = false;

    auto end_field = [&]() { row.push_back(field); field.clear(); };
    auto end_row   = [&]() {
        end_field();
        rows.push_back(row);
        row.clear();
        row_started = false;
    };

    for (size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        row_started = true;
        if (in_quotes) {
            if (c == '"') {
                if (i + 1 < text.size() && text[i + 1] == '"') { field += '"'; ++i; }
                else in_quotes = false;
            } else {
                field += c;
            }
        } else if (c == '"') {
            in_quotes = true;
        } else if (c == ';') {
            end_field();
        } else if (c == '\r') {
            // swallow; the '\n' (or EOF) ends the row
        } else if (c == '\n') {
            end_row();
        } else {
            field += c;
        }
    }
    if (row_started || !field.empty() || !row.empty())
        end_row();
    return rows;
}

std::string quote(const std::string& f)
{
    bool need = f.find(';')  != std::string::npos ||
                f.find('"')  != std::string::npos ||
                f.find('\n') != std::string::npos ||
                f.find('\r') != std::string::npos;
    if (!need)
        return f;
    std::string out = "\"";
    for (char c : f) {
        if (c == '"') out += "\"\"";
        else          out += c;
    }
    out += "\"";
    return out;
}

// ── field helpers ───────────────────────────────────────────────────────────

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string lower(std::string s)
{
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Selling price WITHOUT thousands grouping (Money::to_string groups with
// spaces, which the parser rejects) — comma decimal, always two places.
std::string price_plain(const Money& m)
{
    int64_t minor = m.minor();
    bool    neg   = minor < 0;
    if (neg) minor = -minor;
    int64_t whole = minor / 100, cents = minor % 100;
    std::string s = (neg ? "-" : "") + std::to_string(whole) + ",";
    s += static_cast<char>('0' + cents / 10);
    s += static_cast<char>('0' + cents % 10);
    return s;
}

std::string format_size(double v)
{
    if (v == 0.0)
        return "";
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.3f", v);
    std::string s = buf;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    for (char& c : s) if (c == '.') c = ','; // Spanish-locale decimal
    return s;
}

double parse_size(std::string s)
{
    if (s.empty()) return 0.0;
    for (char& c : s) if (c == ',') c = '.';
    return std::strtod(s.c_str(), nullptr);
}

bool parse_uint(const std::string& s, int64_t& out)
{
    if (s.empty()) return false;
    for (char c : s)
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    out = std::strtoll(s.c_str(), nullptr, 10);
    return true;
}

constexpr const char* kHeader =
    "codigo;nombre;marca;categoria;tamano;unidad;precio;stock;ingreso;"
    "costo_unit;proveedor";

} // namespace

std::string export_catalog(Backend& backend)
{
    // UTF-8 BOM so Excel opens accented names (ñ, á…) correctly; LibreOffice
    // ignores it. import_catalog() strips it back off.
    std::string out = "\xEF\xBB\xBF";
    out += kHeader;
    out += '\n';
    for (const Product& p : backend.search_products("")) {
        out += quote(p.barcode);                 out += ';';
        out += quote(p.name);                    out += ';';
        out += quote(p.brand);                   out += ';';
        out += quote(p.category);                out += ';';
        out += quote(format_size(p.size_value)); out += ';';
        out += quote(p.size_unit);               out += ';';
        out += (p.current_price ? price_plain(*p.current_price) : ""); out += ';';
        out += std::to_string(p.stock_cached);   out += ';';
        out += ';';  // ingreso — blank, filled from the delivery receipt
        out += ';';  // costo_unit — blank
        out += '\n'; // proveedor — blank
    }
    return out;
}

ImportReport import_catalog(Backend& backend, const std::string& csv_text,
                            bool apply)
{
    ImportReport report;

    // A UTF-8 BOM (Excel writes one) would corrupt the first cell.
    std::string text = csv_text;
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF)
        text = text.substr(3);

    auto rows = parse_csv(text);

    size_t start = 0;
    if (!rows.empty() && !rows[0].empty() && lower(trim(rows[0][0])) == "codigo")
        start = 1;

    for (size_t r = start; r < rows.size(); ++r) {
        const auto& row  = rows[r];
        int         line = static_cast<int>(r) + 1;
        auto err = [&](const std::string& msg) {
            report.errors.push_back("linea " + std::to_string(line) + ": " + msg);
        };
        auto field = [&](size_t i) -> std::string {
            return i < row.size() ? trim(row[i]) : std::string();
        };

        // A fully blank line (spreadsheets leave trailing ones) is not an error.
        bool all_empty = true;
        for (const std::string& f : row)
            if (!trim(f).empty()) { all_empty = false; break; }
        if (all_empty)
            continue;

        std::string barcode  = field(0);
        std::string name     = field(1);
        std::string brand    = field(2);
        std::string category = field(3);
        std::string unit     = field(5);
        std::string priceS   = field(6);
        // field(7) = stock — READ-ONLY, ignored on import.
        std::string ingresoS = field(8);
        std::string costoS   = field(9);
        std::string supplier = field(10);

        if (barcode.empty()) { err("falta el codigo de barras"); continue; }

        std::optional<Money> price;
        if (!priceS.empty()) {
            price = Money::parse(priceS);
            if (!price) { err("precio invalido: " + priceS); continue; }
        }
        int64_t ingreso = 0;
        if (!ingresoS.empty() && !parse_uint(ingresoS, ingreso)) {
            err("ingreso invalido: " + ingresoS);
            continue;
        }
        std::optional<Money> costo;
        if (ingreso > 0 && !costoS.empty()) {
            costo = Money::parse(costoS);
            if (!costo) { err("costo invalido: " + costoS); continue; }
        }
        double size = parse_size(field(4));

        auto note = [&](const std::string& msg) {
            report.changes.push_back("linea " + std::to_string(line) + ": " + msg);
        };

        try {
            auto existing = backend.lookup_product(barcode);
            if (!existing) {
                if (name.empty()) { err("producto nuevo sin nombre"); continue; }
                if (apply)
                    backend.register_product(name, brand, category, size, unit,
                                             barcode, price);
                report.registered++;
                note("nuevo " + name + " (" + barcode + ")" +
                     (price ? " a " + price_plain(*price) : ""));
            } else {
                std::string new_name = name.empty() ? existing->name : name;
                bool changed = new_name != existing->name ||
                               brand != existing->brand ||
                               category != existing->category ||
                               unit != existing->size_unit ||
                               std::abs(size - existing->size_value) > 1e-9;
                if (changed) {
                    if (apply)
                        backend.update_product(barcode, new_name, brand, category,
                                               size, unit);
                    report.updated++;
                    note("actualiza " + new_name + " (" + barcode + ")");
                }
                if (price) {
                    bool diff = !existing->current_price ||
                                existing->current_price->minor() != price->minor();
                    if (diff) {
                        if (apply)
                            backend.set_price(barcode, *price);
                        report.priced++;
                        note("precio " + barcode + " -> " + price_plain(*price));
                    }
                }
            }

            if (ingreso > 0) {
                if (apply)
                    backend.intake(barcode, ingreso, "csv", costo, supplier);
                report.intakes++;
                note("ingreso +" + std::to_string(ingreso) + " " + barcode +
                     (supplier.empty() ? "" : " (" + supplier + ")"));
            }
        } catch (const std::exception& e) {
            err(e.what());
        }
    }
    return report;
}

} // namespace core::csv
