// Per-user data location — OS-specific, so it lives in the CLI's os/ corner.
#pragma once

#include <string>

namespace cli {

// Where the database lives when --db is not given:
//   1. legacy ./scanersito.db if one exists in the working directory
//      (pre-0.3 behavior — keeps old setups working, with a printed notice),
//   2. else <per-user data dir>/scanersito/scanersito.db
//      (Windows: %LOCALAPPDATA%; POSIX: $XDG_DATA_HOME or ~/.local/share),
//      directory created on demand.
// Rationale: the old default (current directory) put real shop data inside
// build/ when the server was launched from there — wiped by clean rebuilds.
std::string default_db_path();

} // namespace cli
