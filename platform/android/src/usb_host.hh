// Android USB host bridge — the 5% of scanner support that is Android's:
// unrooted apps cannot enumerate USB, so the Java UsbManager finds/opens the
// device and we take its file descriptor into libusb (UsbScanner::open_fd).
// Everything here is JNI against the app's NativeActivity; no Java sources.
#pragma once

#include <android_native_app_glue.h>

#include <string>

namespace usbhost {

// Result of trying to obtain the scanner's fd from the USB host service.
struct FdResult {
    int         fd = -1;      // >= 0 on success; valid while keep_open holds
    bool        need_permission = false; // device found, user must grant
    std::string error;        // set when fd < 0 and !need_permission
};

// Find the first attached device with `vendor_id`, ask the system to open
// it, return the connection's fd. If the app lacks permission, fires the
// system permission dialog (requestPermission) and reports need_permission —
// call again after the user answers. The UsbDeviceConnection is held in a
// global ref so the fd stays valid until release_device().
FdResult acquire_device_fd(android_app* app, int vendor_id);

// Close the held connection (invalidates the fd).
void release_device(android_app* app);

} // namespace usbhost
