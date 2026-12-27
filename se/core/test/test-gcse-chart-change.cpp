// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-chart-change.cpp
 *  @brief The change of a company's chart of accounts to another edition,
 *  in books: what it would do, that it does that and nothing else, that
 *  nothing is done that was not looked at, and that what was said of
 *  earlier days is said as before.
 *
 *  The two charts are small ones made for this (data/chart-edition-old and
 *  -new.gnucash-xea); what is planned from two lists of accounts is tested
 *  without books in test-gcse-chart-edition.cpp.
 *
 *  Design: docs/design/19-chart-editions.md section 5.
 */

#include "core-fixture.hpp"

#include <chart-edition.hpp>

namespace
{

const ChartSource old_chart {"se-test-old", "se-test/chart-edition-old.gnucash-xea",
                             "by-type"};
const ChartSource new_chart {"se-test-new", "se-test/chart-edition-new.gnucash-xea",
                             "bas-2026"};

/* What the server would suggest for the accounts that the new chart lacks. */
const std::vector<chart::Replacement> suggested {
    {"1940", "1920", "moved", false},
    {"3050", "3001", "same-name", true}};

template <typename T>
std::string
keys (const std::vector<T>& items)
{
    std::string text;
    for (const auto& one : items)
        text += (text.empty () ? "" : " ") + one.key;
    return text;
}

std::string
keys (const std::vector<chart::Added>& items)
{
    std::string text;
    for (const auto& one : items)
        text += (text.empty () ? "" : " ") + chart::key (one.account);
    return text;
}

/* The accounts of a trial balance with what stands on them at its end. */
std::string
balances (const Result<TrialBalance>& balance)
{
    if (!balance)
        return balance.error ().code;
    std::string text;
    for (const auto& row : balance->rows)
        text += (text.empty () ? "" : ", ") + row.number + " " + row.name + " " +
            row.closing;
    return text;
}

} // namespace

class ChartChangeTest : public CoreTest
{
protected:
    NewCompany new_company () const override
    {
        return {"Testbolaget AB", "556000-0000", "SEK", 1, 1, test_language,
                old_chart};
    }
    bool with_accounts () const override { return false; }

    void SetUp () override
    {
        CoreTest::SetUp ();
        if (HasFatalFailure ())
            return;
        note_accounts ();
        /* Two accounts of the company's own, one of them never used. */
        add_account ("1935", "Sparkonto", "bank");
        add_account ("5095", "Eget och oanvänt", "expense");
    }

    /* Which account has which number, as it is now. */
    void note_accounts ()
    {
        auto all {m_company->accounts ()};
        ASSERT_TRUE (all.has_value ()) << code (all);
        for (const auto& account : *all)
            if (!account.number.empty ())
                m_accounts[account.number] = account.id;
    }

    /* A year of books on the old chart. */
    void a_year ()
    {
        ASSERT_TRUE (enter ("2025-02-01", "Insatt", "1000.00", "1930", "2010"));
        ASSERT_TRUE (enter ("2025-03-01", "Till det andra kontot", "300.00",
                            "1940", "1930"));
        ASSERT_TRUE (enter ("2025-04-01", "Sålt", "200.00", "1930", "3050"));
        ASSERT_TRUE (enter ("2025-05-01", "Sparat", "100.00", "1935", "1930"));
        ASSERT_TRUE (enter ("2025-06-01", "Hyra", "400.00", "5010", "1930"));
    }

    ChartEditionSource source () const { return {new_chart, old_chart, suggested}; }

    gcse::Account account (const std::string& number)
    {
        auto found {m_company->account (m_accounts[number])};
        EXPECT_TRUE (found.has_value ()) << number;
        return found ? *found : gcse::Account {};
    }

    /* What the books say of the year before the change. */
    std::string the_year_before ()
    {
        return balances (m_company->trial_balance ("2025-01-01", "2025-12-31"));
    }
};

TEST_P (ChartChangeTest, the_plan_says_what_the_change_would_do)
{
    ASSERT_NO_FATAL_FAILURE (a_year ());
    NewVoucherTemplate made {"Äldre försäljning", "Sålt", "",
                             {{m_accounts["1930"], "debit", "percent", "100.00", ""},
                              {m_accounts["3050"], "credit", "rest", "", ""}}};
    auto pattern {m_company->create_template (made)};
    ASSERT_TRUE (pattern.has_value ()) << code (pattern);
    auto events {m_company->history (1000)->items.size ()};

    auto plan {m_company->chart_edition_plan (source (), "2026-01-01")};
    ASSERT_TRUE (plan.has_value ()) << code (plan);
    EXPECT_EQ (plan->chart, "se-test-new");
    EXPECT_EQ (plan->from, "2026-01-01");
    EXPECT_EQ (plan->checksum.size (), 64u);
    EXPECT_EQ (plan->report_layout, "bas-2026");
    EXPECT_TRUE (plan->balances_movable);
    EXPECT_TRUE (plan->plan.from_known);
    EXPECT_EQ (keys (plan->plan.added), "1920 5011");
    EXPECT_EQ (keys (plan->plan.names), "19 1930 2650 3001");
    EXPECT_TRUE (plan->plan.places.empty ()) << keys (plan->plan.places);
    EXPECT_TRUE (plan->plan.types.empty ()) << keys (plan->plan.types);
    EXPECT_EQ (keys (plan->plan.gone), "1940 3050 5090");
    EXPECT_EQ (keys (plan->plan.own), "1935 5095");

    /* The heading gets the number that it had in its name. */
    const auto& heading {plan->plan.names.at (0)};
    EXPECT_EQ (heading.old_name, "19 Kassa och bank");
    EXPECT_EQ (heading.new_name, "Kassa och bank");
    EXPECT_EQ (heading.number, "19");
    EXPECT_TRUE (heading.only_number);

    const auto& other_bank {plan->plan.gone.at (0)};
    EXPECT_TRUE (other_bank.used);
    EXPECT_TRUE (other_bank.balance_sheet);
    EXPECT_EQ (other_bank.balance, 30000);
    ASSERT_TRUE (other_bank.suggested.has_value ());
    EXPECT_EQ (other_bank.suggested->by, "1920");
    EXPECT_FALSE (other_bank.suggested->look);
    const auto& old_sales {plan->plan.gone.at (1)};
    EXPECT_TRUE (old_sales.used);
    EXPECT_FALSE (old_sales.balance_sheet);
    ASSERT_TRUE (old_sales.suggested.has_value ());
    EXPECT_TRUE (old_sales.suggested->look);
    EXPECT_FALSE (plan->plan.gone.at (2).used);
    EXPECT_TRUE (plan->plan.own.at (0).used);
    EXPECT_FALSE (plan->plan.own.at (1).used);

    /* The template names an account that is gone. */
    ASSERT_EQ (plan->plan.look.size (), 1u);
    EXPECT_EQ (plan->plan.look[0].kind, "voucher-template");
    EXPECT_EQ (plan->plan.look[0].id, pattern->id);
    EXPECT_EQ (plan->plan.look[0].account, "3050");

    /* Looking changes nothing, and the same plan has the same name. */
    EXPECT_EQ (m_company->history (1000)->items.size (), events);
    EXPECT_EQ (m_company->chart_edition_plan (source (), "2026-01-01")->etag,
               plan->etag);
    /* Another day, and another state of the books, is another plan. */
    EXPECT_NE (m_company->chart_edition_plan (source (), "2027-01-01")->etag,
               plan->etag);
    ASSERT_TRUE (enter ("2025-07-01", "Mer till det andra kontot", "50.00",
                        "1940", "1930"));
    auto later {m_company->chart_edition_plan (source (), "2026-01-01")};
    ASSERT_TRUE (later.has_value ());
    EXPECT_NE (later->etag, plan->etag);
    EXPECT_EQ (later->plan.gone.at (0).balance, 35000);

    /* Without the chart that the company has, nothing is said to be gone. */
    auto unknown {m_company->chart_edition_plan ({new_chart, std::nullopt, {}},
                                                 "2026-01-01")};
    ASSERT_TRUE (unknown.has_value ()) << code (unknown);
    EXPECT_FALSE (unknown->plan.from_known);
    EXPECT_TRUE (unknown->plan.gone.empty ());
    EXPECT_EQ (keys (unknown->plan.own), "1940 1935 3050 5090 5095");
}

TEST_P (ChartChangeTest, the_day_is_the_first_of_a_year_that_is_open)
{
    ASSERT_NO_FATAL_FAILURE (a_year ());
    auto plan {[this] (const std::string& day)
               { return code (m_company->chart_edition_plan (source (), day)); }};
    EXPECT_EQ (plan ("2026-02-01"), "chart-edition.day-invalid");
    EXPECT_EQ (plan ("2026-13-01"), "chart-edition.day-invalid");
    EXPECT_EQ (plan ("soon"), "chart-edition.day-invalid");
    EXPECT_EQ (plan ("2026-01-01"), "");

    /* A year that is closed is as it was. */
    ASSERT_TRUE (m_company->define_fiscal_year ("2025-01-01", "2025-12-31"));
    ASSERT_TRUE (lock ("2025-12-31"));
    ASSERT_TRUE (m_company->close_fiscal_year ("2025-01-01"));
    EXPECT_EQ (plan ("2025-01-01"), "chart-edition.year-closed");
    EXPECT_EQ (plan ("2026-01-01"), "");

    /* A file that is not there. */
    EXPECT_EQ (code (m_company->chart_edition_plan (
                   {ChartSource {"x", "se-test/not-there.gnucash-xea", ""},
                    std::nullopt, {}},
                   "2026-01-01")),
               "chart.template-unreadable");
}

TEST_P (ChartChangeTest, the_change_does_what_was_chosen_and_nothing_else)
{
    ASSERT_NO_FATAL_FAILURE (a_year ());
    ASSERT_TRUE (enter ("2026-02-01", "Hyra", "500.00", "5010", "1930"));
    const auto before {the_year_before ()};
    EXPECT_EQ (before,
               "1930 Checkräkningskonto 400.00, 1940 Övriga bankkonton 300.00, "
               "1935 Sparkonto 100.00, 2010 Eget kapital -1000.00, "
               "3050 Försäljning, äldre -200.00, 5010 Lokalhyra 400.00");
    auto events {m_company->history (1000)->items.size ()};
    auto vouchers {m_company->vouchers ({})->items.size ()};

    auto plan {m_company->chart_edition_plan (source (), "2026-01-01")};
    ASSERT_TRUE (plan.has_value ()) << code (plan);
    chart::Choices choices;
    choices.names = {"1930", "3001"};
    choices.replacements = {{"1940", "1920"}, {"3050", "3001"}};
    choices.hide_own_unused = true;
    auto done {m_company->change_chart_edition (source (), "2026-01-01", choices,
                                                plan->etag)};
    ASSERT_TRUE (done.has_value ()) << code (done) << " " << done.error ().message;
    EXPECT_EQ (done->chart, "se-test-new");
    EXPECT_EQ (done->from, "2026-01-01");
    EXPECT_EQ (done->added, 2);
    EXPECT_EQ (done->renamed, 3); /* Two names, and the number of the heading. */
    EXPECT_EQ (done->moved, 0);
    EXPECT_EQ (done->retyped, 0);
    EXPECT_EQ (done->hidden, 2);
    EXPECT_EQ (done->left, 2);
    EXPECT_FALSE (done->voucher.empty ());
    ASSERT_NO_FATAL_FAILURE (note_accounts ());

    /* One event in the processing history for all the accounts, one for each
     * of the two settings, and one voucher. */
    EXPECT_EQ (m_company->history (1000)->items.size (), events + 3);
    EXPECT_EQ (m_company->vouchers ({})->items.size (), vouchers + 1);

    /* The new accounts are where the chart has them. */
    auto giro {account ("1920")};
    EXPECT_EQ (giro.name, "PlusGiro");
    EXPECT_EQ (giro.type, "bank");
    EXPECT_EQ (giro.parent, m_accounts["19"]);
    EXPECT_EQ (account ("5011").parent, m_accounts["50"]);

    /* The names that were chosen, and no others. */
    auto bank {account ("1930")};
    EXPECT_EQ (bank.name, "Företagskonto");
    ASSERT_EQ (bank.earlier_names.size (), 1u);
    EXPECT_EQ (bank.earlier_names[0].until, "2026-01-01");
    EXPECT_EQ (bank.earlier_names[0].name, "Checkräkningskonto");
    EXPECT_EQ (account ("3001").name, "Försäljning inom Sverige");
    EXPECT_EQ (account ("2650").name, "Redovisningskonto för moms");
    EXPECT_TRUE (account ("2650").earlier_names.empty ());
    /* The heading has its number, and the name it had. */
    EXPECT_EQ (account ("19").name, "19 Kassa och bank");
    EXPECT_TRUE (account ("19").placeholder);

    /* What is gone: hidden without vouchers, kept and marked with them. */
    EXPECT_TRUE (account ("5090").hidden);
    EXPECT_EQ (account ("5090").left_chart, "");
    auto other_bank {account ("1940")};
    EXPECT_FALSE (other_bank.hidden);
    EXPECT_EQ (other_bank.number, "1940");
    EXPECT_EQ (other_bank.left_chart, "2026-01-01");
    EXPECT_EQ (other_bank.replaced_by, m_accounts["1920"]);
    auto old_sales {account ("3050")};
    EXPECT_EQ (old_sales.left_chart, "2026-01-01");
    EXPECT_EQ (old_sales.replaced_by, m_accounts["3001"]);
    /* The company's own. */
    EXPECT_TRUE (account ("5095").hidden);
    EXPECT_FALSE (account ("1935").hidden);
    EXPECT_EQ (account ("1935").left_chart, "");

    /* What stood on the account of the balance sheet is moved on the day;
     * the account of the result is left as it is. */
    auto moved {m_company->voucher (done->voucher)};
    ASSERT_TRUE (moved.has_value ()) << code (moved);
    EXPECT_EQ (moved->date, "2026-01-01");
    ASSERT_EQ (moved->lines.size (), 2u);
    std::map<std::string, std::string> lines;
    for (const auto& line : moved->lines)
        lines[line.account_number] = line.amount;
    EXPECT_EQ (lines["1920"], "300.00");
    EXPECT_EQ (lines["1940"], "-300.00");

    /* The year before is said as it was, to the letter. */
    EXPECT_EQ (the_year_before (), before);
    EXPECT_EQ (balances (m_company->trial_balance ("2026-01-01", "2026-12-31")),
               "1920 PlusGiro 300.00, 1930 Företagskonto -100.00, "
               "1940 Övriga bankkonton 0.00, 1935 Sparkonto 100.00, "
               "2010 Eget kapital -1000.00, 5010 Lokalhyra 500.00");

    /* The company says what it has now, and what it had. */
    auto info {*m_company->info ()};
    EXPECT_EQ (info.chart_template, "se-test-old");
    ASSERT_EQ (info.chart_editions.size (), 1u);
    EXPECT_EQ (info.chart_editions[0].from, "2026-01-01");
    EXPECT_EQ (info.chart_editions[0].chart, "se-test-new");
    EXPECT_EQ (info.chart_editions[0].checksum, plan->checksum);
    EXPECT_EQ (info.chart_editions[0].layout_before, "by-type");
    EXPECT_EQ (info.report_layout, "bas-2026");
    EXPECT_EQ (*m_company->report_layout_on ("2025-12-31"), "by-type");
    EXPECT_EQ (*m_company->report_layout_on ("2026-12-31"), "bas-2026");

    EXPECT_TRUE (m_company->verify ()->empty ());

    /* And so it is after the books have been read again. */
    ASSERT_NO_FATAL_FAILURE (reopen ());
    EXPECT_EQ (the_year_before (), before);
    EXPECT_EQ (account ("1940").replaced_by, m_accounts["1920"]);
    EXPECT_EQ (m_company->info ()->chart_editions.size (), 1u);
    EXPECT_TRUE (m_company->verify ()->empty ());

    /* The next change is from a later day; to the same chart, it has
     * nothing left to add. */
    EXPECT_EQ (code (m_company->chart_edition_plan (
                   {new_chart, new_chart, {}}, "2026-01-01")),
               "chart-edition.day-before-edition");
    auto again {m_company->chart_edition_plan ({new_chart, new_chart, {}},
                                               "2027-01-01")};
    ASSERT_TRUE (again.has_value ()) << code (again);
    EXPECT_TRUE (again->plan.added.empty ());
    EXPECT_EQ (keys (again->plan.names), "19 2650");
    EXPECT_TRUE (again->plan.gone.empty ());
}

TEST_P (ChartChangeTest, nothing_is_done_that_was_not_looked_at)
{
    ASSERT_NO_FATAL_FAILURE (a_year ());
    const auto before {the_year_before ()};
    auto plan {m_company->chart_edition_plan (source (), "2026-01-01")};
    ASSERT_TRUE (plan.has_value ()) << code (plan);
    auto accounts {m_company->accounts ()->size ()};
    auto events {m_company->history (1000)->items.size ()};
    auto change {[&] (const chart::Choices& choices, const std::string& etag)
                 {
                     return code (m_company->change_chart_edition (
                         source (), "2026-01-01", choices, etag));
                 }};

    /* The plan of another day, and no plan. */
    EXPECT_EQ (change ({}, ""), "conflict");
    EXPECT_EQ (change ({}, m_company->chart_edition_plan (source (), "2027-01-01")
                               ->etag),
               "conflict");

    chart::Choices choices;
    /* A name for an account that gets none. */
    choices.names = {"1910"};
    EXPECT_EQ (change (choices, plan->etag), "chart-edition.name-not-in-plan");
    choices.names = {"1920"};
    EXPECT_EQ (change (choices, plan->etag), "chart-edition.name-not-in-plan");
    choices.names.clear ();
    /* An account that stays cannot be replaced, nor one without vouchers. */
    choices.replacements = {{"1930", "1920"}};
    EXPECT_EQ (change (choices, plan->etag),
               "chart-edition.replacement-not-in-plan");
    choices.replacements = {{"5090", "5010"}};
    EXPECT_EQ (change (choices, plan->etag),
               "chart-edition.replacement-not-in-plan");
    /* Not by itself, by a heading, by an account that is gone as well, by
     * one that is not there, or by one of the other kind. */
    for (const char* by : {"1940", "19", "5090", "1999", "3001", ""})
    {
        choices.replacements = {{"1940", by}};
        EXPECT_EQ (change (choices, plan->etag),
                   "chart-edition.replacement-invalid") << by;
    }

    /* Something has been entered since the plan was looked at. */
    ASSERT_TRUE (enter ("2025-08-01", "Mer", "10.00", "1940", "1930"));
    choices.replacements = {{"1940", "1920"}};
    EXPECT_EQ (change (choices, plan->etag), "conflict");

    /* Nothing of all that was done. */
    EXPECT_EQ (m_company->accounts ()->size (), accounts);
    EXPECT_EQ (m_company->history (1000)->items.size (), events);
    EXPECT_TRUE (m_company->info ()->chart_editions.empty ());
    EXPECT_EQ (account ("1930").name, "Checkräkningskonto");
    EXPECT_NE (the_year_before (), before); /* But for the voucher. */
    EXPECT_TRUE (m_company->verify ()->empty ());
}

TEST_P (ChartChangeTest, a_balance_is_not_moved_on_a_day_that_is_posted)
{
    ASSERT_NO_FATAL_FAILURE (a_year ());
    ASSERT_TRUE (enter ("2026-01-15", "Hyra", "500.00", "5010", "1930"));
    ASSERT_TRUE (lock ("2026-01-31"));

    auto plan {m_company->chart_edition_plan (source (), "2026-01-01")};
    ASSERT_TRUE (plan.has_value ()) << code (plan);
    EXPECT_FALSE (plan->balances_movable);
    chart::Choices choices;
    choices.replacements = {{"1940", "1920"}};
    EXPECT_EQ (code (m_company->change_chart_edition (source (), "2026-01-01",
                                                      choices, plan->etag)),
               "chart-edition.balances-posted");
    EXPECT_TRUE (m_company->info ()->chart_editions.empty ());

    /* An account of the result has nothing to move, and neither has one
     * that nothing stands on. */
    choices.replacements = {{"3050", "3001"}};
    auto done {m_company->change_chart_edition (source (), "2026-01-01", choices,
                                                plan->etag)};
    ASSERT_TRUE (done.has_value ()) << code (done) << " " << done.error ().message;
    EXPECT_EQ (done->voucher, "");
    EXPECT_EQ (done->left, 2);
    ASSERT_NO_FATAL_FAILURE (note_accounts ());
    EXPECT_EQ (account ("1940").left_chart, "2026-01-01");
    EXPECT_EQ (account ("1940").replaced_by, "");
    EXPECT_EQ (account ("3050").replaced_by, m_accounts["3001"]);
    EXPECT_TRUE (m_company->verify ()->empty ());
}

TEST_P (ChartChangeTest, an_account_that_is_in_the_chart_again_is_not_marked)
{
    ASSERT_NO_FATAL_FAILURE (a_year ());
    auto plan {m_company->chart_edition_plan (source (), "2026-01-01")};
    ASSERT_TRUE (plan.has_value ()) << code (plan);
    auto done {m_company->change_chart_edition (source (), "2026-01-01", {},
                                                plan->etag)};
    ASSERT_TRUE (done.has_value ()) << code (done) << " " << done.error ().message;
    EXPECT_EQ (done->left, 2);
    EXPECT_EQ (done->back, 0);
    EXPECT_EQ (account ("1940").left_chart, "2026-01-01");

    /* The older chart has both of them. */
    const ChartEditionSource back {old_chart, new_chart, {}};
    plan = m_company->chart_edition_plan (back, "2027-01-01");
    ASSERT_TRUE (plan.has_value ()) << code (plan);
    EXPECT_EQ (keys (plan->plan.back), "1940 3050");
    done = m_company->change_chart_edition (back, "2027-01-01", {}, plan->etag);
    ASSERT_TRUE (done.has_value ()) << code (done) << " " << done.error ().message;
    EXPECT_EQ (done->back, 2);
    EXPECT_EQ (account ("1940").left_chart, "");
    EXPECT_EQ (account ("3050").left_chart, "");
    EXPECT_TRUE (m_company->verify ()->empty ());
}

TEST_P (ChartChangeTest, a_name_that_cannot_be_remembered_is_kept)
{
    /* 4000 bytes, more than what is remembered takes; 2000 characters, which
     * PostgreSQL has room for in the name of an account (2048). */
    AccountChange longer;
    longer.name.emplace ();
    for (auto i {0}; i < 2000; i++)
        *longer.name += "å";
    ASSERT_TRUE (m_company->update_account (m_accounts["1930"], longer,
                                            account ("1930").etag).has_value ());
    auto plan {m_company->chart_edition_plan (source (), "2026-01-01")};
    ASSERT_TRUE (plan.has_value ()) << code (plan);
    chart::Choices choices;
    choices.names = {"1930"};
    EXPECT_EQ (code (m_company->change_chart_edition (source (), "2026-01-01",
                                                      choices, plan->etag)),
               "chart-edition.names-too-long");
    /* Nothing was done, and without that name it can be. */
    EXPECT_TRUE (m_company->info ()->chart_editions.empty ());
    auto done {m_company->change_chart_edition (source (), "2026-01-01", {},
                                                plan->etag)};
    ASSERT_TRUE (done.has_value ()) << code (done) << " " << done.error ().message;
    EXPECT_EQ (account ("1930").name.size (), 4000u);
}

TEST_P (ChartChangeTest, every_name_at_once)
{
    ASSERT_NO_FATAL_FAILURE (a_year ());
    auto plan {m_company->chart_edition_plan (source (), "2026-01-01")};
    ASSERT_TRUE (plan.has_value ()) << code (plan);
    chart::Choices choices;
    choices.all_names = true;
    auto done {m_company->change_chart_edition (source (), "2026-01-01", choices,
                                                plan->etag)};
    ASSERT_TRUE (done.has_value ()) << code (done) << " " << done.error ().message;
    EXPECT_EQ (done->renamed, 4);
    EXPECT_EQ (done->hidden, 1); /* Not the company's own. */
    ASSERT_NO_FATAL_FAILURE (note_accounts ());
    EXPECT_EQ (account ("19").name, "Kassa och bank");
    EXPECT_EQ (account ("2650").name, "Momsredovisningskonto");
    EXPECT_FALSE (account ("5095").hidden);
    /* What is said of the year before has the names of then. */
    EXPECT_EQ (the_year_before (),
               "1930 Checkräkningskonto 400.00, 1940 Övriga bankkonton 300.00, "
               "1935 Sparkonto 100.00, 2010 Eget kapital -1000.00, "
               "3050 Försäljning, äldre -200.00, 5010 Lokalhyra 400.00");
    EXPECT_TRUE (m_company->verify ()->empty ());
}

INSTANTIATE_TEST_SUITE_P (Storage, ChartChangeTest,
                          ::testing::ValuesIn (storages ()));
