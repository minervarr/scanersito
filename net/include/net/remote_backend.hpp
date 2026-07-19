// ============================================================================
// remote_backend.hpp — core::Backend over HTTP to a `scanersito serve` host.
//
// The client-side twin of ApiServer. A CLI/GUI built against core::Backend
// works identically through this as through LocalBackend. Network failures
// surface as core::BackendError with a user-presentable message.
// ============================================================================
#pragma once

#include "core/backend.hpp"

#include <memory>
#include <optional>
#include <string>

namespace net {

class RemoteBackend final : public core::Backend {
public:
    struct Credentials {
        std::string device_uuid;
        std::string token;
    };

    // One-time device registration (the `connect` command). nullopt = the
    // name is already taken. Throws core::BackendError if unreachable.
    static std::optional<Credentials> register_device(const std::string& base_url,
                                                      const std::string& name,
                                                      const std::string& role);

    // base_url like "http://192.168.1.10:7350".
    RemoteBackend(std::string base_url, std::string token);
    ~RemoteBackend() override;

    core::BackendInfo info() override;
    std::optional<core::Product> lookup_product(const std::string& barcode) override;
    int64_t register_product(const std::string& name, const std::string& brand,
                             const std::string& category, double size_value,
                             const std::string& size_unit,
                             const std::string& barcode,
                             std::optional<core::Money> price) override;
    bool set_price(const std::string& barcode, const core::Money& price) override;
    bool update_product(const std::string& barcode, const std::string& name,
                        const std::string& brand, const std::string& category,
                        double size_value, const std::string& size_unit) override;
    bool retire_product(const std::string& barcode) override;
    std::optional<core::Product> intake(const std::string& barcode,
                                        int64_t quantity,
                                        const std::string& note,
                                        std::optional<core::Money> cost
                                            = std::nullopt,
                                        const std::string& supplier = "") override;
    std::vector<core::Brand>    list_brands() override;
    std::vector<core::Category> list_categories() override;
    std::vector<core::Supplier> list_suppliers() override;
    std::optional<core::Product> adjust(const std::string& barcode,
                                        int64_t delta,
                                        const std::string& note) override;
    core::SalesService::Receipt record_sale(const core::SaleRequest& request) override;
    std::vector<core::Product> stock_report(bool negative_only) override;
    std::vector<core::Product> search_products(const std::string& text) override;
    core::DailyReport report(const std::string& local_date) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace net
