#include "console.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

namespace cli {

void setup_console()
{
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
}

} // namespace cli
