// Backend seam: the one interface clients talk to. LocalBackend must behave
// exactly like the services it wraps — these tests are the contract that
// RemoteBackend must also satisfy (they run against it later over HTTP).
#include "harness.hpp"

#include "core/backend.hpp"
#include "core/backend_local.hpp"
#include "core/version.hpp"
#include "core/db/database.hpp"
#include "core/db/migrator.hpp"

using namespace core;

static std::unique_ptr<db::Connection> make_db()
{
    auto conn = db::open_sqlite(":memory:");
    db::migrate(*conn);
    return conn;
}

TEST(backend_info_reports_currency_and_version)
{
    auto conn = make_db();
    LocalBackend backend(*conn, std::nullopt);
    CHECK_EQ(backend.info().currency, std::string("PEN"));
    CHECK_EQ(backend.info().version,
             std::string("scanersito/") + core::kVersion);
}

TEST(backend_register_and_lookup_product)
{
    auto conn = make_db();
    LocalBackend backend(*conn, std::nullopt);

    backend.register_product("Coca-Cola", "Coca-Cola", "", 350, "ml",
                             "7750049013952", Money::from_minor(350));

    auto p = backend.lookup_product("7750049013952");
    CHECK(p.has_value());
    CHECK_EQ(p->name, std::string("Coca-Cola"));
    CHECK_EQ(p->current_price->minor(), 350);
    CHECK(!backend.lookup_product("0000000000000").has_value());
}

TEST(backend_set_price)
{
    auto conn = make_db();
    LocalBackend backend(*conn, std::nullopt);
    backend.register_product("Pan", "", "", 0, "", "22222222", std::nullopt);

    CHECK(backend.set_price("22222222", Money::from_minor(50)));
    CHECK(!backend.set_price("0000000000000", Money::from_minor(50)));
    CHECK_EQ(backend.lookup_product("22222222")->current_price->minor(), 50);
}

TEST(backend_intake_and_stock_report)
{
    auto conn = make_db();
    LocalBackend backend(*conn, std::nullopt);
    backend.register_product("Coca-Cola", "", "", 350, "ml", "7750049013952",
                             Money::from_minor(350));

    auto p = backend.intake("7750049013952", 12, "delivery");
    CHECK(p.has_value());
    CHECK_EQ(p->stock_cached, 12);
    CHECK(!backend.intake("0000000000000", 1, "").has_value());

    CHECK_EQ(backend.stock_report(false).size(), static_cast<size_t>(1));
    CHECK_EQ(backend.stock_report(true).size(), static_cast<size_t>(0));
}

TEST(backend_intake_persists_cost)
{
    auto conn = make_db();
    LocalBackend backend(*conn, std::nullopt);
    backend.register_product("Coca-Cola", "", "", 350, "ml", "7750049013952",
                             Money::from_minor(500));

    backend.intake("7750049013952", 6, "lote 4", Money::from_minor(310));

    auto stmt = conn->prepare(
        "SELECT unit_cost_minor FROM stock_movements WHERE type='intake'");
    CHECK(stmt->step());
    CHECK_EQ(stmt->column_int(0), 310);
}

TEST(backend_adjust_corrects_stock)
{
    auto conn = make_db();
    LocalBackend backend(*conn, std::nullopt);
    backend.register_product("Pan", "", "", 0, "", "22222222", Money::from_minor(50));
    backend.intake("22222222", 10, "");

    auto p = backend.adjust("22222222", -3, "recuento");
    CHECK(p.has_value());
    CHECK_EQ(p->stock_cached, 7);
    CHECK(!backend.adjust("00000000", 1, "").has_value()); // unknown barcode

    auto stmt = conn->prepare(
        "SELECT delta, note FROM stock_movements WHERE type='adjustment'");
    CHECK(stmt->step());
    CHECK_EQ(stmt->column_int(0), -3);
    CHECK_EQ(stmt->column_text(1), std::string("recuento"));
}

TEST(backend_record_sale_full_flow)
{
    auto conn = make_db();
    LocalBackend backend(*conn, std::nullopt);
    backend.register_product("Coca-Cola", "", "", 350, "ml", "7750049013952",
                             Money::from_minor(350));
    backend.intake("7750049013952", 5, "");

    SaleRequest req;
    SalesService::RecordedItem item;
    item.product_id   = backend.lookup_product("7750049013952")->id;
    item.product_name = "Coca-Cola";
    item.quantity     = 2;
    item.unit_price   = Money::from_minor(350);
    req.items.push_back(item);
    req.payment_code = "yape";

    auto receipt = backend.record_sale(req);
    CHECK(receipt.sale.status == Sale::Status::Completed);
    CHECK_EQ(receipt.sale.total.minor(), 700);
    CHECK_EQ(backend.lookup_product("7750049013952")->stock_cached, 3);

    auto report = backend.report(""); // "" = today, server-local
    CHECK_EQ(report.sales.size(), static_cast<size_t>(1));
    CHECK_EQ(report.grand_total.minor(), 700);
    CHECK_EQ(report.by_method.size(), static_cast<size_t>(1));
    CHECK_EQ(report.by_method[0].first, std::string("Yape"));
    CHECK_EQ(report.date.size(), static_cast<size_t>(10)); // YYYY-MM-DD

    auto past = backend.report("1999-01-01");
    CHECK_EQ(past.sales.size(), static_cast<size_t>(0));
    CHECK_EQ(past.date, std::string("1999-01-01"));
}

TEST(backend_update_product_keeps_old_receipts)
{
    auto conn = make_db();
    LocalBackend backend(*conn, std::nullopt);
    backend.register_product("Coca Cola", "", "", 0, "", "7750049013952",
                             Money::from_minor(350));

    SaleRequest req;
    SalesService::RecordedItem item;
    item.product_id   = backend.lookup_product("7750049013952")->id;
    item.product_name = "Coca Cola";
    item.quantity     = 1;
    item.unit_price   = Money::from_minor(350);
    req.items.push_back(item);
    req.payment_code = "cash";
    backend.record_sale(req);

    CHECK(backend.update_product("7750049013952", "Coca-Cola 350ml",
                                 "Coca-Cola", "", 350, "ml"));
    CHECK(!backend.update_product("000000", "X", "", "", 0, ""));
    CHECK_EQ(backend.lookup_product("7750049013952")->name,
             std::string("Coca-Cola 350ml"));

    // The receipt keeps the name the customer saw — snapshots never mutate.
    auto stmt = conn->prepare("SELECT product_name FROM sale_items");
    CHECK(stmt->step());
    CHECK_EQ(stmt->column_text(0), std::string("Coca Cola"));
}

TEST(backend_retire_product)
{
    auto conn = make_db();
    LocalBackend backend(*conn, std::nullopt);
    backend.register_product("Viejo", "", "", 0, "", "88888888",
                             Money::from_minor(100));

    CHECK(backend.retire_product("88888888"));
    CHECK(!backend.retire_product("000000"));

    CHECK_EQ(backend.search_products("").size(), static_cast<size_t>(0));
    CHECK_EQ(backend.stock_report(false).size(), static_cast<size_t>(0));
    auto p = backend.lookup_product("88888888");
    CHECK(p.has_value());
    CHECK(!p->is_active);
}

TEST(backend_search_products)
{
    auto conn = make_db();
    LocalBackend backend(*conn, std::nullopt);
    backend.register_product("Coca-Cola", "", "", 350, "ml", "7750049013952",
                             Money::from_minor(350));
    backend.register_product("Galleta Soda", "Field", "", 140, "g", "33333333",
                             Money::from_minor(120));

    CHECK_EQ(backend.search_products("cola").size(), static_cast<size_t>(1));
    CHECK_EQ(backend.search_products("").size(),     static_cast<size_t>(2)); // all
}

// v4 catalog: brand/category arrive as names, resolve to rows, and come back
// as the product's cached names; the distinct names feed autocomplete.
static bool has_name(const std::vector<std::string>& names, const std::string& n)
{
    for (const auto& x : names)
        if (x == n) return true;
    return false;
}

TEST(backend_register_carries_brand_and_category_names)
{
    auto conn = make_db();
    LocalBackend backend(*conn, std::nullopt);
    backend.register_product("Shampoo Frescura", "MarcaPrueba", "Cuidado personal",
                             400, "ml", "1111111111116", Money::from_minor(890));

    auto p = backend.lookup_product("1111111111116");
    CHECK(p.has_value());
    CHECK_EQ(p->brand, std::string("MarcaPrueba"));
    CHECK_EQ(p->category, std::string("Cuidado personal"));

    std::vector<std::string> brands, cats;
    for (const auto& b : backend.list_brands())     brands.push_back(b.name);
    for (const auto& c : backend.list_categories()) cats.push_back(c.name);
    CHECK(has_name(brands, "MarcaPrueba"));
    CHECK(has_name(cats, "Cuidado personal"));
}

TEST(backend_intake_records_supplier)
{
    auto conn = make_db();
    LocalBackend backend(*conn, std::nullopt);
    backend.register_product("Pan", "", "", 0, "", "22222222", Money::from_minor(50));

    backend.intake("22222222", 8, "lote", Money::from_minor(30), "Panaderia Sur");

    std::vector<std::string> sups;
    for (const auto& s : backend.list_suppliers()) sups.push_back(s.name);
    CHECK(has_name(sups, "Panaderia Sur"));

    // The movement points at the resolved supplier row.
    auto stmt = conn->prepare(
        "SELECT s.name FROM stock_movements m JOIN suppliers s "
        "ON s.id = m.supplier_id WHERE m.type='intake'");
    CHECK(stmt->step());
    CHECK_EQ(stmt->column_text(0), std::string("Panaderia Sur"));
}
