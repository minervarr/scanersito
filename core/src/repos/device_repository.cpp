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

namespace {

std::optional<Device> read_device(db::Statement& stmt)
{
    if (!stmt.step())
        return std::nullopt;

    Device d;
    d.id         = stmt.column_int(0);
    d.name       = stmt.column_text(1);
    d.role       = role_from_db(stmt.column_text(2));
    d.created_at = stmt.column_text(3);
    d.uuid       = stmt.column_text(4);
    d.token      = stmt.column_text(5);
    return d;
}

constexpr const char* DEVICE_COLUMNS =
    "id, name, role, created_at, COALESCE(uuid, ''), COALESCE(token, '')";

} // namespace

std::optional<Device> DeviceRepository::find_by_name(const std::string& name) const
{
    auto stmt = conn_.prepare(std::string("SELECT ") + DEVICE_COLUMNS +
                              " FROM devices WHERE name = ?");
    stmt->bind_text(1, name);
    return read_device(*stmt);
}

void DeviceRepository::set_token(int64_t device_id, const std::string& token)
{
    auto stmt = conn_.prepare("UPDATE devices SET token = ? WHERE id = ?");
    stmt->bind_text(1, token);
    stmt->bind_int(2, device_id);
    stmt->step();
}

std::optional<Device> DeviceRepository::find_by_token(const std::string& token) const
{
    if (token.empty())
        return std::nullopt; // never match devices that have no token
    auto stmt = conn_.prepare(std::string("SELECT ") + DEVICE_COLUMNS +
                              " FROM devices WHERE token = ?");
    stmt->bind_text(1, token);
    return read_device(*stmt);
}

} // namespace core
