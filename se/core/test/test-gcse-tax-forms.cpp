// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-tax-forms.cpp
 *  @brief What a company is, the reporting codes that come with a chart of
 *  accounts, and the rows of a year in the company's tax form, in books.
 *
 *  Design: docs/design/18-sru.md.
 */

#include "core-fixture.hpp"

#include <invoicing.hpp>
#include <sru.hpp>

#include <glib.h>

#include <algorithm>
#include <fstream>
#include <sstream>

using namespace std::string_literals;

namespace
{

/* The fields of the forms as the program ships them. */
const std::vector<sru::Form>&
shipped_forms ()
{
    static const std::vector<sru::Form> forms {[] {
        std::vector<sru::Form> read;
        for (const char* name : {"ink2r-2026p4.json", "ne-2026p4.json"})
        {
            std::ifstream in {std::string {GCSE_DATA_SOURCE_DIR} + "/sru/forms/" +
                              name};
            std::stringstream content;
            content << in.rdbuf ();
            auto form {sru::form_from_json (content.str ())};
            EXPECT_TRUE (form.has_value ()) << name;
            if (form)
                read.push_back (std::move (*form));
        }
        return read;
    }()};
    return forms;
}

sru::Table
table (const std::string& id, const std::string& form, const std::string& codes)
{
    auto read {sru::table_from_json (
        "{\"format\": 1, \"id\": \"" + id + "\", \"form\": \"" + form +
        "\", \"title\": {\"sv\": \"Prov\", \"en\": \"Trial\"}, \"codes\": {" +
        codes + "}}")};
    EXPECT_TRUE (read.has_value ()) << (read ? "" : read.error ());
    return read ? *read : sru::Table {};
}

const sru::Table&
company_table ()
{
    static const auto made {table (
        "test-ink2r", "INK2R",
        "\"7281\": [\"1900-1999\"], \"7302\": [\"2090-2099\"], "
        "\"7410\": [\"3000-3799\"], \"7513\": [\"5000-6999\"], "
        "\"7450/7550\": [\"8990-8999\"]")};
    return made;
}

const sru::Table&
trader_table ()
{
    static const auto made {table (
        "test-ne", "NE",
        "\"7280\": [\"1900-1999\"], \"7300\": [\"2000-2099\"], "
        "\"7400\": [\"3000-3799\"], \"7502\": [\"5000-6999\"], "
        "\"7440\": [\"8990-8999\"]")};
    return made;
}

const ChartSource&
chart_with_codes ()
{
    static const ChartSource chart {"se-test", "se-test/chart-test.gnucash-xea",
                                    "by-type", {},
                                    {company_table (), trader_table ()}};
    return chart;
}

} // namespace

/* A limited company with the few accounts of the fixture, each with the
 * field of INK2R that it belongs to. */
class TaxFormTest : public CoreTest
{
protected:
    NewCompany new_company () const override
    {
        return {"Testbolaget AB", "556000-0175", "SEK", 1, 1, test_language};
    }
    bool with_accounts () const override { return false; }

    void SetUp () override
    {
        ASSERT_NO_FATAL_FAILURE (CoreTest::SetUp ());
        with_code ("1930", "Företagskonto", "bank", "7281");
        with_code ("2099", "Årets resultat", "equity", "7302");
        with_code ("3001", "Försäljning", "income", "7410");
        with_code ("5010", "Lokalhyra", "expense", "7513");
        with_code ("8999", "Årets resultat", "expense", "7450/7550");
    }

    void with_code (const std::string& number, const std::string& name,
                    const std::string& type, const std::string& code)
    {
        auto made {m_company->create_account (
            {number, name, type, "", "", "", false, "", code})};
        ASSERT_TRUE (made.has_value ()) << made.error ().code;
        m_accounts[number] = made->id;
    }

    /* The company has an address, as the files need. */
    void give_address ()
    {
        auto& invoicing {m_company->invoicing ()};
        auto now {invoicing.settings ()};
        ASSERT_TRUE (now.has_value ()) << code (now);
        InvoiceSettingsContent content {*now};
        content.address = {"Storgatan 1", "111 22", "Stockholm", ""};
        auto changed {invoicing.update_settings (content, now->etag)};
        ASSERT_TRUE (changed.has_value ()) << code (changed);
    }

    /* 2025 with sales of 1 000.50 and rent of 400.25, posted. */
    void a_year ()
    {
        ASSERT_TRUE (m_company->define_fiscal_year ("2025-01-01", "2025-12-31"));
        ASSERT_TRUE (enter ("2025-03-01", "Försäljning", "1000.50", "1930", "3001"));
        ASSERT_TRUE (enter ("2025-04-01", "Hyra", "400.25", "5010", "1930"));
        ASSERT_NO_FATAL_FAILURE (give_address ());
    }

    Result<TaxFormStatement> rows (const std::string& year = "2025") const
    {
        return m_company->tax_form_statement (shipped_forms (), year);
    }

    static std::string ids (const TaxFormStatement& statement)
    {
        std::string all;
        for (const auto& finding : statement.findings)
            all += (all.empty () ? "" : " ") +
                (finding.stops ? "stop:"s : ""s) + finding.id;
        return all;
    }

    Result<TaxFormFiling> make_files (const std::string& year = "2025")
    {
        auto looked_at {rows (year)};
        if (!looked_at)
            return std::unexpected (looked_at.error ());
        return m_company->file_tax_form (shipped_forms (), year, looked_at->etag,
                                         "Provprogram 1.0");
    }

    static std::string sha256 (const std::string& content)
    {
        auto sum {g_compute_checksum_for_data (
            G_CHECKSUM_SHA256, reinterpret_cast<const guchar*> (content.data ()),
            content.size ())};
        std::string text {sum};
        g_free (sum);
        return text;
    }

    /* The amount of a field among the rows that were filed; nothing if it
     * is not there. */
    static std::optional<int64_t> filed (const TaxFormFiling& filing,
                                         const std::string& code)
    {
        for (const auto& one : filing.rows)
            if (one.code == code)
                return one.amount;
        return std::nullopt;
    }

    static bool has_line (const std::string& file, const std::string& line)
    {
        return ("\r\n" + file).find ("\r\n" + line + "\r\n") != std::string::npos;
    }

    int events_about (const std::string& words) const
    {
        int count {0};
        for (const auto& event : m_company->history (1000)->items)
            count += event.text.find (words) != std::string::npos;
        return count;
    }

    static const TaxFormRow& row (const TaxFormStatement& statement,
                                  const std::string& code)
    {
        static const TaxFormRow none {};
        for (const auto& one : statement.rows)
            if (one.code == code)
                return one;
        ADD_FAILURE () << "no row " << code;
        return none;
    }
};

TEST_P (TaxFormTest, a_company_is_what_its_number_says_until_somebody_says_else)
{
    auto info {m_company->info ()};
    ASSERT_TRUE (info.has_value ());
    EXPECT_EQ (info->legal_form, "limited-company");

    auto changed {m_company->update_company ({.legal_form = "sole-trader"},
                                             info->etag)};
    ASSERT_TRUE (changed.has_value ()) << code (changed);
    EXPECT_EQ (changed->legal_form, "sole-trader");
    EXPECT_NE (changed->etag, info->etag);
    EXPECT_EQ (code (m_company->update_company ({.legal_form = "partnership"},
                                                changed->etag)),
               "company.legal-form-unknown");
    ASSERT_NO_FATAL_FAILURE (reopen ());
    EXPECT_EQ (m_company->info ()->legal_form, "sole-trader");

    /* Nobody knows, which is said with nothing. */
    changed = m_company->update_company ({.legal_form = ""},
                                         m_company->info ()->etag);
    ASSERT_TRUE (changed.has_value ()) << code (changed);
    EXPECT_EQ (changed->legal_form, "");
    EXPECT_TRUE (m_company->verify ()->empty ());
}

TEST_P (TaxFormTest, a_new_company_is_what_it_is_said_to_be)
{
    m_company.reset ();
    struct Case
    {
        const char* name;
        const char* number;
        const char* said;
        const char* is;
    };
    int place {0};
    for (const auto& one :
         {Case {"a person's number", "19121212-1212", "", "sole-trader"},
          Case {"a company's number", "556000-0175", "", "limited-company"},
          Case {"said against the number", "556000-0175", "sole-trader",
                "sole-trader"},
          Case {"an association", "802000-0005", "", ""},
          Case {"no number", "", "", ""}})
    {
        NewCompany wanted {"Bolaget", one.number, "SEK", 1, 1, test_language};
        wanted.legal_form = one.said;
        auto created {Company::create (
            another_store ("form" + std::to_string (++place)), wanted)};
        ASSERT_TRUE (created.has_value ()) << one.name << " " << code (created);
        EXPECT_EQ ((*created)->info ()->legal_form, one.is) << one.name;
        (*created).reset ();
    }
    NewCompany wrong {"Bolaget", "", "SEK", 1, 1, test_language};
    wrong.legal_form = "partnership";
    EXPECT_EQ (code (Company::create (another_store ("wrong"), wrong)),
               "company.legal-form-unknown");
}

TEST_P (TaxFormTest, a_chart_gives_its_accounts_the_codes_of_the_companys_form)
{
    m_company.reset ();
    struct Case
    {
        const char* number;
        const char* bank;  /* The code of 1930. */
        const char* sales; /* And of 3001. */
        const char* list;
    };
    int place {0};
    for (const auto& one :
         {Case {"556000-0175", "7281", "7410", "test-ink2r"},
          Case {"19121212-1212", "7280", "7400", "test-ne"},
          Case {"", "", "", ""}})
    {
        NewCompany wanted {"Bolaget", one.number, "SEK", 1, 1, test_language,
                           chart_with_codes ()};
        auto created {Company::create (
            another_store ("codes" + std::to_string (++place)), wanted)};
        ASSERT_TRUE (created.has_value ()) << one.number << " " << code (created);
        int with_code {0};
        for (const auto& account : *(*created)->accounts ())
        {
            with_code += !account.reporting_code.empty ();
            if (account.number == "1930")
            {
                EXPECT_EQ (account.reporting_code, one.bank) << one.number;
            }
            if (account.number == "3001")
            {
                EXPECT_EQ (account.reporting_code, one.sales) << one.number;
            }
        }
        EXPECT_EQ (with_code > 0, *one.list != '\0') << one.number;
        /* One entry in the history says it all. */
        int charts {0};
        for (const auto& event : (*created)->history (1000)->items)
            if (event.type == "account")
            {
                ++charts;
                for (const char* list : {"test-ink2r", "test-ne"})
                    EXPECT_EQ (event.text.find (list) != std::string::npos,
                               std::string {list} == one.list)
                        << event.text;
            }
        EXPECT_EQ (charts, 1);
        EXPECT_TRUE ((*created)->verify ()->empty ());
        (*created).reset ();
    }
}

TEST_P (TaxFormTest, a_chart_that_is_read_later_says_what_the_company_is)
{
    m_company.reset ();
    /* An association has no form here, and its chart no codes. */
    auto created {Company::create (
        another_store ("later"),
        {"Föreningen", "802000-0005", "SEK", 1, 1, test_language})};
    ASSERT_TRUE (created.has_value ()) << code (created);
    ASSERT_TRUE ((*created)->load_chart (chart_with_codes ()));
    EXPECT_EQ ((*created)->info ()->legal_form, "");
    for (const auto& account : *(*created)->accounts ())
        EXPECT_EQ (account.reporting_code, "") << account.number;
    (*created).reset ();
}

TEST_P (TaxFormTest, the_rows_of_a_year)
{
    ASSERT_NO_FATAL_FAILURE (a_year ());
    ASSERT_TRUE (lock ("2025-12-31"));

    auto year {rows ()};
    ASSERT_TRUE (year.has_value ()) << code (year);
    EXPECT_EQ (year->year, "2025");
    EXPECT_EQ (year->start, "2025-01-01");
    EXPECT_EQ (year->end, "2025-12-31");
    EXPECT_EQ (year->currency, "SEK");
    EXPECT_EQ (year->legal_form, "limited-company");
    EXPECT_EQ (year->form, "INK2R");
    EXPECT_EQ (year->period, "2025P4");
    EXPECT_EQ (year->fields_of, "2026P4");
    EXPECT_EQ (year->rows.size (), shipped_forms ()[0].fields.size ());
    /* The result has not been moved, which is said and not in the way. */
    EXPECT_EQ (ids (*year), "sru.result-not-moved sru.fields-of-other-period");
    EXPECT_FALSE (year->stopped);
    EXPECT_FALSE (year->findings[0].text.empty ());
    EXPECT_EQ (year->findings[0].amount, "600.25");
    EXPECT_EQ (year->result, "600.25");

    const auto& bank {row (*year, "7281")};
    EXPECT_EQ (bank.row, "2.26");
    EXPECT_EQ (bank.part, "assets");
    EXPECT_EQ (bank.sign, "");
    EXPECT_FALSE (bank.title.empty ());
    EXPECT_EQ (bank.amount, 600);
    EXPECT_EQ (bank.exact, "600.25");
    ASSERT_EQ (bank.accounts.size (), 1u);
    EXPECT_EQ (bank.accounts[0].id, m_accounts["1930"]);
    EXPECT_EQ (bank.accounts[0].number, "1930");
    EXPECT_EQ (bank.accounts[0].amount, "600.25");
    EXPECT_EQ (row (*year, "7410").amount, 1000);
    EXPECT_EQ (row (*year, "7410").sign, "+");
    EXPECT_EQ (row (*year, "7513").amount, 400);
    EXPECT_EQ (row (*year, "7513").sign, "-");
    EXPECT_EQ (row (*year, "7450").amount, 600);
    EXPECT_EQ (row (*year, "7550").amount, 0);
    EXPECT_EQ (row (*year, "7302").amount, 600);
    EXPECT_EQ (row (*year, "7302").result_added, "600.25");
    EXPECT_TRUE (row (*year, "7302").accounts.empty ());

    /* The same books give the same rows, also after a new start. */
    auto etag {year->etag};
    EXPECT_FALSE (etag.empty ());
    ASSERT_NO_FATAL_FAILURE (reopen ());
    EXPECT_EQ (rows ()->etag, etag);

    /* A sole trader has the rows of NE of the same books: the accounts
     * have no codes of that form. */
    ASSERT_TRUE (m_company->update_company ({.legal_form = "sole-trader"},
                                            m_company->info ()->etag));
    auto trader {rows ()};
    ASSERT_TRUE (trader.has_value ()) << code (trader);
    EXPECT_EQ (trader->form, "NE");
    EXPECT_TRUE (trader->stopped);
    EXPECT_NE (ids (*trader).find ("stop:sru.account-without-code"),
               std::string::npos)
        << ids (*trader);
    EXPECT_NE (trader->etag, etag);

    EXPECT_EQ (code (rows ("2031")), "fiscal-year.not-found");
    EXPECT_TRUE (m_company->verify ()->empty ());
}

TEST_P (TaxFormTest, the_result_that_has_been_moved_is_on_its_account)
{
    ASSERT_NO_FATAL_FAILURE (a_year ());
    auto moved {m_company->result_voucher ("2025-12-31", m_accounts["8999"],
                                           m_accounts["2099"], "Årets resultat")};
    ASSERT_TRUE (moved.has_value ()) << code (moved);
    ASSERT_TRUE (lock ("2025-12-31"));

    auto year {rows ()};
    ASSERT_TRUE (year.has_value ()) << code (year);
    EXPECT_EQ (ids (*year), "sru.fields-of-other-period");
    EXPECT_EQ (year->result, "600.25");
    EXPECT_EQ (row (*year, "7450").amount, 600);
    EXPECT_TRUE (row (*year, "7450").accounts.empty ());
    const auto& equity {row (*year, "7302")};
    EXPECT_EQ (equity.amount, 600);
    EXPECT_EQ (equity.result_added, "");
    ASSERT_EQ (equity.accounts.size (), 1u);
    EXPECT_EQ (equity.accounts[0].number, "2099");

    /* The year after has the balances that the first one left, and the
     * result of its own. */
    ASSERT_TRUE (m_company->define_fiscal_year ("2026-01-01", "2026-03-31"));
    ASSERT_TRUE (enter ("2026-02-01", "Hyra", "100.00", "5010", "1930"));
    ASSERT_TRUE (lock ("2026-03-31"));
    auto next {rows ("2026")};
    ASSERT_TRUE (next.has_value ()) << code (next);
    EXPECT_EQ (next->period, "2026P1");
    EXPECT_EQ (ids (*next),
               "sru.result-not-moved sru.fields-of-other-period");
    EXPECT_EQ (next->result, "-100.00");
    EXPECT_EQ (row (*next, "7281").amount, 500);
    EXPECT_EQ (row (*next, "7550").amount, 100);
    EXPECT_EQ (row (*next, "7450").amount, 0);
    EXPECT_EQ (row (*next, "7302").exact, "500.25");
    EXPECT_EQ (row (*next, "7410").amount, 0);
}

TEST_P (TaxFormTest, what_stops_the_files_is_said)
{
    ASSERT_TRUE (m_company->define_fiscal_year ("2025-01-01", "2025-12-31"));
    ASSERT_TRUE (enter ("2025-03-01", "Försäljning", "1000.50", "1930", "3001"));

    /* Not posted, and no address. */
    auto year {rows ()};
    ASSERT_TRUE (year.has_value ()) << code (year);
    EXPECT_EQ (ids (*year),
               "stop:sru.year-not-posted stop:sru.sender-incomplete "
               "sru.result-not-moved sru.fields-of-other-period");
    EXPECT_TRUE (year->stopped);
    /* The rows are there to look at all the same. */
    EXPECT_EQ (row (*year, "7410").amount, 1000);
    auto etag {year->etag};

    ASSERT_NO_FATAL_FAILURE (give_address ());
    ASSERT_TRUE (lock ("2025-12-31"));
    year = rows ();
    EXPECT_EQ (ids (*year), "sru.result-not-moved sru.fields-of-other-period");
    EXPECT_NE (year->etag, etag);

    /* A number that is none. */
    ASSERT_TRUE (m_company->update_company ({.organisation_number = "556000-0176"},
                                            m_company->info ()->etag));
    EXPECT_EQ (ids (*rows ()),
               "stop:sru.identity-missing sru.result-not-moved "
               "sru.fields-of-other-period");
    /* A sole trader's number is written with its century. */
    ASSERT_TRUE (m_company->update_company (
        {.organisation_number = "121212-1212", .legal_form = "sole-trader"},
        m_company->info ()->etag));
    EXPECT_NE (ids (*rows ()).find ("stop:sru.identity-missing"),
               std::string::npos);
    ASSERT_TRUE (m_company->update_company (
        {.organisation_number = "556000-0175", .legal_form = "limited-company"},
        m_company->info ()->etag));

    /* An account without a code, and one with a code of the other side. */
    ASSERT_NO_FATAL_FAILURE (with_code ("6110", "Kontorsmaterial", "expense", ""));
    ASSERT_NO_FATAL_FAILURE (with_code ("1510", "Kundfordringar", "receivable",
                                        "7410"));
    ASSERT_TRUE (m_company->define_fiscal_year ("2026-01-01", "2026-06-30"));
    ASSERT_TRUE (enter ("2026-02-01", "Pennor", "50.00", "6110", "1930"));
    ASSERT_TRUE (enter ("2026-02-02", "Faktura", "200.00", "1510", "3001"));
    ASSERT_TRUE (lock ("2026-06-30"));
    year = rows ("2026");
    ASSERT_TRUE (year.has_value ()) << code (year);
    ASSERT_GE (year->findings.size (), 2u);
    EXPECT_EQ (year->findings[0].id, "sru.account-without-code");
    EXPECT_EQ (year->findings[0].accounts, std::vector<std::string> {"6110"});
    EXPECT_EQ (year->findings[1].id, "sru.code-of-other-part");
    EXPECT_EQ (year->findings[1].accounts, std::vector<std::string> {"1510"});
    EXPECT_TRUE (year->stopped);

    /* Nobody has said what the company is: no rows. */
    ASSERT_TRUE (m_company->update_company ({.legal_form = ""},
                                            m_company->info ()->etag));
    year = rows ();
    ASSERT_TRUE (year.has_value ()) << code (year);
    EXPECT_EQ (ids (*year), "stop:sru.form-unknown");
    EXPECT_TRUE (year->rows.empty ());
    EXPECT_EQ (year->form, "");
    EXPECT_EQ (year->period, "2025P4");
}

TEST_P (TaxFormTest, a_year_that_has_not_ended_has_rows_and_no_files)
{
    /* The year that it is today. */
    auto today {g_date_new ()};
    g_date_set_time_t (today, time (nullptr));
    auto this_year {std::to_string (g_date_get_year (today))};
    g_date_free (today);
    ASSERT_TRUE (m_company->define_fiscal_year (this_year + "-01-01",
                                                this_year + "-12-31"));
    ASSERT_TRUE (enter (this_year + "-01-01", "Försäljning", "10.00", "1930",
                        "3001"));
    ASSERT_NO_FATAL_FAILURE (give_address ());
    auto year {rows (this_year)};
    ASSERT_TRUE (year.has_value ()) << code (year);
    EXPECT_NE (ids (*year).find ("stop:sru.year-not-ended"), std::string::npos)
        << ids (*year);
    EXPECT_EQ (ids (*year).find ("sru.year-not-posted"), std::string::npos);
    EXPECT_EQ (row (*year, "7410").amount, 10);
}

TEST_P (TaxFormTest, the_files_of_a_year_are_made_and_kept_as_they_were)
{
    ASSERT_NO_FATAL_FAILURE (a_year ());
    ASSERT_TRUE (lock ("2025-12-31"));
    auto before {rows ()};
    ASSERT_TRUE (before.has_value ()) << code (before);
    EXPECT_EQ (before->state, "open");
    EXPECT_TRUE (before->filings.empty ());

    /* Somebody who looked at other rows makes nothing. */
    EXPECT_EQ (code (m_company->file_tax_form (shipped_forms (), "2025", "other",
                                               "Provprogram 1.0")),
               "conflict");
    EXPECT_EQ (code (m_company->tax_form_filing (1)), "sru-filing.not-found");
    EXPECT_EQ (code (m_company->tax_form_file (1, "INFO.SRU")),
               "sru-filing.not-found");

    auto made {m_company->file_tax_form (shipped_forms (), "2025", before->etag,
                                         "Provprogram 1.0")};
    ASSERT_TRUE (made.has_value ()) << code (made);
    EXPECT_EQ (made->number, 1);
    EXPECT_EQ (made->year, "2025");
    EXPECT_EQ (made->start, "2025-01-01");
    EXPECT_EQ (made->end, "2025-12-31");
    EXPECT_EQ (made->form, "INK2R");
    EXPECT_EQ (made->period, "2025P4");
    EXPECT_EQ (made->fields_of, "2026P4");
    EXPECT_EQ (made->made_by, "anna");
    EXPECT_GT (made->made_at.seconds, 0);
    EXPECT_EQ (made->result, "600.25");
    /* The fields that are not zero, and no others. */
    EXPECT_EQ (made->rows.size (), 5u);
    EXPECT_EQ (filed (*made, "7281"), 600);
    EXPECT_EQ (filed (*made, "7302"), 600);
    EXPECT_EQ (filed (*made, "7410"), 1000);
    EXPECT_EQ (filed (*made, "7513"), 400);
    EXPECT_EQ (filed (*made, "7450"), 600);
    EXPECT_EQ (filed (*made, "7550"), std::nullopt);
    ASSERT_EQ (made->files.size (), 2u);
    EXPECT_EQ (made->files[0].name, "INFO.SRU");
    EXPECT_EQ (made->files[1].name, "BLANKETTER.SRU");

    auto info {m_company->tax_form_file (1, "INFO.SRU")};
    ASSERT_TRUE (info.has_value ()) << code (info);
    EXPECT_EQ (info->name, "INFO.SRU");
    EXPECT_EQ (static_cast<int64_t> (info->content.size ()), made->files[0].size);
    EXPECT_EQ (sha256 (info->content), made->files[0].sha256);
    for (const char* line :
         {"#PRODUKT SRU", "#PROGRAM Provprogram 1.0", "#FILNAMN BLANKETTER.SRU",
          "#ORGNR 165560000175", "#NAMN Testbolaget AB", "#ADRESS Storgatan 1",
          "#POSTNR 11122", "#POSTORT Stockholm"})
        EXPECT_TRUE (has_line (info->content, line)) << line << "\n" << info->content;

    auto blocks {m_company->tax_form_file (1, "BLANKETTER.SRU")};
    ASSERT_TRUE (blocks.has_value ()) << code (blocks);
    EXPECT_EQ (static_cast<int64_t> (blocks->content.size ()), made->files[1].size);
    EXPECT_EQ (sha256 (blocks->content), made->files[1].sha256);
    for (const char* line :
         {"#BLANKETT INK2R-2025P4", "#NAMN Testbolaget AB", "#UPPGIFT 7011 20250101",
          "#UPPGIFT 7012 20251231", "#UPPGIFT 7281 600", "#UPPGIFT 7302 600",
          "#UPPGIFT 7410 1000", "#UPPGIFT 7513 400", "#UPPGIFT 7450 600",
          "#BLANKETTSLUT", "#FIL_SLUT"})
        EXPECT_TRUE (has_line (blocks->content, line)) << line << "\n"
                                                        << blocks->content;
    EXPECT_NE (blocks->content.find ("\r\n#IDENTITET 165560000175 20"),
               std::string::npos);
    EXPECT_EQ (blocks->content.find ("#UPPGIFT 7550"), std::string::npos);
    EXPECT_EQ (code (m_company->tax_form_file (1, "ANNAN.SRU")),
               "sru-file.not-found");
    EXPECT_EQ (code (m_company->tax_form_file (1, "info.sru")),
               "sru-file.not-found");

    /* The history says that they were made, with the checksum of the file. */
    EXPECT_EQ (events_about (made->files[1].sha256), 1);
    EXPECT_TRUE (m_company->verify ()->empty ());

    /* The rows say that they are filed, and the same rows are not made into
     * files again. */
    auto after {rows ()};
    ASSERT_TRUE (after.has_value ()) << code (after);
    EXPECT_EQ (after->state, "filed");
    EXPECT_NE (after->etag, before->etag);
    ASSERT_EQ (after->filings.size (), 1u);
    EXPECT_EQ (after->filings[0].number, 1);
    EXPECT_EQ (after->filings[0].rows, made->rows);
    EXPECT_EQ (ids (*after).find ("sru.changed"), std::string::npos);
    EXPECT_EQ (code (make_files ()), "sru.unchanged");
    /* The etag that made them makes nothing more. */
    EXPECT_EQ (code (m_company->file_tax_form (shipped_forms (), "2025",
                                               before->etag, "Provprogram 1.0")),
               "conflict");

    /* They are the same after a new start, byte for byte. */
    ASSERT_NO_FATAL_FAILURE (reopen ());
    auto again {m_company->tax_form_filing (1)};
    ASSERT_TRUE (again.has_value ()) << code (again);
    EXPECT_EQ (again->rows, made->rows);
    EXPECT_EQ (again->made_at.seconds, made->made_at.seconds);
    EXPECT_EQ (again->files[1].sha256, made->files[1].sha256);
    EXPECT_EQ (m_company->tax_form_file (1, "BLANKETTER.SRU")->content,
               blocks->content);
    EXPECT_EQ (m_company->tax_form_file (1, "INFO.SRU")->content, info->content);
    EXPECT_EQ (rows ()->etag, after->etag);
}

TEST_P (TaxFormTest, new_files_are_made_when_the_books_say_something_else)
{
    ASSERT_NO_FATAL_FAILURE (a_year ());
    ASSERT_TRUE (lock ("2025-12-31"));
    auto first {make_files ()};
    ASSERT_TRUE (first.has_value ()) << code (first);

    /* The rent is moved to another field of the costs. */
    std::string other;
    for (const auto& field : shipped_forms ()[0].fields)
        if (field.part == "result" && field.sign == '-' && field.code != "7513" &&
            other.empty ())
            other = field.code;
    ASSERT_FALSE (other.empty ());
    auto rent {m_company->account (m_accounts["5010"])};
    ASSERT_TRUE (rent.has_value ()) << code (rent);
    ASSERT_TRUE (m_company->update_account (m_accounts["5010"],
                                            {.reporting_code = other}, rent->etag));

    auto changed {rows ()};
    ASSERT_TRUE (changed.has_value ()) << code (changed);
    EXPECT_EQ (changed->state, "changed");
    EXPECT_NE (ids (*changed).find ("sru.changed"), std::string::npos)
        << ids (*changed);
    EXPECT_FALSE (changed->stopped);
    EXPECT_EQ (row (*changed, other).amount, 400);

    auto second {make_files ()};
    ASSERT_TRUE (second.has_value ()) << code (second);
    EXPECT_EQ (second->number, 2);
    EXPECT_EQ (filed (*second, other), 400);
    EXPECT_EQ (filed (*second, "7513"), std::nullopt);
    /* The first ones are as they were. */
    auto kept {m_company->tax_form_filing (1)};
    ASSERT_TRUE (kept.has_value ()) << code (kept);
    EXPECT_EQ (kept->rows, first->rows);
    EXPECT_EQ (filed (*kept, "7513"), 400);
    EXPECT_TRUE (has_line (m_company->tax_form_file (1, "BLANKETTER.SRU")->content,
                           "#UPPGIFT 7513 400"));
    EXPECT_TRUE (has_line (m_company->tax_form_file (2, "BLANKETTER.SRU")->content,
                           "#UPPGIFT " + other + " 400"));

    auto after {rows ()};
    EXPECT_EQ (after->state, "filed");
    ASSERT_EQ (after->filings.size (), 2u);
    EXPECT_EQ (after->filings[0].number, 1);
    EXPECT_EQ (after->filings[1].number, 2);
    EXPECT_EQ (code (make_files ()), "sru.unchanged");
    EXPECT_TRUE (m_company->verify ()->empty ());
}

TEST_P (TaxFormTest, no_files_are_made_while_something_stops)
{
    ASSERT_TRUE (m_company->define_fiscal_year ("2025-01-01", "2025-12-31"));
    ASSERT_TRUE (enter ("2025-03-01", "Försäljning", "1000.50", "1930", "3001"));
    ASSERT_NO_FATAL_FAILURE (give_address ());
    /* Not posted. */
    EXPECT_EQ (code (make_files ()), "sru.stopped");
    EXPECT_EQ (code (make_files ("2031")), "fiscal-year.not-found");
    EXPECT_EQ (code (m_company->tax_form_filing (1)), "sru-filing.not-found");
    EXPECT_EQ (rows ()->state, "open");
    EXPECT_EQ (events_about ("BLANKETTER.SRU"), 0);

    /* Nobody has said what the company is. */
    ASSERT_TRUE (lock ("2025-12-31"));
    ASSERT_TRUE (m_company->update_company ({.legal_form = ""},
                                            m_company->info ()->etag));
    EXPECT_EQ (rows ()->state, "none");
    EXPECT_EQ (code (make_files ()), "sru.stopped");
    ASSERT_TRUE (m_company->update_company ({.legal_form = "limited-company"},
                                            m_company->info ()->etag));
    EXPECT_TRUE (make_files ().has_value ());
}

TEST_P (TaxFormTest, the_years_say_how_far_each_has_come)
{
    auto none {m_company->tax_form_years (shipped_forms ())};
    ASSERT_TRUE (none.has_value ()) << code (none);
    EXPECT_TRUE (none->items.empty ());
    EXPECT_EQ (none->legal_form, "limited-company");
    EXPECT_EQ (none->suggested_legal_form, "limited-company");

    ASSERT_NO_FATAL_FAILURE (a_year ());
    ASSERT_TRUE (m_company->define_fiscal_year ("2026-01-01", "2026-03-31"));
    ASSERT_TRUE (enter ("2026-02-01", "Hyra", "100.00", "5010", "1930"));
    ASSERT_TRUE (lock ("2026-03-31"));
    ASSERT_TRUE (make_files ().has_value ());

    auto years {m_company->tax_form_years (shipped_forms ())};
    ASSERT_TRUE (years.has_value ()) << code (years);
    ASSERT_EQ (years->items.size (), 2u);
    /* The latest first. */
    const auto& later {years->items[0]};
    EXPECT_EQ (later.year, "2026");
    EXPECT_EQ (later.start, "2026-01-01");
    EXPECT_EQ (later.end, "2026-03-31");
    EXPECT_EQ (later.form, "INK2R");
    EXPECT_EQ (later.period, "2026P1");
    EXPECT_EQ (later.state, "open");
    EXPECT_EQ (later.filings, 0);
    EXPECT_EQ (later.filed_at.seconds, 0);
    const auto& earlier {years->items[1]};
    EXPECT_EQ (earlier.year, "2025");
    EXPECT_EQ (earlier.period, "2025P4");
    EXPECT_EQ (earlier.state, "filed");
    EXPECT_EQ (earlier.filings, 1);
    EXPECT_GT (earlier.filed_at.seconds, 0);

    /* What the books say of the first year is something else by now. */
    auto rent {m_company->account (m_accounts["5010"])};
    ASSERT_TRUE (m_company->update_account (m_accounts["5010"],
                                            {.reporting_code = "7410"}, rent->etag));
    years = m_company->tax_form_years (shipped_forms ());
    EXPECT_EQ (years->items[1].state, "changed");
    EXPECT_EQ (years->items[1].filings, 1);

    /* Without a form the years are there, and nothing more is said of them. */
    ASSERT_TRUE (m_company->update_company ({.legal_form = ""},
                                            m_company->info ()->etag));
    years = m_company->tax_form_years (shipped_forms ());
    ASSERT_EQ (years->items.size (), 2u);
    EXPECT_EQ (years->legal_form, "");
    EXPECT_EQ (years->suggested_legal_form, "limited-company");
    EXPECT_EQ (years->items[1].form, "");
    EXPECT_EQ (years->items[1].state, "none");
    EXPECT_EQ (years->items[1].filings, 1);
}

TEST_P (TaxFormTest, accounts_are_offered_the_codes_of_their_numbers)
{
    /* The accounts of the fixture have what the table gives them. */
    auto nothing {m_company->tax_form_suggestions (company_table ())};
    ASSERT_TRUE (nothing.has_value ()) << code (nothing);
    EXPECT_TRUE (nothing->items.empty ());
    EXPECT_EQ (nothing->form, "INK2R");
    EXPECT_EQ (nothing->table, "test-ink2r");

    /* One without a code, one with another, and one that the table has
     * nothing for. */
    ASSERT_NO_FATAL_FAILURE (with_code ("1940", "Sparkonto", "bank", ""));
    ASSERT_NO_FATAL_FAILURE (with_code ("6110", "Kontorsmaterial", "expense", "7410"));
    ASSERT_NO_FATAL_FAILURE (with_code ("1510", "Kundfordringar", "receivable", ""));
    auto found {m_company->tax_form_suggestions (company_table ())};
    ASSERT_TRUE (found.has_value ()) << code (found);
    ASSERT_EQ (found->items.size (), 2u);
    EXPECT_EQ (found->items[0].account, m_accounts["1940"]);
    EXPECT_EQ (found->items[0].number, "1940");
    EXPECT_EQ (found->items[0].name, "Sparkonto");
    EXPECT_EQ (found->items[0].current, "");
    EXPECT_EQ (found->items[0].suggested, "7281");
    EXPECT_EQ (found->items[0].review, "");
    EXPECT_EQ (found->items[1].number, "6110");
    EXPECT_EQ (found->items[1].current, "7410");
    EXPECT_EQ (found->items[1].suggested, "7513");
    EXPECT_NE (found->etag, nothing->etag);

    /* A table says which accounts somebody should look at. */
    auto read {sru::table_from_json (R"({"format": 1, "id": "test-review", "form": "INK2R",
        "title": {"sv": "Prov", "en": "Trial"}, "codes": {"7281": ["1900-1999"]},
        "review": [{"accounts": ["1940-1949"], "why": {"sv": "Titta", "en": "Look"}}]})")};
    ASSERT_TRUE (read.has_value ()) << read.error ();
    auto looked {m_company->tax_form_suggestions (*read)};
    ASSERT_TRUE (looked.has_value ()) << code (looked);
    ASSERT_EQ (looked->items.size (), 1u);
    EXPECT_EQ (looked->items[0].review, test_language == "en" ? "Look" : "Titta");
    EXPECT_NE (looked->etag, found->etag);

    /* Nothing is done for one who looked at other suggestions, who chose
     * nothing, or who names an account that has none. */
    auto all {std::vector<std::string> {m_accounts["1940"], m_accounts["6110"]}};
    EXPECT_EQ (code (m_company->accept_tax_form_codes (company_table (), all,
                                                       nothing->etag)),
               "conflict");
    EXPECT_EQ (code (m_company->accept_tax_form_codes (company_table (), {},
                                                       found->etag)),
               "sru.nothing-chosen");
    for (const auto& wrong :
         {std::vector<std::string> {m_accounts["1940"], m_accounts["1930"]},
          std::vector<std::string> {m_accounts["1940"], m_accounts["1510"]},
          std::vector<std::string> {m_accounts["1940"], m_accounts["1940"]},
          std::vector<std::string> {"no-such-account"}})
        EXPECT_EQ (code (m_company->accept_tax_form_codes (company_table (), wrong,
                                                           found->etag)),
                   "account.not-found");
    EXPECT_EQ (m_company->account (m_accounts["1940"])->reporting_code, "");
    EXPECT_EQ (events_about ("test-ink2r"), 0);

    auto done {m_company->accept_tax_form_codes (company_table (),
                                                 {m_accounts["1940"]}, found->etag)};
    ASSERT_TRUE (done.has_value ()) << code (done);
    EXPECT_EQ (*done, 1);
    EXPECT_EQ (m_company->account (m_accounts["1940"])->reporting_code, "7281");
    EXPECT_EQ (m_company->account (m_accounts["6110"])->reporting_code, "7410");
    /* One entry in the history, which names the account and the list. */
    EXPECT_EQ (events_about ("test-ink2r"), 1);
    EXPECT_EQ (events_about ("1940 7281"), 1);

    auto left {m_company->tax_form_suggestions (company_table ())};
    ASSERT_EQ (left->items.size (), 1u);
    EXPECT_EQ (left->items[0].number, "6110");
    EXPECT_EQ (code (m_company->accept_tax_form_codes (company_table (),
                                                       {m_accounts["6110"]},
                                                       found->etag)),
               "conflict");
    done = m_company->accept_tax_form_codes (company_table (), {m_accounts["6110"]},
                                             left->etag);
    ASSERT_TRUE (done.has_value ()) << code (done);
    EXPECT_EQ (m_company->account (m_accounts["6110"])->reporting_code, "7513");
    /* What the account had is said too. */
    EXPECT_EQ (events_about ("6110 7410\u21927513"), 1);
    EXPECT_TRUE (m_company->tax_form_suggestions (company_table ())->items.empty ());
    ASSERT_NO_FATAL_FAILURE (reopen ());
    EXPECT_EQ (m_company->account (m_accounts["6110"])->reporting_code, "7513");
    EXPECT_TRUE (m_company->verify ()->empty ());
}

INSTANTIATE_TEST_SUITE_P (Storage, TaxFormTest,
                          ::testing::ValuesIn (storages ()));
