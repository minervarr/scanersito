# scanersito — micro-market inventory & point-of-sale.
#
# Monorepo layout (see CLAUDE.md):
#   core/     business logic + database layer (zero UI deps)
#   scanner/  Zebra LS2208 raw-USB access (libusb over the libusbK driver)
#   cli/      the `scanersito` terminal interface
#   tests/    unit tests (in-memory SQLite)
#
# All dependencies are vendored (third_party/) or git submodules — builds
# are fully offline after `git submodule update --init --recursive`.

cmake_minimum_required(VERSION 3.24)
project(scanersito CXX C)   # C for sqlite3 and libusb

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(UNIX)
    # Linux (Raspberry Pi server): sqlite/httplib/std::thread need pthread,
    # sqlite needs dl. Windows gets these from the CRT.
    find_package(Threads REQUIRED)
endif()

add_subdirectory(third_party/libusb)  # submodule (libusb-cmake v1.0.30) -> target `usb-1.0`

enable_testing()

add_subdirectory(third_party/sqlite3)
add_subdirectory(core)
add_subdirectory(net)
add_subdirectory(scanner)
add_subdirectory(cli)
add_subdirectory(tests)

# Desktop GUI (vk_canvas engine): Win32 or Linux/Wayland host. Needs slangc
# (Vulkan SDK / shader-slang) at build time, so a server-only box (Raspberry
# Pi) without it must still configure — the option defaults ON only where a
# slangc is actually findable. Override explicitly with -DSCANERSITO_GUI=ON/OFF.
if(WIN32)
    set(_gui_default ON)   # the Windows dev PC has the Vulkan SDK
elseif(UNIX)
    set(_gui_default OFF)
    if(VCE_SLANGC OR DEFINED ENV{VULKAN_SDK})
        set(_gui_default ON)
    else()
        find_program(_slangc_probe slangc)
        if(_slangc_probe)
            set(_gui_default ON)
        endif()
    endif()
endif()
option(SCANERSITO_GUI "Build the desktop dual-display GUI" ${_gui_default})
if(SCANERSITO_GUI)
    add_subdirectory(gui)
else()
    message(STATUS "GUI skipped (no slangc found; pass -DSCANERSITO_GUI=ON + -DVCE_SLANGC=/path/to/slangc)")
endif()
