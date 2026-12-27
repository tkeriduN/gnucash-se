// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-chart-roles.cpp
 *  @brief The editions of a company's chart, as text and by day. Without
 *  the engine.
 */

#include <chart-roles.hpp>

#include <gtest/gtest.h>

using namespace gcse::chart;

namespace
{

const std::string sum_a (64, 'a');
const std::string sum_b (64, 'b');

std::vector<Edition>
two_editions ()
{
    return {{"2027-01-01", "bas-2027-ab-k2", sum_a, "bas-2026"},
            {"2029-07-01", "bas-2029-ab-k2", sum_b, ""}};
}

} // namespace

TEST (ChartRoles, the_numbers_of_bas_are_what_a_chart_has_that_says_nothing)
{
    Roles roles;
    EXPECT_EQ (roles.vat_settlement, "2650");
    EXPECT_EQ (roles.vat_claim, "1650");
    EXPECT_EQ (roles.vat_rounding, "3740");
    EXPECT_EQ (roles.result_of_the_year, "8999");
    EXPECT_EQ (roles.equity_for_the_result,
               (std::vector<std::string> {"2099", "2019", "2010"}));
    Roles others;
    others.vat_rounding = "3741";
    EXPECT_NE (roles, others);
}

TEST (ChartRoles, editions_are_kept_as_one_line_of_text)
{
    auto text {editions_as_text (two_editions ())};
    EXPECT_EQ (text, "2027-01-01 bas-2027-ab-k2 " + sum_a + " bas-2026;"
                     "2029-07-01 bas-2029-ab-k2 " + sum_b + " -");
    EXPECT_EQ (editions_from_text (text), two_editions ());
    EXPECT_EQ (editions_as_text ({}), "");
    EXPECT_TRUE (editions_from_text ("").empty ());

    /* An edition without a checksum, as one that was written by hand. */
    std::vector<Edition> plain {{"2027-01-01", "own", "", ""}};
    EXPECT_EQ (editions_as_text (plain), "2027-01-01 own - -");
    EXPECT_EQ (editions_from_text ("2027-01-01 own - -"), plain);
}

TEST (ChartRoles, what_is_not_an_edition_is_left_out)
{
    for (const char* wrong :
         {"nonsense", "2027-01-01", "2027-01-01 a b", "2027-01-01 a b c d",
          "2027-1-1 a b c", "20270101xx a b c", "2027-01-01  b c",
          "2027-01-01 a b c ", " 2027-01-01 a b c", ";", ";;"})
        EXPECT_TRUE (editions_from_text (wrong).empty ()) << wrong;

    /* The others are read. */
    auto read {editions_from_text ("nonsense;2027-01-01 a b c;;2028-01-01 d e f")};
    ASSERT_EQ (read.size (), 2U);
    EXPECT_EQ (read[0].chart, "a");
    EXPECT_EQ (read[1].chart, "d");

    /* One that does not begin after the one before is none: the order is
     * what the day of an edition is found by. */
    read = editions_from_text (
        "2027-01-01 a b c;2027-01-01 d e f;2026-01-01 g h i;2028-01-01 j k l");
    ASSERT_EQ (read.size (), 2U);
    EXPECT_EQ (read[0].chart, "a");
    EXPECT_EQ (read[1].chart, "j");
}

TEST (ChartRoles, a_day_has_the_chart_of_the_last_edition_in_force)
{
    auto editions {two_editions ()};
    EXPECT_EQ (chart_on (editions, "bas-2026-ab-k2", "2026-12-31"), "bas-2026-ab-k2");
    EXPECT_EQ (chart_on (editions, "bas-2026-ab-k2", "2027-01-01"), "bas-2027-ab-k2");
    EXPECT_EQ (chart_on (editions, "bas-2026-ab-k2", "2029-06-30"), "bas-2027-ab-k2");
    EXPECT_EQ (chart_on (editions, "bas-2026-ab-k2", "2029-07-01"), "bas-2029-ab-k2");
    EXPECT_EQ (chart_on (editions, "bas-2026-ab-k2", "2040-01-01"), "bas-2029-ab-k2");
    /* Without a day: the newest. */
    EXPECT_EQ (chart_on (editions, "bas-2026-ab-k2", ""), "bas-2029-ab-k2");

    /* A company that was never changed has what it began with, which may
     * be nothing. */
    EXPECT_EQ (chart_on ({}, "bas-2026-ab-k2", "2026-12-31"), "bas-2026-ab-k2");
    EXPECT_EQ (chart_on ({}, "bas-2026-ab-k2", ""), "bas-2026-ab-k2");
    EXPECT_EQ (chart_on ({}, "", "2026-12-31"), "");
}

TEST (ChartRoles, a_report_has_the_layout_that_the_company_had_when_it_ends)
{
    auto editions {two_editions ()};
    /* Before the first change: what that change remembers. */
    EXPECT_EQ (layout_on (editions, "own", "2026-12-31"), "bas-2026");
    /* Between the two: what the second one remembers, which is nothing. */
    EXPECT_EQ (layout_on (editions, "own", "2027-01-01"), "");
    EXPECT_EQ (layout_on (editions, "own", "2029-06-30"), "");
    /* From the last change on: what the company has chosen. */
    EXPECT_EQ (layout_on (editions, "own", "2029-07-01"), "own");
    EXPECT_EQ (layout_on (editions, "own", "2040-01-01"), "own");
    EXPECT_EQ (layout_on (editions, "own", ""), "own");
    EXPECT_EQ (layout_on ({}, "own", "2020-01-01"), "own");
}
