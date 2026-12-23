// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file number-format.hpp
 *  @brief How the numbers of invoices, customers, suppliers and articles
 *  are written: a text with variables in braces, such as "F-{nr:3}" or
 *  "{year}{nr:4}". Nothing here knows of the engine.
 *
 *  Design: docs/design/16-invoices.md, section 4.
 */

#ifndef GCSE_NUMBER_FORMAT_HPP
#define GCSE_NUMBER_FORMAT_HPP

#include <chrono>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gcse::numbering
{

/** What a number can say besides the running number. */
struct About
{
    std::chrono::year_month_day date;
    std::string fiscal_year; ///< The key of the fiscal year: "2027".
    bool credit = false;     ///< A credit note.
    std::string party;       ///< The number of the customer or supplier.
};

/** What the numbers are for: registers have no date and no other party. */
enum class Use
{
    Register,
    Invoice,
};

class Format
{
public:
    /** The format, or the code of what is wrong with it: "number-format."
     *  and "empty", "too-long", "brace", "unknown-variable", "not-here",
     *  "no-number", "two-numbers" or "character". */
    static std::expected<Format, std::string> read (std::string_view text,
                                                    Use use);

    std::string write (int64_t number, const About& about = {}) const;

    /** The running number in a number of a register, if it is written as
     *  this format does. */
    std::optional<int64_t> number_in (std::string_view text) const;

private:
    enum class What
    {
        Text, Number, Year, ShortYear, Month, Day, Week, Quarter, Date,
        FiscalYear, Type, Party,
    };
    struct Part
    {
        What what;
        std::string text; ///< For Text.
        int width = 0;    ///< For Number: filled up with zeros to this.
    };

    std::vector<Part> m_parts;
};

} // namespace gcse::numbering

#endif /* GCSE_NUMBER_FORMAT_HPP */
