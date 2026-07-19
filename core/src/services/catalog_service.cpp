#include "core/services/catalog_service.hpp"

namespace core {

int64_t CatalogService::register_product(const std::string& name,
                                         const std::string& brand,
                                         const std::string& category,
                                         double size_value,
                                         const std::string& size_unit,
                                         const std::string& barcode,
                                         std::optional<Money> price)
{
    db::Transaction tx(conn_);

    int64_t brand_id    = brand.empty()    ? 0 : brands_.find_or_create(brand);
    int64_t category_id = category.empty() ? 0 : categories_.find_or_create(category);

    int64_t id = products_.create(name, brand, size_value, size_unit,
                                  brand_id, category_id, category);
    if (!barcode.empty())
        products_.add_barcode(id, barcode);
    if (price)
        products_.set_price(id, *price);

    tx.commit();
    return id;
}

bool CatalogService::update_by_barcode(const std::string& barcode,
                                       const std::string& name,
                                       const std::string& brand,
                                       const std::string& category,
                                       double size_value,
                                       const std::string& size_unit)
{
    auto product = products_.find_by_barcode(barcode);
    if (!product)
        return false;

    db::Transaction tx(conn_);
    int64_t brand_id    = brand.empty()    ? 0 : brands_.find_or_create(brand);
    int64_t category_id = category.empty() ? 0 : categories_.find_or_create(category);
    products_.update_info(product->id, name, brand, size_value, size_unit,
                          brand_id, category_id, category);
    tx.commit();
    return true;
}

bool CatalogService::set_price_by_barcode(const std::string& barcode,
                                          const Money& price)
{
    auto product = products_.find_by_barcode(barcode);
    if (!product)
        return false;

    db::Transaction tx(conn_);
    products_.set_price(product->id, price);
    tx.commit();
    return true;
}

} // namespace core
