// The HTTP API, exercised over real sockets: in-process ApiServer on an
// ephemeral port + httplib client. What curl would see, a test sees.
#include "harness.hpp"

#include "core/db/database.hpp"
#include "core/db/migrator.hpp"
#include "net/api_server.hpp"

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <memory>
#include <thread>

using json = nlohmann::json;

namespace {

// One live server per test: migrated :memory: DB, listening on 127.0.0.1.
struct LiveServer {
    std::unique_ptr<core::db::Connection> conn;
    std::unique_ptr<net::ApiServer>       server;
    std::thread                           thread;
    int                                   port = 0;

    LiveServer()
    {
        conn = core::db::open_sqlite(":memory:");
        core::db::migrate(*conn);
        server = std::make_unique<net::ApiServer>(*conn, "test-server");
        port   = server->bind_any("127.0.0.1");
        thread = std::thread([this] { server->listen_after_bind(); });
        server->wait_ready();
    }

    ~LiveServer()
    {
        server->stop();
        thread.join();
    }

    httplib::Client client() { return httplib::Client("127.0.0.1", port); }

    // Registers a device and returns its token.
    std::string register_device(const char* name = "caja-test")
    {
        auto c   = client();
        auto res = c.Post("/api/devices/register",
                          json{{"name", name}, {"role", "sale_point"}}.dump(),
                          "application/json");
        return json::parse(res->body)["token"];
    }
};

httplib::Headers auth(const std::string& token)
{
    return { { "X-Device-Token", token } };
}

} // namespace

TEST(api_info_needs_no_auth)
{
    LiveServer s;
    auto res = s.client().Get("/api/info");
    CHECK(res && res->status == 200);
    auto body = json::parse(res->body);
    CHECK_EQ(body["currency"].get<std::string>(), std::string("PEN"));
}

TEST(api_register_issues_token_and_rejects_duplicates)
{
    LiveServer s;
    auto c = s.client();

    auto res = c.Post("/api/devices/register",
                      json{{"name", "caja-2"}, {"role", "sale_point"}}.dump(),
                      "application/json");
    CHECK(res && res->status == 200);
    auto body = json::parse(res->body);
    CHECK(body["token"].get<std::string>().size() >= 32);
    CHECK_EQ(body["device_uuid"].get<std::string>().size(), static_cast<size_t>(36));

    auto dup = c.Post("/api/devices/register",
                      json{{"name", "caja-2"}, {"role", "sale_point"}}.dump(),
                      "application/json");
    CHECK(dup && dup->status == 409); // name taken
}

TEST(api_requests_without_valid_token_get_401)
{
    LiveServer s;
    auto c = s.client();

    auto none = c.Get("/api/products/by-barcode/123");
    CHECK(none && none->status == 401);

    auto bad = c.Get("/api/products/by-barcode/123", auth("wrong-token"));
    CHECK(bad && bad->status == 401);
}

TEST(api_product_register_lookup_and_404)
{
    LiveServer s;
    auto token = s.register_device();
    auto c     = s.client();

    auto created = c.Post("/api/products",
                          json{{"name", "Coca-Cola"}, {"brand", "Coca-Cola"},
                               {"size_value", 350}, {"size_unit", "ml"},
                               {"barcode", "7750049013952"},
                               {"price_minor", 350}}.dump(),
                          "application/json");
    // httplib Post with headers: need overload — adjusted below in real calls.
    CHECK(created && created->status == 401); // no token on purpose

    auto created2 = c.Post("/api/products", auth(token),
                           json{{"name", "Coca-Cola"}, {"brand", "Coca-Cola"},
                                {"size_value", 350}, {"size_unit", "ml"},
                                {"barcode", "7750049013952"},
                                {"price_minor", 350}}.dump(),
                           "application/json");
    CHECK(created2 && created2->status == 200);

    auto found = c.Get("/api/products/by-barcode/7750049013952", auth(token));
    CHECK(found && found->status == 200);
    auto p = json::parse(found->body);
    CHECK_EQ(p["name"].get<std::string>(), std::string("Coca-Cola"));
    CHECK_EQ(p["current_price_minor"].get<int64_t>(), 350);

    auto missing = c.Get("/api/products/by-barcode/000", auth(token));
    CHECK(missing && missing->status == 404);
}

TEST(api_full_sale_flow_over_http)
{
    LiveServer s;
    auto token = s.register_device();
    auto c     = s.client();

    c.Post("/api/products", auth(token),
           json{{"name", "Coca-Cola"}, {"brand", ""}, {"size_value", 350},
                {"size_unit", "ml"}, {"barcode", "7750049013952"},
                {"price_minor", 350}}.dump(),
           "application/json");

    auto intake = c.Post("/api/intake", auth(token),
                         json{{"barcode", "7750049013952"}, {"quantity", 5},
                              {"note", "delivery"}}.dump(),
                         "application/json");
    CHECK(intake && intake->status == 200);
    CHECK_EQ(json::parse(intake->body)["stock_cached"].get<int64_t>(), 5);

    auto sale = c.Post("/api/sales", auth(token),
                       json{{"payment_code", "yape"},
                            {"items", json::array({
                                json{{"product_id", 1},
                                     {"product_name", "Coca-Cola"},
                                     {"quantity", 2},
                                     {"unit_price_minor", 350}} })}}.dump(),
                       "application/json");
    CHECK(sale && sale->status == 200);
    auto receipt = json::parse(sale->body);
    CHECK_EQ(receipt["total_minor"].get<int64_t>(), 700);
    CHECK_EQ(receipt["items"].size(), static_cast<size_t>(1));

    auto stock = c.Get("/api/products/by-barcode/7750049013952", auth(token));
    CHECK_EQ(json::parse(stock->body)["stock_cached"].get<int64_t>(), 3);

    auto report = c.Get("/api/reports/today", auth(token));
    CHECK(report && report->status == 200);
    auto r = json::parse(report->body);
    CHECK_EQ(r["grand_total_minor"].get<int64_t>(), 700);

    auto bad = c.Post("/api/sales", auth(token),
                      json{{"payment_code", "bitcoin"},
                           {"items", json::array()}}.dump(),
                      "application/json");
    CHECK(bad && bad->status == 400);
}
