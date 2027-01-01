// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file store.hpp
 *  @brief The control database: who the users are, what they may do and
 *  which companies there are. SQLite, with all of its SQL in store.cpp.
 *
 *  Nothing of a company's books is here, and nothing that could open
 *  them: where a company is stored is a kind and a name, and the
 *  address is put together when its book host is started. No secret is
 *  kept as it is: passwords as argon2id, tokens as checksums.
 *  Design: docs/design/11-gateway.md, sections 3 and 4.
 *
 *  A Store belongs to one thread. Another process may have the same
 *  database open (the commands of gcse-gateway while the gateway runs):
 *  every change is one transaction.
 */

#ifndef GCSE_GATEWAY_STORE_HPP
#define GCSE_GATEWAY_STORE_HPP

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace gcse::gateway
{

/** Why something was not done: a stable code as the API has them, a text
 *  for people, and the field of the request that it is about. */
struct Failure
{
    std::string code;
    std::string detail;
    std::string field;
};

template <typename T> using Result = std::expected<T, Failure>;

/** Seconds since 1970. Given to the store so that tests can move time. */
using Clock = std::function<int64_t ()>;

/** Who does something, for the log: the user (or "cli:NAME" for a
 *  command run on the server), how they showed who they are, and the
 *  request it was done in. */
struct Actor
{
    std::string name;
    /** "browser", "key", "cli", "link", "oidc", "proxy", "device" or "local";
     *  empty for the gateway itself. */
    std::string login;
    std::string request_id;
    std::string ip;
};

struct User
{
    std::string username;
    std::string display_name;
    std::string state;      ///< "invited" (no password yet), "active", "disabled".
    bool administrator = false; ///< Of the organisation that is asked in.
    /** The organisation that looks after the account: its id. */
    std::string home;
    /** Seen from the organisation that is asked in: one that it has let
     *  in from another organisation, */
    bool guest = false;
    /** who has not said yes yet. Of such a one the organisation is told
     *  nothing but the name. */
    bool pending = false;
    /** What such a one is asked in as. It is nothing that they are: only
     *  @a administrator says who is an administrator. */
    bool asked_as_administrator = false;
    /** Whether the user is a member of the organisation that is asked in
     *  at all (a guest who has not said yes is not). */
    bool member = false;
    bool server_owner = false;  ///< Looks after the organisations of the server.
    int64_t auth_version = 1;   ///< Raised when the password or the state changes.
    int64_t created_at = 0;
    int64_t last_login_at = 0;  ///< 0: never.
    std::string email;          ///< Where an invitation can be sent; empty for none.
    bool two_factor = false;    ///< Signing in with the password takes a code too.
    /** The sign-in services that the user is linked to, by their ids. */
    std::vector<std::string> sign_in_services;
};

/** A user's second factor: one-time codes from an app (design 22,
 *  section 2). The secrets are sealed with the server's key before they
 *  get here, and the recovery codes are hashed with it. */
struct SecondFactor
{
    bool on = false;
    int64_t since = 0;
    std::string sealed_secret;  ///< Empty when it is off.
    /** The step of the last code that was accepted: a code is taken once. */
    int64_t last_step = 0;
    int64_t recovery_left = 0;  ///< Recovery codes that have not been used.
    /** A secret that has been shown and not yet proved, and until when it
     *  can be. */
    std::string sealed_pending;
    int64_t pending_until = 0;
};

struct UserChange
{
    std::optional<std::string> display_name;
    std::optional<bool> disabled;
    std::optional<bool> administrator;
    std::optional<std::string> email; ///< Empty takes the address away.
};

/** An organisation: those who share companies, users and a log. Design 24,
 *  section 2. */
/** The most that an organisation may have; nothing is no limit. */
struct Quotas
{
    std::optional<int64_t> companies;
    std::optional<int64_t> users;
    std::optional<int64_t> storage;  ///< Bytes.
    std::optional<int64_t> mail;     ///< Messages in an hour.
};

/** What an organisation has of what its quotas are about. */
struct Usage
{
    int64_t companies = 0; ///< That are not removed.
    int64_t users = 0;     ///< On its list: members, and those asked in.
    int64_t stored = 0;    ///< Bytes, as its companies were last measured.
    /** When the company that was measured longest ago was; 0 if one of
     *  them never was. */
    int64_t measured_at = 0;
    int64_t mail = 0;      ///< Messages in the last hour.
};

struct Organisation
{
    std::string id;
    /** Its short name, in the address of its sign-in page: 2 to 40 of a-z,
     *  0-9 and '-'. */
    std::string slug;
    std::string name;
    std::string state = "active"; ///< "active" or "suspended".
    int64_t created_at = 0;
    bool two_factor_required = false;
    int64_t companies = 0;      ///< That are not removed.
    int64_t users = 0;          ///< Members, the guests that said yes among them.
    Quotas quotas;
};

struct OrganisationChange
{
    std::optional<std::string> name;
    std::optional<std::string> slug;
    std::optional<bool> suspended;
    /** Each quota that is named is set, to a number or to no limit. */
    std::optional<std::optional<int64_t>> companies;
    std::optional<std::optional<int64_t>> users;
    std::optional<std::optional<int64_t>> storage;
    std::optional<std::optional<int64_t>> mail;
};

/** Somebody who asks for an organisation of their own (design 24,
 *  section 3.2). */
struct NewRegistration
{
    std::string organisation;   ///< The name that the organisation is to have.
    std::string username;
    std::string display_name;
    std::string email;
    std::string address;        ///< Where the request came from, if known.
};

struct Registration
{
    std::string id;
    std::string organisation;
    std::string username;
    std::string display_name;
    std::string email;
    /** "unconfirmed" (the link has not been followed), "waiting" (for the
     *  server's owner), "approved" or "refused". */
    std::string state;
    int64_t created_at = 0;
    int64_t expires_at = 0;
    int64_t confirmed_at = 0;
    int64_t decided_at = 0;
    std::string decided_by;
    std::string organisation_id; ///< What it became, once approved.
};

/** An organisation as a user belongs to it. */
struct Belonging
{
    Organisation organisation;
    bool administrator = false;
    bool home = false;      ///< It is the one that looks after the account.
    bool pending = false;   ///< The user is asked in and has not answered.
    std::string asked_by;   ///< Who asked them in, if somebody did.
};

/** Whether @a slug can be an organisation's short name: 2 to 40 of a-z,
 *  0-9 and '-', beginning and ending with a letter or a digit, and not
 *  something that could be taken for an id (32 hexadecimal digits). */
bool valid_organisation_slug (const std::string& slug);
/** Whether @a text can name an organisation in a request: its short name
 *  or its id. */
bool names_organisation (const std::string& text);
/** A short name made out of a name: what of it is letters and digits, in
 *  lower case, with '-' between; "organisation" if nothing is. */
std::string organisation_slug_of (const std::string& name);

/** A link to choose a password with. The token is given once, here; what
 *  is stored is its checksum. */
struct PasswordLink
{
    std::string token;
    int64_t expires_at = 0;
};

/** What became of a registration that was confirmed or decided: with an
 *  organisation made, the link that its administrator chooses a password
 *  with. */
struct Registered
{
    Registration registration;
    std::optional<PasswordLink> link;
};

struct AuditEntry
{
    int64_t id = 0;
    int64_t at = 0;
    std::string actor;
    std::string action;      ///< "user.created", "login.failed", ...
    std::string target_type; ///< "user", "company", "key", ... or empty.
    std::string target;
    std::string company;     ///< The company it is about; empty if none.
    std::string detail;      ///< A JSON object, never with a secret in it.
    std::string request_id;
    std::string ip;
    std::string login;
};

struct AuditQuery
{
    std::string company;    ///< Only what is about this company; empty for all.
    int limit = 100;        ///< 1 to 1000.
    int64_t before = 0;     ///< Only entries with a lower id; 0 from the latest.
};

/** A company in the register. Where its books are is a kind and a name:
 *  the address is put together when its book host is started, so that
 *  the password of a database is never kept here. */
struct CompanyRecord
{
    std::string id;           ///< The id of the books, as the book host says it.
    std::string organisation; ///< The id of the organisation that it belongs to.
    std::string slug;         ///< Its name on disk: directory, socket. Random.
    std::string name;
    std::string organisation_number;
    std::string language;     ///< The book host runs in the company's language.
    std::string timezone;
    std::string storage_kind; ///< "sqlite" or "postgres".
    std::string storage_name; ///< The file in the company's directory, or the database.
    /** The role that the company's database is reached as, when it has one
     *  of its own; empty for a file, and for a database that is reached as
     *  the gateway's role. */
    std::string storage_role;
    std::string state = "active"; ///< "active" or "disabled".
    /** Whether its book host was stopped in good order the last time. */
    bool clean_stop = true;
    int64_t last_load_ms = 0; ///< How long it took to get ready; 0 if not known.
    int64_t created_at = 0;
    std::string created_by;
    int64_t removed_at = 0;   ///< When it was removed; 0 for one that is not.
    std::string removed_by;
};

/** A user's role in a company. */
struct Membership
{
    std::string username;
    std::string display_name;
    std::string company;
    std::string role;       ///< "administrator", "accountant", "clerk", "reader".
    int64_t created_at = 0;
};

/** A company as a user reaches it. */
struct Reach
{
    CompanyRecord company;
    std::string role;
};

/** A key to the API. What is stored of it lets nobody in. */
struct ApiKey
{
    std::string id;         ///< The public part: names the key.
    std::string username;
    std::string name;       ///< What its owner calls it.
    std::string organisation; ///< The organisation that it is for: its id.
    std::string company;    ///< The only company it reaches; empty for all of the owner's.
    std::string role_cap;   ///< The most it may do there; empty for what the owner may.
    int64_t created_at = 0;
    int64_t expires_at = 0; ///< 0: it does not.
    int64_t last_used_at = 0;
    int64_t revoked_at = 0;
};

/** A key that was just made, with the text that is shown once and is the
 *  key itself: "gcse_ID_SECRET". */
struct NewApiKey
{
    ApiKey key;
    std::string token;
};

/** Who a key lets in. */
struct KeyHolder
{
    User user;
    ApiKey key;
};

/** A browser that is signed in. What is stored of it lets nobody in. */
struct Session
{
    std::string handle;     ///< Names the session, to its user; opens nothing.
    std::string username;
    int64_t created_at = 0;
    int64_t last_seen_at = 0; ///< To the minute.
    int64_t expires_at = 0;
    std::string user_agent;
    /** How its user showed who they are: "password", "oidc" for a sign-in
     *  service, "proxy" for a reverse proxy, "device" for a program
     *  that they let in with a code, or "local" on a person's own
     *  machine. */
    std::string via = "password";
};

/** A session that was just begun, with the value of its cookie: given
 *  once, here. */
struct NewSession
{
    Session session;
    std::string token;
};

/** Who a session's cookie lets in. */
struct SessionHolder
{
    User user;
    Session session;
};

/** A program that has asked to be let in with a code (design 22,
 *  section 5): its user reads the short code to a browser that is signed
 *  in, and says yes or no there. */
struct DeviceRequest
{
    std::string user_code;  ///< What the user types: "BCDF-GHJK".
    std::string name;       ///< What the program calls itself.
    std::string address;    ///< Where it asked from, if that is known.
    int64_t created_at = 0;
    int64_t expires_at = 0;
};

/** A request that was just made, with the code that only the program
 *  has: given once, here. */
struct NewDeviceRequest
{
    DeviceRequest request;
    std::string device_code;
};

/** What a program is told when it asks how its request has gone. */
struct DeviceAnswer
{
    /** "pending", "slow-down" (it asks too often), "denied", "approved",
     *  or "unknown" for a code that is none, too old or used. */
    std::string state = "unknown";
    /** With "approved": the session, with the token that lets the program
     *  in; given once, here. */
    std::optional<NewSession> made;
    std::string display_name;
};

/** A sign-in service (OpenID Connect) that the organisation's users can
 *  sign in through. The client secret is kept sealed (secrets.hpp) and
 *  never leaves the gateway. Design 22, section 3. */
struct SignInService
{
    std::string id;            ///< In its addresses; never changed.
    std::string name;          ///< What its button says.
    std::string issuer;
    std::string client_id;
    std::string sealed_secret;
    /** An e-mail address that the service says is verified finds a user
     *  here. */
    bool trust_email = false;
    /** One that the service knows and this server does not becomes a
     *  user here, without roles. */
    bool create_users = false;
    bool enabled = true;
    int64_t created_at = 0;
    int64_t users = 0;         ///< How many users are linked to it.
};

struct SignInServiceChange
{
    std::optional<std::string> name;
    std::optional<std::string> issuer;
    std::optional<std::string> client_id;
    std::optional<std::string> sealed_secret;
    std::optional<bool> trust_email;
    std::optional<bool> create_users;
    std::optional<bool> enabled;
};

/** Who a sign-in service says somebody is, once its token has been
 *  checked. */
struct Identity
{
    std::string service;
    std::string subject;
    std::string email;          ///< Empty if the service gave none.
    bool email_verified = false;
    std::string name;           ///< Empty if the service gave none.
};

/** A session that was begun through a sign-in service. */
struct SignedIn
{
    NewSession made;
    User user;  ///< As Store::at_home() gives them.
    /** The organisation that they are in when a request does not say. */
    std::optional<Organisation> organisation;
};

/** Whether @a id can name a sign-in service: 2 to 32 of a-z, 0-9 and
 *  '-', beginning and ending with a letter or a digit. */
bool valid_service_id (const std::string& id);

/** Where a company's messages, or the server's invitations, are handed
 *  in. The password is kept sealed (secrets.hpp) and never leaves the
 *  gateway. Design 15, section 7. */
struct MailAccountRecord
{
    std::string owner;           ///< The company's id; empty for the server's account.
    std::string host;
    int port = 587;
    std::string security = "starttls"; ///< "starttls" or "tls".
    std::string username;
    std::string sealed_password; ///< Empty: there is none.
    std::string from_name;
    std::string from_address;
    std::string reply_to;
    std::string signature;
    int64_t updated_at = 0;
    std::string updated_by;
};

/** A message that was handed to a server, or tried to be: what the log of
 *  what was sent keeps. The message itself is not kept. */
struct SentMail
{
    struct Attached
    {
        std::string name;
        int64_t size = 0;
        std::string sha256;
    };
    int64_t id = 0;
    int64_t at = 0;
    std::string owner;           ///< The account's: the company's id, or empty.
    std::string kind = "message"; ///< "message", "test" or "invitation".
    std::string sender;          ///< Who sent it: a user, or "cli:NAME".
    std::vector<std::string> to;
    std::string subject;
    std::vector<Attached> attachments;
    bool sent = false;
    std::string code;            ///< Why it was not sent (mail::Outcome).
    std::string reply;           ///< What the server said last.
    std::string message_id;
    std::string request_id;
    /** The caller's Idempotency-Key, with the user's name before it;
     *  empty for none. Never given out. */
    std::string idempotency_key;
};

struct SentQuery
{
    std::string owner;      ///< The company's id; empty for the server's account.
    int limit = 100;        ///< 1 to 1000.
    int64_t before = 0;     ///< Only entries with a lower id; 0 from the latest.
};

/** What a stream of events was opened with: asked about now and then, for
 *  as long as the stream is open. */
struct Listening
{
    std::string username;
    std::string session;    ///< The handle of the session, or empty.
    std::string key;        ///< The id of the key, or empty.
    std::string company;
};

/** A user name that is taken: 3 to 64 of [a-z0-9._@-], beginning with a
 *  letter or a digit. It is the signature in the processing history of
 *  the books, so it is never changed and never given to someone else. */
bool valid_username (const std::string& name);

class Store
{
public:
    /** How long a link to choose a password is good for. */
    static constexpr int64_t link_lifetime = 72 * 3600;

    /** Make a new database at @a path, with one organisation, whose short
     *  name is @a slug or is made out of its name. Refused if there is
     *  something at the path already. The path is that of a file of SQLite
     *  or the location of a database in PostgreSQL (database.hpp); that
     *  database is there already, and is refused if it has an organisation. */
    static Result<std::unique_ptr<Store>> create (const std::string& path,
                                                  const std::string& organisation,
                                                  Clock clock = nullptr,
                                                  const std::string& slug = "");
    /** Open the database at @a path, and bring it to the version of this
     *  program if it is of an older one. */
    static Result<std::unique_ptr<Store>> open (const std::string& path,
                                                Clock clock = nullptr);
    /** Copy a whole control database to a place that has none: from a
     *  file to a server, or back. The place it came from is left as it is.
     *  Gives how many rows there were. */
    static Result<int64_t> copy (const std::string& from, const std::string& to);
    ~Store ();
    Store (const Store&) = delete;
    Store& operator= (const Store&) = delete;

    /* --- Organisations ------------------------------------------------- */

    /** The organisation that is asked in: its id, or empty for none. What
     *  belongs to an organisation (companies, members, sign-in services,
     *  the log) is answered for this one alone; in none, nothing of any
     *  organisation is found, and nothing can be added to one. open()
     *  enters the organisation if there is one and no more. Design 24,
     *  section 2.3. */
    const std::string& organisation () const { return m_organisation; }
    std::string organisation_name () const;
    /** Ask in @a id from now, or in none with an empty id. That it is an
     *  organisation, and one that the caller may ask in, is for whoever
     *  calls to have seen to. */
    void enter (const std::string& id) { m_organisation = id; }

    /** Every organisation of the server, by name. */
    std::vector<Organisation> organisations () const;
    /** By its id or its short name; nothing if there is none. With
     *  @a short_name_only, by the short name alone: the name that is meant
     *  to be known outside, for one who is not signed in. */
    std::optional<Organisation> organisation_by (const std::string& id_or_slug,
                                                 bool short_name_only = false) const;
    /** The one that is asked in. */
    std::optional<Organisation> this_organisation () const;
    /** A new organisation, without members. With an empty @a slug the
     *  short name is made out of the name. Written in the server's log. */
    Result<Organisation> add_organisation (const std::string& name,
                                           const std::string& slug,
                                           const Actor& actor,
                                           const Quotas& quotas = {});
    /** What the organisation that is asked in has of what its quotas are
     *  about; @a now is the time that the last hour of mail is counted
     *  back from (0 for the store's clock). */
    Usage usage () const;
    Usage usage_of (const std::string& organisation) const;
    /** Why the organisation that is asked in takes no more of @a what
     *  ("companies", "users", "storage"); nothing if it does. */
    std::optional<Failure> full (const std::string& what) const;
    /** Whether the organisation has sent as much mail in an hour as it
     *  may, @a on_way messages that are being sent counted too. */
    bool mail_spent (int64_t on_way = 0) const;
    /** Change an organisation by its id, as the server's owner does:
     *  written in the server's log and in the organisation's. One that is
     *  suspended lets nobody in: the sessions of its users are not
     *  touched, since they may be guests elsewhere. */
    Result<Organisation> change_organisation (const std::string& id,
                                              const OrganisationChange& change,
                                              const Actor& actor);
    /** The organisation that is asked in gets another name, from one of
     *  its administrators. */
    Result<Organisation> rename_organisation (const std::string& name,
                                              const Actor& actor);
    /** The organisations that the user is a member of or is asked into,
     *  the home organisation first. */
    std::vector<Belonging> organisations_of (const std::string& username) const;
    /** The organisation that a request of the user's is in when nothing
     *  says which: the home organisation if they are a member of it, else
     *  the first that they are a member of; empty for none. */
    std::string default_organisation (const std::string& username) const;
    /** The organisation that the company belongs to; empty if there is no
     *  such company (any more). Asks in no organisation. */
    std::string organisation_of_company (const std::string& company) const;
    /** Every company of the server that is not removed, with whether its
     *  organisation lets anybody in: what the gateway runs book hosts
     *  for. */
    struct Hosted
    {
        CompanyRecord company;
        bool suspended = false;
    };
    std::vector<Hosted> all_companies () const;

    /** Ask a user of another organisation into the one that is asked in.
     *  They are no member until they have said yes. Refused with
     *  "user.not-found", or "user.exists" for one who is a member or is
     *  asked already. */
    Result<User> invite_guest (const std::string& username, bool administrator,
                               const Actor& actor);
    /** The user answers the organisation that asked them in. */
    Result<void> answer_invitation (const std::string& username,
                                    const std::string& organisation, bool yes,
                                    const Actor& actor);
    /** A guest is a member of the organisation no more: their roles in its
     *  companies go, and their keys for it open nothing. Refused for a
     *  user whose home it is ("user.home"), and for the last administrator.
     *  @a organisation is its id; whoever calls has seen to that the actor
     *  is the guest or an administrator of it. The companies that the user
     *  had a role in are given back. */
    Result<std::vector<std::string>> end_membership (const std::string& username,
                                                     const std::string& organisation,
                                                     const Actor& actor);
    /** Whether the user looks after the organisations of the server. Set
     *  on the server itself, never through the API. */
    Result<void> set_server_owner (const std::string& username, bool owner,
                                   const Actor& actor);
    /** Whether any organisation that the user is a member of asks for a
     *  second factor. */
    bool two_factor_asked_of (const std::string& username) const;

    /** A secret of the gateway's own, made when the database was: by
     *  name, 64 hexadecimal digits. "csrf" is the key that the values
     *  against cross-site requests are derived with. */
    std::string secret (const std::string& name) const;

    /** The time as the store has it: seconds since 1970. */
    int64_t now () const;

    /* --- Users --------------------------------------------------------- */

    /** A new user, without a password: they choose one with a link. The
     *  organisation that is asked in is their home. */
    Result<User> create_user (const std::string& username,
                              const std::string& display_name, bool administrator,
                              const Actor& actor, const std::string& email = "");
    /** A member of the organisation that is asked in, or one who is asked
     *  into it; nothing for anybody else, whoever they are elsewhere. */
    std::optional<User> user (const std::string& username) const;
    /** The members of the organisation that is asked in, and those who
     *  are asked into it. */
    std::vector<User> users () const;
    /** The account by its name, whatever organisation is asked in: for
     *  finding out who somebody is, never for showing them to an
     *  organisation. */
    std::optional<User> account (const std::string& username) const;
    /** The user as the organisation that default_organisation() gives
     *  sees them: who a session is when no request has said where yet. */
    std::optional<User> at_home (const std::string& username) const;
    /** Change the name, the state or whether the user is an
     *  administrator of the organisation. The last administrator that is
     *  active cannot be disabled or made an ordinary user. The name, the
     *  address and the state are the account's, and the home organisation's
     *  alone to change ("user.guest"). */
    Result<User> update_user (const std::string& username, const UserChange& change,
                              const Actor& actor);

    /** The stored form of the user's password, if they are active and
     *  have one: what a login is verified against. */
    std::optional<std::string> password_hash (const std::string& username) const;
    /** Store a new password for a user who has shown the old one. Every
     *  session of theirs ends, and no link to choose a password with is
     *  good any more. */
    Result<void> set_password (const std::string& username, const std::string& hash,
                               const Actor& actor);
    /** The password is the same, stored with the cost of today. */
    void rehash_password (const std::string& username, const std::string& hash);
    void record_login (const std::string& username);

    /* --- Links to choose a password with ------------------------------- */

    /** A new link for the user; the ones they had are no longer good. */
    Result<PasswordLink> create_password_link (const std::string& username,
                                               const Actor& actor);
    /** Whose link the token is, if it is good: asked before the password
     *  is hashed, which takes its time. Changes nothing. */
    std::optional<std::string> password_link_user (const std::string& token) const;
    /** Use the link: the password is stored, the user is active, their
     *  sessions end and the link is used up. Gives the user name. */
    Result<std::string> use_password_link (const std::string& token,
                                           const std::string& hash,
                                           const Actor& actor);

    /* --- Companies ----------------------------------------------------- */

    /** Enter a company whose books have been made. With @a key, a later
     *  try to make a company with the same key finds this one. With
     *  @a administrator, that user becomes its administrator. A company
     *  that was removed comes back, without the members it had. */
    Result<CompanyRecord> add_company (const CompanyRecord& company,
                                       const std::string& key,
                                       const std::string& administrator,
                                       const Actor& actor);
    /** Take the company out of what anyone reaches: its members are no
     *  longer that, its keys are revoked, its mail account is forgotten.
     *  Its place in the register and the log stay. The company as it was
     *  is returned, with when it was removed. */
    Result<CompanyRecord> remove_company (const std::string& id, const Actor& actor);
    /** Those that were removed, the first one first. */
    std::vector<CompanyRecord> removed_companies () const;
    /** The companies there are. One that was removed is not among them,
     *  and is not found by its id or key. */
    std::vector<CompanyRecord> companies () const;
    std::optional<CompanyRecord> company (const std::string& id) const;
    std::optional<CompanyRecord> company_by_key (const std::string& key) const;
    /** Whether the company's book host is running (false) or was stopped
     *  in good order (true). */
    void set_clean_stop (const std::string& id, bool clean);
    void set_load_time (const std::string& id, int64_t milliseconds);
    /** How much the company's books and documents take, as it was just
     *  measured: of a company in any organisation. */
    void set_stored (const std::string& id, int64_t bytes);
    /** Every company that is not removed, in every organisation: what is
     *  measured. */
    std::vector<CompanyRecord> companies_everywhere () const;

    /* --- Who may do what in a company ---------------------------------- */

    /** Give the user a role in the company, or another one than they
     *  had. */
    Result<Membership> set_member (const std::string& company,
                                   const std::string& username,
                                   const std::string& role, const Actor& actor);
    Result<void> remove_member (const std::string& company,
                                const std::string& username, const Actor& actor);
    std::vector<Membership> members (const std::string& company) const;
    /** The user's role in the company; nothing if they have none. */
    std::optional<std::string> member_role (const std::string& username,
                                            const std::string& company) const;
    /** The companies that the user has a role in, by name, in every
     *  organisation that they are a member of and that is not suspended. */
    std::vector<Reach> companies_of (const std::string& username) const;

    /* --- Keys to the API ----------------------------------------------- */

    /** A new key for the user. With @a company it reaches that company
     *  alone; with @a role_cap it may do no more there than that role. */
    Result<NewApiKey> create_api_key (const std::string& username,
                                      const std::string& name,
                                      const std::string& company,
                                      const std::string& role_cap,
                                      int64_t expires_at, const Actor& actor);
    std::vector<ApiKey> api_keys (const std::string& username) const;
    Result<void> revoke_api_key (const std::string& username,
                                 const std::string& key_id, const Actor& actor);
    /** Who the key lets in, if it is a key that is good and its owner can
     *  log in. That it was used is noted, at most once a minute. */
    std::optional<KeyHolder> api_key_holder (const std::string& token);

    /* --- Browsers that are signed in ----------------------------------- */

    /** A session ends when nothing has been asked with it for so long, */
    static constexpr int64_t session_idle = 12 * 3600;
    /** and however much it is used, after so long. */
    static constexpr int64_t session_longest = 30 * 24 * 3600;
    /** A user has at most so many at a time: the oldest give way. */
    static constexpr int sessions_per_user = 50;

    /** Begin a session for a user whose password has just been verified.
     *  Refused if the user is not one who can log in (any more). That
     *  they logged in is noted and logged, unless @a logged_in is false:
     *  then the session goes on from one that ended with a password. */
    Result<NewSession> create_session (const std::string& username,
                                       const std::string& user_agent,
                                       const Actor& actor, bool logged_in = true,
                                       const std::string& via = "password");

    /* --- Sign-in services ---------------------------------------------- */

    /** An organisation has at most so many. */
    static constexpr int most_sign_in_services = 10;

    /** Add a service. Refused if the id is taken or is none, a text is
     *  empty or too long, or there are too many. */
    Result<SignInService> add_sign_in_service (const SignInService& service,
                                               const Actor& actor);
    /** Change what is given. A new issuer takes a new secret: the old one
     *  is never sent to another server. A service that is turned off, or
     *  is another issuer's from now, ends the sessions that were begun
     *  through it: their handles are put in @a ended. With another issuer
     *  the links of its users are taken away too: who they are there is
     *  not for the old issuer to have said. */
    Result<SignInService> change_sign_in_service (const std::string& id,
                                                  const SignInServiceChange& change,
                                                  const Actor& actor,
                                                  std::vector<std::string>* ended = nullptr);
    /** Take the service away, with the links of its users. The sessions
     *  that were begun through it end, and are given back by their
     *  handles. */
    Result<std::vector<std::string>> remove_sign_in_service (const std::string& id,
                                                             const Actor& actor);
    /** By name. */
    std::vector<SignInService> sign_in_services () const;
    std::optional<SignInService> sign_in_service (const std::string& id) const;
    /** The services that the user is linked to, by their ids. */
    std::vector<std::string> identities_of (const std::string& username) const;
    /** Take the user's link to the service away. Their sessions that
     *  were begun through it end, and are given back by their handles. */
    Result<std::vector<std::string>> unlink_identity (const std::string& username,
                                                      const std::string& service,
                                                      const Actor& actor);
    /** Begin a session for whoever the service says it is (design 22,
     *  section 3.4): the user that the identity is linked to; else, if
     *  the service's addresses are believed and it says that the address
     *  is verified, the one user with that address, who is linked from
     *  now; else, if the service makes users, a new one without roles.
     *  Refused with "sign-in.unavailable" (no such service, or it is
     *  off), "sign-in.no-user" or "sign-in.disabled". */
    Result<SignedIn> sign_in_through (const Identity& identity,
                                      const std::string& user_agent,
                                      const Actor& actor);
    /** Begin a session for the user that a reverse proxy has signed in
     *  (design 22, section 4). Whether the proxy is one that is believed
     *  is for the caller to have settled. @a username is what the proxy
     *  said, in lower case. With @a create a user who is not there is
     *  made, without a role in any company, with @a display_name and
     *  @a email if they are ones that can be kept. Refused with
     *  "auth.proxy-no-user" or "auth.proxy-disabled". */
    Result<SignedIn> sign_in_by_proxy (const std::string& username,
                                       const std::string& display_name,
                                       const std::string& email, bool create,
                                       const std::string& user_agent,
                                       const Actor& actor);
    /** Begin a session for the one user of a person's own machine
     *  (profile = local), who has no password and is asked for none:
     *  that the browser is theirs was shown by the code that the gateway
     *  handed to the program that opened it. Refused if there is no such
     *  user or it is shut out. */
    Result<SignedIn> sign_in_locally (const std::string& username,
                                      const std::string& user_agent,
                                      const Actor& actor);
    /** Who the cookie lets in, if it is a session that is good and its
     *  user can log in. That it was used is noted, at most once a
     *  minute. The session of a program (via "device") is none of a
     *  cookie's: its token is no cookie. */
    std::optional<SessionHolder> session_holder (const std::string& token);

    /* --- Programs that are let in with a code -------------------------- */

    /** What the token of a program's session begins with. */
    static constexpr const char* device_prefix = "gcsd_";
    /** A request is good for so long, */
    static constexpr int64_t device_request_life = 600;
    /** and the program asks how it has gone no more often than this. */
    static constexpr int64_t device_poll_interval = 5;
    /** There are at most so many requests waiting at a time, */
    static constexpr int most_device_requests = 200;
    /** and so many from one address. */
    static constexpr int device_requests_per_address = 5;
    /** A program's session ends when nothing has been asked with it for
     *  so long, */
    static constexpr int64_t device_idle = 30 * 24 * 3600;
    /** and however much it is used, after so long. */
    static constexpr int64_t device_longest = 90 * 24 * 3600;

    /** A program asks to be let in. @a name is what it calls itself, and
     *  the address of @a actor where it asked from. Refused with
     *  "device.too-many" when too many wait already. Nothing is logged:
     *  anyone can ask. */
    Result<NewDeviceRequest> begin_device_request (const std::string& name,
                                                   const Actor& actor);
    /** The request that waits with this code as its user types it (upper
     *  or lower case, with or without the hyphen); nothing if there is
     *  none, or it is too old or settled. */
    std::optional<DeviceRequest> device_request (const std::string& user_code) const;
    /** The user says yes or no to the request. Refused with
     *  "device.unknown" if it does not wait any more. */
    Result<DeviceRequest> settle_device_request (const std::string& user_code,
                                                 const std::string& username,
                                                 bool approved, const Actor& actor);
    /** The program asks how its request has gone. One that was approved
     *  becomes a session of the user who approved it, if they can still
     *  log in, and is used up; one that was denied is used up. */
    DeviceAnswer ask_device_request (const std::string& device_code,
                                     const Actor& actor);
    /** Who the token of a program's session lets in, as session_holder()
     *  for a cookie. The session of a browser is none of a program's. */
    std::optional<SessionHolder> device_holder (const std::string& token);
    /** End the session of this token; false if it is none. */
    bool end_device_session (const std::string& token, const Actor& actor);
    /** End the session of this cookie; false if it is none. */
    bool end_session (const std::string& token, const Actor& actor);
    /** End every session that was given on the person's own machine
     *  without a sign-in (the local profile): they last for one run of the
     *  gateway. Nothing is logged: nobody did it. */
    void end_local_sessions ();
    /** End the user's session of this name. */
    Result<void> end_session_by_handle (const std::string& username,
                                        const std::string& handle,
                                        const Actor& actor);
    std::vector<Session> sessions (const std::string& username) const;
    /** Whether what the stream was opened with would open it now: the
     *  session or the key is good, the user can log in and has a role in
     *  the company. */
    bool still_listens (const Listening& listener) const;
    /** An entry of the log for a login that failed. @a username is empty
     *  if the name that was tried is no user's: it is not written down,
     *  since it may be a password typed in the wrong field. With
     *  @a second_factor it was the code that was wrong, not the password. */
    void login_failed (const std::string& username, int64_t shut_out_for,
                       const Actor& actor, bool second_factor = false);
    /** Whether there is such a user, and the stored form of their
     *  password if they are one who can log in with it. */
    struct Credentials
    {
        bool exists = false;
        std::optional<std::string> hash;
    };
    Credentials credentials (const std::string& username) const;

    /* --- The second factor --------------------------------------------- */

    /** How long a secret that has been shown can be proved. */
    static constexpr int64_t pending_lifetime = 600;

    /** Nothing if there is no such user. */
    std::optional<SecondFactor> second_factor (const std::string& username) const;
    /** Keep a new secret that the user has been shown, until they prove
     *  that their app has it. Refused when the factor is on. */
    Result<void> begin_second_factor (const std::string& username,
                                      const std::string& sealed_secret);
    /** The secret that was shown is the user's second factor from now:
     *  @a step is the step of the code that proved it, @a code_hashes
     *  their recovery codes. Their other sessions than @a keep_session
     *  end, and are given back by their handles. */
    Result<std::vector<std::string>>
    enable_second_factor (const std::string& username, int64_t step,
                          const std::vector<std::string>& code_hashes,
                          const std::string& keep_session, const Actor& actor);
    /** Note that the code of @a step was accepted. False if a code of
     *  that step or a later one has been: it is not accepted again. */
    bool accept_totp_step (const std::string& username, int64_t step);
    /** Use up the recovery code with this hash. Gives how many are left;
     *  nothing if it is none of the user's, or has been used. */
    std::optional<int64_t> use_recovery_code (const std::string& username,
                                              const std::string& code_hash,
                                              const Actor& actor);
    /** New recovery codes; the old ones are void. */
    Result<void> replace_recovery_codes (const std::string& username,
                                         const std::vector<std::string>& code_hashes,
                                         const Actor& actor);
    /** Turn the factor off. With @a reset it is somebody else who does
     *  it for the user, and every session of the user's ends: they are
     *  given back by their handles. */
    Result<std::vector<std::string>>
    disable_second_factor (const std::string& username, bool reset,
                           const Actor& actor);
    /** Whether the organisation asks every user who signs in with a
     *  password for a second factor. */
    bool two_factor_required () const;
    void set_two_factor_required (bool required, const Actor& actor);

    /* --- Mail ---------------------------------------------------------- */

    /** Set the server's account (owner empty) or a company's. With
     *  @a keep_password the sealed password that is stored stays as it
     *  is. Refused for a company that is not there. The log says what was
     *  set, and whether the password was; never the password. */
    Result<MailAccountRecord> set_mail_account (const MailAccountRecord& account,
                                                bool keep_password, const Actor& actor);
    std::optional<MailAccountRecord> mail_account (const std::string& owner) const;
    Result<void> remove_mail_account (const std::string& owner, const Actor& actor);
    /** Write down a message that was sent or tried. Gives its id. */
    int64_t record_mail (const SentMail& mail);
    /** The latest first. */
    std::vector<SentMail> sent_mail (const SentQuery& query) const;
    /** The message that was sent with this key, if one was: one that was
     *  tried and not sent may be tried again. */
    std::optional<SentMail> sent_with_key (const std::string& owner,
                                           const std::string& key) const;
    /** How many messages were tried with the owner's account since
     *  @a since, of every kind: what the limit per hour counts. */
    int64_t mail_count_since (const std::string& owner, int64_t since) const;

    /* --- Registration (design 24, section 3.2) ------------------------- */

    /** Somebody asks for an organisation of their own. Kept until
     *  @a lifetime seconds have passed unless the token is brought back;
     *  the token is given once, here. Refused with `user.exists` for a
     *  name that is a user's or that a confirmed request waits with, and
     *  with `registration.limit` when @a most_an_hour requests have been
     *  made in the last hour, five of them from the same address, or
     *  three to the same e-mail address in a day. Written in the server's
     *  log. */
    Result<std::pair<Registration, std::string>>
    request_registration (const NewRegistration& wanted, int64_t lifetime,
                          int64_t most_an_hour);
    /** The link was followed: the address is the person's. With
     *  @a approval the request waits for the server's owner; without, the
     *  organisation is made with @a quotas and the person as its
     *  administrator. Refused with `registration.invalid` for a token
     *  that is none, is used or is too old. */
    Result<Registered> confirm_registration (const std::string& token, bool approval,
                                             const Quotas& quotas, const Actor& actor);
    /** The server's owner says yes or no to one that waits. */
    Result<Registered> decide_registration (const std::string& id, bool approve,
                                            const Quotas& quotas, const Actor& actor);
    /** Those that wait, the oldest first; with @a all also the ones that
     *  were decided, the latest first, at most @a limit. */
    std::vector<Registration> registrations (bool all = false, int64_t limit = 200) const;
    std::optional<Registration> registration (const std::string& id) const;

    /* --- The log ------------------------------------------------------- */

    /** Write an entry of the log. @a detail is a JSON object; whoever
     *  calls sees to it that no secret is in it. */
    void audit (const Actor& actor, const std::string& action,
                const std::string& target_type = "", const std::string& target = "",
                const std::string& company = "", const std::string& detail = "{}");
    /** The latest entries first: of the organisation that is asked in,
     *  or of the server's own log in none. */
    std::vector<AuditEntry> audit_log (const AuditQuery& query = {}) const;

    struct Impl; ///< Known to store.cpp alone.

private:
    Store ();
    std::unique_ptr<Impl> m_impl;
    std::string m_organisation;
};

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_STORE_HPP */
