#include "core/repos/stock_repository.hpp"

#include "core/util/uuid.hpp"

namespace core {

void StockRepository::apply(const StockMovement& movement)
{
    auto ins = conn_.prepare(
        "INSERT INTO stock_movements (product_id, delta, type, sale_id, "
        "device_id, note, created_at, uuid, unit_cost_minor, supplier_id) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
    ins->bind_int(1, movement.product_id);
    ins->bind_int(2, movement.delta);
    ins->bind_text(3, to_db_string(movement.type));
    if (movement.sale_id) ins->bind_int(4, *movement.sale_id);
    else                  ins->bind_null(4);
    if (movement.device_id) ins->bind_int(5, *movement.device_id);
    else                    ins->bind_null(5);
    ins->bind_text(6, movement.note);
    ins->bind_text(7, db::iso8601_now_utc());
    ins->bind_text(8, uuid4());
    if (movement.unit_cost) ins->bind_int(9, movement.unit_cost->minor());
    else                    ins->bind_null(9);
    if (movement.supplier_id) ins->bind_int(10, *movement.supplier_id);
    else                      ins->bind_null(10);
    ins->step();

    auto cache = conn_.prepare(
        "UPDATE products SET stock_cached = stock_cached + ? WHERE id = ?");
    cache->bind_int(1, movement.delta);
    cache->bind_int(2, movement.product_id);
    cache->step();
}

int64_t StockRepository::ledger_sum(int64_t product_id) const
{
    auto stmt = conn_.prepare(
        "SELECT COALESCE(SUM(delta), 0) FROM stock_movements WHERE product_id = ?");
    stmt->bind_int(1, product_id);
    stmt->step();
    return stmt->column_int(0);
}

} // namespace core
