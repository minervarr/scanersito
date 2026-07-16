#include "console.hpp"

#include <cstdio>

#ifdef _WIN32
#include <windows.h>

#include <io.h>
#else
#include <unistd.h>
#endif

namespace cli {

void setup_console()
{
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
}

bool stdin_is_tty()
{
#ifdef _WIN32
    return _isatty(_fileno(stdin)) != 0;
#else
    return isatty(fileno(stdin)) != 0;
#endif
}

} // namespace cli
