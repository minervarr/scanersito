// ============================================================================
// api_server.hpp — the scanersito LAN server.
//
// Hosts the HTTP+JSON API over the server's database. Auth: every route
// except /api/info and /api/devices/register requires a valid X-Device-Token
// header; the token resolves to a device, and everything that device does is
// attributed to it (sales, movements).
//
// Concurrency: requests are serialized with one mutex. A micro-market's
// load is a handful of devices; correctness beats parallelism here.
// ============================================================================
#pragma once

#include "core/db/database.hpp"

#include <memory>
#include <string>

namespace net {

class ApiServer {
public:
    // `conn` is the server's open, migrated database (kept borrowed).
    ApiServer(core::db::Connection& conn, std::string server_name);
    ~ApiServer();

    ApiServer(const ApiServer&)            = delete;
    ApiServer& operator=(const ApiServer&) = delete;

    // Production: bind and serve (blocking) until stop().
    bool listen(const std::string& host, int port);

    // Tests: bind to an OS-assigned port (returned), then serve on a thread
    // with listen_after_bind(); wait_ready() blocks until requests can land.
    int  bind_any(const std::string& host);
    void listen_after_bind();
    void wait_ready();

    void stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace net
