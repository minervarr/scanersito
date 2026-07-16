// Catalog use-cases: registering products and maintaining prices.
// Services own the transactions; repositories never BEGIN.
#pragma once

#include "core/db/database.hpp"
#include "core/domain.hpp"
#include "core/repos/product_repository.hpp"

#include <optional>
#include <string>

namespace core {

class CatalogService {
public:
    explicit CatalogService(db::Connection& conn) : conn_(conn), products_(conn) {}

    // One transaction: product + optional barcode + optional first price.
    // Empty barcode = product without one (loose goods). Returns the id.
    int64_t register_product(const std::string& name, const std::string& brand,
                             double size_value, const std::string& size_unit,
                             const std::string& barcode,
                             std::optional<Money> price);

    // false = no product carries that barcode.
    bool set_price_by_barcode(const std::string& barcode, const Money& price);

private:
    db::Connection&   conn_;
    ProductRepository products_;
};

} // namespace core
