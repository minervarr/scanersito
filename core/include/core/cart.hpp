// ============================================================================
// cart.hpp — client-side sale state. Pure logic: no database, no network.
//
// Every client (CLI, future GUI/phone) keeps the sale being built HERE, on
// the client, while scanning. Prices and names are snapshotted at scan time
// (what the customer saw is what gets charged). Completing the sale submits
// the whole cart in one atomic Backend::record_sale call — there is no
// server-side "open sale" that could leak if a client crashes mid-sale.
// ============================================================================
#pragma once

#include "core/domain.hpp"
#include "core/money.hpp"

#include <stdexcept>
#include <string>
#include <vector>

namespace core {

struct CartLine {
    int64_t     product_id = 0;
    std::string barcode;
    std::string product_name;   // snapshot
    std::string size_text;      // "350 ml", display only
    int64_t     quantity = 0;
    Money       unit_price;     // snapshot
    int64_t     stock_at_scan = 0;

    Money line_total() const { return unit_price * quantity; }
};

class Cart {
public:
    struct AddOutcome {
        const CartLine& line;
        bool            stock_warning; // wanted more than the shelf has (allowed)
    };

    // `product` comes fresh from the backend (live price/stock). Throws
    // std::invalid_argument if it has no price — callers resolve that first.
    AddOutcome add(const Product& product, const std::string& barcode,
                   int64_t quantity = 1)
    {
        if (!product.current_price)
            throw std::invalid_argument("product '" + product.name + "' has no price");
        if (quantity < 1)
            throw std::invalid_argument("quantity must be >= 1");

        CartLine* line = find(product.id);
        if (line) {
            line->quantity += quantity;
            line->stock_at_scan = product.stock_cached; // freshest reading
        } else {
            CartLine fresh;
            fresh.product_id    = product.id;
            fresh.barcode       = barcode;
            fresh.product_name  = product.name;
            fresh.size_text     = format_size(product);
            fresh.quantity      = quantity;
            fresh.unit_price    = *product.current_price;
            fresh.stock_at_scan = product.stock_cached;
            lines_.push_back(std::move(fresh));
            line = &lines_.back();
        }
        return { *line, line->stock_at_scan < line->quantity };
    }

    // Line numbers are 1-based, matching what the UI displays.
    void set_quantity(size_t line_number, int64_t quantity)
    {
        if (quantity < 1)
            throw std::invalid_argument("quantity must be >= 1");
        at(line_number).quantity = quantity;
    }

    void remove(size_t line_number)
    {
        at(line_number); // bounds check
        lines_.erase(lines_.begin() + static_cast<ptrdiff_t>(line_number - 1));
    }

    const std::vector<CartLine>& lines() const { return lines_; }
    bool empty() const { return lines_.empty(); }

    Money total() const
    {
        Money sum;
        for (const CartLine& l : lines_)
            sum = Money::from_minor(sum.minor() + l.line_total().minor(),
                                    l.unit_price.currency());
        return sum;
    }

private:
    CartLine* find(int64_t product_id)
    {
        for (CartLine& l : lines_)
            if (l.product_id == product_id)
                return &l;
        return nullptr;
    }

    CartLine& at(size_t line_number)
    {
        if (line_number < 1 || line_number > lines_.size())
            throw std::out_of_range("no line " + std::to_string(line_number));
        return lines_[line_number - 1];
    }

    static std::string format_size(const Product& p)
    {
        if (p.size_value == 0 || p.size_unit.empty())
            return "";
        // Trim trailing zeros so "350.000000" prints as "350".
        std::string v = std::to_string(p.size_value);
        v.erase(v.find_last_not_of('0') + 1);
        if (!v.empty() && v.back() == '.')
            v.pop_back();
        return v + " " + p.size_unit;
    }

    std::vector<CartLine> lines_;
};

} // namespace core
