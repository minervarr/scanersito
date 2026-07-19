# scanersito_core — pure business logic and database layer.
# HARD RULE: zero UI dependencies, no libusb, no windows.h.
# sqlite3 is PRIVATE: nothing outside src/db/sqlite/ may see sqlite3.h.
add_library(scanersito_core STATIC
    src/db/sqlite/sqlite_database.cpp
    src/db/migrations.cpp
    src/db/backup.cpp
    src/repos/config_repository.cpp
    src/repos/device_repository.cpp
    src/repos/product_repository.cpp
    src/repos/sale_repository.cpp
    src/repos/stock_repository.cpp
    src/repos/taxonomy_repository.cpp
    src/services/catalog_service.cpp
    src/services/inventory_service.cpp
    src/services/sales_service.cpp
    src/backend_local.cpp
    src/csv_catalog.cpp
)
target_include_directories(scanersito_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(scanersito_core PRIVATE sqlite3)
if(MSVC)
    target_compile_options(scanersito_core PRIVATE /W4)
endif()
