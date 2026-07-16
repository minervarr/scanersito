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
    # winsock, required by httplib on Windows; Android/Linux need nothing extra.
    target_link_libraries(scanersito_net PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(scanersito_net PRIVATE /W4 /bigobj)
endif()
