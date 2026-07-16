// ============================================================================
// uuid.hpp — UUIDv4 generation (standard library only).
//
// UUIDs give rows an identity that is unique ACROSS devices, which integer
// autoincrement ids cannot (two offline clients both create "sale 17").
// They are the foundation for the offline-sync phase: local integer PKs stay
// for cheap joins; the uuid is what travels between databases.
// ============================================================================
#pragma once

#include <cstdint>
#include <random>
#include <string>

namespace core {

// Random (version 4) UUID, lowercase "8-4-4-4-12" form.
inline std::string uuid4()
{
    // random_device seeds a fast PRNG once per thread. Not cryptographic —
    // fine for row identity (device tokens get their own generator sizing).
    thread_local std::mt19937_64 rng{std::random_device{}()};
    uint64_t hi = rng();
    uint64_t lo = rng();

    // Stamp version (0b0100 in bits 12-15 of time_hi) and variant (0b10 in
    // the top bits of clock_seq) per RFC 4122.
    hi = (hi & 0xFFFFFFFFFFFF0FFFull) | 0x0000000000004000ull;
    lo = (lo & 0x3FFFFFFFFFFFFFFFull) | 0x8000000000000000ull;

    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(36);
    auto emit = [&](uint64_t v, int nibbles) {
        for (int i = nibbles - 1; i >= 0; --i)
            out.push_back(hex[(v >> (i * 4)) & 0xF]);
    };
    emit(hi >> 32, 8); out.push_back('-');
    emit(hi >> 16, 4); out.push_back('-');
    emit(hi, 4);       out.push_back('-');
    emit(lo >> 48, 4); out.push_back('-');
    emit(lo, 12);
    return out;
}

} // namespace core
