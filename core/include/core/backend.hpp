// ============================================================================
// backend.hpp — the seam between clients and the system.
//
// Everything a client UI does goes through this interface and nothing else.
// Two implementations:
//   * LocalBackend  (core)  — direct database access, the standalone mode.
//   * RemoteBackend (net/)  — same operations over HTTP to `scanersito serve`.
// A client written against Backend cannot tell the difference; that is the
// whole point — the CLI today, the Vulkan GUI and the phone app tomorrow.
//
// Failures throw BackendError with a user-presentable message ("server
// unreachable", "unknown payment method", ...).
// ============================================================================
#pragma once

#include "core/domain.hpp"
#include "core/money.hpp"
#include "core/services/sales_service.hpp"

#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace core {

class BackendError : public std::runtime_error {
public:
    explicit BackendError(const std::string& what) : std::runtime_error(what) {}
};

struct BackendInfo {
    std::string name;     // server/device name
    std::string version;
    std::string currency; // ISO 4217, e.g. "PEN"
};

// A finished client-side cart, ready to be recorded atomically.
struct SaleRequest {
    std::vector<SalesService::RecordedItem> items;
    std::string                             payment_code;
};

struct DailyReport {
    struct Line {
        int64_t     sale_id = 0;
        std::string completed_at;
        Money       total;
        std::string payment_name;
    };
    std::string                                date; // local "YYYY-MM-DD"
    std::vector<Line>                          sales;
    Money                                      grand_total;
    std::vector<std::pair<std::string, Money>> by_method;
};

class Backend {
public:
    virtual ~Backend() = default;

    virtual BackendInfo info() = 0;

    virtual std::optional<Product> lookup_product(const std::string& barcode) = 0;

    // Empty barcode = loose goods. brand/category are NAMES (resolved to rows
    // server-side); empty = none. Returns the new product's id.
    virtual int64_t register_product(const std::string& name,
                                     const std::string& brand,
                                     const std::string& category,
                                     double size_value,
                                     const std::string& size_unit,
                                     const std::string& barcode,
                                     std::optional<Money> price) = 0;

    // false = no product carries that barcode.
    virtual bool set_price(const std::string& barcode, const Money& price) = 0;

    // Catalog corrections; receipts keep their snapshots. false = unknown barcode.
    virtual bool update_product(const std::string& barcode,
                                const std::string& name,
                                const std::string& brand,
                                const std::string& category, double size_value,
                                const std::string& size_unit) = 0;

    // Discontinue: hidden from search/stock, refused at the sale (clients
    // check is_active). false = unknown barcode.
    virtual bool retire_product(const std::string& barcode) = 0;

    // Goods received. `cost` = purchase price per unit when known (v3);
    // `supplier` = who delivered it, a name (v4). Returns the refreshed
    // product, nullopt if the barcode is unknown.
    virtual std::optional<Product> intake(const std::string& barcode,
                                          int64_t quantity,
                                          const std::string& note,
                                          std::optional<Money> cost = std::nullopt,
                                          const std::string& supplier = "") = 0;

    // Autocomplete sources (v4) — the distinct names already in the catalog.
    virtual std::vector<Brand>    list_brands() = 0;
    virtual std::vector<Category> list_categories() = 0;
    virtual std::vector<Supplier> list_suppliers() = 0;

    // Manual stock correction (recount, breakage): delta may be negative.
    // Returns the refreshed product, nullopt if the barcode is unknown.
    virtual std::optional<Product> adjust(const std::string& barcode,
                                          int64_t delta,
                                          const std::string& note) = 0;

    virtual SalesService::Receipt record_sale(const SaleRequest& request) = 0;

    virtual std::vector<Product> stock_report(bool negative_only) = 0;

    // Empty text = every active product.
    virtual std::vector<Product> search_products(const std::string& text) = 0;

    // Sales for one LOCAL calendar day (shop's clock); "" = today.
    virtual DailyReport report(const std::string& local_date) = 0;
};

} // namespace core
