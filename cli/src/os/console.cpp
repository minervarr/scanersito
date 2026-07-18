#include "console.hpp"

#include <cstdio>
#include <vector>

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

bool send_keystrokes(const std::string& text)
{
#ifdef _WIN32
    std::vector<INPUT> events;
    for (char ch : text) {
        INPUT down{};
        down.type = INPUT_KEYBOARD;
        if (ch == '\n' || ch == '\r') {
            down.ki.wVk = VK_RETURN; // Enter: move to the next spreadsheet cell
        } else {
            down.ki.wScan   = static_cast<WORD>(static_cast<unsigned char>(ch));
            down.ki.dwFlags = KEYEVENTF_UNICODE;
        }
        INPUT up = down;
        up.ki.dwFlags |= KEYEVENTF_KEYUP;
        events.push_back(down);
        events.push_back(up);
    }
    if (events.empty())
        return true;
    UINT sent = SendInput(static_cast<UINT>(events.size()), events.data(),
                          sizeof(INPUT));
    return sent == events.size();
#else
    (void)text;
    return false;
#endif
}

} // namespace cli
