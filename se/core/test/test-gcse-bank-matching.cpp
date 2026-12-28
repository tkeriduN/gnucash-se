// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-bank-matching.cpp
 *  @brief What is done with the lines of bank statements: what each could
 *  be in the books, holding it against a voucher, entering it, striking it
 *  out and taking that back, and the bank's balance against that of the
 *  books. Through gcse::Company alone.
 *
 *  There is a test for each thing that the program that this was modelled
 *  on does not do: several invoices in one payment, a voucher on another day
 *  than the line, two payments that are alike on one day, an amount that is
 *  not the same from time to time, and a text that is the line's and not
 *  that of the voucher before.
 */

#include "invoicing-fixture.hpp"

#include <bank.hpp>

#include <gnc-se-records.hpp>

#include <gnc-session.h>
#include <qofsession.h>

#include <algorithm>
#include <random>
#include <set>

using namespace std::string_literals;

namespace
{

/* A line as a bank writes it: the amount in hundredths. */
struct Row
{
    std::string date;
    std::string text;
    std::string who;
    std::string reference;
    int64_t amount;
};

std::string
kronor (int64_t amount)
{
    auto size {amount < 0 ? -amount : amount};
    auto cents {std::to_string (size % 100)};
    return (amount < 0 ? "-"s : ""s) + std::to_string (size / 100) + "," +
        (cents.size () < 2 ? "0" : "") + cents;
}

std::string
money_of (int64_t amount)
{
    auto text {kronor (amount)};
    text[text.find (',')] = '.';
    return text;
}

} // namespace

class MatchingTest : public InvoiceTest
{
protected:
    void SetUp () override
    {
        ASSERT_NO_FATAL_FAILURE (InvoiceTest::SetUp ());
        add_account ("1920", "Sparkonto", "bank");
        add_account ("2440", "Leverantörsskulder", "payable");
        add_account ("2641", "Ingående moms", "asset");
        add_account ("6570", "Bankavgifter", "expense");
        add_account ("8422", "Dröjsmålsränta", "expense");
        auto made {bank ().create_account (
            {"Företagskonto", m_accounts["1930"], "Banken", "", false})};
        ASSERT_TRUE (made.has_value ()) << where (made);
        m_to = made->id;
    }

    Bank& bank () { return m_company->bank (); }

    /* A statement of the rows, which begins with @a opening at the bank,
     * read in as it was looked at. */
    std::string read_in (const std::vector<Row>& rows, int64_t opening = 50000'00,
                         const std::string& to = "")
    {
        std::string bytes {"Datum;Text;Motpart;Referens;Belopp;Saldo\n"};
        auto balance {opening};
        for (const auto& row : rows)
        {
            balance += row.amount;
            bytes += row.date + ";" + row.text + ";" + row.who + ";" +
                row.reference + ";" + kronor (row.amount) + ";" +
                kronor (balance) + "\n";
        }
        const auto& account {to.empty () ? m_to : to};
        auto check {bank ().check_statement (account, bytes, {})};
        EXPECT_TRUE (check.has_value ()) << where (check);
        if (!check)
            return "";
        EXPECT_FALSE (check->stopped);
        auto stored {m_company->document_files ()->store (bytes)};
        EXPECT_TRUE (stored.has_value ());
        auto made {bank ().import_statement (
            account, {"utdrag-" + std::to_string (++m_files) + ".csv", "", *stored, ""},
            {}, check->etag, true)};
        EXPECT_TRUE (made.has_value ()) << where (made);
        return made ? made->id : "";
    }

    BankLine line (const std::string& statement, int number)
    {
        auto found {bank ().line (statement + "-" + std::to_string (number))};
        EXPECT_TRUE (found.has_value ()) << where (found);
        return found ? *found : BankLine {};
    }

    /* "voucher! history": what a line could be, and which are certain. */
    static std::string kinds (const BankLine& line)
    {
        std::string all;
        for (const auto& one : line.suggestions)
            all += (all.empty () ? "" : " ") + one.kind + (one.certain ? "!" : "");
        return all;
    }

    Result<BankMatch> accept (const BankLine& line, size_t which = 0)
    {
        if (which >= line.suggestions.size ())
            return std::unexpected (Error {"test.no-suggestion", "", ""});
        return bank ().create_match (line.suggestions[which].match);
    }

    NewBankMatch held (const std::string& line, const std::string& voucher,
                       const std::string& amount = "")
    {
        NewBankMatch wanted;
        wanted.how = "voucher";
        wanted.lines = {{line, amount}};
        wanted.voucher = voucher;
        return wanted;
    }

    NewBankMatch struck (const std::string& line, const std::string& reason)
    {
        NewBankMatch wanted;
        wanted.how = "struck";
        wanted.lines = {{line, ""}};
        wanted.reason = reason;
        return wanted;
    }

    /* A voucher for a line: the bank account and one more, or two more
     * with @a vat of it on 2641. */
    NewBankMatch entered (const std::string& line, int64_t amount,
                          const std::string& text, const std::string& other,
                          int64_t vat = 0)
    {
        NewBankMatch wanted;
        wanted.how = "entered";
        wanted.lines = {{line, ""}};
        NewVoucher entry;
        entry.text = text;
        entry.lines.push_back ({m_accounts["1930"], money_of (amount), "", "", "",
                                ""});
        entry.lines.push_back ({m_accounts[other], money_of (-amount - vat), "",
                                "", "", ""});
        if (vat != 0)
            entry.lines.push_back ({m_accounts["2641"], money_of (vat), "", "",
                                    "", ""});
        wanted.entry = std::move (entry);
        return wanted;
    }

    /* "1930 -250.00, 2641 50.00, 5010 200.00" */
    static std::string posting (const std::vector<VoucherLine>& lines,
                                const std::map<std::string, std::string>& numbers)
    {
        std::map<std::string, std::string> by_number;
        for (const auto& one : lines)
        {
            auto number {one.account_number};
            if (number.empty ())
                for (const auto& [name, id] : numbers)
                    if (id == one.account)
                        number = name;
            by_number[number] = one.amount;
        }
        std::string all;
        for (const auto& [number, amount] : by_number)
            all += (all.empty () ? "" : ", ") + number + " " + amount;
        return all;
    }

    std::string posting (const std::string& voucher)
    {
        auto found {m_company->voucher (voucher)};
        return found ? posting (found->lines, m_accounts) : code (found);
    }

    /* What nothing explains of the difference between the books and the
     * bank on a day: "0.00" as long as everything is listed. */
    std::string unexplained (const std::string& date = "",
                             const std::string& account = "")
    {
        auto told {bank ().reconciliation (account.empty () ? m_to : account, date)};
        return told ? told->unexplained : where (told);
    }

    void expect_sound ()
    {
        auto issues {m_company->verify ()};
        ASSERT_TRUE (issues.has_value ());
        for (const auto& issue : *issues)
            ADD_FAILURE () << issue.code;
    }

    std::string m_to;
    int m_files {0};
};

/* --- A voucher that is there ------------------------------------------- */

TEST_P (MatchingTest, a_line_is_held_against_a_voucher_on_another_day)
{
    auto rent {*enter ("2026-03-04", "Hyra för mars", "8000.00", "5010", "1930")};
    /* The same amount, but too long after. */
    ASSERT_TRUE (enter ("2026-03-20", "Hyra", "8000.00", "5010", "1930"));
    auto read {read_in ({{"2026-03-02", "Hyra mars", "", "", -8000'00},
                         {"2026-03-05", "Kortköp Biltema", "", "", -99'00}})};
    EXPECT_EQ (bank ().account (m_to)->todo, 2);

    auto first {line (read, 1)};
    EXPECT_EQ (first.state, "todo");
    EXPECT_EQ (first.left, "-8000.00");
    EXPECT_TRUE (first.matches.empty ());
    ASSERT_EQ (kinds (first), "voucher!");
    const auto& suggested {first.suggestions[0]};
    EXPECT_EQ (suggested.match.how, "voucher");
    EXPECT_EQ (suggested.match.voucher, rent.id);
    ASSERT_EQ (suggested.match.lines.size (), 1u);
    EXPECT_EQ (suggested.match.lines[0].line, first.id);
    EXPECT_EQ (suggested.voucher_date, "2026-03-04");
    EXPECT_EQ (suggested.voucher_text, "Hyra för mars");
    EXPECT_EQ (kinds (line (read, 2)), "");

    /* The list says it when it is asked to. */
    auto listed {*bank ().lines ({.bank_account = m_to, .suggestions = true})};
    ASSERT_EQ (listed.items.size (), 2u);
    EXPECT_EQ (kinds (listed.items[0]), "voucher!");
    EXPECT_EQ (listed.items[0].left, "-8000.00");
    EXPECT_TRUE (bank ().lines ({.bank_account = m_to})->items[0].suggestions.empty ());

    auto made {accept (first)};
    ASSERT_TRUE (made.has_value ()) << where (made);
    EXPECT_EQ (made->how, "voucher");
    ASSERT_EQ (made->lines.size (), 1u);
    EXPECT_EQ (made->lines[0], (MatchedLine {first.id, "-8000.00"}));
    EXPECT_EQ (made->voucher, rent.id);
    EXPECT_EQ (made->voucher_date, "2026-03-04");
    EXPECT_EQ (made->voucher_text, "Hyra för mars");
    EXPECT_EQ (made->made_by, "anna");
    EXPECT_FALSE (made->etag.empty ());
    EXPECT_EQ (bank ().match (made->id)->etag, made->etag);

    for (int again {0}; again < 2; ++again)
    {
        auto after {line (read, 1)};
        EXPECT_EQ (after.state, "done");
        EXPECT_EQ (after.left, "");
        EXPECT_TRUE (after.suggestions.empty ());
        ASSERT_EQ (after.matches.size (), 1u);
        EXPECT_EQ (after.matches[0].id, made->id);
        EXPECT_EQ (after.matches[0].how, "voucher");
        EXPECT_EQ (after.matches[0].amount, "-8000.00");
        EXPECT_EQ (after.matches[0].voucher, rent.id);
        EXPECT_EQ (bank ().account (m_to)->todo, 1);
        EXPECT_EQ (m_company->voucher (rent.id)->bank_lines,
                   std::vector<std::string> {first.id});
        EXPECT_EQ (bank ().lines ({.state = "done"})->items.size (), 1u);
        EXPECT_EQ (bank ().lines ({.state = "todo"})->items.size (), 1u);
        open_again ();
    }

    /* Nothing is left of the line, and the voucher has its line. */
    EXPECT_EQ (where (bank ().create_match (suggested.match)),
               "bank.line-done@lines[0].line");
    ASSERT_TRUE (enter ("2026-03-05", "Biltema", "99.00", "5010", "1930"));
    auto second {line (read, 2)};
    auto wrong {held (second.id, rent.id)};
    EXPECT_EQ (where (bank ().create_match (wrong)), "bank.voucher-matched@voucher");

    /* The voucher stays, and puts what it did on the bank account. */
    auto voucher {*m_company->voucher (rent.id)};
    EXPECT_EQ (code (m_company->delete_voucher (rent.id, voucher.etag)),
               "voucher.matched");
    NewVoucher changed {"2026-03-04", "Hyra", "",
                        {{m_accounts["5010"], "7000.00", "", "", "", ""},
                         {m_accounts["1930"], "-7000.00", "", "", "", ""}}};
    EXPECT_EQ (code (m_company->update_voucher (rent.id, changed, voucher.etag)),
               "voucher.matched");
    changed.lines = {{m_accounts["5010"], "6000.00", "", "", "", ""},
                     {m_accounts["6570"], "2000.00", "", "", "", ""},
                     {m_accounts["1930"], "-8000.00", "", "", "", ""}};
    auto other {m_company->update_voucher (rent.id, changed, voucher.etag)};
    ASSERT_TRUE (other.has_value ()) << code (other);
    EXPECT_EQ (other->bank_lines, std::vector<std::string> {first.id});

    /* Taking it back leaves the voucher, and the line is to do again. */
    EXPECT_EQ (where (bank ().delete_match (made->id, "x")), "conflict@");
    EXPECT_EQ (where (bank ().delete_match ("none", made->etag)),
               "bank-match.not-found@");
    ASSERT_TRUE (bank ().delete_match (made->id, made->etag));
    EXPECT_EQ (where (bank ().match (made->id)), "bank-match.not-found@");
    auto again {line (read, 1)};
    EXPECT_EQ (again.state, "todo");
    EXPECT_EQ (again.left, "-8000.00");
    EXPECT_EQ (kinds (again), "voucher!");
    EXPECT_TRUE (m_company->voucher (rent.id)->bank_lines.empty ());
    EXPECT_TRUE (m_company->delete_voucher (
        rent.id, m_company->voucher (rent.id)->etag));
    EXPECT_EQ (kinds (line (read, 1)), "");
    expect_sound ();
}

TEST_P (MatchingTest, two_payments_that_are_alike_get_a_voucher_each)
{
    auto one {*enter ("2026-03-05", "Biltema", "99.00", "5010", "1930")};
    auto two {*enter ("2026-03-06", "Biltema igen", "99.00", "5010", "1930")};
    auto read {read_in ({{"2026-03-05", "Kortköp Biltema", "", "", -99'00},
                         {"2026-03-05", "Kortköp Biltema", "", "", -99'00}})};
    auto first {line (read, 1)}, second {line (read, 2)};
    ASSERT_EQ (kinds (first), "voucher! voucher");
    ASSERT_EQ (kinds (second), "voucher! voucher");
    EXPECT_EQ (first.suggestions[0].match.voucher, one.id);
    EXPECT_EQ (second.suggestions[0].match.voucher, two.id);
    ASSERT_TRUE (accept (first));
    second = line (read, 2);
    ASSERT_EQ (kinds (second), "voucher!");
    EXPECT_EQ (second.suggestions[0].match.voucher, two.id);
    ASSERT_TRUE (accept (second));
    EXPECT_EQ (bank ().account (m_to)->todo, 0);
    EXPECT_EQ (unexplained (), "0.00");

    /* One voucher for two lines is not certain for either. */
    ASSERT_TRUE (enter ("2026-03-10", "Biltema", "45.00", "5010", "1930"));
    auto more {read_in ({{"2026-03-10", "Kortköp Biltema", "", "", -45'00},
                         {"2026-03-11", "Kortköp Biltema", "", "", -45'00}},
                        49802'00)};
    EXPECT_EQ (kinds (line (more, 1)), "voucher");
    /* The second is shown it, and how lines like it were entered. */
    EXPECT_EQ (kinds (line (more, 2)), "voucher history");
    expect_sound ();
}

TEST_P (MatchingTest, a_part_of_a_line_can_be_one_voucher_and_the_rest_another)
{
    auto rent {*enter ("2026-03-02", "Hyra", "7000.00", "5010", "1930")};
    auto read {read_in ({{"2026-03-02", "Hyra och el", "", "", -8000'00}})};
    auto id {line (read, 1).id};
    /* Nothing is suggested: no voucher is of the amount. */
    EXPECT_EQ (kinds (line (read, 1)), "");
    EXPECT_EQ (where (bank ().create_match (held (id, rent.id))),
               "bank.amount-differs@voucher");
    EXPECT_EQ (where (bank ().create_match (held (id, rent.id, "-9000.00"))),
               "bank.amount-too-large@lines[0].amount");
    EXPECT_EQ (where (bank ().create_match (held (id, rent.id, "7000.00"))),
               "bank.amount-too-large@lines[0].amount");
    EXPECT_EQ (where (bank ().create_match (held (id, rent.id, "0.00"))),
               "bank.amount-too-large@lines[0].amount");
    EXPECT_EQ (where (bank ().create_match (held (id, rent.id, "-6000.00"))),
               "bank.amount-differs@voucher");

    auto part {bank ().create_match (held (id, rent.id, "-7000.00"))};
    ASSERT_TRUE (part.has_value ()) << where (part);
    auto now {line (read, 1)};
    EXPECT_EQ (now.state, "todo");
    EXPECT_EQ (now.left, "-1000.00");
    ASSERT_EQ (now.matches.size (), 1u);
    EXPECT_EQ (now.matches[0].amount, "-7000.00");
    EXPECT_EQ (bank ().account (m_to)->todo, 1);
    EXPECT_EQ (bank ().lines ({.state = "todo"})->items.size (), 1u);
    EXPECT_EQ (unexplained (), "0.00");

    /* The rest is entered: the voucher gets the day of the line. */
    auto wanted {entered (id, -1000'00, "El", "5010")};
    auto rest {bank ().create_match (wanted)};
    ASSERT_TRUE (rest.has_value ()) << where (rest);
    EXPECT_EQ (rest->how, "entered");
    EXPECT_EQ (rest->lines[0].amount, "-1000.00");
    EXPECT_EQ (rest->voucher_date, "2026-03-02");
    EXPECT_EQ (rest->voucher_text, "El");
    EXPECT_EQ (posting (rest->voucher), "1930 -1000.00, 5010 1000.00");
    now = line (read, 1);
    EXPECT_EQ (now.state, "done");
    EXPECT_EQ (now.left, "");
    EXPECT_EQ (now.matches.size (), 2u);
    EXPECT_EQ (bank ().account (m_to)->todo, 0);
    EXPECT_EQ (unexplained (), "0.00");

    /* Taking the entering back leaves the voucher that was entered. */
    ASSERT_TRUE (bank ().delete_match (rest->id, rest->etag));
    EXPECT_EQ (posting (rest->voucher), "1930 -1000.00, 5010 1000.00");
    now = line (read, 1);
    EXPECT_EQ (now.left, "-1000.00");
    ASSERT_EQ (kinds (now), "voucher!");
    EXPECT_EQ (now.suggestions[0].match.voucher, rest->voucher);
    EXPECT_EQ (unexplained (), "0.00");
    expect_sound ();
}

TEST_P (MatchingTest, what_cannot_be_done_with_a_line_is_refused)
{
    auto rent {*enter ("2026-03-02", "Hyra", "8000.00", "5010", "1930")};
    auto read {read_in ({{"2026-03-02", "Hyra mars", "", "", -8000'00},
                         {"2026-03-03", "Bankavgift", "", "", -25'00}})};
    auto id {line (read, 1).id};
    auto wanted {held (id, rent.id)};

    wanted.how = "kept";
    EXPECT_EQ (where (bank ().create_match (wanted)), "request.invalid@how");
    wanted = held (id, "");
    EXPECT_EQ (where (bank ().create_match (wanted)), "request.invalid@voucher");
    wanted = held (id, rent.id);
    wanted.reason = "Ingen";
    EXPECT_EQ (where (bank ().create_match (wanted)), "request.invalid@reason");
    wanted = held (id, rent.id);
    wanted.entry = NewVoucher {};
    EXPECT_EQ (where (bank ().create_match (wanted)), "request.invalid@entry");
    wanted = held (id, rent.id);
    wanted.settles = BankPayment {};
    EXPECT_EQ (where (bank ().create_match (wanted)), "request.invalid@settles");
    wanted = held (id, rent.id);
    wanted.lines.clear ();
    EXPECT_EQ (where (bank ().create_match (wanted)), "request.invalid@lines");
    wanted.lines = {{id, ""}, {id, ""}};
    EXPECT_EQ (where (bank ().create_match (wanted)),
               "request.invalid@lines[1].line");
    wanted.lines = {{read + "-99", ""}};
    EXPECT_EQ (where (bank ().create_match (wanted)),
               "bank-line.not-found@lines[0].line");
    EXPECT_EQ (where (bank ().create_match (held (id, "none"))),
               "voucher.not-found@voucher");

    /* A voucher that is entered has to be one, and of the lines. */
    wanted = entered (id, -8000'00, "Hyra", "5010");
    wanted.entry->lines[1].amount = "7000.00";
    auto unbalanced {bank ().create_match (wanted)};
    ASSERT_FALSE (unbalanced.has_value ());
    EXPECT_EQ (unbalanced.error ().field.substr (0, 5), "entry");
    wanted = entered (id, -7000'00, "Hyra", "5010");
    EXPECT_EQ (where (bank ().create_match (wanted)), "bank.amount-differs@entry");
    wanted = entered (id, -8000'00, "Hyra", "5010");
    wanted.entry.reset ();
    EXPECT_EQ (where (bank ().create_match (wanted)), "request.invalid@entry");

    /* Nothing was done. */
    EXPECT_EQ (bank ().account (m_to)->todo, 2);
    EXPECT_TRUE (m_company->voucher (rent.id)->bank_lines.empty ());
    expect_sound ();
}

TEST_P (MatchingTest, a_line_is_struck_out_with_a_reason)
{
    auto read {read_in ({{"2026-03-02", "Felaktig dragning", "", "", -500'00},
                         {"2026-03-03", "Återföring", "", "", 500'00}})};
    auto first {line (read, 1)}, second {line (read, 2)};
    EXPECT_EQ (where (bank ().create_match (struck (first.id, ""))),
               "bank.reason-missing@reason");
    EXPECT_EQ (where (bank ().create_match (struck (first.id, " \n "))),
               "bank.reason-missing@reason");
    auto both {struck (first.id, "Bankens fel")};
    both.lines.push_back ({second.id, ""});
    EXPECT_EQ (where (bank ().create_match (both)), "request.invalid@lines");
    auto part {struck (first.id, "Bankens fel")};
    part.lines[0].amount = "-100.00";
    EXPECT_EQ (where (bank ().create_match (part)),
               "bank.amount-too-large@lines[0].amount");

    auto made {bank ().create_match (struck (first.id, " Bankens fel,\nåterfört dagen efter "))};
    ASSERT_TRUE (made.has_value ()) << where (made);
    EXPECT_EQ (made->how, "struck");
    EXPECT_EQ (made->reason, "Bankens fel, återfört dagen efter");
    EXPECT_TRUE (made->voucher.empty ());
    auto now {line (read, 1)};
    EXPECT_EQ (now.state, "struck");
    EXPECT_EQ (now.left, "");
    ASSERT_EQ (now.matches.size (), 1u);
    EXPECT_EQ (now.matches[0].reason, "Bankens fel, återfört dagen efter");
    EXPECT_TRUE (now.suggestions.empty ());
    EXPECT_EQ (bank ().account (m_to)->todo, 1);
    EXPECT_EQ (bank ().lines ({.state = "struck"})->items.size (), 1u);
    EXPECT_EQ (where (bank ().create_match (struck (first.id, "En gång till"))),
               "bank.line-done@lines[0].line");
    /* What was struck out is still at the bank and not in the books. */
    auto told {*bank ().reconciliation (m_to, "2026-03-02")};
    ASSERT_EQ (told.bank_only.size (), 1u);
    EXPECT_EQ (told.bank_only[0].state, "struck");
    EXPECT_EQ (told.unexplained, "0.00");

    int events {0};
    for (const auto& event : m_company->history ()->items)
        events += event.text.find ("Bankens fel") != std::string::npos;
    EXPECT_EQ (events, 1);

    ASSERT_TRUE (bank ().delete_match (made->id, made->etag));
    EXPECT_EQ (line (read, 1).state, "todo");
    EXPECT_EQ (bank ().account (m_to)->todo, 2);
    expect_sound ();
}

/* --- As lines like it were entered before ------------------------------ */

TEST_P (MatchingTest, a_line_is_suggested_as_lines_like_it_were_entered)
{
    auto read {read_in ({{"2026-03-05", "Kortköp 260305 Biltema", "", "", -100'00},
                         {"2026-03-09", "Kortköp 260309 Biltema", "", "", -250'00},
                         {"2026-03-10", "Kortköp 260310 Biltema", "", "", -80'00},
                         {"2026-03-11", "Kortköp 260311 Biltema", "", "", -40'10},
                         {"2026-03-12", "Kortköp 260312 ICA", "", "", -55'00},
                         {"2026-03-13", "Återköp 260313 Biltema", "", "", 100'00}})};
    auto first {line (read, 1)};
    EXPECT_EQ (kinds (first), "");
    auto made {bank ().create_match (
        entered (first.id, -100'00, "Verktyg till verkstaden", "5010", 20'00))};
    ASSERT_TRUE (made.has_value ()) << where (made);
    EXPECT_EQ (posting (made->voucher), "1930 -100.00, 2641 20.00, 5010 80.00");

    /* The same accounts with the same shares of another amount, and the
     * text of this line: not that of the voucher before. */
    auto second {line (read, 2)};
    ASSERT_EQ (kinds (second), "history");
    const auto& suggested {second.suggestions[0]};
    EXPECT_EQ (suggested.times, 1);
    EXPECT_EQ (suggested.of, 1);
    EXPECT_EQ (suggested.match.how, "entered");
    ASSERT_TRUE (suggested.match.entry.has_value ());
    EXPECT_EQ (suggested.match.entry->text, "Kortköp 260309 Biltema");
    EXPECT_EQ (suggested.match.entry->date, "2026-03-09");
    EXPECT_EQ (posting (suggested.match.entry->lines, m_accounts),
               "1930 -250.00, 2641 50.00, 5010 200.00");
    auto again {accept (second)};
    ASSERT_TRUE (again.has_value ()) << where (again);
    EXPECT_EQ (again->voucher_date, "2026-03-09");
    EXPECT_EQ (again->voucher_text, "Kortköp 260309 Biltema");
    EXPECT_EQ (posting (again->voucher), "1930 -250.00, 2641 50.00, 5010 200.00");

    /* It is certain when lines like it were entered so often enough, and
     * in no other way. */
    EXPECT_EQ (kinds (line (read, 3)), "history");
    bank ().set_matching ({5, 20, 2});
    auto third {line (read, 3)};
    ASSERT_EQ (kinds (third), "history!");
    EXPECT_EQ (third.suggestions[0].times, 2);
    EXPECT_EQ (third.suggestions[0].of, 2);
    /* This one is entered in another way. */
    ASSERT_TRUE (bank ().create_match (entered (third.id, -80'00, "Fika", "6570")));
    auto fourth {line (read, 4)};
    ASSERT_EQ (kinds (fourth), "history");
    EXPECT_EQ (fourth.suggestions[0].times, 2);
    EXPECT_EQ (fourth.suggestions[0].of, 3);
    /* What rounding leaves is on the largest line. */
    EXPECT_EQ (posting (fourth.suggestions[0].match.entry->lines, m_accounts),
               "1930 -40.10, 2641 8.02, 5010 32.08");

    /* Another text is another thing, and so is money the other way. */
    EXPECT_EQ (kinds (line (read, 5)), "");
    EXPECT_EQ (kinds (line (read, 6)), "");

    /* A line that was held against a voucher counts as well. */
    auto coffee {*enter ("2026-03-12", "Mat", "55.00", "6570", "1930")};
    ASSERT_TRUE (accept (line (read, 5)));
    auto more {read_in ({{"2026-03-19", "Kortköp 260319 ICA", "", "", -70'00}},
                        49574'90)};
    auto next {line (more, 1)};
    ASSERT_EQ (kinds (next), "history");
    EXPECT_EQ (posting (next.suggestions[0].match.entry->lines, m_accounts),
               "1930 -70.00, 6570 70.00");

    /* And it is the same after the books are opened again. */
    open_again ();
    EXPECT_EQ (kinds (line (read, 4)), "history");
    EXPECT_EQ (unexplained (), "0.00");
    expect_sound ();
}

/* --- Invoices ---------------------------------------------------------- */

TEST_P (MatchingTest, a_payment_of_an_invoice_is_entered_from_its_line)
{
    auto invoice {*issued (content ())};
    ASSERT_EQ (invoice.open, "1355.99");
    ASSERT_FALSE (invoice.reference.empty ());
    auto read {read_in ({{"2026-03-02", "Bankgiroinsättning", "", invoice.reference,
                          1355'99}})};
    auto paid {line (read, 1)};
    ASSERT_EQ (kinds (paid), "invoice!");
    const auto& suggested {paid.suggestions[0]};
    EXPECT_EQ (suggested.match.how, "payment");
    ASSERT_EQ (suggested.invoices.size (), 1u);
    EXPECT_EQ (suggested.invoices[0].id, invoice.id);
    EXPECT_EQ (suggested.invoices[0].number, invoice.number);
    EXPECT_EQ (suggested.invoices[0].name, "Kund AB");
    EXPECT_EQ (suggested.invoices[0].open, "1355.99");
    EXPECT_FALSE (suggested.invoices[0].supplier);
    EXPECT_EQ (suggested.by, (std::vector<std::string> {"reference", "amount"}));

    auto made {accept (paid)};
    ASSERT_TRUE (made.has_value ()) << where (made);
    EXPECT_EQ (made->how, "payment");
    ASSERT_FALSE (made->payment.empty ());
    ASSERT_FALSE (made->voucher.empty ());
    EXPECT_EQ (made->voucher_date, "2026-03-02");
    auto payment {*invoicing ().payment (made->payment)};
    EXPECT_EQ (payment.date, "2026-03-02");
    EXPECT_EQ (payment.account, m_accounts["1930"]);
    EXPECT_EQ (payment.amount, "1355.99");
    EXPECT_EQ (payment.voucher, made->voucher);
    EXPECT_EQ (invoicing ().invoice (invoice.id)->open, "0.00");
    EXPECT_EQ (m_company->voucher (made->voucher)->bank_lines,
               std::vector<std::string> {paid.id});
    auto now {line (read, 1)};
    EXPECT_EQ (now.state, "done");
    ASSERT_EQ (now.matches.size (), 1u);
    EXPECT_EQ (now.matches[0].payment, made->payment);
    EXPECT_EQ (unexplained (), "0.00");

    /* The payment stays while the line is held against it. */
    EXPECT_EQ (where (invoicing ().undo_payment (made->payment, {}, payment.etag)),
               "voucher.matched@");
    /* Taking the line back leaves the payment, which is then a voucher
     * like any other. */
    ASSERT_TRUE (bank ().delete_match (made->id, made->etag));
    EXPECT_EQ (invoicing ().invoice (invoice.id)->open, "0.00");
    now = line (read, 1);
    ASSERT_EQ (kinds (now), "voucher!");
    EXPECT_EQ (now.suggestions[0].match.voucher, made->voucher);
    auto held_again {accept (now)};
    ASSERT_TRUE (held_again.has_value ()) << where (held_again);
    EXPECT_EQ (held_again->how, "voucher");
    open_again ();
    EXPECT_EQ (line (read, 1).state, "done");
    EXPECT_EQ (unexplained (), "0.00");
    expect_sound ();
}

TEST_P (MatchingTest, several_invoices_are_paid_with_one_line)
{
    auto one {*issued (content ())};
    auto two {*issued (content ())};
    auto three {*issued (content ())};
    auto read {read_in ({{"2026-03-02",
                          "Kund AB " + one.number + " " + three.number, "", "",
                          2711'98},
                         /* A hundredth too little, by its reference. */
                         {"2026-03-03", "Insättning", "", two.reference, 1355'98}})};
    auto both {line (read, 1)};
    ASSERT_FALSE (both.suggestions.empty ());
    const auto& suggested {both.suggestions[0]};
    EXPECT_EQ (suggested.kind, "invoice");
    ASSERT_EQ (suggested.invoices.size (), 2u);
    EXPECT_EQ ((std::set<std::string> {suggested.invoices[0].id,
                                       suggested.invoices[1].id}),
               (std::set<std::string> {one.id, three.id}));
    EXPECT_NE (std::ranges::find (suggested.by, "number"), suggested.by.end ());
    EXPECT_NE (std::ranges::find (suggested.by, "amount"), suggested.by.end ());
    auto made {accept (both)};
    ASSERT_TRUE (made.has_value ()) << where (made);
    EXPECT_EQ (invoicing ().invoice (one.id)->open, "0.00");
    EXPECT_EQ (invoicing ().invoice (three.id)->open, "0.00");
    EXPECT_EQ (invoicing ().invoice (two.id)->open, "1355.99");
    EXPECT_EQ (invoicing ().payment (made->payment)->parts.size (), 2u);

    auto rounded {line (read, 2)};
    ASSERT_EQ (kinds (rounded), "invoice!");
    EXPECT_FALSE (rounded.suggestions[0].rounding.empty ());
    auto rest {accept (rounded)};
    ASSERT_TRUE (rest.has_value ()) << where (rest);
    EXPECT_EQ (invoicing ().invoice (two.id)->open, "0.00");
    EXPECT_EQ (invoicing ().payment (rest->payment)->amount, "1355.98");
    EXPECT_EQ (bank ().account (m_to)->todo, 0);
    EXPECT_EQ (unexplained (), "0.00");
    expect_sound ();
}

TEST_P (MatchingTest, a_payment_has_to_be_of_the_line)
{
    auto invoice {*issued (content ())};
    auto read {read_in ({{"2026-03-02", "Insättning", "", "", 1000'00},
                         {"2026-03-03", "Insättning", "", "", 355'99}})};
    auto first {line (read, 1)};
    /* Nothing says what it is for. */
    EXPECT_EQ (kinds (first), "");
    NewBankMatch wanted;
    wanted.how = "payment";
    wanted.lines = {{first.id, ""}};
    wanted.settles = BankPayment {};
    wanted.settles->parts = {{"none", ""}};
    auto unknown {bank ().create_match (wanted)};
    ASSERT_FALSE (unknown.has_value ());
    EXPECT_EQ (unknown.error ().field.substr (0, 7), "settles");
    /* A part of the invoice is paid with each line. */
    wanted.settles->parts = {{invoice.id, ""}};
    auto part {bank ().create_match (wanted)};
    ASSERT_TRUE (part.has_value ()) << where (part);
    EXPECT_EQ (invoicing ().invoice (invoice.id)->open, "355.99");
    wanted.lines = {{line (read, 2).id, ""}};
    auto rest {bank ().create_match (wanted)};
    ASSERT_TRUE (rest.has_value ()) << where (rest);
    EXPECT_EQ (invoicing ().invoice (invoice.id)->open, "0.00");
    EXPECT_EQ (unexplained (), "0.00");
    expect_sound ();
}

TEST_P (MatchingTest, a_supplier_is_paid_from_its_line)
{
    PartyContent content;
    content.name = "Leverantören AB";
    content.pay_to.bankgiro = "991-2346";
    auto supplier {*invoicing ().create_party (PartyKind::Supplier, content)};
    NewBill wanted;
    wanted.supplier = supplier.id;
    wanted.number = "A-17";
    wanted.date = "2026-02-10";
    wanted.total = "1250";
    wanted.lines = {{.account = m_accounts["5010"], .text = "Hyra", .vat = "25"}};
    auto bill {invoicing ().create_bill (wanted)};
    ASSERT_TRUE (bill.has_value ()) << where (bill);
    wanted.number = "A-18";
    wanted.total = "400";
    auto other {invoicing ().create_bill (wanted)};
    ASSERT_TRUE (other.has_value ()) << where (other);

    auto read {read_in ({{"2026-03-02", "Bg-betalning", "LEVERANTÖREN", "", -1250'00},
                         {"2026-03-03", "Bg-betalning A-18", "", "", -400'00}})};
    auto first {line (read, 1)};
    /* The name and the amount: someone has to look at it. */
    ASSERT_EQ (kinds (first), "supplier-invoice");
    ASSERT_EQ (first.suggestions[0].invoices.size (), 1u);
    EXPECT_EQ (first.suggestions[0].invoices[0].id, bill->id);
    EXPECT_TRUE (first.suggestions[0].invoices[0].supplier);
    EXPECT_EQ (first.suggestions[0].by, (std::vector<std::string> {"name", "amount"}));
    auto made {accept (first)};
    ASSERT_TRUE (made.has_value ()) << where (made);
    EXPECT_EQ (invoicing ().bill (bill->id)->open, "0.00");
    auto payment {*invoicing ().payment (made->payment)};
    EXPECT_TRUE (payment.supplier);
    EXPECT_EQ (payment.amount, "1250.00");
    EXPECT_EQ (posting (made->voucher), "1930 -1250.00, 2440 1250.00");

    /* Its own number for the invoice and the amount. */
    auto second {line (read, 2)};
    ASSERT_EQ (kinds (second), "supplier-invoice!");
    ASSERT_TRUE (accept (second));
    EXPECT_EQ (invoicing ().bill (other->id)->open, "0.00");
    EXPECT_EQ (unexplained (), "0.00");
    expect_sound ();
}

/* --- Between the company's own accounts -------------------------------- */

TEST_P (MatchingTest, a_transfer_is_one_voucher_for_a_line_of_each_account)
{
    auto savings {*bank ().create_account (
        {"Sparkonto", m_accounts["1920"], "Banken", "", false})};
    auto out {read_in ({{"2026-03-02", "Överföring till sparkonto", "", "", -5000'00},
                        {"2026-03-04", "Hyra", "", "", -5000'00}})};
    auto in {read_in ({{"2026-03-03", "Överföring", "", "", 5000'00}}, 0, savings.id)};
    auto from {line (out, 1)}, to {line (in, 1)};
    ASSERT_EQ (kinds (to), "transfer");
    ASSERT_EQ (kinds (from), "transfer");
    const auto& suggested {from.suggestions[0]};
    EXPECT_EQ (suggested.other_line, to.id);
    EXPECT_EQ (suggested.other_bank_account, "Sparkonto");
    EXPECT_EQ (to.suggestions[0].other_line, from.id);
    EXPECT_EQ (to.suggestions[0].other_bank_account, "Företagskonto");
    ASSERT_TRUE (suggested.match.entry.has_value ());
    EXPECT_EQ (suggested.match.entry->date, "2026-03-02");
    EXPECT_EQ (posting (suggested.match.entry->lines, m_accounts),
               "1920 5000.00, 1930 -5000.00");
    EXPECT_EQ (posting (to.suggestions[0].match.entry->lines, m_accounts),
               "1920 5000.00, 1930 -5000.00");
    /* The line that is like it has none: the other end is taken. */
    EXPECT_EQ (kinds (line (out, 2)), "");

    auto made {accept (to)};
    ASSERT_TRUE (made.has_value ()) << where (made);
    EXPECT_EQ (made->how, "entered");
    ASSERT_EQ (made->lines.size (), 2u);
    EXPECT_EQ (posting (made->voucher), "1920 5000.00, 1930 -5000.00");
    EXPECT_EQ (line (out, 1).state, "done");
    EXPECT_EQ (line (in, 1).state, "done");
    EXPECT_EQ (line (out, 1).matches[0].id, made->id);
    EXPECT_EQ (m_company->voucher (made->voucher)->bank_lines.size (), 2u);
    EXPECT_EQ (bank ().account (savings.id)->todo, 0);
    EXPECT_EQ (bank ().account (m_to)->todo, 1);
    EXPECT_EQ (unexplained (), "0.00");
    EXPECT_EQ (unexplained ("", savings.id), "0.00");
    EXPECT_EQ (unexplained ("2026-03-02"), "0.00");
    EXPECT_EQ (unexplained ("2026-03-03", savings.id), "0.00");

    /* A voucher of a transfer that is there can have a line of each
     * account, one at a time. */
    ASSERT_TRUE (bank ().delete_match (made->id, made->etag));
    from = line (out, 1);
    to = line (in, 1);
    ASSERT_EQ (kinds (from).substr (0, 7), "voucher");
    ASSERT_EQ (kinds (to), "voucher!");
    ASSERT_TRUE (bank ().create_match (held (from.id, made->voucher)));
    ASSERT_TRUE (bank ().create_match (held (to.id, made->voucher)));
    EXPECT_EQ (m_company->voucher (made->voucher)->bank_lines.size (), 2u);
    /* And no more of either. */
    EXPECT_EQ (where (bank ().create_match (held (line (out, 2).id, made->voucher))),
               "bank.voucher-matched@voucher");
    EXPECT_EQ (unexplained (), "0.00");
    EXPECT_EQ (unexplained ("", savings.id), "0.00");
    expect_sound ();
}

/* --- The bank and the books -------------------------------------------- */

TEST_P (MatchingTest, the_difference_between_the_bank_and_the_books_is_listed)
{
    /* The books have what the bank had before the first line. */
    ASSERT_TRUE (enter ("2026-01-01", "Ingående", "50000.00", "1930", "2099"));
    auto rent {*enter ("2026-03-04", "Hyra", "8000.00", "5010", "1930")};
    ASSERT_TRUE (enter ("2026-03-06", "Inte hos banken än", "300.00", "5010", "1930"));
    auto read {read_in ({{"2026-03-02", "Hyra mars", "", "", -8000'00},
                         {"2026-03-05", "Kund AB", "", "", 12500'00},
                         {"2026-03-09", "Kortköp", "", "", -99'00}})};

    auto told {*bank ().reconciliation (m_to, "")};
    EXPECT_EQ (told.bank_account, m_to);
    EXPECT_EQ (told.name, "Företagskonto");
    EXPECT_EQ (told.account_number, "1930");
    EXPECT_EQ (told.date, "2026-03-09"); /* The day of the last line. */
    EXPECT_EQ (told.currency, "SEK");
    EXPECT_EQ (told.bank_balance, "54401.00");
    EXPECT_EQ (told.bank_date, "2026-03-09");
    EXPECT_EQ (told.book_balance, "41700.00");
    EXPECT_EQ (told.difference, "-12701.00");
    EXPECT_EQ (told.first_date, "2026-03-02");
    EXPECT_EQ (told.opening_difference, "0.00");
    EXPECT_TRUE (told.unread.empty ());
    EXPECT_EQ (told.bank_only_count, 3);
    EXPECT_EQ (told.bank_only_sum, "4401.00");
    ASSERT_EQ (told.bank_only.size (), 3u);
    EXPECT_EQ (told.bank_only[0].date, "2026-03-02");
    EXPECT_EQ (told.bank_only[0].amount, "-8000.00");
    EXPECT_EQ (told.bank_only[0].text, "Hyra mars");
    EXPECT_EQ (told.bank_only[0].line, read + "-1");
    EXPECT_EQ (told.bank_only[0].state, "todo");
    EXPECT_EQ (told.book_only_count, 2);
    EXPECT_EQ (told.book_only_sum, "-8300.00");
    ASSERT_EQ (told.book_only.size (), 2u);
    EXPECT_EQ (told.book_only[0].voucher, rent.id);
    EXPECT_EQ (told.book_only[0].amount, "-8000.00");
    EXPECT_FALSE (told.book_only[0].later);
    EXPECT_EQ (told.unexplained, "0.00");

    /* The rent is at the bank on the second and in the books on the
     * fourth: in between it is on one side only. */
    ASSERT_TRUE (accept (line (read, 1)));
    told = *bank ().reconciliation (m_to, "2026-03-03");
    EXPECT_EQ (told.bank_balance, "42000.00");
    EXPECT_EQ (told.book_balance, "50000.00");
    ASSERT_EQ (told.bank_only.size (), 1u);
    EXPECT_EQ (told.bank_only[0].state, "later");
    EXPECT_TRUE (told.book_only.empty ());
    EXPECT_EQ (told.unexplained, "0.00");
    told = *bank ().reconciliation (m_to, "2026-03-04");
    EXPECT_TRUE (told.bank_only.empty ());
    EXPECT_TRUE (told.book_only.empty ());
    EXPECT_EQ (told.difference, "0.00");
    told = *bank ().reconciliation (m_to, "2026-03-31");
    EXPECT_EQ (told.bank_date, "2026-03-09");
    EXPECT_EQ (told.bank_only_count, 2);
    EXPECT_EQ (told.book_only_count, 1);
    EXPECT_EQ (told.book_only[0].text, "Inte hos banken än");
    EXPECT_EQ (told.unexplained, "0.00");

    /* Before the first line nothing is known of the bank. */
    told = *bank ().reconciliation (m_to, "2026-02-01");
    EXPECT_EQ (told.book_balance, "50000.00");
    EXPECT_TRUE (told.bank_balance.empty ());
    EXPECT_TRUE (told.unexplained.empty ());
    EXPECT_EQ (where (bank ().reconciliation (m_to, "i går")), "request.invalid@date");
    EXPECT_EQ (where (bank ().reconciliation ("none", "")), "bank-account.not-found@");

    /* A statement that is missing in between: 54 401 became 60 000. */
    read_in ({{"2026-05-04", "Kortköp", "", "", -100'00}}, 60000'00);
    told = *bank ().reconciliation (m_to, "2026-05-31");
    EXPECT_EQ (told.bank_balance, "59900.00");
    EXPECT_EQ (told.unread, "5599.00");
    EXPECT_EQ (told.unexplained, "0.00");
    told = *bank ().reconciliation (m_to, "2026-03-31");
    EXPECT_TRUE (told.unread.empty ());
    EXPECT_EQ (told.unexplained, "0.00");

    /* An account without lines has the balance of the books alone. */
    auto empty {*bank ().create_account (
        {"Sparkonto", m_accounts["1920"], "Banken", "", false})};
    told = *bank ().reconciliation (empty.id, "2026-03-31");
    EXPECT_EQ (told.book_balance, "0.00");
    EXPECT_TRUE (told.bank_balance.empty ());
    EXPECT_TRUE (told.first_date.empty ());
    expect_sound ();
}

/* Whatever is done with the lines, and in whichever order, the difference
 * is what is listed. */
TEST_P (MatchingTest, whatever_is_done_the_difference_is_explained)
{
    std::mt19937 chance {7};
    auto pick {[&] (int from, int to)
               { return from + static_cast<int> (chance () % (to - from + 1)); }};
    auto on {[] (int day)
             { return "2026-03-"s + (day < 10 ? "0" : "") + std::to_string (day); }};
    std::vector<Row> rows;
    int day {2};
    for (int i {0}; i < 14; ++i)
    {
        day += pick (0, 2);
        auto amount {pick (1, 9) * 100'00 * (pick (0, 2) == 0 ? 1 : -1)};
        rows.push_back ({on (day), "Rad " + std::to_string (i), "", "", amount});
    }
    auto read {read_in (rows, 20000'00)};
    ASSERT_FALSE (read.empty ());
    std::vector<BankMatch> made;
    auto check {[&] (const std::string& what)
    {
        for (auto date : {""s, rows.front ().date, on (12), on (day),
                          "2026-04-30"s})
            ASSERT_EQ (unexplained (date), "0.00") << what << ", " << date;
    }};
    for (int step {0}; step < 30; ++step)
    {
        auto number {pick (1, static_cast<int> (rows.size ()))};
        auto now {line (read, number)};
        auto left {rows[number - 1].amount};
        std::string what;
        switch (pick (0, 5))
        {
        case 0: /* A voucher that is at no bank. */
            what = "a voucher";
            ASSERT_TRUE (enter (on (pick (1, 28)), "Egen", "125.00", "5010", "1930"));
            break;
        case 1: /* A voucher some day near the line, held against it. */
        {
            what = "held";
            if (now.state != "todo" || now.left != now.amount)
                break;
            auto size {money_of (left < 0 ? -left : left)};
            auto voucher {left < 0
                ? enter (on (std::clamp (std::stoi (now.date.substr (8)) +
                                             pick (-3, 3), 1, 28)),
                         "Ut", size, "5010", "1930")
                : enter (on (std::clamp (std::stoi (now.date.substr (8)) +
                                             pick (-3, 3), 1, 28)),
                         "In", size, "1930", "3001")};
            ASSERT_TRUE (voucher.has_value ()) << code (voucher);
            auto match {bank ().create_match (held (now.id, voucher->id))};
            ASSERT_TRUE (match.has_value ()) << where (match);
            made.push_back (*match);
            break;
        }
        case 2: /* Entered from the line. */
        {
            what = "entered";
            if (now.state != "todo" || now.left != now.amount)
                break;
            auto match {bank ().create_match (
                entered (now.id, left, "Från raden", left < 0 ? "5010" : "3001"))};
            ASSERT_TRUE (match.has_value ()) << where (match);
            made.push_back (*match);
            break;
        }
        case 3: /* A part of it is entered. */
        {
            what = "a part";
            if (now.state != "todo" || now.left != now.amount)
                break;
            auto wanted {entered (now.id, left / 4, "En del",
                                  left < 0 ? "5010" : "3001")};
            wanted.lines[0].amount = money_of (left / 4);
            auto match {bank ().create_match (wanted)};
            ASSERT_TRUE (match.has_value ()) << where (match);
            made.push_back (*match);
            break;
        }
        case 4: /* Struck out. */
        {
            what = "struck";
            if (now.state != "todo")
                break;
            auto match {bank ().create_match (struck (now.id, "Inte vårt"))};
            ASSERT_TRUE (match.has_value ()) << where (match);
            made.push_back (*match);
            break;
        }
        default: /* Something is taken back. */
        {
            what = "taken back";
            if (made.empty ())
                break;
            auto at {static_cast<size_t> (pick (0, static_cast<int> (made.size ()) - 1))};
            ASSERT_TRUE (bank ().delete_match (made[at].id, made[at].etag));
            made.erase (made.begin () + static_cast<long> (at));
            break;
        }
        }
        ASSERT_NO_FATAL_FAILURE (check ("step " + std::to_string (step) + ", " + what));
        if (step == 15)
            open_again ();
    }
    expect_sound ();
}

/* --- What is kept ------------------------------------------------------ */

TEST_P (MatchingTest, what_was_done_with_a_line_cannot_be_changed_unseen)
{
    auto rent {*enter ("2026-03-02", "Hyra", "8000.00", "5010", "1930")};
    auto read {read_in ({{"2026-03-02", "Hyra mars", "", "", -8000'00},
                         {"2026-03-03", "Hyra april", "", "", -8000'00}})};
    auto made {accept (line (read, 1))};
    ASSERT_TRUE (made.has_value ()) << where (made);
    ASSERT_TRUE (m_company->verify ()->empty ());

    /* It is in the history: what was done, and that it was taken back. */
    auto events {m_company->history ()->items.size ()};
    ASSERT_TRUE (bank ().delete_match (made->id, made->etag));
    EXPECT_EQ (m_company->history ()->items.size (), events + 1);
    made = accept (line (read, 1));
    ASSERT_TRUE (made.has_value ()) << where (made);

    /* Somebody moves it to the other line behind the program's back. */
    auto book {qof_session_get_book (gnc_get_current_session ())};
    auto store {gnc_se_book_get_record_store (book)};
    auto record {*store->record (made->id)};
    auto kept {record};
    auto at {record.body.find (read + "-1")};
    ASSERT_NE (at, std::string::npos) << record.body;
    record.body[at + read.size () + 1] = '2';
    store->put (record);
    auto issues {*m_company->verify ()};
    ASSERT_FALSE (issues.empty ());
    EXPECT_EQ (issues[0].code, "record-changed");
    store->put (kept);
    EXPECT_TRUE (m_company->verify ()->empty ());
}

INSTANTIATE_TEST_SUITE_P (Storage, MatchingTest, ::testing::ValuesIn (storages ()));
