// Cart: client-side sale state. Pure logic — no database, no network.
// This is what every client (CLI now, GUI/phone later) runs locally while
// scanning; completing the sale submits the cart in one atomic request.
#include "harness.hpp"

#include "core/cart.hpp"

#include <stdexcept>

using namespace core;

static Product priced(int64_t id, const char* name, int64_t price_minor,
                      int64_t stock)
{
    Product p;
    p.id            = id;
    p.name          = name;
    p.current_price = Money::from_minor(price_minor);
    p.stock_cached  = stock;
    return p;
}

TEST(cart_add_creates_line_with_snapshot)
{
    Cart cart;
    auto out = cart.add(priced(1, "Coca-Cola", 350, 10), "7750049013952");

    CHECK_EQ(cart.lines().size(), static_cast<size_t>(1));
    CHECK_EQ(out.line.quantity, 1);
    CHECK_EQ(out.line.unit_price.minor(), 350);
    CHECK_EQ(out.line.product_name, std::string("Coca-Cola"));
    CHECK_EQ(cart.total().minor(), 350);
    CHECK(!out.stock_warning);
}

TEST(cart_same_product_accumulates)
{
    Cart cart;
    cart.add(priced(1, "Coca-Cola", 350, 10), "7750049013952");
    auto out = cart.add(priced(1, "Coca-Cola", 350, 10), "7750049013952");

    CHECK_EQ(cart.lines().size(), static_cast<size_t>(1));
    CHECK_EQ(out.line.quantity, 2);
    CHECK_EQ(cart.total().minor(), 700);
}

TEST(cart_different_products_get_own_lines)
{
    Cart cart;
    cart.add(priced(1, "Coca-Cola", 350, 10), "7750049013952");
    cart.add(priced(2, "Pan", 50, 30), "22222222");

    CHECK_EQ(cart.lines().size(), static_cast<size_t>(2));
    CHECK_EQ(cart.total().minor(), 400);
}

TEST(cart_warns_when_quantity_exceeds_stock)
{
    Cart cart;
    auto ok = cart.add(priced(1, "Coca-Cola", 350, 1), "7750049013952");
    CHECK(!ok.stock_warning); // 1 wanted, 1 on the shelf

    auto warn = cart.add(priced(1, "Coca-Cola", 350, 1), "7750049013952");
    CHECK(warn.stock_warning); // 2 wanted, 1 on the shelf — allowed anyway
}

TEST(cart_set_quantity_and_remove_by_line_number)
{
    Cart cart;
    cart.add(priced(1, "Coca-Cola", 350, 10), "7750049013952");
    cart.add(priced(2, "Pan", 50, 30), "22222222");

    cart.set_quantity(2, 4); // 1-based line numbers, like the CLI display
    CHECK_EQ(cart.total().minor(), 350 + 200);

    cart.remove(2);
    CHECK_EQ(cart.lines().size(), static_cast<size_t>(1));
    CHECK_EQ(cart.total().minor(), 350);
}

TEST(cart_rejects_unpriced_product_and_bad_line_numbers)
{
    Cart cart;
    Product no_price;
    no_price.id   = 9;
    no_price.name = "Misterio";
    CHECK_THROWS(cart.add(no_price, "123456"), std::invalid_argument);

    cart.add(priced(1, "Coca-Cola", 350, 10), "7750049013952");
    CHECK_THROWS(cart.set_quantity(2, 1), std::out_of_range);
    CHECK_THROWS(cart.remove(0), std::out_of_range);
    CHECK_THROWS(cart.set_quantity(1, 0), std::invalid_argument);
}

TEST(cart_empty_state)
{
    Cart cart;
    CHECK(cart.empty());
    CHECK_EQ(cart.total().minor(), 0);
    cart.add(priced(1, "Coca-Cola", 350, 10), "7750049013952");
    CHECK(!cart.empty());
}
