// ============================================================================
// intake_controller.hh — the INGRESO (stock counting) screen as pure logic.
//
// Method A of receiving goods: the seller scans a package to count it. Each
// scan of a known product +1's that product's row; scanning again keeps
// counting. When it's easier to count a box by hand, the seller TYPES the
// number to override the active row's count ("count 11, scan once, type 11").
// An unknown scan flags an inline registration (name/brand/category/price)
// that builds the catalog on the fly. CONFIRMAR writes ONE backend.intake per
// row (a real ledger movement) tagged with the session's supplier.
//
// Like SaleController, this makes every decision and the render layer only
// displays it — so the whole screen is unit-tested without a window. Talks
// only to core::Backend (local or remote, indistinguishable).
// ============================================================================
#pragma once

#include "core/backend.hpp"
#include "core/money.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gui {

class IntakeController {
public:
    enum class StatusKind { Info, Ok, Warn, Error };

    // One product being counted this session.
    struct Row {
        int64_t     product_id = 0;
        std::string barcode;
        std::string name;
        int64_t     count = 0;
    };

    explicit IntakeController(core::Backend& backend) : backend_(backend) {}

    // A barcode arrived. Known product: +1 to its row (creating and activating
    // the row if new). Unknown: remembered as pending_barcode(), and
    // needs_registration() turns true so the view opens the inline form.
    void scan(const std::string& barcode);

    // Register the pending unknown barcode and give it a row (count 1, active).
    // No-op when nothing is pending. Empty brand/category = none.
    void register_and_add(const std::string& name, const std::string& brand,
                          const std::string& category, double size_value,
                          const std::string& size_unit,
                          std::optional<core::Money> price);

    // Override the active row's count by typing: digits build count_edit();
    // commit applies it (0 removes the row); clear/backspace edit the buffer.
    void type_digit(char d);
    void backspace_count();
    void commit_count();
    void clear_count_edit();

    void set_active(size_t row_number); // 1-based; ignored out of range
    void remove(size_t row_number);     // 1-based; ignored out of range

    // The supplier for this whole delivery (optional; tags every movement).
    void set_supplier(const std::string& supplier);

    // Write every row as a backend.intake with the session supplier, then
    // clear the session. No-op (warning) when there is nothing to receive.
    void confirm();
    void cancel();

    // ---- view state (read-only) ----
    const std::vector<Row>& rows() const           { return rows_; }
    size_t                  active_row() const      { return active_; }
    const std::string&      count_edit() const      { return count_edit_; }
    bool                    needs_registration() const { return needs_reg_; }
    const std::string&      pending_barcode() const { return pending_barcode_; }
    const std::string&      supplier() const        { return supplier_; }
    int64_t                 total_units() const;
    std::string             summary() const;
    const std::string&      status() const          { return status_; }
    StatusKind              status_kind() const      { return status_kind_; }

    // Bumped on every session mutation (accepted scan, count edit, confirm,
    // cancel); a refused/pending scan only touches the status.
    uint64_t revision() const { return revision_; }

private:
    void set_status(std::string message, StatusKind kind);
    // Index into rows_ for a product id, or rows_.size() if absent.
    size_t find_row(int64_t product_id) const;

    core::Backend&   backend_;
    std::vector<Row> rows_;
    size_t           active_ = 0;      // 1-based; 0 = none
    std::string      count_edit_;      // digits typed for the active row
    bool             needs_reg_ = false;
    std::string      pending_barcode_;
    std::string      supplier_;
    std::string      status_ = "Escanea para contar el ingreso";
    StatusKind       status_kind_ = StatusKind::Info;
    uint64_t         revision_ = 0;
};

} // namespace gui
