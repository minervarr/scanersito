// ============================================================================
// scanersito CLI — terminal interface.
//
// Commands (this grows as the inventory/sales core lands):
//   scanersito listen [--pid <hex>]   raw scan monitor: hex dump + decoded
//                                     barcode info for every packet
//   scanersito parse <code>           offline EAN/UPC parse, no hardware
// ============================================================================

#include "core/barcode.hpp"
#include "scanner/usb_scanner.hpp"

#include <windows.h> // SetConsoleCtrlHandler, SetConsoleOutputCP

#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

std::atomic<bool> g_stop{false};

// Runs on a separate thread when the user presses Ctrl+C: raise a flag, let
// the read loop notice it and unwind normally so USB cleanup happens.
BOOL WINAPI ctrl_handler(DWORD type)
{
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        g_stop = true;
        std::printf("\n[!] Ctrl+C received, shutting down...\n");
        return TRUE;
    }
    return FALSE;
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
    SetConsoleCtrlHandler(ctrl_handler, TRUE);

    scanner::UsbScanner dev(/*verbose=*/true);
    std::string         error;
    if (!dev.open(pid, error)) {
        std::fprintf(stderr, "[x] %s\n", error.c_str());
        return 1;
    }

    std::printf("[*] Waiting for scans (Ctrl+C to quit). Pull the trigger!\n\n");

    while (!g_stop) {
        std::vector<uint8_t> packet;
        // 5 s timeout so Ctrl+C stays responsive between packets.
        scanner::ReadStatus st = dev.read_packet(packet, 5000, error);

        if (st == scanner::ReadStatus::Ok) {
            std::printf("[<] %zu byte(s):\n", packet.size());
            dump_bytes(packet.data(), static_cast<int>(packet.size()));
            barcode::parse_and_print(packet.data(), static_cast<int>(packet.size()));
        } else if (st == scanner::ReadStatus::Timeout) {
            std::printf("."); // heartbeat so the user can tell we're alive
            std::fflush(stdout);
        } else {
            std::fprintf(stderr, "\n[x] %s Exiting.\n", error.c_str());
            return 1;
        }
    }

    std::printf("[*] Cleaning up.\n");
    return 0;
}

void print_usage()
{
    std::printf(
        "scanersito — micro-market barcode inventory & point-of-sale\n"
        "\n"
        "Usage:\n"
        "  scanersito listen [--pid <hex>]   raw scan monitor (default PID 1300)\n"
        "  scanersito parse <code>           offline EAN/UPC parse\n");
}

} // namespace

int main(int argc, char** argv)
{
    SetConsoleOutputCP(CP_UTF8); // the parser prints UTF-8 ✓/✗ marks

    std::vector<std::string> args(argv + 1, argv + argc);
    if (args.empty()) {
        print_usage();
        return 1;
    }

    if (args[0] == "parse") {
        if (args.size() < 2) {
            std::fprintf(stderr, "[x] parse: missing <code>\n");
            return 1;
        }
        barcode::parse_and_print_code(args[1]);
        return 0;
    }

    if (args[0] == "listen") {
        uint16_t pid = scanner::UsbScanner::DEFAULT_PID;
        for (size_t i = 1; i < args.size(); ++i) {
            if (args[i] == "--pid" && i + 1 < args.size()) {
                pid = static_cast<uint16_t>(std::strtoul(args[++i].c_str(), nullptr, 16));
                if (pid == 0) {
                    std::fprintf(stderr, "[x] Bad --pid '%s' (expected hex, e.g. 1300)\n",
                                 args[i].c_str());
                    return 1;
                }
            }
        }
        return cmd_listen(pid);
    }

    print_usage();
    return 1;
}
