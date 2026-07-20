// ============================================================================
// scanersito CLI — terminal interface for the micro-market.
//
// Usage:
//   scanersito [--db <path>] [--keyboard] [--pid <hex>] <command> [args]
//
// Commands:
//   sell                    interactive sale: scan items, see total, complete
//   intake                  goods received: scan items, stock goes up
//   product [add|list|find] catalog management
//   price set <bc> <price>  change a product's price (history is kept)
//   stock [--negative]      stock report / negative-stock audit
//   report today            today's completed sales, totals by payment
//   listen [--pid <hex>]    raw scan monitor (hex dump + decoded info)
//   parse <code>            offline EAN/UPC parse, no hardware
// ============================================================================

#include "commands.hpp"

#include "core/backend_local.hpp"
#include "core/db/backup.hpp"
#include "net/api_server.hpp"
#include "net/remote_backend.hpp"
#include "core/barcode.hpp"
#include "core/db/database.hpp"
#include "core/db/migrator.hpp"
#include "core/repos/config_repository.hpp"
#include "core/repos/device_repository.hpp"
#include "scanner/usb_scanner.hpp"

#include "os/console.hpp"
#include "os/paths.hpp"

#include "core/version.hpp"

#include <cctype>
#include <chrono>
#include <iostream>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

void print_usage()
{
    std::printf(
        "scanersito — micro-market barcode inventory & point-of-sale\n"
        "\n"
        "Usage: scanersito [--db <path>] [--keyboard] [--pid <hex>] <command>\n"
        "\n"
        "  sell                     interactive sale (scan, running total, done/cancel)\n"
        "  intake                   register received stock by scanning\n"
        "  product [add|list|find <text>]\n"
        "  price set <barcode> <price>\n"
        "  stock [--negative]\n"
        "  report [today|YYYY-MM-DD]\n"
        "  listen                   raw scanner monitor\n"
        "  parse <code>             offline EAN/UPC parse\n"
        "\n"
        "Spreadsheet (LibreOffice / Excel):\n"
        "  export [file.csv]        write the catalog to a CSV to edit\n"
        "  import [file.csv] [--preview]   apply an edited CSV (prices, new rows,\n"
        "                           'ingreso'); --preview shows the plan, writes nothing\n"
        "  wedge                    type scans into the focused app (for a spreadsheet)\n"
        "  suppliers                list registered suppliers (for reordering)\n"
        "\n"
        "Client-server:\n"
        "  serve [--port <n>]       run the LAN server on this PC (default 7350)\n"
        "  connect <url> [--name <device>] [--role sale_point|register|admin]\n"
        "                           register this device with a server; afterwards\n"
        "                           every command runs against it\n"
        "\n"
        "  --keyboard               don't open the USB scanner; type barcodes\n"
        "  --local                  ignore the configured server, use the local DB\n");
}

// This CLI instance's identity in the devices table. Created on first run —
// interactively when a human is at the terminal, silent defaults when piped.
int64_t ensure_device(core::db::Connection& conn)
{
    core::ConfigRepository cfg(conn);
    core::DeviceRepository devices(conn);

    if (auto name = cfg.get("device_name")) {
        if (auto d = devices.find_by_name(*name))
            return d->id;
    }

    std::string name = "caja-1";
    auto        role = core::Device::Role::SalePoint;

    if (cli::stdin_is_tty()) {
        std::printf("First run — registering this terminal.\n"
                    "Device name [caja-1]: ");
        std::fflush(stdout);
        std::string line;
        if (std::getline(std::cin, line) && !line.empty())
            name = line;
        std::printf("Role: 1) sale_point  2) register  [1]: ");
        std::fflush(stdout);
        if (std::getline(std::cin, line) && line == "2")
            role = core::Device::Role::Register;
    }

    core::db::Transaction tx(conn);
    int64_t id = devices.create(name, role);
    cfg.set("device_name", name);
    tx.commit();
    std::printf("[*] Registered this terminal as device '%s'.\n", name.c_str());
    return id;
}

// Pretty-print one USB transfer's payload: hex + ASCII, 16 bytes per row.
void dump_bytes(const uint8_t* data, int len)
{
    for (int row = 0; row < len; row += 16) {
        std::printf("    ");
        int n = (len - row < 16) ? (len - row) : 16;
        for (int i = 0; i < 16; ++i) {
            if (i < n) std::printf("%02X ", data[row + i]);
            else       std::printf("   ");
        }
        std::printf(" |");
        for (int i = 0; i < n; ++i) {
            uint8_t c = data[row + i];
            std::putchar(std::isprint(c) ? c : '.');
        }
        std::printf("|\n");
    }
}

int cmd_listen(uint16_t pid)
{
    scanner::UsbScanner dev(/*verbose=*/true);
    std::string         error;
    if (!dev.open(pid, error)) {
        std::fprintf(stderr, "[x] %s\n", error.c_str());
        return 1;
    }

    std::printf("[*] Waiting for scans (Ctrl+C to quit). Pull the trigger!\n\n");

    while (true) {
        std::vector<uint8_t> packet;
        scanner::ReadStatus st = dev.read_packet(packet, 5000, error);

        if (st == scanner::ReadStatus::Ok) {
            std::printf("[<] %zu byte(s):\n", packet.size());
            dump_bytes(packet.data(), static_cast<int>(packet.size()));
            barcode::parse_and_print(packet.data(), static_cast<int>(packet.size()));
        } else if (st == scanner::ReadStatus::Timeout) {
            std::printf("."); // heartbeat
            std::fflush(stdout);
        } else {
            std::fprintf(stderr, "\n[x] %s Exiting.\n", error.c_str());
            return 1;
        }
    }
}

} // namespace

int main(int argc, char** argv)
{
    cli::setup_console(); // UTF-8 output (the parser prints ✓/✗ marks)

    // Global options first, then the command and its arguments.
    std::string db_path; // empty = resolve the per-user default below
    bool        keyboard = false;
    bool        local    = false;
    uint16_t    pid      = scanner::UsbScanner::DEFAULT_PID;

    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--db" && i + 1 < argc)       db_path  = argv[++i];
        else if (a == "--keyboard")            keyboard = true;
        else if (a == "--local")               local    = true;
        else if (a == "--pid" && i + 1 < argc) {
            pid = static_cast<uint16_t>(std::strtoul(argv[++i], nullptr, 16));
            if (pid == 0) {
                std::fprintf(stderr, "[x] Bad --pid (expected hex, e.g. 1300)\n");
                return 1;
            }
        }
        else args.push_back(std::move(a));
    }

    if (args.empty()) {
        print_usage();
        return 1;
    }
    std::string command = args[0];
    args.erase(args.begin());

    if (command == "--version" || command == "version") {
        std::printf("scanersito %s\n", core::kVersion);
        return 0;
    }

    if (db_path.empty())
        db_path = cli::default_db_path();

    // Hardware/offline commands that don't need the database:
    if (command == "parse") {
        if (args.empty()) {
            std::fprintf(stderr, "[x] parse: missing <code>\n");
            return 1;
        }
        barcode::parse_and_print_code(args[0]);
        return 0;
    }
    if (command == "listen")
        return cmd_listen(pid);
    if (command == "wedge")
        return cli::cmd_wedge(pid); // scanner -> keystrokes into the focused app

    try {
        auto conn = core::db::open_sqlite(db_path);
        core::db::migrate(*conn);

        if (command == "serve") {
            int         port = 7350;
            std::string backup_override;
            for (size_t i = 0; i + 1 < args.size(); ++i) {
                if (args[i] == "--port")
                    port = std::atoi(args[i + 1].c_str());
                if (args[i] == "--backup-dir")
                    backup_override = args[i + 1];
            }

            core::ConfigRepository cfg(*conn);
            std::string name = cfg.get("device_name").value_or("scanersito-server");

            // Automatic snapshots: one now, then every 6 h. Default lives
            // next to the DB; --backup-dir points them at OTHER media (on a
            // Raspberry Pi: a USB stick — never the same SD card that holds
            // the database).
            if (db_path != ":memory:") {
                std::string backup_dir = !backup_override.empty()
                    ? backup_override
                    : (std::filesystem::path(db_path).parent_path() / "backups").string();
                try {
                    std::string made = core::db::backup_now(db_path, backup_dir);
                    std::printf("[*] Backup: %s\n", made.c_str());
                } catch (const std::exception& e) {
                    std::fprintf(stderr, "[!] Backup failed: %s\n", e.what());
                }
                std::thread([db_path, backup_dir] {
                    for (;;) {
                        std::this_thread::sleep_for(std::chrono::hours(6));
                        try { core::db::backup_now(db_path, backup_dir); }
                        catch (...) {} // next cycle retries; serving continues
                    }
                }).detach();
            }

            std::printf("[*] scanersito server '%s'\n"
                        "[*] Database: %s\n"
                        "[*] Listening on port %d — clients connect with:\n"
                        "      scanersito connect http://<this-pc-ip>:%d --name <device> --role sale_point\n"
                        "    Ctrl+C to stop.\n",
                        name.c_str(), db_path.c_str(), port, port);

            net::ApiServer server(*conn, name);
            if (!server.listen("0.0.0.0", port)) {
                std::fprintf(stderr, "[x] Could not listen on port %d (already in use?)\n", port);
                return 1;
            }
            return 0;
        }

        core::ConfigRepository config(*conn);

        if (command == "connect") {
            if (args.empty()) {
                std::fprintf(stderr,
                             "[x] Usage: scanersito connect <url> [--name <device>] "
                             "[--role sale_point|register|admin]\n");
                return 1;
            }
            std::string url  = args[0];
            std::string name = config.get("device_name").value_or("caja-1");
            std::string role = "sale_point";
            for (size_t i = 1; i + 1 < args.size(); ++i) {
                if (args[i] == "--name") name = args[i + 1];
                if (args[i] == "--role") role = args[i + 1];
            }

            auto creds = net::RemoteBackend::register_device(url, name, role);
            if (!creds) {
                std::fprintf(stderr,
                             "[x] Device name '%s' is already registered on that "
                             "server. Pick another: connect %s --name <other>\n",
                             name.c_str(), url.c_str());
                return 1;
            }

            core::db::Transaction tx(*conn);
            config.set("server_url", url);
            config.set("server_token", creds->token);
            config.set("device_name", name);
            tx.commit();

            net::RemoteBackend backend(url, creds->token);
            auto info = backend.info();
            std::printf("[*] Connected to '%s' at %s as device '%s' (%s).\n"
                        "[*] All commands now run against the server. Use --local "
                        "to force the local database.\n",
                        info.name.c_str(), url.c_str(), name.c_str(), role.c_str());
            return 0;
        }

        // Remote when connected (and not overridden), local otherwise.
        std::unique_ptr<core::Backend> backend;
        auto server_url = config.get("server_url");
        if (server_url && !local) {
            backend = std::make_unique<net::RemoteBackend>(
                *server_url, config.get("server_token").value_or(""));
        } else {
            int64_t device_id = ensure_device(*conn);
            backend = std::make_unique<core::LocalBackend>(*conn, device_id);
        }

        cli::App app{*backend, keyboard, pid};

        if (command == "sell")    return cli::cmd_sell(app);
        if (command == "intake")  return cli::cmd_intake(app);
        if (command == "product") return cli::cmd_product(app, args);
        if (command == "price")   return cli::cmd_price(app, args);
        if (command == "stock")   return cli::cmd_stock(app, args);
        if (command == "report")  return cli::cmd_report(app, args);
        if (command == "export")  return cli::cmd_export(app, args);
        if (command == "import")  return cli::cmd_import(app, args);
        if (command == "suppliers") return cli::cmd_suppliers(app, args);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "[x] %s\n", e.what());
        return 1;
    }

    print_usage();
    return 1;
}
