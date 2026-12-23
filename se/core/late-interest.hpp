// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file late-interest.hpp
 *  @brief Interest on what is paid too late (räntelagen 1975:635). Knows
 *  nothing of the books.
 *
 *  Dates are "2026-03-01", amounts are in hundredths and rates in hundredths
 *  of a percent a year. Design: docs/design/16-invoices.md.
 */

#ifndef GCSE_LATE_INTEREST_HPP
#define GCSE_LATE_INTEREST_HPP

#include <cstdint>
#include <string>
#include <vector>

namespace gcse::late
{

/** What the law adds to the reference rate (§ 6): eight percent. */
inline constexpr int64_t added_by_law {800};

/** Something that holds from a day on, until the next one of its kind. */
struct From
{
    std::string date; ///< Empty: always.
    int64_t value = 0;
    auto operator<=> (const From&) const = default;
};

/** Days that have the same rate and the same amount. */
struct Period
{
    std::string from;
    std::string to; ///< With that day.
    int days = 0;
    int64_t amount = 0;
    int64_t rate = 0;
    int64_t interest = 0;
    bool operator== (const Period&) const = default;
};

/** Interest for each day after @a due, up to and with @a until. @a open is
 *  what is not paid and @a rates what it costs, each in order of date; before
 *  the first one that holds. A year has 365 days. Days on which nothing is
 *  open, or that cost nothing, are not there. */
std::vector<Period> interest (const std::string& due, const std::string& until,
                              const std::vector<From>& open,
                              const std::vector<From>& rates);

/** Whether the reference rate is known for all the days after @a due up to
 *  @a until. It is decided for half a year at a time (§ 9), and @a rates has
 *  one for each half year. */
bool is_known (const std::string& due, const std::string& until,
               const std::vector<From>& rates);

} // namespace gcse::late

#endif /* GCSE_LATE_INTEREST_HPP */
