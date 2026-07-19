// Services: the business rules of the micro-market.
#include "harness.hpp"

#include "core/db/database.hpp"
#include "core/db/migrator.hpp"
#include "core/repos/device_repository.hpp"
#include "core/repos/product_repository.hpp"
#include "core/repos/stock_repository.hpp"
#include "core/services/catalog_service.hpp"
#include "core/services/inventory_service.hpp"
#include "core/services/sales_service.hpp"

using namespace core;

static std::unique_ptr<db::Connection> make_db()
{
    auto conn = db::open_sqlite(":memory:");
    db::migrate(*conn);
    return conn;
}

// Register one priced, barcoded product; returns its id.
static int64_t seed_coke(db::Connection& conn)
{
    CatalogService catalog(conn);
    return catalog.register_product("Coca-Cola", "Coca-Cola", "", 350, "ml",
                                    "7750049013952", Money::from_minor(350));
}

// ---- catalog ------------------------------------------------------------

TEST(catalog_registers_product_with_barcode_and_price_atomically)
{
    auto conn = make_db();
    int64_t id = seed_coke(*conn);

    ProductRepository products(*conn);
    auto p = products.find_by_barcode("7750049013952");
    CHECK(p.has_value());
    CHECK_EQ(p->id, id);
    CHECK_EQ(p->current_price->minor(), 350);
    CHECK_EQ(products.price_history(id).size(), static_cast<size_t>(1));
}

TEST(catalog_set_price_by_barcode)
{
    auto conn = make_db();
    seed_coke(*conn);

    CatalogService catalog(*conn);
    CHECK(catalog.set_price_by_barcode("7750049013952", Money::from_minor(400)));
    CHECK(!catalog.set_price_by_barcode("0000000000000", Money::from_minor(400)));

    ProductRepository products(*conn);
    CHECK_EQ(products.find_by_barcode("7750049013952")->current_price->minor(), 400);
}

// ---- inventory ------------------------------------------------------------

TEST(inventory_intake_by_barcode_increases_stock)
{
    auto conn = make_db();
    int64_t id = seed_coke(*conn);

    InventoryService inventory(*conn);
    auto p = inventory.intake("7750049013952", 12, std::nullopt, "delivery");
    CHECK(p.has_value());
    CHECK_EQ(p->stock_cached, 12);

    StockRepository stock(*conn);
    CHECK_EQ(stock.ledger_sum(id), 12);
    CHECK(!inventory.intake("0000000000000", 1, std::nullopt, "").has_value());
}

TEST(inventory_intake_records_purchase_cost)
{
    auto conn = make_db();
    seed_coke(*conn);

    InventoryService inventory(*conn);
    inventory.intake("7750049013952", 6, std::nullopt, "lote",
                     Money::from_minor(310));

    auto stmt = conn->prepare(
        "SELECT unit_cost_minor FROM stock_movements WHERE type='intake'");
    CHECK(stmt->step());
    CHECK_EQ(stmt->column_int(0), 310);
}

TEST(inventory_adjust_records_correction)
{
    auto conn = make_db();
    int64_t id = seed_coke(*conn);

    InventoryService inventory(*conn);
    inventory.adjust(id, -3, std::nullopt, "broken bottles");

    ProductRepository products(*conn);
    CHECK_EQ(products.find_by_id(id)->stock_cached, -3);
}

// ---- sales ------------------------------------------------------------

TEST(sales_add_unknown_barcode_is_reported_not_thrown)
{
    auto conn = make_db();
    SalesService sales(*conn);

    int64_t sale = sales.start(std::nullopt);
    auto    r    = sales.add(sale, "0000000000000");
    CHECK(r.error == SalesService::AddError::UnknownBarcode);
}

TEST(sales_add_unpriced_product_is_reported)
{
    auto conn = make_db();
    CatalogService catalog(*conn);
    catalog.register_product("Misterio", "", "", 0, "", "11111111", std::nullopt);

    SalesService sales(*conn);
    int64_t sale = sales.start(std::nullopt);
    CHECK(sales.add(sale, "11111111").error == SalesService::AddError::NoPrice);
}

TEST(sales_scanning_same_product_accumulates_quantity)
{
    auto conn = make_db();
    seed_coke(*conn);
    InventoryService(*conn).intake("7750049013952", 10, std::nullopt, "");

    SalesService sales(*conn);
    int64_t sale = sales.start(std::nullopt);

    auto r1 = sales.add(sale, "7750049013952");
    CHECK(r1.error == SalesService::AddError::None);
    CHECK_EQ(r1.item.quantity, 1);
    CHECK_EQ(r1.running_total.minor(), 350);

    auto r2 = sales.add(sale, "7750049013952");
    CHECK_EQ(r2.item.quantity, 2);
    CHECK_EQ(r2.running_total.minor(), 700);
    CHECK(!r2.stock_warning); // 10 on the shelf, selling 2
}

TEST(sales_warns_when_stock_would_go_negative)
{
    auto conn = make_db();
    seed_coke(*conn); // stock 0 — nothing registered yet

    SalesService sales(*conn);
    int64_t sale = sales.start(std::nullopt);

    auto r = sales.add(sale, "7750049013952");
    CHECK(r.error == SalesService::AddError::None); // warn but ALLOW
    CHECK(r.stock_warning);
}

TEST(sales_complete_writes_ledger_totals_and_status_atomically)
{
    auto conn = make_db();
    int64_t id = seed_coke(*conn);
    InventoryService(*conn).intake("7750049013952", 5, std::nullopt, "");

    SalesService sales(*conn);
    int64_t sale = sales.start(std::nullopt);
    sales.add(sale, "7750049013952");
    sales.add(sale, "7750049013952");

    auto receipt = sales.complete(sale, "yape");
    CHECK(receipt.sale.status == Sale::Status::Completed);
    CHECK_EQ(receipt.sale.total.minor(), 700);
    CHECK_EQ(receipt.items.size(), static_cast<size_t>(1));

    ProductRepository products(*conn);
    StockRepository   stock(*conn);
    CHECK_EQ(products.find_by_id(id)->stock_cached, 3); // 5 - 2
    CHECK_EQ(stock.ledger_sum(id), 3);
}

TEST(sales_complete_with_unknown_payment_throws)
{
    auto conn = make_db();
    seed_coke(*conn);

    SalesService sales(*conn);
    int64_t sale = sales.start(std::nullopt);
    sales.add(sale, "7750049013952");
    CHECK_THROWS(sales.complete(sale, "bitcoin"), std::runtime_error);
}

TEST(sales_complete_empty_sale_throws)
{
    auto conn = make_db();
    SalesService sales(*conn);
    int64_t sale = sales.start(std::nullopt);
    CHECK_THROWS(sales.complete(sale, "cash"), std::runtime_error);
}

TEST(sales_cancel_leaves_no_stock_trace)
{
    auto conn = make_db();
    int64_t id = seed_coke(*conn);
    InventoryService(*conn).intake("7750049013952", 5, std::nullopt, "");

    SalesService sales(*conn);
    int64_t sale = sales.start(std::nullopt);
    sales.add(sale, "7750049013952");
    sales.cancel(sale);

    ProductRepository products(*conn);
    CHECK_EQ(products.find_by_id(id)->stock_cached, 5); // untouched
    SaleRepository sale_rows(*conn);
    CHECK(sale_rows.find(sale)->status == Sale::Status::Cancelled);
}

// ---- record_sale: the atomic submit used by the client-server flow --------

static std::vector<SalesService::RecordedItem> two_cokes()
{
    SalesService::RecordedItem item;
    item.product_id   = 1; // seed_coke always creates product 1 in a fresh db
    item.product_name = "Coca-Cola";
    item.quantity     = 2;
    item.unit_price   = Money::from_minor(350);
    return { item };
}

TEST(record_sale_writes_everything_atomically)
{
    auto conn = make_db();
    int64_t id = seed_coke(*conn);
    InventoryService(*conn).intake("7750049013952", 5, std::nullopt, "");

    SalesService sales(*conn);
    auto receipt = sales.record_sale(two_cokes(), "yape", std::nullopt);

    CHECK(receipt.sale.status == Sale::Status::Completed);
    CHECK_EQ(receipt.sale.total.minor(), 700);
    CHECK_EQ(receipt.items.size(), static_cast<size_t>(1));
    CHECK_EQ(receipt.items[0].quantity, 2);

    ProductRepository products(*conn);
    StockRepository   stock(*conn);
    CHECK_EQ(products.find_by_id(id)->stock_cached, 3);
    CHECK_EQ(stock.ledger_sum(id), 3);
}

TEST(record_sale_keeps_client_price_snapshot)
{
    // The customer saw S/ 3.50; a price change during the sale must not
    // alter what gets charged or recorded.
    auto conn = make_db();
    seed_coke(*conn);
    CatalogService(*conn).set_price_by_barcode("7750049013952",
                                               Money::from_minor(999));

    SalesService sales(*conn);
    auto receipt = sales.record_sale(two_cokes(), "cash", std::nullopt);
    CHECK_EQ(receipt.items[0].unit_price.minor(), 350); // snapshot honored
    CHECK_EQ(receipt.sale.total.minor(), 700);
}

TEST(record_sale_records_the_device)
{
    auto conn = make_db();
    seed_coke(*conn);
    DeviceRepository devices(*conn);
    int64_t dev = devices.create("caja-2", Device::Role::SalePoint);

    SalesService sales(*conn);
    auto receipt = sales.record_sale(two_cokes(), "cash", dev);
    CHECK_EQ(receipt.sale.device_id.value_or(0), dev);
}

TEST(record_sale_rejects_empty_and_unknown_payment)
{
    auto conn = make_db();
    seed_coke(*conn);
    SalesService sales(*conn);

    CHECK_THROWS(sales.record_sale({}, "cash", std::nullopt), std::runtime_error);
    CHECK_THROWS(sales.record_sale(two_cokes(), "bitcoin", std::nullopt),
                 std::runtime_error);
}

TEST(sales_item_can_be_removed_and_requantified)
{
    auto conn = make_db();
    seed_coke(*conn);
    CatalogService(*conn).register_product("Pan", "", "", 0, "", "22222222",
                                           Money::from_minor(50));

    SalesService sales(*conn);
    int64_t sale = sales.start(std::nullopt);
    sales.add(sale, "7750049013952");
    auto pan = sales.add(sale, "22222222");

    sales.set_quantity(sale, pan.item.id, 4);
    CHECK_EQ(sales.total(sale).minor(), 350 + 200);
    CHECK_EQ(sales.items_of(sale).size(), static_cast<size_t>(2));

    sales.remove(sale, pan.item.id);
    CHECK_EQ(sales.total(sale).minor(), 350);
    CHECK_EQ(sales.items_of(sale).size(), static_cast<size_t>(1));
}
