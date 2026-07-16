// ============================================================================
// backup.hpp — automatic database snapshots.
//
// The whole shop lives in one SQLite file; losing it is losing the business
// records. backup_now() takes a consistent snapshot with VACUUM INTO on its
// OWN connection (safe while `serve` keeps working — WAL handles the
// concurrency) and prunes old snapshots. `serve` calls it at startup and on
// a timer.
// ============================================================================
#pragma once

#include <string>

namespace core::db {

// Snapshot `db_path` into `backup_dir/scanersito-<stamp>.db` (directory is
// created if missing), then delete all but the newest `keep_newest`
// snapshots. Returns the created file's path. Throws db::Error on failure.
std::string backup_now(const std::string& db_path,
                       const std::string& backup_dir, int keep_newest = 7);

} // namespace core::db
