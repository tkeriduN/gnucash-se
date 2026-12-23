// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file invoice-math.cpp
 *  @brief See invoice-math.hpp.
 */

#include "invoice-math.hpp"

namespace gcse::reckon
{

namespace
{

/* Wide enough for the product of any two. */
__extension__ typedef __int128 Wide;

Wide
divided (Wide value, Wide by)
{
    auto half {by / 2};
    return (value < 0 ? value - half : value + half) / by;
}

constexpr int64_t ten_thousand_million {1'000'000'000'000};

} // namespace

int64_t
part_of (int64_t value, int64_t times, int64_t by)
{
    return static_cast<int64_t> (divided (static_cast<Wide> (value) * times, by));
}

std::optional<int64_t>
line_amount (int64_t quantity, int64_t price, int64_t discount)
{
    /* Eight decimals too many, two that are kept, and the hundredths of a
     * percent: one rounding, at the end. */
    constexpr Wide most {Wide {1} << 100};
    auto product {static_cast<Wide> (quantity) * price};
    if (product > most || product < -most)
        return std::nullopt;
    auto amount {divided (product * (10000 - discount), Wide {10000} * 1'000'000)};
    if (amount > ten_thousand_million || amount < -ten_thousand_million)
        return std::nullopt;
    return static_cast<int64_t> (amount);
}

int64_t
in_company_currency (int64_t amount, int64_t rate)
{
    return rate == 0 ? amount : part_of (amount, rate, 1'000'000);
}

int64_t
Sums::net () const
{
    int64_t sum {0};
    for (const auto& [code, one] : vat)
        sum += one.net;
    return sum;
}

int64_t
Sums::vat_total () const
{
    int64_t sum {0};
    for (const auto& [code, one] : vat)
        sum += one.vat;
    return sum;
}

int64_t
Sums::vat_total_value () const
{
    int64_t sum {0};
    for (const auto& [code, one] : vat)
        sum += one.vat_value;
    return sum;
}

Sums
add_up (const std::vector<Line>& lines, const Way& way)
{
    Sums sums;
    for (const auto& line : lines)
    {
        sums.vat[line.code].rate = line.rate;
        sums.vat[line.code].net += line.amount;
        sums.sales[{line.code, line.account}].net += line.amount;
    }
    for (auto& [code, vat] : sums.vat)
    {
        vat.vat = way.with_vat ? part_of (vat.net, vat.rate, 100 + vat.rate)
                               : part_of (vat.net, vat.rate, 100);
        if (way.with_vat && vat.rate)
        {
            /* The VAT is taken out of each account's part too; what the
             * roundings leave goes to the last of them. */
            vat.net -= vat.vat;
            auto left {vat.net};
            Sums::Sale* last {nullptr};
            for (auto& [key, sale] : sums.sales)
                if (key.first == code)
                {
                    sale.net -= part_of (sale.net, vat.rate, 100 + vat.rate);
                    left -= sale.net;
                    last = &sale;
                }
            if (last)
                last->net += left;
        }
        vat.vat_value = in_company_currency (vat.vat, way.rate);
        for (auto& [key, sale] : sums.sales)
            if (key.first == code)
            {
                sale.value = in_company_currency (sale.net, way.rate);
                vat.net_value += sale.value;
            }
        sums.total += vat.net + vat.vat;
        sums.total_value += vat.net_value + vat.vat_value;
    }
    if (way.round_total)
    {
        auto whole {part_of (sums.total, 1, 100) * 100};
        sums.rounding = whole - sums.total;
        sums.rounding_value = in_company_currency (sums.rounding, way.rate);
        sums.total = whole;
        sums.total_value += sums.rounding_value;
    }
    return sums;
}

Sums
less (Sums from, const Sums& what)
{
    for (const auto& [code, vat] : what.vat)
    {
        auto& of {from.vat[code]};
        of.rate = vat.rate;
        of.net -= vat.net;
        of.vat -= vat.vat;
        of.net_value -= vat.net_value;
        of.vat_value -= vat.vat_value;
    }
    for (const auto& [key, sale] : what.sales)
    {
        auto& of {from.sales[key]};
        of.net -= sale.net;
        of.value -= sale.value;
    }
    from.rounding -= what.rounding;
    from.rounding_value -= what.rounding_value;
    from.total -= what.total;
    from.total_value -= what.total_value;
    return from;
}

} // namespace gcse::reckon
