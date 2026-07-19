#include "net/api_server.hpp"

#include "net/protocol.hpp"

#include "core/backend_local.hpp"
#include "core/repos/device_repository.hpp"
#include "core/util/uuid.hpp"

#include <httplib.h>

#include <mutex>

namespace net {

namespace {

core::Device::Role role_from_text(const std::string& text)
{
    if (text == "register") return core::Device::Role::Register;
    if (text == "admin")    return core::Device::Role::Admin;
    return core::Device::Role::SalePoint;
}

void reply_error(httplib::Response& res, int status, const std::string& message)
{
    res.status = status;
    res.set_content(json{ { "error", message } }.dump(), "application/json");
}

void reply_json(httplib::Response& res, const json& body)
{
    res.set_content(body.dump(), "application/json");
}

} // namespace

struct ApiServer::Impl {
    core::db::Connection& conn;
    std::string           name;
    httplib::Server       svr;
    std::mutex            db_mutex; // serialize all DB work (see header)
    std::string           bound_host;
    int                   bound_port = 0;

    explicit Impl(core::db::Connection& c, std::string n)
        : conn(c), name(std::move(n))
    {
        setup_routes();
    }

    // Resolve the auth header to a device. nullopt = unauthorized.
    std::optional<core::Device> authenticate(const httplib::Request& req)
    {
        core::DeviceRepository devices(conn);
        return devices.find_by_token(req.get_header_value("X-Device-Token"));
    }

    // Wrap a handler with the mutex + auth + error-to-JSON translation.
    template <typename Fn>
    auto guarded(Fn fn)
    {
        return [this, fn](const httplib::Request& req, httplib::Response& res) {
            std::lock_guard<std::mutex> lock(db_mutex);
            auto device = authenticate(req);
            if (!device) {
                reply_error(res, 401, "missing or invalid device token");
                return;
            }
            core::LocalBackend backend(conn, device->id);
            try {
                fn(backend, req, res);
            } catch (const json::exception& e) {
                reply_error(res, 400, std::string("bad request: ") + e.what());
            } catch (const core::BackendError& e) {
                reply_error(res, 400, e.what());
            } catch (const std::exception& e) {
                reply_error(res, 500, e.what());
            }
        };
    }

    void setup_routes()
    {
        using httplib::Request;
        using httplib::Response;

        // Open endpoints: server discovery and device registration.
        svr.Get("/api/info", [this](const Request&, Response& res) {
            std::lock_guard<std::mutex> lock(db_mutex);
            core::LocalBackend backend(conn, std::nullopt);
            auto info = backend.info();
            reply_json(res, json{ { "name", name },
                                  { "version", info.version },
                                  { "currency", info.currency } });
        });

        svr.Post("/api/devices/register", [this](const Request& req, Response& res) {
            std::lock_guard<std::mutex> lock(db_mutex);
            try {
                json body = json::parse(req.body);
                std::string dev_name = body.at("name").get<std::string>();
                std::string role     = body.value("role", "sale_point");

                core::DeviceRepository devices(conn);
                if (devices.find_by_name(dev_name)) {
                    reply_error(res, 409, "device name already registered: " + dev_name);
                    return;
                }

                // Token: two UUIDs' worth of randomness, no dashes.
                std::string token = core::uuid4() + core::uuid4();
                token.erase(std::remove(token.begin(), token.end(), '-'), token.end());

                core::db::Transaction tx(conn);
                int64_t id = devices.create(dev_name, role_from_text(role));
                devices.set_token(id, token);
                tx.commit();

                auto device = devices.find_by_name(dev_name);
                reply_json(res, json{ { "device_uuid", device->uuid },
                                      { "device_name", dev_name },
                                      { "token", token } });
            } catch (const json::exception& e) {
                reply_error(res, 400, std::string("bad request: ") + e.what());
            }
        });

        // Authenticated API.
        svr.Get("/api/products/by-barcode/:code",
                guarded([](core::LocalBackend& b, const Request& req, Response& res) {
                    auto p = b.lookup_product(req.path_params.at("code"));
                    if (!p) { reply_error(res, 404, "unknown barcode"); return; }
                    reply_json(res, product_to_json(*p));
                }));

        svr.Get("/api/products",
                guarded([](core::LocalBackend& b, const Request& req, Response& res) {
                    json out = json::array();
                    for (const auto& p : b.search_products(req.get_param_value("q")))
                        out.push_back(product_to_json(p));
                    reply_json(res, out);
                }));

        svr.Post("/api/products",
                 guarded([](core::LocalBackend& b, const Request& req, Response& res) {
                     json body = json::parse(req.body);
                     std::optional<core::Money> price;
                     if (body.contains("price_minor") && !body["price_minor"].is_null())
                         price = core::Money::from_minor(
                             body["price_minor"].get<int64_t>());
                     int64_t id = b.register_product(
                         body.at("name").get<std::string>(),
                         body.value("brand", ""),
                         body.value("category", ""),
                         body.value("size_value", 0.0),
                         body.value("size_unit", ""),
                         body.value("barcode", ""),
                         price);
                     reply_json(res, json{ { "id", id } });
                 }));

        svr.Post("/api/products/update",
                 guarded([](core::LocalBackend& b, const Request& req, Response& res) {
                     json body = json::parse(req.body);
                     bool ok = b.update_product(
                         body.at("barcode").get<std::string>(),
                         body.at("name").get<std::string>(),
                         body.value("brand", ""),
                         body.value("category", ""),
                         body.value("size_value", 0.0),
                         body.value("size_unit", ""));
                     if (!ok) { reply_error(res, 404, "unknown barcode"); return; }
                     reply_json(res, json{ { "ok", true } });
                 }));

        svr.Post("/api/products/retire",
                 guarded([](core::LocalBackend& b, const Request& req, Response& res) {
                     json body = json::parse(req.body);
                     bool ok = b.retire_product(body.at("barcode").get<std::string>());
                     if (!ok) { reply_error(res, 404, "unknown barcode"); return; }
                     reply_json(res, json{ { "ok", true } });
                 }));

        svr.Post("/api/prices",
                 guarded([](core::LocalBackend& b, const Request& req, Response& res) {
                     json body = json::parse(req.body);
                     bool ok = b.set_price(
                         body.at("barcode").get<std::string>(),
                         core::Money::from_minor(body.at("price_minor").get<int64_t>()));
                     if (!ok) { reply_error(res, 404, "unknown barcode"); return; }
                     reply_json(res, json{ { "ok", true } });
                 }));

        svr.Post("/api/intake",
                 guarded([](core::LocalBackend& b, const Request& req, Response& res) {
                     json body = json::parse(req.body);
                     std::optional<core::Money> cost;
                     if (body.contains("cost_minor") && !body["cost_minor"].is_null())
                         cost = core::Money::from_minor(
                             body["cost_minor"].get<int64_t>());
                     auto p = b.intake(body.at("barcode").get<std::string>(),
                                       body.at("quantity").get<int64_t>(),
                                       body.value("note", ""), cost,
                                       body.value("supplier", ""));
                     if (!p) { reply_error(res, 404, "unknown barcode"); return; }
                     reply_json(res, product_to_json(*p));
                 }));

        // Autocomplete sources.
        svr.Get("/api/brands",
                guarded([](core::LocalBackend& b, const Request&, Response& res) {
                    reply_json(res, brands_to_json(b.list_brands()));
                }));
        svr.Get("/api/categories",
                guarded([](core::LocalBackend& b, const Request&, Response& res) {
                    reply_json(res, categories_to_json(b.list_categories()));
                }));
        svr.Get("/api/suppliers",
                guarded([](core::LocalBackend& b, const Request&, Response& res) {
                    reply_json(res, suppliers_to_json(b.list_suppliers()));
                }));

        svr.Post("/api/adjust",
                 guarded([](core::LocalBackend& b, const Request& req, Response& res) {
                     json body = json::parse(req.body);
                     auto p = b.adjust(body.at("barcode").get<std::string>(),
                                       body.at("delta").get<int64_t>(),
                                       body.value("note", ""));
                     if (!p) { reply_error(res, 404, "unknown barcode"); return; }
                     reply_json(res, product_to_json(*p));
                 }));

        svr.Post("/api/sales",
                 guarded([](core::LocalBackend& b, const Request& req, Response& res) {
                     auto request = sale_request_from_json(json::parse(req.body));
                     reply_json(res, receipt_to_json(b.record_sale(request)));
                 }));

        svr.Get("/api/stock",
                guarded([](core::LocalBackend& b, const Request& req, Response& res) {
                    bool negative = req.get_param_value("negative") == "1";
                    json out = json::array();
                    for (const auto& p : b.stock_report(negative))
                        out.push_back(product_to_json(p));
                    reply_json(res, out);
                }));

        svr.Get("/api/reports/day",
                guarded([](core::LocalBackend& b, const Request& req, Response& res) {
                    reply_json(res, report_to_json(
                        b.report(req.get_param_value("date"))));
                }));
    }
};

ApiServer::ApiServer(core::db::Connection& conn, std::string server_name)
    : impl_(std::make_unique<Impl>(conn, std::move(server_name)))
{
}

ApiServer::~ApiServer() = default;

bool ApiServer::listen(const std::string& host, int port)
{
    return impl_->svr.listen(host, port);
}

int ApiServer::bind_any(const std::string& host)
{
    impl_->bound_port = impl_->svr.bind_to_any_port(host);
    return impl_->bound_port;
}

void ApiServer::listen_after_bind()
{
    impl_->svr.listen_after_bind();
}

void ApiServer::wait_ready()
{
    impl_->svr.wait_until_ready();
}

void ApiServer::stop()
{
    impl_->svr.stop();
}

} // namespace net
