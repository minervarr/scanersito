// CLI commands. Each returns a process exit code.
#pragma once

#include "core/backend.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace cli {

// Everything a command needs. Commands never see the database or the
// network — only the Backend seam (local or remote, they can't tell).
struct App {
    core::Backend& backend;
    bool           keyboard_only; // --keyboard: don't open the scanner
    uint16_t       scanner_pid;
};

int cmd_sell(App& app);
int cmd_intake(App& app);
int cmd_product(App& app, const std::vector<std::string>& args);
int cmd_price(App& app, const std::vector<std::string>& args);
int cmd_stock(App& app, const std::vector<std::string>& args);
int cmd_report(App& app, const std::vector<std::string>& args);
int cmd_export(App& app, const std::vector<std::string>& args);
int cmd_import(App& app, const std::vector<std::string>& args);
int cmd_suppliers(App& app, const std::vector<std::string>& args);

// Keyboard-wedge bridge: opens the scanner (raw USB, like the app) and TYPES
// each decoded barcode + Enter into whatever window has focus — so the same
// OPOS-mode scanner can feed a spreadsheet. Does not touch the database.
int cmd_wedge(uint16_t pid);

} // namespace cli
