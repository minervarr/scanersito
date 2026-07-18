# Vendored SQLite amalgamation (3.50.1, public domain).
# Compiled as a static library; only core/src/db/sqlite/ may include sqlite3.h.
add_library(sqlite3 STATIC sqlite3.c)
target_include_directories(sqlite3 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# Keep the build lean: no extensions we don't use.
target_compile_definitions(sqlite3 PRIVATE
    SQLITE_OMIT_LOAD_EXTENSION
    SQLITE_ENABLE_FTS5           # product name search later
    SQLITE_THREADSAFE=1
)
if(UNIX AND NOT ANDROID)
    # Desktop Linux (Pi). Android's bionic libc bundles pthread/dl — no
    # separate targets, and its CMake entry doesn't find_package(Threads).
    target_link_libraries(sqlite3 PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
endif()
