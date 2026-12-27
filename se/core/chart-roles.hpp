// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file chart-roles.hpp
 *  @brief The accounts of a chart that have a part to play, and what the
 *  server knows of a chart. Design: docs/design/19-chart-editions.md.
 *
 *  The numbers are data of the chart (se/data/charts.json). The ones here
 *  are those of BAS, for a book host that is started without a catalog and
 *  for a company whose chart the server does not know: this is the one
 *  place in the code that has them.
 */

#ifndef GCSE_CHART_ROLES_HPP
#define GCSE_CHART_ROLES_HPP

#include <algorithm>
#include <string>
#include <vector>

namespace gcse::chart
{

/** Account numbers by what the accounts are for. */
struct Roles
{
    /** The VAT that a return comes to is moved here. */
    std::string vat_settlement {"2650"};
    /** The same, when the chart has it as a claim of its own. */
    std::string vat_claim {"1650"};
    /** What the dropping of the öre in a VAT return leaves. */
    std::string vat_rounding {"3740"};
    /** The result of the year, among the accounts of the result. */
    std::string result_of_the_year {"8999"};
    /** The equity that the result of a year is carried to: the first of
     *  them that is there. */
    std::vector<std::string> equity_for_the_result {"2099", "2019", "2010"};

    bool operator== (const Roles&) const = default;
};

/** What the server knows of a chart that a company can have. */
struct Facts
{
    std::string id;
    Roles roles {};
    /** The id of the rules of invoicing that go with it; empty for the
     *  rules that the server has for every chart. */
    std::string invoicing {};
    /** The layout of the reports that goes with it. */
    std::string report_layout {};
};

/** One change of a company's chart: from a day it has the accounts of
 *  another template. */
struct Edition
{
    std::string from;          ///< The first day it is in force, YYYY-MM-DD.
    std::string chart;         ///< The id of the template.
    std::string checksum;      ///< SHA-256 of the template file as it was read.
    std::string layout_before; ///< The layout of the reports until then.

    bool operator== (const Edition&) const = default;
};

/** The editions as they are kept in a setting: one after the other with a
 *  semicolon between, each "FROM CHART CHECKSUM LAYOUT", where a part that
 *  is empty is a hyphen. */
std::string editions_as_text (const std::vector<Edition>& editions);

/** The reverse. What is not as editions_as_text() writes it is left out,
 *  and so is an edition that does not begin after the one before. */
std::vector<Edition> editions_from_text (const std::string& text);

/** The template whose accounts a company has on @a day: the last edition
 *  that is in force then, and @a first before any of them. An empty day is
 *  the newest. */
std::string chart_on (const std::vector<Edition>& editions,
                      const std::string& first, const std::string& day);

/** The layout of the reports for a report that ends on @a day: what the
 *  first edition after that day remembers, and @a now when none is. */
std::string layout_on (const std::vector<Edition>& editions,
                       const std::string& now, const std::string& day);

} // namespace gcse::chart

#endif
