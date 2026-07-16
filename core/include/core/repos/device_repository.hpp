// Devices: each app instance acting on the inventory (this CLI, future
// phones/sale points in the client-server phase).
#pragma once

#include "core/db/database.hpp"
#include "core/domain.hpp"

#include <optional>
#include <string>

namespace core {

class DeviceRepository {
public:
    explicit DeviceRepository(db::Connection& conn) : conn_(conn) {}

    int64_t create(const std::string& name, Device::Role role);
    std::optional<Device> find_by_name(const std::string& name) const;

private:
    db::Connection& conn_;
};

} // namespace core
