// The stock ledger. apply() writes the immutable movement row AND updates
// products.stock_cached in the same statement pair — callers wrap it in the
// surrounding service transaction.
#pragma once

#include "core/db/database.hpp"
#include "core/domain.hpp"

namespace core {

class StockRepository {
public:
    explicit StockRepository(db::Connection& conn) : conn_(conn) {}

    // Inserts the movement (created_at is filled here) and adds delta to the
    // product's cached stock.
    void apply(const StockMovement& movement);

    // Sum of all deltas — the ledger's authoritative answer, for audits.
    int64_t ledger_sum(int64_t product_id) const;

private:
    db::Connection& conn_;
};

} // namespace core
