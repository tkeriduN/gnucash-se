// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-bank.cpp
 *  @brief The accounts at banks and the statements that are read in for
 *  them, through gcse::Company and its Bank alone. The files are written
 *  here: no file of a bank is in the tree.
 */

#include "core-fixture.hpp"

#include <bank.hpp>

#include <fstream>
#include <sstream>

using namespace std::string_literals;

static const std::string iban {"SE45 5000 0000 0583 9825 7466"};

/* 50 000.00 before, 54 302.00 after. */
static const std::string march {
    "Datum;Text;Belopp;Saldo\n"
    "2026-03-02;Hyra mars;-8 000,00;42 000,00\n"
    "2026-03-05;Kund AB faktura 12;12 500,00;54 500,00\n"
    "2026-03-05;Kortköp Biltema;-99,00;54 401,00\n"
    "2026-03-09;Kortköp Biltema;-99,00;54 302,00\n"};

/* Two lines that march has, and two that are alike after them. */
static const std::string later {
    "Datum;Text;Belopp;Saldo\n"
    "2026-03-05;Kortköp Biltema;-99,00;54 401,00\n"
    "2026-03-09;Kortköp Biltema;-99,00;54 302,00\n"
    "2026-03-12;Swish;250,00;54 552,00\n"
    "2026-03-12;Swish;250,00;54 802,00\n"};

/* Rows copied out of the internet bank, the newest first: nothing says
 * which column is which. */
static const std::string pasted {
    "Kortköp COOP;2026-04-03;2026-04-03;-312,90;46 489,10\n"
    "Hyra april;2026-04-01;2026-04-01;-8 000,00;46 802,00\n"};

static std::string
camt_of (const std::string& account, const std::string& opening,
         const std::string& closing, const std::string& entries)
{
    auto balance {[] (const char* code, const std::string& amount)
                  {
                      return "<Bal><Tp><CdOrPrtry><Cd>"s + code +
                          "</Cd></CdOrPrtry></Tp><Amt Ccy=\"SEK\">" + amount +
                          "</Amt><CdtDbtInd>CRDT</CdtDbtInd>"
                          "<Dt><Dt>2026-05-31</Dt></Dt></Bal>";
                  }};
    return "<Stmt><Id>" + account + "-5</Id><Acct><Id><IBAN>" + account +
        "</IBAN></Id><Ccy>SEK</Ccy></Acct>" + balance ("OPBD", opening) +
        balance ("CLBD", closing) + entries + "</Stmt>";
}

static std::string
camt (const std::string& statements)
{
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<Document xmlns=\"urn:iso:std:iso:20022:tech:xsd:camt.053.001.02\">"
        "<BkToCstmrStmt><GrpHdr><MsgId>1</MsgId></GrpHdr>" + statements +
        "</BkToCstmrStmt></Document>";
}

static std::string
entry (const char* date, const char* amount, const char* way, const char* id,
       const char* text)
{
    return "<Ntry><Amt Ccy=\"SEK\">"s + amount + "</Amt><CdtDbtInd>" + way +
        "</CdtDbtInd><Sts>BOOK</Sts><BookgDt><Dt>" + date + "</Dt></BookgDt>"
        "<AcctSvcrRef>" + id + "</AcctSvcrRef><AddtlNtryInf>" + text +
        "</AddtlNtryInf></Ntry>";
}

class BankTest : public DocumentTest
{
protected:
    Bank& bank () { return m_company->bank (); }

    template <typename T> static std::string where (const Result<T>& result)
    {
        return result ? "" : result.error ().code + "@" + result.error ().field;
    }

    Result<BankAccount> account (const std::string& name,
                                 const std::string& ledger = "1930",
                                 const std::string& number = "")
    {
        return bank ().create_account ({name, m_accounts[ledger], "Banken",
                                        number, false});
    }

    static std::string codes (const BankCheck& check)
    {
        std::string all;
        for (const auto& finding : check.findings)
            all += (all.empty () ? "" : " ") + finding.weight + ":" +
                finding.code + (finding.detail.empty () ? "" : "=" + finding.detail);
        return all;
    }

    /* Look at a file and read it in as it was looked at. */
    Result<BankStatement> read_in (const std::string& to, const std::string& name,
                                   const std::string& bytes, bool confirmed = false,
                                   const BankChoices& choices = {})
    {
        auto check {bank ().check_statement (to, bytes, choices)};
        if (!check)
            return std::unexpected (check.error ());
        auto stored {m_company->document_files ()->store (bytes)};
        EXPECT_TRUE (stored.has_value ());
        return bank ().import_statement (to, {name, "", *stored, ""}, choices,
                                         check->etag, confirmed);
    }

    /* "03-02 -8000.00 Hyra mars | ...", and where the list goes on. */
    std::string lines (const BankLineQuery& query)
    {
        auto page {bank ().lines (query)};
        if (!page)
            return where (page);
        std::string all;
        for (const auto& line : page->items)
            all += (all.empty () ? "" : " | ") + line.date.substr (5) + " " +
                line.amount + " " + line.text;
        return all + (page->next.empty () ? "" : " ...");
    }

    void expect_sound ()
    {
        auto issues {m_company->verify ()};
        ASSERT_TRUE (issues.has_value ());
        for (const auto& issue : *issues)
            ADD_FAILURE () << issue.code;
    }
};

TEST_P (BankTest, accounts_are_entered_changed_and_deleted)
{
    EXPECT_TRUE (bank ().accounts ()->empty ());
    auto made {bank ().create_account (
        {" Företags\nkonto ", m_accounts["1930"], " Nordea ", " " + iban, false})};
    ASSERT_TRUE (made.has_value ()) << where (made);
    EXPECT_EQ (made->name, "Företags konto");
    EXPECT_EQ (made->bank, "Nordea");
    EXPECT_EQ (made->number, iban);
    EXPECT_EQ (made->account, m_accounts["1930"]);
    EXPECT_EQ (made->account_number, "1930");
    EXPECT_EQ (made->account_name, "Företagskonto");
    EXPECT_EQ (made->statements, 0);
    EXPECT_EQ (made->lines, 0);
    EXPECT_TRUE (made->last_date.empty ());
    EXPECT_TRUE (made->known_as.empty ());
    EXPECT_FALSE (made->layout.has_value ());
    EXPECT_FALSE (made->etag.empty ());

    add_account ("1920", "Plusgiro", "bank");
    auto other {account ("Avgiftskonto", "1920")};
    ASSERT_TRUE (other.has_value ()) << where (other);
    auto all {*bank ().accounts ()};
    ASSERT_EQ (all.size (), 2u);
    EXPECT_EQ (all[0].name, "Avgiftskonto");
    EXPECT_EQ (all[1].id, made->id);

    BankAccountContent changed {*made};
    changed.name = "Checkkonto";
    changed.hidden = true;
    EXPECT_EQ (where (bank ().update_account (made->id, changed, "x")), "conflict@");
    auto after {bank ().update_account (made->id, changed, made->etag)};
    ASSERT_TRUE (after.has_value ()) << where (after);
    EXPECT_EQ (after->name, "Checkkonto");
    EXPECT_TRUE (after->hidden);
    EXPECT_NE (after->etag, made->etag);
    /* Nothing is changed by what is there already. */
    EXPECT_EQ (bank ().update_account (made->id, changed, after->etag)->etag,
               after->etag);

    open_with_documents ();
    auto read {bank ().account (made->id)};
    ASSERT_TRUE (read.has_value ()) << where (read);
    EXPECT_EQ (read->name, "Checkkonto");
    EXPECT_EQ (read->etag, after->etag);
    EXPECT_EQ (where (bank ().account ("none")), "bank-account.not-found@");

    /* The account of the books stays while a bank account has it. */
    EXPECT_EQ (code (m_company->delete_account (
                   m_accounts["1920"],
                   m_company->account (m_accounts["1920"])->etag)),
               "account.in-bank");
    EXPECT_EQ (where (bank ().delete_account (other->id, "x")), "conflict@");
    EXPECT_TRUE (bank ().delete_account (other->id, other->etag));
    EXPECT_EQ (where (bank ().account (other->id)), "bank-account.not-found@");
    EXPECT_TRUE (m_company->delete_account (
        m_accounts["1920"], m_company->account (m_accounts["1920"])->etag));

    std::string said;
    for (const auto& event : m_company->history ()->items)
        if (event.type == "register")
            said += event.text + "\n";
    EXPECT_NE (said.find ("Företags konto"), std::string::npos) << said;
    EXPECT_NE (said.find ("Checkkonto"), std::string::npos) << said;
    EXPECT_NE (said.find ("Avgiftskonto"), std::string::npos) << said;
    expect_sound ();
}

TEST_P (BankTest, accounts_that_are_wrong_are_refused)
{
    auto wrong {[this] (std::function<void (BankAccountContent&)> change)
                {
                    BankAccountContent content {"Konto", m_accounts["1930"],
                                                "Banken", "", false};
                    change (content);
                    return where (bank ().create_account (content));
                }};
    using C = BankAccountContent;
    EXPECT_EQ (wrong ([] (C& c) { c.name = " \n "; }), "bank.name-missing@name");
    EXPECT_EQ (wrong ([] (C& c) { c.account = "x"; }), "account.not-found@account");
    EXPECT_EQ (wrong ([this] (C& c) { c.account = m_accounts["1940"]; }),
               "bank.account-currency@account");
    EXPECT_EQ (wrong ([] (C& c) { c.number = "12"; }), "bank.number-invalid@number");
    EXPECT_EQ (wrong ([] (C& c) { c.number = "Företagskontot"; }),
               "bank.number-invalid@number");
    auto heading {m_company->create_account (
        {"19", "Kassa och bank", "bank", "", "", "", true})};
    ASSERT_TRUE (heading.has_value ());
    EXPECT_EQ (wrong ([&] (C& c) { c.account = heading->id; }),
               "voucher.heading-account@account");
    EXPECT_TRUE (bank ().accounts ()->empty ());

    /* One account of the books, and one number at the bank, for each. */
    auto first {account ("Företagskonto", "1930", iban)};
    ASSERT_TRUE (first.has_value ()) << where (first);
    EXPECT_EQ (wrong ([] (C&) {}), "bank.account-taken@account");
    add_account ("1920", "Plusgiro", "bank");
    EXPECT_EQ (wrong ([this] (C& c) { c.account = m_accounts["1920"];
                                      c.number = "5000 0583 9825 7466"; }),
               "bank.number-taken@number");
    auto second {account ("Plusgiro", "1920", "12 34 56-7")};
    ASSERT_TRUE (second.has_value ()) << where (second);
    C changed {*second};
    changed.account = m_accounts["1930"];
    EXPECT_EQ (where (bank ().update_account (second->id, changed, second->etag)),
               "bank.account-taken@account");
    changed = *second;
    changed.number = iban;
    EXPECT_EQ (where (bank ().update_account (second->id, changed, second->etag)),
               "bank.number-taken@number");
    /* It may be as it is. */
    EXPECT_TRUE (bank ().update_account (second->id, *second, second->etag));
}

TEST_P (BankTest, a_statement_is_looked_at_and_then_read_in)
{
    auto to {*account ("Företagskonto")};
    auto check {bank ().check_statement (to.id, march, {})};
    ASSERT_TRUE (check.has_value ()) << where (check);
    EXPECT_EQ (check->kind, "table");
    EXPECT_EQ (check->format, "headings");
    EXPECT_EQ (check->encoding, "utf-8");
    EXPECT_EQ (check->from, "2026-03-02");
    EXPECT_EQ (check->to, "2026-03-09");
    EXPECT_EQ (check->opening, "50000.00");
    EXPECT_EQ (check->closing, "54302.00");
    EXPECT_EQ (check->rows, 5);
    EXPECT_EQ (check->skipped, 1);
    EXPECT_EQ (check->lines, 4);
    EXPECT_EQ (check->new_lines, 4);
    EXPECT_EQ (check->known_lines, 0);
    EXPECT_EQ (check->money_in, "12500.00");
    EXPECT_EQ (check->money_out, "8198.00");
    ASSERT_EQ (check->first_lines.size (), 4u);
    EXPECT_EQ (check->first_lines[0].text, "Hyra mars");
    EXPECT_EQ (check->first_lines[0].amount, "-8000.00");
    EXPECT_EQ (check->first_lines[0].balance, "42000.00");
    EXPECT_EQ (check->first_lines[0].row, 2);
    EXPECT_EQ (check->first_lines[3].number, 4);
    ASSERT_EQ (check->preview.size (), 5u);
    EXPECT_EQ (check->preview[0], (std::vector<std::string> {"Datum", "Text",
                                                             "Belopp", "Saldo"}));
    EXPECT_EQ (check->preview_rows, (std::vector<int> {1, 2, 3, 4, 5}));
    ASSERT_TRUE (check->layout.has_value ());
    EXPECT_EQ (check->layout->header_row, 1);
    EXPECT_EQ (check->layout->first_row, 2);
    EXPECT_EQ (check->layout->date, 1);
    EXPECT_EQ (check->layout->text, std::vector<int> {2});
    EXPECT_EQ (check->layout->amount, 3);
    EXPECT_EQ (check->layout->balance, 4);
    EXPECT_EQ (codes (*check), "");
    EXPECT_FALSE (check->stopped);
    EXPECT_FALSE (check->to_confirm);
    /* Nothing was changed, and it is the same when it is asked again. */
    EXPECT_EQ (bank ().check_statement (to.id, march, {})->etag, check->etag);
    EXPECT_EQ (bank ().account (to.id)->etag, to.etag);
    EXPECT_TRUE (bank ().statements ({})->items.empty ());

    auto stored {*m_company->document_files ()->store (march)};
    EXPECT_EQ (where (bank ().import_statement (to.id, {"mars.csv", "", stored, ""},
                                                {}, "x", false)), "conflict@");
    EXPECT_EQ (where (bank ().import_statement (to.id, {" \n", "", stored, ""}, {},
                                                check->etag, false)),
               "document.name-missing@name");
    EXPECT_EQ (where (bank ().import_statement ("none", {"mars.csv", "", stored, ""},
                                                {}, check->etag, false)),
               "bank-account.not-found@");
    auto missing {stored};
    missing.sha256 = std::string (64, '0');
    EXPECT_EQ (where (bank ().import_statement (to.id, {"mars.csv", "", missing, ""},
                                                {}, check->etag, false)),
               "document.file-missing@");
    auto made {bank ().import_statement (to.id, {"dir/mars.csv", "", stored, ""}, {},
                                         check->etag, false)};
    ASSERT_TRUE (made.has_value ()) << where (made);

    for (int again {0}; again < 2; ++again)
    {
        auto statement {bank ().statement (made->id)};
        ASSERT_TRUE (statement.has_value ()) << where (statement);
        EXPECT_EQ (statement->number, 1);
        EXPECT_EQ (statement->bank_account, to.id);
        EXPECT_EQ (statement->kind, "table");
        EXPECT_EQ (statement->format, "headings");
        EXPECT_EQ (statement->from, "2026-03-02");
        EXPECT_EQ (statement->to, "2026-03-09");
        EXPECT_EQ (statement->opening, "50000.00");
        EXPECT_EQ (statement->closing, "54302.00");
        EXPECT_EQ (statement->lines, 4);
        EXPECT_EQ (statement->known_lines, 0);
        EXPECT_EQ (statement->file_name, "mars.csv");
        EXPECT_EQ (statement->sha256, stored.sha256);
        EXPECT_EQ (statement->made_by, "anna");
        EXPECT_GT (statement->made_at.seconds, 0);

        auto now {*bank ().account (to.id)};
        EXPECT_EQ (now.statements, 1);
        EXPECT_EQ (now.lines, 4);
        EXPECT_EQ (now.last_date, "2026-03-09");
        EXPECT_EQ (now.last_balance, "54302.00");
        EXPECT_EQ (now.etag, to.etag); /* It had nothing to remember. */

        EXPECT_EQ (lines ({}),
                   "03-02 -8000.00 Hyra mars | 03-05 12500.00 Kund AB faktura 12 | "
                   "03-05 -99.00 Kortköp Biltema | 03-09 -99.00 Kortköp Biltema");
        auto first {bank ().line (made->id + "-1")};
        ASSERT_TRUE (first.has_value ()) << where (first);
        EXPECT_EQ (first->statement, made->id);
        EXPECT_EQ (first->number, 1);
        EXPECT_EQ (first->bank_account, to.id);
        EXPECT_EQ (first->balance, "42000.00");
        EXPECT_EQ (first->state, "todo");
        EXPECT_EQ (first->row, 2);
        for (auto none : {"-5", "-0", "-x", "", "x"})
            EXPECT_EQ (where (bank ().line (made->id + none)),
                       "bank-line.not-found@");

        /* The file is kept as it came: it waits for no voucher, and it is
         * not taken away. */
        auto document {m_company->document (statement->document)};
        ASSERT_TRUE (document.has_value ());
        EXPECT_EQ (document->name, "mars.csv");
        EXPECT_EQ (document->sha256, stored.sha256);
        EXPECT_EQ (document->bank_statement, made->id);
        EXPECT_TRUE (inbox ().empty ());
        EXPECT_EQ (code (m_company->delete_document (document->id, document->etag)),
                   "document.of-bank-statement");
        EXPECT_EQ (*m_company->document_files ()->read (stored.sha256), march);
        open_with_documents ();
    }

    /* The statement and its lines are in the history with their checksums. */
    std::string said;
    for (const auto& event : m_company->history ()->items)
        if (event.type == "record")
            said += event.text + "\n";
    EXPECT_NE (said.find ("mars.csv"), std::string::npos) << said;
    EXPECT_NE (said.find ("Företagskonto"), std::string::npos) << said;
    EXPECT_NE (said.find ("2026-03-02"), std::string::npos) << said;
    expect_sound ();
}

TEST_P (BankTest, lines_that_are_there_already_are_not_read_in_again)
{
    auto to {*account ("Företagskonto")};
    ASSERT_TRUE (read_in (to.id, "mars.csv", march));

    /* The same file again has nothing new. */
    auto again {bank ().check_statement (to.id, march, {})};
    ASSERT_TRUE (again.has_value ());
    EXPECT_TRUE (again->stopped);
    EXPECT_EQ (again->new_lines, 0);
    EXPECT_EQ (again->known_lines, 4);
    EXPECT_EQ (codes (*again), "remark:bank.known-lines=4 stops:bank.nothing-new");
    EXPECT_EQ (where (read_in (to.id, "mars.csv", march, true)), "bank.stopped@");

    /* One that overlaps has what comes after: two payments that are alike
     * are two lines. */
    auto check {bank ().check_statement (to.id, later, {})};
    ASSERT_TRUE (check.has_value ());
    EXPECT_EQ (codes (*check), "remark:bank.known-lines=2");
    EXPECT_EQ (check->lines, 4);
    EXPECT_EQ (check->new_lines, 2);
    EXPECT_EQ (check->known_lines, 2);
    EXPECT_EQ (check->money_in, "500.00");
    EXPECT_EQ (check->money_out, "0.00");
    ASSERT_EQ (check->first_lines.size (), 2u);
    EXPECT_EQ (check->first_lines[1].balance, "54802.00");
    auto second {read_in (to.id, "senare.csv", later)};
    ASSERT_TRUE (second.has_value ()) << where (second);
    EXPECT_EQ (second->number, 2);
    EXPECT_EQ (second->lines, 2);
    EXPECT_EQ (second->known_lines, 2);
    EXPECT_EQ (second->from, "2026-03-05");
    EXPECT_EQ (second->to, "2026-03-12");

    for (int twice {0}; twice < 2; ++twice)
    {
        auto now {*bank ().account (to.id)};
        EXPECT_EQ (now.statements, 2);
        EXPECT_EQ (now.lines, 6);
        EXPECT_EQ (now.last_date, "2026-03-12");
        EXPECT_EQ (now.last_balance, "54802.00");
        EXPECT_EQ (lines ({.statement = second->id}),
                   "03-12 250.00 Swish | 03-12 250.00 Swish");
        auto page {*bank ().statements ({})};
        ASSERT_EQ (page.items.size (), 2u);
        EXPECT_EQ (page.items[0].id, second->id); /* The newest first. */
        EXPECT_TRUE (bank ().check_statement (to.id, later, {})->stopped);
        open_with_documents ();
    }
    expect_sound ();
}

TEST_P (BankTest, what_was_looked_at_is_what_is_read_in)
{
    auto to {*account ("Företagskonto")};
    auto check {*bank ().check_statement (to.id, later, {})};
    auto stored {*m_company->document_files ()->store (later)};
    /* Something else came in between: the lines that this one has of it are
     * no longer new. */
    ASSERT_TRUE (read_in (to.id, "mars.csv", march));
    EXPECT_EQ (where (bank ().import_statement (to.id, {"senare.csv", "", stored, ""},
                                                {}, check.etag, false)),
               "conflict@");
    EXPECT_EQ (bank ().account (to.id)->lines, 4);
    /* And so is a change of the account. */
    check = *bank ().check_statement (to.id, later, {});
    auto now {*bank ().account (to.id)};
    BankAccountContent changed {now};
    changed.number = iban;
    ASSERT_TRUE (bank ().update_account (to.id, changed, now.etag));
    EXPECT_EQ (where (bank ().import_statement (to.id, {"senare.csv", "", stored, ""},
                                                {}, check.etag, false)),
               "conflict@");
    check = *bank ().check_statement (to.id, later, {});
    EXPECT_TRUE (bank ().import_statement (to.id, {"senare.csv", "", stored, ""}, {},
                                           check.etag, false));
    EXPECT_EQ (bank ().account (to.id)->lines, 6);
    expect_sound ();
}

TEST_P (BankTest, what_has_to_be_confirmed_is_and_the_columns_are_remembered)
{
    auto to {*account ("Företagskonto")};
    ASSERT_TRUE (read_in (to.id, "mars.csv", march));
    ASSERT_TRUE (read_in (to.id, "senare.csv", later));

    auto check {bank ().check_statement (to.id, pasted, {})};
    ASSERT_TRUE (check.has_value ()) << where (check);
    EXPECT_EQ (check->format, "content");
    EXPECT_EQ (codes (*check), "confirm:bank.layout-guessed");
    EXPECT_TRUE (check->to_confirm);
    EXPECT_FALSE (check->stopped);
    ASSERT_TRUE (check->layout.has_value ());
    EXPECT_EQ (check->layout->header_row, 0);
    EXPECT_EQ (check->layout->date, 2);
    EXPECT_EQ (check->layout->value_date, 3);
    EXPECT_EQ (check->layout->amount, 4);
    EXPECT_EQ (check->layout->balance, 5);
    EXPECT_EQ (where (read_in (to.id, "april.txt", pasted)),
               "bank.not-confirmed@confirmed");
    EXPECT_EQ (bank ().account (to.id)->lines, 6);
    auto made {read_in (to.id, "april.txt", pasted, true)};
    ASSERT_TRUE (made.has_value ()) << where (made);
    EXPECT_EQ (lines ({.statement = made->id}),
               "04-01 -8000.00 Hyra april | 04-03 -312.90 Kortköp COOP");

    /* The next one of the same kind is read as this one was. */
    auto now {*bank ().account (to.id)};
    ASSERT_TRUE (now.layout.has_value ());
    EXPECT_EQ (*now.layout, *check->layout);
    auto next {bank ().check_statement (
        to.id, "Kortköp ICA;2026-04-06;2026-04-06;-89,10;46 400,00\n", {})};
    ASSERT_TRUE (next.has_value ()) << where (next);
    EXPECT_EQ (next->format, "layout");
    EXPECT_EQ (codes (*next), "");
    EXPECT_FALSE (next->to_confirm);
    EXPECT_EQ (next->new_lines, 1);
    /* A file that says its columns itself is read by what it says. */
    EXPECT_EQ (bank ().check_statement (to.id, march, {})->format, "headings");

    open_with_documents ();
    EXPECT_EQ (bank ().account (to.id)->layout, now.layout);
    expect_sound ();
}

TEST_P (BankTest, somebody_can_say_which_column_is_which)
{
    auto to {*account ("Företagskonto")};
    const std::string odd {"a;b;c;d\n12,50;till;03-02-26;Avgift\n"
                           "-99,00;från;04-02-26;Insatt\n"};
    auto check {bank ().check_statement (to.id, odd, {})};
    ASSERT_TRUE (check.has_value ()) << where (check);
    /* Nothing is read in without somebody having said that it is right. */
    EXPECT_TRUE (check->stopped || check->to_confirm) << codes (*check);
    ASSERT_EQ (check->preview.size (), 3u);
    EXPECT_EQ (check->preview[1][3], "Avgift");

    BankLayout layout;
    layout.header_row = 1;
    layout.date = 3;
    layout.amount = 1;
    layout.text = {4, 2};
    layout.negate = true;
    layout.date_order = "dmy";
    BankChoices choices {layout};
    check = bank ().check_statement (to.id, odd, choices);
    ASSERT_TRUE (check.has_value ()) << where (check);
    EXPECT_EQ (check->format, "layout");
    EXPECT_EQ (codes (*check), "");
    ASSERT_EQ (check->first_lines.size (), 2u);
    EXPECT_EQ (check->first_lines[0].date, "2026-02-03");
    EXPECT_EQ (check->first_lines[0].amount, "-12.50");
    EXPECT_EQ (check->first_lines[0].text, "Avgift till");
    /* The plan is of the choice too. */
    auto stored {*m_company->document_files ()->store (odd)};
    EXPECT_EQ (where (bank ().import_statement (to.id, {"udda.csv", "", stored, ""},
                                                {}, check->etag, false)),
               "conflict@");
    ASSERT_TRUE (bank ().import_statement (to.id, {"udda.csv", "", stored, ""},
                                           choices, check->etag, false));
    EXPECT_EQ (bank ().account (to.id)->layout, layout);
    /* And the next file needs no choice. */
    auto next {bank ().check_statement (
        to.id, "a;b;c;d\n5,00;till;05-02-26;Avgift\n", {})};
    EXPECT_EQ (next->format, "layout");
    EXPECT_EQ (next->new_lines, 1);

    auto wrong {[&] (std::function<void (BankLayout&)> change)
                {
                    auto other {layout};
                    change (other);
                    return where (bank ().check_statement (to.id, odd, {other}));
                }};
    using L = BankLayout;
    EXPECT_EQ (wrong ([] (L& l) { l.date = 0; }), "bank.layout-invalid@layout.date");
    EXPECT_EQ (wrong ([] (L& l) { l.amount = 0; }),
               "bank.layout-invalid@layout.amount");
    EXPECT_EQ (wrong ([] (L& l) { l.balance = 65; }),
               "bank.layout-invalid@layout.balance");
    EXPECT_EQ (wrong ([] (L& l) { l.reference = -1; }),
               "bank.layout-invalid@layout.reference");
    EXPECT_EQ (wrong ([] (L& l) { l.text = {0}; }),
               "bank.layout-invalid@layout.text");
    EXPECT_EQ (wrong ([] (L& l) { l.first_row = 100001; }),
               "bank.layout-invalid@layout.first_row");
    EXPECT_EQ (wrong ([] (L& l) { l.decimal = ";"; }),
               "bank.layout-invalid@layout.decimal");
    EXPECT_EQ (wrong ([] (L& l) { l.date_order = "ydm"; }),
               "bank.layout-invalid@layout.date_order");
    expect_sound ();
}

TEST_P (BankTest, a_file_says_which_account_it_is_of)
{
    add_account ("1920", "Sparkonto", "bank");
    const std::string other {"SE35 5000 0000 0549 1000 0003"};
    auto ours {*account ("Företagskonto", "1930", iban)};
    auto savings {*account ("Sparkonto", "1920")};
    auto both {camt (
        camt_of ("SE4550000000058398257466", "1000.00", "1900.00",
                 entry ("2026-05-04", "1000.00", "CRDT", "A-1", "Insatt") +
                 entry ("2026-05-06", "100.00", "DBIT", "A-2", "Avgift")) +
        camt_of ("SE3550000000054910000003", "0.00", "5.00",
                 entry ("2026-05-31", "5.00", "CRDT", "B-1", "Ränta")))};

    /* The one whose number it is has its own of the file. */
    auto check {bank ().check_statement (ours.id, both, {})};
    ASSERT_TRUE (check.has_value ()) << where (check);
    EXPECT_EQ (check->kind, "camt");
    EXPECT_EQ (check->format, "camt.053");
    EXPECT_EQ (check->account, "SE4550000000058398257466");
    EXPECT_EQ (check->currency, "SEK");
    EXPECT_EQ (check->new_lines, 2);
    EXPECT_EQ (check->opening, "1000.00");
    EXPECT_EQ (check->closing, "1900.00");
    EXPECT_FALSE (check->layout.has_value ());
    EXPECT_FALSE (check->to_confirm) << codes (*check);
    /* What there was before and after says what there was in between. */
    EXPECT_EQ (check->first_lines[0].balance, "2000.00");
    EXPECT_EQ (check->first_lines[1].balance, "1900.00");
    EXPECT_EQ (check->first_lines[1].bank_id, "A-2");

    /* One that has no number cannot tell which of two it is. */
    check = bank ().check_statement (savings.id, both, {});
    ASSERT_TRUE (check.has_value ());
    EXPECT_TRUE (check->stopped);
    EXPECT_NE (codes (*check).find ("stops:bank.account-unclear"),
               std::string::npos) << codes (*check);

    /* A file of the other account alone: not for this one, */
    auto theirs {camt (camt_of ("SE4550000000058398257466", "1000.00", "2000.00",
                                entry ("2026-05-04", "1000.00", "CRDT", "A-1",
                                       "Insatt")))};
    check = bank ().check_statement (savings.id, theirs, {});
    EXPECT_EQ (codes (*check),
               "stops:bank.wrong-account=SE4550000000058398257466");
    /* and one of an account that nobody has is learnt. */
    auto own {camt (camt_of ("SE3550000000054910000003", "0.00", "5.00",
                             entry ("2026-05-31", "5.00", "CRDT", "B-1", "Ränta")))};
    check = bank ().check_statement (savings.id, own, {});
    EXPECT_EQ (codes (*check), "");
    ASSERT_TRUE (read_in (savings.id, "spar.xml", own));
    auto learnt {*bank ().account (savings.id)};
    EXPECT_EQ (learnt.known_as,
               std::vector<std::string> {"SE3550000000054910000003"});
    EXPECT_NE (learnt.etag, savings.etag);
    /* From then on it knows its own among several, */
    check = bank ().check_statement (savings.id, both, {});
    EXPECT_NE (codes (*check).find ("remark:bank.known-lines=1 "
                                    "stops:bank.nothing-new"),
               std::string::npos) << codes (*check);
    EXPECT_EQ (codes (*check).find ("bank.account-unclear"), std::string::npos);
    /* and the other one is refused what is this one's. */
    check = bank ().check_statement (ours.id, own, {});
    EXPECT_EQ (codes (*check),
               "stops:bank.wrong-account=SE3550000000054910000003");

    /* Another number than the one that is registered has to be agreed to. */
    auto third {camt (camt_of ("SE7280000810340009783242", "0.00", "1.00",
                               entry ("2026-06-01", "1.00", "CRDT", "C-1", "Test")))};
    check = bank ().check_statement (ours.id, third, {});
    EXPECT_EQ (codes (*check),
               "confirm:bank.account-differs=SE7280000810340009783242");
    EXPECT_EQ (where (read_in (ours.id, "tredje.xml", third)),
               "bank.not-confirmed@confirmed");
    ASSERT_TRUE (read_in (ours.id, "tredje.xml", third, true));
    EXPECT_EQ (bank ().account (ours.id)->known_as,
               std::vector<std::string> {"SE7280000810340009783242"});
    EXPECT_EQ (codes (*bank ().check_statement (savings.id, third, {})),
               "stops:bank.wrong-account=SE7280000810340009783242");
    expect_sound ();
}

TEST_P (BankTest, control_characters_do_not_come_with_the_text)
{
    auto ours {*account ("Företagskonto", "1930", iban)};
    /* U+009B begins a command to a terminal, as the escape character does. */
    ASSERT_TRUE (read_in (ours.id, "maj.xml", camt (
        camt_of ("SE4550000000058398257466", "0.00", "5.00",
                 entry ("2026-05-31", "5.00", "CRDT", "B-1",
                        "R\xc3\xa4nta\xc2\x9b" "31m \xc2\xa7")))));
    EXPECT_EQ (lines ({}), "05-31 5.00 Ränta 31m §");
}

TEST_P (BankTest, what_does_not_follow_on_what_was_read_has_to_be_confirmed)
{
    auto to {*account ("Företagskonto")};
    ASSERT_TRUE (read_in (to.id, "mars.csv", march));
    /* 54 302.00 was the last balance: 100.00 is missing in between. */
    auto check {bank ().check_statement (
        to.id, "Datum;Text;Belopp;Saldo\n2026-03-20;Lön;-1 000,00;53 202,00\n", {})};
    ASSERT_TRUE (check.has_value ());
    EXPECT_EQ (codes (*check), "confirm:bank.gap=-100.00");
    EXPECT_EQ (check->findings[0].row, 2);

    /* A line on a day that was read before: late, or twice. */
    check = bank ().check_statement (
        to.id, "Datum;Text;Belopp\n2026-03-05;Kortköp BILTEMA;-99,00\n"
               "2026-03-09;Kortköp Biltema;-99,00\n2026-03-09;Ny;-1,00\n", {});
    ASSERT_TRUE (check.has_value ());
    EXPECT_EQ (codes (*check),
               "remark:bank.known-lines=1 confirm:bank.new-in-read-period=1");
    EXPECT_EQ (check->new_lines, 2);

    /* Another currency is not read in. */
    check = bank ().check_statement (
        to.id, "Datum;Text;Belopp;Valuta\n2026-03-20;Lön;-1 000,00;EUR\n", {});
    ASSERT_TRUE (check.has_value ());
    EXPECT_EQ (codes (*check), "stops:bank.other-currency=EUR");
    EXPECT_TRUE (check->stopped);
}

TEST_P (BankTest, lines_are_listed_by_day_and_found)
{
    add_account ("1920", "Sparkonto", "bank");
    auto to {*account ("Företagskonto")};
    auto savings {*account ("Sparkonto", "1920")};
    auto first {*read_in (to.id, "mars.csv", march)};
    auto second {*read_in (to.id, "senare.csv", later)};
    auto third {*read_in (savings.id, "spar.csv",
                          "Datum;Text;Belopp;Motpart;Referens\n"
                          "2026-03-05;Insatt;100,00;Kund AB;OCR 7007\n"
                          "2026-03-31;Ränta;1,50;;\n")};

    for (int again {0}; again < 2; ++again)
    {
        EXPECT_EQ (lines ({.bank_account = savings.id}),
                   "03-05 100.00 Insatt | 03-31 1.50 Ränta");
        EXPECT_EQ (lines ({.bank_account = to.id, .from = "2026-03-09"}),
                   "03-09 -99.00 Kortköp Biltema | 03-12 250.00 Swish | "
                   "03-12 250.00 Swish");
        /* Of all the accounts: by day, then as they were read in. */
        EXPECT_EQ (lines ({.from = "2026-03-05", .to = "2026-03-05"}),
                   "03-05 12500.00 Kund AB faktura 12 | 03-05 -99.00 Kortköp Biltema | "
                   "03-05 100.00 Insatt");
        EXPECT_EQ (lines ({.from = "2026-03-10", .newest_first = true}),
                   "03-31 1.50 Ränta | 03-12 250.00 Swish | 03-12 250.00 Swish");
        EXPECT_EQ (lines ({.from = "2026-04-01"}), "");
        EXPECT_EQ (lines ({.from = "2026-03-12", .to = "2026-03-01"}), "");
        EXPECT_EQ (lines ({.text = "KORTKÖP"}),
                   "03-05 -99.00 Kortköp Biltema | 03-09 -99.00 Kortköp Biltema");
        EXPECT_EQ (lines ({.text = " kund ab "}),
                   "03-05 12500.00 Kund AB faktura 12 | 03-05 100.00 Insatt");
        EXPECT_EQ (lines ({.text = "7007"}), "03-05 100.00 Insatt");
        EXPECT_EQ (lines ({.statement = second.id, .to = "2026-03-12", .limit = 1}),
                   "03-12 250.00 Swish ...");
        EXPECT_EQ (lines ({.state = "todo", .limit = 1}), "03-02 -8000.00 Hyra mars ...");
        EXPECT_EQ (lines ({.state = "done"}), "");
        open_with_documents ();
    }

    /* Page by page, both ways, and each line once. */
    for (bool newest : {false, true})
    {
        std::vector<std::string> seen;
        std::string after;
        for (int pages {0}; pages < 9; ++pages)
        {
            auto page {bank ().lines ({.newest_first = newest, .limit = 3,
                                       .after = after})};
            ASSERT_TRUE (page.has_value ()) << where (page);
            for (const auto& line : page->items)
                seen.push_back (line.id);
            after = page->next;
            if (after.empty ())
                break;
            EXPECT_EQ (after, page->items.back ().id);
        }
        EXPECT_EQ (seen.size (), 8u);
        EXPECT_EQ (std::set<std::string> (seen.begin (), seen.end ()).size (), 8u);
        EXPECT_EQ (newest ? seen.back () : seen.front (), first.id + "-1");
        EXPECT_EQ (newest ? seen.front () : seen.back (), third.id + "-2");
    }
    /* A page that is exactly full does not say that there is more. */
    EXPECT_EQ (bank ().lines ({.limit = 8})->next, "");
    EXPECT_EQ (bank ().lines ({.limit = 7})->next, second.id + "-2");

    EXPECT_EQ (lines ({.after = "x"}), "cursor.invalid@after");
    EXPECT_EQ (lines ({.after = first.id + "-9"}), "cursor.invalid@after");
    EXPECT_EQ (lines ({.bank_account = "x"}), "bank-account.not-found@bank_account");
    EXPECT_EQ (lines ({.statement = "x"}), "bank-statement.not-found@statement");
    EXPECT_EQ (lines ({.from = "2026-3-1"}), "request.invalid@from");
    EXPECT_EQ (lines ({.to = "2026-02-30"}), "request.invalid@to");
    EXPECT_EQ (lines ({.state = "lost"}), "request.invalid@state");

    auto listed {[this] (const BankStatementQuery& query)
                 {
                     auto page {bank ().statements (query)};
                     if (!page)
                         return where (page);
                     std::string all;
                     for (const auto& one : page->items)
                         all += std::to_string (one.number);
                     return all + (page->next.empty () ? "" : ">" + page->next);
                 }};
    EXPECT_EQ (listed ({}), "321");
    EXPECT_EQ (listed ({.bank_account = to.id}), "21");
    EXPECT_EQ (listed ({.limit = 2}), "32>2");
    EXPECT_EQ (listed ({.limit = 2, .after = "2"}), "1");
    EXPECT_EQ (listed ({.limit = 3}), "321");
    EXPECT_EQ (listed ({.after = "x"}), "cursor.invalid@after");
    EXPECT_EQ (listed ({.bank_account = "x"}), "bank-account.not-found@bank_account");
    EXPECT_EQ (where (bank ().statement ("x")), "bank-statement.not-found@");
    EXPECT_EQ (third.bank_account, savings.id);
}

TEST_P (BankTest, an_account_with_statements_stays)
{
    add_account ("1920", "Sparkonto", "bank");
    auto to {*account ("Företagskonto")};
    ASSERT_TRUE (read_in (to.id, "mars.csv", march));
    auto now {*bank ().account (to.id)};
    EXPECT_EQ (where (bank ().delete_account (to.id, now.etag)),
               "bank.account-in-use@");
    BankAccountContent changed {now};
    changed.account = m_accounts["1920"];
    EXPECT_EQ (where (bank ().update_account (to.id, changed, now.etag)),
               "bank.account-in-use@account");
    /* What it is called, and that it is not shown, can be changed. */
    changed = now;
    changed.name = "Gamla kontot";
    changed.number = iban;
    changed.hidden = true;
    auto after {bank ().update_account (to.id, changed, now.etag)};
    ASSERT_TRUE (after.has_value ()) << where (after);
    EXPECT_EQ (after->lines, 4);
    EXPECT_TRUE (after->hidden);
    expect_sound ();
}

TEST_P (BankTest, a_file_that_is_no_statement_is_said_to_be_none)
{
    auto to {*account ("Företagskonto")};
    auto check {bank ().check_statement (to.id, "%PDF-1.7\n...", {})};
    ASSERT_TRUE (check.has_value ()) << where (check);
    EXPECT_TRUE (check->stopped);
    EXPECT_EQ (codes (*check), "stops:bank.is-pdf");
    EXPECT_EQ (check->lines, 0);
    EXPECT_TRUE (check->from.empty ());
    EXPECT_EQ (where (read_in (to.id, "utdrag.pdf", "%PDF-1.7\n...", true)),
               "bank.stopped@");
    EXPECT_EQ (where (bank ().check_statement ("none", march, {})),
               "bank-account.not-found@");
    EXPECT_TRUE (bank ().statements ({})->items.empty ());
    EXPECT_TRUE (inbox ().empty ());
}

TEST_P (BankTest, a_known_format_is_read_with_it)
{
    std::ifstream in {std::string {GCSE_DATA_SOURCE_DIR} + "/bank/formats.json"};
    std::stringstream content;
    content << in.rdbuf ();
    auto formats {bank::formats_from_json (content.str ())};
    ASSERT_TRUE (formats.has_value ()) << formats.error ();
    bank ().set_formats (*formats);
    auto to {*account ("Företagskonto")};
    auto check {bank ().check_statement (
        to.id,
        "Bokföringsdag;Belopp;Avsändare;Mottagare;Namn;Rubrik;Saldo;Valuta\n"
        "2026-01-15;-1 250,00;1234567;;Hyresvärden AB;Hyra januari;8 750,00;SEK\n"
        "2026-01-02;10 000,00;;1234567;Kunden AB;Faktura 1001;10 000,00;SEK\n", {})};
    ASSERT_TRUE (check.has_value ()) << where (check);
    EXPECT_EQ (check->format, "nordea-csv");
    EXPECT_EQ (check->bank, "Nordea");
    EXPECT_EQ (codes (*check), "remark:bank.format-untried=nordea-csv");
    ASSERT_EQ (check->first_lines.size (), 2u);
    EXPECT_EQ (check->first_lines[1].counterparty, "Hyresvärden AB");
    EXPECT_EQ (check->currency, "SEK");
}

TEST_P (BankTest, many_lines_are_kept_in_parts)
{
    auto to {*account ("Företagskonto")};
    std::string big {"Datum;Text;Belopp;Referens\n"};
    for (int i {0}; i < 1203; ++i)
        big += "2026-0" + std::to_string (1 + i / 400) + "-" +
            (i % 28 < 9 ? "0" : "") + std::to_string (1 + i % 28) + ";Rad " +
            std::to_string (i) + ";" + std::to_string (i + 1) + ",00;R" +
            std::to_string (i) + "\n";
    auto made {read_in (to.id, "stor.csv", big)};
    ASSERT_TRUE (made.has_value ()) << where (made);
    EXPECT_EQ (made->lines, 1203);
    for (int again {0}; again < 2; ++again)
    {
        EXPECT_EQ (bank ().account (to.id)->lines, 1203);
        /* The first and the last of each part, and one in between. */
        for (int number : {1, 2, 500, 501, 1000, 1001, 1203})
        {
            auto line {bank ().line (made->id + "-" + std::to_string (number))};
            ASSERT_TRUE (line.has_value ()) << number;
            EXPECT_EQ (line->number, number);
            EXPECT_EQ (line->text.substr (0, 4), "Rad ");
        }
        EXPECT_EQ (where (bank ().line (made->id + "-1204")), "bank-line.not-found@");
        std::set<std::string> texts;
        std::string after, last_date;
        do
        {
            auto page {*bank ().lines ({.limit = 250, .after = after})};
            for (const auto& line : page.items)
            {
                texts.insert (line.text);
                EXPECT_LE (last_date, line.date);
                last_date = line.date;
            }
            after = page.next;
        }
        while (!after.empty ());
        EXPECT_EQ (texts.size (), 1203u);
        EXPECT_TRUE (bank ().check_statement (to.id, big, {})->stopped);
        open_with_documents ();
    }
    /* Each part is a record of its own in the history. */
    int parts {0};
    for (std::string after;;)
    {
        auto page {*m_company->history (200, after)};
        for (const auto& event : page.items)
            parts += event.type == "record";
        if (page.next.empty ())
            break;
        after = page.next;
    }
    EXPECT_EQ (parts, 4);
    expect_sound ();
}

INSTANTIATE_TEST_SUITE_P (Storage, BankTest, ::testing::ValuesIn (storages ()));
