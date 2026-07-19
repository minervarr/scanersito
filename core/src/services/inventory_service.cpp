#include "core/services/inventory_service.hpp"

namespace core {

std::optional<Product> InventoryService::intake(const std::string& barcode,
                                                int64_t quantity,
                                                std::optional<int64_t> device_id,
                                                const std::string& note,
                                                std::optional<Money> cost,
                                                const std::string& supplier)
{
    auto product = products_.find_by_barcode(barcode);
    if (!product)
        return std::nullopt;

    db::Transaction tx(conn_);

    StockMovement m;
    m.product_id = product->id;
    m.delta      = quantity;
    m.type       = StockMovement::Type::Intake;
    m.device_id  = device_id;
    m.unit_cost  = cost;
    m.note       = note;
    if (!supplier.empty())
        m.supplier_id = suppliers_.find_or_create(supplier);
    stock_.apply(m);

    tx.commit();

    return products_.find_by_id(product->id); // refreshed stock_cached
}

void InventoryService::adjust(int64_t product_id, int64_t delta,
                              std::optional<int64_t> device_id,
                              const std::string& note)
{
    StockMovement m;
    m.product_id = product_id;
    m.delta      = delta;
    m.type       = StockMovement::Type::Adjustment;
    m.device_id  = device_id;
    m.note       = note;

    db::Transaction tx(conn_);
    stock_.apply(m);
    tx.commit();
}

} // namespace core
