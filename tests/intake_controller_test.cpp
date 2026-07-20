// IntakeController: the INGRESO counting screen's logic, tested without a
// window. Mirrors sale_controller_test — the render layer only displays this.
//
// Workflow (Method A): scan a package -> +1 to its row; scan again -> +1; or
// count the box by hand and TYPE the number to override the row's count; scan
// an unknown -> register it inline; CONFIRMAR writes one intake per row.
#include "harness.hpp"

#include "../gui/src/intake_controller.hh"

#include "core/backend_local.hpp"
#include "core/db/database.hpp"
#include "core/db/migrator.hpp"

using namespace core;
using gui::IntakeController;

namespace {

struct Fixture {
    std::unique_ptr<db::Connection> conn;
    std::unique_ptr<LocalBackend>   backend;
    std::unique_ptr<IntakeController> ctl;

    Fixture()
    {
        conn    = db::open_sqlite(":memory:");
        db::migrate(*conn);
        backend = std::make_unique<LocalBackend>(*conn, std::nullopt);
        backend->register_product("Coca-Cola", "Coca-Cola", "Bebidas", 500, "ml",
                                  "7750049013952", Money::from_minor(500));
        ctl = std::make_unique<IntakeController>(*backend);
    }
};

bool contains(const std::string& haystack, const char* needle)
{
    return haystack.find(needle) != std::string::npos;
}

} // namespace

TEST(intake_scan_known_adds_row_and_accumulates)
{
    Fixture f;
    f.ctl->scan("7750049013952");
    CHECK_EQ(f.ctl->rows().size(), static_cast<size_t>(1));
    CHECK_EQ(f.ctl->rows()[0].count, 1);
    CHECK_EQ(f.ctl->active_row(), static_cast<size_t>(1));
    CHECK(f.ctl->status_kind() == IntakeController::StatusKind::Ok);

    f.ctl->scan("7750049013952");
    CHECK_EQ(f.ctl->rows().size(), static_cast<size_t>(1)); // same row
    CHECK_EQ(f.ctl->rows()[0].count, 2);
    CHECK_EQ(f.ctl->total_units(), 2);
}

TEST(intake_scan_unknown_flags_registration)
{
    Fixture f;
    f.ctl->scan("0000000000000");
    CHECK(f.ctl->rows().empty());
    CHECK(f.ctl->needs_registration());
    CHECK_EQ(f.ctl->pending_barcode(), std::string("0000000000000"));
}

TEST(intake_register_and_add_creates_row_and_product)
{
    Fixture f;
    f.ctl->scan("1111111111116"); // unknown -> pending
    CHECK(f.ctl->needs_registration());

    f.ctl->register_and_add("Dove Jabon", "Dove", "Limpieza", 90, "g",
                            Money::from_minor(350));
    CHECK(!f.ctl->needs_registration());
    CHECK_EQ(f.ctl->rows().size(), static_cast<size_t>(1));
    CHECK_EQ(f.ctl->rows()[0].count, 1);
    CHECK_EQ(f.ctl->active_row(), static_cast<size_t>(1));

    // The product now exists in the catalog with its brand/category.
    auto p = f.backend->lookup_product("1111111111116");
    CHECK(p.has_value());
    CHECK_EQ(p->brand, std::string("Dove"));
    CHECK_EQ(p->category, std::string("Limpieza"));
}

TEST(intake_type_and_commit_overrides_active_count)
{
    Fixture f;
    f.ctl->scan("7750049013952"); // count 1, active
    f.ctl->type_digit('1');
    f.ctl->type_digit('1');
    CHECK_EQ(f.ctl->count_edit(), std::string("11"));
    f.ctl->commit_count();
    CHECK_EQ(f.ctl->rows()[0].count, 11); // box counted by hand wins
    CHECK(f.ctl->count_edit().empty());   // buffer cleared after commit
}

TEST(intake_commit_zero_removes_the_row)
{
    Fixture f;
    f.ctl->scan("7750049013952");
    f.ctl->type_digit('0');
    f.ctl->commit_count();
    CHECK(f.ctl->rows().empty());
    CHECK_EQ(f.ctl->active_row(), static_cast<size_t>(0));
}

TEST(intake_backspace_edits_the_count_buffer)
{
    Fixture f;
    f.ctl->scan("7750049013952");
    f.ctl->type_digit('1');
    f.ctl->type_digit('2');
    f.ctl->backspace_count();
    CHECK_EQ(f.ctl->count_edit(), std::string("1"));
}

TEST(intake_set_active_and_remove)
{
    Fixture f;
    f.backend->register_product("Pan", "", "", 0, "", "22222222",
                                Money::from_minor(50));
    f.ctl->scan("7750049013952"); // row 1
    f.ctl->scan("22222222");      // row 2, active
    CHECK_EQ(f.ctl->active_row(), static_cast<size_t>(2));

    f.ctl->set_active(1);
    CHECK_EQ(f.ctl->active_row(), static_cast<size_t>(1));
    f.ctl->type_digit('9');
    f.ctl->commit_count();
    CHECK_EQ(f.ctl->rows()[0].count, 9); // edited row 1, not row 2
    CHECK_EQ(f.ctl->rows()[1].count, 1);

    f.ctl->remove(1);
    CHECK_EQ(f.ctl->rows().size(), static_cast<size_t>(1));
    CHECK_EQ(f.ctl->rows()[0].name, std::string("Pan"));
}

TEST(intake_confirm_writes_one_intake_per_row_with_supplier)
{
    Fixture f;
    f.backend->register_product("Pan", "", "", 0, "", "22222222",
                                Money::from_minor(50));

    f.ctl->scan("7750049013952");
    f.ctl->type_digit('1'); f.ctl->type_digit('2'); f.ctl->commit_count(); // 12
    f.ctl->scan("22222222");
    f.ctl->type_digit('1'); f.ctl->type_digit('1'); f.ctl->commit_count(); // 11
    f.ctl->set_supplier("Distribuidora Lima");

    f.ctl->confirm();
    CHECK(f.ctl->rows().empty()); // session cleared after a good confirm
    CHECK(contains(f.ctl->status(), "INGRESO"));

    CHECK_EQ(f.backend->lookup_product("7750049013952")->stock_cached, 12);
    CHECK_EQ(f.backend->lookup_product("22222222")->stock_cached, 11);

    // The movements carry the session supplier.
    auto stmt = f.conn->prepare(
        "SELECT COUNT(*) FROM stock_movements m JOIN suppliers s "
        "ON s.id = m.supplier_id WHERE m.type='intake' AND s.name='Distribuidora Lima'");
    CHECK(stmt->step());
    CHECK_EQ(stmt->column_int(0), 2);
}

TEST(intake_confirm_empty_warns)
{
    Fixture f;
    f.ctl->confirm();
    CHECK(f.ctl->status_kind() == IntakeController::StatusKind::Warn);
}

TEST(intake_cancel_clears_the_session)
{
    Fixture f;
    f.ctl->scan("7750049013952");
    f.ctl->set_supplier("X");
    f.ctl->cancel();
    CHECK(f.ctl->rows().empty());
    CHECK(f.ctl->supplier().empty());
    CHECK_EQ(f.ctl->active_row(), static_cast<size_t>(0));
}

TEST(intake_summary_lists_each_count)
{
    Fixture f;
    f.ctl->scan("7750049013952");
    f.ctl->type_digit('1'); f.ctl->type_digit('2'); f.ctl->commit_count();
    std::string s = f.ctl->summary();
    CHECK(contains(s, "12"));
    CHECK(contains(s, "Coca-Cola"));
}

TEST(intake_revision_bumps_on_mutation)
{
    Fixture f;
    uint64_t r0 = f.ctl->revision();
    f.ctl->scan("7750049013952");
    CHECK(f.ctl->revision() > r0);
}
