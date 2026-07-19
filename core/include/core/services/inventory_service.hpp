// Inventory use-cases: stock entering the shop and manual corrections.
// Every change is a stock_movements ledger row — nothing edits stock directly.
#pragma once

#include "core/db/database.hpp"
#include "core/domain.hpp"
#include "core/repos/product_repository.hpp"
#include "core/repos/stock_repository.hpp"
#include "core/repos/taxonomy_repository.hpp"

#include <optional>
#include <string>
#include <vector>

namespace core {

class InventoryService {
public:
    explicit InventoryService(db::Connection& conn)
        : conn_(conn), products_(conn), stock_(conn), suppliers_(conn) {}

    // Goods received (type=intake). `cost` = purchase price per unit when
    // known; `supplier` = who delivered it (a name, resolved to a supplier
    // row — for reordering). Returns the product with refreshed stock, or
    // nullopt if the barcode is unknown.
    std::optional<Product> intake(const std::string& barcode, int64_t quantity,
                                  std::optional<int64_t> device_id,
                                  const std::string& note,
                                  std::optional<Money> cost = std::nullopt,
                                  const std::string& supplier = "");

    // Manual correction (type=adjustment), e.g. breakage or a recount.
    void adjust(int64_t product_id, int64_t delta,
                std::optional<int64_t> device_id, const std::string& note);

    // Products whose cached stock is below zero — sold without being
    // registered; candidates for a recount.
    std::vector<Product> negative_stock() const { return products_.list_negative_stock(); }

private:
    db::Connection&    conn_;
    ProductRepository  products_;
    StockRepository    stock_;
    SupplierRepository suppliers_;
};

} // namespace core
