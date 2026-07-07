# Minimal build for scanner_raw (libusb-1.0 over the libusbK driver).
#
# libusb is pulled in with FetchContent from libusb-cmake — the official
# CMake wrapper around upstream libusb — so no vcpkg or prebuilt binaries
# are needed. First configure requires internet + git (it clones the repo);
# after that everything is cached in build/_deps.

cmake_minimum_required(VERSION 3.24)
project(scanercito CXX C)   # C because libusb itself is C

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

add_executable(scanner_raw main.cpp)
target_link_libraries(scanner_raw PRIVATE usb-1.0)

if(MSVC)
    target_compile_options(scanner_raw PRIVATE /W4)
endif()
