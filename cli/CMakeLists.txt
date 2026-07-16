# scanersito — the CLI executable.
add_executable(scanersito src/main.cpp)
target_link_libraries(scanersito PRIVATE scanersito_core scanersito_scanner)
if(MSVC)
    target_compile_options(scanersito PRIVATE /W4)
endif()
