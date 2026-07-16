// The sale flow: open a sale, scan items into it, complete or cancel.
//
// Policy (locked in the project blueprint):
//   * scanning a product already in the sale increments its quantity
//   * insufficient stock WARNS but never blocks — the DB may lag the shelf
//   * complete() is one transaction: sale row, one negative stock movement
//     per line, cached stock — all or nothing
//   * cancel() leaves zero stock traces
#pragma once

#include "core/db/database.hpp"
#include "core/domain.hpp"
#include "core/repos/config_repository.hpp"
#include "core/repos/product_repository.hpp"
#include "core/repos/sale_repository.hpp"
#include "core/repos/stock_repository.hpp"

#include <optional>
#include <string>
#include <vector>

namespace core {

class SalesService {
public:
    enum class AddError { None, UnknownBarcode, NoPrice, SaleNotOpen };

    // Outcome of one scan. On error only `error` is meaningful. A stock
    // warning accompanies a SUCCESSFUL add whose quantity exceeds the shelf.
    struct AddResult {
        AddError error = AddError::None;
        Product  product;
        SaleItem item;          // the line after this scan (quantity accumulated)
        Money    running_total; // sum of every line in the sale
        bool     stock_warning = false;
    };

    struct Receipt {
        Sale                  sale;
        std::vector<SaleItem> items;
    };

    // One line of an already-decided sale, as the client saw it. unit_price
    // is the client's snapshot — honored even if the price changed since.
    struct RecordedItem {
        int64_t     product_id = 0;
        std::string product_name;
        int64_t     quantity = 0;
        Money       unit_price;
    };

    explicit SalesService(db::Connection& conn)
        : conn_(conn), products_(conn), sales_(conn), stock_(conn), config_(conn) {}

    // Opens a sale in the configured currency; returns its id.
    int64_t start(std::optional<int64_t> device_id);

    AddResult add(int64_t sale_id, const std::string& barcode, int64_t quantity = 1);
    void  set_quantity(int64_t sale_id, int64_t item_id, int64_t quantity);
    void  remove(int64_t sale_id, int64_t item_id);
    Money total(int64_t sale_id) const;
    std::vector<SaleItem> items_of(int64_t sale_id) const { return sales_.items(sale_id); }

    // Finalizes atomically. Throws db::Error/std::runtime_error on: unknown
    // payment code, empty sale, sale not open.
    Receipt complete(int64_t sale_id, const std::string& payment_code);

    // The client-server path: a whole client-side cart lands as one
    // completed sale in a single transaction (sale row + items + ledger +
    // caches). Throws on empty items or unknown payment code.
    Receipt record_sale(const std::vector<RecordedItem>& items,
                        const std::string& payment_code,
                        std::optional<int64_t> device_id);

    void cancel(int64_t sale_id);

private:
    std::string currency() const;

    db::Connection&   conn_;
    ProductRepository products_;
    SaleRepository    sales_;
    StockRepository   stock_;
    ConfigRepository  config_;
};

} // namespace core
