#include "commands.hpp"

#include "input.hpp"
#include "os/console.hpp" // send_keystrokes (wedge)

#include "core/cart.hpp"
#include "core/csv_catalog.hpp"
#include "core/money.hpp"

#include <cctype>
#include <cstdio>
#include <fstream>
#include <memory>
#include <sstream>
#include <vector>

namespace cli {

using core::Money;

namespace {

// ---- small helpers ----------------------------------------------------------

std::string fmt_money(const Money& m)
{
    if (m.currency() == "PEN")
        return "S/ " + m.to_string();
    return m.currency() + " " + m.to_string();
}

std::string fmt_size(const core::Product& p)
{
    if (p.size_value == 0 || p.size_unit.empty())
        return "";
    std::ostringstream oss;
    oss << p.size_value << " " << p.size_unit;
    return oss.str();
}

bool looks_like_barcode(const std::string& line)
{
    if (line.size() < 4) return false;
    for (char c : line)
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    return true;
}

std::vector<std::string> split_words(const std::string& line)
{
    std::istringstream iss(line);
    std::vector<std::string> words;
    std::string w;
    while (iss >> w)
        words.push_back(w);
    return words;
}

// Ask one question through the shared input queue (so a connected scanner
// can't wedge the prompt). nullopt = input closed, abort the flow.
std::optional<std::string> prompt(InputQueue& queue, const std::string& text)
{
    std::printf("%s", text.c_str());
    std::fflush(stdout);
    return queue.pop();
}

// Interactive registration for a barcode the catalog doesn't know yet.
// Returns true if the product was created.
bool register_product_flow(InputQueue& queue, core::Backend& backend,
                           const std::string& barcode)
{
    std::printf("    Barcode %s is not registered.\n", barcode.c_str());
    auto answer = prompt(queue, "    Register it now? (y/n): ");
    if (!answer || (*answer != "y" && *answer != "Y"))
        return false;

    auto name = prompt(queue, "    Name: ");
    if (!name || name->empty()) { std::printf("    (aborted)\n"); return false; }
    auto brand = prompt(queue, "    Brand (optional): ");
    if (!brand) return false;
    auto category = prompt(queue, "    Category (optional): ");
    if (!category) return false;
    auto size = prompt(queue, "    Size value (e.g. 350, empty to skip): ");
    if (!size) return false;
    std::string unit;
    if (!size->empty()) {
        auto u = prompt(queue, "    Size unit (ml, L, g, un): ");
        if (!u) return false;
        unit = *u;
    }

    std::optional<Money> price;
    while (true) {
        auto p = prompt(queue, "    Price (e.g. 3.50, empty for none yet): ");
        if (!p) return false;
        if (p->empty()) break;
        price = Money::parse(*p);
        if (price) break;
        std::printf("    Invalid price, try again.\n");
    }

    double size_value = size->empty() ? 0 : std::strtod(size->c_str(), nullptr);
    backend.register_product(*name, *brand, *category, size_value, unit, barcode,
                             price);
    std::printf("    Registered '%s'.\n", name->c_str());
    return true;
}

void print_receipt_items(const std::vector<core::SaleItem>& items)
{
    int n = 1;
    for (const auto& it : items) {
        std::printf("    %2d) %-30s %3lld x %8s = %10s\n", n++,
                    it.product_name.c_str(),
                    static_cast<long long>(it.quantity),
                    fmt_money(it.unit_price).c_str(),
                    fmt_money(it.line_total).c_str());
    }
}

void print_cart(const core::Cart& cart)
{
    int n = 1;
    for (const auto& l : cart.lines()) {
        std::printf("    %2d) %-30s %3lld x %8s = %10s\n", n++,
                    l.product_name.c_str(),
                    static_cast<long long>(l.quantity),
                    fmt_money(l.unit_price).c_str(),
                    fmt_money(l.line_total()).c_str());
    }
    std::printf("    TOTAL: %s\n", fmt_money(cart.total()).c_str());
}

// Opens the scanner unless --keyboard was given; returns nullptr (with a
// notice) when the hardware isn't available so loops fall back to typing.
std::unique_ptr<scanner::UsbScanner> maybe_open_scanner(const App& app)
{
    if (app.keyboard_only)
        return nullptr;

    auto dev = std::make_unique<scanner::UsbScanner>(/*verbose=*/false);
    std::string error;
    if (!dev->open(app.scanner_pid, error)) {
        std::printf("[!] Scanner not available (%s)\n"
                    "[!] Keyboard mode: type barcodes and press Enter.\n\n",
                    error.substr(0, error.find('\n')).c_str());
        return nullptr;
    }
    std::printf("[*] Scanner connected.\n\n");
    return dev;
}

} // namespace

// ---- sell ---------------------------------------------------------------

int cmd_sell(App& app)
{
    std::printf("=== NEW SALE ===\n"
                "Scan/type a barcode to add. Commands: done [cash|yape|plin|card],\n"
                "qty <line> <n>, remove <line>, list, cancel\n\n");

    auto       dev = maybe_open_scanner(app);
    InputQueue queue;
    InputSources sources(queue, dev.get());

    core::Cart cart; // client-side; nothing is written until 'done'

    while (true) {
        auto line = queue.pop();
        if (!line || *line == "cancel") {
            std::printf("Sale cancelled.\n"); // cart discarded, no DB trace
            return 0;
        }
        if (line->empty())
            continue;

        auto words = split_words(*line);

        if (words[0] == "done") {
            if (cart.empty()) {
                std::printf("[!] Nothing scanned yet.\n");
                continue;
            }
            core::SaleRequest request;
            request.payment_code = words.size() > 1 ? words[1] : "cash";
            for (const auto& l : cart.lines()) {
                core::SalesService::RecordedItem item;
                item.product_id   = l.product_id;
                item.product_name = l.product_name;
                item.quantity     = l.quantity;
                item.unit_price   = l.unit_price;
                request.items.push_back(std::move(item));
            }
            try {
                auto receipt = app.backend.record_sale(request);
                std::printf("\n=== SALE #%lld COMPLETED (%s) ===\n",
                            static_cast<long long>(receipt.sale.id),
                            request.payment_code.c_str());
                print_receipt_items(receipt.items);
                std::printf("    %46s %10s\n", "TOTAL:",
                            fmt_money(receipt.sale.total).c_str());
            } catch (const std::exception& e) {
                std::printf("[!] Cannot complete: %s\n", e.what());
                continue; // cart intact — retry with another payment or cancel
            }
            return 0;
        }

        if (words[0] == "list") {
            print_cart(cart);
            continue;
        }

        if (words[0] == "qty" && words.size() == 3) {
            size_t idx = std::strtoul(words[1].c_str(), nullptr, 10);
            int64_t q  = std::strtoll(words[2].c_str(), nullptr, 10);
            try {
                cart.set_quantity(idx, q);
                std::printf("    TOTAL: %s\n", fmt_money(cart.total()).c_str());
            } catch (const std::exception&) {
                std::printf("[!] Usage: qty <line> <count>\n");
            }
            continue;
        }

        if (words[0] == "remove" && words.size() == 2) {
            size_t idx = std::strtoul(words[1].c_str(), nullptr, 10);
            try {
                cart.remove(idx);
                std::printf("    TOTAL: %s\n", fmt_money(cart.total()).c_str());
            } catch (const std::exception&) {
                std::printf("[!] Usage: remove <line>\n");
            }
            continue;
        }

        if (!looks_like_barcode(*line)) {
            std::printf("[!] Not a barcode or command: '%s'\n", line->c_str());
            continue;
        }

        auto product = app.backend.lookup_product(*line);
        if (!product) {
            if (!register_product_flow(queue, app.backend, *line))
                continue;
            product = app.backend.lookup_product(*line);
            if (!product)
                continue;
        }
        if (!product->is_active) {
            std::printf("[!] '%s' is retired — not for sale\n",
                        product->name.c_str());
            continue;
        }
        if (!product->current_price) {
            auto p = prompt(queue, "    No price set. Price now (e.g. 3.50): ");
            auto price = p ? Money::parse(*p) : std::nullopt;
            if (!price) { std::printf("    (skipped)\n"); continue; }
            app.backend.set_price(*line, *price);
            product = app.backend.lookup_product(*line);
        }

        auto out = cart.add(*product, *line);

        std::string size = fmt_size(*product);
        std::printf("  + %s%s%s  x%lld  @ %s\n",
                    product->name.c_str(),
                    size.empty() ? "" : " ", size.c_str(),
                    static_cast<long long>(out.line.quantity),
                    fmt_money(out.line.unit_price).c_str());
        if (out.stock_warning)
            std::printf("    [!] stock says %lld — selling anyway, fix with an adjustment\n",
                        static_cast<long long>(product->stock_cached));
        std::printf("    TOTAL: %s\n", fmt_money(cart.total()).c_str());
    }
}

// ---- intake ---------------------------------------------------------------

int cmd_intake(App& app)
{
    std::printf("=== STOCK INTAKE ===\n"
                "Scan/type a barcode, then enter the quantity received.\n"
                "Type 'done' to finish.\n\n");

    auto       dev = maybe_open_scanner(app);
    InputQueue queue;
    InputSources sources(queue, dev.get());

    while (true) {
        auto line = queue.pop();
        if (!line || *line == "done")
            return 0;
        if (line->empty())
            continue;

        if (!looks_like_barcode(*line)) {
            std::printf("[!] Not a barcode: '%s'\n", line->c_str());
            continue;
        }

        if (!app.backend.lookup_product(*line)) {
            if (!register_product_flow(queue, app.backend, *line))
                continue;
        }

        auto qty_text = prompt(queue, "    Quantity received [1]: ");
        if (!qty_text)
            return 0;
        int64_t qty = qty_text->empty() ? 1 : std::strtoll(qty_text->c_str(), nullptr, 10);
        if (qty < 1) {
            std::printf("[!] Quantity must be >= 1\n");
            continue;
        }

        // Purchase cost per unit — optional; empty = unknown (NOT zero).
        std::optional<Money> cost;
        auto cost_text = prompt(queue, "    Unit cost (optional, e.g. 2.80): ");
        if (!cost_text)
            return 0;
        if (!cost_text->empty()) {
            cost = Money::parse(*cost_text);
            if (!cost)
                std::printf("    [!] Invalid cost, stored as unknown\n");
        }

        auto supplier = prompt(queue, "    Supplier (optional): ");
        if (!supplier)
            return 0;

        auto p = app.backend.intake(*line, qty, "", cost, *supplier);
        std::printf("  + %s: stock now %lld\n\n", p->name.c_str(),
                    static_cast<long long>(p->stock_cached));
    }
}

// ---- product / price ------------------------------------------------------

int cmd_product(App& app, const std::vector<std::string>& args)
{
    if (!args.empty() && args[0] == "add") {
        InputQueue queue;
        InputSources sources(queue, nullptr); // typing only

        auto barcode = prompt(queue, "Barcode (empty for none): ");
        if (!barcode) return 1;
        if (!barcode->empty() && app.backend.lookup_product(*barcode)) {
            std::printf("[!] That barcode is already registered.\n");
            return 1;
        }
        if (!barcode->empty())
            return register_product_flow(queue, app.backend, *barcode) ? 0 : 1;

        auto name = prompt(queue, "Name: ");
        if (!name || name->empty()) return 1;
        auto price_text = prompt(queue, "Price (empty for none): ");
        if (!price_text) return 1;
        std::optional<Money> price =
            price_text->empty() ? std::nullopt : Money::parse(*price_text);
        app.backend.register_product(*name, "", "", 0, "", "", price);
        std::printf("Registered '%s'.\n", name->c_str());
        return 0;
    }

    // product edit <barcode> — interactive; empty answers keep current values.
    if (!args.empty() && args[0] == "edit" && args.size() > 1) {
        auto p = app.backend.lookup_product(args[1]);
        if (!p) {
            std::printf("[x] No product has barcode %s\n", args[1].c_str());
            return 1;
        }
        InputQueue   queue;
        InputSources sources(queue, nullptr);

        std::printf("Editing '%s' (empty keeps the current value)\n", p->name.c_str());
        auto name = prompt(queue, "Name [" + p->name + "]: ");
        if (!name) return 1;
        auto brand = prompt(queue, "Brand [" + p->brand + "]: ");
        if (!brand) return 1;
        auto category = prompt(queue, "Category [" + p->category + "]: ");
        if (!category) return 1;
        auto size = prompt(queue, "Size value [" + fmt_size(*p) + "]: ");
        if (!size) return 1;
        std::string unit = p->size_unit;
        double      size_value = p->size_value;
        if (!size->empty()) {
            size_value = std::strtod(size->c_str(), nullptr);
            auto u = prompt(queue, "Size unit [" + p->size_unit + "]: ");
            if (!u) return 1;
            if (!u->empty()) unit = *u;
        }
        app.backend.update_product(args[1],
                                   name->empty() ? p->name : *name,
                                   brand->empty() ? p->brand : *brand,
                                   category->empty() ? p->category : *category,
                                   size_value, unit);
        std::printf("Updated.\n");
        return 0;
    }

    // product retire <barcode> — discontinue (hidden from listings, refused at sale).
    if (!args.empty() && args[0] == "retire" && args.size() > 1) {
        auto p = app.backend.lookup_product(args[1]);
        if (!p) {
            std::printf("[x] No product has barcode %s\n", args[1].c_str());
            return 1;
        }
        InputQueue   queue;
        InputSources sources(queue, nullptr);
        auto sure = prompt(queue, "Retire '" + p->name + "'? (y/n): ");
        if (!sure || (*sure != "y" && *sure != "Y")) {
            std::printf("(kept)\n");
            return 0;
        }
        app.backend.retire_product(args[1]);
        std::printf("Retired. Old receipts keep its name; the barcode can no "
                    "longer be sold.\n");
        return 0;
    }

    std::vector<core::Product> list;
    if (!args.empty() && args[0] == "find" && args.size() > 1) {
        if (looks_like_barcode(args[1])) {
            if (auto p = app.backend.lookup_product(args[1]))
                list.push_back(*p);
        } else {
            list = app.backend.search_products(args[1]);
        }
    } else {
        list = app.backend.search_products(""); // everything active
    }

    std::printf("%-4s %-30s %-12s %10s %8s\n", "id", "name", "size", "price", "stock");
    for (const auto& p : list) {
        std::printf("%-4lld %-30s %-12s %10s %8lld\n",
                    static_cast<long long>(p.id), p.name.c_str(),
                    fmt_size(p).c_str(),
                    p.current_price ? fmt_money(*p.current_price).c_str() : "-",
                    static_cast<long long>(p.stock_cached));
    }
    std::printf("(%zu product(s))\n", list.size());
    return 0;
}

int cmd_price(App& app, const std::vector<std::string>& args)
{
    if (args.size() != 3 || args[0] != "set") {
        std::printf("Usage: scanersito price set <barcode> <price>\n");
        return 1;
    }
    auto price = Money::parse(args[2]);
    if (!price) {
        std::printf("[x] Invalid price '%s' (e.g. 3.50)\n", args[2].c_str());
        return 1;
    }
    if (!app.backend.set_price(args[1], *price)) {
        std::printf("[x] No product has barcode %s\n", args[1].c_str());
        return 1;
    }
    std::printf("Price set to %s\n", fmt_money(*price).c_str());
    return 0;
}

// ---- stock / report ---------------------------------------------------------

int cmd_stock(App& app, const std::vector<std::string>& args)
{
    // stock adjust <barcode> <delta> [note...] — recounts, breakage, theft.
    if (!args.empty() && args[0] == "adjust") {
        if (args.size() < 3) {
            std::printf("Usage: scanersito stock adjust <barcode> <delta> [note]\n");
            return 1;
        }
        int64_t delta = std::strtoll(args[2].c_str(), nullptr, 10);
        if (delta == 0) {
            std::printf("[x] Delta must be a non-zero integer (e.g. -3)\n");
            return 1;
        }
        std::string note;
        for (size_t i = 3; i < args.size(); ++i)
            note += (note.empty() ? "" : " ") + args[i];

        auto p = app.backend.adjust(args[1], delta, note);
        if (!p) {
            std::printf("[x] No product has barcode %s\n", args[1].c_str());
            return 1;
        }
        std::printf("%s: stock now %lld\n", p->name.c_str(),
                    static_cast<long long>(p->stock_cached));
        return 0;
    }

    bool negative_only = !args.empty() && args[0] == "--negative";
    auto list = app.backend.stock_report(negative_only);

    std::printf("%-4s %-30s %8s\n", "id", "name", "stock");
    for (const auto& p : list)
        std::printf("%-4lld %-30s %8lld\n", static_cast<long long>(p.id),
                    p.name.c_str(), static_cast<long long>(p.stock_cached));
    std::printf("(%zu product(s))\n", list.size());

    if (!negative_only) {
        auto negative = app.backend.stock_report(true);
        if (!negative.empty())
            std::printf("[!] %zu product(s) have NEGATIVE stock — run "
                        "'scanersito stock --negative'\n", negative.size());
    }
    return 0;
}

// ---- spreadsheet bridge (LibreOffice / Excel) ------------------------------

int cmd_export(App& app, const std::vector<std::string>& args)
{
    std::string path = args.empty() ? "catalogo.csv" : args[0];
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        std::printf("[x] No se pudo escribir %s\n", path.c_str());
        return 1;
    }
    out << core::csv::export_catalog(app.backend);
    std::printf("Catalogo exportado a %s\n"
                "Abrelo en LibreOffice o Excel, edita precios / agrega filas / "
                "llena la columna 'ingreso' con lo que llego, y luego:\n"
                "  scanersito import %s\n",
                path.c_str(), path.c_str());
    return 0;
}

int cmd_import(App& app, const std::vector<std::string>& args)
{
    // `--preview` (or `-n`) anywhere = dry-run: show what WOULD change, write
    // nothing. Everything else is the file path (default catalogo.csv).
    bool        preview = false;
    std::string path;
    for (const std::string& a : args) {
        if (a == "--preview" || a == "-n") preview = true;
        else if (path.empty())             path = a;
    }
    if (path.empty()) path = "catalogo.csv";

    std::ifstream in(path, std::ios::binary);
    if (!in) {
        std::printf("[x] No se pudo leer %s\n", path.c_str());
        return 1;
    }
    std::stringstream ss;
    ss << in.rdbuf();

    auto report = core::csv::import_catalog(app.backend, ss.str(), !preview);

    if (preview)
        std::printf("=== VISTA PREVIA (no se escribio nada) ===\n");
    for (const std::string& c : report.changes)
        std::printf("  %s\n", c.c_str());
    std::printf("%s: %d nuevo(s), %d actualizado(s), %d precio(s), "
                "%d ingreso(s).\n",
                preview ? "Se aplicaria" : "Importado",
                report.registered, report.updated, report.priced, report.intakes);
    for (const std::string& e : report.errors)
        std::printf("  [!] %s\n", e.c_str());
    if (!report.errors.empty())
        std::printf("%zu fila(s) con error %s.\n", report.errors.size(),
                    preview ? "se ignorarian" : "fueron ignoradas; el resto se aplico");
    if (preview) {
        std::printf("\nRevisa el resumen. Para aplicarlo:\n  scanersito import %s\n",
                    path.c_str());
    } else if (report.intakes > 0) {
        std::printf("\n[!] La columna 'ingreso' YA sumo al stock. NO importes\n"
                    "    este mismo archivo otra vez (sumaria de nuevo). Para\n"
                    "    la proxima entrega, exporta un archivo nuevo.\n");
    }
    return 0;
}

// ---- suppliers (v4 catalog) -----------------------------------------------

int cmd_suppliers(App& app, const std::vector<std::string>& /*args*/)
{
    auto suppliers = app.backend.list_suppliers();
    if (suppliers.empty()) {
        std::printf("(sin proveedores todavia — se crean al registrar un "
                    "ingreso con proveedor)\n");
        return 0;
    }
    std::printf("Proveedores (%zu):\n", suppliers.size());
    for (const auto& s : suppliers) {
        std::printf("  %-28s %s%s\n", s.name.c_str(),
                    s.phone.empty() ? "" : ("tel " + s.phone).c_str(),
                    s.note.empty() ? "" : ("  " + s.note).c_str());
    }
    return 0;
}

// Keyboard-wedge bridge: scanner -> keystrokes into the focused window.
int cmd_wedge(uint16_t pid)
{
    std::printf("=== MODO TECLADO (para hojas de calculo) ===\n"
                "Abre LibreOffice/Excel y haz clic en una celda. Cada escaneo se\n"
                "escribe ahi y salta a la siguiente fila. Ctrl+C para salir.\n\n");

    scanner::UsbScanner dev(/*verbose=*/false);
    std::string         error;
    if (!dev.open(pid, error)) {
        std::fprintf(stderr, "[x] %s\n", error.c_str());
        return 1;
    }
    std::printf("[*] Escaner conectado. Escanea productos...\n");

    while (true) {
        std::string code;
        auto st = dev.read_barcode(code, 5000, error);
        if (st == scanner::ReadStatus::Ok && !code.empty()) {
            std::printf("  %s\n", code.c_str());
            if (!send_keystrokes(code + "\n"))
                std::fprintf(stderr, "[!] No se pudo enviar el texto "
                                     "(solo Windows).\n");
        } else if (st == scanner::ReadStatus::Error) {
            std::fprintf(stderr, "\n[x] %s Saliendo.\n", error.c_str());
            return 1;
        }
    }
}

int cmd_report(App& app, const std::vector<std::string>& args)
{
    // report [today|YYYY-MM-DD] — local (shop) day boundaries.
    std::string date;
    if (!args.empty() && args[0] != "today") {
        date = args[0];
        if (date.size() != 10 || date[4] != '-' || date[7] != '-') {
            std::printf("Usage: scanersito report [today|YYYY-MM-DD]\n");
            return 1;
        }
    }
    auto report = app.backend.report(date);

    std::printf("=== SALES %s ===\n", report.date.c_str());
    for (const auto& s : report.sales)
        std::printf("  #%-4lld %s  %10s  %s\n", static_cast<long long>(s.sale_id),
                    s.completed_at.c_str(), fmt_money(s.total).c_str(),
                    s.payment_name.c_str());

    std::printf("\n  %zu sale(s), total %s\n", report.sales.size(),
                fmt_money(report.grand_total).c_str());
    for (const auto& [method, amount] : report.by_method)
        std::printf("    %-10s %s\n", method.c_str(), fmt_money(amount).c_str());
    return 0;
}

} // namespace cli
