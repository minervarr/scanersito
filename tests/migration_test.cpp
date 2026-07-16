// Schema migrations: fresh database -> full v1 schema, idempotent re-runs.
#include "harness.hpp"

#include "core/db/database.hpp"
#include "core/db/migrator.hpp"

using namespace core::db;

static int64_t scalar(Connection& conn, const std::string& sql)
{
    auto stmt = conn.prepare(sql);
    stmt->step();
    return stmt->column_int(0);
}

TEST(migrate_brings_fresh_db_to_current_version)
{
    auto conn = open_sqlite(":memory:");
    CHECK_EQ(schema_version(*conn), 0); // no schema_migrations table yet
    migrate(*conn);
    CHECK_EQ(schema_version(*conn), 1);
}

TEST(migrate_creates_all_v1_tables)
{
    auto conn = open_sqlite(":memory:");
    migrate(*conn);
    const char* tables[] = { "config", "devices", "products", "product_barcodes",
                             "price_history", "payment_methods", "sales",
                             "sale_items", "stock_movements" };
    for (const char* t : tables) {
        auto stmt = conn->prepare(
            "SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name=?");
        stmt->bind_text(1, t);
        stmt->step();
        if (stmt->column_int(0) != 1)
            ::testing::report_failure(__FILE__, __LINE__,
                                      std::string("missing table: ") + t);
    }
}

TEST(migrate_seeds_payment_methods)
{
    auto conn = open_sqlite(":memory:");
    migrate(*conn);
    CHECK_EQ(scalar(*conn, "SELECT COUNT(*) FROM payment_methods"), 5);
    CHECK_EQ(scalar(*conn,
        "SELECT COUNT(*) FROM payment_methods WHERE code IN "
        "('cash','yape','plin','card','other')"), 5);
}

TEST(migrate_seeds_default_currency_config)
{
    auto conn = open_sqlite(":memory:");
    migrate(*conn);
    auto stmt = conn->prepare("SELECT value FROM config WHERE key='currency'");
    CHECK(stmt->step());
    CHECK_EQ(stmt->column_text(0), std::string("PEN"));
}

TEST(migrate_is_idempotent)
{
    auto conn = open_sqlite(":memory:");
    migrate(*conn);
    migrate(*conn); // second run must be a no-op, not an error
    CHECK_EQ(schema_version(*conn), 1);
    CHECK_EQ(scalar(*conn, "SELECT COUNT(*) FROM payment_methods"), 5);
}

TEST(migrated_schema_enforces_sale_status_values)
{
    auto conn = open_sqlite(":memory:");
    migrate(*conn);
    CHECK_THROWS(conn->execute(
        "INSERT INTO sales (status, total_minor, currency, created_at) "
        "VALUES ('bogus', 0, 'PEN', '2026-01-01T00:00:00Z')"), Error);
}
