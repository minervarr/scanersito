# scanersito_net — the LAN API: server (ApiServer) and client (RemoteBackend).
# The only component allowed to include httplib.h / nlohmann json.
add_library(scanersito_net STATIC
    src/api_server.cpp
    src/remote_backend.cpp
)
# Paths are relative to this directory (not CMAKE_SOURCE_DIR) so the lib
# builds under any entry project — desktop top-level or android/.
target_include_directories(scanersito_net
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
            ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/httplib
            ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/json
)
target_link_libraries(scanersito_net PUBLIC scanersito_core)
if(WIN32)
    # winsock, required by httplib on Windows.
    target_link_libraries(scanersito_net PRIVATE ws2_32)
elseif(UNIX AND NOT ANDROID)
    # httplib runs its handlers on a thread pool; desktop Linux needs pthread.
    # Android's bionic bundles it (and doesn't find_package(Threads)).
    target_link_libraries(scanersito_net PUBLIC Threads::Threads)
endif()
if(MSVC)
    target_compile_options(scanersito_net PRIVATE /W4 /bigobj)
endif()
