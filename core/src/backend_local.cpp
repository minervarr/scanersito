#include "core/backend_local.hpp"

#include "core/repos/taxonomy_repository.hpp"
#include "core/version.hpp"

#include <map>

namespace core {

BackendInfo LocalBackend::info()
{
    BackendInfo i;
    i.name     = config_.get("device_name").value_or("local");
    i.version  = std::string("scanersito/") + kVersion;
    i.currency = config_.get("currency").value_or(Money::DEFAULT_CURRENCY);
    return i;
}

std::optional<Product> LocalBackend::lookup_product(const std::string& barcode)
{
    return products_.find_by_barcode(barcode);
}

int64_t LocalBackend::register_product(const std::string& name,
                                       const std::string& brand,
                                       const std::string& category,
                                       double size_value,
                                       const std::string& size_unit,
                                       const std::string& barcode,
                                       std::optional<Money> price)
{
    return catalog_.register_product(name, brand, category, size_value,
                                     size_unit, barcode, std::move(price));
}

bool LocalBackend::set_price(const std::string& barcode, const Money& price)
{
    return catalog_.set_price_by_barcode(barcode, price);
}

bool LocalBackend::update_product(const std::string& barcode,
                                  const std::string& name,
                                  const std::string& brand,
                                  const std::string& category, double size_value,
                                  const std::string& size_unit)
{
    return catalog_.update_by_barcode(barcode, name, brand, category,
                                      size_value, size_unit);
}

bool LocalBackend::retire_product(const std::string& barcode)
{
    auto product = products_.find_by_barcode(barcode);
    if (!product)
        return false;
    products_.set_active(product->id, false);
    return true;
}

std::optional<Product> LocalBackend::intake(const std::string& barcode,
                                            int64_t quantity,
                                            const std::string& note,
                                            std::optional<Money> cost,
                                            const std::string& supplier)
{
    return inventory_.intake(barcode, quantity, device_id_, note,
                             std::move(cost), supplier);
}

std::vector<Brand> LocalBackend::list_brands()
{
    return BrandRepository(conn_).list();
}

std::vector<Category> LocalBackend::list_categories()
{
    return CategoryRepository(conn_).list();
}

std::vector<Supplier> LocalBackend::list_suppliers()
{
    return SupplierRepository(conn_).list();
}

std::optional<Product> LocalBackend::adjust(const std::string& barcode,
                                            int64_t delta,
                                            const std::string& note)
{
    auto product = products_.find_by_barcode(barcode);
    if (!product)
        return std::nullopt;
    inventory_.adjust(product->id, delta, device_id_, note);
    return products_.find_by_id(product->id); // refreshed stock_cached
}

SalesService::Receipt LocalBackend::record_sale(const SaleRequest& request)
{
    try {
        return sales_.record_sale(request.items, request.payment_code, device_id_);
    } catch (const std::runtime_error& e) {
        throw BackendError(e.what()); // one error type at the seam
    }
}

std::vector<Product> LocalBackend::stock_report(bool negative_only)
{
    return negative_only ? products_.list_negative_stock()
                         : products_.list_active();
}

std::vector<Product> LocalBackend::search_products(const std::string& text)
{
    return text.empty() ? products_.list_active() : products_.search(text);
}

DailyReport LocalBackend::report(const std::string& local_date)
{
    auto [from, to] = db::local_day_utc_range(local_date);
    std::string cur = info().currency;

    std::map<int64_t, std::string> method_names;
    for (const auto& pm : sales_repo_.payment_methods())
        method_names[pm.id] = pm.name;

    DailyReport report;
    report.date = db::local_date_or_today(local_date);
    int64_t grand = 0;
    std::map<std::string, int64_t> by_method;

    for (const Sale& s : sales_repo_.list_completed_between(from, to)) {
        DailyReport::Line line;
        line.sale_id      = s.id;
        line.completed_at = s.completed_at.value_or("");
        line.total        = s.total;
        line.payment_name = s.payment_method_id
                                ? method_names[*s.payment_method_id]
                                : "?";
        grand += s.total.minor();
        by_method[line.payment_name] += s.total.minor();
        report.sales.push_back(std::move(line));
    }

    report.grand_total = Money::from_minor(grand, cur);
    for (const auto& [name, minor] : by_method)
        report.by_method.emplace_back(name, Money::from_minor(minor, cur));
    return report;
}

} // namespace core
