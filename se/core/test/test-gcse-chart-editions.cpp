// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-chart-editions.cpp
 *  @brief A company whose chart of accounts has changed to another edition:
 *  what is said of a day has the names, the layout and the roles of that
 *  day, in books.
 *
 *  The change itself is made behind the back of the company here, with the
 *  functions of the engine that the command is built of.
 *
 *  Design: docs/design/19-chart-editions.md.
 */

#include "core-fixture.hpp"

#include <chart-roles.hpp>

namespace
{

const std::string checksum (64, 'c');

LayoutNode
part (const std::string& kind, const std::string& id, bool credit,
      std::vector<std::string> types = {})
{
    LayoutNode node;
    node.kind = kind;
    node.id = id;
    node.title = {{"sv", "sv:" + id}, {"en", "en:" + id}};
    node.credit = credit;
    node.types = std::move (types);
    return node;
}

/* A layout by the types of the accounts. */
ReportLayout
by_type ()
{
    return {"typed",
            {part ("accounts", "assets", false,
                   {"asset", "bank", "cash", "receivable"}),
             part ("result", "carried", true)},
            {part ("accounts", "income", true, {"income"}),
             part ("accounts", "costs", true, {"expense"}),
             part ("total", "result", true)}};
}

/* The accounts of a report, as "1930 Name, 5010 Name". */
std::string
accounts_of (const Result<Report>& report)
{
    if (!report)
        return report.error ().code;
    std::string text;
    for (const auto& row : report->rows)
        if (row.kind == "account")
            text += (text.empty () ? "" : ", ") + row.number + " " + row.label;
    return text;
}

std::string
accounts_of (const Result<TrialBalance>& balance)
{
    if (!balance)
        return balance.error ().code;
    std::string text;
    for (const auto& row : balance->rows)
        text += (text.empty () ? "" : ", ") + row.number + " " + row.name;
    return text;
}

std::string
accounts_of (const Result<GeneralLedger>& ledger)
{
    if (!ledger)
        return ledger.error ().code;
    std::string text;
    for (const auto& section : ledger->accounts)
        text += (text.empty () ? "" : ", ") + section.account.number + " " +
            section.account.name;
    return text;
}

std::string
lines_of (const Result<Voucher>& voucher)
{
    if (!voucher)
        return voucher.error ().code;
    std::string text;
    for (const auto& line : voucher->lines)
        text += (text.empty () ? "" : ", ") + line.account_number + " " +
            line.account_name;
    return text;
}

} // namespace

class ChartEditionTest : public CoreTest
{
protected:
    static QofBook* book ()
    {
        return qof_session_get_book (gnc_get_current_session ());
    }
    static ::Account* in_engine (const std::string& number)
    {
        return gnc_account_lookup_by_code (gnc_book_get_root_account (book ()),
                                           number.c_str ());
    }
    /* What the change of the chart does to an account that has another name
     * in the new edition. */
    void rename (const std::string& number, const std::string& day,
                 const std::string& name)
    {
        auto account {in_engine (number)};
        ASSERT_NE (account, nullptr) << number;
        ASSERT_TRUE (gnc_se_account_rename_from (account, day, name)) << number;
    }
    /* What it does to the company. */
    void change (const std::string& first,
                 const std::vector<chart::Edition>& editions)
    {
        ASSERT_TRUE (gnc_se_book_set_setting (book (), "chart-template", first));
        ASSERT_TRUE (gnc_se_book_set_setting (
            book (), "chart-editions", chart::editions_as_text (editions)));
    }
};

TEST_P (ChartEditionTest, what_is_said_of_a_day_has_the_names_of_that_day)
{
    auto before {enter ("2025-03-01", "Hyra", "400.00", "5010", "1930")};
    auto after {enter ("2026-03-01", "Hyra", "500.00", "5010", "1930")};
    ASSERT_TRUE (before.has_value () && after.has_value ());
    auto unchanged {m_company->account (m_accounts["5010"])->etag};
    auto untouched {m_company->account (m_accounts["3001"])->etag};
    ASSERT_NO_FATAL_FAILURE (rename ("5010", "2026-01-01", "Lokalhyra och arrende"));
    ASSERT_NO_FATAL_FAILURE (rename ("1930", "2026-01-01", "Checkräkning"));

    /* The account is what it is now, and says what it was. */
    auto rent {*m_company->account (m_accounts["5010"])};
    EXPECT_EQ (rent.name, "Lokalhyra och arrende");
    ASSERT_EQ (rent.earlier_names.size (), 1u);
    EXPECT_EQ (rent.earlier_names[0].until, "2026-01-01");
    EXPECT_EQ (rent.earlier_names[0].name, "Lokalhyra");
    EXPECT_NE (rent.etag, unchanged);
    auto sales {*m_company->account (m_accounts["3001"])};
    EXPECT_TRUE (sales.earlier_names.empty ());
    EXPECT_EQ (sales.etag, untouched);

    const std::string then {"1930 Företagskonto, 5010 Lokalhyra"};
    const std::string now {"1930 Checkräkning, 5010 Lokalhyra och arrende"};

    EXPECT_EQ (accounts_of (m_company->trial_balance ("2025-01-01", "2025-12-31")),
               then);
    EXPECT_EQ (accounts_of (m_company->trial_balance ("2026-01-01", "2026-12-31")),
               now);
    /* A period over the change has the names of its last day. */
    EXPECT_EQ (accounts_of (m_company->trial_balance ("2025-07-01", "2026-06-30")),
               now);
    EXPECT_EQ (accounts_of (m_company->trial_balance ("2025-01-01", "2025-12-31",
                                                      true)),
               "");

    EXPECT_EQ (accounts_of (m_company->general_ledger ({"2025-01-01",
                                                        "2025-12-31"})),
               then);
    EXPECT_EQ (accounts_of (m_company->general_ledger ({"2026-01-01",
                                                        "2026-12-31"})),
               now);
    auto ledger {m_company->ledger ({m_accounts["5010"], "2025-01-01",
                                     "2025-12-31"})};
    ASSERT_TRUE (ledger.has_value ()) << code (ledger);
    EXPECT_EQ (ledger->account.name, "Lokalhyra");
    ledger = m_company->ledger ({m_accounts["5010"], "2026-01-01", "2026-12-31"});
    ASSERT_TRUE (ledger.has_value ()) << code (ledger);
    EXPECT_EQ (ledger->account.name, "Lokalhyra och arrende");

    /* A voucher has the names of its day. */
    EXPECT_EQ (lines_of (m_company->voucher (before->id)),
               "5010 Lokalhyra, 1930 Företagskonto");
    EXPECT_EQ (lines_of (m_company->voucher (after->id)),
               "5010 Lokalhyra och arrende, 1930 Checkräkning");

    EXPECT_EQ (accounts_of (m_company->result_report (by_type (),
                                                      {"2025-01-01", "2025-12-31"})),
               "5010 Lokalhyra");
    EXPECT_EQ (accounts_of (m_company->result_report (by_type (),
                                                      {"2026-01-01", "2026-12-31"})),
               "5010 Lokalhyra och arrende");
    EXPECT_EQ (accounts_of (m_company->balance_report (by_type (),
                                                       {"2025-01-01", "2025-12-31"})),
               "1930 Företagskonto");
    EXPECT_EQ (accounts_of (m_company->balance_report (by_type (),
                                                       {"2026-01-01", "2026-12-31"})),
               "1930 Checkräkning");

    /* Once more, and the names are three. */
    ASSERT_NO_FATAL_FAILURE (rename ("5010", "2027-01-01", "Hyra av lokal"));
    EXPECT_EQ (accounts_of (m_company->trial_balance ("2025-01-01", "2025-12-31")),
               then);
    EXPECT_EQ (accounts_of (m_company->trial_balance ("2026-01-01", "2026-12-31")),
               now);
    EXPECT_EQ (lines_of (m_company->voucher (after->id)),
               "5010 Lokalhyra och arrende, 1930 Checkräkning");
    rent = *m_company->account (m_accounts["5010"]);
    EXPECT_EQ (rent.name, "Hyra av lokal");
    ASSERT_EQ (rent.earlier_names.size (), 2u);
    EXPECT_EQ (rent.earlier_names[1].until, "2027-01-01");
    EXPECT_EQ (rent.earlier_names[1].name, "Lokalhyra och arrende");

    /* An ordinary change of the name is of every day, as it was. */
    sales = *m_company->account (m_accounts["3001"]);
    AccountChange renamed;
    renamed.name = "Varuförsäljning";
    ASSERT_TRUE (m_company->update_account (sales.id, renamed, sales.etag));
    ASSERT_TRUE (enter ("2025-04-01", "Sålt", "100.00", "1930", "3001"));
    EXPECT_EQ (accounts_of (m_company->result_report (by_type (),
                                                      {"2025-01-01", "2025-12-31"})),
               "3001 Varuförsäljning, 5010 Lokalhyra");
    EXPECT_TRUE (m_company->verify ()->empty ());
}

TEST_P (ChartEditionTest, the_company_says_which_editions_it_has_had)
{
    auto info {*m_company->info ()};
    EXPECT_TRUE (info.chart_editions.empty ());
    auto etag {info.etag};

    ASSERT_NO_FATAL_FAILURE (change ("bas-2019-k1", {}));
    info = *m_company->info ();
    EXPECT_EQ (info.chart_template, "bas-2019-k1");
    EXPECT_TRUE (info.chart_editions.empty ());
    /* The template alone is not what a change of the company is held
     * against, as before. */
    EXPECT_EQ (info.etag, etag);

    std::vector<chart::Edition> editions {
        {"2026-01-01", "bas-2026-ab-k2", checksum, "by-type"},
        {"2028-01-01", "bas-2028-ab-k2", "", ""}};
    ASSERT_NO_FATAL_FAILURE (change ("bas-2019-k1", editions));
    info = *m_company->info ();
    EXPECT_EQ (info.chart_template, "bas-2019-k1");
    EXPECT_EQ (info.chart_editions, editions);
    EXPECT_NE (info.etag, etag);

    /* What was looked at before the change is not what is changed. */
    CompanyChange other;
    other.name = "Annat namn AB";
    EXPECT_EQ (code (m_company->update_company (other, etag)), "conflict");
    ASSERT_TRUE (m_company->update_company (other, info.etag));
    EXPECT_EQ (m_company->info ()->chart_editions, editions);
}

TEST_P (ChartEditionTest, a_report_of_a_day_has_the_layout_of_that_day)
{
    EXPECT_EQ (*m_company->report_layout_on ("2025-12-31"), "");
    EXPECT_EQ (*m_company->report_layout_on (""), "");
    CompanyChange chosen;
    chosen.report_layout = "bas-2026";
    ASSERT_TRUE (m_company->update_company (chosen, m_company->info ()->etag));
    EXPECT_EQ (*m_company->report_layout_on ("2025-12-31"), "bas-2026");

    ASSERT_NO_FATAL_FAILURE (change (
        "bas-2019-k1", {{"2026-01-01", "bas-2026-ab-k2", checksum, "by-type"}}));
    EXPECT_EQ (*m_company->report_layout_on ("2025-12-31"), "by-type");
    EXPECT_EQ (*m_company->report_layout_on ("2026-01-01"), "bas-2026");
    EXPECT_EQ (*m_company->report_layout_on ("2030-06-30"), "bas-2026");
    EXPECT_EQ (*m_company->report_layout_on (""), "bas-2026");

    /* A company that had none before the change. */
    ASSERT_NO_FATAL_FAILURE (change (
        "own", {{"2026-01-01", "bas-2026-ab-k2", checksum, ""},
                {"2028-01-01", "bas-2028-ab-k2", checksum, "bas-2026"}}));
    chosen.report_layout = "bas-2028";
    ASSERT_TRUE (m_company->update_company (chosen, m_company->info ()->etag));
    EXPECT_EQ (*m_company->report_layout_on ("2025-12-31"), "");
    EXPECT_EQ (*m_company->report_layout_on ("2027-12-31"), "bas-2026");
    EXPECT_EQ (*m_company->report_layout_on ("2028-01-01"), "bas-2028");
}

INSTANTIATE_TEST_SUITE_P (Storage, ChartEditionTest,
                          ::testing::ValuesIn (storages ()));
