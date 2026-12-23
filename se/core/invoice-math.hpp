// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file invoice-math.hpp
 *  @brief What an invoice comes to. Whole hundredths, never floating point;
 *  halves are rounded away from zero, so that a credit note is rounded as
 *  the invoice was. Knows nothing of the engine.
 *
 *  Design: docs/design/16-invoices.md, section 5.
 */

#ifndef GCSE_INVOICE_MATH_HPP
#define GCSE_INVOICE_MATH_HPP

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace gcse::reckon
{

/** The most that an invoice, or anything paid, can come to: in hundredths. */
inline constexpr int64_t ten_thousand_million {1'000'000'000'000};

/** @a value times @a times divided by @a by; 0 when that is 0. */
int64_t part_of (int64_t value, int64_t times, int64_t by);

/** The amount of a line in hundredths. The quantity and the price have four
 *  decimals, the discount is in hundredths of a percent. Nothing if it is
 *  more than ten thousand million. */
std::optional<int64_t> line_amount (int64_t quantity, int64_t price,
                                    int64_t discount);

/** How far a rate of exchange is scaled: "11.2345" is 11234500. */
inline constexpr int rate_decimals {6};
/** An amount in another currency in that of the company. */
int64_t in_company_currency (int64_t amount, int64_t rate);

/** A line for the summing up. */
struct Line
{
    std::string code;    ///< Of the VAT.
    int rate = 0;        ///< Percent.
    std::string account; ///< What the sale is posted on.
    int64_t amount = 0;  ///< As it stands on the invoice.
};

/** How the lines are added up. */
struct Way
{
    bool with_vat = false;    ///< The amounts have the VAT in them.
    bool round_total = false; ///< To whole units of the currency.
    int64_t rate = 0;         ///< Of exchange; 0 in the company's currency.
};

/** Values are in the currency of the company, and are the amounts
 *  themselves when that is the currency of the invoice. */
struct Sums
{
    struct Vat
    {
        int rate = 0;
        int64_t net = 0;
        int64_t vat = 0;
        int64_t net_value = 0;
        int64_t vat_value = 0;
        bool operator== (const Vat&) const = default;
    };
    struct Sale
    {
        int64_t net = 0;
        int64_t value = 0;
        bool operator== (const Sale&) const = default;
    };
    std::map<std::string, Vat> vat; ///< By code.
    std::map<std::pair<std::string, std::string>, Sale> sales; ///< And account.
    int64_t rounding = 0;
    int64_t rounding_value = 0;
    int64_t total = 0;
    int64_t total_value = 0;

    int64_t net () const;
    int64_t vat_total () const;
    int64_t vat_total_value () const;
    bool operator== (const Sums&) const = default;
};

/** VAT is worked out on the sum of the lines with the same code. */
Sums add_up (const std::vector<Line>& lines, const Way& way);

/** What the second takes away from the first: a credit note is everything
 *  that has been credited, less what had been before. */
Sums less (Sums from, const Sums& what);

} // namespace gcse::reckon

#endif /* GCSE_INVOICE_MATH_HPP */
