// Key/value project configuration (currency, device identity, ...).
#pragma once

#include "core/db/database.hpp"

#include <optional>
#include <string>

namespace core {

class ConfigRepository {
public:
    explicit ConfigRepository(db::Connection& conn) : conn_(conn) {}

    std::optional<std::string> get(const std::string& key) const;
    void set(const std::string& key, const std::string& value); // upsert

private:
    db::Connection& conn_;
};

} // namespace core
