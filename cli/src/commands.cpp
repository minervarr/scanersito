#include "commands.hpp"

#include "input.hpp"

#include "core/money.hpp"
#include "core/repos/product_repository.hpp"
#include "core/repos/sale_repository.hpp"
#include "core/services/catalog_service.hpp"
#include "core/services/inventory_service.hpp"
#include "core/services/sales_service.hpp"

#include <cctype>
#include <cstdio>
#include <map>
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
bool register_product_flow(InputQueue& queue, core::db::Connection& conn,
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
    core::CatalogService catalog(conn);
    catalog.register_product(*name, *brand, size_value, unit, barcode, price);
    std::printf("    Registered '%s'.\n", name->c_str());
    return true;
}

void print_sale_items(const std::vector<core::SaleItem>& items)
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
    core::SalesService sales(app.conn);

    std::printf("=== NEW SALE ===\n"
                "Scan/type a barcode to add. Commands: done [cash|yape|plin|card],\n"
                "qty <line> <n>, remove <line>, list, cancel\n\n");

    auto       dev = maybe_open_scanner(app);
    InputQueue queue;
    InputSources sources(queue, dev.get());

    int64_t sale = sales.start(app.device_id);

    while (true) {
        auto line = queue.pop();
        if (!line || *line == "cancel") {
            sales.cancel(sale);
            std::printf("Sale cancelled.\n");
            return 0;
        }
        if (line->empty())
            continue;

        auto words = split_words(*line);

        if (words[0] == "done") {
            std::string payment = words.size() > 1 ? words[1] : "cash";
            try {
                auto receipt = sales.complete(sale, payment);
                std::printf("\n=== SALE #%lld COMPLETED (%s) ===\n",
                            static_cast<long long>(receipt.sale.id), payment.c_str());
                print_sale_items(receipt.items);
                std::printf("    %46s %10s\n", "TOTAL:",
                            fmt_money(receipt.sale.total).c_str());
            } catch (const std::exception& e) {
                std::printf("[!] Cannot complete: %s\n", e.what());
                continue; // stay in the sale
            }
            return 0;
        }

        if (words[0] == "list") {
            print_sale_items(sales.items_of(sale));
            std::printf("    TOTAL: %s\n", fmt_money(sales.total(sale)).c_str());
            continue;
        }

        if (words[0] == "qty" && words.size() == 3) {
            auto items = sales.items_of(sale);
            size_t idx = std::strtoul(words[1].c_str(), nullptr, 10);
            int64_t q  = std::strtoll(words[2].c_str(), nullptr, 10);
            if (idx < 1 || idx > items.size() || q < 1) {
                std::printf("[!] Usage: qty <line> <count>\n");
                continue;
            }
            sales.set_quantity(sale, items[idx - 1].id, q);
            std::printf("    TOTAL: %s\n", fmt_money(sales.total(sale)).c_str());
            continue;
        }

        if (words[0] == "remove" && words.size() == 2) {
            auto items = sales.items_of(sale);
            size_t idx = std::strtoul(words[1].c_str(), nullptr, 10);
            if (idx < 1 || idx > items.size()) {
                std::printf("[!] Usage: remove <line>\n");
                continue;
            }
            sales.remove(sale, items[idx - 1].id);
            std::printf("    TOTAL: %s\n", fmt_money(sales.total(sale)).c_str());
            continue;
        }

        if (!looks_like_barcode(*line)) {
            std::printf("[!] Not a barcode or command: '%s'\n", line->c_str());
            continue;
        }

        auto r = sales.add(sale, *line);
        if (r.error == core::SalesService::AddError::UnknownBarcode) {
            if (register_product_flow(queue, app.conn, *line))
                r = sales.add(sale, *line); // product exists now, retry
            else
                continue;
        }
        if (r.error == core::SalesService::AddError::NoPrice) {
            auto p = prompt(queue, "    No price set. Price now (e.g. 3.50): ");
            auto price = p ? Money::parse(*p) : std::nullopt;
            if (!price) { std::printf("    (skipped)\n"); continue; }
            core::CatalogService(app.conn).set_price_by_barcode(*line, *price);
            r = sales.add(sale, *line);
        }
        if (r.error != core::SalesService::AddError::None) {
            std::printf("[!] Could not add item.\n");
            continue;
        }

        std::string size = fmt_size(r.product);
        std::printf("  + %s%s%s  x%lld  @ %s\n",
                    r.product.name.c_str(),
                    size.empty() ? "" : " ", size.c_str(),
                    static_cast<long long>(r.item.quantity),
                    fmt_money(r.item.unit_price).c_str());
        if (r.stock_warning)
            std::printf("    [!] stock says %lld — selling anyway, fix with an adjustment\n",
                        static_cast<long long>(r.product.stock_cached));
        std::printf("    TOTAL: %s\n", fmt_money(r.running_total).c_str());
    }
}

// ---- intake ---------------------------------------------------------------

int cmd_intake(App& app)
{
    core::InventoryService inventory(app.conn);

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

        core::ProductRepository products(app.conn);
        if (!products.find_by_barcode(*line)) {
            if (!register_product_flow(queue, app.conn, *line))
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

        auto p = inventory.intake(*line, qty, app.device_id, "");
        std::printf("  + %s: stock now %lld\n\n", p->name.c_str(),
                    static_cast<long long>(p->stock_cached));
    }
}

// ---- product / price ------------------------------------------------------

int cmd_product(App& app, const std::vector<std::string>& args)
{
    core::ProductRepository products(app.conn);

    if (!args.empty() && args[0] == "add") {
        InputQueue queue;
        InputSources sources(queue, nullptr); // typing only

        auto barcode = prompt(queue, "Barcode (empty for none): ");
        if (!barcode) return 1;
        if (!barcode->empty() && products.find_by_barcode(*barcode)) {
            std::printf("[!] That barcode is already registered.\n");
            return 1;
        }
        // Reuse the interactive flow when we have a barcode; otherwise a
        // reduced prompt set for loose (barcode-less) goods.
        if (!barcode->empty())
            return register_product_flow(queue, app.conn, *barcode) ? 0 : 1;

        auto name = prompt(queue, "Name: ");
        if (!name || name->empty()) return 1;
        auto price_text = prompt(queue, "Price (empty for none): ");
        if (!price_text) return 1;
        std::optional<Money> price =
            price_text->empty() ? std::nullopt : Money::parse(*price_text);
        core::CatalogService(app.conn).register_product(*name, "", 0, "", "", price);
        std::printf("Registered '%s'.\n", name->c_str());
        return 0;
    }

    std::vector<core::Product> list;
    if (!args.empty() && args[0] == "find" && args.size() > 1)
        list = looks_like_barcode(args[1])
                   ? (products.find_by_barcode(args[1])
                          ? std::vector<core::Product>{*products.find_by_barcode(args[1])}
                          : std::vector<core::Product>{})
                   : products.search(args[1]);
    else
        list = products.list_active(); // `product list` and bare `product`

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
    if (!core::CatalogService(app.conn).set_price_by_barcode(args[1], *price)) {
        std::printf("[x] No product has barcode %s\n", args[1].c_str());
        return 1;
    }
    std::printf("Price set to %s\n", fmt_money(*price).c_str());
    return 0;
}

// ---- stock / report ---------------------------------------------------------

int cmd_stock(App& app, const std::vector<std::string>& args)
{
    core::ProductRepository products(app.conn);
    bool negative_only = !args.empty() && args[0] == "--negative";

    auto list = negative_only ? products.list_negative_stock()
                              : products.list_active();

    std::printf("%-4s %-30s %8s\n", "id", "name", "stock");
    for (const auto& p : list)
        std::printf("%-4lld %-30s %8lld\n", static_cast<long long>(p.id),
                    p.name.c_str(), static_cast<long long>(p.stock_cached));
    std::printf("(%zu product(s))\n", list.size());

    if (!negative_only) {
        auto negative = products.list_negative_stock();
        if (!negative.empty())
            std::printf("[!] %zu product(s) have NEGATIVE stock — run "
                        "'scanersito stock --negative'\n", negative.size());
    }
    return 0;
}

int cmd_report(App& app, const std::vector<std::string>& args)
{
    (void)args; // only "today" so far
    core::SaleRepository sales(app.conn);

    std::string today = core::db::iso8601_now_utc().substr(0, 10);
    auto        list  = sales.list_completed(today);

    std::map<int64_t, std::string> method_names;
    for (const auto& pm : sales.payment_methods())
        method_names[pm.id] = pm.name;

    std::printf("=== SALES %s (UTC) ===\n", today.c_str());
    int64_t grand_minor = 0;
    std::map<std::string, int64_t> by_method;
    for (const auto& s : list) {
        std::string method = s.payment_method_id
                                 ? method_names[*s.payment_method_id]
                                 : "?";
        std::printf("  #%-4lld %s  %10s  %s\n", static_cast<long long>(s.id),
                    s.completed_at->c_str(), fmt_money(s.total).c_str(),
                    method.c_str());
        grand_minor += s.total.minor();
        by_method[method] += s.total.minor();
    }
    std::printf("\n  %zu sale(s), total %s\n", list.size(),
                fmt_money(Money::from_minor(grand_minor)).c_str());
    for (const auto& [method, minor] : by_method)
        std::printf("    %-10s %s\n", method.c_str(),
                    fmt_money(Money::from_minor(minor)).c_str());
    return 0;
}

} // namespace cli
