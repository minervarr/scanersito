# scanersito_tests — tiny stdlib assert harness, no test framework dependency.
add_executable(scanersito_tests
    test_main.cpp
    money_test.cpp
    uuid_test.cpp
    db_test.cpp
    migration_test.cpp
    backup_test.cpp
    repos_test.cpp
    cart_test.cpp
    services_test.cpp
    backend_test.cpp
    csv_catalog_test.cpp
    protocol_test.cpp
    remote_backend_test.cpp
    sale_controller_test.cpp
    intake_controller_test.cpp
    ${CMAKE_SOURCE_DIR}/gui/src/sale_controller.cc    # the GUI's tested logic
    ${CMAKE_SOURCE_DIR}/gui/src/intake_controller.cc  # INGRESO counting logic
)
target_link_libraries(scanersito_tests PRIVATE scanersito_core scanersito_net)
if(MSVC)
    target_compile_options(scanersito_tests PRIVATE /W4)
endif()
add_test(NAME unit COMMAND scanersito_tests)
