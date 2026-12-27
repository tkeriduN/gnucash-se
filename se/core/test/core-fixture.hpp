// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file core-fixture.hpp
 *  @brief A company to test the command layer with, in each kind of storage.
 *  For the files of a test program.
 */

#ifndef GCSE_CORE_FIXTURE_HPP
#define GCSE_CORE_FIXTURE_HPP

#include <glib.h>
#include <glib/gstdio.h>

#include <gcse-core.hpp>

/* The engine, for the tests that change the books behind the back of the
 * command layer or look at what it has told the engine. */
#include <gnc-se.hpp>

#include <Account.h>
#include <Transaction.h>
#include <gnc-session.h>
#include <guid.h>
#include <qofinstance-p.h>
#include <qofsession.h>

#include <gtest/gtest.h>

#include <unistd.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

using namespace gcse;

/* The whole program runs as a book host does: in the company's language
 * and time zone. Where the system lacks Swedish (the workflows inherited
 * from GnuCash install English and French only) it runs in English,
 * unless GCSE_REQUIRE_SV says that Swedish must be there.
 * GCSE_TEST_LANGUAGE=en runs it in English where Swedish is at hand, so
 * that both ways can be tried on one machine.
 *
 * One language for the whole program, whichever of its files asks. */
inline std::string test_language {"sv"};

class ProcessEnvironment : public ::testing::Environment
{
public:
    void SetUp () override
    {
        /* Every answer that the registers give is worked out from the
         * books as well, and the process ends if the two differ: every
         * test here is thereby a test of the registers. */
        g_setenv ("GCSE_CHECK_REGISTERS", "1", FALSE);
        EXPECT_EQ (init_process ({"tlh", "Europe/Stockholm"}).error ().code,
                   "process.language-unknown");
        EXPECT_EQ (init_process ({"sv", "Mars/Olympus_Mons"}).error ().code,
                   "process.timezone-unknown");
        EXPECT_EQ (init_process ({"sv", "../etc/passwd"}).error ().code,
                   "process.timezone-unknown");
        bool english {g_strcmp0 (g_getenv ("GCSE_TEST_LANGUAGE"), "en") == 0};
        auto swedish {english ? init_process ({"en", "Europe/Stockholm"})
                              : init_process ({"sv", "Europe/Stockholm"})};
        if (english || (!swedish && !g_getenv ("GCSE_REQUIRE_SV")))
        {
            test_language = "en";
            ASSERT_TRUE (init_process ({"en", "Europe/Stockholm"}));
        }
        else
            ASSERT_TRUE (swedish.has_value ()) << swedish.error ().message;
    }
};

static const auto process_environment [[maybe_unused]] {
    ::testing::AddGlobalTestEnvironment (new ProcessEnvironment)};

class CoreTest : public ::testing::TestWithParam<const char*>
{
protected:
    void SetUp () override
    {
        m_dir = g_dir_make_tmp ("gcse-core-XXXXXX", nullptr);
        ASSERT_NE (m_dir, nullptr);
        m_uri = std::string {GetParam ()} + "://" + m_dir + "/book.gnucash";
        if (std::string {GetParam ()} == "postgres")
        {
            /* A new, empty database for each test, in the server that
             * util/se/pg-env has started. */
            m_database = "gcse_" + std::to_string (g_get_monotonic_time ());
            ASSERT_TRUE (psql ("CREATE DATABASE " + m_database + " OWNER gnc"));
            m_uri = std::string {g_getenv ("GCSE_PG_URL")} + "/" + m_database;
        }
        auto created {Company::create (m_uri, new_company ())};
        ASSERT_TRUE (created.has_value ()) << created.error ().code;
        m_company = std::move (*created);
        m_company->set_actor ("anna");
        if (!with_accounts ())
            return;
        add_account ("1930", "Företagskonto", "bank");
        add_account ("1940", "Eurokonto", "bank", "EUR");
        add_account ("2099", "Årets resultat", "equity");
        add_account ("3001", "Försäljning", "income");
        add_account ("5010", "Lokalhyra", "expense");
        add_account ("8999", "Årets resultat", "expense");
    }

    /* What the company of a test is created as, and whether it gets the
     * few accounts that most tests use. */
    virtual NewCompany new_company () const
    {
        return {"Testbolaget AB", "556000-0000", "SEK", 1, 1, test_language};
    }
    virtual bool with_accounts () const { return true; }

    void TearDown () override
    {
        m_company.reset ();
        for (const auto& extra : m_more_databases)
            psql ("DROP DATABASE IF EXISTS " + extra + " WITH (FORCE)");
        if (!m_database.empty ())
        {
            /* Closing the company closes its connections; the server
             * waits some seconds for them before it refuses to drop the
             * database. A connection that stays is a leak. */
            bool dropped {psql ("DROP DATABASE IF EXISTS " + m_database, true)};
            if (!dropped)
            {
                ADD_FAILURE () << "the company left a connection open";
                psql ("DROP DATABASE IF EXISTS " + m_database + " WITH (FORCE)");
            }
        }
        if (!m_dir)
            return;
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

    static bool psql (const std::string& statement, bool quiet = false)
    {
        const char* argv[] {"psql", "-q", "-h", "127.0.0.1", "-U", "postgres",
                            "-c", statement.c_str (), nullptr};
        int status = 1;
        auto flags {static_cast<GSpawnFlags> (
            G_SPAWN_SEARCH_PATH | (quiet ? G_SPAWN_STDERR_TO_DEV_NULL : 0))};
        return g_spawn_sync (nullptr, const_cast<char**> (argv), nullptr, flags,
                             nullptr, nullptr, nullptr, nullptr, &status,
                             nullptr) &&
            g_spawn_check_wait_status (status, nullptr);
    }

    void add_account (const std::string& number, const std::string& name,
                      const std::string& type, const std::string& currency = "")
    {
        auto made {m_company->create_account (
            {number, name, type, currency, "", "", false})};
        ASSERT_TRUE (made.has_value ()) << made.error ().code;
        m_accounts[number] = made->id;
    }

    /* A voucher of @a amount from the account @a credit to @a debit. */
    Result<Voucher> enter (const std::string& date, const std::string& text,
                           const std::string& amount, const std::string& debit,
                           const std::string& credit)
    {
        return m_company->create_voucher (
            {date, text, "",
             {{m_accounts[debit], amount, "", "", "", ""},
              {m_accounts[credit], "-" + amount, "", "", "", ""}}});
    }

    /* Lock through @a date with the plan as it is now. */
    Result<LockOutcome> lock (const std::string& date)
    {
        auto plan {m_company->plan_lock (date)};
        if (!plan)
            return std::unexpected (plan.error ());
        return m_company->lock_through (date, plan->etag);
    }

    /* Storage for one more company: closed companies only, since a
     * process has one company open at a time. */
    std::string another_store (const std::string& name)
    {
        if (std::string {GetParam ()} != "postgres")
            return std::string {GetParam ()} + "://" + m_dir + "/" + name +
                ".gnucash";
        auto database {"gcse_" + name + "_" +
                       std::to_string (g_get_monotonic_time ())};
        /* A name that needs no quoting. */
        std::replace (database.begin (), database.end (), '-', '_');
        EXPECT_TRUE (psql ("CREATE DATABASE " + database + " OWNER gnc"));
        m_more_databases.push_back (database);
        return std::string {g_getenv ("GCSE_PG_URL")} + "/" + database;
    }

    void reopen ()
    {
        m_company.reset ();
        auto opened {Company::open (m_uri)};
        ASSERT_TRUE (opened.has_value ()) << opened.error ().code;
        m_company = std::move (*opened);
        m_company->set_actor ("anna");
    }

    template <typename T> static std::string code (const Result<T>& result)
    {
        return result ? "" : result.error ().code;
    }

    char* m_dir {};
    std::string m_database; /* Only with PostgreSQL. */
    std::vector<std::string> m_more_databases;
    std::string m_uri;
    std::unique_ptr<Company> m_company;
    std::map<std::string, std::string> m_accounts;
};

/* With a directory for the files of documents. */
class DocumentTest : public CoreTest
{
protected:
    void SetUp () override
    {
        ASSERT_NO_FATAL_FAILURE (CoreTest::SetUp ());
        auto made {g_dir_make_tmp ("gcse-docs-XXXXXX", nullptr)};
        ASSERT_NE (made, nullptr);
        m_parent = made;
        g_free (made);
        ASSERT_NO_FATAL_FAILURE (open_with_documents ());
    }
    void TearDown () override
    {
        CoreTest::TearDown ();
        if (!m_parent.empty ())
        {
            EXPECT_EQ (std::system (("rm -rf '" + m_parent + "'").c_str ()), 0);
        }
    }
    void open_with_documents ()
    {
        /* The engine names the copy that it makes of an XML file after
         * the second, and does not save twice in one. */
        if (std::string {GetParam ()} == "xml")
            g_usleep (1100000);
        m_company.reset ();
        OpenOptions options;
        options.documents = m_parent + "/documents";
        auto opened {Company::open (m_uri, options)};
        ASSERT_TRUE (opened.has_value ()) << opened.error ().code;
        m_company = std::move (*opened);
        m_company->set_actor ("anna");
    }
    Result<Document> add (const std::string& name, const std::string& bytes,
                          const std::string& note = "",
                          const std::string& voucher = "")
    {
        auto stored {m_company->document_files ()->store (bytes)};
        EXPECT_TRUE (stored.has_value ());
        return m_company->add_document ({name, note, *stored, voucher});
    }
    std::vector<std::string> names (const DocumentQuery& query)
    {
        std::vector<std::string> result;
        auto page {m_company->documents (query)};
        EXPECT_TRUE (page.has_value ());
        if (page)
            for (const auto& item : page->items)
                result.push_back (item.name);
        return result;
    }
    std::vector<std::string> inbox ()
    {
        DocumentQuery query;
        query.inbox = true;
        return names (query);
    }
    std::vector<std::string> found ()
    {
        std::vector<std::string> codes;
        auto issues {m_company->verify ()};
        EXPECT_TRUE (issues.has_value ());
        if (issues)
            for (const auto& issue : *issues)
                codes.push_back (issue.code + " " + issue.document);
        return codes;
    }
    std::string m_parent;
};

/* Where the tests are run: also in PostgreSQL when util/se/pg-env has
 * started it. */
static std::vector<const char*>
storages ()
{
    std::vector<const char*> result {"sqlite3", "xml"};
    if (g_getenv ("GCSE_PG_URL"))
        result.push_back ("postgres");
    return result;
}


#endif /* GCSE_CORE_FIXTURE_HPP */
