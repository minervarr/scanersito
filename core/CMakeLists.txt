# scanersito_core — pure business logic and database layer.
# HARD RULE: zero UI dependencies, no libusb, no windows.h.
# Header-only for now; becomes STATIC when the db layer lands.
add_library(scanersito_core INTERFACE)
target_include_directories(scanersito_core INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
