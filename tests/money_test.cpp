// Money: DECIMAL semantics without floats — int64 minor units + currency.
#include "harness.hpp"

#include "core/money.hpp"

#include <stdexcept>

using core::Money;

TEST(money_stores_minor_units_exactly)
{
    Money m = Money::from_minor(350);
    CHECK_EQ(m.minor(), 350);
    CHECK_EQ(m.currency(), std::string("PEN")); // project default currency
}

TEST(money_accepts_explicit_currency)
{
    Money m = Money::from_minor(100, "USD");
    CHECK_EQ(m.currency(), std::string("USD"));
}

TEST(money_addition_is_exact)
{
    // The classic float bug: 0.10 + 0.20 != 0.30. Integers make it exact.
    Money a = Money::from_minor(10);
    Money b = Money::from_minor(20);
    CHECK_EQ((a + b).minor(), 30);
}

TEST(money_multiplies_by_quantity)
{
    // 3 items at S/ 3.50 -> S/ 10.50
    Money unit = Money::from_minor(350);
    CHECK_EQ((unit * 3).minor(), 1050);
}

TEST(money_mixing_currencies_throws)
{
    Money pen = Money::from_minor(100, "PEN");
    Money usd = Money::from_minor(100, "USD");
    CHECK_THROWS(pen + usd, std::invalid_argument);
}

TEST(money_formats_international_style)
{
    // SI/international: comma decimal, space-grouped thousands.
    CHECK_EQ(Money::from_minor(350).to_string(),  std::string("3,50"));
    CHECK_EQ(Money::from_minor(5).to_string(),    std::string("0,05"));
    CHECK_EQ(Money::from_minor(1000).to_string(), std::string("10,00"));
    CHECK_EQ(Money::from_minor(0).to_string(),    std::string("0,00"));
    CHECK_EQ(Money::from_minor(-350).to_string(), std::string("-3,50"));

    CHECK_EQ(Money::from_minor(123450).to_string(),
             std::string("1 234,50"));
    CHECK_EQ(Money::from_minor(100000000).to_string(),
             std::string("1 000 000,00"));
    CHECK_EQ(Money::from_minor(-1234505).to_string(),
             std::string("-12 345,05"));
    CHECK_EQ(Money::from_minor(99999).to_string(), std::string("999,99"));
}

TEST(money_parses_decimal_text)
{
    // What a user types for `price set`: dot AND comma both accepted.
    CHECK_EQ(Money::parse("3.50")->minor(), 350);
    CHECK_EQ(Money::parse("3.5")->minor(),  350);
    CHECK_EQ(Money::parse("3")->minor(),    300);
    CHECK_EQ(Money::parse("0.05")->minor(), 5);
    CHECK_EQ(Money::parse("3,50")->minor(), 350);
    CHECK_EQ(Money::parse("3,5")->minor(),  350);
    CHECK_EQ(Money::parse("0,05")->minor(), 5);
}

TEST(money_parse_rejects_garbage)
{
    CHECK(!Money::parse("abc").has_value());
    CHECK(!Money::parse("").has_value());
    CHECK(!Money::parse("3.505").has_value()); // more precision than céntimos
    CHECK(!Money::parse("-1").has_value());    // prices are never negative
    CHECK(!Money::parse("3.").has_value());
    CHECK(!Money::parse("3,").has_value());
    CHECK(!Money::parse("1 2").has_value());   // grouping is display-only
    CHECK(!Money::parse("3.5,0").has_value()); // two separators
    CHECK(!Money::parse("3,5.0").has_value());
}

TEST(money_equality_compares_amount_and_currency)
{
    CHECK(Money::from_minor(350) == Money::from_minor(350));
    CHECK(!(Money::from_minor(350) == Money::from_minor(351)));
    CHECK(!(Money::from_minor(350, "PEN") == Money::from_minor(350, "USD")));
}
