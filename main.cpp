// ============================================================================
// scanner_raw — minimal raw-USB reader for a Zebra LS2208 barcode scanner
//
// The scanner is configured in "IBM Hand-held USB with Full Disable" (OPOS)
// mode, and its USB interface has been rebound to the libusbK driver with
// Zadig. That means Windows no longer treats it as a HID device — instead we
// can talk to it directly with libusb-1.0 (which knows how to drive the
// libusbK kernel driver).
//
// What this program does:
//   1. Initialise libusb.
//   2. Enumerate USB devices, list every Zebra (VID 0x05E0) device, and open
//      the one matching our PID (default 0x1300, overridable via argv[1]).
//   3. Print the endpoint layout so you can see which endpoint is IN/OUT.
//   4. Claim the interface and send a best-effort "scanner enable" command
//      (required in Full Disable mode — the scanner boots disabled and stays
//      silent until the host enables it).
//   5. Loop forever doing interrupt reads on the IN endpoint and dumping
//      whatever arrives as hex + ASCII. Ctrl+C exits cleanly.
//
// No barcode decoding, no protocol parsing — just raw bytes off the wire.
// ============================================================================

#include <libusb.h>

#include <windows.h> // SetConsoleCtrlHandler (clean Ctrl+C shutdown)

#include "barcode.hpp" // offline EAN/UPC parser (symbology, GS1 country, check digit)

#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// ---------------------------------------------------------------------------
// Device identity. VID 0x05E0 = Zebra/Symbol Technologies.
// PID 0x1300 = "IBM Hand-held USB" device class (confirmed in Zadig).
// You can override the PID at runtime:  scanner_raw.exe 1300
// ---------------------------------------------------------------------------
static constexpr uint16_t ZEBRA_VID   = 0x05E0;
static constexpr uint16_t DEFAULT_PID = 0x1300;

// Set by the Ctrl+C handler; the read loop polls it between transfers.
static std::atomic<bool> g_stop{false};

// Windows console control handler. Runs on a separate thread when the user
// presses Ctrl+C. We just raise a flag; the read loop notices it the next
// time a transfer completes or times out, then main() cleans up properly
// (release interface, close handle, exit libusb).
static BOOL WINAPI ctrl_handler(DWORD type)
{
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        g_stop = true;
        std::printf("\n[!] Ctrl+C received, shutting down...\n");
        return TRUE; // we handled it — don't let Windows kill us abruptly
    }
    return FALSE;
}

// Pretty-print one USB transfer's payload: a hex line and an ASCII line
// (non-printable bytes shown as '.'). 16 bytes per row.
static void dump_bytes(const uint8_t* data, int len)
{
    for (int row = 0; row < len; row += 16) {
        std::printf("    ");
        int n = (len - row < 16) ? (len - row) : 16;
        for (int i = 0; i < 16; ++i) {
            if (i < n) std::printf("%02X ", data[row + i]);
            else       std::printf("   "); // pad so the ASCII column lines up
        }
        std::printf(" |");
        for (int i = 0; i < n; ++i) {
            uint8_t c = data[row + i];
            std::putchar(std::isprint(c) ? c : '.');
        }
        std::printf("|\n");
    }
}

// Human-readable name for the two bits of bmAttributes that encode the
// endpoint's transfer type.
static const char* transfer_type_name(uint8_t bmAttributes)
{
    switch (bmAttributes & 0x03) {
        case LIBUSB_ENDPOINT_TRANSFER_TYPE_CONTROL:     return "control";
        case LIBUSB_ENDPOINT_TRANSFER_TYPE_ISOCHRONOUS: return "isochronous";
        case LIBUSB_ENDPOINT_TRANSFER_TYPE_BULK:        return "bulk";
        case LIBUSB_ENDPOINT_TRANSFER_TYPE_INTERRUPT:   return "interrupt";
    }
    return "?";
}

int main(int argc, char** argv)
{
    // The parser prints UTF-8 (the ✓/✗ marks); make the console decode it.
    SetConsoleOutputCP(CP_UTF8);

    // Offline test mode: parse a barcode string from the command line and
    // exit — lets you exercise the parser without touching the hardware.
    //   scanner_raw.exe --parse 7750049013952
    if (argc > 2 && std::strcmp(argv[1], "--parse") == 0) {
        barcode::parse_and_print_code(argv[2]);
        return 0;
    }

    // Optional PID override from the command line, given as hex (e.g. "1300").
    uint16_t pid = DEFAULT_PID;
    if (argc > 1) {
        pid = static_cast<uint16_t>(std::strtoul(argv[1], nullptr, 16));
        if (pid == 0) {
            std::fprintf(stderr, "[x] Bad PID argument '%s' (expected hex, e.g. 1300)\n", argv[1]);
            return 1;
        }
    }

    SetConsoleCtrlHandler(ctrl_handler, TRUE);

    // -----------------------------------------------------------------------
    // 1) Initialise libusb. This creates a "context" — libusb's per-program
    //    state (device list cache, event handling, etc.). Passing nullptr
    //    uses the implicit default context, which is fine for a single-
    //    threaded tool like this.
    // -----------------------------------------------------------------------
    int rc = libusb_init(nullptr);
    if (rc != LIBUSB_SUCCESS) {
        std::fprintf(stderr, "[x] libusb_init failed: %s\n", libusb_strerror(rc));
        return 1;
    }

    // -----------------------------------------------------------------------
    // 2) Enumerate devices. libusb_get_device_list returns a snapshot of
    //    every USB device on the system as an array of libusb_device*.
    //    These are just references — nothing is opened yet. We read each
    //    one's device descriptor (VID/PID etc.; cached by the OS, so this
    //    doesn't touch the hardware) and look for our scanner.
    // -----------------------------------------------------------------------
    libusb_device** list = nullptr;
    ssize_t count = libusb_get_device_list(nullptr, &list);
    if (count < 0) {
        std::fprintf(stderr, "[x] libusb_get_device_list failed: %s\n",
                     libusb_strerror(static_cast<int>(count)));
        libusb_exit(nullptr);
        return 1;
    }

    libusb_device* scanner = nullptr;
    std::printf("[*] Scanning %lld USB devices for Zebra (VID %04X) ...\n",
                static_cast<long long>(count), ZEBRA_VID);

    for (ssize_t i = 0; i < count; ++i) {
        libusb_device_descriptor desc{};
        rc = libusb_get_device_descriptor(list[i], &desc);
        if (rc != LIBUSB_SUCCESS)
            continue; // can't even read the descriptor — skip it

        if (desc.idVendor != ZEBRA_VID)
            continue;

        // Show every Zebra device so the user can see what's attached even
        // if the PID doesn't match what we're looking for.
        std::printf("    found %04X:%04X (bus %u, address %u)%s\n",
                    desc.idVendor, desc.idProduct,
                    libusb_get_bus_number(list[i]),
                    libusb_get_device_address(list[i]),
                    desc.idProduct == pid ? "  <-- target" : "");

        if (desc.idProduct == pid && scanner == nullptr)
            scanner = list[i];
    }

    if (scanner == nullptr) {
        std::fprintf(stderr,
            "[x] No device %04X:%04X found.\n"
            "    - Is the scanner plugged in?\n"
            "    - Is it configured for 'IBM Hand-held USB' mode?\n"
            "    - Does the PID in Zadig/Device Manager match? (override: scanner_raw.exe <hex-pid>)\n",
            ZEBRA_VID, pid);
        libusb_free_device_list(list, 1);
        libusb_exit(nullptr);
        return 1;
    }

    // -----------------------------------------------------------------------
    // 3) Open the device. This is the first call that actually acquires an
    //    OS handle. On Windows this only works because the libusbK driver is
    //    bound to the device — with the stock HID driver, libusb_open would
    //    fail with NOT_SUPPORTED / ACCESS.
    // -----------------------------------------------------------------------
    libusb_device_handle* handle = nullptr;
    rc = libusb_open(scanner, &handle);
    if (rc != LIBUSB_SUCCESS) {
        std::fprintf(stderr,
            "[x] libusb_open failed: %s\n"
            "    Typical causes on Windows:\n"
            "    - libusbK driver not (or no longer) bound to the device — re-check in Zadig\n"
            "    - another program already has the device open\n",
            libusb_strerror(rc));
        libusb_free_device_list(list, 1);
        libusb_exit(nullptr);
        return 1;
    }

    // -----------------------------------------------------------------------
    // 4) Inspect the active configuration and print every endpoint.
    //    A USB device exposes: configuration -> interfaces -> alternate
    //    settings -> endpoints. The LS2208 in IBM Hand-held mode has one
    //    interface with interrupt endpoints. Endpoint address bit 7 encodes
    //    direction (1 = IN, device->host); bmAttributes bits 0-1 encode the
    //    transfer type. We record the interrupt IN endpoint (scan data) and
    //    the interrupt OUT endpoint if there is one (host->device commands).
    // -----------------------------------------------------------------------
    libusb_config_descriptor* config = nullptr;
    rc = libusb_get_active_config_descriptor(scanner, &config);
    if (rc != LIBUSB_SUCCESS) {
        std::fprintf(stderr, "[x] libusb_get_active_config_descriptor failed: %s\n",
                     libusb_strerror(rc));
        libusb_close(handle);
        libusb_free_device_list(list, 1);
        libusb_exit(nullptr);
        return 1;
    }

    int      iface_num  = -1; // interface that owns our interrupt IN endpoint
    uint8_t  ep_in      = 0;  // interrupt IN endpoint address (0 = none found)
    uint8_t  ep_out     = 0;  // interrupt OUT endpoint address (0 = none found)
    uint16_t in_pkt_len = 64; // wMaxPacketSize of the IN endpoint

    std::printf("[*] Endpoint layout (%u interface(s)):\n", config->bNumInterfaces);
    for (int i = 0; i < config->bNumInterfaces; ++i) {
        const libusb_interface& iface = config->interface[i];
        for (int a = 0; a < iface.num_altsetting; ++a) {
            const libusb_interface_descriptor& alt = iface.altsetting[a];
            std::printf("    interface %d (alt %d), class 0x%02X, %d endpoint(s)\n",
                        alt.bInterfaceNumber, alt.bAlternateSetting,
                        alt.bInterfaceClass, alt.bNumEndpoints);

            for (int e = 0; e < alt.bNumEndpoints; ++e) {
                const libusb_endpoint_descriptor& ep = alt.endpoint[e];
                bool is_in = (ep.bEndpointAddress & LIBUSB_ENDPOINT_IN) != 0;

                std::printf("        endpoint 0x%02X  %-3s  %-11s  maxpkt %u\n",
                            ep.bEndpointAddress,
                            is_in ? "IN" : "OUT",
                            transfer_type_name(ep.bmAttributes),
                            ep.wMaxPacketSize);

                if ((ep.bmAttributes & 0x03) == LIBUSB_ENDPOINT_TRANSFER_TYPE_INTERRUPT) {
                    if (is_in && ep_in == 0) {
                        ep_in      = ep.bEndpointAddress;
                        in_pkt_len = ep.wMaxPacketSize;
                        iface_num  = alt.bInterfaceNumber;
                    } else if (!is_in && ep_out == 0) {
                        ep_out = ep.bEndpointAddress;
                    }
                }
            }
        }
    }
    libusb_free_config_descriptor(config);

    if (ep_in == 0) {
        std::fprintf(stderr, "[x] No interrupt IN endpoint found — nothing to read from.\n");
        libusb_close(handle);
        libusb_free_device_list(list, 1);
        libusb_exit(nullptr);
        return 1;
    }
    std::printf("[*] Using interrupt IN endpoint 0x%02X on interface %d%s\n",
                ep_in, iface_num,
                ep_out ? "" : " (no interrupt OUT endpoint present)");

    // -----------------------------------------------------------------------
    // 5) Claim the interface. This tells the kernel driver "this program owns
    //    interface N now" — required before any I/O on its endpoints. (On
    //    Linux you'd first detach the kernel driver; on Windows that concept
    //    doesn't exist — binding libusbK via Zadig already did that job.)
    // -----------------------------------------------------------------------
    rc = libusb_claim_interface(handle, iface_num);
    if (rc != LIBUSB_SUCCESS) {
        std::fprintf(stderr, "[x] libusb_claim_interface(%d) failed: %s\n",
                     iface_num, libusb_strerror(rc));
        libusb_close(handle);
        libusb_free_device_list(list, 1);
        libusb_exit(nullptr);
        return 1;
    }

    // -----------------------------------------------------------------------
    // 6) Best-effort "scanner enable".
    //
    //    In "IBM Hand-held USB with Full Disable" mode the scanner powers up
    //    DISABLED: the trigger does nothing and no data flows until the host
    //    (normally an OPOS/JavaPOS driver) sends an enable command. We mimic
    //    the minimal part of that handshake here.
    //
    //    The device is a HID-class device underneath (IBM hand-held scanner
    //    usage page), so commands go out as HID Output reports. We try two
    //    delivery paths, which is exactly what a HID host does:
    //      a) a control transfer SET_REPORT request on endpoint 0
    //         (bmRequestType 0x21 = host-to-device | class | interface,
    //          bRequest 0x09 = SET_REPORT, wValue 0x02xx = Output report),
    //      b) the interrupt OUT endpoint, if the device has one.
    //
    //    The payload is the IBM hand-held "Direct I/O / scanner enable"
    //    report. This is a best-effort poke, NOT a full protocol
    //    implementation: if it doesn't take (scanner stays silent when you
    //    pull the trigger), the reliable fallback is to scan the plain
    //    "IBM Hand-held USB" (non-Full-Disable) configuration barcode from
    //    the LS2208 Product Reference Guide, which leaves scanning enabled
    //    without any host handshake.
    // -----------------------------------------------------------------------
    {
        // IBM hand-held scanner-enable Output report: report ID 0x01,
        // command "enable scanner" with the remaining bytes zero-padded.
        uint8_t enable_report[8] = { 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };

        std::printf("[*] Sending best-effort 'scanner enable' (Full Disable mode boots disabled)...\n");

        // Path (a): HID SET_REPORT over the default control endpoint.
        rc = libusb_control_transfer(
                handle,
                0x21,                       // bmRequestType: OUT | class | interface
                0x09,                       // bRequest: HID SET_REPORT
                (0x02u << 8) | enable_report[0], // wValue: (Output report << 8) | report ID
                static_cast<uint16_t>(iface_num), // wIndex: target interface
                enable_report, sizeof(enable_report),
                1000);                      // timeout ms
        if (rc < 0)
            std::printf("    control SET_REPORT: %s (not fatal, continuing)\n", libusb_strerror(rc));
        else
            std::printf("    control SET_REPORT: sent %d bytes\n", rc);

        // Path (b): same report via the interrupt OUT endpoint, if present.
        if (ep_out != 0) {
            int transferred = 0;
            rc = libusb_interrupt_transfer(handle, ep_out,
                                           enable_report, sizeof(enable_report),
                                           &transferred, 1000);
            if (rc != LIBUSB_SUCCESS)
                std::printf("    interrupt OUT:      %s (not fatal, continuing)\n", libusb_strerror(rc));
            else
                std::printf("    interrupt OUT:      sent %d bytes\n", transferred);
        }
    }

    // -----------------------------------------------------------------------
    // 7) Read loop. libusb_interrupt_transfer blocks until the device sends
    //    a packet on the IN endpoint, the timeout expires, or an error
    //    occurs. Interrupt endpoints deliver data in packets of at most
    //    wMaxPacketSize bytes, so that's our buffer size; one barcode may
    //    arrive split across several packets — we just print each packet as
    //    it comes.
    // -----------------------------------------------------------------------
    std::printf("[*] Waiting for scans (Ctrl+C to quit). Pull the trigger!\n\n");

    uint8_t buf[512]; // comfortably >= any interrupt wMaxPacketSize
    int read_len = (in_pkt_len < sizeof(buf)) ? in_pkt_len : sizeof(buf);

    while (!g_stop) {
        int transferred = 0;
        rc = libusb_interrupt_transfer(handle, ep_in, buf, read_len,
                                       &transferred,
                                       5000); // ms; wake up periodically so Ctrl+C is responsive

        if (rc == LIBUSB_SUCCESS) {
            std::printf("[<] %d byte(s):\n", transferred);
            dump_bytes(buf, transferred);
            // Try to interpret the packet as a scanned barcode: extract the
            // ASCII text and print symbology / GS1 country / check digit.
            barcode::parse_and_print(buf, transferred);
        } else if (rc == LIBUSB_ERROR_TIMEOUT) {
            // Perfectly normal: nothing was scanned within the timeout.
            // Print a heartbeat so the user can tell the program is alive.
            std::printf(".");
            std::fflush(stdout);
        } else if (rc == LIBUSB_ERROR_NO_DEVICE || rc == LIBUSB_ERROR_IO ||
                   rc == LIBUSB_ERROR_PIPE) {
            std::fprintf(stderr, "\n[x] Read failed: %s — device unplugged or reset? Exiting.\n",
                         libusb_strerror(rc));
            break;
        } else {
            std::fprintf(stderr, "\n[x] Unexpected libusb error: %s. Exiting.\n",
                         libusb_strerror(rc));
            break;
        }
    }

    // -----------------------------------------------------------------------
    // 8) Cleanup, in reverse order of acquisition: release the claimed
    //    interface, close the device handle, drop the device-list references,
    //    and tear down the libusb context.
    // -----------------------------------------------------------------------
    std::printf("[*] Cleaning up.\n");
    libusb_release_interface(handle, iface_num);
    libusb_close(handle);
    libusb_free_device_list(list, 1); // 1 = also unref the devices in the list
    libusb_exit(nullptr);
    return 0;
}
