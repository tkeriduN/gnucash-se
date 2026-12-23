// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file number-format.cpp
 *  @brief See number-format.hpp.
 */

#include "number-format.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>

namespace gcse::numbering
{

namespace
{

constexpr size_t longest {60};
constexpr int widest {9};

std::string
filled (int64_t number, int width)
{
    auto digits {std::to_string (number)};
    if (digits.size () < static_cast<size_t> (width))
        digits.insert (0, static_cast<size_t> (width) - digits.size (), '0');
    return digits;
}

/* The week of ISO 8601, as a Swedish calendar has it: week 1 has the
 * year's first Thursday. */
int
week_of (const std::chrono::year_month_day& date)
{
    using namespace std::chrono;
    sys_days day {date};
    auto thursday {day - (weekday {day} - Monday) + days {3}};
    sys_days first {year_month_day {thursday}.year () / January / 1};
    return static_cast<int> ((thursday - first).count () / 7) + 1;
}

} // namespace

std::expected<Format, std::string>
Format::read (std::string_view text, Use use)
{
    struct Name
    {
        std::string_view swedish;
        std::string_view english;
        What what;
        bool in_registers;
    };
    static constexpr Name names[] {
        {"nr", "nr", What::Number, true},
        {"år", "year", What::Year, false},
        {"år2", "yy", What::ShortYear, false},
        {"månad", "month", What::Month, false},
        {"dag", "day", What::Day, false},
        {"vecka", "week", What::Week, false},
        {"kvartal", "quarter", What::Quarter, false},
        {"datum", "date", What::Date, false},
        {"räkenskapsår", "fiscal-year", What::FiscalYear, false},
        {"typ", "type", What::Type, false},
        {"kund", "party", What::Party, false},
    };
    auto wrong {[] (const char* what)
                { return std::unexpected (std::string {"number-format."} + what); }};

    if (text.empty ())
        return wrong ("empty");
    if (text.size () > longest)
        return wrong ("too-long");
    Format format;
    int numbers {0};
    while (!text.empty ())
    {
        auto brace {text.find_first_of ("{}")};
        if (brace != 0)
        {
            auto plain {text.substr (0, brace)};
            /* A number is read aloud, typed in and put in the name of a
             * file. */
            for (unsigned char c : plain)
                if (c < 0x20 || c == 0x7f)
                    return wrong ("character");
            format.m_parts.push_back ({What::Text, std::string {plain}});
            text.remove_prefix (plain.size ());
            continue;
        }
        auto end {text.find ('}')};
        if (text[0] == '}' || end == std::string_view::npos ||
            text.substr (1, end - 1).find ('{') != std::string_view::npos)
            return wrong ("brace");
        auto inside {text.substr (1, end - 1)};
        text.remove_prefix (end + 1);
        auto colon {inside.find (':')};
        auto name {inside.substr (0, colon)};
        auto found {std::find_if (std::begin (names), std::end (names),
                                  [&] (const Name& one)
                                  { return name == one.swedish ||
                                        name == one.english; })};
        if (found == std::end (names))
            return wrong ("unknown-variable");
        if (use == Use::Register && !found->in_registers)
            return wrong ("not-here");
        Part part {found->what, ""};
        if (colon != std::string_view::npos)
        {
            auto digits {inside.substr (colon + 1)};
            auto stop {digits.data () + digits.size ()};
            auto read {std::from_chars (digits.data (), stop, part.width)};
            if (part.what != What::Number || digits.empty () ||
                read.ptr != stop || read.ec != std::errc {} || part.width < 1 ||
                part.width > widest)
                return wrong ("unknown-variable");
        }
        numbers += part.what == What::Number;
        format.m_parts.push_back (std::move (part));
    }
    if (numbers == 0)
        return wrong ("no-number");
    if (numbers > 1)
        return wrong ("two-numbers");
    return format;
}

std::string
Format::write (int64_t number, const About& about) const
{
    auto year {static_cast<int> (about.date.year ())};
    auto month {static_cast<unsigned> (about.date.month ())};
    auto day {static_cast<unsigned> (about.date.day ())};
    std::string result;
    for (const auto& part : m_parts)
        switch (part.what)
        {
        case What::Text: result += part.text; break;
        case What::Number: result += filled (number, part.width); break;
        case What::Year: result += filled (year, 4); break;
        case What::ShortYear: result += filled (year % 100, 2); break;
        case What::Month: result += filled (month, 2); break;
        case What::Day: result += filled (day, 2); break;
        case What::Week: result += filled (week_of (about.date), 2); break;
        case What::Quarter: result += filled ((month + 2) / 3, 1); break;
        case What::Date:
            result += filled (year, 4) + "-" + filled (month, 2) + "-" +
                filled (day, 2);
            break;
        case What::FiscalYear: result += about.fiscal_year; break;
        case What::Type: result += about.credit ? "K" : "F"; break;
        case What::Party: result += about.party; break;
        }
    return result;
}

std::optional<int64_t>
Format::number_in (std::string_view text) const
{
    std::string before, after;
    int width {0};
    bool past {false};
    for (const auto& part : m_parts)
        if (part.what == What::Number)
        {
            past = true;
            width = part.width;
        }
        else if (part.what == What::Text)
            (past ? after : before) += part.text;
        else
            return std::nullopt;
    if (text.size () <= before.size () + after.size () ||
        !text.starts_with (before) || !text.ends_with (after))
        return std::nullopt;
    auto digits {text.substr (before.size (),
                              text.size () - before.size () - after.size ())};
    int64_t number {0};
    auto stop {digits.data () + digits.size ()};
    auto read {std::from_chars (digits.data (), stop, number)};
    if (digits.size () > 9 || read.ptr != stop || read.ec != std::errc {} ||
        number < 0 || filled (number, width) != digits)
        return std::nullopt;
    return number;
}

} // namespace gcse::numbering
