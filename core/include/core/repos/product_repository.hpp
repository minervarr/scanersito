// Catalog access: products, their barcodes and their price history.
//
// Repositories never open transactions — services compose repository calls
// inside one db::Transaction (SQLite cannot nest BEGIN).
#pragma once

#include "core/db/database.hpp"
#include "core/domain.hpp"

#include <optional>
#include <string>
#include <vector>

namespace core {

class ProductRepository {
public:
    explicit ProductRepository(db::Connection& conn) : conn_(conn) {}

    // Returns the new product's id. size_value 0 / empty unit = unspecified.
    // brand/category are the NAME CACHES (source of truth = brand_id/
    // category_id, 0 = none). Services resolve names->ids then pass both.
    int64_t create(const std::string& name, const std::string& brand,
                   double size_value, const std::string& size_unit,
                   int64_t brand_id = 0, int64_t category_id = 0,
                   const std::string& category = "");

    std::optional<Product> find_by_id(int64_t id) const;
    std::optional<Product> find_by_barcode(const std::string& barcode) const;

    // Throws db::Error if the barcode already belongs to any product.
    void add_barcode(int64_t product_id, const std::string& barcode,
                     const std::string& symbology = "");

    // Catalog corrections (typo'd names, missing sizes). Receipts are
    // untouched by design: sale items snapshot the name at sale time.
    void update_info(int64_t product_id, const std::string& name,
                     const std::string& brand, double size_value,
                     const std::string& size_unit, int64_t brand_id = 0,
                     int64_t category_id = 0, const std::string& category = "");

    // false hides the product from listings/search/stock (discontinued);
    // barcode lookup still resolves it so clients can explain WHY a scan
    // is refused instead of claiming "not registered".
    void set_active(int64_t product_id, bool active);

    // Appends a price_history row and refreshes current_price_minor.
    void set_price(int64_t product_id, const Money& price);
    std::vector<PriceChange> price_history(int64_t product_id) const; // oldest first

    // Case-insensitive substring match on name or brand, active products only.
    std::vector<Product> search(const std::string& text) const;
    std::vector<Product> list_active() const;
    std::vector<Product> list_negative_stock() const;

private:
    db::Connection& conn_;
};

} // namespace core
