// Schema migrations: fresh database -> full v1 schema, idempotent re-runs.
#include "harness.hpp"

#include "core/db/database.hpp"
#include "core/db/migrator.hpp"
#include "core/repos/product_repository.hpp"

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
    CHECK_EQ(schema_version(*conn), 3);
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
    CHECK_EQ(schema_version(*conn), 3);
    CHECK_EQ(scalar(*conn, "SELECT COUNT(*) FROM payment_methods"), 5);
}

// ---- v3: purchase cost on intake movements ---------------------------------

TEST(migrate_v3_adds_unit_cost_preserving_v2_data)
{
    auto conn = open_sqlite(":memory:");
    migrate(*conn, 2); // a database from the v0.2 era

    conn->execute("INSERT INTO products (name, created_at, uuid) "
                  "VALUES ('Old', 'T', 'u-1')");
    conn->execute("INSERT INTO stock_movements (product_id, delta, type, "
                  "created_at, uuid) VALUES (1, 5, 'intake', 'T', 'u-2')");

    migrate(*conn);
    CHECK_EQ(schema_version(*conn), 3);

    // Legacy movement survives with NULL cost; the column accepts values.
    auto stmt = conn->prepare(
        "SELECT unit_cost_minor IS NULL, delta FROM stock_movements WHERE id = 1");
    CHECK(stmt->step());
    CHECK_EQ(stmt->column_int(0), 1);
    CHECK_EQ(stmt->column_int(1), 5);
    conn->execute("UPDATE stock_movements SET unit_cost_minor = 420 WHERE id = 1");
}

// ---- v2: UUIDs + device tokens (sync groundwork) -------------------------

TEST(migrate_v2_backfills_uuids_for_v1_data)
{
    auto conn = open_sqlite(":memory:");
    migrate(*conn, 1); // stop at v1, like a database from Phase 1

    // Phase 1 style rows, created before uuid existed.
    conn->execute("INSERT INTO products (name, created_at) VALUES ('Old', 'T')");
    conn->execute("INSERT INTO devices (name, role, created_at) "
                  "VALUES ('caja-1', 'sale_point', 'T')");
    conn->execute("INSERT INTO sales (status, total_minor, currency, created_at) "
                  "VALUES ('open', 0, 'PEN', 'T')");
    conn->execute("INSERT INTO stock_movements (product_id, delta, type, created_at) "
                  "VALUES (1, 5, 'intake', 'T')");

    migrate(*conn); // upgrade to current

    CHECK_EQ(schema_version(*conn), 3);
    const char* tables[] = { "products", "devices", "sales", "stock_movements" };
    for (const char* t : tables) {
        auto stmt = conn->prepare(std::string("SELECT uuid FROM ") + t);
        CHECK(stmt->step());
        CHECK_EQ(stmt->column_text(0).size(), static_cast<size_t>(36)); // backfilled
    }
    // Phase 1 data survived intact.
    CHECK_EQ(scalar(*conn, "SELECT stock_cached FROM products WHERE id = 1"), 0);
}

TEST(migrate_v2_adds_device_token_column)
{
    auto conn = open_sqlite(":memory:");
    migrate(*conn);
    conn->execute("UPDATE devices SET token = 'x'"); // column must exist
}

TEST(new_rows_get_uuids_at_insert_time)
{
    auto conn = open_sqlite(":memory:");
    migrate(*conn);

    core::ProductRepository products(*conn);
    int64_t a = products.create("A", "", 0, "");
    int64_t b = products.create("B", "", 0, "");

    auto stmt = conn->prepare("SELECT uuid FROM products WHERE id = ?");
    stmt->bind_int(1, a);
    stmt->step();
    std::string ua = stmt->column_text(0);

    auto stmt2 = conn->prepare("SELECT uuid FROM products WHERE id = ?");
    stmt2->bind_int(1, b);
    stmt2->step();
    std::string ub = stmt2->column_text(0);

    CHECK_EQ(ua.size(), static_cast<size_t>(36));
    CHECK_EQ(ub.size(), static_cast<size_t>(36));
    CHECK(ua != ub);
}

TEST(migrated_schema_enforces_sale_status_values)
{
    auto conn = open_sqlite(":memory:");
    migrate(*conn);
    CHECK_THROWS(conn->execute(
        "INSERT INTO sales (status, total_minor, currency, created_at) "
        "VALUES ('bogus', 0, 'PEN', '2026-01-01T00:00:00Z')"), Error);
}
