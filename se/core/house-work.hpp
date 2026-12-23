// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file house-work.hpp
 *  @brief ROT and RUT: what is taken off the invoice of one who has work done
 *  at home, and the file that asks the Swedish Tax Agency to pay it. Whole
 *  hundredths, but for what is said to be whole kronor. Knows nothing of the
 *  engine.
 *
 *  Design: docs/design/16-invoices.md, section 15.
 */

#ifndef GCSE_HOUSE_WORK_HPP
#define GCSE_HOUSE_WORK_HPP

#include "claim-types.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace gcse::house_work
{

/** What a line of an invoice costs, and what for. */
struct Line
{
    std::string cost;  ///< "labour", "material", or anything else.
    std::string work;  ///< The code of the kind of work.
    int64_t hours = 0; ///< Hundredths.
    int rate = 0;      ///< Of the VAT, percent.
    int64_t amount = 0;
};

struct Sums
{
    struct Work
    {
        int64_t hours = 0;
        int64_t labour = 0;
        int64_t material = 0;
        bool operator== (const Work&) const = default;
    };
    std::map<std::string, Work> works; ///< By code.
    int64_t labour = 0;
    int64_t material = 0;
    int64_t other = 0;
    bool operator== (const Sums&) const = default;
};

/** All of it with VAT, whether the amounts of the lines have it or not. */
Sums add_up (const std::vector<Line>& lines, bool with_vat);

/** So many percent of what the labour costs, in whole kronor rounded down. */
int64_t deduction (int64_t labour, int percent);

/** Whole kronor by @a weights, none of which is less than nothing. No part is
 *  more than its weight when the amount is no more than all of them. */
std::vector<int64_t> share_out (int64_t amount, const std::vector<int64_t>& weights);

/** Whole hours, rounded up: "12.25" hours are 13. */
int64_t whole_hours (int64_t hundredths);

/** The request as Skatteverket reads it: version 1.1 of its schema, in
 *  UTF-8. */
std::string file_of (const HouseWorkClaim& claim);

} // namespace gcse::house_work

#endif /* GCSE_HOUSE_WORK_HPP */
