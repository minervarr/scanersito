# scanersito — micro-market inventory & point-of-sale.
#
# Monorepo layout (see CLAUDE.md):
#   core/     business logic + database layer (zero UI deps)
#   scanner/  Zebra LS2208 raw-USB access (libusb over the libusbK driver)
#   cli/      the `scanersito` terminal interface
#   tests/    unit tests (in-memory SQLite)
#
# libusb is pulled with FetchContent (cached in build/_deps after the first
# configure); sqlite3 is vendored in third_party/ so builds work offline.

cmake_minimum_required(VERSION 3.24)
project(scanersito CXX C)   # C for sqlite3 and libusb

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(
    libusb
    GIT_REPOSITORY https://github.com/libusb/libusb-cmake.git
    GIT_TAG        v1.0.30-0        # wraps upstream libusb 1.0.30
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(libusb)  # defines the static library target `usb-1.0`

enable_testing()

add_subdirectory(third_party/sqlite3)
add_subdirectory(core)
add_subdirectory(net)
add_subdirectory(scanner)
add_subdirectory(cli)
add_subdirectory(tests)
