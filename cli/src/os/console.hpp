// OS-specific console setup — the CLI's only platform-dependent code,
// isolated here per the charter's platform-isolation rule.
#pragma once

namespace cli {

// Make the terminal render UTF-8 output (the barcode parser prints ✓/✗).
// Windows: switches the console output code page. Elsewhere: no-op.
void setup_console();

// True when stdin is a human at a terminal (not a pipe/script) — gates
// interactive first-run prompts so scripted use keeps silent defaults.
bool stdin_is_tty();

} // namespace cli
