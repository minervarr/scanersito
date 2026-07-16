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
#include "net/api_server.hpp"
#include "core/barcode.hpp"
#include "core/db/database.hpp"
#include "core/db/migrator.hpp"
#include "core/repos/config_repository.hpp"
#include "core/repos/device_repository.hpp"
#include "scanner/usb_scanner.hpp"

#include <windows.h> // SetConsoleOutputCP

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string>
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
        "  report today\n"
        "  listen                   raw scanner monitor\n"
        "  parse <code>             offline EAN/UPC parse\n"
        "\n"
        "  --keyboard               don't open the USB scanner; type barcodes\n");
}

// This CLI instance's identity in the devices table. Created on first run.
int64_t ensure_device(core::db::Connection& conn)
{
    core::ConfigRepository cfg(conn);
    core::DeviceRepository devices(conn);

    if (auto name = cfg.get("device_name")) {
        if (auto d = devices.find_by_name(*name))
            return d->id;
    }

    core::db::Transaction tx(conn);
    int64_t id = devices.create("caja-1", core::Device::Role::SalePoint);
    cfg.set("device_name", "caja-1");
    tx.commit();
    std::printf("[*] Registered this terminal as device 'caja-1' (sale point).\n");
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
    SetConsoleOutputCP(CP_UTF8); // the parser prints UTF-8 ✓/✗ marks

    // Global options first, then the command and its arguments.
    std::string db_path  = "scanersito.db";
    bool        keyboard = false;
    uint16_t    pid      = scanner::UsbScanner::DEFAULT_PID;

    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--db" && i + 1 < argc)       db_path  = argv[++i];
        else if (a == "--keyboard")            keyboard = true;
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

    try {
        auto conn = core::db::open_sqlite(db_path);
        core::db::migrate(*conn);

        if (command == "serve") {
            int port = 7350;
            for (size_t i = 0; i + 1 < args.size(); ++i)
                if (args[i] == "--port")
                    port = std::atoi(args[i + 1].c_str());

            core::ConfigRepository cfg(*conn);
            std::string name = cfg.get("device_name").value_or("scanersito-server");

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

        int64_t device_id = ensure_device(*conn);

        core::LocalBackend backend(*conn, device_id);
        cli::App app{backend, keyboard, pid};

        if (command == "sell")    return cli::cmd_sell(app);
        if (command == "intake")  return cli::cmd_intake(app);
        if (command == "product") return cli::cmd_product(app, args);
        if (command == "price")   return cli::cmd_price(app, args);
        if (command == "stock")   return cli::cmd_stock(app, args);
        if (command == "report")  return cli::cmd_report(app, args);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "[x] %s\n", e.what());
        return 1;
    }

    print_usage();
    return 1;
}
