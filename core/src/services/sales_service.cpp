#include "core/services/sales_service.hpp"

#include <stdexcept>

namespace core {

std::string SalesService::currency() const
{
    return config_.get("currency").value_or(Money::DEFAULT_CURRENCY);
}

int64_t SalesService::start(std::optional<int64_t> device_id)
{
    return sales_.create(device_id, currency());
}

SalesService::AddResult SalesService::add(int64_t sale_id,
                                          const std::string& barcode,
                                          int64_t quantity)
{
    AddResult result;

    auto sale = sales_.find(sale_id);
    if (!sale || sale->status != Sale::Status::Open) {
        result.error = AddError::SaleNotOpen;
        return result;
    }

    auto product = products_.find_by_barcode(barcode);
    if (!product) {
        result.error = AddError::UnknownBarcode;
        return result;
    }
    if (!product->current_price) {
        result.error = AddError::NoPrice;
        return result;
    }
    result.product = *product;

    db::Transaction tx(conn_);

    // Repeat scan of the same product = more of it, not a new line.
    auto existing = sales_.find_item(sale_id, product->id);
    if (existing) {
        sales_.set_item_quantity(existing->id, existing->quantity + quantity);
        result.item = *sales_.find_item(sale_id, product->id);
    } else {
        int64_t item_id = sales_.add_item(sale_id, product->id, product->name,
                                          quantity, *product->current_price);
        (void)item_id;
        result.item = *sales_.find_item(sale_id, product->id);
    }

    tx.commit();

    result.running_total = total(sale_id);
    // Warn (never block) when this sale wants more than the shelf holds.
    result.stock_warning = product->stock_cached < result.item.quantity;
    return result;
}

void SalesService::set_quantity(int64_t sale_id, int64_t item_id, int64_t quantity)
{
    (void)sale_id;
    sales_.set_item_quantity(item_id, quantity);
}

void SalesService::remove(int64_t sale_id, int64_t item_id)
{
    (void)sale_id;
    sales_.remove_item(item_id);
}

Money SalesService::total(int64_t sale_id) const
{
    Money sum = Money::from_minor(0, currency());
    for (const SaleItem& item : sales_.items(sale_id))
        sum = sum + Money::from_minor(item.line_total.minor(), sum.currency());
    return sum;
}

SalesService::Receipt SalesService::complete(int64_t sale_id,
                                             const std::string& payment_code)
{
    auto sale = sales_.find(sale_id);
    if (!sale || sale->status != Sale::Status::Open)
        throw std::runtime_error("sale is not open");

    auto payment = sales_.payment_method_by_code(payment_code);
    if (!payment)
        throw std::runtime_error("unknown payment method: " + payment_code);

    auto items = sales_.items(sale_id);
    if (items.empty())
        throw std::runtime_error("cannot complete an empty sale");

    Money final_total = total(sale_id);

    // The critical transaction: receipt + ledger + caches, all or nothing.
    db::Transaction tx(conn_);

    for (const SaleItem& item : items) {
        StockMovement m;
        m.product_id = item.product_id;
        m.delta      = -item.quantity;
        m.type       = StockMovement::Type::Sale;
        m.sale_id    = sale_id;
        m.device_id  = sale->device_id;
        stock_.apply(m);
    }

    sales_.complete(sale_id, payment->id, final_total);
    tx.commit();

    return Receipt{ *sales_.find(sale_id), sales_.items(sale_id) };
}

SalesService::Receipt SalesService::record_sale(
    const std::vector<RecordedItem>& items, const std::string& payment_code,
    std::optional<int64_t> device_id)
{
    if (items.empty())
        throw std::runtime_error("cannot record an empty sale");

    auto payment = sales_.payment_method_by_code(payment_code);
    if (!payment)
        throw std::runtime_error("unknown payment method: " + payment_code);

    std::string cur = currency();
    int64_t total_minor = 0;
    for (const RecordedItem& item : items)
        total_minor += (item.unit_price * item.quantity).minor();

    db::Transaction tx(conn_);

    int64_t sale_id = sales_.create(device_id, cur);
    for (const RecordedItem& item : items) {
        sales_.add_item(sale_id, item.product_id, item.product_name,
                        item.quantity, item.unit_price);

        StockMovement m;
        m.product_id = item.product_id;
        m.delta      = -item.quantity;
        m.type       = StockMovement::Type::Sale;
        m.sale_id    = sale_id;
        m.device_id  = device_id;
        stock_.apply(m);
    }
    sales_.complete(sale_id, payment->id, Money::from_minor(total_minor, cur));

    tx.commit();

    return Receipt{ *sales_.find(sale_id), sales_.items(sale_id) };
}

void SalesService::cancel(int64_t sale_id)
{
    // No stock was moved while the sale was open, so nothing to undo.
    sales_.cancel(sale_id);
}

} // namespace core
