// ============================================================================
// protocol.hpp — the JSON wire format, in ONE place.
//
// Both sides of the LAN API use these mappings: ApiServer serializes what
// LocalBackend returns; RemoteBackend deserializes it back into the same
// core types. Change a field here and both sides stay in step.
//
// Conventions: money travels as integer minor units + the currency string
// (never floats); absent values are JSON null; timestamps are ISO-8601 UTC.
// ============================================================================
#pragma once

#include "core/backend.hpp"
#include "core/domain.hpp"

#include <nlohmann/json.hpp>

namespace net {

using json = nlohmann::json;

// ---- products ---------------------------------------------------------------

inline json product_to_json(const core::Product& p)
{
    return json{
        { "id", p.id },
        { "name", p.name },
        { "brand", p.brand },
        { "size_value", p.size_value },
        { "size_unit", p.size_unit },
        { "is_active", p.is_active },
        { "current_price_minor",
          p.current_price ? json(p.current_price->minor()) : json(nullptr) },
        { "currency",
          p.current_price ? json(p.current_price->currency()) : json(nullptr) },
        { "stock_cached", p.stock_cached },
        { "created_at", p.created_at },
        { "barcode", p.barcode },
        { "category", p.category },
    };
}

inline core::Product product_from_json(const json& j)
{
    core::Product p;
    p.id           = j.at("id").get<int64_t>();
    p.name         = j.at("name").get<std::string>();
    p.brand        = j.value("brand", "");
    p.size_value   = j.value("size_value", 0.0);
    p.size_unit    = j.value("size_unit", "");
    p.is_active    = j.value("is_active", true);
    p.stock_cached = j.value("stock_cached", static_cast<int64_t>(0));
    p.created_at   = j.value("created_at", "");
    p.barcode      = j.value("barcode", "");
    p.category     = j.value("category", "");
    if (j.contains("current_price_minor") && !j["current_price_minor"].is_null())
        p.current_price = core::Money::from_minor(
            j["current_price_minor"].get<int64_t>(),
            j.value("currency", core::Money::DEFAULT_CURRENCY));
    return p;
}

// ---- taxonomy (brands / categories / suppliers) — autocomplete --------------

inline json brands_to_json(const std::vector<core::Brand>& brands)
{
    json out = json::array();
    for (const auto& b : brands)
        out.push_back(json{ { "name", b.name }, { "manufacturer", b.manufacturer } });
    return out;
}

inline std::vector<core::Brand> brands_from_json(const json& j)
{
    std::vector<core::Brand> out;
    for (const json& e : j) {
        core::Brand b;
        b.name         = e.at("name").get<std::string>();
        b.manufacturer = e.value("manufacturer", "");
        out.push_back(std::move(b));
    }
    return out;
}

inline json categories_to_json(const std::vector<core::Category>& cats)
{
    json out = json::array();
    for (const auto& c : cats)
        out.push_back(json{ { "name", c.name } });
    return out;
}

inline std::vector<core::Category> categories_from_json(const json& j)
{
    std::vector<core::Category> out;
    for (const json& e : j) {
        core::Category c;
        c.name = e.at("name").get<std::string>();
        out.push_back(std::move(c));
    }
    return out;
}

inline json suppliers_to_json(const std::vector<core::Supplier>& sups)
{
    json out = json::array();
    for (const auto& s : sups)
        out.push_back(json{ { "name", s.name }, { "phone", s.phone } });
    return out;
}

inline std::vector<core::Supplier> suppliers_from_json(const json& j)
{
    std::vector<core::Supplier> out;
    for (const json& e : j) {
        core::Supplier s;
        s.name  = e.at("name").get<std::string>();
        s.phone = e.value("phone", "");
        out.push_back(std::move(s));
    }
    return out;
}

// ---- sale request / receipt -------------------------------------------------

inline json sale_request_to_json(const core::SaleRequest& r)
{
    json items = json::array();
    for (const auto& item : r.items)
        items.push_back(json{
            { "product_id", item.product_id },
            { "product_name", item.product_name },
            { "quantity", item.quantity },
            { "unit_price_minor", item.unit_price.minor() },
            { "currency", item.unit_price.currency() },
        });
    return json{ { "payment_code", r.payment_code }, { "items", items } };
}

inline core::SaleRequest sale_request_from_json(const json& j)
{
    core::SaleRequest r;
    r.payment_code = j.at("payment_code").get<std::string>();
    for (const json& item : j.at("items")) {
        core::SalesService::RecordedItem rec;
        rec.product_id   = item.at("product_id").get<int64_t>();
        rec.product_name = item.at("product_name").get<std::string>();
        rec.quantity     = item.at("quantity").get<int64_t>();
        rec.unit_price   = core::Money::from_minor(
            item.at("unit_price_minor").get<int64_t>(),
            item.value("currency", core::Money::DEFAULT_CURRENCY));
        r.items.push_back(std::move(rec));
    }
    return r;
}

inline json receipt_to_json(const core::SalesService::Receipt& r)
{
    json items = json::array();
    for (const auto& item : r.items)
        items.push_back(json{
            { "product_id", item.product_id },
            { "product_name", item.product_name },
            { "quantity", item.quantity },
            { "unit_price_minor", item.unit_price.minor() },
            { "line_total_minor", item.line_total.minor() },
        });
    return json{
        { "sale_id", r.sale.id },
        { "total_minor", r.sale.total.minor() },
        { "currency", r.sale.total.currency() },
        { "completed_at", r.sale.completed_at.value_or("") },
        { "items", items },
    };
}

inline core::SalesService::Receipt receipt_from_json(const json& j)
{
    core::SalesService::Receipt r;
    r.sale.id     = j.at("sale_id").get<int64_t>();
    r.sale.status = core::Sale::Status::Completed;
    r.sale.total  = core::Money::from_minor(
        j.at("total_minor").get<int64_t>(),
        j.value("currency", core::Money::DEFAULT_CURRENCY));
    std::string completed = j.value("completed_at", "");
    if (!completed.empty())
        r.sale.completed_at = completed;

    for (const json& item : j.at("items")) {
        core::SaleItem it;
        it.sale_id      = r.sale.id;
        it.product_id   = item.at("product_id").get<int64_t>();
        it.product_name = item.at("product_name").get<std::string>();
        it.quantity     = item.at("quantity").get<int64_t>();
        it.unit_price   = core::Money::from_minor(
            item.at("unit_price_minor").get<int64_t>(), r.sale.total.currency());
        it.line_total   = core::Money::from_minor(
            item.at("line_total_minor").get<int64_t>(), r.sale.total.currency());
        r.items.push_back(std::move(it));
    }
    return r;
}

// ---- daily report -----------------------------------------------------------

inline json report_to_json(const core::DailyReport& r)
{
    json sales = json::array();
    for (const auto& s : r.sales)
        sales.push_back(json{
            { "sale_id", s.sale_id },
            { "completed_at", s.completed_at },
            { "total_minor", s.total.minor() },
            { "payment_name", s.payment_name },
        });
    json by_method = json::array();
    for (const auto& [name, amount] : r.by_method)
        by_method.push_back(json{ { "name", name },
                                  { "total_minor", amount.minor() } });
    return json{
        { "date", r.date },
        { "sales", sales },
        { "grand_total_minor", r.grand_total.minor() },
        { "currency", r.grand_total.currency() },
        { "by_method", by_method },
    };
}

inline core::DailyReport report_from_json(const json& j)
{
    core::DailyReport r;
    r.date = j.value("date", "");
    std::string cur = j.value("currency", core::Money::DEFAULT_CURRENCY);
    for (const json& s : j.at("sales")) {
        core::DailyReport::Line line;
        line.sale_id      = s.at("sale_id").get<int64_t>();
        line.completed_at = s.value("completed_at", "");
        line.total        = core::Money::from_minor(
            s.at("total_minor").get<int64_t>(), cur);
        line.payment_name = s.value("payment_name", "?");
        r.sales.push_back(std::move(line));
    }
    r.grand_total = core::Money::from_minor(
        j.at("grand_total_minor").get<int64_t>(), cur);
    for (const json& m : j.at("by_method"))
        r.by_method.emplace_back(
            m.at("name").get<std::string>(),
            core::Money::from_minor(m.at("total_minor").get<int64_t>(), cur));
    return r;
}

} // namespace net
