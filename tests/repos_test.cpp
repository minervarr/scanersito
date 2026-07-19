// Repositories: typed access to the v1 schema, tested on migrated :memory: DBs.
#include "harness.hpp"

#include "core/db/database.hpp"
#include "core/db/migrator.hpp"
#include "core/repos/config_repository.hpp"
#include "core/repos/device_repository.hpp"
#include "core/repos/product_repository.hpp"
#include "core/repos/sale_repository.hpp"
#include "core/repos/stock_repository.hpp"
#include "core/repos/taxonomy_repository.hpp"

using namespace core;

static std::unique_ptr<db::Connection> make_db()
{
    auto conn = db::open_sqlite(":memory:");
    db::migrate(*conn);
    return conn;
}

// ---- products ---------------------------------------------------------------

TEST(product_create_and_find_roundtrip)
{
    auto conn = make_db();
    ProductRepository repo(*conn);

    int64_t id = repo.create("Coca-Cola", "Coca-Cola", 350, "ml");
    auto    p  = repo.find_by_id(id);

    CHECK(p.has_value());
    CHECK_EQ(p->name, std::string("Coca-Cola"));
    CHECK_EQ(p->size_value, 350.0);
    CHECK_EQ(p->size_unit, std::string("ml"));
    CHECK(p->is_active);
    CHECK(!p->current_price.has_value()); // no price set yet
    CHECK_EQ(p->stock_cached, 0);
    CHECK(!p->created_at.empty());
    CHECK(!repo.find_by_id(9999).has_value());
}

TEST(product_lookup_by_barcode)
{
    auto conn = make_db();
    ProductRepository repo(*conn);

    int64_t id = repo.create("Inca Kola", "", 500, "ml");
    repo.add_barcode(id, "7750182000871", "EAN-13");

    auto p = repo.find_by_barcode("7750182000871");
    CHECK(p.has_value());
    CHECK_EQ(p->id, id);
    CHECK(!repo.find_by_barcode("0000000000000").has_value());
}

TEST(product_duplicate_barcode_throws)
{
    auto conn = make_db();
    ProductRepository repo(*conn);

    int64_t a = repo.create("A", "", 0, "");
    int64_t b = repo.create("B", "", 0, "");
    repo.add_barcode(a, "12345678", "");
    CHECK_THROWS(repo.add_barcode(b, "12345678", ""), db::Error);
}

TEST(product_set_price_updates_cache_and_history)
{
    auto conn = make_db();
    ProductRepository repo(*conn);

    int64_t id = repo.create("Agua San Luis", "", 625, "ml");
    repo.set_price(id, Money::from_minor(150));
    repo.set_price(id, Money::from_minor(180)); // price rise

    auto p = repo.find_by_id(id);
    CHECK(p->current_price.has_value());
    CHECK_EQ(p->current_price->minor(), 180); // cache follows latest

    auto history = repo.price_history(id);
    CHECK_EQ(history.size(), static_cast<size_t>(2));
    CHECK_EQ(history[0].price.minor(), 150); // oldest first
    CHECK_EQ(history[1].price.minor(), 180);
}

TEST(product_search_matches_name_and_brand)
{
    auto conn = make_db();
    ProductRepository repo(*conn);

    repo.create("Coca-Cola", "Coca-Cola", 350, "ml");
    repo.create("Galleta Soda", "Field", 140, "g");

    CHECK_EQ(repo.search("cola").size(),  static_cast<size_t>(1));
    CHECK_EQ(repo.search("field").size(), static_cast<size_t>(1)); // brand, case-insensitive
    CHECK_EQ(repo.search("zzz").size(),   static_cast<size_t>(0));
}

TEST(product_update_info_edits_catalog_fields)
{
    auto conn = make_db();
    ProductRepository repo(*conn);

    int64_t id = repo.create("Coca Cola", "", 0, "");
    repo.update_info(id, "Coca-Cola", "Coca-Cola", 350, "ml");

    auto p = repo.find_by_id(id);
    CHECK_EQ(p->name, std::string("Coca-Cola"));
    CHECK_EQ(p->brand, std::string("Coca-Cola"));
    CHECK_EQ(p->size_value, 350.0);
    CHECK_EQ(p->size_unit, std::string("ml"));
}

TEST(product_set_active_hides_from_listings_not_lookup)
{
    auto conn = make_db();
    ProductRepository repo(*conn);

    int64_t id = repo.create("Descontinuado", "", 0, "");
    repo.add_barcode(id, "99999999", "");
    repo.set_active(id, false);

    CHECK_EQ(repo.list_active().size(), static_cast<size_t>(0));
    CHECK_EQ(repo.search("descontinuado").size(), static_cast<size_t>(0));

    auto p = repo.find_by_barcode("99999999"); // still resolvable...
    CHECK(p.has_value());
    CHECK(!p->is_active); // ...but flagged, so clients can refuse the sale
}

// ---- taxonomy (brands / categories / suppliers) -----------------------------

TEST(brand_find_or_create_is_case_insensitive_and_idempotent)
{
    auto conn = make_db();
    BrandRepository brands(*conn);

    int64_t a = brands.find_or_create("Zumo Local");
    int64_t b = brands.find_or_create("  zumo local  "); // spaces + case
    CHECK_EQ(a, b);
    int64_t c = brands.find_or_create("Otra Marca");
    CHECK(c != a);

    auto brand = brands.find_by_id(a);
    CHECK(brand.has_value());
    CHECK_EQ(brand->name, std::string("Zumo Local")); // first spelling kept
}

TEST(brand_list_includes_seeds)
{
    auto conn = make_db();
    BrandRepository brands(*conn);
    CHECK(brands.list().size() >= static_cast<size_t>(20)); // migration seeds
}

TEST(category_find_or_create)
{
    auto conn = make_db();
    CategoryRepository cats(*conn);
    int64_t id = cats.find_or_create("Mascotas");
    CHECK_EQ(cats.find_or_create("MASCOTAS"), id);
    CHECK(cats.find_by_id(id)->name == std::string("Mascotas"));
}

TEST(supplier_find_or_create_keeps_phone)
{
    auto conn = make_db();
    SupplierRepository sup(*conn);
    int64_t id = sup.find_or_create("Distribuidora Sur", "999888777");
    CHECK_EQ(sup.find_or_create("distribuidora sur"), id); // dedup NOCASE
    auto s = sup.find_by_id(id);
    CHECK(s.has_value());
    CHECK_EQ(s->phone, std::string("999888777"));
    CHECK(!sup.list().empty());
}

TEST(product_create_and_read_carries_brand_and_category)
{
    auto conn = make_db();
    BrandRepository    brands(*conn);
    CategoryRepository cats(*conn);
    ProductRepository  repo(*conn);

    int64_t bid = brands.find_or_create("Pepsi");
    int64_t cid = cats.find_or_create("Gaseosas");
    int64_t pid = repo.create("Pepsi Cola", "Pepsi", 500, "ml", bid, cid,
                              "Gaseosas");

    auto p = repo.find_by_id(pid);
    CHECK_EQ(p->brand_id, bid);
    CHECK_EQ(p->category_id, cid);
    CHECK_EQ(p->brand, std::string("Pepsi"));
    CHECK_EQ(p->category, std::string("Gaseosas"));
}

// ---- config -----------------------------------------------------------------

TEST(config_reads_seed_and_roundtrips)
{
    auto conn = make_db();
    ConfigRepository cfg(*conn);

    CHECK_EQ(cfg.get("currency").value_or(""), std::string("PEN")); // v1 seed
    cfg.set("device_name", "caja-1");
    CHECK_EQ(cfg.get("device_name").value_or(""), std::string("caja-1"));
    cfg.set("device_name", "caja-2"); // upsert
    CHECK_EQ(cfg.get("device_name").value_or(""), std::string("caja-2"));
    CHECK(!cfg.get("missing").has_value());
}

// ---- devices ----------------------------------------------------------------

TEST(device_create_and_find)
{
    auto conn = make_db();
    DeviceRepository repo(*conn);

    int64_t id = repo.create("caja-1", Device::Role::SalePoint);
    auto    d  = repo.find_by_name("caja-1");
    CHECK(d.has_value());
    CHECK_EQ(d->id, id);
    CHECK(d->role == Device::Role::SalePoint);
    CHECK(!repo.find_by_name("nope").has_value());
}

// ---- sales ------------------------------------------------------------------

TEST(payment_method_lookup_by_code)
{
    auto conn = make_db();
    SaleRepository repo(*conn);

    auto yape = repo.payment_method_by_code("yape");
    CHECK(yape.has_value());
    CHECK_EQ(yape->name, std::string("Yape"));
    CHECK(!repo.payment_method_by_code("bitcoin").has_value());
}

TEST(sale_lifecycle_open_add_items_complete)
{
    auto conn = make_db();
    ProductRepository products(*conn);
    SaleRepository    sales(*conn);

    int64_t coke    = products.create("Coca-Cola", "Coca-Cola", 350, "ml");
    int64_t sale_id = sales.create(std::nullopt, "PEN");
    auto    sale    = sales.find(sale_id);
    CHECK(sale.has_value());
    CHECK(sale->status == Sale::Status::Open);

    int64_t item = sales.add_item(sale_id, coke, "Coca-Cola 350ml", 2, Money::from_minor(350));
    auto items   = sales.items(sale_id);
    CHECK_EQ(items.size(), static_cast<size_t>(1));
    CHECK_EQ(items[0].product_name, std::string("Coca-Cola 350ml")); // snapshot
    CHECK_EQ(items[0].line_total.minor(), 700);

    sales.set_item_quantity(item, 3); // line total must follow the unit price
    CHECK_EQ(sales.items(sale_id)[0].line_total.minor(), 1050);

    auto cash = sales.payment_method_by_code("cash");
    sales.complete(sale_id, cash->id, Money::from_minor(1050));

    sale = sales.find(sale_id);
    CHECK(sale->status == Sale::Status::Completed);
    CHECK_EQ(sale->total.minor(), 1050);
    CHECK(sale->completed_at.has_value());
    CHECK_EQ(sale->payment_method_id.value_or(0), cash->id);
}

TEST(sale_find_item_and_remove)
{
    auto conn = make_db();
    ProductRepository products(*conn);
    SaleRepository    sales(*conn);

    int64_t pan     = products.create("Pan", "", 0, "");
    int64_t sale_id = sales.create(std::nullopt, "PEN");
    sales.add_item(sale_id, pan, "Pan", 1, Money::from_minor(50));

    auto found = sales.find_item(sale_id, pan);
    CHECK(found.has_value());
    CHECK(!sales.find_item(sale_id, pan + 1).has_value());

    sales.remove_item(found->id);
    CHECK_EQ(sales.items(sale_id).size(), static_cast<size_t>(0));
}

TEST(sale_cancel_marks_status)
{
    auto conn = make_db();
    SaleRepository sales(*conn);

    int64_t sale_id = sales.create(std::nullopt, "PEN");
    sales.cancel(sale_id);
    CHECK(sales.find(sale_id)->status == Sale::Status::Cancelled);
}

TEST(sale_list_completed_between)
{
    auto conn = make_db();
    SaleRepository sales(*conn);

    int64_t s1 = sales.create(std::nullopt, "PEN");
    auto cash  = sales.payment_method_by_code("cash");
    sales.complete(s1, cash->id, Money::from_minor(100));
    sales.create(std::nullopt, "PEN"); // stays open — must not appear

    auto [from, to] = db::local_day_utc_range("");
    CHECK_EQ(sales.list_completed_between(from, to).size(),
             static_cast<size_t>(1));

    auto [f2, t2] = db::local_day_utc_range("1999-01-01");
    CHECK_EQ(sales.list_completed_between(f2, t2).size(),
             static_cast<size_t>(0));
}

// ---- stock ------------------------------------------------------------------

TEST(stock_apply_updates_ledger_and_cache)
{
    auto conn = make_db();
    ProductRepository products(*conn);
    StockRepository   stock(*conn);

    int64_t id = products.create("Leche Gloria", "Gloria", 400, "g");

    StockMovement intake;
    intake.product_id = id;
    intake.delta      = 5;
    intake.type       = StockMovement::Type::Intake;
    stock.apply(intake);

    StockMovement sale;
    sale.product_id = id;
    sale.delta      = -2;
    sale.type       = StockMovement::Type::Sale;
    stock.apply(sale);

    CHECK_EQ(products.find_by_id(id)->stock_cached, 3); // cache
    CHECK_EQ(stock.ledger_sum(id), 3);                  // source of truth agrees
}

TEST(stock_apply_persists_unit_cost)
{
    auto conn = make_db();
    ProductRepository products(*conn);
    StockRepository   stock(*conn);

    int64_t id = products.create("Caja Coca-Cola", "", 0, "");

    StockMovement intake;
    intake.product_id = id;
    intake.delta      = 24;
    intake.type       = StockMovement::Type::Intake;
    intake.unit_cost  = Money::from_minor(280); // what WE paid per unit
    stock.apply(intake);

    StockMovement legacy;
    legacy.product_id = id;
    legacy.delta      = 1;
    legacy.type       = StockMovement::Type::Intake; // no cost given
    stock.apply(legacy);

    auto stmt = conn->prepare(
        "SELECT unit_cost_minor, unit_cost_minor IS NULL FROM stock_movements "
        "ORDER BY id");
    CHECK(stmt->step());
    CHECK_EQ(stmt->column_int(0), 280);
    CHECK(stmt->step());
    CHECK_EQ(stmt->column_int(1), 1); // NULL, not 0 — unknown is not "free"
}

TEST(stock_negative_report_lists_only_negative_products)
{
    auto conn = make_db();
    ProductRepository products(*conn);
    StockRepository   stock(*conn);

    int64_t ok  = products.create("OK", "", 0, "");
    int64_t bad = products.create("Bad", "", 0, "");

    StockMovement m;
    m.product_id = ok;
    m.delta      = 5;
    m.type       = StockMovement::Type::Intake;
    stock.apply(m);

    m.product_id = bad;
    m.delta      = -1; // sold something we never registered
    m.type       = StockMovement::Type::Sale;
    stock.apply(m);

    auto negative = products.list_negative_stock();
    CHECK_EQ(negative.size(), static_cast<size_t>(1));
    CHECK_EQ(negative[0].id, bad);
}
