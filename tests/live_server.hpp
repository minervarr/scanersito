// Test fixture: a real ApiServer on 127.0.0.1:<ephemeral>, backed by a
// migrated in-memory database, serving on its own thread for one test.
#pragma once

#include "core/db/database.hpp"
#include "core/db/migrator.hpp"
#include "net/api_server.hpp"

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <memory>
#include <string>
#include <thread>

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

    std::string url() const { return "http://127.0.0.1:" + std::to_string(port); }

    httplib::Client client() { return httplib::Client("127.0.0.1", port); }

    // Registers a device and returns its token.
    std::string register_device(const char* name = "caja-test")
    {
        auto c   = client();
        auto res = c.Post("/api/devices/register",
                          nlohmann::json{{"name", name}, {"role", "sale_point"}}.dump(),
                          "application/json");
        return nlohmann::json::parse(res->body)["token"];
    }
};
