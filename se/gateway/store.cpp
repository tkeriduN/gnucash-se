// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file store.cpp
 *  @brief The control database. Every statement of SQL that the gateway
 *  has is in this file, in the dialect of SQLite; database.cpp runs it
 *  there or in PostgreSQL.
 */

#include "store.hpp"

#include "database.hpp"
#include "mail.hpp"
#include "secrets.hpp"

#include <cctype>
#include <roles.hpp>

#include <boost/json.hpp>

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <stdexcept>
#include <utility>

namespace json = boost::json;

namespace gcse::gateway
{

bool
valid_username (const std::string& name)
{
    if (name.size () < 3 || name.size () > 64)
        return false;
    auto plain {[] (char c)
                { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }};
    if (!plain (name.front ()))
        return false;
    return std::all_of (name.begin (), name.end (), [&] (char c)
                        {
                            return plain (c) || c == '.' || c == '_' || c == '@' ||
                                   c == '-';
                        });
}

bool
valid_service_id (const std::string& id)
{
    if (id.size () < 2 || id.size () > 32)
        return false;
    auto plain {[] (char c)
                { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }};
    return plain (id.front ()) && plain (id.back ()) &&
        std::all_of (id.begin (), id.end (),
                     [&] (char c) { return plain (c) || c == '-'; });
}

bool
valid_organisation_slug (const std::string& slug)
{
    auto plain {[] (char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }};
    if (slug.size () < 2 || slug.size () > 40 || !plain (slug.front ()) ||
        !plain (slug.back ()))
        return false;
    for (char c : slug)
        if (!plain (c) && c != '-')
            return false;
    /* An id is 32 hexadecimal digits: a short name is never taken for one. */
    return slug.size () != 32 ||
        slug.find_first_not_of ("0123456789abcdef") != std::string::npos;
}

bool
names_organisation (const std::string& text)
{
    return valid_organisation_slug (text) ||
        (text.size () == 32 &&
         text.find_first_not_of ("0123456789abcdef") == std::string::npos);
}

std::string
organisation_slug_of (const std::string& name)
{
    /* The letters of Latin-1 that have a plain one to stand in for them,
     * as the second byte of their two in UTF-8 (after 0xC3), capital and
     * small alike: "Testbyrån" is "testbyran", not "testbyr-n". */
    static const char* const plain[32] {
        "a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i",
        "d", "n", "o", "o", "o", "o", "o", "",  "o", "u", "u", "u", "u", "y", "th", "ss"};
    std::string slug;
    auto letters {[&slug] (const std::string& some)
                  {
                      if (some.empty () && !slug.empty () && slug.back () != '-')
                          slug.push_back ('-');
                      slug += some;
                  }};
    for (size_t i {0}; i < name.size () && slug.size () < 32; ++i)
    {
        auto c {static_cast<unsigned char> (name[i])};
        if (c >= 'A' && c <= 'Z')
            c = static_cast<unsigned char> (c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            letters (std::string (1, static_cast<char> (c)));
        else if (c == 0xC3 && i + 1 < name.size () &&
                 (static_cast<unsigned char> (name[i + 1]) & 0xC0) == 0x80)
        {
            auto second {static_cast<unsigned char> (name[++i])};
            letters (second == 0xBF ? "y" : plain[second & 0x1F]);
        }
        else
            letters ("");
    }
    /* Never 32 characters: that is what an id is. */
    if (slug.size () > 31)
        slug.resize (31);
    while (!slug.empty () && slug.back () == '-')
        slug.pop_back ();
    return valid_organisation_slug (slug) ? slug : std::string {"organisation"};
}

namespace
{

/* What the database throws when it cannot do what it was asked
 * (database.hpp): thrown past the callers and answered as a failure of the
 * server. */
using StoreError = DatabaseError;

/* The first version of the database. A change to it after the gateway
 * has been in use is a new entry in migrations below, never an edit
 * here. */
const char* schema_1 {R"sql(
CREATE TABLE meta (
  key TEXT PRIMARY KEY,
  value TEXT NOT NULL
) STRICT;

CREATE TABLE organisations (
  id TEXT PRIMARY KEY,
  name TEXT NOT NULL,
  created_at INTEGER NOT NULL
) STRICT;

CREATE TABLE users (
  username TEXT PRIMARY KEY,
  display_name TEXT NOT NULL,
  password_hash TEXT,
  state TEXT NOT NULL CHECK (state IN ('invited', 'active', 'disabled')),
  auth_version INTEGER NOT NULL DEFAULT 1,
  created_at INTEGER NOT NULL,
  last_login_at INTEGER
) STRICT;

CREATE TABLE organisation_members (
  organisation_id TEXT NOT NULL REFERENCES organisations (id),
  username TEXT NOT NULL REFERENCES users (username),
  administrator INTEGER NOT NULL DEFAULT 0 CHECK (administrator IN (0, 1)),
  PRIMARY KEY (organisation_id, username)
) STRICT;
CREATE INDEX organisation_members_user ON organisation_members (username);

CREATE TABLE companies (
  id TEXT PRIMARY KEY,
  organisation_id TEXT NOT NULL REFERENCES organisations (id),
  slug TEXT NOT NULL UNIQUE,
  name TEXT NOT NULL,
  organisation_number TEXT NOT NULL DEFAULT '',
  language TEXT NOT NULL,
  timezone TEXT NOT NULL,
  storage_kind TEXT NOT NULL CHECK (storage_kind IN ('sqlite', 'postgres')),
  storage_name TEXT NOT NULL,
  state TEXT NOT NULL CHECK (state IN ('creating', 'active', 'disabled')),
  clean_stop INTEGER NOT NULL DEFAULT 1 CHECK (clean_stop IN (0, 1)),
  last_load_ms INTEGER,
  create_key TEXT UNIQUE,
  created_at INTEGER NOT NULL,
  created_by TEXT NOT NULL
) STRICT;

CREATE TABLE memberships (
  username TEXT NOT NULL REFERENCES users (username),
  company_id TEXT NOT NULL REFERENCES companies (id),
  role TEXT NOT NULL
    CHECK (role IN ('administrator', 'accountant', 'clerk', 'reader')),
  created_at INTEGER NOT NULL,
  created_by TEXT NOT NULL,
  PRIMARY KEY (username, company_id)
) STRICT;
CREATE INDEX memberships_company ON memberships (company_id);

CREATE TABLE sessions (
  id_hash TEXT PRIMARY KEY,
  handle TEXT NOT NULL UNIQUE,
  username TEXT NOT NULL REFERENCES users (username),
  auth_version INTEGER NOT NULL,
  created_at INTEGER NOT NULL,
  last_seen_at INTEGER NOT NULL,
  expires_at INTEGER NOT NULL,
  user_agent TEXT NOT NULL DEFAULT '',
  ip TEXT NOT NULL DEFAULT ''
) STRICT;
CREATE INDEX sessions_user ON sessions (username);

CREATE TABLE api_keys (
  key_id TEXT PRIMARY KEY,
  username TEXT NOT NULL REFERENCES users (username),
  name TEXT NOT NULL,
  secret_hash TEXT NOT NULL,
  company_id TEXT REFERENCES companies (id),
  role_cap TEXT
    CHECK (role_cap IS NULL
           OR role_cap IN ('administrator', 'accountant', 'clerk', 'reader')),
  created_at INTEGER NOT NULL,
  expires_at INTEGER,
  last_used_at INTEGER,
  revoked_at INTEGER
) STRICT;
CREATE INDEX api_keys_user ON api_keys (username);

CREATE TABLE password_links (
  token_hash TEXT PRIMARY KEY,
  username TEXT NOT NULL REFERENCES users (username),
  created_at INTEGER NOT NULL,
  expires_at INTEGER NOT NULL,
  used_at INTEGER,
  created_by TEXT NOT NULL
) STRICT;
CREATE INDEX password_links_user ON password_links (username);

CREATE TABLE audit_log (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  at INTEGER NOT NULL,
  organisation_id TEXT NOT NULL,
  actor TEXT NOT NULL,
  action TEXT NOT NULL,
  target_type TEXT NOT NULL DEFAULT '',
  target TEXT NOT NULL DEFAULT '',
  company_id TEXT,
  detail TEXT NOT NULL DEFAULT '{}',
  request_id TEXT NOT NULL DEFAULT '',
  ip TEXT NOT NULL DEFAULT '',
  login TEXT NOT NULL DEFAULT ''
) STRICT;
CREATE INDEX audit_log_company ON audit_log (company_id, id);
)sql"};

/* E-mail (design 15): where a user's invitation can be sent, the mail
 * accounts of the server (owner '') and of the companies, and what was
 * sent with them. */
const char* schema_2 {R"sql(
ALTER TABLE users ADD COLUMN email TEXT NOT NULL DEFAULT '';

CREATE TABLE mail_accounts (
  organisation_id TEXT NOT NULL REFERENCES organisations (id),
  owner TEXT NOT NULL,
  host TEXT NOT NULL,
  port INTEGER NOT NULL CHECK (port BETWEEN 1 AND 65535),
  security TEXT NOT NULL CHECK (security IN ('tls', 'starttls')),
  username TEXT NOT NULL DEFAULT '',
  sealed_password TEXT NOT NULL DEFAULT '',
  from_name TEXT NOT NULL DEFAULT '',
  from_address TEXT NOT NULL,
  reply_to TEXT NOT NULL DEFAULT '',
  signature TEXT NOT NULL DEFAULT '',
  updated_at INTEGER NOT NULL,
  updated_by TEXT NOT NULL,
  PRIMARY KEY (organisation_id, owner)
) STRICT;

CREATE TABLE mail_log (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  at INTEGER NOT NULL,
  organisation_id TEXT NOT NULL,
  owner TEXT NOT NULL,
  kind TEXT NOT NULL CHECK (kind IN ('message', 'test', 'invitation')),
  sender TEXT NOT NULL,
  recipients TEXT NOT NULL,
  subject TEXT NOT NULL,
  attachments TEXT NOT NULL DEFAULT '[]',
  sent INTEGER NOT NULL CHECK (sent IN (0, 1)),
  code TEXT NOT NULL DEFAULT '',
  reply TEXT NOT NULL DEFAULT '',
  message_id TEXT NOT NULL DEFAULT '',
  request_id TEXT NOT NULL DEFAULT '',
  idempotency_key TEXT NOT NULL DEFAULT ''
) STRICT;
CREATE INDEX mail_log_owner ON mail_log (organisation_id, owner, id);
CREATE INDEX mail_log_key ON mail_log (organisation_id, owner, idempotency_key)
  WHERE idempotency_key <> '';
)sql"};

/* A company that is removed stays in the register, marked with when and
 * by whom: what is in the log about it still has a name, and its books are
 * known when they are found in the trash. */
const char* schema_3 {R"sql(
ALTER TABLE companies ADD COLUMN removed_at INTEGER;
ALTER TABLE companies ADD COLUMN removed_by TEXT NOT NULL DEFAULT '';
)sql"};

/* Sign-in (design 22). The second factor: a user's secret, sealed, with
 * the step of the last code that was accepted; a secret that was shown
 * and is not yet proved; recovery codes, hashed with the server's key.
 * An organisation may require the factor. A session says how its user
 * showed who they are. */
const char* schema_4 {R"sql(
ALTER TABLE users ADD COLUMN totp_secret TEXT NOT NULL DEFAULT '';
ALTER TABLE users ADD COLUMN totp_since INTEGER NOT NULL DEFAULT 0;
ALTER TABLE users ADD COLUMN totp_last_step INTEGER NOT NULL DEFAULT 0;
ALTER TABLE users ADD COLUMN totp_pending TEXT NOT NULL DEFAULT '';
ALTER TABLE users ADD COLUMN totp_pending_until INTEGER NOT NULL DEFAULT 0;

CREATE TABLE recovery_codes (
  username TEXT NOT NULL REFERENCES users (username),
  code_hash TEXT NOT NULL,
  used_at INTEGER,
  PRIMARY KEY (username, code_hash)
) STRICT;

ALTER TABLE organisations ADD COLUMN two_factor_required INTEGER NOT NULL DEFAULT 0
  CHECK (two_factor_required IN (0, 1));

ALTER TABLE sessions ADD COLUMN via TEXT NOT NULL DEFAULT 'password';
)sql"};

/* Sign-in services (design 22, section 3): the services of an
 * organisation, with the client secret sealed, and who at a service is
 * which user here. A session that was begun through a service names it,
 * so that it ends when the service or the user's link is taken away. */
const char* schema_5 {R"sql(
CREATE TABLE sign_in_services (
  organisation_id TEXT NOT NULL REFERENCES organisations (id),
  id TEXT NOT NULL,
  name TEXT NOT NULL,
  issuer TEXT NOT NULL,
  client_id TEXT NOT NULL,
  sealed_secret TEXT NOT NULL,
  trust_email INTEGER NOT NULL DEFAULT 0 CHECK (trust_email IN (0, 1)),
  create_users INTEGER NOT NULL DEFAULT 0 CHECK (create_users IN (0, 1)),
  enabled INTEGER NOT NULL DEFAULT 1 CHECK (enabled IN (0, 1)),
  created_at INTEGER NOT NULL,
  created_by TEXT NOT NULL,
  PRIMARY KEY (organisation_id, id)
) STRICT;

CREATE TABLE identities (
  organisation_id TEXT NOT NULL,
  service TEXT NOT NULL,
  subject TEXT NOT NULL,
  username TEXT NOT NULL REFERENCES users (username),
  linked_at INTEGER NOT NULL,
  PRIMARY KEY (organisation_id, service, subject),
  FOREIGN KEY (organisation_id, service)
    REFERENCES sign_in_services (organisation_id, id) ON DELETE CASCADE
) STRICT;
CREATE INDEX identities_user ON identities (username);

ALTER TABLE sessions ADD COLUMN service TEXT NOT NULL DEFAULT '';
)sql"};

/* Programs that are let in with a code (design 22, section 5). Of the
 * code that only the program has, a hash is kept; the short code is what
 * its user types, and is kept as it is for as long as the request waits.
 * A request that is approved names the user, and becomes a session when
 * the program next asks: no token waits here. It is the yes of a user
 * with the password that they had then; after another password it is
 * worth nothing. */
const char* schema_6 {R"sql(
CREATE TABLE device_requests (
  device_hash TEXT PRIMARY KEY,
  user_code TEXT NOT NULL UNIQUE,
  name TEXT NOT NULL,
  address TEXT NOT NULL DEFAULT '',
  created_at INTEGER NOT NULL,
  expires_at INTEGER NOT NULL,
  last_asked_at INTEGER NOT NULL DEFAULT 0,
  state TEXT NOT NULL DEFAULT 'pending'
    CHECK (state IN ('pending', 'approved', 'denied')),
  username TEXT REFERENCES users (username),
  auth_version INTEGER
) STRICT;
CREATE INDEX device_requests_address ON device_requests (address);
)sql"};

/* Several organisations on one server (design 24, section 2). An
 * organisation has a short name and can be suspended. A user has a home
 * organisation, which looks after the account, and may be the server's
 * owner. A member may be one who was asked in from elsewhere and has not
 * said yes yet. A key is for one organisation. The short names of the
 * organisations that there are already are set after this has run
 * (Impl::migrate): they are made out of the names. */
const char* schema_7 {R"sql(
ALTER TABLE organisations ADD COLUMN slug TEXT NOT NULL DEFAULT '';
ALTER TABLE organisations ADD COLUMN state TEXT NOT NULL DEFAULT 'active';
CREATE UNIQUE INDEX organisations_slug ON organisations (slug) WHERE slug <> '';

ALTER TABLE users ADD COLUMN home_organisation TEXT NOT NULL DEFAULT '';
ALTER TABLE users ADD COLUMN server_owner INTEGER NOT NULL DEFAULT 0;
UPDATE users SET home_organisation = COALESCE (
  (SELECT m.organisation_id FROM organisation_members m
    WHERE m.username = users.username ORDER BY m.rowid LIMIT 1), '');

ALTER TABLE organisation_members ADD COLUMN pending INTEGER NOT NULL DEFAULT 0;
ALTER TABLE organisation_members ADD COLUMN created_at INTEGER NOT NULL DEFAULT 0;
ALTER TABLE organisation_members ADD COLUMN created_by TEXT NOT NULL DEFAULT '';

ALTER TABLE api_keys ADD COLUMN organisation_id TEXT NOT NULL DEFAULT '';
UPDATE api_keys SET organisation_id = COALESCE (
  (SELECT c.organisation_id FROM companies c WHERE c.id = api_keys.company_id),
  (SELECT u.home_organisation FROM users u WHERE u.username = api_keys.username),
  '');
)sql"};

/* Quotas and registration (design 24, section 3). An organisation may have
 * a most of companies, of users, of bytes stored and of messages in an
 * hour; NULL is no limit. A company has what it was last measured to take.
 * A registration is somebody's request for an organisation of their own:
 * what is stored of its token is the checksum. */
const char* schema_8 {R"sql(
ALTER TABLE organisations ADD COLUMN quota_companies INTEGER;
ALTER TABLE organisations ADD COLUMN quota_users INTEGER;
ALTER TABLE organisations ADD COLUMN quota_storage INTEGER;
ALTER TABLE organisations ADD COLUMN quota_mail INTEGER;

ALTER TABLE companies ADD COLUMN stored_bytes INTEGER NOT NULL DEFAULT 0;
ALTER TABLE companies ADD COLUMN stored_at INTEGER NOT NULL DEFAULT 0;

CREATE TABLE registrations (
  id TEXT PRIMARY KEY,
  token_hash TEXT NOT NULL UNIQUE,
  organisation_name TEXT NOT NULL,
  username TEXT NOT NULL,
  display_name TEXT NOT NULL,
  email TEXT NOT NULL,
  address TEXT NOT NULL DEFAULT '',
  state TEXT NOT NULL
    CHECK (state IN ('unconfirmed', 'waiting', 'approved', 'refused')),
  created_at INTEGER NOT NULL,
  expires_at INTEGER NOT NULL,
  confirmed_at INTEGER NOT NULL DEFAULT 0,
  decided_at INTEGER NOT NULL DEFAULT 0,
  decided_by TEXT NOT NULL DEFAULT '',
  organisation_id TEXT NOT NULL DEFAULT ''
) STRICT;
CREATE INDEX registrations_state ON registrations (state, created_at);
)sql"};

/* Version 9: a company whose books are in a database of PostgreSQL can
 * have a role of its own there, which its book host signs in as; empty for
 * one that is reached as the gateway's role (design 24, section 5.2). */
const char* schema_9 {R"sql(
ALTER TABLE companies ADD COLUMN storage_role TEXT NOT NULL DEFAULT '';
)sql"};

/* What takes a database from one version to the next, in order: the
 * entry at index N makes version N + 1. */
const std::vector<const char*> migrations {schema_1, schema_2, schema_3, schema_4,
                                           schema_5, schema_6, schema_7, schema_8,
                                           schema_9};

Failure
refused (std::string code, std::string detail, std::string field = "")
{
    return {std::move (code), std::move (detail), std::move (field)};
}

/* The account of one who looks after the server is the server's to look
 * after: it is changed by its owner, and on the server itself with
 * gcse-gateway. An administrator of the organisation that the account is
 * at home in would otherwise be an owner of the server in effect, by a
 * link to choose its password, a reset of its second factor or another
 * address for its mail. Nothing when @a actor may. */
std::optional<Failure>
kept_from (const User& user, const Actor& actor)
{
    if (!user.server_owner || actor.login == "cli" || actor.name == user.username)
        return std::nullopt;
    return refused ("user.server-owner",
                    "The user looks after the server: the account is changed by the "
                    "user, or on the server with gcse-gateway.");
}

User
read_user (const Statement& row)
{
    User user;
    user.username = row.column_text (0);
    user.display_name = row.column_text (1);
    user.state = row.column_text (2);
    user.auth_version = row.column_integer (3);
    user.created_at = row.column_integer (4);
    user.last_login_at = row.column_integer (5);
    user.administrator = row.column_integer (6) != 0;
    user.email = row.column_text (7);
    user.two_factor = row.column_integer (8) != 0;
    /* The ids have no comma in them. */
    auto services {row.column_text (9)};
    for (size_t at = 0; at < services.size ();)
    {
        auto end {std::min (services.find (',', at), services.size ())};
        user.sign_in_services.push_back (services.substr (at, end - at));
        at = end + 1;
    }
    std::sort (user.sign_in_services.begin (), user.sign_in_services.end ());
    user.home = row.column_text (10);
    bool listed {row.column_integer (11) != 0};
    user.pending = listed && row.column_integer (12) != 0;
    user.member = listed && !user.pending;
    user.asked_as_administrator = user.pending && row.column_integer (15) != 0;
    user.guest = listed && user.home != row.column_text (14);
    user.server_owner = row.column_integer (13) != 0;
    return user;
}

CompanyRecord
read_company (const Statement& row)
{
    CompanyRecord company;
    company.id = row.column_text (0);
    company.slug = row.column_text (1);
    company.name = row.column_text (2);
    company.organisation_number = row.column_text (3);
    company.language = row.column_text (4);
    company.timezone = row.column_text (5);
    company.storage_kind = row.column_text (6);
    company.storage_name = row.column_text (7);
    company.state = row.column_text (8);
    company.clean_stop = row.column_integer (9) != 0;
    company.last_load_ms = row.column_integer (10);
    company.created_at = row.column_integer (11);
    company.created_by = row.column_text (12);
    company.removed_at = row.column_integer (13);
    company.removed_by = row.column_text (14);
    company.organisation = row.column_text (15);
    company.storage_role = row.column_text (16);
    return company;
}

const char* select_company {
    "SELECT id, slug, name, organisation_number, language, timezone, storage_kind,"
    "       storage_name, state, clean_stop, COALESCE (last_load_ms, 0), created_at,"
    "       created_by, COALESCE (removed_at, 0), removed_by, organisation_id,"
    "       storage_role"
    "  FROM companies"};

ApiKey
read_key (const Statement& row)
{
    ApiKey key;
    key.id = row.column_text (0);
    key.username = row.column_text (1);
    key.name = row.column_text (2);
    key.company = row.column_text (3);
    key.role_cap = row.column_text (4);
    key.created_at = row.column_integer (5);
    key.expires_at = row.column_integer (6);
    key.last_used_at = row.column_integer (7);
    key.revoked_at = row.column_integer (8);
    key.organisation = row.column_text (9);
    return key;
}

const char* select_key {
    "SELECT key_id, username, name, COALESCE (company_id, ''),"
    "       COALESCE (role_cap, ''), created_at, COALESCE (expires_at, 0),"
    "       COALESCE (last_used_at, 0), COALESCE (revoked_at, 0), organisation_id"
    "  FROM api_keys"};

/* The parts of a key as it is written: "gcse_ID_SECRET". */
bool
split_token (const std::string& token, std::string& id, std::string& secret)
{
    const std::string prefix {"gcse_"};
    constexpr size_t id_length = 16, secret_length = 64;
    if (token.size () != prefix.size () + id_length + 1 + secret_length ||
        token.rfind (prefix, 0) != 0 || token[prefix.size () + id_length] != '_')
        return false;
    id = token.substr (prefix.size (), id_length);
    secret = token.substr (prefix.size () + id_length + 1);
    const char* digits {"0123456789abcdef"};
    return id.find_first_not_of (digits) == std::string::npos &&
        secret.find_first_not_of (digits) == std::string::npos;
}

/* A user as seen from an organisation (?1): whether they are a member of
 * it, an administrator of it, a guest in it. One who is asked in and has
 * not said yes is no administrator yet. */
const char* select_user {
    "SELECT u.username, u.display_name, u.state, u.auth_version, u.created_at,"
    "       COALESCE (u.last_login_at, 0),"
    "       CASE WHEN m.administrator = 1 AND m.pending = 0 THEN 1 ELSE 0 END,"
    "       u.email,"
    "       u.totp_secret <> '',"
    "       COALESCE ((SELECT group_concat (DISTINCT i.service) FROM identities i"
    "                   WHERE i.username = u.username AND i.organisation_id = ?1), ''),"
    "       u.home_organisation, m.username IS NOT NULL, COALESCE (m.pending, 0),"
    "       u.server_owner, ?1, COALESCE (m.administrator, 0)"
    "  FROM users u"
    "  LEFT JOIN organisation_members m"
    "         ON m.username = u.username AND m.organisation_id = ?1"};

/* What an organisation is told of one whom it has asked in and who has not
 * answered: the name that it typed and what it asked them in as, and nothing
 * that it did not know. */
User
unanswered (const User& user)
{
    User shown;
    shown.username = user.username;
    shown.display_name = user.username;
    shown.state = "active";
    shown.home = "";
    shown.guest = true;
    shown.pending = true;
    shown.asked_as_administrator = user.asked_as_administrator;
    return shown;
}

} // namespace

struct Store::Impl
{
    std::unique_ptr<Database> database;
    Database* db = nullptr;
    Clock clock;

    int64_t now () const { return clock (); }

    /* Open the database: a file of SQLite, which is made if @a create
     * says so, or a database on a PostgreSQL server. */
    void connect (const std::string& where, bool create)
    {
        database = Database::open (where, create);
        db = database.get ();
    }

    /* Bring the database to the version of this program. The version is
     * read inside the transaction that changes it: of two processes that
     * start at once, the second finds the work done. */
    void migrate ()
    {
        if (db->version () > static_cast<int> (migrations.size ()))
            throw StoreError {"the database is of a newer version of the gateway"};
        while (static_cast<size_t> (db->version ()) < migrations.size ())
        {
            Transaction transaction {db};
            auto next {static_cast<size_t> (db->version ())};
            if (next >= migrations.size ())
                break;
            db->execute (migrations[next]);
            /* The organisations that were there before they had short
             * names get them now. */
            if (migrations[next] == schema_7)
                name_organisations ();
            db->set_version (static_cast<int> (next) + 1);
            transaction.commit ();
        }
    }

    /* A short name that no organisation has: the one asked for, or that
     * with a number after it. */
    std::string free_slug (const std::string& wanted) const
    {
        for (int number = 1;; ++number)
        {
            auto slug {number == 1 ? wanted
                                   : wanted.substr (0, 36) + "-" + std::to_string (number)};
            Statement taken {db, "SELECT 1 FROM organisations WHERE slug = ?1"};
            taken.text (slug);
            if (!taken.step ())
                return slug;
        }
    }

    void name_organisations ()
    {
        std::vector<std::pair<std::string, std::string>> unnamed;
        {
            Statement statement {db, "SELECT id, name FROM organisations"
                                     " WHERE slug = '' ORDER BY created_at, id"};
            while (statement.step ())
                unnamed.emplace_back (statement.column_text (0),
                                      statement.column_text (1));
        }
        for (const auto& [id, name] : unnamed)
            Statement {db, "UPDATE organisations SET slug = ?1 WHERE id = ?2"}
                .text (free_slug (organisation_slug_of (name))).text (id).run ();
    }

    /* The organisation of a server that has one and no more; empty where
     * there are several. */
    std::string only_organisation () const
    {
        Statement statement {db, "SELECT id FROM organisations ORDER BY created_at, id "
                                 "LIMIT 2"};
        if (!statement.step ())
            return {};
        auto id {statement.column_text (0)};
        return statement.step () ? std::string {} : id;
    }

    /* The organisation that looks after the user's account, in whose log
     * what is about the account is written; empty (the server's log) for
     * nobody. */
    std::string home_of (const std::string& username) const
    {
        if (username.empty ())
            return {};
        Statement statement {db,
                             "SELECT home_organisation FROM users WHERE username = ?1"};
        statement.text (username);
        return statement.step () ? statement.column_text (0) : std::string {};
    }

    /* The user if the organisation has them on its list: as a member, or
     * as one who is asked in. Nobody else is anybody to an organisation. */
    std::optional<User> listed (const std::string& organisation,
                                const std::string& username) const
    {
        auto found {user (organisation, username)};
        if (!found || (!found->member && !found->pending))
            return std::nullopt;
        return found;
    }

    /* A company wherever it is, with whether its organisation lets anybody
     * in. */
    std::optional<CompanyRecord> company_anywhere (const std::string& id,
                                                   bool* suspended = nullptr) const
    {
        Statement statement {
            db, "SELECT c.id, c.slug, c.name, c.organisation_number, c.language,"
                "       c.timezone, c.storage_kind, c.storage_name, c.state,"
                "       c.clean_stop, COALESCE (c.last_load_ms, 0), c.created_at,"
                "       c.created_by, COALESCE (c.removed_at, 0), c.removed_by,"
                "       c.organisation_id, c.storage_role, o.state"
                "  FROM companies c JOIN organisations o ON o.id = c.organisation_id"
                " WHERE c.id = ?1 AND c.removed_at IS NULL"};
        statement.text (id);
        if (!statement.step ())
            return std::nullopt;
        if (suspended)
            *suspended = statement.column_text (17) != "active";
        return read_company (statement);
    }

    std::string meta (const std::string& key) const
    {
        Statement statement {db, "SELECT value FROM meta WHERE key = ?1"};
        statement.text (key);
        return statement.step () ? statement.column_text (0) : std::string {};
    }

    void set_meta (const std::string& key, const std::string& value)
    {
        Statement {db, "INSERT INTO meta (key, value) VALUES (?1, ?2) "
                       "ON CONFLICT (key) DO UPDATE SET value = excluded.value"}
            .text (key).text (value).run ();
    }

    std::optional<User> user (const std::string& organisation,
                              const std::string& username) const
    {
        Statement statement {
            db, (std::string {select_user} + " WHERE u.username = ?2").c_str ()};
        statement.text (organisation).text (username);
        if (!statement.step ())
            return std::nullopt;
        return read_user (statement);
    }

    /* Administrators of the organisation that can log in. */
    int64_t active_administrators (const std::string& organisation) const
    {
        Statement statement {
            db, "SELECT COUNT (*) FROM organisation_members m"
                "  JOIN users u ON u.username = m.username"
                " WHERE m.organisation_id = ?1 AND m.administrator = 1"
                "   AND m.pending = 0 AND u.state <> 'disabled'"};
        statement.text (organisation);
        return statement.step () ? statement.column_integer (0) : 0;
    }

    void audit (const std::string& organisation, const Actor& actor,
                const std::string& action, const std::string& target_type,
                const std::string& target, const std::string& company,
                const std::string& detail)
    {
        Statement {db, "INSERT INTO audit_log (at, organisation_id, actor, action,"
                       " target_type, target, company_id, detail, request_id, ip,"
                       " login) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11)"}
            .integer (now ()).text (organisation).text (actor.name).text (action)
            .text (target_type).text (target).text_or_null (company).text (detail)
            .text (actor.request_id).text (actor.ip).text (actor.login).run ();
    }

    /* Whatever let the user in before does so no longer: their sessions
     * and the links they had to choose a password with. */
    void end_access (const std::string& username)
    {
        Statement {db, "DELETE FROM sessions WHERE username = ?1"}
            .text (username).run ();
        Statement {db, "DELETE FROM password_links WHERE username = ?1 "
                       "AND used_at IS NULL"}
            .text (username).run ();
    }

    std::optional<SessionHolder> holder_of (const std::string& organisation,
                                            const std::string& token, bool device);
    Result<NewSession> begin_session (const std::string& organisation,
                                      const std::string& username,
                                      const std::string& user_agent,
                                      const Actor& actor, bool logged_in,
                                      const std::string& via,
                                      const std::string& service);
};

Store::Store () : m_impl {std::make_unique<Impl> ()} {}
Store::~Store () = default;

namespace
{

Clock
system_clock_or (Clock clock)
{
    if (clock)
        return clock;
    return []
    {
        return static_cast<int64_t> (
            std::chrono::duration_cast<std::chrono::seconds> (
                std::chrono::system_clock::now ().time_since_epoch ())
                .count ());
    };
}

} // namespace

Result<std::unique_ptr<Store>>
Store::create (const std::string& path, const std::string& organisation,
               Clock clock, const std::string& slug)
{
    if (organisation.empty () || organisation.size () > 200)
        return std::unexpected (refused ("organisation.name-invalid",
                                         "The organisation needs a name.", "name"));
    if (!slug.empty () && !valid_organisation_slug (slug))
        return std::unexpected (refused (
            "organisation.slug-invalid",
            "A short name is 2 to 40 of a-z, 0-9 and '-', and begins and ends with a "
            "letter or a digit.",
            "slug"));
    struct stat status {};
    if (!is_postgres (path) && ::lstat (path.c_str (), &status) == 0)
        return std::unexpected (
            refused ("store.exists", "There is something at " + path + " already."));
    std::unique_ptr<Store> store {new Store};
    store->m_impl->clock = system_clock_or (std::move (clock));
    try
    {
        store->m_impl->connect (path, true);
        /* A database on a server is there before it has anything in it:
         * it is taken when it has an organisation. */
        if (store->m_impl->db->version () != 0)
        {
            Statement any {store->m_impl->db, "SELECT 1 FROM organisations LIMIT 1"};
            if (any.step ())
                return std::unexpected (refused (
                    "store.exists",
                    "There is a control database in " + shown (path) + " already."));
        }
        store->m_impl->migrate ();
        Transaction transaction {store->m_impl->db};
        store->m_organisation = random_hex (16);
        Statement {store->m_impl->db,
                   "INSERT INTO organisations (id, name, created_at, slug) "
                   "VALUES (?1, ?2, ?3, ?4)"}
            .text (store->m_organisation).text (organisation)
            .integer (store->m_impl->now ())
            .text (slug.empty () ? organisation_slug_of (organisation) : slug).run ();
        store->m_impl->set_meta ("secret.csrf", random_hex (32));
        transaction.commit ();
    }
    catch (const StoreError& error)
    {
        return std::unexpected (refused ("store.failed", error.what ()));
    }
    return store;
}

Result<std::unique_ptr<Store>>
Store::open (const std::string& path, Clock clock)
{
    struct stat status {};
    if (!is_postgres (path) && ::stat (path.c_str (), &status) != 0)
        return std::unexpected (
            refused ("store.missing", "There is no database at " + path + "."));
    std::unique_ptr<Store> store {new Store};
    store->m_impl->clock = system_clock_or (std::move (clock));
    try
    {
        store->m_impl->connect (path, false);
        if (store->m_impl->db->version () == 0)
            return std::unexpected (refused (
                "store.missing", "There is no control database in " + shown (path) + "."));
        store->m_impl->migrate ();
        /* With one organisation it is the one that is asked in; with more,
         * whoever asks says which. */
        Statement statement {store->m_impl->db,
                             "SELECT id FROM organisations ORDER BY created_at, id "
                             "LIMIT 2"};
        if (!statement.step ())
            return std::unexpected (refused (
                "store.failed", "The database at " + shown (path) + " has no organisation."));
        store->m_organisation = statement.column_text (0);
        if (statement.step ())
            store->m_organisation.clear ();
    }
    catch (const StoreError& error)
    {
        return std::unexpected (refused ("store.failed", error.what ()));
    }
    return store;
}

namespace
{

/* The tables of the schema in the order they were made, which is an order
 * in which each can be filled after what it refers to; and those of them
 * that number their rows themselves. Read out of the schema, so that a
 * table that is added is copied without anybody remembering it here. */
void
tables_of_the_schema (std::vector<std::string>& tables, std::vector<std::string>& numbered)
{
    const std::string create {"CREATE TABLE "};
    for (std::string schema : migrations)
    {
        for (auto at {schema.find (create)}; at != std::string::npos;
             at = schema.find (create, at + 1))
        {
            auto from {at + create.size ()};
            auto end {schema.find_first_of (" (\n", from)};
            if (end == std::string::npos)
                continue;
            auto name {schema.substr (from, end - from)};
            tables.push_back (name);
            auto close {schema.find (";", end)};
            if (schema.substr (end, close == std::string::npos ? close : close - end)
                    .find ("AUTOINCREMENT") != std::string::npos)
                numbered.push_back (name);
        }
    }
}

} // namespace

Result<int64_t>
Store::copy (const std::string& from, const std::string& to)
{
    struct stat status {};
    if (!is_postgres (from) && ::stat (from.c_str (), &status) != 0)
        return std::unexpected (
            refused ("store.missing", "There is no database at " + from + "."));
    if (!is_postgres (to) && ::lstat (to.c_str (), &status) == 0)
        return std::unexpected (
            refused ("store.exists", "There is something at " + to + " already."));
    bool made {false};
    try
    {
        Impl source;
        source.connect (from, false);
        if (source.db->version () == 0)
            return std::unexpected (refused (
                "store.missing", "There is no control database in " + shown (from) + "."));
        source.migrate ();
        Impl target;
        target.connect (to, true);
        made = !is_postgres (to);
        target.migrate ();
        {
            /* Tables without rows are what an attempt that failed leaves
             * on a server; an organisation is a control database in use. */
            Statement any {target.db, "SELECT 1 FROM organisations LIMIT 1"};
            if (any.step ())
                return std::unexpected (refused (
                    "store.exists",
                    "There is a control database in " + shown (to) +
                        " already. Nothing is copied over one."));
        }
        std::vector<std::string> tables, numbered;
        tables_of_the_schema (tables, numbered);
        /* Nothing is written to the source while it is read, and the
         * target gets everything or nothing. */
        Transaction reading {source.db};
        Transaction writing {target.db};
        auto rows {copy_tables (*source.db, *target.db, tables, numbered)};
        writing.commit ();
        return rows;
    }
    catch (const StoreError& error)
    {
        /* A file that was made for this is not left half filled. */
        if (made)
            for (const char* suffix : {"", "-wal", "-shm", "-journal"})
                ::unlink ((to + suffix).c_str ());
        return std::unexpected (refused ("store.failed", error.what ()));
    }
}

std::string
Store::organisation_name () const
{
    Statement statement {m_impl->db, "SELECT name FROM organisations WHERE id = ?1"};
    statement.text (m_organisation);
    return statement.step () ? statement.column_text (0) : std::string {};
}

std::string
Store::secret (const std::string& name) const
{
    return m_impl->meta ("secret." + name);
}

int64_t
Store::now () const
{
    return m_impl->now ();
}

/* --- Organisations ------------------------------------------------------ */

namespace
{

const char* select_organisation {
    "SELECT o.id, o.slug, o.name, o.state, o.created_at, o.two_factor_required,"
    "       (SELECT COUNT (*) FROM companies c"
    "         WHERE c.organisation_id = o.id AND c.removed_at IS NULL),"
    "       (SELECT COUNT (*) FROM organisation_members m"
    "         WHERE m.organisation_id = o.id AND m.pending = 0),"
    "       o.quota_companies, o.quota_users, o.quota_storage, o.quota_mail"
    "  FROM organisations o"};

std::optional<int64_t>
quota_of (const Statement& row, int column)
{
    if (row.column_is_null (column))
        return std::nullopt;
    return row.column_integer (column);
}

Organisation
read_organisation (const Statement& row)
{
    Organisation organisation;
    organisation.id = row.column_text (0);
    organisation.slug = row.column_text (1);
    organisation.name = row.column_text (2);
    organisation.state = row.column_text (3);
    organisation.created_at = row.column_integer (4);
    organisation.two_factor_required = row.column_integer (5) != 0;
    organisation.companies = row.column_integer (6);
    organisation.users = row.column_integer (7);
    organisation.quotas = {quota_of (row, 8), quota_of (row, 9), quota_of (row, 10),
                           quota_of (row, 11)};
    return organisation;
}

Failure
bad_slug ()
{
    return refused ("organisation.slug-invalid",
                    "A short name is 2 to 40 of a-z, 0-9 and '-', and begins and ends "
                    "with a letter or a digit.",
                    "slug");
}

bool
good_organisation_name (const std::string& name)
{
    return !name.empty () && name.size () <= 200 && mail::valid_utf8 (name) &&
        std::none_of (name.begin (), name.end (),
                      [] (unsigned char c) { return c < ' ' || c == 127; });
}

} // namespace

std::vector<Organisation>
Store::organisations () const
{
    std::vector<Organisation> all;
    Statement statement {
        m_impl->db, (std::string {select_organisation} + " ORDER BY o.name, o.id").c_str ()};
    while (statement.step ())
        all.push_back (read_organisation (statement));
    return all;
}

std::optional<Organisation>
Store::organisation_by (const std::string& id_or_slug, bool short_name_only) const
{
    if (id_or_slug.empty ())
        return std::nullopt;
    Statement statement {
        m_impl->db,
        (std::string {select_organisation} +
         (short_name_only ? " WHERE o.slug = ?1" : " WHERE o.id = ?1 OR o.slug = ?1"))
            .c_str ()};
    statement.text (id_or_slug);
    if (!statement.step ())
        return std::nullopt;
    return read_organisation (statement);
}

std::optional<Organisation>
Store::this_organisation () const
{
    Statement statement {
        m_impl->db, (std::string {select_organisation} + " WHERE o.id = ?1").c_str ()};
    statement.text (m_organisation);
    if (m_organisation.empty () || !statement.step ())
        return std::nullopt;
    return read_organisation (statement);
}

namespace
{

/* A quota is a number that is not negative, and not more than can be
 * counted with. */
bool
good_quota (const std::optional<int64_t>& quota)
{
    return !quota || (*quota >= 0 && *quota <= (int64_t {1} << 50));
}

Failure
bad_quota (const char* field)
{
    return refused ("quota.invalid", "A quota is a whole number that is not negative.",
                    field);
}

json::value
quota_json (const std::optional<int64_t>& quota)
{
    return quota ? json::value (*quota) : json::value (nullptr);
}

} // namespace

Result<Organisation>
Store::add_organisation (const std::string& name, const std::string& slug,
                         const Actor& actor, const Quotas& quotas)
{
    if (!good_quota (quotas.companies))
        return std::unexpected (bad_quota ("companies"));
    if (!good_quota (quotas.users))
        return std::unexpected (bad_quota ("users"));
    if (!good_quota (quotas.storage))
        return std::unexpected (bad_quota ("storage"));
    if (!good_quota (quotas.mail))
        return std::unexpected (bad_quota ("mail"));
    if (!good_organisation_name (name))
        return std::unexpected (refused ("organisation.name-invalid",
                                         "The organisation needs a name, of at most 200 "
                                         "characters.",
                                         "name"));
    if (!slug.empty () && !valid_organisation_slug (slug))
        return std::unexpected (bad_slug ());
    Transaction transaction {m_impl->db};
    if (!slug.empty () && organisation_by (slug))
        return std::unexpected (refused (
            "organisation.slug-taken",
            "Another organisation has that short name.", "slug"));
    auto id {random_hex (16)};
    auto short_name {slug.empty () ? m_impl->free_slug (organisation_slug_of (name))
                                   : slug};
    {
        Statement made {m_impl->db,
                        "INSERT INTO organisations (id, name, created_at, slug,"
                        " quota_companies, quota_users, quota_storage, quota_mail)"
                        " VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8)"};
        made.text (id).text (name).integer (m_impl->now ()).text (short_name);
        for (const auto& quota :
             {quotas.companies, quotas.users, quotas.storage, quotas.mail})
            quota ? made.integer (*quota) : made.null ();
        made.run ();
    }
    auto detail {json::serialize (json::object {{"name", name}, {"slug", short_name}})};
    m_impl->audit ("", actor, "organisation.created", "organisation", id, "", detail);
    m_impl->audit (id, actor, "organisation.created", "organisation", id, "", detail);
    transaction.commit ();
    return *organisation_by (id);
}

Result<Organisation>
Store::change_organisation (const std::string& id, const OrganisationChange& change,
                            const Actor& actor)
{
    if (change.name && !good_organisation_name (*change.name))
        return std::unexpected (refused ("organisation.name-invalid",
                                         "The organisation needs a name, of at most 200 "
                                         "characters.",
                                         "name"));
    if (change.slug && !valid_organisation_slug (*change.slug))
        return std::unexpected (bad_slug ());
    if (change.companies && !good_quota (*change.companies))
        return std::unexpected (bad_quota ("companies"));
    if (change.users && !good_quota (*change.users))
        return std::unexpected (bad_quota ("users"));
    if (change.storage && !good_quota (*change.storage))
        return std::unexpected (bad_quota ("storage"));
    if (change.mail && !good_quota (*change.mail))
        return std::unexpected (bad_quota ("mail"));
    Transaction transaction {m_impl->db};
    std::optional<Organisation> before;
    {
        Statement statement {
            m_impl->db, (std::string {select_organisation} + " WHERE o.id = ?1").c_str ()};
        statement.text (id);
        if (id.empty () || !statement.step ())
            return std::unexpected (refused ("organisation.not-found",
                                             "There is no such organisation."));
        before = read_organisation (statement);
    }
    json::object detail;
    if (change.slug && *change.slug != before->slug)
    {
        if (organisation_by (*change.slug))
            return std::unexpected (refused (
                "organisation.slug-taken",
                "Another organisation has that short name.", "slug"));
        Statement {m_impl->db, "UPDATE organisations SET slug = ?1 WHERE id = ?2"}
            .text (*change.slug).text (id).run ();
        detail["slug"] = *change.slug;
    }
    if (change.name && *change.name != before->name)
    {
        Statement {m_impl->db, "UPDATE organisations SET name = ?1 WHERE id = ?2"}
            .text (*change.name).text (id).run ();
        detail["name"] = *change.name;
    }
    if (change.suspended && *change.suspended != (before->state == "suspended"))
    {
        Statement {m_impl->db, "UPDATE organisations SET state = ?1 WHERE id = ?2"}
            .text (*change.suspended ? "suspended" : "active").text (id).run ();
        detail["suspended"] = *change.suspended;
    }
    /* A quota that is lowered below what there is takes nothing away: it
     * stops what would add to it. */
    auto quota {[&] (const std::optional<std::optional<int64_t>>& wanted,
                     const std::optional<int64_t>& had, const char* column,
                     const char* name)
                {
                    if (!wanted || *wanted == had)
                        return;
                    Statement set {m_impl->db,
                                   (std::string {"UPDATE organisations SET "} + column +
                                    " = ?1 WHERE id = ?2").c_str ()};
                    *wanted ? set.integer (**wanted) : set.null ();
                    set.text (id).run ();
                    detail[name] = quota_json (*wanted);
                }};
    quota (change.companies, before->quotas.companies, "quota_companies",
           "quota_companies");
    quota (change.users, before->quotas.users, "quota_users", "quota_users");
    quota (change.storage, before->quotas.storage, "quota_storage", "quota_storage");
    quota (change.mail, before->quotas.mail, "quota_mail", "quota_mail");
    if (!detail.empty ())
    {
        /* Which one it was, for whoever reads the log of the server: the
         * name that it has from here on. */
        detail["organisation"] = change.name.value_or (before->name);
        auto text {json::serialize (detail)};
        m_impl->audit ("", actor, "organisation.changed", "organisation", id, "", text);
        m_impl->audit (id, actor, "organisation.changed", "organisation", id, "", text);
    }
    transaction.commit ();
    return *organisation_by (id);
}

Usage
Store::usage_of (const std::string& organisation) const
{
    Usage usage;
    Statement statement {
        m_impl->db,
        "SELECT (SELECT COUNT (*) FROM companies c"
        "         WHERE c.organisation_id = ?1 AND c.removed_at IS NULL),"
        "       (SELECT COUNT (*) FROM organisation_members m"
        "         WHERE m.organisation_id = ?1),"
        "       (SELECT COALESCE (SUM (c.stored_bytes), 0) FROM companies c"
        "         WHERE c.organisation_id = ?1 AND c.removed_at IS NULL),"
        "       (SELECT COALESCE (MIN (c.stored_at), 0) FROM companies c"
        "         WHERE c.organisation_id = ?1 AND c.removed_at IS NULL),"
        "       (SELECT COUNT (*) FROM mail_log l"
        "         WHERE l.organisation_id = ?1 AND l.at >= ?2)"};
    statement.text (organisation).integer (m_impl->now () - 3600);
    if (organisation.empty () || !statement.step ())
        return usage;
    usage.companies = statement.column_integer (0);
    usage.users = statement.column_integer (1);
    usage.stored = statement.column_integer (2);
    usage.measured_at = statement.column_integer (3);
    usage.mail = statement.column_integer (4);
    return usage;
}

Usage
Store::usage () const
{
    return usage_of (m_organisation);
}

std::optional<Failure>
Store::full (const std::string& what) const
{
    auto organisation {this_organisation ()};
    if (!organisation)
        return std::nullopt;
    const auto& quotas {organisation->quotas};
    auto used {usage ()};
    if (what == "companies" && quotas.companies && used.companies >= *quotas.companies)
        return refused ("quota.companies",
                        "The organisation has as many companies as it may have.");
    if (what == "users" && quotas.users && used.users >= *quotas.users)
        return refused ("quota.users",
                        "The organisation has as many users as it may have.");
    if (what == "storage" && quotas.storage && used.stored >= *quotas.storage)
        return refused ("quota.storage",
                        "The organisation stores as much as it may. Nothing more is "
                        "taken in as a file, and no company is added.");
    return std::nullopt;
}

bool
Store::mail_spent (int64_t on_way) const
{
    auto organisation {this_organisation ()};
    return organisation && organisation->quotas.mail &&
        usage ().mail + on_way >= *organisation->quotas.mail;
}

Result<Organisation>
Store::rename_organisation (const std::string& name, const Actor& actor)
{
    if (!good_organisation_name (name))
        return std::unexpected (refused ("organisation.name-invalid",
                                         "The organisation needs a name, of at most 200 "
                                         "characters.",
                                         "name"));
    Transaction transaction {m_impl->db};
    auto before {this_organisation ()};
    if (!before)
        return std::unexpected (refused ("organisation.not-found",
                                         "There is no such organisation."));
    if (name != before->name)
    {
        Statement {m_impl->db, "UPDATE organisations SET name = ?1 WHERE id = ?2"}
            .text (name).text (m_organisation).run ();
        m_impl->audit (m_organisation, actor, "organisation.changed", "organisation",
                       m_organisation, "",
                       json::serialize (json::object {{"name", name}}));
    }
    transaction.commit ();
    return *this_organisation ();
}

std::vector<Belonging>
Store::organisations_of (const std::string& username) const
{
    std::vector<Belonging> all;
    Statement statement {
        m_impl->db,
        (std::string {select_organisation} +
         "  JOIN organisation_members b ON b.organisation_id = o.id"
         "  JOIN users u ON u.username = b.username"
         " WHERE b.username = ?1"
         " ORDER BY u.home_organisation = o.id DESC, o.name, o.id").c_str ()};
    statement.text (username);
    while (statement.step ())
        all.push_back ({read_organisation (statement), false, false, false, ""});
    for (auto& belonging : all)
    {
        Statement more {m_impl->db,
                        "SELECT b.administrator, b.pending, b.created_by,"
                        "       u.home_organisation = b.organisation_id"
                        "  FROM organisation_members b"
                        "  JOIN users u ON u.username = b.username"
                        " WHERE b.organisation_id = ?1 AND b.username = ?2"};
        more.text (belonging.organisation.id).text (username);
        if (!more.step ())
            continue;
        belonging.pending = more.column_integer (1) != 0;
        belonging.administrator = more.column_integer (0) != 0 && !belonging.pending;
        belonging.home = more.column_integer (3) != 0;
        if (!belonging.home)
            belonging.asked_by = more.column_text (2);
    }
    return all;
}

std::string
Store::default_organisation (const std::string& username) const
{
    for (const auto& belonging : organisations_of (username))
        if (!belonging.pending)
            return belonging.organisation.id;
    return {};
}

std::string
Store::organisation_of_company (const std::string& company) const
{
    auto found {m_impl->company_anywhere (company)};
    return found ? found->organisation : std::string {};
}

std::vector<Store::Hosted>
Store::all_companies () const
{
    std::vector<Hosted> all;
    Statement statement {
        m_impl->db,
        "SELECT c.id, c.slug, c.name, c.organisation_number, c.language, c.timezone,"
        "       c.storage_kind, c.storage_name, c.state, c.clean_stop,"
        "       COALESCE (c.last_load_ms, 0), c.created_at, c.created_by,"
        "       COALESCE (c.removed_at, 0), c.removed_by, c.organisation_id,"
        "       c.storage_role, o.state"
        "  FROM companies c JOIN organisations o ON o.id = c.organisation_id"
        " WHERE c.removed_at IS NULL ORDER BY c.name, c.id"};
    while (statement.step ())
        all.push_back ({read_company (statement), statement.column_text (17) != "active"});
    return all;
}

Result<User>
Store::invite_guest (const std::string& username, bool administrator,
                     const Actor& actor)
{
    Transaction transaction {m_impl->db};
    if (m_organisation.empty ())
        return std::unexpected (refused ("organisation.not-found",
                                         "There is no such organisation."));
    auto found {m_impl->user (m_organisation, username)};
    if (!valid_username (username) || !found)
        return std::unexpected (
            refused ("user.not-found", "There is no such user.", "username"));
    if (found->member || found->pending)
        return std::unexpected (refused (
            "user.exists",
            "The user is a member here already, or has been asked.", "username"));
    if (auto no_more {full ("users")})
        return std::unexpected (*no_more);
    Statement {m_impl->db, "INSERT INTO organisation_members (organisation_id, "
                           "username, administrator, pending, created_at, created_by) "
                           "VALUES (?1, ?2, ?3, 1, ?4, ?5)"}
        .text (m_organisation).text (username).integer (administrator ? 1 : 0)
        .integer (m_impl->now ()).text (actor.name).run ();
    m_impl->audit (m_organisation, actor, "guest.asked", "user", username, "",
                   json::serialize (json::object {{"administrator", administrator}}));
    transaction.commit ();
    return unanswered (*m_impl->user (m_organisation, username));
}

Result<void>
Store::answer_invitation (const std::string& username,
                          const std::string& organisation, bool yes,
                          const Actor& actor)
{
    Transaction transaction {m_impl->db};
    auto found {m_impl->user (organisation, username)};
    if (organisation.empty () || !found || !found->pending)
        return std::unexpected (refused (
            "organisation.not-found", "No such organisation has asked you in."));
    if (yes)
        Statement {m_impl->db, "UPDATE organisation_members SET pending = 0"
                               " WHERE organisation_id = ?1 AND username = ?2"}
            .text (organisation).text (username).run ();
    else
        Statement {m_impl->db, "DELETE FROM organisation_members"
                               " WHERE organisation_id = ?1 AND username = ?2"}
            .text (organisation).text (username).run ();
    m_impl->audit (organisation, actor, yes ? "guest.accepted" : "guest.declined",
                   "user", username, "", "{}");
    transaction.commit ();
    return {};
}

Result<std::vector<std::string>>
Store::end_membership (const std::string& username, const std::string& organisation,
                       const Actor& actor)
{
    Transaction transaction {m_impl->db};
    auto found {m_impl->listed (organisation, username)};
    if (organisation.empty () || !found)
        return std::unexpected (
            refused ("user.not-found", "There is no such user."));
    if (!found->guest)
        return std::unexpected (refused (
            "user.home",
            "The user belongs to this organisation and is never removed from it. "
            "One who is to be let in no more is disabled."));
    if (found->administrator && found->state != "disabled" &&
        m_impl->active_administrators (organisation) <= 1)
        return std::unexpected (refused (
            "user.last-administrator",
            "The last administrator cannot leave the organisation."));
    std::vector<std::string> companies;
    {
        Statement statement {m_impl->db,
                             "SELECT r.company_id FROM memberships r"
                             "  JOIN companies c ON c.id = r.company_id"
                             " WHERE r.username = ?1 AND c.organisation_id = ?2"};
        statement.text (username).text (organisation);
        while (statement.step ())
            companies.push_back (statement.column_text (0));
    }
    Statement {m_impl->db, "DELETE FROM memberships WHERE username = ?1"
                           " AND company_id IN (SELECT id FROM companies"
                           "                     WHERE organisation_id = ?2)"}
        .text (username).text (organisation).run ();
    Statement {m_impl->db, "UPDATE api_keys SET revoked_at = ?1"
                           " WHERE username = ?2 AND organisation_id = ?3"
                           "   AND revoked_at IS NULL"}
        .integer (m_impl->now ()).text (username).text (organisation).run ();
    Statement {m_impl->db, "DELETE FROM organisation_members"
                           " WHERE organisation_id = ?1 AND username = ?2"}
        .text (organisation).text (username).run ();
    m_impl->audit (organisation, actor,
                   found->pending ? "guest.withdrawn"
                                  : actor.name == username ? "guest.left" : "guest.removed",
                   "user", username, "", "{}");
    transaction.commit ();
    return companies;
}

Result<void>
Store::set_server_owner (const std::string& username, bool owner, const Actor& actor)
{
    Transaction transaction {m_impl->db};
    Statement found {m_impl->db, "SELECT server_owner FROM users WHERE username = ?1"};
    found.text (username);
    if (!found.step ())
        return std::unexpected (
            refused ("user.not-found", "There is no such user."));
    if ((found.column_integer (0) != 0) != owner)
    {
        Statement {m_impl->db, "UPDATE users SET server_owner = ?1 WHERE username = ?2"}
            .integer (owner ? 1 : 0).text (username).run ();
        m_impl->audit ("", actor, owner ? "owner.set" : "owner.unset", "user", username,
                       "", "{}");
    }
    transaction.commit ();
    return {};
}

bool
Store::two_factor_asked_of (const std::string& username) const
{
    Statement statement {m_impl->db,
                         "SELECT 1 FROM organisation_members m"
                         "  JOIN organisations o ON o.id = m.organisation_id"
                         " WHERE m.username = ?1 AND m.pending = 0"
                         "   AND o.two_factor_required = 1 LIMIT 1"};
    statement.text (username);
    return statement.step ();
}

/* --- Users ------------------------------------------------------------ */

Result<User>
Store::create_user (const std::string& username, const std::string& display_name,
                    bool administrator, const Actor& actor, const std::string& email)
{
    if (!valid_username (username))
        return std::unexpected (refused (
            "user.name-invalid",
            "A user name is 3 to 64 of a-z, 0-9, '.', '_', '@' and '-', and begins "
            "with a letter or a digit.",
            "username"));
    auto shown {display_name.empty () ? username : display_name};
    if (shown.size () > 200)
        return std::unexpected (
            refused ("user.name-invalid", "The name is too long.", "display_name"));
    if (!email.empty () && !mail::valid_address (email))
        return std::unexpected (refused (
            "user.email-invalid", "The e-mail address is not one: local@domain.", "email"));
    /* A user is made in an organisation, which is their home. */
    if (m_organisation.empty ())
        return std::unexpected (refused ("organisation.not-found",
                                         "There is no such organisation."));
    Transaction transaction {m_impl->db};
    if (m_impl->user (m_organisation, username))
        return std::unexpected (refused (
            "user.exists",
            "There is a user with that name already. A user name is never given "
            "to someone else.",
            "username"));
    if (auto no_more {full ("users")})
        return std::unexpected (*no_more);
    Statement {m_impl->db, "INSERT INTO users (username, display_name, state, "
                           "created_at, email, home_organisation) "
                           "VALUES (?1, ?2, 'invited', ?3, ?4, ?5)"}
        .text (username).text (shown).integer (m_impl->now ()).text (email)
        .text (m_organisation).run ();
    Statement {m_impl->db, "INSERT INTO organisation_members (organisation_id, "
                           "username, administrator, created_at, created_by) "
                           "VALUES (?1, ?2, ?3, ?4, ?5)"}
        .text (m_organisation).text (username).integer (administrator ? 1 : 0)
        .integer (m_impl->now ()).text (actor.name).run ();
    m_impl->audit (m_organisation, actor, "user.created", "user", username, "",
                   json::serialize (json::object {{"administrator", administrator}}));
    transaction.commit ();
    return *m_impl->user (m_organisation, username);
}

std::optional<User>
Store::user (const std::string& username) const
{
    auto found {m_impl->listed (m_organisation, username)};
    if (found && found->pending)
        return unanswered (*found);
    return found;
}

std::optional<User>
Store::account (const std::string& username) const
{
    return m_impl->user (m_organisation, username);
}

std::optional<User>
Store::at_home (const std::string& username) const
{
    return m_impl->user (default_organisation (username), username);
}

std::vector<User>
Store::users () const
{
    std::vector<User> all;
    Statement statement {
        m_impl->db, (std::string {select_user} +
                     " WHERE m.username IS NOT NULL ORDER BY u.username").c_str ()};
    statement.text (m_organisation);
    while (statement.step ())
    {
        auto user {read_user (statement)};
        all.push_back (user.pending ? unanswered (user) : std::move (user));
    }
    return all;
}

Result<User>
Store::update_user (const std::string& username, const UserChange& change,
                    const Actor& actor)
{
    if (change.display_name &&
        (change.display_name->empty () || change.display_name->size () > 200))
        return std::unexpected (refused ("user.name-invalid",
                                         "The name is empty or too long.",
                                         "display_name"));
    if (change.email && !change.email->empty () && !mail::valid_address (*change.email))
        return std::unexpected (refused (
            "user.email-invalid", "The e-mail address is not one: local@domain.", "email"));
    Transaction transaction {m_impl->db};
    auto before {m_impl->listed (m_organisation, username)};
    if (!before)
        return std::unexpected (
            refused ("user.not-found", "There is no such user."));
    /* The account is its home organisation's to look after. What another
     * organisation says of a guest is whether they are one of its
     * administrators. */
    if (before->guest && (change.display_name || change.email || change.disabled))
        return std::unexpected (refused (
            "user.guest",
            "The user is a guest here: their account is looked after by the "
            "organisation that they belong to.",
            change.disabled ? "disabled" : change.email ? "email" : "display_name"));
    if (change.display_name || change.email || change.disabled)
        if (auto kept {kept_from (*before, actor)})
            return std::unexpected (*kept);
    if (before->pending)
    {
        /* Asked in and not there yet: what they are asked in as can be
         * changed, and nothing counts until they have said yes. */
        if (change.administrator && *change.administrator != before->asked_as_administrator)
        {
            Statement {m_impl->db,
                       "UPDATE organisation_members SET administrator = ?1 "
                       "WHERE organisation_id = ?2 AND username = ?3"}
                .integer (*change.administrator ? 1 : 0).text (m_organisation)
                .text (username).run ();
            m_impl->audit (m_organisation, actor, "user.changed", "user", username, "",
                           json::serialize (json::object {
                               {"administrator", *change.administrator}}));
        }
        transaction.commit ();
        return unanswered (*m_impl->user (m_organisation, username));
    }

    bool was_disabled {before->state == "disabled"};
    bool disabled {change.disabled.value_or (was_disabled)};
    bool administrator {change.administrator.value_or (before->administrator)};
    /* Someone has to be able to put right what goes wrong: the last
     * administrator who can log in stays one, and stays able to. */
    bool counted_before {before->administrator && !was_disabled};
    bool counted_after {administrator && !disabled};
    if (counted_before && !counted_after &&
        m_impl->active_administrators (m_organisation) <= 1)
        return std::unexpected (refused (
            "user.last-administrator",
            "The last administrator cannot be disabled or made an ordinary user.",
            change.disabled ? "disabled" : "administrator"));

    json::object detail;
    if (change.display_name && *change.display_name != before->display_name)
    {
        Statement {m_impl->db, "UPDATE users SET display_name = ?1 WHERE username = ?2"}
            .text (*change.display_name).text (username).run ();
        detail["display_name"] = true;
    }
    if (change.email && *change.email != before->email)
    {
        Statement {m_impl->db, "UPDATE users SET email = ?1 WHERE username = ?2"}
            .text (*change.email).text (username).run ();
        detail["email"] = true;
    }
    if (disabled != was_disabled)
    {
        /* A user who is let in again has the password they had, if they
         * had one; one who is shut out is shut out everywhere at once. */
        Statement {m_impl->db,
                   "UPDATE users SET state = CASE WHEN ?1 = 1 THEN 'disabled' "
                   "WHEN password_hash IS NULL THEN 'invited' ELSE 'active' END, "
                   "auth_version = auth_version + 1 WHERE username = ?2"}
            .integer (disabled ? 1 : 0).text (username).run ();
        if (disabled)
            m_impl->end_access (username);
        detail["disabled"] = disabled;
    }
    if (administrator != before->administrator)
    {
        Statement {m_impl->db, "UPDATE organisation_members SET administrator = ?1 "
                               "WHERE organisation_id = ?2 AND username = ?3"}
            .integer (administrator ? 1 : 0).text (m_organisation).text (username)
            .run ();
        detail["administrator"] = administrator;
    }
    if (!detail.empty ())
        m_impl->audit (m_organisation, actor, "user.changed", "user", username, "",
                       json::serialize (detail));
    transaction.commit ();
    return *m_impl->user (m_organisation, username);
}

std::optional<std::string>
Store::password_hash (const std::string& username) const
{
    Statement statement {m_impl->db,
                         "SELECT password_hash FROM users WHERE username = ?1 "
                         "AND state = 'active' AND password_hash IS NOT NULL"};
    statement.text (username);
    if (!statement.step ())
        return std::nullopt;
    return statement.column_text (0);
}

Result<void>
Store::set_password (const std::string& username, const std::string& hash,
                     const Actor& actor)
{
    Transaction transaction {m_impl->db};
    auto found {m_impl->user (m_organisation, username)};
    if (!found || found->state != "active")
        return std::unexpected (
            refused ("user.not-found", "There is no such user."));
    Statement {m_impl->db, "UPDATE users SET password_hash = ?1, "
                           "auth_version = auth_version + 1 WHERE username = ?2"}
        .text (hash).text (username).run ();
    m_impl->end_access (username);
    m_impl->audit (m_impl->home_of (username), actor, "password.changed", "user",
                   username, "", "{}");
    transaction.commit ();
    return {};
}

void
Store::rehash_password (const std::string& username, const std::string& hash)
{
    Statement {m_impl->db, "UPDATE users SET password_hash = ?1 WHERE username = ?2 "
                           "AND state = 'active'"}
        .text (hash).text (username).run ();
}

void
Store::record_login (const std::string& username)
{
    Statement {m_impl->db, "UPDATE users SET last_login_at = ?1 WHERE username = ?2"}
        .integer (m_impl->now ()).text (username).run ();
}

/* --- Links to choose a password with ----------------------------------- */

Result<PasswordLink>
Store::create_password_link (const std::string& username, const Actor& actor)
{
    Transaction transaction {m_impl->db};
    auto found {m_impl->listed (m_organisation, username)};
    if (!found || found->pending)
        return std::unexpected (
            refused ("user.not-found", "There is no such user."));
    /* Whoever holds the link chooses the password: it is for the
     * organisation that looks after the account to give, and no other. */
    if (found->guest)
        return std::unexpected (refused (
            "user.guest",
            "The user is a guest here: their account is looked after by the "
            "organisation that they belong to."));
    if (auto kept {kept_from (*found, actor)})
        return std::unexpected (*kept);
    if (found->state == "disabled")
        return std::unexpected (refused (
            "user.disabled", "The user is disabled and cannot choose a password."));
    PasswordLink link {random_hex (32), m_impl->now () + link_lifetime};
    /* One link at a time: a new one is asked for because the old one is
     * lost, or has got to where it should not be. */
    Statement {m_impl->db, "DELETE FROM password_links WHERE username = ?1 "
                           "AND used_at IS NULL"}
        .text (username).run ();
    Statement {m_impl->db, "INSERT INTO password_links (token_hash, username, "
                           "created_at, expires_at, created_by) "
                           "VALUES (?1, ?2, ?3, ?4, ?5)"}
        .text (token_hash (link.token)).text (username).integer (m_impl->now ())
        .integer (link.expires_at).text (actor.name).run ();
    m_impl->audit (m_organisation, actor, "link.created", "user", username, "",
                   json::serialize (json::object {{"expires_at", link.expires_at}}));
    transaction.commit ();
    return link;
}

std::optional<std::string>
Store::password_link_user (const std::string& token) const
{
    Statement statement {
        m_impl->db, "SELECT l.username FROM password_links l"
                    "  JOIN users u ON u.username = l.username"
                    " WHERE l.token_hash = ?1 AND l.used_at IS NULL"
                    "   AND l.expires_at > ?2 AND u.state <> 'disabled'"};
    statement.text (token_hash (token)).integer (m_impl->now ());
    if (!statement.step ())
        return std::nullopt;
    return statement.column_text (0);
}

Result<std::string>
Store::use_password_link (const std::string& token, const std::string& hash,
                          const Actor& actor)
{
    Transaction transaction {m_impl->db};
    auto username {password_link_user (token)};
    if (!username)
        return std::unexpected (refused (
            "link.invalid", "The link is not one that can be used (any more)."));
    Statement {m_impl->db, "UPDATE users SET password_hash = ?1, state = 'active', "
                           "auth_version = auth_version + 1 WHERE username = ?2"}
        .text (hash).text (*username).run ();
    Statement {m_impl->db,
               "UPDATE password_links SET used_at = ?1 WHERE token_hash = ?2"}
        .integer (m_impl->now ()).text (token_hash (token)).run ();
    m_impl->end_access (*username);
    Actor by {actor};
    by.name = *username;
    m_impl->audit (m_impl->home_of (*username), by, "password.chosen", "user",
                   *username, "", "{}");
    transaction.commit ();
    return *username;
}

/* --- Companies -------------------------------------------------------- */

Result<CompanyRecord>
Store::add_company (const CompanyRecord& company, const std::string& key,
                    const std::string& administrator, const Actor& actor)
{
    /* A company is an organisation's. */
    if (m_organisation.empty ())
        return std::unexpected (refused ("organisation.not-found",
                                         "There is no such organisation."));
    Transaction transaction {m_impl->db};
    if (this->company (company.id))
        return std::unexpected (refused (
            "company.exists", "The company is in the register already."));
    {
        /* Nor is it another organisation's, there now or removed: the row
         * would be left as it is, and what follows would be said of a
         * company that is not this organisation's. */
        Statement elsewhere {m_impl->db, "SELECT 1 FROM companies"
                                         " WHERE id = ?1 AND organisation_id <> ?2"};
        elsewhere.text (company.id).text (m_organisation);
        if (elsewhere.step ())
            return std::unexpected (refused (
                "company.exists", "The company is in the register already."));
    }
    if (auto member {m_impl->listed (m_organisation, administrator)};
        !administrator.empty () && (!member || member->pending))
        return std::unexpected (
            refused ("user.not-found", "There is no such user.", "administrator"));
    for (const char* what : {"companies", "storage"})
        if (auto no_more {full (what)})
            return std::unexpected (*no_more);
    /* The books of a company that was removed can be taken in again: they
     * are the same books, with the same id, so it is the same company. */
    Statement {m_impl->db,
               "INSERT INTO companies (id, organisation_id, slug, name,"
               " organisation_number, language, timezone, storage_kind, storage_name,"
               " state, clean_stop, create_key, created_at, created_by, storage_role)"
               " VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, 'active', 1, ?10, ?11,"
               " ?12, ?13)"
               " ON CONFLICT (id) DO UPDATE SET slug = excluded.slug,"
               " name = excluded.name,"
               " organisation_number = excluded.organisation_number,"
               " language = excluded.language, timezone = excluded.timezone,"
               " storage_kind = excluded.storage_kind,"
               " storage_name = excluded.storage_name,"
               " storage_role = excluded.storage_role, state = 'active',"
               " clean_stop = 1, last_load_ms = NULL, create_key = excluded.create_key,"
               " created_at = excluded.created_at, created_by = excluded.created_by,"
               " removed_at = NULL, removed_by = ''"
               " WHERE companies.removed_at IS NOT NULL"
               "   AND companies.organisation_id = excluded.organisation_id"}
        .text (company.id).text (m_organisation).text (company.slug)
        .text (company.name).text (company.organisation_number)
        .text (company.language).text (company.timezone).text (company.storage_kind)
        .text (company.storage_name).text_or_null (key).integer (m_impl->now ())
        .text (actor.name).text (company.storage_role).run ();
    m_impl->audit (m_organisation, actor, "company.created", "company", company.id,
                   company.id,
                   json::serialize (json::object {{"name", company.name},
                                                  {"storage", company.storage_kind}}));
    if (!administrator.empty ())
    {
        Statement {m_impl->db, "INSERT INTO memberships (username, company_id, role,"
                               " created_at, created_by) VALUES (?1, ?2,"
                               " 'administrator', ?3, ?4)"}
            .text (administrator).text (company.id).integer (m_impl->now ())
            .text (actor.name).run ();
        m_impl->audit (m_organisation, actor, "member.set", "user", administrator,
                       company.id,
                       json::serialize (json::object {{"role", "administrator"}}));
    }
    transaction.commit ();
    return *this->company (company.id);
}

Result<CompanyRecord>
Store::remove_company (const std::string& id, const Actor& actor)
{
    Transaction transaction {m_impl->db};
    auto company {this->company (id)};
    if (!company)
        return std::unexpected (
            refused ("company.not-found", "There is no such company."));
    /* Who had which role is kept in the log, for whoever takes the company
     * in again. */
    json::object roles;
    for (const auto& member : members (id))
        roles[member.username] = member.role;
    company->removed_at = m_impl->now ();
    company->removed_by = actor.name;
    Statement {m_impl->db,
               "UPDATE companies SET removed_at = ?1, removed_by = ?2,"
               " create_key = NULL WHERE id = ?3"}
        .integer (company->removed_at).text (actor.name).text (id).run ();
    Statement {m_impl->db, "DELETE FROM memberships WHERE company_id = ?1"}
        .text (id).run ();
    Statement {m_impl->db, "UPDATE api_keys SET revoked_at = ?1"
                           " WHERE company_id = ?2 AND revoked_at IS NULL"}
        .integer (company->removed_at).text (id).run ();
    /* The password of its mail account is of no more use here. */
    Statement {m_impl->db, "DELETE FROM mail_accounts WHERE organisation_id = ?1"
                           " AND owner = ?2"}
        .text (m_organisation).text (id).run ();
    m_impl->audit (m_organisation, actor, "company.removed", "company", id, id,
                   json::serialize (json::object {{"name", company->name},
                                                  {"members", roles}}));
    transaction.commit ();
    return *company;
}

std::vector<CompanyRecord>
Store::removed_companies () const
{
    std::vector<CompanyRecord> all;
    Statement statement {
        m_impl->db, (std::string {select_company} +
                     " WHERE organisation_id = ?1 AND removed_at IS NOT NULL"
                     " ORDER BY removed_at, id").c_str ()};
    statement.text (m_organisation);
    while (statement.step ())
        all.push_back (read_company (statement));
    return all;
}

std::vector<CompanyRecord>
Store::companies () const
{
    std::vector<CompanyRecord> all;
    Statement statement {
        m_impl->db, (std::string {select_company} +
                     " WHERE organisation_id = ?1 AND removed_at IS NULL"
                     " ORDER BY name, id").c_str ()};
    statement.text (m_organisation);
    while (statement.step ())
        all.push_back (read_company (statement));
    return all;
}

std::optional<CompanyRecord>
Store::company (const std::string& id) const
{
    Statement statement {
        m_impl->db, (std::string {select_company} +
                     " WHERE organisation_id = ?1 AND id = ?2"
                     " AND removed_at IS NULL").c_str ()};
    statement.text (m_organisation).text (id);
    if (!statement.step ())
        return std::nullopt;
    return read_company (statement);
}

std::optional<CompanyRecord>
Store::company_by_key (const std::string& key) const
{
    if (key.empty ())
        return std::nullopt;
    Statement statement {
        m_impl->db, (std::string {select_company} +
                     " WHERE organisation_id = ?1 AND create_key = ?2"
                     " AND removed_at IS NULL").c_str ()};
    statement.text (m_organisation).text (key);
    if (!statement.step ())
        return std::nullopt;
    return read_company (statement);
}

void
Store::set_clean_stop (const std::string& id, bool clean)
{
    Statement {m_impl->db, "UPDATE companies SET clean_stop = ?1 WHERE id = ?2"}
        .integer (clean ? 1 : 0).text (id).run ();
}

void
Store::set_load_time (const std::string& id, int64_t milliseconds)
{
    Statement {m_impl->db, "UPDATE companies SET last_load_ms = ?1 WHERE id = ?2"}
        .integer (milliseconds).text (id).run ();
}

void
Store::set_stored (const std::string& id, int64_t bytes)
{
    Statement {m_impl->db,
               "UPDATE companies SET stored_bytes = ?1, stored_at = ?2 WHERE id = ?3"}
        .integer (std::max<int64_t> (bytes, 0)).integer (m_impl->now ()).text (id).run ();
}

std::vector<CompanyRecord>
Store::companies_everywhere () const
{
    std::vector<CompanyRecord> all;
    Statement statement {m_impl->db, (std::string {select_company} +
                                      " WHERE removed_at IS NULL ORDER BY id").c_str ()};
    while (statement.step ())
        all.push_back (read_company (statement));
    return all;
}

/* --- Who may do what in a company ------------------------------------- */

Result<Membership>
Store::set_member (const std::string& company, const std::string& username,
                   const std::string& role, const Actor& actor)
{
    if (!gcse::http::parse_role (role))
        return std::unexpected (refused (
            "member.role-unknown",
            "The role is administrator, accountant, clerk or reader.", "role"));
    Transaction transaction {m_impl->db};
    if (!this->company (company))
        return std::unexpected (
            refused ("company.not-found", "There is no such company."));
    auto found {m_impl->listed (m_organisation, username)};
    if (!found || found->pending)
        return std::unexpected (
            refused ("user.not-found", "There is no such user.", "username"));
    auto before {member_role (username, company)};
    if (before != role)
    {
        Statement {m_impl->db,
                   "INSERT INTO memberships (username, company_id, role, created_at,"
                   " created_by) VALUES (?1, ?2, ?3, ?4, ?5)"
                   " ON CONFLICT (username, company_id) DO UPDATE SET role ="
                   " excluded.role"}
            .text (username).text (company).text (role).integer (m_impl->now ())
            .text (actor.name).run ();
        json::object detail {{"role", role}};
        if (before)
            detail["was"] = *before;
        m_impl->audit (m_organisation, actor, "member.set", "user", username,
                       company, json::serialize (detail));
    }
    transaction.commit ();
    for (auto& member : members (company))
        if (member.username == username)
            return member;
    return std::unexpected (refused ("store.failed", "The member was not stored."));
}

Result<void>
Store::remove_member (const std::string& company, const std::string& username,
                      const Actor& actor)
{
    Transaction transaction {m_impl->db};
    if (!this->company (company))
        return std::unexpected (
            refused ("company.not-found", "There is no such company."));
    auto before {member_role (username, company)};
    if (!before)
        return std::unexpected (refused (
            "member.not-found", "The user has no role in the company."));
    Statement {m_impl->db,
               "DELETE FROM memberships WHERE username = ?1 AND company_id = ?2"}
        .text (username).text (company).run ();
    m_impl->audit (m_organisation, actor, "member.removed", "user", username,
                   company, json::serialize (json::object {{"was", *before}}));
    transaction.commit ();
    return {};
}

std::vector<Membership>
Store::members (const std::string& company) const
{
    std::vector<Membership> all;
    Statement statement {
        m_impl->db, "SELECT m.username, u.display_name, m.company_id, m.role,"
                    "       m.created_at"
                    "  FROM memberships m JOIN users u ON u.username = m.username"
                    "  JOIN companies c ON c.id = m.company_id"
                    " WHERE m.company_id = ?1 AND c.organisation_id = ?2"
                    " ORDER BY m.username"};
    statement.text (company).text (m_organisation);
    while (statement.step ())
        all.push_back ({statement.column_text (0), statement.column_text (1),
                        statement.column_text (2), statement.column_text (3),
                        statement.column_integer (4)});
    return all;
}

std::optional<std::string>
Store::member_role (const std::string& username, const std::string& company) const
{
    /* A role in a company of the organisation that is asked in: a company
     * of another one is none, here. */
    Statement statement {
        m_impl->db,
        "SELECT m.role FROM memberships m JOIN companies c ON c.id = m.company_id"
        " WHERE m.username = ?1 AND m.company_id = ?2 AND c.organisation_id = ?3"};
    statement.text (username).text (company).text (m_organisation);
    if (!statement.step ())
        return std::nullopt;
    return statement.column_text (0);
}

std::vector<Reach>
Store::companies_of (const std::string& username) const
{
    std::vector<Reach> all;
    Statement statement {
        m_impl->db,
        "SELECT c.id, c.slug, c.name, c.organisation_number, c.language, c.timezone,"
        "       c.storage_kind, c.storage_name, c.state, c.clean_stop,"
        "       COALESCE (c.last_load_ms, 0), c.created_at, c.created_by,"
        "       COALESCE (c.removed_at, 0), c.removed_by, c.organisation_id,"
        "       c.storage_role, r.role"
        "  FROM memberships r"
        "  JOIN companies c ON c.id = r.company_id"
        "  JOIN organisations o ON o.id = c.organisation_id"
        "  JOIN organisation_members m"
        "    ON m.organisation_id = c.organisation_id AND m.username = r.username"
        " WHERE r.username = ?1 AND c.removed_at IS NULL AND o.state = 'active'"
        "   AND m.pending = 0"
        " ORDER BY c.name, c.id"};
    statement.text (username);
    while (statement.step ())
        all.push_back ({read_company (statement), statement.column_text (17)});
    return all;
}

/* --- Keys to the API -------------------------------------------------- */

Result<NewApiKey>
Store::create_api_key (const std::string& username, const std::string& name,
                       const std::string& company, const std::string& role_cap,
                       int64_t expires_at, const Actor& actor)
{
    if (name.empty () || name.size () > 100)
        return std::unexpected (refused (
            "key.name-invalid", "The key needs a name, of at most 100 characters.",
            "name"));
    if (!role_cap.empty () && !gcse::http::parse_role (role_cap))
        return std::unexpected (refused (
            "member.role-unknown",
            "The role is administrator, accountant, clerk or reader.", "role"));
    if (expires_at != 0 && expires_at <= m_impl->now ())
        return std::unexpected (refused (
            "key.expiry-invalid", "The key would be too old already.", "expires_at"));
    Transaction transaction {m_impl->db};
    auto owner {m_impl->listed (m_organisation, username)};
    if (!owner || owner->pending || owner->state == "disabled")
        return std::unexpected (
            refused ("user.not-found", "There is no such user.", "username"));
    if (!company.empty () && !this->company (company))
        return std::unexpected (
            refused ("company.not-found", "There is no such company.", "company"));
    NewApiKey made;
    made.key.id = random_hex (8);
    auto secret {random_hex (32)};
    made.token = "gcse_" + made.key.id + "_" + secret;
    Statement insert {m_impl->db,
                      "INSERT INTO api_keys (key_id, username, name, secret_hash,"
                      " company_id, role_cap, created_at, expires_at, organisation_id)"
                      " VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9)"};
    insert.text (made.key.id).text (username).text (name).text (token_hash (secret))
        .text_or_null (company).text_or_null (role_cap).integer (m_impl->now ());
    if (expires_at)
        insert.integer (expires_at);
    else
        insert.null ();
    insert.text (m_organisation).run ();
    json::object detail {{"name", name}};
    if (!role_cap.empty ())
        detail["role"] = role_cap;
    m_impl->audit (m_organisation, actor, "key.created", "key", made.key.id, company,
                   json::serialize (detail));
    transaction.commit ();
    for (const auto& key : api_keys (username))
        if (key.id == made.key.id)
            made.key = key;
    return made;
}

std::vector<ApiKey>
Store::api_keys (const std::string& username) const
{
    std::vector<ApiKey> all;
    Statement statement {
        m_impl->db, (std::string {select_key} +
                     " WHERE username = ?1 AND organisation_id = ?2"
                     " ORDER BY rowid").c_str ()};
    statement.text (username).text (m_organisation);
    while (statement.step ())
        all.push_back (read_key (statement));
    return all;
}

Result<void>
Store::revoke_api_key (const std::string& username, const std::string& key_id,
                       const Actor& actor)
{
    Transaction transaction {m_impl->db};
    Statement found {m_impl->db,
                     "SELECT 1 FROM api_keys WHERE key_id = ?1 AND username = ?2"
                     " AND organisation_id = ?3 AND revoked_at IS NULL"};
    found.text (key_id).text (username).text (m_organisation);
    if (!found.step ())
        return std::unexpected (refused ("key.not-found", "There is no such key."));
    Statement {m_impl->db, "UPDATE api_keys SET revoked_at = ?1 WHERE key_id = ?2"}
        .integer (m_impl->now ()).text (key_id).run ();
    m_impl->audit (m_organisation, actor, "key.revoked", "key", key_id, "", "{}");
    transaction.commit ();
    return {};
}

std::optional<KeyHolder>
Store::api_key_holder (const std::string& token)
{
    std::string id, secret;
    if (!split_token (token, id, secret))
        return std::nullopt;
    std::string stored;
    KeyHolder holder;
    {
        Statement statement {
            m_impl->db,
            "SELECT key_id, username, name, COALESCE (company_id, ''),"
            "       COALESCE (role_cap, ''), created_at, COALESCE (expires_at, 0),"
            "       COALESCE (last_used_at, 0), COALESCE (revoked_at, 0),"
            "       organisation_id, secret_hash"
            "  FROM api_keys WHERE key_id = ?1"};
        statement.text (id);
        if (!statement.step ())
        {
            /* The same work for a key that does not exist as for one that
             * does. */
            same_secret (token_hash (secret), token_hash (id));
            return std::nullopt;
        }
        holder.key = read_key (statement);
        stored = statement.column_text (10);
    }
    if (!same_secret (token_hash (secret), stored))
        return std::nullopt;
    auto now {m_impl->now ()};
    if (holder.key.revoked_at != 0 ||
        (holder.key.expires_at != 0 && holder.key.expires_at <= now))
        return std::nullopt;
    /* A key lets its owner in whether or not they have chosen a password
     * (a program has none to choose), but never one who is shut out, and
     * only into the organisation that it is for, for as long as they are
     * a member of it. */
    auto owner {m_impl->user (holder.key.organisation, holder.key.username)};
    if (!owner || !owner->member || owner->state == "disabled")
        return std::nullopt;
    holder.user = *owner;
    /* When it was last used is for its owner to see; to the minute is
     * enough, and saves a write for every request. */
    if (now - holder.key.last_used_at >= 60)
    {
        Statement {m_impl->db,
                   "UPDATE api_keys SET last_used_at = ?1 WHERE key_id = ?2"}
            .integer (now).text (id).run ();
        holder.key.last_used_at = now;
    }
    return holder;
}

/* --- Browsers that are signed in --------------------------------------- */

namespace
{

Session
read_session (const Statement& row)
{
    Session session;
    session.handle = row.column_text (0);
    session.username = row.column_text (1);
    session.created_at = row.column_integer (2);
    session.last_seen_at = row.column_integer (3);
    session.expires_at = row.column_integer (4);
    session.user_agent = row.column_text (5);
    session.via = row.column_text (6);
    return session;
}

const char* select_session {
    "SELECT handle, username, created_at, last_seen_at, expires_at, user_agent, via"
    "  FROM sessions"};

/* A cookie of ours is 64 hexadecimal digits; nothing else is looked up. */
bool
session_token (const std::string& token)
{
    return token.size () == 64 &&
        token.find_first_not_of ("0123456789abcdef") == std::string::npos;
}

} // namespace

Store::Credentials
Store::credentials (const std::string& username) const
{
    Credentials found;
    Statement statement {m_impl->db, "SELECT state, password_hash FROM users"
                                     " WHERE username = ?1"};
    statement.text (username);
    if (!statement.step ())
        return found;
    found.exists = true;
    if (statement.column_text (0) == "active" && !statement.column_is_null (1))
        found.hash = statement.column_text (1);
    return found;
}

Result<NewSession>
Store::create_session (const std::string& username, const std::string& user_agent,
                       const Actor& actor, bool logged_in, const std::string& via)
{
    Transaction transaction {m_impl->db};
    auto made {m_impl->begin_session (m_organisation, username, user_agent, actor,
                                      logged_in, via, "")};
    if (made)
        transaction.commit ();
    return made;
}

/* Inside a transaction of the caller's. @a service is the sign-in service
 * that the session was begun through, if it was. */
Result<NewSession>
Store::Impl::begin_session (const std::string& organisation,
                            const std::string& username,
                            const std::string& user_agent, const Actor& actor,
                            bool logged_in, const std::string& via,
                            const std::string& service)
{
    auto holder {user (organisation, username)};
    if (!holder || holder->state != "active")
        return std::unexpected (refused (
            "auth.credentials-invalid", "The user cannot log in."));
    auto moment {now ()};
    /* What has run out is of no use to anyone, and the user's oldest give
     * way to the new one. */
    Statement {db, "DELETE FROM sessions WHERE expires_at <= ?1"}
        .integer (moment).run ();
    Statement {db,
               "DELETE FROM sessions WHERE username = ?1 AND id_hash NOT IN"
               " (SELECT id_hash FROM sessions WHERE username = ?1"
               "   ORDER BY created_at DESC, rowid DESC LIMIT ?2)"}
        .text (username).integer (Store::sessions_per_user - 1).run ();
    NewSession made;
    /* The id is made here and nowhere else: nothing that a browser sends
     * along when it signs in becomes a session. */
    made.token = random_hex (32);
    made.session.handle = random_hex (8);
    made.session.username = username;
    made.session.created_at = moment;
    made.session.last_seen_at = moment;
    made.session.expires_at = moment +
        /* On a person's own machine nobody can sign in again from the
         * page: a window that was left open stays good as long as a
         * program's does. */
        (via == "device" || via == "local" ? Store::device_idle : Store::session_idle);
    made.session.user_agent = user_agent.substr (0, 200);
    made.session.via = via;
    Statement {db,
               "INSERT INTO sessions (id_hash, handle, username, auth_version,"
               " created_at, last_seen_at, expires_at, user_agent, ip, via, service)"
               " VALUES (?1, ?2, ?3, ?4, ?5, ?5, ?6, ?7, ?8, ?9, ?10)"}
        .text (token_hash (made.token)).text (made.session.handle).text (username)
        .integer (holder->auth_version).integer (moment)
        .integer (made.session.expires_at).text (made.session.user_agent)
        .text (actor.ip).text (via).text (service).run ();
    if (logged_in)
    {
        Statement {db,
                   "UPDATE users SET last_login_at = ?1 WHERE username = ?2"}
            .integer (moment).text (username).run ();
        audit (home_of (username), actor, "login.succeeded", "user", username, "",
                       service.empty ()
                           ? std::string {"{}"}
                           : json::serialize (json::object {{"service", service}}));
    }
    return made;
}

/* Who the token of a session lets in. A browser's session and a
 * program's are in one table and are told apart by how they were begun:
 * what opens the one never opens the other. */
std::optional<SessionHolder>
Store::Impl::holder_of (const std::string& organisation, const std::string& token,
                        bool device)
{
    if (!session_token (token))
        return std::nullopt;
    SessionHolder holder;
    int64_t version {0};
    {
        Statement statement {
            db,
            "SELECT handle, username, created_at, last_seen_at, expires_at,"
            "       user_agent, via, auth_version"
            "  FROM sessions WHERE id_hash = ?1"};
        statement.text (token_hash (token));
        if (!statement.step ())
            return std::nullopt;
        holder.session = read_session (statement);
        version = statement.column_integer (7);
    }
    if ((holder.session.via == "device") != device)
        return std::nullopt;
    auto moment {now ()};
    if (holder.session.expires_at <= moment)
        return std::nullopt;
    /* A session is of the password that it was begun with, and of a user
     * who can still log in. */
    auto holding {user (organisation, holder.session.username)};
    if (!holding || holding->state != "active" || holding->auth_version != version)
        return std::nullopt;
    holder.user = *holding;
    /* To the minute is enough, and saves a write for every request. */
    if (moment - holder.session.last_seen_at >= 60)
    {
        holder.session.last_seen_at = moment;
        holder.session.expires_at = device || holder.session.via == "local"
            ? std::min (moment + Store::device_idle,
                        holder.session.created_at + Store::device_longest)
            : std::min (moment + Store::session_idle,
                        holder.session.created_at + Store::session_longest);
        Statement {db, "UPDATE sessions SET last_seen_at = ?1, expires_at = ?2"
                       " WHERE handle = ?3"}
            .integer (moment).integer (holder.session.expires_at)
            .text (holder.session.handle).run ();
    }
    return holder;
}

std::optional<SessionHolder>
Store::session_holder (const std::string& token)
{
    return m_impl->holder_of (m_organisation, token, false);
}

bool
Store::end_session (const std::string& token, const Actor& actor)
{
    if (!session_token (token))
        return false;
    Transaction transaction {m_impl->db};
    Statement {m_impl->db,
               "DELETE FROM sessions WHERE id_hash = ?1 AND via <> 'device'"}
        .text (token_hash (token)).run ();
    if (m_impl->db->changes () == 0)
        return false;
    m_impl->audit (m_impl->home_of (actor.name), actor, "logout", "user", actor.name,
                   "", "{}");
    transaction.commit ();
    return true;
}

void
Store::end_local_sessions ()
{
    Statement {m_impl->db, "DELETE FROM sessions WHERE via = 'local'"}.run ();
}

Result<void>
Store::end_session_by_handle (const std::string& username, const std::string& handle,
                              const Actor& actor)
{
    Transaction transaction {m_impl->db};
    Statement {m_impl->db, "DELETE FROM sessions WHERE handle = ?1 AND username = ?2"}
        .text (handle).text (username).run ();
    if (m_impl->db->changes () == 0)
        return std::unexpected (
            refused ("session.not-found", "There is no such session."));
    m_impl->audit (m_impl->home_of (username), actor, "session.ended", "user",
                   username, "", "{}");
    transaction.commit ();
    return {};
}

/* --- Programs that are let in with a code ------------------------------ */

namespace
{

/* Letters that are not taken for one another or for digits, and spell
 * little: the consonants that RFC 8628 suggests. */
const std::string device_letters {"BCDFGHJKLMNPQRSTVWXZ"};
constexpr size_t device_code_length = 8;

/* The short code as it is kept, out of what was typed: upper or lower
 * case, with or without hyphens and spaces. Empty if that is no code. */
std::string
kept_user_code (const std::string& typed)
{
    std::string kept;
    for (unsigned char c : typed)
    {
        if (c == '-' || c == ' ')
            continue;
        if (c >= 'a' && c <= 'z')
            c = static_cast<unsigned char> (c - 'a' + 'A');
        if (device_letters.find (static_cast<char> (c)) == std::string::npos ||
            kept.size () == device_code_length)
            return "";
        kept += static_cast<char> (c);
    }
    return kept.size () == device_code_length ? kept : std::string {};
}

std::string
shown_user_code (const std::string& kept)
{
    return kept.substr (0, device_code_length / 2) + "-" +
        kept.substr (device_code_length / 2);
}

/* The token of a program's session without what it begins with; empty
 * if it is none. */
std::string
device_token (const std::string& token)
{
    const std::string prefix {Store::device_prefix};
    return token.rfind (prefix, 0) == 0 ? token.substr (prefix.size ())
                                        : std::string {};
}

const char* select_device_request {
    "SELECT user_code, name, address, created_at, expires_at FROM device_requests"};

DeviceRequest
read_device_request (const Statement& row)
{
    DeviceRequest request;
    request.user_code = shown_user_code (row.column_text (0));
    request.name = row.column_text (1);
    request.address = row.column_text (2);
    request.created_at = row.column_integer (3);
    request.expires_at = row.column_integer (4);
    return request;
}

} // namespace

Result<NewDeviceRequest>
Store::begin_device_request (const std::string& name, const Actor& actor)
{
    /* What the program calls itself is shown to the user who is asked to
     * let it in: plain letters, so that it cannot be made to look like
     * anything else. */
    if (name.empty () || name.size () > 64 ||
        std::any_of (name.begin (), name.end (),
                     [] (unsigned char c) { return c < ' ' || c > '~'; }))
        return std::unexpected (refused (
            "device.name-invalid",
            "The name of the program is 1 to 64 plain characters.", "name"));
    Transaction transaction {m_impl->db};
    auto moment {m_impl->now ()};
    Statement {m_impl->db, "DELETE FROM device_requests WHERE expires_at <= ?1"}
        .integer (moment).run ();
    auto waiting {[this] (const std::string& address) -> int64_t
                  {
                      Statement count {
                          m_impl->db,
                          address.empty ()
                              ? "SELECT COUNT (*) FROM device_requests"
                              : "SELECT COUNT (*) FROM device_requests"
                                " WHERE address = ?1"};
                      if (!address.empty ())
                          count.text (address);
                      return count.step () ? count.column_integer (0) : 0;
                  }};
    if (waiting ("") >= most_device_requests ||
        (!actor.ip.empty () && waiting (actor.ip) >= device_requests_per_address))
        return std::unexpected (refused (
            "device.too-many",
            "Too many programs are waiting to be let in. Try again in a while."));
    NewDeviceRequest made;
    made.device_code = random_hex (32);
    std::string code;
    for (int attempt = 0; attempt < 8 && code.empty (); ++attempt)
    {
        auto candidate {random_letters (device_code_length, device_letters)};
        Statement taken {m_impl->db,
                         "SELECT 1 FROM device_requests WHERE user_code = ?1"};
        taken.text (candidate);
        if (!taken.step ())
            code = candidate;
    }
    if (code.empty ())
        return std::unexpected (refused (
            "device.too-many",
            "Too many programs are waiting to be let in. Try again in a while."));
    made.request.user_code = shown_user_code (code);
    made.request.name = name;
    made.request.address = actor.ip;
    made.request.created_at = moment;
    made.request.expires_at = moment + device_request_life;
    Statement {m_impl->db,
               "INSERT INTO device_requests (device_hash, user_code, name, address,"
               " created_at, expires_at) VALUES (?1, ?2, ?3, ?4, ?5, ?6)"}
        .text (token_hash (made.device_code)).text (code).text (name)
        .text (actor.ip).integer (moment).integer (made.request.expires_at).run ();
    transaction.commit ();
    return made;
}

std::optional<DeviceRequest>
Store::device_request (const std::string& user_code) const
{
    auto code {kept_user_code (user_code)};
    if (code.empty ())
        return std::nullopt;
    Statement statement {
        m_impl->db, (std::string {select_device_request} +
                     " WHERE user_code = ?1 AND state = 'pending'"
                     " AND expires_at > ?2").c_str ()};
    statement.text (code).integer (m_impl->now ());
    if (!statement.step ())
        return std::nullopt;
    return read_device_request (statement);
}

Result<DeviceRequest>
Store::settle_device_request (const std::string& user_code,
                              const std::string& username, bool approved,
                              const Actor& actor)
{
    Transaction transaction {m_impl->db};
    auto request {device_request (user_code)};
    auto user {m_impl->user (m_organisation, username)};
    if (!request || !user || user->state != "active")
        return std::unexpected (refused (
            "device.unknown",
            "No program is waiting with this code. A code is good for ten "
            "minutes."));
    Statement {m_impl->db,
               "UPDATE device_requests SET state = ?1, username = ?2,"
               " auth_version = ?3 WHERE user_code = ?4"}
        .text (approved ? "approved" : "denied").text (username)
        .integer (user->auth_version).text (kept_user_code (user_code)).run ();
    json::object detail {{"name", request->name}};
    if (!request->address.empty ())
        detail["address"] = request->address;
    m_impl->audit (m_impl->home_of (username), actor,
                   approved ? "device.approved" : "device.denied", "user", username,
                   "", json::serialize (detail));
    transaction.commit ();
    return *request;
}

DeviceAnswer
Store::ask_device_request (const std::string& device_code, const Actor& actor)
{
    DeviceAnswer answer;
    if (!session_token (device_code))
        return answer;
    Transaction transaction {m_impl->db};
    auto hash {token_hash (device_code)};
    auto moment {m_impl->now ()};
    std::string state, name, username;
    int64_t expires_at {0}, last_asked_at {0}, version {0};
    {
        Statement statement {
            m_impl->db,
            "SELECT state, name, COALESCE (username, ''), expires_at, last_asked_at,"
            "       COALESCE (auth_version, 0)"
            "  FROM device_requests WHERE device_hash = ?1"};
        statement.text (hash);
        if (!statement.step ())
            return answer;
        state = statement.column_text (0);
        name = statement.column_text (1);
        username = statement.column_text (2);
        expires_at = statement.column_integer (3);
        last_asked_at = statement.column_integer (4);
        version = statement.column_integer (5);
    }
    auto used_up {[this, &hash]
                  {
                      Statement {m_impl->db,
                                 "DELETE FROM device_requests WHERE device_hash = ?1"}
                          .text (hash).run ();
                  }};
    if (expires_at <= moment)
    {
        used_up ();
        transaction.commit ();
        return answer;
    }
    if (state == "pending")
    {
        /* One that asks too often is told so, and is not answered until
         * it has waited. */
        if (moment - last_asked_at < device_poll_interval)
        {
            answer.state = "slow-down";
            return answer;
        }
        Statement {m_impl->db,
                   "UPDATE device_requests SET last_asked_at = ?1"
                   " WHERE device_hash = ?2"}
            .integer (moment).text (hash).run ();
        transaction.commit ();
        answer.state = "pending";
        return answer;
    }
    /* Settled: whatever it became, the code has done what it does. */
    used_up ();
    answer.state = "denied";
    if (state == "approved")
    {
        /* The yes was of a user with the password that they had then,
         * and is for one who can still log in. */
        auto user {m_impl->user (m_organisation, username)};
        if (user && user->state == "active" && user->auth_version == version)
        {
            Actor by {username, "device", actor.request_id, actor.ip};
            auto made {m_impl->begin_session (m_organisation, username, name, by,
                                              true, "device", "")};
            if (made)
            {
                made->token = device_prefix + made->token;
                answer.state = "approved";
                answer.made = std::move (*made);
                answer.display_name = user->display_name;
            }
        }
    }
    transaction.commit ();
    return answer;
}

std::optional<SessionHolder>
Store::device_holder (const std::string& token)
{
    return m_impl->holder_of (m_organisation, device_token (token), true);
}

bool
Store::end_device_session (const std::string& token, const Actor& actor)
{
    auto plain {device_token (token)};
    if (!session_token (plain))
        return false;
    Transaction transaction {m_impl->db};
    Statement {m_impl->db,
               "DELETE FROM sessions WHERE id_hash = ?1 AND via = 'device'"}
        .text (token_hash (plain)).run ();
    if (m_impl->db->changes () == 0)
        return false;
    m_impl->audit (m_impl->home_of (actor.name), actor, "logout", "user", actor.name,
                   "", "{}");
    transaction.commit ();
    return true;
}

std::vector<Session>
Store::sessions (const std::string& username) const
{
    std::vector<Session> found;
    Statement statement {
        m_impl->db, (std::string {select_session} +
                     " WHERE username = ?1 AND expires_at > ?2"
                     " ORDER BY created_at, rowid").c_str ()};
    statement.text (username).integer (m_impl->now ());
    while (statement.step ())
        found.push_back (read_session (statement));
    return found;
}

bool
Store::still_listens (const Listening& listener) const
{
    auto user {m_impl->user (m_organisation, listener.username)};
    if (!user || user->state == "disabled")
        return false;
    auto now {m_impl->now ()};
    std::string key_for;
    if (!listener.session.empty ())
    {
        Statement statement {m_impl->db,
                             "SELECT via FROM sessions WHERE handle = ?1"
                             " AND username = ?2 AND auth_version = ?3"
                             " AND expires_at > ?4"};
        statement.text (listener.session).text (listener.username)
            .integer (user->auth_version).integer (now);
        if (user->state != "active" || !statement.step ())
            return false;
        /* A session that has to turn a second factor on first listens to
         * nothing until it has. */
        if (statement.column_text (0) == "password" && !user->two_factor &&
            two_factor_asked_of (listener.username))
            return false;
    }
    else
    {
        Statement statement {m_impl->db,
                             "SELECT organisation_id FROM api_keys WHERE key_id = ?1"
                             " AND username = ?2 AND revoked_at IS NULL"
                             " AND (expires_at IS NULL OR expires_at > ?3)"};
        statement.text (listener.key).text (listener.username).integer (now);
        if (!statement.step ())
            return false;
        key_for = statement.column_text (0);
    }
    /* The company is there, its organisation lets people in, the user is a
     * member of that organisation still and has a role in the company; a
     * key is for that organisation. */
    bool suspended {false};
    auto found {m_impl->company_anywhere (listener.company, &suspended)};
    if (!found || found->state != "active" || suspended ||
        (!listener.session.empty () ? false : key_for != found->organisation))
        return false;
    auto there {m_impl->user (found->organisation, listener.username)};
    if (!there || !there->member)
        return false;
    /* Asked of the stream whichever organisation is entered: the company
     * was found by its id, and its organisation looked at above. */
    Statement role {m_impl->db,
                    "SELECT 1 FROM memberships WHERE username = ?1 AND company_id = ?2"};
    role.text (listener.username).text (listener.company);
    return role.step ();
}

void
Store::login_failed (const std::string& username, int64_t shut_out_for,
                     const Actor& actor, bool second_factor)
{
    json::object detail;
    if (shut_out_for > 0)
        detail["shut_out_for"] = shut_out_for;
    if (second_factor)
        detail["second_factor"] = true;
    Actor by {actor};
    by.name = username;
    /* In the log of the organisation that looks after the account. A name
     * that is nobody's is no organisation's: it is in the server's log,
     * or, where the server has one organisation, in that one's, whose
     * administrators are the ones who look after the server. */
    auto whose {m_impl->home_of (username)};
    if (whose.empty ())
        whose = m_impl->only_organisation ();
    m_impl->audit (whose, by, "login.failed",
                   username.empty () ? "" : "user", username, "",
                   json::serialize (detail));
}

/* --- The second factor ------------------------------------------------- */

std::optional<SecondFactor>
Store::second_factor (const std::string& username) const
{
    SecondFactor factor;
    {
        Statement statement {
            m_impl->db, "SELECT totp_secret, totp_since, totp_last_step, totp_pending,"
                        "       totp_pending_until"
                        "  FROM users WHERE username = ?1"};
        statement.text (username);
        if (!statement.step ())
            return std::nullopt;
        factor.sealed_secret = statement.column_text (0);
        factor.on = !factor.sealed_secret.empty ();
        factor.since = statement.column_integer (1);
        factor.last_step = statement.column_integer (2);
        factor.sealed_pending = statement.column_text (3);
        factor.pending_until = statement.column_integer (4);
    }
    Statement left {m_impl->db, "SELECT COUNT (*) FROM recovery_codes"
                                " WHERE username = ?1 AND used_at IS NULL"};
    left.text (username);
    factor.recovery_left = left.step () ? left.column_integer (0) : 0;
    return factor;
}

Result<void>
Store::begin_second_factor (const std::string& username,
                            const std::string& sealed_secret)
{
    Transaction transaction {m_impl->db};
    auto factor {second_factor (username)};
    if (!factor)
        return std::unexpected (refused ("user.not-found", "There is no such user."));
    if (factor->on)
        return std::unexpected (refused (
            "two-factor.already-on", "The second factor is on already."));
    Statement {m_impl->db, "UPDATE users SET totp_pending = ?1, totp_pending_until = ?2"
                           " WHERE username = ?3"}
        .text (sealed_secret).integer (m_impl->now () + pending_lifetime)
        .text (username).run ();
    transaction.commit ();
    return {};
}

namespace
{

void
store_recovery_codes (Database* db, const std::string& username,
                      const std::vector<std::string>& code_hashes)
{
    Statement {db, "DELETE FROM recovery_codes WHERE username = ?1"}
        .text (username).run ();
    for (const auto& hash : code_hashes)
        Statement {db, "INSERT INTO recovery_codes (username, code_hash)"
                       " VALUES (?1, ?2)"}
            .text (username).text (hash).run ();
}

/* End the user's sessions, but for one, and say which they were. */
std::vector<std::string>
end_sessions (Database* db, const std::string& username, const std::string& keep)
{
    std::vector<std::string> ended;
    {
        Statement statement {db, "SELECT handle FROM sessions"
                                 " WHERE username = ?1 AND handle <> ?2"};
        statement.text (username).text (keep);
        while (statement.step ())
            ended.push_back (statement.column_text (0));
    }
    Statement {db, "DELETE FROM sessions WHERE username = ?1 AND handle <> ?2"}
        .text (username).text (keep).run ();
    return ended;
}

} // namespace

Result<std::vector<std::string>>
Store::enable_second_factor (const std::string& username, int64_t step,
                             const std::vector<std::string>& code_hashes,
                             const std::string& keep_session, const Actor& actor)
{
    Transaction transaction {m_impl->db};
    auto factor {second_factor (username)};
    if (!factor)
        return std::unexpected (refused ("user.not-found", "There is no such user."));
    if (factor->on)
        return std::unexpected (refused (
            "two-factor.already-on", "The second factor is on already."));
    if (factor->sealed_pending.empty () || factor->pending_until <= m_impl->now ())
        return std::unexpected (refused (
            "two-factor.setup-expired",
            "There is no secret to prove (any more). Begin again."));
    Statement {m_impl->db,
               "UPDATE users SET totp_secret = totp_pending, totp_since = ?1,"
               " totp_last_step = ?2, totp_pending = '', totp_pending_until = 0"
               " WHERE username = ?3"}
        .integer (m_impl->now ()).integer (step).text (username).run ();
    store_recovery_codes (m_impl->db, username, code_hashes);
    /* What was signed in before the factor was asked for is signed in no
     * more, but for the browser that turned it on. */
    auto ended {end_sessions (m_impl->db, username, keep_session)};
    m_impl->audit (m_impl->home_of (username), actor, "two-factor.enabled", "user",
                   username, "", "{}");
    transaction.commit ();
    return ended;
}

bool
Store::accept_totp_step (const std::string& username, int64_t step)
{
    Statement {m_impl->db, "UPDATE users SET totp_last_step = ?1"
                           " WHERE username = ?2 AND totp_secret <> ''"
                           "   AND totp_last_step < ?1"}
        .integer (step).text (username).run ();
    return m_impl->db->changes () == 1;
}

std::optional<int64_t>
Store::use_recovery_code (const std::string& username, const std::string& code_hash,
                          const Actor& actor)
{
    Transaction transaction {m_impl->db};
    Statement {m_impl->db, "UPDATE recovery_codes SET used_at = ?1"
                           " WHERE username = ?2 AND code_hash = ?3"
                           "   AND used_at IS NULL"}
        .integer (m_impl->now ()).text (username).text (code_hash).run ();
    if (m_impl->db->changes () != 1)
        return std::nullopt;
    auto left {second_factor (username)->recovery_left};
    Actor by {actor};
    by.name = username;
    m_impl->audit (m_impl->home_of (username), by, "two-factor.recovery-used", "user",
                   username, "", json::serialize (json::object {{"left", left}}));
    transaction.commit ();
    return left;
}

Result<void>
Store::replace_recovery_codes (const std::string& username,
                               const std::vector<std::string>& code_hashes,
                               const Actor& actor)
{
    Transaction transaction {m_impl->db};
    auto factor {second_factor (username)};
    if (!factor || !factor->on)
        return std::unexpected (refused (
            "two-factor.not-on", "The second factor is not on."));
    store_recovery_codes (m_impl->db, username, code_hashes);
    m_impl->audit (m_impl->home_of (username), actor, "two-factor.recovery-codes",
                   "user", username, "", "{}");
    transaction.commit ();
    return {};
}

Result<std::vector<std::string>>
Store::disable_second_factor (const std::string& username, bool reset,
                              const Actor& actor)
{
    Transaction transaction {m_impl->db};
    /* Taking the factor off somebody else is for the organisation that
     * looks after their account. */
    if (reset)
    {
        auto whose {m_impl->listed (m_organisation, username)};
        if (!whose || whose->pending)
            return std::unexpected (
                refused ("user.not-found", "There is no such user."));
        if (whose->guest)
            return std::unexpected (refused (
                "user.guest",
                "The user is a guest here: their account is looked after by the "
                "organisation that they belong to."));
        if (auto kept {kept_from (*whose, actor)})
            return std::unexpected (*kept);
    }
    auto factor {second_factor (username)};
    if (!factor)
        return std::unexpected (refused ("user.not-found", "There is no such user."));
    if (!factor->on)
        return std::unexpected (refused (
            "two-factor.not-on", "The second factor is not on."));
    Statement {m_impl->db,
               "UPDATE users SET totp_secret = '', totp_since = 0, totp_last_step = 0,"
               " totp_pending = '', totp_pending_until = 0 WHERE username = ?1"}
        .text (username).run ();
    store_recovery_codes (m_impl->db, username, {});
    std::vector<std::string> ended;
    if (reset)
        ended = end_sessions (m_impl->db, username, "");
    m_impl->audit (m_impl->home_of (username), actor,
                   reset ? "two-factor.reset" : "two-factor.disabled", "user", username,
                   "", "{}");
    transaction.commit ();
    return ended;
}

bool
Store::two_factor_required () const
{
    Statement statement {m_impl->db, "SELECT two_factor_required FROM organisations"
                                     " WHERE id = ?1"};
    statement.text (m_organisation);
    return statement.step () && statement.column_integer (0) != 0;
}

void
Store::set_two_factor_required (bool required, const Actor& actor)
{
    Transaction transaction {m_impl->db};
    if (two_factor_required () != required)
    {
        Statement {m_impl->db, "UPDATE organisations SET two_factor_required = ?1"
                               " WHERE id = ?2"}
            .integer (required ? 1 : 0).text (m_organisation).run ();
        m_impl->audit (m_organisation, actor, "sign-in.settings-changed", "", "", "",
                       json::serialize (
                           json::object {{"two_factor_required", required}}));
    }
    transaction.commit ();
}

/* --- Sign-in services --------------------------------------------------- */

namespace
{

const char* select_service {
    "SELECT s.id, s.name, s.issuer, s.client_id, s.sealed_secret, s.trust_email,"
    "       s.create_users, s.enabled, s.created_at,"
    "       (SELECT COUNT (*) FROM identities i"
    "         WHERE i.organisation_id = s.organisation_id AND i.service = s.id)"
    "  FROM sign_in_services s WHERE s.organisation_id = ?1"};

SignInService
read_service (const Statement& row)
{
    SignInService service;
    service.id = row.column_text (0);
    service.name = row.column_text (1);
    service.issuer = row.column_text (2);
    service.client_id = row.column_text (3);
    service.sealed_secret = row.column_text (4);
    service.trust_email = row.column_integer (5) != 0;
    service.create_users = row.column_integer (6) != 0;
    service.enabled = row.column_integer (7) != 0;
    service.created_at = row.column_integer (8);
    service.users = row.column_integer (9);
    return service;
}

/* What a service is entered with, apart from its id; nothing if it is as
 * it should be. The issuer's form is the caller's to check: here it is
 * only a text. */
std::optional<Failure>
service_wrong (const SignInService& service)
{
    auto printable {[] (const std::string& text)
                    {
                        return std::none_of (text.begin (), text.end (),
                                             [] (unsigned char c)
                                             { return c < ' ' || c == 127; });
                    }};
    if (service.name.empty () || service.name.size () > 60 || !printable (service.name))
        return refused ("sign-in-service.invalid",
                        "The name is 1 to 60 characters.", "name");
    if (service.issuer.empty () || service.issuer.size () > 500 ||
        !printable (service.issuer))
        return refused ("sign-in-service.invalid",
                        "The issuer is an https address.", "issuer");
    if (service.client_id.empty () || service.client_id.size () > 255 ||
        !printable (service.client_id))
        return refused ("sign-in-service.invalid",
                        "The client id is 1 to 255 characters.", "client_id");
    if (service.sealed_secret.empty ())
        return refused ("sign-in-service.invalid",
                        "The client secret is needed.", "client_secret");
    return std::nullopt;
}

json::object
service_detail (const SignInService& service)
{
    return {{"name", service.name},
            {"issuer", service.issuer},
            {"trust_email", service.trust_email},
            {"create_users", service.create_users},
            {"enabled", service.enabled}};
}

/* End the sessions that were begun through the service, of one user or
 * of all, and say which they were. */
std::vector<std::string>
end_service_sessions (Database* db, const std::string& organisation,
                      const std::string& service, const std::string& username)
{
    const char* which {
        " FROM sessions WHERE via = 'oidc' AND service = ?1"
        "  AND (?2 = '' OR username = ?2)"
        /* A service signs in the organisation's own users and no others:
         * what has the same name in another organisation is another
         * service. */
        "  AND username IN (SELECT username FROM users"
        "                    WHERE home_organisation = ?3)"};
    std::vector<std::string> ended;
    {
        Statement statement {db, (std::string {"SELECT handle"} + which).c_str ()};
        statement.text (service).text (username).text (organisation);
        while (statement.step ())
            ended.push_back (statement.column_text (0));
    }
    Statement {db, (std::string {"DELETE"} + which).c_str ()}
        .text (service).text (username).text (organisation).run ();
    return ended;
}

/* A name for a user that a service made: the address if it can be a user
 * name and is free, else something that says nothing. */
std::string
name_for_new_user (const std::string& email,
                   const std::function<bool (const std::string&)>& taken)
{
    std::string wanted;
    for (unsigned char c : email)
        wanted.push_back (static_cast<char> (c >= 'A' && c <= 'Z' ? c + 32 : c));
    if (valid_username (wanted) && !taken (wanted))
        return wanted;
    for (;;)
    {
        auto made {"user-" + random_hex (4)};
        if (!taken (made))
            return made;
    }
}

} // namespace

Result<SignInService>
Store::add_sign_in_service (const SignInService& service, const Actor& actor)
{
    if (!valid_service_id (service.id))
        return std::unexpected (refused (
            "sign-in-service.invalid",
            "An id is 2 to 32 of a-z, 0-9 and '-', and begins and ends with a letter "
            "or a digit.",
            "id"));
    if (auto wrong {service_wrong (service)})
        return std::unexpected (*wrong);
    Transaction transaction {m_impl->db};
    if (sign_in_service (service.id))
        return std::unexpected (refused (
            "sign-in-service.exists", "There is a sign-in service with that id already.",
            "id"));
    if (sign_in_services ().size () >= static_cast<size_t> (most_sign_in_services))
        return std::unexpected (refused (
            "sign-in-service.limit", "There are as many sign-in services as there can be."));
    Statement {m_impl->db,
               "INSERT INTO sign_in_services (organisation_id, id, name, issuer,"
               " client_id, sealed_secret, trust_email, create_users, enabled,"
               " created_at, created_by)"
               " VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11)"}
        .text (m_organisation).text (service.id).text (service.name)
        .text (service.issuer).text (service.client_id).text (service.sealed_secret)
        .integer (service.trust_email ? 1 : 0).integer (service.create_users ? 1 : 0)
        .integer (service.enabled ? 1 : 0).integer (m_impl->now ()).text (actor.name)
        .run ();
    m_impl->audit (m_organisation, actor, "sign-in-service.added", "sign-in-service",
                   service.id, "", json::serialize (service_detail (service)));
    transaction.commit ();
    return *sign_in_service (service.id);
}

Result<SignInService>
Store::change_sign_in_service (const std::string& id, const SignInServiceChange& change,
                               const Actor& actor, std::vector<std::string>* ended)
{
    Transaction transaction {m_impl->db};
    auto before {sign_in_service (id)};
    if (!before)
        return std::unexpected (refused (
            "sign-in-service.not-found", "There is no such sign-in service."));
    auto after {*before};
    if (change.name)
        after.name = *change.name;
    if (change.issuer)
        after.issuer = *change.issuer;
    if (change.client_id)
        after.client_id = *change.client_id;
    if (change.sealed_secret)
        after.sealed_secret = *change.sealed_secret;
    if (change.trust_email)
        after.trust_email = *change.trust_email;
    if (change.create_users)
        after.create_users = *change.create_users;
    if (change.enabled)
        after.enabled = *change.enabled;
    if (auto wrong {service_wrong (after)})
        return std::unexpected (*wrong);
    /* The secret is the old issuer's to know, and nobody else's. */
    if (after.issuer != before->issuer && !change.sealed_secret)
        return std::unexpected (refused (
            "sign-in-service.secret-required",
            "With another issuer the client secret has to be given again.",
            "client_secret"));
    Statement {m_impl->db,
               "UPDATE sign_in_services SET name = ?3, issuer = ?4, client_id = ?5,"
               " sealed_secret = ?6, trust_email = ?7, create_users = ?8, enabled = ?9"
               " WHERE organisation_id = ?1 AND id = ?2"}
        .text (m_organisation).text (id).text (after.name).text (after.issuer)
        .text (after.client_id).text (after.sealed_secret)
        .integer (after.trust_email ? 1 : 0).integer (after.create_users ? 1 : 0)
        .integer (after.enabled ? 1 : 0).run ();
    /* Whoever came in through it did so on the word of a service that is
     * not believed any more, or of another one than it is now. */
    if ((before->enabled && !after.enabled) || after.issuer != before->issuer)
    {
        auto out {end_service_sessions (m_impl->db, m_organisation, id, "")};
        if (ended)
            *ended = std::move (out);
    }
    /* Who somebody is, is the issuer's word: another issuer's people are
     * other people, also those that it happens to call the same. */
    if (after.issuer != before->issuer)
        Statement {m_impl->db, "DELETE FROM identities WHERE organisation_id = ?1"
                               " AND service = ?2"}
            .text (m_organisation).text (id).run ();
    auto detail {service_detail (after)};
    detail["secret_changed"] = change.sealed_secret.has_value ();
    m_impl->audit (m_organisation, actor, "sign-in-service.changed", "sign-in-service",
                   id, "", json::serialize (detail));
    transaction.commit ();
    return *sign_in_service (id);
}

Result<std::vector<std::string>>
Store::remove_sign_in_service (const std::string& id, const Actor& actor)
{
    Transaction transaction {m_impl->db};
    if (!sign_in_service (id))
        return std::unexpected (refused (
            "sign-in-service.not-found", "There is no such sign-in service."));
    auto ended {end_service_sessions (m_impl->db, m_organisation, id, "")};
    Statement {m_impl->db, "DELETE FROM identities WHERE organisation_id = ?1"
                           " AND service = ?2"}
        .text (m_organisation).text (id).run ();
    Statement {m_impl->db, "DELETE FROM sign_in_services WHERE organisation_id = ?1"
                           " AND id = ?2"}
        .text (m_organisation).text (id).run ();
    m_impl->audit (m_organisation, actor, "sign-in-service.removed", "sign-in-service",
                   id, "", "{}");
    transaction.commit ();
    return ended;
}

std::vector<SignInService>
Store::sign_in_services () const
{
    std::vector<SignInService> all;
    Statement statement {
        m_impl->db, (std::string {select_service} + " ORDER BY s.name, s.id").c_str ()};
    statement.text (m_organisation);
    while (statement.step ())
        all.push_back (read_service (statement));
    return all;
}

std::optional<SignInService>
Store::sign_in_service (const std::string& id) const
{
    Statement statement {
        m_impl->db, (std::string {select_service} + " AND s.id = ?2").c_str ()};
    statement.text (m_organisation).text (id);
    if (!statement.step ())
        return std::nullopt;
    return read_service (statement);
}

std::vector<std::string>
Store::identities_of (const std::string& username) const
{
    std::vector<std::string> services;
    Statement statement {m_impl->db,
                         "SELECT DISTINCT service FROM identities"
                         " WHERE organisation_id = ?1 AND username = ?2"
                         " ORDER BY service"};
    statement.text (m_organisation).text (username);
    while (statement.step ())
        services.push_back (statement.column_text (0));
    return services;
}

Result<std::vector<std::string>>
Store::unlink_identity (const std::string& username, const std::string& service,
                        const Actor& actor)
{
    Transaction transaction {m_impl->db};
    if (auto whose {m_impl->listed (m_organisation, username)};
        !whose || whose->pending)
        return std::unexpected (refused ("user.not-found", "There is no such user."));
    Statement {m_impl->db, "DELETE FROM identities WHERE organisation_id = ?1"
                           " AND service = ?2 AND username = ?3"}
        .text (m_organisation).text (service).text (username).run ();
    if (m_impl->db->changes () == 0)
        return std::unexpected (refused (
            "identity.not-found", "The user is not linked to that sign-in service."));
    auto ended {end_service_sessions (m_impl->db, m_organisation, service, username)};
    m_impl->audit (m_organisation, actor, "sign-in.unlinked", "user", username, "",
                   json::serialize (json::object {{"service", service}}));
    transaction.commit ();
    return ended;
}

Result<SignedIn>
Store::sign_in_through (const Identity& identity, const std::string& user_agent,
                        const Actor& actor)
{
    Transaction transaction {m_impl->db};
    auto service {sign_in_service (identity.service)};
    if (!service || !service->enabled)
        return std::unexpected (refused (
            "sign-in.unavailable", "The sign-in service is not one that is in use."));
    if (identity.subject.empty () || identity.subject.size () > 255)
        return std::unexpected (refused ("sign-in.no-user", "The service did not say who."));

    std::string username;
    bool linked {false}, created {false};
    {
        Statement statement {m_impl->db,
                             "SELECT username FROM identities WHERE organisation_id = ?1"
                             " AND service = ?2 AND subject = ?3"};
        statement.text (m_organisation).text (identity.service).text (identity.subject);
        if (statement.step ())
            username = statement.column_text (0);
    }
    /* An address finds a user only if the service says that it is the
     * person's own, the organisation has said that this service is to be
     * believed about it, and it is one user's and no more. */
    bool address {identity.email_verified && mail::valid_address (identity.email)};
    if (username.empty () && service->trust_email && address)
    {
        Statement statement {m_impl->db,
                             /* Among the organisation's own users: a
                              * service of one organisation never says who
                              * an account of another is. */
                             "SELECT u.username FROM users u"
                             "  JOIN organisation_members m ON m.username = u.username"
                             " WHERE m.organisation_id = ?1 AND u.email <> ''"
                             "   AND u.home_organisation = ?1"
                             /* Not the one who looks after the server: the
                              * services are the organisation's to choose,
                              * and that account is not the organisation's
                              * to hand out. */
                             "   AND u.server_owner = 0"
                             "   AND lower (u.email) = lower (?2) LIMIT 2"};
        statement.text (m_organisation).text (identity.email);
        if (statement.step ())
        {
            username = statement.column_text (0);
            if (statement.step ())
                username.clear ();
            else
                linked = true;
        }
    }
    if (username.empty () && service->create_users)
    {
        /* An organisation that is full gets no more users this way either. */
        if (auto no_more {full ("users")})
            return std::unexpected (*no_more);
        /* An address that a user here has already is that user's: the new
         * one is neither named after it nor given it. */
        if (address)
        {
            Statement taken {m_impl->db,
                             "SELECT 1 FROM users"
                             " WHERE email <> '' AND lower (email) = lower (?1)"};
            taken.text (identity.email);
            address = !taken.step ();
        }
        username = name_for_new_user (
            address ? identity.email : std::string {},
            [this] (const std::string& name)
            {
                Statement statement {m_impl->db,
                                     "SELECT 1 FROM users WHERE username = ?1"};
                statement.text (name);
                return statement.step ();
            });
        std::string shown;
        for (unsigned char c : identity.name.substr (0, 200))
            if (c >= ' ' && c != 127)
                shown.push_back (static_cast<char> (c));
        /* Cut in the middle of a character, or never text at all. */
        while (!shown.empty () && !mail::valid_utf8 (shown) &&
               (static_cast<unsigned char> (shown.back ()) & 0x80))
            shown.pop_back ();
        if (!mail::valid_utf8 (shown))
            shown.clear ();
        /* An address that the service does not vouch for is not kept: it
         * could be somebody else's, who would be taken for this user by a
         * service that is believed. Neither is one that is another user's
         * here. */
        Statement {m_impl->db, "INSERT INTO users (username, display_name, state,"
                               " created_at, email, home_organisation)"
                               " VALUES (?1, ?2, 'active', ?3, ?4, ?5)"}
            .text (username).text (shown.empty () ? username : shown)
            .integer (m_impl->now ()).text (address ? identity.email : std::string {})
            .text (m_organisation).run ();
        Statement {m_impl->db, "INSERT INTO organisation_members (organisation_id,"
                               " username, administrator, created_at, created_by)"
                               " VALUES (?1, ?2, 0, ?3, ?4)"}
            .text (m_organisation).text (username).integer (m_impl->now ())
            .text (username).run ();
        Actor by {actor};
        by.name = username;
        m_impl->audit (m_organisation, by, "sign-in.user-created", "user", username, "",
                       json::serialize (json::object {{"service", identity.service}}));
        linked = created = true;
    }
    if (username.empty ())
        return std::unexpected (refused (
            "sign-in.no-user", "Nobody here is the one that the service names."));

    /* Who the service names is one of the organisation's own: a link that
     * was made before the user's home was another one lets nobody in. */
    auto user {m_impl->user (m_organisation, username)};
    if (!user || !user->member || user->guest)
        return std::unexpected (refused (
            "sign-in.no-user", "Nobody here is the one that the service names."));
    if (user->state == "disabled")
        return std::unexpected (refused ("sign-in.disabled", "The user is shut out."));
    Actor by {actor};
    by.name = username;
    if (linked)
    {
        Statement {m_impl->db,
                   "INSERT INTO identities (organisation_id, service, subject, username,"
                   " linked_at) VALUES (?1, ?2, ?3, ?4, ?5)"}
            .text (m_organisation).text (identity.service).text (identity.subject)
            .text (username).integer (m_impl->now ()).run ();
        if (!created)
            m_impl->audit (m_organisation, by, "sign-in.linked", "user", username, "",
                           json::serialize (
                               json::object {{"service", identity.service}}));
    }
    /* One who was invited and never chose a password signs in this way
     * from now. */
    if (user->state == "invited")
        Statement {m_impl->db, "UPDATE users SET state = 'active' WHERE username = ?1"}
            .text (username).run ();
    auto made {m_impl->begin_session (m_organisation, username, user_agent, by, true,
                                      "oidc", identity.service)};
    if (!made)
        return std::unexpected (made.error ());
    transaction.commit ();
    return SignedIn {std::move (*made), *at_home (username),
                     organisation_by (default_organisation (username))};
}

Result<SignedIn>
Store::sign_in_by_proxy (const std::string& username, const std::string& display_name,
                         const std::string& email, bool create,
                         const std::string& user_agent, const Actor& actor)
{
    const auto nobody {refused ("auth.proxy-no-user",
                                "Nobody here is the one that the proxy names.")};
    if (!valid_username (username))
        return std::unexpected (nobody);
    Transaction transaction {m_impl->db};
    Actor by {actor};
    by.name = username;
    auto user {m_impl->user (m_organisation, username)};
    if (!user)
    {
        if (!create || m_organisation.empty ())
            return std::unexpected (nobody);
        if (auto no_more {full ("users")})
            return std::unexpected (*no_more);
        /* A name is never given to someone else: not one that is somebody's
         * elsewhere either. */
        {
            Statement taken {m_impl->db, "SELECT 1 FROM users WHERE username = ?1"};
            taken.text (username);
            if (taken.step ())
                return std::unexpected (nobody);
        }
        std::string shown;
        for (unsigned char c : display_name.substr (0, 200))
            if (c >= ' ' && c != 127)
                shown.push_back (static_cast<char> (c));
        if (!mail::valid_utf8 (shown))
            shown.clear ();
        Statement {m_impl->db, "INSERT INTO users (username, display_name, state,"
                               " created_at, email, home_organisation)"
                               " VALUES (?1, ?2, 'active', ?3, ?4, ?5)"}
            .text (username).text (shown.empty () ? username : shown)
            .integer (m_impl->now ())
            .text (mail::valid_address (email) ? email : std::string {})
            .text (m_organisation).run ();
        Statement {m_impl->db, "INSERT INTO organisation_members (organisation_id,"
                               " username, administrator, created_at, created_by)"
                               " VALUES (?1, ?2, 0, ?3, ?4)"}
            .text (m_organisation).text (username).integer (m_impl->now ())
            .text (username).run ();
        m_impl->audit (m_organisation, by, "sign-in.user-created", "user", username, "",
                       json::serialize (json::object {{"proxy", true}}));
        user = m_impl->user (m_organisation, username);
    }
    if (!user || user->state == "disabled")
        return std::unexpected (refused ("auth.proxy-disabled", "The user is shut out."));
    /* One who was invited and never chose a password signs in this way
     * from now. */
    if (user->state == "invited")
        Statement {m_impl->db, "UPDATE users SET state = 'active' WHERE username = ?1"}
            .text (username).run ();
    auto made {m_impl->begin_session (m_organisation, username, user_agent, by, true,
                                      "proxy", "")};
    if (!made)
        return std::unexpected (made.error ());
    transaction.commit ();
    return SignedIn {std::move (*made), *at_home (username),
                     organisation_by (default_organisation (username))};
}

Result<SignedIn>
Store::sign_in_locally (const std::string& username, const std::string& user_agent,
                        const Actor& actor)
{
    Transaction transaction {m_impl->db};
    Actor by {actor};
    by.name = username;
    auto user {m_impl->user (m_organisation, username)};
    if (!user || user->state == "disabled")
        return std::unexpected (refused (
            "auth.credentials-invalid",
            "The user of this machine is not in the register. Has \"gcse-gateway "
            "init\" been run with profile = local?"));
    /* The user was made without a password and never chose one. */
    if (user->state == "invited")
        Statement {m_impl->db, "UPDATE users SET state = 'active' WHERE username = ?1"}
            .text (username).run ();
    auto made {m_impl->begin_session (m_organisation, username, user_agent, by, true,
                                      "local", "")};
    if (!made)
        return std::unexpected (made.error ());
    transaction.commit ();
    return SignedIn {std::move (*made), *at_home (username),
                     organisation_by (default_organisation (username))};
}

/* --- Mail ------------------------------------------------------------- */

namespace
{

const char* select_mail_account {
    "SELECT owner, host, port, security, username, sealed_password, from_name,"
    "       from_address, reply_to, signature, updated_at, updated_by"
    "  FROM mail_accounts WHERE organisation_id = ?1 AND owner = ?2"};

MailAccountRecord
read_mail_account (const Statement& row)
{
    MailAccountRecord account;
    account.owner = row.column_text (0);
    account.host = row.column_text (1);
    account.port = static_cast<int> (row.column_integer (2));
    account.security = row.column_text (3);
    account.username = row.column_text (4);
    account.sealed_password = row.column_text (5);
    account.from_name = row.column_text (6);
    account.from_address = row.column_text (7);
    account.reply_to = row.column_text (8);
    account.signature = row.column_text (9);
    account.updated_at = row.column_integer (10);
    account.updated_by = row.column_text (11);
    return account;
}

} // namespace

Result<MailAccountRecord>
Store::set_mail_account (const MailAccountRecord& account, bool keep_password,
                         const Actor& actor)
{
    Transaction transaction {m_impl->db};
    if (!account.owner.empty ())
    {
        Statement there {m_impl->db, "SELECT 1 FROM companies WHERE id = ?1 AND "
                                     "organisation_id = ?2 AND removed_at IS NULL"};
        there.text (account.owner).text (m_organisation);
        if (!there.step ())
            return std::unexpected (refused ("company.not-found", "There is no such company."));
    }
    std::string sealed {account.sealed_password};
    if (keep_password)
    {
        Statement before {m_impl->db, select_mail_account};
        before.text (m_organisation).text (account.owner);
        if (before.step ())
        {
            auto was {read_mail_account (before)};
            sealed = was.sealed_password;
            /* A password goes to the server that it was given for. Were it
             * kept when the server or the account changes, whoever may change
             * the account could point it at a server of their own and be told
             * the password there when it is tried. */
            if (!sealed.empty () &&
                (was.host != account.host || was.port != account.port ||
                 was.security != account.security || was.username != account.username))
                return std::unexpected (refused ("mail.password-required",
                                                 "The password is given again when the "
                                                 "server or the account changes.",
                                                 "password"));
        }
    }
    Statement {m_impl->db,
               "INSERT INTO mail_accounts (organisation_id, owner, host, port, security,"
               " username, sealed_password, from_name, from_address, reply_to, signature,"
               " updated_at, updated_by)"
               " VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13)"
               " ON CONFLICT (organisation_id, owner) DO UPDATE SET"
               "  host = excluded.host, port = excluded.port, security = excluded.security,"
               "  username = excluded.username, sealed_password = excluded.sealed_password,"
               "  from_name = excluded.from_name, from_address = excluded.from_address,"
               "  reply_to = excluded.reply_to, signature = excluded.signature,"
               "  updated_at = excluded.updated_at, updated_by = excluded.updated_by"}
        .text (m_organisation).text (account.owner).text (account.host)
        .integer (account.port).text (account.security).text (account.username)
        .text (sealed).text (account.from_name).text (account.from_address)
        .text (account.reply_to).text (account.signature).integer (m_impl->now ())
        .text (actor.name).run ();
    m_impl->audit (m_organisation, actor, "mail.account-set", "mail-account",
                   account.owner.empty () ? "server" : account.owner, account.owner,
                   json::serialize (json::object {
                       {"host", account.host},
                       {"port", account.port},
                       {"security", account.security},
                       {"from_address", account.from_address},
                       {"password", keep_password ? "kept"
                                    : sealed.empty () ? "none"
                                                      : "set"}}));
    transaction.commit ();
    return *mail_account (account.owner);
}

std::optional<MailAccountRecord>
Store::mail_account (const std::string& owner) const
{
    Statement statement {m_impl->db, select_mail_account};
    statement.text (m_organisation).text (owner);
    if (!statement.step ())
        return std::nullopt;
    return read_mail_account (statement);
}

Result<void>
Store::remove_mail_account (const std::string& owner, const Actor& actor)
{
    Transaction transaction {m_impl->db};
    Statement statement {m_impl->db, "DELETE FROM mail_accounts WHERE organisation_id = ?1 "
                                     "AND owner = ?2"};
    statement.text (m_organisation).text (owner).run ();
    if (m_impl->db->changes () == 0)
        return std::unexpected (refused ("mail.no-account", "There is no mail account to remove."));
    m_impl->audit (m_organisation, actor, "mail.account-removed", "mail-account",
                   owner.empty () ? "server" : owner, owner, "{}");
    transaction.commit ();
    return {};
}

int64_t
Store::record_mail (const SentMail& mail)
{
    json::array to;
    for (const auto& address : mail.to)
        to.emplace_back (address);
    json::array attachments;
    for (const auto& attached : mail.attachments)
        attachments.emplace_back (json::object {{"name", attached.name},
                                                {"size", attached.size},
                                                {"sha256", attached.sha256}});
    Statement row {m_impl->db,
                   "INSERT INTO mail_log (at, organisation_id, owner, kind, sender,"
                   " recipients, subject, attachments, sent, code, reply, message_id,"
                   " request_id, idempotency_key)"
                   " VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13, ?14)"
                   " RETURNING id"};
    row.integer (mail.at ? mail.at : m_impl->now ()).text (m_organisation)
        .text (mail.owner).text (mail.kind)
        .text (mail.sender).text (json::serialize (to)).text (mail.subject)
        .text (json::serialize (attachments)).integer (mail.sent ? 1 : 0).text (mail.code)
        .text (mail.reply).text (mail.message_id).text (mail.request_id)
        .text (mail.idempotency_key);
    return row.step () ? row.column_integer (0) : 0;
}

namespace
{

const char* sent_columns {
    "SELECT id, at, owner, kind, sender, recipients, subject, attachments, sent, code,"
    "       reply, message_id, request_id"
    "  FROM mail_log"};

SentMail
read_sent (const Statement& statement)
{
    SentMail mail;
    mail.id = statement.column_integer (0);
    mail.at = statement.column_integer (1);
    mail.owner = statement.column_text (2);
    mail.kind = statement.column_text (3);
    mail.sender = statement.column_text (4);
    for (const auto& address : json::parse (statement.column_text (5)).as_array ())
        mail.to.emplace_back (address.as_string ());
    mail.subject = statement.column_text (6);
    for (const auto& item : json::parse (statement.column_text (7)).as_array ())
    {
        const auto& attached {item.as_object ()};
        mail.attachments.push_back ({json::value_to<std::string> (attached.at ("name")),
                                     attached.at ("size").to_number<int64_t> (),
                                     json::value_to<std::string> (attached.at ("sha256"))});
    }
    mail.sent = statement.column_integer (8) != 0;
    mail.code = statement.column_text (9);
    mail.reply = statement.column_text (10);
    mail.message_id = statement.column_text (11);
    mail.request_id = statement.column_text (12);
    return mail;
}

} // namespace

std::vector<SentMail>
Store::sent_mail (const SentQuery& query) const
{
    std::vector<SentMail> all;
    const auto sql {std::string {sent_columns} +
                    " WHERE organisation_id = ?1 AND owner = ?2 AND (?3 = 0 OR id < ?3)"
                    " ORDER BY id DESC LIMIT ?4"};
    Statement statement {m_impl->db, sql.c_str ()};
    statement.text (m_organisation).text (query.owner).integer (query.before)
        .integer (std::clamp (query.limit, 1, 1000));
    while (statement.step ())
        all.push_back (read_sent (statement));
    return all;
}

std::optional<SentMail>
Store::sent_with_key (const std::string& owner, const std::string& key) const
{
    if (key.empty ())
        return std::nullopt;
    const auto sql {std::string {sent_columns} +
                    " WHERE organisation_id = ?1 AND owner = ?2"
                    "   AND idempotency_key = ?3 AND sent = 1"
                    " ORDER BY id DESC LIMIT 1"};
    Statement statement {m_impl->db, sql.c_str ()};
    statement.text (m_organisation).text (owner).text (key);
    if (!statement.step ())
        return std::nullopt;
    return read_sent (statement);
}

int64_t
Store::mail_count_since (const std::string& owner, int64_t since) const
{
    Statement statement {m_impl->db, "SELECT COUNT (*) FROM mail_log WHERE organisation_id = ?1"
                                     " AND owner = ?2 AND at >= ?3"};
    statement.text (m_organisation).text (owner).integer (since);
    return statement.step () ? statement.column_integer (0) : 0;
}

/* --- Registration ------------------------------------------------------ */

namespace
{

const char* select_registration {
    "SELECT id, organisation_name, username, display_name, email, state,"
    "       created_at, expires_at, confirmed_at, decided_at, decided_by,"
    "       organisation_id"
    "  FROM registrations"};

Registration
read_registration (const Statement& row)
{
    Registration found;
    found.id = row.column_text (0);
    found.organisation = row.column_text (1);
    found.username = row.column_text (2);
    found.display_name = row.column_text (3);
    found.email = row.column_text (4);
    found.state = row.column_text (5);
    found.created_at = row.column_integer (6);
    found.expires_at = row.column_integer (7);
    found.confirmed_at = row.column_integer (8);
    found.decided_at = row.column_integer (9);
    found.decided_by = row.column_text (10);
    found.organisation_id = row.column_text (11);
    return found;
}

/* The most requests that are kept without having been confirmed, from one
 * address in an hour, and to one e-mail address in a day. */
constexpr int64_t most_unconfirmed = 1000;
constexpr int64_t most_from_an_address = 5;
constexpr int64_t most_to_an_address = 3;

Failure
too_many_registrations ()
{
    return refused ("registration.limit",
                    "Too many have asked to register. Try again later.");
}

/* Whether the name is somebody's, or one that a confirmed request waits
 * with (@a but that one aside). */
bool
name_is_taken (Database* db, const std::string& username, const std::string& but = "")
{
    Statement user {db, "SELECT 1 FROM users WHERE username = ?1"};
    user.text (username);
    if (user.step ())
        return true;
    Statement waiting {db, "SELECT 1 FROM registrations WHERE username = ?1"
                           " AND state = 'waiting' AND id <> ?2"};
    waiting.text (username).text (but);
    return waiting.step ();
}

} // namespace

std::optional<Registration>
Store::registration (const std::string& id) const
{
    Statement statement {m_impl->db,
                         (std::string {select_registration} + " WHERE id = ?1").c_str ()};
    statement.text (id);
    if (id.empty () || !statement.step ())
        return std::nullopt;
    return read_registration (statement);
}

std::vector<Registration>
Store::registrations (bool all, int64_t limit) const
{
    std::vector<Registration> found;
    {
        Statement waiting {m_impl->db,
                           (std::string {select_registration} +
                            " WHERE state = 'waiting' ORDER BY confirmed_at, id"
                            " LIMIT ?1").c_str ()};
        waiting.integer (limit);
        while (waiting.step ())
            found.push_back (read_registration (waiting));
    }
    if (all && static_cast<int64_t> (found.size ()) < limit)
    {
        Statement decided {m_impl->db,
                           (std::string {select_registration} +
                            " WHERE state IN ('approved', 'refused')"
                            " ORDER BY decided_at DESC, id LIMIT ?1").c_str ()};
        decided.integer (limit - static_cast<int64_t> (found.size ()));
        while (decided.step ())
            found.push_back (read_registration (decided));
    }
    return found;
}

Result<std::pair<Registration, std::string>>
Store::request_registration (const NewRegistration& wanted, int64_t lifetime,
                             int64_t most_an_hour)
{
    if (!good_organisation_name (wanted.organisation))
        return std::unexpected (refused ("organisation.name-invalid",
                                         "The organisation needs a name, of at most 200 "
                                         "characters.",
                                         "organisation"));
    if (!valid_username (wanted.username))
        return std::unexpected (refused (
            "user.name-invalid",
            "A user name is 3 to 64 of a-z, 0-9, '.', '_', '@' and '-', and begins "
            "with a letter or a digit.",
            "username"));
    if (!wanted.display_name.empty () && !good_organisation_name (wanted.display_name))
        return std::unexpected (
            refused ("user.name-invalid", "The name is too long.", "display_name"));
    if (!mail::valid_address (wanted.email))
        return std::unexpected (refused (
            "user.email-invalid", "The e-mail address is not one: local@domain.", "email"));
    /* The two names are words of somebody who is not signed in, and they
     * are sent on under the server's name to an address that may be
     * somebody else's: no name is an address to follow. */
    for (const auto& [name, field] :
         {std::pair {&wanted.organisation, "organisation"},
          std::pair {&wanted.display_name, "display_name"}})
    {
        std::string plain;
        for (unsigned char c : *name)
            plain.push_back (static_cast<char> (std::tolower (c)));
        if (plain.find ("://") != std::string::npos ||
            plain.find ("www.") != std::string::npos)
            return std::unexpected (refused (
                field == std::string {"organisation"} ? "organisation.name-invalid"
                                                       : "user.name-invalid",
                "A name is not an address.", field));
    }

    Transaction transaction {m_impl->db};
    auto now {m_impl->now ()};
    /* What was never confirmed is nobody's, and is forgotten. */
    Statement {m_impl->db,
               "DELETE FROM registrations WHERE state = 'unconfirmed' AND expires_at < ?1"}
        .integer (now).run ();
    auto count {[this] (const char* where, const std::string& text, int64_t since)
                {
                    Statement statement {
                        m_impl->db, (std::string {"SELECT COUNT (*) FROM registrations "
                                                  "WHERE created_at >= ?1 AND "} +
                                     where).c_str ()};
                    statement.integer (since).text (text);
                    return statement.step () ? statement.column_integer (0) : 0;
                }};
    if (count ("?2 = ''", "", now - 3600) >= most_an_hour ||
        count ("state = 'unconfirmed' AND ?2 = ''", "", 0) >= most_unconfirmed ||
        (!wanted.address.empty () &&
         count ("address = ?2", wanted.address, now - 3600) >= most_from_an_address) ||
        count ("lower (email) = lower (?2)", wanted.email, now - 86400) >=
            most_to_an_address)
        return std::unexpected (too_many_registrations ());
    if (name_is_taken (m_impl->db, wanted.username))
        return std::unexpected (refused (
            "user.exists",
            "There is a user with that name already. A user name is never given "
            "to someone else.",
            "username"));

    auto id {random_hex (16)};
    auto token {random_hex (32)};
    Statement {m_impl->db,
               "INSERT INTO registrations (id, token_hash, organisation_name, username,"
               " display_name, email, address, state, created_at, expires_at)"
               " VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, 'unconfirmed', ?8, ?9)"}
        .text (id).text (token_hash (token)).text (wanted.organisation)
        .text (wanted.username)
        .text (wanted.display_name.empty () ? wanted.username : wanted.display_name)
        .text (wanted.email).text (wanted.address)
        .integer (now).integer (now + lifetime).run ();
    /* The address is not in the log: until it is confirmed it may be
     * anybody's. */
    Actor nobody;
    nobody.login = "registration";
    nobody.ip = wanted.address;
    m_impl->audit ("", nobody, "registration.asked", "registration", id, "",
                   json::serialize (json::object {{"organisation", wanted.organisation},
                                                  {"username", wanted.username}}));
    transaction.commit ();
    return std::pair {*registration (id), token};
}

namespace
{

json::object
about_registration (const Registration& asked)
{
    return json::object {{"organisation", asked.organisation},
                         {"username", asked.username}};
}

} // namespace

Result<Registered>
Store::confirm_registration (const std::string& token, bool approval,
                             const Quotas& quotas, const Actor& actor)
{
    const auto invalid {refused ("registration.invalid",
                                 "The link is not good: it has been used, is too old or "
                                 "is none.")};
    Transaction transaction {m_impl->db};
    std::optional<Registration> asked;
    {
        Statement statement {m_impl->db,
                             (std::string {select_registration} +
                              " WHERE token_hash = ?1 AND state = 'unconfirmed'"
                              " AND expires_at >= ?2").c_str ()};
        statement.text (token_hash (token)).integer (m_impl->now ());
        if (token.empty () || !statement.step ())
            return std::unexpected (invalid);
        asked = read_registration (statement);
    }
    /* The name may have become somebody's since it was asked for. */
    if (name_is_taken (m_impl->db, asked->username, asked->id))
        return std::unexpected (refused (
            "user.exists",
            "The user name has been taken since. Register again with another.",
            "username"));
    Statement {m_impl->db, "UPDATE registrations SET state = 'waiting', confirmed_at = ?1"
                           " WHERE id = ?2"}
        .integer (m_impl->now ()).text (asked->id).run ();
    Actor by {actor};
    by.name = asked->username;
    m_impl->audit ("", by, "registration.confirmed", "registration", asked->id, "",
                   json::serialize (about_registration (*asked)));
    if (approval)
    {
        transaction.commit ();
        return Registered {*registration (asked->id), std::nullopt};
    }
    auto made {decide_registration (asked->id, true, quotas, by)};
    if (!made)
        return made;
    transaction.commit ();
    return made;
}

Result<Registered>
Store::decide_registration (const std::string& id, bool approve, const Quotas& quotas,
                            const Actor& actor)
{
    Transaction transaction {m_impl->db};
    auto asked {registration (id)};
    if (!asked || asked->state == "unconfirmed")
        return std::unexpected (
            refused ("registration.not-found", "There is no such registration."));
    if (asked->state != "waiting")
        return std::unexpected (
            refused ("registration.decided", "The registration has been decided."));
    std::optional<PasswordLink> link;
    std::string organisation_id;
    if (approve)
    {
        /* What the owner would have made by hand: an organisation, and a
         * user with it as home who is its administrator. */
        auto organisation {add_organisation (asked->organisation, "", actor, quotas)};
        if (!organisation)
            return std::unexpected (organisation.error ());
        organisation_id = organisation->id;
        auto before {m_organisation};
        enter (organisation_id);
        auto user {create_user (asked->username, asked->display_name, true, actor,
                                asked->email)};
        Result<PasswordLink> made {std::unexpected (Failure {})};
        if (user)
            made = create_password_link (asked->username, actor);
        enter (before);
        if (!user)
            return std::unexpected (user.error ());
        if (!made)
            return std::unexpected (made.error ());
        link = *made;
    }
    Statement {m_impl->db,
               "UPDATE registrations SET state = ?1, decided_at = ?2, decided_by = ?3,"
               " organisation_id = ?4 WHERE id = ?5"}
        .text (approve ? "approved" : "refused").integer (m_impl->now ())
        .text (actor.name).text (organisation_id).text (id).run ();
    m_impl->audit ("", actor, approve ? "registration.approved" : "registration.refused",
                   "registration", id, "", json::serialize (about_registration (*asked)));
    transaction.commit ();
    return Registered {*registration (id), link};
}

/* --- The log ---------------------------------------------------------- */

void
Store::audit (const Actor& actor, const std::string& action,
              const std::string& target_type, const std::string& target,
              const std::string& company, const std::string& detail)
{
    m_impl->audit (m_organisation, actor, action, target_type, target, company,
                   detail);
}

std::vector<AuditEntry>
Store::audit_log (const AuditQuery& query) const
{
    std::vector<AuditEntry> entries;
    Statement statement {
        m_impl->db,
        "SELECT id, at, actor, action, target_type, target,"
        "       COALESCE (company_id, ''), detail, request_id, ip, login"
        "  FROM audit_log"
        " WHERE organisation_id = ?1"
        "   AND (?2 = '' OR company_id = ?2)"
        "   AND (?3 = 0 OR id < ?3)"
        " ORDER BY id DESC LIMIT ?4"};
    statement.text (m_organisation).text (query.company).integer (query.before)
        .integer (std::clamp (query.limit, 1, 1000));
    while (statement.step ())
    {
        AuditEntry entry;
        entry.id = statement.column_integer (0);
        entry.at = statement.column_integer (1);
        entry.actor = statement.column_text (2);
        entry.action = statement.column_text (3);
        entry.target_type = statement.column_text (4);
        entry.target = statement.column_text (5);
        entry.company = statement.column_text (6);
        entry.detail = statement.column_text (7);
        entry.request_id = statement.column_text (8);
        entry.ip = statement.column_text (9);
        entry.login = statement.column_text (10);
        entries.push_back (std::move (entry));
    }
    return entries;
}

} // namespace gcse::gateway
