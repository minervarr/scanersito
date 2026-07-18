# scanersito — the CLI executable.
add_executable(scanersito
    src/main.cpp
    src/commands.cpp
    src/os/console.cpp   # per-platform console setup + TTY detection
    src/os/paths.cpp     # per-user data directory resolution
)
target_link_libraries(scanersito PRIVATE scanersito_core scanersito_scanner scanersito_net)
if(UNIX AND NOT ANDROID)
    target_link_libraries(scanersito PRIVATE Threads::Threads) # std::thread
endif()
if(MSVC)
    target_compile_options(scanersito PRIVATE /W4)
endif()
