// Versioned schema migrations. Append-only: NEVER edit a shipped migration —
// add a new one. Scripts stick to standard SQL so the future PostgreSQL
// backend can run the same list (SQLite's INTEGER PRIMARY KEY autoincrement
// behavior is the one accepted dialect quirk, noted below).

#include "core/db/migrator.hpp"

#include "core/db/database.hpp"
#include "core/util/uuid.hpp"

#include <vector>

namespace core::db {

namespace {

struct Migration {
    int         version;
    const char* sql;                    // may hold several statements
    void      (*post)(Connection&);     // optional C++ step (e.g. backfills)
};

// v1 — the full micro-market schema.
//
// Money: *_minor INTEGER columns hold exact minor units (céntimos); currency
// codes are ISO 4217 text. Timestamps: ISO-8601 UTC text. Caches
// (products.current_price_minor, products.stock_cached, sales.total_minor)
// are always written in the same transaction as their source-of-truth rows.
constexpr const char* V1_SCHEMA = R"SQL(
CREATE TABLE config (
    key   TEXT PRIMARY KEY,
    value TEXT NOT NULL
);

CREATE TABLE devices (
    id         INTEGER PRIMARY KEY,
    name       TEXT NOT NULL UNIQUE,
    role       TEXT NOT NULL CHECK (role IN ('sale_point','register','admin')),
    created_at TEXT NOT NULL
);

CREATE TABLE products (
    id                  INTEGER PRIMARY KEY,
    name                TEXT NOT NULL,
    brand               TEXT NOT NULL DEFAULT '',
    size_value          REAL NOT NULL DEFAULT 0,
    size_unit           TEXT NOT NULL DEFAULT '',
    is_active           INTEGER NOT NULL DEFAULT 1,
    current_price_minor INTEGER,          -- NULL until a price is set
    stock_cached        INTEGER NOT NULL DEFAULT 0,
    created_at          TEXT NOT NULL
);

CREATE TABLE product_barcodes (
    barcode    TEXT PRIMARY KEY,          -- the scanned text itself
    product_id INTEGER NOT NULL REFERENCES products(id),
    symbology  TEXT NOT NULL DEFAULT '',
    created_at TEXT NOT NULL
);
CREATE INDEX idx_product_barcodes_product ON product_barcodes(product_id);

CREATE TABLE price_history (
    id          INTEGER PRIMARY KEY,
    product_id  INTEGER NOT NULL REFERENCES products(id),
    price_minor INTEGER NOT NULL,
    valid_from  TEXT NOT NULL
);
CREATE INDEX idx_price_history_product ON price_history(product_id, valid_from);

CREATE TABLE payment_methods (
    id   INTEGER PRIMARY KEY,
    code TEXT NOT NULL UNIQUE,
    name TEXT NOT NULL
);

CREATE TABLE sales (
    id                INTEGER PRIMARY KEY,
    device_id         INTEGER REFERENCES devices(id),
    status            TEXT NOT NULL CHECK (status IN ('open','completed','cancelled')),
    payment_method_id INTEGER REFERENCES payment_methods(id),
    total_minor       INTEGER NOT NULL DEFAULT 0,
    currency          TEXT NOT NULL,
    created_at        TEXT NOT NULL,
    completed_at      TEXT
);

CREATE TABLE sale_items (
    id               INTEGER PRIMARY KEY,
    sale_id          INTEGER NOT NULL REFERENCES sales(id),
    product_id       INTEGER NOT NULL REFERENCES products(id),
    product_name     TEXT NOT NULL,       -- snapshot: receipts never mutate
    quantity         INTEGER NOT NULL,
    unit_price_minor INTEGER NOT NULL,    -- snapshot of the charged price
    line_total_minor INTEGER NOT NULL
);
CREATE INDEX idx_sale_items_sale ON sale_items(sale_id);

CREATE TABLE stock_movements (
    id         INTEGER PRIMARY KEY,
    product_id INTEGER NOT NULL REFERENCES products(id),
    delta      INTEGER NOT NULL,          -- negative = leaves the shelf
    type       TEXT NOT NULL CHECK (type IN ('sale','intake','adjustment')),
    sale_id    INTEGER REFERENCES sales(id),
    device_id  INTEGER REFERENCES devices(id),
    note       TEXT NOT NULL DEFAULT '',
    created_at TEXT NOT NULL
);
CREATE INDEX idx_stock_movements_product ON stock_movements(product_id);
CREATE INDEX idx_stock_movements_sale    ON stock_movements(sale_id);

INSERT INTO payment_methods (code, name) VALUES
    ('cash', 'Efectivo'),
    ('yape', 'Yape'),
    ('plin', 'Plin'),
    ('card', 'Tarjeta'),
    ('other', 'Otro');

INSERT INTO config (key, value) VALUES ('currency', 'PEN');
)SQL";

// v2 — sync groundwork: every entity that will travel between databases in
// the offline-sync phase gets a UUID; devices get an auth token for the
// LAN API. Unique indexes are safe before the backfill: SQLite treats NULLs
// as distinct.
constexpr const char* V2_SCHEMA = R"SQL(
ALTER TABLE products        ADD COLUMN uuid TEXT;
ALTER TABLE devices         ADD COLUMN uuid TEXT;
ALTER TABLE sales           ADD COLUMN uuid TEXT;
ALTER TABLE stock_movements ADD COLUMN uuid TEXT;
ALTER TABLE devices         ADD COLUMN token TEXT;
CREATE UNIQUE INDEX idx_products_uuid        ON products(uuid);
CREATE UNIQUE INDEX idx_devices_uuid         ON devices(uuid);
CREATE UNIQUE INDEX idx_sales_uuid           ON sales(uuid);
CREATE UNIQUE INDEX idx_stock_movements_uuid ON stock_movements(uuid);
)SQL";

// Give every pre-v2 row its identity. New rows get uuids at insert time
// (repositories); this covers databases carrying Phase 1 data.
void v2_backfill_uuids(Connection& conn)
{
    for (const char* table : { "products", "devices", "sales", "stock_movements" }) {
        auto ids = conn.prepare(std::string("SELECT id FROM ") + table +
                                " WHERE uuid IS NULL");
        std::vector<int64_t> pending;
        while (ids->step())
            pending.push_back(ids->column_int(0));

        for (int64_t id : pending) {
            auto upd = conn.prepare(std::string("UPDATE ") + table +
                                    " SET uuid = ? WHERE id = ?");
            upd->bind_text(1, uuid4());
            upd->bind_int(2, id);
            upd->step();
        }
    }
}

// v3 — purchase cost per intake movement. NULL = unknown (all legacy rows):
// deliberately distinct from 0, which would mean "it was free".
constexpr const char* V3_SCHEMA = R"SQL(
ALTER TABLE stock_movements ADD COLUMN unit_cost_minor INTEGER;
)SQL";

// v4 — catalog hierarchy (brands, categories) + suppliers. The scanned unit
// stays one-per-barcode; brand/category are a grouping layer ABOVE products.
// products.brand_id/category_id are the source of truth; products.brand and
// the new products.category are name CACHES (same idiom as stock_cached),
// kept in sync by the repositories so scans read without joins. Name uniqueness
// is case-insensitive so "Pepsi" and "pepsi" never split into two brands.
constexpr const char* V4_SCHEMA = R"SQL(
CREATE TABLE brands (
    id           INTEGER PRIMARY KEY,
    uuid         TEXT,
    name         TEXT NOT NULL,
    manufacturer TEXT NOT NULL DEFAULT '',
    created_at   TEXT NOT NULL
);
CREATE UNIQUE INDEX idx_brands_uuid ON brands(uuid);
CREATE UNIQUE INDEX idx_brands_name ON brands(name COLLATE NOCASE);

CREATE TABLE categories (
    id         INTEGER PRIMARY KEY,
    uuid       TEXT,
    name       TEXT NOT NULL,
    created_at TEXT NOT NULL
);
CREATE UNIQUE INDEX idx_categories_uuid ON categories(uuid);
CREATE UNIQUE INDEX idx_categories_name ON categories(name COLLATE NOCASE);

CREATE TABLE suppliers (
    id         INTEGER PRIMARY KEY,
    uuid       TEXT,
    name       TEXT NOT NULL,
    phone      TEXT NOT NULL DEFAULT '',
    note       TEXT NOT NULL DEFAULT '',
    created_at TEXT NOT NULL
);
CREATE UNIQUE INDEX idx_suppliers_uuid ON suppliers(uuid);
CREATE UNIQUE INDEX idx_suppliers_name ON suppliers(name COLLATE NOCASE);

ALTER TABLE products ADD COLUMN brand_id    INTEGER REFERENCES brands(id);
ALTER TABLE products ADD COLUMN category_id INTEGER REFERENCES categories(id);
ALTER TABLE products ADD COLUMN category    TEXT NOT NULL DEFAULT '';
CREATE INDEX idx_products_brand    ON products(brand_id);
CREATE INDEX idx_products_category ON products(category_id);

ALTER TABLE stock_movements ADD COLUMN supplier_id INTEGER REFERENCES suppliers(id);
)SQL";

// Resolve `name` to a taxonomy row id, creating it if absent — the migration's
// own copy of find-or-create (repos must not be depended on from a shipped
// migration). Case-insensitive: matches the NOCASE unique index.
int64_t migration_find_or_create(Connection& conn, const char* table,
                                 const std::string& name)
{
    auto sel = conn.prepare(std::string("SELECT id FROM ") + table +
                            " WHERE name = ? COLLATE NOCASE");
    sel->bind_text(1, name);
    if (sel->step())
        return sel->column_int(0);

    auto ins = conn.prepare(std::string("INSERT INTO ") + table +
                            " (name, uuid, created_at) VALUES (?, ?, ?)");
    ins->bind_text(1, name);
    ins->bind_text(2, uuid4());
    ins->bind_text(3, iso8601_now_utc());
    ins->step();
    return conn.last_insert_id();
}

void v4_backfill_and_seed(Connection& conn)
{
    // 1) Backfill: every distinct legacy brand text becomes a brand row, and
    //    each product points at it. The brand text column stays as the cache.
    auto brands = conn.prepare(
        "SELECT DISTINCT brand FROM products WHERE brand <> ''");
    std::vector<std::string> names;
    while (brands->step())
        names.push_back(brands->column_text(0));
    for (const std::string& b : names) {
        int64_t id = migration_find_or_create(conn, "brands", b);
        auto upd = conn.prepare(
            "UPDATE products SET brand_id = ? WHERE brand = ? COLLATE NOCASE");
        upd->bind_int(1, id);
        upd->bind_text(2, b);
        upd->step();
    }

    // 2) Seed a starter set so autocomplete is useful on day one (the seller
    //    edits/extends freely). ASCII to match the codebase's accent-free
    //    convention; find-or-create so it never duplicates a backfilled brand.
    const char* seed_brands[] = {
        "Coca-Cola", "Inca Kola", "Pepsi", "Gloria", "Laive", "Nestle",
        "Alicorp", "Backus", "Cristal", "Pilsen", "Cusquena", "San Fernando",
        "Field", "Costa", "Nacional", "Winter's", "Ambrosoli", "Arcor",
        "Bimbo", "Molitalia", "Don Vittorio", "San Luis", "Cielo", "Sporade",
        "Frugos", "Pulp", "Sublime", "Casino", "Lay's", "Doritos", "Chizitos",
        "Dove", "Palmolive", "Colgate", "Sapolio", "Bolivar", "Ariel", "Nova",
    };
    for (const char* b : seed_brands)
        migration_find_or_create(conn, "brands", b);

    const char* seed_categories[] = {
        "Bebidas", "Gaseosas", "Aguas", "Snacks", "Galletas", "Golosinas",
        "Lacteos", "Abarrotes", "Limpieza", "Cuidado personal", "Panaderia",
        "Otros",
    };
    for (const char* c : seed_categories)
        migration_find_or_create(conn, "categories", c);
}

constexpr Migration MIGRATIONS[] = {
    { 1, V1_SCHEMA, nullptr },
    { 2, V2_SCHEMA, &v2_backfill_uuids },
    { 3, V3_SCHEMA, nullptr },
    { 4, V4_SCHEMA, &v4_backfill_and_seed },
};

} // namespace

int schema_version(Connection& conn)
{
    // A virgin database has no schema_migrations table at all.
    auto exists = conn.prepare(
        "SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='schema_migrations'");
    exists->step();
    if (exists->column_int(0) == 0)
        return 0;

    auto stmt = conn.prepare("SELECT COALESCE(MAX(version), 0) FROM schema_migrations");
    stmt->step();
    return static_cast<int>(stmt->column_int(0));
}

void migrate(Connection& conn, int up_to_version)
{
    conn.execute(
        "CREATE TABLE IF NOT EXISTS schema_migrations ("
        "  version    INTEGER PRIMARY KEY,"
        "  applied_at TEXT NOT NULL)");

    int current = schema_version(conn);

    for (const Migration& m : MIGRATIONS) {
        if (m.version <= current || m.version > up_to_version)
            continue;

        Transaction tx(conn);
        conn.execute(m.sql);
        if (m.post)
            m.post(conn);

        auto record = conn.prepare(
            "INSERT INTO schema_migrations (version, applied_at) VALUES (?, ?)");
        record->bind_int(1, m.version);
        record->bind_text(2, iso8601_now_utc());
        record->step();

        tx.commit();
    }
}

} // namespace core::db
