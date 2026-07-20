// CSV catalog bridge: LibreOffice/Excel as the bulk-editing surface.
// Semicolon-separated, comma decimals (Spanish-locale spreadsheet defaults);
// every import row flows through Backend ops — the ledger stays honest.
#include "harness.hpp"

#include "core/backend_local.hpp"
#include "core/csv_catalog.hpp"
#include "core/db/database.hpp"
#include "core/db/migrator.hpp"

using namespace core;

namespace {

struct Fixture {
    std::unique_ptr<db::Connection> conn;
    std::unique_ptr<LocalBackend>   backend;

    Fixture()
    {
        conn    = db::open_sqlite(":memory:");
        db::migrate(*conn);
        backend = std::make_unique<LocalBackend>(*conn, std::nullopt);
    }
};

bool contains(const std::string& haystack, const char* needle)
{
    return haystack.find(needle) != std::string::npos;
}

} // namespace

TEST(csv_export_has_header_and_rows)
{
    Fixture f;
    f.backend->register_product("Coca-Cola", "Coca-Cola", "", 350, "ml",
                                "7750049013952", Money::from_minor(530));
    f.backend->intake("7750049013952", 7, "");

    std::string out = csv::export_catalog(*f.backend);
    CHECK(contains(out, "codigo;nombre;marca;categoria;tamano;unidad;precio;stock;ingreso;costo_unit;proveedor"));
    // Price WITHOUT grouping spaces (must reimport cleanly), comma decimal.
    CHECK(contains(out, "7750049013952;Coca-Cola;Coca-Cola;;350;ml;5,30;7;;;"));
}

TEST(csv_export_quotes_fields_with_separators)
{
    Fixture f;
    f.backend->register_product("Galleta; surtida", "", "", 0, "", "11111111",
                                Money::from_minor(100));
    std::string out = csv::export_catalog(*f.backend);
    CHECK(contains(out, "\"Galleta; surtida\""));
}

TEST(csv_import_registers_new_product_with_price_and_intake)
{
    Fixture f;
    std::string sheet =
        "codigo;nombre;marca;categoria;tamano;unidad;precio;stock;ingreso;costo_unit;proveedor\n"
        "7750049013952;Coca-Cola;Coca-Cola;;350;ml;5,30;;10;2,80;\n";

    auto report = csv::import_catalog(*f.backend, sheet);
    CHECK_EQ(report.registered, 1);
    CHECK_EQ(report.intakes, 1);
    CHECK(report.errors.empty());

    auto p = f.backend->lookup_product("7750049013952");
    CHECK(p.has_value());
    CHECK_EQ(p->name, std::string("Coca-Cola"));
    CHECK_EQ(p->current_price->minor(), 530);
    CHECK_EQ(p->stock_cached, 10);

    // The intake carried the purchase cost into the ledger.
    auto stmt = f.conn->prepare(
        "SELECT unit_cost_minor FROM stock_movements WHERE type='intake'");
    CHECK(stmt->step());
    CHECK_EQ(stmt->column_int(0), 280);
}

TEST(csv_import_updates_name_and_price_of_existing)
{
    Fixture f;
    f.backend->register_product("Coca Cola", "", "", 0, "", "7750049013952",
                                Money::from_minor(500));

    std::string sheet =
        "codigo;nombre;marca;categoria;tamano;unidad;precio;stock;ingreso;costo_unit;proveedor\n"
        "7750049013952;Coca-Cola 350ml;Coca-Cola;;350;ml;5,30;;;;\n";

    auto report = csv::import_catalog(*f.backend, sheet);
    CHECK_EQ(report.registered, 0);
    CHECK_EQ(report.updated, 1);
    CHECK_EQ(report.priced, 1);
    CHECK_EQ(report.intakes, 0);

    auto p = f.backend->lookup_product("7750049013952");
    CHECK_EQ(p->name, std::string("Coca-Cola 350ml"));
    CHECK_EQ(p->current_price->minor(), 530);
}

TEST(csv_import_unchanged_row_is_a_noop)
{
    Fixture f;
    f.backend->register_product("Coca-Cola", "Coca-Cola", "", 350, "ml",
                                "7750049013952", Money::from_minor(530));

    // Round-trip: export then import must change nothing.
    auto report = csv::import_catalog(*f.backend,
                                      csv::export_catalog(*f.backend));
    CHECK_EQ(report.registered, 0);
    CHECK_EQ(report.updated, 0);
    CHECK_EQ(report.priced, 0);
    CHECK_EQ(report.intakes, 0);
    CHECK(report.errors.empty());

    // Only one price_history row — the original.
    auto stmt = f.conn->prepare("SELECT COUNT(*) FROM price_history");
    stmt->step();
    CHECK_EQ(stmt->column_int(0), 1);
}

TEST(csv_import_collects_row_errors_and_continues)
{
    Fixture f;
    std::string sheet =
        "codigo;nombre;marca;categoria;tamano;unidad;precio;stock;ingreso;costo_unit;proveedor\n"
        ";SinCodigo;;;;;1,00;;;;\n"                       // no barcode
        "22222222;;;;;;1,00;;;;\n"                        // new but no name
        "33333333;Pan;;;;;abc;;;;\n"                      // bad price
        "44444444;Leche;;;;;4,80;;5;;\n";                 // good

    auto report = csv::import_catalog(*f.backend, sheet);
    CHECK_EQ(report.registered, 1); // only Leche
    CHECK_EQ(report.intakes, 1);
    CHECK_EQ(report.errors.size(), static_cast<size_t>(3));
    CHECK(contains(report.errors[0], "linea 2"));
    CHECK(contains(report.errors[1], "linea 3"));
    CHECK(contains(report.errors[2], "linea 4"));
}

TEST(csv_import_parses_quoted_fields)
{
    Fixture f;
    std::string sheet =
        "codigo;nombre;marca;categoria;tamano;unidad;precio;stock;ingreso;costo_unit;proveedor\n"
        "55555555;\"Galleta; \"\"surtida\"\"\";;;;;2,00;;;;\n";

    auto report = csv::import_catalog(*f.backend, sheet);
    CHECK_EQ(report.registered, 1);
    CHECK_EQ(f.backend->lookup_product("55555555")->name,
             std::string("Galleta; \"surtida\""));
}

TEST(csv_import_preview_computes_plan_but_writes_nothing)
{
    Fixture f;
    std::string sheet =
        "codigo;nombre;marca;categoria;tamano;unidad;precio;stock;ingreso;costo_unit;proveedor\n"
        "7750049013952;Coca-Cola;Coca-Cola;Bebidas;350;ml;5,30;;10;2,80;Distribuidora\n";

    auto plan = csv::import_catalog(*f.backend, sheet, /*apply=*/false);
    CHECK_EQ(plan.registered, 1);
    CHECK_EQ(plan.intakes, 1);
    CHECK(!plan.changes.empty());
    // The dry-run must not have touched the database.
    CHECK(!f.backend->lookup_product("7750049013952").has_value());

    // Applying the same sheet now really writes it.
    auto done = csv::import_catalog(*f.backend, sheet, /*apply=*/true);
    CHECK_EQ(done.registered, 1);
    CHECK_EQ(done.intakes, 1);
    auto p = f.backend->lookup_product("7750049013952");
    CHECK(p.has_value());
    CHECK_EQ(p->stock_cached, 10);
}

TEST(csv_import_stock_column_is_read_only)
{
    Fixture f;
    f.backend->register_product("Pan", "", "", 0, "", "22222222",
                                Money::from_minor(50));

    std::string sheet =
        "codigo;nombre;marca;categoria;tamano;unidad;precio;stock;ingreso;costo_unit;proveedor\n"
        "22222222;Pan;;;;;0,50;999;;;\n"; // 999 must be ignored

    csv::import_catalog(*f.backend, sheet);
    CHECK_EQ(f.backend->lookup_product("22222222")->stock_cached, 0);
}