# scanersito_net — the LAN API: server (ApiServer) and client (RemoteBackend).
# The only component allowed to include httplib.h / nlohmann json.
add_library(scanersito_net STATIC
    src/api_server.cpp
    src/remote_backend.cpp
)
target_include_directories(scanersito_net
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
            ${CMAKE_SOURCE_DIR}/third_party/httplib
            ${CMAKE_SOURCE_DIR}/third_party/json
)
target_link_libraries(scanersito_net
    PUBLIC  scanersito_core
    PRIVATE ws2_32   # winsock, required by httplib on Windows
)
if(MSVC)
    target_compile_options(scanersito_net PRIVATE /W4 /bigobj)
endif()
