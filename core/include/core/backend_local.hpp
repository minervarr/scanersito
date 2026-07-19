// LocalBackend — Backend over a directly-opened database. Standalone mode,
// and what `scanersito serve` runs behind its HTTP routes.
#pragma once

#include "core/backend.hpp"
#include "core/db/database.hpp"
#include "core/repos/config_repository.hpp"
#include "core/repos/product_repository.hpp"
#include "core/repos/sale_repository.hpp"
#include "core/services/catalog_service.hpp"
#include "core/services/inventory_service.hpp"
#include "core/services/sales_service.hpp"

namespace core {

class LocalBackend final : public Backend {
public:
    // device_id: attributed to sales/movements made through this backend.
    LocalBackend(db::Connection& conn, std::optional<int64_t> device_id)
        : conn_(conn), device_id_(device_id), products_(conn), sales_repo_(conn),
          config_(conn), catalog_(conn), inventory_(conn), sales_(conn) {}

    BackendInfo info() override;
    std::optional<Product> lookup_product(const std::string& barcode) override;
    int64_t register_product(const std::string& name, const std::string& brand,
                             const std::string& category, double size_value,
                             const std::string& size_unit,
                             const std::string& barcode,
                             std::optional<Money> price) override;
    bool set_price(const std::string& barcode, const Money& price) override;
    bool update_product(const std::string& barcode, const std::string& name,
                        const std::string& brand, const std::string& category,
                        double size_value, const std::string& size_unit) override;
    bool retire_product(const std::string& barcode) override;
    std::optional<Product> intake(const std::string& barcode, int64_t quantity,
                                  const std::string& note,
                                  std::optional<Money> cost = std::nullopt,
                                  const std::string& supplier = "") override;
    std::vector<Brand>    list_brands() override;
    std::vector<Category> list_categories() override;
    std::vector<Supplier> list_suppliers() override;
    std::optional<Product> adjust(const std::string& barcode, int64_t delta,
                                  const std::string& note) override;
    SalesService::Receipt record_sale(const SaleRequest& request) override;
    std::vector<Product> stock_report(bool negative_only) override;
    std::vector<Product> search_products(const std::string& text) override;
    DailyReport report(const std::string& local_date) override;

private:
    db::Connection&        conn_;
    std::optional<int64_t> device_id_;
    ProductRepository      products_;
    SaleRepository         sales_repo_;
    ConfigRepository       config_;
    CatalogService         catalog_;
    InventoryService       inventory_;
    SalesService           sales_;
};

} // namespace core
