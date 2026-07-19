#include "core/repos/product_repository.hpp"

#include "core/util/uuid.hpp"

namespace core {

namespace {

// Column list shared by every product SELECT so row mapping stays in one
// place. The barcode is a read-only subquery join (first attached barcode)
// so exports/lists can identify rows without a per-product lookup.
constexpr const char* PRODUCT_COLUMNS =
    "id, name, brand, size_value, size_unit, is_active, "
    "current_price_minor, stock_cached, created_at, "
    "(SELECT pb.barcode FROM product_barcodes pb "
    " WHERE pb.product_id = products.id ORDER BY pb.barcode LIMIT 1), "
    "category, COALESCE(brand_id, 0), COALESCE(category_id, 0)";

Product read_product(const db::Statement& stmt)
{
    Product p;
    p.id           = stmt.column_int(0);
    p.name         = stmt.column_text(1);
    p.brand        = stmt.column_text(2);
    p.size_value   = stmt.column_double(3);
    p.size_unit    = stmt.column_text(4);
    p.is_active    = stmt.column_int(5) != 0;
    if (!stmt.column_is_null(6))
        p.current_price = Money::from_minor(stmt.column_int(6));
    p.stock_cached = stmt.column_int(7);
    p.created_at   = stmt.column_text(8);
    if (!stmt.column_is_null(9))
        p.barcode = stmt.column_text(9);
    p.category    = stmt.column_text(10);
    p.brand_id    = stmt.column_int(11);   // 0 when NULL
    p.category_id = stmt.column_int(12);
    return p;
}

std::vector<Product> read_all(db::Statement& stmt)
{
    std::vector<Product> out;
    while (stmt.step())
        out.push_back(read_product(stmt));
    return out;
}

} // namespace

int64_t ProductRepository::create(const std::string& name, const std::string& brand,
                                  double size_value, const std::string& size_unit,
                                  int64_t brand_id, int64_t category_id,
                                  const std::string& category)
{
    auto stmt = conn_.prepare(
        "INSERT INTO products (name, brand, size_value, size_unit, created_at, "
        "uuid, brand_id, category_id, category) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)");
    stmt->bind_text(1, name);
    stmt->bind_text(2, brand);
    stmt->bind_double(3, size_value);
    stmt->bind_text(4, size_unit);
    stmt->bind_text(5, db::iso8601_now_utc());
    stmt->bind_text(6, uuid4());
    if (brand_id)    stmt->bind_int(7, brand_id);    else stmt->bind_null(7);
    if (category_id) stmt->bind_int(8, category_id); else stmt->bind_null(8);
    stmt->bind_text(9, category);
    stmt->step();
    return conn_.last_insert_id();
}

std::optional<Product> ProductRepository::find_by_id(int64_t id) const
{
    auto stmt = conn_.prepare(std::string("SELECT ") + PRODUCT_COLUMNS +
                              " FROM products WHERE id = ?");
    stmt->bind_int(1, id);
    if (!stmt->step())
        return std::nullopt;
    return read_product(*stmt);
}

std::optional<Product> ProductRepository::find_by_barcode(const std::string& barcode) const
{
    auto stmt = conn_.prepare(std::string("SELECT ") + PRODUCT_COLUMNS +
                              " FROM products WHERE id = "
                              "(SELECT product_id FROM product_barcodes WHERE barcode = ?)");
    stmt->bind_text(1, barcode);
    if (!stmt->step())
        return std::nullopt;
    return read_product(*stmt);
}

void ProductRepository::add_barcode(int64_t product_id, const std::string& barcode,
                                    const std::string& symbology)
{
    auto stmt = conn_.prepare(
        "INSERT INTO product_barcodes (barcode, product_id, symbology, created_at) "
        "VALUES (?, ?, ?, ?)");
    stmt->bind_text(1, barcode);
    stmt->bind_int(2, product_id);
    stmt->bind_text(3, symbology);
    stmt->bind_text(4, db::iso8601_now_utc());
    stmt->step(); // PRIMARY KEY on barcode throws db::Error on duplicates
}

void ProductRepository::update_info(int64_t product_id, const std::string& name,
                                    const std::string& brand, double size_value,
                                    const std::string& size_unit, int64_t brand_id,
                                    int64_t category_id, const std::string& category)
{
    auto stmt = conn_.prepare(
        "UPDATE products SET name = ?, brand = ?, size_value = ?, "
        "size_unit = ?, brand_id = ?, category_id = ?, category = ? WHERE id = ?");
    stmt->bind_text(1, name);
    stmt->bind_text(2, brand);
    stmt->bind_double(3, size_value);
    stmt->bind_text(4, size_unit);
    if (brand_id)    stmt->bind_int(5, brand_id);    else stmt->bind_null(5);
    if (category_id) stmt->bind_int(6, category_id); else stmt->bind_null(6);
    stmt->bind_text(7, category);
    stmt->bind_int(8, product_id);
    stmt->step();
}

void ProductRepository::set_active(int64_t product_id, bool active)
{
    auto stmt = conn_.prepare("UPDATE products SET is_active = ? WHERE id = ?");
    stmt->bind_int(1, active ? 1 : 0);
    stmt->bind_int(2, product_id);
    stmt->step();
}

void ProductRepository::set_price(int64_t product_id, const Money& price)
{
    auto hist = conn_.prepare(
        "INSERT INTO price_history (product_id, price_minor, valid_from) "
        "VALUES (?, ?, ?)");
    hist->bind_int(1, product_id);
    hist->bind_int(2, price.minor());
    hist->bind_text(3, db::iso8601_now_utc());
    hist->step();

    auto cache = conn_.prepare(
        "UPDATE products SET current_price_minor = ? WHERE id = ?");
    cache->bind_int(1, price.minor());
    cache->bind_int(2, product_id);
    cache->step();
}

std::vector<PriceChange> ProductRepository::price_history(int64_t product_id) const
{
    auto stmt = conn_.prepare(
        "SELECT id, product_id, price_minor, valid_from FROM price_history "
        "WHERE product_id = ? ORDER BY id");
    stmt->bind_int(1, product_id);

    std::vector<PriceChange> out;
    while (stmt->step()) {
        PriceChange c;
        c.id         = stmt->column_int(0);
        c.product_id = stmt->column_int(1);
        c.price      = Money::from_minor(stmt->column_int(2));
        c.valid_from = stmt->column_text(3);
        out.push_back(std::move(c));
    }
    return out;
}

std::vector<Product> ProductRepository::search(const std::string& text) const
{
    auto stmt = conn_.prepare(std::string("SELECT ") + PRODUCT_COLUMNS +
                              " FROM products WHERE is_active = 1 AND "
                              "(LOWER(name) LIKE LOWER(?) OR LOWER(brand) LIKE LOWER(?)) "
                              "ORDER BY name");
    std::string pattern = "%" + text + "%";
    stmt->bind_text(1, pattern);
    stmt->bind_text(2, pattern);
    return read_all(*stmt);
}

std::vector<Product> ProductRepository::list_active() const
{
    auto stmt = conn_.prepare(std::string("SELECT ") + PRODUCT_COLUMNS +
                              " FROM products WHERE is_active = 1 ORDER BY name");
    return read_all(*stmt);
}

std::vector<Product> ProductRepository::list_negative_stock() const
{
    auto stmt = conn_.prepare(std::string("SELECT ") + PRODUCT_COLUMNS +
                              " FROM products WHERE stock_cached < 0 ORDER BY name");
    return read_all(*stmt);
}

} // namespace core
