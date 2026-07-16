// Database driver interface + SQLite backend, exercised on :memory:.
#include "harness.hpp"

#include "core/db/database.hpp"

using namespace core::db;

TEST(db_opens_executes_and_queries)
{
    auto conn = open_sqlite(":memory:");
    conn->execute("CREATE TABLE t (id INTEGER PRIMARY KEY, name TEXT, score REAL)");
    conn->execute("INSERT INTO t (name, score) VALUES ('coca', 1.5)");

    auto stmt = conn->prepare("SELECT id, name, score FROM t");
    CHECK(stmt->step()); // one row
    CHECK_EQ(stmt->column_int(0), 1);
    CHECK_EQ(stmt->column_text(1), std::string("coca"));
    CHECK_EQ(stmt->column_double(2), 1.5);
    CHECK(!stmt->step()); // no more rows
}

TEST(db_binds_parameters)
{
    auto conn = open_sqlite(":memory:");
    conn->execute("CREATE TABLE t (a INTEGER, b TEXT, c TEXT)");

    auto ins = conn->prepare("INSERT INTO t (a, b, c) VALUES (?, ?, ?)");
    ins->bind_int(1, 42);
    ins->bind_text(2, "hello");
    ins->bind_null(3);
    CHECK(!ins->step()); // INSERT yields no rows

    auto sel = conn->prepare("SELECT a, b, c FROM t WHERE a = ?");
    sel->bind_int(1, 42);
    CHECK(sel->step());
    CHECK_EQ(sel->column_int(0), 42);
    CHECK_EQ(sel->column_text(1), std::string("hello"));
    CHECK(sel->column_is_null(2));
}

TEST(db_reports_last_insert_id)
{
    auto conn = open_sqlite(":memory:");
    conn->execute("CREATE TABLE t (id INTEGER PRIMARY KEY, x TEXT)");
    conn->execute("INSERT INTO t (x) VALUES ('a')");
    conn->execute("INSERT INTO t (x) VALUES ('b')");
    CHECK_EQ(conn->last_insert_id(), 2);
}

TEST(db_invalid_sql_throws)
{
    auto conn = open_sqlite(":memory:");
    CHECK_THROWS(conn->prepare("SELEKT nonsense"), Error);
    CHECK_THROWS(conn->execute("SELEKT nonsense"), Error);
}

static int64_t count_rows(Connection& conn, const char* table)
{
    auto stmt = conn.prepare(std::string("SELECT COUNT(*) FROM ") + table);
    stmt->step();
    return stmt->column_int(0);
}

TEST(db_transaction_commits)
{
    auto conn = open_sqlite(":memory:");
    conn->execute("CREATE TABLE t (x TEXT)");
    {
        Transaction tx(*conn);
        conn->execute("INSERT INTO t (x) VALUES ('kept')");
        tx.commit();
    }
    CHECK_EQ(count_rows(*conn, "t"), 1);
}

TEST(db_transaction_rolls_back_when_not_committed)
{
    auto conn = open_sqlite(":memory:");
    conn->execute("CREATE TABLE t (x TEXT)");
    {
        Transaction tx(*conn);
        conn->execute("INSERT INTO t (x) VALUES ('discarded')");
        // no commit — e.g. an exception unwound the scope
    }
    CHECK_EQ(count_rows(*conn, "t"), 0);
}

TEST(db_enforces_foreign_keys)
{
    // The SQLite backend must turn foreign_keys ON at open (off by default!).
    auto conn = open_sqlite(":memory:");
    conn->execute("CREATE TABLE parent (id INTEGER PRIMARY KEY)");
    conn->execute("CREATE TABLE child (pid INTEGER REFERENCES parent(id))");
    CHECK_THROWS(conn->execute("INSERT INTO child (pid) VALUES (999)"), Error);
}
