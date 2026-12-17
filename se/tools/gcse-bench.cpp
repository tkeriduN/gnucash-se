// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file gcse-bench.cpp
 *  @brief Generate a book of a given size and measure what the engine
 *  costs with it: load time, memory, the time of single writes and of
 *  the reads that the reports need; and what the command layer costs on
 *  top of it, for what its callers ask most.
 *
 *  The numbers decide whether the engine stays behind the API (design
 *  05). The same program is run against XML, SQLite and PostgreSQL.
 *
 *      gcse-bench generate URI [--accounts=N] [--years=N] [--per-year=N]
 *                               [--no-lock] [--bank-share=PERCENT]
 *                               [--language=sv|en]
 *      gcse-bench measure URI [--ops=N] [--load-only]
 *      gcse-bench queries URI [--ops=N] [--language=sv|en]
 *      gcse-bench selftest
 *
 *  Run from the build tree with GNC_UNINSTALLED=YES and
 *  GNC_BUILDDIR=<build directory>, so that the engine finds its backends.
 */

#include <config.h>

#include <glib.h>
#include <glib/gstdio.h>

#include <gcse-core.hpp>
#include <gnc-se.hpp>

#include <Account.h>
#include <Account.hpp>
#include <Split.h>
#include <Transaction.h>
#include <TransLog.h>
#include <gnc-commodity.h>
#include <gnc-date.h>
#include <gnc-engine.h>
#include <qof.h>
#include <qofbook.h>
#include <qofsession.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <random>
#include <string>
#include <vector>

namespace
{

using Clock = std::chrono::steady_clock;

double
seconds_since (Clock::time_point start)
{
    return std::chrono::duration<double> (Clock::now () - start).count ();
}

/* Time one call, in milliseconds. */
double
time_ms (const std::function<void ()>& work)
{
    auto start {Clock::now ()};
    work ();
    return seconds_since (start) * 1000.0;
}

struct Options
{
    std::string command;
    std::string uri;
    int accounts = 1300;   /* About the size of a BAS chart of accounts. */
    int years = 5;
    int per_year = 10000;  /* Transactions per fiscal year. */
    int ops = 50;          /* Repetitions of each timed write. */
    bool lock = true;      /* Lock each month as GnuCash SE would. */
    int bank_share = 0;    /* Per cent of the transactions with a line on
                            * one and the same account. */
    std::string language = "sv"; /* Of the company, and of the process
                                  * that opens it with "queries". */
    bool load_only = false;
};

GDate
make_date (int year, int month, int day)
{
    GDate date;
    g_date_clear (&date, 1);
    g_date_set_dmy (&date, static_cast<GDateDay> (day),
                    static_cast<GDateMonth> (month),
                    static_cast<GDateYear> (year));
    return date;
}

int
this_year ()
{
    GDate today;
    g_date_clear (&today, 1);
    g_date_set_time_t (&today, time (nullptr));
    return g_date_get_year (&today);
}

/* The process's memory in megabytes, as the kernel reports it: what it
 * holds now and the most it has held. Zero where /proc is missing. */
struct Memory
{
    double now_mb = 0;
    double peak_mb = 0;
};

Memory
memory ()
{
    Memory result;
    std::ifstream status {"/proc/self/status"};
    std::string line;
    while (std::getline (status, line))
    {
        long kb = 0;
        if (std::sscanf (line.c_str (), "VmRSS: %ld kB", &kb) == 1)
            result.now_mb = static_cast<double> (kb) / 1024.0;
        else if (std::sscanf (line.c_str (), "VmHWM: %ld kB", &kb) == 1)
            result.peak_mb = static_cast<double> (kb) / 1024.0;
    }
    return result;
}

bool
session_ok (QofSession* session, const char* what)
{
    if (qof_session_get_error (session) == ERR_BACKEND_NO_ERR)
        return true;
    auto message {qof_session_get_error_message (session)};
    std::fprintf (stderr, "gcse-bench: %s failed: error %d %s\n", what,
                  static_cast<int> (qof_session_get_error (session)),
                  message ? message : "");
    return false;
}

void
start_engine ()
{
    qof_init ();
    gnc_engine_init (0, nullptr);
    xaccLogDisable (); /* No transaction log beside the book. */
}

/* --- generate --------------------------------------------------------- */

GNCAccountType
type_for_code (int code)
{
    switch (code / 1000)
    {
    case 1:
        return ACCT_TYPE_ASSET;
    case 2:
        return ACCT_TYPE_LIABILITY;
    case 3:
        return ACCT_TYPE_INCOME;
    default:
        return ACCT_TYPE_EXPENSE;
    }
}

/* A flat chart of @a count accounts with four-digit numbers spread over
 * 1000-8999. The names are made up: no data from BAS. */
std::vector<Account*>
make_accounts (QofBook* book, gnc_commodity* currency, int count)
{
    std::vector<Account*> accounts;
    auto root {gnc_account_create_root (book)};
    for (int i = 0; i < count; ++i)
    {
        auto code {1000 + static_cast<int> (8000LL * i / count)};
        auto code_text {std::to_string (code)};
        auto name {"Konto " + code_text};
        auto account {xaccMallocAccount (book)};
        xaccAccountBeginEdit (account);
        xaccAccountSetCode (account, code_text.c_str ());
        xaccAccountSetName (account, name.c_str ());
        xaccAccountSetType (account, type_for_code (code));
        xaccAccountSetCommodity (account, currency);
        gnc_account_append_child (root, account);
        /* As the command layer has it: no running balances. */
        gnc_account_set_defer_bal_computation (account, TRUE);
        xaccAccountCommitEdit (account);
        accounts.push_back (account);
    }
    return accounts;
}

/* The number of the account that stands for the bank account, in a book
 * that is made here: the first one from 1930 on. Real books have most of
 * their lines on a few accounts, and what costs per line of an account
 * does not show in a book whose lines are spread evenly. */
const int BANK_FROM = 1930;

Account*
bank_account (const std::vector<Account*>& accounts)
{
    for (auto account : accounts)
        if (std::atoi (xaccAccountGetCode (account)) >= BANK_FROM)
            return account;
    return accounts.front ();
}

/* A balanced transaction with two to four splits on random accounts. With
 * @a bank, that share (in per cent) of them have their first split on
 * it. */
Transaction*
add_transaction (QofBook* book, gnc_commodity* currency,
                 const std::vector<Account*>& accounts, std::mt19937_64& random,
                 const GDate& posted, time64 entered, const std::string& text,
                 Account* bank = nullptr, int bank_share = 0)
{
    std::uniform_int_distribution<size_t> pick_account {0, accounts.size () - 1};
    std::uniform_int_distribution<int> pick_splits {2, 4};
    std::uniform_int_distribution<int64_t> pick_ore {100, 5000000};

    auto trans {xaccMallocTransaction (book)};
    xaccTransBeginEdit (trans);
    xaccTransSetCurrency (trans, currency);
    xaccTransSetDatePostedGDate (trans, posted);
    xaccTransSetDateEnteredSecs (trans, entered);
    xaccTransSetDescription (trans, text.c_str ());
    auto splits {pick_splits (random)};
    /* Nothing more is drawn without a bank account, so that the books
     * without one are the same as they have always been. */
    bool on_bank {bank && bank_share > 0 &&
                  std::uniform_int_distribution<int> {1, 100}(random) <=
                      bank_share};
    int64_t sum = 0;
    for (int i = 0; i < splits; ++i)
    {
        auto ore {i + 1 < splits ? pick_ore (random) : -sum};
        sum += ore;
        auto split {xaccMallocSplit (book)};
        xaccSplitSetParent (split, trans);
        auto account {accounts[pick_account (random)]};
        xaccSplitSetAccount (split, on_bank && i == 0 ? bank : account);
        xaccSplitSetAmount (split, gnc_numeric_create (ore, 100));
        xaccSplitSetValue (split, gnc_numeric_create (ore, 100));
    }
    xaccTransCommitEdit (trans);
    return trans;
}

int
generate (const Options& options)
{
    start_engine ();
    auto session {qof_session_new (qof_book_new ())};
    auto book {qof_session_get_book (session)};
    auto currency {gnc_commodity_table_lookup (
        gnc_commodity_table_get_table (book), GNC_COMMODITY_NS_CURRENCY, "SEK")};
    if (!currency)
    {
        std::fprintf (stderr, "gcse-bench: no SEK in the commodity table\n");
        return 1;
    }

    auto start {Clock::now ()};
    std::mt19937_64 random {20261127};
    auto accounts {make_accounts (book, currency, options.accounts)};
    auto bank {options.bank_share > 0 ? bank_account (accounts) : nullptr};
    /* What makes the book a company that a book host opens: the load on
     * the API (K1) is measured on the same books as the engine alone. */
    gnc_se_book_set_setting (book, "company-name", "Mätbolaget AB");
    gnc_se_book_set_setting (book, "currency", "SEK");
    gnc_se_book_set_setting (book, "language", options.language.c_str ());

    /* Whole calendar years, the last one being last year, so that every
     * date is in the past. The last two months are left open: that is
     * where "measure" adds its transactions. */
    auto last_year {this_year () - 1};
    auto first_year {last_year - options.years + 1};
    auto per_month {std::max (1, options.per_year / 12)};
    time64 sequence = 0;
    int locks = 0;
    for (int year = first_year; year <= last_year; ++year)
    {
        auto defined {gnc_se_book_define_fiscal_year (
            book, make_date (year, 1, 1), make_date (year, 12, 31))};
        if (!defined.ok)
        {
            std::fprintf (stderr, "gcse-bench: fiscal year %d: %s\n", year,
                          defined.error.c_str ());
            return 1;
        }
        for (int month = 1; month <= 12; ++month)
        {
            auto days {static_cast<int> (g_date_get_days_in_month (
                static_cast<GDateMonth> (month),
                static_cast<GDateYear> (year)))};
            std::uniform_int_distribution<int> pick_day {1, days};
            for (int i = 0; i < per_month; ++i)
            {
                auto day {pick_day (random)};
                /* Entered at noon on the day it is dated, plus a running
                 * second so that the order of entry is unambiguous. */
                auto entered {gnc_dmy2time64_neutral (day, month, year) +
                              (++sequence % 43000)};
                add_transaction (book, currency, accounts, random,
                                 make_date (year, month, day), entered,
                                 "Verifikation " + std::to_string (sequence),
                                 bank, options.bank_share);
            }
            if (!options.lock || (year == last_year && month > 10))
                continue;
            auto locked {gnc_se_lock_through (
                book, make_date (year, month, days), "bench")};
            if (!locked.ok)
            {
                std::fprintf (stderr, "gcse-bench: lock %d-%02d: %s\n", year,
                              month, locked.error.c_str ());
                return 1;
            }
            ++locks;
        }
        if (options.lock && year < last_year)
        {
            auto closed {gnc_se_close_fiscal_year (
                book, make_date (year, 12, 31), "bench")};
            if (!closed.ok)
            {
                std::fprintf (stderr, "gcse-bench: close %d: %s\n", year,
                              closed.error.c_str ());
                return 1;
            }
        }
    }
    auto built {seconds_since (start)};

    start = Clock::now ();
    qof_session_begin (session, options.uri.c_str (), SESSION_NEW_OVERWRITE);
    if (!session_ok (session, "creating the store"))
        return 1;
    qof_session_save (session, nullptr);
    if (!session_ok (session, "saving"))
        return 1;
    auto saved {seconds_since (start)};

    auto transactions {qof_collection_count (
        qof_book_get_collection (book, GNC_ID_TRANS))};
    auto splits {
        qof_collection_count (qof_book_get_collection (book, GNC_ID_SPLIT))};
    std::printf ("generated: %d accounts, %u transactions, %u splits, "
                 "%d fiscal years, %d locks, %zu history events\n",
                 options.accounts, transactions, splits, options.years, locks,
                 gnc_se_book_get_history (book).size ());
    if (bank)
        std::printf ("account %s has a line of %d%% of the transactions: %zu "
                     "lines\n",
                     xaccAccountGetCode (bank), options.bank_share,
                     xaccAccountGetSplits (bank).size ());
    std::printf ("built in memory in %.1f s, saved in %.1f s, peak memory "
                 "%.0f MB\n",
                 built, saved, memory ().peak_mb);

    qof_session_end (session);
    qof_session_destroy (session);
    return 0;
}

/* --- measure ---------------------------------------------------------- */

struct Timing
{
    std::string name;
    std::vector<double> ms;
};

void
print_timing (const Timing& timing)
{
    auto sorted {timing.ms};
    std::sort (sorted.begin (), sorted.end ());
    if (sorted.empty ())
        return;
    auto at {[&sorted] (double share) {
        auto index {static_cast<size_t> (
            share * static_cast<double> (sorted.size () - 1) + 0.5)};
        return sorted[std::min (index, sorted.size () - 1)];
    }};
    std::printf ("| %-34s | %4zu | %10.2f | %10.2f | %10.2f |\n",
                 timing.name.c_str (), sorted.size (), at (0.5), at (0.95),
                 sorted.back ());
}

struct VoucherRow
{
    std::string series;
    std::string period;
    int64_t number;
};

int
measure (const Options& options)
{
    start_engine ();
    auto before {memory ()};

    auto start {Clock::now ()};
    auto session {qof_session_new (qof_book_new ())};
    qof_session_begin (session, options.uri.c_str (), SESSION_NORMAL_OPEN);
    if (!session_ok (session, "opening"))
        return 1;
    qof_session_load (session, nullptr);
    if (!session_ok (session, "loading"))
        return 1;
    auto loaded {seconds_since (start)};
    auto after {memory ()};
    /* Loading frees much of what it allocates (the rows it read), but
     * the allocator keeps the memory. A server gives it back once. */
#ifdef __GLIBC__
    malloc_trim (0);
#endif
    auto trimmed {memory ()};

    auto book {qof_session_get_book (session)};
    auto root {gnc_book_get_root_account (book)};
    std::vector<Account*> accounts;
    auto descendants {gnc_account_get_descendants (root)};
    for (auto node = descendants; node; node = node->next)
        accounts.push_back (static_cast<Account*> (node->data));
    g_list_free (descendants);
    if (accounts.size () < 2)
    {
        std::fprintf (stderr, "gcse-bench: the book has no accounts\n");
        return 1;
    }
    auto currency {xaccAccountGetCommodity (accounts.front ())};
    auto lock_date {gnc_se_book_get_lock_date (book)};
    if (!lock_date && !options.load_only)
    {
        std::fprintf (stderr, "gcse-bench: the book has no lock date; "
                              "make it with \"generate\"\n");
        return 1;
    }

    std::printf ("book: %zu accounts, %u transactions, %u splits, "
                 "%zu history events\n",
                 accounts.size (),
                 qof_collection_count (
                     qof_book_get_collection (book, GNC_ID_TRANS)),
                 qof_collection_count (
                     qof_book_get_collection (book, GNC_ID_SPLIT)),
                 gnc_se_book_get_history (book).size ());
    std::printf ("load: %.2f s; memory %.0f MB after load (%.0f MB before), "
                 "%.0f MB after giving freed memory back, peak %.0f MB\n\n",
                 loaded, after.now_mb, before.now_mb, trimmed.now_mb,
                 after.peak_mb);
    if (options.load_only)
    {
        qof_session_end (session);
        qof_session_destroy (session);
        return 0;
    }

    std::mt19937_64 random {4711};
    std::vector<Timing> timings;

    /* New transactions in the open period, the day after the lock date
     * and four weeks on. */
    Timing add {"new transaction", {}};
    std::vector<Transaction*> added;
    auto entered {gnc_time (nullptr)};
    for (int i = 0; i < options.ops; ++i)
    {
        auto posted {*lock_date};
        g_date_add_days (&posted, 1 + static_cast<guint> (i % 28));
        add.ms.push_back (time_ms ([&] {
            added.push_back (add_transaction (
                book, currency, accounts, random, posted, entered + i,
                "Mätning " + std::to_string (i)));
        }));
    }
    timings.push_back (add);

    Timing edit {"change a transaction's text", {}};
    for (size_t i = 0; i < added.size (); ++i)
    {
        auto text {"Mätning, ändrad " + std::to_string (i)};
        edit.ms.push_back (time_ms ([&] {
            xaccTransBeginEdit (added[i]);
            xaccTransSetDescription (added[i], text.c_str ());
            xaccTransCommitEdit (added[i]);
        }));
    }
    timings.push_back (edit);

    /* Changes to the book itself: with the SQL backend each one writes
     * all of the book's key-value pairs again. */
    Timing counter {"next invoice number (book counter)", {}};
    for (int i = 0; i < options.ops; ++i)
        counter.ms.push_back (time_ms ([&] {
            g_free (qof_book_increment_and_format_counter (book, "gncInvoice"));
        }));
    timings.push_back (counter);

    Timing rename {"rename an account (history event)", {}};
    for (int i = 0; i < options.ops; ++i)
    {
        auto account {accounts[static_cast<size_t> (i) % accounts.size ()]};
        auto name {std::string {xaccAccountGetName (account)} + " *"};
        rename.ms.push_back (time_ms ([&] {
            xaccAccountBeginEdit (account);
            xaccAccountSetName (account, name.c_str ());
            xaccAccountCommitEdit (account);
        }));
    }
    timings.push_back (rename);

    /* Four weeks on from the lock date: what was just added, and what
     * "generate" left open in those weeks. */
    Timing lock {"lock four weeks", {}};
    int locked = 0;
    {
        auto through {*lock_date};
        g_date_add_days (&through, 28);
        GncSeLockResult result {};
        lock.ms.push_back (time_ms (
            [&] { result = gnc_se_lock_through (book, through, "bench"); }));
        if (!result.ok)
            std::fprintf (stderr, "gcse-bench: lock: %s\n",
                          result.error.c_str ());
        locked = result.locked;
    }
    timings.push_back (lock);

    /* The reads behind the reports, for the latest fiscal year in the
     * book: the one the lock date is in. */
    auto year {gnc_se_book_get_fiscal_year (book, *lock_date)};
    auto from {gnc_time64_get_day_start_gdate (&year.start)};
    auto to {gnc_time64_get_day_end_gdate (&year.end)};
    const int reads = 5;

    Timing balances {"balance of every account", {}};
    for (int i = 0; i < reads; ++i)
        balances.ms.push_back (time_ms ([&] {
            for (auto account : accounts)
                (void)xaccAccountGetBalanceAsOfDate (account, to);
        }));
    timings.push_back (balances);

    Timing ledger {"general ledger, one fiscal year", {}};
    size_t ledger_rows = 0;
    for (int i = 0; i < reads; ++i)
        ledger.ms.push_back (time_ms ([&] {
            ledger_rows = 0;
            for (auto account : accounts)
            {
                auto running {gnc_numeric_zero ()};
                for (auto split : xaccAccountGetSplits (account))
                {
                    auto posted {
                        xaccTransGetDate (xaccSplitGetParent (split))};
                    if (posted < from || posted > to)
                        continue;
                    running = gnc_numeric_add_fixed (
                        running, xaccSplitGetValue (split));
                    ++ledger_rows;
                }
            }
        }));
    timings.push_back (ledger);

    Timing vouchers {"voucher list, one fiscal year", {}};
    size_t voucher_rows = 0;
    for (int i = 0; i < reads; ++i)
        vouchers.ms.push_back (time_ms ([&] {
            struct Collect
            {
                time64 from;
                time64 to;
                std::vector<VoucherRow> rows;
            } collect {from, to, {}};
            qof_collection_foreach (
                qof_book_get_collection (book, GNC_ID_TRANS),
                [] (QofInstance* instance, gpointer data) {
                    auto into {static_cast<Collect*> (data)};
                    auto trans {GNC_TRANSACTION (instance)};
                    auto posted {xaccTransGetDate (trans)};
                    if (posted < into->from || posted > into->to)
                        return;
                    into->rows.push_back ({gnc_se_trans_get_series (trans),
                                           gnc_se_trans_get_period (trans),
                                           gnc_se_trans_get_number (trans)});
                },
                &collect);
            std::sort (collect.rows.begin (), collect.rows.end (),
                       [] (const VoucherRow& a, const VoucherRow& b) {
                           if (a.series != b.series)
                               return a.series < b.series;
                           if (a.period != b.period)
                               return a.period < b.period;
                           return a.number < b.number;
                       });
            voucher_rows = collect.rows.size ();
        }));
    timings.push_back (vouchers);

    Timing verify {"verify series and history", {}};
    size_t issues = 0;
    verify.ms.push_back (
        time_ms ([&] { issues = gnc_se_verify (book).size (); }));
    timings.push_back (verify);

    Timing save {"save (writes the whole file for XML)", {}};
    save.ms.push_back (time_ms ([&] { qof_session_save (session, nullptr); }));
    if (!session_ok (session, "saving"))
        return 1;
    timings.push_back (save);

    std::printf ("| %-34s | %4s | %10s | %10s | %10s |\n", "operation", "n",
                 "median ms", "p95 ms", "max ms");
    std::printf ("|---|---|---|---|---|\n");
    for (const auto& timing : timings)
        print_timing (timing);
    std::printf ("\nthe lock posted %d transactions (%.2f ms each), ledger "
                 "rows %zu, voucher rows %zu, issues from verify %zu, memory "
                 "now %.0f MB, peak %.0f MB\n",
                 locked, locked > 0 ? lock.ms.front () / locked : 0.0,
                 ledger_rows, voucher_rows, issues, memory ().now_mb,
                 memory ().peak_mb);

    qof_session_end (session);
    qof_session_destroy (session);
    return issues == 0 ? 0 : 1;
}

/* --- queries ---------------------------------------------------------- */

/* What the command layer takes for what its callers ask most, on a book
 * that is opened as a book host opens it. The book gets --ops new
 * vouchers in the months that "generate" left open. */
int
queries (const Options& options)
{
    /* A company is opened by a process in its own language. */
    if (auto ready {gcse::init_process ({options.language, "Europe/Stockholm"})};
        !ready)
    {
        std::fprintf (stderr, "gcse-bench: %s\n", ready.error ().message.c_str ());
        return 1;
    }
    auto start {Clock::now ()};
    auto opened {gcse::Company::open (options.uri)};
    if (!opened)
    {
        std::fprintf (stderr, "gcse-bench: %s: %s\n", opened.error ().code.c_str (),
                      opened.error ().message.c_str ());
        return 1;
    }
    auto& company {**opened};
    company.set_actor ("bench");
    std::printf ("opened in %.2f s, memory %.0f MB\n", seconds_since (start),
                 memory ().now_mb);

    auto accounts {company.accounts ()};
    if (!accounts || accounts->size () < 3)
    {
        std::fprintf (stderr, "gcse-bench: the book has no chart of accounts\n");
        return 1;
    }
    const gcse::Account* bank = nullptr;
    for (const auto& account : *accounts)
        if (!bank && std::atoi (account.number.c_str ()) >= BANK_FROM)
            bank = &account;
    if (!bank)
        bank = &accounts->front ();
    const auto& other {bank == &accounts->back () ? accounts->front ()
                                                  : accounts->back ()};

    auto year {this_year () - 1};
    auto first_day {std::to_string (year) + "-01-01"};
    auto last_day {std::to_string (year) + "-12-31"};
    int failures = 0;
    auto must {[&failures] (const char* what, bool ok, const gcse::Error* error)
               {
                   if (ok)
                       return;
                   if (failures++ == 0)
                       std::fprintf (stderr, "gcse-bench: %s: %s\n", what,
                                     error ? error->message.c_str () : "");
               }};
    std::vector<Timing> timings;
    auto timed {[&] (const char* name, int times,
                     const std::function<void ()>& work)
                {
                    Timing timing {name, {}};
                    for (int i = 0; i < times; ++i)
                        timing.ms.push_back (time_ms (work));
                    timings.push_back (std::move (timing));
                }};
    auto list {[&] (const char* what, gcse::VoucherQuery query)
               {
                   auto page {company.vouchers (query)};
                   must (what, page.has_value (), page ? nullptr : &page.error ());
                   return page ? page->next : std::string {};
               }};

    /* The very first of each kind, which builds whatever is kept. */
    gcse::VoucherQuery latest;
    latest.limit = 50;
    latest.descending = true;
    timed ("first list of vouchers", 1, [&] { list ("vouchers", latest); });
    timed ("first trial balance", 1, [&] {
        auto balance {company.trial_balance (first_day, last_day)};
        must ("trial balance", balance.has_value (),
              balance ? nullptr : &balance.error ());
    });

    std::string second_page;
    timed ("vouchers, the latest 50", options.ops,
           [&] { second_page = list ("vouchers", latest); });
    timed ("vouchers, the page after", options.ops, [&] {
        auto query {latest};
        query.after = second_page;
        list ("vouchers, next page", query);
    });
    timed ("vouchers, in the order of entry", options.ops, [&] {
        auto query {latest};
        query.by_entry = true;
        list ("vouchers by entry", query);
    });
    timed ("vouchers, one month", options.ops, [&] {
        auto query {latest};
        query.from = std::to_string (year) + "-06-01";
        query.to = std::to_string (year) + "-06-30";
        list ("vouchers of a month", query);
    });
    timed ("vouchers, not posted", options.ops, [&] {
        auto query {latest};
        query.posted = false;
        list ("vouchers not posted", query);
    });
    timed ("vouchers, of the bank account", options.ops, [&] {
        auto query {latest};
        query.account = bank->id;
        list ("vouchers of an account", query);
    });
    timed ("vouchers, searched by text", options.ops, [&] {
        auto query {latest};
        query.text = "verifikation 77";
        list ("vouchers by text", query);
    });
    timed ("trial balance, the year", options.ops, [&] {
        auto balance {company.trial_balance (first_day, last_day)};
        must ("trial balance", balance.has_value (),
              balance ? nullptr : &balance.error ());
    });
    timed ("trial balance, posted only", options.ops, [&] {
        auto balance {company.trial_balance (first_day, last_day, true)};
        must ("trial balance", balance.has_value (),
              balance ? nullptr : &balance.error ());
    });
    timed ("ledger, the bank account, a year", options.ops, [&] {
        gcse::LedgerQuery query;
        query.account = bank->id;
        query.from = first_day;
        query.to = last_day;
        auto ledger {company.ledger (query)};
        must ("ledger", ledger.has_value (), ledger ? nullptr : &ledger.error ());
    });
    timed ("ledger, another account, a year", options.ops, [&] {
        gcse::LedgerQuery query;
        query.account = other.id;
        query.from = first_day;
        query.to = last_day;
        auto ledger {company.ledger (query)};
        must ("ledger", ledger.has_value (), ledger ? nullptr : &ledger.error ());
    });

    /* Writes, each one a command of its own that is saved, and the
     * reads that follow a write. */
    std::vector<std::string> made;
    int number = 0;
    auto new_voucher {[&] (const gcse::Account& debit, const gcse::Account& credit)
                      {
                          gcse::NewVoucher voucher;
                          voucher.date = std::to_string (year) + "-12-" +
                              (number % 28 < 9 ? "0" : "") +
                              std::to_string (number % 28 + 1);
                          voucher.text = "Bench " + std::to_string (++number);
                          voucher.lines = {{debit.id, "125.50", "", "", "", ""},
                                           {credit.id, "-125.50", "", "", "", ""}};
                          auto created {company.create_voucher (voucher)};
                          must ("new voucher", created.has_value (),
                                created ? nullptr : &created.error ());
                          if (created)
                              made.push_back (created->id);
                      }};
    timed ("new voucher on the bank account", options.ops,
           [&] { new_voucher (other, *bank); });
    timed ("new voucher on other accounts", options.ops,
           [&] { new_voucher (other, (*accounts)[accounts->size () / 2]); });
    timed ("new voucher, then the latest 50", options.ops, [&] {
        new_voucher (other, *bank);
        list ("vouchers", latest);
    });
    timed ("new voucher, then trial balance", options.ops, [&] {
        new_voucher (other, *bank);
        auto balance {company.trial_balance (first_day, last_day)};
        must ("trial balance", balance.has_value (),
              balance ? nullptr : &balance.error ());
    });
    size_t next = 0;
    timed ("one voucher by its id", options.ops, [&] {
        if (made.empty ())
            return;
        auto voucher {company.voucher (made[next++ % made.size ()])};
        must ("voucher", voucher.has_value (),
              voucher ? nullptr : &voucher.error ());
    });

    /* VAT, reported by the month for five years: boxes for the accounts
     * where a chart has VAT and sales, and then the overview of the periods
     * and the report of one. */
    gcse::VatSuggestions boxes {"bench", {}};
    for (const auto& account : *accounts)
    {
        auto code {std::atoi (account.number.c_str ())};
        if (code >= 2600 && code < 2640)
            boxes.boxes[account.number] = "10";
        else if (code >= 2640 && code < 2700)
            boxes.boxes[account.number] = "48";
        else if (code >= 3000 && code < 3700)
            boxes.boxes[account.number] = "05";
    }
    if (auto found {company.vat_box_suggestions (boxes)}; found)
    {
        std::vector<std::string> all;
        for (const auto& item : found->items)
            all.push_back (item.account);
        auto changed {all.empty ()
                          ? gcse::Result<int> {0}
                          : company.accept_vat_boxes (boxes, all, found->etag)};
        must ("VAT boxes", changed.has_value (),
              changed ? nullptr : &changed.error ());
        std::printf ("%zu accounts have a box of the VAT return\n",
                     boxes.boxes.size ());
    }
    else
        must ("VAT boxes", false, &found.error ());
    if (auto info {company.info ()}; info)
    {
        gcse::CompanyChange change;
        change.vat_period = "month";
        change.vat_start = std::to_string (year - 4) + "-01-01";
        auto changed {company.update_company (change, info->etag)};
        must ("VAT period", changed.has_value (),
              changed ? nullptr : &changed.error ());
    }
    auto periods {[&] {
        auto all {company.vat_periods ()};
        must ("VAT periods", all.has_value (), all ? nullptr : &all.error ());
    }};
    timed ("first overview of the VAT periods", 1, periods);
    timed ("VAT periods, five years of months", options.ops, periods);
    timed ("VAT report, one month", options.ops, [&] {
        auto report {company.vat_report (std::to_string (year) + "06")};
        must ("VAT report", report.has_value (),
              report ? nullptr : &report.error ());
    });
    timed ("new voucher, then the VAT periods", options.ops, [&] {
        new_voucher (other, *bank);
        periods ();
    });

    std::printf ("the bank account is %s; milliseconds per call\n",
                 bank->number.c_str ());
    std::printf ("| %-34s | %4s | %10s | %10s | %10s |\n", "", "n", "median",
                 "p95", "max");
    std::printf ("|%s|%s|%s|%s|%s|\n", std::string (36, '-').c_str (),
                 std::string (6, '-').c_str (), std::string (12, '-').c_str (),
                 std::string (12, '-').c_str (), std::string (12, '-').c_str ());
    for (const auto& timing : timings)
        print_timing (timing);
    std::printf ("memory %.0f MB, peak %.0f MB\n", memory ().now_mb,
                 memory ().peak_mb);
    return failures == 0 ? 0 : 1;
}

/* --- selftest --------------------------------------------------------- */

/* A small book in SQLite in a temporary directory: generated in a child
 * process and measured in another, as the two commands are used. */
int
selftest (const char* program)
{
    auto dir {g_dir_make_tmp ("gcse-bench-XXXXXX", nullptr)};
    if (!dir)
        return 1;
    auto path {g_build_filename (dir, "book.gnucash", nullptr)};
    auto uri {std::string {"sqlite3://"} + path};

    int status = 1;
    auto run {[&] (std::vector<std::string> arguments) {
        std::vector<char*> argv;
        argv.push_back (const_cast<char*> (program));
        for (auto& argument : arguments)
            argv.push_back (argument.data ());
        argv.push_back (nullptr);
        int wait_status = 0;
        GError* error = nullptr;
        if (!g_spawn_sync (nullptr, argv.data (), nullptr,
                           G_SPAWN_CHILD_INHERITS_STDIN, nullptr, nullptr,
                           nullptr, nullptr, &wait_status, &error))
        {
            std::fprintf (stderr, "gcse-bench: %s\n", error->message);
            g_error_free (error);
            return false;
        }
        return g_spawn_check_wait_status (wait_status, nullptr) != FALSE;
    }};
    if (run ({"generate", uri, "--accounts=40", "--years=2",
              "--per-year=240"}) &&
        run ({"measure", uri, "--ops=5"}) &&
        /* In English, which every system has. */
        run ({"generate", uri, "--accounts=40", "--years=2", "--per-year=240",
              "--bank-share=60", "--language=en"}) &&
        run ({"queries", uri, "--ops=3", "--language=en"}))
        status = 0;

    g_unlink (path);
    g_rmdir (dir);
    g_free (path);
    g_free (dir);
    return status;
}

bool
parse_number (const char* argument, const char* name, int& value)
{
    auto length {std::strlen (name)};
    if (std::strncmp (argument, name, length) != 0 || argument[length] != '=')
        return false;
    value = std::atoi (argument + length + 1);
    return value > 0;
}

int
usage ()
{
    std::fprintf (
        stderr,
        "usage: gcse-bench generate URI [--accounts=N] [--years=N] "
        "[--per-year=N] [--no-lock]\n"
        "                           [--bank-share=PERCENT] [--language=sv|en]\n"
        "       gcse-bench measure URI [--ops=N] [--load-only]\n"
        "       gcse-bench queries URI [--ops=N] [--language=sv|en]\n"
        "       gcse-bench selftest\n"
        "URI is e.g. xml:///tmp/b.gnucash, sqlite3:///tmp/b.gnucash or\n"
        "postgres://user:password@host/database. \"generate\" replaces what\n"
        "is there; \"measure\" adds transactions to the book and locks them.\n"
        "--no-lock makes a book as plain GnuCash would, without locks, series\n"
        "and history; such a book can only be measured with --load-only.\n"
        "--bank-share puts a line of that share of the transactions on one\n"
        "account, as a bank account has in real books. \"queries\" opens the\n"
        "book as a book host does and times what is asked of it most; it\n"
        "adds vouchers to the book, and has to be given the language that the\n"
        "book was generated with (sv unless told otherwise).\n");
    return 2;
}

} // namespace

int
main (int argc, char** argv)
{
    if (argc < 2)
        return usage ();
    Options options;
    options.command = argv[1];
    if (options.command == "selftest")
        return selftest (argv[0]);
    if (argc < 3)
        return usage ();
    options.uri = argv[2];
    for (int i = 3; i < argc; ++i)
        if (std::strcmp (argv[i], "--no-lock") == 0)
            options.lock = false;
        else if (std::strcmp (argv[i], "--load-only") == 0)
            options.load_only = true;
        else if (std::strncmp (argv[i], "--language=", 11) == 0)
            options.language = argv[i] + 11;
        else if (!parse_number (argv[i], "--accounts", options.accounts) &&
            !parse_number (argv[i], "--years", options.years) &&
            !parse_number (argv[i], "--per-year", options.per_year) &&
            !parse_number (argv[i], "--ops", options.ops) &&
            !parse_number (argv[i], "--bank-share", options.bank_share))
            return usage ();
    if (options.bank_share > 100)
        return usage ();
    if (options.command == "generate")
        return generate (options);
    if (options.command == "measure")
        return measure (options);
    if (options.command == "queries")
        return queries (options);
    return usage ();
}
