// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-gateway-store.cpp
 *  @brief The control database and the secrets: users, passwords, links
 *  to choose a password with, the last administrator and the log.
 */

#include <gtest/gtest.h>

#include <secrets.hpp>
#include <store.hpp>

#include <boost/json.hpp>

#include <sqlite3.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

using namespace gcse::gateway;

namespace
{

class Environment : public ::testing::Environment
{
public:
    void SetUp () override { ASSERT_TRUE (start_secrets ()); }
};
const auto* const environment {
    ::testing::AddGlobalTestEnvironment (new Environment)};

const Actor cli {"cli:test", "cli", "", ""};

class StoreTest : public ::testing::Test
{
protected:
    void SetUp () override
    {
        char directory[] {"/tmp/gcse-store-XXXXXX"};
        ASSERT_NE (::mkdtemp (directory), nullptr);
        m_directory = directory;
        m_path = m_directory + "/control.sqlite";
        auto made {Store::create (m_path, "Testbyrån AB", clock ())};
        ASSERT_TRUE (made) << made.error ().code << ": " << made.error ().detail;
        m_store = std::move (*made);
    }

    void TearDown () override
    {
        m_store.reset ();
        for (const char* suffix : {"", "-wal", "-shm"})
            ::unlink ((m_path + suffix).c_str ());
        ::rmdir (m_directory.c_str ());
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

    /* Everything that is in the database file, as text: to look for what
     * must not be there. */
    std::string everything_stored ()
    {
        sqlite3* db = nullptr;
        EXPECT_EQ (sqlite3_open_v2 (m_path.c_str (), &db, SQLITE_OPEN_READONLY,
                                    nullptr), SQLITE_OK);
        std::string all;
        for (const char* table :
             {"meta", "organisations", "users", "organisation_members", "companies",
              "memberships", "sessions", "api_keys", "password_links", "audit_log"})
        {
            sqlite3_stmt* statement = nullptr;
            EXPECT_EQ (sqlite3_prepare_v2 (
                           db, (std::string {"SELECT * FROM "} + table).c_str (), -1,
                           &statement, nullptr), SQLITE_OK) << table;
            while (sqlite3_step (statement) == SQLITE_ROW)
                for (int column = 0; column < sqlite3_column_count (statement);
                     ++column)
                    if (auto text {sqlite3_column_text (statement, column)})
                        all += std::string {reinterpret_cast<const char*> (text)} +
                            "\n";
            sqlite3_finalize (statement);
        }
        sqlite3_close (db);
        return all;
    }

    std::string m_directory;
    std::string m_path;
    std::unique_ptr<Store> m_store;
    int64_t m_now = 1796601600; /* 2026-12-07. */
};

} // namespace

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
    struct stat status {};
    ASSERT_EQ (::stat (m_path.c_str (), &status), 0);
    EXPECT_EQ (status.st_mode & 0777, 0600u);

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
