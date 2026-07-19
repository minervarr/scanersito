#include "net/remote_backend.hpp"

#include "net/protocol.hpp"

#include <httplib.h>

namespace net {

using core::BackendError;

namespace {

// Turn "no response" / non-2xx into one throwing path with a message the
// salesman can act on.
json expect_ok(const httplib::Result& res, const std::string& base_url,
               const char* what)
{
    if (!res)
        throw BackendError("server unreachable at " + base_url +
                           " (" + httplib::to_string(res.error()) + ")");
    if (res->status == 401)
        throw BackendError("server rejected this device's token — run "
                           "'scanersito connect' again");
    if (res->status >= 400) {
        std::string detail;
        try {
            detail = json::parse(res->body).value("error", "");
        } catch (...) {}
        throw BackendError(std::string(what) + " failed (" +
                           std::to_string(res->status) + ")" +
                           (detail.empty() ? "" : ": " + detail));
    }
    return json::parse(res->body);
}

} // namespace

struct RemoteBackend::Impl {
    std::string     base_url;
    httplib::Client client;
    httplib::Headers auth;

    Impl(std::string url, const std::string& token)
        : base_url(std::move(url)), client(base_url)
    {
        client.set_connection_timeout(3, 0); // fail fast when the server is down
        auth = { { "X-Device-Token", token } };
    }
};

std::optional<RemoteBackend::Credentials> RemoteBackend::register_device(
    const std::string& base_url, const std::string& name, const std::string& role)
{
    httplib::Client client(base_url);
    client.set_connection_timeout(3, 0);

    auto res = client.Post("/api/devices/register",
                           json{ { "name", name }, { "role", role } }.dump(),
                           "application/json");
    if (!res)
        throw BackendError("server unreachable at " + base_url +
                           " (" + httplib::to_string(res.error()) + ")");
    if (res->status == 409)
        return std::nullopt; // name taken — caller picks another
    if (res->status != 200)
        throw BackendError("registration failed (" + std::to_string(res->status) + ")");

    json body = json::parse(res->body);
    Credentials creds;
    creds.device_uuid = body.at("device_uuid").get<std::string>();
    creds.token       = body.at("token").get<std::string>();
    return creds;
}

RemoteBackend::RemoteBackend(std::string base_url, std::string token)
    : impl_(std::make_unique<Impl>(std::move(base_url), token))
{
}

RemoteBackend::~RemoteBackend() = default;

core::BackendInfo RemoteBackend::info()
{
    json body = expect_ok(impl_->client.Get("/api/info"), impl_->base_url, "info");
    core::BackendInfo info;
    info.name     = body.value("name", "");
    info.version  = body.value("version", "");
    info.currency = body.value("currency", core::Money::DEFAULT_CURRENCY);
    return info;
}

std::optional<core::Product> RemoteBackend::lookup_product(const std::string& barcode)
{
    auto res = impl_->client.Get("/api/products/by-barcode/" + barcode, impl_->auth);
    if (res && res->status == 404)
        return std::nullopt; // unknown barcode is a normal answer, not an error
    return product_from_json(expect_ok(res, impl_->base_url, "lookup"));
}

int64_t RemoteBackend::register_product(const std::string& name,
                                        const std::string& brand,
                                        const std::string& category,
                                        double size_value,
                                        const std::string& size_unit,
                                        const std::string& barcode,
                                        std::optional<core::Money> price)
{
    json body{ { "name", name },       { "brand", brand },
               { "category", category }, { "size_value", size_value },
               { "size_unit", size_unit }, { "barcode", barcode } };
    if (price)
        body["price_minor"] = price->minor();

    auto res = impl_->client.Post("/api/products", impl_->auth, body.dump(),
                                  "application/json");
    return expect_ok(res, impl_->base_url, "register product").at("id").get<int64_t>();
}

bool RemoteBackend::set_price(const std::string& barcode, const core::Money& price)
{
    auto res = impl_->client.Post(
        "/api/prices", impl_->auth,
        json{ { "barcode", barcode }, { "price_minor", price.minor() } }.dump(),
        "application/json");
    if (res && res->status == 404)
        return false;
    expect_ok(res, impl_->base_url, "set price");
    return true;
}

bool RemoteBackend::update_product(const std::string& barcode,
                                   const std::string& name,
                                   const std::string& brand,
                                   const std::string& category, double size_value,
                                   const std::string& size_unit)
{
    auto res = impl_->client.Post(
        "/api/products/update", impl_->auth,
        json{ { "barcode", barcode }, { "name", name }, { "brand", brand },
              { "category", category }, { "size_value", size_value },
              { "size_unit", size_unit } }.dump(),
        "application/json");
    if (res && res->status == 404)
        return false;
    expect_ok(res, impl_->base_url, "update product");
    return true;
}

bool RemoteBackend::retire_product(const std::string& barcode)
{
    auto res = impl_->client.Post("/api/products/retire", impl_->auth,
                                  json{ { "barcode", barcode } }.dump(),
                                  "application/json");
    if (res && res->status == 404)
        return false;
    expect_ok(res, impl_->base_url, "retire product");
    return true;
}

std::optional<core::Product> RemoteBackend::intake(const std::string& barcode,
                                                   int64_t quantity,
                                                   const std::string& note,
                                                   std::optional<core::Money> cost,
                                                   const std::string& supplier)
{
    json body{ { "barcode", barcode }, { "quantity", quantity },
               { "note", note } };
    if (cost)
        body["cost_minor"] = cost->minor();
    if (!supplier.empty())
        body["supplier"] = supplier;

    auto res = impl_->client.Post("/api/intake", impl_->auth, body.dump(),
                                  "application/json");
    if (res && res->status == 404)
        return std::nullopt;
    return product_from_json(expect_ok(res, impl_->base_url, "intake"));
}

std::vector<core::Brand> RemoteBackend::list_brands()
{
    return brands_from_json(expect_ok(
        impl_->client.Get("/api/brands", impl_->auth), impl_->base_url, "brands"));
}

std::vector<core::Category> RemoteBackend::list_categories()
{
    return categories_from_json(expect_ok(
        impl_->client.Get("/api/categories", impl_->auth), impl_->base_url,
        "categories"));
}

std::vector<core::Supplier> RemoteBackend::list_suppliers()
{
    return suppliers_from_json(expect_ok(
        impl_->client.Get("/api/suppliers", impl_->auth), impl_->base_url,
        "suppliers"));
}

std::optional<core::Product> RemoteBackend::adjust(const std::string& barcode,
                                                   int64_t delta,
                                                   const std::string& note)
{
    auto res = impl_->client.Post(
        "/api/adjust", impl_->auth,
        json{ { "barcode", barcode }, { "delta", delta },
              { "note", note } }.dump(),
        "application/json");
    if (res && res->status == 404)
        return std::nullopt;
    return product_from_json(expect_ok(res, impl_->base_url, "adjust"));
}

core::SalesService::Receipt RemoteBackend::record_sale(const core::SaleRequest& request)
{
    auto res = impl_->client.Post("/api/sales", impl_->auth,
                                  sale_request_to_json(request).dump(),
                                  "application/json");
    return receipt_from_json(expect_ok(res, impl_->base_url, "record sale"));
}

std::vector<core::Product> RemoteBackend::stock_report(bool negative_only)
{
    std::string path = negative_only ? "/api/stock?negative=1" : "/api/stock";
    json body = expect_ok(impl_->client.Get(path, impl_->auth),
                          impl_->base_url, "stock report");
    std::vector<core::Product> out;
    for (const json& p : body)
        out.push_back(product_from_json(p));
    return out;
}

std::vector<core::Product> RemoteBackend::search_products(const std::string& text)
{
    httplib::Params params{ { "q", text } };
    auto res = impl_->client.Get("/api/products", params, impl_->auth);
    json body = expect_ok(res, impl_->base_url, "search");
    std::vector<core::Product> out;
    for (const json& p : body)
        out.push_back(product_from_json(p));
    return out;
}

core::DailyReport RemoteBackend::report(const std::string& local_date)
{
    std::string path = "/api/reports/day";
    if (!local_date.empty())
        path += "?date=" + local_date;
    return report_from_json(expect_ok(impl_->client.Get(path, impl_->auth),
                                      impl_->base_url, "report"));
}

} // namespace net
