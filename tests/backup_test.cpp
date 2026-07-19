// Backups: VACUUM INTO snapshots that must themselves be valid databases.
#include "harness.hpp"

#include "core/db/backup.hpp"
#include "core/db/database.hpp"
#include "core/db/migrator.hpp"
#include "core/repos/product_repository.hpp"

#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace {

// A real ON-DISK database with one product (VACUUM INTO needs a file).
struct TempDb {
    fs::path dir;
    fs::path db;

    TempDb()
    {
        dir = fs::temp_directory_path() / "scanersito_backup_test";
        fs::remove_all(dir);
        fs::create_directories(dir);
        db = dir / "shop.db";

        auto conn = core::db::open_sqlite(db.string());
        core::db::migrate(*conn);
        core::ProductRepository(*conn).create("Respaldado", "", 0, "");
    }

    ~TempDb() { fs::remove_all(dir); }
};

} // namespace

TEST(backup_now_creates_a_valid_snapshot)
{
    TempDb t;
    std::string backups = (t.dir / "backups").string();

    std::string path = core::db::backup_now(t.db.string(), backups);
    CHECK(fs::exists(path));

    auto copy = core::db::open_sqlite(path);
    CHECK_EQ(core::db::schema_version(*copy), 4);
    auto stmt = copy->prepare("SELECT COUNT(*) FROM products");
    stmt->step();
    CHECK_EQ(stmt->column_int(0), 1); // the data made it into the snapshot
}

TEST(backup_prunes_to_newest_seven)
{
    TempDb t;
    fs::path backups = t.dir / "backups";
    fs::create_directories(backups);

    // Nine pretend old backups (name order == age order by construction).
    for (int i = 10; i < 19; ++i) {
        std::ofstream((backups / ("scanersito-202601" + std::to_string(i) +
                                  "-000000.db")).string())
            << "old";
    }

    core::db::backup_now(t.db.string(), backups.string()); // makes the 10th

    int count = 0;
    for (const auto& e : fs::directory_iterator(backups))
        if (e.path().filename().string().rfind("scanersito-", 0) == 0)
            ++count;
    CHECK_EQ(count, 7);
}
