// SQLite implementation of the database driver interface.
// HARD RULE: this is the only translation unit that may include sqlite3.h.

#include "core/db/database.hpp"

#include <sqlite3.h>

#include <ctime>

namespace core::db {

namespace {

class SqliteStatement final : public Statement {
public:
    SqliteStatement(sqlite3* db, const std::string& sql) : db_(db)
    {
        if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt_, nullptr) != SQLITE_OK)
            throw Error("prepare failed: " + std::string(sqlite3_errmsg(db_)) +
                        "\n  sql: " + sql);
    }

    ~SqliteStatement() override { sqlite3_finalize(stmt_); }

    void bind_int(int index, int64_t value) override
    {
        check(sqlite3_bind_int64(stmt_, index, value), "bind_int");
    }

    void bind_double(int index, double value) override
    {
        check(sqlite3_bind_double(stmt_, index, value), "bind_double");
    }

    void bind_text(int index, const std::string& value) override
    {
        // SQLITE_TRANSIENT: sqlite copies the buffer, so the caller's string
        // may die before step() runs.
        check(sqlite3_bind_text(stmt_, index, value.c_str(),
                                static_cast<int>(value.size()), SQLITE_TRANSIENT),
              "bind_text");
    }

    void bind_null(int index) override
    {
        check(sqlite3_bind_null(stmt_, index), "bind_null");
    }

    bool step() override
    {
        int rc = sqlite3_step(stmt_);
        if (rc == SQLITE_ROW)  return true;
        if (rc == SQLITE_DONE) return false;
        throw Error("step failed: " + std::string(sqlite3_errmsg(db_)));
    }

    int64_t column_int(int index) const override
    {
        return sqlite3_column_int64(stmt_, index);
    }

    double column_double(int index) const override
    {
        return sqlite3_column_double(stmt_, index);
    }

    std::string column_text(int index) const override
    {
        const unsigned char* text = sqlite3_column_text(stmt_, index);
        return text ? reinterpret_cast<const char*>(text) : "";
    }

    bool column_is_null(int index) const override
    {
        return sqlite3_column_type(stmt_, index) == SQLITE_NULL;
    }

private:
    void check(int rc, const char* op) const
    {
        if (rc != SQLITE_OK)
            throw Error(std::string(op) + " failed: " + sqlite3_errmsg(db_));
    }

    sqlite3*      db_;   // not owned
    sqlite3_stmt* stmt_ = nullptr;
};

class SqliteConnection final : public Connection {
public:
    explicit SqliteConnection(const std::string& path)
    {
        if (sqlite3_open(path.c_str(), &db_) != SQLITE_OK) {
            std::string msg = db_ ? sqlite3_errmsg(db_) : "out of memory";
            sqlite3_close(db_);
            throw Error("cannot open database '" + path + "': " + msg);
        }
        // foreign_keys is OFF by default in SQLite — the schema relies on it.
        // WAL lets a future second process read while we write. busy_timeout
        // retries instead of failing instantly when the file is locked.
        execute("PRAGMA foreign_keys = ON");
        execute("PRAGMA journal_mode = WAL");
        execute("PRAGMA busy_timeout = 5000");
    }

    ~SqliteConnection() override { sqlite3_close(db_); }

    std::unique_ptr<Statement> prepare(const std::string& sql) override
    {
        return std::make_unique<SqliteStatement>(db_, sql);
    }

    void execute(const std::string& sql) override
    {
        char* errmsg = nullptr;
        if (sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &errmsg) != SQLITE_OK) {
            std::string msg = errmsg ? errmsg : "unknown error";
            sqlite3_free(errmsg);
            throw Error("execute failed: " + msg + "\n  sql: " + sql);
        }
    }

    int64_t last_insert_id() override
    {
        return sqlite3_last_insert_rowid(db_);
    }

private:
    sqlite3* db_ = nullptr;
};

} // namespace

std::unique_ptr<Connection> open_sqlite(const std::string& path)
{
    return std::make_unique<SqliteConnection>(path);
}

std::string iso8601_now_utc()
{
    std::time_t now = std::time(nullptr);
    std::tm     utc{};
#ifdef _WIN32
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return buf;
}

namespace {

std::tm local_now_tm()
{
    std::time_t now = std::time(nullptr);
    std::tm     local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    return local;
}

std::string utc_iso_from_time(std::time_t t)
{
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &t);
#else
    gmtime_r(&t, &utc);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return buf;
}

} // namespace

std::string local_date_or_today(const std::string& local_date)
{
    if (!local_date.empty())
        return local_date;
    std::tm local = local_now_tm();
    char buf[16];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d", &local);
    return buf;
}

std::pair<std::string, std::string> local_day_utc_range(const std::string& local_date)
{
    std::string date = local_date_or_today(local_date);
    if (date.size() != 10 || date[4] != '-' || date[7] != '-')
        throw Error("bad date '" + date + "' (expected YYYY-MM-DD)");

    // Midnight LOCAL at the start of the day and of the next day; mktime
    // normalizes out-of-range fields (Jan 32nd -> Feb 1st) and applies the
    // local timezone, giving correct UTC instants even across DST edges.
    std::tm start{};
    start.tm_year  = std::atoi(date.substr(0, 4).c_str()) - 1900;
    start.tm_mon   = std::atoi(date.substr(5, 2).c_str()) - 1;
    start.tm_mday  = std::atoi(date.substr(8, 2).c_str());
    start.tm_isdst = -1;

    std::tm next  = start;
    next.tm_mday += 1;

    std::time_t from = std::mktime(&start);
    std::time_t to   = std::mktime(&next);
    if (from == -1 || to == -1)
        throw Error("unrepresentable date '" + date + "'");

    return { utc_iso_from_time(from), utc_iso_from_time(to) };
}

} // namespace core::db
