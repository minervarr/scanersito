#include "core/repos/sale_repository.hpp"

#include "core/util/uuid.hpp"

namespace core {

namespace {

Sale::Status status_from_db(const std::string& text)
{
    if (text == "completed") return Sale::Status::Completed;
    if (text == "cancelled") return Sale::Status::Cancelled;
    return Sale::Status::Open;
}

SaleItem read_item(const db::Statement& stmt)
{
    SaleItem it;
    it.id           = stmt.column_int(0);
    it.sale_id      = stmt.column_int(1);
    it.product_id   = stmt.column_int(2);
    it.product_name = stmt.column_text(3);
    it.quantity     = stmt.column_int(4);
    it.unit_price   = Money::from_minor(stmt.column_int(5));
    it.line_total   = Money::from_minor(stmt.column_int(6));
    return it;
}

constexpr const char* ITEM_COLUMNS =
    "id, sale_id, product_id, product_name, quantity, unit_price_minor, line_total_minor";

Sale read_sale(const db::Statement& stmt)
{
    Sale s;
    s.id = stmt.column_int(0);
    if (!stmt.column_is_null(1)) s.device_id = stmt.column_int(1);
    s.status = status_from_db(stmt.column_text(2));
    if (!stmt.column_is_null(3)) s.payment_method_id = stmt.column_int(3);
    s.total      = Money::from_minor(stmt.column_int(4), stmt.column_text(5));
    s.created_at = stmt.column_text(6);
    if (!stmt.column_is_null(7)) s.completed_at = stmt.column_text(7);
    return s;
}

constexpr const char* SALE_COLUMNS =
    "id, device_id, status, payment_method_id, total_minor, currency, "
    "created_at, completed_at";

} // namespace

int64_t SaleRepository::create(std::optional<int64_t> device_id,
                               const std::string& currency)
{
    auto stmt = conn_.prepare(
        "INSERT INTO sales (device_id, status, currency, created_at, uuid) "
        "VALUES (?, 'open', ?, ?, ?)");
    if (device_id) stmt->bind_int(1, *device_id);
    else           stmt->bind_null(1);
    stmt->bind_text(2, currency);
    stmt->bind_text(3, db::iso8601_now_utc());
    stmt->bind_text(4, uuid4());
    stmt->step();
    return conn_.last_insert_id();
}

std::optional<Sale> SaleRepository::find(int64_t id) const
{
    auto stmt = conn_.prepare(std::string("SELECT ") + SALE_COLUMNS +
                              " FROM sales WHERE id = ?");
    stmt->bind_int(1, id);
    if (!stmt->step())
        return std::nullopt;
    return read_sale(*stmt);
}

int64_t SaleRepository::add_item(int64_t sale_id, int64_t product_id,
                                 const std::string& product_name, int64_t quantity,
                                 const Money& unit_price)
{
    auto stmt = conn_.prepare(
        "INSERT INTO sale_items (sale_id, product_id, product_name, quantity, "
        "unit_price_minor, line_total_minor) VALUES (?, ?, ?, ?, ?, ?)");
    stmt->bind_int(1, sale_id);
    stmt->bind_int(2, product_id);
    stmt->bind_text(3, product_name);
    stmt->bind_int(4, quantity);
    stmt->bind_int(5, unit_price.minor());
    stmt->bind_int(6, (unit_price * quantity).minor());
    stmt->step();
    return conn_.last_insert_id();
}

std::vector<SaleItem> SaleRepository::items(int64_t sale_id) const
{
    auto stmt = conn_.prepare(std::string("SELECT ") + ITEM_COLUMNS +
                              " FROM sale_items WHERE sale_id = ? ORDER BY id");
    stmt->bind_int(1, sale_id);

    std::vector<SaleItem> out;
    while (stmt->step())
        out.push_back(read_item(*stmt));
    return out;
}

std::optional<SaleItem> SaleRepository::find_item(int64_t sale_id,
                                                  int64_t product_id) const
{
    auto stmt = conn_.prepare(std::string("SELECT ") + ITEM_COLUMNS +
                              " FROM sale_items WHERE sale_id = ? AND product_id = ?");
    stmt->bind_int(1, sale_id);
    stmt->bind_int(2, product_id);
    if (!stmt->step())
        return std::nullopt;
    return read_item(*stmt);
}

void SaleRepository::set_item_quantity(int64_t item_id, int64_t quantity)
{
    // line_total always follows the snapshotted unit price, never the
    // product's (possibly changed) current price.
    auto stmt = conn_.prepare(
        "UPDATE sale_items SET quantity = ?, "
        "line_total_minor = unit_price_minor * ? WHERE id = ?");
    stmt->bind_int(1, quantity);
    stmt->bind_int(2, quantity);
    stmt->bind_int(3, item_id);
    stmt->step();
}

void SaleRepository::remove_item(int64_t item_id)
{
    auto stmt = conn_.prepare("DELETE FROM sale_items WHERE id = ?");
    stmt->bind_int(1, item_id);
    stmt->step();
}

void SaleRepository::complete(int64_t sale_id, int64_t payment_method_id,
                              const Money& total)
{
    auto stmt = conn_.prepare(
        "UPDATE sales SET status = 'completed', payment_method_id = ?, "
        "total_minor = ?, completed_at = ? WHERE id = ?");
    stmt->bind_int(1, payment_method_id);
    stmt->bind_int(2, total.minor());
    stmt->bind_text(3, db::iso8601_now_utc());
    stmt->bind_int(4, sale_id);
    stmt->step();
}

void SaleRepository::cancel(int64_t sale_id)
{
    auto stmt = conn_.prepare("UPDATE sales SET status = 'cancelled' WHERE id = ?");
    stmt->bind_int(1, sale_id);
    stmt->step();
}

std::vector<Sale> SaleRepository::list_completed_between(
    const std::string& from_utc, const std::string& to_utc) const
{
    auto stmt = conn_.prepare(std::string("SELECT ") + SALE_COLUMNS +
                              " FROM sales WHERE status = 'completed' AND "
                              "completed_at >= ? AND completed_at < ? "
                              "ORDER BY completed_at");
    stmt->bind_text(1, from_utc);
    stmt->bind_text(2, to_utc);

    std::vector<Sale> out;
    while (stmt->step())
        out.push_back(read_sale(*stmt));
    return out;
}

std::optional<PaymentMethod> SaleRepository::payment_method_by_code(
    const std::string& code) const
{
    auto stmt = conn_.prepare(
        "SELECT id, code, name FROM payment_methods WHERE code = ?");
    stmt->bind_text(1, code);
    if (!stmt->step())
        return std::nullopt;

    PaymentMethod pm;
    pm.id   = stmt->column_int(0);
    pm.code = stmt->column_text(1);
    pm.name = stmt->column_text(2);
    return pm;
}

std::vector<PaymentMethod> SaleRepository::payment_methods() const
{
    auto stmt = conn_.prepare("SELECT id, code, name FROM payment_methods ORDER BY id");
    std::vector<PaymentMethod> out;
    while (stmt->step()) {
        PaymentMethod pm;
        pm.id   = stmt->column_int(0);
        pm.code = stmt->column_text(1);
        pm.name = stmt->column_text(2);
        out.push_back(std::move(pm));
    }
    return out;
}

} // namespace core
