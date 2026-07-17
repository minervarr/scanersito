#include "sale_controller.hh"

namespace gui {

void SaleController::set_status(std::string message, StatusKind kind)
{
    status_      = std::move(message);
    status_kind_ = kind;
}

void SaleController::scan(const std::string& barcode)
{
    try {
        auto product = backend_.lookup_product(barcode);
        if (!product) {
            set_status("No registrado: " + barcode +
                       " (registra con el telefono o el CLI)", StatusKind::Warn);
            return;
        }
        if (!product->is_active) {
            set_status("Retirado del catalogo: " + product->name, StatusKind::Warn);
            return;
        }
        if (!product->current_price) {
            set_status("Sin precio: " + product->name +
                       " (usa 'price set' en el CLI)", StatusKind::Warn);
            return;
        }

        auto out = cart_.add(*product, barcode);
        ++revision_;
        for (size_t i = 0; i < cart_.lines().size(); ++i)
            if (cart_.lines()[i].product_id == product->id)
                last_added_line_ = i + 1;
        if (out.stock_warning)
            set_status(product->name + " — stock " +
                       std::to_string(product->stock_cached) +
                       ", se vende igual", StatusKind::Warn);
        else
            set_status("+ " + product->name, StatusKind::Ok);
    } catch (const core::BackendError& e) {
        set_status(e.what(), StatusKind::Error);
    } catch (const std::exception& e) {
        set_status(e.what(), StatusKind::Error);
    }
}

void SaleController::inc_line(size_t line_number)
{
    if (line_number < 1 || line_number > cart_.lines().size())
        return;
    cart_.set_quantity(line_number, cart_.lines()[line_number - 1].quantity + 1);
    ++revision_;
}

void SaleController::dec_line(size_t line_number)
{
    if (line_number < 1 || line_number > cart_.lines().size())
        return;
    int64_t q = cart_.lines()[line_number - 1].quantity;
    if (q > 1)
        cart_.set_quantity(line_number, q - 1);
    else {
        cart_.remove(line_number);
        if (last_added_line_ > cart_.lines().size())
            last_added_line_ = 0; // the marked row no longer exists
    }
    ++revision_;
}

void SaleController::pay(const std::string& payment_code)
{
    if (cart_.empty()) {
        set_status("Nada escaneado todavia", StatusKind::Warn);
        return;
    }

    core::SaleRequest request;
    request.payment_code = payment_code;
    for (const auto& l : cart_.lines()) {
        core::SalesService::RecordedItem item;
        item.product_id   = l.product_id;
        item.product_name = l.product_name;
        item.quantity     = l.quantity;
        item.unit_price   = l.unit_price;
        request.items.push_back(std::move(item));
    }

    try {
        auto receipt = backend_.record_sale(request);
        cart_            = core::Cart{};
        ++revision_;
        last_added_line_ = 0;
        thanks_timer_    = kThanksSeconds;
        thanks_total_    = receipt.sale.total;
        set_status("VENTA #" + std::to_string(receipt.sale.id) + " cobrada",
                   StatusKind::Ok);
    } catch (const core::BackendError& e) {
        set_status(e.what(), StatusKind::Error); // cart intact — retry/cancel
    }
}

void SaleController::cancel()
{
    if (!cart_.empty()) {
        cart_ = core::Cart{};
        ++revision_;
        last_added_line_ = 0;
        set_status("Venta cancelada", StatusKind::Warn);
    }
}

void SaleController::tick(float dt_seconds)
{
    if (thanks_timer_ > 0.0f)
        thanks_timer_ -= dt_seconds;
}

} // namespace gui
