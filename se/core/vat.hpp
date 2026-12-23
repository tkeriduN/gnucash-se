// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file vat.hpp
 *  @brief The Swedish VAT return: its boxes, its periods, the checks that
 *  Skatteverket makes of it, and the file for their e-service. Knows
 *  nothing of the engine or of a company; gcse-core.cpp brings the amounts.
 *  Design: docs/design/13-vat.md.
 */

#ifndef GCSE_VAT_HPP
#define GCSE_VAT_HPP

#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gcse::vat
{

/** A box of the VAT return (momsruta). */
struct Box
{
    std::string_view number;  ///< Two digits: "05", "10", "48".
    /** The element that holds it in the file for Skatteverket. */
    std::string_view element;
    /** The part of the form that it is in: "sales", "output",
     *  "purchases", "purchases-output", "exempt", "import",
     *  "import-output", "input" or "total". */
    std::string_view section;
    /** Debit makes the amount larger, as for input VAT and purchases;
     *  otherwise credit does. */
    bool debit;
    std::string_view title_sv;
    std::string_view title_en;
};

/** Every box, in the order that Skatteverket lists their elements. Box 49
 *  is worked out from the others, and no account belongs to it. */
std::span<const Box> boxes ();

/** Nothing if there is no such box. */
const Box* find_box (std::string_view number);

/** Whether an account can belong to the box: it exists and is not 49. */
bool is_account_box (std::string_view number);

/** Whether the box is for VAT, output or input, and not for what it is
 *  worked out on. Not 49. */
bool is_tax_box (std::string_view number);

/* --- Periods ---------------------------------------------------------- */

using Date = std::chrono::year_month_day;

/** "2026-03-31"; nothing if that is not a date. */
std::optional<Date> parse_date (std::string_view text);
std::string format_date (const Date& date);

/** The span that a return is for, from its first day through its last. */
struct Period
{
    Date start;
    Date end;

    /** "202603": the last month, as Skatteverket writes the period. */
    std::string key () const;
    bool operator== (const Period&) const = default;
};

/** The calendar month or quarter that a day is in. */
Period month_of (const Date& day);
Period quarter_of (const Date& day);
Date day_after (const Date& day);
Date day_before (const Date& day);

/** When the return is to be with Skatteverket and the tax paid, for a
 *  return by "month" or "quarter"; @a above_40_million is whether the
 *  taxable amount of a year is. Nothing for "year", where it depends on
 *  the form of the company and on its trade with other EU countries. A
 *  date that is not a working day is not moved. */
std::optional<Date> due_date (std::string_view kind, const Date& period_end,
                              bool above_40_million);

/* --- Amounts and checks ----------------------------------------------- */

/** Whole kronor by the number of the box, without box 49. */
using Amounts = std::map<std::string, int64_t, std::less<>>;

/** An amount in the smallest unit of a currency in whole units, with what
 *  is over dropped ("så att öretal faller bort"). */
int64_t whole (int64_t units, int fraction);

/** Box 49: the output VAT less the input VAT. Negative when there is VAT to
 *  be refunded. */
int64_t to_pay (const Amounts& amounts);

/** What one of Skatteverket's checks found, by their own id for it:
 *  "FK001", "RK009". */
struct Finding
{
    std::string id;
    bool stops;              ///< The return cannot be signed as it is.
};

/** The checks in section 4.1.1.5 of the service description for
 *  Skatteverket's API. FK009, that box 49 agrees, holds by how it is
 *  worked out. */
std::vector<Finding> check (const Amounts& amounts);

/** What a check says, in "sv" or "en". Also for the remarks of the report
 *  that are not Skatteverket's: "tax-without-box", "sales-without-box",
 *  "preliminary", "earlier-not-reported", "cash-closing-due". Empty for an id that there is none of. */
std::string_view remark_text (std::string_view id, std::string_view language);

/* --- The file --------------------------------------------------------- */

/** "556000-0175" from a number written with or without a hyphen or a
 *  century; nothing if it is not ten or twelve digits. */
std::optional<std::string> organisation_number (std::string_view text);

/** The file for the e-service, in ISO 8859-1. @a number is as
 *  organisation_number() gives it. The same for the same amounts. */
std::string file (const std::string& number, const std::string& period_key,
                  const Amounts& amounts);

} // namespace gcse::vat

#endif /* GCSE_VAT_HPP */
