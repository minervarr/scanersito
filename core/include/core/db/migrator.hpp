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

// Apply all pending migrations. Throws db::Error (rolling back the failing
// migration) if any script fails.
void migrate(Connection& conn);

} // namespace core::db
