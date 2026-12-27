// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/* The accounts in the income tax return: forms, tables, the rows of a year
 * and the files, which need neither engine nor company.
 * Design: docs/design/18-sru.md. */

#include <sru.hpp>

#include <gtest/gtest.h>

#include <fstream>
#include <map>
#include <random>
#include <set>
#include <sstream>

using namespace gcse::sru;

static std::string
data (const char* name)
{
    std::ifstream stream {std::string {GCSE_DATA_SOURCE_DIR "/sru/"} + name};
    EXPECT_TRUE (stream.good ()) << name;
    std::stringstream text;
    text << stream.rdbuf ();
    return text.str ();
}

static Form
form (const char* name)
{
    auto read {form_from_json (data (name))};
    EXPECT_TRUE (read.has_value ()) << name << ": "
                                    << (read ? "" : read.error ());
    return read.value_or (Form {});
}

static Table
table (const char* name)
{
    auto read {table_from_json (data (name))};
    EXPECT_TRUE (read.has_value ()) << name << ": "
                                    << (read ? "" : read.error ());
    return read.value_or (Table {});
}

static const Form&
ink2r ()
{
    static const Form read {form ("forms/ink2r-2026p4.json")};
    return read;
}

static const Form&
ne ()
{
    static const Form read {form ("forms/ne-2026p4.json")};
    return read;
}

static Date
date (const char* text)
{
    auto parsed {gcse::vat::parse_date (text)};
    EXPECT_TRUE (parsed.has_value ()) << text;
    return parsed.value_or (Date {});
}

/* An account of the balance sheet with a balance, or of the income
 * statement with what the year moved; in öre, debit positive. */
static AccountAmount
account (const char* number, const char* codes, int64_t amount)
{
    bool balance {number[0] == '1' || number[0] == '2'};
    return {std::string {"id-"} + number, number,
            std::string {"Account "} + number, codes, balance, amount};
}

static int64_t
whole_of (const Statement& rows, const char* code)
{
    auto row {rows.find (code)};
    EXPECT_NE (row, nullptr) << code;
    return row ? row->amount : 0;
}

static std::set<std::string>
ids (const Statement& rows)
{
    std::set<std::string> result;
    for (const auto& finding : rows.findings)
        EXPECT_TRUE (result.insert (finding.id).second) << finding.id;
    return result;
}

using Ids = std::set<std::string>;

/* A small limited company whose year made a profit of 89 999,75 that has
 * been moved to 2099. */
static std::vector<AccountAmount>
small_company ()
{
    return {account ("1510", "7251", 2000000),
            account ("1930", "7281", 15000050),
            account ("2081", "7301", -5000000),
            account ("2099", "7302", -8999975),
            account ("2440", "7365", -3000075),
            account ("3001", "7410", -20000000),
            account ("4010", "7512", 8000025),
            account ("5010", "7513", 3000000),
            account ("8999", "7450/7550", 0)};
}

/* --- The data --------------------------------------------------------- */

TEST (SruTest, the_forms_are_those_of_the_tables)
{
    EXPECT_EQ (ink2r ().form, "INK2R");
    EXPECT_EQ (ink2r ().period, "2026P4");
    EXPECT_EQ (ink2r ().fields.size (), 84u);
    EXPECT_EQ (ink2r ().pairs.size (), 9u);
    EXPECT_EQ (ink2r ().first_day, "7011");
    EXPECT_EQ (ink2r ().last_day, "7012");
    EXPECT_EQ (ink2r ().profit, "7450");
    EXPECT_EQ (ink2r ().loss, "7550");
    EXPECT_EQ (ink2r ().equity, "7302");
    EXPECT_TRUE (ink2r ().one_row ("7411", "7510"));
    EXPECT_FALSE (ink2r ().one_row ("7510", "7411"));
    EXPECT_FALSE (ink2r ().one_row ("7410", "7511"));

    EXPECT_EQ (ne ().form, "NE");
    EXPECT_EQ (ne ().fields.size (), 27u);
    EXPECT_TRUE (ne ().pairs.empty ());
    EXPECT_EQ (ne ().profit, "7440");
    EXPECT_TRUE (ne ().loss.empty ());
    EXPECT_EQ (ne ().equity, "7300");

    /* Seven rows of INK2R have a field for income and one for a cost. */
    const std::pair<const Form*, size_t> forms[] {{&ink2r (), 77u},
                                                  {&ne (), 27u}};
    for (const auto& [one, row_count] : forms)
    {
        std::set<std::string> codes, rows;
        for (const auto& field : one->fields)
        {
            EXPECT_TRUE (codes.insert (field.code).second) << field.code;
            rows.insert (field.row);
            EXPECT_EQ (one->find (field.code), &field);
            EXPECT_FALSE (field.title_sv.empty () || field.title_en.empty ());
            /* The form prints a sign before the rows of the income
             * statement only. */
            EXPECT_EQ (field.sign == '*',
                       field.part == "assets" ||
                       field.part == "equity-liabilities" ||
                       field.code == "7440") << field.code;
        }
        EXPECT_EQ (rows.size (), row_count);
        EXPECT_EQ (one->find ("7011"), nullptr);
        EXPECT_EQ (one->find (""), nullptr);
    }
    /* The fields that take no negative amount. */
    for (const auto& field : ink2r ().fields)
        EXPECT_EQ (field.negative,
                   field.code != "7420" && field.code != "7525" &&
                   field.code != "7450" && field.code != "7550") << field.code;
}

TEST (SruTest, a_form_that_is_wrong_is_not_read)
{
    const std::string right {R"({"format": 1, "form": "X", "period": "2026P4",
      "first_day": "7011", "last_day": "7012",
      "result": {"profit": "7440", "loss": "", "equity": "7300"},
      "pairs": [["7403", "7503"]],
      "fields": [
       {"code": "7280", "row": "B9", "part": "assets", "negative": true,
        "sign": "*", "title": {"sv": "a", "en": "a"}},
       {"code": "7300", "row": "B10", "part": "equity-liabilities",
        "negative": true, "sign": "*", "title": {"sv": "a", "en": "a"}},
       {"code": "7403", "row": "R4", "part": "result", "negative": true,
        "sign": "+", "title": {"sv": "a", "en": "a"}},
       {"code": "7503", "row": "R8", "part": "result", "negative": true,
        "sign": "-", "title": {"sv": "a", "en": "a"}},
       {"code": "7440", "row": "R11", "part": "year", "negative": true,
        "sign": "*", "title": {"sv": "a", "en": "a"}}]})"};
    ASSERT_TRUE (form_from_json (right).has_value ())
        << form_from_json (right).error ();

    /* Each is the right form with one thing changed. */
    const std::pair<const char*, const char*> changes[] {
        {R"("format": 1)", R"("format": 2)"},
        {R"("form": "X")", R"("form": "")"},
        {R"("period": "2026P4")", R"("period": "2026P5")"},
        {R"("period": "2026P4")", R"("period": "2026")"},
        {R"("first_day": "7011")", R"("first_day": "x")"},
        {R"("last_day": "7012")", R"("last_day": "7280")"},
        {R"("code": "7300")", R"("code": "7280")"},
        {R"("code": "7300")", R"("code": "730")"},
        {R"("row": "B9")", R"("row": "")"},
        {R"("part": "assets")", R"("part": "wealth")"},
        {R"("negative": true,
        "sign": "+")", R"("negative": 1, "sign": "+")"},
        {R"("sign": "-")", R"("sign": "/")"},
        {R"("part": "assets", "negative": true,
        "sign": "*")", R"("part": "assets", "negative": true, "sign": "+")"},
        {R"({"sv": "a", "en": "a"}},
       {"code": "7300")", R"({"sv": "a"}}, {"code": "7300")"},
        {R"(["7403", "7503"])", R"(["7503", "7403"])"},
        {R"(["7403", "7503"])", R"(["7403", "7999"])"},
        {R"(["7403", "7503"])", R"(["7403"])"},
        {R"("profit": "7440")", R"("profit": "7403")"},
        {R"("loss": "")", R"("loss": "7503")"},
        {R"("equity": "7300")", R"("equity": "7280")"},
        {R"("row": "R11", "part": "year", "negative": true)",
         R"("row": "R11", "part": "year", "negative": false)"},
        {R"("result": {"profit": "7440", "loss": "", "equity": "7300"},)", ""},
        {R"("fields": [)", R"("fields": [], "other": [)"}};
    for (const auto& [from, to] : changes)
    {
        auto place {right.find (from)};
        ASSERT_NE (place, std::string::npos) << from;
        auto wrong {right};
        wrong.replace (place, std::string_view {from}.size (), to);
        auto read {form_from_json (wrong)};
        EXPECT_FALSE (read.has_value ()) << to;
        if (!read)
        {
            EXPECT_FALSE (read.error ().empty ());
        }
    }
    EXPECT_FALSE (form_from_json ("").has_value ());
    EXPECT_FALSE (form_from_json ("[]").has_value ());
    EXPECT_FALSE (form_from_json ("{\"format\": 1").has_value ());
}

TEST (SruTest, the_period_follows_the_last_day_of_the_year)
{
    EXPECT_EQ (period_of (date ("2026-12-31")), "2026P4");
    EXPECT_EQ (period_of (date ("2026-09-30")), "2026P4");
    EXPECT_EQ (period_of (date ("2026-08-31")), "2026P3");
    EXPECT_EQ (period_of (date ("2026-07-31")), "2026P3");
    EXPECT_EQ (period_of (date ("2026-06-30")), "2026P2");
    EXPECT_EQ (period_of (date ("2026-05-31")), "2026P2");
    EXPECT_EQ (period_of (date ("2027-04-30")), "2027P1");
    EXPECT_EQ (period_of (date ("2027-01-31")), "2027P1");
}

TEST (SruTest, the_fields_are_those_of_the_latest_period_not_later)
{
    std::vector<Form> forms {ink2r (), ne (), ink2r ()};
    forms[2].period = "2027P2";
    EXPECT_EQ (form_for (forms, "INK2R", "2026P4"), &forms[0]);
    EXPECT_EQ (form_for (forms, "INK2R", "2027P1"), &forms[0]);
    EXPECT_EQ (form_for (forms, "INK2R", "2027P2"), &forms[2]);
    EXPECT_EQ (form_for (forms, "INK2R", "2030P4"), &forms[2]);
    EXPECT_EQ (form_for (forms, "NE", "2030P4"), &forms[1]);
    /* A year from before any fields has the first that there are. */
    EXPECT_EQ (form_for (forms, "INK2R", "2026P3"), &forms[0]);
    EXPECT_EQ (form_for (forms, "NE", "2019P1"), &forms[1]);
    EXPECT_EQ (form_for (forms, "INK4R", "2026P4"), nullptr);
    EXPECT_EQ (form_for ({}, "NE", "2026P4"), nullptr);
}

TEST (SruTest, the_tables_name_fields_of_their_forms)
{
    struct Case
    {
        const char* file;
        const Form& form;
        Ids without_accounts;
    };
    const Case cases[] {{"bas-2026-ink2r.json", ink2r (), {}},
                        /* BAS 2026 has no account for the benefits of the
                         * owner (R3). */
                        {"bas-2026-ne.json", ne (), {"7402"}}};
    for (const auto& one : cases)
    {
        auto read {table (one.file)};
        EXPECT_EQ (read.form, one.form.form);
        Ids named;
        for (const auto& span : read.spans)
        {
            EXPECT_EQ (code_for (one.form, span.code), span.code) << span.code;
            auto slash {span.code.find ('/')};
            named.insert (span.code.substr (0, slash));
            if (slash != std::string::npos)
                named.insert (span.code.substr (slash + 1));
            /* An account of the balance sheet has a field of it. */
            auto field {one.form.find (span.code.substr (0, slash))};
            ASSERT_NE (field, nullptr);
            bool of_balance {field->part == "assets" ||
                             field->part == "equity-liabilities"};
            EXPECT_EQ (of_balance, span.last < 3000) << span.first;
            EXPECT_EQ (field->part == "assets", span.last < 2000) << span.first;
        }
        Ids without;
        for (const auto& field : one.form.fields)
            if (!named.contains (field.code))
                without.insert (field.code);
        EXPECT_EQ (without, one.without_accounts) << one.file;
        for (const auto& part : read.review)
            EXPECT_FALSE (part.accounts.empty () || part.why_sv.empty () ||
                          part.why_en.empty ());
    }

    auto limited {table ("bas-2026-ink2r.json")};
    EXPECT_EQ (limited.id, "bas-2026-ink2r");
    EXPECT_EQ (limited.code_of ("1930"), "7281");
    EXPECT_EQ (limited.code_of ("2099"), "7302");
    EXPECT_EQ (limited.code_of ("2492"), "7366");
    EXPECT_EQ (limited.code_of ("2491"), "7369");
    EXPECT_EQ (limited.code_of ("3001"), "7410");
    EXPECT_EQ (limited.code_of ("4010"), "7512");
    EXPECT_EQ (limited.code_of ("4310"), "7511");
    EXPECT_EQ (limited.code_of ("4940"), "7411/7510");
    EXPECT_EQ (limited.code_of ("8811"), "7525");
    EXPECT_EQ (limited.code_of ("8819"), "7420");
    EXPECT_EQ (limited.code_of ("8810"), "7420/7525");
    EXPECT_EQ (limited.code_of ("8999"), "7450/7550");
    for (const char* none : {"2010", "193", "19300", "", "abcd", "9000"})
        EXPECT_EQ (limited.code_of (none), "") << none;
    EXPECT_NE (limited.to_review ("4010"), nullptr);
    EXPECT_NE (limited.to_review ("1330"), nullptr);
    EXPECT_EQ (limited.to_review ("1930"), nullptr);
    EXPECT_EQ (limited.to_review ("x"), nullptr);

    auto trader {table ("bas-2026-ne.json")};
    EXPECT_EQ (trader.code_of ("1930"), "7280");
    EXPECT_EQ (trader.code_of ("2010"), "7300");
    EXPECT_EQ (trader.code_of ("2650"), "7383");
    EXPECT_EQ (trader.code_of ("3001"), "7400");
    EXPECT_EQ (trader.code_of ("3004"), "7401");
    EXPECT_EQ (trader.code_of ("8330"), "7403/7503");
    EXPECT_EQ (trader.code_of ("8410"), "7503");
    EXPECT_EQ (trader.code_of ("8999"), "7440");
    EXPECT_EQ (trader.code_of ("8820"), "");
}

TEST (SruTest, a_table_that_is_wrong_is_not_read)
{
    const std::string right {R"({"format": 1, "id": "t", "form": "X",
      "codes": {"7281": ["1900-1999"], "7411/7510": ["4900", "4930-4959"]},
      "review": [{"accounts": ["4900"], "why": {"sv": "a", "en": "a"}}]})"};
    auto read {table_from_json (right)};
    ASSERT_TRUE (read.has_value ()) << read.error ();
    EXPECT_EQ (read->spans.size (), 3u);
    EXPECT_EQ (read->code_of ("4900"), "7411/7510");

    const std::pair<const char*, const char*> changes[] {
        {R"("format": 1)", R"("format": "1")"},
        {R"("id": "t")", R"("id": "")"},
        {R"("form": "X")", R"("other": "X")"},
        {R"("7281")", R"("728")"},
        {R"("7411/7510")", R"("7411/")"},
        {R"("7411/7510")", R"("7411-7510")"},
        {R"(["1900-1999"])", R"([])"},
        {R"("1900-1999")", R"("1999-1900")"},
        {R"("1900-1999")", R"("19xx")"},
        {R"("1900-1999")", R"(1900)"},
        {R"("4930-4959")", R"("4900-4959")"},
        {R"("4930-4959")", R"("1950")"},
        {R"("accounts": ["4900"])", R"("accounts": [])"},
        {R"("accounts": ["4900"])", R"("accounts": ["49"])"},
        {R"({"sv": "a", "en": "a"})", R"({"sv": "a"})"},
        {R"("codes": {)", R"("codes": {}, "other": {)"}};
    for (const auto& [from, to] : changes)
    {
        auto place {right.find (from)};
        ASSERT_NE (place, std::string::npos) << from;
        auto wrong {right};
        wrong.replace (place, std::string_view {from}.size (), to);
        EXPECT_FALSE (table_from_json (wrong).has_value ()) << to;
    }
    EXPECT_FALSE (table_from_json ("").has_value ());
}

TEST (SruTest, the_first_code_that_the_form_knows_is_the_one)
{
    EXPECT_EQ (code_for (ink2r (), "7281"), "7281");
    EXPECT_EQ (code_for (ink2r (), "7411/7510"), "7411/7510");
    /* A code of another form before it, as a SIE file may have. */
    EXPECT_EQ (code_for (ink2r (), "7280 7281"), "7281");
    EXPECT_EQ (code_for (ne (), "7281 7280"), "7280");
    EXPECT_EQ (code_for (ink2r (), "7281 7251"), "7281");
    EXPECT_EQ (code_for (ne (), "7403/7503"), "7403/7503");
    /* Not income before cost, not of the form, not a field. */
    for (const char* none : {"", "7510/7411", "7410/7999", "7281/7251",
                             "7280", "7011", "abc", "7411/"})
        EXPECT_EQ (code_for (ink2r (), none), "") << none;
}

/* --- The rows of a year ------------------------------------------------ */

TEST (SruTest, the_rows_of_a_small_company)
{
    auto accounts {small_company ()};
    auto rows {work_out (ink2r (), accounts, 100)};
    EXPECT_EQ (ids (rows), Ids {});
    EXPECT_FALSE (rows.stopped ());
    EXPECT_EQ (rows.rows.size (), ink2r ().fields.size ());
    EXPECT_EQ (rows.result, 8999975);
    EXPECT_EQ (rows.assets, 17000050);
    EXPECT_EQ (rows.equity_liabilities, 17000050);

    /* Whole kronor, the öre dropped. */
    const std::map<std::string, int64_t> expected {
        {"7251", 20000}, {"7281", 150000}, {"7301", 50000}, {"7302", 89999},
        {"7365", 30000}, {"7410", 200000}, {"7512", 80000}, {"7513", 30000},
        {"7450", 89999}};
    for (const auto& row : rows.rows)
    {
        auto found {expected.find (row.code)};
        EXPECT_EQ (row.amount, found == expected.end () ? 0 : found->second)
            << row.code;
        EXPECT_EQ (row.result_added, 0);
    }
    EXPECT_EQ (amounts_of (rows).size (), expected.size ());

    /* A row says which accounts it is, in its own sign. */
    auto sales {rows.find ("7410")};
    ASSERT_NE (sales, nullptr);
    ASSERT_EQ (sales->accounts.size (), 1u);
    EXPECT_EQ (sales->accounts[0].id, "id-3001");
    EXPECT_EQ (sales->accounts[0].number, "3001");
    EXPECT_EQ (sales->accounts[0].name, "Account 3001");
    EXPECT_EQ (sales->accounts[0].amount, 20000000);
    EXPECT_EQ (sales->exact, 20000000);
    EXPECT_EQ (rows.find ("7512")->accounts[0].amount, 8000025);
    EXPECT_EQ (rows.find ("7365")->accounts[0].amount, 3000075);
    EXPECT_EQ (rows.find ("7281")->accounts[0].amount, 15000050);
    /* The result is worked out, and no account is behind it. */
    EXPECT_TRUE (rows.find ("7450")->accounts.empty ());
    EXPECT_EQ (rows.find ("0000"), nullptr);
}

TEST (SruTest, a_result_that_has_not_been_moved_is_added_to_equity)
{
    auto accounts {small_company ()};
    std::erase_if (accounts, [] (const AccountAmount& one)
                   { return one.number == "2099"; });
    auto rows {work_out (ink2r (), accounts, 100)};
    ASSERT_EQ (ids (rows), Ids {"sru.result-not-moved"});
    EXPECT_FALSE (rows.stopped ());
    EXPECT_EQ (rows.findings[0].amount, 8999975);
    EXPECT_EQ (whole_of (rows, "7302"), 89999);
    EXPECT_EQ (rows.find ("7302")->result_added, 8999975);
    EXPECT_TRUE (rows.find ("7302")->accounts.empty ());
    EXPECT_EQ (rows.assets, rows.equity_liabilities);

    /* A loss is taken from equity the same way. */
    accounts.push_back (account ("6110", "7513", 10000000));
    accounts.push_back (account ("2890", "7369", -10000000));
    rows = work_out (ink2r (), accounts, 100);
    EXPECT_EQ (ids (rows), Ids {"sru.result-not-moved"});
    EXPECT_EQ (rows.result, -1000025);
    EXPECT_EQ (whole_of (rows, "7302"), -10000);
    EXPECT_EQ (whole_of (rows, "7450"), 0);
    EXPECT_EQ (whole_of (rows, "7550"), 10000);
    EXPECT_EQ (rows.assets, rows.equity_liabilities);
}

TEST (SruTest, another_difference_in_the_balance_stops)
{
    auto accounts {small_company ()};
    accounts.push_back (account ("1940", "7281", 100));
    auto rows {work_out (ink2r (), accounts, 100)};
    ASSERT_EQ (ids (rows), Ids {"sru.balance-differs"});
    EXPECT_TRUE (rows.stopped ());
    EXPECT_EQ (rows.findings[0].amount, 100);
    EXPECT_EQ (rows.find ("7302")->result_added, 0);

    /* The result of two years that were not moved is not that of one. */
    accounts = small_company ();
    for (auto& one : accounts)
        if (one.number == "2099")
            one.amount = 0;
        else if (one.number == "1930")
            one.amount += 5000000;
    rows = work_out (ink2r (), accounts, 100);
    ASSERT_EQ (ids (rows), Ids {"sru.balance-differs"});
    EXPECT_EQ (rows.findings[0].amount, 8999975 + 5000000);
}

TEST (SruTest, a_pair_that_is_one_row_goes_the_way_of_its_sum)
{
    /* Stock of work in progress up 300, of finished goods down 100. */
    std::vector<AccountAmount> accounts {
        account ("4940", "7411/7510", -30000),
        account ("4950", "7411/7510", 10000),
        account ("1440", "7242", 30000), account ("1450", "7243", -10000),
        account ("2099", "7302", -20000)};
    auto rows {work_out (ink2r (), accounts, 100)};
    EXPECT_EQ (ids (rows), Ids {});
    EXPECT_EQ (whole_of (rows, "7411"), 200);
    EXPECT_EQ (whole_of (rows, "7510"), 0);
    ASSERT_EQ (rows.find ("7411")->accounts.size (), 2u);
    EXPECT_EQ (rows.find ("7411")->accounts[0].number, "4940");
    EXPECT_EQ (rows.find ("7411")->accounts[0].amount, 30000);
    EXPECT_EQ (rows.find ("7411")->accounts[1].amount, -10000);
    EXPECT_EQ (rows.result, 20000);

    /* The other way round. */
    for (auto& one : accounts)
        one.amount = -one.amount;
    rows = work_out (ink2r (), accounts, 100);
    EXPECT_EQ (ids (rows), Ids {});
    EXPECT_EQ (whole_of (rows, "7411"), 0);
    EXPECT_EQ (whole_of (rows, "7510"), 200);
    EXPECT_EQ (rows.find ("7510")->accounts[0].amount, 30000);
    EXPECT_EQ (rows.find ("7510")->accounts[1].amount, -10000);
    EXPECT_EQ (whole_of (rows, "7550"), 200);
}

TEST (SruTest, another_pair_is_decided_account_by_account)
{
    /* Exchange gains on receivables and losses on liabilities are not
     * set off in NE: R4 and R8 are different rows. */
    std::vector<AccountAmount> accounts {
        account ("8330", "7403/7503", -10000),
        account ("8430", "7403/7503", 30000),
        account ("8310", "7403", -5000), account ("8410", "7503", 7000),
        account ("1930", "7280", -22000), account ("2010", "7300", 0)};
    auto rows {work_out (ne (), accounts, 100)};
    EXPECT_EQ (ids (rows), Ids {"sru.result-not-moved"});
    EXPECT_EQ (whole_of (rows, "7403"), 150);
    EXPECT_EQ (whole_of (rows, "7503"), 370);
    /* A loss is a negative result in NE, and equity is less by it. */
    EXPECT_EQ (whole_of (rows, "7440"), -220);
    EXPECT_EQ (whole_of (rows, "7300"), -220);
    EXPECT_EQ (whole_of (rows, "7280"), -220);
}

TEST (SruTest, accounts_without_a_code_and_codes_of_the_other_part_stop)
{
    auto accounts {small_company ()};
    accounts.push_back (account ("1790", "", 50000));
    accounts.push_back (account ("2990", "7280", -50000)); /* A code of NE. */
    accounts.push_back (account ("6990", "nonsense", 70000));
    accounts.push_back (account ("3990", "7281", -70000));
    accounts.push_back (account ("1291", "7513", 1000));
    accounts.push_back (account ("2891", "7450/7550", -1000));
    /* What has no amount says nothing. */
    accounts.push_back (account ("1799", "", 0));
    accounts.push_back (account ("6999", "7281", 0));
    auto rows {work_out (ink2r (), accounts, 100)};
    ASSERT_EQ (ids (rows), (Ids {"sru.account-without-code",
                                 "sru.code-of-other-part"}));
    EXPECT_TRUE (rows.stopped ());
    EXPECT_EQ (rows.findings[0].accounts,
               (std::vector<std::string> {"1790", "2990", "6990"}));
    EXPECT_EQ (rows.findings[1].accounts,
               (std::vector<std::string> {"3990", "1291", "2891"}));
    /* The result is that of the books all the same. */
    EXPECT_EQ (rows.result, 8999975);
}

TEST (SruTest, a_field_that_takes_no_negative_amount)
{
    /* A reversal on the account for provisions. */
    std::vector<AccountAmount> accounts {
        account ("8811", "7525", -10000), account ("2126", "7321", 10000)};
    auto rows {work_out (ink2r (), accounts, 100)};
    ASSERT_EQ (ids (rows), (Ids {"sru.negative-not-allowed",
                                 "sru.result-not-moved"}));
    EXPECT_TRUE (rows.stopped ());
    EXPECT_EQ (rows.findings[0].fields, (std::vector<std::string> {"7525"}));

    /* With the pair it is a reversal. */
    accounts[0].codes = "7420/7525";
    rows = work_out (ink2r (), accounts, 100);
    EXPECT_EQ (ids (rows), Ids {"sru.result-not-moved"});
    EXPECT_EQ (whole_of (rows, "7420"), 100);

    /* Other fields take what goes against the sign of the form. */
    accounts = {account ("5010", "7513", -10000),
                account ("1930", "7281", 10000)};
    rows = work_out (ink2r (), accounts, 100);
    EXPECT_EQ (ids (rows), Ids {"sru.result-not-moved"});
    EXPECT_EQ (whole_of (rows, "7513"), -100);
    EXPECT_EQ (whole_of (rows, "7450"), 100);
}

TEST (SruTest, an_amount_with_too_many_digits)
{
    const int64_t much {1'000'000'000'000};
    std::vector<AccountAmount> accounts {
        account ("1930", "7281", much * 100),
        account ("2081", "7301", -much * 100)};
    auto rows {work_out (ink2r (), accounts, 100)};
    ASSERT_EQ (ids (rows), Ids {"sru.amount-too-large"});
    EXPECT_EQ (rows.findings[0].fields,
               (std::vector<std::string> {"7281", "7301"}));
    accounts[0].amount -= 100;
    accounts[1].amount += 100;
    EXPECT_EQ (ids (work_out (ink2r (), accounts, 100)), Ids {});
}

TEST (SruTest, the_account_of_the_result_is_left_out)
{
    /* A year from another program, whose voucher for the result is as any
     * other: 8999 has it. */
    auto accounts {small_company ()};
    accounts.back ().amount = 8999975;
    auto rows {work_out (ink2r (), accounts, 100)};
    EXPECT_EQ (ids (rows), Ids {});
    EXPECT_EQ (rows.result, 8999975);
    EXPECT_EQ (whole_of (rows, "7450"), 89999);
    EXPECT_TRUE (rows.find ("7450")->accounts.empty ());
}

TEST (SruTest, whole_units_of_a_currency_without_parts)
{
    std::vector<AccountAmount> accounts {
        account ("1930", "7281", 1999), account ("2081", "7301", -1999)};
    auto rows {work_out (ink2r (), accounts, 1)};
    EXPECT_EQ (whole_of (rows, "7281"), 1999);
    rows = work_out (ink2r (), accounts, 1000);
    EXPECT_EQ (whole_of (rows, "7281"), 1);
    accounts[0].amount = -1999;
    accounts[1].amount = 1999;
    rows = work_out (ink2r (), accounts, 1000);
    EXPECT_EQ (whole_of (rows, "7281"), -1); /* Towards zero. */
}

/* Books that are made up: the rows always add up to the books. */
TEST (SruTest, the_rows_add_up_whatever_the_books)
{
    std::mt19937 random {20261227};
    struct Case
    {
        const Form& form;
        Table codes;
        const char* equity;
    };
    const Case cases[] {{ink2r (), table ("bas-2026-ink2r.json"), "2099"},
                        {ne (), table ("bas-2026-ne.json"), "2019"}};
    for (const auto& one : cases)
        for (int round = 0; round < 200; ++round)
        {
            std::vector<AccountAmount> accounts;
            std::vector<std::string> numbers;
            int64_t debit_of_balance {0}, debit_of_result {0};
            bool moved {round % 2 == 0};
            for (int i = 0; i < 40; ++i)
            {
                auto number {std::to_string (1000 + random () % 7990)};
                auto code {one.codes.code_of (number)};
                if (code.empty () || number == one.equity ||
                    number.starts_with ("899") ||
                    std::find (numbers.begin (), numbers.end (), number) !=
                        numbers.end ())
                    continue;
                numbers.push_back (number);
                auto amount {static_cast<int64_t> (random () % 20000001) -
                             10000000};
                accounts.push_back (
                    account (numbers.back ().c_str (), "", amount));
                accounts.back ().codes = code;
                (accounts.back ().balance ? debit_of_balance
                                          : debit_of_result) += amount;
            }
            /* The books balance: equity takes the rest, with or without
             * the result of the year. */
            ASSERT_FALSE (one.codes.code_of (one.equity).empty ());
            accounts.push_back (account (one.equity, "", 0));
            accounts.back ().codes = one.codes.code_of (one.equity);
            accounts.back ().amount =
                -debit_of_balance + (moved ? 0 : -debit_of_result);
            /* Then the balance sheet is off by the result exactly when it
             * was not moved. */
            auto rows {work_out (one.form, accounts, 100)};
            auto found {ids (rows)};
            found.erase ("sru.negative-not-allowed");
            if (moved || debit_of_result == 0)
                EXPECT_EQ (found, Ids {}) << round;
            else
                EXPECT_EQ (found, Ids {"sru.result-not-moved"}) << round;
            EXPECT_EQ (rows.result, -debit_of_result);
            EXPECT_EQ (rows.assets, rows.equity_liabilities) << round;

            int64_t income {0}, costs {0}, year {0};
            for (const auto& row : rows.rows)
            {
                auto field {one.form.find (row.code)};
                int64_t behind {row.result_added};
                for (const auto& part : row.accounts)
                    behind += part.amount;
                if (field->part == "year")
                {
                    EXPECT_TRUE (row.accounts.empty ());
                    year += row.code == one.form.loss ? -row.exact : row.exact;
                    if (!one.form.loss.empty ())
                    {
                        EXPECT_GE (row.exact, 0);
                    }
                    continue;
                }
                EXPECT_EQ (row.exact, behind) << row.code;
                EXPECT_EQ (row.amount, row.exact / 100) << row.code;
                if (field->part == "result")
                    (field->sign == '-' ? costs : income) += row.exact;
            }
            EXPECT_EQ (income - costs, rows.result) << round;
            EXPECT_EQ (year, rows.result) << round;
            /* The two fields of one row are never both there. A provision
             * and a reversal have accounts of their own as well. */
            for (const auto& [first, second] : one.form.pairs)
            {
                if (first == "7420")
                    continue;
                EXPECT_TRUE (rows.find (first)->accounts.empty () ||
                             rows.find (second)->accounts.empty ())
                    << first;
            }
        }
}

TEST (SruTest, every_finding_has_a_text)
{
    for (const char* id : {"sru.form-unknown", "sru.account-without-code",
                           "sru.code-of-other-part", "sru.balance-differs",
                           "sru.negative-not-allowed", "sru.amount-too-large",
                           "sru.year-not-ended", "sru.year-not-posted",
                           "sru.identity-missing", "sru.sender-incomplete",
                           "sru.not-in-kronor", "sru.result-not-moved",
                           "sru.fields-of-other-period", "sru.changed"})
    {
        EXPECT_FALSE (remark_text (id, "sv").empty ()) << id;
        EXPECT_FALSE (remark_text (id, "en").empty ()) << id;
        EXPECT_NE (remark_text (id, "sv"), remark_text (id, "en")) << id;
    }
    EXPECT_TRUE (remark_text ("sru.other", "sv").empty ());
}

/* --- The company ------------------------------------------------------ */

TEST (SruTest, the_form_of_a_company_is_suggested)
{
    EXPECT_EQ (suggested_legal_form ("556000-0175", ""), "limited-company");
    EXPECT_EQ (suggested_legal_form ("165560000175", "bas-2026-ab-k2"),
               "limited-company");
    EXPECT_EQ (suggested_legal_form ("", "bas-2026-ab-k2"), "limited-company");
    EXPECT_EQ (suggested_legal_form ("800101-0019", ""), "sole-trader");
    EXPECT_EQ (suggested_legal_form ("19800101-0019", "bas-2026-ef"), "sole-trader");
    EXPECT_EQ (suggested_legal_form ("not a number", "bas-2026-ef"), "sole-trader");
    /* A coordination number has 60 added to the day. */
    EXPECT_EQ (suggested_legal_form ("800161-0019", ""), "sole-trader");
    /* They say different things. */
    EXPECT_EQ (suggested_legal_form ("556000-0175", "bas-2026-ef"), "");
    EXPECT_EQ (suggested_legal_form ("800101-0019", "bas-2026-ab-k2"), "");
    /* Other legal persons: an association, a partnership. */
    EXPECT_EQ (suggested_legal_form ("802000-0019", "bas-2026"), "");
    EXPECT_EQ (suggested_legal_form ("969600-0019", "bas-2026-ab-k2"), "");
    EXPECT_EQ (suggested_legal_form ("", "bas-2026"), "");
    EXPECT_EQ (suggested_legal_form ("", ""), "");

    EXPECT_EQ (form_of_legal_form ("limited-company"), "INK2R");
    EXPECT_EQ (form_of_legal_form ("sole-trader"), "NE");
    EXPECT_EQ (form_of_legal_form (""), "");
    EXPECT_EQ (form_of_legal_form ("partnership"), "");
}

TEST (SruTest, the_number_as_the_files_have_it)
{
    /* The first is Skatteverket's own example. */
    EXPECT_EQ (identity ("556000-0100", false), "165560000100");
    EXPECT_EQ (identity ("556000-0175", false), "165560000175");
    EXPECT_EQ (identity ("5560000175", false), "165560000175");
    EXPECT_EQ (identity ("16556000-0175", false), "165560000175");
    EXPECT_EQ (identity ("19121212-1212", true), "191212121212");
    EXPECT_EQ (identity ("20121212+1212", true), "201212121212");
    for (const char* wrong : {"", "556000-0176", "55600-0175", "x556000-0175",
                              "19556000-0175", "5560000175 1"})
        EXPECT_EQ (identity (wrong, false), std::nullopt) << wrong;
    /* A person's number needs its century. */
    for (const char* wrong : {"121212-1212", "16121212-1212", "19121212-1213",
                              "21121212-1212", ""})
        EXPECT_EQ (identity (wrong, true), std::nullopt) << wrong;
}

/* --- The files -------------------------------------------------------- */

TEST (SruTest, the_file_about_the_sender)
{
    Sender sender {"165560000175", "Provbolaget AB", "Storgatan 1", "123 45",
                   "Uppsala", "Anna Andersson", "anna@example.org",
                   "018-12 34 56"};
    Moment made {date ("2027-01-15"), 10, 5, 9};
    EXPECT_TRUE (missing_of (sender).empty ());
    EXPECT_EQ (info_file (sender, made, "GnuCash SE 1.0"),
               "#DATABESKRIVNING_START\r\n"
               "#PRODUKT SRU\r\n"
               "#SKAPAD 20270115 100509\r\n"
               "#PROGRAM GnuCash SE 1.0\r\n"
               "#FILNAMN BLANKETTER.SRU\r\n"
               "#DATABESKRIVNING_SLUT\r\n"
               "#MEDIELEV_START\r\n"
               "#ORGNR 165560000175\r\n"
               "#NAMN Provbolaget AB\r\n"
               "#ADRESS Storgatan 1\r\n"
               "#POSTNR 12345\r\n"
               "#POSTORT Uppsala\r\n"
               "#KONTAKT Anna Andersson\r\n"
               "#EMAIL anna@example.org\r\n"
               "#TELEFON 018-12 34 56\r\n"
               "#MEDIELEV_SLUT\r\n");

    /* What is not there is not sent, and the file is ISO 8859-1 on one
     * line per record. */
    Sender other {"191212121212", "Åsa Öberg\r\n#ORGNR 1 \xE2\x82\xAC",
                  "", "75320", " Västerås\t", "", "", ""};
    EXPECT_EQ (info_file (other, made, "p"),
               "#DATABESKRIVNING_START\r\n"
               "#PRODUKT SRU\r\n"
               "#SKAPAD 20270115 100509\r\n"
               "#PROGRAM p\r\n"
               "#FILNAMN BLANKETTER.SRU\r\n"
               "#DATABESKRIVNING_SLUT\r\n"
               "#MEDIELEV_START\r\n"
               "#ORGNR 191212121212\r\n"
               "#NAMN \xC5sa \xD6" "berg  #ORGNR 1 ?\r\n"
               "#POSTNR 75320\r\n"
               "#POSTORT V\xE4ster\xE5s\r\n"
               "#MEDIELEV_SLUT\r\n");

    EXPECT_EQ (missing_of (Sender {"1", "", "", "", "", "", "", ""}),
               (std::vector<std::string> {"name", "postal_code", "city"}));
    EXPECT_EQ (missing_of (Sender {"1", " \n", "", "x", "\xE2\x82\xAC", "", "",
                                   ""}),
               (std::vector<std::string> {"name", "postal_code"}));
}

TEST (SruTest, the_file_of_the_form)
{
    auto accounts {small_company ()};
    auto rows {work_out (ink2r (), accounts, 100)};
    Moment made {date ("2027-01-15"), 23, 59, 0};
    auto file {forms_file (ink2r (), "2026P4", "165560000175",
                           "Provbolaget AB", date ("2026-01-01"),
                           date ("2026-12-31"), amounts_of (rows), made)};
    /* In the order of the form, and nothing that is zero. */
    EXPECT_EQ (file,
               "#BLANKETT INK2R-2026P4\r\n"
               "#IDENTITET 165560000175 20270115 235900\r\n"
               "#NAMN Provbolaget AB\r\n"
               "#UPPGIFT 7011 20260101\r\n"
               "#UPPGIFT 7012 20261231\r\n"
               "#UPPGIFT 7251 20000\r\n"
               "#UPPGIFT 7281 150000\r\n"
               "#UPPGIFT 7301 50000\r\n"
               "#UPPGIFT 7302 89999\r\n"
               "#UPPGIFT 7365 30000\r\n"
               "#UPPGIFT 7410 200000\r\n"
               "#UPPGIFT 7512 80000\r\n"
               "#UPPGIFT 7513 30000\r\n"
               "#UPPGIFT 7450 89999\r\n"
               "#BLANKETTSLUT\r\n"
               "#FIL_SLUT\r\n");
    /* The same for the same. */
    EXPECT_EQ (file, forms_file (ink2r (), "2026P4", "165560000175",
                                 "Provbolaget AB", date ("2026-01-01"),
                                 date ("2026-12-31"), amounts_of (rows), made));

    /* A negative amount has its sign first; amounts of fields that the
     * form lacks are not written, and neither is a name that is empty. */
    const std::vector<std::pair<std::string, int64_t>> amounts {
        {"7440", -220}, {"7280", -220}, {"7281", 5}, {"7300", 0}};
    EXPECT_EQ (forms_file (ne (), "2027P4", "191212121212", " ",
                           date ("2027-01-01"), date ("2027-12-31"), amounts,
                           made),
               "#BLANKETT NE-2027P4\r\n"
               "#IDENTITET 191212121212 20270115 235900\r\n"
               "#UPPGIFT 7011 20270101\r\n"
               "#UPPGIFT 7012 20271231\r\n"
               "#UPPGIFT 7280 -220\r\n"
               "#UPPGIFT 7440 -220\r\n"
               "#BLANKETTSLUT\r\n"
               "#FIL_SLUT\r\n");
}
