# scanersito_scanner — hardware I/O for the Zebra LS2208 (libusb).
# The only component allowed to depend on libusb.
add_library(scanersito_scanner STATIC src/usb_scanner.cpp)
target_include_directories(scanersito_scanner PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(scanersito_scanner
    PUBLIC  scanersito_core   # barcode.hpp (ASCII extraction from HID reports)
    PRIVATE usb-1.0
)
if(MSVC)
    target_compile_options(scanersito_scanner PRIVATE /W4)
endif()
