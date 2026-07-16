// OS-specific console setup — the CLI's only platform-dependent code,
// isolated here per the charter's platform-isolation rule.
#pragma once

namespace cli {

// Make the terminal render UTF-8 output (the barcode parser prints ✓/✗).
// Windows: switches the console output code page. Elsewhere: no-op.
void setup_console();

} // namespace cli
