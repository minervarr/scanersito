// CLI commands. Each returns a process exit code.
#pragma once

#include "core/db/database.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace cli {

// Everything a command needs: an open, migrated database and this device.
struct App {
    core::db::Connection& conn;
    int64_t               device_id;
    bool                  keyboard_only; // --keyboard: don't open the scanner
    uint16_t              scanner_pid;
};

int cmd_sell(App& app);
int cmd_intake(App& app);
int cmd_product(App& app, const std::vector<std::string>& args);
int cmd_price(App& app, const std::vector<std::string>& args);
int cmd_stock(App& app, const std::vector<std::string>& args);
int cmd_report(App& app, const std::vector<std::string>& args);

} // namespace cli
