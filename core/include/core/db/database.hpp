// ============================================================================
// database.hpp — the thin database driver interface.
//
// This is the ONLY seam between scanersito and a concrete SQL engine.
// Repositories speak standard SQL through Connection/Statement; today the
// one implementation is SQLite (open_sqlite), later a PostgreSQL backend
// implements the same three classes and nothing above this layer changes.
//
// Conventions (deliberately matching both sqlite3 and libpq):
//   * bind indexes are 1-based, column indexes are 0-based
//   * step() returns true while rows are available; statements that return
//     no rows (INSERT/UPDATE) return false on their first step
//   * every failure throws db::Error with the engine's message
// ============================================================================
#pragma once

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace core::db {

class Error : public std::runtime_error {
public:
    explicit Error(const std::string& what) : std::runtime_error(what) {}
};

class Statement {
public:
    virtual ~Statement() = default;

    virtual void bind_int(int index, int64_t value)             = 0;
    virtual void bind_double(int index, double value)           = 0;
    virtual void bind_text(int index, const std::string& value) = 0;
    virtual void bind_null(int index)                           = 0;

    virtual bool step() = 0; // true = a result row is ready to read

    virtual int64_t     column_int(int index) const     = 0;
    virtual double      column_double(int index) const  = 0;
    virtual std::string column_text(int index) const    = 0;
    virtual bool        column_is_null(int index) const = 0;
};

class Connection {
public:
    virtual ~Connection() = default;

    virtual std::unique_ptr<Statement> prepare(const std::string& sql) = 0;
    virtual void    execute(const std::string& sql) = 0; // fire-and-forget DDL/DML
    virtual int64_t last_insert_id()                = 0;
};

// RAII transaction: BEGIN on construction, ROLLBACK on destruction unless
// commit() was called. Guarantees no half-applied sale/stock updates ever
// survive an exception.
class Transaction {
public:
    explicit Transaction(Connection& conn) : conn_(conn)
    {
        conn_.execute("BEGIN");
    }

    ~Transaction()
    {
        if (!done_) {
            try { conn_.execute("ROLLBACK"); } catch (...) {} // never throw from a dtor
        }
    }

    void commit()
    {
        conn_.execute("COMMIT");
        done_ = true;
    }

    Transaction(const Transaction&)            = delete;
    Transaction& operator=(const Transaction&) = delete;

private:
    Connection& conn_;
    bool        done_ = false;
};

// Factory for the SQLite backend. `path` is a filesystem path or ":memory:".
// Sets the pragmas the schema depends on (foreign_keys=ON, WAL, busy timeout).
std::unique_ptr<Connection> open_sqlite(const std::string& path);

// Current time as ISO-8601 UTC ("2026-07-15T21:03:00Z") — the timestamp
// format used everywhere in the schema, produced app-side so it is engine-
// independent.
std::string iso8601_now_utc();

// The UTC timestamp range [first, second) covering one LOCAL calendar day
// ("YYYY-MM-DD"; "" = today). Local = this process's timezone — the shop's.
// This is what makes a 9pm Peru sale land on TODAY's report instead of
// tomorrow's (timestamps are stored as UTC).
std::pair<std::string, std::string> local_day_utc_range(const std::string& local_date);

// The local calendar date ("YYYY-MM-DD") for labeling reports; "" -> today.
std::string local_date_or_today(const std::string& local_date);

} // namespace core::db
