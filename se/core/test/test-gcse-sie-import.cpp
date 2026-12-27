// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/* What a SIE file becomes in a company, planned without the engine: the
 * company is made up here. Design: docs/design/14-sie-import.md. */

#include <sie-import.hpp>

#include <gtest/gtest.h>

#include <fstream>
#include <iterator>
#include <regex>
#include <string>

using namespace gcse::sie;

namespace
{

Date
day (int year, unsigned month, unsigned day)
{
    return Date {std::chrono::year {year}, std::chrono::month {month},
                 std::chrono::day {day}};
}

/* A part of BAS: groups, types and names. */
const KnownAccounts chart {
    {"19", {"Kassa och bank", "asset", true, false, ""}},
    {"1930", {"Företagskonto", "bank", false, false, ""}},
    {"20", {"Eget kapital", "equity", true, false, ""}},
    {"2081", {"Aktiekapital", "equity", false, false, ""}},
    {"2099", {"Årets resultat", "equity", false, false, ""}},
    {"30", {"Försäljning", "income", true, false, ""}},
    {"3001", {"Försäljning 25 %", "income", false, false, ""}},
    {"50", {"Lokaler", "expense", true, false, ""}},
    {"5010", {"Lokalhyra", "expense", false, false, ""}},
    {"89", {"Skatter och resultat", "expense", true, false, ""}},
    {"8999", {"Årets resultat", "expense", false, false, ""}},
};

const std::string head {
    "#FLAGGA 0\n#PROGRAM Test 1\n#FORMAT PC8\n#GEN 20260401\n#SIETYP 4\n"
    "#FNAMN \"Testbolaget AB\"\n#ORGNR 556000-0001\n"};
const std::string year {"#RAR 0 20260101 20261231\n#RAR -1 20250101 20251231\n"};
const std::string accounts {
    "#KONTO 1930 Bank\n#KONTO 2081 Aktiekapital\n#KONTO 2099 Resultat\n"
    "#KONTO 3001 Sales\n#KONTO 5010 Hyra\n#KONTO 8999 Resultat\n"};

std::string
voucher (const std::string& series, const std::string& number,
         const std::string& date, int amount, const std::string& to = "1930",
         const std::string& from = "3001")
{
    return "#VER \"" + series + "\" \"" + number + "\" " + date + " Text\n{\n"
        "#TRANS " + to + " {} " + std::to_string (amount) + "\n"
        "#TRANS " + from + " {} " + std::to_string (-amount) + "\n}\n";
}

class SieImportTest : public ::testing::Test
{
protected:
    SieImportTest ()
    {
        m_books.organisation_number = "556000-0001";
        m_books.today = day (2026, 6, 30);
        m_books.any_vouchers = [this] (const Date& from, const Date& to)
                               { return m_voucher && from <= *m_voucher &&
                                        *m_voucher <= to; };
        m_books.any_preliminary = [this] (const Date& to)
                                  { return m_preliminary && *m_preliminary <= to; };
        m_books.standing = [this] (const Date&) { return m_standing; };
        m_books.next_number = [this] (const std::string&, const Date&)
                              { return m_next; };
    }

    /* A company that has the accounts and the year before. */
    void established ()
    {
        for (const auto& [number, account] : chart)
            m_books.accounts[number] = account;
        m_books.series = {{"A", false}, {"IB", true}};
        m_books.years = {{day (2025, 1, 1), day (2025, 12, 31)}};
        m_books.lock_date = day (2025, 12, 31);
        m_voucher = day (2025, 12, 31);
    }

    const Plan& plan (const std::string& rest)
    {
        m_plan = make_plan (read (head + rest), m_books, m_choices, chart);
        return m_plan;
    }

    bool found (const std::string& code, Weight weight,
                const std::string& detail = {}) const
    {
        for (const auto& one : m_plan.findings)
            if (one.code == code && one.weight == weight &&
                (detail.empty () || one.detail == detail))
                return true;
        std::string all;
        for (const auto& one : m_plan.findings)
            all += one.code + " (" + one.detail + ") ";
        ADD_FAILURE () << code << " is not among: " << all;
        return false;
    }

    const PlannedAccount* account (const std::string& number) const
    {
        for (const auto& one : m_plan.accounts)
            if (one.number == number)
                return &one;
        return nullptr;
    }

    /* Every voucher that is planned comes to zero, and every row is on an
     * account that is there or is made. */
    void expect_sound ()
    {
        for (const auto& one : m_plan.vouchers)
        {
            int64_t sum {0};
            for (const auto& row : one.rows)
            {
                sum += row.amount;
                EXPECT_TRUE (account (row.account) ||
                             m_books.accounts.contains (row.account))
                    << row.account;
            }
            EXPECT_EQ (sum, 0) << one.series << one.number;
        }
        std::set<int> places;
        for (const auto& one : m_plan.vouchers)
            places.insert (one.place);
        EXPECT_EQ (places.size (), m_plan.vouchers.size ());
        if (!places.empty ())
        {
            EXPECT_EQ (*places.rbegin () + 1,
                       static_cast<int> (m_plan.vouchers.size ()));
        }
    }

    /* What an account comes to through all that is planned. */
    int64_t balance (const std::string& number) const
    {
        int64_t sum {0};
        for (const auto& one : m_plan.vouchers)
            for (const auto& row : one.rows)
                if (row.account == number)
                    sum += row.amount;
        return sum;
    }

    Books m_books;
    Choices m_choices;
    Plan m_plan;
    std::optional<Date> m_voucher, m_preliminary;
    std::map<std::string, int64_t> m_standing;
    int64_t m_next = 1;
};

const std::string opening {"#IB 0 1930 500\n#IB 0 2081 -500\n"};

} // namespace

TEST_F (SieImportTest, a_company_moves_in)
{
    plan (year + accounts + opening + "#UB 0 1930 600\n#UB 0 2081 -500\n"
          "#RES 0 3001 -100\n" + voucher ("A", "2", "20260110", 60) +
          voucher ("B", "1", "20260105", 10) + voucher ("A", "5", "20260109", 30));
    EXPECT_EQ (m_plan.kind, Kind::BOOKS);
    EXPECT_TRUE (m_plan.findings.empty ());
    EXPECT_FALSE (m_plan.stopped ());
    EXPECT_FALSE (m_plan.to_confirm ());
    expect_sound ();
    ASSERT_EQ (m_plan.years.size (), 1u);
    EXPECT_EQ (m_plan.balance_series, "IB");
    EXPECT_TRUE (m_plan.make_balance_series);

    ASSERT_EQ (m_plan.vouchers.size (), 4u);
    const auto& first {m_plan.vouchers[0]};
    EXPECT_EQ (first.series, "IB");
    EXPECT_EQ (first.number, 1);
    EXPECT_EQ (format_date (first.date), "2025-12-31");
    EXPECT_EQ (first.place, 0);
    /* Posted by number, and placed by day. */
    EXPECT_EQ (m_plan.vouchers[1].number, 2);
    EXPECT_EQ (m_plan.vouchers[2].number, 5);
    EXPECT_EQ (m_plan.vouchers[2].place, 2);
    EXPECT_EQ (m_plan.vouchers[2].origin, "A 5");
    EXPECT_EQ (m_plan.vouchers[3].series, "B");
    EXPECT_EQ (m_plan.vouchers[3].place, 1);
    EXPECT_EQ (m_plan.posts, 3);

    ASSERT_EQ (m_plan.series.size (), 2u);
    EXPECT_EQ (m_plan.series[0].gaps, "1, 3\u20134");
    EXPECT_EQ (m_plan.series[0].first, 2);
    EXPECT_EQ (m_plan.series[0].last, 5);
    EXPECT_TRUE (m_plan.series[0].make);
    EXPECT_EQ (m_plan.series[1].gaps, "");
    EXPECT_EQ (format_date (m_plan.lock_date.value ()), "2026-01-10");

    /* The headings first, and only those that are needed. */
    ASSERT_NE (account ("30"), nullptr);
    EXPECT_TRUE (m_plan.accounts[0].heading);
    EXPECT_EQ (account ("1930")->name, "Bank");
    EXPECT_EQ (account ("1930")->type, "bank");
    EXPECT_EQ (account ("1930")->parent, "19");
    EXPECT_EQ (account ("8999")->type, "expense");
}

TEST_F (SieImportTest, accounts_get_their_type_from_the_file_and_the_number)
{
    plan (year + "#KONTO 1930 x\n#KTYP 1930 K\n#KONTO 2010 x\n#KTYP 2010 S\n"
          "#KONTO 2640 x\n#KTYP 2640 S\n#KONTO 9000 x\n#KONTO 8310 x\n"
          "#KONTO 7700 x\n#KONTO 5010 x\n#SRU 5010 7513\n#SRU 5010 a-b\n"
          "#IB 0 7700 5\n#IB 0 2010 -5\n" + voucher ("A", "1", "20260110", 5,
                                                     "5010", "4711"));
    EXPECT_EQ (account ("1930")->type, "expense"); /* As the file says. */
    EXPECT_EQ (account ("2010")->type, "equity");
    EXPECT_EQ (account ("2640")->type, "liability");
    EXPECT_EQ (account ("9000")->type, "expense");
    EXPECT_EQ (account ("8310")->type, "income");
    EXPECT_EQ (account ("7700")->type, "asset"); /* It has a balance. */
    EXPECT_EQ (account ("5010")->reporting_code, "7513");
    EXPECT_EQ (account ("4711")->name, "4711");
    EXPECT_TRUE (found ("sie.account-not-declared", Weight::REMARK, "4711"));
    EXPECT_TRUE (found ("sie.reporting-code-not-read", Weight::REMARK,
                        "5010: a-b"));
    EXPECT_FALSE (m_plan.stopped ());
}

TEST_F (SieImportTest, accounts_that_are_here)
{
    m_books.accounts = {{"1930", {"Vårt namn", "bank", false, false, "7281"}},
                        {"2081", {"Aktiekapital", "equity", false, false, ""}},
                        {"3001", {"Heading", "income", true, false, ""}},
                        {"5010", {"Rent", "expense", false, true, ""}}};
    plan (year + accounts + "#SRU 1930 1\n#SRU 2081 7301\n" + opening +
          voucher ("A", "1", "20260110", 5) +
          voucher ("A", "2", "20260110", 5, "5010", "1930"));
    EXPECT_TRUE (found ("sie.account-is-heading", Weight::STOPS, "3001"));
    EXPECT_TRUE (found ("sie.account-in-other-currency", Weight::STOPS, "5010"));
    EXPECT_EQ (m_plan.reporting_codes,
               (std::map<std::string, std::string> {{"2081", "7301"}}));
    ASSERT_EQ (m_plan.other_names.size (), 3u);
    EXPECT_EQ (m_plan.other_names[0].here, "Vårt namn");
    EXPECT_EQ (m_plan.other_names[0].in_file, "Bank");
    /* There are no groups here, so none are made. */
    EXPECT_EQ (account ("19"), nullptr);
    EXPECT_EQ (account ("2099")->parent, "");
}

TEST_F (SieImportTest, series_that_cannot_be_kept)
{
    m_choices.kind = Kind::BOOKS; /* These files have no balances. */
    plan (year + accounts + voucher ("", "1", "20260110", 1) +
          voucher ("A", "1", "20260111", 2) + voucher ("Löner", "x1", "20260113", 3) +
          voucher ("Löner", "x2", "20260112", 4) +
          voucher ("C", "1", "20260113", 5) + voucher ("C", "1", "20260101", 6));
    expect_sound ();
    EXPECT_FALSE (m_plan.stopped ());
    EXPECT_TRUE (found ("sie.series-renamed", Weight::CONFIRM, "\"\" → A2"));
    EXPECT_TRUE (found ("sie.series-renamed", Weight::CONFIRM, "\"Löner\" → Loner"));
    EXPECT_TRUE (found ("sie.series-renumbered", Weight::CONFIRM, "Loner"));
    EXPECT_TRUE (found ("sie.series-renumbered", Weight::CONFIRM, "C"));
    std::vector<std::string> order;
    for (const auto& one : m_plan.vouchers)
        order.push_back (one.series + std::to_string (one.number) + "=" +
                         one.origin + ":" +
                         std::to_string (one.rows[0].amount / 100));
    EXPECT_EQ (order, (std::vector<std::string> {
        "A21=1:1", "A1=A 1:2", "Loner1=Löner x2:4", "Loner2=Löner x1:3",
        "C1=C 1:6", "C2=C 1:5"}));

    /* What has been chosen is not asked about. */
    m_choices.series = {{"", "X"}, {"Löner", "L"}};
    plan (year + accounts + voucher ("", "1", "20260110", 1) +
          voucher ("Löner", "1", "20260113", 3));
    EXPECT_TRUE (m_plan.findings.empty ());
    EXPECT_EQ (m_plan.series[1].code, "L");
    EXPECT_FALSE (m_plan.series[1].renumbered);
    m_choices.series = {{"", "L"}, {"Löner", "L"}};
    plan (year + accounts + voucher ("", "1", "20260110", 1) +
          voucher ("Löner", "1", "20260113", 3));
    EXPECT_TRUE (found ("sie.series-taken-twice", Weight::STOPS, "L"));
    m_choices.series = {{"", "Å"}};
    plan (year + accounts + voucher ("", "1", "20260110", 1));
    EXPECT_TRUE (found ("sie.series-invalid", Weight::STOPS, "Å"));
}

TEST_F (SieImportTest, a_series_of_the_file_that_is_called_what_ours_is)
{
    plan (year + accounts + opening + voucher ("IB", "1", "20260110", 1));
    EXPECT_EQ (m_plan.balance_series, "IB2");
    EXPECT_EQ (m_plan.series[0].code, "IB");
    EXPECT_FALSE (m_plan.stopped ());
}

TEST_F (SieImportTest, a_voucher_without_rows_is_voided)
{
    m_choices.kind = Kind::BOOKS; /* These files have no balances. */
    plan (year + accounts + voucher ("A", "1", "20260110", 1) +
          "#VER A 2 20260111 Makulerad\n{\n}\n" +
          voucher ("A", "3", "20260112", 1) + "#VER A 4 20260111 x\n{\n}\n");
    EXPECT_TRUE (found ("sie.voucher-voided", Weight::REMARK, "A 2"));
    /* It is there, and is not among the numbers that the file lacks. */
    EXPECT_EQ (m_plan.series[0].gaps, "");
    EXPECT_EQ (m_plan.series[0].voided, "2, 4");
    EXPECT_EQ (m_plan.posts, 2);
    EXPECT_EQ (m_plan.vouchers.size (), 4u);
    EXPECT_TRUE (m_plan.vouchers[1].rows.empty ());
    plan (year + accounts + voucher ("A", "1", "20260110", 1) +
          "#VER A 4 20260111 x\n{\n}\n#VER A 5 20260111 x\n{\n}\n" +
          voucher ("A", "7", "20260112", 1));
    EXPECT_EQ (m_plan.series[0].gaps, "2\u20133, 6");
    EXPECT_EQ (m_plan.series[0].voided, "4\u20135");
    plan (year + accounts + "#VER B 1 20260111 Makulerad\n{\n}\n");
    EXPECT_TRUE (found ("sie.nothing-to-import", Weight::STOPS));
}

TEST_F (SieImportTest, what_a_voucher_was_fits_in_the_books)
{
    m_choices.kind = Kind::BOOKS;
    /* "#IB" is what one that is made from balances has. */
    plan (year + accounts + voucher ("#IB", "", "20260110", 1));
    EXPECT_EQ (m_plan.vouchers.at (0).origin, "\"#IB\"");
    plan (year + accounts + voucher ("A", std::string (498, 'x'), "20260110", 1));
    EXPECT_FALSE (m_plan.stopped ());
    plan (year + accounts + voucher ("A", std::string (499, 'x'), "20260110", 1));
    EXPECT_TRUE (found ("sie.text-too-long", Weight::STOPS));
    auto objects {[&] (size_t size)
                  {
                      return year + accounts + "#VER A 1 20260110\n{\n"
                          "#TRANS 1930 {1 " + std::string (size, ';') +
                          "} 1\n#TRANS 3001 {} -1\n}\n";
                  }};
    /* Each ";" takes three; with them "1", and three marks between. */
    plan (objects (1131));
    EXPECT_FALSE (m_plan.stopped ());
    plan (objects (1133));
    EXPECT_TRUE (found ("sie.text-too-long", Weight::STOPS, "1930"));
}

TEST_F (SieImportTest, rows_with_another_day)
{
    m_choices.kind = Kind::BOOKS;
    plan (year + accounts + voucher ("A", "1", "20260110", 1) +
          "#VER A 2 20260110\n{\n#TRANS 1930 {} 1 20260210\n"
          "#TRANS 3001 {} -1 20260210\n}\n"
          "#VER A 3 20260110\n{\n#TRANS 1930 {} 1 20260110\n"
          "#TRANS 3001 {} -1\n}\n");
    EXPECT_TRUE (found ("sie.row-dates-differ", Weight::REMARK, "1"));
    EXPECT_EQ (format_date (m_plan.vouchers.at (1).date), "2026-01-10");
}

TEST_F (SieImportTest, opening_balances_that_do_not_come_to_zero)
{
    plan (year + accounts + "#IB 0 1930 700\n#IB 0 2081 -500\n" +
          voucher ("A", "1", "20260110", 1));
    expect_sound ();
    EXPECT_TRUE (found ("sie.opening-not-balanced", Weight::CONFIRM,
                        "200.00 → 2099"));
    EXPECT_EQ (m_plan.difference, 20000);
    EXPECT_EQ (balance ("2099"), -20000);
    m_choices.difference_account = "2081";
    plan (year + accounts + "#IB 0 1930 700\n#IB 0 2081 -500\n" +
          voucher ("A", "1", "20260110", 1));
    EXPECT_EQ (balance ("2081"), -70000);
    m_choices.difference_account = "1234";
    plan (year + accounts + "#IB 0 1930 700\n#IB 0 2081 -500\n" +
          voucher ("A", "1", "20260110", 1));
    EXPECT_TRUE (found ("sie.account-unknown", Weight::STOPS, "1234"));

    /* One that only the chart has. */
    m_choices.difference_account = "2099";
    plan (year + "#KONTO 1930 x\n#IB 0 1930 700\n" +
          voucher ("A", "1", "20260110", 1));
    expect_sound ();
    ASSERT_NE (account ("2099"), nullptr);
    EXPECT_EQ (account ("2099")->name, "Årets resultat");
}

/* The year before: 1000 in sales, 400 in rent; opened with 500. */
static const std::string last_year {
    "#IB -1 1930 500\n#IB -1 2081 -500\n#UB -1 1930 1100\n#UB -1 2081 -500\n"
    "#RES -1 3001 -1000\n#RES -1 5010 400\n"};

/* Design 19: which accounts the result of a year is on is said by the
 * chart that the company has. */
TEST_F (SieImportTest, the_result_is_on_the_accounts_of_the_chart)
{
    m_books.roles.result_of_the_year = "8990";
    m_books.roles.equity_for_the_result = {"2098", "2099"};
    plan (year + accounts + last_year +
          "#IB 0 1930 1100\n#IB 0 2081 -500\n#IB 0 2099 -600\n" +
          voucher ("A", "1", "20260110", 1));
    expect_sound ();
    ASSERT_EQ (m_plan.vouchers.size (), 4u);
    EXPECT_TRUE (m_plan.vouchers[2].moves_result);
    EXPECT_EQ (balance ("2099"), -60000);
    EXPECT_EQ (balance ("8990"), 60000);
    EXPECT_EQ (balance ("8999"), 0);
    ASSERT_NE (account ("8990"), nullptr);
}

TEST_F (SieImportTest, the_year_before_is_read_from_its_balances)
{
    plan (year + accounts + last_year +
          "#IB 0 1930 1100\n#IB 0 2081 -500\n#IB 0 2099 -600\n" +
          voucher ("A", "1", "20260110", 1));
    expect_sound ();
    EXPECT_TRUE (m_plan.findings.empty ());
    ASSERT_EQ (m_plan.years.size (), 2u);
    EXPECT_EQ (format_date (m_plan.years[0].start), "2025-01-01");
    ASSERT_EQ (m_plan.vouchers.size (), 4u);
    EXPECT_EQ (format_date (m_plan.vouchers[0].date), "2024-12-31");
    EXPECT_EQ (format_date (m_plan.vouchers[1].date), "2025-12-31");
    EXPECT_FALSE (m_plan.vouchers[1].moves_result);
    EXPECT_TRUE (m_plan.vouchers[2].moves_result);
    EXPECT_EQ (balance ("2099"), -60000);
    EXPECT_EQ (balance ("8999"), 60000);
    EXPECT_EQ (balance ("1930"), 110000 + 100);

    /* The result moved in the other program, so that it is among the
     * balances. */
    plan (year + accounts + "#IB -1 1930 500\n#IB -1 2081 -500\n"
          "#UB -1 1930 1100\n#UB -1 2081 -500\n#UB -1 2099 -600\n"
          "#RES -1 3001 -1000\n#RES -1 5010 400\n#RES -1 8999 600\n"
          "#IB 0 1930 1100\n#IB 0 2081 -500\n#IB 0 2099 -600\n" +
          voucher ("A", "1", "20260110", 1));
    expect_sound ();
    EXPECT_TRUE (m_plan.findings.empty ());
    ASSERT_EQ (m_plan.vouchers.size (), 4u);
    EXPECT_EQ (m_plan.vouchers[1].rows.size (), 3u); /* 1930, 3001, 5010 */
    EXPECT_TRUE (m_plan.vouchers[2].moves_result);
    EXPECT_EQ (m_plan.vouchers[2].rows.size (), 2u);
    EXPECT_EQ (balance ("8999"), 60000);

    /* The result not moved at all. */
    plan (year + accounts + last_year + "#IB 0 1930 1100\n#IB 0 2081 -500\n" +
          voucher ("A", "1", "20260110", 1));
    expect_sound ();
    EXPECT_TRUE (m_plan.findings.empty ());
    EXPECT_EQ (m_plan.vouchers.size (), 3u);
}

TEST_F (SieImportTest, a_year_before_that_does_not_hold_together)
{
    for (const std::string& wrong :
         {last_year + "#IB 0 1930 900\n#IB 0 2081 -900\n",
          std::string {"#UB -1 1930 1100\n#UB -1 2081 -1100\n"
                       "#IB 0 1930 1100\n#IB 0 2081 -1100\n"},
          std::string {"#IB -1 1930 500\n#IB -1 2081 -500\n#UB -1 1930 1100\n"
                       "#UB -1 2081 -500\n#IB 0 1930 500\n#IB 0 2081 -500\n"}})
    {
        plan (year + accounts + wrong + voucher ("A", "1", "20260110", 1));
        expect_sound ();
        EXPECT_TRUE (found ("sie.year-before-not-read", Weight::REMARK));
        EXPECT_FALSE (m_plan.stopped ());
        EXPECT_EQ (m_plan.years.size (), 1u);
        EXPECT_EQ (m_plan.vouchers.size (), 2u);
    }
}

TEST_F (SieImportTest, the_next_year)
{
    established ();
    m_standing = {{"1930", 110000}, {"2081", -50000}, {"2099", -60000},
                  {"3001", -100000}, {"5010", 40000}, {"8999", 60000}};
    const std::string right {"#IB 0 1930 1100\n#IB 0 2081 -500\n#IB 0 2099 -600\n"};
    plan (year + accounts + last_year + right + voucher ("A", "1", "20260110", 1));
    EXPECT_TRUE (m_plan.findings.empty ());
    EXPECT_EQ (m_plan.vouchers.size (), 1u); /* Nothing of the year before. */
    EXPECT_EQ (m_plan.years.size (), 1u);
    EXPECT_EQ (m_plan.balance_series, "");
    EXPECT_FALSE (m_plan.series[0].make);

    /* The result was moved there after the year was read in. */
    m_standing.erase ("2099");
    m_standing.erase ("8999");
    plan (year + accounts + right + voucher ("A", "1", "20260110", 1));
    expect_sound ();
    EXPECT_TRUE (found ("sie.result-moved", Weight::REMARK, "600.00 → 2099"));
    ASSERT_EQ (m_plan.vouchers.size (), 2u);
    EXPECT_TRUE (m_plan.vouchers[0].moves_result);
    EXPECT_EQ (format_date (m_plan.vouchers[0].date), "2025-12-31");
    EXPECT_EQ (m_plan.balance_series, "IB");
    EXPECT_FALSE (m_plan.make_balance_series);
    EXPECT_FALSE (m_plan.to_confirm ());

    /* That is a voucher in a year that somebody has closed. */
    m_books.closed = m_books.years;
    plan (year + accounts + right + voucher ("A", "1", "20260110", 1));
    EXPECT_TRUE (found ("sie.year-closed", Weight::CONFIRM,
                        "2025-01-01 – 2025-12-31"));
    EXPECT_FALSE (m_plan.stopped ());
    m_standing["2099"] = -60000;
    m_standing["8999"] = 60000;
    plan (year + accounts + right + voucher ("A", "1", "20260110", 1));
    EXPECT_TRUE (m_plan.findings.empty ());

    m_standing["1930"] = 100000;
    plan (year + accounts + right + voucher ("A", "1", "20260110", 1));
    EXPECT_TRUE (found ("sie.opening-differs", Weight::CONFIRM,
                        "1930: 1100.00 / 1000.00"));
    EXPECT_FALSE (m_plan.stopped ());
}

TEST_F (SieImportTest, years_that_do_not_fit)
{
    m_choices.kind = Kind::BOOKS; /* These files have no balances. */
    established ();
    auto one {voucher ("A", "1", "20270110", 1)};
    plan ("#RAR 0 20270101 20271231\n" + accounts + one);
    EXPECT_TRUE (found ("sie.year-does-not-follow", Weight::STOPS, "2026-01-01"));
    plan ("#RAR 0 20250701 20260630\n" + accounts + one);
    EXPECT_TRUE (found ("sie.year-differs", Weight::STOPS,
                        "2025-01-01 – 2025-12-31"));
    plan ("#RAR 0 20260101 20270701\n" + accounts + one);
    EXPECT_TRUE (found ("sie.year-too-long", Weight::STOPS));
    plan ("#RAR 0 20260101 20270630\n" + accounts + one);
    EXPECT_FALSE (m_plan.stopped ());
    m_voucher = day (2026, 2, 1);
    plan (year + accounts + voucher ("A", "1", "20260110", 1) +
          voucher ("A", "2", "20251231", 1));
    EXPECT_TRUE (found ("sie.year-has-vouchers", Weight::STOPS));
    EXPECT_TRUE (found ("sie.date-outside-year", Weight::STOPS,
                        "A 2: 2025-12-31"));
    plan (accounts + voucher ("A", "1", "20260110", 1));
    EXPECT_TRUE (found ("sie.year-missing", Weight::STOPS));
}

TEST_F (SieImportTest, a_year_with_vouchers_after_it)
{
    m_choices.kind = Kind::BOOKS;
    established ();
    m_books.years.push_back ({day (2026, 1, 1), day (2026, 12, 31)});
    m_books.years.push_back ({day (2027, 1, 1), day (2027, 12, 31)});
    m_voucher = day (2027, 1, 1);
    plan (year + accounts + voucher ("A", "1", "20260110", 1));
    EXPECT_TRUE (found ("sie.later-vouchers", Weight::CONFIRM, "2026-12-31"));
    EXPECT_FALSE (m_plan.stopped ());
}

TEST_F (SieImportTest, a_file_of_balances_alone)
{
    const std::string balances {
        "#IB 0 1930 500\n#IB 0 2081 -500\n#UB 0 1930 700\n#UB 0 2081 -500\n"
        "#RES 0 3001 -300\n#RES 0 5010 100\n"};
    plan ("#RAR 0 20260101 20261231\n" + accounts + "#OMFATTN 20260228\n" +
          balances);
    expect_sound ();
    EXPECT_TRUE (m_plan.findings.empty ());
    ASSERT_EQ (m_plan.vouchers.size (), 2u);
    EXPECT_EQ (format_date (m_plan.vouchers[1].date), "2026-02-28");
    EXPECT_EQ (format_date (m_plan.lock_date.value ()), "2026-02-28");
    EXPECT_EQ (m_plan.posts, 0);
    /* Without #OMFATTN it is the day the file was written. */
    plan ("#RAR 0 20260101 20261231\n" + accounts + balances);
    EXPECT_EQ (format_date (m_plan.vouchers[1].date), "2026-04-01");
    plan ("#RAR 0 20250101 20251231\n" + accounts + balances);
    EXPECT_EQ (format_date (m_plan.vouchers[1].date), "2025-12-31");

    const std::string months {
        "#PSALDO 0 202601 1930 {} 300\n#PSALDO 0 202601 3001 {} -300\n"
        "#PSALDO 0 202602 1930 {} -100\n#PSALDO 0 202602 5010 {} 100\n"};
    plan ("#RAR 0 20260101 20261231\n" + accounts + "#OMFATTN 20260215\n" +
          balances + months);
    expect_sound ();
    EXPECT_TRUE (m_plan.findings.empty ());
    ASSERT_EQ (m_plan.vouchers.size (), 3u);
    EXPECT_EQ (format_date (m_plan.vouchers[1].date), "2026-01-31");
    EXPECT_EQ (format_date (m_plan.vouchers[2].date), "2026-02-15");
    EXPECT_EQ (m_plan.vouchers[2].number, 3);
    plan ("#RAR 0 20260101 20261231\n" + accounts + balances +
          "#PSALDO 0 202601 1930 {} 300\n");
    EXPECT_TRUE (found ("sie.periods-differ", Weight::REMARK));
    EXPECT_EQ (m_plan.vouchers.size (), 2u);

    plan ("#RAR 0 20260101 20261231\n" + accounts + balances +
          "#RES 0 3001 -1\n");
    EXPECT_TRUE (found ("sie.balances-do-not-add-up", Weight::STOPS, "-1.00"));
    plan ("#RAR 0 20260101 20261231\n" + accounts + "#IB 0 1930 0\n");
    EXPECT_TRUE (found ("sie.nothing-to-import", Weight::STOPS));
}

TEST_F (SieImportTest, a_result_that_was_moved_without_a_row_for_it)
{
    plan ("#RAR 0 20250101 20251231\n" + accounts +
          "#IB 0 1930 500\n#IB 0 2081 -500\n#UB 0 1930 700\n#UB 0 2081 -500\n"
          "#UB 0 2099 -200\n#RES 0 3001 -300\n#RES 0 5010 100\n");
    expect_sound ();
    EXPECT_FALSE (m_plan.stopped ());
    EXPECT_TRUE (found ("sie.result-row-missing", Weight::REMARK, "8999: 200.00"));
    ASSERT_EQ (m_plan.vouchers.size (), 3u);
    EXPECT_TRUE (m_plan.vouchers[2].moves_result);
    EXPECT_EQ (balance ("8999"), 20000);
    EXPECT_EQ (balance ("2099"), -20000);
    EXPECT_EQ (balance ("1930"), 70000);
}

TEST_F (SieImportTest, an_opening_that_is_put_right_in_a_file_of_balances)
{
    /* The file ends the year in balance, though it did not begin so. */
    plan ("#RAR 0 20250101 20251231\n" + accounts +
          "#IB 0 1930 500\n#IB 0 2081 -400\n#UB 0 1930 700\n#UB 0 2081 -500\n"
          "#RES 0 3001 -200\n");
    expect_sound ();
    EXPECT_FALSE (m_plan.stopped ());
    EXPECT_TRUE (found ("sie.opening-not-balanced", Weight::CONFIRM,
                        "100.00 → 2099"));
    EXPECT_EQ (balance ("2099"), 0);
    EXPECT_EQ (balance ("2081"), -50000);
    /* It ends it as far out as it began it. */
    plan ("#RAR 0 20250101 20251231\n" + accounts +
          "#IB 0 1930 500\n#IB 0 2081 -400\n#UB 0 1930 700\n#UB 0 2081 -400\n"
          "#RES 0 3001 -200\n");
    expect_sound ();
    EXPECT_FALSE (m_plan.stopped ());
    EXPECT_EQ (balance ("2099"), -10000);
}

TEST_F (SieImportTest, what_moves_the_result_is_known)
{
    m_choices.kind = Kind::BOOKS; /* These files have no balances. */
    plan (year + accounts + voucher ("A", "1", "20260110", 1) +
          voucher ("A", "2", "20261231", 1, "8999", "2099") +
          voucher ("A", "3", "20261231", 1, "8999", "1930"));
    EXPECT_FALSE (m_plan.vouchers[0].moves_result);
    EXPECT_TRUE (m_plan.vouchers[1].moves_result);
    EXPECT_FALSE (m_plan.vouchers[2].moves_result);
    /* Later than today: not the day that the books are posted through. */
    EXPECT_EQ (format_date (m_plan.lock_date.value ()), "2026-01-10");
}

TEST_F (SieImportTest, the_lock_date)
{
    m_choices.kind = Kind::BOOKS; /* These files have no balances. */
    auto rest {year + accounts + voucher ("A", "1", "20260110", 1)};
    m_choices.lock_date = day (2025, 12, 31);
    plan (rest);
    EXPECT_EQ (m_plan.lock_date, m_choices.lock_date);
    EXPECT_FALSE (m_plan.stopped ());
    for (auto wrong : {day (2025, 12, 30), day (2026, 7, 1)})
    {
        m_choices.lock_date = wrong;
        plan (rest);
        EXPECT_TRUE (found ("sie.lock-date-invalid", Weight::STOPS));
    }
    m_choices.lock_date.reset ();
    m_books.lock_date = day (2026, 3, 31);
    plan (rest);
    EXPECT_EQ (m_plan.lock_date, m_books.lock_date);
    m_books.lock_date.reset ();
    m_preliminary = day (2026, 1, 10);
    plan (rest);
    EXPECT_TRUE (found ("sie.preliminary-before-lock-date", Weight::STOPS,
                        "2026-01-10"));
}

TEST_F (SieImportTest, numbers_that_are_used_here)
{
    m_choices.kind = Kind::BOOKS; /* These files have no balances. */
    established ();
    m_books.accounts = {};
    m_next = 3;
    plan (year + accounts + voucher ("A", "2", "20260110", 1));
    EXPECT_TRUE (found ("sie.series-numbers-used", Weight::STOPS, "A 2"));
    plan (year + accounts + voucher ("A", "5", "20260110", 1));
    EXPECT_FALSE (m_plan.stopped ());
    EXPECT_EQ (m_plan.series[0].gaps, "3\u20134");
}

TEST_F (SieImportTest, closing_balances_are_compared)
{
    plan (year + accounts + opening + "#UB 0 1930 610\n#UB 0 2081 -500\n"
          "#RES 0 3001 -100\n" + voucher ("A", "1", "20260110", 100));
    const auto& done {m_plan.reconciliation};
    EXPECT_EQ (done.closing, Agreement::DIFFERS);
    EXPECT_EQ (done.compared, 3);
    EXPECT_EQ (done.differing, 1);
    ASSERT_EQ (done.differences.size (), 1u);
    EXPECT_EQ (done.differences[0].account, "1930");
    EXPECT_EQ (done.differences[0].in_file, 61000);
    EXPECT_EQ (done.differences[0].here, 60000);
    /* Somebody has to say that it is right all the same. */
    EXPECT_TRUE (found ("sie.closing-differs", Weight::CONFIRM, "1"));
    EXPECT_EQ (m_plan.findings.size (), 1u);

    plan (year + accounts + opening + "#UB 0 1930 600\n#UB 0 2081 -500\n"
          "#RES 0 3001 -100\n" + voucher ("A", "1", "20260110", 100));
    EXPECT_EQ (done.closing, Agreement::AGREES);
    EXPECT_EQ (done.compared, 3);
    EXPECT_EQ (done.opening, Agreement::FROM_FILE);
    EXPECT_TRUE (m_plan.findings.empty ());

    plan (year + accounts + opening + voucher ("A", "1", "20260110", 100));
    EXPECT_EQ (done.closing, Agreement::NOT_IN_FILE);
    plan (year + accounts + opening + "#UB 0 1930 600\n#UB 0 2081 -500\n"
          "#RES 0 3001 -100\n");
    EXPECT_EQ (done.closing, Agreement::FROM_BALANCES);
    plan (voucher ("A", "1", "20260110", 100));
    EXPECT_EQ (done.closing, Agreement::NOT_CHECKED);
    EXPECT_EQ (done.opening, Agreement::NOT_CHECKED);
}

TEST_F (SieImportTest, every_account_that_differs_is_counted)
{
    std::string closing;
    for (int i = 0; i < 1300; ++i)
        closing += "#UB 0 " + std::to_string (100000 + i) + " 1\n";
    plan (year + accounts + closing + voucher ("A", "1", "20260110", 100));
    EXPECT_EQ (m_plan.reconciliation.differing, 1302);
    EXPECT_EQ (m_plan.reconciliation.differences.size (), 1000u);
}

TEST_F (SieImportTest, opening_balances_are_compared_with_what_is_here)
{
    established ();
    m_standing = {{"1930", 50000}, {"2081", -50000}};
    plan (year + accounts + opening + voucher ("A", "1", "20260110", 100));
    EXPECT_EQ (m_plan.reconciliation.opening, Agreement::AGREES);
    EXPECT_TRUE (m_plan.has_vouchers);
    m_standing = {{"1930", 49000}, {"2081", -49000}};
    plan (year + accounts + opening + voucher ("A", "1", "20260110", 100));
    EXPECT_EQ (m_plan.reconciliation.opening, Agreement::DIFFERS);
    EXPECT_EQ (m_plan.reconciliation.opening_differing, 2);
}

TEST_F (SieImportTest, accounts_that_nothing_is_on_are_hidden)
{
    plan (year + accounts + opening + voucher ("A", "1", "20260110", 100));
    EXPECT_FALSE (account ("1930")->hidden);
    EXPECT_FALSE (account ("2081")->hidden);
    EXPECT_FALSE (account ("3001")->hidden);
    EXPECT_TRUE (account ("5010")->hidden);
    EXPECT_TRUE (account ("2099")->hidden);
    /* So is a heading with none but such, and no other. */
    EXPECT_TRUE (account ("50")->hidden);
    EXPECT_FALSE (account ("20")->hidden);

    /* One that is hidden here is shown when a file uses it, and nothing else
     * is done to those that are here. */
    established ();
    m_standing = {{"1930", 50000}, {"2081", -50000}};
    m_books.accounts["3001"].hidden = m_books.accounts["5010"].hidden = true;
    plan (year + accounts + opening + voucher ("A", "1", "20260110", 100));
    EXPECT_EQ (m_plan.to_show, (std::set<std::string> {"3001"}));
    EXPECT_TRUE (m_plan.accounts.empty ());
}

TEST_F (SieImportTest, codes_in_pairs)
{
    plan (year + accounts + opening + "#SRU 3001 7411/7510\n#SRU 5010 7411/\n"
          "#SRU 5010 /7510\n#SRU 5010 1/2/3\n" +
          voucher ("A", "1", "20260110", 100));
    EXPECT_EQ (account ("3001")->reporting_code, "7411/7510");
    EXPECT_EQ (account ("5010")->reporting_code, "");
    EXPECT_EQ ((m_plan.counts.at ({"sie.reporting-code-not-read",
                                   Weight::REMARK})), 3);
}

TEST_F (SieImportTest, why_a_file_is_of_a_kind)
{
    plan (year + accounts + opening + voucher ("A", "1", "20260110", 100));
    EXPECT_EQ (m_plan.kind_reason, KindReason::BALANCES);
    plan (voucher ("A", "1", "20260110", 100));
    EXPECT_EQ (m_plan.kind_reason, KindReason::NO_BALANCES);
    m_choices.kind = Kind::BOOKS;
    plan (year + accounts + voucher ("A", "1", "20260110", 100));
    EXPECT_EQ (m_plan.kind_reason, KindReason::CHOSEN);
}

/* Every code that the reader and the plan have says what it is about. */
TEST (SieEffectTest, every_code_has_one)
{
    int codes {0};
    for (const char* name : {"/sie.cpp", "/sie-import.cpp"})
    {
        std::ifstream file {std::string {GCSE_CORE_SOURCE_DIR} + name};
        ASSERT_TRUE (file) << name;
        const std::string source {std::istreambuf_iterator<char> {file}, {}};
        const std::regex literal {"\"(sie\\.[a-z-]+)\""};
        for (std::sregex_iterator one {source.begin (), source.end (), literal}, end;
             one != end; ++one)
        {
            if ((*one)[1] == "sie.hpp")
                continue;
            ++codes;
            EXPECT_TRUE (effect_of ((*one)[1].str ())) << (*one)[1];
        }
    }
    EXPECT_GT (codes, 50);
    EXPECT_FALSE (effect_of ("sie.something-else"));
}

TEST_F (SieImportTest, what_stops_any_file)
{
    m_books.read_before = day (2026, 5, 1);
    m_books.organisation_number = "5560000002";
    plan ("#VALUTA EUR\n" + year + accounts +
          "#VER A 1 20260110 x\n{\n#TRANS 1930 {} 1\n}\n");
    EXPECT_TRUE (found ("sie.currency-differs", Weight::STOPS, "EUR"));
    EXPECT_TRUE (found ("sie.organisation-differs", Weight::CONFIRM,
                        "556000-0001"));
    EXPECT_TRUE (found ("sie.imported-before", Weight::CONFIRM, "2026-05-01"));
    EXPECT_TRUE (found ("sie.voucher-not-balanced", Weight::STOPS, "A 1: 1.00"));
    m_books.organisation_number = "165560000001";
    m_books.read_before.reset ();
    plan (year + accounts + opening + "#IB 0 1930 99999999999999\n" +
          "#IB 0 1930 999999999999999\n#IB 0 2081 -999999999999999\n");
    plan ("#RAR 0 x y\n#TRANS\n");
    EXPECT_TRUE (m_plan.stopped ()); /* What the reader found. */
    EXPECT_TRUE (m_plan.vouchers.empty ());
}

TEST_F (SieImportTest, vouchers_from_another_system)
{
    established ();
    const std::string rows {
        "#OBJEKT 1 10 Norr\n#OBJEKT 6 P1 \"Projekt ett\"\n"
        "#VER L 7 20260125 Löner 20260126 anna\n{\n"
        "#TRANS 5010 {1 10 6 P1} 100 \"\" Rad\n#TRANS 1930 {1 10} 0\n"
        "#TRANS 1930 {} -100\n}\n"};
    plan (rows);
    EXPECT_EQ (m_plan.kind, Kind::VOUCHERS);
    EXPECT_TRUE (m_plan.findings.empty ());
    ASSERT_EQ (m_plan.vouchers.size (), 1u);
    const auto& made {m_plan.vouchers[0]};
    EXPECT_EQ (made.series, "A"); /* There is no L here. */
    EXPECT_EQ (made.number, 0);
    EXPECT_EQ (made.origin, "L 7");
    EXPECT_EQ (made.signature, "anna");
    ASSERT_EQ (made.rows.size (), 2u);
    ASSERT_EQ (made.rows[0].objects.size (), 2u);
    EXPECT_EQ (made.rows[0].objects[1].name, "Projekt ett");
    ASSERT_EQ (m_plan.dimensions.size (), 2u);
    EXPECT_EQ (m_plan.dimensions[0].name, "Kostnadsställe");
    EXPECT_EQ (m_plan.dimensions[1].number, "6");

    m_choices.series = {{"L", "IB"}};
    plan (rows);
    EXPECT_EQ (m_plan.vouchers[0].series, "IB");
    m_choices.series = {{"L", "X"}};
    plan (rows);
    EXPECT_TRUE (found ("sie.series-not-here", Weight::STOPS, "X"));
    m_choices.series.clear ();

    m_books.lock_date = day (2026, 1, 31);
    plan (rows);
    EXPECT_TRUE (found ("sie.date-in-posted-period", Weight::STOPS,
                        "L 7: 2026-01-25"));
    EXPECT_EQ (m_plan.in_posted_period, 1);
    EXPECT_EQ (format_date (m_plan.open_day.value ()), "2026-02-01");
    m_choices.redate = true;
    plan (rows);
    EXPECT_FALSE (m_plan.stopped ());
    EXPECT_EQ (format_date (m_plan.vouchers[0].date), "2026-02-01");
    EXPECT_EQ (m_plan.vouchers[0].text, "Löner (2026-01-25)");

    plan (voucher ("L", "1", "20260225", 1, "7010", "7011"));
    EXPECT_TRUE (found ("sie.account-not-declared", Weight::STOPS, "7010"));
    plan ("#KONTO 7010 Löner\n#KONTO 7011 x\n#KONTO 7012 x\n" +
          voucher ("L", "1", "20260225", 1, "7010", "7011"));
    EXPECT_FALSE (m_plan.stopped ());
    EXPECT_EQ (m_plan.accounts.size (), 2u); /* Not the one without a row. */
    plan ("#VER L 1 20260225\n{\n}\n");
    EXPECT_TRUE (found ("sie.nothing-to-import", Weight::STOPS));
}
