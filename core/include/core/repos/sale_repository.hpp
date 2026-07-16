// Sales and their items. Item rows snapshot the product name and unit price
// at sale time so completed receipts never change retroactively.
//
// Repositories never open transactions — services compose repository calls
// inside one db::Transaction.
#pragma once

#include "core/db/database.hpp"
#include "core/domain.hpp"

#include <optional>
#include <string>
#include <vector>

namespace core {

class SaleRepository {
public:
    explicit SaleRepository(db::Connection& conn) : conn_(conn) {}

    // New sale in 'open' state; returns its id.
    int64_t create(std::optional<int64_t> device_id, const std::string& currency);
    std::optional<Sale> find(int64_t id) const;

    // Adds a line with name/price snapshots; line_total = unit_price * quantity.
    int64_t add_item(int64_t sale_id, int64_t product_id,
                     const std::string& product_name, int64_t quantity,
                     const Money& unit_price);
    std::vector<SaleItem> items(int64_t sale_id) const;
    std::optional<SaleItem> find_item(int64_t sale_id, int64_t product_id) const;
    void set_item_quantity(int64_t item_id, int64_t quantity); // recomputes line_total
    void remove_item(int64_t item_id);

    void complete(int64_t sale_id, int64_t payment_method_id, const Money& total);
    void cancel(int64_t sale_id);

    // Completed sales with from_utc <= completed_at < to_utc. Pair the range
    // with db::local_day_utc_range so day boundaries follow the shop's clock.
    std::vector<Sale> list_completed_between(const std::string& from_utc,
                                             const std::string& to_utc) const;

    std::optional<PaymentMethod> payment_method_by_code(const std::string& code) const;
    std::vector<PaymentMethod>   payment_methods() const;

private:
    db::Connection& conn_;
};

} // namespace core
