// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-gateway-store.cpp
 *  @brief The control database and the secrets: users, passwords, links
 *  to choose a password with, the last administrator, sessions and the
 *  log; and what keeps a login from being guessed.
 */

#include <gtest/gtest.h>

#include <database.hpp>
#include <logins.hpp>
#include <mail.hpp>
#include <oidc.hpp>
#include <proxy-trust.hpp>
#include <secrets.hpp>
#include <store.hpp>
#include <totp.hpp>

#include <boost/json.hpp>
#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rsa.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sqlite3.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>

using namespace gcse::gateway;

namespace
{

/* The tests of the store are run twice: on a file of SQLite, and, with
 * GCSE_STORE_ON=postgres, on a database of the PostgreSQL server that
 * GCSE_PG_URL says where is (util/se/pg-env). Without a server the second
 * run has nothing to do. */
bool
on_postgres ()
{
    auto on {std::getenv ("GCSE_STORE_ON")};
    return on && std::string {on} == "postgres";
}

std::string
postgres_server ()
{
    auto url {std::getenv ("GCSE_PG_URL")};
    return url ? url : "";
}

/* The database of this run, and a second one for the tests that copy. */
std::string
postgres_database (const char* suffix = "")
{
    return "gcse_store_test_" + std::to_string (::getpid ()) + suffix;
}

void
on_the_server (const std::string& statement)
{
    Database::postgres (postgres_server () + "/postgres")->execute (statement.c_str ());
}

/* Every table of a database, as text: one line for a row, the rows of a
 * table in order, whatever order they were stored in. */
std::string
everything_in (const std::string& where)
{
    auto db {Database::open (where, false)};
    std::string all;
    for (const char* table :
         {"meta", "organisations", "users", "organisation_members", "companies",
          "memberships", "sessions", "api_keys", "password_links", "audit_log",
          "mail_accounts", "mail_log", "recovery_codes", "sign_in_services",
          "identities", "device_requests", "registrations"})
    {
        std::vector<std::string> rows;
        Statement statement {db.get (), (std::string {"SELECT * FROM "} + table).c_str ()};
        while (statement.step ())
        {
            std::string row {table};
            for (int column = 0; column < statement.columns (); ++column)
            {
                /* The number that PostgreSQL keeps the order of the rows
                 * by is not a part of what is stored. */
                if (statement.column_name (column) == "rowid")
                    continue;
                row += "\n" + statement.column_name (column) + "=" +
                    (statement.column_is_null (column) ? std::string {"(null)"}
                                                       : statement.column_text (column));
            }
            rows.push_back (row);
        }
        std::sort (rows.begin (), rows.end ());
        for (const auto& row : rows)
            all += row + "\n";
    }
    return all;
}

class Environment : public ::testing::Environment
{
public:
    void SetUp () override
    {
        ASSERT_TRUE (start_secrets ());
        if (on_postgres () && !postgres_server ().empty ())
            for (const char* suffix : {"", "_b"})
                on_the_server ("CREATE DATABASE " + postgres_database (suffix));
    }
    void TearDown () override
    {
        if (on_postgres () && !postgres_server ().empty ())
            for (const char* suffix : {"", "_b"})
                on_the_server ("DROP DATABASE IF EXISTS " + postgres_database (suffix) +
                               " WITH (FORCE)");
    }
};
const auto* const environment {
    ::testing::AddGlobalTestEnvironment (new Environment)};

const Actor cli {"cli:test", "cli", "", ""};

/* Takes a database back to before the fourth version, as far as its
 * tables go. */
/* Takes a database back to before the ninth version, when the database of
 * a company had no role of its own. */
#define WITHOUT_COMPANY_ROLES                                                 \
    "ALTER TABLE companies DROP COLUMN storage_role;"

/* Takes a database back to before the eighth version, when an organisation
 * had no quotas and nobody registered. */
#define WITHOUT_QUOTAS                                                        \
    WITHOUT_COMPANY_ROLES                                                     \
    "DROP TABLE registrations;"                                               \
    "ALTER TABLE companies DROP COLUMN stored_at;"                            \
    "ALTER TABLE companies DROP COLUMN stored_bytes;"                         \
    "ALTER TABLE organisations DROP COLUMN quota_mail;"                       \
    "ALTER TABLE organisations DROP COLUMN quota_storage;"                    \
    "ALTER TABLE organisations DROP COLUMN quota_users;"                      \
    "ALTER TABLE organisations DROP COLUMN quota_companies;"

/* Takes a database back to before the seventh version, when a server had
 * one organisation. */
#define WITHOUT_ORGANISATIONS                                                 \
    WITHOUT_QUOTAS                                                            \
    "DROP INDEX organisations_slug;"                                          \
    "ALTER TABLE organisations DROP COLUMN slug;"                             \
    "ALTER TABLE organisations DROP COLUMN state;"                            \
    "ALTER TABLE users DROP COLUMN home_organisation;"                        \
    "ALTER TABLE users DROP COLUMN server_owner;"                             \
    "ALTER TABLE organisation_members DROP COLUMN pending;"                   \
    "ALTER TABLE organisation_members DROP COLUMN created_at;"                \
    "ALTER TABLE organisation_members DROP COLUMN created_by;"                \
    "ALTER TABLE api_keys DROP COLUMN organisation_id;"

const char* without_sign_in {
    WITHOUT_ORGANISATIONS
    "DROP TABLE device_requests;"
    "DROP TABLE identities;"
    "DROP TABLE sign_in_services;"
    "ALTER TABLE sessions DROP COLUMN service;"
    "ALTER TABLE users DROP COLUMN totp_secret;"
    "ALTER TABLE users DROP COLUMN totp_since;"
    "ALTER TABLE users DROP COLUMN totp_last_step;"
    "ALTER TABLE users DROP COLUMN totp_pending;"
    "ALTER TABLE users DROP COLUMN totp_pending_until;"
    "DROP TABLE recovery_codes;"
    "ALTER TABLE organisations DROP COLUMN two_factor_required;"
    "ALTER TABLE sessions DROP COLUMN via;"};

/* The databases of earlier versions are files that earlier gateways left:
 * there are none of them on a server. */
#define FILE_OF_SQLITE_ONLY()                                                 \
    if (on_postgres ())                                                       \
        GTEST_SKIP () << "About a file of SQLite."

class StoreTest : public ::testing::Test
{
protected:
    void SetUp () override
    {
        char directory[] {"/tmp/gcse-store-XXXXXX"};
        ASSERT_NE (::mkdtemp (directory), nullptr);
        m_directory = directory;
        m_path = m_directory + "/control.sqlite";
        if (on_postgres ())
        {
            if (postgres_server ().empty ())
                GTEST_SKIP () << "There is no PostgreSQL server (GCSE_PG_URL).";
            m_path = postgres_server () + "/" + postgres_database ();
            empty (m_path);
            empty (postgres_server () + "/" + postgres_database ("_b"));
        }
        auto made {Store::create (m_path, "Testbyrån AB", clock ())};
        ASSERT_TRUE (made) << made.error ().code << ": " << made.error ().detail;
        m_store = std::move (*made);
    }

    void TearDown () override
    {
        m_store.reset ();
        for (const char* suffix : {"", "-wal", "-shm"})
        {
            ::unlink ((m_directory + "/control.sqlite" + suffix).c_str ());
            ::unlink ((m_directory + "/copy.sqlite" + suffix).c_str ());
        }
        ::rmdir (m_directory.c_str ());
    }

    /* A database on the server as it was before anything was made in it. */
    static void empty (const std::string& where)
    {
        auto db {Database::postgres (where)};
        db->execute ("DROP SCHEMA public CASCADE");
        db->execute ("CREATE SCHEMA public");
    }

    /* The clock of the test: it stands still until it is moved. */
    Clock clock ()
    {
        return [this] { return m_now; };
    }

    void reopen ()
    {
        m_store.reset ();
        auto opened {Store::open (m_path, clock ())};
        ASSERT_TRUE (opened) << opened.error ().detail;
        m_store = std::move (*opened);
    }

    /* A user who has chosen a password, the way a person does it. */
    void active_user (const std::string& name, bool administrator = false,
                      const std::string& password = "ett långt lösenord")
    {
        ASSERT_TRUE (m_store->create_user (name, "", administrator, cli));
        auto link {m_store->create_password_link (name, cli)};
        ASSERT_TRUE (link);
        ASSERT_TRUE (m_store->use_password_link (link->token,
                                                 *hash_password (password),
                                                 {"", "link", "", ""}));
    }

    /* Everything that is in the database, as text: to look for what must
     * not be there. */
    std::string everything_stored () { return everything_in (m_path); }

    std::string m_directory;
    std::string m_path;
    std::unique_ptr<Store> m_store;
    int64_t m_now = 1796601600; /* 2026-12-07. */
};

} // namespace

/* --- The second factor ------------------------------------------------- */

TEST (Totp, base32_is_as_the_rfc_says)
{
    /* RFC 4648, section 10, without the padding. */
    const std::vector<std::pair<std::string, std::string>> examples {
        {"", ""}, {"f", "MY"}, {"fo", "MZXQ"}, {"foo", "MZXW6"}, {"foob", "MZXW6YQ"},
        {"fooba", "MZXW6YTB"}, {"foobar", "MZXW6YTBOI"}};
    for (const auto& [bytes, text] : examples)
    {
        EXPECT_EQ (base32 (bytes), text);
        EXPECT_EQ (from_base32 (text), bytes) << text;
    }
    /* As a person types it, and as some apps show it. */
    EXPECT_EQ (from_base32 ("mzxw 6ytb-oi======"), "foobar");
    for (const auto* wrong : {"MZXW1", "MZ=XW6", "M", "MZXW6YTBO", "MZXW6Y!"})
    {
        EXPECT_FALSE (from_base32 (wrong)) << wrong;
    }
    /* The letter left over has to be the padding that it is. */
    EXPECT_FALSE (from_base32 ("MZ"));
    std::string every;
    for (int byte = 0; byte < 256; ++byte)
        every += static_cast<char> (byte);
    EXPECT_EQ (from_base32 (base32 (every)), every);
}

TEST (Totp, the_codes_are_those_of_the_rfc)
{
    /* RFC 6238, appendix B, for SHA-1; the last six of its eight digits. */
    const std::string secret {"12345678901234567890"};
    const std::vector<std::pair<int64_t, std::string>> examples {
        {59, "287082"},         {1111111109, "081804"}, {1111111111, "050471"},
        {1234567890, "005924"}, {2000000000, "279037"}, {20000000000, "353130"}};
    for (const auto& [time, code] : examples)
    {
        EXPECT_EQ (totp_code (secret, totp_step_at (time)), code) << time;
        EXPECT_EQ (totp_accept (secret, code, time, 0), totp_step_at (time)) << time;
    }
}

TEST (Totp, a_code_is_taken_near_its_time_and_once)
{
    auto secret {new_totp_secret ()};
    ASSERT_EQ (secret.size (), totp_secret_bytes);
    EXPECT_NE (secret, new_totp_secret ());
    const int64_t now {1796601600};
    auto step {totp_step_at (now)};
    auto code {totp_code (secret, step)};
    ASSERT_EQ (code.size (), totp_digits);

    /* Now, and half a minute to either side, for clocks that are not right. */
    EXPECT_EQ (totp_accept (secret, code, now, 0), step);
    EXPECT_EQ (totp_accept (secret, code, now + totp_period, 0), step);
    EXPECT_EQ (totp_accept (secret, code, now - totp_period, 0), step);
    EXPECT_FALSE (totp_accept (secret, code, now + 2 * totp_period, 0));
    EXPECT_FALSE (totp_accept (secret, code, now - 2 * totp_period, 0));
    /* As it is shown in the app. */
    EXPECT_EQ (totp_accept (secret, code.substr (0, 3) + " " + code.substr (3), now, 0), step);

    /* Once: neither the same code again nor one that is older. */
    EXPECT_FALSE (totp_accept (secret, code, now, step));
    EXPECT_FALSE (totp_accept (secret, totp_code (secret, step - 1), now, step));
    EXPECT_EQ (totp_accept (secret, totp_code (secret, step + 1), now, step), step + 1);

    /* Not another secret's code, and nothing that is not six digits. */
    auto other {new_totp_secret ()};
    if (totp_code (other, step) != code && totp_code (other, step - 1) != code &&
        totp_code (other, step + 1) != code)
    {
        EXPECT_FALSE (totp_accept (other, code, now, 0));
    }
    for (const auto* wrong : {"", "12345", "1234567", "12345a", "abcdef", "12 34 5"})
    {
        EXPECT_FALSE (totp_accept (secret, wrong, now, 0)) << wrong;
        EXPECT_FALSE (looks_like_totp (wrong)) << wrong;
    }
    EXPECT_TRUE (looks_like_totp ("123 456"));
}

TEST (Totp, the_address_for_the_app_names_the_account)
{
    EXPECT_EQ (otpauth_address ("GnuCash SE", "anna", "12345678901234567890"),
               "otpauth://totp/GnuCash%20SE:anna?secret=GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ"
               "&issuer=GnuCash%20SE&algorithm=SHA1&digits=6&period=30");
    /* Nothing of a name gets to be a part of the address. */
    auto odd {otpauth_address ("A&B?c=d", "x:y/z", "s")};
    EXPECT_EQ (odd.find ("A&B"), std::string::npos);
    EXPECT_NE (odd.find ("A%26B%3Fc%3Dd:x%3Ay%2Fz?secret="), std::string::npos) << odd;
}

TEST (Totp, recovery_codes_are_many_different_and_read_as_typed)
{
    auto codes {new_recovery_codes ()};
    ASSERT_EQ (codes.size (), recovery_codes);
    std::set<std::string> different (codes.begin (), codes.end ());
    EXPECT_EQ (different.size (), codes.size ());
    for (const auto& code : codes)
    {
        ASSERT_EQ (code.size (), 14u) << code;
        EXPECT_EQ (code[4], '-');
        EXPECT_EQ (code[9], '-');
        auto plain {recovery_code_plain (code)};
        EXPECT_EQ (plain.size (), 12u);
        /* With capitals and spaces, as it may be typed from paper. */
        std::string typed {" "};
        for (char c : code)
            typed += c == '-' ? ' ' : static_cast<char> (std::toupper (static_cast<unsigned char> (c)));
        EXPECT_EQ (recovery_code_plain (typed), plain);
        EXPECT_FALSE (looks_like_totp (code));
    }
    for (const auto* wrong : {"", "abcd-efgh", "abcd-efgh-jkmn-pqrs", "abcd-efgh-jkm1", "abcd-efgh-jkml",
                              "123456"})
    {
        EXPECT_EQ (recovery_code_plain (wrong), "") << wrong;
    }
}

/* --- Secrets ---------------------------------------------------------- */

TEST (Secrets, a_password_is_stored_as_something_else_and_verified)
{
    auto stored {hash_password ("ett långt lösenord")};
    ASSERT_TRUE (stored);
    EXPECT_EQ (stored->rfind ("$argon2id$", 0), 0u) << *stored;
    EXPECT_EQ (stored->find ("lösenord"), std::string::npos);
    EXPECT_TRUE (verify_password (*stored, "ett långt lösenord"));
    EXPECT_FALSE (verify_password (*stored, "ett långt lösenorD"));
    EXPECT_FALSE (verify_password (*stored, ""));
    /* The same password twice is stored in two ways: each has its salt. */
    EXPECT_NE (*hash_password ("ett långt lösenord"), *stored);
    EXPECT_FALSE (password_needs_rehash (*stored));
    /* What was never made here is no password of anyone's. */
    EXPECT_FALSE (verify_password ("", "x"));
    EXPECT_FALSE (verify_password ("plain", "plain"));
    EXPECT_FALSE (verify_password (std::string (500, 'a'), "x"));
    EXPECT_TRUE (password_needs_rehash ("$argon2id$v=19$m=8,t=1,p=1$c2FsdHNhbHQ$aGFzaA"));
    spend_a_verification ("anything");
}

TEST (Secrets, a_password_is_long_enough_and_no_more_is_asked)
{
    EXPECT_FALSE (password_is_taken ("elva tecken"));
    EXPECT_TRUE (password_is_taken ("tolv tecken!"));
    EXPECT_TRUE (password_is_taken ("bara gemener och mellanslag"));
    EXPECT_TRUE (password_is_taken (std::string (1024, 'a')));
    EXPECT_FALSE (password_is_taken (std::string (1025, 'a')));
    EXPECT_FALSE (password_is_taken (""));
}

TEST (Secrets, tokens_are_random_and_stored_as_checksums)
{
    auto token {random_hex (32)};
    EXPECT_EQ (token.size (), 64u);
    EXPECT_NE (token, random_hex (32));
    EXPECT_EQ (token_hash ("abc"),
               "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    EXPECT_NE (token_hash (token), token);

    auto key {random_hex (32)};
    auto value {keyed_hash (key, "session")};
    EXPECT_EQ (value.size (), 64u);
    EXPECT_EQ (keyed_hash (key, "session"), value);
    EXPECT_NE (keyed_hash (key, "sessiom"), value);
    EXPECT_NE (keyed_hash (random_hex (32), "session"), value);
    /* A key that is none gives nothing that could be mistaken for a value. */
    EXPECT_EQ (keyed_hash ("short", "session"), "");
    EXPECT_EQ (keyed_hash (std::string (64, 'z'), "session"), "");

    EXPECT_TRUE (same_secret (token, token));
    EXPECT_FALSE (same_secret (token, random_hex (32)));
    EXPECT_FALSE (same_secret (token.substr (1), token));
    EXPECT_FALSE (same_secret ("", ""));
}

/* --- The database ----------------------------------------------------- */

TEST_F (StoreTest, it_is_made_once_and_opened_again)
{
    EXPECT_EQ (m_store->organisation_name (), "Testbyrån AB");
    EXPECT_EQ (m_store->organisation ().size (), 32u);
    auto csrf {m_store->secret ("csrf")};
    EXPECT_EQ (csrf.size (), 64u);
    EXPECT_EQ (m_store->secret ("none"), "");
    if (!on_postgres ())
    {
        struct stat status {};
        ASSERT_EQ (::stat (m_path.c_str (), &status), 0);
        EXPECT_EQ (status.st_mode & 0777, 0600u);
    }

    auto organisation {m_store->organisation ()};
    reopen ();
    EXPECT_EQ (m_store->organisation (), organisation);
    EXPECT_EQ (m_store->secret ("csrf"), csrf);

    /* What is there is not written over, and what is not there is not
     * made by opening it. */
    auto again {Store::create (m_path, "En annan")};
    ASSERT_FALSE (again);
    EXPECT_EQ (again.error ().code, "store.exists");
    auto missing {Store::open (m_directory + "/none.sqlite")};
    ASSERT_FALSE (missing);
    EXPECT_EQ (missing.error ().code, "store.missing");
    EXPECT_NE (::access ((m_directory + "/none.sqlite").c_str (), F_OK), 0);
    /* A file that is no database is said to be none. */
    std::ofstream {m_directory + "/text"} << "not a database, just some text\n";
    auto wrong {Store::open (m_directory + "/text")};
    ASSERT_FALSE (wrong);
    EXPECT_EQ (wrong.error ().code, "store.failed");
    ::unlink ((m_directory + "/text").c_str ());
    EXPECT_EQ (Store::create (m_directory + "/x", "").error ().code,
               "organisation.name-invalid");
}

TEST_F (StoreTest, a_database_of_a_newer_gateway_is_left_alone)
{
    FILE_OF_SQLITE_ONLY ();
    m_store.reset ();
    sqlite3* db = nullptr;
    ASSERT_EQ (sqlite3_open (m_path.c_str (), &db), SQLITE_OK);
    ASSERT_EQ (sqlite3_exec (db, "PRAGMA user_version = 99", nullptr, nullptr,
                             nullptr), SQLITE_OK);
    sqlite3_close (db);
    auto opened {Store::open (m_path)};
    ASSERT_FALSE (opened);
    EXPECT_EQ (opened.error ().code, "store.failed");
    EXPECT_NE (opened.error ().detail.find ("newer"), std::string::npos);
}

TEST_F (StoreTest, user_names_are_plain_and_never_given_twice)
{
    for (const char* name : {"anna", "anna.berg", "a_b-c", "anna@example.se", "abc",
                             "0anna", "x1."})
        EXPECT_TRUE (valid_username (name)) << name;
    for (const char* name :
         {"", "ab", "Anna", "anna berg", ".anna", "-anna", "@anna", "anna\n",
          "ann\xc3\xa5", "anna/berg", "anna:berg", "../anna"})
        EXPECT_FALSE (valid_username (name)) << name;
    EXPECT_TRUE (valid_username (std::string (64, 'a')));
    EXPECT_FALSE (valid_username (std::string (65, 'a')));

    auto anna {m_store->create_user ("anna", "Anna Berg", false, cli)};
    ASSERT_TRUE (anna) << anna.error ().detail;
    EXPECT_EQ (anna->display_name, "Anna Berg");
    EXPECT_EQ (anna->state, "invited");
    EXPECT_FALSE (anna->administrator);
    EXPECT_EQ (anna->created_at, m_now);
    EXPECT_EQ (anna->last_login_at, 0);
    /* Without a name of their own they are called by the user name. */
    EXPECT_EQ (m_store->create_user ("bo", "", false, cli).error ().field,
               "username");
    EXPECT_EQ (m_store->create_user ("bob", "", false, cli)->display_name, "bob");

    auto twice {m_store->create_user ("anna", "En annan Anna", true, cli)};
    ASSERT_FALSE (twice);
    EXPECT_EQ (twice.error ().code, "user.exists");
    EXPECT_EQ (m_store->user ("anna")->display_name, "Anna Berg");
    EXPECT_EQ (m_store->create_user ("Anna", "", false, cli).error ().code,
               "user.name-invalid");
    EXPECT_FALSE (m_store->user ("nobody"));

    auto all {m_store->users ()};
    ASSERT_EQ (all.size (), 2u);
    EXPECT_EQ (all[0].username, "anna");
    EXPECT_EQ (all[1].username, "bob");
}

TEST_F (StoreTest, a_password_is_chosen_with_a_link_that_is_good_once)
{
    ASSERT_TRUE (m_store->create_user ("anna", "Anna", false, cli));
    /* Until a password is chosen there is none to log in with. */
    EXPECT_FALSE (m_store->password_hash ("anna"));

    auto link {m_store->create_password_link ("anna", cli)};
    ASSERT_TRUE (link) << link.error ().detail;
    EXPECT_EQ (link->token.size (), 64u);
    EXPECT_EQ (link->expires_at, m_now + 72 * 3600);
    EXPECT_EQ (m_store->password_link_user (link->token), "anna");
    EXPECT_FALSE (m_store->password_link_user ("no such token"));
    EXPECT_FALSE (m_store->password_link_user (""));
    /* Asking whose it is uses nothing up. */
    EXPECT_EQ (m_store->password_link_user (link->token), "anna");

    auto hash {*hash_password ("ett långt lösenord")};
    auto used {m_store->use_password_link (link->token, hash, {"", "link", "r1", ""})};
    ASSERT_TRUE (used) << used.error ().detail;
    EXPECT_EQ (*used, "anna");
    EXPECT_EQ (m_store->user ("anna")->state, "active");
    EXPECT_EQ (m_store->user ("anna")->auth_version, 2);
    ASSERT_TRUE (m_store->password_hash ("anna"));
    EXPECT_TRUE (verify_password (*m_store->password_hash ("anna"),
                                  "ett långt lösenord"));

    /* Once. */
    EXPECT_FALSE (m_store->password_link_user (link->token));
    auto again {m_store->use_password_link (link->token, hash, {})};
    ASSERT_FALSE (again);
    EXPECT_EQ (again.error ().code, "link.invalid");
    EXPECT_EQ (m_store->user ("anna")->auth_version, 2);
    EXPECT_EQ (m_store->use_password_link ("nonsense", hash, {}).error ().code,
               "link.invalid");
    EXPECT_EQ (m_store->create_password_link ("nobody", cli).error ().code,
               "user.not-found");
}

TEST_F (StoreTest, a_link_grows_old_and_a_new_one_ends_the_old)
{
    ASSERT_TRUE (m_store->create_user ("anna", "", false, cli));
    auto first {*m_store->create_password_link ("anna", cli)};
    m_now += 72 * 3600 - 1;
    EXPECT_EQ (m_store->password_link_user (first.token), "anna");
    m_now += 1;
    EXPECT_FALSE (m_store->password_link_user (first.token));
    EXPECT_EQ (m_store->use_password_link (first.token, "x", {}).error ().code,
               "link.invalid");

    /* A link is asked for again because the first was lost, or got to
     * where it should not be: the first is then worth nothing. */
    auto second {*m_store->create_password_link ("anna", cli)};
    auto third {*m_store->create_password_link ("anna", cli)};
    EXPECT_NE (second.token, third.token);
    EXPECT_FALSE (m_store->password_link_user (second.token));
    EXPECT_EQ (m_store->password_link_user (third.token), "anna");

    /* A user who is shut out cannot choose their way back in. */
    active_user ("admin", true);
    ASSERT_TRUE (m_store->update_user ("anna", {{}, true, {}}, cli));
    EXPECT_FALSE (m_store->password_link_user (third.token));
    EXPECT_EQ (m_store->create_password_link ("anna", cli).error ().code,
               "user.disabled");
}

TEST_F (StoreTest, a_changed_password_ends_what_let_the_user_in_before)
{
    active_user ("anna");
    auto version {m_store->user ("anna")->auth_version};
    auto link {*m_store->create_password_link ("anna", cli)};
    auto hash {*hash_password ("ett annat långt lösenord")};
    ASSERT_TRUE (m_store->set_password ("anna", hash, {"anna", "browser", "", ""}));
    EXPECT_EQ (m_store->user ("anna")->auth_version, version + 1);
    EXPECT_TRUE (verify_password (*m_store->password_hash ("anna"),
                                  "ett annat långt lösenord"));
    /* A link that was on its way is no longer a way in. */
    EXPECT_FALSE (m_store->password_link_user (link.token));

    /* Stored again at today's cost is the same password: nobody is shut
     * out by it. */
    m_store->rehash_password ("anna", *hash_password ("ett annat långt lösenord"));
    EXPECT_EQ (m_store->user ("anna")->auth_version, version + 1);

    /* One who has not chosen a password, or is shut out, has none to change. */
    ASSERT_TRUE (m_store->create_user ("bob", "", false, cli));
    EXPECT_EQ (m_store->set_password ("bob", hash, cli).error ().code,
               "user.not-found");
    EXPECT_EQ (m_store->set_password ("nobody", hash, cli).error ().code,
               "user.not-found");
    EXPECT_FALSE (m_store->password_hash ("bob"));

    m_now += 100;
    m_store->record_login ("anna");
    EXPECT_EQ (m_store->user ("anna")->last_login_at, m_now);
}

TEST_F (StoreTest, the_last_administrator_stays_one)
{
    active_user ("anna", true);
    active_user ("bob", false);

    /* Alone: neither disabled nor made an ordinary user. */
    auto disabled {m_store->update_user ("anna", {{}, true, {}}, cli)};
    ASSERT_FALSE (disabled);
    EXPECT_EQ (disabled.error ().code, "user.last-administrator");
    EXPECT_EQ (disabled.error ().field, "disabled");
    auto demoted {m_store->update_user ("anna", {{}, {}, false}, cli)};
    ASSERT_FALSE (demoted);
    EXPECT_EQ (demoted.error ().code, "user.last-administrator");
    EXPECT_EQ (demoted.error ().field, "administrator");
    EXPECT_TRUE (m_store->user ("anna")->administrator);
    EXPECT_EQ (m_store->user ("anna")->state, "active");

    /* With another one there, either can go; then the other is the last. */
    ASSERT_TRUE (m_store->update_user ("bob", {{}, {}, true}, cli));
    ASSERT_TRUE (m_store->update_user ("anna", {{}, {}, false}, cli));
    EXPECT_FALSE (m_store->user ("anna")->administrator);
    EXPECT_EQ (m_store->update_user ("bob", {{}, true, {}}, cli).error ().code,
               "user.last-administrator");

    /* An administrator who is disabled does not count: they cannot log in. */
    ASSERT_TRUE (m_store->update_user ("anna", {{}, {}, true}, cli));
    ASSERT_TRUE (m_store->update_user ("anna", {{}, true, {}}, cli));
    EXPECT_EQ (m_store->user ("anna")->state, "disabled");
    EXPECT_EQ (m_store->update_user ("bob", {{}, {}, false}, cli).error ().code,
               "user.last-administrator");
    /* One who has not chosen a password yet does count, as they can. */
    ASSERT_TRUE (m_store->create_user ("cia", "", true, cli));
    EXPECT_TRUE (m_store->update_user ("bob", {{}, {}, false}, cli));
}

TEST_F (StoreTest, a_user_is_disabled_and_let_in_again_but_never_removed)
{
    active_user ("admin", true);
    active_user ("anna");
    auto version {m_store->user ("anna")->auth_version};

    auto off {m_store->update_user ("anna", {{"Anna B"}, true, {}}, cli)};
    ASSERT_TRUE (off) << off.error ().detail;
    EXPECT_EQ (off->state, "disabled");
    EXPECT_EQ (off->display_name, "Anna B");
    EXPECT_EQ (off->auth_version, version + 1);
    /* Shut out: no password to verify against. */
    EXPECT_FALSE (m_store->password_hash ("anna"));

    /* Let in again with the password they had. */
    auto on {m_store->update_user ("anna", {{}, false, {}}, cli)};
    ASSERT_TRUE (on);
    EXPECT_EQ (on->state, "active");
    EXPECT_EQ (on->auth_version, version + 2);
    EXPECT_TRUE (verify_password (*m_store->password_hash ("anna"),
                                  "ett långt lösenord"));

    /* One who never chose a password is invited again, not active. */
    ASSERT_TRUE (m_store->create_user ("bob", "", false, cli));
    ASSERT_TRUE (m_store->update_user ("bob", {{}, true, {}}, cli));
    EXPECT_EQ (m_store->update_user ("bob", {{}, false, {}}, cli)->state, "invited");

    EXPECT_EQ (m_store->update_user ("nobody", {{"X"}, {}, {}}, cli).error ().code,
               "user.not-found");
    EXPECT_EQ (m_store->update_user ("anna", {{""}, {}, {}}, cli).error ().field,
               "display_name");
    /* The name is still taken, whatever state its user is in. */
    ASSERT_TRUE (m_store->update_user ("anna", {{}, true, {}}, cli));
    EXPECT_EQ (m_store->create_user ("anna", "", false, cli).error ().code,
               "user.exists");
    EXPECT_EQ (m_store->users ().size (), 3u);
}

TEST_F (StoreTest, what_is_done_is_in_the_log_and_no_secret_is)
{
    Actor admin {"admin", "browser", "req-1", "127.0.0.1"};
    ASSERT_TRUE (m_store->create_user ("admin", "", true, cli));
    auto first {*m_store->create_password_link ("admin", cli)};
    auto password {std::string {"hemligt och långt nog"}};
    ASSERT_TRUE (m_store->use_password_link (first.token, *hash_password (password),
                                             {"", "link", "req-0", "::1"}));
    m_now += 60;
    ASSERT_TRUE (m_store->create_user ("anna", "Anna", false, admin));
    auto link {*m_store->create_password_link ("anna", admin)};
    ASSERT_TRUE (m_store->update_user ("anna", {{"Anna Berg"}, {}, true}, admin));
    /* A change that changes nothing is not something that was done. */
    ASSERT_TRUE (m_store->update_user ("anna", {{"Anna Berg"}, false, true}, admin));
    m_store->audit (admin, "login.failed", "user", "anna", "",
                    R"({"reason":"password"})");

    auto log {m_store->audit_log ()};
    std::vector<std::string> actions;
    for (const auto& entry : log)
        actions.push_back (entry.action);
    EXPECT_EQ (actions, (std::vector<std::string> {
                            "login.failed", "user.changed", "link.created",
                            "user.created", "password.chosen", "link.created",
                            "user.created"}));
    /* The latest first, each with who, when and in which request. */
    EXPECT_EQ (log[0].target, "anna");
    EXPECT_EQ (log[1].actor, "admin");
    EXPECT_EQ (log[1].login, "browser");
    EXPECT_EQ (log[1].request_id, "req-1");
    EXPECT_EQ (log[1].ip, "127.0.0.1");
    EXPECT_EQ (log[1].at, m_now);
    auto changed {boost::json::parse (log[1].detail).as_object ()};
    EXPECT_TRUE (changed.at ("administrator").as_bool ());
    EXPECT_TRUE (changed.contains ("display_name"));
    /* Whoever chose a password with a link is the user it was for. */
    EXPECT_EQ (log[4].actor, "admin");
    EXPECT_EQ (log[4].login, "link");
    EXPECT_EQ (log[6].actor, "cli:test");

    /* In pages, from the latest and back. */
    auto page {m_store->audit_log ({"", 3, 0})};
    ASSERT_EQ (page.size (), 3u);
    auto older {m_store->audit_log ({"", 3, page.back ().id})};
    ASSERT_EQ (older.size (), 3u);
    EXPECT_EQ (older.front ().id, page.back ().id - 1);
    EXPECT_EQ (m_store->audit_log ({"", 0, 0}).size (), 1u);
    EXPECT_TRUE (m_store->audit_log ({"no-such-company", 100, 0}).empty ());

    /* Neither the password nor a token is anywhere in the database: not
     * in the log, and not in the tables they belong to. */
    auto stored {everything_stored ()};
    EXPECT_EQ (stored.find (password), std::string::npos);
    EXPECT_EQ (stored.find (first.token), std::string::npos);
    EXPECT_EQ (stored.find (link.token), std::string::npos);
    EXPECT_NE (stored.find (token_hash (link.token)), std::string::npos);
    EXPECT_NE (stored.find ("$argon2id$"), std::string::npos);
}

TEST_F (StoreTest, a_company_is_entered_once_with_where_its_books_are)
{
    active_user ("anna", true);
    CompanyRecord wanted;
    wanted.id = std::string (32, 'a');
    wanted.slug = "0123456789ab";
    wanted.name = "Provbolaget AB";
    wanted.organisation_number = "556000-0000";
    wanted.language = "sv";
    wanted.timezone = "Europe/Stockholm";
    wanted.storage_kind = "sqlite";
    wanted.storage_name = "book.gnucash";

    auto made {m_store->add_company (wanted, "key-1", "anna", cli)};
    ASSERT_TRUE (made) << made.error ().detail;
    EXPECT_EQ (made->name, "Provbolaget AB");
    EXPECT_EQ (made->state, "active");
    EXPECT_EQ (made->created_at, m_now);
    EXPECT_EQ (made->created_by, "cli:test");
    /* It has not run yet: there is nothing left over from a run. */
    EXPECT_TRUE (made->clean_stop);
    EXPECT_EQ (made->last_load_ms, 0);

    /* Found by its id and by the key it was made with, and by no other. */
    EXPECT_EQ (m_store->company (wanted.id)->slug, "0123456789ab");
    EXPECT_EQ (m_store->company_by_key ("key-1")->id, wanted.id);
    EXPECT_FALSE (m_store->company_by_key ("key-2"));
    EXPECT_FALSE (m_store->company_by_key (""));
    EXPECT_FALSE (m_store->company (std::string (32, 'b')));

    /* The same books are not entered twice, nor a directory used twice,
     * nor is someone who does not exist made an administrator. */
    EXPECT_EQ (m_store->add_company (wanted, "", "", cli).error ().code,
               "company.exists");
    auto other {wanted};
    other.id = std::string (32, 'b');
    other.slug = "ba9876543210";
    auto nobody {m_store->add_company (other, "", "nobody", cli)};
    ASSERT_FALSE (nobody);
    EXPECT_EQ (nobody.error ().code, "user.not-found");
    EXPECT_FALSE (m_store->company (other.id));
    ASSERT_TRUE (m_store->add_company (other, "", "", cli));
    EXPECT_EQ (m_store->companies ().size (), 2u);

    /* What the book host's last run is remembered by. */
    m_store->set_clean_stop (wanted.id, false);
    m_store->set_load_time (wanted.id, 1234);
    reopen ();
    auto again {*m_store->company (wanted.id)};
    EXPECT_FALSE (again.clean_stop);
    EXPECT_EQ (again.last_load_ms, 1234);
    EXPECT_TRUE (m_store->company (other.id)->clean_stop);

    /* Making it is in the log, with who became its administrator. */
    std::vector<std::string> about;
    for (const auto& entry : m_store->audit_log ({wanted.id, 100, 0}))
        about.push_back (entry.action + " " + entry.target);
    EXPECT_EQ (about, (std::vector<std::string> {
                          "member.set anna", "company.created " + wanted.id}));
    /* Where the books are is a kind and a name: no address, no password. */
    EXPECT_EQ (everything_stored ().find ("://"), std::string::npos);
}

TEST_F (StoreTest, a_role_in_a_company_is_given_changed_and_taken_away)
{
    active_user ("anna", true);
    active_user ("bob");
    CompanyRecord company;
    company.id = std::string (32, 'a');
    company.slug = "0123456789ab";
    company.name = "Alfa AB";
    company.language = "sv";
    company.timezone = "Europe/Stockholm";
    company.storage_kind = "sqlite";
    company.storage_name = "book.gnucash";
    ASSERT_TRUE (m_store->add_company (company, "", "anna", cli));
    auto other {company};
    other.id = std::string (32, 'b');
    other.slug = "ba9876543210";
    other.name = "Beta AB";
    ASSERT_TRUE (m_store->add_company (other, "", "", cli));

    EXPECT_EQ (m_store->member_role ("anna", company.id), "administrator");
    EXPECT_FALSE (m_store->member_role ("bob", company.id));
    EXPECT_FALSE (m_store->member_role ("anna", other.id));

    auto reader {m_store->set_member (company.id, "bob", "reader", cli)};
    ASSERT_TRUE (reader) << reader.error ().detail;
    EXPECT_EQ (reader->role, "reader");
    EXPECT_EQ (reader->display_name, "bob");
    ASSERT_TRUE (m_store->set_member (company.id, "bob", "accountant", cli));
    EXPECT_EQ (m_store->member_role ("bob", company.id), "accountant");
    /* The same role again is not something that was done. */
    auto before {m_store->audit_log ().size ()};
    ASSERT_TRUE (m_store->set_member (company.id, "bob", "accountant", cli));
    EXPECT_EQ (m_store->audit_log ().size (), before);

    EXPECT_EQ (m_store->set_member (company.id, "bob", "owner", cli).error ().code,
               "member.role-unknown");
    EXPECT_EQ (m_store->set_member (company.id, "nobody", "reader", cli).error ().code,
               "user.not-found");
    EXPECT_EQ (m_store->set_member (std::string (32, 'c'), "bob", "reader", cli)
                   .error ().code, "company.not-found");

    auto members {m_store->members (company.id)};
    ASSERT_EQ (members.size (), 2u);
    EXPECT_EQ (members[0].username + " " + members[0].role, "anna administrator");
    EXPECT_EQ (members[1].username + " " + members[1].role, "bob accountant");
    EXPECT_TRUE (m_store->members (other.id).empty ());

    /* The companies that each of them reaches, and as what. */
    auto annas {m_store->companies_of ("anna")};
    ASSERT_EQ (annas.size (), 1u);
    EXPECT_EQ (annas[0].company.name + " " + annas[0].role, "Alfa AB administrator");
    ASSERT_TRUE (m_store->set_member (other.id, "bob", "clerk", cli));
    auto bobs {m_store->companies_of ("bob")};
    ASSERT_EQ (bobs.size (), 2u);
    EXPECT_EQ (bobs[1].company.name + " " + bobs[1].role, "Beta AB clerk");
    EXPECT_TRUE (m_store->companies_of ("nobody").empty ());

    ASSERT_TRUE (m_store->remove_member (company.id, "bob", cli));
    EXPECT_FALSE (m_store->member_role ("bob", company.id));
    EXPECT_EQ (m_store->remove_member (company.id, "bob", cli).error ().code,
               "member.not-found");
    EXPECT_EQ (m_store->audit_log ({company.id, 1, 0})[0].action, "member.removed");
}

TEST_F (StoreTest, a_key_lets_its_owner_in_and_is_stored_as_nothing_that_does)
{
    active_user ("anna", true);
    CompanyRecord company;
    company.id = std::string (32, 'a');
    company.slug = "0123456789ab";
    company.name = "Alfa AB";
    company.language = "sv";
    company.timezone = "Europe/Stockholm";
    company.storage_kind = "sqlite";
    company.storage_name = "book.gnucash";
    ASSERT_TRUE (m_store->add_company (company, "", "anna", cli));

    auto made {m_store->create_api_key ("anna", "Löneprogrammet", "", "", 0, cli)};
    ASSERT_TRUE (made) << made.error ().detail;
    EXPECT_EQ (made->token.size (), 5u + 16 + 1 + 64);
    EXPECT_EQ (made->token.rfind ("gcse_" + made->key.id + "_", 0), 0u);
    EXPECT_EQ (made->key.name, "Löneprogrammet");
    EXPECT_EQ (made->key.created_at, m_now);

    auto holder {m_store->api_key_holder (made->token)};
    ASSERT_TRUE (holder);
    EXPECT_EQ (holder->user.username, "anna");
    EXPECT_TRUE (holder->user.administrator);
    EXPECT_EQ (holder->key.id, made->key.id);
    EXPECT_EQ (m_store->api_keys ("anna")[0].last_used_at, m_now);
    /* When it was last used is noted to the minute, not at every use. */
    m_now += 30;
    ASSERT_TRUE (m_store->api_key_holder (made->token));
    EXPECT_EQ (m_store->api_keys ("anna")[0].last_used_at, m_now - 30);
    m_now += 30;
    ASSERT_TRUE (m_store->api_key_holder (made->token));
    EXPECT_EQ (m_store->api_keys ("anna")[0].last_used_at, m_now);

    /* Nothing but the whole key is the key. */
    auto wrong {made->token};
    wrong.back () = wrong.back () == '0' ? '1' : '0';
    for (const auto& token :
         {wrong, made->token.substr (0, made->token.size () - 1), made->token + "0",
          std::string {"gcse_"} + std::string (16, '0') + "_" + std::string (64, '0'),
          std::string {"GCSE_"} + made->token.substr (5), std::string {}, std::string {"x"}})
        EXPECT_FALSE (m_store->api_key_holder (token)) << token;
    /* Neither it nor its secret half is in the database. */
    auto stored {everything_stored ()};
    EXPECT_EQ (stored.find (made->token), std::string::npos);
    EXPECT_EQ (stored.find (made->token.substr (22)), std::string::npos);
    EXPECT_NE (stored.find (made->key.id), std::string::npos);

    /* A key for one company and with a cap says so; one that would be
     * too old already, for nobody, or for nothing that exists, is not made. */
    auto narrow {m_store->create_api_key ("anna", "Revisorn", company.id, "reader",
                                          m_now + 3600, cli)};
    ASSERT_TRUE (narrow) << narrow.error ().detail;
    EXPECT_EQ (narrow->key.company, company.id);
    EXPECT_EQ (narrow->key.role_cap, "reader");
    EXPECT_EQ (m_store->create_api_key ("anna", "", "", "", 0, cli).error ().field,
               "name");
    EXPECT_EQ (m_store->create_api_key ("anna", "X", "", "owner", 0, cli).error ().code,
               "member.role-unknown");
    EXPECT_EQ (m_store->create_api_key ("anna", "X", "", "", m_now, cli).error ().code,
               "key.expiry-invalid");
    EXPECT_EQ (m_store->create_api_key ("nobody", "X", "", "", 0, cli).error ().code,
               "user.not-found");
    EXPECT_EQ (m_store->create_api_key ("anna", "X", std::string (32, 'c'), "", 0, cli)
                   .error ().code, "company.not-found");
    EXPECT_EQ (m_store->api_keys ("anna").size (), 2u);

    /* It grows old; */
    m_now += 3599;
    EXPECT_TRUE (m_store->api_key_holder (narrow->token));
    m_now += 1;
    EXPECT_FALSE (m_store->api_key_holder (narrow->token));
    /* it is revoked, once, by its owner and nobody else's name; */
    EXPECT_EQ (m_store->revoke_api_key ("bob", made->key.id, cli).error ().code,
               "key.not-found");
    ASSERT_TRUE (m_store->revoke_api_key ("anna", made->key.id, cli));
    EXPECT_FALSE (m_store->api_key_holder (made->token));
    EXPECT_EQ (m_store->revoke_api_key ("anna", made->key.id, cli).error ().code,
               "key.not-found");
    EXPECT_NE (m_store->api_keys ("anna")[0].revoked_at, 0);

    /* and it lets nobody in who is shut out, but does one who has not
     * chosen a password: a program has none to choose. */
    ASSERT_TRUE (m_store->create_user ("robot", "", false, cli));
    auto robots {*m_store->create_api_key ("robot", "Integration", "", "", 0, cli)};
    EXPECT_TRUE (m_store->api_key_holder (robots.token));
    ASSERT_TRUE (m_store->update_user ("robot", {{}, true, {}}, cli));
    EXPECT_FALSE (m_store->api_key_holder (robots.token));
    EXPECT_EQ (m_store->create_api_key ("robot", "X", "", "", 0, cli).error ().code,
               "user.not-found");
}

TEST_F (StoreTest, two_processes_share_the_database)
{
    /* The gateway runs, and a command on the server opens the same file. */
    auto other {Store::open (m_path, clock ())};
    ASSERT_TRUE (other) << other.error ().detail;
    ASSERT_TRUE ((*other)->create_user ("anna", "", true, cli));
    ASSERT_TRUE (m_store->user ("anna"));
    ASSERT_TRUE (m_store->create_user ("bob", "", false, cli));
    EXPECT_EQ ((*other)->users ().size (), 2u);
    /* What one of them sees as the last administrator the other does too. */
    EXPECT_EQ ((*other)->update_user ("anna", {{}, true, {}}, cli).error ().code,
               "user.last-administrator");
}

/* --- Browsers that are signed in ---------------------------------------- */

TEST_F (StoreTest, a_session_is_a_cookie_that_is_stored_as_nothing_that_lets_in)
{
    active_user ("anna", true);
    const Actor browser {"anna", "browser", "req-1", ""};
    auto made {m_store->create_session ("anna", "Firefox", browser)};
    ASSERT_TRUE (made) << made.error ().code;
    EXPECT_EQ (made->token.size (), 64u);
    EXPECT_EQ (made->session.handle.size (), 16u);
    EXPECT_EQ (made->session.expires_at, m_now + Store::session_idle);
    EXPECT_EQ (m_store->user ("anna")->last_login_at, m_now);

    auto holder {m_store->session_holder (made->token)};
    ASSERT_TRUE (holder);
    EXPECT_EQ (holder->user.username, "anna");
    EXPECT_TRUE (holder->user.administrator);
    EXPECT_EQ (holder->session.handle, made->session.handle);
    EXPECT_EQ (holder->session.user_agent, "Firefox");

    /* Neither the cookie nor a part of it is in the database, and the
     * name of the session opens nothing. */
    auto stored {everything_stored ()};
    EXPECT_EQ (stored.find (made->token), std::string::npos);
    EXPECT_NE (stored.find (made->session.handle), std::string::npos);
    EXPECT_FALSE (m_store->session_holder (made->session.handle));
    EXPECT_FALSE (m_store->session_holder (token_hash (made->token)));
    for (const std::string& wrong :
         {std::string {}, std::string (64, '0'), made->token.substr (1),
          made->token + "0", std::string {"' OR 1=1 --"}})
        EXPECT_FALSE (m_store->session_holder (wrong)) << wrong;

    /* Two sessions of one user have nothing in common. */
    auto other {*m_store->create_session ("anna", std::string (500, 'x'), browser)};
    EXPECT_NE (other.token, made->token);
    EXPECT_NE (other.session.handle, made->session.handle);
    EXPECT_EQ (other.session.user_agent.size (), 200u);
    EXPECT_EQ (m_store->sessions ("anna").size (), 2u);

    /* Ended, it is good no more; the other one goes on. */
    EXPECT_TRUE (m_store->end_session (made->token, browser));
    EXPECT_FALSE (m_store->session_holder (made->token));
    EXPECT_FALSE (m_store->end_session (made->token, browser));
    EXPECT_FALSE (m_store->end_session ("nonsense", browser));
    EXPECT_TRUE (m_store->session_holder (other.token));

    auto log {m_store->audit_log ()};
    std::vector<std::string> actions;
    for (const auto& entry : log)
        if (entry.login == "browser")
            actions.push_back (entry.action);
    EXPECT_EQ (actions, (std::vector<std::string> {"logout", "login.succeeded",
                                                   "login.succeeded"}));
}

TEST_F (StoreTest, a_session_ends_by_itself_and_with_what_it_was_begun_with)
{
    active_user ("anna");
    const Actor browser {"anna", "browser", "", ""};
    auto began {m_now};
    auto made {*m_store->create_session ("anna", "", browser)};

    /* It lives for as long as it is used: twelve hours from when it was
     * last, noted to the minute. */
    m_now += 30;
    EXPECT_EQ (m_store->session_holder (made.token)->session.last_seen_at, began);
    m_now = began + Store::session_idle - 1;
    auto seen {m_store->session_holder (made.token)};
    ASSERT_TRUE (seen);
    EXPECT_EQ (seen->session.last_seen_at, m_now);
    EXPECT_EQ (seen->session.expires_at, m_now + Store::session_idle);
    m_now += Store::session_idle - 1;
    EXPECT_TRUE (m_store->session_holder (made.token));
    m_now += Store::session_idle;
    EXPECT_FALSE (m_store->session_holder (made.token));
    EXPECT_TRUE (m_store->sessions ("anna").empty ());

    /* However much it is used, it ends after thirty days. */
    began = m_now;
    auto long_lived {*m_store->create_session ("anna", "", browser)};
    while (m_now + 3600 < began + Store::session_longest)
    {
        m_now += 3600;
        ASSERT_TRUE (m_store->session_holder (long_lived.token));
    }
    EXPECT_EQ (m_store->session_holder (long_lived.token)->session.expires_at,
               began + Store::session_longest);
    m_now = began + Store::session_longest;
    EXPECT_FALSE (m_store->session_holder (long_lived.token));

    /* A new password ends the sessions of the old one, */
    auto first {*m_store->create_session ("anna", "", browser)};
    ASSERT_TRUE (m_store->set_password ("anna", *hash_password ("ett nytt långt lösenord"),
                                        browser));
    EXPECT_FALSE (m_store->session_holder (first.token));
    /* and so does a link that is used, */
    auto second {*m_store->create_session ("anna", "", browser)};
    auto link {*m_store->create_password_link ("anna", cli)};
    EXPECT_TRUE (m_store->session_holder (second.token));
    ASSERT_TRUE (m_store->use_password_link (link.token,
                                             *hash_password ("ännu ett långt lösenord"),
                                             {"", "link", "", ""}));
    EXPECT_FALSE (m_store->session_holder (second.token));
    /* and being shut out, also if let in again afterwards. */
    active_user ("chef", true);
    auto third {*m_store->create_session ("anna", "", browser)};
    ASSERT_TRUE (m_store->update_user ("anna", {{}, true, {}}, cli));
    EXPECT_FALSE (m_store->session_holder (third.token));
    EXPECT_EQ (m_store->create_session ("anna", "", browser).error ().code,
               "auth.credentials-invalid");
    ASSERT_TRUE (m_store->update_user ("anna", {{}, false, {}}, cli));
    EXPECT_FALSE (m_store->session_holder (third.token));

    /* One who has not chosen a password has nothing to begin one with. */
    ASSERT_TRUE (m_store->create_user ("dan", "", false, cli));
    EXPECT_EQ (m_store->create_session ("dan", "", browser).error ().code,
               "auth.credentials-invalid");
    EXPECT_EQ (m_store->create_session ("nobody", "", browser).error ().code,
               "auth.credentials-invalid");
}

TEST_F (StoreTest, a_user_has_so_many_sessions_and_the_oldest_give_way)
{
    active_user ("anna");
    active_user ("bob");
    const Actor browser {"anna", "browser", "", ""};
    auto bobs {*m_store->create_session ("bob", "", {"bob", "browser", "", ""})};
    std::vector<std::string> tokens;
    for (int number {0}; number < Store::sessions_per_user + 3; ++number)
    {
        ++m_now;
        tokens.push_back (m_store->create_session ("anna", "", browser)->token);
    }
    EXPECT_EQ (m_store->sessions ("anna").size (),
               static_cast<size_t> (Store::sessions_per_user));
    for (int number {0}; number < 3; ++number)
        EXPECT_FALSE (m_store->session_holder (tokens[number])) << number;
    EXPECT_TRUE (m_store->session_holder (tokens[3]));
    EXPECT_TRUE (m_store->session_holder (tokens.back ()));
    EXPECT_TRUE (m_store->session_holder (bobs.token));
}

TEST_F (StoreTest, what_is_needed_to_judge_a_login_and_what_is_logged_of_one)
{
    active_user ("anna", false, "annas långa lösenord");
    ASSERT_TRUE (m_store->create_user ("dan", "", false, cli));
    active_user ("eve");
    active_user ("chef", true);
    ASSERT_TRUE (m_store->update_user ("eve", {{}, true, {}}, cli));

    auto annas {m_store->credentials ("anna")};
    EXPECT_TRUE (annas.exists);
    ASSERT_TRUE (annas.hash);
    EXPECT_TRUE (verify_password (*annas.hash, "annas långa lösenord"));
    /* One who has not chosen a password and one who is shut out are
     * users, with nothing to verify a password against. */
    for (const char* name : {"dan", "eve"})
    {
        auto found {m_store->credentials (name)};
        EXPECT_TRUE (found.exists) << name;
        EXPECT_FALSE (found.hash) << name;
    }
    EXPECT_FALSE (m_store->credentials ("nobody").exists);
    EXPECT_FALSE (m_store->credentials ("").exists);

    const Actor browser {"", "browser", "req-7", ""};
    m_store->login_failed ("anna", 0, browser);
    m_store->login_failed ("anna", 30, browser);
    /* The name that was tried is not written down if it is no user's. */
    m_store->login_failed ("", 0, browser);
    auto log {m_store->audit_log ({"", 3, 0})};
    ASSERT_EQ (log.size (), 3u);
    EXPECT_EQ (log[0].action, "login.failed");
    EXPECT_EQ (log[0].actor, "");
    EXPECT_EQ (log[0].target, "");
    EXPECT_EQ (log[0].target_type, "");
    EXPECT_EQ (log[1].target, "anna");
    EXPECT_EQ (log[1].actor, "anna");
    EXPECT_EQ (log[1].detail, R"({"shut_out_for":30})");
    EXPECT_EQ (log[2].detail, "{}");
    EXPECT_EQ (log[2].request_id, "req-7");
}

TEST_F (StoreTest, a_stream_is_listened_to_for_as_long_as_it_would_be_opened)
{
    active_user ("anna", true);
    active_user ("bob");
    CompanyRecord company;
    company.id = std::string (32, 'a');
    company.slug = "0123456789ab";
    company.name = "Alfa AB";
    company.language = "sv";
    company.timezone = "Europe/Stockholm";
    company.storage_kind = "sqlite";
    company.storage_name = "book.gnucash";
    ASSERT_TRUE (m_store->add_company (company, "", "anna", cli));
    ASSERT_TRUE (m_store->set_member (company.id, "bob", "reader", cli));
    const Actor browser {"bob", "browser", "", ""};
    auto session {*m_store->create_session ("bob", "", browser)};
    auto key {*m_store->create_api_key ("bob", "Nyckel", "", "", m_now + 1000, cli)};
    Listening by_session {"bob", session.session.handle, "", company.id};
    Listening by_key {"bob", "", key.key.id, company.id};
    EXPECT_TRUE (m_store->still_listens (by_session));
    EXPECT_TRUE (m_store->still_listens (by_key));

    /* Not with what is another's, or nobody's, or for another company. */
    EXPECT_FALSE (m_store->still_listens ({"anna", session.session.handle, "",
                                           company.id}));
    EXPECT_FALSE (m_store->still_listens ({"anna", "", key.key.id, company.id}));
    EXPECT_FALSE (m_store->still_listens ({"bob", "", "", company.id}));
    EXPECT_FALSE (m_store->still_listens ({"bob", "0000000000000000", "", company.id}));
    EXPECT_FALSE (m_store->still_listens ({"bob", session.session.handle, "",
                                           std::string (32, 'b')}));

    /* The key runs out; the session is ended. */
    m_now += 1000;
    EXPECT_FALSE (m_store->still_listens (by_key));
    EXPECT_TRUE (m_store->still_listens (by_session));
    ASSERT_TRUE (m_store->end_session (session.token, browser));
    EXPECT_FALSE (m_store->still_listens (by_session));

    /* A key that is revoked; a role that is taken away; a user who is
     * shut out. */
    auto other {*m_store->create_api_key ("bob", "Annan", "", "", 0, cli)};
    Listening by_other {"bob", "", other.key.id, company.id};
    auto again {*m_store->create_session ("bob", "", browser)};
    Listening by_again {"bob", again.session.handle, "", company.id};
    EXPECT_TRUE (m_store->still_listens (by_other));
    ASSERT_TRUE (m_store->remove_member (company.id, "bob", cli));
    EXPECT_FALSE (m_store->still_listens (by_other));
    EXPECT_FALSE (m_store->still_listens (by_again));
    ASSERT_TRUE (m_store->set_member (company.id, "bob", "clerk", cli));
    EXPECT_TRUE (m_store->still_listens (by_other));
    EXPECT_TRUE (m_store->still_listens (by_again));
    ASSERT_TRUE (m_store->revoke_api_key ("bob", other.key.id, cli));
    EXPECT_FALSE (m_store->still_listens (by_other));
    ASSERT_TRUE (m_store->update_user ("bob", {{}, true, {}}, cli));
    EXPECT_FALSE (m_store->still_listens (by_again));
}

/* --- Guessing ------------------------------------------------------------ */

TEST (Throttle, ten_tries_are_free_and_then_the_name_waits_longer_each_time)
{
    int64_t now {1796601600};
    Throttle throttle {[&now] { return now; }};
    int64_t wait {-1};
    for (int number {0}; number < Throttle::free_tries - 1; ++number)
    {
        ASSERT_TRUE (throttle.admit ("anna", wait)) << number;
        EXPECT_EQ (throttle.failed ("anna"), 0) << number;
    }
    ASSERT_TRUE (throttle.admit ("anna", wait));
    EXPECT_EQ (throttle.failed ("anna"), 30);
    EXPECT_FALSE (throttle.admit ("anna", wait));
    EXPECT_EQ (wait, 30);
    now += 29;
    EXPECT_FALSE (throttle.admit ("anna", wait));
    EXPECT_EQ (wait, 1);
    /* Others are not held up by it. */
    EXPECT_TRUE (throttle.admit ("bob", wait));
    throttle.succeeded ("bob");

    /* After the wait there is one try, and twice the wait if it fails;
     * never more than a quarter of an hour. */
    int64_t expected {60};
    for (int number {0}; number < 12; ++number)
    {
        now += 1000;
        ASSERT_TRUE (throttle.admit ("anna", wait)) << number;
        EXPECT_EQ (throttle.failed ("anna"), expected) << number;
        EXPECT_FALSE (throttle.admit ("anna", wait));
        EXPECT_EQ (wait, expected);
        expected = std::min<int64_t> (expected * 2, Throttle::longest_wait);
    }
    EXPECT_EQ (expected, Throttle::longest_wait);

    /* The right password ends it, */
    now += 1000;
    ASSERT_TRUE (throttle.admit ("anna", wait));
    throttle.succeeded ("anna");
    EXPECT_EQ (throttle.names (), 0u);
    for (int number {0}; number < Throttle::free_tries - 1; ++number)
    {
        ASSERT_TRUE (throttle.admit ("anna", wait));
        EXPECT_EQ (throttle.failed ("anna"), 0);
    }
    /* and so does an hour without a failure. */
    now += Throttle::forgotten_after;
    for (int number {0}; number < Throttle::free_tries - 1; ++number)
    {
        ASSERT_TRUE (throttle.admit ("anna", wait)) << number;
        EXPECT_EQ (throttle.failed ("anna"), 0) << number;
    }
}

TEST (Throttle, many_at_once_get_no_more_guesses_than_many_in_a_row)
{
    int64_t now {1796601600};
    Throttle throttle {[&now] { return now; }};
    int64_t wait {0};
    /* Ten are let in to be judged; the eleventh waits for how they go. */
    for (int number {0}; number < Throttle::free_tries; ++number)
        ASSERT_TRUE (throttle.admit ("anna", wait)) << number;
    EXPECT_FALSE (throttle.admit ("anna", wait));
    EXPECT_EQ (wait, 1);
    for (int number {0}; number < Throttle::free_tries - 1; ++number)
        EXPECT_EQ (throttle.failed ("anna"), 0);
    EXPECT_FALSE (throttle.admit ("anna", wait));
    EXPECT_EQ (throttle.failed ("anna"), 30);
    EXPECT_FALSE (throttle.admit ("anna", wait));
    EXPECT_EQ (wait, 30);

    /* A try that was never judged is not held against the name. */
    for (int number {0}; number < 100; ++number)
    {
        ASSERT_TRUE (throttle.admit ("bob", wait)) << number;
        throttle.dropped ("bob");
    }
    EXPECT_EQ (throttle.names (), 1u);
}

TEST (Throttle, it_remembers_so_many_names_and_not_at_the_cost_of_one_shut_out)
{
    int64_t now {1796601600};
    Throttle throttle {[&now] { return now; }, 5};
    int64_t wait {0};
    for (int number {0}; number < Throttle::free_tries; ++number)
    {
        ASSERT_TRUE (throttle.admit ("anna", wait));
        throttle.failed ("anna");
    }
    /* A stranger comes up with name after name. */
    for (int number {0}; number < 50; ++number)
    {
        auto name {"name-" + std::to_string (number)};
        ASSERT_TRUE (throttle.admit (name, wait)) << name;
        throttle.failed (name);
        EXPECT_LE (throttle.names (), 5u);
    }
    /* Anna is still shut out for what is left of her half minute, */
    now += 20;
    EXPECT_FALSE (throttle.admit ("anna", wait));
    EXPECT_EQ (wait, 10);
    /* and when every name is being tried, another is told to wait. */
    Throttle full {[&now] { return now; }, 2};
    ASSERT_TRUE (full.admit ("a", wait));
    ASSERT_TRUE (full.admit ("b", wait));
    EXPECT_FALSE (full.admit ("c", wait));
    EXPECT_EQ (wait, 1);
    full.dropped ("a");
    EXPECT_TRUE (full.admit ("c", wait));
}

TEST (Hashers, a_few_at_a_time_and_the_rest_are_turned_away)
{
    boost::asio::io_context net;
    std::atomic<int> at_work {0};
    std::atomic<int> most_at_work {0};
    int answered {0};
    int turned_away {0};
    {
        Hashers hashers {net, 2, 3};
        for (int number {0}; number < 20; ++number)
        {
            bool asked {hashers.ask (
                [&at_work, &most_at_work, number]
                {
                    int now {++at_work};
                    int most {most_at_work.load ()};
                    while (now > most && !most_at_work.compare_exchange_weak (most, now))
                        ;
                    std::this_thread::sleep_for (std::chrono::milliseconds {50});
                    --at_work;
                    return number;
                },
                [&answered] (int) { ++answered; })};
            if (!asked)
                ++turned_away;
        }
        /* Two at work and three waiting; nothing is answered before the
         * network thread gets to it. */
        EXPECT_EQ (turned_away, 15);
        EXPECT_EQ (hashers.asked (), 5u);
        EXPECT_EQ (answered, 0);
        /* What was asked is done before the threads are gone. */
    }
    net.run ();
    EXPECT_EQ (answered, 5);
    EXPECT_EQ (most_at_work.load (), 2);
}

TEST_F (StoreTest, a_session_is_ended_by_its_name_and_goes_on_after_a_new_password)
{
    active_user ("anna");
    active_user ("bob");
    const Actor browser {"anna", "browser", "", ""};
    auto one {*m_store->create_session ("anna", "", browser)};
    auto other {*m_store->create_session ("anna", "", browser)};
    auto bobs {*m_store->create_session ("bob", "", {"bob", "browser", "", ""})};

    /* By its name a session is ended by its user, and by nobody else. */
    EXPECT_EQ (m_store->end_session_by_handle ("bob", other.session.handle, browser)
                   .error ().code, "session.not-found");
    EXPECT_EQ (m_store->end_session_by_handle ("anna", "0000000000000000", browser)
                   .error ().code, "session.not-found");
    EXPECT_TRUE (m_store->session_holder (other.token));
    ASSERT_TRUE (m_store->end_session_by_handle ("anna", other.session.handle, browser));
    EXPECT_FALSE (m_store->session_holder (other.token));
    EXPECT_TRUE (m_store->session_holder (one.token));
    EXPECT_TRUE (m_store->session_holder (bobs.token));
    EXPECT_EQ (m_store->audit_log ({"", 1, 0})[0].action, "session.ended");

    /* A session that goes on after a new password is no new login. */
    m_now += 500;
    auto logins {[this]
                 {
                     size_t count {0};
                     for (const auto& entry : m_store->audit_log ({"", 1000, 0}))
                         if (entry.action == "login.succeeded" && entry.target == "anna")
                             ++count;
                     return count;
                 }};
    auto before {logins ()};
    auto last_login {m_store->user ("anna")->last_login_at};
    ASSERT_TRUE (m_store->set_password ("anna", *hash_password ("ett nytt långt lösenord"),
                                        browser));
    EXPECT_FALSE (m_store->session_holder (one.token));
    auto goes_on {m_store->create_session ("anna", "", browser, false)};
    ASSERT_TRUE (goes_on);
    EXPECT_TRUE (m_store->session_holder (goes_on->token));
    EXPECT_EQ (logins (), before);
    EXPECT_EQ (m_store->user ("anna")->last_login_at, last_login);
}

/* --- E-mail (design 15) ------------------------------------------------ */

TEST (Secrets, a_password_of_a_mail_account_is_sealed_with_a_key_of_its_own)
{
    char directory[] {"/tmp/gcse-key-XXXXXX"};
    ASSERT_NE (::mkdtemp (directory), nullptr);
    std::string path {std::string {directory} + "/mail.key"};

    /* Made the first time, this user's alone, and the same after. */
    auto key {mail_key (path)};
    ASSERT_TRUE (key);
    EXPECT_EQ (key->size (), 64u);
    struct stat status {};
    ASSERT_EQ (::stat (path.c_str (), &status), 0);
    EXPECT_EQ (status.st_mode & 0777, 0600u);
    EXPECT_EQ (mail_key (path), key);

    auto sealed {seal (*key, "smtp-lösenord")};
    EXPECT_EQ (sealed.find ("smtp"), std::string::npos);
    EXPECT_EQ (unseal (*key, sealed), "smtp-lösenord");
    /* Sealed twice, it is two different texts. */
    EXPECT_NE (seal (*key, "smtp-lösenord"), sealed);
    EXPECT_EQ (unseal (*key, seal (*key, "")), "");
    /* Another key, a changed box, or something that is none: nothing. */
    auto other {random_hex (32)};
    EXPECT_FALSE (unseal (other, sealed));
    auto changed {sealed};
    changed[60] = changed[60] == '0' ? '1' : '0';
    EXPECT_FALSE (unseal (*key, changed));
    EXPECT_FALSE (unseal (*key, sealed.substr (0, 40)));
    EXPECT_FALSE (unseal (*key, "inte hex"));
    EXPECT_FALSE (unseal ("kort", sealed));
    EXPECT_EQ (seal ("kort", "x"), "");

    /* A key that others can read is not used, nor one that is not a key. */
    ::chmod (path.c_str (), 0644);
    EXPECT_FALSE (mail_key (path));
    ::chmod (path.c_str (), 0600);
    EXPECT_EQ (mail_key (path), key);
    std::ofstream {path, std::ios::trunc} << "inte en nyckel, men lång nog för att se ut som en, nästan alltså\n";
    EXPECT_FALSE (mail_key (path));
    ::unlink (path.c_str ());
    /* A link is not followed. */
    ASSERT_EQ (::symlink ("/etc/passwd", path.c_str ()), 0);
    EXPECT_FALSE (mail_key (path));
    ::unlink (path.c_str ());
    ::rmdir (directory);
}

TEST (Mail, an_address_is_local_at_domain_and_nothing_else)
{
    for (const char* good :
         {"anna@kund.se", "anna.berg+faktura@ekonomi.kund.se", "x@a.b", "o'brien@exempel.com",
          "info@xn--kssn-roa.se"})
        EXPECT_TRUE (mail::valid_address (good)) << good;
    for (const char* bad :
         {"", "anna", "@kund.se", "anna@", "anna@kund", "anna@@kund.se", "an na@kund.se",
          "Anna <anna@kund.se>", "anna@kund.se>", "<anna@kund.se>", "anna@kund.se,b@c.se",
          "anna@kund.se\r\nBcc: x@y.se", "anna@kund.se\n", ".anna@kund.se", "anna.@kund.se",
          "an..na@kund.se", "anna@-kund.se", "anna@kund-.se", "anna@kund..se", "åsa@kund.se",
          "anna@kund.se.", "\"anna\"@kund.se", "anna@[127.0.0.1]"})
        EXPECT_FALSE (mail::valid_address (bad)) << bad;
    EXPECT_FALSE (mail::valid_address (std::string (65, 'a') + "@kund.se"));
    EXPECT_TRUE (mail::valid_address (std::string (64, 'a') + "@kund.se"));

    EXPECT_TRUE (mail::valid_host ("smtp.kund.se"));
    EXPECT_TRUE (mail::valid_host ("mail"));
    EXPECT_TRUE (mail::valid_host ("192.0.2.25"));
    for (const char* bad : {"", "smtp.kund.se/x", "smtp.kund.se:25", "user@smtp.kund.se",
                            "smtp kund.se", "[::1]", "smtp.kund.se?x", "smtp.kund.se#x", "-smtp.se"})
        EXPECT_FALSE (mail::valid_host (bad)) << bad;

    EXPECT_TRUE (mail::valid_utf8 ("Åkesson & Söner – 100 €"));
    EXPECT_FALSE (mail::valid_utf8 ("\xc3"));
    EXPECT_FALSE (mail::valid_utf8 ("\xc0\xaf"));         /* "/" in two bytes */
    EXPECT_FALSE (mail::valid_utf8 ("\xed\xa0\x80"));     /* a surrogate */
    EXPECT_FALSE (mail::valid_utf8 ("\xf4\x90\x80\x80")); /* past U+10FFFF */
}

TEST (Mail, a_header_is_encoded_in_words_that_are_never_too_long)
{
    EXPECT_EQ (mail::encode_header ("Balance report 2026"), "Balance report 2026");
    EXPECT_EQ (mail::encode_header ("Moms"), "Moms");
    /* What looks like an encoded word is encoded, so that it is read as
     * it was written. */
    EXPECT_EQ (mail::encode_header ("=?UTF-8?B?eA==?=").rfind ("=?UTF-8?B?", 0), 0u);
    EXPECT_NE (mail::encode_header ("=?UTF-8?B?eA==?="), "=?UTF-8?B?eA==?=");

    std::string swedish;
    for (int i = 0; i < 30; ++i)
        swedish += "åäö ";
    auto encoded {mail::encode_header (swedish)};
    std::istringstream lines {encoded};
    std::string line;
    int count {0};
    while (std::getline (lines, line))
    {
        if (!line.empty () && line.back () == '\r')
            line.pop_back ();
        if (count++)
        {
            ASSERT_EQ (line.front (), ' ') << line;
        }
        auto word {line.substr (line.front () == ' ' ? 1 : 0)};
        EXPECT_LE (word.size (), 75u) << word;
        EXPECT_EQ (word.rfind ("=?UTF-8?B?", 0), 0u) << word;
        EXPECT_TRUE (word.ends_with ("?=")) << word;
    }
    EXPECT_GT (count, 2);
    EXPECT_EQ (encoded.find_first_of ("\n"), encoded.find ("\r\n") + 1);
}

TEST (Mail, a_private_network_is_known_for_what_it_is)
{
    auto v4 {[] (const char* text)
             {
                 sockaddr_in address {};
                 address.sin_family = AF_INET;
                 ::inet_pton (AF_INET, text, &address.sin_addr);
                 return mail::private_address (reinterpret_cast<const sockaddr*> (&address));
             }};
    auto v6 {[] (const char* text)
             {
                 sockaddr_in6 address {};
                 address.sin6_family = AF_INET6;
                 ::inet_pton (AF_INET6, text, &address.sin6_addr);
                 return mail::private_address (reinterpret_cast<const sockaddr*> (&address));
             }};
    for (const char* text : {"127.0.0.1", "127.255.0.9", "10.1.2.3", "172.16.0.1", "172.31.255.255",
                             "192.168.1.10", "169.254.169.254", "100.64.0.1", "0.0.0.0",
                             "224.0.0.1", "255.255.255.255"})
        EXPECT_TRUE (v4 (text)) << text;
    for (const char* text : {"193.10.12.5", "172.32.0.1", "172.15.255.255", "8.8.8.8", "100.128.0.1",
                             "192.169.0.1"})
        EXPECT_FALSE (v4 (text)) << text;
    for (const char* text : {"::1", "::", "fc00::1", "fd12:3456::1", "fe80::1", "fec0::1", "ff02::1",
                             "::ffff:127.0.0.1", "::ffff:10.0.0.1", "64:ff9b::a00:1"})
        EXPECT_TRUE (v6 (text)) << text;
    for (const char* text : {"2001:db8::25", "2a00:1450:4010::1b", "::ffff:193.10.12.5"})
        EXPECT_FALSE (v6 (text)) << text;
    sockaddr unknown {};
    unknown.sa_family = AF_UNIX;
    EXPECT_TRUE (mail::private_address (&unknown));
}

TEST (Mail, an_account_and_a_message_are_checked_before_anything_is_sent)
{
    mail::Account account;
    account.host = "smtp.kund.se";
    account.from_address = "info@kund.se";
    EXPECT_FALSE (mail::check_account (account));
    auto refused {[&] (auto change)
                  {
                      auto other {account};
                      change (other);
                      auto problem {mail::check_account (other)};
                      return problem ? problem->code + " " + problem->field : std::string {};
                  }};
    EXPECT_EQ (refused ([] (auto& a) { a.security = "ssl"; }), "mail.security-invalid security");
    EXPECT_EQ (refused ([] (auto& a) { a.port = 70000; }), "mail.port-invalid port");
    EXPECT_EQ (refused ([] (auto& a) { a.password = std::string {"a\0b", 3}; }),
               "mail.password-invalid password");
    EXPECT_EQ (refused ([] (auto& a) { a.username = "a\tb"; }), "mail.username-invalid username");
    EXPECT_EQ (refused ([] (auto& a) { a.from_name = "A\x7f"; }), "mail.name-invalid from_name");
    EXPECT_EQ (refused ([] (auto& a) { a.from_name = "\xc3"; }), "mail.name-invalid from_name");
    EXPECT_EQ (refused ([] (auto& a) { a.signature = "A\x1b[31m"; }),
               "mail.signature-invalid signature");
    EXPECT_EQ (refused ([] (auto& a) { a.signature = "Rad ett\r\nRad två\tmed tab"; }), "");

    mail::Message message;
    message.to = {"anna@kund.se"};
    message.subject = "Rapport";
    EXPECT_FALSE (mail::check_message (message));
    message.attachments.push_back ({"Rapport.pdf", "application/pdf", "x"});
    EXPECT_FALSE (mail::check_message (message));
    message.attachments.back ().content_type = "application/pdf; name=x";
    EXPECT_EQ (mail::check_message (message)->code, "mail.attachment-invalid");
}

TEST_F (StoreTest, a_database_of_the_first_version_is_brought_to_the_latest)
{
    FILE_OF_SQLITE_ONLY ();
    active_user ("anna", true);
    m_store.reset ();
    sqlite3* db = nullptr;
    ASSERT_EQ (sqlite3_open (m_path.c_str (), &db), SQLITE_OK);
    ASSERT_EQ (sqlite3_exec (db, without_sign_in, nullptr, nullptr, nullptr),
               SQLITE_OK) << sqlite3_errmsg (db);
    ASSERT_EQ (sqlite3_exec (db,
                             "ALTER TABLE companies DROP COLUMN removed_at;"
                             "ALTER TABLE companies DROP COLUMN removed_by;"
                             "DROP TABLE mail_log; DROP TABLE mail_accounts;"
                             "ALTER TABLE users DROP COLUMN email; PRAGMA user_version = 1",
                             nullptr, nullptr, nullptr),
               SQLITE_OK) << sqlite3_errmsg (db);
    sqlite3_close (db);
    reopen ();
    /* What it had is there, and what is new can be used. */
    ASSERT_TRUE (m_store->user ("anna"));
    EXPECT_EQ (m_store->user ("anna")->email, "");
    EXPECT_TRUE (m_store->update_user ("anna", {.email = "anna@kund.se"}, cli));
    EXPECT_EQ (m_store->user ("anna")->email, "anna@kund.se");
    EXPECT_TRUE (m_store->sent_mail ({}).empty ());
    sqlite3* again = nullptr;
    ASSERT_EQ (sqlite3_open (m_path.c_str (), &again), SQLITE_OK);
    sqlite3_stmt* statement = nullptr;
    sqlite3_prepare_v2 (again, "PRAGMA user_version", -1, &statement, nullptr);
    ASSERT_EQ (sqlite3_step (statement), SQLITE_ROW);
    EXPECT_EQ (sqlite3_column_int (statement, 0), 9);
    sqlite3_finalize (statement);
    sqlite3_close (again);
    /* Nobody had a second factor, and nobody is asked for one. */
    EXPECT_FALSE (m_store->user ("anna")->two_factor);
    EXPECT_FALSE (m_store->two_factor_required ());
}

TEST_F (StoreTest, a_database_of_the_second_version_keeps_its_companies)
{
    FILE_OF_SQLITE_ONLY ();
    active_user ("anna", true);
    CompanyRecord company;
    company.id = std::string (32, 'c');
    company.slug = "abcdefabcdef";
    company.name = "Provbolaget AB";
    company.language = "sv";
    company.timezone = "Europe/Stockholm";
    company.storage_kind = "sqlite";
    company.storage_name = "book.gnucash";
    ASSERT_TRUE (m_store->add_company (company, "", "anna", cli));
    m_store.reset ();
    sqlite3* db = nullptr;
    ASSERT_EQ (sqlite3_open (m_path.c_str (), &db), SQLITE_OK);
    ASSERT_EQ (sqlite3_exec (db, without_sign_in, nullptr, nullptr, nullptr),
               SQLITE_OK) << sqlite3_errmsg (db);
    ASSERT_EQ (sqlite3_exec (db,
                             "ALTER TABLE companies DROP COLUMN removed_at;"
                             "ALTER TABLE companies DROP COLUMN removed_by;"
                             "PRAGMA user_version = 2",
                             nullptr, nullptr, nullptr),
               SQLITE_OK) << sqlite3_errmsg (db);
    sqlite3_close (db);
    reopen ();
    ASSERT_EQ (m_store->companies ().size (), 1u);
    EXPECT_EQ (m_store->companies ()[0].removed_at, 0);
    EXPECT_EQ (m_store->member_role ("anna", company.id), "administrator");
    EXPECT_TRUE (m_store->removed_companies ().empty ());
}

TEST_F (StoreTest, a_company_that_is_removed_is_nobodys_and_can_come_back)
{
    active_user ("anna", true);
    active_user ("bodil");
    CompanyRecord company;
    company.id = std::string (32, 'c');
    company.slug = "abcdefabcdef";
    company.name = "Provbolaget AB";
    company.language = "sv";
    company.timezone = "Europe/Stockholm";
    company.storage_kind = "sqlite";
    company.storage_name = "book.gnucash";
    ASSERT_TRUE (m_store->add_company (company, "key-1", "anna", cli));
    ASSERT_TRUE (m_store->set_member (company.id, "bodil", "clerk", cli));
    auto bound {m_store->create_api_key ("bodil", "Kassan", company.id, "", 0, cli)};
    auto whole {m_store->create_api_key ("bodil", "Allt", "", "", 0, cli)};
    ASSERT_TRUE (bound && whole);
    MailAccountRecord account;
    account.owner = company.id;
    account.host = "mail.example.se";
    account.port = 587;
    account.security = "starttls";
    account.from_address = "faktura@example.se";
    account.sealed_password = "sealed";
    ASSERT_TRUE (m_store->set_mail_account (account, false, cli));

    m_now += 60;
    auto removed {m_store->remove_company (company.id, {"anna", "browser", "req-7", ""})};
    ASSERT_TRUE (removed);
    EXPECT_EQ (removed->slug, company.slug);
    EXPECT_EQ (removed->removed_at, m_now);
    EXPECT_EQ (removed->removed_by, "anna");
    EXPECT_FALSE (m_store->company (company.id));
    EXPECT_FALSE (m_store->company_by_key ("key-1"));
    EXPECT_TRUE (m_store->companies ().empty ());
    EXPECT_TRUE (m_store->companies_of ("anna").empty ());
    EXPECT_FALSE (m_store->member_role ("bodil", company.id));
    EXPECT_FALSE (m_store->api_key_holder (bound->token));
    EXPECT_TRUE (m_store->api_key_holder (whole->token));
    EXPECT_FALSE (m_store->mail_account (company.id));
    ASSERT_EQ (m_store->removed_companies ().size (), 1u);
    EXPECT_EQ (m_store->removed_companies ()[0].removed_at, m_now);
    /* Nothing is done to it any more. */
    EXPECT_EQ (m_store->remove_company (company.id, cli).error ().code,
               "company.not-found");
    EXPECT_EQ (m_store->set_member (company.id, "bodil", "clerk", cli).error ().code,
               "company.not-found");
    EXPECT_EQ (m_store->set_mail_account (account, false, cli).error ().code,
               "company.not-found");
    EXPECT_EQ (m_store->create_api_key ("bodil", "Ny", company.id, "", 0, cli).error ().code,
               "company.not-found");
    /* The log says who did it, and who had been let in. */
    auto log {m_store->audit_log ({company.id, 1, 0})};
    ASSERT_EQ (log.size (), 1u);
    EXPECT_EQ (log[0].action, "company.removed");
    EXPECT_EQ (log[0].actor, "anna");
    auto detail {boost::json::parse (log[0].detail).as_object ()};
    EXPECT_EQ (detail.at ("name"), "Provbolaget AB");
    EXPECT_EQ (detail.at ("members"),
               (boost::json::value {{"anna", "administrator"}, {"bodil", "clerk"}}));

    /* A key to make companies with that was used for it makes another. */
    CompanyRecord other {company};
    other.id = std::string (32, 'd');
    other.slug = "bbbbbbbbbbbb";
    ASSERT_TRUE (m_store->add_company (other, "key-1", "", cli));
    /* The same books are taken in again, from another place. */
    company.slug = "cccccccccccc";
    auto back {m_store->add_company (company, "", "", cli)};
    ASSERT_TRUE (back);
    EXPECT_EQ (back->slug, "cccccccccccc");
    EXPECT_EQ (back->removed_at, 0);
    EXPECT_TRUE (m_store->members (company.id).empty ());
    EXPECT_FALSE (m_store->api_key_holder (bound->token));
    EXPECT_TRUE (m_store->removed_companies ().empty ());
    EXPECT_EQ (m_store->add_company (company, "", "", cli).error ().code,
               "company.exists");
}

TEST_F (StoreTest, a_user_may_have_an_address_for_invitations)
{
    auto made {m_store->create_user ("bodil", "Bodil", false, cli, "bodil@byran.se")};
    ASSERT_TRUE (made);
    EXPECT_EQ (made->email, "bodil@byran.se");
    auto wrong {m_store->create_user ("cecilia", "", false, cli, "cecilia@byran.se\r\nBcc: x@y.se")};
    ASSERT_FALSE (wrong);
    EXPECT_EQ (wrong.error ().code, "user.email-invalid");
    EXPECT_EQ (wrong.error ().field, "email");
    EXPECT_FALSE (m_store->user ("cecilia"));

    auto changed {m_store->update_user ("bodil", {.email = "bodil.b@byran.se"}, cli)};
    ASSERT_TRUE (changed);
    EXPECT_EQ (changed->email, "bodil.b@byran.se");
    EXPECT_EQ (m_store->update_user ("bodil", {.email = "inte en adress"}, cli).error ().code,
               "user.email-invalid");
    EXPECT_EQ (m_store->update_user ("bodil", {.email = ""}, cli)->email, "");
    auto log {m_store->audit_log ({"", 1, 0})};
    EXPECT_EQ (log[0].action, "user.changed");
    EXPECT_TRUE (boost::json::parse (log[0].detail).as_object ().at ("email").as_bool ());
    /* The address is not written in the log. */
    EXPECT_EQ (log[0].detail.find ("byran"), std::string::npos);
}

TEST_F (StoreTest, a_mail_account_is_kept_with_its_password_sealed)
{
    CompanyRecord company;
    company.id = std::string (32, 'c');
    company.slug = "abcdefabcdef";
    company.name = "Provbolaget AB";
    company.language = "sv";
    company.timezone = "Europe/Stockholm";
    company.storage_kind = "sqlite";
    company.storage_name = "book.gnucash";
    ASSERT_TRUE (m_store->add_company (company, "", "", cli));

    char directory[] {"/tmp/gcse-key-XXXXXX"};
    ASSERT_NE (::mkdtemp (directory), nullptr);
    auto key {*mail_key (std::string {directory} + "/mail.key")};
    std::string password {"det hemliga smtp-lösenordet"};

    MailAccountRecord account;
    account.owner = company.id;
    account.host = "smtp.provbolaget.se";
    account.port = 465;
    account.security = "tls";
    account.username = "info@provbolaget.se";
    account.sealed_password = seal (key, password);
    account.from_name = "Provbolaget AB";
    account.from_address = "info@provbolaget.se";
    account.signature = "Med vänlig hälsning";
    Actor admin {"anna", "browser", "req-9", "127.0.0.1"};
    auto set {m_store->set_mail_account (account, false, admin)};
    ASSERT_TRUE (set) << set.error ().detail;
    EXPECT_EQ (set->port, 465);
    EXPECT_EQ (set->updated_by, "anna");
    EXPECT_EQ (set->updated_at, m_now);
    EXPECT_EQ (unseal (key, set->sealed_password), password);
    EXPECT_FALSE (m_store->mail_account (""));

    /* Changed with the password kept as it was. */
    account.signature = "Hälsningar";
    account.sealed_password = "";
    auto kept {m_store->set_mail_account (account, true, admin)};
    ASSERT_TRUE (kept);
    EXPECT_EQ (kept->signature, "Hälsningar");
    EXPECT_EQ (unseal (key, kept->sealed_password), password);
    /* But not for another server, port, encryption or login: the password
     * would be told to a server it was not given for. */
    for (auto change : std::vector<std::function<void (MailAccountRecord&)>> {
             [] (MailAccountRecord& a) { a.host = "smtp.annan.se"; },
             [] (MailAccountRecord& a) { a.port = 587; },
             [] (MailAccountRecord& a) { a.security = "starttls"; },
             [] (MailAccountRecord& a) { a.username = "någon@annan.se"; }})
    {
        auto moved {account};
        change (moved);
        auto refused {m_store->set_mail_account (moved, true, admin)};
        ASSERT_FALSE (refused);
        EXPECT_EQ (refused.error ().code, "mail.password-required");
        EXPECT_EQ (refused.error ().field, "password");
    }
    EXPECT_EQ (m_store->mail_account (company.id)->host, "smtp.provbolaget.se");
    account.host = "smtp2.provbolaget.se";
    /* And without one. */
    auto none {m_store->set_mail_account (account, false, admin)};
    EXPECT_EQ (none->sealed_password, "");

    /* The server's account is another. */
    account.owner = "";
    account.from_address = "noreply@byran.se";
    ASSERT_TRUE (m_store->set_mail_account (account, false, cli));
    EXPECT_EQ (m_store->mail_account ("")->from_address, "noreply@byran.se");
    EXPECT_EQ (m_store->mail_account (company.id)->from_address, "info@provbolaget.se");

    account.owner = std::string (32, 'd');
    EXPECT_EQ (m_store->set_mail_account (account, false, cli).error ().code, "company.not-found");

    /* The log says what was set and whether a password was, never the
     * password; neither does anything else in the database. */
    auto log {m_store->audit_log ({company.id, 3, 0})};
    ASSERT_EQ (log.size (), 3u);
    EXPECT_EQ (log[2].action, "mail.account-set");
    auto detail {boost::json::parse (log[2].detail).as_object ()};
    EXPECT_EQ (detail.at ("host").as_string (), "smtp.provbolaget.se");
    EXPECT_EQ (detail.at ("password").as_string (), "set");
    EXPECT_EQ (boost::json::parse (log[1].detail).as_object ().at ("password").as_string (), "kept");
    EXPECT_EQ (boost::json::parse (log[0].detail).as_object ().at ("password").as_string (), "none");
    auto stored {everything_stored ()};
    EXPECT_EQ (stored.find (password), std::string::npos);
    EXPECT_EQ (stored.find (key), std::string::npos);

    ASSERT_TRUE (m_store->remove_mail_account (company.id, admin));
    EXPECT_FALSE (m_store->mail_account (company.id));
    EXPECT_EQ (m_store->remove_mail_account (company.id, admin).error ().code, "mail.no-account");
    EXPECT_EQ (m_store->audit_log ({company.id, 1, 0})[0].action, "mail.account-removed");
    ::unlink ((std::string {directory} + "/mail.key").c_str ());
    ::rmdir (directory);
}

TEST_F (StoreTest, what_was_sent_is_written_down_and_counted)
{
    SentMail mail;
    mail.owner = "c1";
    mail.sender = "anna";
    mail.to = {"kund@kund.se", "revisor@byran.se"};
    mail.subject = "Balansrapport för 2026";
    mail.attachments = {{"Balansrapport.pdf", 31337, std::string (64, 'e')}};
    mail.sent = true;
    mail.reply = "250 2.0.0 Ok: queued as 1";
    mail.message_id = "abc@provbolaget.se";
    mail.request_id = "req-1";
    auto first {m_store->record_mail (mail)};
    m_now += 1800;
    mail.sent = false;
    mail.code = "mail.refused";
    mail.reply = "550 5.1.1 User unknown";
    mail.attachments.clear ();
    auto second {m_store->record_mail (mail)};
    EXPECT_GT (second, first);
    m_now += 1800;
    mail.owner = "";
    mail.kind = "invitation";
    m_store->record_mail (mail);

    auto sent {m_store->sent_mail ({"c1", 100, 0})};
    ASSERT_EQ (sent.size (), 2u);
    EXPECT_EQ (sent[0].id, second);
    EXPECT_FALSE (sent[0].sent);
    EXPECT_EQ (sent[0].code, "mail.refused");
    EXPECT_TRUE (sent[1].sent);
    EXPECT_EQ (sent[1].to, (std::vector<std::string> {"kund@kund.se", "revisor@byran.se"}));
    ASSERT_EQ (sent[1].attachments.size (), 1u);
    EXPECT_EQ (sent[1].attachments[0].name, "Balansrapport.pdf");
    EXPECT_EQ (sent[1].attachments[0].size, 31337);
    EXPECT_EQ (sent[1].subject, "Balansrapport för 2026");
    EXPECT_EQ (sent[1].at, m_now - 3600);
    EXPECT_EQ (m_store->sent_mail ({"c1", 1, second}).front ().id, first);
    EXPECT_EQ (m_store->sent_mail ({"", 100, 0}).size (), 1u);
    EXPECT_EQ (m_store->sent_mail ({"", 100, 0})[0].kind, "invitation");

    /* The limit per hour counts what was tried, sent or not. */
    EXPECT_EQ (m_store->mail_count_since ("c1", m_now - 3600), 2);
    EXPECT_EQ (m_store->mail_count_since ("c1", m_now - 3599), 1);
    EXPECT_EQ (m_store->mail_count_since ("", m_now - 3600), 1);
    EXPECT_EQ (m_store->mail_count_since ("c2", 0), 0);
}

/* --- The second factor in the database ---------------------------------- */

TEST_F (StoreTest, a_database_of_the_third_version_keeps_its_sessions)
{
    FILE_OF_SQLITE_ONLY ();
    active_user ("anna", true);
    auto session {m_store->create_session ("anna", "Firefox", cli)};
    ASSERT_TRUE (session);
    m_store.reset ();
    sqlite3* db = nullptr;
    ASSERT_EQ (sqlite3_open (m_path.c_str (), &db), SQLITE_OK);
    ASSERT_EQ (sqlite3_exec (db, without_sign_in, nullptr, nullptr, nullptr),
               SQLITE_OK) << sqlite3_errmsg (db);
    ASSERT_EQ (sqlite3_exec (db, "PRAGMA user_version = 3", nullptr, nullptr, nullptr),
               SQLITE_OK);
    sqlite3_close (db);
    reopen ();
    auto holder {m_store->session_holder (session->token)};
    ASSERT_TRUE (holder);
    EXPECT_EQ (holder->session.via, "password");
    EXPECT_FALSE (holder->user.two_factor);
    EXPECT_FALSE (m_store->second_factor ("anna")->on);
}

TEST_F (StoreTest, a_second_factor_is_proved_before_it_is_one)
{
    active_user ("anna", true);
    const Actor anna {"anna", "browser", "", ""};
    EXPECT_FALSE (m_store->second_factor ("nobody"));
    EXPECT_FALSE (m_store->second_factor ("anna")->on);
    /* Nothing to prove yet. */
    EXPECT_EQ (m_store->enable_second_factor ("anna", 100, {"h1"}, "", anna)
                   .error ().code,
               "two-factor.setup-expired");
    ASSERT_TRUE (m_store->begin_second_factor ("anna", "sealed-one"));
    ASSERT_TRUE (m_store->begin_second_factor ("anna", "sealed-two"));
    auto pending {*m_store->second_factor ("anna")};
    EXPECT_FALSE (pending.on);
    EXPECT_EQ (pending.sealed_pending, "sealed-two");
    EXPECT_EQ (pending.pending_until, m_now + Store::pending_lifetime);
    EXPECT_FALSE (m_store->user ("anna")->two_factor);
    /* A secret that was shown and never proved is not one for ever. */
    m_now += Store::pending_lifetime;
    EXPECT_EQ (m_store->enable_second_factor ("anna", 100, {"h1"}, "", anna)
                   .error ().code,
               "two-factor.setup-expired");
    ASSERT_TRUE (m_store->begin_second_factor ("anna", "sealed-three"));

    /* Turning it on ends the user's other sessions, and only theirs. */
    active_user ("bob");
    auto here {*m_store->create_session ("anna", "Firefox", anna)};
    auto there {*m_store->create_session ("anna", "Safari", anna)};
    auto bobs {*m_store->create_session ("bob", "Chrome", cli)};
    auto ended {m_store->enable_second_factor ("anna", 100, {"h1", "h2", "h3"},
                                               here.session.handle, anna)};
    ASSERT_TRUE (ended) << ended.error ().code;
    EXPECT_EQ (*ended, std::vector<std::string> {there.session.handle});
    EXPECT_TRUE (m_store->session_holder (here.token));
    EXPECT_FALSE (m_store->session_holder (there.token));
    EXPECT_TRUE (m_store->session_holder (bobs.token));
    auto on {*m_store->second_factor ("anna")};
    EXPECT_TRUE (on.on);
    EXPECT_EQ (on.sealed_secret, "sealed-three");
    EXPECT_EQ (on.since, m_now);
    EXPECT_EQ (on.last_step, 100);
    EXPECT_EQ (on.recovery_left, 3);
    EXPECT_TRUE (on.sealed_pending.empty ());
    EXPECT_TRUE (m_store->user ("anna")->two_factor);
    EXPECT_TRUE (m_store->session_holder (here.token)->user.two_factor);
    EXPECT_FALSE (m_store->user ("bob")->two_factor);

    /* What is on is not begun or turned on again. */
    EXPECT_EQ (m_store->begin_second_factor ("anna", "sealed-four").error ().code,
               "two-factor.already-on");
    EXPECT_EQ (m_store->enable_second_factor ("anna", 200, {}, "", anna).error ().code,
               "two-factor.already-on");
    EXPECT_EQ (m_store->begin_second_factor ("nobody", "x").error ().code,
               "user.not-found");

    auto log {m_store->audit_log ()};
    ASSERT_FALSE (log.empty ());
    EXPECT_EQ (log[0].action, "two-factor.enabled");
    EXPECT_EQ (log[0].actor, "anna");
    EXPECT_EQ (log[0].target, "anna");
    EXPECT_EQ (log[0].detail, "{}");
}

TEST_F (StoreTest, a_code_is_taken_once_and_a_recovery_code_is_used_up)
{
    active_user ("anna", true);
    active_user ("bob");
    const Actor anna {"anna", "browser", "", ""};
    /* No factor, no step to note. */
    EXPECT_FALSE (m_store->accept_totp_step ("anna", 500));
    ASSERT_TRUE (m_store->begin_second_factor ("anna", "sealed"));
    ASSERT_TRUE (m_store->enable_second_factor ("anna", 500, {"h1", "h2"}, "", anna));

    /* The step that proved the secret, and the ones before it, are used. */
    EXPECT_FALSE (m_store->accept_totp_step ("anna", 500));
    EXPECT_FALSE (m_store->accept_totp_step ("anna", 499));
    EXPECT_TRUE (m_store->accept_totp_step ("anna", 501));
    EXPECT_FALSE (m_store->accept_totp_step ("anna", 501));
    EXPECT_TRUE (m_store->accept_totp_step ("anna", 503));
    EXPECT_FALSE (m_store->accept_totp_step ("anna", 502));
    EXPECT_EQ (m_store->second_factor ("anna")->last_step, 503);
    EXPECT_FALSE (m_store->accept_totp_step ("bob", 504));
    EXPECT_FALSE (m_store->accept_totp_step ("nobody", 504));

    /* A recovery code is its user's, and good once. */
    EXPECT_FALSE (m_store->use_recovery_code ("bob", "h1", cli));
    EXPECT_FALSE (m_store->use_recovery_code ("anna", "h9", cli));
    EXPECT_EQ (m_store->use_recovery_code ("anna", "h1", {"", "browser", "r-1", ""}), 1);
    EXPECT_FALSE (m_store->use_recovery_code ("anna", "h1", cli));
    EXPECT_EQ (m_store->second_factor ("anna")->recovery_left, 1);
    auto log {m_store->audit_log ()};
    EXPECT_EQ (log[0].action, "two-factor.recovery-used");
    EXPECT_EQ (log[0].actor, "anna");
    EXPECT_EQ (log[0].detail, R"({"left":1})");
    EXPECT_EQ (log[0].request_id, "r-1");

    /* A new set voids the old one. */
    ASSERT_TRUE (m_store->replace_recovery_codes ("anna", {"n1", "n2", "n3"}, anna));
    EXPECT_EQ (m_store->second_factor ("anna")->recovery_left, 3);
    EXPECT_FALSE (m_store->use_recovery_code ("anna", "h2", cli));
    EXPECT_EQ (m_store->use_recovery_code ("anna", "n3", cli), 2);
    EXPECT_EQ (m_store->replace_recovery_codes ("bob", {"x"}, cli).error ().code,
               "two-factor.not-on");
    EXPECT_EQ (m_store->audit_log ()[1].action, "two-factor.recovery-codes");
}

TEST_F (StoreTest, a_second_factor_is_turned_off_by_its_user_or_reset_for_them)
{
    active_user ("anna", true);
    active_user ("bob");
    const Actor anna {"anna", "browser", "", ""};
    const Actor bob {"bob", "browser", "", ""};
    EXPECT_EQ (m_store->disable_second_factor ("bob", false, bob).error ().code,
               "two-factor.not-on");
    EXPECT_EQ (m_store->disable_second_factor ("nobody", true, anna).error ().code,
               "user.not-found");
    ASSERT_TRUE (m_store->begin_second_factor ("bob", "sealed"));
    ASSERT_TRUE (m_store->enable_second_factor ("bob", 500, {"h1", "h2"}, "", bob));
    auto session {*m_store->create_session ("bob", "Firefox", bob)};

    /* By the user: it is off, and they stay signed in. */
    auto off {m_store->disable_second_factor ("bob", false, bob)};
    ASSERT_TRUE (off) << off.error ().code;
    EXPECT_TRUE (off->empty ());
    EXPECT_TRUE (m_store->session_holder (session.token));
    auto factor {*m_store->second_factor ("bob")};
    EXPECT_FALSE (factor.on);
    EXPECT_TRUE (factor.sealed_secret.empty ());
    EXPECT_EQ (factor.last_step, 0);
    EXPECT_EQ (factor.recovery_left, 0);
    EXPECT_FALSE (m_store->use_recovery_code ("bob", "h1", cli));
    EXPECT_EQ (m_store->audit_log ()[0].action, "two-factor.disabled");

    /* For the user: whatever was signed in as them is signed in no more.
     * The password is as it was. */
    ASSERT_TRUE (m_store->begin_second_factor ("bob", "sealed-again"));
    ASSERT_TRUE (m_store->enable_second_factor ("bob", 600, {"k1"},
                                                session.session.handle, bob));
    auto reset {m_store->disable_second_factor ("bob", true, anna)};
    ASSERT_TRUE (reset) << reset.error ().code;
    EXPECT_EQ (*reset, std::vector<std::string> {session.session.handle});
    EXPECT_FALSE (m_store->session_holder (session.token));
    EXPECT_FALSE (m_store->user ("bob")->two_factor);
    EXPECT_TRUE (m_store->password_hash ("bob"));
    auto log {m_store->audit_log ()};
    EXPECT_EQ (log[0].action, "two-factor.reset");
    EXPECT_EQ (log[0].actor, "anna");
    EXPECT_EQ (log[0].target, "bob");
}

TEST_F (StoreTest, a_link_to_choose_a_password_leaves_the_second_factor_on)
{
    active_user ("anna", true);
    const Actor anna {"anna", "browser", "", ""};
    ASSERT_TRUE (m_store->begin_second_factor ("anna", "sealed"));
    ASSERT_TRUE (m_store->enable_second_factor ("anna", 500, {"h1"}, "", anna));
    auto link {*m_store->create_password_link ("anna", cli)};
    ASSERT_TRUE (m_store->use_password_link (link.token, *hash_password ("nytt långt lösenord"),
                                             {"", "link", "", ""}));
    /* A link would otherwise be a way around the factor. */
    auto factor {*m_store->second_factor ("anna")};
    EXPECT_TRUE (factor.on);
    EXPECT_EQ (factor.sealed_secret, "sealed");
    EXPECT_EQ (factor.last_step, 500);
    EXPECT_EQ (factor.recovery_left, 1);
    ASSERT_TRUE (m_store->set_password ("anna", *hash_password ("ännu ett långt lösenord"),
                                        anna));
    EXPECT_TRUE (m_store->user ("anna")->two_factor);
}

TEST_F (StoreTest, an_organisation_asks_for_a_second_factor_or_not)
{
    active_user ("anna", true);
    const Actor anna {"anna", "browser", "", ""};
    EXPECT_FALSE (m_store->two_factor_required ());
    auto before {m_store->audit_log ().size ()};
    m_store->set_two_factor_required (false, anna);
    EXPECT_EQ (m_store->audit_log ().size (), before) << "nothing changed, nothing logged";
    m_store->set_two_factor_required (true, anna);
    EXPECT_TRUE (m_store->two_factor_required ());
    auto log {m_store->audit_log ()};
    EXPECT_EQ (log[0].action, "sign-in.settings-changed");
    EXPECT_EQ (log[0].detail, R"({"two_factor_required":true})");
    reopen ();
    EXPECT_TRUE (m_store->two_factor_required ());

    /* A stream of a session that has yet to turn a factor on is not
     * listened to; one of a key is. */
    CompanyRecord company;
    company.id = std::string (32, 'c');
    company.slug = "abcdefabcdef";
    company.name = "Provbolaget AB";
    company.language = "sv";
    company.timezone = "Europe/Stockholm";
    company.storage_kind = "sqlite";
    company.storage_name = "book.gnucash";
    ASSERT_TRUE (m_store->add_company (company, "", "anna", cli));
    auto session {*m_store->create_session ("anna", "Firefox", anna)};
    auto key {*m_store->create_api_key ("anna", "Skript", "", "", 0, anna)};
    EXPECT_FALSE (m_store->still_listens ({"anna", session.session.handle, "", company.id}));
    EXPECT_TRUE (m_store->still_listens ({"anna", "", key.key.id, company.id}));
    ASSERT_TRUE (m_store->begin_second_factor ("anna", "sealed"));
    ASSERT_TRUE (m_store->enable_second_factor ("anna", 500, {"h1"},
                                                session.session.handle, anna));
    EXPECT_TRUE (m_store->still_listens ({"anna", session.session.handle, "", company.id}));
    m_store->set_two_factor_required (false, anna);
    EXPECT_FALSE (m_store->two_factor_required ());
}

/* --- Sign-in services (design 22, section 3) ----------------------------- */

namespace
{

namespace json = boost::json;

/* A key as a sign-in service has one: it signs tokens, and says what its
 * public half is. */
struct ServiceKey
{
    EVP_PKEY* key = nullptr;
    std::string kid;
    std::string algorithm;

    static ServiceKey rsa (const std::string& kid, size_t bits = 2048)
    {
        return {EVP_RSA_gen (bits), kid, "RS256"};
    }
    static ServiceKey ec (const std::string& kid)
    {
        return {EVP_EC_gen ("P-256"), kid, "ES256"};
    }

    std::string number (const char* name, int width = 0) const
    {
        BIGNUM* value {nullptr};
        EXPECT_EQ (EVP_PKEY_get_bn_param (key, name, &value), 1);
        std::string bytes (width ? width : BN_num_bytes (value), '\0');
        BN_bn2binpad (value, reinterpret_cast<unsigned char*> (bytes.data ()),
                      static_cast<int> (bytes.size ()));
        BN_free (value);
        return bytes;
    }

    json::object jwk () const
    {
        json::object out {{"kid", kid}, {"use", "sig"}};
        if (algorithm == "RS256")
        {
            out["kty"] = "RSA";
            out["n"] = oidc::base64url (number (OSSL_PKEY_PARAM_RSA_N));
            out["e"] = oidc::base64url (number (OSSL_PKEY_PARAM_RSA_E));
        }
        else
        {
            out["kty"] = "EC";
            out["crv"] = "P-256";
            out["x"] = oidc::base64url (number (OSSL_PKEY_PARAM_EC_PUB_X, 32));
            out["y"] = oidc::base64url (number (OSSL_PKEY_PARAM_EC_PUB_Y, 32));
        }
        return out;
    }

    /* The signature as a token has it. */
    std::string sign (const std::string& text) const
    {
        EVP_MD_CTX* context {EVP_MD_CTX_new ()};
        EXPECT_EQ (EVP_DigestSignInit (context, nullptr, EVP_sha256 (), nullptr, key), 1);
        size_t length {0};
        auto data {reinterpret_cast<const unsigned char*> (text.data ())};
        EXPECT_EQ (EVP_DigestSign (context, nullptr, &length, data, text.size ()), 1);
        std::string signature (length, '\0');
        EXPECT_EQ (EVP_DigestSign (context,
                                   reinterpret_cast<unsigned char*> (signature.data ()),
                                   &length, data, text.size ()), 1);
        signature.resize (length);
        EVP_MD_CTX_free (context);
        if (algorithm == "RS256")
            return signature;
        auto der {reinterpret_cast<const unsigned char*> (signature.data ())};
        auto both {d2i_ECDSA_SIG (nullptr, &der, static_cast<long> (signature.size ()))};
        std::string raw (64, '\0');
        BN_bn2binpad (ECDSA_SIG_get0_r (both),
                      reinterpret_cast<unsigned char*> (raw.data ()), 32);
        BN_bn2binpad (ECDSA_SIG_get0_s (both),
                      reinterpret_cast<unsigned char*> (raw.data ()) + 32, 32);
        ECDSA_SIG_free (both);
        return raw;
    }

    std::string token (const json::object& payload, json::object header = {}) const
    {
        if (!header.contains ("alg"))
            header["alg"] = algorithm;
        if (!header.contains ("kid") && !kid.empty ())
            header["kid"] = kid;
        auto text {oidc::base64url (json::serialize (header)) + "." +
                   oidc::base64url (json::serialize (payload))};
        return text + "." + oidc::base64url (sign (text));
    }
};

std::string
set_of (std::initializer_list<json::object> keys)
{
    json::array list;
    for (const auto& key : keys)
        list.push_back (key);
    return json::serialize (json::object {{"keys", list}});
}

const std::string the_issuer {"https://login.example.test/realm"};
const int64_t the_time {1796601600};

json::object
good_payload ()
{
    return {{"iss", the_issuer},
            {"aud", "gcse"},
            {"sub", "user-17"},
            {"exp", the_time + 300},
            {"iat", the_time - 5},
            {"nonce", "the-nonce"},
            {"email", "eva@example.test"},
            {"email_verified", true},
            {"name", "Eva Ek"}};
}

const oidc::Expected the_expected {the_issuer, "gcse", "the-nonce", the_time};

std::string
why_not (const std::string& token, const oidc::Keys& keys,
         const oidc::Expected& expected = the_expected)
{
    auto claims {oidc::check_id_token (token, keys, expected)};
    return claims ? "taken" : claims.error ().code;
}

} // namespace

TEST (Oidc, base64_for_addresses_is_written_and_read_strictly)
{
    for (const std::string bytes : {"", "f", "fo", "foo", "foob", "fooba", "foobar"})
    {
        auto text {oidc::base64url (bytes)};
        EXPECT_EQ (text.find ('='), std::string::npos);
        EXPECT_EQ (oidc::from_base64url (text), bytes) << text;
    }
    EXPECT_EQ (oidc::base64url (std::string {"\xfb\xff\xbe", 3}), "-_--");
    EXPECT_EQ (oidc::from_base64url ("-_--"), (std::string {"\xfb\xff\xbe", 3}));
    /* Not the ordinary alphabet, not padded, not a length that cannot
     * be, and not two texts for one value. */
    for (const char* wrong : {"+/++", "Zg==", "Z", "Zm9vY", "Zh", "Zm9 v"})
        EXPECT_FALSE (oidc::from_base64url (wrong)) << wrong;
}

TEST (Oidc, an_issuer_is_an_https_address_and_nothing_more)
{
    for (const char* good : {"https://login.example.test", "https://login.example.test/",
                             "https://login.example.test:8443/realms/a",
                             "https://[2001:db8::1]:8443/a", "https://127.0.0.1:9000"})
        EXPECT_TRUE (oidc::issuer_address (good)) << good;
    for (const char* bad :
         {"", "http://login.example.test", "https://", "https:///a",
          "https://user@login.example.test", "https://login.example.test/a?b=c",
          "https://login.example.test/#a", "https://login.example.test/a b",
          "https://login.example.test:port", "https://login.example.test:123456",
          "ftp://login.example.test", "https://login.example.test/\n"})
        EXPECT_FALSE (oidc::issuer_address (bad)) << bad;
    EXPECT_TRUE (oidc::https_address ("https://login.example.test/auth?tenant=a"));
    EXPECT_FALSE (oidc::https_address ("http://login.example.test/auth?tenant=a"));
    EXPECT_EQ (oidc::description_address ("https://a.test"),
               "https://a.test/.well-known/openid-configuration");
    EXPECT_EQ (oidc::description_address ("https://a.test/b/"),
               "https://a.test/b/.well-known/openid-configuration");
}

TEST (Oidc, a_description_is_that_of_the_issuer_that_was_asked)
{
    json::object said {{"issuer", the_issuer},
                       {"authorization_endpoint", the_issuer + "/auth?x=1"},
                       {"token_endpoint", the_issuer + "/token"},
                       {"jwks_uri", the_issuer + "/keys"}};
    auto read {oidc::read_description (json::serialize (said), the_issuer)};
    ASSERT_TRUE (read) << read.error ().detail;
    EXPECT_EQ (read->token_endpoint, the_issuer + "/token");
    EXPECT_TRUE (read->basic);

    /* Another issuer's description, however alike. */
    EXPECT_FALSE (oidc::read_description (json::serialize (said), the_issuer + "/"));
    EXPECT_FALSE (oidc::read_description ("[]", the_issuer));
    EXPECT_FALSE (oidc::read_description ("not json", the_issuer));
    /* Nowhere but https, for the browser or for the gateway. */
    for (const char* name : {"authorization_endpoint", "token_endpoint", "jwks_uri"})
    {
        auto other {said};
        other[name] = "http://login.example.test/x";
        EXPECT_FALSE (oidc::read_description (json::serialize (other), the_issuer))
            << name;
        other.erase (name);
        EXPECT_FALSE (oidc::read_description (json::serialize (other), the_issuer))
            << name;
    }
    said["token_endpoint_auth_methods_supported"] = json::array {"client_secret_post"};
    read = oidc::read_description (json::serialize (said), the_issuer);
    ASSERT_TRUE (read);
    EXPECT_FALSE (read->basic);
    said["token_endpoint_auth_methods_supported"] = json::array {"private_key_jwt"};
    EXPECT_FALSE (oidc::read_description (json::serialize (said), the_issuer));
}

TEST (Oidc, the_challenge_and_the_address_are_as_the_specifications_say)
{
    /* RFC 7636, appendix B. */
    EXPECT_EQ (oidc::challenge_of ("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk"),
               "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM");
    oidc::Description service {the_issuer, the_issuer + "/auth", the_issuer + "/token",
                               the_issuer + "/keys", true};
    auto address {oidc::authorization_address (service, "a client&id",
                                               "https://books.example.test/sign-in/x/callback",
                                               "st", "no", "ch")};
    EXPECT_EQ (address,
               the_issuer + "/auth?response_type=code&scope=openid%20email%20profile"
               "&client_id=a%20client%26id&redirect_uri=https%3A%2F%2Fbooks.example.test"
               "%2Fsign-in%2Fx%2Fcallback&state=st&nonce=no&code_challenge=ch"
               "&code_challenge_method=S256");
    service.authorization_endpoint += "?tenant=a";
    EXPECT_NE (oidc::authorization_address (service, "c", "r", "s", "n", "h")
                   .find ("/auth?tenant=a&response_type=code"),
               std::string::npos);
}

TEST (Oidc, only_keys_that_sign_and_are_long_enough_are_keys)
{
    auto rsa {ServiceKey::rsa ("r1")}, ec {ServiceKey::ec ("e1")};
    auto small {ServiceKey::rsa ("small", 1024)};
    auto for_secrecy {ec.jwk ()};
    for_secrecy["kid"] = "enc";
    for_secrecy["use"] = "enc";
    auto for_another {rsa.jwk ()};
    for_another["kid"] = "ps";
    for_another["alg"] = "PS256";
    auto off_the_curve {ec.jwk ()};
    off_the_curve["kid"] = "off";
    off_the_curve["y"] = off_the_curve["x"];
    auto read {oidc::Keys::read (set_of ({rsa.jwk (), ec.jwk (), small.jwk (),
                                         for_secrecy, for_another, off_the_curve,
                                         {{"kty", "oct"}, {"kid", "sym"}, {"k", "AAAA"}}}))};
    ASSERT_TRUE (read) << read.error ().detail;
    EXPECT_EQ (read->size (), 2U);
    EXPECT_TRUE (read->has ("r1"));
    EXPECT_TRUE (read->has ("e1"));
    for (const char* left_out : {"small", "enc", "ps", "off", "sym"})
        EXPECT_FALSE (read->has (left_out)) << left_out;
    EXPECT_FALSE (oidc::Keys::read ("{}"));
    EXPECT_FALSE (oidc::Keys::read ("nothing"));
    ASSERT_TRUE (oidc::Keys::read (R"({"keys": []})"));
    for (auto* key : {rsa.key, ec.key, small.key})
        EVP_PKEY_free (key);
}

TEST (Oidc, a_token_of_the_service_about_this_sign_in_is_taken)
{
    auto rsa {ServiceKey::rsa ("r1")}, ec {ServiceKey::ec ("e1")};
    auto keys {oidc::Keys::read (set_of ({rsa.jwk (), ec.jwk ()}))};
    ASSERT_TRUE (keys);
    for (const auto* key : {&rsa, &ec})
    {
        auto token {key->token (good_payload ())};
        EXPECT_EQ (oidc::key_id (token), key->kid);
        auto claims {oidc::check_id_token (token, *keys, the_expected)};
        ASSERT_TRUE (claims) << claims.error ().code << ": " << claims.error ().detail;
        EXPECT_EQ (claims->subject, "user-17");
        EXPECT_EQ (claims->email, "eva@example.test");
        EXPECT_TRUE (claims->email_verified);
        EXPECT_EQ (claims->name, "Eva Ek");
    }
    /* More than one audience, with the party that it was made for; times
     * with decimals; a clock that is a little off. */
    auto payload {good_payload ()};
    payload["aud"] = json::array {"other", "gcse"};
    payload["azp"] = "gcse";
    payload["exp"] = static_cast<double> (the_time) - 30.5;
    payload["iat"] = static_cast<double> (the_time) + 30.5;
    EXPECT_EQ (why_not (rsa.token (payload), *keys), "taken");
    /* Verified is the word true. */
    payload = good_payload ();
    payload["email_verified"] = "true";
    auto claims {oidc::check_id_token (ec.token (payload), *keys, the_expected)};
    ASSERT_TRUE (claims);
    EXPECT_FALSE (claims->email_verified);
    /* Without the id of a key, when no other key could be meant. */
    auto alone {oidc::Keys::read (set_of ({rsa.jwk ()}))};
    ASSERT_TRUE (alone);
    /* An id that is no text is no id, and no token of ours. */
    EXPECT_EQ (why_not (rsa.token (good_payload (), {{"kid", nullptr}}), *alone),
               "token.shape");
    EXPECT_EQ (why_not (rsa.token (good_payload (), {{"kid", 1}}), *alone),
               "token.shape");
    ServiceKey nameless {rsa.key, "", "RS256"};
    EXPECT_EQ (why_not (nameless.token (good_payload ()), *alone), "taken");
    for (auto* key : {rsa.key, ec.key})
        EVP_PKEY_free (key);
}

TEST (Oidc, a_token_is_refused_for_each_thing_that_is_wrong_with_it)
{
    auto rsa {ServiceKey::rsa ("r1")}, ec {ServiceKey::ec ("e1")};
    auto other_rsa {ServiceKey::rsa ("r1")}, other_ec {ServiceKey::ec ("e1")};
    auto second {ServiceKey::rsa ("r2")};
    auto keys {oidc::Keys::read (set_of ({rsa.jwk (), ec.jwk (), second.jwk ()}))};
    ASSERT_TRUE (keys);
    auto good {rsa.token (good_payload ())};
    ASSERT_EQ (why_not (good, *keys), "taken");

    /* Not a token. */
    EXPECT_EQ (why_not ("", *keys), "token.shape");
    EXPECT_EQ (why_not ("a.b", *keys), "token.shape");
    EXPECT_EQ (why_not (good + ".x", *keys), "token.shape");
    EXPECT_EQ (why_not ("!!!." + good.substr (good.find ('.') + 1), *keys), "token.shape");
    EXPECT_EQ (why_not (oidc::base64url ("[]") + good.substr (good.find ('.')), *keys),
               "token.shape");
    EXPECT_EQ (why_not (good + std::string (oidc::longest_token, 'A'), *keys),
               "token.shape");
    EXPECT_EQ (why_not (rsa.token (good_payload (), {{"crit", json::array {"x"}}}), *keys),
               "token.shape");

    /* No signature at all, because the header says that none is needed. */
    auto unsigned_text {oidc::base64url (R"({"alg":"none"})") + "." +
                        oidc::base64url (json::serialize (good_payload ()))};
    EXPECT_EQ (why_not (unsigned_text + ".", *keys), "token.algorithm");
    EXPECT_EQ (why_not (rsa.token (good_payload (), {{"alg", "none"}}), *keys),
               "token.algorithm");
    /* "Signed" with what everybody knows: the public key as the key of a
     * symmetric algorithm. */
    {
        auto text {oidc::base64url (R"({"alg":"HS256","kid":"r1"})") + "." +
                   oidc::base64url (json::serialize (good_payload ()))};
        auto known {rsa.number (OSSL_PKEY_PARAM_RSA_N)};
        unsigned char mac[EVP_MAX_MD_SIZE];
        unsigned int length {0};
        HMAC (EVP_sha256 (), known.data (), static_cast<int> (known.size ()),
              reinterpret_cast<const unsigned char*> (text.data ()), text.size (), mac,
              &length);
        EXPECT_EQ (why_not (text + "." +
                                oidc::base64url (std::string {
                                    reinterpret_cast<const char*> (mac), length}),
                            *keys),
                   "token.algorithm");
    }
    for (const char* algorithm : {"RS384", "PS256", "ES384", "HS512", ""})
        EXPECT_EQ (why_not (rsa.token (good_payload (), {{"alg", algorithm}}), *keys),
                   "token.algorithm") << algorithm;
    EXPECT_EQ (why_not (rsa.token (good_payload (), {{"alg", 256}}), *keys),
               "token.algorithm");

    /* The key: one that the service does not have, one of the other kind
     * than the header says, and none named where two could be meant. */
    EXPECT_EQ (why_not (rsa.token (good_payload (), {{"kid", "r9"}}), *keys), "token.key");
    EXPECT_EQ (why_not (rsa.token (good_payload (), {{"kid", "e1"}}), *keys), "token.key");
    EXPECT_EQ (why_not (ec.token (good_payload (), {{"alg", "RS256"}}), *keys),
               "token.key");
    ServiceKey nameless {rsa.key, "", "RS256"};
    EXPECT_EQ (why_not (nameless.token (good_payload ()), *keys), "token.key");

    /* The signature: somebody else's key with the same name, and a token
     * that was changed after it was signed. */
    EXPECT_EQ (why_not (other_rsa.token (good_payload ()), *keys), "token.signature");
    EXPECT_EQ (why_not (other_ec.token (good_payload ()), *keys), "token.signature");
    {
        auto first {good.find ('.')}, last {good.rfind ('.')};
        auto payload {good_payload ()};
        payload["sub"] = "administrator";
        EXPECT_EQ (why_not (good.substr (0, first + 1) +
                                oidc::base64url (json::serialize (payload)) +
                                good.substr (last),
                            *keys),
                   "token.signature");
        EXPECT_EQ (why_not (good.substr (0, last + 1) + "AAAA", *keys),
                   "token.signature");
        EXPECT_EQ (why_not (good.substr (0, last + 1), *keys), "token.signature");
    }
    /* An ECDSA signature of the wrong length, or as DER. */
    {
        auto token {ec.token (good_payload ())};
        auto last {token.rfind ('.')};
        auto raw {*oidc::from_base64url (token.substr (last + 1))};
        ASSERT_EQ (raw.size (), 64U);
        EXPECT_EQ (why_not (token.substr (0, last + 1) +
                                oidc::base64url (raw.substr (0, 63)),
                            *keys),
                   "token.signature");
        EXPECT_EQ (why_not (token.substr (0, last + 1) +
                                oidc::base64url ("\x30\x44\x02\x20" + raw),
                            *keys),
                   "token.signature");
    }

    /* What it says. */
    auto with {[] (const char* name, auto&& said)
               {
                   json::value value (std::forward<decltype (said)> (said));
                   auto payload {good_payload ()};
                   if (value.is_null ())
                       payload.erase (name);
                   else
                       payload[name] = std::move (value);
                   return payload;
               }};
    EXPECT_EQ (why_not (rsa.token (with ("iss", the_issuer + "/")), *keys),
               "token.issuer");
    EXPECT_EQ (why_not (rsa.token (with ("iss", nullptr)), *keys), "token.issuer");
    EXPECT_EQ (why_not (ec.token (with ("aud", "another-client")), *keys),
               "token.audience");
    EXPECT_EQ (why_not (ec.token (with ("aud", nullptr)), *keys), "token.audience");
    EXPECT_EQ (why_not (ec.token (with ("aud", json::array {"gcse", "other"})), *keys),
               "token.audience");
    EXPECT_EQ (why_not (ec.token (with ("azp", "other")), *keys), "token.audience");
    EXPECT_EQ (why_not (rsa.token (with ("exp", the_time - 61)), *keys), "token.expired");
    EXPECT_EQ (why_not (rsa.token (with ("exp", nullptr)), *keys), "token.expired");
    EXPECT_EQ (why_not (rsa.token (with ("exp", "tomorrow")), *keys), "token.expired");
    EXPECT_EQ (why_not (rsa.token (with ("iat", the_time + 61)), *keys), "token.future");
    EXPECT_EQ (why_not (rsa.token (with ("nbf", the_time + 3600)), *keys), "token.future");
    EXPECT_EQ (why_not (rsa.token (with ("iat", "now")), *keys), "token.future");
    EXPECT_EQ (why_not (ec.token (with ("nonce", "another-nonce")), *keys), "token.nonce");
    EXPECT_EQ (why_not (ec.token (with ("nonce", nullptr)), *keys), "token.nonce");
    EXPECT_EQ (why_not (ec.token (with ("nonce", "the-nonce-and-more")), *keys),
               "token.nonce");
    auto nothing_begun {the_expected};
    nothing_begun.nonce.clear ();
    EXPECT_EQ (why_not (ec.token (with ("nonce", "")), *keys, nothing_begun),
               "token.nonce");
    EXPECT_EQ (why_not (ec.token (with ("sub", nullptr)), *keys), "token.subject");
    EXPECT_EQ (why_not (ec.token (with ("sub", "")), *keys), "token.subject");
    EXPECT_EQ (why_not (ec.token (with ("sub", std::string (256, 'a'))), *keys),
               "token.subject");
    EXPECT_EQ (why_not (ec.token (with ("sub", 17)), *keys), "token.subject");
    /* For another client of the same service. */
    auto another {the_expected};
    another.client_id = "another-client";
    EXPECT_EQ (why_not (good, *keys, another), "token.audience");
    for (auto* key : {rsa.key, ec.key, other_rsa.key, other_ec.key, second.key})
        EVP_PKEY_free (key);
}

namespace
{

SignInService
a_service (const std::string& id)
{
    SignInService service;
    service.id = id;
    service.name = "Byråns inloggning";
    service.issuer = "https://login.example.test/" + id;
    service.client_id = "gcse";
    service.sealed_secret = "sealed-" + id;
    return service;
}

Identity
somebody (const std::string& service, const std::string& subject,
          const std::string& email = "", bool verified = false)
{
    return {service, subject, email, verified, "Eva Ek"};
}

} // namespace

TEST_F (StoreTest, a_sign_in_service_is_entered_changed_and_taken_away)
{
    auto added {m_store->add_sign_in_service (a_service ("byran"), cli)};
    ASSERT_TRUE (added) << added.error ().detail;
    EXPECT_TRUE (added->enabled);
    EXPECT_FALSE (added->trust_email);
    EXPECT_FALSE (added->create_users);
    EXPECT_EQ (added->users, 0);
    EXPECT_EQ (m_store->add_sign_in_service (a_service ("byran"), cli).error ().code,
               "sign-in-service.exists");
    for (const char* id : {"", "a", "Byran", "-byran", "byran-", "by ran", "by/ran",
                           "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"})
    {
        EXPECT_FALSE (valid_service_id (id)) << id;
        EXPECT_EQ (m_store->add_sign_in_service (a_service (id), cli).error ().code,
                   "sign-in-service.invalid") << id;
    }
    for (auto spoil : std::initializer_list<std::function<void (SignInService&)>> {
             [] (SignInService& s) { s.name.clear (); },
             [] (SignInService& s) { s.name = std::string (61, 'a'); },
             [] (SignInService& s) { s.name = "a\nb"; },
             [] (SignInService& s) { s.issuer.clear (); },
             [] (SignInService& s) { s.client_id.clear (); },
             [] (SignInService& s) { s.sealed_secret.clear (); }})
    {
        auto service {a_service ("annan")};
        spoil (service);
        EXPECT_EQ (m_store->add_sign_in_service (service, cli).error ().code,
                   "sign-in-service.invalid");
    }

    SignInServiceChange change;
    change.name = "Ny knapp";
    change.trust_email = true;
    auto changed {m_store->change_sign_in_service ("byran", change, cli)};
    ASSERT_TRUE (changed) << changed.error ().detail;
    EXPECT_EQ (changed->name, "Ny knapp");
    EXPECT_TRUE (changed->trust_email);
    EXPECT_EQ (changed->sealed_secret, "sealed-byran");
    /* The secret is the issuer's that it was entered for. */
    change = {};
    change.issuer = "https://other.example.test";
    EXPECT_EQ (m_store->change_sign_in_service ("byran", change, cli).error ().code,
               "sign-in-service.secret-required");
    change.sealed_secret = "sealed-anew";
    ASSERT_TRUE (m_store->change_sign_in_service ("byran", change, cli));
    EXPECT_EQ (m_store->sign_in_service ("byran")->sealed_secret, "sealed-anew");
    EXPECT_EQ (m_store->change_sign_in_service ("ingen", change, cli).error ().code,
               "sign-in-service.not-found");

    /* So many and no more. */
    for (int i = 1; i < Store::most_sign_in_services; ++i)
        ASSERT_TRUE (m_store->add_sign_in_service (a_service ("s" + std::to_string (i)),
                                                   cli));
    EXPECT_EQ (m_store->add_sign_in_service (a_service ("en-till"), cli).error ().code,
               "sign-in-service.limit");
    EXPECT_EQ (m_store->sign_in_services ().size (),
               static_cast<size_t> (Store::most_sign_in_services));

    ASSERT_TRUE (m_store->remove_sign_in_service ("byran", cli));
    EXPECT_FALSE (m_store->sign_in_service ("byran"));
    EXPECT_EQ (m_store->remove_sign_in_service ("byran", cli).error ().code,
               "sign-in-service.not-found");
    /* The log says what was done, and never the secret, sealed or not. */
    std::string actions, details;
    for (const auto& entry : m_store->audit_log ({"", 1000, 0}))
    {
        actions += entry.action + " ";
        details += entry.detail;
    }
    for (const char* action : {"sign-in-service.added", "sign-in-service.changed",
                               "sign-in-service.removed"})
        EXPECT_NE (actions.find (action), std::string::npos) << action;
    EXPECT_EQ (details.find ("sealed"), std::string::npos);
}

TEST_F (StoreTest, a_service_says_who_and_the_organisation_decides_whether_that_is_a_user)
{
    Actor browser {"", "oidc", "r1", ""};
    ASSERT_TRUE (m_store->add_sign_in_service (a_service ("byran"), cli));
    ASSERT_TRUE (m_store->create_user ("eva", "Eva", false, cli, "eva@example.test"));
    active_user ("per");

    /* Nobody here is that person, whatever address the service gives. */
    auto in {m_store->sign_in_through (somebody ("byran", "s-1", "eva@example.test", true),
                                       "agent", browser)};
    ASSERT_FALSE (in);
    EXPECT_EQ (in.error ().code, "sign-in.no-user");
    EXPECT_EQ (m_store->sign_in_through (somebody ("ingen", "s-1"), "", browser)
                   .error ().code,
               "sign-in.unavailable");

    /* The address is believed when the organisation says so, and only one
     * that the service vouches for. */
    SignInServiceChange change;
    change.trust_email = true;
    ASSERT_TRUE (m_store->change_sign_in_service ("byran", change, cli));
    EXPECT_EQ (m_store->sign_in_through (somebody ("byran", "s-1", "eva@example.test"),
                                         "", browser).error ().code,
               "sign-in.no-user");
    EXPECT_EQ (m_store->sign_in_through (somebody ("byran", "s-1", "", true), "",
                                         browser).error ().code,
               "sign-in.no-user");
    in = m_store->sign_in_through (somebody ("byran", "s-1", "Eva@Example.Test", true),
                                   "agent", browser);
    ASSERT_TRUE (in) << in.error ().code;
    EXPECT_EQ (in->user.username, "eva");
    /* One who was invited signs in this way from now. */
    EXPECT_EQ (in->user.state, "active");
    EXPECT_EQ (in->made.session.via, "oidc");
    EXPECT_EQ (in->user.sign_in_services, std::vector<std::string> {"byran"});
    auto holder {m_store->session_holder (in->made.token)};
    ASSERT_TRUE (holder);
    EXPECT_EQ (holder->user.username, "eva");
    EXPECT_EQ (holder->session.via, "oidc");
    EXPECT_EQ (m_store->sign_in_service ("byran")->users, 1);

    /* From now it is the subject that is eva, whatever the address. */
    change.trust_email = false;
    ASSERT_TRUE (m_store->change_sign_in_service ("byran", change, cli));
    in = m_store->sign_in_through (somebody ("byran", "s-1", "other@example.test", true),
                                   "", browser);
    ASSERT_TRUE (in);
    EXPECT_EQ (in->user.username, "eva");
    /* The same subject at another service is somebody else. */
    ASSERT_TRUE (m_store->add_sign_in_service (a_service ("annan"), cli));
    EXPECT_EQ (m_store->sign_in_through (somebody ("annan", "s-1"), "", browser)
                   .error ().code,
               "sign-in.no-user");

    /* An address that two users have finds neither. */
    change.trust_email = true;
    ASSERT_TRUE (m_store->change_sign_in_service ("annan", change, cli));
    UserChange same;
    same.email = "eva@example.test";
    ASSERT_TRUE (m_store->update_user ("per", same, cli));
    EXPECT_EQ (m_store->sign_in_through (somebody ("annan", "s-2", "eva@example.test",
                                                   true), "", browser).error ().code,
               "sign-in.no-user");

    /* One who is shut out stays out, and a service that is off signs
     * nobody in. */
    UserChange out;
    out.disabled = true;
    ASSERT_TRUE (m_store->update_user ("eva", out, cli));
    EXPECT_FALSE (m_store->session_holder (in->made.token));
    EXPECT_EQ (m_store->sign_in_through (somebody ("byran", "s-1"), "", browser)
                   .error ().code,
               "sign-in.disabled");
    out.disabled = false;
    ASSERT_TRUE (m_store->update_user ("eva", out, cli));
    change = {};
    change.enabled = false;
    ASSERT_TRUE (m_store->change_sign_in_service ("byran", change, cli));
    EXPECT_EQ (m_store->sign_in_through (somebody ("byran", "s-1"), "", browser)
                   .error ().code,
               "sign-in.unavailable");

    std::string actions;
    for (const auto& entry : m_store->audit_log ({"", 1000, 0}))
        actions += entry.action + ":" + entry.actor + ":" + entry.detail + " ";
    EXPECT_NE (actions.find (R"(sign-in.linked:eva:{"service":"byran"})"),
               std::string::npos) << actions;
    EXPECT_NE (actions.find (R"(login.succeeded:eva:{"service":"byran"})"),
               std::string::npos) << actions;
    /* Who it is at the service may be an address: it is not in the log. */
    EXPECT_EQ (actions.find ("s-1"), std::string::npos);
}

TEST_F (StoreTest, a_service_that_makes_users_makes_them_without_roles)
{
    Actor browser {"", "oidc", "r1", ""};
    auto service {a_service ("byran")};
    service.create_users = true;
    ASSERT_TRUE (m_store->add_sign_in_service (service, cli));
    active_user ("anna", true);

    auto in {m_store->sign_in_through (somebody ("byran", "s-9", "Ny@Example.Test", true),
                                       "agent", browser)};
    ASSERT_TRUE (in) << in.error ().code;
    EXPECT_EQ (in->user.username, "ny@example.test");
    EXPECT_EQ (in->user.display_name, "Eva Ek");
    EXPECT_EQ (in->user.email, "Ny@Example.Test");
    EXPECT_EQ (in->user.state, "active");
    EXPECT_FALSE (in->user.administrator);
    EXPECT_TRUE (m_store->companies_of (in->user.username).empty ());
    /* No password: a link is what gives one. */
    EXPECT_FALSE (m_store->credentials (in->user.username).hash);
    /* The same person again is the same user. */
    auto again {m_store->sign_in_through (somebody ("byran", "s-9"), "", browser)};
    ASSERT_TRUE (again);
    EXPECT_EQ (again->user.username, "ny@example.test");
    EXPECT_EQ (m_store->users ().size (), 2U);

    /* An address that the service does not vouch for is not kept, and
     * names nobody: it may be somebody else's. */
    auto unsure {m_store->sign_in_through (somebody ("byran", "s-10", "anna@example.test"),
                                           "", browser)};
    ASSERT_TRUE (unsure);
    EXPECT_EQ (unsure->user.username.rfind ("user-", 0), 0U) << unsure->user.username;
    EXPECT_EQ (unsure->user.email, "");
    /* A name that is taken is not given twice. */
    auto taken {m_store->sign_in_through (somebody ("byran", "s-11", "ny@example.test",
                                                    true), "", browser)};
    ASSERT_TRUE (taken);
    EXPECT_EQ (taken->user.username.rfind ("user-", 0), 0U);
    EXPECT_NE (taken->user.username, unsure->user.username);

    std::string actions;
    for (const auto& entry : m_store->audit_log ({"", 1000, 0}))
        actions += entry.action + " ";
    EXPECT_NE (actions.find ("sign-in.user-created"), std::string::npos);
}

TEST_F (StoreTest, a_link_or_a_service_that_is_taken_away_ends_what_came_through_it)
{
    Actor browser {"", "oidc", "r1", ""};
    for (const char* id : {"byran", "annan"})
    {
        auto service {a_service (id)};
        service.trust_email = true;
        ASSERT_TRUE (m_store->add_sign_in_service (service, cli));
    }
    for (const char* name : {"eva", "per"})
    {
        active_user (name);
        UserChange change;
        change.email = std::string {name} + "@example.test";
        ASSERT_TRUE (m_store->update_user (name, change, cli));
    }
    auto through {[&] (const char* service, const std::string& name)
                  {
                      auto in {m_store->sign_in_through (
                          somebody (service, "s-" + name, name + "@example.test", true),
                          "", browser)};
                      EXPECT_TRUE (in) << in.error ().code;
                      return in->made;
                  }};
    auto eva_byran {through ("byran", "eva")}, eva_annan {through ("annan", "eva")};
    auto per_byran {through ("byran", "per")};
    auto eva_password {m_store->create_session ("eva", "", {"eva", "browser", "", ""})};
    ASSERT_TRUE (eva_password);
    EXPECT_EQ (m_store->identities_of ("eva"),
               (std::vector<std::string> {"annan", "byran"}));

    /* The link: that user's sessions through that service, and no
     * others. */
    auto ended {m_store->unlink_identity ("eva", "byran", cli)};
    ASSERT_TRUE (ended) << ended.error ().code;
    EXPECT_EQ (*ended, std::vector<std::string> {eva_byran.session.handle});
    EXPECT_FALSE (m_store->session_holder (eva_byran.token));
    EXPECT_TRUE (m_store->session_holder (eva_annan.token));
    EXPECT_TRUE (m_store->session_holder (per_byran.token));
    EXPECT_TRUE (m_store->session_holder (eva_password->token));
    EXPECT_EQ (m_store->identities_of ("eva"), std::vector<std::string> {"annan"});
    EXPECT_EQ (m_store->unlink_identity ("eva", "byran", cli).error ().code,
               "identity.not-found");
    EXPECT_EQ (m_store->unlink_identity ("ingen", "byran", cli).error ().code,
               "user.not-found");

    /* The service: everybody's through it. */
    ended = m_store->remove_sign_in_service ("byran", cli);
    ASSERT_TRUE (ended);
    EXPECT_EQ (*ended, std::vector<std::string> {per_byran.session.handle});
    EXPECT_FALSE (m_store->session_holder (per_byran.token));
    EXPECT_TRUE (m_store->session_holder (eva_annan.token));
    EXPECT_TRUE (m_store->identities_of ("per").empty ());
    /* A service of the same id that is added later knows nobody. */
    ASSERT_TRUE (m_store->add_sign_in_service (a_service ("byran"), cli));
    EXPECT_EQ (m_store->sign_in_through (somebody ("byran", "s-per"), "", browser)
                   .error ().code,
               "sign-in.no-user");

    /* Turned off, a service ends what came through it and keeps who is
     * who; with another issuer it forgets that too, since the same name
     * there is somebody else. */
    auto again {through ("annan", "eva")};
    std::vector<std::string> out;
    SignInServiceChange change;
    change.name = "Annan knapp";
    ASSERT_TRUE (m_store->change_sign_in_service ("annan", change, cli, &out));
    EXPECT_TRUE (out.empty ());
    EXPECT_TRUE (m_store->session_holder (again.token));
    change = {};
    change.enabled = false;
    ASSERT_TRUE (m_store->change_sign_in_service ("annan", change, cli, &out));
    std::sort (out.begin (), out.end ());
    std::vector<std::string> both {eva_annan.session.handle, again.session.handle};
    std::sort (both.begin (), both.end ());
    EXPECT_EQ (out, both);
    EXPECT_FALSE (m_store->session_holder (again.token));
    EXPECT_TRUE (m_store->session_holder (eva_password->token));
    EXPECT_EQ (m_store->identities_of ("eva"), std::vector<std::string> {"annan"});
    change.enabled = true;
    ASSERT_TRUE (m_store->change_sign_in_service ("annan", change, cli, &out));
    again = through ("annan", "eva");
    change = {};
    change.issuer = "https://other.example.test";
    change.sealed_secret = "sealed-anew";
    change.trust_email = false;
    ASSERT_TRUE (m_store->change_sign_in_service ("annan", change, cli, &out));
    EXPECT_EQ (out, std::vector<std::string> {again.session.handle});
    EXPECT_TRUE (m_store->identities_of ("eva").empty ());
    EXPECT_EQ (m_store->sign_in_through (somebody ("annan", "s-eva"), "", browser)
                   .error ().code,
               "sign-in.no-user");
}

/* --- A reverse proxy that is believed (design 22, section 4) ----------- */

TEST (ProxyTrust, an_address_is_read_as_go_betweens_write_it)
{
    auto text {[] (const char* written)
               {
                   auto address {parse_address (written)};
                   return address ? address_text (*address) : std::string {"-"};
               }};
    EXPECT_EQ (text ("192.0.2.1"), "192.0.2.1");
    EXPECT_EQ (text (" 192.0.2.1 "), "192.0.2.1");
    EXPECT_EQ (text ("192.0.2.1:4711"), "192.0.2.1");
    EXPECT_EQ (text ("2001:db8::1"), "2001:db8::1");
    EXPECT_EQ (text ("2001:DB8:0:0::1"), "2001:db8::1");
    EXPECT_EQ (text ("[2001:db8::1]"), "2001:db8::1");
    EXPECT_EQ (text ("[2001:db8::1]:4711"), "2001:db8::1");
    /* One address, however it is written. */
    EXPECT_EQ (text ("::ffff:192.0.2.1"), "192.0.2.1");
    EXPECT_TRUE (parse_address ("::ffff:192.0.2.1")->v4);
    EXPECT_EQ (*parse_address ("::ffff:127.0.0.1"), *parse_address ("127.0.0.1"));

    for (const char* none :
         {"", " ", "unknown", "localhost", "example.test", "192.0.2", "192.0.2.256",
          "192.0.2.1.5", "0x7f.0.0.1", "0177.0.0.1", "127.1", "192.0.2.1:", "192.0.2.1:port",
          "192.0.2.1:123456", "[192.0.2.1]", "[2001:db8::1", "[2001:db8::1]x",
          "[2001:db8::1]:", "fe80::1%eth0", "2001:db8::1::2", "_hidden", "192.0.2.1 x",
          "192.0.2.1,192.0.2.2"})
        EXPECT_FALSE (parse_address (none)) << none;

    EXPECT_TRUE (loopback (*parse_address ("127.0.0.1")));
    EXPECT_TRUE (loopback (*parse_address ("127.255.0.9")));
    EXPECT_TRUE (loopback (*parse_address ("::1")));
    EXPECT_TRUE (loopback (*parse_address ("::ffff:127.0.0.1")));
    EXPECT_FALSE (loopback (*parse_address ("128.0.0.1")));
    EXPECT_FALSE (loopback (*parse_address ("::2")));
    EXPECT_FALSE (loopback (*parse_address ("10.0.0.1")));
}

TEST (ProxyTrust, a_range_is_addresses_that_begin_alike)
{
    auto in {[] (const char* range, const char* address)
             {
                 auto parsed {parse_range (range)};
                 EXPECT_TRUE (parsed) << range;
                 return parsed && within (*parsed, *parse_address (address));
             }};
    EXPECT_TRUE (in ("10.0.0.0/8", "10.200.3.4"));
    EXPECT_FALSE (in ("10.0.0.0/8", "11.0.0.1"));
    EXPECT_TRUE (in ("192.0.2.1", "192.0.2.1"));
    EXPECT_FALSE (in ("192.0.2.1", "192.0.2.2"));
    EXPECT_TRUE (in ("192.0.2.1/32", "192.0.2.1"));
    EXPECT_TRUE (in ("172.16.0.0/12", "172.31.255.255"));
    EXPECT_FALSE (in ("172.16.0.0/12", "172.32.0.0"));
    EXPECT_TRUE (in ("192.0.2.128/25", "192.0.2.200"));
    EXPECT_FALSE (in ("192.0.2.128/25", "192.0.2.127"));
    EXPECT_TRUE (in ("fd00::/8", "fd12:3456::1"));
    EXPECT_FALSE (in ("fd00::/8", "fe80::1"));
    EXPECT_TRUE (in ("::1", "::1"));
    EXPECT_TRUE (in ("2001:db8::/33", "2001:db8:7fff::1"));
    EXPECT_FALSE (in ("2001:db8::/33", "2001:db8:8000::1"));
    /* The two versions are apart, however alike their bits. */
    EXPECT_FALSE (in ("::/8", "0.0.0.1"));
    EXPECT_FALSE (in ("0.0.0.0/1", "::1"));
    /* Written as one of version 6, an address of version 4 is of version 4. */
    EXPECT_TRUE (in ("10.0.0.0/8", "::ffff:10.1.2.3"));

    for (const char* none :
         {"", "10.0.0.0/", "10.0.0.0/33", "10.0.0.0/-1", "10.0.0.0/8/8", "10.0.0.0/ 8",
          "10.0.0.0/08x", "::/129", "proxy", "10.0.0.0:80/8", "[::1]/128",
          /* Bits set after the ones that count: most often a slip. */
          "10.1.0.0/8", "192.0.2.1/24", "fd00::1/8"})
        EXPECT_FALSE (parse_range (none)) << none;
}

namespace
{

TrustedProxy
a_proxy ()
{
    TrustedProxy proxy;
    proxy.addresses = {*parse_range ("127.0.0.2"), *parse_range ("10.0.0.0/8"),
                       *parse_range ("fd00::/8")};
    proxy.user_header = "remote-user";
    proxy.client_address_header = "x-forwarded-for";
    return proxy;
}

} // namespace

TEST (ProxyTrust, only_the_proxy_is_the_proxy)
{
    auto proxy {a_proxy ()};
    std::map<std::string, std::string> headers {{"remote-user", "anna"}};
    EXPECT_TRUE (proxy.any ());
    EXPECT_TRUE (proxy.signs_in ());
    EXPECT_TRUE (from_proxy (proxy, "127.0.0.2", false, headers));
    EXPECT_TRUE (from_proxy (proxy, "10.9.8.7", false, headers));
    EXPECT_TRUE (from_proxy (proxy, "fd00::17", false, headers));
    EXPECT_TRUE (from_proxy (proxy, "::ffff:10.9.8.7", false, headers));
    /* From anywhere else it is anybody, whatever it says. */
    EXPECT_FALSE (from_proxy (proxy, "127.0.0.1", false, headers));
    EXPECT_FALSE (from_proxy (proxy, "11.0.0.1", false, headers));
    EXPECT_FALSE (from_proxy (proxy, "::1", false, headers));
    EXPECT_FALSE (from_proxy (proxy, "", false, headers));
    EXPECT_FALSE (from_proxy (proxy, "not an address", false, headers));
    /* The gateway's own socket is the proxy's only if that is said, and
     * then no address is. */
    EXPECT_FALSE (from_proxy (proxy, "", true, headers));
    EXPECT_FALSE (from_proxy (proxy, "127.0.0.2", true, headers));
    proxy.unix_socket = true;
    EXPECT_TRUE (from_proxy (proxy, "", true, headers));

    /* With a secret, the address alone is not enough, */
    proxy.secret_header = "x-proxy-secret";
    proxy.secret = "en hemlighet som bara proxyn har";
    EXPECT_FALSE (from_proxy (proxy, "127.0.0.2", false, headers));
    EXPECT_FALSE (from_proxy (proxy, "", true, headers));
    headers["x-proxy-secret"] = "en hemlighet som bara proxyn ha";
    EXPECT_FALSE (from_proxy (proxy, "127.0.0.2", false, headers));
    headers["x-proxy-secret"] = "";
    EXPECT_FALSE (from_proxy (proxy, "127.0.0.2", false, headers));
    /* sent twice it is not the secret, */
    headers["x-proxy-secret"] = proxy.secret + ", " + proxy.secret;
    EXPECT_FALSE (from_proxy (proxy, "127.0.0.2", false, headers));
    headers["x-proxy-secret"] = proxy.secret;
    EXPECT_TRUE (from_proxy (proxy, "127.0.0.2", false, headers));
    EXPECT_TRUE (from_proxy (proxy, "", true, headers));
    /* and the secret alone is not either. */
    EXPECT_FALSE (from_proxy (proxy, "127.0.0.1", false, headers));

    /* Nothing said, nothing believed. */
    TrustedProxy none;
    EXPECT_FALSE (none.any ());
    EXPECT_FALSE (none.signs_in ());
    EXPECT_FALSE (from_proxy (none, "127.0.0.1", false, headers));
    EXPECT_FALSE (from_proxy (none, "", true, headers));
    none.user_header = "remote-user";
    EXPECT_FALSE (none.signs_in ());
}

TEST (ProxyTrust, the_callers_address_is_the_last_that_is_not_the_proxys)
{
    auto proxy {a_proxy ()};
    EXPECT_EQ (client_address (proxy, "203.0.113.7"), "203.0.113.7");
    EXPECT_EQ (client_address (proxy, " 203.0.113.7 "), "203.0.113.7");
    EXPECT_EQ (client_address (proxy, "203.0.113.7:51234"), "203.0.113.7");
    EXPECT_EQ (client_address (proxy, "[2001:db8::7]:51234"), "2001:db8::7");
    /* What the caller sent along itself stands first, and is its own
     * tale. */
    EXPECT_EQ (client_address (proxy, "127.0.0.1, 203.0.113.7"), "203.0.113.7");
    EXPECT_EQ (client_address (proxy, "10.0.0.1,198.51.100.4,  203.0.113.7"),
               "203.0.113.7");
    /* Our own go-betweens are passed by, from the right. */
    EXPECT_EQ (client_address (proxy, "198.51.100.4, 203.0.113.7, 10.0.0.5"),
               "203.0.113.7");
    EXPECT_EQ (client_address (proxy, "203.0.113.7, 10.0.0.5, fd00::2, 127.0.0.2"),
               "203.0.113.7");
    /* An address of this machine that is not the proxy's is a caller as
     * any other. */
    EXPECT_EQ (client_address (proxy, "203.0.113.7, 127.0.0.1"), "127.0.0.1");
    /* Nothing that can be read, or nobody but ourselves: no address. */
    EXPECT_EQ (client_address (proxy, ""), "");
    EXPECT_EQ (client_address (proxy, "unknown"), "");
    EXPECT_EQ (client_address (proxy, "10.0.0.5, 127.0.0.2"), "");
    /* What cannot be read ends the chain: nothing before it is believed. */
    EXPECT_EQ (client_address (proxy, "203.0.113.7, unknown, 10.0.0.5"), "");
    EXPECT_EQ (client_address (proxy, "203.0.113.7,"), "");
    EXPECT_EQ (client_address (proxy, "203.0.113.7, , 10.0.0.5"), "");
}

TEST (ProxyTrust, tries_are_counted_by_what_one_subscriber_has)
{
    EXPECT_EQ (counted_as ("203.0.113.7"), "203.0.113.7");
    EXPECT_EQ (counted_as ("2001:db8:1:2:3:4:5:6"), "2001:db8:1:2::/64");
    EXPECT_EQ (counted_as ("2001:db8:1:2::9"), "2001:db8:1:2::/64");
    EXPECT_NE (counted_as ("2001:db8:1:3::9"), counted_as ("2001:db8:1:2::9"));
    EXPECT_EQ (counted_as ("::ffff:203.0.113.7"), "203.0.113.7");
    EXPECT_EQ (counted_as (""), "");
    EXPECT_EQ (counted_as ("somewhere"), "");
}

TEST (ProxyTrust, a_header_of_the_proxys_is_one_that_means_nothing_else)
{
    for (const char* good : {"remote-user", "x-forwarded-for", "x-real-ip",
                             "x-authentik-username", "x-proxy-secret", "cf-connecting-ip"})
        EXPECT_TRUE (valid_proxy_header (good)) << good;
    for (const char* bad :
         {"", "Remote-User", "remote user", "remote_user", "remote-user:", "host",
          "authorization", "cookie", "origin", "content-length", "content-type",
          "user-agent", "x-gcse-csrf", "x-gcse-user", "x-gcse-client", "idempotency-key",
          "sec-fetch-site", "transfer-encoding"})
        EXPECT_FALSE (valid_proxy_header (bad)) << bad;
    EXPECT_FALSE (valid_proxy_header (std::string (65, 'a')));

    std::string said {"  Anna Berg \t"};
    EXPECT_EQ (header_said (&said, 200), "Anna Berg");
    said = "Åsa Öberg";
    EXPECT_EQ (header_said (&said, 200), "Åsa Öberg");
    EXPECT_FALSE (header_said (nullptr, 200));
    for (const char* none : {"", "   ", "Anna\x01" "Berg", "Anna\x7f", "\xc5sa", "\xff"})
    {
        said = none;
        EXPECT_FALSE (header_said (&said, 200)) << none;
    }
    said = std::string (65, 'a');
    EXPECT_FALSE (header_said (&said, 64));
    EXPECT_TRUE (header_said (&said, 65));
}

TEST (Addresses, thirty_failures_shut_an_address_out_for_the_rest_of_the_period)
{
    int64_t now {1796601600};
    Addresses addresses {[&now] { return now; }};
    int64_t wait {-1};
    /* Without an address nothing is counted. */
    for (int number {0}; number < 100; ++number)
    {
        addresses.failed ("");
        ASSERT_TRUE (addresses.admit ("", wait));
    }
    EXPECT_EQ (addresses.addresses (), 0U);

    for (int number {0}; number < Addresses::most_failures; ++number)
    {
        ASSERT_TRUE (addresses.admit ("203.0.113.7", wait)) << number;
        EXPECT_EQ (wait, 0);
        addresses.failed ("203.0.113.7");
        now += 10;
    }
    EXPECT_FALSE (addresses.admit ("203.0.113.7", wait));
    EXPECT_EQ (wait, Addresses::period - 10 * Addresses::most_failures);
    /* Others are not held up, */
    EXPECT_TRUE (addresses.admit ("203.0.113.8", wait));
    EXPECT_EQ (wait, 0);
    /* and nothing but time lets the address in again: there is nothing
     * that a login that went well forgets. */
    now += Addresses::period - 10 * Addresses::most_failures - 1;
    EXPECT_FALSE (addresses.admit ("203.0.113.7", wait));
    EXPECT_EQ (wait, 1);
    now += 1;
    EXPECT_TRUE (addresses.admit ("203.0.113.7", wait));
    EXPECT_EQ (addresses.addresses (), 0U);

    /* Failures that are spread out never add up. */
    for (int number {0}; number < 3 * Addresses::most_failures; ++number)
    {
        ASSERT_TRUE (addresses.admit ("203.0.113.9", wait)) << number;
        addresses.failed ("203.0.113.9");
        now += Addresses::period / (Addresses::most_failures - 1) + 1;
    }
}

TEST (Addresses, with_no_room_left_new_addresses_are_not_counted)
{
    int64_t now {1796601600};
    Addresses addresses {[&now] { return now; }, 3};
    int64_t wait {0};
    for (const char* address : {"192.0.2.1", "192.0.2.2", "192.0.2.3", "192.0.2.4"})
        for (int number {0}; number < Addresses::most_failures; ++number)
            addresses.failed (address);
    EXPECT_EQ (addresses.addresses (), 3U);
    EXPECT_FALSE (addresses.admit ("192.0.2.1", wait));
    EXPECT_FALSE (addresses.admit ("192.0.2.3", wait));
    /* Nobody is shut out for the sake of others. */
    EXPECT_TRUE (addresses.admit ("192.0.2.4", wait));
    /* What has had its time gives room. */
    now += Addresses::period;
    for (int number {0}; number < Addresses::most_failures; ++number)
        addresses.failed ("192.0.2.4");
    EXPECT_FALSE (addresses.admit ("192.0.2.4", wait));
    EXPECT_EQ (addresses.addresses (), 1U);
}

TEST_F (StoreTest, a_proxy_that_is_believed_signs_a_user_in)
{
    Actor proxy {"", "proxy", "r1", "203.0.113.7"};
    active_user ("anna", true);
    ASSERT_TRUE (m_store->create_user ("bob", "Bob Ek", false, cli));
    active_user ("eve");
    UserChange shut;
    shut.disabled = true;
    ASSERT_TRUE (m_store->update_user ("eve", shut, cli));

    auto in {m_store->sign_in_by_proxy ("anna", "Någon Annan", "other@example.test",
                                        false, "agent", proxy)};
    ASSERT_TRUE (in) << in.error ().code;
    EXPECT_EQ (in->user.username, "anna");
    EXPECT_EQ (in->made.session.via, "proxy");
    /* What the proxy says of one who is here already changes nothing. */
    EXPECT_EQ (in->user.display_name, "anna");
    EXPECT_EQ (in->user.email, "");
    auto holder {m_store->session_holder (in->made.token)};
    ASSERT_TRUE (holder);
    EXPECT_EQ (holder->user.username, "anna");
    EXPECT_EQ (holder->session.via, "proxy");

    /* One who was invited and never chose a password is let in, and has
     * no password still. */
    auto invited {m_store->sign_in_by_proxy ("bob", "", "", false, "", proxy)};
    ASSERT_TRUE (invited) << invited.error ().code;
    EXPECT_EQ (invited->user.state, "active");
    EXPECT_FALSE (m_store->credentials ("bob").hash);

    /* Nobody: no such user, a name that is none, one who is shut out. */
    for (const char* nobody : {"carl", "", "ab", "Anna", "anna berg", "anna\n"})
    {
        auto none {m_store->sign_in_by_proxy (nobody, "", "", false, "", proxy)};
        ASSERT_FALSE (none) << nobody;
        EXPECT_EQ (none.error ().code, "auth.proxy-no-user") << nobody;
    }
    auto out {m_store->sign_in_by_proxy ("eve", "", "", true, "", proxy)};
    ASSERT_FALSE (out);
    EXPECT_EQ (out.error ().code, "auth.proxy-disabled");
    EXPECT_EQ (m_store->users ().size (), 3U);

    /* The login is in the log, with where it came from. */
    bool logged {false};
    for (const auto& entry : m_store->audit_log ({"", 1000, 0}))
        if (entry.action == "login.succeeded" && entry.actor == "bob")
        {
            logged = true;
            EXPECT_EQ (entry.login, "proxy");
        }
    EXPECT_TRUE (logged);
}

TEST_F (StoreTest, a_proxy_makes_users_only_if_that_is_said_and_without_roles)
{
    Actor proxy {"", "proxy", "r1", ""};
    active_user ("anna", true);
    auto made {m_store->sign_in_by_proxy ("carl", "Carl \x01Åkesson", "Carl@Example.Test",
                                          true, "agent", proxy)};
    ASSERT_TRUE (made) << made.error ().code;
    EXPECT_EQ (made->user.username, "carl");
    EXPECT_EQ (made->user.display_name, "Carl Åkesson");
    EXPECT_EQ (made->user.email, "Carl@Example.Test");
    EXPECT_EQ (made->user.state, "active");
    EXPECT_FALSE (made->user.administrator);
    EXPECT_TRUE (m_store->companies_of ("carl").empty ());
    EXPECT_FALSE (m_store->credentials ("carl").hash);
    /* The same again is the same user. */
    ASSERT_TRUE (m_store->sign_in_by_proxy ("carl", "", "", true, "", proxy));
    EXPECT_EQ (m_store->users ().size (), 2U);

    /* A name alone is enough; an address that is none is not kept. */
    auto plain {m_store->sign_in_by_proxy ("dora", "", "not an address", true, "",
                                           proxy)};
    ASSERT_TRUE (plain);
    EXPECT_EQ (plain->user.display_name, "dora");
    EXPECT_EQ (plain->user.email, "");
    /* A name that is none makes nobody. */
    auto none {m_store->sign_in_by_proxy ("Carl Åkesson", "", "", true, "", proxy)};
    ASSERT_FALSE (none);
    EXPECT_EQ (none.error ().code, "auth.proxy-no-user");
    EXPECT_EQ (m_store->users ().size (), 3U);

    std::string actions;
    for (const auto& entry : m_store->audit_log ({"", 1000, 0}))
        if (entry.action == "sign-in.user-created")
            actions += entry.target + " ";
    EXPECT_EQ (actions.find ("carl"), actions.rfind ("carl"));
    EXPECT_NE (actions.find ("carl"), std::string::npos);
    EXPECT_NE (actions.find ("dora"), std::string::npos);
}

/* --- Programs that are let in with a code ------------------------------- */

namespace
{
const Actor program {"", "device", "r1", "203.0.113.7"};
const Actor at_browser {"anna", "browser", "r2", "198.51.100.4"};

std::string
letters_of (const std::string& user_code)
{
    std::string letters;
    for (char c : user_code)
        if (c != '-')
            letters += c;
    return letters;
}
} // namespace

TEST_F (StoreTest, a_program_asks_with_a_code_and_a_user_lets_it_in)
{
    active_user ("anna", true);
    auto asked {m_store->begin_device_request ("gcse on kontoret", program)};
    ASSERT_TRUE (asked) << asked.error ().code;
    /* The code of the program opens nothing by being seen: it is long.
     * The one for the user is short, and of letters that are not taken
     * for one another. */
    EXPECT_EQ (asked->device_code.size (), 64U);
    ASSERT_EQ (asked->request.user_code.size (), 9U);
    EXPECT_EQ (asked->request.user_code[4], '-');
    for (char c : letters_of (asked->request.user_code))
        EXPECT_NE (std::string {"BCDFGHJKLMNPQRSTVWXZ"}.find (c), std::string::npos) << c;
    EXPECT_EQ (asked->request.name, "gcse on kontoret");
    EXPECT_EQ (asked->request.address, "203.0.113.7");
    EXPECT_EQ (asked->request.expires_at, m_now + Store::device_request_life);

    /* Nothing yet. */
    EXPECT_EQ (m_store->ask_device_request (asked->device_code, program).state, "pending");

    /* The user sees what asks, however they type the code. */
    auto code {asked->request.user_code};
    std::string lower;
    for (char c : letters_of (code))
        lower += static_cast<char> (c - 'A' + 'a');
    for (const auto& typed : {code, letters_of (code), lower, " " + code + " "})
    {
        auto seen {m_store->device_request (typed)};
        ASSERT_TRUE (seen) << typed;
        EXPECT_EQ (seen->name, "gcse on kontoret");
        EXPECT_EQ (seen->user_code, code);
    }
    auto settled {m_store->settle_device_request (code, "anna", true, at_browser)};
    ASSERT_TRUE (settled) << settled.error ().code;

    /* The program is told, once, and has a session of its own kind. */
    auto answer {m_store->ask_device_request (asked->device_code, program)};
    ASSERT_EQ (answer.state, "approved");
    ASSERT_TRUE (answer.made);
    EXPECT_EQ (answer.display_name, "anna");
    EXPECT_EQ (answer.made->session.via, "device");
    EXPECT_EQ (answer.made->session.user_agent, "gcse on kontoret");
    EXPECT_EQ (answer.made->session.expires_at, m_now + Store::device_idle);
    const auto token {answer.made->token};
    EXPECT_EQ (token.rfind (Store::device_prefix, 0), 0U);
    EXPECT_EQ (token.size (), std::string {Store::device_prefix}.size () + 64);
    auto holder {m_store->device_holder (token)};
    ASSERT_TRUE (holder);
    EXPECT_EQ (holder->user.username, "anna");
    EXPECT_EQ (holder->session.via, "device");

    /* The code has done what it does: neither of the two is one any more. */
    EXPECT_EQ (m_store->ask_device_request (asked->device_code, program).state, "unknown");
    EXPECT_FALSE (m_store->device_request (code));
    auto twice {m_store->settle_device_request (code, "anna", true, at_browser)};
    ASSERT_FALSE (twice);
    EXPECT_EQ (twice.error ().code, "device.unknown");

    /* It is among the user's sessions, and the yes is in the log with
     * what was let in and from where. */
    auto sessions {m_store->sessions ("anna")};
    ASSERT_EQ (sessions.size (), 1U);
    EXPECT_EQ (sessions[0].via, "device");
    bool logged {false};
    for (const auto& entry : m_store->audit_log ({"", 1000, 0}))
        if (entry.action == "device.approved")
        {
            logged = true;
            EXPECT_EQ (entry.actor, "anna");
            EXPECT_NE (entry.detail.find ("gcse on kontoret"), std::string::npos);
            EXPECT_NE (entry.detail.find ("203.0.113.7"), std::string::npos);
        }
    EXPECT_TRUE (logged);

    /* Neither code, nor the token, is kept as it is. */
    auto stored {everything_stored ()};
    EXPECT_EQ (stored.find (asked->device_code), std::string::npos);
    EXPECT_EQ (stored.find (token), std::string::npos);
    EXPECT_EQ (stored.find (token.substr (std::string {Store::device_prefix}.size ())),
               std::string::npos);
}

TEST_F (StoreTest, a_token_opens_only_what_it_was_made_for)
{
    active_user ("anna", true);
    auto browser {m_store->create_session ("anna", "Firefox", cli)};
    ASSERT_TRUE (browser);
    auto asked {m_store->begin_device_request ("gcse", program)};
    ASSERT_TRUE (asked);
    ASSERT_TRUE (m_store->settle_device_request (asked->request.user_code, "anna", true,
                                                 at_browser));
    auto answer {m_store->ask_device_request (asked->device_code, program)};
    ASSERT_TRUE (answer.made);
    const std::string prefix {Store::device_prefix};
    const auto token {answer.made->token};
    const auto bare {token.substr (prefix.size ())};

    /* A program's token is no cookie, with or without what it begins
     * with; a cookie's value is no program's token. */
    EXPECT_FALSE (m_store->session_holder (token));
    EXPECT_FALSE (m_store->session_holder (bare));
    EXPECT_FALSE (m_store->device_holder (bare));
    EXPECT_FALSE (m_store->device_holder (browser->token));
    EXPECT_FALSE (m_store->device_holder (prefix + browser->token));
    EXPECT_TRUE (m_store->device_holder (token));
    EXPECT_TRUE (m_store->session_holder (browser->token));

    /* Signing out at the browser leaves the program in, and the other
     * way around; neither ends the other with its own value. */
    EXPECT_FALSE (m_store->end_session (bare, at_browser));
    EXPECT_FALSE (m_store->end_device_session (prefix + browser->token, program));
    EXPECT_TRUE (m_store->device_holder (token));
    EXPECT_TRUE (m_store->session_holder (browser->token));
    EXPECT_TRUE (m_store->end_device_session (token, {"anna", "device", "", ""}));
    EXPECT_FALSE (m_store->device_holder (token));
    EXPECT_FALSE (m_store->end_device_session (token, {"anna", "device", "", ""}));
    EXPECT_TRUE (m_store->session_holder (browser->token));
}

TEST_F (StoreTest, a_no_is_a_no_and_a_code_that_is_none_is_nothing)
{
    active_user ("anna", true);
    auto asked {m_store->begin_device_request ("gcse", program)};
    ASSERT_TRUE (asked);
    const auto code {asked->request.user_code};

    /* What is not the code, or no code at all. */
    for (const char* typed : {"", "BCDF", "BCDF-GHJK-L", "ABCD-EFGH", "1234-5678",
                              "BCDF_GHJK", "BCDF-GHJ\n", "' OR 1=1 --"})
    {
        EXPECT_FALSE (m_store->device_request (typed)) << typed;
        auto none {m_store->settle_device_request (typed, "anna", true, at_browser)};
        ASSERT_FALSE (none) << typed;
        EXPECT_EQ (none.error ().code, "device.unknown") << typed;
    }
    std::string other {letters_of (code)};
    other[0] = other[0] == 'B' ? 'C' : 'B';
    EXPECT_FALSE (m_store->device_request (other));
    /* Nobody lets a program in as somebody who is not here. */
    auto nobody {m_store->settle_device_request (code, "carl", true, at_browser)};
    ASSERT_FALSE (nobody);
    EXPECT_EQ (nobody.error ().code, "device.unknown");
    for (const char* wrong : {"", "abc", "gcsd_"})
        EXPECT_EQ (m_store->ask_device_request (wrong, program).state, "unknown") << wrong;
    EXPECT_EQ (m_store->ask_device_request (std::string (64, 'a'), program).state,
               "unknown");

    /* No. */
    ASSERT_TRUE (m_store->settle_device_request (code, "anna", false, at_browser));
    auto answer {m_store->ask_device_request (asked->device_code, program)};
    EXPECT_EQ (answer.state, "denied");
    EXPECT_FALSE (answer.made);
    EXPECT_TRUE (m_store->sessions ("anna").empty ());
    /* And nothing after it. */
    EXPECT_EQ (m_store->ask_device_request (asked->device_code, program).state, "unknown");
    bool logged {false};
    for (const auto& entry : m_store->audit_log ({"", 1000, 0}))
        logged = logged || entry.action == "device.denied";
    EXPECT_TRUE (logged);
}

TEST_F (StoreTest, a_code_is_good_for_ten_minutes_and_asked_about_now_and_then)
{
    active_user ("anna", true);
    auto asked {m_store->begin_device_request ("gcse", program)};
    ASSERT_TRUE (asked);
    EXPECT_EQ (m_store->ask_device_request (asked->device_code, program).state, "pending");
    /* Too soon: told so, and that does not count as having asked. */
    m_now += Store::device_poll_interval - 1;
    EXPECT_EQ (m_store->ask_device_request (asked->device_code, program).state,
               "slow-down");
    m_now += 1;
    EXPECT_EQ (m_store->ask_device_request (asked->device_code, program).state, "pending");

    /* Just before the end it is one still; at the end it is not, for the
     * user or for the program. */
    m_now = asked->request.expires_at - 1;
    EXPECT_TRUE (m_store->device_request (asked->request.user_code));
    m_now += 1;
    EXPECT_FALSE (m_store->device_request (asked->request.user_code));
    auto late {m_store->settle_device_request (asked->request.user_code, "anna", true,
                                               at_browser)};
    ASSERT_FALSE (late);
    EXPECT_EQ (late.error ().code, "device.unknown");
    EXPECT_EQ (m_store->ask_device_request (asked->device_code, program).state, "unknown");

    /* A yes that was not fetched in time is no session either. */
    auto slow {m_store->begin_device_request ("gcse", program)};
    ASSERT_TRUE (slow);
    ASSERT_TRUE (m_store->settle_device_request (slow->request.user_code, "anna", true,
                                                 at_browser));
    m_now = slow->request.expires_at;
    auto answer {m_store->ask_device_request (slow->device_code, program)};
    EXPECT_EQ (answer.state, "unknown");
    EXPECT_FALSE (answer.made);
    EXPECT_TRUE (m_store->sessions ("anna").empty ());
}

TEST_F (StoreTest, a_yes_is_of_the_user_as_they_were_then)
{
    active_user ("anna", true);
    active_user ("bob");
    /* Another password between the yes and the fetching: no session. */
    auto asked {m_store->begin_device_request ("gcse", program)};
    ASSERT_TRUE (asked);
    ASSERT_TRUE (m_store->settle_device_request (asked->request.user_code, "anna", true,
                                                 at_browser));
    ASSERT_TRUE (m_store->set_password ("anna", *hash_password ("ett annat lösenord"),
                                        at_browser));
    auto answer {m_store->ask_device_request (asked->device_code, program)};
    EXPECT_EQ (answer.state, "denied");
    EXPECT_FALSE (answer.made);

    /* A user who is shut out after the yes: no session. */
    auto other {m_store->begin_device_request ("gcse", program)};
    ASSERT_TRUE (other);
    ASSERT_TRUE (m_store->settle_device_request (other->request.user_code, "bob", true,
                                                 {"bob", "browser", "", ""}));
    UserChange shut;
    shut.disabled = true;
    ASSERT_TRUE (m_store->update_user ("bob", shut, cli));
    EXPECT_EQ (m_store->ask_device_request (other->device_code, program).state, "denied");
    /* And one who is shut out says yes to nothing. */
    auto third {m_store->begin_device_request ("gcse", program)};
    ASSERT_TRUE (third);
    auto none {m_store->settle_device_request (third->request.user_code, "bob", true,
                                               {"bob", "browser", "", ""})};
    ASSERT_FALSE (none);
    EXPECT_EQ (none.error ().code, "device.unknown");

    /* A session that a program has ends with the password that it was
     * let in under, and with the user being shut out. */
    ASSERT_TRUE (m_store->settle_device_request (third->request.user_code, "anna", true,
                                                 at_browser));
    auto in {m_store->ask_device_request (third->device_code, program)};
    ASSERT_TRUE (in.made);
    ASSERT_TRUE (m_store->device_holder (in.made->token));
    ASSERT_TRUE (m_store->set_password ("anna", *hash_password ("ett tredje lösenord"),
                                        at_browser));
    EXPECT_FALSE (m_store->device_holder (in.made->token));
}

TEST_F (StoreTest, a_programs_session_lasts_as_long_as_it_is_used_and_no_longer)
{
    active_user ("anna", true);
    auto asked {m_store->begin_device_request ("gcse", program)};
    ASSERT_TRUE (asked);
    ASSERT_TRUE (m_store->settle_device_request (asked->request.user_code, "anna", true,
                                                 at_browser));
    auto in {m_store->ask_device_request (asked->device_code, program)};
    ASSERT_TRUE (in.made);
    const auto begun {m_now};
    /* Used every twentieth day, it goes on for ninety. */
    for (int64_t day : {20, 40, 60, 80, 89})
    {
        m_now = begun + day * 86400;
        ASSERT_TRUE (m_store->device_holder (in.made->token)) << day;
    }
    m_now = begun + Store::device_longest;
    EXPECT_FALSE (m_store->device_holder (in.made->token));

    /* Left alone, it ends after thirty. */
    m_now = begun + 200 * 86400;
    auto again {m_store->begin_device_request ("gcse", program)};
    ASSERT_TRUE (again);
    ASSERT_TRUE (m_store->settle_device_request (again->request.user_code, "anna", true,
                                                 at_browser));
    auto second {m_store->ask_device_request (again->device_code, program)};
    ASSERT_TRUE (second.made);
    m_now += Store::device_idle - 1;
    EXPECT_TRUE (m_store->device_holder (second.made->token));
    m_now += Store::device_idle;
    EXPECT_FALSE (m_store->device_holder (second.made->token));
}

TEST_F (StoreTest, only_so_many_programs_wait_at_once)
{
    /* From one address. */
    std::vector<NewDeviceRequest> waiting;
    for (int64_t number = 0; number < Store::device_requests_per_address; ++number)
    {
        auto asked {m_store->begin_device_request ("gcse", program)};
        ASSERT_TRUE (asked) << number;
        waiting.push_back (*asked);
    }
    auto more {m_store->begin_device_request ("gcse", program)};
    ASSERT_FALSE (more);
    EXPECT_EQ (more.error ().code, "device.too-many");
    /* Another address is not held back by that. */
    ASSERT_TRUE (m_store->begin_device_request ("gcse", {"", "device", "", "203.0.113.8"}));
    /* When the old ones are too old, there is room again. */
    m_now += Store::device_request_life;
    ASSERT_TRUE (m_store->begin_device_request ("gcse", program));

    /* In all, whatever the addresses. */
    m_now += Store::device_request_life;
    for (int64_t number = 0; number < Store::most_device_requests; ++number)
        ASSERT_TRUE (m_store->begin_device_request (
            "gcse", {"", "device", "", "address-" + std::to_string (number)})) << number;
    auto full {m_store->begin_device_request ("gcse", {"", "device", "", "one-more"})};
    ASSERT_FALSE (full);
    EXPECT_EQ (full.error ().code, "device.too-many");
    /* The codes are all different. */
    std::set<std::string> codes;
    for (const auto& one : waiting)
        codes.insert (one.request.user_code);
    EXPECT_EQ (codes.size (), waiting.size ());
}

TEST_F (StoreTest, what_a_program_calls_itself_is_plain_and_short)
{
    for (const std::string& name :
         {std::string {}, std::string (65, 'a'), std::string {"gcse\non kontoret"},
          std::string {"gcse p\xc3\xa5 kontoret"}, std::string {"gcse\x7f"},
          std::string {"gcse\x1b[2J"}})
    {
        auto asked {m_store->begin_device_request (name, program)};
        ASSERT_FALSE (asked) << name;
        EXPECT_EQ (asked.error ().code, "device.name-invalid") << name;
    }
    EXPECT_TRUE (m_store->begin_device_request (std::string (64, 'a'), program));
    EXPECT_TRUE (m_store->begin_device_request ("gcse on <kontoret> & \"mer\"", program));
}

TEST_F (StoreTest, a_database_of_the_fifth_version_gets_the_table_of_programs)
{
    FILE_OF_SQLITE_ONLY ();
    active_user ("anna", true);
    auto session {m_store->create_session ("anna", "Firefox", cli)};
    ASSERT_TRUE (session);
    m_store.reset ();
    sqlite3* db = nullptr;
    ASSERT_EQ (sqlite3_open (m_path.c_str (), &db), SQLITE_OK);
    ASSERT_EQ (sqlite3_exec (db,
                             WITHOUT_ORGANISATIONS
                             "DROP TABLE device_requests; PRAGMA user_version = 5",
                             nullptr, nullptr, nullptr),
               SQLITE_OK) << sqlite3_errmsg (db);
    sqlite3_close (db);
    reopen ();
    EXPECT_TRUE (m_store->session_holder (session->token));
    auto asked {m_store->begin_device_request ("gcse", program)};
    ASSERT_TRUE (asked) << asked.error ().code;
    EXPECT_TRUE (m_store->device_request (asked->request.user_code));
}

/* --- Several organisations (design 24, section 2) ------------------------ */

namespace
{

CompanyRecord
a_company (char letter, const std::string& name)
{
    CompanyRecord company;
    company.id = std::string (32, letter);
    company.slug = std::string (12, letter);
    company.name = name;
    company.language = "sv";
    company.timezone = "Europe/Stockholm";
    company.storage_kind = "sqlite";
    company.storage_name = "book.gnucash";
    return company;
}

std::vector<std::string>
names_of (const std::vector<User>& users)
{
    std::vector<std::string> names;
    for (const auto& user : users)
        names.push_back (user.username);
    return names;
}

std::vector<std::string>
actions_of (const std::vector<AuditEntry>& log)
{
    std::vector<std::string> actions;
    for (const auto& entry : log)
        actions.push_back (entry.action);
    return actions;
}

bool
has (const std::vector<std::string>& all, const std::string& one)
{
    return std::find (all.begin (), all.end (), one) != all.end ();
}

} // namespace

TEST (Organisations, a_short_name_is_plain_and_made_out_of_the_name)
{
    for (const char* good : {"ab", "byran", "kund-7", "a-b-c", "0123456789abcdef0123456789abcdeg",
                             "0123456789abcdef0123456789abcde"})
        EXPECT_TRUE (valid_organisation_slug (good)) << good;
    for (const char* bad : {"", "a", "Byran", "-byran", "byran-", "by ran", "by/ran", "byr\xc3\xa5n",
                            "0123456789abcdef0123456789abcdef",
                            "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"})
        EXPECT_FALSE (valid_organisation_slug (bad)) << bad;
    EXPECT_EQ (organisation_slug_of ("Testbyrån AB"), "testbyran-ab");
    EXPECT_EQ (organisation_slug_of ("  Åke & Örjan  Ängström HB "), "ake-orjan-angstrom-hb");
    EXPECT_EQ (organisation_slug_of ("Café Æther Straße"), "cafe-aether-strasse");
    EXPECT_EQ (organisation_slug_of ("Kund/../../etc"), "kund-etc");
    /* What has no plain letter in it still gets a short name. */
    EXPECT_EQ (organisation_slug_of ("!!!"), "organisation");
    EXPECT_EQ (organisation_slug_of ("Ж"), "organisation");
    /* Never as long as an id, and never ending in a hyphen. */
    auto longest {organisation_slug_of (std::string (60, 'a'))};
    EXPECT_EQ (longest, std::string (31, 'a'));
    EXPECT_EQ (organisation_slug_of (std::string (30, 'a') + " b"), std::string (30, 'a'));
    EXPECT_TRUE (names_organisation ("testbyran-ab"));
    EXPECT_TRUE (names_organisation (std::string (32, 'a')));
    EXPECT_FALSE (names_organisation ("Testbyrån"));
    EXPECT_FALSE (names_organisation (""));
    EXPECT_FALSE (names_organisation (std::string (65, 'a')));
}

TEST_F (StoreTest, organisations_are_added_named_and_shut)
{
    auto first {m_store->this_organisation ()};
    ASSERT_TRUE (first);
    EXPECT_EQ (first->slug, "testbyran-ab");
    EXPECT_EQ (first->state, "active");
    EXPECT_EQ (first->id, m_store->organisation ());

    auto second {m_store->add_organisation ("Kunden & Co", "", cli)};
    ASSERT_TRUE (second) << second.error ().detail;
    EXPECT_EQ (second->slug, "kunden-co");
    EXPECT_EQ (second->users, 0);
    EXPECT_EQ (second->companies, 0);
    EXPECT_NE (second->id, first->id);
    /* The same name again is another organisation, with another short name. */
    auto third {m_store->add_organisation ("Kunden & Co", "", cli)};
    ASSERT_TRUE (third);
    EXPECT_EQ (third->slug, "kunden-co-2");
    EXPECT_EQ (m_store->add_organisation ("Annan", "kunden-co", cli).error ().code,
               "organisation.slug-taken");
    EXPECT_EQ (m_store->add_organisation ("", "", cli).error ().code,
               "organisation.name-invalid");
    EXPECT_EQ (m_store->add_organisation (std::string (201, 'a'), "", cli).error ().code,
               "organisation.name-invalid");
    for (const char* bad : {"a", "Kunden", "-a-", "a b", "0123456789abcdef0123456789abcdef"})
        EXPECT_EQ (m_store->add_organisation ("Annan", bad, cli).error ().code,
                   "organisation.slug-invalid") << bad;
    EXPECT_EQ (m_store->organisations ().size (), 3u);
    /* Found by its id and by its short name, and by nothing else. */
    EXPECT_EQ (m_store->organisation_by ("kunden-co")->id, second->id);
    EXPECT_EQ (m_store->organisation_by (second->id)->slug, "kunden-co");
    EXPECT_FALSE (m_store->organisation_by ("Kunden & Co"));
    EXPECT_FALSE (m_store->organisation_by (""));
    /* Adding one did not change which is asked in. */
    EXPECT_EQ (m_store->organisation (), first->id);

    auto changed {m_store->change_organisation (
        second->id, {std::string {"Kunden AB"}, std::string {"kunden"}, true}, cli)};
    ASSERT_TRUE (changed) << changed.error ().detail;
    EXPECT_EQ (changed->name, "Kunden AB");
    EXPECT_EQ (changed->slug, "kunden");
    EXPECT_EQ (changed->state, "suspended");
    EXPECT_FALSE (m_store->organisation_by ("kunden-co"));
    EXPECT_EQ (m_store->change_organisation (third->id, {{}, std::string {"kunden"}, {}}, cli)
                   .error ().code,
               "organisation.slug-taken");
    EXPECT_EQ (m_store->change_organisation (third->id, {{}, std::string {"K"}, {}}, cli)
                   .error ().code,
               "organisation.slug-invalid");
    EXPECT_EQ (m_store->change_organisation (std::string (32, '0'), {{}, {}, true}, cli)
                   .error ().code,
               "organisation.not-found");
    /* Its own short name again is no change. */
    EXPECT_TRUE (m_store->change_organisation (second->id, {{}, std::string {"kunden"}, {}}, cli));
    ASSERT_TRUE (m_store->change_organisation (second->id, {{}, {}, false}, cli));
    EXPECT_EQ (m_store->organisation_by ("kunden")->state, "active");

    /* In the server's log, and in the organisation's own. */
    m_store->enter ("");
    auto servers {actions_of (m_store->audit_log ())};
    EXPECT_EQ (std::count (servers.begin (), servers.end (), "organisation.created"), 2);
    EXPECT_EQ (std::count (servers.begin (), servers.end (), "organisation.changed"), 2);
    m_store->enter (second->id);
    auto theirs {actions_of (m_store->audit_log ())};
    EXPECT_EQ (std::count (theirs.begin (), theirs.end (), "organisation.created"), 1);
    EXPECT_EQ (std::count (theirs.begin (), theirs.end (), "organisation.changed"), 2);
    m_store->enter (first->id);
    EXPECT_FALSE (has (actions_of (m_store->audit_log ()), "organisation.changed"));

    /* Its own administrators give it another name and nothing else. */
    auto renamed {m_store->rename_organisation ("Testbyrån i Lund AB", cli)};
    ASSERT_TRUE (renamed);
    EXPECT_EQ (renamed->slug, "testbyran-ab");
    EXPECT_EQ (m_store->organisation_name (), "Testbyrån i Lund AB");
    EXPECT_EQ (m_store->rename_organisation ("", cli).error ().code,
               "organisation.name-invalid");
    m_store->enter ("");
    EXPECT_EQ (m_store->rename_organisation ("Ingen", cli).error ().code,
               "organisation.not-found");

    /* With several, a database that is opened is in none. */
    reopen ();
    EXPECT_EQ (m_store->organisation (), "");
    EXPECT_FALSE (m_store->this_organisation ());
}

TEST_F (StoreTest, what_is_one_organisations_is_not_found_in_another)
{
    auto first {m_store->organisation ()};
    active_user ("anna", true);
    active_user ("bob");
    auto alfa {a_company ('a', "Alfa AB")};
    ASSERT_TRUE (m_store->add_company (alfa, "", "anna", cli));
    ASSERT_TRUE (m_store->set_member (alfa.id, "bob", "reader", cli));
    auto annas {m_store->create_api_key ("anna", "Annas", "", "", 0, cli)};
    ASSERT_TRUE (annas);
    ASSERT_TRUE (m_store->add_sign_in_service (a_service ("byran"), cli));
    MailAccountRecord account;
    account.host = "mail.byran.test";
    account.port = 587;
    account.security = "starttls";
    account.from_address = "info@byran.test";
    account.sealed_password = "sealed";
    ASSERT_TRUE (m_store->set_mail_account (account, false, cli));
    m_store->set_two_factor_required (true, cli);

    auto second {m_store->add_organisation ("Kunden AB", "kunden", cli)};
    ASSERT_TRUE (second);
    m_store->enter (second->id);
    active_user ("cia", true);
    active_user ("dan");
    auto beta {a_company ('b', "Beta AB")};
    ASSERT_TRUE (m_store->add_company (beta, "", "cia", cli));
    auto cias {m_store->create_api_key ("cia", "Cias", "", "", 0, cli)};
    ASSERT_TRUE (cias);

    for (bool theirs : {false, true})
    {
        m_store->enter (theirs ? second->id : first);
        SCOPED_TRACE (theirs ? "in the second" : "in the first");
        const std::string mine {theirs ? "cia" : "anna"}, other {theirs ? "anna" : "cia"};
        const auto& own {theirs ? beta : alfa};
        const auto& foreign {theirs ? alfa : beta};

        /* Users. */
        EXPECT_EQ (names_of (m_store->users ()),
                   (theirs ? std::vector<std::string> {"cia", "dan"}
                           : std::vector<std::string> {"anna", "bob"}));
        EXPECT_TRUE (m_store->user (mine));
        EXPECT_FALSE (m_store->user (other));
        EXPECT_EQ (m_store->update_user (other, {{}, true, {}}, cli).error ().code,
                   "user.not-found");
        EXPECT_EQ (m_store->update_user (other, {{}, {}, true}, cli).error ().code,
                   "user.not-found");
        EXPECT_EQ (m_store->create_password_link (other, cli).error ().code, "user.not-found");
        EXPECT_FALSE (m_store->disable_second_factor (other, true, cli));
        /* The name is taken, all the same. */
        EXPECT_EQ (m_store->create_user (other, "", false, cli).error ().code, "user.exists");

        /* Companies and who is in them. */
        ASSERT_EQ (m_store->companies ().size (), 1u);
        EXPECT_EQ (m_store->companies ()[0].id, own.id);
        EXPECT_TRUE (m_store->company (own.id));
        EXPECT_FALSE (m_store->company (foreign.id));
        EXPECT_TRUE (m_store->members (foreign.id).empty ());
        EXPECT_FALSE (m_store->member_role (other, foreign.id));
        EXPECT_EQ (m_store->set_member (foreign.id, mine, "reader", cli).error ().code,
                   "company.not-found");
        EXPECT_EQ (m_store->set_member (own.id, other, "reader", cli).error ().code,
                   "user.not-found");
        EXPECT_EQ (m_store->remove_member (foreign.id, other, cli).error ().code,
                   "company.not-found");
        EXPECT_EQ (m_store->remove_company (foreign.id, cli).error ().code,
                   "company.not-found");
        EXPECT_EQ (m_store->organisation_of_company (foreign.id), theirs ? first : second->id);

        /* Keys. */
        EXPECT_TRUE (m_store->api_keys (other).empty ());
        EXPECT_EQ (m_store->create_api_key (other, "Smyg", "", "", 0, cli).error ().code,
                   "user.not-found");
        EXPECT_EQ (m_store->create_api_key (mine, "Fel", foreign.id, "", 0, cli).error ().code,
                   "company.not-found");
        EXPECT_FALSE (m_store->revoke_api_key (other, (theirs ? annas : cias)->key.id, cli));

        /* Sign-in services, the mail account and what is asked of all. */
        EXPECT_EQ (m_store->sign_in_services ().size (), theirs ? 0u : 1u);
        EXPECT_EQ (m_store->sign_in_service ("byran").has_value (), !theirs);
        EXPECT_EQ (m_store->mail_account ("").has_value (), !theirs);
        EXPECT_FALSE (m_store->mail_account (foreign.id));
        EXPECT_EQ (m_store->two_factor_required (), !theirs);

        /* The log. */
        for (const auto& entry : m_store->audit_log ({"", 1000, 0}))
        {
            EXPECT_NE (entry.target, other);
            EXPECT_NE (entry.target, foreign.id);
            EXPECT_NE (entry.company, foreign.id);
        }
        EXPECT_TRUE (m_store->audit_log ({foreign.id, 1000, 0}).empty ());
    }
    /* Nothing of that changed anything. */
    m_store->enter (first);
    EXPECT_EQ (m_store->members (alfa.id).size (), 2u);
    EXPECT_EQ (m_store->user ("anna")->state, "active");
    m_store->enter (second->id);
    EXPECT_EQ (m_store->user ("cia")->state, "active");
    EXPECT_TRUE (m_store->user ("cia")->administrator);

    /* A key is of the organisation that it was made in. */
    m_store->enter ("");
    auto holder {m_store->api_key_holder (cias->token)};
    ASSERT_TRUE (holder);
    EXPECT_EQ (holder->key.organisation, second->id);
    EXPECT_EQ (m_store->api_key_holder (annas->token)->key.organisation, first);

    /* In no organisation nothing of any is found, and nothing is added. */
    EXPECT_TRUE (m_store->users ().empty ());
    EXPECT_TRUE (m_store->companies ().empty ());
    EXPECT_FALSE (m_store->company (alfa.id));
    EXPECT_FALSE (m_store->user ("anna"));
    EXPECT_FALSE (m_store->create_user ("eve", "", false, cli));
    EXPECT_FALSE (m_store->add_company (a_company ('c', "Gamma AB"), "", "", cli));
    EXPECT_TRUE (m_store->sign_in_services ().empty ());
    for (const auto& entry : m_store->audit_log ({"", 1000, 0}))
        EXPECT_TRUE (entry.action.rfind ("organisation.", 0) == 0) << entry.action;
    /* What the gateway runs book hosts for is every company. */
    EXPECT_EQ (m_store->all_companies ().size (), 2u);
    ASSERT_TRUE (m_store->change_organisation (second->id, {{}, {}, true}, cli));
    for (const auto& hosted : m_store->all_companies ())
        EXPECT_EQ (hosted.suspended, hosted.company.id == beta.id);
    /* One that is shut gives its users no companies. */
    EXPECT_TRUE (m_store->companies_of ("cia").empty ());
    EXPECT_EQ (m_store->companies_of ("anna").size (), 1u);
}

TEST_F (StoreTest, a_guest_is_asked_in_says_yes_and_is_looked_after_at_home)
{
    auto first {m_store->organisation ()};
    active_user ("anna", true);
    auto alfa {a_company ('a', "Alfa AB")};
    ASSERT_TRUE (m_store->add_company (alfa, "", "anna", cli));
    auto second {m_store->add_organisation ("Kunden AB", "kunden", cli)};
    ASSERT_TRUE (second);
    m_store->enter (second->id);
    ASSERT_TRUE (m_store->create_user ("cia", "Cia Ek", true, cli, "cia@kunden.test"));
    auto link {m_store->create_password_link ("cia", cli)};
    ASSERT_TRUE (m_store->use_password_link (link->token, *hash_password ("ett långt lösenord"),
                                             {"", "link", "", ""}));
    EXPECT_EQ (m_store->default_organisation ("cia"), second->id);
    EXPECT_EQ (m_store->default_organisation ("anna"), first);
    EXPECT_EQ (m_store->default_organisation ("nobody"), "");

    m_store->enter (first);
    const Actor anna {"anna", "browser", "r1", ""};
    const Actor cia {"cia", "browser", "r2", ""};
    EXPECT_EQ (m_store->invite_guest ("nobody", false, anna).error ().code, "user.not-found");
    EXPECT_EQ (m_store->invite_guest ("Inte Ett Namn", false, anna).error ().code,
               "user.not-found");
    EXPECT_EQ (m_store->invite_guest ("anna", false, anna).error ().code, "user.exists");
    auto asked {m_store->invite_guest ("cia", false, anna)};
    ASSERT_TRUE (asked) << asked.error ().detail;
    /* Of one who has not answered, nothing but the name is told. */
    EXPECT_EQ (asked->username, "cia");
    EXPECT_EQ (asked->display_name, "cia");
    EXPECT_EQ (asked->email, "");
    EXPECT_TRUE (asked->guest);
    EXPECT_TRUE (asked->pending);
    EXPECT_FALSE (asked->member);
    EXPECT_EQ (asked->home, "");
    EXPECT_EQ (m_store->invite_guest ("cia", false, anna).error ().code, "user.exists");
    ASSERT_TRUE (m_store->user ("cia"));
    EXPECT_EQ (m_store->user ("cia")->display_name, "cia");
    EXPECT_TRUE (m_store->user ("cia")->pending);
    ASSERT_EQ (m_store->users ().size (), 2u);
    EXPECT_EQ (m_store->users ()[1].email, "");
    /* They are no member: no role, no key, and nothing of their account is
     * changed. What they are asked in as can be, and is still told of as
     * little. */
    EXPECT_EQ (m_store->set_member (alfa.id, "cia", "reader", anna).error ().code,
               "user.not-found");
    EXPECT_EQ (m_store->create_api_key ("cia", "Smyg", "", "", 0, anna).error ().code,
               "user.not-found");
    EXPECT_EQ (m_store->update_user ("cia", {"Hos oss", {}, {}}, anna).error ().code,
               "user.guest");
    EXPECT_EQ (m_store->update_user ("cia", {{}, true, {}}, anna).error ().code, "user.guest");
    auto as_more {m_store->update_user ("cia", {{}, {}, true}, anna)};
    ASSERT_TRUE (as_more) << as_more.error ().detail;
    EXPECT_TRUE (as_more->pending);
    EXPECT_EQ (as_more->display_name, "cia");
    /* It is what they are asked in as, and nothing that they are: not to
     * the organisation, and not to themselves. */
    EXPECT_TRUE (as_more->asked_as_administrator);
    EXPECT_FALSE (as_more->administrator);
    EXPECT_TRUE (m_store->user ("cia")->asked_as_administrator);
    EXPECT_FALSE (m_store->users ()[1].administrator);
    EXPECT_FALSE (m_store->organisations_of ("cia")[1].administrator);
    auto as_less {m_store->update_user ("cia", {{}, {}, false}, anna)};
    ASSERT_TRUE (as_less) << as_less.error ().detail;
    EXPECT_FALSE (as_less->asked_as_administrator);
    EXPECT_EQ (m_store->this_organisation ()->users, 1);
    EXPECT_EQ (m_store->default_organisation ("cia"), second->id);

    auto hers {m_store->organisations_of ("cia")};
    ASSERT_EQ (hers.size (), 2u);
    EXPECT_TRUE (hers[0].home);
    EXPECT_FALSE (hers[0].pending);
    EXPECT_TRUE (hers[0].administrator);
    EXPECT_EQ (hers[1].organisation.id, first);
    EXPECT_TRUE (hers[1].pending);
    EXPECT_EQ (hers[1].asked_by, "anna");
    EXPECT_FALSE (hers[1].home);

    /* Only one who was asked answers, and only the one that asked. */
    EXPECT_EQ (m_store->answer_invitation ("anna", first, true, anna).error ().code,
               "organisation.not-found");
    EXPECT_EQ (m_store->answer_invitation ("cia", second->id, true, cia).error ().code,
               "organisation.not-found");
    EXPECT_EQ (m_store->answer_invitation ("cia", "", true, cia).error ().code,
               "organisation.not-found");
    ASSERT_TRUE (m_store->answer_invitation ("cia", first, true, cia));
    EXPECT_EQ (m_store->answer_invitation ("cia", first, true, cia).error ().code,
               "organisation.not-found");

    /* Now she is seen as she is, and is a member. */
    auto seen {m_store->user ("cia")};
    ASSERT_TRUE (seen);
    EXPECT_EQ (seen->display_name, "Cia Ek");
    EXPECT_TRUE (seen->guest);
    EXPECT_FALSE (seen->pending);
    EXPECT_TRUE (seen->member);
    EXPECT_FALSE (seen->administrator);
    EXPECT_EQ (seen->home, second->id);
    EXPECT_EQ (m_store->this_organisation ()->users, 2);
    ASSERT_TRUE (m_store->set_member (alfa.id, "cia", "clerk", anna));
    auto key {m_store->create_api_key ("cia", "Hos byrån", "", "", 0, cia)};
    ASSERT_TRUE (key) << key.error ().detail;
    EXPECT_EQ (key->key.organisation, first);
    ASSERT_EQ (m_store->companies_of ("cia").size (), 1u);
    EXPECT_EQ (m_store->companies_of ("cia")[0].company.organisation, first);
    /* At home she is what she was. */
    EXPECT_EQ (m_store->default_organisation ("cia"), second->id);

    /* The account is its home's: here only whether she is an administrator. */
    EXPECT_EQ (m_store->update_user ("cia", {std::string {"Cia Gäst"}, {}, {}}, anna).error ().code,
               "user.guest");
    EXPECT_EQ (m_store->update_user ("cia", {{}, true, {}}, anna).error ().code, "user.guest");
    EXPECT_EQ (m_store->update_user ("cia", {.email = "cia@byran.test"}, anna).error ().code,
               "user.guest");
    EXPECT_EQ (m_store->create_password_link ("cia", anna).error ().code, "user.guest");
    EXPECT_EQ (m_store->disable_second_factor ("cia", true, anna).error ().code, "user.guest");
    ASSERT_TRUE (m_store->update_user ("cia", {{}, {}, true}, anna));
    EXPECT_TRUE (m_store->user ("cia")->administrator);
    ASSERT_TRUE (m_store->update_user ("cia", {{}, {}, false}, anna));
    m_store->enter (second->id);
    EXPECT_TRUE (m_store->user ("cia")->administrator);
    EXPECT_EQ (m_store->user ("cia")->email, "cia@kunden.test");
    EXPECT_FALSE (m_store->user ("cia")->guest);
    /* Shut out at home, she is shut out everywhere. */
    active_user ("dan", true);
    ASSERT_TRUE (m_store->update_user ("cia", {{}, true, {}}, cli));
    EXPECT_FALSE (m_store->api_key_holder (key->token));
    ASSERT_TRUE (m_store->update_user ("cia", {{}, false, {}}, cli));
    EXPECT_TRUE (m_store->api_key_holder (key->token));

    /* The home is not left; the other is, and what she had there goes. */
    EXPECT_EQ (m_store->end_membership ("cia", second->id, cia).error ().code, "user.home");
    EXPECT_EQ (m_store->end_membership ("anna", first, anna).error ().code, "user.home");
    EXPECT_EQ (m_store->end_membership ("nobody", first, anna).error ().code, "user.not-found");
    auto left {m_store->end_membership ("cia", first, cia)};
    ASSERT_TRUE (left) << left.error ().detail;
    EXPECT_EQ (*left, std::vector<std::string> {alfa.id});
    EXPECT_FALSE (m_store->api_key_holder (key->token));
    EXPECT_TRUE (m_store->companies_of ("cia").empty ());
    m_store->enter (first);
    EXPECT_FALSE (m_store->user ("cia"));
    EXPECT_FALSE (m_store->member_role ("cia", alfa.id));
    EXPECT_EQ (m_store->organisations_of ("cia").size (), 1u);
    EXPECT_EQ (m_store->end_membership ("cia", first, cia).error ().code, "user.not-found");

    /* One who says no, and one who is asked no more. */
    ASSERT_TRUE (m_store->invite_guest ("cia", true, anna));
    ASSERT_TRUE (m_store->answer_invitation ("cia", first, false, cia));
    EXPECT_FALSE (m_store->user ("cia"));
    ASSERT_TRUE (m_store->invite_guest ("cia", true, anna));
    ASSERT_TRUE (m_store->end_membership ("cia", first, anna));
    EXPECT_EQ (m_store->answer_invitation ("cia", first, true, cia).error ().code,
               "organisation.not-found");
    /* The last administrator that can sign in does not leave. */
    ASSERT_TRUE (m_store->invite_guest ("cia", true, anna));
    ASSERT_TRUE (m_store->answer_invitation ("cia", first, true, cia));
    ASSERT_TRUE (m_store->update_user ("anna", {{}, true, {}}, cli));
    EXPECT_EQ (m_store->end_membership ("cia", first, cia).error ().code,
               "user.last-administrator");

    auto log {actions_of (m_store->audit_log ({"", 1000, 0}))};
    for (const char* action : {"guest.asked", "guest.accepted", "guest.left", "guest.declined",
                               "guest.withdrawn"})
        EXPECT_TRUE (has (log, action)) << action;
    /* What the other organisation did with her account is not in this log. */
    m_store->enter (second->id);
    auto theirs {actions_of (m_store->audit_log ({"", 1000, 0}))};
    EXPECT_FALSE (has (theirs, "guest.asked"));
    EXPECT_TRUE (has (theirs, "user.disabled") || has (theirs, "user.updated") ||
                 has (theirs, "user.changed"));
}

TEST_F (StoreTest, the_owner_of_the_server_is_said_on_the_server_and_is_of_no_organisation)
{
    active_user ("anna", true);
    EXPECT_FALSE (m_store->user ("anna")->server_owner);
    EXPECT_EQ (m_store->set_server_owner ("nobody", true, cli).error ().code, "user.not-found");
    ASSERT_TRUE (m_store->set_server_owner ("anna", true, cli));
    ASSERT_TRUE (m_store->set_server_owner ("anna", true, cli));
    EXPECT_TRUE (m_store->user ("anna")->server_owner);
    EXPECT_TRUE (m_store->account ("anna")->server_owner);
    /* In the server's log, once, and not in the organisation's. */
    EXPECT_FALSE (has (actions_of (m_store->audit_log ()), "owner.set"));
    auto home {m_store->organisation ()};
    m_store->enter ("");
    auto servers {actions_of (m_store->audit_log ())};
    EXPECT_EQ (std::count (servers.begin (), servers.end (), "owner.set"), 1);
    /* Set for the user, whatever organisation is asked in. */
    ASSERT_TRUE (m_store->set_server_owner ("anna", false, cli));
    m_store->enter (home);
    EXPECT_FALSE (m_store->user ("anna")->server_owner);
}

TEST_F (StoreTest, a_database_of_the_sixth_version_gets_short_names_and_homes)
{
    FILE_OF_SQLITE_ONLY ();
    active_user ("anna", true);
    active_user ("bob");
    auto alfa {a_company ('a', "Alfa AB")};
    ASSERT_TRUE (m_store->add_company (alfa, "", "anna", cli));
    auto whole {m_store->create_api_key ("bob", "Allt", "", "", 0, cli)};
    auto bound {m_store->create_api_key ("anna", "Alfa", alfa.id, "reader", 0, cli)};
    ASSERT_TRUE (whole && bound);
    auto organisation {m_store->organisation ()};
    m_store.reset ();
    sqlite3* db = nullptr;
    ASSERT_EQ (sqlite3_open (m_path.c_str (), &db), SQLITE_OK);
    ASSERT_EQ (sqlite3_exec (db, WITHOUT_ORGANISATIONS "PRAGMA user_version = 6",
                             nullptr, nullptr, nullptr),
               SQLITE_OK) << sqlite3_errmsg (db);
    sqlite3_close (db);
    reopen ();
    /* The one organisation is the one that is asked in, as before. */
    EXPECT_EQ (m_store->organisation (), organisation);
    auto found {m_store->this_organisation ()};
    ASSERT_TRUE (found);
    EXPECT_EQ (found->slug, "testbyran-ab");
    EXPECT_EQ (found->state, "active");
    EXPECT_EQ (found->users, 2);
    EXPECT_EQ (found->companies, 1);
    for (const char* name : {"anna", "bob"})
    {
        auto user {m_store->user (name)};
        ASSERT_TRUE (user) << name;
        EXPECT_EQ (user->home, organisation) << name;
        EXPECT_FALSE (user->guest) << name;
        EXPECT_FALSE (user->pending) << name;
        EXPECT_TRUE (user->member) << name;
        EXPECT_FALSE (user->server_owner) << name;
        EXPECT_EQ (m_store->default_organisation (name), organisation) << name;
    }
    EXPECT_TRUE (m_store->user ("anna")->administrator);
    /* The keys that there were are the organisation's, and good. */
    for (const auto* key : {&*whole, &*bound})
    {
        auto holder {m_store->api_key_holder (key->token)};
        ASSERT_TRUE (holder);
        EXPECT_EQ (holder->key.organisation, organisation);
    }
    EXPECT_EQ (m_store->companies_of ("anna").size (), 1u);
    /* Another organisation can be added to it now. */
    EXPECT_TRUE (m_store->add_organisation ("Kunden AB", "", cli));
}

/* --- Quotas and registration (design 24, section 3) ------------------------ */

TEST_F (StoreTest, an_organisation_has_as_much_as_it_may_and_no_more)
{
    /* The first one has no limits. */
    auto first {m_store->this_organisation ()};
    ASSERT_TRUE (first);
    EXPECT_FALSE (first->quotas.companies || first->quotas.users ||
                  first->quotas.storage || first->quotas.mail);
    for (const char* what : {"companies", "users", "storage"})
        EXPECT_FALSE (m_store->full (what)) << what;
    EXPECT_FALSE (m_store->mail_spent (1000));
    active_user ("anna", true);

    Quotas quotas {2, 2, 1000, 3};
    auto second {m_store->add_organisation ("Kunden AB", "", cli, quotas)};
    ASSERT_TRUE (second) << second.error ().detail;
    EXPECT_EQ (second->quotas.companies, 2);
    EXPECT_EQ (second->quotas.users, 2);
    EXPECT_EQ (second->quotas.storage, 1000);
    EXPECT_EQ (second->quotas.mail, 3);
    for (const Quotas& bad : {Quotas {-1, {}, {}, {}}, Quotas {{}, -1, {}, {}},
                              Quotas {{}, {}, -1, {}}, Quotas {{}, {}, {}, -1},
                              Quotas {{}, {}, int64_t {1} << 60, {}}})
        EXPECT_EQ (m_store->add_organisation ("Ingen", "", cli, bad).error ().code,
                   "quota.invalid");
    EXPECT_EQ (m_store->organisations ().size (), 2u);

    /* Users: the ones on its list, whether they have said yes or not. */
    m_store->enter (second->id);
    ASSERT_TRUE (m_store->create_user ("cia", "", true, cli));
    ASSERT_TRUE (m_store->create_user ("dan", "", false, cli));
    EXPECT_EQ (m_store->create_user ("eva", "", false, cli).error ().code, "quota.users");
    EXPECT_EQ (m_store->invite_guest ("anna", false, cli).error ().code, "quota.users");
    EXPECT_FALSE (m_store->user ("eva"));
    EXPECT_EQ (m_store->full ("users")->code, "quota.users");

    /* Companies: the ones that are there. */
    auto alfa {a_company ('a', "Alfa AB")};
    auto beta {a_company ('b', "Beta AB")};
    ASSERT_TRUE (m_store->add_company (alfa, "", "cia", cli));
    ASSERT_TRUE (m_store->add_company (beta, "", "cia", cli));
    EXPECT_EQ (m_store->add_company (a_company ('c', "Gamma AB"), "", "cia", cli)
                   .error ().code,
               "quota.companies");
    auto usage {m_store->usage ()};
    EXPECT_EQ (usage.companies, 2);
    EXPECT_EQ (usage.users, 2);
    EXPECT_EQ (usage.stored, 0);
    EXPECT_EQ (usage.measured_at, 0);
    EXPECT_EQ (usage.mail, 0);

    /* Storage: what its companies were last measured to take. */
    m_store->set_stored (alfa.id, 600);
    EXPECT_EQ (m_store->usage ().measured_at, 0);
    m_now += 60;
    m_store->set_stored (beta.id, 300);
    EXPECT_EQ (m_store->usage ().stored, 900);
    EXPECT_EQ (m_store->usage ().measured_at, m_now - 60);
    EXPECT_FALSE (m_store->full ("storage"));
    m_store->set_stored (beta.id, 400);
    ASSERT_TRUE (m_store->full ("storage"));
    EXPECT_EQ (m_store->full ("storage")->code, "quota.storage");
    m_store->set_stored (beta.id, -5);
    EXPECT_EQ (m_store->usage ().stored, 600);

    /* Mail: what is on its way counts. */
    EXPECT_FALSE (m_store->mail_spent (2));
    EXPECT_TRUE (m_store->mail_spent (3));

    /* Each that is named is set; a lower limit takes nothing away. */
    OrganisationChange change;
    change.storage = std::optional<int64_t> {};
    change.users = std::optional<int64_t> {1};
    auto changed {m_store->change_organisation (second->id, change, cli)};
    ASSERT_TRUE (changed) << changed.error ().detail;
    EXPECT_FALSE (changed->quotas.storage);
    EXPECT_EQ (changed->quotas.users, 1);
    EXPECT_EQ (changed->quotas.companies, 2);
    EXPECT_EQ (changed->quotas.mail, 3);
    EXPECT_EQ (m_store->users ().size (), 2u);
    m_store->set_stored (beta.id, 1 << 30);
    EXPECT_FALSE (m_store->full ("storage"));
    OrganisationChange wrong;
    wrong.companies = std::optional<int64_t> {-1};
    EXPECT_EQ (m_store->change_organisation (second->id, wrong, cli).error ().code,
               "quota.invalid");
    EXPECT_EQ (m_store->organisation_by (second->id)->quotas.companies, 2);

    /* The other organisation is as it was. */
    EXPECT_EQ (m_store->usage_of (first->id).companies, 0);
    m_store->enter (first->id);
    EXPECT_EQ (m_store->usage ().users, 1);
    EXPECT_TRUE (m_store->create_user ("eva", "", false, cli));
    reopen ();
    EXPECT_EQ (m_store->organisation_by (second->id)->quotas.users, 1);
    EXPECT_EQ (m_store->usage_of (second->id).stored, 600 + (1 << 30));
}

TEST_F (StoreTest, one_who_registers_is_nobody_until_the_address_is_theirs_and_the_owner_says_yes)
{
    const Actor person {"", "registration", "", ""};
    constexpr int64_t a_day {86400};
    m_store->enter ("");
    NewRegistration wanted {"Nya Byrån AB", "lena", "Lena Ny", "lena@exempel.se", "192.0.2.1"};
    auto asked {m_store->request_registration (wanted, a_day, 20)};
    ASSERT_TRUE (asked) << asked.error ().detail;
    const auto& [registration, token] {*asked};
    EXPECT_EQ (registration.state, "unconfirmed");
    EXPECT_EQ (registration.expires_at, m_now + a_day);
    EXPECT_EQ (token.size (), 64u);
    /* What is stored of the token is its checksum. */
    EXPECT_EQ (everything_stored ().find (token), std::string::npos);
    /* Nobody's yet: not listed, and not answered. */
    EXPECT_TRUE (m_store->registrations (true).empty ());
    EXPECT_EQ (m_store->decide_registration (registration.id, true, {}, cli).error ().code,
               "registration.not-found");
    EXPECT_EQ (m_store->organisations ().size (), 1u);

    for (const std::string& none : {std::string {}, std::string (64, '0'), token + "0"})
        EXPECT_EQ (m_store->confirm_registration (none, true, {}, person).error ().code,
                   "registration.invalid");
    auto confirmed {m_store->confirm_registration (token, true, {}, person)};
    ASSERT_TRUE (confirmed) << confirmed.error ().detail;
    EXPECT_EQ (confirmed->registration.state, "waiting");
    EXPECT_EQ (confirmed->registration.confirmed_at, m_now);
    EXPECT_FALSE (confirmed->link);
    EXPECT_EQ (m_store->confirm_registration (token, true, {}, person).error ().code,
               "registration.invalid");
    EXPECT_EQ (m_store->organisations ().size (), 1u);
    ASSERT_EQ (m_store->registrations ().size (), 1u);
    EXPECT_EQ (m_store->registrations ()[0].id, registration.id);
    /* The name is hers while she waits, whatever the case. */
    auto same {wanted};
    same.email = "en.annan@exempel.se";
    EXPECT_EQ (m_store->request_registration (same, a_day, 20).error ().code, "user.exists");

    /* A yes makes the organisation, with her as its administrator. */
    Quotas quotas {1, 2, {}, {}};
    auto made {m_store->decide_registration (registration.id, true, quotas, cli)};
    ASSERT_TRUE (made) << made.error ().detail;
    EXPECT_EQ (made->registration.state, "approved");
    EXPECT_EQ (made->registration.decided_by, "cli:test");
    ASSERT_TRUE (made->link);
    auto organisation {m_store->organisation_by (made->registration.organisation_id)};
    ASSERT_TRUE (organisation);
    EXPECT_EQ (organisation->name, "Nya Byrån AB");
    EXPECT_EQ (organisation->quotas.companies, 1);
    EXPECT_EQ (organisation->quotas.users, 2);
    EXPECT_EQ (m_store->decide_registration (registration.id, false, {}, cli).error ().code,
               "registration.decided");
    EXPECT_TRUE (m_store->registrations ().empty ());
    EXPECT_EQ (m_store->registrations (true).size (), 1u);
    m_store->enter (organisation->id);
    auto lena {m_store->user ("lena")};
    ASSERT_TRUE (lena);
    EXPECT_TRUE (lena->administrator);
    EXPECT_EQ (lena->home, organisation->id);
    EXPECT_EQ (lena->display_name, "Lena Ny");
    EXPECT_TRUE (m_store->use_password_link (made->link->token,
                                             *hash_password ("ett långt lösenord"),
                                             {"", "link", "", ""}));
    m_store->enter ("");

    /* A no makes nothing, and gives the name back. */
    NewRegistration other {"Mias Måleri", "mia", "", "mia@exempel.se", "192.0.2.2"};
    auto second {m_store->request_registration (other, a_day, 20)};
    ASSERT_TRUE (second);
    EXPECT_EQ (second->first.display_name, "mia");
    ASSERT_TRUE (m_store->confirm_registration (second->second, true, {}, person));
    auto refused {m_store->decide_registration (second->first.id, false, {}, cli)};
    ASSERT_TRUE (refused);
    EXPECT_EQ (refused->registration.state, "refused");
    EXPECT_FALSE (refused->link);
    EXPECT_TRUE (refused->registration.organisation_id.empty ());
    EXPECT_EQ (m_store->organisations ().size (), 2u);
    other.email = "mia.tva@exempel.se";
    EXPECT_TRUE (m_store->request_registration (other, a_day, 20));

    /* Where anyone may register, the link is the yes, and the person is
     * the one who decided. */
    NewRegistration open {"Ullas Bokföring", "ulla", "Ulla", "ulla@exempel.se", ""};
    auto third {m_store->request_registration (open, a_day, 20)};
    ASSERT_TRUE (third);
    auto at_once {m_store->confirm_registration (third->second, false, quotas, person)};
    ASSERT_TRUE (at_once) << at_once.error ().detail;
    EXPECT_EQ (at_once->registration.state, "approved");
    EXPECT_EQ (at_once->registration.decided_by, "ulla");
    ASSERT_TRUE (at_once->link);
    EXPECT_EQ (m_store->organisations ().size (), 3u);

    /* A link is good for as long as it was said, and what was never
     * confirmed is forgotten. */
    NewRegistration late {"Veras Vård", "vera", "", "vera@exempel.se", ""};
    auto fourth {m_store->request_registration (late, a_day, 20)};
    ASSERT_TRUE (fourth);
    m_now += a_day + 1;
    EXPECT_EQ (m_store->confirm_registration (fourth->second, false, quotas, person)
                   .error ().code,
               "registration.invalid");
    EXPECT_TRUE (m_store->registration (fourth->first.id));
    late.username = "vera2";
    ASSERT_TRUE (m_store->request_registration (late, a_day, 20));
    EXPECT_FALSE (m_store->registration (fourth->first.id));

    /* What is wrong with a request is said of the field. */
    NewRegistration bad {"", "xerxes", "", "xerxes@exempel.se", ""};
    EXPECT_EQ (m_store->request_registration (bad, a_day, 20).error ().field, "organisation");
    bad = {"En Byrå", "X Y", "", "xerxes@exempel.se", ""};
    EXPECT_EQ (m_store->request_registration (bad, a_day, 20).error ().field, "username");
    bad = {"En Byrå", "xerxes", "", "ingen adress", ""};
    EXPECT_EQ (m_store->request_registration (bad, a_day, 20).error ().field, "email");

    /* In the server's log, and in no organisation's. */
    auto servers {actions_of (m_store->audit_log ())};
    for (const char* action : {"registration.asked", "registration.confirmed",
                               "registration.approved", "registration.refused"})
        EXPECT_TRUE (has (servers, action)) << action;
    /* An address that nobody has confirmed is not in the log. */
    for (const auto& entry : m_store->audit_log ({"", 1000, 0}))
        EXPECT_EQ (entry.detail.find ("vera@exempel.se"), std::string::npos);
}

TEST_F (StoreTest, only_so_many_register)
{
    constexpr int64_t a_day {86400};
    m_store->enter ("");
    int number {0};
    auto ask {[this, &number] (const std::string& address, const std::string& email,
                               int64_t most)
              {
                  ++number;
                  auto name {"person" + std::to_string (number)};
                  NewRegistration wanted {
                      "En Byrå", name, "",
                      email.empty () ? name + "@exempel.se" : email, address};
                  auto asked {m_store->request_registration (wanted, a_day, most)};
                  return asked ? std::string {} : asked.error ().code;
              }};
    /* On the whole server in an hour. */
    EXPECT_EQ (ask ("192.0.2.1", "", 2), "");
    EXPECT_EQ (ask ("192.0.2.2", "", 2), "");
    EXPECT_EQ (ask ("192.0.2.3", "", 2), "registration.limit");
    m_now += 3601;
    EXPECT_EQ (ask ("192.0.2.3", "", 2), "");

    /* From one address in an hour. */
    m_now += 2 * a_day;
    for (int count {0}; count < 5; ++count)
        EXPECT_EQ (ask ("192.0.2.9", "", 1000), "") << count;
    EXPECT_EQ (ask ("192.0.2.9", "", 1000), "registration.limit");
    EXPECT_EQ (ask ("192.0.2.10", "", 1000), "");
    /* An address that is not known is not counted as one. */
    for (int count {0}; count < 7; ++count)
        EXPECT_EQ (ask ("", "", 1000), "") << count;
    m_now += 3601;
    EXPECT_EQ (ask ("192.0.2.9", "", 1000), "");

    /* To one e-mail address in a day, however it is written. */
    m_now += 2 * a_day;
    EXPECT_EQ (ask ("192.0.2.11", "hit@exempel.se", 1000), "");
    EXPECT_EQ (ask ("192.0.2.12", "Hit@Exempel.se", 1000), "");
    EXPECT_EQ (ask ("192.0.2.13", "hit@exempel.se", 1000), "");
    EXPECT_EQ (ask ("192.0.2.14", "hit@exempel.se", 1000), "registration.limit");
    m_now += 3601;
    EXPECT_EQ (ask ("192.0.2.14", "hit@exempel.se", 1000), "registration.limit");
    m_now += a_day;
    EXPECT_EQ (ask ("192.0.2.14", "hit@exempel.se", 1000), "");
}

TEST_F (StoreTest, a_database_of_the_seventh_version_gets_quotas_and_registrations)
{
    FILE_OF_SQLITE_ONLY ();
    active_user ("anna", true);
    auto alfa {a_company ('a', "Alfa AB")};
    ASSERT_TRUE (m_store->add_company (alfa, "", "anna", cli));
    auto organisation {m_store->organisation ()};
    m_store.reset ();
    sqlite3* db = nullptr;
    ASSERT_EQ (sqlite3_open (m_path.c_str (), &db), SQLITE_OK);
    ASSERT_EQ (sqlite3_exec (db, WITHOUT_QUOTAS "PRAGMA user_version = 7", nullptr,
                             nullptr, nullptr),
               SQLITE_OK) << sqlite3_errmsg (db);
    sqlite3_close (db);
    reopen ();
    /* What there was has no limits, and has not been measured. */
    auto found {m_store->this_organisation ()};
    ASSERT_TRUE (found);
    EXPECT_EQ (found->id, organisation);
    EXPECT_FALSE (found->quotas.companies || found->quotas.users ||
                  found->quotas.storage || found->quotas.mail);
    auto usage {m_store->usage ()};
    EXPECT_EQ (usage.companies, 1);
    EXPECT_EQ (usage.users, 1);
    EXPECT_EQ (usage.stored, 0);
    EXPECT_EQ (usage.measured_at, 0);
    EXPECT_TRUE (m_store->create_user ("bob", "", false, cli));
    m_store->set_stored (alfa.id, 4096);
    EXPECT_EQ (m_store->usage ().stored, 4096);
    /* And somebody can register. */
    m_store->enter ("");
    NewRegistration wanted {"Nya Byrån AB", "lena", "", "lena@exempel.se", ""};
    EXPECT_TRUE (m_store->request_registration (wanted, 86400, 20));
}

TEST_F (StoreTest, a_database_of_the_eighth_version_has_companies_without_roles)
{
    FILE_OF_SQLITE_ONLY ();
    active_user ("anna", true);
    auto alfa {a_company ('a', "Alfa AB")};
    ASSERT_TRUE (m_store->add_company (alfa, "", "anna", cli));
    m_store.reset ();
    sqlite3* db = nullptr;
    ASSERT_EQ (sqlite3_open (m_path.c_str (), &db), SQLITE_OK);
    ASSERT_EQ (sqlite3_exec (db, WITHOUT_COMPANY_ROLES "PRAGMA user_version = 8",
                             nullptr, nullptr, nullptr),
               SQLITE_OK) << sqlite3_errmsg (db);
    sqlite3_close (db);
    reopen ();
    /* What there was is reached as the server's own role reaches it. */
    ASSERT_TRUE (m_store->company (alfa.id));
    EXPECT_EQ (m_store->company (alfa.id)->storage_role, "");
    /* What is made from now on says which role its database has, in every
     * way that a company is read. */
    auto beta {a_company ('b', "Beta AB")};
    beta.storage_kind = "postgres";
    beta.storage_name = "gcse_bbbbbbbbbbbb";
    beta.storage_role = "gcse_bbbbbbbbbbbb";
    ASSERT_TRUE (m_store->add_company (beta, "", "anna", cli));
    EXPECT_EQ (m_store->company (beta.id)->storage_role, "gcse_bbbbbbbbbbbb");
    for (const auto& hosted : m_store->all_companies ())
        EXPECT_EQ (hosted.company.storage_role,
                   hosted.company.id == beta.id ? "gcse_bbbbbbbbbbbb" : "")
            << hosted.company.name;
    for (const auto& company : m_store->companies ())
        EXPECT_EQ (company.storage_role, company.id == beta.id ? "gcse_bbbbbbbbbbbb" : "")
            << company.name;
}

/* --- Where the control database is kept (design 24, section 4) ----------- */

TEST (Database, a_place_is_a_file_or_a_database_on_a_server)
{
    EXPECT_FALSE (is_postgres ("/var/lib/gcse/control.sqlite"));
    EXPECT_FALSE (is_postgres ("postgres"));
    EXPECT_TRUE (is_postgres ("postgres://gnc:hemligt@127.0.0.1/gcse_control"));
    EXPECT_TRUE (is_postgres ("postgresql://gnc:hemligt@127.0.0.1/gcse_control"));
    auto place {postgres_location ("db.exempel.se", 5433, "gcse", "ett 'svårt' l\\ösen",
                                   "gcse_control")};
    EXPECT_TRUE (is_postgres (place));

    /* What is shown says which database and where, and never with what
     * it is connected to. */
    EXPECT_EQ (shown ("/var/lib/gcse/control.sqlite"), "/var/lib/gcse/control.sqlite");
    auto said {shown (place)};
    EXPECT_NE (said.find ("gcse_control"), std::string::npos);
    EXPECT_NE (said.find ("db.exempel.se"), std::string::npos);
    EXPECT_EQ (said.find ("svårt"), std::string::npos);
    EXPECT_EQ (said.find ("gcse "), std::string::npos);
    auto of_an_address {shown ("postgres://gnc:hemligt@127.0.0.1/gcse_control")};
    EXPECT_NE (of_an_address.find ("gcse_control"), std::string::npos);
    EXPECT_EQ (of_an_address.find ("hemligt"), std::string::npos);
    EXPECT_EQ (of_an_address.find ("gnc"), std::string::npos);
}

TEST (Database, a_statement_of_sqlite_is_said_the_way_postgresql_takes_it)
{
    EXPECT_EQ (statement_for_postgres ("SELECT a FROM t WHERE b = ?1 AND c = ?12"),
               "SELECT a FROM t WHERE b = $1 AND c = $12");
    /* What is inside quotation marks is text, and is left as it is. */
    EXPECT_EQ (statement_for_postgres ("SELECT '?1 it''s ?2', ?3"),
               "SELECT '?1 it''s ?2', $3");
    EXPECT_EQ (statement_for_postgres ("SELECT group_concat (role) FROM m WHERE u = ?1"),
               "SELECT string_agg (role, ',') FROM m WHERE u = $1");
    EXPECT_EQ (statement_for_postgres (
                   "SELECT (SELECT group_concat (lower (x)) FROM a WHERE k = ?2), ?1"),
               "SELECT (SELECT string_agg (lower (x), ',') FROM a WHERE k = $2), $1");
    /* A question mark without a number is nothing of ours. */
    EXPECT_EQ (statement_for_postgres ("SELECT '?' || ?1"), "SELECT '?' || $1");
}

TEST (Database, a_schema_of_sqlite_is_said_the_way_postgresql_takes_it)
{
    auto plain {schema_for_postgres (
        "CREATE TABLE things (\n  name TEXT PRIMARY KEY,\n  made_at INTEGER NOT NULL\n"
        ") STRICT;\n"
        "CREATE INDEX things_made ON things (made_at);\n"
        "ALTER TABLE things ADD COLUMN state TEXT NOT NULL DEFAULT 'new';\n")};
    /* Whole numbers are of 64 bits, text is compared byte by byte, and
     * the rows have the order they were made in. */
    EXPECT_NE (plain.find ("rowid BIGINT GENERATED ALWAYS AS IDENTITY"), std::string::npos)
        << plain;
    EXPECT_NE (plain.find ("name TEXT COLLATE \"C\" PRIMARY KEY"), std::string::npos) << plain;
    EXPECT_NE (plain.find ("made_at BIGINT NOT NULL"), std::string::npos) << plain;
    EXPECT_EQ (plain.find ("STRICT"), std::string::npos) << plain;
    EXPECT_EQ (plain.find ("INTEGER"), std::string::npos) << plain;
    EXPECT_NE (plain.find ("CREATE INDEX things_made ON things (made_at);"),
               std::string::npos) << plain;
    EXPECT_NE (plain.find ("ADD COLUMN state TEXT COLLATE \"C\" NOT NULL DEFAULT 'new'"),
               std::string::npos) << plain;

    /* A table that numbers its rows keeps doing so, and gets no second
     * number. */
    auto numbered {schema_for_postgres (
        "CREATE TABLE entries (\n  id INTEGER PRIMARY KEY AUTOINCREMENT,\n"
        "  what TEXT NOT NULL\n) STRICT;\n")};
    EXPECT_NE (numbered.find ("id BIGINT GENERATED BY DEFAULT AS IDENTITY PRIMARY KEY"),
               std::string::npos) << numbered;
    EXPECT_EQ (numbered.find ("rowid"), std::string::npos) << numbered;
    EXPECT_EQ (numbered.find ("AUTOINCREMENT"), std::string::npos) << numbered;
}

TEST_F (StoreTest, it_is_copied_to_another_place_with_all_that_is_in_it)
{
    active_user ("anna", true);
    active_user ("bob");
    auto alfa {a_company ('a', "Alfa AB")};
    ASSERT_TRUE (m_store->add_company (alfa, "", "anna", cli));
    ASSERT_TRUE (m_store->set_member (alfa.id, "bob", "reader", cli));
    auto session {m_store->create_session ("anna", "en webbläsare", {"anna", "web", "", ""})};
    ASSERT_TRUE (session) << session.error ().code;
    auto csrf {m_store->secret ("csrf")};
    auto entries {m_store->audit_log ().size ()};
    ASSERT_GT (entries, 3u);
    auto before {everything_stored ()};
    m_store.reset ();

    /* What is not there is not copied, and nothing is copied over what
     * is there. */
    auto file {m_directory + "/copy.sqlite"};
    EXPECT_EQ (Store::copy (m_directory + "/none.sqlite", file).error ().code,
               "store.missing");
    EXPECT_NE (::access (file.c_str (), F_OK), 0);
    EXPECT_EQ (Store::copy (m_path, m_path).error ().code, "store.exists");

    auto rows {Store::copy (m_path, file)};
    ASSERT_TRUE (rows) << rows.error ().code << ": " << rows.error ().detail;
    EXPECT_GT (*rows, 10);
    EXPECT_EQ (everything_in (file), before);
    struct stat status {};
    ASSERT_EQ (::stat (file.c_str (), &status), 0);
    EXPECT_EQ (status.st_mode & 0777, 0600u);
    /* The place it came from is as it was. */
    EXPECT_EQ (everything_stored (), before);
    EXPECT_EQ (Store::copy (m_path, file).error ().code, "store.exists");

    /* The copy is a control database like any other: the same people,
     * the same secrets, and what is made in it is numbered on from what
     * was there. */
    auto use {[&] (const std::string& where)
              {
                  auto opened {Store::open (where, clock ())};
                  ASSERT_TRUE (opened) << opened.error ().code << ": "
                                       << opened.error ().detail;
                  auto& copy {**opened};
                  EXPECT_EQ (copy.organisation_name (), "Testbyrån AB");
                  EXPECT_EQ (copy.secret ("csrf"), csrf);
                  EXPECT_EQ (copy.member_role ("bob", alfa.id), "reader");
                  EXPECT_TRUE (copy.session_holder (session->token));
                  auto log {copy.audit_log ()};
                  ASSERT_EQ (log.size (), entries);
                  auto latest {log.front ().id};
                  ASSERT_TRUE (copy.create_user ("cia", "", false, cli));
                  auto after {copy.audit_log ()};
                  ASSERT_EQ (after.size (), entries + 1);
                  EXPECT_EQ (after.front ().action, "user.created");
                  EXPECT_GT (after.front ().id, latest);
              }};
    use (file);

    if (on_postgres ())
    {
        /* And from a file to a server: the second database of the run. */
        auto second {postgres_server () + "/" + postgres_database ("_b")};
        ::unlink (file.c_str ());
        ASSERT_TRUE (Store::copy (m_path, file));
        auto there {Store::copy (file, second)};
        ASSERT_TRUE (there) << there.error ().code << ": " << there.error ().detail;
        EXPECT_EQ (*there, *rows);
        EXPECT_EQ (everything_in (second), before);
        EXPECT_EQ (Store::copy (file, second).error ().code, "store.exists");
        use (second);
    }
}

TEST_F (StoreTest, a_copy_that_fails_leaves_no_half_of_a_file)
{
    FILE_OF_SQLITE_ONLY ();
    active_user ("anna", true);
    m_store.reset ();
    /* A source that is no database. */
    auto text {m_directory + "/text"};
    std::ofstream {text} << "not a database, just some text\n";
    auto file {m_directory + "/copy.sqlite"};
    auto copied {Store::copy (text, file)};
    ASSERT_FALSE (copied);
    EXPECT_EQ (copied.error ().code, "store.failed");
    EXPECT_NE (::access (file.c_str (), F_OK), 0);
    ::unlink (text.c_str ());
}
