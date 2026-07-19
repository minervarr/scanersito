// ============================================================================
// domain.hpp — the entities of the micro-market, as plain data.
//
// These mirror the database schema (migration v1). All money is core::Money
// (exact minor units), all timestamps are ISO-8601 UTC strings produced by
// the database layer. Behavior lives in the services, not here.
// ============================================================================
#pragma once

#include "core/money.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace core {

// Catalog grouping layer above products (v4). The sellable unit stays
// one-per-barcode; these organize it. Names are unique case-insensitively so
// "Pepsi" and "pepsi" never split. Clients pass NAMES; services resolve to
// ids (find_or_create) — nobody outside core handles a taxonomy id.
struct Brand {
    int64_t     id = 0;
    std::string uuid;
    std::string name;
    std::string manufacturer; // optional "who makes it" (PepsiCo)
    std::string created_at;
};

struct Category {
    int64_t     id = 0;
    std::string uuid;
    std::string name;
    std::string created_at;
};

// Who supplies goods, for reordering ("who sells me this, at what cost").
struct Supplier {
    int64_t     id = 0;
    std::string uuid;
    std::string name;
    std::string phone;
    std::string note;
    std::string created_at;
};

// A sellable item. Identity is the internal id — barcodes are attached
// separately (0..n per product) so barcode-less goods fit the same model.
struct Product {
    int64_t              id = 0;
    std::string          name;
    std::string          brand;                  // name cache (source: brand_id)
    std::string          category;               // name cache (source: category_id)
    int64_t              brand_id = 0;            // 0 = none
    int64_t              category_id = 0;         // 0 = none
    double               size_value = 0;         // 350, 1, 0.5 ... (0 = unspecified)
    std::string          size_unit;              // "ml", "L", "g", "un" ...
    bool                 is_active = true;
    std::optional<Money> current_price;          // cache of latest price_history row
    int64_t              stock_cached = 0;       // cache of sum(stock_movements.delta)
    std::string          created_at;
    std::string          barcode;                // first attached barcode ("" = none);
                                                 // read-only join, for exports/lists
};

struct ProductBarcode {
    std::string barcode;      // primary key — the scanned text
    int64_t     product_id = 0;
    std::string symbology;    // "EAN-13", "UPC-A", ... (may be empty)
    std::string created_at;
};

struct PriceChange {
    int64_t     id = 0;
    int64_t     product_id = 0;
    Money       price;
    std::string valid_from;
};

// A machine/app instance acting on the inventory. The CLI registers itself
// as one; phones and extra sale points join later (client-server phase).
struct Device {
    enum class Role { SalePoint, Register, Admin };

    int64_t     id = 0;
    std::string name;
    Role        role = Role::SalePoint;
    std::string created_at;
    std::string uuid;  // cross-device identity (v2)
    std::string token; // LAN API auth secret; empty for local-only devices
};

struct PaymentMethod {
    int64_t     id = 0;
    std::string code; // stable key: "cash", "yape", "plin", "card", "other"
    std::string name; // display text
};

struct SaleItem {
    int64_t     id = 0;
    int64_t     sale_id = 0;
    int64_t     product_id = 0;
    std::string product_name; // snapshot at sale time — receipts never mutate
    int64_t     quantity = 0;
    Money       unit_price;   // snapshot at sale time
    Money       line_total;
};

struct Sale {
    enum class Status { Open, Completed, Cancelled };

    int64_t                id = 0;
    std::optional<int64_t> device_id;
    Status                 status = Status::Open;
    std::optional<int64_t> payment_method_id; // set on completion
    Money                  total;             // maintained as items change
    std::string            created_at;
    std::optional<std::string> completed_at;
};

// One immutable ledger row. Current stock is always the sum of deltas;
// products.stock_cached is just a transactionally-maintained cache of it.
struct StockMovement {
    enum class Type { Sale, Intake, Adjustment };

    int64_t                id = 0;
    int64_t                product_id = 0;
    int64_t                delta = 0; // negative = leaves the shelf
    Type                   type = Type::Adjustment;
    std::optional<int64_t> sale_id;   // set when type == Sale
    std::optional<int64_t> device_id;
    std::optional<int64_t> supplier_id; // who supplied an intake (v4)
    std::optional<Money>   unit_cost; // what WE paid per unit (intake); v3
    std::string            note;
    std::string            created_at;
};

// Enum <-> stable DB text. Kept here so every layer agrees on the strings.
inline const char* to_db_string(Device::Role r)
{
    switch (r) {
        case Device::Role::SalePoint: return "sale_point";
        case Device::Role::Register:  return "register";
        case Device::Role::Admin:     return "admin";
    }
    return "sale_point";
}

inline const char* to_db_string(Sale::Status s)
{
    switch (s) {
        case Sale::Status::Open:      return "open";
        case Sale::Status::Completed: return "completed";
        case Sale::Status::Cancelled: return "cancelled";
    }
    return "open";
}

inline const char* to_db_string(StockMovement::Type t)
{
    switch (t) {
        case StockMovement::Type::Sale:       return "sale";
        case StockMovement::Type::Intake:     return "intake";
        case StockMovement::Type::Adjustment: return "adjustment";
    }
    return "adjustment";
}

} // namespace core
