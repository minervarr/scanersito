// OS-specific console setup — the CLI's only platform-dependent code,
// isolated here per the charter's platform-isolation rule.
#pragma once

#include <string>

namespace cli {

// Make the terminal render UTF-8 output (the barcode parser prints ✓/✗).
// Windows: switches the console output code page. Elsewhere: no-op.
void setup_console();

// True when stdin is a human at a terminal (not a pipe/script) — gates
// interactive first-run prompts so scripted use keeps silent defaults.
bool stdin_is_tty();

// Emit `text` as synthetic keystrokes into the OS's focused window (Windows:
// SendInput; '\n' becomes Enter). The keyboard-wedge bridge uses this to feed
// scans into a spreadsheet. Returns false where unsupported (non-Windows).
bool send_keystrokes(const std::string& text);

} // namespace cli
