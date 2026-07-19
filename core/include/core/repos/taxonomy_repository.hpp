// Brands, categories, suppliers — the catalog grouping layer (v4).
//
// The key operation is find_or_create(name): resolve a client-supplied NAME
// to a row id, creating it if new. Case-insensitive + trimmed so "Pepsi",
// "pepsi", and " Pepsi " are one brand. This is what lets every client pass
// plain text and lets autocomplete converge on one spelling.
//
// Repositories never open transactions — services own them.
#pragma once

#include "core/db/database.hpp"
#include "core/domain.hpp"

#include <optional>
#include <string>
#include <vector>

namespace core {

class BrandRepository {
public:
    explicit BrandRepository(db::Connection& conn) : conn_(conn) {}

    int64_t find_or_create(const std::string& name,
                           const std::string& manufacturer = "");
    std::optional<Brand> find_by_id(int64_t id) const;
    std::vector<Brand>   list() const; // alphabetical

private:
    db::Connection& conn_;
};

class CategoryRepository {
public:
    explicit CategoryRepository(db::Connection& conn) : conn_(conn) {}

    int64_t find_or_create(const std::string& name);
    std::optional<Category> find_by_id(int64_t id) const;
    std::vector<Category>   list() const;

private:
    db::Connection& conn_;
};

class SupplierRepository {
public:
    explicit SupplierRepository(db::Connection& conn) : conn_(conn) {}

    int64_t find_or_create(const std::string& name, const std::string& phone = "");
    std::optional<Supplier> find_by_id(int64_t id) const;
    std::vector<Supplier>   list() const;

private:
    db::Connection& conn_;
};

} // namespace core
