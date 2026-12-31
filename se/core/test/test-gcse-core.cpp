// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-core.cpp
 *  @brief The command layer, through gcse::Company alone: every command
 *  with a request it takes and the requests it must refuse.
 */

#include "core-fixture.hpp"
#include "sie.hpp"

TEST_P (CoreTest, a_company_is_created_and_opened_again)
{
    auto info {*m_company->info ()};
    EXPECT_EQ (info.name, "Testbolaget AB");
    EXPECT_EQ (info.organisation_number, "556000-0000");
    EXPECT_EQ (info.currency, "SEK");
    EXPECT_EQ (info.lock_date, "");
    EXPECT_EQ (info.fiscal_year_start_month, 1);
    EXPECT_FALSE (info.id.empty ());

    /* One company per process. */
    EXPECT_EQ (code (Company::open (m_uri)), "process.busy");
    EXPECT_EQ (code (Company::create (m_uri, {"X", "", "SEK", 1, 1, test_language})),
               "process.busy");

    ASSERT_NO_FATAL_FAILURE (reopen ());
    EXPECT_EQ (m_company->info ()->name, "Testbolaget AB");
    EXPECT_EQ (m_company->info ()->id, info.id);
    EXPECT_EQ (m_company->accounts ()->size (), 6u);
    EXPECT_TRUE (m_company->verify ()->empty ());

    /* The settings that made the company are in its history, and there
     * is already a book where it is. */
    EXPECT_FALSE (m_company->history ()->items.empty ());
    m_company.reset ();
    EXPECT_EQ (code (Company::create (m_uri, {"Annat AB", "", "SEK", 1, 1, test_language})),
               "storage.exists");
    auto other {"sqlite3://" + std::string {m_dir} + "/other.gnucash"};
    EXPECT_EQ (code (Company::create (other, {"", "", "SEK", 1, 1, test_language})),
               "company.name-missing");
    EXPECT_EQ (code (Company::create (other, {"X", "", "XXQ", 1, 1, test_language})),
               "currency.unknown");
    EXPECT_EQ (code (Company::create (other, {"X", "", "SEK", 13, 1, test_language})),
               "fiscal-year.start-invalid");
    EXPECT_EQ (code (Company::open (other)), "storage.not-found");
    ASSERT_NO_FATAL_FAILURE (reopen ());
}

/* The engine can keep a log of every change of a transaction in a file
 * beside the books. GnuCash SE has the processing history for that, and a
 * book host that wrote such a file would fill its directory with what is
 * in the books. */
TEST_P (CoreTest, no_log_of_transactions_is_written_beside_the_books)
{
    auto logs {[this]
               {
                   std::vector<std::string> found;
                   auto dir {g_dir_open (m_dir, 0, nullptr)};
                   while (auto name = dir ? g_dir_read_name (dir) : nullptr)
                       if (g_str_has_suffix (name, ".log"))
                           found.push_back (name);
                   if (dir)
                       g_dir_close (dir);
                   return found;
               }};
    /* In the company as it was created... */
    auto first {enter ("2025-01-10", "Ett", "10.00", "5010", "1930")};
    ASSERT_TRUE (first.has_value ());
    EXPECT_TRUE (logs ().empty ());
    /* ...and as it is read from its storage, which is when the engine
     * turns its log on. */
    ASSERT_NO_FATAL_FAILURE (reopen ());
    auto second {enter ("2025-01-11", "Två", "20.00", "5010", "1930")};
    ASSERT_TRUE (second.has_value ());
    NewVoucher changed {"2025-01-12", "Två, ändrad", "", second->lines};
    ASSERT_TRUE (m_company->update_voucher (second->id, changed, second->etag));
    EXPECT_TRUE (logs ().empty ());
}

TEST_P (CoreTest, accounts_are_added_changed_and_deleted)
{
    using Make = NewAccount;
    EXPECT_EQ (code (m_company->create_account (Make {"1930", "Dubblett", "bank"})),
               "account.number-taken");
    EXPECT_EQ (code (m_company->create_account (Make {"1931", "", "bank"})),
               "account.name-missing");
    EXPECT_EQ (code (m_company->create_account (Make {"1931", "X", "stock"})),
               "account.type-unknown");
    EXPECT_EQ (code (m_company->create_account (Make {"1931", "X", "bank", "XXQ"})),
               "currency.unknown");
    EXPECT_EQ (code (m_company->create_account (
                         Make {"1931", "X", "bank", "", std::string (32, '0')})),
               "account.parent-not-found");

    auto heading {m_company->create_account (
        Make {"19", "Kassa och bank", "asset", "", "", "", true})};
    ASSERT_TRUE (heading.has_value ());
    EXPECT_TRUE (heading->placeholder);
    auto savings {m_company->create_account (
        Make {"1950", "Sparkonto", "bank", "", heading->id, "Ränta 2 %"})};
    ASSERT_TRUE (savings.has_value ());
    EXPECT_EQ (savings->parent, heading->id);
    EXPECT_EQ (savings->currency, "SEK");
    EXPECT_EQ (savings->description, "Ränta 2 %");

    AccountChange rename;
    rename.name = "Placeringskonto";
    EXPECT_EQ (code (m_company->update_account (savings->id, rename, "stale")),
               "conflict");
    auto renamed {m_company->update_account (savings->id, rename, savings->etag)};
    ASSERT_TRUE (renamed.has_value ());
    EXPECT_EQ (renamed->name, "Placeringskonto");
    EXPECT_NE (renamed->etag, savings->etag);
    /* The etag it started from is now stale. */
    EXPECT_EQ (code (m_company->update_account (savings->id, rename,
                                                savings->etag)), "conflict");

    AccountChange move;
    move.parent = savings->id;
    auto top {m_company->account (heading->id)};
    ASSERT_TRUE (top.has_value ());
    EXPECT_EQ (code (m_company->update_account (heading->id, move, top->etag)),
               "account.parent-invalid");
    AccountChange number;
    number.number = "1930";
    EXPECT_EQ (code (m_company->update_account (savings->id, number,
                                                renamed->etag)),
               "account.number-taken");

    /* An account with vouchers keeps its type and cannot be deleted. */
    ASSERT_TRUE (enter ("2025-01-10", "Hyra", "100.00", "5010", "1930"));
    auto rent {m_company->account (m_accounts["5010"])};
    ASSERT_TRUE (rent.has_value ());
    AccountChange type;
    type.type = "income";
    EXPECT_EQ (code (m_company->update_account (rent->id, type, rent->etag)),
               "account.in-use");
    EXPECT_EQ (code (m_company->delete_account (rent->id, rent->etag)),
               "account.in-use");
    EXPECT_EQ (code (m_company->delete_account (heading->id, top->etag)),
               "account.has-children");

    EXPECT_EQ (code (m_company->delete_account (savings->id, "stale")),
               "conflict");
    EXPECT_TRUE (m_company->delete_account (savings->id, renamed->etag));
    EXPECT_EQ (code (m_company->account (savings->id)), "account.not-found");
    EXPECT_EQ (m_company->accounts ()->size (), 7u);

    /* The changes are in the history, signed by who made them. */
    auto history {m_company->history (1000)->items};
    ASSERT_FALSE (history.empty ());
    EXPECT_EQ (history.back ().type, "account");
    EXPECT_EQ (history.back ().signature, "anna");
}

TEST_P (CoreTest, a_voucher_is_checked_before_it_is_entered)
{
    auto bank {m_accounts["1930"]};
    auto sales {m_accounts["3001"]};
    auto make {[&] (std::vector<VoucherLine> lines,
                    std::string date = "2025-01-15", std::string series = "")
    {
        return m_company->create_voucher ({date, "Test", series, lines});
    }};
    using L = VoucherLine;
    EXPECT_EQ (code (make ({L {bank, "100.00"}, L {sales, "-99.00"}})),
               "voucher.unbalanced");
    EXPECT_EQ (code (make ({L {bank, "100.00"}})), "voucher.too-few-lines");
    EXPECT_EQ (code (make ({L {bank, "0"}, L {sales, "0"}})),
               "voucher.zero-line");
    EXPECT_EQ (code (make ({L {bank, "1e2"}, L {sales, "-100"}})),
               "amount.invalid");
    EXPECT_EQ (code (make ({L {bank, "1,50"}, L {sales, "-1.50"}})),
               "amount.invalid");
    EXPECT_EQ (code (make ({L {bank, "1.005"}, L {sales, "-1.005"}})),
               "amount.too-many-decimals");
    EXPECT_EQ (code (make ({L {"nope", "1"}, L {sales, "-1"}})),
               "account.not-found");
    EXPECT_EQ (code (make ({L {bank, "1"}, L {sales, "-1"}}, "2025-02-30")),
               "date.invalid");
    EXPECT_EQ (code (make ({L {bank, "1"}, L {sales, "-1"}}, "20250115")),
               "date.invalid");
    EXPECT_EQ (code (make ({L {bank, "1"}, L {sales, "-1"}}, "2025-01-15", "Q")),
               "voucher.unknown-series");
    EXPECT_EQ (code (make ({L {bank, "1", "1"}, L {sales, "-1"}})),
               "voucher.foreign-amount-unexpected");
    auto heading {m_company->create_account (
        NewAccount {"30", "Intäkter", "income", "", "", "", true})};
    ASSERT_TRUE (heading.has_value ());
    EXPECT_EQ (code (make ({L {bank, "1"}, L {heading->id, "-1"}})),
               "voucher.heading-account");

    /* Nothing was entered by any of them. */
    auto none {m_company->vouchers ({})};
    ASSERT_TRUE (none.has_value ());
    EXPECT_TRUE (none->items.empty ());

    auto made {make ({L {bank, "1250.00", "", "Betalning"},
                      L {sales, "-1000.00"}, L {sales, "-250"}})};
    ASSERT_TRUE (made.has_value ()) << code (made);
    EXPECT_EQ (made->date, "2025-01-15");
    EXPECT_EQ (made->series, "A");
    EXPECT_FALSE (made->posted);
    EXPECT_EQ (made->number, 0);
    EXPECT_GT (made->sequence, 0);
    ASSERT_EQ (made->lines.size (), 3u);
    EXPECT_EQ (made->lines[0].amount, "1250.00");
    EXPECT_EQ (made->lines[0].text, "Betalning");
    EXPECT_EQ (made->lines[0].account_number, "1930");
    EXPECT_EQ (made->lines[2].amount, "-250.00");

    auto read {m_company->voucher (made->id)};
    ASSERT_TRUE (read.has_value ());
    EXPECT_EQ (read->etag, made->etag);
    EXPECT_EQ (code (m_company->voucher ("nope")), "voucher.not-found");

    /* The lines come back in the order they were entered, also from
     * storage that does not keep the order by itself. */
    std::vector<VoucherLine> many;
    for (int i = 1; i <= 12; ++i)
        many.push_back (L {i % 2 ? bank : sales, std::to_string (i) + ".00", "",
                           "Rad " + std::to_string (i)});
    many.push_back (L {sales, "-78.00", "", "Rad 13"});
    auto long_one {make (many)};
    ASSERT_TRUE (long_one.has_value ()) << code (long_one);
    ASSERT_NO_FATAL_FAILURE (reopen ());
    auto again {m_company->voucher (long_one->id)};
    ASSERT_TRUE (again.has_value ());
    ASSERT_EQ (again->lines.size (), 13u);
    for (size_t i = 0; i < again->lines.size (); ++i)
        EXPECT_EQ (again->lines[i].text, "Rad " + std::to_string (i + 1));
    EXPECT_EQ (again->etag, long_one->etag);
}

TEST_P (CoreTest, a_preliminary_voucher_is_changed_and_deleted)
{
    auto first {enter ("2025-01-10", "Hyra januari", "5000.00", "5010", "1930")};
    ASSERT_TRUE (first.has_value ());
    NewVoucher changed {"2025-01-11", "Hyra januari, rättad", "",
                        {{m_accounts["5010"], "5500.00"},
                         {m_accounts["1930"], "-5500.00"}}};
    EXPECT_EQ (code (m_company->update_voucher (first->id, changed, "stale")),
               "conflict");
    changed.lines[1].amount = "-5000.00";
    EXPECT_EQ (code (m_company->update_voucher (first->id, changed, first->etag)),
               "voucher.unbalanced");
    changed.lines[1].amount = "-5500.00";
    auto updated {m_company->update_voucher (first->id, changed, first->etag)};
    ASSERT_TRUE (updated.has_value ()) << code (updated);
    EXPECT_EQ (updated->id, first->id);
    EXPECT_EQ (updated->date, "2025-01-11");
    EXPECT_EQ (updated->text, "Hyra januari, rättad");
    ASSERT_EQ (updated->lines.size (), 2u);
    EXPECT_EQ (updated->lines[0].amount, "5500.00");
    EXPECT_EQ (updated->sequence, first->sequence);

    EXPECT_EQ (code (m_company->delete_voucher (first->id, first->etag)),
               "conflict");
    EXPECT_TRUE (m_company->delete_voucher (first->id, updated->etag));
    EXPECT_EQ (code (m_company->voucher (first->id)), "voucher.not-found");
    EXPECT_TRUE (m_company->verify ()->empty ());
}

TEST_P (CoreTest, vouchers_are_listed_in_pages)
{
    for (int day = 1; day <= 5; ++day)
        ASSERT_TRUE (enter ("2025-01-0" + std::to_string (day),
                            "Dag " + std::to_string (day), "10.00", "5010",
                            "1930"));
    ASSERT_TRUE (enter ("2025-02-01", "Februari", "20.00", "1930", "3001"));

    VoucherQuery query;
    query.limit = 2;
    std::vector<std::string> texts;
    for (int pages = 0; pages < 10; ++pages)
    {
        auto page {m_company->vouchers (query)};
        ASSERT_TRUE (page.has_value ());
        EXPECT_LE (page->items.size (), 2u);
        for (const auto& item : page->items)
            texts.push_back (item.text);
        if (page->next.empty ())
            break;
        query.after = page->next;
    }
    EXPECT_EQ (texts, (std::vector<std::string> {"Dag 1", "Dag 2", "Dag 3",
                                                 "Dag 4", "Dag 5", "Februari"}));

    /* The latest first: the same pages from the other end, and two
     * vouchers of one day in the reverse of the order they were entered. */
    ASSERT_TRUE (enter ("2025-02-01", "Februari igen", "30.00", "5010", "1930"));
    VoucherQuery latest;
    latest.limit = 3;
    latest.descending = true;
    texts.clear ();
    for (int pages = 0; pages < 10; ++pages)
    {
        auto page {m_company->vouchers (latest)};
        ASSERT_TRUE (page.has_value ());
        EXPECT_LE (page->items.size (), 3u);
        for (const auto& item : page->items)
            texts.push_back (item.text);
        if (page->next.empty ())
            break;
        latest.after = page->next;
    }
    EXPECT_EQ (texts, (std::vector<std::string> {"Februari igen", "Februari",
                                                 "Dag 5", "Dag 4", "Dag 3",
                                                 "Dag 2", "Dag 1"}));
    latest.after.clear ();
    latest.to = "2025-01-31";
    latest.limit = 1;
    EXPECT_EQ (m_company->vouchers (latest)->items.at (0).text, "Dag 5");

    VoucherQuery january;
    january.from = "2025-01-02";
    january.to = "2025-01-31";
    auto some {m_company->vouchers (january)};
    ASSERT_TRUE (some.has_value ());
    EXPECT_EQ (some->items.size (), 4u);
    EXPECT_TRUE (some->next.empty ());

    VoucherQuery sales;
    sales.account = m_accounts["3001"];
    auto on_sales {m_company->vouchers (sales)};
    ASSERT_TRUE (on_sales.has_value ());
    ASSERT_EQ (on_sales->items.size (), 1u);
    EXPECT_EQ (on_sales->items[0].text, "Februari");

    VoucherQuery bad;
    bad.from = "januari";
    EXPECT_EQ (code (m_company->vouchers (bad)), "date.invalid");
    bad.from = "";
    bad.after = "x";
    EXPECT_EQ (code (m_company->vouchers (bad)), "cursor.invalid");
}

TEST_P (CoreTest, a_line_in_another_currency_carries_both_amounts)
{
    auto euro {m_accounts["1940"]};
    auto bank {m_accounts["1930"]};
    using L = VoucherLine;
    auto make {[&] (std::vector<VoucherLine> lines)
    {
        return m_company->create_voucher ({"2025-03-01", "Växling", "", lines});
    }};
    EXPECT_EQ (code (make ({L {euro, "1150.00"}, L {bank, "-1150.00"}})),
               "voucher.foreign-amount-missing");
    EXPECT_EQ (code (make ({L {euro, "1150.00", "-100.00"},
                            L {bank, "-1150.00"}})),
               "voucher.foreign-amount-sign");

    auto made {make ({L {euro, "1150.00", "100.00"}, L {bank, "-1150.00"}})};
    ASSERT_TRUE (made.has_value ()) << code (made);
    EXPECT_EQ (made->lines[0].amount, "1150.00");
    EXPECT_EQ (made->lines[0].foreign_amount, "100.00");
    EXPECT_EQ (made->lines[1].foreign_amount, "");

    /* The reports are in the company's currency. */
    auto balance {m_company->trial_balance ("2025-01-01", "2025-12-31")};
    ASSERT_TRUE (balance.has_value ());
    EXPECT_EQ (balance->debit, "1150.00");
    EXPECT_EQ (balance->credit, "1150.00");

    ASSERT_NO_FATAL_FAILURE (reopen ());
    auto read {m_company->voucher (made->id)};
    ASSERT_TRUE (read.has_value ());
    EXPECT_EQ (read->lines[0].foreign_amount, "100.00");
    EXPECT_EQ (read->etag, made->etag);
}

TEST_P (CoreTest, posted_vouchers_are_fixed_and_corrected)
{
    auto rent {enter ("2025-01-10", "Hyra", "5000.00", "5010", "1930")};
    auto sale {enter ("2025-01-20", "Försäljning", "8000.00", "1930", "3001")};
    auto later {enter ("2025-02-05", "Februari", "100.00", "5010", "1930")};
    ASSERT_TRUE (rent && sale && later);

    EXPECT_EQ (code (m_company->plan_lock ("i går")), "date.invalid");
    EXPECT_EQ (code (lock ("2999-01-01")), "lock.refused");
    auto plan {m_company->plan_lock ("2025-01-31")};
    ASSERT_TRUE (plan.has_value ());
    EXPECT_EQ (plan->total, 2);
    ASSERT_EQ (plan->groups.size (), 1u);
    EXPECT_EQ (plan->groups[0].series, "A");
    EXPECT_EQ (plan->groups[0].first_number, 1);

    auto locked {lock ("2025-01-31")};
    ASSERT_TRUE (locked.has_value ()) << code (locked);
    EXPECT_EQ (locked->posted, 2);
    EXPECT_EQ (m_company->info ()->lock_date, "2025-01-31");
    EXPECT_EQ (code (lock ("2025-01-31")), "lock.refused");

    auto posted {m_company->voucher (rent->id)};
    ASSERT_TRUE (posted.has_value ());
    EXPECT_TRUE (posted->posted);
    EXPECT_EQ (posted->voucher, "A 1");
    EXPECT_EQ (posted->period, "2025");
    EXPECT_EQ (m_company->voucher (sale->id)->voucher, "A 2");

    NewVoucher change {"2025-02-10", "Ändrad", "",
                       {{m_accounts["5010"], "1.00"},
                        {m_accounts["1930"], "-1.00"}}};
    EXPECT_EQ (code (m_company->update_voucher (rent->id, change, posted->etag)),
               "voucher.posted");
    EXPECT_EQ (code (m_company->delete_voucher (rent->id, posted->etag)),
               "voucher.posted");
    EXPECT_EQ (code (enter ("2025-01-15", "För sent", "1.00", "5010", "1930")),
               "voucher.date-locked");
    change.date = "2025-01-15";
    EXPECT_EQ (code (m_company->update_voucher (later->id, change, later->etag)),
               "voucher.date-locked");

    VoucherQuery only_posted;
    only_posted.posted = true;
    EXPECT_EQ (m_company->vouchers (only_posted)->items.size (), 2u);

    /* Correcting. */
    EXPECT_EQ (code (m_company->correct (later->id, {"2025-02-10", "Fel"})),
               "voucher.not-posted");
    EXPECT_EQ (code (m_company->correct (rent->id, {"2025-01-20", "Fel"})),
               "voucher.date-locked");
    auto fixed {m_company->correct (rent->id,
                                    {"2025-02-10", "Fel belopp", true})};
    ASSERT_TRUE (fixed.has_value ()) << code (fixed);
    EXPECT_EQ (fixed->correction.corrects, rent->id);
    EXPECT_EQ (fixed->correction.signature, "anna");
    EXPECT_EQ (fixed->correction.reason, "Fel belopp");
    ASSERT_EQ (fixed->correction.lines.size (), 2u);
    for (const auto& line : fixed->correction.lines)
        EXPECT_EQ (line.amount,
                   line.account_number == "5010" ? "-5000.00" : "5000.00");
    ASSERT_TRUE (fixed->replacement.has_value ());
    EXPECT_EQ (fixed->replacement->replaces, rent->id);
    EXPECT_EQ (m_company->voucher (rent->id)->corrected_by,
               fixed->correction.id);
    EXPECT_EQ (code (m_company->correct (rent->id, {"2025-02-10", "Igen"})),
               "voucher.already-corrected");

    auto history {m_company->history (1000)->items};
    ASSERT_GE (history.size (), 2u);
    EXPECT_EQ (history.back ().type, "correction");
    EXPECT_EQ (history.back ().signature, "anna");
    EXPECT_TRUE (m_company->verify ()->empty ());

    ASSERT_NO_FATAL_FAILURE (reopen ());
    EXPECT_EQ (m_company->voucher (rent->id)->voucher, "A 1");
    EXPECT_EQ (m_company->voucher (rent->id)->corrected_by,
               fixed->correction.id);
    EXPECT_EQ (m_company->info ()->lock_date, "2025-01-31");
    EXPECT_TRUE (m_company->verify ()->empty ());
    auto next {lock ("2025-02-28")};
    ASSERT_TRUE (next.has_value ()) << code (next);
    EXPECT_EQ (next->posted, 3);
    EXPECT_TRUE (m_company->verify ()->empty ());
}

TEST_P (CoreTest, the_history_is_read_in_pages)
{
    ASSERT_TRUE (enter ("2025-01-10", "Hyra", "5000.00", "5010", "1930"));
    ASSERT_TRUE (lock ("2025-01-31"));
    auto all {*m_company->history (1000)};
    ASSERT_GE (all.items.size (), 3u);
    EXPECT_TRUE (all.next.empty ());
    EXPECT_EQ (all.items.back ().type, "lock");

    std::vector<int64_t> numbers;
    std::string after;
    for (int pages = 0; pages < 100; ++pages)
    {
        auto page {*m_company->history (2, after)};
        EXPECT_LE (page.items.size (), 2u);
        for (const auto& event : page.items)
            numbers.push_back (event.number);
        if (page.next.empty ())
            break;
        after = page.next;
    }
    ASSERT_EQ (numbers.size (), all.items.size ());
    for (size_t i = 0; i < numbers.size (); ++i)
        EXPECT_EQ (numbers[i], all.items[i].number);

    /* And the latest first: the same entries, the other way round. */
    std::vector<int64_t> backwards;
    after.clear ();
    for (int pages = 0; pages < 100; ++pages)
    {
        auto page {*m_company->history (2, after, true)};
        EXPECT_LE (page.items.size (), 2u);
        for (const auto& event : page.items)
            backwards.push_back (event.number);
        if (page.next.empty ())
            break;
        after = page.next;
    }
    ASSERT_EQ (backwards.size (), numbers.size ());
    EXPECT_TRUE (std::equal (backwards.begin (), backwards.end (),
                             numbers.rbegin ()));
    EXPECT_EQ (m_company->history (1, "", true)->items.front ().type, "lock");
}

TEST_P (CoreTest, the_reports_follow_the_fiscal_year)
{
    ASSERT_TRUE (enter ("2024-12-20", "Försäljning 2024", "3000.00", "1930",
                        "3001"));
    ASSERT_TRUE (enter ("2025-01-10", "Hyra", "400.00", "5010", "1930"));
    ASSERT_TRUE (enter ("2025-01-20", "Försäljning", "1000.00", "1930", "3001"));
    ASSERT_TRUE (enter ("2025-02-03", "Hyra", "400.00", "5010", "1930"));

    EXPECT_EQ (code (m_company->trial_balance ("2025-02-01", "2025-01-01")),
               "date.invalid");
    auto january {m_company->trial_balance ("2025-01-01", "2025-01-31")};
    ASSERT_TRUE (january.has_value ());
    EXPECT_EQ (january->currency, "SEK");
    EXPECT_EQ (january->debit, "1400.00");
    EXPECT_EQ (january->credit, "1400.00");
    std::map<std::string, TrialBalanceRow> rows;
    for (const auto& row : january->rows)
        rows[row.number] = row;
    ASSERT_EQ (rows.count ("1930"), 1u);
    /* The bank account carries its balance over the year end ... */
    EXPECT_EQ (rows["1930"].opening, "3000.00");
    EXPECT_EQ (rows["1930"].debit, "1000.00");
    EXPECT_EQ (rows["1930"].credit, "400.00");
    EXPECT_EQ (rows["1930"].closing, "3600.00");
    /* ... and the income account starts the year at zero. */
    EXPECT_EQ (rows["3001"].opening, "0.00");
    EXPECT_EQ (rows["3001"].credit, "1000.00");
    EXPECT_EQ (rows["3001"].closing, "-1000.00");
    EXPECT_EQ (rows["5010"].closing, "400.00");
    EXPECT_EQ (rows.count ("1940"), 0u);

    auto february {m_company->trial_balance ("2025-02-01", "2025-02-28")};
    ASSERT_TRUE (february.has_value ());
    for (const auto& row : february->rows)
        if (row.number == "3001")
        {
            EXPECT_EQ (row.opening, "-1000.00");
            EXPECT_EQ (row.closing, "-1000.00");
        }

    auto ledger {m_company->ledger ({m_accounts["1930"], "2025-01-01",
                                     "2025-12-31"})};
    ASSERT_TRUE (ledger.has_value ());
    EXPECT_EQ (ledger->account.number, "1930");
    EXPECT_EQ (ledger->opening, "3000.00");
    ASSERT_EQ (ledger->lines.size (), 3u);
    EXPECT_EQ (ledger->lines[0].date, "2025-01-10");
    EXPECT_EQ (ledger->lines[0].amount, "-400.00");
    EXPECT_EQ (ledger->lines[0].balance, "2600.00");
    EXPECT_EQ (ledger->lines[2].balance, "3200.00");
    EXPECT_EQ (ledger->closing, "3200.00");
    EXPECT_EQ (code (m_company->ledger ({"nope", "2025-01-01", "2025-12-31"})),
               "account.not-found");

    /* In pages: the balance runs on from page to page. */
    LedgerQuery pages {m_accounts["1930"], "2025-01-01", "2025-12-31", 2, ""};
    auto first {m_company->ledger (pages)};
    ASSERT_TRUE (first.has_value ());
    ASSERT_EQ (first->lines.size (), 2u);
    EXPECT_EQ (first->opening, "3000.00");
    EXPECT_EQ (first->closing, "3200.00");
    EXPECT_FALSE (first->next.empty ());
    pages.after = first->next;
    auto second {m_company->ledger (pages)};
    ASSERT_TRUE (second.has_value ());
    ASSERT_EQ (second->lines.size (), 1u);
    EXPECT_EQ (second->lines[0].balance, "3200.00");
    EXPECT_TRUE (second->next.empty ());
    pages.after = "x";
    EXPECT_EQ (code (m_company->ledger (pages)), "cursor.invalid");
}

/* The ledger is the book in systematic order: for each entry its
 * voucher, its place in the order of entry and what it was entered
 * against (BFNAR 2013:2, points 2.2 and 2.3). */
TEST_P (CoreTest, the_ledger_says_what_an_entry_is_and_the_whole_book_is_read)
{
    ASSERT_TRUE (enter ("2024-12-20", "Försäljning 2024", "3000.00", "1930",
                        "3001"));
    ASSERT_TRUE (enter ("2025-01-10", "Hyra", "400.00", "5010", "1930"));
    ASSERT_TRUE (enter ("2025-01-20", "Försäljning", "1000.00", "1930", "3001"));
    ASSERT_TRUE (m_company->create_voucher (
        {"2025-01-25", "Växling", "",
         {{m_accounts["1940"], "1150.00", "100.00", "Euro", "", ""},
          {m_accounts["1930"], "-1150.00", "", "", "", ""}}}));
    ASSERT_TRUE (lock ("2025-01-31"));
    ASSERT_TRUE (enter ("2025-02-03", "Hyra februari", "400.00", "5010", "1930"));

    auto ledger {m_company->ledger ({m_accounts["1930"], "2025-01-01",
                                     "2025-12-31"})};
    ASSERT_TRUE (ledger.has_value ());
    EXPECT_EQ (ledger->opening, "3000.00");
    EXPECT_EQ (ledger->debit, "1000.00");
    EXPECT_EQ (ledger->credit, "1950.00");
    EXPECT_EQ (ledger->closing, "2050.00");
    ASSERT_EQ (ledger->lines.size (), 4u);
    const auto& rent {ledger->lines[0]};
    EXPECT_EQ (rent.voucher, "A 1");
    EXPECT_EQ (rent.series, "A");
    EXPECT_EQ (rent.number, 1);
    EXPECT_TRUE (rent.posted);
    EXPECT_GT (rent.entered, 0);
    EXPECT_EQ (rent.counter_accounts, std::vector<std::string> {"5010"});
    EXPECT_EQ (rent.foreign_amount, "");
    EXPECT_EQ (ledger->lines[2].counter_accounts,
               std::vector<std::string> {"1940"});
    /* In the order of entry within the order of dates. */
    for (size_t i = 1; i < ledger->lines.size (); ++i)
        EXPECT_GT (ledger->lines[i].sequence, ledger->lines[i - 1].sequence);
    const auto& open {ledger->lines[3]};
    EXPECT_FALSE (open.posted);
    EXPECT_EQ (open.voucher, "");
    EXPECT_EQ (open.number, 0);
    EXPECT_EQ (open.series, "A");
    EXPECT_EQ (open.text, "Hyra februari");

    /* On an account in another currency, the amount there as well. */
    auto euro {m_company->ledger ({m_accounts["1940"], "2025-01-01",
                                   "2025-12-31"})};
    ASSERT_TRUE (euro.has_value ());
    ASSERT_EQ (euro->lines.size (), 1u);
    EXPECT_EQ (euro->lines[0].amount, "1150.00");
    EXPECT_EQ (euro->lines[0].foreign_amount, "100.00");
    EXPECT_EQ (euro->lines[0].text, "Euro");

    /* What is posted only: February is not there. */
    LedgerQuery posted {m_accounts["1930"], "2025-01-01", "2025-12-31"};
    posted.posted_only = true;
    auto books {m_company->ledger (posted)};
    ASSERT_TRUE (books.has_value ());
    EXPECT_EQ (books->lines.size (), 3u);
    EXPECT_EQ (books->closing, "2450.00");
    auto balance {m_company->trial_balance ("2025-01-01", "2025-12-31", true)};
    ASSERT_TRUE (balance.has_value ());
    EXPECT_EQ (balance->debit, "2550.00");
    for (const auto& row : balance->rows)
    {
        if (row.number == "5010")
        {
            EXPECT_EQ (row.closing, "400.00");
        }
    }
    EXPECT_EQ (m_company->trial_balance ("2025-01-01", "2025-12-31")->debit,
               "2950.00");

    /* The whole book, in pages of three lines: the accounts in the order
     * of the chart, an account that does not fit going on on the next. */
    GeneralLedgerQuery whole {"2025-01-01", "2025-12-31", 3, ""};
    std::vector<std::pair<std::string, LedgerLine>> lines;
    std::map<std::string, std::string> closing;
    std::vector<std::string> shape;
    for (int page = 0; page < 10; ++page)
    {
        auto read {m_company->general_ledger (whole)};
        ASSERT_TRUE (read.has_value ()) << code (read);
        EXPECT_EQ (read->currency, "SEK");
        std::string accounts;
        for (const auto& section : read->accounts)
        {
            accounts += section.account.number +
                (section.continued ? "<" : "") + (section.more ? ">" : "") + " ";
            closing[section.account.number] = section.closing;
            for (const auto& line : section.lines)
                lines.emplace_back (section.account.number, line);
        }
        shape.push_back (accounts);
        whole.after = read->next;
        if (read->next.empty ())
            break;
    }
    EXPECT_EQ (shape, (std::vector<std::string> {"1930> ", "1930< 1940 3001 ",
                                                 "5010 "}));
    ASSERT_EQ (lines.size (), 8u);
    /* The balance runs on over the pages, to what the trial balance says. */
    EXPECT_EQ (lines[3].first, "1930");
    EXPECT_EQ (lines[3].second.balance, "2050.00");
    EXPECT_EQ (closing["1930"], "2050.00");
    EXPECT_EQ (closing["1940"], "1150.00");
    EXPECT_EQ (closing["3001"], "-1000.00");
    EXPECT_EQ (closing["5010"], "800.00");
    for (const auto& row : m_company->trial_balance ("2025-01-01", "2025-12-31")
                               ->rows)
        EXPECT_EQ (closing[row.number], row.closing) << row.number;

    /* A period without entries: the accounts are there with what stands
     * on them. And what is posted only. */
    auto march {m_company->general_ledger ({"2025-03-01", "2025-03-31"})};
    ASSERT_TRUE (march.has_value ());
    ASSERT_EQ (march->accounts.size (), 4u);
    for (const auto& section : march->accounts)
    {
        EXPECT_TRUE (section.lines.empty ()) << section.account.number;
        EXPECT_EQ (section.opening, section.closing);
    }
    EXPECT_EQ (march->accounts[0].closing, "2050.00");
    EXPECT_TRUE (march->next.empty ());
    GeneralLedgerQuery only {"2025-01-01", "2025-12-31"};
    only.posted_only = true;
    auto kept {m_company->general_ledger (only)};
    ASSERT_TRUE (kept.has_value ());
    EXPECT_EQ (kept->accounts[0].closing, "2450.00");
    EXPECT_EQ (kept->accounts[0].lines.size (), 3u);

    for (const char* cursor : {"x", "1", ".5", "1.x", "-1.0"})
    {
        whole.after = cursor;
        EXPECT_EQ (code (m_company->general_ledger (whole)), "cursor.invalid")
            << cursor;
    }
    EXPECT_EQ (code (m_company->general_ledger ({"2025-02-01", "2025-01-01"})),
               "date.invalid");
}

/* --- The balance report and the result report ------------------------- */

static LayoutNode
part (const std::string& kind, const std::string& id, bool credit = false,
      std::vector<std::string> ranges = {}, std::vector<std::string> types = {},
      std::vector<LayoutNode> children = {})
{
    LayoutNode node;
    node.kind = kind;
    node.id = id;
    node.title = {{"sv", "sv:" + id}, {"en", "en:" + id}};
    node.credit = credit;
    node.ranges = std::move (ranges);
    node.types = std::move (types);
    node.children = std::move (children);
    return node;
}

/* A layout by account numbers, as the one for BAS is, in small. */
static ReportLayout
numbered_layout ()
{
    return {"numbered",
            {part ("group", "assets", false, {}, {},
                   {part ("accounts", "bank", false, {"19"})}),
             part ("group", "equity-liabilities", true, {}, {},
                   {part ("accounts", "equity", false, {"20-21"}),
                    part ("result", "carried")})},
            {part ("accounts", "income", true, {"30-39"}),
             part ("accounts", "costs", true, {"50-59"}),
             part ("total", "result", true)}};
}

/* The rows of a report, each on a line: easy to compare and to read. */
static std::string
rows_of (const Result<Report>& report)
{
    if (!report)
        return report.error ().code + " " + report.error ().field;
    std::string text;
    for (const auto& row : report->rows)
    {
        text += std::string (static_cast<size_t> (row.level) * 2, ' ') +
            row.kind + " " + (row.number.empty () ? "" : row.number + " ") +
            row.label + ":";
        for (const auto& amount : row.amounts)
            text += " " + amount;
        text += "\n";
    }
    return text;
}


TEST_P (CoreTest, a_report_is_given_whole_or_not_at_all)
{
    ASSERT_TRUE (enter ("2024-12-20", "Försäljning 2024", "3000.00", "1930",
                        "3001"));
    ASSERT_TRUE (enter ("2025-01-10", "Hyra", "400.00", "5010", "1930"));
    ASSERT_TRUE (enter ("2025-01-20", "Försäljning", "1000.00", "1930", "3001"));
    ASSERT_TRUE (enter ("2025-01-25", "Inköp", "150.00", "5010", "1930"));
    ASSERT_TRUE (lock ("2025-01-31"));
    ASSERT_TRUE (enter ("2025-02-03", "Hyra februari", "400.00", "5010", "1930"));

    /* One account: its four entries of the year, whatever the page and
     * the cursor say. One entry more than was allowed, and there is no
     * report. */
    LedgerQuery account {m_accounts["1930"], "2025-01-01", "2025-12-31"};
    account.limit = 1;
    account.after = "not a cursor";
    account.whole = 4;
    auto ledger {m_company->ledger (account)};
    ASSERT_TRUE (ledger.has_value ()) << code (ledger);
    EXPECT_EQ (ledger->lines.size (), 4u);
    EXPECT_EQ (ledger->next, "");
    EXPECT_EQ (ledger->lines.back ().balance, ledger->closing);
    account.whole = 3;
    auto refused {m_company->ledger (account)};
    ASSERT_FALSE (refused.has_value ());
    EXPECT_EQ (refused.error ().code, "report.too-large");
    EXPECT_EQ (refused.error ().field, "to");
    /* A shorter period is what there is to do about it. */
    account.to = "2025-01-31";
    EXPECT_EQ (m_company->ledger (account)->lines.size (), 3u);
    account.posted_only = true;
    account.to = "2025-12-31";
    EXPECT_EQ (m_company->ledger (account)->lines.size (), 3u);

    /* The whole book: eight entries on three accounts, and an account is
     * a line too. */
    GeneralLedgerQuery book {"2025-01-01", "2025-12-31", 1, "not a cursor"};
    book.whole = 11;
    auto all {m_company->general_ledger (book)};
    ASSERT_TRUE (all.has_value ()) << code (all);
    EXPECT_EQ (all->next, "");
    ASSERT_EQ (all->accounts.size (), 3u);
    size_t entries = 0;
    for (const auto& section : all->accounts)
    {
        EXPECT_FALSE (section.continued);
        EXPECT_FALSE (section.more);
        entries += section.lines.size ();
    }
    EXPECT_EQ (entries, 8u);
    book.whole = 10;
    EXPECT_EQ (code (m_company->general_ledger (book)), "report.too-large");
    book.posted_only = true;
    auto posted {m_company->general_ledger (book)};
    ASSERT_TRUE (posted.has_value ()) << code (posted);
    EXPECT_EQ (posted->accounts.size (), 3u);

    /* The vouchers of the year: four of them with two lines each. */
    VoucherQuery list;
    list.from = "2025-01-01";
    list.to = "2025-12-31";
    list.limit = 1;
    list.after = "not a cursor";
    list.whole = 12;
    for (bool by_entry : {false, true})
    {
        list.by_entry = by_entry;
        auto vouchers {m_company->vouchers (list)};
        ASSERT_TRUE (vouchers.has_value ()) << code (vouchers);
        EXPECT_EQ (vouchers->next, "");
        ASSERT_EQ (vouchers->items.size (), 4u);
        EXPECT_EQ (vouchers->items.front ().text, "Hyra");
        EXPECT_EQ (vouchers->items.back ().text, "Hyra februari");
    }
    list.whole = 11;
    auto too_many {m_company->vouchers (list)};
    ASSERT_FALSE (too_many.has_value ());
    EXPECT_EQ (too_many.error ().code, "report.too-large");
    list.posted = true;
    EXPECT_EQ (m_company->vouchers (list)->items.size (), 3u);

    /* In pages, nothing is too large. */
    list.whole = 0;
    list.after = "";
    list.posted = std::nullopt;
    EXPECT_EQ (m_company->vouchers (list)->items.size (), 1u);
}

TEST_P (CoreTest, the_balance_report_balances_and_the_result_report_sums_up)
{
    ASSERT_TRUE (enter ("2024-12-20", "Försäljning 2024", "3000.00", "1930",
                        "3001"));
    ASSERT_TRUE (enter ("2025-01-10", "Hyra", "400.00", "5010", "1930"));
    ASSERT_TRUE (enter ("2025-01-20", "Försäljning", "1000.00", "1930", "3001"));
    ASSERT_TRUE (enter ("2025-02-03", "Hyra februari", "400.00", "5010", "1930"));
    auto layout {numbered_layout ()};
    /* The texts are the company's language's. */
    auto l {[] (const std::string& id) { return test_language + ":" + id; }};

    /* What stood there when the year began, what the year has changed,
     * and what stands there now. What 2024 earned has not been carried to
     * equity: it is the result that the balance report works out. */
    auto balance {m_company->balance_report (layout, {"2025-01-01", "2025-12-31"})};
    ASSERT_TRUE (balance.has_value ()) << code (balance);
    EXPECT_EQ (balance->kind, "balance");
    EXPECT_EQ (balance->layout, "numbered");
    EXPECT_EQ (balance->currency, "SEK");
    ASSERT_EQ (balance->columns.size (), 3u);
    EXPECT_EQ (balance->columns[0].id, "opening");
    EXPECT_EQ (balance->columns[0].from, "");
    EXPECT_EQ (balance->columns[0].to, "2024-12-31");
    EXPECT_EQ (balance->columns[1].id, "period");
    EXPECT_EQ (balance->columns[1].from, "2025-01-01");
    EXPECT_EQ (balance->columns[2].id, "closing");
    EXPECT_EQ (balance->columns[2].to, "2025-12-31");
    EXPECT_EQ (rows_of (balance),
               "heading " + l ("assets") + ": 3000.00 200.00 3200.00\n"
               "  heading " + l ("bank") + ": 3000.00 200.00 3200.00\n"
               "    account 1930 Företagskonto: 3000.00 200.00 3200.00\n"
               "heading " + l ("equity-liabilities") + ": 3000.00 200.00 3200.00\n"
               "  computed " + l ("carried") + ": 3000.00 200.00 3200.00\n");
    EXPECT_EQ (balance->difference,
               (std::vector<std::string> {"0.00", "0.00", "0.00"}));
    EXPECT_EQ (balance->rows[2].account, m_accounts["1930"]);

    /* The result report: income and costs with the sign they are read
     * with, and what they come to. The period, and the year so far. */
    auto result {m_company->result_report (layout, {"2025-02-01", "2025-02-28"})};
    ASSERT_TRUE (result.has_value ()) << code (result);
    EXPECT_EQ (result->kind, "result");
    ASSERT_EQ (result->columns.size (), 2u);
    EXPECT_EQ (result->columns[1].id, "year");
    EXPECT_EQ (result->columns[1].from, "2025-01-01");
    EXPECT_EQ (result->columns[1].to, "2025-02-28");
    EXPECT_TRUE (result->difference.empty ());
    EXPECT_EQ (rows_of (result),
               "heading " + l ("income") + ": 0.00 1000.00\n"
               "  account 3001 Försäljning: 0.00 1000.00\n"
               "heading " + l ("costs") + ": -400.00 -800.00\n"
               "  account 5010 Lokalhyra: -400.00 -800.00\n"
               "total " + l ("result") + ": -400.00 200.00\n");
    ReportQuery compared {"2025-12-01", "2025-12-31", false, true};
    result = m_company->result_report (layout, compared);
    ASSERT_TRUE (result.has_value ());
    ASSERT_EQ (result->columns.size (), 4u);
    EXPECT_EQ (result->columns[2].id, "previous-period");
    EXPECT_EQ (result->columns[2].from, "2024-12-01");
    EXPECT_EQ (result->columns[3].id, "previous-year");
    EXPECT_EQ (result->columns[3].from, "2024-01-01");
    EXPECT_EQ (result->rows.back ().amounts,
               (std::vector<std::string> {"0.00", "200.00", "3000.00",
                                          "3000.00"}));

    /* The year's result is carried to equity. The result report of the
     * year says the same as before, the balance report now has it as
     * equity, and still balances. */
    ASSERT_TRUE (m_company->result_voucher ("2024-12-31", m_accounts["8999"],
                                            m_accounts["2099"], "Årets resultat"));
    result = m_company->result_report (layout, {"2024-01-01", "2024-12-31"});
    EXPECT_EQ (rows_of (result),
               "heading " + l ("income") + ": 3000.00 3000.00\n"
               "  account 3001 Försäljning: 3000.00 3000.00\n"
               "total " + l ("result") + ": 3000.00 3000.00\n");
    balance = m_company->balance_report (layout, {"2025-01-01", "2025-12-31"});
    EXPECT_EQ (rows_of (balance),
               "heading " + l ("assets") + ": 3000.00 200.00 3200.00\n"
               "  heading " + l ("bank") + ": 3000.00 200.00 3200.00\n"
               "    account 1930 Företagskonto: 3000.00 200.00 3200.00\n"
               "heading " + l ("equity-liabilities") + ": 3000.00 200.00 3200.00\n"
               "  heading " + l ("equity") + ": 3000.00 0.00 3000.00\n"
               "    account 2099 Årets resultat: 3000.00 0.00 3000.00\n"
               "  computed " + l ("carried") + ": 0.00 200.00 200.00\n");
    EXPECT_EQ (balance->difference,
               (std::vector<std::string> {"0.00", "0.00", "0.00"}));

    /* What is posted only; and beside it where the year before stood. */
    ASSERT_TRUE (lock ("2025-01-31"));
    ReportQuery posted {"2025-01-01", "2025-12-31", true, true};
    balance = m_company->balance_report (layout, posted);
    ASSERT_TRUE (balance.has_value ());
    EXPECT_TRUE (balance->posted_only);
    ASSERT_EQ (balance->columns.size (), 4u);
    EXPECT_EQ (balance->columns[3].id, "previous-closing");
    EXPECT_EQ (balance->columns[3].to, "2024-12-31");
    EXPECT_EQ (balance->rows[2].amounts,
               (std::vector<std::string> {"3000.00", "600.00", "3600.00",
                                          "3000.00"}));

    EXPECT_EQ (rows_of (m_company->balance_report (layout, {"2025-02-01",
                                                            "2025-01-01"})),
               "date.invalid to");
    EXPECT_EQ (rows_of (m_company->result_report (layout, {"x", "2025-01-01"})),
               "date.invalid from");
}

TEST_P (CoreTest, a_layout_places_every_account_and_follows_the_chart)
{
    /* Costs under a heading of the chart and beside it, and an account
     * that the layout by numbers does not point out. */
    auto heading {m_company->create_account (
        NewAccount {"60", "Övriga kostnader", "expense", "", "", "", true})};
    ASSERT_TRUE (heading.has_value ());
    auto under {m_company->create_account (
        NewAccount {"6010", "Kontorsmaterial", "expense", "", heading->id})};
    ASSERT_TRUE (under.has_value ());
    m_accounts["6010"] = under->id;
    ASSERT_TRUE (enter ("2025-01-10", "Hyra", "400.00", "5010", "1930"));
    ASSERT_TRUE (enter ("2025-01-11", "Pennor", "50.00", "6010", "1930"));
    ASSERT_TRUE (enter ("2025-01-12", "Eget", "7.00", "8999", "1930"));
    auto l {[] (const std::string& id) { return test_language + ":" + id; }};
    auto other {test_language == "sv" ? "Övriga konton" : "Other accounts"};

    /* No account that has anything on it is left out: what the layout
     * does not point out stands under a heading of its own. */
    auto numbered {numbered_layout ()};
    EXPECT_EQ (rows_of (m_company->result_report (numbered, {"2025-01-01",
                                                             "2025-12-31"})),
               "heading " + l ("costs") + ": -400.00 -400.00\n"
               "  account 5010 Lokalhyra: -400.00 -400.00\n"
               "total " + l ("result") + ": -400.00 -400.00\n"
               "heading " + other + ": -57.00 -57.00\n"
               "  account 6010 Kontorsmaterial: -50.00 -50.00\n"
               "  account 8999 Årets resultat: -7.00 -7.00\n");
    /* With a part for the rest, they stand there, before the total. */
    numbered.result.insert (numbered.result.begin () + 2,
                            part ("rest", "others", true));
    auto rows {rows_of (m_company->result_report (numbered, {"2025-01-01",
                                                             "2025-12-31"}))};
    EXPECT_NE (rows.find ("heading " + l ("others") + ": -57.00 -57.00\n"),
               std::string::npos) << rows;
    EXPECT_NE (rows.find ("total " + l ("result") + ": -457.00 -457.00\n"),
               std::string::npos) << rows;

    /* By account type, under the chart's own headings where the accounts
     * have them. */
    auto costs {part ("accounts", "costs", true, {}, {"expense"})};
    costs.chart_headings = true;
    ReportLayout typed {"typed",
                        {part ("accounts", "assets", false, {},
                               {"asset", "bank", "cash", "receivable"}),
                         part ("result", "carried", true)},
                        {costs, part ("total", "result", true)}};
    EXPECT_EQ (rows_of (m_company->result_report (typed, {"2025-01-01",
                                                          "2025-12-31"})),
               "heading " + l ("costs") + ": -457.00 -457.00\n"
               "  account 5010 Lokalhyra: -400.00 -400.00\n"
               "  account 8999 Årets resultat: -7.00 -7.00\n"
               "  heading 60 60 Övriga kostnader: -50.00 -50.00\n"
               "    account 6010 Kontorsmaterial: -50.00 -50.00\n"
               "total " + l ("result") + ": -457.00 -457.00\n");
    auto balance {m_company->balance_report (typed, {"2025-01-01", "2025-12-31"})};
    ASSERT_TRUE (balance.has_value ());
    EXPECT_EQ (balance->rows.back ().kind, "computed");
    EXPECT_EQ (balance->rows.back ().amounts.back (), "-457.00");
    EXPECT_EQ (balance->difference.back (), "0.00");

    /* A layout that the reports cannot be made with is said to be one. */
    auto broken {[&] (auto change)
                 {
                     auto layout {numbered_layout ()};
                     change (layout);
                     auto checked {check_layout (layout)};
                     EXPECT_EQ (code (m_company->result_report (
                                          layout, {"2025-01-01", "2025-12-31"})),
                                checked ? "" : checked.error ().code);
                     return checked ? std::string {"fine"} : checked.error ().code;
                 }};
    using L = ReportLayout;
    EXPECT_EQ (broken ([] (L&) {}), "fine");
    EXPECT_EQ (broken ([] (L& l) { l.id = ""; }), "report-layout.invalid");
    EXPECT_EQ (broken ([] (L& l) { l.result.clear (); }), "report-layout.invalid");
    EXPECT_EQ (broken ([] (L& l) { l.result[0].ranges = {"3x"}; }),
               "report-layout.invalid");
    EXPECT_EQ (broken ([] (L& l) { l.result[0].ranges = {"39-30"}; }),
               "report-layout.invalid");
    EXPECT_EQ (broken ([] (L& l) { l.result[0].ranges = {"3-39"}; }),
               "report-layout.invalid");
    EXPECT_EQ (broken ([] (L& l) { l.result[0].types = {"income"}; }),
               "report-layout.invalid");
    EXPECT_EQ (broken ([] (L& l)
                       {
                           l.result[0].ranges.clear ();
                           l.result[0].types = {"castle"};
                       }), "report-layout.invalid");
    EXPECT_EQ (broken ([] (L& l) { l.result[1].id = "income"; }),
               "report-layout.invalid");
    EXPECT_EQ (broken ([] (L& l) { l.result[0].title.clear (); }),
               "report-layout.invalid");
    EXPECT_EQ (broken ([] (L& l) { l.balance[0].children.clear (); }),
               "report-layout.invalid");
    EXPECT_EQ (broken ([] (L& l) { l.result.push_back (part ("result", "x")); }),
               "report-layout.invalid");
    EXPECT_EQ (broken ([] (L& l) { l.result.push_back (part ("fog", "x")); }),
               "report-layout.invalid");
    EXPECT_EQ (broken ([] (L& l)
                       {
                           l.result.push_back (part ("rest", "x"));
                           l.result.push_back (part ("rest", "y"));
                       }), "report-layout.invalid");
}

/* A voucher is found by what is remembered of it: a word, its number,
 * an amount. */
TEST_P (CoreTest, vouchers_are_searched_by_text_number_and_amount)
{
    ASSERT_TRUE (enter ("2025-01-10", "Hyra januari", "12000.00", "5010", "1930"));
    ASSERT_TRUE (enter ("2025-01-20", "Försäljning ÅÄÖ", "2500.50", "1930", "3001"));
    ASSERT_TRUE (m_company->create_voucher (
        {"2025-01-25", "Diverse", "",
         {{m_accounts["5010"], "400.00", "", "Hyra av släp", "", ""},
          {m_accounts["1930"], "-400.00", "", "", "", ""}}}));
    ASSERT_TRUE (lock ("2025-01-31"));
    ASSERT_TRUE (enter ("2025-02-10", "Hyra februari", "12000.00", "5010", "1930"));
    auto found {[this] (auto set)
                {
                    VoucherQuery query;
                    set (query);
                    auto page {m_company->vouchers (query)};
                    if (!page)
                        return page.error ().code + " " + page.error ().field;
                    std::string texts;
                    for (const auto& voucher : page->items)
                        texts += (texts.empty () ? "" : "|") + voucher.text;
                    return texts;
                }};
    using Q = VoucherQuery;
    /* A word, in the voucher's text or a line's, whatever the case. */
    EXPECT_EQ (found ([] (Q& q) { q.text = "hyra"; }),
               "Hyra januari|Diverse|Hyra februari");
    EXPECT_EQ (found ([] (Q& q) { q.text = "åäö"; }), "Försäljning ÅÄÖ");
    EXPECT_EQ (found ([] (Q& q) { q.text = "släp"; }), "Diverse");
    EXPECT_EQ (found ([] (Q& q) { q.text = "finns inte"; }), "");
    /* The number, with its series or without. */
    EXPECT_EQ (found ([] (Q& q) { q.voucher = "A 2"; }), "Försäljning ÅÄÖ");
    EXPECT_EQ (found ([] (Q& q) { q.voucher = "a2"; }), "Försäljning ÅÄÖ");
    EXPECT_EQ (found ([] (Q& q) { q.voucher = "3"; }), "Diverse");
    EXPECT_EQ (found ([] (Q& q) { q.voucher = "B 2"; }), "");
    EXPECT_EQ (found ([] (Q& q) { q.voucher = "A 9"; }), "");
    EXPECT_EQ (found ([] (Q& q) { q.voucher = "A"; }), "voucher.number-invalid voucher");
    EXPECT_EQ (found ([] (Q& q) { q.voucher = "A-2"; }),
               "voucher.number-invalid voucher");
    /* An amount, on either side. */
    EXPECT_EQ (found ([] (Q& q) { q.amount = "12000"; }),
               "Hyra januari|Hyra februari");
    EXPECT_EQ (found ([] (Q& q) { q.amount = "-2500.50"; }), "Försäljning ÅÄÖ");
    EXPECT_EQ (found ([] (Q& q) { q.amount = "2500.5"; }), "Försäljning ÅÄÖ");
    EXPECT_EQ (found ([] (Q& q) { q.amount = "1"; }), "");
    EXPECT_EQ (found ([] (Q& q) { q.amount = "tolv"; }), "amount.invalid amount");
    /* Together, and with the other ways to narrow the list. */
    EXPECT_EQ (found ([] (Q& q)
                      {
                          q.text = "hyra";
                          q.amount = "12000.00";
                          q.posted = false;
                      }), "Hyra februari");
    EXPECT_EQ (found ([] (Q& q)
                      {
                          q.text = "hyra";
                          q.descending = true;
                          q.limit = 2;
                      }), "Hyra februari|Diverse");
}

/* The journal is the book in the order of entry, whatever the dates. */
TEST_P (CoreTest, vouchers_are_listed_in_the_order_they_were_entered)
{
    ASSERT_TRUE (enter ("2025-03-10", "Tredje dagen, först", "1.00", "5010",
                        "1930"));
    ASSERT_TRUE (enter ("2025-01-10", "Första dagen, sedan", "2.00", "5010",
                        "1930"));
    ASSERT_TRUE (enter ("2025-02-10", "Andra dagen, sist", "3.00", "5010",
                        "1930"));
    auto texts {[this] (VoucherQuery query)
                {
                    std::vector<std::string> all;
                    for (int page = 0; page < 10; ++page)
                    {
                        auto read {m_company->vouchers (query)};
                        for (const auto& voucher : read->items)
                            all.push_back (voucher.text.substr (0, 6));
                        query.after = read->next;
                        if (read->next.empty ())
                            break;
                    }
                    return all;
                }};
    using Texts = std::vector<std::string>;
    VoucherQuery query;
    query.limit = 2;
    EXPECT_EQ (texts (query), (Texts {"Först", "Andra ", "Tredje"}));
    query.by_entry = true;
    EXPECT_EQ (texts (query), (Texts {"Tredje", "Först", "Andra "}));
    query.descending = true;
    EXPECT_EQ (texts (query), (Texts {"Andra ", "Först", "Tredje"}));
    query.from = "2025-02-01";
    EXPECT_EQ (texts (query), (Texts {"Andra ", "Tredje"}));
}

/* --- The registers ---------------------------------------------------- */

/* The identities of the vouchers of a list, read to its end in pages of
 * @a limit. */
static std::vector<std::string>
all_pages (Company& company, VoucherQuery query, int limit)
{
    query.limit = limit;
    query.after.clear ();
    std::vector<std::string> ids;
    for (int pages = 0; pages < 100000; ++pages)
    {
        auto page {company.vouchers (query)};
        if (!page)
        {
            ADD_FAILURE () << page.error ().code;
            break;
        }
        EXPECT_LE (page->items.size (), static_cast<size_t> (limit));
        for (const auto& item : page->items)
            ids.push_back (item.id);
        if (page->next.empty ())
            break;
        EXPECT_FALSE (page->items.empty ());
        query.after = page->next;
    }
    return ids;
}

/* The ways a list is asked for: both orders, both directions, and what
 * it may be narrowed to. */
static std::vector<VoucherQuery>
ways_to_list (const std::string& account)
{
    std::vector<VoucherQuery> ways;
    for (bool by_entry : {false, true})
        for (bool descending : {false, true})
        {
            VoucherQuery plain;
            plain.by_entry = by_entry;
            plain.descending = descending;
            ways.push_back (plain);
            auto spring {plain};
            spring.from = "2025-02-10";
            spring.to = "2025-04-20";
            ways.push_back (spring);
            auto early {plain};
            early.to = "2025-01-31";
            ways.push_back (early);
            auto late {plain};
            late.from = "2025-03-01";
            ways.push_back (late);
            auto posted {plain};
            posted.posted = true;
            ways.push_back (posted);
            auto preliminary {plain};
            preliminary.posted = false;
            preliminary.from = "2025-02-01";
            ways.push_back (preliminary);
            auto on_account {plain};
            on_account.account = account;
            ways.push_back (on_account);
        }
    return ways;
}

/* A list read one voucher at a time is the list read in one piece, and
 * read backwards it is the same list from the other end. */
static void
expect_whole_lists (Company& company, const std::string& account)
{
    for (const auto& way : ways_to_list (account))
    {
        auto whole {all_pages (company, way, 1000)};
        EXPECT_EQ (all_pages (company, way, 1), whole);
        EXPECT_EQ (all_pages (company, way, 3), whole);
        auto other_way {way};
        other_way.descending = !way.descending;
        auto backwards {all_pages (company, other_way, 1000)};
        std::reverse (backwards.begin (), backwards.end ());
        EXPECT_EQ (backwards, whole);
    }
}

TEST_P (CoreTest, a_list_read_in_small_pages_is_the_whole_list)
{
    /* Dated in another order than entered, several on one day. */
    const char* dates[] {"2025-03-14", "2025-01-10", "2025-01-10", "2025-02-27",
                         "2025-01-02", "2025-04-30", "2025-02-27", "2025-01-10",
                         "2025-05-05", "2025-03-01", "2025-02-10", "2025-04-20"};
    int number = 0;
    for (auto date : dates)
    {
        auto on_sales {++number % 3 == 0};
        ASSERT_TRUE (enter (date, "Nummer " + std::to_string (number), "10.00",
                            on_sales ? "1930" : "5010",
                            on_sales ? "3001" : "1930"));
    }
    expect_whole_lists (*m_company, m_accounts["3001"]);

    /* The same when some of them are posted, and after the books have
     * been read from the storage. */
    ASSERT_TRUE (lock ("2025-02-28"));
    expect_whole_lists (*m_company, m_accounts["3001"]);
    reopen ();
    expect_whole_lists (*m_company, m_accounts["3001"]);

    /* By date, vouchers of one day are in the order they were entered. */
    VoucherQuery january;
    january.from = "2025-01-10";
    january.to = "2025-01-10";
    auto same_day {m_company->vouchers (january)};
    ASSERT_TRUE (same_day.has_value ());
    ASSERT_EQ (same_day->items.size (), 3u);
    EXPECT_EQ (same_day->items[0].text, "Nummer 2");
    EXPECT_EQ (same_day->items[1].text, "Nummer 3");
    EXPECT_EQ (same_day->items[2].text, "Nummer 8");
}

TEST_P (CoreTest, a_list_goes_on_though_its_vouchers_change_between_the_pages)
{
    std::vector<Voucher> made;
    for (int day = 1; day <= 6; ++day)
    {
        auto voucher {enter ("2025-01-1" + std::to_string (day),
                             "Dag " + std::to_string (day), "10.00", "5010",
                             "1930")};
        ASSERT_TRUE (voucher.has_value ());
        made.push_back (*voucher);
    }
    auto texts {[] (const Page<Voucher>& page)
                {
                    std::vector<std::string> result;
                    for (const auto& item : page.items)
                        result.push_back (item.text);
                    return result;
                }};
    using Texts = std::vector<std::string>;

    VoucherQuery query;
    query.limit = 2;
    auto first {m_company->vouchers (query)};
    ASSERT_TRUE (first.has_value ());
    EXPECT_EQ (texts (*first), (Texts {"Dag 1", "Dag 2"}));
    query.after = first->next;

    /* The voucher that the cursor is the place of is deleted: the place
     * is still a place. */
    ASSERT_TRUE (m_company->delete_voucher (made[1].id, made[1].etag));
    auto second {m_company->vouchers (query)};
    ASSERT_TRUE (second.has_value ());
    EXPECT_EQ (texts (*second), (Texts {"Dag 3", "Dag 4"}));

    /* One that was read is dated after the cursor and comes again, where
     * it now is; one that was to come is dated before it and is passed. */
    NewVoucher moved {"2025-01-25", "Dag 1, flyttad", "", made[0].lines};
    ASSERT_TRUE (m_company->update_voucher (made[0].id, moved, made[0].etag));
    NewVoucher earlier {"2025-01-05", "Dag 6, flyttad", "", made[5].lines};
    ASSERT_TRUE (m_company->update_voucher (made[5].id, earlier, made[5].etag));
    query.after = second->next;
    auto third {m_company->vouchers (query)};
    ASSERT_TRUE (third.has_value ());
    EXPECT_EQ (texts (*third), (Texts {"Dag 5", "Dag 1, flyttad"}));
    EXPECT_TRUE (third->next.empty ());

    /* A change that is refused leaves the list as it was. */
    auto day_three {m_company->voucher (made[2].id)};
    ASSERT_TRUE (day_three.has_value ());
    NewVoucher lopsided {"2025-02-20", "Går inte", "", day_three->lines};
    lopsided.lines[0].amount = "11.00";
    EXPECT_FALSE (m_company->update_voucher (made[2].id, lopsided,
                                             day_three->etag));
    EXPECT_FALSE (m_company->update_voucher (made[2].id, moved, "\"old\""));
    VoucherQuery all;
    auto listed {m_company->vouchers (all)};
    ASSERT_TRUE (listed.has_value ());
    EXPECT_EQ (texts (*listed), (Texts {"Dag 6, flyttad", "Dag 3", "Dag 4",
                                        "Dag 5", "Dag 1, flyttad"}));
    expect_whole_lists (*m_company, m_accounts["1930"]);
}

TEST_P (CoreTest, the_sums_follow_what_is_entered_posted_and_corrected)
{
    auto row {[this] (const std::string& from, const std::string& to,
                      bool posted_only, const std::string& number)
              -> std::string
              {
                  auto balance {m_company->trial_balance (from, to, posted_only)};
                  if (!balance)
                      return balance.error ().code;
                  for (const auto& found : balance->rows)
                      if (found.number == number)
                          return found.opening + " " + found.debit + " " +
                              found.credit + " " + found.closing;
                  return "-";
              }};
    auto rent {enter ("2025-01-15", "Hyra", "8000.00", "5010", "1930")};
    ASSERT_TRUE (rent.has_value ());
    ASSERT_TRUE (enter ("2025-01-20", "Faktura", "12500.00", "1930", "3001"));
    ASSERT_TRUE (enter ("2025-02-03", "Hyra", "8000.00", "5010", "1930"));

    /* Nothing is posted yet. */
    EXPECT_EQ (row ("2025-01-01", "2025-01-31", false, "1930"),
               "0.00 12500.00 8000.00 4500.00");
    EXPECT_EQ (row ("2025-01-01", "2025-01-31", true, "1930"), "-");
    EXPECT_EQ (row ("2025-02-01", "2025-02-28", false, "1930"),
               "4500.00 0.00 8000.00 -3500.00");
    /* An expense account opens with what the year has come to. */
    EXPECT_EQ (row ("2025-02-01", "2025-02-28", false, "5010"),
               "8000.00 8000.00 0.00 16000.00");

    /* January is posted: the same lines, now among the posted. */
    ASSERT_TRUE (lock ("2025-01-31"));
    EXPECT_EQ (row ("2025-01-01", "2025-01-31", true, "1930"),
               "0.00 12500.00 8000.00 4500.00");
    EXPECT_EQ (row ("2025-02-01", "2025-02-28", true, "1930"),
               "4500.00 0.00 0.00 4500.00");
    EXPECT_EQ (row ("2025-02-01", "2025-02-28", false, "1930"),
               "4500.00 0.00 8000.00 -3500.00");

    /* The rent of January is corrected, with a copy to put right: three
     * vouchers have something to say about the account now. */
    auto fixed {m_company->correct (rent->id, {"2025-02-10", "Fel belopp", true})};
    ASSERT_TRUE (fixed.has_value ()) << fixed.error ().code;
    ASSERT_TRUE (fixed->replacement.has_value ());
    EXPECT_EQ (row ("2025-02-01", "2025-02-28", false, "1930"),
               "4500.00 8000.00 16000.00 -3500.00");
    /* The copy is put right, and what is not wanted is deleted. */
    auto copy {*fixed->replacement};
    NewVoucher right {copy.date, copy.text, "", copy.lines};
    right.lines[0].amount = "8500.00";
    right.lines[1].amount = "-8500.00";
    ASSERT_TRUE (m_company->update_voucher (copy.id, right, copy.etag));
    EXPECT_EQ (row ("2025-02-01", "2025-02-28", false, "1930"),
               "4500.00 8000.00 16500.00 -4000.00");
    auto changed {m_company->voucher (copy.id)};
    ASSERT_TRUE (changed.has_value ());
    ASSERT_TRUE (m_company->delete_voucher (copy.id, changed->etag));
    EXPECT_EQ (row ("2025-02-01", "2025-02-28", false, "1930"),
               "4500.00 8000.00 8000.00 4500.00");

    /* And the same from the storage. */
    reopen ();
    EXPECT_EQ (row ("2025-02-01", "2025-02-28", false, "1930"),
               "4500.00 8000.00 8000.00 4500.00");
    EXPECT_EQ (row ("2025-02-01", "2025-02-28", true, "1930"),
               "4500.00 0.00 0.00 4500.00");
}

/* Whatever is done to the books, and in whatever order, the registers
 * answer as the books do. The process checks every answer both ways (see
 * the environment above) and ends if they differ; what is asserted here
 * besides is that the lists hang together. */
TEST_P (CoreTest, the_registers_follow_whatever_is_done)
{
    std::mt19937 random {20261210};
    auto pick {[&random] (int from, int to)
               { return std::uniform_int_distribution<int> {from, to}(random); }};
    const std::vector<std::string> numbers {"1930", "3001", "5010", "2099"};
    auto a_date {[&] (int first_month)
                 {
                     char text[16];
                     g_snprintf (text, sizeof text, "2025-%02d-%02d",
                                 pick (first_month, 12), pick (1, 28));
                     return std::string {text};
                 }};
    auto an_amount {[&] { return std::to_string (pick (1, 90000)) + ".00"; }};

    std::vector<std::string> open;   /* Not posted. */
    std::vector<std::string> posted; /* Posted and not corrected. */
    int open_month = 1;              /* The first month that is not posted. */
    int entered = 0;
    auto ask {[&]
              {
                  /* A few questions of the kinds that the registers
                   * answer, with whatever comes up. */
                  VoucherQuery query;
                  query.by_entry = pick (0, 1) == 1;
                  query.descending = pick (0, 1) == 1;
                  query.limit = pick (1, 7);
                  if (pick (0, 2) == 0)
                      query.from = a_date (1);
                  if (pick (0, 2) == 0)
                      query.to = a_date (1);
                  if (pick (0, 3) == 0)
                      query.posted = pick (0, 1) == 1;
                  if (pick (0, 4) == 0)
                      query.account = m_accounts[numbers[static_cast<size_t> (
                          pick (0, 3))]];
                  auto page {m_company->vouchers (query)};
                  ASSERT_TRUE (page.has_value ()) << page.error ().code;
                  if (!page->next.empty ())
                  {
                      query.after = page->next;
                      ASSERT_TRUE (m_company->vouchers (query).has_value ());
                  }
                  auto from {a_date (1)};
                  auto to {a_date (1)};
                  if (to < from)
                      std::swap (from, to);
                  ASSERT_TRUE (m_company->trial_balance (from, to, pick (0, 1) == 1)
                                   .has_value ());
              }};

    for (int step = 0; step < 160; ++step)
    {
        auto what {pick (1, 100)};
        if (what <= 50 || open.empty ())
        {
            auto debit {numbers[static_cast<size_t> (pick (0, 3))]};
            auto credit {numbers[static_cast<size_t> (pick (0, 3))]};
            auto made {enter (a_date (open_month),
                              "Steg " + std::to_string (++entered), an_amount (),
                              debit, credit)};
            ASSERT_TRUE (made.has_value ()) << made.error ().code;
            open.push_back (made->id);
        }
        else if (what <= 70)
        {
            /* Another date, another amount. */
            auto at {static_cast<size_t> (pick (0, static_cast<int> (open.size ()) - 1))};
            auto was {m_company->voucher (open[at])};
            ASSERT_TRUE (was.has_value ());
            NewVoucher now {a_date (open_month), was->text + "*", "", was->lines};
            auto amount {an_amount ()};
            now.lines[0].amount = amount;
            now.lines[1].amount = "-" + amount;
            auto changed {m_company->update_voucher (was->id, now, was->etag)};
            ASSERT_TRUE (changed.has_value ()) << changed.error ().code;
        }
        else if (what <= 82)
        {
            auto at {static_cast<size_t> (pick (0, static_cast<int> (open.size ()) - 1))};
            auto was {m_company->voucher (open[at])};
            ASSERT_TRUE (was.has_value ());
            ASSERT_TRUE (m_company->delete_voucher (was->id, was->etag));
            open.erase (open.begin () + static_cast<std::ptrdiff_t> (at));
        }
        else if (what <= 90 && open_month <= 10)
        {
            /* The first open month is posted. */
            char date[16];
            g_snprintf (date, sizeof date, "2025-%02d-28", open_month);
            auto locked {lock (date)};
            ASSERT_TRUE (locked.has_value ()) << locked.error ().code;
            ++open_month;
            std::vector<std::string> still_open;
            for (const auto& id : open)
            {
                auto voucher {m_company->voucher (id)};
                ASSERT_TRUE (voucher.has_value ());
                (voucher->posted ? posted : still_open).push_back (id);
            }
            open = std::move (still_open);
        }
        else if (!posted.empty ())
        {
            auto at {static_cast<size_t> (pick (0, static_cast<int> (posted.size ()) - 1))};
            auto fixed {m_company->correct (
                posted[at], {a_date (open_month), "Fel", pick (0, 1) == 1})};
            ASSERT_TRUE (fixed.has_value ()) << fixed.error ().code;
            open.push_back (fixed->correction.id);
            if (fixed->replacement)
                open.push_back (fixed->replacement->id);
            posted.erase (posted.begin () + static_cast<std::ptrdiff_t> (at));
        }
        ask ();
        if (step == 80)
        {
            reopen ();
            ask ();
        }
    }
    EXPECT_GT (entered, 40);
    EXPECT_GT (open_month, 2);
    expect_whole_lists (*m_company, m_accounts["1930"]);
}

/* A change that the registers are not told of is one that the program
 * got wrong. What can be seen is seen: a place in the list that is not
 * the voucher's, and books with another number of transactions than the
 * registers have. Then the books answer, and the registers are built
 * anew; a process that checks its registers ends instead. */
TEST_P (CoreTest, registers_that_were_not_told_are_found_out)
{
    auto one {enter ("2025-01-10", "Ett", "10.00", "5010", "1930")};
    auto two {enter ("2025-01-11", "Två", "20.00", "5010", "1930")};
    auto three {enter ("2025-01-12", "Tre", "30.00", "5010", "1930")};
    ASSERT_TRUE (one && two && three);
    auto texts {[this]
                {
                    std::vector<std::string> result;
                    VoucherQuery all;
                    auto page {m_company->vouchers (all)};
                    if (!page)
                        return std::vector<std::string> {page.error ().code};
                    for (const auto& item : page->items)
                        result.push_back (item.text);
                    return result;
                }};
    using Texts = std::vector<std::string>;
    ASSERT_EQ (texts (), (Texts {"Ett", "Två", "Tre"}));

    /* Change a voucher with the engine, and take the note of it before
     * the command layer does. */
    auto book {qof_session_get_book (gnc_get_current_session ())};
    auto behind_the_back {[book] (const std::string& id,
                                  const std::function<void (Transaction*)>& change)
                          {
                              GncGUID guid;
                              ASSERT_TRUE (string_to_guid (id.c_str (), &guid));
                              auto trans {xaccTransLookup (&guid, book)};
                              ASSERT_NE (trans, nullptr);
                              xaccTransBeginEdit (trans);
                              change (trans);
                              xaccTransCommitEdit (trans);
                              gnc_se_take_touched (book);
                          }};
    auto to_march {[] (Transaction* trans)
                   {
                       GDate date;
                       g_date_clear (&date, 1);
                       g_date_set_dmy (&date, 1, G_DATE_MARCH, 2025);
                       xaccTransSetDatePostedGDate (trans, date);
                   }};
    auto to_april {[] (Transaction* trans)
                   {
                       GDate date;
                       g_date_clear (&date, 1);
                       g_date_set_dmy (&date, 1, G_DATE_APRIL, 2025);
                       xaccTransSetDatePostedGDate (trans, date);
                   }};
    auto remove {[] (Transaction* trans) { xaccTransDestroy (trans); }};

    /* A process that checks ends at the first answer that is wrong. */
    behind_the_back (one->id, to_march);
    g_setenv ("GCSE_CHECK_REGISTERS", "1", TRUE);
    EXPECT_DEATH (texts (), "not the same");

    /* One that does not check answers from the books. */
    g_unsetenv ("GCSE_CHECK_REGISTERS");
    EXPECT_EQ (texts (), (Texts {"Två", "Tre", "Ett"}));
    /* The registers have been built anew, and are right again. */
    g_setenv ("GCSE_CHECK_REGISTERS", "1", TRUE);
    EXPECT_EQ (texts (), (Texts {"Två", "Tre", "Ett"}));
    auto january {m_company->trial_balance ("2025-01-01", "2025-01-31")};
    ASSERT_TRUE (january.has_value ());
    EXPECT_EQ (january->debit, "50.00");

    /* A voucher that is gone: the books have one transaction less. */
    behind_the_back (two->id, remove);
    EXPECT_DEATH (texts (), "not the same");
    g_unsetenv ("GCSE_CHECK_REGISTERS");
    january = m_company->trial_balance ("2025-01-01", "2025-01-31");
    ASSERT_TRUE (january.has_value ());
    EXPECT_EQ (january->debit, "30.00");
    EXPECT_EQ (texts (), (Texts {"Tre", "Ett"}));

    /* And so every time, not only the first. */
    behind_the_back (three->id, to_april);
    EXPECT_EQ (texts (), (Texts {"Ett", "Tre"}));
    g_setenv ("GCSE_CHECK_REGISTERS", "1", TRUE);
    EXPECT_EQ (texts (), (Texts {"Ett", "Tre"}));
}

TEST_P (CoreTest, a_fiscal_year_gets_its_result_and_is_closed)
{
    ASSERT_TRUE (enter ("2025-03-10", "Hyra", "400.00", "5010", "1930"));
    ASSERT_TRUE (enter ("2025-06-20", "Försäljning", "1000.00", "1930", "3001"));

    EXPECT_EQ (code (m_company->define_fiscal_year ("2025-01-01", "2027-12-31")),
               "fiscal-year.refused");
    auto year {m_company->define_fiscal_year ("2025-01-01", "2025-12-31")};
    ASSERT_TRUE (year.has_value ()) << code (year);
    EXPECT_EQ (year->key, "2025");
    EXPECT_FALSE (year->closed);
    ASSERT_EQ (m_company->fiscal_years ()->size (), 1u);

    EXPECT_EQ (code (m_company->result_voucher ("2025-06-30", m_accounts["1930"],
                                                m_accounts["2099"], "Årets resultat")),
               "result.account-invalid");
    EXPECT_EQ (code (m_company->result_voucher ("2025-06-30", m_accounts["8999"],
                                                m_accounts["1930"],
                                                "Årets resultat")),
               "result.account-invalid");
    auto result {m_company->result_voucher ("2025-06-30", m_accounts["8999"],
                                            m_accounts["2099"],
                                            "Årets resultat 2025")};
    ASSERT_TRUE (result.has_value ()) << code (result);
    EXPECT_EQ (result->date, "2025-12-31");
    EXPECT_EQ (result->text, "Årets resultat 2025");
    ASSERT_EQ (result->lines.size (), 2u);
    /* A profit of 600: debit on the result account, credit to equity. */
    EXPECT_EQ (result->lines[0].account_number, "8999");
    EXPECT_EQ (result->lines[0].amount, "600.00");
    EXPECT_EQ (result->lines[1].account_number, "2099");
    EXPECT_EQ (result->lines[1].amount, "-600.00");
    EXPECT_EQ (code (m_company->result_voucher ("2025-06-30", m_accounts["8999"],
                                                m_accounts["2099"],
                                                "Årets resultat")),
               "result.nothing-to-enter");

    auto closed {m_company->close_fiscal_year ("2025-06-30")};
    ASSERT_TRUE (closed.has_value ()) << code (closed);
    EXPECT_EQ (closed->date, "2025-12-31");
    EXPECT_EQ (closed->posted, 3);
    auto years {*m_company->fiscal_years ()};
    ASSERT_GE (years.size (), 1u);
    EXPECT_TRUE (years[0].closed);
    EXPECT_EQ (years[0].closed_by, "anna");
    EXPECT_EQ (m_company->info ()->lock_date, "2025-12-31");
    EXPECT_TRUE (m_company->verify ()->empty ());
}

TEST_P (CoreTest, the_process_has_the_companys_language)
{
    auto info {*m_company->info ()};
    EXPECT_EQ (info.language, test_language);
    EXPECT_EQ (info.deferral, "month");
    EXPECT_EQ (info.default_series, "A");

    /* The texts that the engine writes into the history are in it. */
    ASSERT_TRUE (enter ("2025-01-10", "Hyra", "100.00", "5010", "1930"));
    ASSERT_TRUE (lock ("2025-01-31"));
    auto last {m_company->history (1000)->items.back ()};
    EXPECT_EQ (last.type, "lock");
    if (test_language == "sv")
        EXPECT_NE (last.text.find ("Boken bokfördes till och med 2025-01-31"),
                   std::string::npos) << last.text;
    else
        EXPECT_NE (last.text.find ("The book was posted through 2025-01-31"),
                   std::string::npos) << last.text;

    /* A company in another language cannot be made or opened here. */
    m_company.reset ();
    auto other {"sqlite3://" + std::string {m_dir} + "/other.gnucash"};
    EXPECT_EQ (code (Company::create (other, {"X", "", "SEK", 1, 1, "tlh"})),
               "company.language-unknown");
    EXPECT_EQ (code (Company::create (
                         other, {"X", "", "SEK", 1, 1,
                                 test_language == "sv" ? "en" : "sv"})),
               "company.language-mismatch");
    /* The process can be set up again while no company is open, not
     * while one is. */
    EXPECT_EQ (code (init_process ({test_language, "Europe/Stockholm"})), "");
    ASSERT_NO_FATAL_FAILURE (reopen ());
    EXPECT_EQ (code (init_process ({test_language, "Europe/Stockholm"})),
               "process.busy");
}

TEST_P (CoreTest, the_companys_details_and_series_are_changed)
{
    auto all {m_company->series ()};
    ASSERT_TRUE (all.has_value ());
    ASSERT_EQ (all->size (), 1u);
    EXPECT_EQ ((*all)[0].code, "A");
    EXPECT_TRUE ((*all)[0].is_default);

    EXPECT_EQ (code (m_company->add_series ({"", "Tom", "fiscal-year"})),
               "series.code-invalid");
    EXPECT_EQ (code (m_company->add_series ({"A-1", "Tecken", "fiscal-year"})),
               "series.code-invalid");
    EXPECT_EQ (code (m_company->add_series ({"B", "Bank", "weekly"})),
               "series.period-type-unknown");
    EXPECT_EQ (code (m_company->add_series ({"A", "Igen", "fiscal-year"})),
               "series.exists");
    auto bank {m_company->add_series ({"B", "Bankhändelser", "continuous"})};
    ASSERT_TRUE (bank.has_value ()) << code (bank);
    EXPECT_FALSE (bank->is_default);
    EXPECT_EQ (bank->period_type, "continuous");
    all = m_company->series ();
    ASSERT_EQ (all->size (), 2u);
    EXPECT_EQ ((*all)[0].code, "A");
    EXPECT_EQ ((*all)[1].code, "B");

    auto info {*m_company->info ()};
    CompanyChange change;
    change.name = "Testbolaget i Kungälv AB";
    change.default_series = "B";
    change.deferral = "quarter";
    EXPECT_EQ (code (m_company->update_company (change, "stale")), "conflict");
    CompanyChange bad;
    bad.name = "";
    EXPECT_EQ (code (m_company->update_company (bad, info.etag)),
               "company.name-missing");
    bad = {};
    bad.default_series = "Z";
    EXPECT_EQ (code (m_company->update_company (bad, info.etag)),
               "series.not-found");
    bad = {};
    bad.deferral = "year";
    EXPECT_EQ (code (m_company->update_company (bad, info.etag)),
               "company.deferral-unknown");
    auto updated {m_company->update_company (change, info.etag)};
    ASSERT_TRUE (updated.has_value ()) << code (updated);
    EXPECT_EQ (updated->name, "Testbolaget i Kungälv AB");
    EXPECT_EQ (updated->default_series, "B");
    EXPECT_EQ (updated->deferral, "quarter");
    EXPECT_NE (updated->etag, info.etag);
    EXPECT_EQ (code (m_company->update_company (change, info.etag)), "conflict");

    /* A voucher goes into the default series unless it names another. */
    auto in_b {enter ("2025-01-10", "I serie B", "100.00", "5010", "1930")};
    ASSERT_TRUE (in_b.has_value ());
    EXPECT_EQ (in_b->series, "B");
    auto in_a {m_company->create_voucher (
        {"2025-01-11", "I serie A", "A",
         {{m_accounts["5010"], "50.00"}, {m_accounts["1930"], "-50.00"}}})};
    ASSERT_TRUE (in_a.has_value ()) << code (in_a);
    EXPECT_EQ (in_a->series, "A");
    ASSERT_TRUE (lock ("2025-01-31"));
    EXPECT_EQ (m_company->voucher (in_b->id)->voucher, "B 1");
    EXPECT_EQ (m_company->voucher (in_a->id)->voucher, "A 1");

    ASSERT_NO_FATAL_FAILURE (reopen ());
    EXPECT_EQ (m_company->info ()->name, "Testbolaget i Kungälv AB");
    EXPECT_EQ (m_company->info ()->default_series, "B");
    EXPECT_EQ (m_company->series ()->size (), 2u);
    EXPECT_TRUE (m_company->verify ()->empty ());
}

/* A lock cannot be undone, so it is refused when what it would post is
 * no longer what the plan showed. */
TEST_P (CoreTest, a_lock_is_made_with_the_plan_that_was_looked_at)
{
    ASSERT_TRUE (enter ("2025-01-10", "Hyra", "100.00", "5010", "1930"));
    auto plan {m_company->plan_lock ("2025-01-31")};
    ASSERT_TRUE (plan.has_value ());
    EXPECT_EQ (plan->total, 1);
    EXPECT_FALSE (plan->etag.empty ());

    /* Someone else enters a voucher in the period meanwhile. */
    ASSERT_TRUE (enter ("2025-01-20", "Försäljning", "500.00", "1930", "3001"));
    EXPECT_EQ (code (m_company->lock_through ("2025-01-31", plan->etag)),
               "conflict");
    EXPECT_EQ (code (m_company->lock_through ("2025-01-31", "")), "conflict");
    EXPECT_EQ (m_company->info ()->lock_date, "");

    auto again {m_company->plan_lock ("2025-01-31")};
    ASSERT_TRUE (again.has_value ());
    EXPECT_EQ (again->total, 2);
    EXPECT_NE (again->etag, plan->etag);
    auto locked {m_company->lock_through ("2025-01-31", again->etag)};
    ASSERT_TRUE (locked.has_value ()) << code (locked);
    EXPECT_EQ (locked->posted, 2);

    /* A check that finds nothing adds nothing to the history. */
    auto before {m_company->history (1000)->items.size ()};
    EXPECT_TRUE (m_company->verify ()->empty ());
    EXPECT_EQ (m_company->history (1000)->items.size (), before);
    EXPECT_FALSE (m_company->needs_reload ());
    EXPECT_EQ (m_company->overdue ()->cash, 0);

    /* Opening with the lock broken, as after a crash, works on a company
     * that is not locked too. */
    m_company.reset ();
    auto opened {Company::open (m_uri, {true})};
    ASSERT_TRUE (opened.has_value ()) << code (opened);
    m_company = std::move (*opened);
    EXPECT_EQ (m_company->info ()->lock_date, "2025-01-31");
}

/* SQLite and XML always; PostgreSQL too when a server is at hand
 * (GCSE_PG_URL, set by util/se/pg-env). */
TEST_P (CoreTest, voucher_templates_are_checked_kept_and_hold_their_accounts)
{
    add_account ("2640", "Ingående moms", "asset");
    auto heading {m_company->create_account (
        NewAccount {"19", "Kassa och bank", "asset", "", "", "", true})};
    ASSERT_TRUE (heading.has_value ());
    auto line {[this] (const std::string& number, const std::string& side,
                       const std::string& share, const std::string& value,
                       const std::string& text = "")
               {
                   return TemplateLine {m_accounts[number], side, share, value,
                                        text, "", ""};
               }};
    NewVoucherTemplate purchase {
        "Inköp 25 % moms", "Inköp; 100 % | två  blanksteg", "",
        {line ("1930", "credit", "percent", "100.00"),
         line ("2640", "debit", "percent", "20"),
         line ("5010", "debit", "rest", "7", "Lokal åäö")}};

    EXPECT_TRUE (m_company->templates ()->empty ());
    auto made {m_company->create_template (purchase)};
    ASSERT_TRUE (made.has_value ()) << made.error ().code;
    EXPECT_EQ (made->id.size (), 32u);
    EXPECT_EQ (made->name, "Inköp 25 % moms");
    EXPECT_EQ (made->text, "Inköp; 100 % | två  blanksteg");
    EXPECT_EQ (made->series, "");
    ASSERT_EQ (made->lines.size (), 3u);
    EXPECT_EQ (made->lines[0].account, m_accounts["1930"]);
    EXPECT_EQ (made->lines[0].account_number, "1930");
    EXPECT_EQ (made->lines[0].account_name, "Företagskonto");
    EXPECT_EQ (made->lines[0].side, "credit");
    EXPECT_EQ (made->lines[0].share, "percent");
    EXPECT_EQ (made->lines[0].value, "100");
    EXPECT_EQ (made->lines[1].side, "debit");
    EXPECT_EQ (made->lines[1].value, "20");
    /* The rest line has neither side nor value, whatever was sent. */
    EXPECT_EQ (made->lines[2].share, "rest");
    EXPECT_EQ (made->lines[2].side, "");
    EXPECT_EQ (made->lines[2].value, "");
    EXPECT_EQ (made->lines[2].text, "Lokal åäö");
    EXPECT_FALSE (made->etag.empty ());

    auto with {[&purchase] (auto change)
               {
                   auto changed {purchase};
                   changed.name = "En annan";
                   change (changed);
                   return changed;
               }};
    auto refused {[this] (const NewVoucherTemplate& wanted)
                  {
                      auto result {m_company->create_template (wanted)};
                      return result ? std::string {"accepted"}
                                    : result.error ().code + " " +
                                          result.error ().field;
                  }};
    using T = NewVoucherTemplate;
    EXPECT_EQ (refused (with ([] (T& t) { t.name = ""; })),
               "template.name-missing name");
    EXPECT_EQ (refused (with ([] (T& t) { t.name = std::string (61, 'x'); })),
               "template.name-invalid name");
    EXPECT_EQ (refused (with ([] (T& t) { t.name = "Hyra "; })),
               "template.name-invalid name");
    EXPECT_EQ (refused (with ([] (T& t) { t.name = "Två\nrader"; })),
               "template.name-invalid name");
    /* Letter case does not tell two templates apart. */
    EXPECT_EQ (refused (with ([] (T& t) { t.name = "INKÖP 25 % MOMS"; })),
               "template.name-taken name");
    EXPECT_EQ (refused (with ([] (T& t) { t.series = "ZZ"; })),
               "voucher.unknown-series series");
    EXPECT_EQ (refused (with ([] (T& t) { t.lines.resize (1); })),
               "template.too-few-lines lines");
    EXPECT_EQ (refused (with ([] (T& t) { t.lines.resize (41, t.lines[0]); })),
               "template.too-many-lines lines");
    EXPECT_EQ (refused (with ([] (T& t)
                              { t.lines[1].account = std::string (32, '0'); })),
               "account.not-found lines[1].account");
    EXPECT_EQ (refused (with ([&] (T& t) { t.lines[1].account = heading->id; })),
               "voucher.heading-account lines[1].account");
    EXPECT_EQ (refused (with ([] (T& t) { t.lines[0].share = "half"; })),
               "template.share-invalid lines[0].share");
    EXPECT_EQ (refused (with ([] (T& t) { t.lines[0].side = "left"; })),
               "template.side-invalid lines[0].side");
    for (const char* value : {"", "0", "-5", "x", "1000.01"})
        EXPECT_EQ (refused (with ([value] (T& t) { t.lines[1].value = value; })),
                   "template.value-invalid lines[1].value") << value;
    EXPECT_EQ (refused (with ([] (T& t)
                              {
                                  t.lines[1].share = "amount";
                                  t.lines[1].value = "1.005";
                              })),
               "amount.too-many-decimals lines[1].value");
    EXPECT_EQ (refused (with ([] (T& t) { t.lines[2].share = "percent"; })),
               "template.rest-line lines");
    EXPECT_EQ (refused (with ([] (T& t) { t.lines[0].share = "rest"; })),
               "template.rest-line lines");
    EXPECT_EQ (refused (with ([] (T& t)
                              {
                                  t.lines.resize (40, t.lines[0]);
                                  for (auto& one : t.lines)
                                      one.text = std::string (60, 'x');
                              })),
               "template.too-large ");
    EXPECT_EQ (m_company->templates ()->size (), 1u);

    /* A fixed amount gets the decimals of the currency; a percentage is
     * written as short as it gets. */
    auto rent {m_company->create_template (
        {"hyra", "Hyra", "A",
         {line ("5010", "debit", "amount", "12000"),
          line ("2640", "debit", "percent", "012.50"),
          line ("1930", "", "rest", "")}})};
    ASSERT_TRUE (rent.has_value ()) << rent.error ().code;
    EXPECT_EQ (rent->series, "A");
    EXPECT_EQ (rent->lines[0].value, "12000.00");
    EXPECT_EQ (rent->lines[1].value, "12.5");
    auto all {m_company->templates ()};
    ASSERT_EQ (all->size (), 2u);
    EXPECT_EQ ((*all)[0].name, "hyra"); /* By name: h before I. */
    EXPECT_EQ ((*all)[1].name, "Inköp 25 % moms");
    EXPECT_EQ ((*all)[1].etag, made->etag);

    /* Changed with the etag it was read with. */
    auto changed {purchase};
    changed.name = "Inköp med moms";
    changed.lines[1].value = "25";
    EXPECT_EQ (code (m_company->update_template (made->id, changed, "stale")),
               "conflict");
    EXPECT_EQ (code (m_company->update_template (std::string (32, '0'), changed,
                                                 made->etag)),
               "template.not-found");
    changed.name = "HYRA";
    EXPECT_EQ (code (m_company->update_template (made->id, changed, made->etag)),
               "template.name-taken");
    changed.name = "Inköp med moms";
    auto updated {m_company->update_template (made->id, changed, made->etag)};
    ASSERT_TRUE (updated.has_value ()) << updated.error ().code;
    EXPECT_EQ (updated->id, made->id);
    EXPECT_EQ (updated->name, "Inköp med moms");
    EXPECT_EQ (updated->lines[1].value, "25");
    EXPECT_NE (updated->etag, made->etag);
    EXPECT_EQ (code (m_company->update_template (made->id, changed, made->etag)),
               "conflict");
    /* Its own name is not taken. */
    EXPECT_TRUE (m_company->update_template (made->id, changed, updated->etag));

    /* An account that a template uses stays, and stays an account. */
    auto vat {m_company->account (m_accounts["2640"])};
    ASSERT_TRUE (vat.has_value ());
    EXPECT_EQ (code (m_company->delete_account (vat->id, vat->etag)),
               "account.in-template");
    AccountChange to_heading;
    to_heading.placeholder = true;
    EXPECT_EQ (code (m_company->update_account (vat->id, to_heading, vat->etag)),
               "account.in-template");

    /* The history has the name, signed by who did it. */
    auto history {m_company->history (1000)->items};
    ASSERT_FALSE (history.empty ());
    EXPECT_EQ (history.back ().type, "settings");
    EXPECT_EQ (history.back ().signature, "anna");
    EXPECT_NE (history.back ().text.find ("Inköp med moms"), std::string::npos);
    EXPECT_EQ (history.back ().text.find ("blanksteg"), std::string::npos);

    ASSERT_NO_FATAL_FAILURE (reopen ());
    auto read {m_company->voucher_template (made->id)};
    ASSERT_TRUE (read.has_value ()) << read.error ().code;
    EXPECT_EQ (read->name, "Inköp med moms");
    EXPECT_EQ (read->text, "Inköp; 100 % | två  blanksteg");
    ASSERT_EQ (read->lines.size (), 3u);
    EXPECT_EQ (read->lines[1].account_number, "2640");
    EXPECT_EQ (read->lines[2].text, "Lokal åäö");
    EXPECT_EQ (read->etag, updated->etag);
    EXPECT_EQ (m_company->templates ()->size (), 2u);

    EXPECT_EQ (code (m_company->delete_template (made->id, "stale")), "conflict");
    EXPECT_TRUE (m_company->delete_template (made->id, read->etag));
    EXPECT_EQ (code (m_company->voucher_template (made->id)),
               "template.not-found");
    EXPECT_EQ (code (m_company->delete_template (made->id, read->etag)),
               "template.not-found");
    EXPECT_TRUE (m_company->delete_template (rent->id, rent->etag));
    EXPECT_TRUE (m_company->templates ()->empty ());
    /* Nothing uses the account any more. */
    EXPECT_TRUE (m_company->delete_account (vat->id, vat->etag));

    /* The XML storage names the copy it keeps of the file before by the
     * second: a third save within one second fails. */
    if (std::string {GetParam ()} == "xml")
        g_usleep (1100000);
    ASSERT_NO_FATAL_FAILURE (reopen ());
    EXPECT_EQ (code (m_company->account (vat->id)), "account.not-found");
    EXPECT_TRUE (m_company->templates ()->empty ());
    EXPECT_TRUE (m_company->verify ()->empty ());
}

/* --- A chart of accounts from a template ------------------------------ */

static const ChartSource test_chart {"se-test", "se-test/chart-test.gnucash-xea",
                                     "by-type"};

/* --- Supporting documents (design 12) --------------------------------- */

TEST (DocumentFilesTest, a_file_is_named_after_what_is_in_it_and_never_changed)
{
    auto parent {g_dir_make_tmp ("gcse-files-XXXXXX", nullptr)};
    ASSERT_NE (parent, nullptr);
    std::string directory {std::string {parent} + "/documents"};
    DocumentFiles files {directory};
    EXPECT_EQ (files.size (std::string (64, 'a')), -1);
    auto stored {files.store ("hello")};
    ASSERT_TRUE (stored.has_value ());
    EXPECT_EQ (stored->sha256,
               "2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824");
    EXPECT_EQ (stored->size, 5);
    EXPECT_EQ (stored->kind, "text/plain");
    auto path {directory + "/2c/" + stored->sha256};
    GStatBuf status {};
    ASSERT_EQ (g_stat (path.c_str (), &status), 0);
    EXPECT_EQ (status.st_mode & 0777, 0600u);
    EXPECT_EQ (files.read (stored->sha256).value_or (""), "hello");
    EXPECT_TRUE (files.check (stored->sha256).has_value ());
    EXPECT_EQ (files.size (stored->sha256), 5);

    /* One that has been changed is found, of the same length or not, and
     * is put right when the same file comes again. */
    for (const char* changed : {"jello", "hell", ""})
    {
        ASSERT_TRUE (g_file_set_contents (path.c_str (), changed, -1, nullptr));
        EXPECT_EQ (files.read (stored->sha256).error (), FileFault::Changed);
        EXPECT_EQ (files.check (stored->sha256).error (), FileFault::Changed);
        ASSERT_TRUE (files.store ("hello").has_value ());
        EXPECT_EQ (files.read (stored->sha256).value_or (""), "hello");
    }
    /* Names that are no checksums lead nowhere. */
    for (const char* name : {"", "..", "../../etc/passwd", "2cf24", "/etc/passwd"})
    {
        EXPECT_EQ (files.read (name).error (), FileFault::Missing) << name;
        EXPECT_EQ (files.size (name), -1) << name;
        EXPECT_FALSE (files.remove (name)) << name;
    }

    /* What was being written when a process ended is cleared away; a whole
     * file that nobody knows of is told of and left. */
    auto half {directory + "/new-1-1"};
    ASSERT_TRUE (g_file_set_contents (half.c_str (), "ha", -1, nullptr));
    files.remove_drafts ();
    EXPECT_NE (g_access (half.c_str (), F_OK), 0);
    EXPECT_EQ (files.unknown ({}), std::vector<std::string> {stored->sha256});
    EXPECT_TRUE (files.unknown ({stored->sha256}).empty ());
    EXPECT_EQ (files.size (stored->sha256), 5);

    EXPECT_TRUE (files.remove (stored->sha256));
    EXPECT_EQ (files.read (stored->sha256).error (), FileFault::Missing);
    g_rmdir ((directory + "/2c").c_str ());
    g_rmdir (directory.c_str ());
    g_rmdir (parent);
    g_free (parent);
}

TEST (DocumentFilesTest, the_kind_is_what_is_in_the_file_and_not_its_name)
{
    using namespace std::string_literals;
    const std::vector<std::pair<std::string, std::string>> files {
        {"%PDF-1.7\n...", "application/pdf"},
        {"\x89PNG\r\n\x1a\n....", "image/png"},
        {"\xff\xd8\xff\xe0....", "image/jpeg"},
        {"GIF89a..", "image/gif"},
        {"RIFF....WEBPVP8 ", "image/webp"},
        {"\0\0\0\x18" "ftypheic"s, "image/heic"},
        {"II*\0...."s, "image/tiff"},
        {"PK\x03\x04....", "application/zip"},
        {"Datum;Belopp\n2025-01-01;Åäö\n", "text/plain"},
        {"<html><script>alert(1)</script>", "text/plain"},
        {"<svg xmlns='http://www.w3.org/2000/svg'/>", "text/plain"},
        {"MZ\x90\0\x03"s, "application/octet-stream"},
        {"\xc3\x28 not text", "application/octet-stream"},
        {"", "application/octet-stream"}};
    std::set<std::string> shown;
    for (const auto& [bytes, kind] : files)
    {
        EXPECT_EQ (kind_of_file (bytes), kind) << bytes;
        if (is_shown_by_browsers (kind))
            shown.insert (kind);
    }
    EXPECT_EQ (shown, (std::set<std::string> {"application/pdf", "image/png",
                                              "image/jpeg", "image/gif",
                                              "image/webp"}));
}

TEST (DocumentFilesTest, names_are_made_fit_to_keep)
{
    using namespace std::string_literals;
    EXPECT_EQ (clean_file_name ("Kvitto åäö.pdf"), "Kvitto åäö.pdf");
    EXPECT_EQ (clean_file_name ("../../etc/passwd"), "passwd");
    EXPECT_EQ (clean_file_name ("C:\\Users\\anna\\kvitto.pdf"), "kvitto.pdf");
    EXPECT_EQ (clean_file_name ("a\r\nSet-Cookie: x\tb"), "aSet-Cookie: xb");
    EXPECT_EQ (clean_file_name ("a\0.pdf"s).find ('\0'), std::string::npos);
    EXPECT_EQ (clean_file_name ("  kvitto.pdf "), "kvitto.pdf");
    /* Letters that turn the direction of writing hide what a name ends
     * with. */
    EXPECT_EQ (clean_file_name ("faktura\u202efdp.exe"), "fakturafdp.exe");
    for (const char* nothing : {"", "  ", ".", "..", "a/", "\n"})
        EXPECT_EQ (clean_file_name (nothing), "") << nothing;
    std::string cut {clean_file_name ("\xff\xfe.pdf")};
    EXPECT_TRUE (g_utf8_validate (cut.c_str (), -1, nullptr));
    std::string longest;
    for (int i = 0; i < 300; ++i)
        longest += "å";
    auto kept {clean_file_name (longest)};
    EXPECT_EQ (kept.size (), 200u);
    EXPECT_TRUE (g_utf8_validate (kept.c_str (), -1, nullptr));
}

using Strings = std::vector<std::string>;

TEST_P (DocumentTest, a_document_goes_from_the_inbox_to_a_posted_voucher)
{
    auto receipt {add ("../kvitto.pdf", "%PDF-1 a", "Från Beta")};
    auto other {add ("annat.png", "\x89PNG\r\n\x1a\n b")};
    ASSERT_TRUE (receipt && other) << code (receipt) << code (other);
    EXPECT_EQ (receipt->name, "kvitto.pdf");
    EXPECT_EQ (receipt->kind, "application/pdf");
    EXPECT_EQ (receipt->size, 8);
    EXPECT_EQ (receipt->added_by, "anna");
    EXPECT_EQ (receipt->note, "Från Beta");
    EXPECT_TRUE (receipt->vouchers.empty ());
    EXPECT_EQ (inbox (), (Strings {"kvitto.pdf", "annat.png"}));

    auto rent {enter ("2025-01-15", "Hyra", "8000.00", "5010", "1930")};
    ASSERT_TRUE (rent.has_value ());
    EXPECT_TRUE (rent->documents.empty ());
    auto with {m_company->link_document (receipt->id, rent->id)};
    ASSERT_TRUE (with.has_value ()) << code (with);
    ASSERT_EQ (with->documents.size (), 1u);
    EXPECT_EQ (with->documents[0].name, "kvitto.pdf");
    EXPECT_FALSE (with->documents[0].struck);
    EXPECT_NE (with->etag, rent->etag);
    EXPECT_EQ (inbox (), Strings {"annat.png"});
    EXPECT_EQ (code (m_company->link_document (receipt->id, rent->id)),
               "document.linked");
    EXPECT_EQ (code (m_company->link_document (other->id, receipt->id)),
               "voucher.not-found");
    EXPECT_EQ (code (m_company->link_document (rent->id, rent->id)),
               "document.not-found");
    EXPECT_EQ (code (m_company->strike_document (receipt->id, rent->id, "Fel")),
               "document.not-posted");

    /* Added and put there in one. */
    auto both {add ("bilaga.txt", "Bilaga", "", rent->id)};
    ASSERT_TRUE (both.has_value ()) << code (both);
    EXPECT_EQ (both->vouchers.size (), 1u);
    EXPECT_EQ (code (add ("x.txt", "x", "", both->id)), "voucher.not-found");
    EXPECT_EQ (names ({}).size (), 3u);
    ASSERT_TRUE (m_company->delete_document (both->id, both->etag));

    /* Taken off again, and put on two vouchers. */
    ASSERT_TRUE (m_company->unlink_document (receipt->id, rent->id));
    EXPECT_EQ (code (m_company->unlink_document (receipt->id, rent->id)),
               "document.not-linked");
    EXPECT_EQ (inbox ().size (), 2u);
    auto payment {enter ("2025-02-01", "Betalning", "8000.00", "5010", "1930")};
    ASSERT_TRUE (payment.has_value ());
    ASSERT_TRUE (m_company->link_document (receipt->id, rent->id));
    ASSERT_TRUE (m_company->link_document (receipt->id, payment->id));
    ASSERT_TRUE (lock ("2025-01-31"));

    auto read {m_company->document (receipt->id)};
    ASSERT_TRUE (read.has_value ());
    ASSERT_EQ (read->vouchers.size (), 2u);
    EXPECT_EQ (read->vouchers[0].voucher, "A 1");
    EXPECT_TRUE (read->vouchers[0].posted);
    EXPECT_EQ (read->vouchers[1].text, "Betalning");
    EXPECT_FALSE (read->vouchers[1].posted);

    /* From the posted one it is not taken, but struck out. */
    EXPECT_EQ (code (m_company->unlink_document (receipt->id, rent->id)),
               "document.posted");
    EXPECT_EQ (code (m_company->delete_document (receipt->id, read->etag)),
               "document.posted");
    EXPECT_EQ (code (m_company->strike_document (receipt->id, rent->id, " ")),
               "document.reason-missing");
    auto struck {m_company->strike_document (receipt->id, rent->id, "Annan månad")};
    ASSERT_TRUE (struck.has_value ()) << code (struck);
    ASSERT_EQ (struck->documents.size (), 1u);
    EXPECT_TRUE (struck->documents[0].struck);
    EXPECT_EQ (struck->documents[0].reason, "Annan månad");
    EXPECT_EQ (struck->documents[0].struck_by, "anna");
    EXPECT_EQ (code (m_company->strike_document (receipt->id, rent->id, "Igen")),
               "document.struck");
    /* And the right one is put there, though it is posted. */
    ASSERT_TRUE (m_company->link_document (other->id, rent->id));
    EXPECT_TRUE (found ().empty ());

    /* Which vouchers have documents, where a struck one does not count. */
    VoucherQuery with_documents;
    with_documents.documents = true;
    EXPECT_EQ (m_company->vouchers (with_documents)->items.size (), 2u);
    auto bare {enter ("2025-02-03", "Utan", "1.00", "5010", "1930")};
    ASSERT_TRUE (bare.has_value ());
    with_documents.documents = false;
    auto without {m_company->vouchers (with_documents)};
    ASSERT_EQ (without->items.size (), 1u);
    EXPECT_EQ (without->items[0].text, "Utan");

    /* A correction with a copy: the copy has what is not struck out. */
    auto fixed {m_company->correct (rent->id, {"2025-02-10", "Fel belopp", true})};
    ASSERT_TRUE (fixed.has_value ()) << code (fixed);
    EXPECT_TRUE (fixed->correction.documents.empty ());
    ASSERT_EQ (fixed->replacement->documents.size (), 1u);
    EXPECT_EQ (fixed->replacement->documents[0].name, "annat.png");

    /* A voucher that is deleted leaves its documents. */
    auto again {m_company->voucher (payment->id)};
    ASSERT_TRUE (m_company->delete_voucher (payment->id, again->etag));
    EXPECT_EQ (m_company->document (receipt->id)->vouchers.size (), 1u);

    /* All of it as it is stored. */
    ASSERT_NO_FATAL_FAILURE (open_with_documents ());
    auto stored {m_company->voucher (rent->id)};
    ASSERT_TRUE (stored.has_value ());
    ASSERT_EQ (stored->documents.size (), 2u);
    EXPECT_EQ (stored->documents[0].reason, "Annan månad");
    EXPECT_EQ (stored->documents[1].name, "annat.png");
    EXPECT_TRUE (found ().empty ());
}

TEST_P (DocumentTest, the_file_stays_for_as_long_as_a_document_has_it)
{
    auto first {add ("a.pdf", "%PDF-1 same")};
    auto second {add ("b.pdf", "%PDF-1 same")};
    ASSERT_TRUE (first && second);
    /* The same file twice is said to be that. */
    EXPECT_EQ (second->same_file, Strings {first->id});
    EXPECT_EQ (m_company->document_list ()->size (), 1u);
    auto files {m_company->document_files ()};

    EXPECT_EQ (code (m_company->delete_document (second->id, "old")), "conflict");
    ASSERT_TRUE (m_company->delete_document (second->id, second->etag));
    EXPECT_EQ (code (m_company->document (second->id)), "document.not-found");
    EXPECT_EQ (files->size (first->sha256), 11);
    auto left {m_company->document (first->id)};
    ASSERT_TRUE (left.has_value ());
    EXPECT_TRUE (left->same_file.empty ());
    ASSERT_TRUE (m_company->delete_document (first->id, left->etag));
    EXPECT_EQ (files->size (first->sha256), -1);

    /* A row is never made without its file. */
    EXPECT_EQ (code (m_company->add_document (
                   {"c.pdf", "", {first->sha256, 11, "application/pdf"}, ""})),
               "document.file-missing");
    EXPECT_EQ (code (add ("../", "%PDF-1 c")), "document.name-missing");
    EXPECT_TRUE (inbox ().empty ());
    EXPECT_TRUE (found ().empty ());
}

TEST_P (DocumentTest, documents_are_listed_searched_and_renamed)
{
    for (const char* name : {"Alfa.pdf", "beta.pdf", "Gamma.pdf", "delta.pdf"})
        ASSERT_TRUE (add (name, std::string {"%PDF-1 "} + name,
                          name[0] == 'G' ? "Hyran för ALFA" : ""));
    DocumentQuery query;
    query.limit = 3;
    EXPECT_EQ (names (query), (Strings {"Alfa.pdf", "beta.pdf", "Gamma.pdf"}));
    query.after = m_company->documents (query)->next;
    EXPECT_EQ (names (query), Strings {"delta.pdf"});
    EXPECT_EQ (m_company->documents (query)->next, "");
    query = {};
    query.descending = true;
    query.limit = 2;
    EXPECT_EQ (names (query), (Strings {"delta.pdf", "Gamma.pdf"}));
    query.after = m_company->documents (query)->next;
    EXPECT_EQ (names (query), (Strings {"beta.pdf", "Alfa.pdf"}));
    query = {};
    query.text = "alfa";
    EXPECT_EQ (names (query), (Strings {"Alfa.pdf", "Gamma.pdf"}));
    query.after = "x";
    EXPECT_EQ (code (m_company->documents (query)), "cursor.invalid");

    query = {};
    auto alfa {m_company->documents (query)->items[0]};
    auto changed {m_company->update_document (
        alfa.id, {"mapp/Faktura 12.pdf", std::nullopt}, alfa.etag)};
    ASSERT_TRUE (changed.has_value ()) << code (changed);
    EXPECT_EQ (changed->name, "Faktura 12.pdf");
    EXPECT_EQ (changed->sha256, alfa.sha256);
    EXPECT_EQ (code (m_company->update_document (alfa.id, {"x", "y"}, alfa.etag)),
               "conflict");
    EXPECT_EQ (code (m_company->update_document (alfa.id, {"", "y"}, changed->etag)),
               "document.name-missing");
    changed = m_company->update_document (alfa.id, {std::nullopt, "Betald"},
                                          changed->etag);
    ASSERT_TRUE (changed.has_value ());
    EXPECT_EQ (changed->note, "Betald");
    EXPECT_EQ (changed->name, "Faktura 12.pdf");
}

TEST_P (DocumentTest, files_that_are_gone_or_cut_short_are_found)
{
    auto a {add ("a.pdf", "%PDF-1 aaaa")};
    auto b {add ("b.pdf", "%PDF-1 bbbb")};
    ASSERT_TRUE (a && b);
    EXPECT_TRUE (found ().empty ());
    auto path {[this] (const Document& document)
               {
                   return m_parent + "/documents/" + document.sha256.substr (0, 2) +
                       "/" + document.sha256;
               }};
    ASSERT_EQ (g_unlink (path (*a).c_str ()), 0);
    ASSERT_TRUE (g_file_set_contents (path (*b).c_str (), "%PDF", -1, nullptr));
    EXPECT_EQ (found (), (Strings {"document-file-missing " + a->id,
                                   "document-file-changed " + b->id}));
    /* It is in the history that they were found. */
    auto latest {m_company->history (1, "", true)};
    ASSERT_TRUE (latest.has_value ());
    EXPECT_EQ (latest->items[0].type, "check");
    EXPECT_NE (latest->items[0].text.find ("document-file-missing"),
               std::string::npos);
}

/* Without a directory the documents can be read about and no more. */
TEST_P (DocumentTest, a_company_without_a_directory_takes_no_documents)
{
    auto a {add ("a.pdf", "%PDF-1 a")};
    ASSERT_TRUE (a.has_value ());
    if (std::string {GetParam ()} == "xml")
        g_usleep (1100000); /* As in open_with_documents(). */
    ASSERT_NO_FATAL_FAILURE (reopen ());
    EXPECT_EQ (m_company->document_files (), nullptr);
    auto read {m_company->document (a->id)};
    ASSERT_TRUE (read.has_value ());
    EXPECT_EQ (code (m_company->add_document ({"b.pdf", "", {a->sha256, 8, ""}, ""})),
               "documents.unavailable");
    EXPECT_EQ (code (m_company->delete_document (a->id, read->etag)),
               "documents.unavailable");
    EXPECT_TRUE (found ().empty ());
}

/* A company in euro, created with the small chart of the tests. */
class ChartTest : public CoreTest
{
protected:
    NewCompany new_company () const override
    {
        return {"Mallbolaget AB", "556000-0001", "EUR", 1, 1, test_language,
                test_chart};
    }
    bool with_accounts () const override { return false; }
};

TEST_P (ChartTest, a_company_is_created_with_the_accounts_of_a_template)
{
    auto accounts {m_company->accounts ()};
    ASSERT_TRUE (accounts.has_value ());
    /* Twelve in the file; 3001 is there twice and read once. */
    ASSERT_EQ (accounts->size (), 11u);
    std::map<std::string, gcse::Account> by_number;
    for (const auto& account : *accounts)
    {
        EXPECT_TRUE (by_number.emplace (account.number, account).second)
            << account.number;
        /* The template is written in kronor; the accounts are the company's. */
        EXPECT_EQ (account.currency, "EUR") << account.number;
        EXPECT_NE (account.type, "other") << account.number;
    }
    EXPECT_TRUE (by_number.at ("19").placeholder);
    EXPECT_EQ (by_number.at ("19").parent, "");
    EXPECT_EQ (by_number.at ("19").name, "Kassa och bank");
    EXPECT_FALSE (by_number.at ("1930").placeholder);
    EXPECT_EQ (by_number.at ("1930").type, "bank");
    EXPECT_EQ (by_number.at ("1930").parent, by_number.at ("19").id);
    EXPECT_EQ (by_number.at ("1931").parent, by_number.at ("1930").id);
    EXPECT_EQ (by_number.at ("1910").type, "cash");
    EXPECT_EQ (by_number.at ("3001").name, "Försäljning");
    EXPECT_EQ (by_number.at ("8999").parent, "");

    /* One entry in the history for the whole chart, with what it was
     * read from; none for each account. */
    auto history {m_company->history (1000)->items};
    int charts = 0;
    for (const auto& event : history)
    {
        EXPECT_EQ (event.text.find ("Lokalhyra"), std::string::npos) << event.text;
        if (event.type != "account")
            continue;
        ++charts;
        EXPECT_NE (event.text.find ("se-test"), std::string::npos) << event.text;
        EXPECT_NE (event.text.find ("11 "), std::string::npos) << event.text;
        EXPECT_NE (event.text.find ("3001"), std::string::npos) << event.text;
        EXPECT_NE (event.text.find ("SHA-256 "), std::string::npos);
    }
    EXPECT_EQ (charts, 1);
    auto events {history.size ()};

    /* Nothing more is recorded when the company is opened again, and the
     * accounts are there to enter vouchers on. */
    ASSERT_NO_FATAL_FAILURE (reopen ());
    EXPECT_EQ (m_company->history (1000)->items.size (), events);
    EXPECT_EQ (m_company->accounts ()->size (), 11u);
    auto entered {m_company->create_voucher (
        {"2026-01-15", "Hyra", "",
         {{by_number.at ("5010").id, "100.00", "", "", "", ""},
          {by_number.at ("1930").id, "-100.00", "", "", "", ""}}})};
    EXPECT_TRUE (entered.has_value ()) << code (entered);
    EXPECT_EQ (code (m_company->create_voucher (
                         {"2026-01-15", "Hyra", "",
                          {{by_number.at ("50").id, "100.00", "", "", "", ""},
                           {by_number.at ("1930").id, "-100.00", "", "", "", ""}}})),
               "voucher.heading-account");
    /* An account of the chart is changed like any other, and recorded. */
    AccountChange rename;
    rename.name = "Hyra för lokal";
    EXPECT_TRUE (m_company->update_account (by_number.at ("5010").id, rename,
                                            by_number.at ("5010").etag));
    EXPECT_EQ (m_company->history (1000)->items.size (), events + 1);

    /* A chart is read into a company that has none. */
    EXPECT_EQ (code (m_company->load_chart (test_chart)), "chart.not-empty");
    EXPECT_TRUE (m_company->verify ()->empty ());
}

static const VatSuggestions test_boxes {
    "se-test", {{"3001", "05"}, {"1930", "48"}, {"9999", "10"}, {"5010", "49"}}};

/* The codes that the VAT return and the tax forms know an account by. */
TEST_P (ChartTest, an_account_has_a_vat_box_and_a_reporting_code)
{
    auto by_number {[&] (const std::string& number)
                    {
                        for (const auto& account : *m_company->accounts ())
                            if (account.number == number)
                                return account;
                        return gcse::Account {};
                    }};
    auto sales {by_number ("3001")};
    EXPECT_EQ (sales.vat_box, "");
    EXPECT_EQ (sales.reporting_code, "");

    AccountChange change;
    change.vat_box = "05";
    change.reporting_code = "7410 7411";
    auto changed {m_company->update_account (sales.id, change, sales.etag)};
    ASSERT_TRUE (changed.has_value ()) << code (changed);
    EXPECT_EQ (changed->vat_box, "05");
    EXPECT_EQ (changed->reporting_code, "7410 7411");
    EXPECT_NE (changed->etag, sales.etag);
    EXPECT_NE (m_company->history (1, "", true)->items[0].text.find (
                   "7410 7411"), std::string::npos);

    for (const char* box : {"49", "09", "5", "abc"})
    {
        AccountChange wrong;
        wrong.vat_box = box;
        EXPECT_EQ (code (m_company->update_account (sales.id, wrong,
                                                    changed->etag)),
                   "account.vat-box-unknown") << box;
    }
    for (const char* reporting : {"74-10", " 7410", "7410 ", "74  10", "7411/",
                                  "/7510", "1/2/3", "7411 /7510"})
    {
        AccountChange wrong;
        wrong.reporting_code = reporting;
        EXPECT_EQ (code (m_company->update_account (sales.id, wrong,
                                                    changed->etag)),
                   "account.reporting-code-invalid") << reporting;
    }
    NewAccount output {"2611", "Utgående moms", "liability", "", "", "", false,
                       "10", "7411/7510 R1"};
    auto created {m_company->create_account (output)};
    ASSERT_TRUE (created.has_value ()) << code (created);
    EXPECT_EQ (created->vat_box, "10");
    EXPECT_EQ (created->reporting_code, "7411/7510 R1");
    output.number = "2612";
    output.vat_box = "99";
    EXPECT_EQ (code (m_company->create_account (output)),
               "account.vat-box-unknown");

    auto events {m_company->history (1000)->items.size ()};
    ASSERT_NO_FATAL_FAILURE (reopen ());
    EXPECT_EQ (by_number ("3001").vat_box, "05");
    EXPECT_EQ (by_number ("2611").reporting_code, "7411/7510 R1");
    EXPECT_EQ (m_company->history (1000)->items.size (), events);

    AccountChange none;
    none.vat_box = "";
    none.reporting_code = "";
    changed = m_company->update_account (sales.id, none, by_number ("3001").etag);
    ASSERT_TRUE (changed.has_value ()) << code (changed);
    EXPECT_EQ (changed->vat_box, "");
    EXPECT_EQ (changed->reporting_code, "");
    EXPECT_TRUE (m_company->verify ()->empty ());
}

/* A chart that was there before it had boxes gets them when someone has
 * looked at them, and not by itself. */
TEST_P (ChartTest, vat_boxes_are_suggested_and_accepted)
{
    auto suggested {m_company->vat_box_suggestions (test_boxes)};
    ASSERT_TRUE (suggested.has_value ());
    /* 9999 is not in the chart, and 49 is no account's box. */
    ASSERT_EQ (suggested->items.size (), 2u);
    EXPECT_EQ (suggested->items[0].number, "1930");
    EXPECT_EQ (suggested->items[0].current, "");
    EXPECT_EQ (suggested->items[0].suggested, "48");
    EXPECT_EQ (suggested->items[1].number, "3001");
    auto events {m_company->history (1000)->items.size ()};

    auto sales {suggested->items[1].account};
    EXPECT_EQ (code (m_company->accept_vat_boxes (test_boxes, {sales}, "old")),
               "conflict");
    EXPECT_EQ (code (m_company->accept_vat_boxes (test_boxes, {},
                                                  suggested->etag)),
               "vat.nothing-chosen");
    EXPECT_EQ (code (m_company->accept_vat_boxes (
                         test_boxes, {sales, "nothing"}, suggested->etag)),
               "account.not-found");
    EXPECT_EQ (m_company->history (1000)->items.size (), events);

    auto accepted {m_company->accept_vat_boxes (test_boxes, {sales},
                                                suggested->etag)};
    ASSERT_TRUE (accepted.has_value ()) << code (accepted);
    EXPECT_EQ (*accepted, 1);
    EXPECT_EQ (m_company->account (sales)->vat_box, "05");
    /* One entry, with what was done. */
    EXPECT_EQ (m_company->history (1000)->items.size (), events + 1);
    auto event {m_company->history (1, "", true)->items[0]};
    EXPECT_EQ (event.type, "account");
    EXPECT_NE (event.text.find ("3001 05"), std::string::npos) << event.text;
    suggested = m_company->vat_box_suggestions (test_boxes);
    ASSERT_EQ (suggested->items.size (), 1u);

    /* A box that differs is suggested too, with what it is now. */
    AccountChange other;
    other.vat_box = "20";
    EXPECT_TRUE (m_company->update_account (
        suggested->items[0].account, other,
        m_company->account (suggested->items[0].account)->etag));
    suggested = m_company->vat_box_suggestions (test_boxes);
    ASSERT_EQ (suggested->items.size (), 1u);
    EXPECT_EQ (suggested->items[0].current, "20");
    ASSERT_NO_FATAL_FAILURE (reopen ());
    EXPECT_EQ (m_company->account (sales)->vat_box, "05");
    EXPECT_TRUE (m_company->verify ()->empty ());
}

TEST_P (ChartTest, a_chart_is_read_with_its_vat_boxes)
{
    m_company.reset ();
    auto chart {test_chart};
    chart.vat = test_boxes;
    auto created {Company::create (another_store ("vat"),
                                   {"Momsbolaget AB", "", "SEK", 1, 1,
                                    test_language, chart})};
    ASSERT_TRUE (created.has_value ()) << code (created);
    int boxes = 0;
    for (const auto& account : *(*created)->accounts ())
        boxes += !account.vat_box.empty ();
    EXPECT_EQ (boxes, 2);
    EXPECT_TRUE ((*created)->vat_box_suggestions (test_boxes)->items.empty ());
    int charts = 0;
    for (const auto& event : (*created)->history (1000)->items)
        if (event.type == "account")
        {
            ++charts;
            EXPECT_NE (event.text.find ("se-test."), std::string::npos)
                << event.text;
        }
    EXPECT_EQ (charts, 1);
    (*created).reset ();
}

/* The engine is told not to keep running balances, which nothing here
 * reads and which cost more the more lines an account has. An account that
 * is not told makes every voucher on it slower, and nothing else shows it. */
TEST_P (ChartTest, no_account_keeps_running_balances)
{
    auto kept {[]
               {
                   auto book {qof_session_get_book (gnc_get_current_session ())};
                   auto list {gnc_account_get_descendants (
                       gnc_book_get_root_account (book))};
                   size_t accounts = 0, with_balances = 0;
                   for (auto node = list; node; node = node->next, ++accounts)
                       if (!gnc_account_get_defer_bal_computation (
                               static_cast<::Account*> (node->data)))
                           ++with_balances;
                   g_list_free (list);
                   EXPECT_GT (accounts, 0u);
                   return with_balances;
               }};
    /* As the company was created and read from its storage. */
    EXPECT_EQ (kept (), 0u);
    /* Those of a chart that is read into a company without accounts, and
     * one that is added by itself. */
    m_company.reset ();
    auto created {Company::create (another_store ("later"),
                                   {"Senare AB", "", "SEK", 1, 1, test_language})};
    ASSERT_TRUE (created.has_value ()) << code (created);
    m_company = std::move (*created);
    ASSERT_TRUE (m_company->load_chart (test_chart));
    EXPECT_EQ (kept (), 0u);
    add_account ("1950", "Sparkonto", "bank");
    EXPECT_EQ (kept (), 0u);
}

TEST_P (ChartTest, a_template_that_cannot_be_used_changes_nothing)
{
    m_company.reset ();
    auto uri {another_store ("bad")};
    auto with {[] (const std::string& file)
               {
                   NewCompany company {"Felbolaget AB", "", "SEK", 1, 1,
                                       test_language,
                                       ChartSource {"x", file, ""}};
                   return company;
               }};
    for (const char* file : {"se-test/not-there.gnucash-xea", "",
                             "../accounts/se-test/chart-test.gnucash-xea",
                             "/etc/passwd"})
        EXPECT_EQ (code (Company::create (uri, with (file))),
                   "chart.template-unreadable") << file;
    /* No company was created by any of that: the storage is still free. */
    auto created {Company::create (uri, with ("se-test/chart-bad.gnucash-xea"))};
    EXPECT_EQ (code (created), "chart.template-invalid");
    created = Company::create (uri, {"Felbolaget AB", "", "SEK", 1, 1,
                                     test_language});
    /* The company is there, without accounts; its chart can be read now. */
    ASSERT_TRUE (created.has_value ()) << code (created);
    EXPECT_TRUE ((*created)->accounts ()->empty ());
    EXPECT_EQ (code ((*created)->load_chart (
                         {"x", "se-test/chart-bad.gnucash-xea", ""})),
               "chart.template-invalid");
    EXPECT_TRUE ((*created)->accounts ()->empty ());
    auto loaded {(*created)->load_chart (test_chart)};
    ASSERT_TRUE (loaded.has_value ()) << code (loaded);
    EXPECT_EQ (loaded->template_id, "se-test");
    EXPECT_EQ (loaded->accounts, 11);
    EXPECT_EQ (loaded->skipped, std::vector<std::string> {"3001"});
    EXPECT_EQ ((*created)->accounts ()->size (), 11u);
    (*created).reset ();
}

/* The charts that come with the program: each is read whole, and is a
 * chart that vouchers can be entered on. */
TEST_P (ChartTest, the_charts_of_bas_2026_are_read)
{
    m_company.reset ();
    struct Shipped
    {
        const char* id;
        const char* file;
        size_t accounts;
        std::vector<std::string> skipped;
    };
    for (const auto& chart :
         {Shipped {"bas-2026-ab-k2", "sv_SE/bas_2026_ab_k2.gnucash-xea", 1280, {}},
          Shipped {"bas-2026-ef", "sv_SE/bas_2026_ef.gnucash-xea", 1164, {}},
          Shipped {"bas-2026", "sv_SE/bas_2026.gnucash-xea", 1353, {"2087"}}})
    {
        auto started {g_get_monotonic_time ()};
        auto created {Company::create (
            another_store (chart.id),
            {"BAS-bolaget AB", "", "SEK", 1, 1, test_language,
             ChartSource {chart.id, chart.file, "bas-2026"}})};
        ASSERT_TRUE (created.has_value ()) << chart.id << " " << code (created);
        auto seconds {static_cast<double> (g_get_monotonic_time () - started) /
                      1e6};
        std::cout << chart.id << " in " << GetParam () << ": " << seconds
                  << " s\n";
        auto accounts {(*created)->accounts ()};
        ASSERT_TRUE (accounts.has_value ());
        EXPECT_EQ (accounts->size (), chart.accounts) << chart.id;
        std::set<std::string> numbers;
        int headings = 0;
        for (const auto& account : *accounts)
        {
            EXPECT_FALSE (account.number.empty ()) << account.name;
            EXPECT_TRUE (numbers.insert (account.number).second)
                << chart.id << " " << account.number;
            EXPECT_NE (account.type, "other") << account.number;
            /* The two-digit groups of BAS are the headings. */
            if (account.placeholder)
            {
                ++headings;
                EXPECT_EQ (account.number.size (), 2u) << account.number;
                EXPECT_EQ (account.parent, "") << account.number;
            }
        }
        EXPECT_GT (headings, 60) << chart.id;
        EXPECT_TRUE (numbers.count ("1930"));
        EXPECT_TRUE (numbers.count ("2099") || numbers.count ("2010"));
        int charts = 0;
        for (const auto& event : (*created)->history (1000)->items)
            charts += event.type == "account";
        EXPECT_EQ (charts, 1) << chart.id;
        EXPECT_TRUE ((*created)->verify ()->empty ());
        (*created).reset ();
    }
}

/* --- VAT -------------------------------------------------------------- */

/* A company with the accounts that VAT needs, in their boxes. */
class VatTest : public CoreTest
{
protected:
    void SetUp () override
    {
        ASSERT_NO_FATAL_FAILURE (CoreTest::SetUp ());
        for (const auto& [number, type, box] :
             std::vector<std::array<std::string, 3>> {
                 {"1930", "bank", ""}, {"2099", "equity", ""},
                 {"2611", "liability", "10"}, {"2614", "liability", "30"},
                 {"2618", "liability", ""}, {"2641", "liability", "48"},
                 {"2645", "liability", "48"}, {"2650", "liability", ""},
                 {"2659", "liability", ""}, {"3001", "income", "05"},
                 {"3740", "expense", ""}, {"4535", "expense", "21"},
                 {"5010", "expense", ""}})
        {
            NewAccount account {number, "Konto " + number, type};
            account.vat_box = box;
            auto made {m_company->create_account (account)};
            ASSERT_TRUE (made.has_value ()) << number << code (made);
            m_accounts[number] = made->id;
        }
    }
    bool with_accounts () const override { return false; }

    using Lines = std::vector<std::pair<std::string, std::string>>;
    NewVoucher made_of (const std::string& date, const Lines& lines)
    {
        NewVoucher voucher {date, "Verifikation " + date, "", {}};
        for (const auto& [number, amount] : lines)
            voucher.lines.push_back ({m_accounts[number], amount, "", "", "", ""});
        return voucher;
    }
    Voucher enter_lines (const std::string& date, const Lines& lines)
    {
        auto made {m_company->create_voucher (made_of (date, lines))};
        EXPECT_TRUE (made.has_value ()) << date << " " << code (made);
        return made ? *made : Voucher {};
    }

    Result<CompanyInfo> choose (const CompanyChange& change)
    {
        return m_company->update_company (change, m_company->info ()->etag);
    }
    void report_by (const std::string& period, const std::string& start)
    {
        CompanyChange change;
        change.vat_period = period;
        change.vat_start = start;
        auto changed {choose (change)};
        ASSERT_TRUE (changed.has_value ()) << code (changed);
    }

    /* The first quarter of 2025: a sale, some of it taken back, a purchase
     * and a service from another EU country. */
    void enter_a_quarter ()
    {
        enter_lines ("2025-01-15", {{"1930", "1250.50"}, {"3001", "-1000.40"},
                                    {"2611", "-250.10"}});
        enter_lines ("2025-02-01", {{"3001", "100.00"}, {"2611", "25.00"},
                                    {"1930", "-125.00"}});
        enter_lines ("2025-02-10", {{"5010", "400.60"}, {"2641", "100.15"},
                                    {"1930", "-500.75"}});
        enter_lines ("2025-03-31", {{"4535", "200.00"}, {"1930", "-200.00"},
                                    {"2614", "-50.00"}, {"2645", "50.00"}});
    }

    /* Report a period as it is now. */
    Result<VatFiled> file (const std::string& period,
                           bool without_transfer = false)
    {
        auto report {m_company->vat_report (period, false)};
        if (!report)
            return std::unexpected (report.error ());
        return m_company->file_vat_return (period, report->filing->etag,
                                           without_transfer);
    }
    static std::string transfer (const VatFiling& filing)
    {
        std::string result;
        for (const auto& line : filing.transfer)
            result += (result.empty () ? "" : ", ") + line.number + " " +
                line.amount;
        return result;
    }

    /* What is declared, as "05=900 10=225", without what is nothing. */
    static std::string declared (const VatReport& report)
    {
        std::string result;
        for (const auto& box : report.boxes)
            if (box.declared != 0)
                result += (result.empty () ? "" : " ") + box.number + "=" +
                    std::to_string (box.declared);
        return result;
    }
    static std::string remarks (const VatReport& report)
    {
        std::string result;
        for (const auto& remark : report.remarks)
        {
            EXPECT_NE (remark.text, "") << remark.code;
            result += (result.empty () ? "" : " ") + remark.code;
        }
        return result;
    }
    static const VatBox& box (const VatReport& report, const std::string& number)
    {
        static const VatBox none {};
        for (const auto& one : report.boxes)
            if (one.number == number)
                return one;
        ADD_FAILURE () << "no box " << number;
        return none;
    }
};

TEST_P (VatTest, the_company_chooses_how_it_reports_vat)
{
    auto info {*m_company->info ()};
    EXPECT_EQ (info.vat.period, "");
    EXPECT_TRUE (m_company->vat_periods ()->empty ());
    EXPECT_EQ (code (m_company->vat_report ("202503")), "vat.period-not-found");

    auto refused {[this] (auto&& set)
                  {
                      CompanyChange change;
                      set (change);
                      auto result {choose (change)};
                      return result ? "" : result.error ().code + " " +
                          result.error ().field;
                  }};
    EXPECT_EQ (refused ([] (auto& c) { c.vat_period = "week"; }),
               "company.vat-period-unknown vat_period");
    for (auto start : {"2025-01-15", "2025-13-01", "1969-01-01", "", "nu"})
        EXPECT_EQ (refused ([&] (auto& c) { c.vat_start = start; }),
                   "company.vat-start-invalid vat_start") << start;
    EXPECT_EQ (refused ([] (auto& c) { c.vat_settlement_account = "x"; }),
               "account.not-found vat_settlement_account");
    EXPECT_EQ (refused ([&] (auto& c)
                        { c.vat_settlement_account = m_accounts["3001"]; }),
               "company.vat-account-invalid vat_settlement_account");
    EXPECT_EQ (refused ([&] (auto& c)
                        { c.vat_settlement_account = m_accounts["2611"]; }),
               "company.vat-account-invalid vat_settlement_account");
    EXPECT_EQ (refused ([&] (auto& c)
                        {
                            c.vat_settlement_account = m_accounts["2659"];
                            c.vat_rounding_account = m_accounts["2659"];
                        }),
               "company.vat-account-invalid vat_rounding_account");
    EXPECT_EQ (m_company->info ()->etag, info.etag);

    /* Without a start: the fiscal year that it is today. */
    CompanyChange change;
    change.vat_period = "month";
    auto changed {choose (change)};
    ASSERT_TRUE (changed.has_value ()) << code (changed);
    EXPECT_EQ (changed->vat.start.substr (4), "-01-01");
    EXPECT_NE (changed->etag, info.etag);
    auto periods {*m_company->vat_periods ()};
    ASSERT_FALSE (periods.empty ());
    EXPECT_FALSE (periods.back ().ended);

    /* Quarters, of which the first is cut off by the start. */
    ASSERT_NO_FATAL_FAILURE (report_by ("quarter", "2025-02-01"));
    periods = *m_company->vat_periods ();
    ASSERT_GE (periods.size (), 4u);
    EXPECT_EQ (periods[0].key, "202503");
    EXPECT_EQ (periods[0].start, "2025-02-01");
    EXPECT_EQ (periods[0].end, "2025-03-31");
    EXPECT_EQ (periods[0].due, "2025-05-12");
    EXPECT_TRUE (periods[0].ended);
    EXPECT_EQ (periods[1].start, "2025-04-01");
    EXPECT_EQ (periods[1].due, "2025-08-17");

    change = {};
    change.vat_period = "month";
    change.vat_above_40_million = true;
    ASSERT_TRUE (choose (change).has_value ());
    periods = *m_company->vat_periods ();
    EXPECT_EQ (periods[0].key, "202502");
    EXPECT_EQ (periods[0].due, "2025-03-26");

    /* The fiscal year, whatever months it has. */
    ASSERT_NO_FATAL_FAILURE (report_by ("year", "2025-01-01"));
    ASSERT_TRUE (m_company->define_fiscal_year ("2025-01-01", "2025-08-31"));
    periods = *m_company->vat_periods ();
    EXPECT_EQ (periods[0].key, "202508");
    EXPECT_EQ (periods[0].due, "");
    EXPECT_EQ (periods[1].start, "2025-09-01");

    ASSERT_NO_FATAL_FAILURE (reopen ());
    EXPECT_EQ (m_company->info ()->vat.period, "year");
    EXPECT_EQ (m_company->info ()->vat.start, "2025-01-01");
    EXPECT_TRUE (m_company->info ()->vat.above_40_million);
    change = {};
    change.vat_period = "none";
    ASSERT_TRUE (choose (change).has_value ());
    EXPECT_TRUE (m_company->vat_periods ()->empty ());
}

TEST_P (VatTest, the_report_sums_the_boxes_and_drops_the_ore)
{
    ASSERT_NO_FATAL_FAILURE (report_by ("quarter", "2025-01-01"));
    enter_a_quarter ();
    enter_lines ("2025-04-01", {{"1930", "125.00"}, {"3001", "-100.00"},
                                {"2611", "-25.00"}});

    /* Nothing is posted yet, and the report says so. */
    auto report {*m_company->vat_report ("202503")};
    EXPECT_EQ (declared (report), "");
    EXPECT_EQ (remarks (report), "preliminary");
    EXPECT_EQ (report.remarks[0].count, 4);
    EXPECT_FALSE (report.remarks[0].stops);

    report = *m_company->vat_report ("202503", false);
    EXPECT_EQ (declared (report), "05=900 10=225 21=200 30=50 48=150 49=125");
    EXPECT_EQ (report.boxes.size (), 29u);
    EXPECT_EQ (box (report, "05").amount, "900.40");
    EXPECT_EQ (box (report, "10").amount, "225.10");
    EXPECT_EQ (box (report, "48").amount, "150.15");
    /* What is to be paid follows from what is declared. */
    EXPECT_EQ (box (report, "49").amount, "124.95");
    ASSERT_EQ (box (report, "48").accounts.size (), 2u);
    EXPECT_EQ (box (report, "48").accounts[0].number, "2641");
    EXPECT_EQ (box (report, "48").accounts[0].amount, "100.15");
    EXPECT_EQ (box (report, "48").accounts[1].amount, "50.00");
    EXPECT_EQ (box (report, "10").title, test_language == std::string {"en"}
               ? "Output VAT 25%" : "Utgående moms 25 %");

    ASSERT_TRUE (lock ("2025-03-31").has_value ());
    report = *m_company->vat_report ("202503");
    EXPECT_EQ (declared (report), "05=900 10=225 21=200 30=50 48=150 49=125");
    EXPECT_EQ (remarks (report), "");
    EXPECT_EQ (declared (*m_company->vat_report ("202506")), "");
    EXPECT_EQ (declared (*m_company->vat_report ("202506", false)),
               "05=100 10=25 49=25");
}

TEST_P (VatTest, a_negative_amount_is_declared_as_one)
{
    ASSERT_NO_FATAL_FAILURE (report_by ("month", "2025-01-01"));
    enter_lines ("2025-01-10", {{"3001", "1000.90"}, {"2611", "250.90"},
                                {"1930", "-1251.80"}});
    enter_lines ("2025-01-11", {{"2641", "-10.99"}, {"5010", "-43.96"},
                                {"1930", "54.95"}});
    auto report {*m_company->vat_report ("202501", false)};
    EXPECT_EQ (declared (report), "05=-1000 10=-250 48=-10 49=-240");
    EXPECT_EQ (box (report, "49").amount, "-239.91");
}

/* A voucher that moves the VAT to the settlement account is no part of the
 * return, whoever made it. */
TEST_P (VatTest, transfers_of_vat_are_left_out)
{
    ASSERT_NO_FATAL_FAILURE (report_by ("quarter", "2025-01-01"));
    enter_a_quarter ();
    const std::string expected {"05=900 10=225 21=200 30=50 48=150 49=125"};
    auto transfer {enter_lines (
        "2025-03-31", {{"2611", "225.10"}, {"2614", "50.00"}, {"2641", "-100.15"},
                       {"2645", "-50.00"}, {"2650", "-125.00"},
                       {"3740", "0.05"}})};
    auto report {*m_company->vat_report ("202503", false)};
    EXPECT_EQ (declared (report), expected);
    ASSERT_EQ (report.transfers.size (), 1u);
    EXPECT_EQ (report.transfers[0].id, transfer.id);
    EXPECT_FALSE (report.transfers[0].posted);
    /* It is still on the accounts. */
    auto balance {*m_company->trial_balance ("2025-01-01", "2025-03-31")};
    for (const auto& row : balance.rows)
    {
        auto expected {row.number == "2611" ? "0.00"
                       : row.number == "2650" ? "-125.00" : row.closing};
        EXPECT_EQ (row.closing, expected) << row.number;
    }

    /* VAT that is paid, or that has something else with it, is not one. */
    enter_lines ("2025-03-31", {{"2650", "125.00"}, {"1930", "-125.00"}});
    enter_lines ("2025-03-31", {{"2641", "10.00"}, {"2650", "-9.00"},
                                {"5010", "-1.00"}});
    report = *m_company->vat_report ("202503", false);
    EXPECT_EQ (report.transfers.size (), 1u);
    EXPECT_EQ (box (report, "48").amount, "160.15");

    /* One to an account of the company's own is one when that account is
     * chosen, and not before. */
    enter_lines ("2025-02-28", {{"2611", "1.00"}, {"2659", "-1.00"}});
    report = *m_company->vat_report ("202503", false);
    EXPECT_EQ (report.transfers.size (), 1u);
    EXPECT_EQ (box (report, "10").amount, "224.10");
    CompanyChange change;
    change.vat_settlement_account = m_accounts["2659"];
    ASSERT_TRUE (choose (change).has_value ());
    report = *m_company->vat_report ("202503", false);
    EXPECT_EQ (report.transfers.size (), 2u);
    EXPECT_EQ (box (report, "10").amount, "225.10");

    /* And what an account is, is looked at again when it changes. */
    AccountChange no_box;
    no_box.vat_box = "";
    auto account {*m_company->account (m_accounts["2611"])};
    ASSERT_TRUE (m_company->update_account (account.id, no_box, account.etag));
    report = *m_company->vat_report ("202503", false);
    EXPECT_TRUE (report.transfers.empty ());
    EXPECT_EQ (box (report, "10").amount, "0.00");
}

TEST_P (VatTest, a_voucher_is_counted_in_the_period_it_belongs_to)
{
    ASSERT_NO_FATAL_FAILURE (report_by ("quarter", "2025-01-01"));
    enter_a_quarter ();
    auto late {enter_lines ("2025-05-05", {{"1930", "500.00"},
                                           {"3001", "-400.00"},
                                           {"2611", "-100.00"}})};
    EXPECT_EQ (declared (*m_company->vat_report ("202506", false)),
               "05=400 10=100 49=100");
    auto book {qof_session_get_book (gnc_get_current_session ())};
    GncGUID guid;
    ASSERT_TRUE (string_to_guid (late.id.c_str (), &guid));
    ASSERT_TRUE (gnc_se_trans_set_vat_period (xaccTransLookup (&guid, book),
                                              "202503"));
    auto report {*m_company->vat_report ("202503", false)};
    EXPECT_EQ (declared (report), "05=1300 10=325 21=200 30=50 48=150 49=225");
    ASSERT_EQ (report.moved.size (), 1u);
    EXPECT_EQ (report.moved[0].id, late.id);
    EXPECT_EQ (report.moved[0].date, "2025-05-05");
    EXPECT_EQ (declared (*m_company->vat_report ("202506", false)), "");
    EXPECT_TRUE (m_company->vat_report ("202506", false)->moved.empty ());
}

TEST_P (VatTest, the_report_says_what_to_look_at)
{
    ASSERT_NO_FATAL_FAILURE (report_by ("month", "2025-01-01"));
    for (const auto& [number, type] :
         {std::pair {"2621", "liability"}, {"3004", "income"}, {"3960", "income"}})
    {
        auto made {m_company->create_account ({number, number, type})};
        ASSERT_TRUE (made.has_value ());
        m_accounts[number] = made->id;
    }
    /* Deferred VAT and a gain on currency are not sales or VAT to report. */
    enter_lines ("2025-01-10", {{"1930", "112.00"}, {"3004", "-100.00"},
                                {"2621", "-12.00"}});
    enter_lines ("2025-01-11", {{"1930", "15.00"}, {"3960", "-10.00"},
                                {"2618", "-5.00"}});
    auto report {*m_company->vat_report ("202501", false)};
    EXPECT_EQ (remarks (report), "tax-without-box sales-without-box preliminary");
    ASSERT_EQ (report.remarks[0].accounts.size (), 1u);
    EXPECT_EQ (report.remarks[0].accounts[0].number, "2621");
    EXPECT_EQ (report.remarks[0].accounts[0].amount, "-12.00");
    ASSERT_EQ (report.remarks[1].accounts.size (), 1u);
    EXPECT_EQ (report.remarks[1].accounts[0].number, "3004");

    /* Sales without VAT: Skatteverket would not let it be signed. */
    enter_lines ("2025-02-10", {{"1930", "100.00"}, {"3001", "-100.00"}});
    report = *m_company->vat_report ("202502", false);
    EXPECT_EQ (remarks (report), "FK001 preliminary earlier-not-reported");
    EXPECT_TRUE (report.remarks[0].stops);
}

/* Reporting a period moves its VAT, posts it, and keeps what was declared
 * and the file for it. */
TEST_P (VatTest, a_period_is_reported)
{
    ASSERT_NO_FATAL_FAILURE (report_by ("quarter", "2025-01-01"));
    enter_a_quarter ();
    auto april {enter_lines ("2025-04-01", {{"1930", "125.00"},
                                            {"3001", "-100.00"},
                                            {"2611", "-25.00"}})};
    EXPECT_FALSE (m_company->vat_report ("202503")->filing.has_value ());
    auto report {*m_company->vat_report ("202503", false)};
    EXPECT_EQ (report.period.state, "open");
    EXPECT_EQ (report.period.to_pay, 125);
    ASSERT_TRUE (report.filing.has_value ());
    EXPECT_TRUE (report.filing->hindrances.empty ());
    EXPECT_EQ (report.filing->to_post, 4);
    EXPECT_EQ (report.filing->transfer_date, "2025-03-31");
    EXPECT_EQ (transfer (*report.filing),
               "2611 225.10, 2614 50.00, 2641 -100.15, 2645 -50.00, "
               "2650 -125.00, 3740 0.05");
    auto draft {m_company->vat_file ("202503", 0)};
    ASSERT_TRUE (draft.has_value ()) << code (draft);
    EXPECT_EQ (draft->name, "moms-202503-draft.xml");
    EXPECT_EQ (code (m_company->vat_file ("202503", 1)), "vat.return-not-found");

    /* Only what was looked at is reported. */
    auto more {enter_lines ("2025-03-31", {{"5010", "0.80"}, {"2641", "0.20"},
                                           {"1930", "-1.00"}})};
    EXPECT_EQ (code (m_company->file_vat_return ("202503", report.filing->etag)),
               "conflict");
    ASSERT_TRUE (m_company->delete_voucher (more.id, more.etag));
    more = enter_lines ("2025-03-31", {{"5010", "1.00"}, {"1930", "-1.00"}});
    report = *m_company->vat_report ("202503", false);
    EXPECT_EQ (report.filing->to_post, 5);
    ASSERT_TRUE (m_company->delete_voucher (more.id, more.etag));
    more = enter_lines ("2025-03-31", {{"5010", "2.00"}, {"1930", "-2.00"}});
    EXPECT_EQ (code (m_company->file_vat_return ("202503", report.filing->etag)),
               "conflict");
    ASSERT_TRUE (m_company->delete_voucher (more.id, more.etag));
    report = *m_company->vat_report ("202503", false);
    auto filed {m_company->file_vat_return ("202503", report.filing->etag)};
    ASSERT_TRUE (filed.has_value ()) << code (filed);
    EXPECT_EQ (filed->posted, 5);
    EXPECT_EQ (filed->made.number, 1);
    EXPECT_EQ (filed->made.made_by, "anna");
    EXPECT_EQ (filed->made.organisation_number, "556000-0000");
    EXPECT_EQ (filed->made.declared.at ("49"), 125);
    ASSERT_TRUE (filed->transfer.has_value ());
    EXPECT_EQ (filed->transfer->voucher, "A 5");
    EXPECT_EQ (filed->transfer->vat_transfer, "202503");
    EXPECT_EQ (filed->made.voucher, filed->transfer->id);

    auto look {[&]
               {
                   EXPECT_EQ (m_company->info ()->lock_date, "2025-03-31");
                   EXPECT_FALSE (m_company->voucher (april.id)->posted);
                   auto after {*m_company->vat_report ("202503")};
                   EXPECT_EQ (declared (after),
                              "05=900 10=225 21=200 30=50 48=150 49=125");
                   EXPECT_EQ (remarks (after), "");
                   EXPECT_EQ (after.period.state, "reported");
                   EXPECT_EQ (after.transfers.size (), 1u);
                   EXPECT_EQ (after.period.returns.size (), 1u);
                   EXPECT_EQ (after.period.returns[0].declared,
                              filed->made.declared);
                   auto periods {*m_company->vat_periods ()};
                   EXPECT_EQ (periods[0].state, "reported");
                   EXPECT_EQ (periods[1].state, "open");
                   EXPECT_EQ (periods[1].to_pay, 25);
                   auto file {m_company->vat_file ("202503", 1)};
                   ASSERT_TRUE (file.has_value ());
                   EXPECT_EQ (file->name, "moms-202503.xml");
                   EXPECT_EQ (file->content, draft->content);
                   EXPECT_TRUE (m_company->verify ()->empty ());
               }};
    look ();
    auto event {m_company->history (1, "", true)->items[0]};
    EXPECT_EQ (event.type, "vat");
    EXPECT_EQ (event.signature, "anna");
    EXPECT_NE (event.text.find ("48 150, 49 125"), std::string::npos)
        << event.text;
    EXPECT_TRUE (event.text.ends_with (filed->made.sha256)) << event.text;
    ASSERT_NO_FATAL_FAILURE (reopen ());
    look ();

    /* A correcting entry of the transfer is one too, until something else
     * is written in it. */
    auto back {m_company->correct (filed->transfer->id,
                                   {"2025-04-02", "Fel konto"})};
    ASSERT_TRUE (back.has_value ()) << code (back);
    EXPECT_EQ (back->correction.vat_transfer, "202503");
    auto sale {m_company->update_voucher (
        back->correction.id,
        made_of ("2025-04-02", {{"1930", "125.00"}, {"3001", "-100.00"},
                                {"2611", "-25.00"}}),
        back->correction.etag)};
    ASSERT_TRUE (sale.has_value ()) << code (sale);
    EXPECT_EQ (sale->vat_transfer, "");
    EXPECT_EQ (declared (*m_company->vat_report ("202506", false)),
               "05=200 10=50 49=50");
    ASSERT_TRUE (m_company->delete_voucher (sale->id, sale->etag));

    /* Not twice, and from the same day as before. */
    report = *m_company->vat_report ("202503", false);
    EXPECT_TRUE (report.filing->transfer.empty ());
    EXPECT_EQ (code (m_company->file_vat_return ("202503", report.filing->etag)),
               "vat.unchanged");
    CompanyChange change;
    change.vat_start = "2025-04-01";
    EXPECT_EQ (code (choose (change)), "company.vat-start-fixed");
}

/* What is found when a period has been reported is dated later, and belongs
 * to it all the same: it is declared in a return that replaces the first. */
/* Design 19: the account that the VAT of a period is moved to is the one
 * that has that part in the edition of the chart that the company has when
 * the period ends. */
TEST_P (VatTest, the_vat_is_moved_to_the_account_of_the_edition)
{
    auto book {qof_session_get_book (gnc_get_current_session ())};
    ASSERT_TRUE (gnc_se_book_set_setting (book, "chart-template", "old"));
    ASSERT_TRUE (gnc_se_book_set_setting (
        book, "chart-editions",
        chart::editions_as_text ({{"2025-04-01", "new", "", ""}})));
    chart::Facts older {"old"};
    chart::Facts newer {"new"};
    newer.roles.vat_settlement = "2659";
    m_company->set_charts ({older, newer});

    ASSERT_NO_FATAL_FAILURE (report_by ("quarter", "2025-01-01"));
    enter_a_quarter ();
    enter_lines ("2025-04-01", {{"1930", "125.00"}, {"3001", "-100.00"},
                                {"2611", "-25.00"}});
    auto first {*m_company->vat_report ("202503", false)};
    ASSERT_TRUE (first.filing.has_value ());
    EXPECT_EQ (transfer (*first.filing),
               "2611 225.10, 2614 50.00, 2641 -100.15, 2645 -50.00, "
               "2650 -125.00, 3740 0.05");
    ASSERT_TRUE (file ("202503").has_value ());
    auto second {*m_company->vat_report ("202506", false)};
    ASSERT_TRUE (second.filing.has_value ());
    EXPECT_TRUE (second.filing->hindrances.empty ());
    EXPECT_EQ (transfer (*second.filing), "2611 25.00, 2659 -25.00");
    auto filed {file ("202506")};
    ASSERT_TRUE (filed.has_value ()) << code (filed);
    /* Neither is counted as VAT of a period: what was moved to one of them
     * is moved. */
    EXPECT_EQ (m_company->vat_report ("202503")->period.state, "reported");
    EXPECT_EQ (m_company->vat_report ("202506")->period.state, "reported");

    /* A server that does not know the charts has the numbers of BAS. */
    m_company->set_charts ({});
    enter_lines ("2025-07-01", {{"1930", "125.00"}, {"3001", "-100.00"},
                                {"2611", "-25.00"}});
    auto third {*m_company->vat_report ("202509", false)};
    ASSERT_TRUE (third.filing.has_value ());
    EXPECT_EQ (transfer (*third.filing), "2611 25.00, 2650 -25.00");
    EXPECT_TRUE (m_company->verify ()->empty ());
}

TEST_P (VatTest, a_reported_period_is_put_right)
{
    ASSERT_NO_FATAL_FAILURE (report_by ("quarter", "2025-01-01"));
    enter_a_quarter ();
    ASSERT_TRUE (file ("202503").has_value ());
    auto first {*m_company->vat_file ("202503", 1)};

    auto late {made_of ("2025-04-10", {{"1930", "500.00"}, {"3001", "-400.00"},
                                       {"2611", "-100.00"}})};
    late.vat_period = "202506";
    EXPECT_EQ (code (m_company->create_voucher (late)),
               "voucher.vat-period-not-reported");
    late.vat_period = "202503";
    auto made {m_company->create_voucher (late)};
    ASSERT_TRUE (made.has_value ()) << code (made);
    EXPECT_EQ (made->vat_period, "202503");
    /* It can be taken back while the voucher is preliminary. */
    late.vat_period = "";
    made = m_company->update_voucher (made->id, late, made->etag);
    ASSERT_TRUE (made.has_value ());
    EXPECT_EQ (made->vat_period, "");
    EXPECT_EQ (m_company->vat_report ("202503")->period.state, "reported");
    late.vat_period = "202503";
    made = m_company->update_voucher (made->id, late, made->etag);
    ASSERT_TRUE (made.has_value ());

    auto report {*m_company->vat_report ("202503", false)};
    EXPECT_EQ (report.period.state, "changed");
    EXPECT_EQ (declared (report), "05=1300 10=325 21=200 30=50 48=150 49=225");
    EXPECT_EQ (declared (*m_company->vat_report ("202506", false)), "");
    EXPECT_EQ (code (m_company->file_vat_return ("202503", report.filing->etag)),
               "vat.moved-not-posted");
    ASSERT_TRUE (lock ("2025-04-30").has_value ());

    auto second {file ("202503")};
    ASSERT_TRUE (second.has_value ()) << code (second);
    EXPECT_EQ (second->made.number, 2);
    EXPECT_EQ (second->posted, 0);
    /* The difference alone is moved, on the first day that is open. */
    ASSERT_TRUE (second->transfer.has_value ());
    EXPECT_EQ (second->transfer->date, "2025-05-01");
    EXPECT_FALSE (second->transfer->posted);
    std::string lines;
    for (const auto& line : second->transfer->lines)
        lines += line.account_number + " " + line.amount + " ";
    EXPECT_EQ (lines, "2611 100.00 2650 -100.00 ");
    /* It goes with the return, although it is not posted yet. */
    auto other {made_of ("2025-05-01", {{"1930", "125.00"}, {"3001", "-100.00"},
                                        {"2611", "-25.00"}})};
    EXPECT_EQ (code (m_company->update_voucher (second->transfer->id, other,
                                                second->transfer->etag)),
               "voucher.of-vat-return");
    EXPECT_EQ (code (m_company->delete_voucher (second->transfer->id,
                                                second->transfer->etag)),
               "voucher.of-vat-return");
    report = *m_company->vat_report ("202503");
    EXPECT_EQ (report.period.state, "reported");
    EXPECT_EQ (report.period.returns.size (), 2u);
    EXPECT_EQ (declared (*m_company->vat_report ("202506", false)), "");
    EXPECT_EQ (m_company->vat_file ("202503", 1)->content, first.content);
    EXPECT_NE (m_company->vat_file ("202503", 2)->content, first.content);
    EXPECT_EQ (m_company->vat_file ("202503", 2)->name, "moms-202503-2.xml");

    /* A correcting voucher says which period it belongs to as well. */
    CorrectionRequest request {"2025-05-02", "Fel kund", true, "202506"};
    EXPECT_EQ (code (m_company->correct (made->id, request)),
               "voucher.vat-period-not-reported");
    /* Unless it is told otherwise, it is that of what it corrects. */
    request.vat_period.reset ();
    auto corrected {m_company->correct (made->id, request)};
    ASSERT_TRUE (corrected.has_value ()) << code (corrected);
    EXPECT_EQ (corrected->correction.vat_period, "202503");
    EXPECT_EQ (corrected->replacement->vat_period, "202503");
    /* The two take each other out. */
    EXPECT_EQ (m_company->vat_report ("202503")->period.state, "reported");
    EXPECT_TRUE (m_company->verify ()->empty ());
}

TEST_P (VatTest, what_keeps_a_period_from_being_reported)
{
    ASSERT_NO_FATAL_FAILURE (report_by ("month", "2025-01-01"));
    enter_lines ("2025-01-10", {{"1930", "125.00"}, {"3001", "-100.00"},
                                {"2611", "-25.00"}});
    auto now {m_company->vat_periods ()->back ()};
    auto hindrances {[this] (const std::string& period)
                     {
                         std::string result;
                         for (const auto& one :
                              m_company->vat_report (period, false)
                                  ->filing->hindrances)
                             result += (result.empty () ? "" : " ") + one.code;
                         return result;
                     }};
    EXPECT_NE (hindrances (now.key).find ("vat.period-not-ended"),
               std::string::npos);
    EXPECT_EQ (code (file (now.key)), "vat.period-not-ended");

    CompanyChange change;
    change.organisation_number = "12";
    ASSERT_TRUE (choose (change).has_value ());
    EXPECT_EQ (code (file ("202501")), "vat.organisation-number-missing");
    EXPECT_EQ (code (m_company->vat_file ("202501", 0)),
               "vat.organisation-number-missing");
    change.organisation_number = "5560000000";
    ASSERT_TRUE (choose (change).has_value ());

    /* Without an account for it the VAT can stay where it is. */
    auto account {*m_company->account (m_accounts["2650"])};
    AccountChange heading;
    heading.placeholder = true;
    account = *m_company->update_account (account.id, heading, account.etag);
    EXPECT_EQ (hindrances ("202501"), "vat.settlement-account-missing");
    ASSERT_TRUE (m_company->delete_account (account.id, account.etag));
    EXPECT_EQ (hindrances ("202501"), "vat.settlement-account-missing");
    EXPECT_EQ (code (file ("202501")), "vat.settlement-account-missing");
    EXPECT_EQ (m_company->info ()->lock_date, "");
    auto filed {file ("202501", true)};
    ASSERT_TRUE (filed.has_value ()) << code (filed);
    EXPECT_FALSE (filed->transfer.has_value ());
    EXPECT_EQ (filed->made.voucher, "");
    EXPECT_EQ (filed->posted, 1);

    /* Skatteverket would not take it. */
    enter_lines ("2025-02-10", {{"1930", "100.00"}, {"3001", "-100.00"}});
    EXPECT_EQ (code (file ("202502", true)), "vat.check-failed");
    EXPECT_EQ (m_company->info ()->lock_date, "2025-01-31");

    /* Nothing at all can be reported; the period before it is named. */
    auto march {*m_company->vat_report ("202503", false)};
    EXPECT_EQ (remarks (march), "earlier-not-reported");
    EXPECT_EQ (march.remarks[0].count, 1);
    filed = file ("202503");
    ASSERT_TRUE (filed.has_value ()) << code (filed);
    EXPECT_EQ (filed->made.declared,
               (std::map<std::string, int64_t> {{"49", 0}}));
    EXPECT_NE (m_company->vat_file ("202503", 1)->content.find (
                   "<MomsBetala>0</MomsBetala>"), std::string::npos);
}

TEST_P (VatTest, vat_that_was_moved_by_hand_is_not_moved_again)
{
    ASSERT_NO_FATAL_FAILURE (report_by ("quarter", "2025-01-01"));
    enter_a_quarter ();
    enter_lines ("2025-03-31", {{"2611", "225.10"}, {"2641", "-100.15"},
                                {"2650", "-124.95"}});
    auto report {*m_company->vat_report ("202503", false)};
    EXPECT_EQ (transfer (*report.filing),
               "2614 50.00, 2645 -50.00, 2650 -0.05, 3740 0.05");
    ASSERT_TRUE (file ("202503").has_value ());
    auto balance {*m_company->trial_balance ("2025-01-01", "2025-03-31")};
    std::string closing;
    for (const auto& row : balance.rows)
        if (row.number.starts_with ("26"))
            closing += row.number + " " + row.closing + " ";
    EXPECT_EQ (closing,
               "2611 0.00 2614 0.00 2641 0.00 2645 0.00 2650 -125.00 ");
}

TEST_P (VatTest, reported_periods_stay_when_the_choice_changes)
{
    ASSERT_NO_FATAL_FAILURE (report_by ("month", "2025-01-01"));
    enter_a_quarter ();
    ASSERT_TRUE (file ("202501").has_value ());
    CompanyChange change;
    change.vat_period = "quarter";
    ASSERT_TRUE (choose (change).has_value ());
    auto periods {*m_company->vat_periods ()};
    EXPECT_EQ (periods[0].key, "202501");
    EXPECT_EQ (periods[0].due, "2025-03-12");
    EXPECT_EQ (periods[1].key, "202503");
    EXPECT_EQ (periods[1].start, "2025-02-01");
    EXPECT_EQ (periods[2].start, "2025-04-01");
    /* Also one that was left open before one that was reported. */
    ASSERT_TRUE (file ("202506").has_value ());
    change.vat_period = "month";
    ASSERT_TRUE (choose (change).has_value ());
    std::string keys;
    for (const auto& period : *m_company->vat_periods ())
        if (period.key < "202509")
            keys += period.key + period.state.substr (0, 1) + " ";
    EXPECT_EQ (keys, "202501r 202502o 202503o 202506r 202507o 202508o ");
    change.vat_period = "none";
    ASSERT_TRUE (choose (change).has_value ());
    EXPECT_EQ (m_company->vat_periods ()->size (), 2u);
}

TEST_P (VatTest, a_return_that_was_tampered_with_is_found)
{
    ASSERT_NO_FATAL_FAILURE (report_by ("quarter", "2025-01-01"));
    enter_a_quarter ();
    ASSERT_TRUE (file ("202503").has_value ());
    ASSERT_TRUE (m_company->verify ()->empty ());
    auto book {QOF_INSTANCE (qof_session_get_book (gnc_get_current_session ()))};
    auto kept {qof_instance_get_path_kvp<const char*> (
        book, {"se-vat-return:202503-1"})};
    ASSERT_TRUE (kept && *kept);
    std::string body {*kept};
    auto at {body.find ("10=225")};
    ASSERT_NE (at, std::string::npos) << body;
    body[at + 3] = '1';
    qof_instance_set_path_kvp<const char*> (book, g_strdup (body.c_str ()),
                                            {"se-vat-return:202503-1"});
    auto issues {*m_company->verify ()};
    ASSERT_EQ (issues.size (), 1u);
    EXPECT_EQ (issues[0].code, "vat-return-changed");
    EXPECT_EQ (issues[0].period, "202503");
    EXPECT_EQ (issues[0].number, 1);
}

/* --- SIE import ------------------------------------------------------- */

static const ChartSource bas_chart {"bas-2026", "sv_SE/bas_2026.gnucash-xea",
                                    "bas-2026"};

/* A company without accounts that files are read into. */
class SieTest : public DocumentTest
{
protected:
    bool with_accounts () const override { return false; }

    /* The amounts of a file that is written here, by account, in öre. */
    using Amounts = std::map<std::string, int64_t>;
    struct Books
    {
        std::string text;
        Amounts balances; /* What the balance sheet has when it ends. */
        Amounts results;  /* What the year changed on the others. */
        int vouchers {0};
    };

    static std::string kronor (int64_t ore)
    {
        std::string sign {ore < 0 ? "-" : ""};
        ore = std::abs (ore);
        auto part {std::to_string (ore % 100)};
        return sign + std::to_string (ore / 100) + "." +
            (part.size () < 2 ? "0" : "") + part;
    }

    static std::string head (const std::string& year)
    {
        auto before {std::to_string (std::stoi (year) - 1)};
        std::string text {
            "#FLAGGA 0\r\n#PROGRAM \"Andra programmet\" 3.1\r\n#FORMAT PC8\r\n"
            "#GEN " + year + "1231\r\n#SIETYP 4\r\n#FNAMN \"Testbolaget AB\"\r\n"
            "#ORGNR 556000-0000\r\n#RAR 0 " + year + "0101 " + year + "1231\r\n"
            "#RAR -1 " + before + "0101 " + before + "1231\r\n"};
        for (auto account : {"1930 Bank", "1510 Kundfordringar", "2081 Aktiekapital",
                             "2440 Leverant\x94rsskulder", "2611 Moms",
                             "2099 \"\x8frets resultat\"", "3001 F\x94rs\x84ljning",
                             "4010 Varor", "5010 Lokalhyra", "8999 Resultat",
                             "7777 Eget"})
            text += std::string {"#KONTO "} + account + "\r\n";
        return text + "#KTYP 7777 T\r\n#SRU 1930 7281\r\n#DIM 1 Avdelning\r\n"
            "#OBJEKT 1 N Norr\r\n";
    }

    /* A year of vouchers at random, that begins with @a opening. */
    static Books write_year (int year, const Amounts& opening, int vouchers,
                             unsigned seed)
    {
        std::mt19937 random {seed};
        Books made {head (std::to_string (year)), opening, {}, vouchers};
        for (const auto& [account, amount] : opening)
            made.text += "#IB 0 " + account + " " + kronor (amount) + "\r\n";
        const std::vector<std::string> accounts {
            "1930", "1510", "2440", "2611", "3001", "4010", "5010", "7777"};
        std::string body;
        std::map<std::string, int> numbers;
        for (int i = 0; i < vouchers; ++i)
        {
            std::string series {random () % 3 ? "A" : "B"};
            /* Some numbers are left out, and they do not go by date. */
            auto number {numbers[series] += random () % 20 ? 1 : 3};
            char date[16];
            std::snprintf (date, sizeof date, "%04d%02d%02d", year,
                           static_cast<int> (random () % 11) + 1,
                           static_cast<int> (random () % 28) + 1);
            body += "#VER " + series + " " + std::to_string (number) + " " +
                date + " \"Verifikation " + std::to_string (i) + "\" " + date +
                " anna\r\n{\r\n";
            int64_t sum {0};
            auto rows {2 + random () % 4};
            for (unsigned row = 0; row < rows; ++row)
            {
                auto account {accounts[random () % accounts.size ()]};
                int64_t amount {row + 1 == rows ? -sum
                                    : static_cast<int64_t> (random () % 2000000) -
                                          1000000};
                sum += amount;
                body += "#TRANS " + account + " {" +
                    (random () % 4 ? "" : "1 N") + "} " + kronor (amount) + "\r\n";
                bool result {account[0] == '3' || account[0] == '4' ||
                             account[0] == '5'};
                (result ? made.results : made.balances)[account] += amount;
            }
            body += "}\r\n";
        }
        /* The result of the year, as the last voucher. */
        int64_t result {0};
        for (const auto& [account, amount] : made.results)
            result += amount;
        body += "#VER A " + std::to_string (numbers["A"] + 1) + " " +
            std::to_string (year) + "1231 Resultat\r\n{\r\n#TRANS 8999 {} " +
            kronor (-result) + "\r\n#TRANS 2099 {} " + kronor (result) +
            "\r\n}\r\n";
        ++made.vouchers;
        made.results["8999"] -= result;
        made.balances["2099"] += result;
        for (const auto& [account, amount] : made.balances)
            made.text += "#UB 0 " + account + " " + kronor (amount) + "\r\n";
        for (const auto& [account, amount] : made.results)
            made.text += "#RES 0 " + account + " " + kronor (amount) + "\r\n";
        made.text += body;
        return made;
    }

    Result<SieCheck> look (const std::string& bytes, const SieChoices& choices = {})
    {
        return m_company->check_sie (bytes, choices, bas_chart);
    }
    Result<SieImport> import (const std::string& bytes,
                              const SieChoices& choices = {}, bool confirmed = false,
                              const std::string& name = "bok.se")
    {
        auto checked {look (bytes, choices)};
        if (!checked)
            return std::unexpected (checked.error ());
        m_found.clear ();
        for (const auto& one : checked->findings)
            m_found.push_back (one.weight + " " + one.code);
        auto stored {m_company->document_files ()->store (bytes)};
        EXPECT_TRUE (stored.has_value ());
        return m_company->import_sie ({name, "", *stored, ""}, choices, bas_chart,
                                      checked->etag, confirmed);
    }

    /* What the accounts have at the end of a year, in the trial balance. */
    void expect_balances (int year, const Books& books)
    {
        auto balance {m_company->trial_balance (std::to_string (year) + "-01-01",
                                                std::to_string (year) + "-12-31",
                                                true)};
        ASSERT_TRUE (balance.has_value ());
        auto expected {books.balances};
        expected.insert (books.results.begin (), books.results.end ());
        for (const auto& row : balance->rows)
        {
            auto one {expected.find (row.number)};
            auto amount {one == expected.end () ? 0 : one->second};
            EXPECT_EQ (row.closing, kronor (amount)) << row.number;
            if (one != expected.end ())
                expected.erase (one);
        }
        for (const auto& [account, amount] : expected)
            EXPECT_EQ (amount, 0) << account;
    }

    Page<Voucher> all ()
    {
        VoucherQuery query;
        query.limit = 1000;
        return *m_company->vouchers (query);
    }

    Strings m_found;
};

TEST_P (SieTest, accounts_that_the_file_does_not_use_are_hidden)
{
    auto file {[] (int year, const std::string& cost, const std::string& opening)
               {
                   auto y {std::to_string (year)};
                   return head (y) + "#KONTO 5020 El\r\n#SRU 5020 7411/7510\r\n" +
                       opening + "#VER A 1 " + y + "0110 Kostnad\r\n{\r\n#TRANS " +
                       cost + " {} 100\r\n#TRANS 1930 {} -100\r\n}\r\n"
                       "#VER A 2 " + y + "0111 Tom\r\n{\r\n}\r\n";
               }};
    auto first {file (2025, "5010", "#IB 0 1930 500\r\n#IB 0 2081 -500\r\n"
                      "#UB 0 1930 400\r\n#UB 0 2081 -500\r\n#RES 0 5010 100\r\n")};
    auto checked {look (first)};
    ASSERT_TRUE (checked.has_value ()) << code (checked);
    EXPECT_FALSE (checked->has_vouchers);
    EXPECT_EQ (checked->kind_reason, "balances");
    EXPECT_TRUE (checked->encoding_certain);
    EXPECT_EQ (checked->new_accounts, 12);
    EXPECT_EQ (checked->hidden_accounts, 9);
    EXPECT_EQ (checked->reconciliation.closing, "agrees");
    EXPECT_EQ (checked->reconciliation.compared, 3);
    EXPECT_EQ (checked->reconciliation.opening, "from-file");
    ASSERT_EQ (checked->balance_entries.size (), 1u);
    const auto& entry {checked->balance_entries[0]};
    EXPECT_EQ (entry.origin, "opening");
    EXPECT_EQ (entry.date, "2024-12-31");
    EXPECT_EQ (entry.rows, 2);
    EXPECT_EQ (entry.debit, "500.00");
    ASSERT_EQ (checked->finding_counts.size (), 1u);
    EXPECT_EQ (checked->finding_counts[0].code, "sie.voucher-voided");
    EXPECT_EQ (checked->finding_counts[0].effect, "numbering");
    EXPECT_EQ (checked->series.at (0).voided, "2");

    ASSERT_TRUE (import (first).has_value ());
    auto by_number {[this] (const std::string& number)
                    {
                        for (const auto& one : *m_company->accounts ())
                            if (one.number == number)
                                return one;
                        ADD_FAILURE () << number;
                        return gcse::Account {};
                    }};
    EXPECT_FALSE (by_number ("5010").hidden);
    EXPECT_FALSE (by_number ("50").hidden);
    EXPECT_TRUE (by_number ("5020").hidden);
    EXPECT_TRUE (by_number ("40").hidden);
    EXPECT_EQ (by_number ("5020").reporting_code, "7411/7510");

    /* The next year has something on one of them. */
    if (std::string {GetParam ()} == "xml")
        g_usleep (1100000);
    auto second {file (2026, "5020", "")};
    checked = look (second);
    ASSERT_TRUE (checked.has_value ()) << code (checked);
    EXPECT_TRUE (checked->has_vouchers);
    EXPECT_EQ (checked->shown_accounts, 1);
    SieChoices choices;
    choices.kind = "books";
    ASSERT_TRUE (import (second, choices, true).has_value ()) << m_found.size ();
    EXPECT_FALSE (by_number ("5020").hidden);
    EXPECT_TRUE (by_number ("40").hidden);
    EXPECT_TRUE (found ().empty ());
}

/* They stand in the list where they were entered, whichever way it is asked
 * for and however large its pages are. */
TEST_P (SieTest, voided_vouchers_are_in_the_list)
{
    auto file {head ("2025")};
    auto ver {[&file] (int number, const char* date, const char* text, bool rows)
              {
                  file += "#VER A " + std::to_string (number) + " " + date + " \"" +
                      text + "\" " + date + " BO\r\n{\r\n" +
                      (rows ? "#TRANS 5010 {} 100\r\n#TRANS 1930 {} -100\r\n" : "") +
                      "}\r\n";
              }};
    ver (1, "20250110", "Kostnad", true);
    ver (2, "20250110", "Dubblett", false);
    ver (3, "20250109", "Kostnad", true);
    ver (4, "20250111", "Fel belopp", false);
    ver (5, "20250112", "Kostnad", true);
    ver (6, "20250112", "Dubblett", false);
    SieChoices choices;
    choices.kind = "books";
    ASSERT_TRUE (import (file, choices, true).has_value ());

    auto listed {[this] (VoucherQuery query, int limit)
                 {
                     std::vector<std::string> numbers;
                     query.limit = limit;
                     do
                     {
                         auto page {m_company->vouchers (query)};
                         EXPECT_TRUE (page.has_value ()) << code (page);
                         if (!page)
                             break;
                         EXPECT_LE (page->items.size (), static_cast<size_t> (limit));
                         for (const auto& one : page->items)
                             numbers.push_back (one.voucher);
                         query.after = page->next;
                     }
                     while (!query.after.empty () && numbers.size () < 20);
                     return numbers;
                 }};
    const std::vector<std::string> by_date {"A 3", "A 1", "A 2", "A 4", "A 5", "A 6"};
    auto backwards {by_date};
    std::reverse (backwards.begin (), backwards.end ());
    for (int limit : {1, 2, 3, 5, 6, 100})
    {
        VoucherQuery query;
        EXPECT_EQ (listed (query, limit), by_date) << limit;
        query.descending = true;
        EXPECT_EQ (listed (query, limit), backwards) << limit;
        query.by_entry = true;
        EXPECT_EQ (listed (query, limit), backwards) << limit;
        query.descending = false;
        EXPECT_EQ (listed (query, limit), by_date) << limit;
    }
    auto only {[&listed] (auto change)
               {
                   VoucherQuery query;
                   change (query);
                   return listed (query, 2);
               }};
    using Numbers = std::vector<std::string>;
    EXPECT_EQ (only ([] (auto& q) { q.text = "dubb"; }), (Numbers {"A 2", "A 6"}));
    EXPECT_EQ (only ([] (auto& q) { q.voucher = "a4"; }), Numbers {"A 4"});
    EXPECT_EQ (only ([] (auto& q) { q.voucher = "4"; }), Numbers {"A 4"});
    EXPECT_EQ (only ([] (auto& q) { q.from = "2025-01-11"; }),
               (Numbers {"A 4", "A 5", "A 6"}));
    EXPECT_EQ (only ([] (auto& q) { q.to = "2025-01-10"; }),
               (Numbers {"A 3", "A 1", "A 2"}));
    EXPECT_EQ (only ([] (auto& q) { q.posted = true; }), by_date);
    EXPECT_EQ (only ([] (auto& q) { q.posted = false; }), Numbers {});
    EXPECT_EQ (only ([] (auto& q) { q.series = "B"; }), Numbers {});
    EXPECT_EQ (only ([] (auto& q) { q.amount = "100"; }),
               (Numbers {"A 3", "A 1", "A 5"}));
    EXPECT_EQ (only ([] (auto& q) { q.documents = false; }),
               (Numbers {"A 3", "A 1", "A 5"}));
    VoucherQuery whole;
    whole.whole = 11; /* Three with two lines each, and three without any. */
    EXPECT_EQ (code (m_company->vouchers (whole)), "report.too-large");
    whole.whole = 12;
    EXPECT_EQ (m_company->vouchers (whole)->items.size (), 6u);

    auto look_at {[this]
                  {
                      VoucherQuery query;
                      query.voucher = "A 2";
                      return m_company->vouchers (query)->items.at (0);
                  }};
    auto one {look_at ()};
    EXPECT_TRUE (one.voided);
    EXPECT_TRUE (one.posted);
    EXPECT_EQ (one.id.size (), 32u);
    EXPECT_EQ (one.date, "2025-01-10");
    EXPECT_EQ (one.text, "Dubblett");
    EXPECT_EQ (one.period, "2025");
    EXPECT_EQ (one.number, 2);
    EXPECT_GT (one.entered, 0);
    EXPECT_TRUE (one.lines.empty ());
    ASSERT_TRUE (one.origin.has_value ());
    EXPECT_EQ (one.origin->import, 1);
    EXPECT_EQ (one.origin->voucher, "A 2");
    EXPECT_EQ (one.origin->signature, "BO");
    EXPECT_FALSE (one.origin->program.empty ());
    EXPECT_EQ (m_company->voucher (one.id)->etag, one.etag);

    /* Nothing can be done with it. */
    EXPECT_EQ (code (m_company->update_voucher (one.id, {}, one.etag)),
               "voucher.voided");
    EXPECT_EQ (code (m_company->delete_voucher (one.id, one.etag)),
               "voucher.voided");
    EXPECT_EQ (code (m_company->correct (one.id, {})), "voucher.voided");
    auto kept {m_company->documents ({})};
    ASSERT_TRUE (kept.has_value ());
    ASSERT_FALSE (kept->items.empty ());
    EXPECT_EQ (code (m_company->link_document (kept->items[0].id, one.id)),
               "voucher.voided");
    EXPECT_EQ (code (m_company->voucher (std::string (32, 'a'))),
               "voucher.not-found");
    EXPECT_TRUE (found ().empty ());

    ASSERT_NO_FATAL_FAILURE (open_with_documents ());
    auto again {look_at ()};
    EXPECT_EQ (again.id, one.id);
    EXPECT_EQ (again.etag, one.etag);
    EXPECT_EQ (again.sequence, one.sequence);
    EXPECT_TRUE (found ().empty ());
}

TEST_P (SieTest, a_company_moves_in_year_by_year)
{
    auto first {write_year (2025, {{"1930", 10000000}, {"2081", -5000000},
                                   {"2440", -5000000}}, 250, 1)};
    auto events {m_company->history (1000)->items.size ()};
    auto checked {look (first.text)};
    ASSERT_TRUE (checked.has_value ()) << code (checked);
    EXPECT_FALSE (checked->stopped);
    EXPECT_FALSE (checked->to_confirm);
    EXPECT_TRUE (checked->findings.empty ()) << checked->findings[0].code;
    EXPECT_EQ (checked->kind, "books");
    EXPECT_EQ (checked->encoding, "cp437");
    EXPECT_EQ (checked->vouchers, 251);
    EXPECT_EQ (checked->balance_vouchers, 1);
    EXPECT_EQ (checked->new_accounts, 11);
    EXPECT_EQ (checked->lock_date, "2025-12-31");
    /* Nothing has been done. */
    EXPECT_EQ (m_company->history (1000)->items.size (), events);
    EXPECT_TRUE (m_company->accounts ()->empty ());
    EXPECT_EQ (look (first.text)->etag, checked->etag);

    auto made {import (first.text)};
    ASSERT_TRUE (made.has_value ()) << code (made) << made.error ().message;
    EXPECT_EQ (made->number, 1);
    EXPECT_EQ (made->vouchers, 251);
    EXPECT_EQ (made->imported_by, "anna");
    EXPECT_EQ (made->start, "2025-01-01");
    EXPECT_EQ (m_company->info ()->lock_date, "2025-12-31");
    EXPECT_EQ (m_company->info ()->report_layout, "bas-2026");
    ASSERT_NO_FATAL_FAILURE (expect_balances (2025, first));
    EXPECT_TRUE (found ().empty ());

    /* One entry for all of it, beside those of the year, the series, the
     * dimension, the settings and the file. */
    std::map<std::string, int> types;
    for (const auto& event : m_company->history (1000)->items)
        ++types[event.type];
    EXPECT_EQ (types["import"], 1);
    EXPECT_EQ (types["account"], 0);
    auto last {m_company->history (1, "", true)->items.at (0)};
    EXPECT_EQ (last.type, "import");
    EXPECT_NE (last.text.find ("bok.se"), std::string::npos);
    EXPECT_NE (last.text.find (made->sha256), std::string::npos);

    /* As it is read again from where it is stored. */
    ASSERT_NO_FATAL_FAILURE (open_with_documents ());
    EXPECT_TRUE (found ().empty ());
    ASSERT_NO_FATAL_FAILURE (expect_balances (2025, first));
    EXPECT_EQ (m_company->history (1, "", true)->items.at (0).type, "import");
    std::map<std::string, gcse::Account> accounts;
    for (const auto& account : *m_company->accounts ())
    {
        accounts[account.number] = account;
        m_accounts[account.number] = account.id;
    }
    EXPECT_EQ (accounts["2440"].name, "Leverantörsskulder");
    EXPECT_EQ (accounts["2440"].parent, accounts["24"].id);
    EXPECT_TRUE (accounts["24"].placeholder);
    EXPECT_EQ (accounts["7777"].type, "asset");
    EXPECT_EQ (accounts["1930"].reporting_code, "7281");
    EXPECT_EQ (accounts.count ("1010"), 0u);

    /* The vouchers have what the file said of them. */
    int with_objects {0}, transfers {0};
    for (const auto& voucher : all ().items)
    {
        EXPECT_TRUE (voucher.posted);
        ASSERT_TRUE (voucher.origin.has_value ());
        EXPECT_EQ (voucher.origin->import, 1);
        if (voucher.series == "IB")
        {
            EXPECT_EQ (voucher.date, "2024-12-31");
            EXPECT_EQ (voucher.origin->voucher, "#IB");
            continue;
        }
        EXPECT_EQ (voucher.origin->voucher, voucher.voucher);
        transfers += voucher.origin->entered.empty ();
        for (const auto& line : voucher.lines)
            for (const auto& object : line.objects)
            {
                ++with_objects;
                EXPECT_EQ (object.dimension_name, "Avdelning");
                EXPECT_EQ (object.name, "Norr");
            }
    }
    EXPECT_EQ (transfers, 1); /* The last voucher has no day of entry. */
    EXPECT_GT (with_objects, 50);

    /* The report of the result has the year in it, and not zero. */
    EXPECT_FALSE (m_company->history ()->items.empty ());

    /* The file is kept, and is not for the inbox. */
    EXPECT_TRUE (inbox ().empty ());
    auto file {m_company->document (made->document)};
    ASSERT_TRUE (file.has_value ());
    EXPECT_EQ (file->import, 1);
    EXPECT_EQ (*m_company->document_files ()->read (file->sha256), first.text);
    EXPECT_EQ (code (m_company->delete_document (file->id, file->etag)),
               "document.of-import");

    /* The same year once more. */
    EXPECT_EQ (code (import (first.text)), "sie.stopped");
    EXPECT_TRUE (std::count (m_found.begin (), m_found.end (),
                             "stops sie.year-has-vouchers"));
    EXPECT_TRUE (std::count (m_found.begin (), m_found.end (),
                             "confirm sie.imported-before"));

    /* The next year, which begins with what the last one ended with; its
     * vouchers are numbered from 1 again. */
    auto second {write_year (2026, first.balances, 100, 2)};
    SieChoices choices;
    choices.lock_date = "2026-06-30";
    if (std::string {GetParam ()} == "xml")
        g_usleep (1100000);
    made = import (second.text, choices);
    ASSERT_TRUE (made.has_value ()) << code (made) << made.error ().message;
    EXPECT_TRUE (m_found.empty ()) << m_found[0];
    EXPECT_EQ (made->number, 2);
    EXPECT_EQ (made->accounts, 0);
    EXPECT_EQ (made->balance_vouchers, 0);
    EXPECT_EQ (m_company->info ()->lock_date, "2026-06-30");
    ASSERT_NO_FATAL_FAILURE (expect_balances (2026, second));
    EXPECT_TRUE (found ().empty ());
    EXPECT_EQ (m_company->fiscal_years ()->size (), 2u);

    /* It goes on here. */
    if (std::string {GetParam ()} == "xml")
        g_usleep (1100000);
    auto entered {enter ("2026-07-15", "Här", "10.00", "5010", "1930")};
    ASSERT_TRUE (entered.has_value ()) << code (entered);
    ASSERT_TRUE (lock ("2026-07-31").has_value ());
    int64_t most {0};
    for (const auto& voucher : all ().items)
        if (voucher.series == "A" && voucher.period == "2026" &&
            voucher.id != entered->id)
            most = std::max (most, voucher.number);
    EXPECT_EQ (m_company->voucher (entered->id)->number, most + 1);
    EXPECT_TRUE (found ().empty ());
    auto imports {m_company->sie_imports ()};
    ASSERT_EQ (imports->size (), 2u);
    EXPECT_EQ (imports->at (0).program, "Andra programmet 3.1");
    EXPECT_EQ (imports->at (0).file_name, "bok.se");
    EXPECT_EQ (imports->at (0).series.substr (0, 4), "A 1-");
}

TEST_P (SieTest, the_year_before_comes_from_its_balances)
{
    auto file {head ("2025") +
        "#IB -1 1930 1000\r\n#IB -1 2081 -1000\r\n#UB -1 1930 1600\r\n"
        "#UB -1 2081 -1000\r\n#RES -1 3001 -1000\r\n#RES -1 5010 400\r\n"
        "#IB 0 1930 1600\r\n#IB 0 2081 -1000\r\n#IB 0 2099 -600\r\n"
        "#VER A 1 20250301 Hyra\r\n{\r\n#TRANS 5010 {} 50\r\n"
        "#TRANS 1930 {} -50\r\n}\r\n"};
    auto made {import (file)};
    ASSERT_TRUE (made.has_value ()) << code (made) << made.error ().message;
    EXPECT_TRUE (m_found.empty ()) << m_found[0];
    EXPECT_EQ (made->balance_vouchers, 3);
    EXPECT_EQ (m_company->fiscal_years ()->size (), 2u);
    /* The year before has its income and its rent, though its result was
     * moved to equity on its last day. */
    auto before {*m_company->trial_balance ("2024-01-01", "2024-12-31")};
    std::map<std::string, std::string> closing;
    for (const auto& row : before.rows)
        closing[row.number] = row.closing;
    EXPECT_EQ (closing["3001"], "-1000.00");
    EXPECT_EQ (closing["5010"], "400.00");
    EXPECT_EQ (closing["2099"], "-600.00");
    EXPECT_EQ (closing["1930"], "1600.00");
    auto now {*m_company->trial_balance ("2025-01-01", "2025-12-31")};
    for (const auto& row : now.rows)
        closing[row.number] = row.opening;
    EXPECT_EQ (closing["1930"], "1600.00");
    EXPECT_EQ (closing["5010"], "0.00");
    EXPECT_TRUE (found ().empty ());
}

TEST_P (SieTest, a_series_with_vouchers_without_rows_alone)
{
    auto made {import (head ("2025") + "#IB 0 1930 100\r\n#IB 0 2081 -100\r\n"
                       "#VER A 1 20250301 Hyra\r\n{\r\n#TRANS 5010 {} 50\r\n"
                       "#TRANS 1930 {} -50\r\n}\r\n"
                       "#VER B 2 20250302 Makulerad\r\n{\r\n}\r\n")};
    ASSERT_TRUE (made.has_value ()) << code (made) << made.error ().message;
    EXPECT_TRUE (found ().empty ());
    /* The numbers are not used for others. */
    auto series {*m_company->series ()};
    auto b {std::find_if (series.begin (), series.end (),
                          [] (const auto& one) { return one.code == "B"; })};
    ASSERT_NE (b, series.end ());
    reopen ();
    EXPECT_TRUE (found ().empty ());
}

TEST_P (SieTest, what_is_not_to_be_done_is_refused)
{
    auto file {head ("2025") + "#IB 0 1930 100\r\n#VER \"\" 1 20250301 Hyra\r\n"
        "{\r\n#TRANS 5010 {} 50\r\n#TRANS 1930 {} -50\r\n}\r\n"};
    auto checked {look (file)};
    ASSERT_TRUE (checked.has_value ());
    EXPECT_TRUE (checked->to_confirm);
    EXPECT_EQ (checked->difference, "100.00");
    EXPECT_EQ (checked->difference_account, "2099");
    ASSERT_EQ (checked->series.size (), 1u);
    EXPECT_EQ (checked->series[0].code, "A");
    EXPECT_EQ (code (import (file)), "sie.not-confirmed");
    SieChoices choices;
    choices.kind = "x";
    EXPECT_EQ (code (look (file, choices)), "sie.kind-unknown");
    choices = {};
    choices.encoding = "latin";
    EXPECT_EQ (code (look (file, choices)), "sie.encoding-unknown");
    choices = {};
    choices.lock_date = "2025";
    EXPECT_EQ (code (look (file, choices)), "date.invalid");
    EXPECT_EQ (code (import ("<html>")), "sie.stopped");
    EXPECT_EQ (m_found, Strings {"stops sie.not-a-sie-file"});

    /* Other choices than those that were looked at, and a company that has
     * changed since. */
    auto stored {m_company->document_files ()->store (file)};
    choices = {};
    choices.difference_account = "2081";
    EXPECT_EQ (code (m_company->import_sie ({"x.se", "", *stored, ""}, choices,
                                            bas_chart, checked->etag, true)),
               "conflict");
    add_account ("1930", "Vårt", "bank");
    EXPECT_EQ (code (m_company->import_sie ({"x.se", "", *stored, ""}, {},
                                            bas_chart, checked->etag, true)),
               "conflict");
    EXPECT_FALSE (m_company->needs_reload ());
    EXPECT_TRUE (m_company->sie_imports ()->empty ());

    if (std::string {GetParam ()} == "xml")
        g_usleep (1100000);
    auto made {import (file, choices, true)};
    ASSERT_TRUE (made.has_value ()) << code (made) << made.error ().message;
    EXPECT_NE (m_company->history (1, "", true)->items.at (0).text.find (
                   "sie.opening-not-balanced"), std::string::npos);
    for (const auto& account : *m_company->accounts ())
        if (account.number == "1930")
        {
            EXPECT_EQ (account.name, "Vårt");
        }
    EXPECT_TRUE (found ().empty ());
}

TEST_P (SieTest, vouchers_from_another_system_are_entered)
{
    add_account ("1930", "Bank", "bank");
    add_account ("7010", "Löner", "expense");
    const std::string file {
        "#FLAGGA 0\n#PROGRAM Löneprogrammet 1\n#FORMAT PC8\n#GEN 20250131\n"
        "#SIETYP 4\n#OBJEKT 6 P1 \"Projekt ett\"\n"
        "#VER L 8 20250125 \"Löner januari\" 20250126 bo\n{\n"
        "#TRANS 7010 {6 P1} 100 \"\" Anna\n#TRANS 1930 {} -100\n}\n"
        "#VER L 7 20250120 Förskott 20250120 bo\n{\n"
        "#TRANS 7010 {} 10\n#TRANS 1930 {} -10\n#TRANS 1930 {} 0\n}\n"};
    auto made {import (file, {}, false, "lön.si")};
    ASSERT_TRUE (made.has_value ()) << code (made) << made.error ().message;
    EXPECT_TRUE (m_found.empty ());
    EXPECT_EQ (made->kind, "vouchers");
    EXPECT_EQ (made->vouchers, 2);
    auto vouchers {all ().items};
    ASSERT_EQ (vouchers.size (), 2u);
    /* In the order that they were entered there, and with the file. */
    EXPECT_EQ (vouchers[0].origin->voucher, "L 7");
    EXPECT_LT (vouchers[0].sequence, vouchers[1].sequence);
    EXPECT_EQ (vouchers[0].lines.size (), 2u);
    const auto& pay {vouchers[1]};
    EXPECT_FALSE (pay.posted);
    EXPECT_EQ (pay.origin->signature, "bo");
    EXPECT_EQ (pay.origin->entered, "2025-01-26");
    ASSERT_EQ (pay.documents.size (), 1u);
    EXPECT_EQ (pay.documents[0].name, "lön.si");
    EXPECT_EQ (pay.lines[0].text, "Anna");
    ASSERT_EQ (pay.lines[0].objects.size (), 1u);
    EXPECT_EQ (pay.lines[0].objects[0].dimension_name, "Projekt");
    EXPECT_TRUE (inbox ().empty ());
    EXPECT_EQ (m_company->document (made->document)->import, 0);

    /* They can be changed; the objects are what is said then. */
    if (std::string {GetParam ()} == "xml")
        g_usleep (1100000);
    NewVoucher changed {pay.date, pay.text, pay.series, pay.lines};
    changed.lines[1].objects = {{"1", "N", "Norr"}};
    auto updated {m_company->update_voucher (pay.id, changed, pay.etag)};
    ASSERT_TRUE (updated.has_value ()) << code (updated);
    EXPECT_NE (updated->etag, pay.etag);
    EXPECT_EQ (updated->lines[0].objects.size (), 1u);
    EXPECT_EQ (updated->lines[1].objects.at (0).code, "N");
    EXPECT_TRUE (updated->origin.has_value ());
    for (const auto& wrong : {LineObject {"", "N", ""}, LineObject {"1000", "N", ""},
                              LineObject {"0", "N", ""}, LineObject {"1", "", ""},
                              LineObject {"1", std::string (2000, 'x'), ""}})
    {
        changed.lines[1].objects = {wrong};
        EXPECT_EQ (code (m_company->update_voucher (pay.id, changed,
                                                    updated->etag)),
                   "voucher.objects-invalid");
    }

    /* Posted here, with numbers of our own, and corrected. */
    ASSERT_TRUE (lock ("2025-01-31").has_value ());
    EXPECT_EQ (m_company->voucher (pay.id)->voucher, "A 2");
    auto corrected {m_company->correct (pay.id, {"2025-02-01", "Fel", true})};
    ASSERT_TRUE (corrected.has_value ());
    for (const auto& one : {corrected->correction, *corrected->replacement})
    {
        EXPECT_FALSE (one.origin.has_value ());
        std::map<std::string, std::string> codes;
        for (const auto& line : one.lines)
            for (const auto& object : line.objects)
                codes[line.account_number] += object.code;
        EXPECT_EQ (codes, (std::map<std::string, std::string> {{"1930", "N"},
                                                               {"7010", "P1"}}));
    }
    EXPECT_TRUE (found ().empty ());

    /* The same file again, now in a posted period. */
    EXPECT_EQ (code (import (file)), "sie.stopped");
    SieChoices choices;
    choices.redate = true;
    EXPECT_EQ (code (import (file, choices)), "sie.not-confirmed");
    EXPECT_EQ (m_found, Strings {"confirm sie.imported-before"});
    if (std::string {GetParam ()} == "xml")
        g_usleep (1100000);
    made = import (file, choices, true);
    ASSERT_TRUE (made.has_value ()) << code (made);
    int moved {0};
    for (const auto& voucher : all ().items)
        moved += voucher.date == "2025-02-01" &&
            voucher.text == "Förskott (2025-01-20)";
    EXPECT_EQ (moved, 1);
}

TEST_P (SieTest, a_change_in_what_was_imported_is_found)
{
    auto file {write_year (2025, {}, 5, 3)};
    ASSERT_TRUE (import (file.text).has_value ());
    ASSERT_TRUE (found ().empty ());
    auto book {QOF_INSTANCE (qof_session_get_book (gnc_get_current_session ()))};
    auto kept {qof_instance_get_path_kvp<const char*> (book, {"se-import:1"})};
    ASSERT_TRUE (kept && *kept);
    std::string body {*kept};
    body[0] = body[0] == '0' ? '1' : '0';
    qof_instance_set_path_kvp<const char*> (book, g_strdup (body.c_str ()),
                                            {"se-import:1"});
    auto issues {*m_company->verify ()};
    ASSERT_EQ (issues.size (), 2u);
    EXPECT_EQ (issues[0].code, "import-changed");
    EXPECT_EQ (issues[0].number, 1);
}

/* --- SIE export ------------------------------------------------------- */

/* The amounts of a list of balances of a year, by account. */
static std::map<std::string, int64_t>
amounts_of (const std::vector<sie::Balance>& balances, int year)
{
    std::map<std::string, int64_t> result;
    for (const auto& one : balances)
        if (one.year == year)
            result[one.account] += one.amount;
    return result;
}

/* Those of what a file was written from that are not zero. */
static std::map<std::string, int64_t>
not_zero (const std::map<std::string, int64_t>& amounts)
{
    std::map<std::string, int64_t> result;
    for (const auto& [account, amount] : amounts)
        if (amount != 0)
            result.emplace (account, amount);
    return result;
}

/* A voucher of a file as text, to compare with: its series, number, day,
 * text and rows. */
static std::string
told (const sie::Voucher& voucher)
{
    auto text {voucher.series + " " + voucher.number + " " +
               sie::format_date (voucher.date) + " " + voucher.text};
    for (const auto& row : voucher.rows)
    {
        text += " | " + row.account + " " + sie::format_amount (row.amount);
        for (const auto& object : row.objects)
            text += " {" + object.dimension + " " + object.code + "}";
    }
    return text;
}

TEST_P (SieTest, the_books_of_a_year_are_written_as_a_file)
{
    auto first {write_year (2025, {{"1930", 10000000}, {"2081", -5000000},
                                   {"2440", -5000000}}, 60, 11)};
    ASSERT_TRUE (import (first.text).has_value ());
    auto second {write_year (2026, first.balances, 40, 12)};
    if (std::string {GetParam ()} == "xml")
        g_usleep (1100000);
    auto made {import (second.text)};
    ASSERT_TRUE (made.has_value ()) << code (made) << made.error ().message;

    auto written {m_company->sie_export (
        {4, "2026", true, "GnuCash SE", "1.2", "anna"})};
    ASSERT_TRUE (written.has_value ()) << code (written);
    EXPECT_EQ (written->type, 4);
    EXPECT_EQ (written->file_name, "Testbolaget AB 2026 SIE4.se");
    EXPECT_EQ (written->year.start, "2026-01-01");
    ASSERT_TRUE (written->previous.has_value ());
    EXPECT_EQ (written->previous->end, "2025-12-31");
    EXPECT_EQ (written->vouchers, second.vouchers);
    EXPECT_EQ (written->voided, 0);
    EXPECT_EQ (written->preliminary, 0);
    EXPECT_EQ (written->objects, 1);
    EXPECT_EQ (written->replaced, 0);
    /* The year was imported and posted, and nobody has closed it. */
    ASSERT_EQ (written->remarks.size (), 1u);
    EXPECT_EQ (written->remarks[0].code, "sie-export.year-open");

    auto file {sie::read (written->bytes)};
    EXPECT_TRUE (file.findings.empty ())
        << file.findings[0].code << " " << file.findings[0].detail;
    EXPECT_EQ (file.checksum, sie::Checksum::RIGHT);
    EXPECT_EQ (file.encoding, sie::Encoding::CP437);
    EXPECT_EQ (file.type, 4);
    EXPECT_EQ (file.program, "GnuCash SE");
    EXPECT_EQ (file.program_version, "1.2");
    EXPECT_EQ (file.written_by, "anna");
    EXPECT_EQ (file.company, "Testbolaget AB");
    EXPECT_EQ (file.organisation_number, "556000-0000");
    EXPECT_EQ (file.currency, "SEK");
    EXPECT_EQ (sie::format_date (file.years.at (0).start), "2026-01-01");
    EXPECT_EQ (sie::format_date (file.years.at (-1).end), "2025-12-31");
    EXPECT_EQ (sie::format_date (*file.covers), "2026-12-31");
    /* The accounts of the file, with what was said of them. */
    std::map<std::string, sie::Account> accounts;
    for (const auto& account : file.accounts)
        accounts[account.number] = account;
    EXPECT_EQ (accounts.at ("1930").type, 'T');
    EXPECT_EQ (accounts.at ("1930").sru, Strings {"7281"});
    EXPECT_EQ (accounts.at ("2081").type, 'S');
    EXPECT_EQ (accounts.at ("3001").type, 'I');
    EXPECT_EQ (accounts.at ("5010").type, 'K');
    EXPECT_EQ (accounts.at ("7777").name, "Eget");
    /* The balances are those that the two years were written with. */
    EXPECT_EQ (amounts_of (file.opening, 0), not_zero (first.balances));
    EXPECT_EQ (amounts_of (file.closing, -1), not_zero (first.balances));
    EXPECT_EQ (amounts_of (file.closing, 0), not_zero (second.balances));
    EXPECT_EQ (amounts_of (file.results, 0), not_zero (second.results));
    EXPECT_EQ (amounts_of (file.results, -1), not_zero (first.results));
    /* The months of an account come to what the year changed on it. */
    std::map<std::string, int64_t> months;
    for (const auto& one : file.periods)
        if (one.year == 0)
            months[one.account] += one.amount;
    for (const auto& [account, amount] : second.results)
        EXPECT_EQ (months[account], amount) << account;
    for (const auto& [account, amount] : second.balances)
        EXPECT_EQ (months[account],
                   amount - (first.balances.contains (account)
                                 ? first.balances.at (account) : 0)) << account;
    /* What belongs to the object is a part of that. */
    ASSERT_EQ (file.objects.size (), 1u);
    EXPECT_EQ (file.objects[0].name, "Norr");
    ASSERT_EQ (file.dimensions.size (), 1u);
    EXPECT_EQ (file.dimensions[0].name, "Avdelning");
    std::map<std::string, int64_t> of_object, in_vouchers;
    for (const auto& one : file.object_periods)
        if (one.year == 0)
            of_object[one.account] += one.amount;
    /* The vouchers are those of the file that was read in, with their
     * series and numbers. */
    std::set<std::string> here, there;
    for (const auto& voucher : file.vouchers)
    {
        here.insert (told (voucher));
        EXPECT_EQ (voucher.sum (), 0) << told (voucher);
        EXPECT_TRUE (voucher.entered.has_value ());
        for (const auto& row : voucher.rows)
            if (!row.objects.empty ())
                in_vouchers[row.account] += row.amount;
    }
    for (const auto& voucher : sie::read (second.text).vouchers)
        there.insert (told (voucher));
    EXPECT_EQ (here, there);
    EXPECT_EQ (not_zero (of_object), not_zero (in_vouchers));
    /* A series at a time, by number. */
    for (size_t i = 1; i < file.vouchers.size (); ++i)
    {
        const auto& a {file.vouchers[i - 1]};
        const auto& b {file.vouchers[i]};
        EXPECT_TRUE (a.series < b.series ||
                     (a.series == b.series &&
                      std::stoi (a.number) < std::stoi (b.number)))
            << told (a) << " before " << told (b);
    }

    /* The other types hold less, and the same of what they hold. */
    for (int type : {1, 2, 3})
    {
        auto less {m_company->sie_export ({type, "2026-07-01", true, "", "", ""})};
        ASSERT_TRUE (less.has_value ()) << code (less);
        EXPECT_EQ (less->vouchers, 0);
        EXPECT_EQ (less->objects, type == 3 ? 1 : 0);
        EXPECT_EQ (less->file_name,
                   "Testbolaget AB 2026 SIE" + std::to_string (type) + ".se");
        auto read {sie::read (less->bytes)};
        EXPECT_TRUE (read.findings.empty ());
        EXPECT_EQ (read.type, type);
        EXPECT_TRUE (read.vouchers.empty ());
        EXPECT_EQ (read.periods.empty (), type == 1);
        EXPECT_EQ (read.object_periods.empty (), type < 3);
        EXPECT_EQ (amounts_of (read.closing, 0), not_zero (second.balances));
        EXPECT_EQ (amounts_of (read.results, 0), not_zero (second.results));
    }
    EXPECT_TRUE (found ().empty ());
}

TEST_P (SieTest, a_file_that_is_written_is_read_in_elsewhere)
{
    auto first {write_year (2025, {{"1930", 10000000}, {"2081", -10000000}},
                            50, 21)};
    ASSERT_TRUE (import (first.text).has_value ());
    auto second {write_year (2026, first.balances, 30, 22)};
    if (std::string {GetParam ()} == "xml")
        g_usleep (1100000);
    ASSERT_TRUE (import (second.text).has_value ());

    /* What the books say, to compare with. */
    auto say {[this] ()
    {
        Strings said;
        for (auto year : {"2025", "2026"})
        {
            auto balance {m_company->trial_balance (
                std::string {year} + "-01-01", std::string {year} + "-12-31")};
            EXPECT_TRUE (balance.has_value ());
            for (const auto& row : balance->rows)
                said.push_back (std::string {year} + " " + row.number + " " +
                                row.name + " " + row.type + " " + row.opening +
                                " " + row.debit + " " + row.credit + " " +
                                row.closing);
        }
        for (const auto& voucher : all ().items)
        {
            if (voucher.date < "2025-01-01")
                continue;
            auto text {voucher.voucher + " " + voucher.date + " " + voucher.text +
                       (voucher.posted ? " posted" : " preliminary")};
            for (const auto& line : voucher.lines)
            {
                text += " | " + line.account_number + " " + line.amount;
                for (const auto& object : line.objects)
                    text += " {" + object.dimension + " " + object.code + " " +
                        object.name + "}";
            }
            said.push_back (text);
        }
        std::sort (said.begin (), said.end ());
        return said;
    }};
    auto before {say ()};
    ASSERT_GT (before.size (), 80u);
    auto year_one {m_company->sie_export ({4, "2025", true, "GnuCash SE", "", ""})};
    auto year_two {m_company->sie_export ({4, "2026", true, "GnuCash SE", "", ""})};
    ASSERT_TRUE (year_one.has_value ()) << code (year_one);
    ASSERT_TRUE (year_two.has_value ()) << code (year_two);

    /* Another company, with nothing in it. */
    m_company.reset ();
    m_uri = another_store ("copy");
    auto created {Company::create (m_uri, new_company ())};
    ASSERT_TRUE (created.has_value ()) << created.error ().code;
    m_company = std::move (*created);
    ASSERT_NO_FATAL_FAILURE (open_with_documents ());

    auto moved {import (year_one->bytes)};
    ASSERT_TRUE (moved.has_value ()) << code (moved) << moved.error ().message;
    EXPECT_TRUE (m_found.empty ()) << m_found[0];
    if (std::string {GetParam ()} == "xml")
        g_usleep (1100000);
    moved = import (year_two->bytes);
    ASSERT_TRUE (moved.has_value ()) << code (moved) << moved.error ().message;
    EXPECT_TRUE (m_found.empty ()) << m_found[0];
    EXPECT_EQ (say (), before);
    EXPECT_TRUE (found ().empty ());
    EXPECT_EQ (m_company->sie_imports ()->at (0).program, "GnuCash SE");
}

TEST_P (SieTest, what_is_preliminary_or_voided_in_a_file)
{
    auto file {head ("2025") +
        "#VER A 1 20250110 Hyra\r\n{\r\n#TRANS 5010 {} 100\r\n"
        "#TRANS 1930 {} -100\r\n}\r\n"
        "#VER A 2 20250111 \"Fel fr\x86n b\x94rjan\"\r\n{\r\n}\r\n"
        "#VER A 3 20250112 Varor\r\n{\r\n#TRANS 4010 {} 40\r\n"
        "#TRANS 1930 {} -40\r\n}\r\n"};
    SieChoices choices;
    choices.kind = "books";
    choices.lock_date = "2025-06-30";
    auto made {import (file, choices, true)};
    ASSERT_TRUE (made.has_value ()) << code (made) << made.error ().message;
    std::map<std::string, std::string> ids;
    for (const auto& account : *m_company->accounts ())
        ids[account.number] = account.id;
    if (std::string {GetParam ()} == "xml")
        g_usleep (1100000);
    auto entered {m_company->create_voucher (
        {"2025-08-01", "Inte bokf\u00f6rd \u2013 \u0141", "",
         {{ids["5010"], "7.00", "", "", "", ""},
          {ids["1930"], "-7.00", "", "", "", ""}}})};
    ASSERT_TRUE (entered.has_value ()) << code (entered);

    auto posted {m_company->sie_export ({4, "2025", true, "GnuCash SE", "", ""})};
    ASSERT_TRUE (posted.has_value ()) << code (posted);
    EXPECT_EQ (posted->vouchers, 3);
    EXPECT_EQ (posted->voided, 1);
    EXPECT_EQ (posted->preliminary, 1);
    EXPECT_EQ (posted->replaced, 0);
    EXPECT_FALSE (posted->previous.has_value ());
    auto read {sie::read (posted->bytes)};
    EXPECT_TRUE (read.findings.empty ());
    EXPECT_FALSE (read.years.contains (-1));
    ASSERT_EQ (read.vouchers.size (), 3u);
    EXPECT_EQ (read.vouchers[1].number, "2");
    EXPECT_EQ (read.vouchers[1].text, "Fel fr\u00e5n b\u00f6rjan");
    EXPECT_TRUE (read.vouchers[1].rows.empty ());
    /* The balances are of what is posted, through the day that the books
     * are posted through. */
    EXPECT_EQ (sie::format_date (*read.covers), "2025-06-30");
    EXPECT_EQ (amounts_of (read.closing, 0).at ("1930"), -14000);
    EXPECT_EQ (amounts_of (read.results, 0).at ("5010"), 10000);

    /* With what is preliminary: it has no number, its dash is a hyphen,
     * and the letter that the codepage lacks is a question mark. */
    auto whole {m_company->sie_export ({4, "2025", false, "GnuCash SE", "", ""})};
    ASSERT_TRUE (whole.has_value ()) << code (whole);
    EXPECT_EQ (whole->vouchers, 4);
    EXPECT_EQ (whole->preliminary, 1);
    EXPECT_EQ (whole->replaced, 1);
    read = sie::read (whole->bytes);
    ASSERT_EQ (read.vouchers.size (), 4u);
    EXPECT_EQ (read.vouchers[3].number, "");
    EXPECT_EQ (read.vouchers[3].text, "Inte bokf\u00f6rd - ?");
    EXPECT_EQ (sie::format_date (*read.covers), "2025-08-31");
    EXPECT_EQ (amounts_of (read.closing, 0).at ("1930"), -14700);
    EXPECT_EQ (amounts_of (read.results, 0).at ("5010"), 10700);
}

TEST_P (SieTest, what_cannot_be_a_file_is_refused_and_what_is_odd_is_said)
{
    auto file {head ("2025") +
        "#VER A 1 20250110 Hyra\r\n{\r\n#TRANS 5010 {} 50\r\n"
        "#TRANS 1930 {} -50\r\n}\r\n"};
    SieChoices choices;
    choices.kind = "books";
    auto made {import (file, choices, true)};
    ASSERT_TRUE (made.has_value ()) << code (made) << made.error ().message;
    EXPECT_EQ (code (m_company->sie_export ({0, "2025", true, "", "", ""})),
               "sie-export.type-unknown");
    EXPECT_EQ (code (m_company->sie_export ({5, "2025", true, "", "", ""})),
               "sie-export.type-unknown");
    EXPECT_EQ (code (m_company->sie_export ({4, "", true, "", "", ""})),
               "fiscal-year.not-found");
    EXPECT_EQ (code (m_company->sie_export ({4, "1899", true, "", "", ""})),
               "fiscal-year.not-found");
    /* The year after: nobody has moved the result of the first one, and
     * so the balances that it opens with do not come to zero. */
    auto next {m_company->sie_export ({1, "2026-03-01", true, "", "", ""})};
    ASSERT_TRUE (next.has_value ()) << code (next);
    EXPECT_EQ (next->year.start, "2026-01-01");
    ASSERT_TRUE (next->previous.has_value ());
    ASSERT_EQ (next->remarks.size (), 2u);
    EXPECT_EQ (next->remarks[0].code, "sie-export.opening-not-zero");
    EXPECT_EQ (next->remarks[0].detail, "-50.00");
    EXPECT_EQ (next->remarks[1].code, "sie-export.year-open");
    auto read {sie::read (next->bytes)};
    EXPECT_EQ (amounts_of (read.results, -1).at ("5010"), 5000);
    EXPECT_TRUE (amounts_of (read.results, 0).empty ());

    /* An account whose number a file cannot hold, once something is on
     * it. */
    std::map<std::string, std::string> ids;
    for (const auto& account : *m_company->accounts ())
        ids[account.number] = account.id;
    auto odd {m_company->create_account ({"19A", "Kassa i l\u00e5da", "cash"})};
    if (!odd)
    {
        /* Such a number cannot be given here, then. */
        EXPECT_EQ (code (odd), "account.number-invalid");
        return;
    }
    EXPECT_TRUE (m_company->sie_export ({4, "2025", true, "", "", ""}).has_value ());
    if (std::string {GetParam ()} == "xml")
        g_usleep (1100000);
    ASSERT_TRUE (m_company->create_voucher (
        {"2026-02-01", "L\u00e5dan", "",
         {{odd->id, "5.00", "", "", "", ""},
          {ids["1930"], "-5.00", "", "", "", ""}}}).has_value ());
    auto refused {m_company->sie_export ({4, "2026-02-01", false, "", "", ""})};
    EXPECT_EQ (code (refused), "sie-export.account-number");
    EXPECT_NE (refused.error ().message.find ("19A"), std::string::npos);
    /* What is posted has nothing on it. */
    EXPECT_TRUE (
        m_company->sie_export ({4, "2026-02-01", true, "", "", ""}).has_value ());
}

INSTANTIATE_TEST_SUITE_P (Storage, SieTest, ::testing::ValuesIn (storages ()));
INSTANTIATE_TEST_SUITE_P (Storage, ChartTest, ::testing::ValuesIn (storages ()));
INSTANTIATE_TEST_SUITE_P (Storage, VatTest, ::testing::ValuesIn (storages ()));

INSTANTIATE_TEST_SUITE_P (Storage, CoreTest, ::testing::ValuesIn (storages ()));
INSTANTIATE_TEST_SUITE_P (Storage, DocumentTest, ::testing::ValuesIn (storages ()));
