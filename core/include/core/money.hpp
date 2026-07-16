// ============================================================================
// money.hpp — exact-arithmetic money value type.
//
// DECIMAL semantics without floating point: the amount is an int64 count of
// minor units (céntimos for PEN) plus an ISO 4217 currency code. SQLite
// stores the minor units as INTEGER; a future PostgreSQL backend maps them
// to NUMERIC. Floats never touch a price anywhere in this codebase.
// ============================================================================
#pragma once

#include <cctype>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>

namespace core {

class Money {
public:
    static constexpr const char* DEFAULT_CURRENCY = "PEN";
    static constexpr int         MINOR_PER_MAJOR  = 100; // céntimos per sol

    Money() : minor_(0), currency_(DEFAULT_CURRENCY) {}

    static Money from_minor(int64_t minor, std::string currency = DEFAULT_CURRENCY)
    {
        Money m;
        m.minor_    = minor;
        m.currency_ = std::move(currency);
        return m;
    }

    // Parse user-typed decimal text ("3.50", "3.5", "3") into money.
    // Rejects anything else: negatives, extra precision, trailing dot,
    // stray characters. Returns nullopt rather than guessing.
    static std::optional<Money> parse(const std::string& text,
                                      std::string currency = DEFAULT_CURRENCY)
    {
        if (text.empty()) return std::nullopt;

        std::string::size_type dot = text.find('.');
        std::string whole = (dot == std::string::npos) ? text : text.substr(0, dot);
        std::string frac  = (dot == std::string::npos) ? ""   : text.substr(dot + 1);

        if (whole.empty() || frac.size() > 2) return std::nullopt;
        if (dot != std::string::npos && frac.empty()) return std::nullopt; // "3."

        for (char c : whole)
            if (!std::isdigit(static_cast<unsigned char>(c))) return std::nullopt;
        for (char c : frac)
            if (!std::isdigit(static_cast<unsigned char>(c))) return std::nullopt;

        // Overflow guard: prices way beyond any real-world value are input
        // errors, not amounts. 15 digits of soles is already absurd.
        if (whole.size() > 15) return std::nullopt;

        int64_t minor = std::stoll(whole) * MINOR_PER_MAJOR;
        if (frac.size() == 1)      minor += (frac[0] - '0') * 10;
        else if (frac.size() == 2) minor += (frac[0] - '0') * 10 + (frac[1] - '0');

        return from_minor(minor, std::move(currency));
    }

    int64_t            minor()    const { return minor_; }
    const std::string& currency() const { return currency_; }

    // "3.50", "-3.50", "0.05" — no currency symbol; display layers add it.
    std::string to_string() const
    {
        int64_t abs   = minor_ < 0 ? -minor_ : minor_;
        int64_t whole = abs / MINOR_PER_MAJOR;
        int64_t cents = abs % MINOR_PER_MAJOR;
        std::string s = minor_ < 0 ? "-" : "";
        s += std::to_string(whole);
        s += '.';
        s += static_cast<char>('0' + cents / 10);
        s += static_cast<char>('0' + cents % 10);
        return s;
    }

    Money operator+(const Money& rhs) const
    {
        require_same_currency(rhs);
        return from_minor(minor_ + rhs.minor_, currency_);
    }

    Money operator-(const Money& rhs) const
    {
        require_same_currency(rhs);
        return from_minor(minor_ - rhs.minor_, currency_);
    }

    Money operator*(int64_t quantity) const
    {
        return from_minor(minor_ * quantity, currency_);
    }

    bool operator==(const Money& rhs) const
    {
        return minor_ == rhs.minor_ && currency_ == rhs.currency_;
    }
    bool operator!=(const Money& rhs) const { return !(*this == rhs); }

private:
    void require_same_currency(const Money& rhs) const
    {
        if (currency_ != rhs.currency_)
            throw std::invalid_argument("Money currency mismatch: " + currency_ +
                                        " vs " + rhs.currency_);
    }

    int64_t     minor_;
    std::string currency_;
};

} // namespace core
