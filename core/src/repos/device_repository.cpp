#include "core/repos/device_repository.hpp"

#include "core/util/uuid.hpp"

namespace core {

namespace {

Device::Role role_from_db(const std::string& text)
{
    if (text == "register") return Device::Role::Register;
    if (text == "admin")    return Device::Role::Admin;
    return Device::Role::SalePoint;
}

} // namespace

int64_t DeviceRepository::create(const std::string& name, Device::Role role)
{
    auto stmt = conn_.prepare(
        "INSERT INTO devices (name, role, created_at, uuid) VALUES (?, ?, ?, ?)");
    stmt->bind_text(1, name);
    stmt->bind_text(2, to_db_string(role));
    stmt->bind_text(3, db::iso8601_now_utc());
    stmt->bind_text(4, uuid4());
    stmt->step();
    return conn_.last_insert_id();
}

std::optional<Device> DeviceRepository::find_by_name(const std::string& name) const
{
    auto stmt = conn_.prepare(
        "SELECT id, name, role, created_at FROM devices WHERE name = ?");
    stmt->bind_text(1, name);
    if (!stmt->step())
        return std::nullopt;

    Device d;
    d.id         = stmt->column_int(0);
    d.name       = stmt->column_text(1);
    d.role       = role_from_db(stmt->column_text(2));
    d.created_at = stmt->column_text(3);
    return d;
}

} // namespace core
