#include "core/repos/config_repository.hpp"

namespace core {

std::optional<std::string> ConfigRepository::get(const std::string& key) const
{
    auto stmt = conn_.prepare("SELECT value FROM config WHERE key = ?");
    stmt->bind_text(1, key);
    if (!stmt->step())
        return std::nullopt;
    return stmt->column_text(0);
}

void ConfigRepository::set(const std::string& key, const std::string& value)
{
    // Standard SQL upsert (works in SQLite >= 3.24 and PostgreSQL >= 9.5).
    auto stmt = conn_.prepare(
        "INSERT INTO config (key, value) VALUES (?, ?) "
        "ON CONFLICT (key) DO UPDATE SET value = excluded.value");
    stmt->bind_text(1, key);
    stmt->bind_text(2, value);
    stmt->step();
}

} // namespace core
