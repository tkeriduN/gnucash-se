/********************************************************************\
 * gtest-gnc-se.cpp -- tests of GnuCash SE locking and numbering    *
 * Copyright 2026 Isak Adamssvärd                                   *
 *                                                                  *
 * This program is free software; you can redistribute it and/or    *
 * modify it under the terms of the GNU General Public License as   *
 * published by the Free Software Foundation; either version 2 of   *
 * the License, or (at your option) any later version.              *
 *                                                                  *
 * This program is distributed in the hope that it will be useful,  *
 * but WITHOUT ANY WARRANTY; without even the implied warranty of   *
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the    *
 * GNU General Public License for more details.                     *
 *                                                                  *
 * You should have received a copy of the GNU General Public License*
 * along with this program; if not, see                             *
 * <https://www.gnu.org/licenses/>                                  *
\********************************************************************/

#include <config.h>

#include <glib.h>
#include <glib/gstdio.h>

#include <gnc-se.hpp>
#include <gnc-se-documents.hpp>
#include <gnc-se-records.hpp>

#include <Account.h>
#include <Account.hpp>
#include <Split.h>
#include <Transaction.h>
#include <TransLog.h>
#include <gnc-commodity.h>
#include <gnc-date.h>
#include <gnc-engine.h>
#include <gnc-uri-utils.h>
#include <gncCustomer.h>
#include <gncEntry.h>
#include <gncInvoice.h>
#include <gncOwner.h>
#include <gncTaxTable.h>
#include <qof.h>
#include <qofinstance-p.h>
#include <qofsession.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcpp"
#include <gtest/gtest.h>
#pragma GCC diagnostic pop

#include <algorithm>
#include <random>
#include <string>
#include <vector>

static GDate
date (int year, int month, int day)
{
    GDate result;
    g_date_set_dmy (&result, static_cast<GDateDay> (day),
                    static_cast<GDateMonth> (month),
                    static_cast<GDateYear> (year));
    return result;
}

static std::string
slot (const Transaction* trans, const char* key)
{
    auto value {qof_instance_get_path_kvp<const char*> (
            QOF_INSTANCE (const_cast<Transaction*> (trans)),
            {std::string {"se-"} + key})};
    return value && *value ? *value : "";
}

static std::string
description (const Transaction* trans)
{
    return xaccTransGetDescription (trans);
}

/* A transaction as an import fills it in: still being edited. */
static Transaction*
fill_imported (QofBook* book, gnc_commodity* currency, const GDate& posted,
               const char* text, int64_t ore, Account* debit, Account* credit)
{
    auto trans {xaccMallocTransaction (book)};
    xaccTransBeginEdit (trans);
    xaccTransSetCurrency (trans, currency);
    xaccTransSetDatePostedGDate (trans, posted);
    xaccTransSetDescription (trans, text);
    for (int sign : {1, -1})
    {
        auto split {xaccMallocSplit (book)};
        xaccSplitSetParent (split, trans);
        xaccSplitSetAccount (split, sign > 0 ? debit : credit);
        xaccSplitSetAmount (split, gnc_numeric_create (sign * ore, 100));
        xaccSplitSetValue (split, gnc_numeric_create (sign * ore, 100));
    }
    return trans;
}

class SeTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite ()
    {
        qof_init ();
        gnc_engine_init (0, nullptr);
        xaccLogDisable (); /* No transaction logs in the build tree. */
    }

    void SetUp () override
    {
        m_book = qof_book_new ();
        fill_book ();
        gnc_se_init ();
    }

    void TearDown () override
    {
        gnc_se_shutdown ();
        if (m_book)
            qof_book_destroy (m_book);
    }

    void fill_book ()
    {
        m_sek = gnc_commodity_table_lookup (
            gnc_commodity_table_get_table (m_book), GNC_COMMODITY_NS_CURRENCY,
            "SEK");
        ASSERT_NE (m_sek, nullptr);
        auto root {gnc_account_create_root (m_book)};
        m_bank = account (root, "1930", "Företagskonto", ACCT_TYPE_BANK);
        m_sales = account (root, "3001", "Försäljning", ACCT_TYPE_INCOME);
        m_costs = account (root, "5010", "Lokalhyra", ACCT_TYPE_EXPENSE);
    }

    Account* account (Account* root, const char* code, const char* name,
                      GNCAccountType type)
    {
        auto acc {xaccMallocAccount (m_book)};
        xaccAccountBeginEdit (acc);
        xaccAccountSetCode (acc, code);
        xaccAccountSetName (acc, name);
        xaccAccountSetType (acc, type);
        xaccAccountSetCommodity (acc, m_sek);
        gnc_account_append_child (root, acc);
        xaccAccountCommitEdit (acc);
        return acc;
    }

    /* A transaction of @a ore öre from @a credit to @a debit. @a entered
     * is the time it was entered, in seconds. */
    Transaction* add (const GDate& posted, time64 entered, const char* text,
                      int64_t ore, Account* debit, Account* credit)
    {
        auto trans {xaccMallocTransaction (m_book)};
        xaccTransBeginEdit (trans);
        xaccTransSetCurrency (trans, m_sek);
        xaccTransSetDatePostedGDate (trans, posted);
        xaccTransSetDateEnteredSecs (trans, entered);
        xaccTransSetDescription (trans, text);
        for (int sign : {1, -1})
        {
            auto split {xaccMallocSplit (m_book)};
            xaccSplitSetParent (split, trans);
            xaccSplitSetAccount (split, sign > 0 ? debit : credit);
            xaccSplitSetAmount (split, gnc_numeric_create (sign * ore, 100));
            xaccSplitSetValue (split, gnc_numeric_create (sign * ore, 100));
        }
        xaccTransCommitEdit (trans);
        return trans;
    }

    /* Three sales in January 2025, entered in another order than dated. */
    void add_january ()
    {
        m_first = add (date (2025, 1, 20), 1000, "Entered first", 10000, m_bank,
                       m_sales);
        m_second = add (date (2025, 1, 10), 2000, "Entered second", 20000,
                        m_bank, m_sales);
        m_third = add (date (2025, 1, 15), 3000, "Entered third", 30000, m_bank,
                       m_sales);
    }

    GncSeLockResult lock (const GDate& through)
    {
        return gnc_se_lock_through (m_book, through);
    }

    std::vector<GncSeIssueType> issue_types ()
    {
        std::vector<GncSeIssueType> types;
        for (const auto& issue : gnc_se_verify (m_book))
            types.push_back (issue.type);
        return types;
    }

    QofBook* m_book {};
    gnc_commodity* m_sek {};
    Account* m_bank {};
    Account* m_sales {};
    Account* m_costs {};
    Transaction* m_first {};
    Transaction* m_second {};
    Transaction* m_third {};
};

/* ------------------------------------------------------------------ */
/* Book settings                                                      */

TEST_F (SeTest, a_new_book_has_defaults)
{
    EXPECT_FALSE (gnc_se_book_is_se (m_book));
    EXPECT_FALSE (gnc_se_book_get_lock_date (m_book));
    EXPECT_FALSE (gnc_se_date_is_locked (m_book, date (2025, 1, 1)));
    EXPECT_TRUE (gnc_se_book_get_series (m_book).empty ());
    EXPECT_EQ (gnc_se_book_get_default_series (m_book), "A");
    EXPECT_EQ (gnc_se_book_get_fiscal_year_start (m_book),
               std::make_pair (1, 1));
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeTest, fiscal_year_start_decides_the_period)
{
    GncSeSeries yearly {"A", "", GncSePeriodType::FISCAL_YEAR};
    GncSeSeries continuous {"B", "", GncSePeriodType::CONTINUOUS};

    EXPECT_EQ (gnc_se_book_get_period (m_book, yearly, date (2025, 6, 30)),
               "2025");

    EXPECT_FALSE (gnc_se_book_set_fiscal_year_start (m_book, 2, 29));
    EXPECT_FALSE (gnc_se_book_set_fiscal_year_start (m_book, 13, 1));
    EXPECT_FALSE (gnc_se_book_set_fiscal_year_start (m_book, 4, 31));
    EXPECT_FALSE (gnc_se_book_set_fiscal_year_start (m_book, 0, 0));
    ASSERT_TRUE (gnc_se_book_set_fiscal_year_start (m_book, 7, 1));
    EXPECT_EQ (gnc_se_book_get_fiscal_year_start (m_book),
               std::make_pair (7, 1));

    EXPECT_EQ (gnc_se_book_get_period (m_book, yearly, date (2025, 6, 30)),
               "2024");
    EXPECT_EQ (gnc_se_book_get_period (m_book, yearly, date (2025, 7, 1)),
               "2025");
    EXPECT_EQ (gnc_se_book_get_period (m_book, continuous, date (2025, 7, 1)),
               "all");
}

TEST_F (SeTest, series_can_be_added_and_chosen)
{
    EXPECT_TRUE (gnc_se_book_add_series (m_book, "L", "Löner",
                                         GncSePeriodType::CONTINUOUS));
    EXPECT_FALSE (gnc_se_book_add_series (m_book, "L", "Again",
                                          GncSePeriodType::FISCAL_YEAR));
    EXPECT_FALSE (gnc_se_book_add_series (m_book, "", "Empty",
                                          GncSePeriodType::FISCAL_YEAR));
    EXPECT_FALSE (gnc_se_book_add_series (m_book, "A B", "Space",
                                          GncSePeriodType::FISCAL_YEAR));
    EXPECT_FALSE (gnc_se_book_add_series (m_book, "A/B", "Slash",
                                          GncSePeriodType::FISCAL_YEAR));
    EXPECT_FALSE (gnc_se_book_add_series (m_book, "TOOLONGCODE", "Long",
                                          GncSePeriodType::FISCAL_YEAR));

    auto series {gnc_se_book_get_series (m_book)};
    ASSERT_EQ (series.size (), 1u);
    EXPECT_EQ (series[0].code, "L");
    EXPECT_EQ (series[0].description, "Löner");
    EXPECT_EQ (series[0].period_type, GncSePeriodType::CONTINUOUS);

    EXPECT_FALSE (gnc_se_book_set_default_series (m_book, "X"));
    EXPECT_TRUE (gnc_se_book_set_default_series (m_book, "L"));
    EXPECT_EQ (gnc_se_book_get_default_series (m_book), "L");
}

/* ------------------------------------------------------------------ */
/* Locking and numbering                                              */

TEST_F (SeTest, locking_numbers_in_the_order_of_entry)
{
    add_january ();
    EXPECT_FALSE (gnc_se_trans_is_locked (m_first));
    EXPECT_EQ (gnc_se_trans_get_voucher (m_first), "");

    auto result {lock (date (2025, 1, 31))};
    ASSERT_TRUE (result.ok) << result.error;
    EXPECT_EQ (result.locked, 3);

    EXPECT_EQ (gnc_se_trans_get_number (m_first), 1);
    EXPECT_EQ (gnc_se_trans_get_number (m_second), 2);
    EXPECT_EQ (gnc_se_trans_get_number (m_third), 3);
    EXPECT_EQ (gnc_se_trans_get_voucher (m_second), "A 2");
    EXPECT_STREQ (xaccTransGetNum (m_second), "A 2");
    EXPECT_EQ (gnc_se_trans_get_series (m_second), "A");
    EXPECT_EQ (gnc_se_trans_get_period (m_second), "2025");
    EXPECT_TRUE (gnc_se_trans_is_locked (m_second));
    EXPECT_NE (xaccTransGetReadOnly (m_second), nullptr);
    EXPECT_EQ (slot (m_second, "hash").size (), 64u);

    EXPECT_TRUE (gnc_se_book_is_se (m_book));
    auto lock_date {gnc_se_book_get_lock_date (m_book)};
    ASSERT_TRUE (lock_date);
    auto expected {date (2025, 1, 31)};
    EXPECT_EQ (g_date_compare (&*lock_date, &expected), 0);
    EXPECT_TRUE (gnc_se_date_is_locked (m_book, date (2025, 1, 31)));
    EXPECT_FALSE (gnc_se_date_is_locked (m_book, date (2025, 2, 1)));

    auto series {gnc_se_book_get_series (m_book)};
    ASSERT_EQ (series.size (), 1u);
    EXPECT_EQ (series[0].code, "A");
    EXPECT_EQ (series[0].period_type, GncSePeriodType::FISCAL_YEAR);

    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeTest, a_deleted_preliminary_transaction_leaves_no_gap)
{
    add_january ();
    xaccTransDestroy (m_second);

    auto result {lock (date (2025, 1, 31))};
    ASSERT_TRUE (result.ok) << result.error;
    EXPECT_EQ (result.locked, 2);
    EXPECT_EQ (gnc_se_trans_get_number (m_first), 1);
    EXPECT_EQ (gnc_se_trans_get_number (m_third), 2);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeTest, only_transactions_up_to_the_date_are_locked)
{
    add_january ();
    auto result {lock (date (2025, 1, 15))};
    ASSERT_TRUE (result.ok) << result.error;
    EXPECT_EQ (result.locked, 2);
    EXPECT_FALSE (gnc_se_trans_is_locked (m_first)); /* dated 20 January */
    EXPECT_EQ (gnc_se_trans_get_number (m_second), 1);
    EXPECT_EQ (gnc_se_trans_get_number (m_third), 2);

    /* The numbering goes on where it stopped. */
    result = lock (date (2025, 1, 31));
    ASSERT_TRUE (result.ok) << result.error;
    EXPECT_EQ (result.locked, 1);
    EXPECT_EQ (gnc_se_trans_get_number (m_first), 3);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeTest, the_lock_date_only_moves_forward)
{
    add_january ();
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);

    auto result {lock (date (2025, 1, 15))};
    EXPECT_FALSE (result.ok);
    EXPECT_FALSE (result.error.empty ());
    EXPECT_FALSE (lock (date (2025, 1, 31)).ok);

    auto lock_date {gnc_se_book_get_lock_date (m_book)};
    auto expected {date (2025, 1, 31)};
    EXPECT_EQ (g_date_compare (&*lock_date, &expected), 0);
}

TEST_F (SeTest, a_date_after_today_cannot_be_locked)
{
    add_january ();
    GDate tomorrow;
    gnc_gdate_set_today (&tomorrow);
    g_date_add_days (&tomorrow, 1);

    auto result {lock (tomorrow)};
    EXPECT_FALSE (result.ok);
    EXPECT_FALSE (gnc_se_trans_is_locked (m_first));
    EXPECT_FALSE (gnc_se_book_get_lock_date (m_book));

    GDate invalid;
    g_date_clear (&invalid, 1);
    EXPECT_FALSE (lock (invalid).ok);
}

TEST_F (SeTest, each_fiscal_year_starts_at_one)
{
    auto old_year {add (date (2024, 12, 30), 1000, "2024", 10000, m_bank,
                        m_sales)};
    auto new_year {add (date (2025, 1, 2), 2000, "2025", 10000, m_bank,
                        m_sales)};
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);

    EXPECT_EQ (gnc_se_trans_get_period (old_year), "2024");
    EXPECT_EQ (gnc_se_trans_get_number (old_year), 1);
    EXPECT_EQ (gnc_se_trans_get_period (new_year), "2025");
    EXPECT_EQ (gnc_se_trans_get_number (new_year), 1);
    EXPECT_NE (slot (old_year, "hash"), slot (new_year, "hash"));
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeTest, a_broken_fiscal_year_keeps_its_numbering_over_new_year)
{
    ASSERT_TRUE (gnc_se_book_set_fiscal_year_start (m_book, 7, 1));
    auto december {add (date (2024, 12, 30), 1000, "December", 10000, m_bank,
                        m_sales)};
    auto january {add (date (2025, 1, 2), 2000, "January", 10000, m_bank,
                       m_sales)};
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);

    EXPECT_EQ (gnc_se_trans_get_period (december), "2024");
    EXPECT_EQ (gnc_se_trans_get_period (january), "2024");
    EXPECT_EQ (gnc_se_trans_get_number (january), 2);
}

TEST_F (SeTest, each_series_has_its_own_numbers)
{
    add_january ();
    ASSERT_TRUE (gnc_se_book_add_series (m_book, "A", "Verifikationer",
                                         GncSePeriodType::FISCAL_YEAR));
    ASSERT_TRUE (gnc_se_book_add_series (m_book, "L", "Löner",
                                         GncSePeriodType::CONTINUOUS));
    EXPECT_FALSE (gnc_se_trans_set_series (m_second, "X"));
    ASSERT_TRUE (gnc_se_trans_set_series (m_second, "L"));
    EXPECT_EQ (gnc_se_trans_get_series (m_second), "L");

    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    EXPECT_EQ (gnc_se_trans_get_voucher (m_first), "A 1");
    EXPECT_EQ (gnc_se_trans_get_voucher (m_second), "L 1");
    EXPECT_EQ (gnc_se_trans_get_period (m_second), "all");
    EXPECT_EQ (gnc_se_trans_get_voucher (m_third), "A 2");
    EXPECT_FALSE (gnc_se_trans_set_series (m_first, "L")); /* locked */
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeTest, the_former_num_is_kept)
{
    add_january ();
    xaccTransSetNum (m_first, "F-123");
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);

    EXPECT_STREQ (xaccTransGetNum (m_first), "A 1");
    EXPECT_EQ (gnc_se_trans_get_former_num (m_first), "F-123");
    EXPECT_EQ (gnc_se_trans_get_former_num (m_second), "");
}

TEST_F (SeTest, voided_transactions_are_not_numbered)
{
    add_january ();
    xaccTransVoid (m_second, "Entered by mistake");

    auto result {lock (date (2025, 1, 31))};
    ASSERT_TRUE (result.ok) << result.error;
    EXPECT_EQ (result.locked, 2);
    EXPECT_FALSE (gnc_se_trans_is_locked (m_second));
    EXPECT_EQ (gnc_se_trans_get_number (m_third), 2);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());

    /* It cannot come back into the locked period. */
    xaccTransUnvoid (m_second);
    EXPECT_TRUE (xaccTransGetVoidStatus (m_second));
    EXPECT_FALSE (gnc_se_last_rejection ().empty ());
}

/* ------------------------------------------------------------------ */
/* The guard                                                          */

TEST_F (SeTest, a_locked_transaction_cannot_be_changed)
{
    add_january ();
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    auto split {xaccTransGetSplit (m_first, 0)};
    auto value {xaccSplitGetValue (split)};

    xaccTransSetDescription (m_first, "Changed");
    EXPECT_EQ (description (m_first), "Entered first");
    EXPECT_FALSE (gnc_se_last_rejection ().empty ());

    xaccTransSetDatePostedGDate (m_first, date (2025, 3, 1));
    auto posted {xaccTransGetDatePostedGDate (m_first)};
    EXPECT_EQ (g_date_get_month (&posted), G_DATE_JANUARY);

    xaccTransSetNum (m_first, "X 99");
    EXPECT_STREQ (xaccTransGetNum (m_first), "A 1");

    xaccSplitSetValue (split, gnc_numeric_create (1, 100));
    EXPECT_TRUE (gnc_numeric_equal (xaccSplitGetValue (split), value));

    xaccSplitSetMemo (split, "Changed");
    EXPECT_STREQ (xaccSplitGetMemo (split), "");

    xaccSplitSetAccount (split, m_costs);
    EXPECT_NE (xaccSplitGetAccount (split), m_costs);

    xaccTransBeginEdit (m_first);
    auto extra {xaccMallocSplit (m_book)};
    xaccSplitSetParent (extra, m_first);
    xaccSplitSetAccount (extra, m_costs);
    xaccTransCommitEdit (m_first);
    EXPECT_EQ (xaccTransCountSplits (m_first), 2);

    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeTest, a_locked_transaction_cannot_be_deleted_or_unlocked)
{
    add_january ();
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    auto guid {*xaccTransGetGUID (m_first)};

    xaccTransDestroy (m_first);
    ASSERT_EQ (xaccTransLookup (&guid, m_book), m_first);

    /* What "Check & Repair" and unposting of invoices do. */
    xaccTransClearReadOnly (m_first);
    EXPECT_NE (xaccTransGetReadOnly (m_first), nullptr);
    EXPECT_FALSE (gnc_se_last_rejection ().empty ());

    xaccTransVoid (m_first, "Void");
    EXPECT_FALSE (xaccTransGetVoidStatus (m_first));

    xaccSplitDestroy (xaccTransGetSplit (m_first, 0));
    EXPECT_EQ (xaccTransCountSplits (m_first), 2);

    /* The lock itself. */
    xaccTransBeginEdit (m_first);
    qof_instance_set_path_kvp<int64_t> (QOF_INSTANCE (m_first), 7,
                                        {"se-number"});
    xaccTransCommitEdit (m_first);
    EXPECT_EQ (gnc_se_trans_get_number (m_first), 1);

    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeTest, reconciling_and_notes_are_allowed_on_a_locked_transaction)
{
    add_january ();
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    auto split {xaccTransGetSplit (m_first, 0)};

    xaccSplitSetReconcile (split, YREC);
    EXPECT_EQ (xaccSplitGetReconcile (split), YREC);
    xaccTransSetNotes (m_first, "Checked against the bank statement");
    EXPECT_STREQ (xaccTransGetNotes (m_first),
                  "Checked against the bank statement");
    xaccTransSetDocLink (m_first, "file:///verifikationer/a1.pdf");
    EXPECT_STREQ (xaccTransGetDocLink (m_first),
                  "file:///verifikationer/a1.pdf");

    EXPECT_TRUE (gnc_se_last_rejection ().empty ());
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeTest, a_preliminary_transaction_cannot_be_moved_into_a_locked_period)
{
    add_january ();
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    auto february {add (date (2025, 2, 1), 5000, "February", 5000, m_bank,
                        m_sales)};
    EXPECT_EQ (xaccTransCountSplits (february), 2);
    EXPECT_TRUE (gnc_se_last_rejection ().empty ());

    xaccTransSetDatePostedGDate (february, date (2025, 1, 15));
    auto posted {xaccTransGetDatePostedGDate (february)};
    EXPECT_EQ (g_date_get_month (&posted), G_DATE_FEBRUARY);
    EXPECT_FALSE (gnc_se_last_rejection ().empty ());

    /* It can still be changed and deleted. */
    xaccTransSetDescription (february, "February, changed");
    EXPECT_EQ (description (february), "February, changed");
    xaccTransSetDatePostedGDate (february, date (2025, 2, 10));
    posted = xaccTransGetDatePostedGDate (february);
    EXPECT_EQ (g_date_get_day (&posted), 10);
    auto guid {*xaccTransGetGUID (february)};
    xaccTransDestroy (february);
    EXPECT_EQ (xaccTransLookup (&guid, m_book), nullptr);
}

/* The code that creates a transaction goes on using it, so a new
 * transaction is not refused. It is found afterwards instead. */
TEST_F (SeTest, a_new_transaction_in_a_locked_period_is_found_and_stops_the_next_lock)
{
    add_january ();
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);

    auto late {add (date (2025, 1, 31), 4000, "Imported too late", 5000,
                    m_bank, m_sales)};
    EXPECT_EQ (xaccTransCountSplits (late), 2);
    EXPECT_FALSE (gnc_se_trans_is_locked (late));

    auto issues {gnc_se_verify (m_book)};
    ASSERT_EQ (issues.size (), 1u);
    EXPECT_EQ (issues[0].type, GncSeIssueType::UNLOCKED_BEFORE_LOCK_DATE);

    auto result {lock (date (2025, 2, 28))};
    EXPECT_FALSE (result.ok);
    EXPECT_NE (result.error.find ("Imported too late"), std::string::npos);

    /* Moved to an open period it is an ordinary preliminary transaction. */
    xaccTransSetDatePostedGDate (late, date (2025, 2, 1));
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
    result = lock (date (2025, 2, 28));
    ASSERT_TRUE (result.ok) << result.error;
    EXPECT_EQ (gnc_se_trans_get_voucher (late), "A 4");
}

TEST_F (SeTest, the_lock_date_is_a_read_only_threshold)
{
    EXPECT_FALSE (qof_book_uses_autoreadonly (m_book));
    EXPECT_EQ (qof_book_get_autoreadonly_gdate (m_book), nullptr);

    add_january ();
    auto february {add (date (2025, 2, 1), 5000, "February", 5000, m_bank,
                        m_sales)};
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);

    /* What the register asks before it lets a date or a row be edited. */
    EXPECT_TRUE (qof_book_uses_autoreadonly (m_book));
    auto threshold {qof_book_get_autoreadonly_gdate (m_book)};
    ASSERT_NE (threshold, nullptr);
    auto first_open {date (2025, 2, 1)};
    EXPECT_EQ (g_date_compare (threshold, &first_open), 0);
    g_date_free (threshold);
    EXPECT_TRUE (xaccTransIsReadonlyByPostedDate (m_first));
    EXPECT_FALSE (xaccTransIsReadonlyByPostedDate (february));

    /* A rolling threshold that is later than the lock date still applies. */
    qof_book_begin_edit (m_book);
    qof_instance_set (QOF_INSTANCE (m_book), "autoreadonly-days", 1.0, nullptr);
    qof_book_commit_edit (m_book);
    qof_book_reset_num_days_autoreadonly_cache (m_book);
    EXPECT_TRUE (xaccTransIsReadonlyByPostedDate (february));
}

TEST_F (SeTest, an_account_with_locked_transactions_cannot_be_deleted)
{
    add_january ();
    auto rent {add (date (2025, 2, 1), 5000, "Rent", 5000, m_costs, m_bank)};
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    EXPECT_TRUE (gnc_se_account_has_locked (m_sales));
    EXPECT_TRUE (gnc_se_account_has_locked (gnc_account_get_root (m_sales)));
    EXPECT_FALSE (gnc_se_account_has_locked (m_costs));

    auto sales_guid {*xaccAccountGetGUID (m_sales)};
    xaccAccountBeginEdit (m_sales);
    xaccAccountDestroy (m_sales);
    ASSERT_EQ (xaccAccountLookup (&sales_guid, m_book), m_sales);
    EXPECT_EQ (xaccTransCountSplits (m_first), 2);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());

    /* An account with only preliminary transactions can be. */
    auto costs_guid {*xaccAccountGetGUID (m_costs)};
    xaccAccountBeginEdit (m_costs);
    xaccAccountDestroy (m_costs);
    EXPECT_EQ (xaccAccountLookup (&costs_guid, m_book), nullptr);
    (void) rent;
}

TEST_F (SeTest, a_locked_invoice_cannot_be_unposted)
{
    auto receivable {account (gnc_account_get_root (m_bank), "1510",
                              "Kundfordringar", ACCT_TYPE_RECEIVABLE)};
    auto customer {gncCustomerCreate (m_book)};
    GncOwner owner;
    gncOwnerInitCustomer (&owner, customer);

    auto make_invoice = [&] (const GDate& posted) -> GncInvoice*
    {
        auto invoice {gncInvoiceCreate (m_book)};
        gncInvoiceSetCurrency (invoice, m_sek);
        gncInvoiceSetOwner (invoice, &owner);
        auto entry {gncEntryCreate (m_book)};
        auto when {gdate_to_time64 (posted)};
        gncEntrySetDate (entry, when);
        gncEntrySetDateEntered (entry, when);
        gncEntrySetDescription (entry, "Konsulttjänster");
        gncEntrySetDocQuantity (entry, gnc_numeric_create (1, 1), FALSE);
        gncEntrySetInvPrice (entry, gnc_numeric_create (100000, 100));
        gncEntrySetInvAccount (entry, m_sales);
        gncInvoiceAddEntry (invoice, entry);
        EXPECT_NE (gncInvoicePostToAccount (invoice, receivable, when, when,
                                            "Faktura", TRUE, FALSE), nullptr);
        return invoice;
    };
    auto january {make_invoice (date (2025, 1, 20))};
    auto february {make_invoice (date (2025, 2, 5))};
    ASSERT_TRUE (gncInvoiceIsPosted (january));
    auto reason {std::string {xaccTransGetReadOnly (
                gncInvoiceGetPostedTxn (january))}};

    auto result {lock (date (2025, 1, 31))};
    ASSERT_TRUE (result.ok) << result.error;
    EXPECT_EQ (result.locked, 1);
    auto posted_txn {gncInvoiceGetPostedTxn (january)};
    EXPECT_EQ (gnc_se_trans_get_voucher (posted_txn), "A 1");
    /* The invoice's own read-only reason is kept. */
    EXPECT_EQ (reason, xaccTransGetReadOnly (posted_txn));

    EXPECT_FALSE (gncInvoiceUnpost (january, TRUE));
    EXPECT_TRUE (gncInvoiceIsPosted (january));
    EXPECT_EQ (gncInvoiceGetPostedTxn (january), posted_txn);
    EXPECT_EQ (xaccTransCountSplits (posted_txn), 2);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());

    /* An invoice in the open period can still be unposted. */
    EXPECT_TRUE (gncInvoiceUnpost (february, TRUE));
    EXPECT_FALSE (gncInvoiceIsPosted (february));
}

TEST_F (SeTest, the_plan_shows_what_a_lock_would_number)
{
    add_january ();
    ASSERT_TRUE (gnc_se_book_add_series (m_book, "A", "Verifikationer",
                                         GncSePeriodType::FISCAL_YEAR));
    ASSERT_TRUE (gnc_se_book_add_series (m_book, "L", "Löner",
                                         GncSePeriodType::CONTINUOUS));
    ASSERT_TRUE (gnc_se_trans_set_series (m_second, "L"));

    auto plan {gnc_se_plan_lock (m_book, date (2025, 1, 15))};
    ASSERT_TRUE (plan.ok) << plan.error;
    EXPECT_EQ (plan.total, 2);
    ASSERT_EQ (plan.groups.size (), 2u);
    EXPECT_FALSE (gnc_se_trans_is_locked (m_second)); /* Nothing changed. */
    EXPECT_FALSE (gnc_se_book_get_lock_date (m_book));

    ASSERT_TRUE (lock (date (2025, 1, 15)).ok);
    plan = gnc_se_plan_lock (m_book, date (2025, 1, 31));
    ASSERT_TRUE (plan.ok) << plan.error;
    ASSERT_EQ (plan.groups.size (), 1u);
    EXPECT_EQ (plan.groups[0].series, "A");
    EXPECT_EQ (plan.groups[0].period, "2025");
    EXPECT_EQ (plan.groups[0].count, 1);
    EXPECT_EQ (plan.groups[0].first_number, 2);

    EXPECT_FALSE (gnc_se_plan_lock (m_book, date (2025, 1, 15)).ok);

    /* A book without series gets the default one when it is locked. */
    auto other {qof_book_new ()};
    auto empty_plan {gnc_se_plan_lock (other, date (2025, 1, 31))};
    EXPECT_TRUE (empty_plan.ok);
    EXPECT_EQ (empty_plan.total, 0);
    qof_book_destroy (other);
}

TEST_F (SeTest, overdue_transactions_are_counted)
{
    auto root {gnc_account_get_root (m_bank)};
    auto cash {account (root, "1910", "Kassa", ACCT_TYPE_CASH)};
    /* Friday 3 January 2025: due Monday 6 January. */
    add (date (2025, 1, 3), 1000, "Cash sale", 10000, cash, m_sales);
    /* January, not cash: due 50 days after 31 January, 22 March. */
    add (date (2025, 1, 10), 2000, "Bank", 10000, m_bank, m_sales);

    auto overdue {gnc_se_overdue (m_book, date (2025, 1, 6))};
    EXPECT_EQ (overdue.cash, 0);
    EXPECT_EQ (overdue.other, 0);
    EXPECT_FALSE (overdue.oldest);

    overdue = gnc_se_overdue (m_book, date (2025, 1, 7));
    EXPECT_EQ (overdue.cash, 1);
    EXPECT_EQ (overdue.other, 0);
    ASSERT_TRUE (overdue.oldest);
    EXPECT_EQ (g_date_get_day (&*overdue.oldest), 3);

    EXPECT_EQ (gnc_se_overdue (m_book, date (2025, 3, 22)).other, 0);
    EXPECT_EQ (gnc_se_overdue (m_book, date (2025, 3, 23)).other, 1);

    /* Per quarter: due 50 days after 31 March, 20 May. */
    EXPECT_EQ (gnc_se_book_get_deferral (m_book), GncSeDeferral::MONTH);
    gnc_se_book_set_deferral (m_book, GncSeDeferral::QUARTER);
    EXPECT_EQ (gnc_se_book_get_deferral (m_book), GncSeDeferral::QUARTER);
    EXPECT_TRUE (gnc_se_book_is_se (m_book));
    EXPECT_EQ (gnc_se_overdue (m_book, date (2025, 5, 20)).other, 0);
    EXPECT_EQ (gnc_se_overdue (m_book, date (2025, 5, 21)).other, 1);

    /* What is posted is not overdue. */
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    overdue = gnc_se_overdue (m_book, date (2025, 12, 31));
    EXPECT_EQ (overdue.cash + overdue.other, 0);
}

TEST_F (SeTest, a_number_cannot_be_set_from_outside)
{
    add_january ();
    xaccTransBeginEdit (m_first);
    qof_instance_set_path_kvp<int64_t> (QOF_INSTANCE (m_first), 1,
                                        {"se-number"});
    xaccTransCommitEdit (m_first);

    EXPECT_FALSE (gnc_se_trans_is_locked (m_first));
    EXPECT_FALSE (gnc_se_last_rejection ().empty ());
}

TEST_F (SeTest, without_the_guard_nothing_is_refused)
{
    add_january ();
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    gnc_se_shutdown ();

    xaccTransSetDescription (m_first, "Changed");
    EXPECT_EQ (description (m_first), "Changed");
}

/* ------------------------------------------------------------------ */
/* The order of an account's splits                                   */

/* When a split is added to an account, the engine puts it in its place and
 * leaves the account's splits in order. It does not look through them all to
 * know that they were in order before, so it has to be told of everything that
 * moves one of them. */
static bool
in_order (const Account* account)
{
    const auto& splits {xaccAccountGetSplits (account)};
    return std::is_sorted (splits.begin (), splits.end (),
                           [] (const Split* a, const Split* b)
                           { return xaccSplitOrder (a, b) < 0; });
}

TEST_F (SeTest, a_split_is_put_in_its_place_whatever_was_done_before)
{
    gnc_se_shutdown (); /* Numbers are set from outside here. */

    std::mt19937 random {20261223};
    auto pick {[&random] (size_t below)
               { return static_cast<size_t> (random () % below); }};
    const std::vector<Account*> accounts {m_bank, m_sales, m_costs};
    const std::vector<const char*> texts {"Hyra", "Faktura", "Lön", ""};
    const std::vector<const char*> numbers {"", "1", "2", "10", "A 3"};
    auto a_day {[&pick] { return date (2025, 1, 1 + static_cast<int> (pick (5))); }};
    auto ore {[&pick] { return static_cast<int64_t> (100 * (1 + pick (3))); }};
    std::vector<Transaction*> made;

    for (int round = 0; round < 800; ++round)
    {
        SCOPED_TRACE (round);
        auto at {made.empty () ? 0 : pick (made.size ())};
        auto one {made.empty () ? nullptr : made[at]};
        switch (made.size () < 6 ? 0 : pick (13))
        {
        default: /* A new one, also with both its splits on one account. */
        {
            auto debit {accounts[pick (3)]};
            auto credit {accounts[pick (3)]};
            made.push_back (add (a_day (), 1000 + static_cast<time64> (pick (3)),
                                 texts[pick (4)], ore (), debit, credit));
            ASSERT_TRUE (in_order (debit));
            ASSERT_TRUE (in_order (credit));
            break;
        }
        case 4:
            xaccTransSetDatePostedGDate (one, a_day ());
            break;
        case 5:
            xaccTransSetNum (one, numbers[pick (5)]);
            break;
        case 6: /* Nothing tells the account of this but the commit. */
            xaccTransSetDescription (one, texts[pick (4)]);
            break;
        case 7:
        {
            auto split {xaccTransGetSplit (one, static_cast<int> (pick (2)))};
            xaccTransBeginEdit (one);
            if (pick (2))
                xaccSplitSetMemo (split, texts[pick (4)]);
            else
            {
                auto amount {gnc_numeric_create (pick (2) ? ore () : -ore (), 100)};
                xaccSplitSetAmount (split, amount);
                xaccSplitSetValue (split, amount);
            }
            xaccTransCommitEdit (one);
            break;
        }
        case 8: /* A change that is taken back, perhaps after the splits were
                 * sorted by it. */
        {
            xaccTransBeginEdit (one);
            xaccTransSetDatePostedGDate (one, a_day ());
            xaccTransSetDescription (one, texts[pick (4)]);
            if (pick (2))
                for (auto account : accounts)
                    xaccAccountSortSplits (account, TRUE);
            xaccTransRollbackEdit (one);
            break;
        }
        case 9:
            xaccTransDestroy (one);
            made.erase (made.begin () + static_cast<std::ptrdiff_t> (at));
            break;
        case 10: /* A split moves to another account. */
        {
            auto to {accounts[pick (3)]};
            auto split {xaccTransGetSplit (one, static_cast<int> (pick (2)))};
            auto moves {xaccSplitGetAccount (split) != to};
            xaccTransBeginEdit (one);
            xaccSplitSetAccount (split, to);
            xaccTransCommitEdit (one);
            if (moves)
            {
                ASSERT_TRUE (in_order (to));
            }
            break;
        }
        case 11: /* Several while the accounts are edited, as when a book is
                  * loaded: they are sorted when the edit ends. */
        {
            std::vector<Account*> got;
            for (auto account : accounts)
                xaccAccountBeginEdit (account);
            for (int n = 0; n < 3; ++n)
            {
                got.push_back (accounts[pick (3)]);
                got.push_back (accounts[pick (3)]);
                made.push_back (add (a_day (), 1000, texts[pick (4)], 100,
                                     got[got.size () - 2], got.back ()));
            }
            for (auto account : accounts)
                xaccAccountCommitEdit (account);
            for (auto account : got)
                ASSERT_TRUE (in_order (account));
            break;
        }
        case 12: /* One more split in a transaction that is changed as well. */
        {
            auto to {accounts[pick (3)]};
            xaccTransBeginEdit (one);
            xaccTransSetDatePostedGDate (one, a_day ());
            auto split {xaccMallocSplit (m_book)};
            xaccSplitSetParent (split, one);
            xaccSplitSetAccount (split, to);
            xaccSplitSetAmount (split, gnc_numeric_create (ore (), 100));
            xaccSplitSetValue (split, gnc_numeric_create (ore (), 100));
            xaccTransCommitEdit (one);
            ASSERT_TRUE (in_order (to));
            break;
        }
        }
    }
    EXPECT_GT (made.size (), 100u);
}

TEST_F (SeTest, a_change_that_is_taken_back_does_not_leave_the_splits_out_of_order)
{
    add_january ();

    /* The splits are sorted while the first one says another day. */
    xaccTransBeginEdit (m_first);
    xaccTransSetDatePostedGDate (m_first, date (2025, 1, 1));
    xaccAccountSortSplits (m_bank, TRUE);
    EXPECT_EQ (xaccSplitGetParent (xaccAccountGetSplits (m_bank).front ()), m_first);
    xaccTransRollbackEdit (m_first);
    EXPECT_FALSE (in_order (m_bank));

    add (date (2025, 1, 12), 4000, "Entered fourth", 40000, m_bank, m_sales);
    EXPECT_TRUE (in_order (m_bank));
    EXPECT_TRUE (in_order (m_sales));
}

TEST_F (SeTest, a_description_that_is_changed_moves_the_split)
{
    auto day {date (2025, 1, 10)};
    add (day, 1000, "B", 10000, m_bank, m_sales);
    auto moved {add (day, 1000, "C", 10000, m_bank, m_sales)};
    add (day, 1000, "D", 10000, m_bank, m_sales);
    ASSERT_TRUE (in_order (m_bank));

    xaccTransSetDescription (moved, "A");
    add (day, 1000, "E", 10000, m_bank, m_sales);
    EXPECT_TRUE (in_order (m_bank));
    EXPECT_EQ (xaccSplitGetParent (xaccAccountGetSplits (m_bank).front ()), moved);
}

/* ------------------------------------------------------------------ */
/* Corrections                                                        */

class SeCorrectionTest : public SeTest
{
protected:
    void SetUp () override
    {
        SeTest::SetUp ();
        add_january ();
        ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    }

    static gnc_numeric total (const Account* account)
    {
        return xaccAccountGetBalance (account);
    }
};

TEST_F (SeCorrectionTest, a_correcting_entry_takes_the_original_back)
{
    auto bank_before {total (m_bank)};
    auto result {gnc_se_correct (m_first, date (2025, 2, 10), "IA",
                                 "Wrong amount", false)};
    ASSERT_TRUE (result.ok) << result.error;
    ASSERT_NE (result.correction, nullptr);
    EXPECT_EQ (result.replacement, nullptr);
    auto correction {result.correction};

    /* A new, preliminary transaction in the open period... */
    EXPECT_FALSE (gnc_se_trans_is_locked (correction));
    auto posted {xaccTransGetDatePostedGDate (correction)};
    EXPECT_EQ (g_date_get_month (&posted), G_DATE_FEBRUARY);
    EXPECT_EQ (g_date_get_day (&posted), 10);
    EXPECT_EQ (description (correction), "Correction of A 1: Entered first");
    EXPECT_STREQ (xaccTransGetNum (correction), "");
    EXPECT_EQ (xaccTransGetReadOnly (correction), nullptr);

    /* ...with every split of the original the other way round. */
    ASSERT_EQ (xaccTransCountSplits (correction), 2);
    for (int i = 0; i < 2; ++i)
    {
        auto was {xaccTransGetSplit (m_first, i)};
        auto now {xaccTransFindSplitByAccount (correction,
                                               xaccSplitGetAccount (was))};
        ASSERT_NE (now, nullptr);
        EXPECT_TRUE (gnc_numeric_equal (xaccSplitGetValue (now),
                                        gnc_numeric_neg (xaccSplitGetValue (was))));
        EXPECT_TRUE (gnc_numeric_equal (xaccSplitGetAmount (now),
                                        gnc_numeric_neg (xaccSplitGetAmount (was))));
    }
    EXPECT_TRUE (gnc_numeric_equal (
                     total (m_bank),
                     gnc_numeric_sub (bank_before, gnc_numeric_create (10000, 100),
                                      100, GNC_HOW_RND_ROUND_HALF_UP)));

    /* The two refer to each other, and the correction says who and why. */
    EXPECT_EQ (gnc_se_trans_get_correction (m_first), correction);
    EXPECT_EQ (gnc_se_trans_get_corrected (correction), m_first);
    EXPECT_EQ (xaccTransGetReversedBy (m_first), correction);
    EXPECT_EQ (gnc_se_trans_get_signature (correction), "IA");
    EXPECT_EQ (gnc_se_trans_get_reason (correction), "Wrong amount");
    EXPECT_EQ (gnc_se_trans_get_series (correction), "A");

    /* The original is as it was. */
    EXPECT_EQ (description (m_first), "Entered first");
    EXPECT_TRUE (gnc_se_trans_is_locked (m_first));
    EXPECT_TRUE (gnc_se_last_rejection ().empty ());
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeCorrectionTest, what_cannot_be_corrected)
{
    auto february {add (date (2025, 2, 1), 5000, "Preliminary", 5000, m_bank,
                        m_sales)};
    EXPECT_FALSE (gnc_se_correct (february, date (2025, 2, 10), "IA", "",
                                  false).ok);
    EXPECT_FALSE (gnc_se_correct (m_first, date (2025, 1, 31), "IA", "",
                                  false).ok);
    EXPECT_FALSE (gnc_se_correct (m_first, date (2025, 2, 10), "", "",
                                  false).ok);
    EXPECT_FALSE (gnc_se_correct (m_first, date (2025, 2, 10), "   ", "",
                                  false).ok);
    GDate invalid;
    g_date_clear (&invalid, 1);
    EXPECT_FALSE (gnc_se_correct (m_first, invalid, "IA", "", false).ok);
    EXPECT_EQ (gnc_se_trans_get_correction (m_first), nullptr);

    ASSERT_TRUE (gnc_se_correct (m_first, date (2025, 2, 10), " IA ", "",
                                 false).ok);
    EXPECT_EQ (gnc_se_trans_get_signature (
                   gnc_se_trans_get_correction (m_first)), "IA");
    auto again {gnc_se_correct (m_first, date (2025, 2, 11), "IA", "", false)};
    EXPECT_FALSE (again.ok);
    EXPECT_FALSE (again.error.empty ());
}

TEST_F (SeCorrectionTest, a_preliminary_correcting_entry_can_be_deleted)
{
    auto first {gnc_se_correct (m_first, date (2025, 2, 10), "IA", "", false)};
    ASSERT_TRUE (first.ok);
    xaccTransDestroy (first.correction);
    EXPECT_EQ (gnc_se_trans_get_correction (m_first), nullptr);
    EXPECT_EQ (xaccTransGetReversedBy (m_first), nullptr);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());

    auto second {gnc_se_correct (m_first, date (2025, 2, 12), "IA", "", false)};
    ASSERT_TRUE (second.ok) << second.error;
    EXPECT_EQ (gnc_se_trans_get_correction (m_first), second.correction);
}

TEST_F (SeCorrectionTest, a_replacement_is_a_copy_to_put_right)
{
    auto result {gnc_se_correct (m_first, date (2025, 2, 10), "IA", "Wrong "
                                 "account", true)};
    ASSERT_TRUE (result.ok) << result.error;
    ASSERT_NE (result.replacement, nullptr);
    auto replacement {result.replacement};

    EXPECT_FALSE (gnc_se_trans_is_locked (replacement));
    EXPECT_EQ (description (replacement), "Entered first");
    EXPECT_EQ (gnc_se_trans_get_replaced (replacement), m_first);
    EXPECT_EQ (gnc_se_trans_get_corrected (replacement), nullptr);
    EXPECT_TRUE (gnc_numeric_equal (
                     xaccSplitGetValue (xaccTransGetSplit (replacement, 0)),
                     xaccSplitGetValue (xaccTransGetSplit (m_first, 0))));

    /* It is preliminary: this is where the mistake is put right. */
    xaccSplitSetAccount (xaccTransGetSplit (replacement, 1), m_costs);
    EXPECT_EQ (xaccSplitGetAccount (xaccTransGetSplit (replacement, 1)),
               m_costs);
    EXPECT_TRUE (gnc_se_last_rejection ().empty ());
}

TEST_F (SeCorrectionTest, posting_the_correcting_entry_marks_the_original)
{
    auto result {gnc_se_correct (m_first, date (2025, 2, 10), "IA",
                                 "Wrong amount", true)};
    ASSERT_TRUE (result.ok);
    xaccTransSetNotes (m_first, "Checked");
    ASSERT_TRUE (lock (date (2025, 2, 28)).ok);

    EXPECT_EQ (gnc_se_trans_get_voucher (result.correction), "A 4");
    EXPECT_EQ (gnc_se_trans_get_voucher (result.replacement), "A 5");
    std::string notes {xaccTransGetNotes (m_first)};
    EXPECT_NE (notes.find ("Checked\n"), std::string::npos) << notes;
    EXPECT_NE (notes.find ("A 4"), std::string::npos) << notes;
    EXPECT_NE (notes.find ("IA"), std::string::npos) << notes;
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());

    /* What the correcting entry says about itself is now locked too. */
    auto correction {result.correction};
    xaccTransBeginEdit (correction);
    qof_instance_set_path_kvp<const char*> (QOF_INSTANCE (correction),
                                            g_strdup ("XX"),
                                            {"se-signature"});
    xaccTransCommitEdit (correction);
    EXPECT_EQ (gnc_se_trans_get_signature (correction), "IA");
    xaccTransBeginEdit (correction);
    qof_instance_set_path_kvp<const char*> (QOF_INSTANCE (correction),
                                            g_strdup ("Another reason"),
                                            {"se-reason"});
    xaccTransCommitEdit (correction);
    EXPECT_EQ (gnc_se_trans_get_reason (correction), "Wrong amount");
    xaccTransBeginEdit (correction);
    qof_instance_set_path_kvp<GncGUID*> (
        QOF_INSTANCE (correction), guid_copy (xaccTransGetGUID (m_second)),
        {"se-corrects"});
    xaccTransCommitEdit (correction);
    EXPECT_EQ (gnc_se_trans_get_corrected (correction), m_first);
    xaccTransDestroy (correction);
    EXPECT_EQ (gnc_se_trans_get_correction (m_first), correction);

    /* A posted correcting entry is corrected like any other. */
    EXPECT_FALSE (gnc_se_correct (m_first, date (2025, 3, 1), "IA", "",
                                  false).ok);
    auto again {gnc_se_correct (correction, date (2025, 3, 1), "IA",
                                "The correction was wrong", false)};
    ASSERT_TRUE (again.ok) << again.error;
    EXPECT_EQ (description (again.correction),
               "Correction of A 4: Correction of A 1: Entered first");
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

/* Design 13: the mark follows what takes a transfer of VAT back, so that
 * this is no part of a return either. */
TEST_F (SeCorrectionTest, what_corrects_a_vat_transfer_is_one_too)
{
    auto transfer {add (date (2025, 2, 1), 5000, "Transfer", 5000, m_bank,
                        m_sales)};
    ASSERT_TRUE (gnc_se_trans_mark_vat_transfer (transfer, "202502"));
    ASSERT_TRUE (lock (date (2025, 2, 28)).ok);
    auto result {gnc_se_correct (transfer, date (2025, 3, 10), "IA", "", true)};
    ASSERT_TRUE (result.ok) << result.error;
    EXPECT_EQ (gnc_se_trans_get_vat_transfer (result.correction), "202502");
    EXPECT_EQ (gnc_se_trans_get_vat_transfer (result.replacement), "202502");

    /* Which period a correction belongs to is for someone to say. */
    auto late {add (date (2025, 3, 1), 6000, "Late", 6000, m_bank, m_sales)};
    ASSERT_TRUE (gnc_se_trans_set_vat_period (late, "202502"));
    ASSERT_TRUE (lock (date (2025, 3, 31)).ok);
    result = gnc_se_correct (late, date (2025, 4, 10), "IA", "", false);
    ASSERT_TRUE (result.ok) << result.error;
    EXPECT_EQ (gnc_se_trans_get_vat_period (result.correction), "");
}

TEST_F (SeCorrectionTest, a_signature_changed_outside_is_found)
{
    auto result {gnc_se_correct (m_first, date (2025, 2, 10), "IA", "", false)};
    ASSERT_TRUE (result.ok);
    ASSERT_TRUE (lock (date (2025, 2, 28)).ok);
    ASSERT_TRUE (gnc_se_verify (m_book).empty ());

    gnc_se_shutdown (); /* As in plain GnuCash. */
    qof_instance_set_path_kvp<const char*> (QOF_INSTANCE (result.correction),
                                            g_strdup ("XX"),
                                            {"se-signature"});
    auto issues {gnc_se_verify (m_book)};
    ASSERT_EQ (issues.size (), 1u);
    EXPECT_EQ (issues[0].type, GncSeIssueType::CHANGED);
    EXPECT_EQ (issues[0].number, 4);
}

TEST_F (SeCorrectionTest, a_correcting_entry_without_its_original_is_found)
{
    auto result {gnc_se_correct (m_third, date (2025, 2, 10), "IA", "", false)};
    ASSERT_TRUE (result.ok);
    ASSERT_TRUE (lock (date (2025, 2, 28)).ok);

    gnc_se_shutdown (); /* As in plain GnuCash. */
    xaccTransClearReadOnly (m_third);
    xaccTransDestroy (m_third);
    auto types {issue_types ()};
    EXPECT_NE (std::find (types.begin (), types.end (),
                          GncSeIssueType::CORRECTION_WITHOUT_ORIGINAL),
               types.end ());
    EXPECT_NE (std::find (types.begin (), types.end (), GncSeIssueType::GAP),
               types.end ());
}

/* ------------------------------------------------------------------ */
/* Fiscal years                                                       */

static bool
same_day (const GDate& a, const GDate& b)
{
    return g_date_compare (&a, &b) == 0;
}

TEST_F (SeTest, fiscal_years_are_worked_out_until_the_book_has_its_own)
{
    EXPECT_TRUE (gnc_se_book_get_fiscal_years (m_book).empty ());
    auto year {gnc_se_book_get_fiscal_year (m_book, date (2025, 6, 30))};
    EXPECT_EQ (year.key, "2025");
    EXPECT_TRUE (same_day (year.start, date (2025, 1, 1)));
    EXPECT_TRUE (same_day (year.end, date (2025, 12, 31)));
    EXPECT_FALSE (year.stored);
    EXPECT_FALSE (year.closed);

    ASSERT_TRUE (gnc_se_book_set_fiscal_year_start (m_book, 7, 1));
    year = gnc_se_book_get_fiscal_year (m_book, date (2025, 6, 30));
    EXPECT_EQ (year.key, "2024");
    EXPECT_TRUE (same_day (year.start, date (2024, 7, 1)));
    EXPECT_TRUE (same_day (year.end, date (2025, 6, 30)));
    EXPECT_TRUE (gnc_se_book_get_fiscal_years (m_book).empty ());

    /* Locking gives the book the years of what is locked. */
    add (date (2024, 12, 30), 1000, "December", 10000, m_bank, m_sales);
    ASSERT_TRUE (lock (date (2025, 8, 31)).ok);
    auto years {gnc_se_book_get_fiscal_years (m_book)};
    ASSERT_EQ (years.size (), 2u);
    EXPECT_EQ (years[0].key, "2024");
    EXPECT_TRUE (years[0].stored);
    EXPECT_EQ (years[1].key, "2025");
    EXPECT_TRUE (same_day (years[1].start, date (2025, 7, 1)));
    EXPECT_TRUE (same_day (years[1].end, date (2026, 6, 30)));
    EXPECT_FALSE (gnc_se_book_set_fiscal_year_start (m_book, 1, 1));
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeTest, a_first_fiscal_year_can_be_extended)
{
    /* A company started 15 November 2024 with its first year to the end
     * of 2025. */
    auto too_long {gnc_se_book_define_fiscal_year (m_book, date (2024, 1, 1),
                                                   date (2025, 7, 1))};
    EXPECT_FALSE (too_long.ok);
    EXPECT_FALSE (too_long.error.empty ());
    EXPECT_FALSE (gnc_se_book_define_fiscal_year (m_book, date (2025, 1, 1),
                                                  date (2024, 12, 31)).ok);
    ASSERT_TRUE (gnc_se_book_define_fiscal_year (m_book, date (2024, 11, 15),
                                                 date (2025, 12, 31)).ok);
    EXPECT_TRUE (gnc_se_book_is_se (m_book));

    auto december {add (date (2024, 12, 30), 1000, "December", 10000, m_bank,
                        m_sales)};
    auto january {add (date (2025, 1, 2), 2000, "January", 10000, m_bank,
                       m_sales)};
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    EXPECT_EQ (gnc_se_trans_get_period (december), "2024");
    EXPECT_EQ (gnc_se_trans_get_voucher (december), "A 1");
    EXPECT_EQ (gnc_se_trans_get_period (january), "2024");
    EXPECT_EQ (gnc_se_trans_get_voucher (january), "A 2");

    /* The year after it follows by itself. */
    auto next {gnc_se_book_get_fiscal_year (m_book, date (2026, 2, 1))};
    EXPECT_EQ (next.key, "2026");
    EXPECT_TRUE (same_day (next.start, date (2026, 1, 1)));
    EXPECT_TRUE (same_day (next.end, date (2026, 12, 31)));
    EXPECT_FALSE (next.stored);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeTest, a_shortened_year_gives_two_years_in_one_calendar_year)
{
    /* Exactly 18 months is allowed; the year is then shortened. */
    ASSERT_TRUE (gnc_se_book_define_fiscal_year (m_book, date (2025, 1, 1),
                                                 date (2026, 6, 30)).ok);
    ASSERT_TRUE (gnc_se_book_define_fiscal_year (m_book, date (2025, 1, 1),
                                                 date (2025, 6, 30)).ok);
    ASSERT_EQ (gnc_se_book_get_fiscal_years (m_book).size (), 1u);

    auto spring {add (date (2025, 3, 1), 1000, "Spring", 10000, m_bank,
                      m_sales)};
    auto autumn {add (date (2025, 8, 1), 2000, "Autumn", 10000, m_bank,
                      m_sales)};
    ASSERT_TRUE (lock (date (2025, 8, 31)).ok);

    EXPECT_EQ (gnc_se_trans_get_period (spring), "2025");
    EXPECT_EQ (gnc_se_trans_get_number (spring), 1);
    EXPECT_EQ (gnc_se_trans_get_period (autumn), "2025-07-01");
    EXPECT_EQ (gnc_se_trans_get_number (autumn), 1);
    auto years {gnc_se_book_get_fiscal_years (m_book)};
    ASSERT_EQ (years.size (), 2u);
    EXPECT_TRUE (same_day (years[1].start, date (2025, 7, 1)));
    EXPECT_TRUE (same_day (years[1].end, date (2026, 6, 30)));
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeTest, the_last_day_of_the_latest_year_can_be_moved)
{
    add_january ();
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);

    /* Not to before what is already posted. */
    EXPECT_FALSE (gnc_se_book_define_fiscal_year (m_book, date (2025, 1, 1),
                                                  date (2025, 1, 15)).ok);
    ASSERT_TRUE (gnc_se_book_define_fiscal_year (m_book, date (2025, 1, 1),
                                                 date (2025, 8, 31)).ok);
    auto years {gnc_se_book_get_fiscal_years (m_book)};
    ASSERT_EQ (years.size (), 1u);
    EXPECT_TRUE (same_day (years[0].end, date (2025, 8, 31)));

    /* A new year starts the day after the latest one ends. */
    auto gap {gnc_se_book_define_fiscal_year (m_book, date (2025, 10, 1),
                                              date (2026, 9, 30))};
    EXPECT_FALSE (gap.ok);
    EXPECT_FALSE (gap.error.empty ());
    ASSERT_TRUE (gnc_se_book_define_fiscal_year (m_book, date (2025, 9, 1),
                                                 date (2026, 8, 31)).ok);
    years = gnc_se_book_get_fiscal_years (m_book);
    ASSERT_EQ (years.size (), 2u);
    EXPECT_EQ (years[1].key, "2025-09-01");
    EXPECT_EQ (gnc_se_book_get_fiscal_year (m_book, date (2025, 9, 10)).key,
               "2025-09-01");
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeTest, closing_a_fiscal_year_locks_it)
{
    add_january ();
    EXPECT_FALSE (gnc_se_close_fiscal_year (m_book, date (2025, 3, 1), " ").ok);

    auto result {gnc_se_close_fiscal_year (m_book, date (2025, 3, 1), "IA")};
    ASSERT_TRUE (result.ok) << result.error;
    EXPECT_EQ (result.locked, 3);
    EXPECT_TRUE (gnc_se_date_is_locked (m_book, date (2025, 12, 31)));
    EXPECT_FALSE (gnc_se_date_is_locked (m_book, date (2026, 1, 1)));

    auto year {gnc_se_book_get_fiscal_year (m_book, date (2025, 6, 1))};
    EXPECT_TRUE (year.closed);
    EXPECT_GT (year.closed_at, 0);
    EXPECT_EQ (year.closed_by, "IA");

    auto history {gnc_se_book_get_history (m_book)};
    EXPECT_EQ (history.back ().type, "fiscal-year");
    EXPECT_EQ (history.back ().signature, "IA");

    /* A closed year stays as it is. */
    EXPECT_FALSE (gnc_se_close_fiscal_year (m_book, date (2025, 3, 1), "IA").ok);
    EXPECT_FALSE (gnc_se_book_define_fiscal_year (m_book, date (2025, 1, 1),
                                                  date (2026, 3, 31)).ok);

    /* A year that has not ended cannot be closed. The year of tomorrow
     * is one whatever day it is: on its last day a year can be closed,
     * as a period can be posted through today. */
    GDate tomorrow;
    gnc_gdate_set_today (&tomorrow);
    g_date_add_days (&tomorrow, 1);
    EXPECT_FALSE (gnc_se_close_fiscal_year (m_book, tomorrow, "IA").ok);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeTest, fiscal_years_are_closed_in_order)
{
    add (date (2023, 12, 30), 1000, "2023", 10000, m_bank, m_sales);
    add (date (2024, 6, 1), 2000, "2024", 10000, m_bank, m_sales);
    ASSERT_TRUE (lock (date (2024, 6, 30)).ok);

    auto result {gnc_se_close_fiscal_year (m_book, date (2024, 6, 1), "IA")};
    EXPECT_FALSE (result.ok);
    EXPECT_NE (result.error.find ("2023"), std::string::npos) << result.error;

    /* 2023 is already posted through its last day: closing it only
     * marks it. */
    result = gnc_se_close_fiscal_year (m_book, date (2023, 12, 30), "IA");
    ASSERT_TRUE (result.ok) << result.error;
    EXPECT_EQ (result.locked, 0);
    EXPECT_TRUE (gnc_se_close_fiscal_year (m_book, date (2024, 6, 1), "IA").ok);
    EXPECT_TRUE (gnc_se_date_is_locked (m_book, date (2024, 12, 31)));
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeTest, a_transaction_numbered_in_the_wrong_year_is_found)
{
    add_january ();
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    ASSERT_TRUE (gnc_se_verify (m_book).empty ());

    /* The year is cut short behind the back of GnuCash SE. */
    qof_instance_set_path_kvp<GDate> (QOF_INSTANCE (m_book), date (2025, 1, 12),
                                      {"se-fiscal-years:2025:end"});
    auto types {issue_types ()};
    EXPECT_EQ (std::count (types.begin (), types.end (),
                           GncSeIssueType::PERIOD_MISMATCH), 2);
}

/* ------------------------------------------------------------------ */
/* The processing history                                             */

class SeHistoryTest : public SeTest
{
protected:
    void SetUp () override
    {
        SeTest::SetUp ();
        add_january ();
        ASSERT_TRUE (gnc_se_lock_through (m_book, date (2025, 1, 31), "IA").ok);
        m_before = gnc_se_book_get_history (m_book).size ();
    }

    /* The entries recorded since the fixture was set up. */
    std::vector<GncSeEvent> recorded ()
    {
        auto all {gnc_se_book_get_history (m_book)};
        return {all.begin () + static_cast<long> (m_before), all.end ()};
    }

    size_t m_before {};
};

TEST_F (SeTest, the_history_starts_when_the_book_is_first_kept_in_se)
{
    EXPECT_TRUE (gnc_se_book_get_history (m_book).empty ());
    add_january ();
    gnc_se_history_sync (m_book); /* Not a GnuCash SE book yet. */
    EXPECT_TRUE (gnc_se_book_get_history (m_book).empty ());

    ASSERT_TRUE (gnc_se_lock_through (m_book, date (2025, 1, 31), " IA ").ok);
    auto history {gnc_se_book_get_history (m_book)};
    ASSERT_EQ (history.size (), 4u);

    EXPECT_EQ (history[0].number, 1);
    EXPECT_EQ (history[0].type, "start");
    EXPECT_NE (history[0].text.find ("3 accounts"), std::string::npos)
        << history[0].text;
    EXPECT_EQ (history[1].type, "settings"); /* Series A was added. */
    EXPECT_NE (history[1].text.find ("A"), std::string::npos);
    EXPECT_EQ (history[2].type, "fiscal-year"); /* 2025 was set up. */
    EXPECT_NE (history[2].text.find ("2025"), std::string::npos);

    EXPECT_EQ (history[3].number, 4);
    EXPECT_EQ (history[3].type, "lock");
    EXPECT_EQ (history[3].signature, "IA");
    EXPECT_GT (history[3].time, 0);
    EXPECT_NE (history[3].text.find ("A 2025: 1-3"), std::string::npos)
        << history[3].text;
    /* The hash of the last voucher ties the series to the history. */
    EXPECT_NE (history[3].text.find (slot (m_third, "hash").substr (0, 16)),
               std::string::npos);

    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeHistoryTest, settings_are_recorded_when_they_change)
{
    /* The book has fiscal years now: the first day is no longer a setting. */
    EXPECT_FALSE (gnc_se_book_set_fiscal_year_start (m_book, 7, 1));
    ASSERT_TRUE (gnc_se_book_define_fiscal_year (m_book, date (2025, 1, 1),
                                                 date (2026, 3, 31)).ok);
    gnc_se_book_set_deferral (m_book, GncSeDeferral::QUARTER);
    gnc_se_book_set_deferral (m_book, GncSeDeferral::QUARTER);
    ASSERT_TRUE (gnc_se_book_add_series (m_book, "L", "Löner",
                                         GncSePeriodType::CONTINUOUS));
    ASSERT_TRUE (gnc_se_book_set_default_series (m_book, "L"));
    ASSERT_TRUE (gnc_se_book_set_default_series (m_book, "L"));

    auto events {recorded ()};
    ASSERT_EQ (events.size (), 4u);
    EXPECT_EQ (events[0].type, "fiscal-year");
    EXPECT_NE (events[0].text.find ("2025"), std::string::npos);
    for (size_t i = 1; i < events.size (); ++i)
        EXPECT_EQ (events[i].type, "settings");
    EXPECT_NE (events[1].text.find ("quarter"), std::string::npos);
    EXPECT_NE (events[2].text.find ("Löner"), std::string::npos);
    EXPECT_NE (events[3].text.find ("L"), std::string::npos);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeHistoryTest, templates_are_kept_and_recorded_by_name)
{
    EXPECT_TRUE (gnc_se_book_get_templates (m_book).empty ());
    auto rent {gnc_se_book_set_template (m_book, "", "Hyra", "1;Hyra;;")};
    ASSERT_EQ (rent.size (), 32u);
    auto wages {gnc_se_book_set_template (m_book, "", "Löner åäö", "1;;L;")};
    ASSERT_EQ (wages.size (), 32u);
    EXPECT_NE (rent, wages);

    /* Refused: no name, another one's name, a line break, an identity
     * that leads nowhere, and more than a slot holds. */
    EXPECT_EQ (gnc_se_book_set_template (m_book, "", "", "1;;;"), "");
    EXPECT_EQ (gnc_se_book_set_template (m_book, "", "Hyra", "1;;;"), "");
    EXPECT_EQ (gnc_se_book_set_template (m_book, wages, "Hyra", "1;;;"), "");
    EXPECT_EQ (gnc_se_book_set_template (m_book, "", "Två\nrader", "1;;;"), "");
    EXPECT_EQ (gnc_se_book_set_template (m_book, "", "Tabb", "1;\t;;"), "");
    EXPECT_EQ (gnc_se_book_set_template (m_book, std::string (32, '0'), "Ny",
                                         "1;;;"), "");
    EXPECT_EQ (gnc_se_book_set_template (m_book, "not-an-id", "Ny", "1;;;"), "");
    EXPECT_EQ (gnc_se_book_set_template (
                   m_book, "", "Stor",
                   std::string (GNC_SE_TEMPLATE_MOST_BYTES - 3, 'x')), "");
    EXPECT_EQ (gnc_se_book_set_template (
                   m_book, "", "Stor",
                   std::string (GNC_SE_TEMPLATE_MOST_BYTES - 4, 'x')).size (),
               32u);

    auto all {gnc_se_book_get_templates (m_book)};
    ASSERT_EQ (all.size (), 3u);
    auto one {gnc_se_book_get_template (m_book, wages)};
    ASSERT_TRUE (one);
    EXPECT_EQ (one->id, wages);
    EXPECT_EQ (one->name, "Löner åäö");
    EXPECT_EQ (one->body, "1;;L;");
    EXPECT_FALSE (gnc_se_book_get_template (m_book, std::string (32, '0')));

    /* The same again is no change; a new body and a new name are. */
    EXPECT_EQ (gnc_se_book_set_template (m_book, rent, "Hyra", "1;Hyra;;"), rent);
    EXPECT_EQ (gnc_se_book_set_template (m_book, rent, "Hyra", "1;Lokalhyra;;"),
               rent);
    EXPECT_EQ (gnc_se_book_set_template (m_book, rent, "Lokalhyra",
                                         "1;Lokalhyra;;"), rent);
    EXPECT_EQ (gnc_se_book_get_template (m_book, rent)->name, "Lokalhyra");
    EXPECT_EQ (gnc_se_book_get_template (m_book, rent)->body, "1;Lokalhyra;;");

    EXPECT_TRUE (gnc_se_book_remove_template (m_book, wages));
    EXPECT_FALSE (gnc_se_book_remove_template (m_book, wages));
    EXPECT_FALSE (gnc_se_book_get_template (m_book, wages));
    EXPECT_EQ (gnc_se_book_get_templates (m_book).size (), 2u);

    /* The history says that there was a template and what it was called,
     * not what was in it. */
    auto events {recorded ()};
    ASSERT_EQ (events.size (), 6u);
    for (const auto& event : events)
    {
        EXPECT_EQ (event.type, "settings");
        EXPECT_EQ (event.text.find ("1;"), std::string::npos) << event.text;
    }
    EXPECT_NE (events[0].text.find ("\"Hyra\""), std::string::npos);
    EXPECT_NE (events[1].text.find ("Löner åäö"), std::string::npos);
    EXPECT_NE (events[2].text.find ("Stor"), std::string::npos);
    EXPECT_NE (events[3].text.find ("\"Hyra\""), std::string::npos);
    EXPECT_NE (events[4].text.find ("Lokalhyra"), std::string::npos);
    EXPECT_NE (events[4].text.find ("\"Hyra\""), std::string::npos);
    EXPECT_NE (events[5].text.find ("Löner åäö"), std::string::npos);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeTest, a_book_takes_only_so_many_templates)
{
    for (size_t i = 0; i < GNC_SE_MOST_TEMPLATES; ++i)
        ASSERT_EQ (gnc_se_book_set_template (m_book, "",
                                             "Mall " + std::to_string (i),
                                             "1;;;").size (), 32u) << i;
    EXPECT_EQ (gnc_se_book_set_template (m_book, "", "En till", "1;;;"), "");
    auto all {gnc_se_book_get_templates (m_book)};
    ASSERT_EQ (all.size (), GNC_SE_MOST_TEMPLATES);
    /* One of them can still be changed, and removing one makes room. */
    EXPECT_EQ (gnc_se_book_set_template (m_book, all[0].id, all[0].name,
                                         "1;x;;"), all[0].id);
    EXPECT_TRUE (gnc_se_book_remove_template (m_book, all[1].id));
    EXPECT_EQ (gnc_se_book_set_template (m_book, "", "En till", "1;;;").size (),
               32u);
}

TEST_F (SeHistoryTest, a_correction_is_recorded_with_its_signature)
{
    ASSERT_TRUE (gnc_se_correct (m_first, date (2025, 2, 10), "IA",
                                 "Wrong amount", false).ok);
    auto events {recorded ()};
    ASSERT_EQ (events.size (), 1u);
    EXPECT_EQ (events[0].type, "correction");
    EXPECT_EQ (events[0].signature, "IA");
    EXPECT_NE (events[0].text.find ("A 1"), std::string::npos);
    EXPECT_NE (events[0].text.find ("Wrong amount"), std::string::npos);
}

TEST_F (SeHistoryTest, changes_to_the_accounts_are_recorded)
{
    /* Entering transactions is not a change to the chart of accounts. */
    add (date (2025, 2, 1), 5000, "February", 5000, m_bank, m_sales);
    EXPECT_TRUE (recorded ().empty ());

    xaccAccountBeginEdit (m_sales);
    xaccAccountSetName (m_sales, "Försäljning tjänster");
    xaccAccountSetCode (m_sales, "3010");
    xaccAccountCommitEdit (m_sales);
    auto events {recorded ()};
    ASSERT_EQ (events.size (), 1u);
    EXPECT_EQ (events[0].type, "account");
    EXPECT_NE (events[0].text.find ("3001 Försäljning ("), std::string::npos)
        << events[0].text;
    EXPECT_NE (events[0].text.find ("3010 Försäljning tjänster"),
               std::string::npos) << events[0].text;

    auto savings {account (gnc_account_get_root (m_bank), "1940", "Sparkonto",
                           ACCT_TYPE_BANK)};
    events = recorded ();
    ASSERT_EQ (events.size (), 2u);
    EXPECT_NE (events[1].text.find ("1940 Sparkonto"), std::string::npos)
        << events[1].text;

    /* Moved under another account. */
    xaccAccountBeginEdit (savings);
    gnc_account_append_child (m_bank, savings);
    xaccAccountCommitEdit (savings);
    events = recorded ();
    ASSERT_EQ (events.size (), 3u);
    EXPECT_NE (events[2].text.find ("1930 Företagskonto"), std::string::npos)
        << events[2].text;

    xaccAccountBeginEdit (savings);
    xaccAccountDestroy (savings);
    events = recorded ();
    ASSERT_EQ (events.size (), 4u);
    EXPECT_EQ (events[3].type, "account");
    EXPECT_NE (events[3].text.find ("1940 Sparkonto"), std::string::npos);

    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

/* What an account is reported as belongs to the account: it is recorded,
 * and an account that has none is what it always was to the history. */
TEST_F (SeHistoryTest, the_codes_of_an_account_are_recorded)
{
    EXPECT_EQ (gnc_se_account_get_vat_box (m_sales), "");
    EXPECT_EQ (gnc_se_account_get_reporting_code (m_sales), "");
    EXPECT_TRUE (gnc_se_account_set_vat_box (m_sales, ""));
    EXPECT_TRUE (recorded ().empty ());

    EXPECT_TRUE (gnc_se_account_set_vat_box (m_sales, "05"));
    EXPECT_TRUE (gnc_se_account_set_vat_box (m_sales, "05"));
    auto events {recorded ()};
    ASSERT_EQ (events.size (), 1u);
    EXPECT_EQ (events[0].type, "account");
    EXPECT_NE (events[0].text.find (", VAT box 05"), std::string::npos)
        << events[0].text;

    EXPECT_TRUE (gnc_se_account_set_reporting_code (m_sales, "7410 R1"));
    EXPECT_EQ (gnc_se_account_get_reporting_code (m_sales), "7410 R1");
    events = recorded ();
    ASSERT_EQ (events.size (), 2u);
    EXPECT_NE (events[1].text.find (", VAT box 05, reporting code 7410 R1"),
               std::string::npos) << events[1].text;

    /* Nothing else is taken, and nothing is changed by it. */
    for (const char* box : {"5", "005", "ab", "5 "})
        EXPECT_FALSE (gnc_se_account_set_vat_box (m_sales, box)) << box;
    for (const char* code : {" 7410", "7410 ", "74  10", "74;10", "å", "/7510",
                             "7411/", "7411//7510", "7411/7510/7512",
                             "7411 /7510", "7411/ 7510"})
        EXPECT_FALSE (gnc_se_account_set_reporting_code (m_sales, code)) << code;
    EXPECT_FALSE (gnc_se_account_set_reporting_code (
                      m_sales, std::string (61, '1')));
    EXPECT_EQ (gnc_se_account_get_vat_box (m_sales), "05");
    EXPECT_EQ (recorded ().size (), 2u);

    /* A pair: one code for a balance above zero and one for below. */
    EXPECT_TRUE (gnc_se_account_set_reporting_code (m_sales, "7411/7510 R1"));
    EXPECT_EQ (gnc_se_account_get_reporting_code (m_sales), "7411/7510 R1");
    EXPECT_TRUE (gnc_se_account_set_reporting_code (m_sales, "7410 R1"));
    EXPECT_EQ (recorded ().size (), 4u);

    EXPECT_TRUE (gnc_se_account_set_vat_box (m_sales, ""));
    EXPECT_TRUE (gnc_se_account_set_reporting_code (m_sales, ""));
    EXPECT_EQ (recorded ().size (), 6u);
    gnc_se_history_sync (m_book);
    EXPECT_EQ (recorded ().size (), 6u);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

/* An account that gets another name from a day remembers the one it had,
 * and says which name it had on a day. */
TEST_F (SeHistoryTest, an_account_remembers_the_names_it_had)
{
    EXPECT_TRUE (gnc_se_account_get_earlier_names (m_bank).empty ());
    EXPECT_EQ (gnc_se_account_name_at (m_bank, "2020-01-01"), "Företagskonto");
    EXPECT_EQ (gnc_se_account_name_at (m_bank, ""), "Företagskonto");

    /* The same name is no change, and nothing is recorded. */
    EXPECT_TRUE (gnc_se_account_rename_from (m_bank, "2026-01-01",
                                             "Företagskonto"));
    EXPECT_TRUE (gnc_se_account_get_earlier_names (m_bank).empty ());
    EXPECT_TRUE (recorded ().empty ());

    ASSERT_TRUE (gnc_se_account_rename_from (m_bank, "2026-01-01", "Bank"));
    EXPECT_STREQ (xaccAccountGetName (m_bank), "Bank");
    auto names {gnc_se_account_get_earlier_names (m_bank)};
    ASSERT_EQ (names.size (), 1u);
    EXPECT_EQ (names[0].until, "2026-01-01");
    EXPECT_EQ (names[0].name, "Företagskonto");
    EXPECT_EQ (gnc_se_account_name_at (m_bank, "2025-12-31"), "Företagskonto");
    EXPECT_EQ (gnc_se_account_name_at (m_bank, "2026-01-01"), "Bank");
    EXPECT_EQ (gnc_se_account_name_at (m_bank, ""), "Bank");

    /* One entry for the name and what is remembered. */
    auto events {recorded ()};
    ASSERT_EQ (events.size (), 1u);
    EXPECT_EQ (events[0].type, "account");
    EXPECT_NE (events[0].text.find ("1930 Bank"), std::string::npos)
        << events[0].text;
    EXPECT_NE (events[0].text.find (", named Företagskonto before 2026-01-01"),
               std::string::npos)
        << events[0].text;

    /* Once more, a year later. */
    ASSERT_TRUE (gnc_se_account_rename_from (m_bank, "2027-01-01",
                                             "Checkräkning"));
    EXPECT_EQ (gnc_se_account_name_at (m_bank, "2025-06-30"), "Företagskonto");
    EXPECT_EQ (gnc_se_account_name_at (m_bank, "2026-06-30"), "Bank");
    EXPECT_EQ (gnc_se_account_name_at (m_bank, "2027-06-30"), "Checkräkning");
    EXPECT_EQ (gnc_se_account_get_earlier_names (m_bank).size (), 2u);
    EXPECT_EQ (recorded ().size (), 2u);

    /* Not from a day that is not after the last change, not from what is
     * no day, and not to a name that cannot stand on a line. */
    EXPECT_FALSE (gnc_se_account_rename_from (m_bank, "2027-01-01", "Konto"));
    EXPECT_FALSE (gnc_se_account_rename_from (m_bank, "2026-07-01", "Konto"));
    for (const char* day : {"", "2028", "2028-13-01", "2028-02-30",
                            "28-01-01", "2028-1-1", "2028/01/01",
                            "2028-01-01 "})
        EXPECT_FALSE (gnc_se_account_rename_from (m_bank, day, "Konto")) << day;
    EXPECT_FALSE (gnc_se_account_rename_from (m_bank, "2028-01-01", ""));
    EXPECT_FALSE (gnc_se_account_rename_from (m_bank, "2028-01-01", "A\tB"));
    EXPECT_FALSE (gnc_se_account_rename_from (m_bank, "2028-01-01", "A\nB"));
    EXPECT_STREQ (xaccAccountGetName (m_bank), "Checkräkning");
    EXPECT_EQ (recorded ().size (), 2u);

    /* A name that is changed in the ordinary way is changed for all time:
     * what the account had before the editions is as it was. */
    xaccAccountBeginEdit (m_bank);
    xaccAccountSetName (m_bank, "Checkkonto");
    xaccAccountCommitEdit (m_bank);
    EXPECT_EQ (gnc_se_account_name_at (m_bank, "2027-06-30"), "Checkkonto");
    EXPECT_EQ (gnc_se_account_name_at (m_bank, "2026-06-30"), "Bank");

    /* An account without earlier names is what it was to the history. */
    gnc_se_history_sync (m_book);
    EXPECT_EQ (recorded ().size (), 3u);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());

    /* A name that no list can hold is remembered with spaces instead. */
    xaccAccountBeginEdit (m_bank);
    xaccAccountSetName (m_bank, "Check\n2020-01-01\tkonto");
    xaccAccountCommitEdit (m_bank);
    ASSERT_TRUE (gnc_se_account_rename_from (m_bank, "2028-01-01", "Bank"));
    EXPECT_EQ (gnc_se_account_get_earlier_names (m_bank).size (), 3u);
    EXPECT_EQ (gnc_se_account_name_at (m_bank, "2027-06-30"),
               "Check 2020-01-01 konto");
}

/* The list of names has an end. */
TEST_F (SeHistoryTest, the_names_an_account_had_are_not_without_end)
{
    std::string name (400, 'x');
    int year = 2026;
    bool took = true;
    for (; took && year < 2060; ++year)
    {
        name[0] = static_cast<char> ('a' + year % 26);
        took = gnc_se_account_rename_from (
            m_bank, std::to_string (year) + "-01-01", name);
    }
    EXPECT_FALSE (took);
    EXPECT_LT (year, 2040);
    auto names {gnc_se_account_get_earlier_names (m_bank)};
    EXPECT_GE (names.size (), 7u);
    /* The one that was refused changed nothing. */
    EXPECT_EQ (gnc_se_account_name_at (m_bank, ""),
               gnc_se_account_name_at (
                   m_bank, std::to_string (year - 2) + "-06-30"));
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

/* An account that is no longer in the chart says from when, and what took
 * its place. */
TEST_F (SeHistoryTest, an_account_that_left_the_chart_says_so)
{
    EXPECT_EQ (gnc_se_account_get_left_chart (m_costs), "");
    EXPECT_EQ (gnc_se_account_get_replaced_by (m_costs), "");
    EXPECT_TRUE (gnc_se_account_set_left_chart (m_costs, "", nullptr));
    EXPECT_TRUE (recorded ().empty ());

    /* No day, itself, and a replacement without a day. */
    EXPECT_FALSE (gnc_se_account_set_left_chart (m_costs, "2027-02-31", nullptr));
    EXPECT_FALSE (gnc_se_account_set_left_chart (m_costs, "2027-01-01", m_costs));
    EXPECT_FALSE (gnc_se_account_set_left_chart (m_costs, "", m_sales));
    EXPECT_EQ (gnc_se_account_get_left_chart (m_costs), "");

    ASSERT_TRUE (gnc_se_account_set_left_chart (m_costs, "2027-01-01", nullptr));
    EXPECT_EQ (gnc_se_account_get_left_chart (m_costs), "2027-01-01");
    EXPECT_EQ (gnc_se_account_get_replaced_by (m_costs), "");
    auto events {recorded ()};
    ASSERT_EQ (events.size (), 1u);
    EXPECT_NE (events[0].text.find (", not in the chart from 2027-01-01"),
               std::string::npos)
        << events[0].text;
    EXPECT_EQ (events[0].text.find ("replaced by"), std::string::npos);

    ASSERT_TRUE (gnc_se_account_set_left_chart (m_costs, "2027-01-01", m_sales));
    char guid[GUID_ENCODING_LENGTH + 1];
    guid_to_string_buff (xaccAccountGetGUID (m_sales), guid);
    EXPECT_EQ (gnc_se_account_get_replaced_by (m_costs), guid);
    events = recorded ();
    ASSERT_EQ (events.size (), 2u);
    EXPECT_NE (events[1].text.find (", replaced by 3001 Försäljning"),
               std::string::npos)
        << events[1].text;

    /* Taken back, the account is what it was. */
    ASSERT_TRUE (gnc_se_account_set_left_chart (m_costs, "", nullptr));
    EXPECT_EQ (gnc_se_account_get_left_chart (m_costs), "");
    EXPECT_EQ (gnc_se_account_get_replaced_by (m_costs), "");
    gnc_se_history_sync (m_book);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

/* A chart of accounts read from a template is one entry, not one for
 * each account, and none of them is recorded afterwards either. */
TEST_F (SeHistoryTest, many_accounts_at_once_are_one_entry)
{
    auto root {gnc_book_get_root_account (m_book)};
    gnc_se_history_hold (m_book);
    for (int i = 0; i < 50; ++i)
    {
        auto account {xaccMallocAccount (m_book)};
        xaccAccountBeginEdit (account);
        xaccAccountSetName (account, ("Konto " + std::to_string (i)).c_str ());
        xaccAccountSetCode (account, std::to_string (4000 + i).c_str ());
        xaccAccountSetType (account, ACCT_TYPE_EXPENSE);
        xaccAccountSetCommodity (account, m_sek);
        gnc_account_append_child (root, account);
        xaccAccountCommitEdit (account);
    }
    /* A setting that is changed meanwhile is recorded as always. */
    ASSERT_TRUE (gnc_se_book_set_setting (m_book, "chart-template", "prov"));
    EXPECT_EQ (recorded ().size (), 1u);
    gnc_se_history_release (m_book, "Femtio konton lästes in.");

    auto events {recorded ()};
    ASSERT_EQ (events.size (), 2u);
    EXPECT_EQ (events[0].type, "settings");
    EXPECT_EQ (events[1].type, "account");
    EXPECT_EQ (events[1].text, "Femtio konton lästes in.");

    /* They are known: a sync finds nothing new, and a change of one of
     * them is recorded like any other. */
    gnc_se_history_sync (m_book);
    EXPECT_EQ (recorded ().size (), 2u);
    auto one {gnc_account_lookup_by_code (root, "4007")};
    ASSERT_NE (one, nullptr);
    xaccAccountBeginEdit (one);
    xaccAccountSetName (one, "Nytt namn");
    xaccAccountCommitEdit (one);
    events = recorded ();
    ASSERT_EQ (events.size (), 3u);
    EXPECT_NE (events[2].text.find ("Nytt namn"), std::string::npos);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeHistoryTest, changes_made_unseen_are_recorded_by_the_next_sync)
{
    gnc_se_history_sync (m_book);
    EXPECT_TRUE (recorded ().empty ()); /* Nothing has changed. */

    /* As when the book has been changed in plain GnuCash. */
    gnc_se_shutdown ();
    xaccAccountBeginEdit (m_costs);
    xaccAccountSetName (m_costs, "Hyra");
    xaccAccountCommitEdit (m_costs);
    auto extra {account (gnc_account_get_root (m_bank), "6110",
                         "Kontorsmaterial", ACCT_TYPE_EXPENSE)};
    xaccAccountBeginEdit (m_sales); /* Has posted transactions: kept. */
    gnc_se_init ();
    EXPECT_TRUE (recorded ().empty ());

    gnc_se_history_sync (m_book);
    auto events {recorded ()};
    ASSERT_EQ (events.size (), 2u);
    EXPECT_EQ (events[0].type, "account");
    EXPECT_EQ (events[1].type, "account");
    gnc_se_history_sync (m_book);
    EXPECT_EQ (recorded ().size (), 2u);
    xaccAccountCommitEdit (m_sales);
    (void) extra;
}

TEST_F (SeHistoryTest, changes_to_tax_tables_are_recorded)
{
    auto vat {account (gnc_account_get_root (m_bank), "2611", "Utgående moms",
                       ACCT_TYPE_LIABILITY)};
    auto before {recorded ().size ()}; /* The account itself. */

    auto table {gncTaxTableCreate (m_book)};
    gncTaxTableSetName (table, "Moms 25");
    auto entry {gncTaxTableEntryCreate ()};
    gncTaxTableEntrySetAccount (entry, vat);
    gncTaxTableEntrySetType (entry, GNC_AMT_TYPE_PERCENT);
    gncTaxTableEntrySetAmount (entry, gnc_numeric_create (25, 1));
    gncTaxTableAddEntry (table, entry);

    auto events {recorded ()};
    ASSERT_GT (events.size (), before);
    EXPECT_EQ (events.back ().type, "tax-table");
    EXPECT_NE (events.back ().text.find ("Moms 25"), std::string::npos);
    EXPECT_NE (events.back ().text.find ("2611 Utgående moms 25 %"),
               std::string::npos) << events.back ().text;

    /* A changed rate is what the history is for. */
    auto count {events.size ()};
    gncTaxTableEntrySetAmount (entry, gnc_numeric_create (12, 1));
    events = recorded ();
    ASSERT_EQ (events.size (), count + 1);
    EXPECT_NE (events.back ().text.find ("25 %"), std::string::npos);
    EXPECT_NE (events.back ().text.find ("12 %"), std::string::npos);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeHistoryTest, what_the_check_finds_is_recorded_once)
{
    gnc_se_history_record_issues (m_book, gnc_se_verify (m_book));
    EXPECT_TRUE (recorded ().empty ()); /* Nothing found, nothing to say. */

    gnc_se_shutdown (); /* As in plain GnuCash. */
    xaccTransSetDescription (m_second, "Changed");
    gnc_se_init ();
    auto issues {gnc_se_verify (m_book)};
    ASSERT_EQ (issues.size (), 1u);
    gnc_se_history_record_issues (m_book, issues);
    gnc_se_history_record_issues (m_book, issues);
    auto events {recorded ()};
    ASSERT_EQ (events.size (), 1u);
    EXPECT_EQ (events[0].type, "check");
    EXPECT_NE (events[0].text.find ("changed A 2025 2"), std::string::npos)
        << events[0].text;
}

TEST_F (SeHistoryTest, a_changed_history_is_found)
{
    ASSERT_TRUE (gnc_se_verify (m_book).empty ());
    qof_instance_set_path_kvp<const char*> (
        QOF_INSTANCE (m_book), g_strdup ("Nothing happened."),
        {"se-history:events:2:text"});
    auto issues {gnc_se_verify (m_book)};
    ASSERT_EQ (issues.size (), 1u);
    EXPECT_EQ (issues[0].type, GncSeIssueType::HISTORY_CHANGED);
    EXPECT_EQ (issues[0].number, 2);
}

TEST_F (SeHistoryTest, the_history_as_text_lists_entries_and_vouchers)
{
    auto corrected {gnc_se_correct (m_first, date (2025, 2, 10), "IA",
                                    "Wrong amount", false)};
    ASSERT_TRUE (corrected.ok);
    ASSERT_TRUE (gnc_se_lock_through (m_book, date (2025, 2, 28), "IA").ok);

    auto text {gnc_se_history_text (m_book)};
    for (const char* expected : {"\tstart\t", "\tlock\tIA\t", "\tcorrection\tIA\t",
                                 "A 1\t", "A 4\t", "Entered second",
                                 "corrects A 1, signed IA: Wrong amount",
                                 "corrected by A 4"})
        EXPECT_NE (text.find (expected), std::string::npos) << expected;
}

/* ------------------------------------------------------------------ */
/* Verification: what is done to the book without GnuCash SE          */

class SeVerifyTest : public SeTest
{
protected:
    void SetUp () override
    {
        SeTest::SetUp ();
        add_january ();
        ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
        ASSERT_TRUE (gnc_se_verify (m_book).empty ());
        gnc_se_shutdown (); /* As in plain GnuCash. */
    }
};

TEST_F (SeVerifyTest, a_changed_transaction_is_found)
{
    xaccTransSetDescription (m_second, "Changed");

    auto issues {gnc_se_verify (m_book)};
    ASSERT_EQ (issues.size (), 1u);
    EXPECT_EQ (issues[0].type, GncSeIssueType::CHANGED);
    EXPECT_EQ (issues[0].series, "A");
    EXPECT_EQ (issues[0].period, "2025");
    EXPECT_EQ (issues[0].number, 2);
    EXPECT_TRUE (guid_equal (&issues[0].guid, xaccTransGetGUID (m_second)));
}

TEST_F (SeVerifyTest, a_changed_amount_is_found)
{
    for (auto node = xaccTransGetSplitList (m_third); node; node = node->next)
    {
        auto split {GNC_SPLIT (node->data)};
        auto value {gnc_numeric_neg (xaccSplitGetValue (split))};
        xaccSplitSetValue (split, value);
        xaccSplitSetAmount (split, value);
    }
    auto issues {gnc_se_verify (m_book)};
    ASSERT_EQ (issues.size (), 1u);
    EXPECT_EQ (issues[0].type, GncSeIssueType::CHANGED);
    EXPECT_EQ (issues[0].number, 3);
}

TEST_F (SeVerifyTest, a_deleted_transaction_is_found)
{
    xaccTransClearReadOnly (m_second);
    xaccTransDestroy (m_second);

    auto issues {gnc_se_verify (m_book)};
    ASSERT_EQ (issues.size (), 1u);
    EXPECT_EQ (issues[0].type, GncSeIssueType::GAP);
    EXPECT_EQ (issues[0].number, 2);
    EXPECT_EQ (issues[0].count, 1);
}

TEST_F (SeVerifyTest, a_deleted_last_transaction_is_found)
{
    xaccTransClearReadOnly (m_third);
    xaccTransDestroy (m_third);

    auto issues {gnc_se_verify (m_book)};
    ASSERT_EQ (issues.size (), 1u);
    EXPECT_EQ (issues[0].type, GncSeIssueType::GAP);
    EXPECT_EQ (issues[0].number, 3);
    EXPECT_EQ (issues[0].count, 1);
}

TEST_F (SeVerifyTest, all_transactions_deleted_is_found)
{
    for (auto trans : {m_first, m_second, m_third})
    {
        xaccTransClearReadOnly (trans);
        xaccTransDestroy (trans);
    }
    auto issues {gnc_se_verify (m_book)};
    ASSERT_EQ (issues.size (), 1u);
    EXPECT_EQ (issues[0].type, GncSeIssueType::GAP);
    EXPECT_EQ (issues[0].number, 1);
    EXPECT_EQ (issues[0].count, 3);
}

TEST_F (SeVerifyTest, a_removed_read_only_mark_is_found)
{
    xaccTransClearReadOnly (m_first);
    EXPECT_EQ (issue_types (), std::vector<GncSeIssueType> {
            GncSeIssueType::MISSING_READ_ONLY});
}

TEST_F (SeVerifyTest, a_new_transaction_in_the_locked_period_is_found)
{
    auto late {add (date (2025, 1, 5), 9000, "Added in plain GnuCash", 100,
                    m_bank, m_sales)};
    auto issues {gnc_se_verify (m_book)};
    ASSERT_EQ (issues.size (), 1u);
    EXPECT_EQ (issues[0].type, GncSeIssueType::UNLOCKED_BEFORE_LOCK_DATE);
    EXPECT_TRUE (guid_equal (&issues[0].guid, xaccTransGetGUID (late)));

    /* GnuCash SE does not take it in: the next lock is refused... */
    gnc_se_init ();
    EXPECT_FALSE (gnc_se_plan_lock (m_book, date (2025, 2, 28)).ok);
    auto result {lock (date (2025, 2, 28))};
    EXPECT_FALSE (result.ok);
    EXPECT_NE (result.error.find ("Added in plain GnuCash"), std::string::npos);
    EXPECT_FALSE (gnc_se_trans_is_locked (late));

    /* ...until it has been deleted. */
    xaccTransDestroy (late);
    EXPECT_TRUE (lock (date (2025, 2, 28)).ok);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeVerifyTest, a_copied_number_is_found)
{
    qof_instance_set_path_kvp<int64_t> (QOF_INSTANCE (m_third), 2,
                                        {"se-number"});
    auto types {issue_types ()};
    EXPECT_NE (std::find (types.begin (), types.end (),
                          GncSeIssueType::DUPLICATE_NUMBER), types.end ());
    EXPECT_NE (std::find (types.begin (), types.end (), GncSeIssueType::GAP),
               types.end ());
}

TEST_F (SeVerifyTest, a_lock_date_moved_back_is_found)
{
    qof_instance_set_path_kvp<GDate> (QOF_INSTANCE (m_book), date (2025, 1, 12),
                                      {"se-lock-date"});
    auto issues {gnc_se_verify (m_book)};
    ASSERT_EQ (issues.size (), 2u); /* dated 15 and 20 January */
    EXPECT_EQ (issues[0].type, GncSeIssueType::LOCKED_AFTER_LOCK_DATE);
    EXPECT_EQ (issues[1].type, GncSeIssueType::LOCKED_AFTER_LOCK_DATE);
}

/* ------------------------------------------------------------------ */
/* The hash must not change between versions: it is stored in books.  */

TEST_F (SeTest, the_hash_of_a_transaction_is_stable)
{
    auto set_guid = [] (gpointer instance, const char* text)
    {
        GncGUID guid;
        ASSERT_TRUE (string_to_guid (text, &guid));
        qof_instance_set_guid (instance, &guid);
    };
    set_guid (m_book, "00000000000000000000000000000001");
    set_guid (m_bank, "00000000000000000000000000000002");
    set_guid (m_sales, "00000000000000000000000000000003");
    auto trans {add (date (2025, 1, 20), 1737369000, "Försäljning, faktura 17",
                     123456, m_bank, m_sales)};
    set_guid (trans, "00000000000000000000000000000010");
    set_guid (xaccTransGetSplit (trans, 0), "00000000000000000000000000000011");
    set_guid (xaccTransGetSplit (trans, 1), "00000000000000000000000000000012");
    xaccSplitSetMemo (xaccTransGetSplit (trans, 1), "Tjänster");

    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    /* Worked out independently from the format described in
     * docs/design/01-locks-and-numbering.md, section 6.3. */
    EXPECT_EQ (slot (trans, "hash"),
               "75fa10fea9c39a141128a8e0565d7e13135240d701dc648adbbe202ba2f5e730");
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeTest, what_a_transaction_says_of_vat_is_posted_with_it)
{
    auto trans {add (date (2025, 1, 20), 1000, "Late invoice", 10000, m_bank,
                     m_sales)};
    EXPECT_EQ (gnc_se_trans_get_vat_period (trans), "");
    for (auto wrong : {"2024", "202413", "202400", "2024-1", "000001", "2024123"})
        EXPECT_FALSE (gnc_se_trans_set_vat_period (trans, wrong)) << wrong;
    EXPECT_TRUE (gnc_se_trans_set_vat_period (trans, "202411"));
    EXPECT_TRUE (gnc_se_trans_set_vat_period (trans, ""));
    EXPECT_EQ (gnc_se_trans_get_vat_period (trans), "");
    EXPECT_TRUE (gnc_se_trans_set_vat_period (trans, "202412"));
    auto transfer {add (date (2025, 1, 31), 2000, "Transfer", 10000, m_bank,
                        m_sales)};
    EXPECT_TRUE (gnc_se_trans_mark_vat_transfer (transfer, "202501"));
    EXPECT_TRUE (gnc_se_trans_mark_vat_transfer (transfer, ""));
    EXPECT_EQ (gnc_se_trans_get_vat_transfer (transfer), "");
    EXPECT_TRUE (gnc_se_trans_mark_vat_transfer (transfer, "202501"));
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());

    /* Nothing changes it through the engine... */
    EXPECT_FALSE (gnc_se_trans_set_vat_period (trans, "202501"));
    EXPECT_FALSE (gnc_se_trans_set_vat_period (trans, ""));
    EXPECT_FALSE (gnc_se_trans_mark_vat_transfer (trans, "202501"));
    EXPECT_FALSE (gnc_se_trans_mark_vat_transfer (transfer, ""));
    auto overwrite {[] (Transaction* what, const char* key, const char* with)
                    {
                        xaccTransBeginEdit (what);
                        qof_instance_set_path_kvp<const char*> (
                            QOF_INSTANCE (what), g_strdup (with), {key});
                        xaccTransCommitEdit (what);
                    }};
    overwrite (trans, "se-vat-period", "202501");
    EXPECT_EQ (gnc_se_trans_get_vat_period (trans), "202412");
    overwrite (transfer, "se-vat-transfer", "202412");
    EXPECT_EQ (gnc_se_trans_get_vat_transfer (transfer), "202501");

    /* ...and what is changed behind its back is found. */
    gnc_se_shutdown ();
    overwrite (trans, "se-vat-period", "202501");
    auto issues {gnc_se_verify (m_book)};
    ASSERT_FALSE (issues.empty ());
    EXPECT_EQ (issues[0].type, GncSeIssueType::CHANGED);
}

/* ------------------------------------------------------------------ */
/* The order of entry and the register of unposted transactions       */

static int64_t
seq (const Transaction* trans)
{
    auto value {qof_instance_get_path_kvp<int64_t> (
            QOF_INSTANCE (const_cast<Transaction*> (trans)), {"se-seq"})};
    return value ? *value : 0;
}

/* Design 06: the order is the order in which the transactions were
 * first saved, whatever the clock said. */
TEST_F (SeTest, vouchers_are_numbered_in_the_order_they_were_saved)
{
    /* All three in the same second, and the last one claiming to be the
     * earliest. */
    auto a {add (date (2025, 1, 20), 5000, "Saved first", 10000, m_bank, m_sales)};
    auto b {add (date (2025, 1, 10), 5000, "Saved second", 20000, m_bank, m_sales)};
    auto c {add (date (2025, 1, 15), 4000, "Saved third", 30000, m_bank, m_sales)};
    EXPECT_LT (seq (a), seq (b));
    EXPECT_LT (seq (b), seq (c));

    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    EXPECT_EQ (gnc_se_trans_get_voucher (a), "A 1");
    EXPECT_EQ (gnc_se_trans_get_voucher (b), "A 2");
    EXPECT_EQ (gnc_se_trans_get_voucher (c), "A 3");
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

/* A transaction that was not made in GnuCash SE has no place in the
 * order; it comes first, by the time it says it was entered. */
TEST_F (SeTest, transactions_without_a_place_in_the_order_come_first)
{
    auto a {add (date (2025, 1, 20), 1000, "Ours", 10000, m_bank, m_sales)};
    auto late {add (date (2025, 1, 10), 3000, "Foreign, later", 20000, m_bank,
                    m_sales)};
    auto early {add (date (2025, 1, 15), 2000, "Foreign, earlier", 30000,
                     m_bank, m_sales)};
    for (auto trans : {late, early})
    {
        xaccTransBeginEdit (trans);
        qof_instance_slot_path_delete (QOF_INSTANCE (trans), {"se-seq"});
        xaccTransCommitEdit (trans);
        ASSERT_EQ (seq (trans), 0);
    }

    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    EXPECT_EQ (gnc_se_trans_get_voucher (early), "A 1");
    EXPECT_EQ (gnc_se_trans_get_voucher (late), "A 2");
    EXPECT_EQ (gnc_se_trans_get_voucher (a), "A 3");
}

/* The register follows what is added, deleted and posted between locks. */
TEST_F (SeTest, the_register_of_unposted_transactions_keeps_up)
{
    add_january ();
    ASSERT_EQ (lock (date (2025, 1, 31)).locked, 3);

    auto kept {add (date (2025, 2, 3), 4000, "Kept", 40000, m_bank, m_sales)};
    auto deleted {add (date (2025, 2, 4), 5000, "Deleted", 50000, m_bank,
                       m_sales)};
    auto later {add (date (2025, 3, 3), 6000, "In March", 60000, m_bank,
                     m_sales)};
    xaccTransBeginEdit (deleted);
    xaccTransDestroy (deleted);
    xaccTransCommitEdit (deleted);

    auto plan {gnc_se_plan_lock (m_book, date (2025, 2, 28))};
    ASSERT_TRUE (plan.ok);
    EXPECT_EQ (plan.total, 1);
    ASSERT_EQ (lock (date (2025, 2, 28)).locked, 1);
    EXPECT_EQ (gnc_se_trans_get_voucher (kept), "A 4");
    EXPECT_FALSE (gnc_se_trans_is_locked (later));

    /* Changing an unposted transaction does not put it there twice. */
    xaccTransBeginEdit (later);
    xaccTransSetDescription (later, "Still in March");
    xaccTransCommitEdit (later);
    ASSERT_EQ (lock (date (2025, 3, 31)).locked, 1);
    EXPECT_EQ (gnc_se_trans_get_voucher (later), "A 5");
    ASSERT_EQ (lock (date (2025, 4, 30)).locked, 0);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

/* What is kept beside the book is told of every transaction that is
 * saved, whatever was done to it. */
TEST_F (SeTest, what_is_saved_is_noted_for_the_one_who_asks)
{
    auto has {[] (const GncSeTouched& touched, const GncGUID& guid)
              {
                  return std::any_of (touched.transactions.begin (),
                                      touched.transactions.end (),
                                      [&guid] (const GncGUID& noted)
                                      { return guid_equal (&noted, &guid); });
              }};

    /* The first time, and nothing is known: everything may be new. */
    add_january ();
    auto touched {gnc_se_take_touched (m_book)};
    EXPECT_TRUE (touched.all);
    EXPECT_TRUE (touched.transactions.empty ());
    touched = gnc_se_take_touched (m_book);
    EXPECT_FALSE (touched.all);
    EXPECT_TRUE (touched.transactions.empty ());

    /* A new one and a changed one; what is given out is given out once. */
    auto added {add (date (2025, 1, 25), 4000, "Added", 40000, m_bank, m_sales)};
    xaccTransBeginEdit (m_second);
    xaccTransSetDescription (m_second, "Changed");
    xaccTransCommitEdit (m_second);
    touched = gnc_se_take_touched (m_book);
    EXPECT_FALSE (touched.all);
    EXPECT_TRUE (has (touched, *xaccTransGetGUID (added)));
    EXPECT_TRUE (has (touched, *xaccTransGetGUID (m_second)));
    EXPECT_FALSE (has (touched, *xaccTransGetGUID (m_first)));
    EXPECT_TRUE (gnc_se_take_touched (m_book).transactions.empty ());

    /* A deleted one is noted, though it is gone. */
    auto gone {*xaccTransGetGUID (added)};
    xaccTransBeginEdit (added);
    xaccTransDestroy (added);
    xaccTransCommitEdit (added);
    touched = gnc_se_take_touched (m_book);
    EXPECT_TRUE (has (touched, gone));
    EXPECT_EQ (xaccTransLookup (&gone, m_book), nullptr);

    /* Posting notes every transaction that it posts. */
    ASSERT_EQ (lock (date (2025, 1, 31)).locked, 3);
    touched = gnc_se_take_touched (m_book);
    EXPECT_FALSE (touched.all);
    for (auto trans : {m_first, m_second, m_third})
        EXPECT_TRUE (has (touched, *xaccTransGetGUID (trans)));

    /* A correction notes the entry that corrects, the copy to put right
     * and the posted original, which gets its reference to them. */
    auto result {gnc_se_correct (m_first, date (2025, 2, 10), "IA",
                                 "Wrong amount", true)};
    ASSERT_TRUE (result.ok) << result.error;
    ASSERT_NE (result.replacement, nullptr);
    touched = gnc_se_take_touched (m_book);
    EXPECT_TRUE (has (touched, *xaccTransGetGUID (result.correction)));
    EXPECT_TRUE (has (touched, *xaccTransGetGUID (result.replacement)));
    EXPECT_TRUE (has (touched, *xaccTransGetGUID (m_first)));

    /* A change that the guard refuses is not noted. */
    xaccTransBeginEdit (m_second);
    xaccTransSetDescription (m_second, "Not allowed");
    xaccTransCommitEdit (m_second);
    EXPECT_FALSE (has (gnc_se_take_touched (m_book),
                       *xaccTransGetGUID (m_second)));

    /* When the guard has been away, anything may have happened. */
    gnc_se_shutdown ();
    gnc_se_init ();
    touched = gnc_se_take_touched (m_book);
    EXPECT_TRUE (touched.all);
    EXPECT_FALSE (gnc_se_take_touched (m_book).all);
}

/* An account that gets a line puts it in its place among the others and
 * does not sort them all again (the hook in gnc_account_insert_split()).
 * The lines must lie as if it had, also when what they are ordered by has
 * been changed in between. */
TEST_F (SeTest, an_account_keeps_its_lines_in_order)
{
    auto before {[] (const Split* a, const Split* b)
                 { return xaccSplitOrder (a, b) < 0; }};
    auto expect_in_order {[&] (size_t lines)
                          {
                              auto kept {xaccAccountGetSplits (m_bank)};
                              ASSERT_EQ (kept.size (), lines);
                              auto sorted {kept};
                              std::sort (sorted.begin (), sorted.end (), before);
                              EXPECT_EQ (kept, sorted);
                          }};
    std::mt19937 random {20261216};
    auto pick {[&random] (int from, int to)
               { return std::uniform_int_distribution<int> {from, to}(random); }};
    std::vector<Transaction*> made;
    for (int i = 0; i < 120; ++i)
    {
        /* Few days, so that many lines have the same date and the rest of
         * the order decides; entered in another order than made. */
        made.push_back (add (date (2025, pick (1, 2), pick (1, 6)),
                             pick (1, 50), i % 3 ? "Text" : "Another text",
                             pick (100, 900), m_bank, m_sales));
        expect_in_order (static_cast<size_t> (i + 1));
        if (i % 10 != 9)
            continue;
        /* One of them is dated to another day and gets a number, which
         * moves it; the next line that is added has to put both right. */
        auto moved {made[static_cast<size_t> (pick (0, i))]};
        xaccTransBeginEdit (moved);
        xaccTransSetDatePostedGDate (moved, date (2025, 1, pick (1, 28)));
        xaccTransSetNum (moved, std::to_string (pick (1, 99)).c_str ());
        xaccTransCommitEdit (moved);
    }
}

/* --- Supporting documents (design 12) --------------------------------- */

static GncSeDocument
receipt (const char* name, char what)
{
    GncSeDocument document;
    document.name = name;
    document.kind = "application/pdf";
    document.size = 1234;
    document.sha256 = std::string (64, what);
    return document;
}

static std::vector<std::string>
documents_of (const QofBook* book, const Transaction* trans)
{
    const auto& store {gnc_se_book_get_documents (book)};
    std::vector<std::string> names;
    char id[GUID_ENCODING_LENGTH + 1];
    guid_to_string_buff (xaccTransGetGUID (trans), id);
    for (auto link : store.links_of_trans (id))
        names.push_back (store.document (link->document)->name +
                         (link->struck ? " (struck)" : ""));
    return names;
}
using Names = std::vector<std::string>;

TEST_F (SeTest, documents_follow_the_rules_of_what_is_posted)
{
    add_january ();
    gnc_se_set_actor ("anna");
    EXPECT_FALSE (gnc_se_document_add (m_book, receipt ("  ", 'a')));
    auto a {gnc_se_document_add (m_book, receipt ("a.pdf", 'a'))};
    auto b {gnc_se_document_add (m_book, receipt ("b.pdf", 'b'))};
    ASSERT_TRUE (a && b);
    EXPECT_EQ (a->number, 1);
    EXPECT_EQ (b->number, 2);
    EXPECT_EQ (a->added_by, "anna");
    using Fault = GncSeDocumentFault;

    /* While nothing is posted, documents come and go. */
    EXPECT_EQ (gnc_se_document_link (a->id, m_first), Fault::NONE);
    EXPECT_EQ (gnc_se_document_link (a->id, m_first), Fault::LINKED_ALREADY);
    EXPECT_EQ (gnc_se_document_link (a->id, m_second), Fault::NONE);
    EXPECT_EQ (gnc_se_document_link (b->id, m_first), Fault::NONE);
    EXPECT_EQ (gnc_se_document_link ("nowhere", m_first), Fault::UNKNOWN);
    EXPECT_EQ (documents_of (m_book, m_first), (Names {"a.pdf", "b.pdf"}));
    EXPECT_EQ (gnc_se_document_strike (b->id, m_first, "Wrong"), Fault::NOT_POSTED);
    EXPECT_EQ (gnc_se_document_unlink (b->id, m_first), Fault::NONE);
    EXPECT_EQ (gnc_se_document_unlink (b->id, m_first), Fault::UNKNOWN);
    EXPECT_EQ (documents_of (m_book, m_first), Names {"a.pdf"});

    ASSERT_EQ (lock (date (2025, 1, 31)).locked, 3);

    /* On a posted one they stay, and more can be put there. */
    EXPECT_EQ (gnc_se_document_unlink (a->id, m_first), Fault::POSTED);
    EXPECT_EQ (gnc_se_document_remove (m_book, a->id), Fault::POSTED);
    EXPECT_EQ (gnc_se_document_link (b->id, m_first), Fault::NONE);
    EXPECT_EQ (gnc_se_document_strike (a->id, m_first, " "), Fault::REASON_MISSING);
    EXPECT_EQ (gnc_se_document_strike (a->id, m_first, "Someone else's"), Fault::NONE);
    EXPECT_EQ (gnc_se_document_strike (a->id, m_first, "Again"), Fault::STRUCK_ALREADY);
    EXPECT_EQ (gnc_se_document_link (a->id, m_first), Fault::LINKED_ALREADY);
    EXPECT_EQ (documents_of (m_book, m_first), (Names {"a.pdf (struck)", "b.pdf"}));
    EXPECT_EQ (documents_of (m_book, m_second), Names {"a.pdf"});
    /* Documents are no part of what is posted: the chain is whole. */
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());

    /* The copy of a corrected one has what is not struck out. */
    auto fixed {gnc_se_correct (m_first, date (2025, 2, 10), "anna", "Wrong", true)};
    ASSERT_TRUE (fixed.ok) << fixed.error;
    gnc_se_trans_share_documents (m_first, fixed.replacement);
    EXPECT_EQ (documents_of (m_book, fixed.replacement), Names {"b.pdf"});
    /* One that is to be deleted lets go of them. */
    gnc_se_trans_drop_documents (fixed.replacement);
    EXPECT_TRUE (documents_of (m_book, fixed.replacement).empty ());
    gnc_se_trans_drop_documents (m_first);
    EXPECT_EQ (documents_of (m_book, m_first).size (), 2u);

    /* A number is not given twice, though the last one is gone. */
    auto c {gnc_se_document_add (m_book, receipt ("c.pdf", 'a'))};
    ASSERT_TRUE (c);
    EXPECT_EQ (gnc_se_document_remove (m_book, c->id), Fault::NONE);
    auto d {gnc_se_document_add (m_book, receipt ("d.pdf", 'd'))};
    ASSERT_TRUE (d);
    EXPECT_EQ (d->number, 4);
    EXPECT_EQ (gnc_se_document_change (m_book, d->id, "", "x"), Fault::NAME_MISSING);
    EXPECT_EQ (gnc_se_document_change (m_book, d->id, "e.pdf", "From Beta"), Fault::NONE);
    EXPECT_EQ (gnc_se_book_get_documents (m_book).document (d->id)->note, "From Beta");
    /* A note that is changed is in the history as it was. */
    EXPECT_EQ (gnc_se_document_change (m_book, d->id, "e.pdf", "From Gamma"), Fault::NONE);
    EXPECT_NE (gnc_se_book_get_history (m_book).back ().text.find ("From Beta"),
               std::string::npos);

    /* All of it is in the history, by the one who did it. */
    auto history {gnc_se_book_get_history (m_book)};
    auto of_type {[&history] (const std::string& type)
                  {
                      return std::count_if (history.begin (), history.end (),
                                            [&type] (const GncSeEvent& event)
                                            {
                                                return event.type == type &&
                                                    event.signature == "anna";
                                            });
                  }};
    EXPECT_EQ (of_type ("document"), 4);
    EXPECT_EQ (of_type ("document-removed"), 1);
    EXPECT_EQ (of_type ("document-link"), 11);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
    gnc_se_set_actor ("");
}

TEST_F (SeTest, documents_that_do_not_agree_with_the_history_are_found)
{
    add_january ();
    auto a {gnc_se_document_add (m_book, receipt ("a.pdf", 'a'))};
    auto b {gnc_se_document_add (m_book, receipt ("b.pdf", 'b'))};
    ASSERT_TRUE (a && b);
    ASSERT_EQ (gnc_se_document_link (a->id, m_first), GncSeDocumentFault::NONE);
    EXPECT_TRUE (issue_types ().empty ());
    auto store {gnc_se_book_get_document_store (m_book)};
    using Types = std::vector<GncSeIssueType>;

    /* A document that has become another one. */
    auto other {*b};
    other.sha256 = std::string (64, 'c');
    store->put (other);
    EXPECT_EQ (issue_types (), (Types {GncSeIssueType::DOCUMENT_CHANGED,
                                       GncSeIssueType::DOCUMENT_MISSING}));
    store->put (*b);
    EXPECT_TRUE (issue_types ().empty ());

    /* One that is gone without a word, and what pointed at it. */
    store->remove_document (a->id);
    EXPECT_EQ (issue_types (), (Types {GncSeIssueType::DOCUMENT_MISSING,
                                       GncSeIssueType::DOCUMENT_LINK_BROKEN}));
    store->put (*a);
    EXPECT_TRUE (issue_types ().empty ());

    /* A transaction that was deleted with its documents on it. */
    xaccTransBeginEdit (m_first);
    xaccTransDestroy (m_first);
    xaccTransCommitEdit (m_first);
    EXPECT_EQ (issue_types (), Types {GncSeIssueType::DOCUMENT_LINK_BROKEN});
}

/* Design 16: what the engine knows of business records. */
TEST_F (SeTest, records_are_open_until_they_are_sealed)
{
    add_january ();
    auto events {[this] { return gnc_se_book_get_history (m_book).size (); }};
    auto before {events ()};
    EXPECT_EQ (gnc_se_record_add (m_book, {"", "Customer", 0, "", "", "x"}), "");
    EXPECT_EQ (gnc_se_record_add (m_book, {"", "customer", 0, "", "", ""}), "");
    EXPECT_EQ (gnc_se_record_add (m_book, {"", "customer", 0, "nobody", "", "x"}),
               "");
    EXPECT_EQ (gnc_se_record_add (m_book, {"", "customer", 2, "", "", "x"}), "");
    EXPECT_EQ (events (), before);
    auto customer {gnc_se_record_add (m_book, {"", "customer", 1, "", "", "Alfa"},
                                      "The customer Alfa was added.")};
    ASSERT_EQ (customer.size (), 32u);
    EXPECT_EQ (gnc_se_book_get_history (m_book).back ().type, "register");
    auto draft {gnc_se_record_add (m_book, {"", "invoice", 0, customer, "", "a"})};
    ASSERT_EQ (draft.size (), 32u);
    /* A draft is nothing that the history tells of. */
    EXPECT_EQ (gnc_se_book_get_history (m_book).back ().type, "register");
    EXPECT_TRUE (gnc_se_record_change (m_book, draft, customer, "b"));
    EXPECT_FALSE (gnc_se_record_change (m_book, draft, draft, "b"));
    EXPECT_FALSE (gnc_se_record_remove (m_book, customer));

    const auto& store {gnc_se_book_get_records (m_book)};
    EXPECT_EQ (store.record (draft)->body, "b");
    EXPECT_EQ (store.of_owner (customer).size (), 1u);
    EXPECT_EQ (store.of_kind ("invoice").size (), 1u);
    EXPECT_TRUE (gnc_se_take_changed_records (m_book).all);

    /* The first number is chosen once. */
    EXPECT_FALSE (gnc_se_record_begin_numbers (m_book, "invoice", 0));
    ASSERT_TRUE (gnc_se_record_begin_numbers (m_book, "invoice", 100));
    EXPECT_EQ (gnc_se_record_next_number (m_book, "invoice"), 100);
    GncSeRecord what {draft, "invoice", 99, customer, "", "sealed"};
    EXPECT_EQ (gnc_se_record_seal (m_book, what, m_first, "Issued."), "");
    what.number = 100;
    ASSERT_EQ (gnc_se_record_seal (m_book, what, m_first, "Issued."), draft);
    EXPECT_FALSE (gnc_se_record_begin_numbers (m_book, "invoice", 500));
    EXPECT_EQ (gnc_se_record_next_number (m_book, "invoice"), 101);
    EXPECT_EQ (gnc_se_trans_get_record (m_first), draft);
    EXPECT_EQ (gnc_se_book_get_history (m_book).back ().type, "record");
    auto changed {gnc_se_take_changed_records (m_book)};
    EXPECT_FALSE (changed.all);
    EXPECT_EQ (changed.ids, std::vector<std::string> {draft});

    /* From then on it stays. */
    EXPECT_FALSE (gnc_se_record_change (m_book, draft, customer, "c"));
    EXPECT_FALSE (gnc_se_record_remove (m_book, draft));
    EXPECT_FALSE (gnc_se_record_withdraw (m_book, draft, "Gone."));
    EXPECT_EQ (gnc_se_record_seal (m_book, what, nullptr, "Issued."), "");
    /* And one transaction goes with one record. */
    EXPECT_EQ (gnc_se_record_seal (m_book, {"", "payment", 0, "", "", "p"},
                                   m_first, "Paid."), "");
    EXPECT_TRUE (issue_types ().empty ());
}

TEST_F (SeTest, a_sealed_record_is_withdrawn_with_its_transaction)
{
    add_january ();
    auto one {gnc_se_record_seal (m_book, {"", "payment", 0, "", "", "p"},
                                  m_second, "Paid.")};
    ASSERT_FALSE (one.empty ());
    auto two {gnc_se_record_seal (m_book, {"", "payment", 0, "", "", "q"},
                                  nullptr, "Paid.", m_third)};
    ASSERT_FALSE (two.empty ());
    EXPECT_EQ (gnc_se_trans_get_record (m_third), "");
    EXPECT_TRUE (issue_types ().empty ());

    auto second {*xaccTransGetGUID (m_second)};
    auto third {*xaccTransGetGUID (m_third)};
    EXPECT_TRUE (gnc_se_record_withdraw (m_book, one, "Taken back."));
    EXPECT_EQ (xaccTransLookup (&second, m_book), nullptr);
    /* One that it only refers to is another matter. */
    EXPECT_TRUE (gnc_se_record_withdraw (m_book, two, "Taken back."));
    EXPECT_NE (xaccTransLookup (&third, m_book), nullptr);
    EXPECT_TRUE (gnc_se_book_get_records (m_book).records ().empty ());
    EXPECT_TRUE (issue_types ().empty ());

    auto three {gnc_se_record_seal (m_book, {"", "payment", 0, "", "", "r"},
                                    m_first, "Paid.")};
    ASSERT_FALSE (three.empty ());
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    EXPECT_FALSE (gnc_se_record_withdraw (m_book, three, "Taken back."));
    /* What a posted transaction says of its record is a part of it. */
    qof_instance_set_path_kvp<const char*> (
        QOF_INSTANCE (m_first), g_strdup ("00000000000000000000000000000000"),
        {"se-record"});
    auto types {issue_types ()};
    EXPECT_NE (std::find (types.begin (), types.end (), GncSeIssueType::CHANGED),
               types.end ());
}

TEST_F (SeTest, records_that_do_not_agree_with_the_history_are_found)
{
    using Types = std::vector<GncSeIssueType>;
    add_january ();
    std::vector<std::string> made;
    for (int64_t number = 1; number <= 3; ++number)
        made.push_back (gnc_se_record_seal (
            m_book, {"", "invoice", number, "", "", "x"},
            number == 1 ? m_first : nullptr, "Issued."));
    EXPECT_TRUE (issue_types ().empty ());
    auto store {gnc_se_book_get_record_store (m_book)};

    auto other {*store->record (made[1])};
    auto kept {other};
    other.body = "y";
    store->put (other);
    EXPECT_EQ (issue_types (), (Types {GncSeIssueType::RECORD_CHANGED,
                                       GncSeIssueType::RECORD_CHANGED}));
    store->remove (made[1]);
    EXPECT_EQ (issue_types (), (Types {GncSeIssueType::RECORD_CHANGED,
                                       GncSeIssueType::RECORD_GAP}));
    auto found {gnc_se_verify (m_book)};
    EXPECT_EQ (found.back ().series, "invoice");
    EXPECT_EQ (found.back ().count, 1);
    store->put (kept);
    EXPECT_TRUE (issue_types ().empty ());

    /* A transaction that is deleted from under its record. */
    xaccTransBeginEdit (m_first);
    xaccTransDestroy (m_first);
    xaccTransCommitEdit (m_first);
    EXPECT_EQ (issue_types (), Types {GncSeIssueType::RECORD_VOUCHER_BROKEN});
}

/* Design 06: whoever is acting signs what has no signature of its own. */
TEST_F (SeTest, the_actor_signs_entries_without_a_signature)
{
    add_january ();
    gnc_se_set_actor ("  anna  ");
    EXPECT_EQ (gnc_se_get_actor (), "anna");
    ASSERT_TRUE (gnc_se_lock_through (m_book, date (2025, 1, 31), "IA").ok);
    xaccAccountBeginEdit (m_costs);
    xaccAccountSetName (m_costs, "Hyra");
    xaccAccountCommitEdit (m_costs);
    gnc_se_set_actor ("");

    xaccAccountBeginEdit (m_costs);
    xaccAccountSetName (m_costs, "Lokalhyra");
    xaccAccountCommitEdit (m_costs);

    auto history {gnc_se_book_get_history (m_book)};
    ASSERT_GE (history.size (), 4u);
    EXPECT_EQ (history[history.size () - 3].type, "lock");
    EXPECT_EQ (history[history.size () - 3].signature, "IA");
    EXPECT_EQ (history[history.size () - 2].type, "account");
    EXPECT_EQ (history[history.size () - 2].signature, "anna");
    EXPECT_EQ (history.back ().type, "account");
    EXPECT_EQ (history.back ().signature, "");
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

/* ------------------------------------------------------------------ */
/* Books and vouchers from another program (design 14)                */

static GncSeVoided
voided (const char* series, int64_t number, const GDate& day,
        const char* text = "Makulerad")
{
    return {series, "", number, day, text, 0,
            {1, std::string {series} + " " + std::to_string (number),
             date (2025, 1, 12), "Åsa"}};
}

class SeImportTest : public SeTest
{
protected:
    /* A transaction that is still being edited, as an import fills it in. */
    Transaction* fill (const GDate& posted, const char* text, int64_t ore)
    {
        return ::fill_imported (m_book, m_sek, posted, text, ore, m_bank,
                                m_sales);
    }

    bool post (GncSeImporter& importer, const char* series, int64_t number,
               int place, const GDate& posted = date (2025, 1, 10))
    {
        auto trans {fill (posted, "Imported", 10000)};
        GncSeOrigin origin {1, std::string {series} + " " +
                            std::to_string (number), date (2025, 1, 12),
                            "Åsa; 100 %"};
        EXPECT_TRUE (gnc_se_trans_set_origin (trans, origin));
        if (importer.post (trans, series, number, place))
        {
            m_posted.push_back (trans);
            return true;
        }
        xaccTransDestroy (trans);
        xaccTransCommitEdit (trans);
        return false;
    }

    void SetUp () override
    {
        SeTest::SetUp ();
        ASSERT_TRUE (gnc_se_book_define_fiscal_year (
            m_book, date (2025, 1, 1), date (2025, 12, 31)).ok);
        ASSERT_TRUE (gnc_se_book_add_series (m_book, "A", "",
                                             GncSePeriodType::FISCAL_YEAR));
    }

    std::vector<Transaction*> m_posted;
};

TEST_F (SeImportTest, voided_vouchers_keep_their_date_and_text)
{
    auto events {gnc_se_book_get_history (m_book).size ()};
    {
        GncSeImporter importer {m_book, 3};
        EXPECT_TRUE (post (importer, "A", 1, 0));
        EXPECT_TRUE (importer.post_voided (
            voided ("A", 3, date (2025, 1, 11), "Fel; 100 % fel"), 2));
        EXPECT_TRUE (post (importer, "A", 4, 1));
        importer.finish (std::nullopt);
        importer.finish (std::nullopt); /* Nothing is written twice. */
    }
    EXPECT_EQ (gnc_se_book_get_known_gaps (m_book, "A", "2025"),
               (std::vector<std::pair<int64_t, int64_t>> {{2, 3}}));
    auto all {gnc_se_book_get_voided (m_book)};
    ASSERT_EQ (all.size (), 1u);
    EXPECT_EQ (all[0].series, "A");
    EXPECT_EQ (all[0].period, "2025");
    EXPECT_EQ (all[0].number, 3);
    auto day {date (2025, 1, 11)};
    EXPECT_EQ (g_date_compare (&all[0].date, &day), 0);
    EXPECT_EQ (all[0].text, "Fel; 100 % fel");
    EXPECT_GT (all[0].seq, seq (m_posted[1]));
    EXPECT_EQ (all[0].origin.import, 1);
    EXPECT_EQ (all[0].origin.voucher, "A 3");
    EXPECT_EQ (all[0].origin.signature, "Åsa");
    ASSERT_TRUE (all[0].origin.entered);

    auto history {gnc_se_book_get_history (m_book)};
    ASSERT_GT (history.size (), events);
    EXPECT_EQ (history.back ().type, "voided");
    EXPECT_NE (history.back ().text.find ("A 3, 2025-01-11, \"Fel; 100 % fel\""),
               std::string::npos);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

/* A long text is cut where a letter ends; many take several slots. */
TEST_F (SeImportTest, there_is_room_for_many_voided_vouchers)
{
    std::string text;
    while (text.size () < 600000)
        text += "å;";
    {
        GncSeImporter importer {m_book, 401};
        EXPECT_TRUE (importer.post_voided (
            voided ("A", 1, date (2025, 1, 1), text.c_str ()), 0));
        for (int i = 1; i <= 400; ++i)
            ASSERT_TRUE (importer.post_voided (
                voided ("A", 1 + i, date (2025, 1, 2), "Makulerad"), i));
        importer.finish (std::nullopt);
    }
    auto all {gnc_se_book_get_voided (m_book)};
    ASSERT_EQ (all.size (), 401u);
    EXPECT_GT (all[0].text.size (), 1000u);
    EXPECT_TRUE (text.starts_with (all[0].text));
    EXPECT_TRUE (g_utf8_validate (all[0].text.c_str (), -1, nullptr));
    EXPECT_EQ (all[400].number, 401);
    EXPECT_EQ (all[400].text, "Makulerad");
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());

    /* Another import goes on after them. */
    {
        GncSeImporter importer {m_book, 1};
        auto one {voided ("A", 402, date (2025, 1, 3))};
        one.origin.import = 2;
        EXPECT_TRUE (importer.post_voided (one, 0));
        importer.finish (std::nullopt);
    }
    all = gnc_se_book_get_voided (m_book);
    ASSERT_EQ (all.size (), 402u);
    EXPECT_EQ (all[401].origin.import, 2);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeImportTest, a_changed_voided_voucher_is_found)
{
    {
        GncSeImporter importer {m_book, 1};
        EXPECT_TRUE (importer.post_voided (
            voided ("A", 1, date (2025, 1, 1), "Dubblett"), 0));
        importer.finish (std::nullopt);
    }
    const std::string slot {"se-series:A:periods:2025:voided"};
    auto stored {qof_instance_get_path_kvp<const char*> (
        QOF_INSTANCE (m_book), {slot})};
    ASSERT_TRUE (stored);
    std::string was {*stored}, changed {was};
    auto at {changed.find ("Dubblett")};
    ASSERT_NE (at, std::string::npos);
    changed.replace (at, 8, "Utbetald");
    qof_instance_set_path_kvp<const char*> (
        QOF_INSTANCE (m_book), g_strdup (changed.c_str ()), {slot});
    auto issues {gnc_se_verify (m_book)};
    ASSERT_EQ (issues.size (), 2u); /* One that is not known, and one gone. */
    EXPECT_EQ (issues[0].type, GncSeIssueType::IMPORT_CHANGED);
    EXPECT_EQ (issues[0].series, "A");
    EXPECT_EQ (issues[0].period, "2025");
    EXPECT_EQ (issues[0].number, 1);
    EXPECT_EQ (issues[1].type, GncSeIssueType::IMPORT_CHANGED);
    EXPECT_EQ (issues[1].count, 1);

    qof_instance_slot_path_delete (QOF_INSTANCE (m_book), {slot});
    issues = gnc_se_verify (m_book);
    ASSERT_EQ (issues.size (), 1u);
    EXPECT_EQ (issues[0].count, 1);
}

TEST_F (SeImportTest, vouchers_keep_the_numbers_they_come_with)
{
    {
        GncSeImporter importer {m_book, 4};
        EXPECT_TRUE (post (importer, "A", 3, 1));
        EXPECT_TRUE (post (importer, "A", 4, 0));
        EXPECT_TRUE (post (importer, "A", 8, 2));
        EXPECT_TRUE (importer.post_voided (voided ("A", 9, date (2025, 2, 1)),
                                           3));
        importer.finish (date (2025, 1, 31));
        auto groups {importer.groups ()};
        ASSERT_EQ (groups.size (), 1u);
        EXPECT_EQ (groups[0].series, "A");
        EXPECT_EQ (groups[0].period, "2025");
        EXPECT_EQ (groups[0].count, 3);
        EXPECT_EQ (groups[0].first, 3);
        EXPECT_EQ (groups[0].last, 8);
        EXPECT_EQ (groups[0].gaps, "1-2, 5-7, 9");
    }
    EXPECT_EQ (gnc_se_book_get_known_gaps (m_book, "A", "2025"),
               (std::vector<std::pair<int64_t, int64_t>> {{1, 2}, {5, 7}, {9, 9}}));
    EXPECT_STREQ (xaccTransGetNum (m_posted[0]), "A 3");
    EXPECT_TRUE (gnc_se_trans_is_locked (m_posted[0]));
    EXPECT_TRUE (xaccTransGetReadOnly (m_posted[0]));
    EXPECT_LT (seq (m_posted[1]), seq (m_posted[0]));
    EXPECT_LT (seq (m_posted[0]), seq (m_posted[2]));
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());

    auto origin {gnc_se_trans_get_origin (m_posted[2])};
    ASSERT_TRUE (origin);
    EXPECT_EQ (origin->import, 1);
    EXPECT_EQ (origin->voucher, "A 8");
    EXPECT_EQ (origin->signature, "Åsa; 100 %");
    ASSERT_TRUE (origin->entered);
    auto entered {date (2025, 1, 12)};
    EXPECT_EQ (g_date_compare (&*origin->entered, &entered), 0);

    /* What is entered here goes on from there. */
    auto next {add (date (2025, 2, 3), 1000, "Entered here", 500, m_bank,
                    m_sales)};
    EXPECT_GT (seq (next), seq (m_posted[2]));
    EXPECT_FALSE (gnc_se_trans_get_origin (next));
    ASSERT_TRUE (lock (date (2025, 2, 28)).ok);
    EXPECT_STREQ (xaccTransGetNum (next), "A 10");
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeImportTest, what_does_not_fit_is_not_posted)
{
    GncSeImporter importer {m_book, 2};
    EXPECT_TRUE (post (importer, "A", 5, 0));
    EXPECT_FALSE (post (importer, "A", 5, 1)); /* Taken. */
    EXPECT_FALSE (post (importer, "A", 4, 1)); /* Before the last one. */
    EXPECT_FALSE (post (importer, "X", 1, 1)); /* No such series. */
    EXPECT_FALSE (post (importer, "A", 6, 1, date (2024, 12, 31)));
    EXPECT_FALSE (post (importer, "A", 6, 2)); /* More than was said. */
    EXPECT_FALSE (importer.post_voided (voided ("X", 6, date (2025, 1, 1)), 1));
    EXPECT_FALSE (importer.post_voided (voided ("A", 6, date (2026, 1, 1)), 1));
    EXPECT_FALSE (importer.post_voided (voided ("A", 5, date (2025, 1, 1)), 1));
    EXPECT_FALSE (importer.post_voided (voided ("A", 6, date (2025, 1, 1)), 2));
    auto uneven {fill (date (2025, 1, 10), "Uneven", 10000)};
    xaccSplitSetValue (xaccTransGetSplit (uneven, 0),
                       gnc_numeric_create (1, 100));
    EXPECT_FALSE (importer.post (uneven, "A", 6, 1));
    xaccTransDestroy (uneven);
    xaccTransCommitEdit (uneven);
    importer.finish (std::nullopt);
    EXPECT_FALSE (gnc_se_book_get_lock_date (m_book));
    /* Posted after the lock date, as it came. */
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());

    /* Nothing else is posted that way. */
    auto trans {add (date (2025, 1, 10), 1000, "By hand", 100, m_bank, m_sales)};
    xaccTransBeginEdit (trans);
    qof_instance_set_path_kvp<int64_t> (QOF_INSTANCE (trans), int64_t {7},
                                        {"se-number"});
    xaccTransCommitEdit (trans);
    EXPECT_FALSE (gnc_se_trans_is_locked (trans));
}

TEST_F (SeImportTest, a_number_that_goes_missing_later_is_found)
{
    {
        GncSeImporter importer {m_book, 3};
        EXPECT_TRUE (post (importer, "A", 1, 0));
        EXPECT_TRUE (post (importer, "A", 3, 1));
        EXPECT_TRUE (post (importer, "A", 4, 2));
        importer.finish (date (2025, 1, 31));
    }
    gnc_se_shutdown ();
    xaccTransClearReadOnly (m_posted[1]);
    xaccTransBeginEdit (m_posted[1]);
    xaccTransDestroy (m_posted[1]);
    xaccTransCommitEdit (m_posted[1]);
    auto issues {gnc_se_verify (m_book)};
    ASSERT_EQ (issues.size (), 1u);
    EXPECT_EQ (issues[0].type, GncSeIssueType::GAP);
    EXPECT_EQ (issues[0].number, 3);
    EXPECT_EQ (issues[0].count, 1);

    /* Saying that it was never there does not help: the next one was hashed
     * on top of it. */
    qof_instance_set_path_kvp<const char*> (
        QOF_INSTANCE (m_book), g_strdup ("2-3"),
        {"se-series:A:periods:2025:gaps"});
    EXPECT_EQ (issue_types (),
               std::vector<GncSeIssueType> {GncSeIssueType::CHANGED});
}

TEST_F (SeImportTest, many_gaps_are_kept)
{
    constexpr int COUNT {1200};
    {
        GncSeImporter importer {m_book, COUNT};
        /* An account that is held open does not add itself up, and is not
         * sorted, for every row that it gets. */
        for (auto account : {m_bank, m_sales})
            xaccAccountBeginEdit (account);
        for (int i = 0; i < COUNT; ++i)
            EXPECT_TRUE (post (importer, "A", 100000 + 2 * i, i));
        for (auto account : {m_bank, m_sales})
            xaccAccountCommitEdit (account);
        importer.finish (date (2025, 1, 31));
    }
    EXPECT_EQ (gnc_se_book_get_known_gaps (m_book, "A", "2025").size (),
               static_cast<size_t> (COUNT));
    EXPECT_NE (qof_instance_get_path_kvp<const char*> (
                   QOF_INSTANCE (m_book), {"se-series:A:periods:2025:gaps-3"}),
               std::nullopt);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_F (SeImportTest, where_a_voucher_came_from_and_its_objects_are_protected)
{
    const std::vector<GncSeObject> objects {{"1", "10", "Norr; 50 %"},
                                            {"6", "P 1", ""}};
    auto trans {fill (date (2025, 1, 10), "Imported", 10000)};
    auto split {xaccTransGetSplit (trans, 1)};
    EXPECT_TRUE (gnc_se_split_set_objects (split, objects));
    EXPECT_FALSE (gnc_se_split_set_objects (
                      split, {{"1", "1", std::string (4000, 'x')}}));
    EXPECT_TRUE (gnc_se_trans_set_origin (trans, {1, "A 1", std::nullopt, ""}));
    EXPECT_FALSE (gnc_se_trans_set_origin (trans, {0, "A 1", std::nullopt, ""}));
    {
        GncSeImporter importer {m_book, 1};
        ASSERT_TRUE (importer.post (trans, "A", 1, 0));
        importer.finish (date (2025, 1, 31));
    }
    EXPECT_EQ (gnc_se_split_get_objects (split), objects);
    EXPECT_TRUE (gnc_se_split_get_objects (xaccTransGetSplit (trans, 0)).empty ());
    EXPECT_FALSE (gnc_se_trans_set_origin (trans, {2, "B 1", std::nullopt, ""}));

    /* Not through the engine... */
    xaccTransBeginEdit (trans);
    gnc_se_split_set_objects (split, {});
    xaccTransCommitEdit (trans);
    split = xaccTransGetSplit (trans, 1);
    EXPECT_EQ (gnc_se_split_get_objects (split), objects);

    /* ...a correcting entry has them on the same lines... */
    auto result {gnc_se_correct (trans, date (2025, 2, 1), "Wrong", "IA", true)};
    ASSERT_TRUE (result.ok);
    for (auto copy : {result.correction, result.replacement})
    {
        ASSERT_NE (copy, nullptr);
        EXPECT_FALSE (gnc_se_trans_get_origin (copy));
        int with {};
        for (auto node = xaccTransGetSplitList (copy); node; node = node->next)
            if (auto one {static_cast<Split*> (node->data)};
                !gnc_se_split_get_objects (one).empty ())
            {
                ++with;
                EXPECT_EQ (gnc_se_split_get_objects (one), objects);
                EXPECT_EQ (xaccSplitGetAccount (one), xaccSplitGetAccount (split));
            }
        EXPECT_EQ (with, 1);
    }
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());

    /* ...and a change behind its back is found. */
    gnc_se_shutdown ();
    gnc_se_split_set_objects (split, {{"1", "20", ""}});
    EXPECT_EQ (issue_types (),
               std::vector<GncSeIssueType> {GncSeIssueType::CHANGED});
    gnc_se_split_set_objects (split, objects);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
    qof_instance_set_path_kvp<const char*> (QOF_INSTANCE (trans),
                                            g_strdup ("1;A 2;;"), {"se-origin"});
    EXPECT_EQ (issue_types (),
               std::vector<GncSeIssueType> {GncSeIssueType::CHANGED});
}

TEST_F (SeImportTest, dimensions_have_numbers_and_names)
{
    EXPECT_TRUE (gnc_se_book_get_dimensions (m_book).empty ());
    EXPECT_TRUE (gnc_se_book_set_dimension (m_book, {"20", "Avdelning", "1"}));
    EXPECT_TRUE (gnc_se_book_set_dimension (m_book, {"6", "Projekt", ""}));
    EXPECT_TRUE (gnc_se_book_set_dimension (m_book, {"1", "Kostnadsställe", ""}));
    EXPECT_TRUE (gnc_se_book_set_dimension (m_book, {"6", "Projekt; nya", ""}));
    for (auto wrong : {"", "0", "x", "1:2", "1000", "-1"})
        EXPECT_FALSE (gnc_se_book_set_dimension (m_book, {wrong, "x", ""})) << wrong;
    EXPECT_FALSE (gnc_se_book_set_dimension (m_book, {"7", "x", "y"}));
    auto all {gnc_se_book_get_dimensions (m_book)};
    ASSERT_EQ (all.size (), 3u);
    EXPECT_EQ (all[0].name, "Kostnadsställe");
    EXPECT_EQ (all[1].name, "Projekt; nya");
    EXPECT_EQ (all[2].parent, "1");
}

/* ------------------------------------------------------------------ */
/* Saved and read again                                               */

class SeFileTest : public SeTest, public ::testing::WithParamInterface<const char*>
{
protected:
    void SetUp () override
    {
        m_dir = g_dir_make_tmp ("gnc-se-XXXXXX", nullptr);
        ASSERT_NE (m_dir, nullptr);
        auto path {g_build_filename (m_dir, "book.gnucash", nullptr)};
        m_path = path;
        g_free (path);
        /* Let the engine put the scheme and the path together; a path
         * on Windows has a drive letter and backslashes. */
        auto url {gnc_uri_create_uri (GetParam (), nullptr, 0, nullptr, nullptr,
                                      m_path.c_str ())};
        ASSERT_NE (url, nullptr);
        m_url = url;
        g_free (url);

        /* The session owns the book. */
        m_session = qof_session_new (qof_book_new ());
        m_book = qof_session_get_book (m_session);
        fill_book ();
        gnc_se_init ();
    }

    void TearDown () override
    {
        gnc_se_shutdown ();
        if (m_session)
        {
            qof_session_end (m_session);
            qof_session_destroy (m_session);
        }
        m_book = nullptr;
        if (m_dir)
        {
            auto dir {g_dir_open (m_dir, 0, nullptr)};
            while (auto name = dir ? g_dir_read_name (dir) : nullptr)
            {
                auto file {g_build_filename (m_dir, name, nullptr)};
                g_unlink (file);
                g_free (file);
            }
            if (dir)
                g_dir_close (dir);
            g_rmdir (m_dir);
            g_free (m_dir);
        }
    }

    void save_and_reopen ()
    {
        qof_session_begin (m_session, m_url.c_str (), SESSION_NEW_STORE);
        ASSERT_EQ (qof_session_get_error (m_session), ERR_BACKEND_NO_ERR);
        ASSERT_NO_FATAL_FAILURE (reopen ());
    }

    void reopen ()
    {
        qof_session_save (m_session, nullptr);
        ASSERT_EQ (qof_session_get_error (m_session), ERR_BACKEND_NO_ERR);
        qof_session_end (m_session);
        qof_session_destroy (m_session);

        m_session = qof_session_new (qof_book_new ());
        qof_session_begin (m_session, m_url.c_str (), SESSION_NORMAL_OPEN);
        ASSERT_EQ (qof_session_get_error (m_session), ERR_BACKEND_NO_ERR);
        qof_session_load (m_session, nullptr);
        ASSERT_EQ (qof_session_get_error (m_session), ERR_BACKEND_NO_ERR);
        m_book = qof_session_get_book (m_session);
    }

    QofSession* m_session {};
    char* m_dir {};
    std::string m_path;
    std::string m_url;
};

TEST_P (SeFileTest, a_locked_book_survives_save_and_load)
{
    add_january ();
    xaccTransSetNum (m_first, "F-123");
    auto february {add (date (2025, 2, 3), 4000, "Preliminary", 5000, m_bank,
                        m_sales)};
    ASSERT_TRUE (gnc_se_book_set_fiscal_year_start (m_book, 7, 1));
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    auto corrected {gnc_se_correct (m_second, date (2025, 2, 10), "IA",
                                    "Wrong amount", true)};
    ASSERT_TRUE (corrected.ok) << corrected.error;
    auto first_guid {*xaccTransGetGUID (m_first)};
    auto second_guid {*xaccTransGetGUID (m_second)};
    auto correction_guid {*xaccTransGetGUID (corrected.correction)};
    auto replacement_guid {*xaccTransGetGUID (corrected.replacement)};
    auto february_guid {*xaccTransGetGUID (february)};
    auto hash {slot (m_first, "hash")};
    auto history_size {gnc_se_book_get_history (m_book).size ()};
    ASSERT_GE (history_size, 4u);

    ASSERT_NO_FATAL_FAILURE (save_and_reopen ());
    EXPECT_FALSE (qof_session_load_in_progress ());

    auto first {xaccTransLookup (&first_guid, m_book)};
    ASSERT_NE (first, nullptr);
    EXPECT_EQ (gnc_se_trans_get_voucher (first), "A 1");
    EXPECT_EQ (gnc_se_trans_get_period (first), "2024");
    EXPECT_EQ (gnc_se_trans_get_former_num (first), "F-123");
    EXPECT_EQ (slot (first, "hash"), hash);
    EXPECT_NE (xaccTransGetReadOnly (first), nullptr);

    EXPECT_EQ (gnc_se_book_get_history (m_book).size (), history_size);
    EXPECT_EQ (gnc_se_book_get_history (m_book).back ().type, "correction");
    EXPECT_EQ (gnc_se_book_get_history (m_book).back ().signature, "IA");
    gnc_se_history_sync (m_book); /* The same program, the same accounts. */
    EXPECT_EQ (gnc_se_book_get_history (m_book).size (), history_size);

    auto years {gnc_se_book_get_fiscal_years (m_book)};
    ASSERT_EQ (years.size (), 1u);
    EXPECT_EQ (years[0].key, "2024");
    auto first_day {date (2024, 7, 1)};
    auto last_day {date (2025, 6, 30)};
    EXPECT_EQ (g_date_compare (&years[0].start, &first_day), 0);
    EXPECT_EQ (g_date_compare (&years[0].end, &last_day), 0);

    EXPECT_TRUE (gnc_se_book_is_se (m_book));
    EXPECT_TRUE (gnc_se_date_is_locked (m_book, date (2025, 1, 31)));
    EXPECT_FALSE (gnc_se_date_is_locked (m_book, date (2025, 2, 1)));
    EXPECT_EQ (gnc_se_book_get_fiscal_year_start (m_book),
               std::make_pair (7, 1));
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());

    /* The guard is in force for the book that was read. */
    xaccTransSetDescription (first, "Changed");
    EXPECT_EQ (description (first), "Entered first");

    /* And the numbering goes on. */
    auto preliminary {xaccTransLookup (&february_guid, m_book)};
    ASSERT_NE (preliminary, nullptr);
    EXPECT_FALSE (gnc_se_trans_is_locked (preliminary));
    /* So does the order of entry: what is saved now comes after
     * everything that was read. */
    auto root {gnc_book_get_root_account (m_book)};
    m_sek = gnc_commodity_table_lookup (
        gnc_commodity_table_get_table (m_book), GNC_COMMODITY_NS_CURRENCY, "SEK");
    auto newest {add (date (2025, 2, 20), 1, "After the load", 100,
                      gnc_account_lookup_by_code (root, "1930"),
                      gnc_account_lookup_by_code (root, "3001"))};
    EXPECT_GT (seq (preliminary), 0);
    EXPECT_GT (seq (newest), seq (preliminary));
    EXPECT_GT (seq (newest), seq (first));
    /* The correcting entry and its links came back as well. */
    auto second {xaccTransLookup (&second_guid, m_book)};
    auto correction {xaccTransLookup (&correction_guid, m_book)};
    auto replacement {xaccTransLookup (&replacement_guid, m_book)};
    ASSERT_NE (second, nullptr);
    ASSERT_NE (correction, nullptr);
    ASSERT_NE (replacement, nullptr);
    EXPECT_EQ (gnc_se_trans_get_correction (second), correction);
    EXPECT_EQ (gnc_se_trans_get_corrected (correction), second);
    EXPECT_EQ (gnc_se_trans_get_replaced (replacement), second);
    EXPECT_EQ (gnc_se_trans_get_signature (correction), "IA");
    EXPECT_EQ (gnc_se_trans_get_reason (correction), "Wrong amount");

    ASSERT_TRUE (lock (date (2025, 2, 28)).ok);
    EXPECT_TRUE (gnc_se_trans_is_locked (preliminary));
    EXPECT_TRUE (gnc_se_trans_is_locked (correction));
    EXPECT_NE (std::string {xaccTransGetNotes (second)}.find (
                   gnc_se_trans_get_voucher (correction)), std::string::npos);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());

    /* Posted, the correcting entry holds through another save and load. */
    ASSERT_NO_FATAL_FAILURE (reopen ());
    correction = xaccTransLookup (&correction_guid, m_book);
    ASSERT_NE (correction, nullptr);
    EXPECT_EQ (gnc_se_trans_get_signature (correction), "IA");
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

/* Design 06: with a backend that stores every slot as a row, the
 * processing history is kept in tables of its own, and only the
 * position in the chain stays in the book. */
TEST_P (SeFileTest, the_history_is_stored_where_the_backend_keeps_it)
{
    bool sql {std::string {GetParam ()} != "xml"};
    add_january ();
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    xaccAccountBeginEdit (m_costs);
    xaccAccountSetName (m_costs, "Hyra");
    xaccAccountCommitEdit (m_costs);
    auto before {gnc_se_book_get_history (m_book)};
    ASSERT_GE (before.size (), 3u);
    EXPECT_EQ (before.back ().type, "account");

    ASSERT_NO_FATAL_FAILURE (save_and_reopen ());

    EXPECT_EQ (gnc_se_book_get_history_store (m_book) != nullptr, sql);
    size_t in_slots = 0;
    for (const auto& key : qof_instance_get_slots (QOF_INSTANCE (m_book))->get_keys ())
        if (key.starts_with ("se-history:events:") ||
            key.starts_with ("se-history:account:"))
            ++in_slots;
    if (sql)
        EXPECT_EQ (in_slots, 0u);
    else
        EXPECT_GT (in_slots, 0u);

    auto after {gnc_se_book_get_history (m_book)};
    ASSERT_EQ (after.size (), before.size ());
    for (size_t i = 0; i < before.size (); ++i)
    {
        EXPECT_EQ (after[i].number, before[i].number);
        EXPECT_EQ (after[i].time, before[i].time);
        EXPECT_EQ (after[i].type, before[i].type);
        EXPECT_EQ (after[i].signature, before[i].signature);
        EXPECT_EQ (after[i].text, before[i].text);
    }
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
    gnc_se_history_sync (m_book); /* Nothing has changed since. */
    EXPECT_EQ (gnc_se_book_get_history (m_book).size (), before.size ());

    /* What happens from here on is stored as it happens. */
    auto bank {gnc_account_lookup_by_code (gnc_book_get_root_account (m_book),
                                           "1930")};
    ASSERT_NE (bank, nullptr);
    xaccAccountBeginEdit (bank);
    xaccAccountSetName (bank, "Bankkonto");
    xaccAccountCommitEdit (bank);
    ASSERT_EQ (gnc_se_book_get_history (m_book).size (), before.size () + 1);

    ASSERT_NO_FATAL_FAILURE (reopen ());
    auto again {gnc_se_book_get_history (m_book)};
    ASSERT_EQ (again.size (), before.size () + 1);
    EXPECT_EQ (again.back ().type, "account");
    EXPECT_NE (again.back ().text.find ("Bankkonto"), std::string::npos);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_P (SeFileTest, the_history_can_be_put_back_into_the_book)
{
    add_january ();
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    ASSERT_NO_FATAL_FAILURE (save_and_reopen ());
    auto before {gnc_se_book_get_history (m_book)};
    ASSERT_FALSE (before.empty ());

    gnc_se_history_to_book (m_book);

    EXPECT_EQ (gnc_se_book_get_history_store (m_book), nullptr);
    auto after {gnc_se_book_get_history (m_book)};
    ASSERT_EQ (after.size (), before.size ());
    EXPECT_EQ (after.back ().text, before.back ().text);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

/* A history that has lost an entry does not match the position that
 * the book holds. */
TEST_P (SeFileTest, a_history_cut_short_is_found)
{
    add_january ();
    ASSERT_TRUE (lock (date (2025, 1, 31)).ok);
    ASSERT_NO_FATAL_FAILURE (save_and_reopen ());
    ASSERT_TRUE (gnc_se_verify (m_book).empty ());

    /* As if the last entry had been removed from where it is stored:
     * the book expects one more than there is. */
    auto next {qof_instance_get_path_kvp<int64_t> (QOF_INSTANCE (m_book),
                                                   {"se-history:next"})};
    ASSERT_TRUE (next.has_value ());
    qof_instance_set_path_kvp<int64_t> (QOF_INSTANCE (m_book), *next + 1,
                                        {"se-history:next"});
    auto types {issue_types ()};
    EXPECT_NE (std::find (types.begin (), types.end (),
                          GncSeIssueType::HISTORY_CHANGED), types.end ());
}

/* Between begin and rollback nothing reaches the storage. */
TEST_P (SeFileTest, a_command_is_stored_as_a_whole_or_not_at_all)
{
    bool sql {std::string {GetParam ()} != "xml"};
    add_january ();
    ASSERT_NO_FATAL_FAILURE (save_and_reopen ());
    auto count {[this] {
        return qof_collection_count (
            qof_book_get_collection (m_book, GNC_ID_TRANS));
    }};
    ASSERT_EQ (count (), 3u);
    m_sek = gnc_commodity_table_lookup (
        gnc_commodity_table_get_table (m_book), GNC_COMMODITY_NS_CURRENCY, "SEK");
    auto root {gnc_book_get_root_account (m_book)};
    m_bank = gnc_account_lookup_by_code (root, "1930");
    m_sales = gnc_account_lookup_by_code (root, "3001");
    ASSERT_NE (m_bank, nullptr);
    ASSERT_NE (m_sales, nullptr);

    ASSERT_TRUE (gnc_se_command_begin (m_book));
    add (date (2025, 2, 3), 4000, "Kept", 40000, m_bank, m_sales);
    add (date (2025, 2, 4), 5000, "Kept too", 50000, m_bank, m_sales);
    ASSERT_TRUE (gnc_se_command_commit (m_book));

    ASSERT_TRUE (gnc_se_command_begin (m_book));
    add (date (2025, 2, 5), 6000, "Undone", 60000, m_bank, m_sales);
    ASSERT_TRUE (gnc_se_command_rollback (m_book));

    /* What is in memory is no longer what is stored: read it again,
     * without saving first. */
    qof_session_end (m_session);
    qof_session_destroy (m_session);
    m_session = qof_session_new (qof_book_new ());
    qof_session_begin (m_session, m_url.c_str (), SESSION_NORMAL_OPEN);
    ASSERT_EQ (qof_session_get_error (m_session), ERR_BACKEND_NO_ERR);
    qof_session_load (m_session, nullptr);
    ASSERT_EQ (qof_session_get_error (m_session), ERR_BACKEND_NO_ERR);
    m_book = qof_session_get_book (m_session);

    /* XML stores nothing until the whole file is saved. */
    EXPECT_EQ (count (), sql ? 5u : 3u);
}

/* Design 12: in tables of their own where the backend has them, and in
 * the book where not. */
TEST_P (SeFileTest, documents_survive_save_and_load)
{
    add_january ();
    gnc_se_set_actor ("åsa");
    auto a {gnc_se_document_add (m_book, receipt ("Kvitto 'ö' \"1\"; 12:3.pdf", 'a'))};
    ASSERT_TRUE (a);
    ASSERT_EQ (gnc_se_document_change (m_book, a->id, a->name, "Rad 1\nRad 2"),
               GncSeDocumentFault::NONE);
    ASSERT_EQ (gnc_se_document_link (a->id, m_first), GncSeDocumentFault::NONE);
    ASSERT_EQ (lock (date (2025, 1, 31)).locked, 3);
    auto first {*xaccTransGetGUID (m_first)};
    ASSERT_NO_FATAL_FAILURE (save_and_reopen ());

    auto trans {xaccTransLookup (&first, m_book)};
    ASSERT_NE (trans, nullptr);
    auto read {gnc_se_book_get_documents (m_book).document (a->id)};
    ASSERT_NE (read, nullptr);
    EXPECT_EQ (read->name, a->name);
    EXPECT_EQ (read->note, "Rad 1\nRad 2");
    EXPECT_EQ (read->number, 1);
    EXPECT_EQ (read->size, 1234);
    EXPECT_EQ (read->kind, "application/pdf");
    EXPECT_EQ (read->sha256, a->sha256);
    EXPECT_EQ (read->added, a->added);
    EXPECT_EQ (read->added_by, "åsa");
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());

    /* What is changed in the book as it was opened is stored too. */
    ASSERT_EQ (gnc_se_document_strike (a->id, trans, "Fel kvitto"),
               GncSeDocumentFault::NONE);
    auto b {gnc_se_document_add (m_book, receipt ("b.pdf", 'b'))};
    auto c {gnc_se_document_add (m_book, receipt ("c.pdf", 'c'))};
    ASSERT_TRUE (b && c);
    ASSERT_EQ (gnc_se_document_remove (m_book, b->id), GncSeDocumentFault::NONE);
    ASSERT_NO_FATAL_FAILURE (reopen ());
    const auto& store {gnc_se_book_get_documents (m_book)};
    EXPECT_EQ (store.documents ().size (), 2u);
    ASSERT_EQ (store.links ().size (), 1u);
    auto link {store.links ().begin ()->second};
    EXPECT_NE (link.struck, 0);
    EXPECT_EQ (link.struck_by, "åsa");
    EXPECT_EQ (link.reason, "Fel kvitto");
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());

    /* The slots hold them only where there are no tables. */
    bool in_slots {qof_instance_has_path_slot (
        QOF_INSTANCE (m_book), {"se-document:" + a->id})};
    EXPECT_EQ (in_slots, std::string {GetParam ()} == "xml");
    /* And they can be put back there, to be saved as another kind. */
    gnc_se_documents_to_book (m_book);
    EXPECT_TRUE (qof_instance_has_path_slot (QOF_INSTANCE (m_book),
                                             {"se-document:" + a->id}));
    EXPECT_EQ (gnc_se_book_get_documents (m_book).documents ().size (), 2u);
    gnc_se_set_actor ("");
}

TEST_P (SeFileTest, records_survive_save_and_load)
{
    add_january ();
    gnc_se_set_actor ("åsa");
    const std::string body {"{\"text\":\"Kund 'ö' 100 % \\n %s; 12:3\"}"};
    auto customer {gnc_se_record_add (m_book, {"", "customer", 1, "", "", body},
                                      "Added.")};
    const std::string large (40000, 'x');
    auto invoice {gnc_se_record_seal (
        m_book, {"", "invoice", 1, customer, "", large}, m_first, "Issued.")};
    ASSERT_FALSE (invoice.empty ());
    auto made {*gnc_se_book_get_records (m_book).record (invoice)};
    ASSERT_NO_FATAL_FAILURE (save_and_reopen ());

    auto read {gnc_se_book_get_records (m_book).record (invoice)};
    ASSERT_NE (read, nullptr);
    EXPECT_EQ (read->kind, "invoice");
    EXPECT_EQ (read->number, 1);
    EXPECT_EQ (read->owner, customer);
    EXPECT_EQ (read->trans, made.trans);
    EXPECT_EQ (read->body, large);
    EXPECT_TRUE (read->sealed);
    EXPECT_EQ (read->made, made.made);
    EXPECT_EQ (read->made_by, "åsa");
    ASSERT_NE (gnc_se_book_get_records (m_book).record (customer), nullptr);
    EXPECT_EQ (gnc_se_book_get_records (m_book).record (customer)->body, body);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());

    /* What is changed in the book as it was opened is stored too. */
    ASSERT_TRUE (gnc_se_record_change (m_book, customer, "", "new"));
    auto draft {gnc_se_record_add (m_book, {"", "invoice", 0, customer, "", "a"})};
    auto gone {gnc_se_record_add (m_book, {"", "invoice", 0, customer, "", "a"})};
    ASSERT_TRUE (gnc_se_record_remove (m_book, gone));
    ASSERT_EQ (gnc_se_record_seal (m_book, {draft, "invoice", 2, customer, "", "b"},
                                   nullptr, "Issued."), draft);
    ASSERT_NO_FATAL_FAILURE (reopen ());
    const auto& store {gnc_se_book_get_records (m_book)};
    EXPECT_EQ (store.records ().size (), 3u);
    ASSERT_NE (store.record (draft), nullptr);
    EXPECT_EQ (store.record (draft)->body, "b");
    EXPECT_TRUE (store.record (draft)->sealed);
    EXPECT_EQ (store.record (customer)->body, "new");
    EXPECT_EQ (gnc_se_record_next_number (m_book, "invoice"), 3);
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());

    bool in_slots {qof_instance_has_path_slot (
        QOF_INSTANCE (m_book), {"se-record-body:" + draft})};
    EXPECT_EQ (in_slots, std::string {GetParam ()} == "xml");
    gnc_se_records_to_book (m_book);
    EXPECT_TRUE (qof_instance_has_path_slot (QOF_INSTANCE (m_book),
                                             {"se-record-body:" + draft}));
    EXPECT_EQ (gnc_se_book_get_records (m_book).records ().size (), 3u);
    gnc_se_set_actor ("");
}

/* A template is one slot of the book: as long as a slot gets, with
 * spaces and letters outside ASCII, and gone when it is removed. */
TEST_P (SeFileTest, templates_survive_save_and_load)
{
    add_january ();
    std::string body {"1;Hyra  januari, två blanksteg;A;"};
    const std::string line {
        "0123456789abcdef0123456789abcdef|D|p|12.5|Lokal åäö;"};
    while (body.size () + line.size () + 11 <= GNC_SE_TEMPLATE_MOST_BYTES)
        body += line;
    auto large {gnc_se_book_set_template (m_book, "", "Hyra och el", body)};
    ASSERT_EQ (large.size (), 32u);
    auto small {gnc_se_book_set_template (m_book, "", "12:34", "1;;;")};
    ASSERT_EQ (small.size (), 32u);
    ASSERT_NO_FATAL_FAILURE (save_and_reopen ());

    auto all {gnc_se_book_get_templates (m_book)};
    ASSERT_EQ (all.size (), 2u);
    auto read {gnc_se_book_get_template (m_book, large)};
    ASSERT_TRUE (read);
    EXPECT_EQ (read->name, "Hyra och el");
    EXPECT_EQ (read->body, body);
    /* A name with a colon in it is told from the length before it. */
    read = gnc_se_book_get_template (m_book, small);
    ASSERT_TRUE (read);
    EXPECT_EQ (read->name, "12:34");
    EXPECT_EQ (read->body, "1;;;");

    ASSERT_TRUE (gnc_se_book_remove_template (m_book, large));
    ASSERT_EQ (gnc_se_book_set_template (m_book, small, "12:34", "1;x;;"), small);
    ASSERT_NO_FATAL_FAILURE (reopen ());
    all = gnc_se_book_get_templates (m_book);
    ASSERT_EQ (all.size (), 1u);
    EXPECT_EQ (all[0].id, small);
    EXPECT_EQ (all[0].body, "1;x;;");
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
}

TEST_P (SeFileTest, vat_returns_are_kept_and_held_against_the_history)
{
    add_january ();
    const std::string one (64, 'a'), two (64, 'b');
    auto add {[this] (const std::string& period, const std::string& sha256,
                      const std::string& body)
              {
                  return gnc_se_book_add_vat_return (m_book, period, sha256, body,
                                                     "The return for " + period);
              }};
    EXPECT_EQ (add ("2025", one, "x"), 0);
    EXPECT_EQ (add ("202513", one, "x"), 0);
    EXPECT_EQ (add ("202501", "a", "x"), 0);
    EXPECT_EQ (add ("202501", std::string (64, 'A'), "x"), 0);
    EXPECT_EQ (add ("202501", one, "x\ny"), 0);
    EXPECT_EQ (add ("202501", one, std::string (4000, 'x')), 0);
    EXPECT_TRUE (gnc_se_book_get_vat_returns (m_book).empty ());

    /* Also one that is as large as they may be: a row in SQL. */
    const std::string large (GNC_SE_VAT_RETURN_MOST_BYTES, 'x');
    EXPECT_EQ (add ("202502", one, "1;Åsa:"), 1);
    EXPECT_EQ (add ("202501", one, "first"), 1);
    EXPECT_EQ (add ("202501", two, large), 2);
    for (int i = 0; i < 9; ++i)
        EXPECT_EQ (add ("202501", two, "again"), i + 3);
    ASSERT_NO_FATAL_FAILURE (save_and_reopen ());

    auto all {gnc_se_book_get_vat_returns (m_book)};
    ASSERT_EQ (all.size (), 12u);
    EXPECT_EQ (all[0].period, "202501");
    EXPECT_EQ (all[0].number, 1);
    EXPECT_EQ (all[0].body, "first");
    EXPECT_EQ (all[1].sha256, two);
    EXPECT_EQ (all[1].body, large);
    EXPECT_EQ (all[10].number, 11); /* By number, not as text. */
    EXPECT_EQ (all[11].period, "202502");
    EXPECT_EQ (all[11].body, "1;Åsa:");
    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
    auto last {gnc_se_book_get_history (m_book).back ()};
    EXPECT_EQ (last.type, "vat");
    EXPECT_EQ (last.text, "The return for 202501 " + two);

    /* One that is changed, and one that is gone. */
    qof_instance_set_path_kvp<const char*> (
        QOF_INSTANCE (m_book), g_strdup ((two + ":first").c_str ()),
        {"se-vat-return:202501-1"});
    auto issues {gnc_se_verify (m_book)};
    ASSERT_EQ (issues.size (), 2u);
    EXPECT_EQ (issues[0].type, GncSeIssueType::VAT_RETURN_CHANGED);
    EXPECT_EQ (issues[0].period, "202501");
    EXPECT_EQ (issues[1].type, GncSeIssueType::VAT_RETURN_CHANGED);
    EXPECT_EQ (issues[1].count, 1);
    qof_instance_slot_path_delete (QOF_INSTANCE (m_book),
                                   {"se-vat-return:202501-1"});
    issues = gnc_se_verify (m_book);
    ASSERT_EQ (issues.size (), 1u);
    EXPECT_EQ (issues[0].count, 1);
}

TEST_P (SeFileTest, imports_survive_save_and_load)
{
    const std::string one (64, 'a'), two (64, 'b');
    ASSERT_TRUE (gnc_se_book_define_fiscal_year (
        m_book, date (2025, 1, 1), date (2025, 12, 31)).ok);
    ASSERT_TRUE (gnc_se_book_add_series (m_book, "A", "",
                                         GncSePeriodType::FISCAL_YEAR));
    EXPECT_EQ (gnc_se_book_add_import (m_book, "a", "x"), 0);
    EXPECT_EQ (gnc_se_book_add_import (m_book, one, "x\ny"), 0);
    EXPECT_EQ (gnc_se_book_add_import (m_book, one, std::string (4000, 'x')), 0);
    const std::string large (GNC_SE_IMPORT_MOST_BYTES, 'x');
    for (int i = 1; i <= 11; ++i)
    {
        gnc_se_history_hold (m_book);
        EXPECT_EQ (gnc_se_book_add_import (m_book, i == 1 ? one : two,
                                           i == 2 ? large : "books;Åsa"), i);
        gnc_se_history_release_import (m_book, i == 1 ? one : two,
                                       "Books were read from x.se.");
    }
    gnc_se_book_set_dimension (m_book, {"1", "Kostnadsställe", ""});
    const std::vector<GncSeObject> objects {{"1", "10", "Norr; 50 %"}};
    {
        GncSeImporter importer {m_book, 3};
        for (int i = 0; i < 2; ++i)
        {
            auto trans {fill_imported (m_book, m_sek, date (2025, 1, 10 + i),
                                       "Imported", 10000, m_bank, m_sales)};
            EXPECT_TRUE (gnc_se_split_set_objects (xaccTransGetSplit (trans, i),
                                                   objects));
            EXPECT_TRUE (gnc_se_trans_set_origin (
                trans, {1, "A " + std::to_string (3 + 2 * i),
                        date (2025, 1, 12), "Åsa"}));
            ASSERT_TRUE (importer.post (trans, "A", 3 + 2 * i, i));
        }
        ASSERT_TRUE (importer.post_voided (
            voided ("A", 7, date (2025, 1, 10), "Dubblett; fel"), 2));
        importer.finish (date (2025, 1, 10));
    }
    ASSERT_NO_FATAL_FAILURE (save_and_reopen ());

    EXPECT_TRUE (gnc_se_verify (m_book).empty ());
    auto all {gnc_se_book_get_imports (m_book)};
    ASSERT_EQ (all.size (), 11u);
    EXPECT_EQ (all[0].sha256, one);
    EXPECT_EQ (all[0].body, "books;Åsa");
    EXPECT_EQ (all[1].body, large);
    EXPECT_EQ (all[10].number, 11);
    EXPECT_EQ (gnc_se_book_get_dimensions (m_book).size (), 1u);
    EXPECT_EQ (gnc_se_book_get_known_gaps (m_book, "A", "2025").size (), 3u);
    auto kept {gnc_se_book_get_voided (m_book)};
    ASSERT_EQ (kept.size (), 1u);
    EXPECT_EQ (kept[0].number, 7);
    EXPECT_EQ (kept[0].text, "Dubblett; fel");
    int with {};
    xaccAccountTreeForEachTransaction (
        gnc_book_get_root_account (m_book),
        [] (Transaction* trans, void* data) -> int
        {
            auto origin {gnc_se_trans_get_origin (trans)};
            EXPECT_TRUE (origin && origin->signature == "Åsa");
            for (auto node = xaccTransGetSplitList (trans); node; node = node->next)
                *static_cast<int*> (data) += static_cast<int> (
                    gnc_se_split_get_objects (
                        static_cast<Split*> (node->data)).size ());
            return 0;
        }, &with);
    EXPECT_EQ (with, 2);

    /* One that is gone. */
    qof_instance_slot_path_delete (QOF_INSTANCE (m_book), {"se-import:1"});
    auto issues {gnc_se_verify (m_book)};
    ASSERT_EQ (issues.size (), 1u);
    EXPECT_EQ (issues[0].type, GncSeIssueType::IMPORT_CHANGED);
    EXPECT_EQ (issues[0].count, 1);
}

INSTANTIATE_TEST_SUITE_P (Backends, SeFileTest,
                          ::testing::Values ("xml", "sqlite3"));
