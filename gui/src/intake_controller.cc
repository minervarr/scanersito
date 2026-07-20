#include "intake_controller.hh"

#include <cstdlib>

namespace gui {

void IntakeController::set_status(std::string message, StatusKind kind)
{
    status_      = std::move(message);
    status_kind_ = kind;
}

size_t IntakeController::find_row(int64_t product_id) const
{
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].product_id == product_id)
            return i;
    return rows_.size();
}

void IntakeController::scan(const std::string& barcode)
{
    try {
        auto product = backend_.lookup_product(barcode);
        if (!product) {
            // Unknown: hand off to the inline registration form. Nothing is
            // counted until the seller registers it.
            needs_reg_       = true;
            pending_barcode_ = barcode;
            count_edit_.clear();
            set_status("No registrado: " + barcode + " — registralo",
                       StatusKind::Warn);
            return;
        }

        size_t idx = find_row(product->id);
        if (idx == rows_.size()) {
            rows_.push_back(Row{ product->id, barcode, product->name, 1 });
            idx = rows_.size() - 1;
        } else {
            rows_[idx].count += 1;
        }
        active_ = idx + 1;
        count_edit_.clear(); // a fresh scan starts a fresh count edit
        ++revision_;
        set_status("+ " + product->name + " (" +
                   std::to_string(rows_[idx].count) + ")", StatusKind::Ok);
    } catch (const std::exception& e) {
        set_status(e.what(), StatusKind::Error);
    }
}

void IntakeController::register_and_add(const std::string& name,
                                        const std::string& brand,
                                        const std::string& category,
                                        double size_value,
                                        const std::string& size_unit,
                                        std::optional<core::Money> price)
{
    if (!needs_reg_ || pending_barcode_.empty())
        return;
    try {
        int64_t id = backend_.register_product(name, brand, category, size_value,
                                               size_unit, pending_barcode_, price);
        rows_.push_back(Row{ id, pending_barcode_, name, 1 });
        active_          = rows_.size();
        needs_reg_       = false;
        pending_barcode_.clear();
        count_edit_.clear();
        ++revision_;
        set_status("Registrado: " + name + " (1)", StatusKind::Ok);
    } catch (const core::BackendError& e) {
        set_status(e.what(), StatusKind::Error);
    }
}

void IntakeController::type_digit(char d)
{
    if (active_ == 0 || d < '0' || d > '9')
        return;
    if (count_edit_.size() < 5) // nobody receives 100 000 units in one row
        count_edit_.push_back(d);
}

void IntakeController::backspace_count()
{
    if (!count_edit_.empty())
        count_edit_.pop_back();
}

void IntakeController::clear_count_edit()
{
    count_edit_.clear();
}

void IntakeController::commit_count()
{
    if (active_ == 0 || count_edit_.empty())
        return;
    int64_t n = std::strtoll(count_edit_.c_str(), nullptr, 10);
    count_edit_.clear();
    if (n <= 0) {
        remove(active_); // typing 0 drops the row
        return;
    }
    rows_[active_ - 1].count = n;
    ++revision_;
    set_status(rows_[active_ - 1].name + ": " + std::to_string(n),
               StatusKind::Ok);
}

void IntakeController::set_active(size_t row_number)
{
    if (row_number < 1 || row_number > rows_.size())
        return;
    active_ = row_number;
    count_edit_.clear(); // editing a different row starts fresh
}

void IntakeController::remove(size_t row_number)
{
    if (row_number < 1 || row_number > rows_.size())
        return;
    rows_.erase(rows_.begin() + (row_number - 1));
    // Keep active_ pointing at a valid row (or none).
    if (rows_.empty())
        active_ = 0;
    else if (active_ >= row_number && active_ > 1)
        active_ -= 1;
    else if (active_ > rows_.size())
        active_ = rows_.size();
    count_edit_.clear();
    ++revision_;
}

void IntakeController::set_supplier(const std::string& supplier)
{
    supplier_ = supplier;
}

void IntakeController::confirm()
{
    if (rows_.empty()) {
        set_status("Nada que ingresar todavia", StatusKind::Warn);
        return;
    }
    try {
        int64_t units = 0;
        for (const Row& r : rows_) {
            backend_.intake(r.barcode, r.count, "ingreso", std::nullopt, supplier_);
            units += r.count;
        }
        set_status("INGRESO: " + std::to_string(units) + " unidad(es) en " +
                   std::to_string(rows_.size()) + " producto(s)", StatusKind::Ok);
        rows_.clear();
        active_ = 0;
        count_edit_.clear();
        supplier_.clear();
        ++revision_;
    } catch (const core::BackendError& e) {
        // Some rows may already be in; keep the session so the seller can see
        // what happened and retry the rest.
        set_status(std::string("Error al ingresar: ") + e.what(),
                   StatusKind::Error);
    }
}

void IntakeController::cancel()
{
    rows_.clear();
    active_ = 0;
    count_edit_.clear();
    supplier_.clear();
    needs_reg_ = false;
    pending_barcode_.clear();
    ++revision_;
    set_status("Ingreso cancelado", StatusKind::Warn);
}

int64_t IntakeController::total_units() const
{
    int64_t n = 0;
    for (const Row& r : rows_)
        n += r.count;
    return n;
}

std::string IntakeController::summary() const
{
    std::string s;
    for (size_t i = 0; i < rows_.size(); ++i) {
        if (i)
            s += ", ";
        s += std::to_string(rows_[i].count) + " " + rows_[i].name;
    }
    return s;
}

} // namespace gui
