// SaleController: every decision the desktop GUI makes, tested without a
// single pixel. The GUI's render layer only *displays* this state.
#include "harness.hpp"

#include "../gui/src/sale_controller.hh"

#include "core/backend_local.hpp"
#include "core/db/database.hpp"
#include "core/db/migrator.hpp"

#include "net/remote_backend.hpp"

using namespace core;
using gui::SaleController;

namespace {

struct Fixture {
    std::unique_ptr<db::Connection> conn;
    std::unique_ptr<LocalBackend>   backend;
    std::unique_ptr<SaleController> ctl;

    Fixture()
    {
        conn    = db::open_sqlite(":memory:");
        db::migrate(*conn);
        backend = std::make_unique<LocalBackend>(*conn, std::nullopt);
        backend->register_product("Coca-Cola", "", "", 350, "ml", "7750049013952",
                                  Money::from_minor(500));
        backend->intake("7750049013952", 10, "");
        ctl = std::make_unique<SaleController>(*backend);
    }
};

bool contains(const std::string& haystack, const char* needle)
{
    return haystack.find(needle) != std::string::npos;
}

} // namespace

TEST(controller_scan_adds_and_accumulates)
{
    Fixture f;
    f.ctl->scan("7750049013952");
    CHECK_EQ(f.ctl->cart().lines().size(), static_cast<size_t>(1));
    CHECK_EQ(f.ctl->cart().total().minor(), 500);
    CHECK(f.ctl->status_kind() == SaleController::StatusKind::Ok);

    f.ctl->scan("7750049013952");
    CHECK_EQ(f.ctl->cart().lines().size(), static_cast<size_t>(1)); // same line
    CHECK_EQ(f.ctl->cart().lines()[0].quantity, 2);
    CHECK_EQ(f.ctl->cart().total().minor(), 1000);
}

TEST(controller_scan_unknown_barcode)
{
    Fixture f;
    f.ctl->scan("0000000000000");
    CHECK(f.ctl->cart().empty());
    CHECK(f.ctl->status_kind() == SaleController::StatusKind::Warn);
    CHECK(contains(f.ctl->status(), "No registrado"));
}

TEST(controller_scan_retired_product_is_refused)
{
    Fixture f;
    f.backend->retire_product("7750049013952");
    f.ctl->scan("7750049013952");
    CHECK(f.ctl->cart().empty());
    CHECK(contains(f.ctl->status(), "Retirado"));
}

TEST(controller_scan_unpriced_product_is_refused)
{
    Fixture f;
    f.backend->register_product("Misterio", "", "", 0, "", "11111111", std::nullopt);
    f.ctl->scan("11111111");
    CHECK(f.ctl->cart().empty());
    CHECK(contains(f.ctl->status(), "Sin precio"));
}

TEST(controller_stock_warning_still_sells)
{
    Fixture f;
    f.backend->register_product("Agotado", "", "", 0, "", "22222222",
                                Money::from_minor(100)); // stock 0
    f.ctl->scan("22222222");
    CHECK_EQ(f.ctl->cart().lines().size(), static_cast<size_t>(1)); // allowed
    CHECK(f.ctl->status_kind() == SaleController::StatusKind::Warn);
}

TEST(controller_inc_dec_lines)
{
    Fixture f;
    f.ctl->scan("7750049013952");
    f.ctl->inc_line(1);
    CHECK_EQ(f.ctl->cart().lines()[0].quantity, 2);
    f.ctl->dec_line(1);
    CHECK_EQ(f.ctl->cart().lines()[0].quantity, 1);
    f.ctl->dec_line(1); // reaches 0 -> line removed
    CHECK(f.ctl->cart().empty());
    f.ctl->dec_line(7); // bad line number: no crash, no effect
}

TEST(controller_pay_records_sale_and_thanks)
{
    Fixture f;
    f.ctl->scan("7750049013952");
    f.ctl->scan("7750049013952");
    f.ctl->pay("yape");

    CHECK(f.ctl->cart().empty());
    CHECK(f.ctl->thanks_active());
    CHECK_EQ(f.ctl->thanks_total().minor(), 1000);
    CHECK(contains(f.ctl->status(), "VENTA"));

    // Stock actually moved through the backend.
    CHECK_EQ(f.backend->lookup_product("7750049013952")->stock_cached, 8);

    // The thanks banner expires via tick().
    f.ctl->tick(10.0f);
    CHECK(!f.ctl->thanks_active());
}

TEST(controller_pay_empty_cart_warns)
{
    Fixture f;
    f.ctl->pay("cash");
    CHECK(!f.ctl->thanks_active());
    CHECK(f.ctl->status_kind() == SaleController::StatusKind::Warn);
}

TEST(controller_pay_backend_error_keeps_cart)
{
    Fixture f;
    f.ctl->scan("7750049013952");
    f.ctl->pay("bitcoin"); // unknown payment method -> BackendError
    CHECK_EQ(f.ctl->cart().lines().size(), static_cast<size_t>(1)); // intact
    CHECK(f.ctl->status_kind() == SaleController::StatusKind::Error);
}

TEST(controller_cancel_clears_cart)
{
    Fixture f;
    f.ctl->scan("7750049013952");
    f.ctl->cancel();
    CHECK(f.ctl->cart().empty());
}

TEST(controller_revision_tracks_cart_mutations_only)
{
    Fixture f;
    uint64_t r0 = f.ctl->revision();

    f.ctl->scan("0000000000000"); // refused: status changes, cart doesn't
    CHECK_EQ(f.ctl->revision(), r0);

    f.ctl->scan("7750049013952");
    CHECK(f.ctl->revision() > r0);
    uint64_t r1 = f.ctl->revision();

    f.ctl->inc_line(1);
    CHECK(f.ctl->revision() > r1);
    uint64_t r2 = f.ctl->revision();

    f.ctl->dec_line(1);
    CHECK(f.ctl->revision() > r2);
    uint64_t r3 = f.ctl->revision();

    f.ctl->scan("7750049013952");
    f.ctl->pay("cash");
    CHECK(f.ctl->revision() > r3);
    uint64_t r4 = f.ctl->revision();

    f.ctl->pay("cash"); // empty cart: refused, no mutation
    CHECK_EQ(f.ctl->revision(), r4);

    f.ctl->scan("7750049013952");
    uint64_t r5 = f.ctl->revision();
    f.ctl->cancel();
    CHECK(f.ctl->revision() > r5);
}

TEST(controller_last_added_line_follows_the_scan)
{
    Fixture f;
    f.backend->register_product("Pan", "", "", 0, "", "22222222",
                                Money::from_minor(50));

    f.ctl->scan("7750049013952");
    CHECK_EQ(f.ctl->last_added_line(), static_cast<size_t>(1));
    f.ctl->scan("22222222");
    CHECK_EQ(f.ctl->last_added_line(), static_cast<size_t>(2));
    f.ctl->scan("7750049013952"); // accumulates into line 1
    CHECK_EQ(f.ctl->last_added_line(), static_cast<size_t>(1));

    f.ctl->scan("0000000000000"); // refused: marker unchanged
    CHECK_EQ(f.ctl->last_added_line(), static_cast<size_t>(1));

    f.ctl->cancel();
    CHECK_EQ(f.ctl->last_added_line(), static_cast<size_t>(0)); // nothing to point at
}

TEST(controller_server_unreachable_reports_error)
{
    net::RemoteBackend dead("http://127.0.0.1:1", "token");
    SaleController     ctl(dead);
    ctl.scan("7750049013952");
    CHECK(ctl.cart().empty());
    CHECK(ctl.status_kind() == SaleController::StatusKind::Error);
}
