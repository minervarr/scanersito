#include "core/db/backup.hpp"

#include "core/db/database.hpp"

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <vector>

namespace fs = std::filesystem;

namespace core::db {

std::string backup_now(const std::string& db_path,
                       const std::string& backup_dir, int keep_newest)
{
    fs::create_directories(backup_dir);

    // scanersito-YYYYMMDD-HHMMSS.db — lexicographic order == age order,
    // which is what the pruning below relies on.
    std::time_t now = std::time(nullptr);
    std::tm     local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char stamp[32];
    std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local);

    fs::path target = fs::path(backup_dir) / ("scanersito-" + std::string(stamp) + ".db");
    fs::remove(target); // same-second rerun: VACUUM INTO refuses to overwrite

    // Own connection: no interference with the server's; VACUUM INTO writes
    // a compacted, consistent copy. Single quotes in the path are escaped
    // per SQL ('' = literal quote).
    std::string sql_path = target.string();
    std::string escaped;
    for (char c : sql_path) {
        escaped += c;
        if (c == '\'') escaped += '\'';
    }
    auto conn = open_sqlite(db_path);
    conn->execute("VACUUM INTO '" + escaped + "'");

    // Prune: keep the newest N snapshots.
    std::vector<std::string> snapshots;
    for (const auto& entry : fs::directory_iterator(backup_dir)) {
        std::string name = entry.path().filename().string();
        if (name.rfind("scanersito-", 0) == 0 && entry.path().extension() == ".db")
            snapshots.push_back(entry.path().string());
    }
    std::sort(snapshots.begin(), snapshots.end()); // oldest first
    while (snapshots.size() > static_cast<size_t>(keep_newest)) {
        fs::remove(snapshots.front());
        snapshots.erase(snapshots.begin());
    }

    return target.string();
}

} // namespace core::db
