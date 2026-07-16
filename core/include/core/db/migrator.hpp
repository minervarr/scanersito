// ============================================================================
// migrator.hpp — versioned schema migrations.
//
// Each migration is a numbered SQL script in migrations.cpp. migrate() runs
// every script newer than the database's recorded version, each inside its
// own transaction, and records it in schema_migrations. Safe to call on
// every startup: already-applied versions are skipped.
// ============================================================================
#pragma once

namespace core::db {

class Connection;

// Highest migration applied to this database; 0 = virgin database.
int schema_version(Connection& conn);

// Apply all pending migrations up to `up_to_version` (default: everything).
// The cap exists so tests can build a database frozen at an old version and
// exercise the upgrade path. Throws db::Error (rolling back the failing
// migration) if any script fails.
void migrate(Connection& conn, int up_to_version = 1 << 30);

} // namespace core::db
