// ============================================================================
// csv_catalog.hpp — the spreadsheet bridge (LibreOffice / Excel).
//
// The bulk-editing surface for the catalog: export the products to a CSV,
// edit it in a spreadsheet (change prices, add rows, fill the "ingreso"
// column from a delivery receipt), import it back. Format is
// semicolon-separated with comma decimals — what a Spanish-locale
// spreadsheet produces by default, so it round-trips without locale fights.
//
// Import NEVER touches the database directly: every row flows through
// core::Backend (register / update / set_price / intake), so stock changes
// stay ledger movements with cost history, receipts stay immutable, and the
// same code works against a local DB OR a remote server unchanged.
//
// Columns (header row, in this exact order):
//   codigo;nombre;marca;categoria;tamano;unidad;precio;stock;ingreso;
//   costo_unit;proveedor
//     codigo     barcode — the row's identity (required)
//     marca      brand name (v4, resolved to a brand row; blank = none)
//     categoria  category name (v4, resolved to a category row; blank = none)
//     precio     selling price, comma decimal ("5,30"); blank = leave as-is
//     stock      READ-ONLY (export shows it; import ignores it — stock only
//                changes via ingreso, which is honest accounting)
//     ingreso    units received in THIS delivery; blank/0 = none
//     costo_unit purchase cost per unit for the ingreso (optional)
//     proveedor  supplier name for the ingreso (v4, resolved to a row; optional)
// ============================================================================
#pragma once

#include <string>
#include <vector>

namespace core {

class Backend;

namespace csv {

// One CSV text (UTF-8) with the header + one row per active product.
std::string export_catalog(Backend& backend);

// What an import did (or, in preview, WOULD do) + error surfacing.
struct ImportReport {
    int registered = 0; // new products created
    int updated    = 0; // existing products whose name/brand/size changed
    int priced     = 0; // price changes applied
    int intakes    = 0; // ingreso rows that added stock
    std::vector<std::string> errors;  // "linea N: <reason>", row skipped
    std::vector<std::string> changes; // one human line per row that changes
};

// Apply `csv_text` through the backend. Malformed rows are collected in
// `errors` and skipped; the rest still apply (a typo can't abort the batch).
// `apply == false` is a dry-run: nothing is written, but the counts and the
// `changes` summary are computed exactly as a real import would — the
// "confirm before writing" safety check for bulk edits.
ImportReport import_catalog(Backend& backend, const std::string& csv_text,
                            bool apply = true);

} // namespace csv
} // namespace core
