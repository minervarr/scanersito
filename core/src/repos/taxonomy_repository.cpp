#include "core/repos/taxonomy_repository.hpp"

#include "core/util/uuid.hpp"

#include <cctype>

namespace core {

namespace {

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

// Shared find-or-create for a simple (name, uuid, created_at) taxonomy table.
// Case-insensitive match (the NOCASE unique index); the first spelling wins.
int64_t resolve(db::Connection& conn, const char* table, const std::string& raw)
{
    std::string name = trim(raw);
    if (name.empty())
        return 0; // "" = none — callers store NULL

    auto sel = conn.prepare(std::string("SELECT id FROM ") + table +
                            " WHERE name = ? COLLATE NOCASE");
    sel->bind_text(1, name);
    if (sel->step())
        return sel->column_int(0);

    auto ins = conn.prepare(std::string("INSERT INTO ") + table +
                            " (name, uuid, created_at) VALUES (?, ?, ?)");
    ins->bind_text(1, name);
    ins->bind_text(2, uuid4());
    ins->bind_text(3, db::iso8601_now_utc());
    ins->step();
    return conn.last_insert_id();
}

} // namespace

// ---- brands -----------------------------------------------------------------

int64_t BrandRepository::find_or_create(const std::string& name,
                                        const std::string& manufacturer)
{
    int64_t id = resolve(conn_, "brands", name);
    if (id != 0 && !manufacturer.empty()) {
        auto upd = conn_.prepare(
            "UPDATE brands SET manufacturer = ? WHERE id = ? AND manufacturer = ''");
        upd->bind_text(1, manufacturer);
        upd->bind_int(2, id);
        upd->step();
    }
    return id;
}

std::optional<Brand> BrandRepository::find_by_id(int64_t id) const
{
    auto stmt = conn_.prepare(
        "SELECT id, COALESCE(uuid,''), name, manufacturer, created_at "
        "FROM brands WHERE id = ?");
    stmt->bind_int(1, id);
    if (!stmt->step())
        return std::nullopt;
    Brand b;
    b.id           = stmt->column_int(0);
    b.uuid         = stmt->column_text(1);
    b.name         = stmt->column_text(2);
    b.manufacturer = stmt->column_text(3);
    b.created_at   = stmt->column_text(4);
    return b;
}

std::vector<Brand> BrandRepository::list() const
{
    auto stmt = conn_.prepare(
        "SELECT id, COALESCE(uuid,''), name, manufacturer, created_at "
        "FROM brands ORDER BY name COLLATE NOCASE");
    std::vector<Brand> out;
    while (stmt->step()) {
        Brand b;
        b.id           = stmt->column_int(0);
        b.uuid         = stmt->column_text(1);
        b.name         = stmt->column_text(2);
        b.manufacturer = stmt->column_text(3);
        b.created_at   = stmt->column_text(4);
        out.push_back(std::move(b));
    }
    return out;
}

// ---- categories -------------------------------------------------------------

int64_t CategoryRepository::find_or_create(const std::string& name)
{
    return resolve(conn_, "categories", name);
}

std::optional<Category> CategoryRepository::find_by_id(int64_t id) const
{
    auto stmt = conn_.prepare(
        "SELECT id, COALESCE(uuid,''), name, created_at FROM categories WHERE id = ?");
    stmt->bind_int(1, id);
    if (!stmt->step())
        return std::nullopt;
    Category c;
    c.id         = stmt->column_int(0);
    c.uuid       = stmt->column_text(1);
    c.name       = stmt->column_text(2);
    c.created_at = stmt->column_text(3);
    return c;
}

std::vector<Category> CategoryRepository::list() const
{
    auto stmt = conn_.prepare(
        "SELECT id, COALESCE(uuid,''), name, created_at "
        "FROM categories ORDER BY name COLLATE NOCASE");
    std::vector<Category> out;
    while (stmt->step()) {
        Category c;
        c.id         = stmt->column_int(0);
        c.uuid       = stmt->column_text(1);
        c.name       = stmt->column_text(2);
        c.created_at = stmt->column_text(3);
        out.push_back(std::move(c));
    }
    return out;
}

// ---- suppliers --------------------------------------------------------------

int64_t SupplierRepository::find_or_create(const std::string& name,
                                           const std::string& phone)
{
    int64_t id = resolve(conn_, "suppliers", name);
    if (id != 0 && !phone.empty()) {
        auto upd = conn_.prepare(
            "UPDATE suppliers SET phone = ? WHERE id = ? AND phone = ''");
        upd->bind_text(1, phone);
        upd->bind_int(2, id);
        upd->step();
    }
    return id;
}

std::optional<Supplier> SupplierRepository::find_by_id(int64_t id) const
{
    auto stmt = conn_.prepare(
        "SELECT id, COALESCE(uuid,''), name, phone, note, created_at "
        "FROM suppliers WHERE id = ?");
    stmt->bind_int(1, id);
    if (!stmt->step())
        return std::nullopt;
    Supplier s;
    s.id         = stmt->column_int(0);
    s.uuid       = stmt->column_text(1);
    s.name       = stmt->column_text(2);
    s.phone      = stmt->column_text(3);
    s.note       = stmt->column_text(4);
    s.created_at = stmt->column_text(5);
    return s;
}

std::vector<Supplier> SupplierRepository::list() const
{
    auto stmt = conn_.prepare(
        "SELECT id, COALESCE(uuid,''), name, phone, note, created_at "
        "FROM suppliers ORDER BY name COLLATE NOCASE");
    std::vector<Supplier> out;
    while (stmt->step()) {
        Supplier s;
        s.id         = stmt->column_int(0);
        s.uuid       = stmt->column_text(1);
        s.name       = stmt->column_text(2);
        s.phone      = stmt->column_text(3);
        s.note       = stmt->column_text(4);
        s.created_at = stmt->column_text(5);
        out.push_back(std::move(s));
    }
    return out;
}

} // namespace core
