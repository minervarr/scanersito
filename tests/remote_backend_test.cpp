// RemoteBackend must satisfy the same contract as LocalBackend — these
// mirror backend_test.cpp, but every call crosses real HTTP.
#include "harness.hpp"
#include "live_server.hpp"

#include "net/remote_backend.hpp"

using namespace core;

TEST(remote_register_device_returns_credentials)
{
    LiveServer s;
    auto creds = net::RemoteBackend::register_device(s.url(), "caja-9", "sale_point");
    CHECK(creds.has_value());
    CHECK(creds->token.size() >= 32);
    CHECK_EQ(creds->device_uuid.size(), static_cast<size_t>(36));

    auto dup = net::RemoteBackend::register_device(s.url(), "caja-9", "sale_point");
    CHECK(!dup.has_value()); // name taken
}

TEST(remote_backend_full_contract_over_http)
{
    LiveServer s;
    net::RemoteBackend backend(s.url(), s.register_device());

    CHECK_EQ(backend.info().currency, std::string("PEN"));

    backend.register_product("Coca-Cola", "Coca-Cola", "", 350, "ml",
                             "7750049013952", Money::from_minor(350));
    auto p = backend.lookup_product("7750049013952");
    CHECK(p.has_value());
    CHECK_EQ(p->name, std::string("Coca-Cola"));
    CHECK_EQ(p->current_price->minor(), 350);
    CHECK(!backend.lookup_product("000000").has_value());

    CHECK(backend.set_price("7750049013952", Money::from_minor(400)));
    CHECK(!backend.set_price("000000", Money::from_minor(400)));

    auto stocked = backend.intake("7750049013952", 5, "delivery",
                                  Money::from_minor(320)); // cost crosses the wire
    CHECK(stocked.has_value());
    CHECK_EQ(stocked->stock_cached, 5);
    CHECK(!backend.intake("000000", 1, "").has_value());
    {
        auto stmt = s.conn->prepare(
            "SELECT unit_cost_minor FROM stock_movements WHERE type='intake'");
        CHECK(stmt->step());
        CHECK_EQ(stmt->column_int(0), 320);
    }

    SaleRequest req;
    SalesService::RecordedItem item;
    item.product_id   = p->id;
    item.product_name = "Coca-Cola";
    item.quantity     = 2;
    item.unit_price   = Money::from_minor(400);
    req.items.push_back(item);
    req.payment_code = "yape";

    auto receipt = backend.record_sale(req);
    CHECK_EQ(receipt.sale.total.minor(), 800);
    CHECK_EQ(receipt.items.size(), static_cast<size_t>(1));
    CHECK_EQ(backend.lookup_product("7750049013952")->stock_cached, 3);

    auto adjusted = backend.adjust("7750049013952", -1, "roto");
    CHECK(adjusted.has_value());
    CHECK_EQ(adjusted->stock_cached, 2); // 5 intake - 2 sold - 1 broken
    CHECK(!backend.adjust("000000", 1, "").has_value());

    CHECK_EQ(backend.stock_report(false).size(), static_cast<size_t>(1));
    CHECK_EQ(backend.stock_report(true).size(),  static_cast<size_t>(0));
    CHECK_EQ(backend.search_products("cola").size(), static_cast<size_t>(1));

    auto report = backend.report("");
    CHECK_EQ(report.grand_total.minor(), 800);
    CHECK_EQ(report.by_method[0].first, std::string("Yape"));
    CHECK_EQ(backend.report("1999-01-01").sales.size(), static_cast<size_t>(0));

    // Edit + retire over the wire.
    CHECK(backend.update_product("7750049013952", "Coca-Cola 350ml",
                                 "Coca-Cola", "", 350, "ml"));
    CHECK(!backend.update_product("000000", "X", "", "", 0, ""));
    CHECK_EQ(backend.lookup_product("7750049013952")->name,
             std::string("Coca-Cola 350ml"));

    CHECK(backend.retire_product("7750049013952"));
    CHECK(!backend.retire_product("000000"));
    CHECK_EQ(backend.search_products("").size(), static_cast<size_t>(0));
    CHECK(!backend.lookup_product("7750049013952")->is_active);
}

TEST(remote_v4_catalog_round_trips_over_http)
{
    LiveServer s;
    net::RemoteBackend backend(s.url(), s.register_device());

    backend.register_product("Shampoo Frescura", "MarcaPrueba", "Cuidado personal",
                             400, "ml", "1111111111116", Money::from_minor(890));
    auto p = backend.lookup_product("1111111111116");
    CHECK(p.has_value());
    CHECK_EQ(p->brand, std::string("MarcaPrueba"));
    CHECK_EQ(p->category, std::string("Cuidado personal"));

    // Supplier crosses the wire on intake and resolves to a row.
    backend.intake("1111111111116", 8, "lote", Money::from_minor(300),
                   "Distribuidora Norte");

    auto has = [](const auto& v, const std::string& n) {
        for (const auto& e : v) if (e.name == n) return true;
        return false;
    };
    CHECK(has(backend.list_brands(), "MarcaPrueba"));
    CHECK(has(backend.list_categories(), "Cuidado personal"));
    CHECK(has(backend.list_suppliers(), "Distribuidora Norte"));

    auto stmt = s.conn->prepare(
        "SELECT s.name FROM stock_movements m JOIN suppliers s "
        "ON s.id = m.supplier_id WHERE m.type='intake'");
    CHECK(stmt->step());
    CHECK_EQ(stmt->column_text(0), std::string("Distribuidora Norte"));
}

TEST(remote_backend_reports_bad_payment_as_error)
{
    LiveServer s;
    net::RemoteBackend backend(s.url(), s.register_device());
    backend.register_product("Pan", "", "", 0, "", "22222222", Money::from_minor(50));

    SaleRequest req;
    SalesService::RecordedItem item;
    item.product_id   = 1;
    item.product_name = "Pan";
    item.quantity     = 1;
    item.unit_price   = Money::from_minor(50);
    req.items.push_back(item);
    req.payment_code = "bitcoin";
    CHECK_THROWS(backend.record_sale(req), BackendError);
}

TEST(remote_backend_unreachable_server_throws_clear_error)
{
    // Nothing listens on this port (we grabbed and released an ephemeral one).
    net::RemoteBackend backend("http://127.0.0.1:1", "sometoken");
    CHECK_THROWS(backend.info(), BackendError);
    CHECK_THROWS(backend.lookup_product("123456"), BackendError);
}

TEST(remote_backend_bad_token_throws)
{
    LiveServer s;
    net::RemoteBackend backend(s.url(), "invalid-token");
    CHECK_THROWS(backend.lookup_product("123456"), BackendError);
}
