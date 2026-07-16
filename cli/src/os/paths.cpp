#include "paths.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>

namespace fs = std::filesystem;

namespace cli {

std::string default_db_path()
{
    if (fs::exists("scanersito.db")) {
        std::printf("[*] Using ./scanersito.db from the current directory "
                    "(legacy location — move it or pass --db to silence this).\n");
        return "scanersito.db";
    }

#ifdef _WIN32
    const char* base = std::getenv("LOCALAPPDATA");
    fs::path dir = base ? fs::path(base) : fs::path(".");
#else
    const char* xdg  = std::getenv("XDG_DATA_HOME");
    const char* home = std::getenv("HOME");
    fs::path dir = xdg ? fs::path(xdg)
                       : (home ? fs::path(home) / ".local" / "share"
                               : fs::path("."));
#endif
    dir /= "scanersito";
    fs::create_directories(dir);
    return (dir / "scanersito.db").string();
}

} // namespace cli
