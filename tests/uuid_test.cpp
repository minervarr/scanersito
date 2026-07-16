// UUIDv4 generation — the cross-device identity for the sync era (2b).
#include "harness.hpp"

#include "core/util/uuid.hpp"

#include <cctype>
#include <set>

TEST(uuid_has_v4_format)
{
    std::string u = core::uuid4();
    // 8-4-4-4-12 hex, version nibble '4', variant nibble in [89ab].
    CHECK_EQ(u.size(), static_cast<size_t>(36));
    for (size_t i = 0; i < u.size(); ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23)
            CHECK(u[i] == '-');
        else
            CHECK(std::isxdigit(static_cast<unsigned char>(u[i])) &&
                  !std::isupper(static_cast<unsigned char>(u[i])));
    }
    CHECK(u[14] == '4');
    CHECK(u[19] == '8' || u[19] == '9' || u[19] == 'a' || u[19] == 'b');
}

TEST(uuid_is_unique_across_many_draws)
{
    std::set<std::string> seen;
    for (int i = 0; i < 1000; ++i)
        seen.insert(core::uuid4());
    CHECK_EQ(seen.size(), static_cast<size_t>(1000));
}
