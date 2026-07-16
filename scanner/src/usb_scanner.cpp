// Implementation of UsbScanner — the raw-USB path formerly in main.cpp.
// The step-by-step commentary about libusb, the libusbK driver and the IBM
// Hand-held (OPOS) protocol lives with each step below.

#include "scanner/usb_scanner.hpp"

#include "core/barcode.hpp" // extract_ascii (HID-POS framing -> ASCII text)

#include <libusb.h>

#include <cstdarg>
#include <cstdio>

namespace scanner {

namespace {

// Human-readable name for the two bits of bmAttributes that encode the
// endpoint's transfer type.
const char* transfer_type_name(uint8_t bmAttributes)
{
    switch (bmAttributes & 0x03) {
        case LIBUSB_ENDPOINT_TRANSFER_TYPE_CONTROL:     return "control";
        case LIBUSB_ENDPOINT_TRANSFER_TYPE_ISOCHRONOUS: return "isochronous";
        case LIBUSB_ENDPOINT_TRANSFER_TYPE_BULK:        return "bulk";
        case LIBUSB_ENDPOINT_TRANSFER_TYPE_INTERRUPT:   return "interrupt";
    }
    return "?";
}

} // namespace

struct UsbScanner::Impl {
    bool                  verbose    = false;
    libusb_context*       ctx        = nullptr; // owned; nullptr = not initialised
    libusb_device_handle* handle     = nullptr;
    int                   iface_num  = -1; // interface owning our interrupt IN endpoint
    uint8_t               ep_in      = 0;  // interrupt IN endpoint address
    uint8_t               ep_out     = 0;  // interrupt OUT endpoint address (0 = none)
    uint16_t              in_pkt_len = 64; // wMaxPacketSize of the IN endpoint

    void log(const char* fmt, ...) const
    {
        if (!verbose) return;
        va_list args;
        va_start(args, fmt);
        std::vprintf(fmt, args);
        va_end(args);
    }

    ~Impl()
    {
        if (handle) {
            if (iface_num >= 0) libusb_release_interface(handle, iface_num);
            libusb_close(handle);
        }
        if (ctx) libusb_exit(ctx);
    }
};

UsbScanner::UsbScanner(bool verbose) : impl_(std::make_unique<Impl>())
{
    impl_->verbose = verbose;
}

UsbScanner::~UsbScanner() = default;

bool UsbScanner::open_fd(intptr_t sys_fd, std::string& error)
{
    Impl& im = *impl_;

    // On Android, libusb must not scan usbfs (no permission unrooted); the
    // device arrives pre-opened as a file descriptor from the USB service.
#ifdef __ANDROID__
    libusb_init_option opt{};
    opt.option = LIBUSB_OPTION_NO_DEVICE_DISCOVERY;
    int rc = libusb_init_context(&im.ctx, &opt, 1);
#else
    int rc = libusb_init(&im.ctx);
#endif
    if (rc != LIBUSB_SUCCESS) {
        error = std::string("libusb_init failed: ") + libusb_strerror(rc);
        return false;
    }

    rc = libusb_wrap_sys_device(im.ctx, sys_fd, &im.handle);
    if (rc != LIBUSB_SUCCESS) {
        error = std::string("libusb_wrap_sys_device failed: ") + libusb_strerror(rc);
        return false;
    }

    return setup_open_device(im, libusb_get_device(im.handle), error);
}

bool UsbScanner::open(uint16_t pid, std::string& error)
{
    Impl& im = *impl_;

    // 1) Initialise libusb: creates a context (device list cache, event
    //    handling). We use our own context so the class is self-contained.
    int rc = libusb_init(&im.ctx);
    if (rc != LIBUSB_SUCCESS) {
        error = std::string("libusb_init failed: ") + libusb_strerror(rc);
        return false;
    }

    // 2) Enumerate devices. This is a snapshot; nothing is opened yet. We
    //    read each device descriptor (cached by the OS) looking for Zebra.
    libusb_device** list  = nullptr;
    ssize_t         count = libusb_get_device_list(im.ctx, &list);
    if (count < 0) {
        error = std::string("libusb_get_device_list failed: ") +
                libusb_strerror(static_cast<int>(count));
        return false;
    }

    libusb_device* scanner_dev = nullptr;
    im.log("[*] Scanning %lld USB devices for Zebra (VID %04X) ...\n",
           static_cast<long long>(count), ZEBRA_VID);

    for (ssize_t i = 0; i < count; ++i) {
        libusb_device_descriptor desc{};
        if (libusb_get_device_descriptor(list[i], &desc) != LIBUSB_SUCCESS)
            continue;
        if (desc.idVendor != ZEBRA_VID)
            continue;

        im.log("    found %04X:%04X (bus %u, address %u)%s\n",
               desc.idVendor, desc.idProduct,
               libusb_get_bus_number(list[i]), libusb_get_device_address(list[i]),
               desc.idProduct == pid ? "  <-- target" : "");

        if (desc.idProduct == pid && scanner_dev == nullptr)
            scanner_dev = list[i];
    }

    if (scanner_dev == nullptr) {
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "No device %04X:%04X found.\n"
                      "  - Is the scanner plugged in?\n"
                      "  - Is it configured for 'IBM Hand-held USB' mode?\n"
                      "  - Does the PID match? (override with --pid <hex>)",
                      ZEBRA_VID, pid);
        error = buf;
        libusb_free_device_list(list, 1);
        return false;
    }

    // 3) Open the device — the first call that acquires an OS handle. Works
    //    only because libusbK is bound; with the stock HID driver this fails.
    rc = libusb_open(scanner_dev, &im.handle);
    libusb_free_device_list(list, 1); // the handle keeps its own reference
    if (rc != LIBUSB_SUCCESS) {
        error = std::string("libusb_open failed: ") + libusb_strerror(rc) +
                "\n  - libusbK driver not bound? Re-check in Zadig."
                "\n  - Another program already has the device open?";
        return false;
    }

    return setup_open_device(im, libusb_get_device(im.handle), error);
}

bool UsbScanner::setup_open_device(Impl& im, libusb_device* dev,
                                   std::string& error)
{
    // 4) Inspect the active configuration: find the interrupt IN endpoint
    //    (scan data) and the interrupt OUT endpoint if present (commands).
    //    Endpoint address bit 7 = direction, bmAttributes bits 0-1 = type.
    libusb_config_descriptor* config = nullptr;
    int rc = libusb_get_active_config_descriptor(dev, &config);
    if (rc != LIBUSB_SUCCESS) {
        error = std::string("libusb_get_active_config_descriptor failed: ") +
                libusb_strerror(rc);
        return false;
    }

    im.log("[*] Endpoint layout (%u interface(s)):\n", config->bNumInterfaces);
    for (int i = 0; i < config->bNumInterfaces; ++i) {
        const libusb_interface& iface = config->interface[i];
        for (int a = 0; a < iface.num_altsetting; ++a) {
            const libusb_interface_descriptor& alt = iface.altsetting[a];
            im.log("    interface %d (alt %d), class 0x%02X, %d endpoint(s)\n",
                   alt.bInterfaceNumber, alt.bAlternateSetting,
                   alt.bInterfaceClass, alt.bNumEndpoints);

            for (int e = 0; e < alt.bNumEndpoints; ++e) {
                const libusb_endpoint_descriptor& ep = alt.endpoint[e];
                bool is_in = (ep.bEndpointAddress & LIBUSB_ENDPOINT_IN) != 0;

                im.log("        endpoint 0x%02X  %-3s  %-11s  maxpkt %u\n",
                       ep.bEndpointAddress, is_in ? "IN" : "OUT",
                       transfer_type_name(ep.bmAttributes), ep.wMaxPacketSize);

                if ((ep.bmAttributes & 0x03) == LIBUSB_ENDPOINT_TRANSFER_TYPE_INTERRUPT) {
                    if (is_in && im.ep_in == 0) {
                        im.ep_in      = ep.bEndpointAddress;
                        im.in_pkt_len = ep.wMaxPacketSize;
                        im.iface_num  = alt.bInterfaceNumber;
                    } else if (!is_in && im.ep_out == 0) {
                        im.ep_out = ep.bEndpointAddress;
                    }
                }
            }
        }
    }
    libusb_free_config_descriptor(config);

    if (im.ep_in == 0) {
        error = "No interrupt IN endpoint found — nothing to read from.";
        return false;
    }
    im.log("[*] Using interrupt IN endpoint 0x%02X on interface %d%s\n",
           im.ep_in, im.iface_num,
           im.ep_out ? "" : " (no interrupt OUT endpoint present)");

    // 5) Claim the interface — "this program owns interface N now"; required
    //    before any I/O on its endpoints.
    //
    //    The scanner is HID-class underneath, so on Linux/Android the usbhid
    //    kernel driver grabs it at plug-in and a bare claim returns BUSY.
    //    Auto-detach makes libusb detach that driver for the claim and
    //    reattach it on release. No-op on Windows (Zadig already replaced
    //    the driver there) — safe to request unconditionally.
    libusb_set_auto_detach_kernel_driver(im.handle, 1);
    rc = libusb_claim_interface(im.handle, im.iface_num);
    if (rc != LIBUSB_SUCCESS) {
        int failed_iface = im.iface_num;
        im.iface_num     = -1; // nothing claimed; don't release in the dtor
        error = "libusb_claim_interface(" + std::to_string(failed_iface) +
                ") failed: " + libusb_strerror(rc);
        return false;
    }

    // 6) Best-effort "scanner enable". In Full Disable mode the scanner
    //    powers up DISABLED until the host (normally an OPOS driver) enables
    //    it. We send the IBM hand-held enable Output report over both paths
    //    a HID host would use: control SET_REPORT, then interrupt OUT if the
    //    device has one. Failures are non-fatal — the reliable fallback is
    //    scanning the plain "IBM Hand-held USB" config barcode from the
    //    LS2208 Product Reference Guide.
    {
        uint8_t enable_report[8] = { 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };

        im.log("[*] Sending best-effort 'scanner enable' (Full Disable mode boots disabled)...\n");

        rc = libusb_control_transfer(
                im.handle,
                0x21,                             // OUT | class | interface
                0x09,                             // HID SET_REPORT
                (0x02u << 8) | enable_report[0],  // (Output report << 8) | report ID
                static_cast<uint16_t>(im.iface_num),
                enable_report, sizeof(enable_report), 1000);
        if (rc < 0)
            im.log("    control SET_REPORT: %s (not fatal, continuing)\n", libusb_strerror(rc));
        else
            im.log("    control SET_REPORT: sent %d bytes\n", rc);

        if (im.ep_out != 0) {
            int transferred = 0;
            rc = libusb_interrupt_transfer(im.handle, im.ep_out, enable_report,
                                           sizeof(enable_report), &transferred, 1000);
            if (rc != LIBUSB_SUCCESS)
                im.log("    interrupt OUT:      %s (not fatal, continuing)\n", libusb_strerror(rc));
            else
                im.log("    interrupt OUT:      sent %d bytes\n", transferred);
        }
    }

    return true;
}

ReadStatus UsbScanner::read_packet(std::vector<uint8_t>& packet,
                                   unsigned timeout_ms, std::string& error)
{
    Impl& im = *impl_;
    if (!im.handle) {
        error = "scanner not open";
        return ReadStatus::Error;
    }

    // Interrupt endpoints deliver at most wMaxPacketSize bytes per transfer;
    // one barcode may arrive split across several packets.
    uint8_t buf[512];
    int     read_len    = (im.in_pkt_len < sizeof(buf)) ? im.in_pkt_len : sizeof(buf);
    int     transferred = 0;

    int rc = libusb_interrupt_transfer(im.handle, im.ep_in, buf, read_len,
                                       &transferred, timeout_ms);
    if (rc == LIBUSB_SUCCESS) {
        packet.assign(buf, buf + transferred);
        return ReadStatus::Ok;
    }
    if (rc == LIBUSB_ERROR_TIMEOUT)
        return ReadStatus::Timeout; // normal: nothing scanned within the window

    error = std::string("read failed: ") + libusb_strerror(rc);
    if (rc == LIBUSB_ERROR_NO_DEVICE || rc == LIBUSB_ERROR_IO || rc == LIBUSB_ERROR_PIPE)
        error += " — device unplugged or reset?";
    return ReadStatus::Error;
}

ReadStatus UsbScanner::read_barcode(std::string& code, unsigned timeout_ms,
                                    std::string& error)
{
    std::vector<uint8_t> packet;
    ReadStatus st = read_packet(packet, timeout_ms, error);
    if (st != ReadStatus::Ok)
        return st;
    code = barcode::extract_ascii(packet.data(), static_cast<int>(packet.size()));
    return ReadStatus::Ok;
}

} // namespace scanner
