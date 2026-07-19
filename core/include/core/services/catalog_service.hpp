// Catalog use-cases: registering products and maintaining prices.
// Services own the transactions; repositories never BEGIN.
//
// Brand/category arrive as NAMES from clients; the service resolves each to a
// row (find_or_create, case-insensitive) inside the same transaction and
// writes both the id (source of truth) and the name cache on the product.
#pragma once

#include "core/db/database.hpp"
#include "core/domain.hpp"
#include "core/repos/product_repository.hpp"
#include "core/repos/taxonomy_repository.hpp"

#include <optional>
#include <string>

namespace core {

class CatalogService {
public:
    explicit CatalogService(db::Connection& conn)
        : conn_(conn), products_(conn), brands_(conn), categories_(conn) {}

    // One transaction: resolve brand/category names, create the product,
    // attach the optional barcode, set the optional first price. Empty
    // barcode = loose goods. Empty brand/category = none. Returns the id.
    int64_t register_product(const std::string& name, const std::string& brand,
                             const std::string& category, double size_value,
                             const std::string& size_unit,
                             const std::string& barcode,
                             std::optional<Money> price);

    // Edit an existing product's descriptive fields (name/brand/category/
    // size). Receipts keep their snapshots. false = unknown barcode.
    bool update_by_barcode(const std::string& barcode, const std::string& name,
                           const std::string& brand, const std::string& category,
                           double size_value, const std::string& size_unit);

    // false = no product carries that barcode.
    bool set_price_by_barcode(const std::string& barcode, const Money& price);

private:
    db::Connection&    conn_;
    ProductRepository  products_;
    BrandRepository    brands_;
    CategoryRepository categories_;
};

} // namespace core
