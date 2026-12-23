// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file late-interest.cpp
 *  @brief See late-interest.hpp.
 */

#include "late-interest.hpp"

#include "invoice-math.hpp"
#include "vat.hpp"

#include <algorithm>
#include <chrono>
#include <set>

namespace gcse::late
{

namespace
{

std::chrono::sys_days
day_of (const std::string& date)
{
    return *vat::parse_date (date);
}

std::string
text_of (std::chrono::sys_days day)
{
    return vat::format_date (std::chrono::year_month_day {day});
}

int64_t
on (const std::vector<From>& all, const std::string& date)
{
    int64_t value {all.empty () ? 0 : all.front ().value};
    for (const auto& one : all)
        if (one.date <= date)
            value = one.value;
    return value;
}

} // namespace

std::vector<Period>
interest (const std::string& due, const std::string& until,
          const std::vector<From>& open, const std::vector<From>& rates)
{
    using std::chrono::days;
    std::vector<Period> periods;
    if (until <= due)
        return periods;
    auto first {text_of (day_of (due) + days {1})};
    std::set<std::string> starts {first};
    for (const auto* all : {&open, &rates})
        for (const auto& one : *all)
            if (one.date > first && one.date <= until)
                starts.insert (one.date);
    for (auto at {starts.begin ()}; at != starts.end (); ++at)
    {
        auto next {std::next (at)};
        auto end {next == starts.end () ? day_of (until)
                                        : day_of (*next) - days {1}};
        Period one {*at, text_of (end),
                    static_cast<int> ((end - day_of (*at)).count ()) + 1,
                    on (open, *at), on (rates, *at), 0};
        if (one.amount <= 0 || one.rate <= 0)
            continue;
        /* A rate that goes on being the same is one period, rounded once. */
        if (!periods.empty ())
            if (auto& last {periods.back ()};
                last.amount == one.amount && last.rate == one.rate &&
                day_of (last.to) + days {1} == day_of (one.from))
            {
                last.to = one.to;
                last.days += one.days;
                continue;
            }
        periods.push_back (std::move (one));
    }
    /* The rate is of ten thousand, and no bigger than that by much. */
    for (auto& one : periods)
        one.interest = reckon::part_of (one.amount, one.rate * one.days,
                                        10'000 * 365);
    return periods;
}

bool
is_known (const std::string& due, const std::string& until,
          const std::vector<From>& rates)
{
    if (rates.empty ())
        return false;
    if (until <= due)
        return true;
    auto first {text_of (day_of (due) + std::chrono::days {1})};
    auto half {(until.substr (5) < "07-01" ? until.substr (0, 4) + "-01-01"
                                           : until.substr (0, 4) + "-07-01")};
    return rates.front ().date <= first && rates.back ().date >= half;
}

} // namespace gcse::late
