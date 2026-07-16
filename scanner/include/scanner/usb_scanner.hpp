// ============================================================================
// usb_scanner.hpp — Zebra LS2208 raw-USB access.
//
// The scanner is configured in "IBM Hand-held USB with Full Disable" (OPOS)
// mode and rebound to the libusbK driver with Zadig, so Windows does not
// treat it as a HID keyboard — we drive it directly through libusb-1.0.
//
// UsbScanner wraps the whole lifecycle: enumerate, open, claim the interface,
// send the best-effort "scanner enable" report, then serve interrupt reads.
// Consumers poll read_packet() (raw bytes) or read_barcode() (decoded ASCII).
// ============================================================================
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct libusb_device; // libusb's own (global) type — not redeclared in scanner::

namespace scanner {

// Result of one read attempt. Distinguishes "nothing scanned yet" (Timeout,
// keep polling) from a real failure (Error: device unplugged, driver gone).
enum class ReadStatus { Ok, Timeout, Error };

class UsbScanner {
public:
    static constexpr uint16_t ZEBRA_VID   = 0x05E0;
    static constexpr uint16_t DEFAULT_PID = 0x1300;

    // verbose = print the discovery/endpoint/enable diagnostics to stdout
    // (the raw-listen CLI mode wants them; the sale loop doesn't).
    explicit UsbScanner(bool verbose = false);
    ~UsbScanner();

    UsbScanner(const UsbScanner&)            = delete;
    UsbScanner& operator=(const UsbScanner&) = delete;

    // Enumerate, open, claim and enable the scanner. On failure returns
    // false and fills `error` with a human-readable, cause-suggesting text.
    bool open(uint16_t pid, std::string& error);

    // Android path: the OS's USB host service opened the device (Java
    // UsbDeviceConnection) and handed us its file descriptor — libusb wraps
    // it instead of enumerating (unrooted Android forbids discovery). The
    // fd must stay owned/open by the caller for this object's lifetime.
    bool open_fd(intptr_t sys_fd, std::string& error);

    // One interrupt read. Ok -> `packet` holds the raw report bytes.
    // Timeout -> nothing arrived within timeout_ms (normal, poll again).
    // Error -> `error` filled; the device is gone, stop polling.
    ReadStatus read_packet(std::vector<uint8_t>& packet, unsigned timeout_ms,
                           std::string& error);

    // Convenience: read_packet + extract the ASCII barcode text from the
    // HID-POS framing. Ok with empty string means "status packet, no code".
    ReadStatus read_barcode(std::string& code, unsigned timeout_ms,
                            std::string& error);

private:
    struct Impl;
    // Steps shared by both open paths once a device handle exists: endpoint
    // discovery, interface claim, best-effort scanner enable.
    static bool setup_open_device(Impl& im, ::libusb_device* dev,
                                  std::string& error);
    std::unique_ptr<Impl> impl_;
};

} // namespace scanner
