// ============================================================================
// barcode.hpp — tiny, fully offline EAN/UPC parser.
//
// Takes the raw bytes of a scanner HID report (or a plain string), pulls out
// the ASCII barcode text, and derives everything that can be derived from the
// digits alone — no network, no files, no database:
//
//   * symbology by length          (EAN-8 / UPC-A / EAN-13 / GTIN-14)
//   * GS1 prefix -> country/region (hardcoded official GS1 prefix table)
//   * check digit validation       (GS1 mod-10 algorithm)
//
// Deliberately NOT done: splitting the middle digits into manufacturer vs
// product. That boundary is variable-length and only the GS1 licence database
// knows where it falls, so we print the middle digits as one "Company+Item"
// field instead of inventing a split.
//
// Header-only, C++17, zero dependencies beyond the standard library.
// ============================================================================
#pragma once

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <string>

namespace barcode {

// ---------------------------------------------------------------------------
// GS1 prefix -> country/region table.
//
// The first 3 digits of an EAN-13 (and of a UPC-A once you prepend its
// implicit leading 0) form the "GS1 prefix": it identifies the GS1 member
// organisation that issued the company's number — usually, but not always,
// the country where the company registered (NOT where the product was made).
//
// This is the official GS1 allocation list, expressed as inclusive ranges
// to keep it compact (e.g. one entry covers 300-379 France). Gaps in the
// numbering are simply unassigned/reserved and fall through to "Unknown".
// ---------------------------------------------------------------------------
struct Gs1Range {
    uint16_t    lo, hi;   // inclusive 3-digit prefix range
    const char* region;
};

inline constexpr Gs1Range GS1_PREFIXES[] = {
    {   0,  19, "US & Canada" },
    {  20,  29, "Restricted circulation (in-store use)" },
    {  30,  39, "US (drugs / NDC)" },
    {  40,  49, "Restricted circulation (company internal)" },
    {  50,  59, "US coupons (GS1 US reserved)" },
    {  60, 139, "US & Canada" },
    { 200, 299, "Restricted circulation (in-store use)" },
    { 300, 379, "France & Monaco" },
    { 380, 380, "Bulgaria" },
    { 383, 383, "Slovenia" },
    { 385, 385, "Croatia" },
    { 387, 387, "Bosnia & Herzegovina" },
    { 389, 389, "Montenegro" },
    { 390, 390, "Kosovo" },
    { 400, 440, "Germany" },
    { 450, 459, "Japan" },
    { 460, 469, "Russia" },
    { 470, 470, "Kyrgyzstan" },
    { 471, 471, "Taiwan" },
    { 474, 474, "Estonia" },
    { 475, 475, "Latvia" },
    { 476, 476, "Azerbaijan" },
    { 477, 477, "Lithuania" },
    { 478, 478, "Uzbekistan" },
    { 479, 479, "Sri Lanka" },
    { 480, 480, "Philippines" },
    { 481, 481, "Belarus" },
    { 482, 482, "Ukraine" },
    { 483, 483, "Turkmenistan" },
    { 484, 484, "Moldova" },
    { 485, 485, "Armenia" },
    { 486, 486, "Georgia" },
    { 487, 487, "Kazakhstan" },
    { 488, 488, "Tajikistan" },
    { 489, 489, "Hong Kong" },
    { 490, 499, "Japan" },
    { 500, 509, "United Kingdom" },
    { 520, 521, "Greece" },
    { 528, 528, "Lebanon" },
    { 529, 529, "Cyprus" },
    { 530, 530, "Albania" },
    { 531, 531, "North Macedonia" },
    { 535, 535, "Malta" },
    { 539, 539, "Ireland" },
    { 540, 549, "Belgium & Luxembourg" },
    { 560, 560, "Portugal" },
    { 569, 569, "Iceland" },
    { 570, 579, "Denmark, Faroe Islands & Greenland" },
    { 590, 590, "Poland" },
    { 594, 594, "Romania" },
    { 599, 599, "Hungary" },
    { 600, 601, "South Africa" },
    { 603, 603, "Ghana" },
    { 604, 604, "Senegal" },
    { 605, 605, "Uganda" },
    { 608, 608, "Bahrain" },
    { 609, 609, "Mauritius" },
    { 611, 611, "Morocco" },
    { 613, 613, "Algeria" },
    { 615, 615, "Nigeria" },
    { 616, 616, "Kenya" },
    { 617, 617, "Cameroon" },
    { 618, 618, "Cote d'Ivoire" },
    { 619, 619, "Tunisia" },
    { 620, 620, "Tanzania" },
    { 621, 621, "Syria" },
    { 622, 622, "Egypt" },
    { 623, 623, "Brunei" },
    { 624, 624, "Libya" },
    { 625, 625, "Jordan" },
    { 626, 626, "Iran" },
    { 627, 627, "Kuwait" },
    { 628, 628, "Saudi Arabia" },
    { 629, 629, "United Arab Emirates" },
    { 630, 630, "Qatar" },
    { 640, 649, "Finland" },
    { 690, 699, "China" },
    { 700, 709, "Norway" },
    { 729, 729, "Israel" },
    { 730, 739, "Sweden" },
    { 740, 740, "Guatemala" },
    { 741, 741, "El Salvador" },
    { 742, 742, "Honduras" },
    { 743, 743, "Nicaragua" },
    { 744, 744, "Costa Rica" },
    { 745, 745, "Panama" },
    { 746, 746, "Dominican Republic" },
    { 750, 750, "Mexico" },
    { 754, 755, "Canada" },
    { 759, 759, "Venezuela" },
    { 760, 769, "Switzerland & Liechtenstein" },
    { 770, 771, "Colombia" },
    { 773, 773, "Uruguay" },
    { 775, 775, "Peru" },
    { 777, 777, "Bolivia" },
    { 778, 779, "Argentina" },
    { 780, 780, "Chile" },
    { 784, 784, "Paraguay" },
    { 786, 786, "Ecuador" },
    { 789, 790, "Brazil" },
    { 800, 839, "Italy, San Marino & Vatican City" },
    { 840, 849, "Spain & Andorra" },
    { 850, 850, "Cuba" },
    { 858, 858, "Slovakia" },
    { 859, 859, "Czechia" },
    { 860, 860, "Serbia" },
    { 865, 865, "Mongolia" },
    { 867, 867, "North Korea" },
    { 868, 869, "Turkey" },
    { 870, 879, "Netherlands" },
    { 880, 880, "South Korea" },
    { 883, 883, "Myanmar" },
    { 884, 884, "Cambodia" },
    { 885, 885, "Thailand" },
    { 888, 888, "Singapore" },
    { 890, 890, "India" },
    { 893, 893, "Vietnam" },
    { 894, 894, "Bangladesh" },
    { 896, 896, "Pakistan" },
    { 899, 899, "Indonesia" },
    { 900, 919, "Austria" },
    { 930, 939, "Australia" },
    { 940, 949, "New Zealand" },
    { 950, 950, "GS1 Global Office" },
    { 951, 951, "EPC general identifier" },
    { 955, 955, "Malaysia" },
    { 958, 958, "Macau" },
    { 960, 969, "GS1 Global Office (GTIN-8 allocations)" },
    { 977, 977, "Serial publications (ISSN)" },
    { 978, 979, "Bookland (ISBN)" },
    { 980, 980, "Refund receipts" },
    { 981, 984, "GS1 coupon identification" },
    { 990, 999, "GS1 coupon identification" },
};

// Look up a 3-digit GS1 prefix in the table above.
inline const char* gs1_region(int prefix)
{
    for (const Gs1Range& r : GS1_PREFIXES)
        if (prefix >= r.lo && prefix <= r.hi)
            return r.region;
    return "Unknown / reserved prefix";
}

// ---------------------------------------------------------------------------
// GS1 check digit (mod-10, a.k.a. "Luhn-like" but with fixed 3/1 weights).
//
// Works identically for EAN-8, UPC-A, EAN-13 and GTIN-14 because the weights
// are anchored at the RIGHT end: walking leftward from the digit just before
// the check digit, weights alternate 3, 1, 3, 1, ...  The check digit is
// whatever brings the weighted sum up to the next multiple of 10.
//
// Input: the full code INCLUDING its check digit (we ignore the last char).
// Returns: the check digit the code *should* end with (0-9).
// ---------------------------------------------------------------------------
inline int expected_check_digit(const std::string& code)
{
    int sum = 0;
    int weight = 3; // rightmost data digit always has weight 3
    for (int i = static_cast<int>(code.size()) - 2; i >= 0; --i) {
        sum += (code[i] - '0') * weight;
        weight = (weight == 3) ? 1 : 3;
    }
    return (10 - (sum % 10)) % 10;
}

inline bool all_digits(const std::string& s)
{
    if (s.empty()) return false;
    for (char c : s)
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    return true;
}

// ---------------------------------------------------------------------------
// Pull the barcode text out of a raw HID report.
//
// The IBM HID-POS report wraps the scanned characters in binary framing
// (length fields, symbology IDs, padding zeros). Rather than implement that
// report format, we exploit the fact that the barcode itself is the only
// substantial run of printable ASCII in the packet: find the longest run of
// printable characters and require it to be at least 4 chars long so stray
// single printable bytes in the framing don't get picked up.
// ---------------------------------------------------------------------------
inline std::string extract_ascii(const uint8_t* data, int len)
{
    std::string best, cur;
    for (int i = 0; i < len; ++i) {
        if (std::isprint(data[i])) {
            cur.push_back(static_cast<char>(data[i]));
        } else {
            if (cur.size() > best.size()) best = cur;
            cur.clear();
        }
    }
    if (cur.size() > best.size()) best = cur;
    return best.size() >= 4 ? best : std::string();
}

// ---------------------------------------------------------------------------
// Parse one barcode string and print the summary block.
//
// Symbology is inferred purely from length (all-digit codes only):
//   8 -> EAN-8, 12 -> UPC-A, 13 -> EAN-13, 14 -> GTIN-14 (ITF-14 carrier).
// Anything else is printed raw as "Unrecognized" — could be Code 128,
// Code 39, a QR payload, etc., none of which carry GS1 country/check
// structure we can derive offline.
// ---------------------------------------------------------------------------
inline void parse_and_print_code(const std::string& code)
{
    std::printf("    Barcode:      %s\n", code.c_str());

    if (!all_digits(code) ||
        (code.size() != 8 && code.size() != 12 && code.size() != 13 && code.size() != 14)) {
        std::printf("    Type:         Unrecognized (not an 8/12/13/14-digit GS1 code)\n");
        return;
    }

    // Where each field lives, per symbology. `prefix3` is the 3-digit GS1
    // prefix used for the country lookup; note UPC-A has an implicit leading
    // zero (a UPC-A code IS its EAN-13 form minus that zero), so its prefix
    // is 0 followed by the first two printed digits.
    int         prefix3;
    const char* type;
    std::string body; // middle "company + item" digits (split needs GS1 DB)

    switch (code.size()) {
        case 8: // EAN-8: PPP BBBB C
            type    = "EAN-8";
            prefix3 = std::stoi(code.substr(0, 3));
            body    = code.substr(3, 4);
            break;
        case 12: // UPC-A: N MMMMM PPPPP C -> EAN-13 form is 0 + code
            type    = "UPC-A";
            prefix3 = std::stoi("0" + code.substr(0, 2));
            body    = code.substr(1, 10);
            break;
        case 13: // EAN-13: PPP BBBBBBBBB C
            type    = "EAN-13";
            prefix3 = std::stoi(code.substr(0, 3));
            body    = code.substr(3, 9);
            break;
        default: // 14 — GTIN-14: I PPP BBBBBBBBB C (I = packaging indicator)
            type    = "GTIN-14 (ITF-14)";
            prefix3 = std::stoi(code.substr(1, 3));
            body    = code.substr(4, 9);
            break;
    }

    std::printf("    Type:         %s\n", type);
    if (code.size() == 14)
        std::printf("    Indicator:    %c (packaging level)\n", code[0]);
    std::printf("    Country:      %s (GS1 prefix %03d)\n", gs1_region(prefix3), prefix3);
    std::printf("    Company+Item: %s (split needs GS1 DB)\n", body.c_str());

    int actual   = code.back() - '0';
    int expected = expected_check_digit(code);
    if (actual == expected)
        std::printf("    Check digit:  %d (valid \xE2\x9C\x93)\n", actual);       // ✓
    else
        std::printf("    Check digit:  %d (INVALID \xE2\x9C\x97, expected %d)\n", // ✗
                    actual, expected);
}

// Convenience entry point for the scanner read loop: raw HID report in,
// summary out. Silent framing-only packets (no ASCII run) are reported too,
// so the user always knows why nothing was parsed.
inline void parse_and_print(const uint8_t* data, int len)
{
    std::string code = extract_ascii(data, len);
    if (code.empty()) {
        std::printf("    (no ASCII barcode text in this packet — status/framing only)\n");
        return;
    }
    parse_and_print_code(code);
}

} // namespace barcode
