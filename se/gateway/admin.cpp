// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file admin.cpp
 *  @brief The gateway's own answers out of its database.
 */

#include "admin.hpp"

#include "mailing.hpp"
#include "oidc.hpp"
#include "secrets.hpp"

#include <roles.hpp>

#include <algorithm>
#include <charconv>
#include <ctime>
#include <map>

namespace json = boost::json;
using gcse::http::Request;
using gcse::http::Response;
using gcse::http::problem;
using gcse::http::rfc3339;

namespace gcse::gateway
{

namespace
{

/* The status that a failure of the database's is answered with. */
int
status_of (const std::string& code)
{
    static const std::map<std::string, int> statuses {
        {"user.not-found", 404},
        {"user.exists", 409},
        {"user.last-administrator", 409},
        {"user.disabled", 409},
        {"user.guest", 403},
        {"user.server-owner", 403},
        {"user.home", 409},
        {"organisation.not-found", 404},
        {"organisation.slug-taken", 409},
        {"company.not-found", 404},
        {"member.not-found", 404},
        {"key.not-found", 404},
        {"key.limit", 409},
        {"session.not-found", 404},
        {"two-factor.not-on", 409},
        {"sign-in-service.not-found", 404},
        {"sign-in-service.exists", 409},
        {"sign-in-service.limit", 409},
        {"sign-in-service.invalid", 422},
        {"sign-in-service.secret-required", 422},
        {"identity.not-found", 404},
        {"user.email-missing", 409},
        {"mail.no-account", 409},
        {"mail.password-required", 422},
        {"mail.limit", 429},
        {"quota.companies", 403},
        {"quota.users", 403},
        {"quota.storage", 403},
        {"quota.mail", 429},
        {"registration.not-found", 404},
        {"registration.invalid", 404},
        {"registration.decided", 409},
        {"registration.limit", 429},
        {"store.failed", 503},
    };
    auto found {statuses.find (code)};
    return found == statuses.end () ? 400 : found->second;
}

std::string
lower (std::string text)
{
    for (auto& letter : text)
        if (letter >= 'A' && letter <= 'Z')
            letter = static_cast<char> (letter - 'A' + 'a');
    return text;
}

/* The parts of an address between its slashes. */
std::vector<std::string>
parts_of (const std::string& rest)
{
    std::vector<std::string> parts;
    size_t at {1};
    while (at <= rest.size ())
    {
        auto end {rest.find ('/', at)};
        if (end == std::string::npos)
            end = rest.size ();
        parts.push_back (rest.substr (at, end - at));
        at = end + 1;
    }
    return parts;
}

bool
is_json (const std::string* type)
{
    if (!type)
        return false;
    auto kind {lower (type->substr (0, type->find (';')))};
    while (!kind.empty () && kind.back () == ' ')
        kind.pop_back ();
    return kind == "application/json";
}

/* One request being answered: what was asked, and the answers that are
 * given the same way everywhere. */
struct Asked
{
    Store& store;
    const Config& config;
    const Asker& asker;
    const Request& request;
    Outcome outcome;

    Outcome&& refuse (int status, const std::string& code, const std::string& detail,
                      const std::string& field = "")
    {
        outcome.response = problem (status, code, detail, field, asker.request_id);
        /* A limit on how many in an hour: a while, and then perhaps. */
        if (status == 429)
        {
            std::erase_if (outcome.response.headers, [] (const auto& header)
                           { return header.first == "Retry-After"; });
            outcome.response.headers.emplace_back ("Retry-After", "60");
        }
        return std::move (outcome);
    }
    Outcome&& refuse (const Failure& failure)
    {
        return refuse (status_of (failure.code), failure.code, failure.detail,
                       failure.field);
    }
    Outcome&& forbidden ()
    {
        return refuse (403, "auth.forbidden", "The caller may not do this.");
    }
    Outcome&& not_allowed ()
    {
        return refuse (405, "method.not-allowed",
                       "The address does not take this method.");
    }
    Outcome&& nothing ()
    {
        return refuse (404, "not-found", "There is nothing at this address.");
    }
    Outcome&& give (int status, const json::value& value)
    {
        outcome.response.status = status;
        outcome.response.headers.emplace_back ("Content-Type", "application/json");
        outcome.response.body = json::serialize (value);
        return std::move (outcome);
    }
    Outcome&& done ()
    {
        outcome.response.status = 204;
        return std::move (outcome);
    }

    /* The body as an object with no other members than these; nothing,
     * and the request is to be refused, if it is anything else. */
    std::optional<json::object> body (std::initializer_list<const char*> members)
    {
        if (!is_json (request.header ("content-type")))
            return std::nullopt;
        boost::system::error_code unreadable;
        auto parsed {json::parse (request.body, unreadable)};
        if (unreadable || !parsed.is_object ())
            return std::nullopt;
        for (const auto& member : parsed.as_object ())
            if (std::none_of (members.begin (), members.end (),
                              [&member] (const char* name)
                              { return member.key () == name; }))
                return std::nullopt;
        return parsed.as_object ();
    }
    Outcome&& unreadable ()
    {
        if (!is_json (request.header ("content-type")))
            return refuse (415, "request.media-type",
                           "Content-Type: application/json is needed.");
        return refuse (400, "request.invalid",
                       "The body is not what this address takes.");
    }
};

/* A member of the body that is a text, if it is there. False if it is
 * there and something else, or longer than it may be. */
bool
text_member (const json::object& body, const char* name, std::optional<std::string>& into,
             size_t longest = 200)
{
    auto found {body.if_contains (name)};
    if (!found)
        return true;
    if (!found->is_string () || found->as_string ().size () > longest)
        return false;
    /* A byte of zero ends a text for PostgreSQL and not for SQLite: what
     * was looked at would not be what is kept. */
    if (found->as_string ().find ('\0') != json::string::npos)
        return false;
    into = std::string {found->as_string ()};
    return true;
}

bool
bool_member (const json::object& body, const char* name, std::optional<bool>& into)
{
    auto found {body.if_contains (name)};
    if (!found)
        return true;
    if (!found->is_bool ())
        return false;
    into = found->as_bool ();
    return true;
}

/* "2027-01-31T00:00:00Z" as seconds since 1970; nothing if it is not
 * that. Only the form that the API itself writes is read. */
std::optional<int64_t>
read_moment (const std::string& text)
{
    if (text.size () != 20 || text[4] != '-' || text[7] != '-' || text[10] != 'T' ||
        text[13] != ':' || text[16] != ':' || text[19] != 'Z')
        return std::nullopt;
    auto number {[&text] (size_t at, size_t count) -> std::optional<int>
                 {
                     int value {0};
                     auto first {text.data () + at};
                     auto [end, failure] {std::from_chars (first, first + count, value)};
                     if (failure != std::errc {} || end != first + count)
                         return std::nullopt;
                     return value;
                 }};
    auto year {number (0, 4)}, month {number (5, 2)}, day {number (8, 2)};
    auto hour {number (11, 2)}, minute {number (14, 2)}, second {number (17, 2)};
    if (!year || !month || !day || !hour || !minute || !second)
        return std::nullopt;
    std::tm when {};
    when.tm_year = *year - 1900;
    when.tm_mon = *month - 1;
    when.tm_mday = *day;
    when.tm_hour = *hour;
    when.tm_min = *minute;
    when.tm_sec = *second;
    auto seconds {::timegm (&when)};
    /* What timegm made of it is what was written: no 31st of February. */
    if (seconds < 0 || rfc3339 (seconds) != text)
        return std::nullopt;
    return static_cast<int64_t> (seconds);
}

json::object
session_json (const Session& session, const std::string& current)
{
    json::object out {{"id", session.handle},
                      {"created_at", rfc3339 (session.created_at)},
                      {"last_seen_at", rfc3339 (session.last_seen_at)},
                      {"expires_at", rfc3339 (session.expires_at)},
                      {"current", session.handle == current},
                      {"via", session.via}};
    if (!session.user_agent.empty ())
        out["user_agent"] = session.user_agent;
    return out;
}

json::object
member_json (const Membership& member)
{
    return {{"username", member.username},
            {"display_name", member.display_name},
            {"role", member.role},
            {"created_at", rfc3339 (member.created_at)}};
}

json::object
audit_json (const AuditEntry& entry)
{
    json::object out {{"id", entry.id},
                      {"at", rfc3339 (entry.at)},
                      {"actor", entry.actor},
                      {"action", entry.action}};
    if (!entry.target_type.empty ())
        out["target_type"] = entry.target_type;
    if (!entry.target.empty ())
        out["target"] = entry.target;
    if (!entry.company.empty ())
        out["company"] = entry.company;
    boost::system::error_code unreadable;
    auto detail {json::parse (entry.detail, unreadable)};
    if (!unreadable && detail.is_object () && !detail.as_object ().empty ())
        out["detail"] = detail;
    if (!entry.request_id.empty ())
        out["request_id"] = entry.request_id;
    if (!entry.login.empty ())
        out["login"] = entry.login;
    return out;
}

/* --- The asker's own account -------------------------------------------- */

Outcome
own_sessions (Asked& asked, const std::vector<std::string>& parts)
{
    const auto& asker {asked.asker};
    const auto& method {asked.request.method};
    /* A key is no session and has nothing to do with them. */
    if (!asker.browser)
        return asked.forbidden ();
    if (parts.size () == 2)
    {
        if (method != "GET" && method != "HEAD")
            return asked.not_allowed ();
        json::array items;
        for (const auto& session : asked.store.sessions (asker.user.username))
            items.push_back (session_json (session, asker.session));
        return asked.give (200, json::object {{"items", items}});
    }
    if (method != "DELETE")
        return asked.not_allowed ();
    auto ended {asked.store.end_session_by_handle (asker.user.username, parts[2],
                                                   asker.actor ())};
    if (!ended)
        return asked.refuse (ended.error ());
    asked.outcome.ended_sessions.push_back (parts[2]);
    asked.outcome.own_session_ended = parts[2] == asker.session;
    return asked.done ();
}

Outcome
own_keys (Asked& asked, const std::vector<std::string>& parts)
{
    const auto& asker {asked.asker};
    const auto& method {asked.request.method};
    auto& store {asked.store};
    if (parts.size () == 2 && (method == "GET" || method == "HEAD"))
    {
        /* A key that is for one company or one role is not told what
         * other keys its owner has. */
        if (!asker.browser && !asker.whole_key)
            return asked.forbidden ();
        json::array items;
        for (const auto& key : store.api_keys (asker.user.username))
            items.push_back (api_key_json (key));
        return asked.give (200, json::object {{"items", items}});
    }
    /* A key makes no keys and takes none away: whoever came by one would
     * otherwise make themselves another that its owner does not know of. */
    if (!asker.browser)
        return asked.forbidden ();
    if (parts.size () == 3)
    {
        if (method != "DELETE")
            return asked.not_allowed ();
        auto revoked {store.revoke_api_key (asker.user.username, parts[2],
                                            asker.actor ())};
        if (!revoked)
            return asked.refuse (revoked.error ());
        return asked.done ();
    }
    if (method != "POST")
        return asked.not_allowed ();
    auto body {asked.body ({"name", "company", "role", "expires_at"})};
    std::optional<std::string> name, company, role, expires;
    if (!body || !text_member (*body, "name", name, 100) ||
        !text_member (*body, "company", company, 32) ||
        !text_member (*body, "role", role, 32) ||
        !text_member (*body, "expires_at", expires, 32) || !name)
        return asked.unreadable ();
    int64_t expires_at {0};
    if (expires)
    {
        auto moment {read_moment (*expires)};
        if (!moment)
            return asked.refuse (400, "key.expiry-invalid",
                                 "The time is written as 2027-01-31T00:00:00Z.",
                                 "expires_at");
        expires_at = *moment;
    }
    /* A key is for a company that its owner has a role in; that there is
     * another company is not theirs to find out this way either. */
    if (company && !store.member_role (asker.user.username, *company))
        return asked.refuse (404, "company.not-found", "There is no such company.",
                             "company");
    size_t good {0};
    for (const auto& key : store.api_keys (asker.user.username))
        if (key.revoked_at == 0)
            ++good;
    if (good >= 50)
        return asked.refuse (409, "key.limit",
                             "There are fifty keys already. Revoke one first.");
    auto made {store.create_api_key (asker.user.username, *name,
                                     company.value_or (""), role.value_or (""),
                                     expires_at, asker.actor ())};
    if (!made)
        return asked.refuse (made.error ());
    auto out {api_key_json (made->key)};
    /* The key itself: given here and never again. */
    out["token"] = made->token;
    return asked.give (201, out);
}

/* --- The users ---------------------------------------------------------- */

/* The server's account, if an invitation can be sent with it now. */
Result<MailAccountRecord>
inviting_account (Asked& asked)
{
    auto account {asked.store.mail_account ("")};
    if (!account)
        return std::unexpected (Failure {"mail.no-account",
                                         "The server has no mail account to send "
                                         "invitations with.",
                                         ""});
    auto since {static_cast<int64_t> (std::time (nullptr)) - 3600};
    if (asked.store.mail_count_since ("", since) >= asked.config.mail.per_hour)
        return std::unexpected (Failure {"mail.limit",
                                         "As many messages as may be sent in an hour have "
                                         "been sent. Try again later.",
                                         ""});
    if (asked.store.mail_spent ())
        return std::unexpected (Failure {"quota.mail",
                                         "The organisation has sent as many messages as "
                                         "it may in an hour. Try again later.",
                                         ""});
    return *account;
}

Outcome
users (Asked& asked, const std::vector<std::string>& parts)
{
    const auto& asker {asked.asker};
    const auto& method {asked.request.method};
    auto& store {asked.store};
    if (!asker.administrator ())
        return asked.forbidden ();
    if (parts.size () == 1)
    {
        if (method == "GET" || method == "HEAD")
        {
            json::array items;
            for (const auto& user : store.users ())
                items.push_back (user_json (user));
            return asked.give (200, json::object {{"items", items}});
        }
        if (method != "POST")
            return asked.not_allowed ();
        auto body {asked.body ({"username", "display_name", "administrator", "email",
                                 "send_link", "guest"})};
        std::optional<std::string> username, display_name, email;
        std::optional<bool> administrator, send_link, guest;
        if (!body || !text_member (*body, "username", username) ||
            !text_member (*body, "display_name", display_name) ||
            !text_member (*body, "email", email, 1000) ||
            !bool_member (*body, "administrator", administrator) ||
            !bool_member (*body, "send_link", send_link) ||
            !bool_member (*body, "guest", guest) || !username)
            return asked.unreadable ();
        /* An administrator is made by a person who is signed in. A key or
         * a program that was let in with a code could otherwise make one,
         * choose its password with the link, and sign in as it in a
         * browser: and so come by what is kept for a browser alone. */
        if (administrator.value_or (false) && !asker.browser)
            return asked.refuse (403, "auth.forbidden",
                                 "An administrator is made by one who is signed in "
                                 "in a browser, or on the server.");
        if (guest.value_or (false))
        {
            /* One who has an account at another organisation of the
             * server is asked in, by the name of that account. Nothing
             * else is said of them: the account is not this
             * organisation's to describe, and they are nobody here until
             * they have said yes (design 24, section 2.2). */
            if (display_name || email || send_link)
                return asked.refuse (400, "request.invalid",
                                     "A guest is asked in by name; the account is "
                                     "looked after where it belongs.");
            auto asked_in {store.invite_guest (lower (*username),
                                               administrator.value_or (false),
                                               asker.actor ())};
            if (!asked_in)
                return asked.refuse (asked_in.error ());
            return asked.give (201, json::object {{"user", user_json (*asked_in)}});
        }
        /* Whether the link can be sent is known before the user is made:
         * a user is never taken away again. */
        std::optional<MailAccountRecord> account;
        if (send_link.value_or (false))
        {
            if (!email || email->empty ())
                return asked.refuse (400, "user.email-missing",
                                     "The link is sent to the user's e-mail address, and "
                                     "there is none.",
                                     "email");
            auto inviting {inviting_account (asked)};
            if (!inviting)
                return asked.refuse (inviting.error ());
            account = std::move (*inviting);
        }
        auto made {store.create_user (*username, display_name.value_or (""),
                                      administrator.value_or (false), asker.actor (),
                                      email.value_or (""))};
        if (!made)
            return asked.refuse (made.error ());
        /* The link is given with the answer, once: whoever adds a user
         * hands it over, and never sees the password that is chosen. Or
         * it is sent to the user, and then whoever adds them never sees
         * it at all. */
        auto link {store.create_password_link (made->username, asker.actor ())};
        if (!link)
            return asked.refuse (link.error ());
        if (account)
        {
            asked.outcome.invite = Outcome::Invite {*made, *link, *account, true};
            return std::move (asked.outcome);
        }
        return asked.give (201, json::object {{"user", user_json (*made)},
                                              {"link", link_json (asked.config, *link)}});
    }
    const auto& username {parts[1]};
    if (!valid_username (username))
        return asked.refuse (404, "user.not-found", "There is no such user.");
    if (parts.size () == 3 && parts[2] == "two-factor")
    {
        /* For a user who has lost their phone: the factor is off, and
         * whatever was signed in as them is not any more. Not for a key:
         * whoever came by an administrator's would otherwise take the
         * second factor off any account. */
        if (method != "DELETE")
            return asked.not_allowed ();
        if (!asker.browser)
            return asked.forbidden ();
        auto ended {store.disable_second_factor (username, true, asker.actor ())};
        if (!ended)
            return asked.refuse (ended.error ());
        asked.outcome.ended_sessions = std::move (*ended);
        asked.outcome.own_session_ended = username == asker.user.username;
        return asked.done ();
    }
    if (parts.size () == 4)
    {
        /* The user is that person at the service no more. Whoever is
         * signed in through it as them is not any more. */
        if (parts[2] != "identities" || !valid_service_id (parts[3]))
            return asked.nothing ();
        if (method != "DELETE")
            return asked.not_allowed ();
        if (!asker.browser)
            return asked.forbidden ();
        auto ended {store.unlink_identity (username, parts[3], asker.actor ())};
        if (!ended)
            return asked.refuse (ended.error ());
        asked.outcome.ended_sessions = std::move (*ended);
        asked.outcome.own_session_ended =
            std::find (asked.outcome.ended_sessions.begin (),
                       asked.outcome.ended_sessions.end (),
                       asker.session) != asked.outcome.ended_sessions.end ();
        return asked.done ();
    }
    if (parts.size () == 3)
    {
        if (parts[2] != "password-link")
            return asked.nothing ();
        if (method != "POST")
            return asked.not_allowed ();
        /* A key changes no password, its owner's or anyone else's: with a
         * link to an account that exists, it could. Whoever came by an
         * administrator's key would otherwise make every account theirs. */
        if (!asker.browser)
            return asked.forbidden ();
        std::optional<bool> send;
        if (!asked.request.body.empty ())
        {
            auto body {asked.body ({"send"})};
            if (!body || !bool_member (*body, "send", send))
                return asked.unreadable ();
        }
        std::optional<User> user;
        std::optional<MailAccountRecord> account;
        if (send.value_or (false))
        {
            user = store.user (username);
            if (!user)
                return asked.refuse (404, "user.not-found", "There is no such user.");
            if (user->email.empty ())
                return asked.refuse (409, "user.email-missing",
                                     "The link is sent to the user's e-mail address, and "
                                     "there is none.",
                                     "send");
            auto inviting {inviting_account (asked)};
            if (!inviting)
                return asked.refuse (inviting.error ());
            account = std::move (*inviting);
        }
        auto link {store.create_password_link (username, asker.actor ())};
        if (!link)
            return asked.refuse (link.error ());
        if (account)
        {
            asked.outcome.invite = Outcome::Invite {*user, *link, *account, false};
            return std::move (asked.outcome);
        }
        return asked.give (201, link_json (asked.config, *link));
    }
    if (method == "GET" || method == "HEAD")
    {
        auto user {store.user (username)};
        if (!user)
            return asked.refuse (404, "user.not-found", "There is no such user.");
        return asked.give (200, user_json (*user));
    }
    if (method == "DELETE")
    {
        /* A guest is a member no more, or is asked in no more. A user of
         * the organisation's own is never taken away: they are shut out. */
        auto left {store.end_membership (username, store.organisation (),
                                         asker.actor ())};
        if (!left)
            return asked.refuse (left.error ());
        for (const auto& company : *left)
            asked.outcome.left.push_back ({username, company});
        return asked.done ();
    }
    if (method != "PATCH")
        return asked.not_allowed ();
    auto body {asked.body ({"display_name", "disabled", "administrator", "email"})};
    UserChange change;
    if (!body || !text_member (*body, "display_name", change.display_name) ||
        !text_member (*body, "email", change.email, 1000) ||
        !bool_member (*body, "disabled", change.disabled) ||
        !bool_member (*body, "administrator", change.administrator))
        return asked.unreadable ();
    /* A link sent by mail goes to the address that is set here: a key that
     * could change it could have the next link sent to someone else. */
    if (change.email && !asker.browser)
        return asked.forbidden ();
    /* Neither does a program make an administrator of one who is there:
     * it could have made that user a moment ago. */
    if (change.administrator && *change.administrator && !asker.browser)
        return asked.refuse (403, "auth.forbidden",
                             "An administrator is made by one who is signed in in a "
                             "browser, or on the server.");
    auto changed {store.update_user (username, change, asker.actor ())};
    if (!changed)
        return asked.refuse (changed.error ());
    if (change.disabled && *change.disabled)
        asked.outcome.shut_out.push_back (username);
    return asked.give (200, user_json (*changed));
}

/* --- How the organisation's users sign in -------------------------------- */

Outcome
sign_in_settings (Asked& asked)
{
    const auto& asker {asked.asker};
    const auto& method {asked.request.method};
    auto& store {asked.store};
    if (!asker.administrator ())
        return asked.forbidden ();
    if (method != "GET" && method != "HEAD")
    {
        if (method != "PUT")
            return asked.not_allowed ();
        /* How people sign in is changed by a person who is signed in. */
        if (!asker.browser)
            return asked.forbidden ();
        auto body {asked.body ({"two_factor_required"})};
        std::optional<bool> required;
        if (!body || !bool_member (*body, "two_factor_required", required) || !required)
            return asked.unreadable ();
        store.set_two_factor_required (*required, asker.actor ());
    }
    return asked.give (200, json::object {{"two_factor_required",
                                           store.two_factor_required ()}});
}

/* --- Sign-in services (design 22, section 3) ------------------------------ */

json::object
service_json (const SignInService& service)
{
    return {{"id", service.id},
            {"name", service.name},
            {"issuer", service.issuer},
            {"client_id", service.client_id},
            {"trust_email", service.trust_email},
            {"create_users", service.create_users},
            {"enabled", service.enabled},
            {"users", service.users},
            {"created_at", rfc3339 (service.created_at)}};
}

Outcome
sign_in_services (Asked& asked, const std::vector<std::string>& parts)
{
    const auto& asker {asked.asker};
    const auto& method {asked.request.method};
    auto& store {asked.store};
    bool reads {method == "GET" || method == "HEAD"};
    if (!asker.administrator ())
        return asked.forbidden ();
    /* Who the organisation's users are is decided by what is entered
     * here: that is for a person who is signed in, not for a key. */
    if (!reads && !asker.browser)
        return asked.forbidden ();
    if (parts.size () == 2 && !valid_service_id (parts[1]))
        return asked.refuse (404, "sign-in-service.not-found",
                             "There is no such sign-in service.");

    if (reads)
    {
        if (parts.size () == 2)
        {
            auto service {store.sign_in_service (parts[1])};
            if (!service)
                return asked.refuse (404, "sign-in-service.not-found",
                                     "There is no such sign-in service.");
            return asked.give (200, service_json (*service));
        }
        json::array items;
        for (const auto& service : store.sign_in_services ())
            items.push_back (service_json (service));
        return asked.give (200, json::object {{"items", items}});
    }
    if (parts.size () == 2 && method == "DELETE")
    {
        auto ended {store.remove_sign_in_service (parts[1], asker.actor ())};
        if (!ended)
            return asked.refuse (ended.error ());
        asked.outcome.ended_sessions = std::move (*ended);
        asked.outcome.own_session_ended =
            std::find (asked.outcome.ended_sessions.begin (),
                       asked.outcome.ended_sessions.end (),
                       asker.session) != asked.outcome.ended_sessions.end ();
        return asked.done ();
    }
    if (method != (parts.size () == 1 ? "POST" : "PATCH"))
        return asked.not_allowed ();

    auto body {parts.size () == 1
                   ? asked.body ({"id", "name", "issuer", "client_id", "client_secret",
                                  "trust_email", "create_users", "enabled"})
                   : asked.body ({"name", "issuer", "client_id", "client_secret",
                                  "trust_email", "create_users", "enabled"})};
    std::optional<std::string> id, secret;
    SignInServiceChange change;
    if (!body || !text_member (*body, "id", id, 64) ||
        !text_member (*body, "name", change.name) ||
        !text_member (*body, "issuer", change.issuer, 1000) ||
        !text_member (*body, "client_id", change.client_id, 1000) ||
        !text_member (*body, "client_secret", secret, 1000) ||
        !bool_member (*body, "trust_email", change.trust_email) ||
        !bool_member (*body, "create_users", change.create_users) ||
        !bool_member (*body, "enabled", change.enabled))
        return asked.unreadable ();
    auto invalid {[&asked] (const char* detail, const char* field)
                  { return asked.refuse (422, "sign-in-service.invalid", detail, field); }};
    if (change.issuer && !oidc::issuer_address (*change.issuer))
        return invalid ("The issuer is an https address, without a query.", "issuer");
    if (secret && secret->empty ())
        return invalid ("The client secret is needed.", "client_secret");

    std::optional<SignInService> before;
    if (parts.size () == 1)
    {
        if (!id || !change.name || !change.issuer || !change.client_id || !secret)
            return asked.unreadable ();
        if (!valid_service_id (*id))
            return invalid ("An id is 2 to 32 of a-z, 0-9 and '-', and begins and "
                            "ends with a letter or a digit.",
                            "id");
        if (store.sign_in_service (*id))
            return asked.refuse (409, "sign-in-service.exists",
                                 "There is a sign-in service with that id already.", "id");
    }
    else
    {
        before = store.sign_in_service (parts[1]);
        if (!before)
            return asked.refuse (404, "sign-in-service.not-found",
                                 "There is no such sign-in service.");
        if (change.issuer && *change.issuer != before->issuer && !secret)
            return asked.refuse (422, "sign-in-service.secret-required",
                                 "With another issuer the client secret has to be "
                                 "given again.",
                                 "client_secret");
    }
    /* A service that cannot be read signs nobody in: it is read before it
     * is entered, which is not for this thread to wait for. */
    if (change.issuer && (!before || *change.issuer != before->issuer) &&
        *change.issuer != asker.issuer_read)
    {
        if (secret)
            forget (*secret);
        asked.outcome.issuer_to_read = *change.issuer;
        return std::move (asked.outcome);
    }
    if (secret)
    {
        auto key {mail_key (asked.config.mail_key_file ())};
        if (!key)
        {
            forget (*secret);
            return asked.refuse (503, "server.unavailable",
                                 "The key that secrets are sealed with cannot be read "
                                 "or made.");
        }
        change.sealed_secret = seal (*key, *secret);
        forget (*key);
        forget (*secret);
    }
    if (parts.size () == 1)
    {
        SignInService service;
        service.id = *id;
        service.name = *change.name;
        service.issuer = *change.issuer;
        service.client_id = *change.client_id;
        service.sealed_secret = *change.sealed_secret;
        service.trust_email = change.trust_email.value_or (false);
        service.create_users = change.create_users.value_or (false);
        service.enabled = change.enabled.value_or (true);
        auto added {store.add_sign_in_service (service, asker.actor ())};
        if (!added)
            return asked.refuse (added.error ());
        return asked.give (201, service_json (*added));
    }
    std::vector<std::string> ended;
    auto changed {store.change_sign_in_service (parts[1], change, asker.actor (), &ended)};
    if (!changed)
        return asked.refuse (changed.error ());
    asked.outcome.ended_sessions = std::move (ended);
    asked.outcome.own_session_ended =
        std::find (asked.outcome.ended_sessions.begin (),
                   asked.outcome.ended_sessions.end (),
                   asker.session) != asked.outcome.ended_sessions.end ();
    return asked.give (200, service_json (*changed));
}

/* --- The members of a company ------------------------------------------- */

Outcome
members (Asked& asked, const std::vector<std::string>& parts)
{
    const auto& asker {asked.asker};
    const auto& method {asked.request.method};
    auto& store {asked.store};
    const auto& company {parts[1]};
    /* An administrator of the organisation sees to the members of every
     * company; anyone else has to have a role in it to be told that it
     * exists, and to be its administrator to see to its members. */
    auto found {store.company (company)};
    if (!found || found->state != "active" ||
        (!asker.administrator () && asker.role.empty ()))
        return asked.refuse (404, "company.not-found", "There is no such company.");
    if (!asker.administrator () && asker.role != "administrator")
        return asked.forbidden ();
    if (parts.size () == 3)
    {
        if (method != "GET" && method != "HEAD")
            return asked.not_allowed ();
        json::array items;
        for (const auto& member : store.members (company))
            items.push_back (member_json (member));
        return asked.give (200, json::object {{"items", items}});
    }
    const auto& username {parts[3]};
    if (!valid_username (username))
        return asked.refuse (404, "user.not-found", "There is no such user.");
    if (method == "DELETE")
    {
        auto removed {store.remove_member (company, username, asker.actor ())};
        if (!removed)
            return asked.refuse (removed.error ());
        asked.outcome.left.push_back ({username, company});
        return asked.done ();
    }
    if (method != "PUT")
        return asked.not_allowed ();
    auto body {asked.body ({"role"})};
    std::optional<std::string> role;
    if (!body || !text_member (*body, "role", role, 32) || !role)
        return asked.unreadable ();
    auto set {store.set_member (company, username, *role, asker.actor ())};
    if (!set)
        return asked.refuse (set.error ());
    return asked.give (200, member_json (*set));
}

/* --- The log ------------------------------------------------------------ */

Outcome
audit_log (Asked& asked, bool servers = false)
{
    const auto& asker {asked.asker};
    const auto& query {asked.request.query};
    if (asked.request.method != "GET" && asked.request.method != "HEAD")
        return asked.not_allowed ();
    AuditQuery wanted;
    if (auto company {query.find ("company")}; company != query.end ())
        wanted.company = company->second;
    if (servers)
    {
        /* The server's own log: what was done to its organisations, and
         * what is about nobody. For the one who looks after the server;
         * nothing of any organisation's is in it. */
        if (!asker.owner ())
            return asked.forbidden ();
        if (!wanted.company.empty ())
            return asked.refuse (400, "request.invalid",
                                 "The server's log is about no company.", "company");
        asked.store.enter ("");
    }
    /* All of it is for an administrator of the organisation. What is
     * about one company is also for that company's administrator. */
    else if (!asker.administrator ())
    {
        /* A key that is for one company or one role reads no log. */
        if (wanted.company.empty () || (!asker.browser && !asker.whole_key))
            return asked.forbidden ();
        auto role {asked.store.member_role (asker.user.username, wanted.company)};
        if (!role)
            return asked.refuse (404, "company.not-found",
                                 "There is no such company.", "company");
        if (*role != "administrator")
            return asked.forbidden ();
    }
    auto number {[&query] (const char* name, int64_t lowest, int64_t highest)
                     -> std::optional<int64_t>
                 {
                     auto found {query.find (name)};
                     if (found == query.end ())
                         return 0;
                     int64_t value {0};
                     auto first {found->second.data ()};
                     auto last {first + found->second.size ()};
                     auto [end, failure] {std::from_chars (first, last, value)};
                     if (failure != std::errc {} || end != last || value < lowest ||
                         value > highest)
                         return std::nullopt;
                     return value;
                 }};
    auto limit {number ("limit", 1, 1000)};
    auto before {number ("after", 1, INT64_MAX)};
    if (!limit)
        return asked.refuse (400, "request.invalid", "The limit is 1 to 1000.", "limit");
    if (!before)
        return asked.refuse (400, "cursor.invalid",
                             "The cursor is not one that this list gave.", "after");
    wanted.limit = *limit ? static_cast<int> (*limit) : 100;
    wanted.before = *before;
    /* One more than is given, to know whether there is more. */
    ++wanted.limit;
    auto entries {asked.store.audit_log (wanted)};
    bool more {entries.size () == static_cast<size_t> (wanted.limit)};
    if (more)
        entries.pop_back ();
    json::array items;
    for (const auto& entry : entries)
        items.push_back (audit_json (entry));
    json::object page {{"items", items}};
    if (more)
        page["next"] = std::to_string (entries.back ().id);
    return asked.give (200, page);
}

/* --- Organisations (design 24, section 2) -------------------------------- */

/* A quota as the API has it: a number, or null for no limit. */
json::value
limit_json (const std::optional<int64_t>& limit)
{
    return limit ? json::value (*limit) : json::value (nullptr);
}

/* An organisation with what it may have and what it has (design 24,
 * section 3.1): for its administrators and for the server's owner, who
 * both see the numbers and nothing that is counted. */
json::object
organisation_json (const Store& store, const Organisation& organisation)
{
    auto usage {store.usage_of (organisation.id)};
    json::object quotas;
    quotas["companies"] = limit_json (organisation.quotas.companies);
    quotas["users"] = limit_json (organisation.quotas.users);
    quotas["storage"] = limit_json (organisation.quotas.storage);
    quotas["mail_per_hour"] = limit_json (organisation.quotas.mail);
    json::object used;
    used["companies"] = usage.companies;
    used["users"] = usage.users;
    used["storage"] = usage.stored;
    if (usage.measured_at)
        used["storage_measured_at"] = rfc3339 (usage.measured_at);
    used["mail_last_hour"] = usage.mail;
    json::object out;
    out["id"] = organisation.id;
    out["short_name"] = organisation.slug;
    out["name"] = organisation.name;
    out["suspended"] = organisation.state != "active";
    out["created_at"] = rfc3339 (organisation.created_at);
    out["companies"] = organisation.companies;
    out["users"] = organisation.users;
    out["quotas"] = std::move (quotas);
    out["usage"] = std::move (used);
    return out;
}

/* A member of the body that is a quota: a whole number, or null for no
 * limit. False if it is there and something else. */
bool
quota_member (const json::object& body, const char* name,
              std::optional<std::optional<int64_t>>& into)
{
    auto found {body.if_contains (name)};
    if (!found)
        return true;
    if (found->is_null ())
    {
        into = std::optional<int64_t> {};
        return true;
    }
    if (!found->is_int64 ())
        return false;
    into = std::optional<int64_t> {found->as_int64 ()};
    return true;
}

/* The member "quotas" of a body, into what is set of each. */
bool
quota_members (const json::object& body, OrganisationChange& change)
{
    auto found {body.if_contains ("quotas")};
    if (!found)
        return true;
    if (!found->is_object ())
        return false;
    const auto& quotas {found->as_object ()};
    for (const auto& member : quotas)
        if (member.key () != "companies" && member.key () != "users" &&
            member.key () != "storage" && member.key () != "mail_per_hour")
            return false;
    return quota_member (quotas, "companies", change.companies) &&
        quota_member (quotas, "users", change.users) &&
        quota_member (quotas, "storage", change.storage) &&
        quota_member (quotas, "mail_per_hour", change.mail);
}

/* The organisations that the asker is in, and the ones that ask them in:
 * what they say yes or no to, and leave. */
Outcome
own_organisations (Asked& asked, const std::vector<std::string>& parts)
{
    const auto& asker {asked.asker};
    const auto& method {asked.request.method};
    auto& store {asked.store};
    const auto& name {asker.user.username};
    auto mine {store.organisations_of (name)};
    if (parts.size () == 2)
    {
        if (method != "GET" && method != "HEAD")
            return asked.not_allowed ();
        json::array items;
        for (const auto& belonging : mine)
        {
            json::object item {{"id", belonging.organisation.id},
                               {"short_name", belonging.organisation.slug},
                               {"name", belonging.organisation.name},
                               {"home", belonging.home},
                               {"administrator", belonging.administrator},
                               {"pending", belonging.pending},
                               {"suspended", belonging.organisation.state != "active"},
                               {"current", belonging.organisation.id ==
                                               store.organisation ()}};
            if (!belonging.asked_by.empty ())
                item["asked_by"] = belonging.asked_by;
            items.push_back (std::move (item));
        }
        return asked.give (200, json::object {{"items", items}});
    }
    /* One that is not theirs does not exist, as far as they are told. */
    auto found {std::find_if (mine.begin (), mine.end (),
                              [&parts] (const Belonging& belonging)
                              {
                                  return belonging.organisation.id == parts[2] ||
                                      belonging.organisation.slug == parts[2];
                              })};
    if (!names_organisation (parts[2]) || found == mine.end ())
        return asked.refuse (404, "organisation.not-found",
                             "There is no such organisation.");
    if (method != "POST" && method != "DELETE")
        return asked.not_allowed ();
    /* A key is of one organisation: it neither takes its owner into
     * another nor out of one. */
    if (!asker.browser && !asker.device)
        return asked.forbidden ();
    if (!asked.request.body.empty ())
        return asked.unreadable ();
    const auto& id {found->organisation.id};
    if (method == "POST")
    {
        if (!found->pending)
            return asked.refuse (409, "organisation.member",
                                 "You are a member of the organisation already.");
        auto answered {store.answer_invitation (name, id, true, asker.actor ())};
        if (!answered)
            return asked.refuse (answered.error ());
        return asked.done ();
    }
    if (found->pending)
    {
        auto answered {store.answer_invitation (name, id, false, asker.actor ())};
        if (!answered)
            return asked.refuse (answered.error ());
        return asked.done ();
    }
    auto left {store.end_membership (name, id, asker.actor ())};
    if (!left)
        return asked.refuse (left.error ());
    for (const auto& company : *left)
        asked.outcome.left.push_back ({name, company});
    return asked.done ();
}

/* The organisation that is asked in: its name, for its administrators. */
Outcome
own_organisation (Asked& asked)
{
    const auto& asker {asked.asker};
    const auto& method {asked.request.method};
    auto& store {asked.store};
    if (!asker.administrator ())
        return asked.forbidden ();
    if (method == "GET" || method == "HEAD")
    {
        auto found {store.this_organisation ()};
        if (!found)
            return asked.refuse (404, "organisation.not-found",
                                 "There is no such organisation.");
        return asked.give (200, organisation_json (store, *found));
    }
    if (method != "PATCH")
        return asked.not_allowed ();
    auto body {asked.body ({"name"})};
    std::optional<std::string> name;
    if (!body || !text_member (*body, "name", name, 1000) || !name)
        return asked.unreadable ();
    auto changed {store.rename_organisation (*name, asker.actor ())};
    if (!changed)
        return asked.refuse (changed.error ());
    return asked.give (200, organisation_json (store, *changed));
}

/* The organisations of the server, for the one who looks after it. They
 * are listed, added, renamed and shut; nothing in them is read. */
Outcome
organisations (Asked& asked, const std::vector<std::string>& parts)
{
    const auto& asker {asked.asker};
    const auto& method {asked.request.method};
    auto& store {asked.store};
    if (!asker.owner ())
        return asked.forbidden ();
    /* What is done here is done in no organisation; the one that is made
     * or shut is entered for what has to be done in it, and left again. */
    store.enter ("");
    if (parts.size () == 1)
    {
        if (method == "GET" || method == "HEAD")
        {
            json::array items;
            for (const auto& organisation : store.organisations ())
                items.push_back (organisation_json (store, organisation));
            return asked.give (200, json::object {{"items", items}});
        }
        if (method != "POST")
            return asked.not_allowed ();
        /* A change of what the whole server holds comes from a person. */
        if (!asker.browser && !asker.device)
            return asked.forbidden ();
        auto body {asked.body ({"name", "short_name", "administrator", "quotas"})};
        std::optional<std::string> name, short_name;
        /* What it may have: the defaults of the settings, and what the
         * request says of each in their place. */
        OrganisationChange said;
        if (!body || !text_member (*body, "name", name, 1000) ||
            !text_member (*body, "short_name", short_name) || !name ||
            !quota_members (*body, said))
            return asked.unreadable ();
        auto quotas {asked.config.default_quotas ()};
        if (said.companies)
            quotas.companies = *said.companies;
        if (said.users)
            quotas.users = *said.users;
        if (said.storage)
            quotas.storage = *said.storage;
        if (said.mail)
            quotas.mail = *said.mail;
        /* Its first administrator: a new user, who gets a link to choose
         * a password with, or one who has an account already, who is asked
         * in. Everything about them is looked at before anything is made:
         * an organisation without an administrator is nobody's. */
        auto first {body->if_contains ("administrator")};
        if (!first || !first->is_object ())
            return asked.unreadable ();
        std::optional<std::string> username, display_name, email;
        for (const auto& member : first->as_object ())
            if (member.key () != "username" && member.key () != "display_name" &&
                member.key () != "email")
                return asked.unreadable ();
        if (!text_member (first->as_object (), "username", username) ||
            !text_member (first->as_object (), "display_name", display_name) ||
            !text_member (first->as_object (), "email", email, 1000) || !username)
            return asked.unreadable ();
        auto named {lower (*username)};
        if (!valid_username (named))
            return asked.refuse (400, "user.name-invalid",
                                 "A user name is 3 to 64 of a-z, 0-9, '.', '_', '@' "
                                 "and '-', and begins with a letter or a digit.",
                                 "administrator.username");
        bool there {store.account (named).has_value ()};
        if (there && (display_name || email))
            return asked.refuse (400, "user.exists",
                                 "The user has an account already, and is asked in "
                                 "by name alone.",
                                 "administrator.username");
        if (display_name && display_name->size () > 200)
            return asked.refuse (400, "user.name-invalid", "The name is too long.",
                                 "administrator.display_name");
        if (email && !email->empty () && !mail::valid_address (*email))
            return asked.refuse (400, "user.email-invalid",
                                 "That is not an e-mail address.",
                                 "administrator.email");
        auto made {store.add_organisation (*name, short_name.value_or (""),
                                           asker.actor (), quotas)};
        if (!made)
            return asked.refuse (made.error ());
        store.enter (made->id);
        json::object answer {{"organisation", json::value {}}};
        if (there)
        {
            auto asked_in {store.invite_guest (named, true, asker.actor ())};
            if (!asked_in)
                return asked.refuse (asked_in.error ());
            answer["administrator"] = json::object {{"username", named},
                                                    {"pending", true}};
        }
        else
        {
            auto user {store.create_user (named, display_name.value_or (""), true,
                                          asker.actor (), email.value_or (""))};
            if (!user)
                return asked.refuse (user.error ());
            auto link {store.create_password_link (named, asker.actor ())};
            if (!link)
                return asked.refuse (link.error ());
            answer["administrator"] = json::object {{"username", named},
                                                    {"pending", false}};
            answer["link"] = link_json (asked.config, *link);
        }
        store.enter ("");
        answer["organisation"] =
            organisation_json (store, *store.organisation_by (made->id));
        return asked.give (201, answer);
    }
    auto found {names_organisation (parts[1]) ? store.organisation_by (parts[1])
                                              : std::nullopt};
    if (!found)
        return asked.refuse (404, "organisation.not-found",
                             "There is no such organisation.");
    if (method == "GET" || method == "HEAD")
        return asked.give (200, organisation_json (store, *found));
    if (method != "PATCH")
        return asked.not_allowed ();
    if (!asker.browser && !asker.device)
        return asked.forbidden ();
    auto body {asked.body ({"name", "short_name", "suspended", "quotas"})};
    OrganisationChange change;
    if (!body || !text_member (*body, "name", change.name, 1000) ||
        !text_member (*body, "short_name", change.slug) ||
        !bool_member (*body, "suspended", change.suspended) ||
        !quota_members (*body, change))
        return asked.unreadable ();
    auto changed {store.change_organisation (found->id, change, asker.actor ())};
    if (!changed)
        return asked.refuse (changed.error ());
    /* Shut, its companies run no more; let in again, they do. */
    bool shut {changed->state != "active"};
    if (shut != (found->state != "active"))
    {
        store.enter (found->id);
        for (auto& company : store.companies ())
            if (company.state == "active")
            {
                if (shut)
                    asked.outcome.stopped.push_back (company.id);
                else
                    asked.outcome.started.push_back (std::move (company));
            }
        store.enter ("");
    }
    return asked.give (200, organisation_json (store, *changed));
}

/* --- Registrations (design 24, section 3.2) ------------------------------ */

/* Those who ask for an organisation of their own and have shown that the
 * address is theirs, for the server's owner: listed, and answered with a
 * yes or a no. */
Outcome
registrations (Asked& asked, const std::vector<std::string>& parts)
{
    const auto& asker {asked.asker};
    const auto& method {asked.request.method};
    const auto& query {asked.request.query};
    auto& store {asked.store};
    if (!asker.owner ())
        return asked.forbidden ();
    store.enter ("");
    if (parts.size () == 1)
    {
        if (method != "GET" && method != "HEAD")
            return asked.not_allowed ();
        bool all {false};
        if (auto found {query.find ("all")}; found != query.end ())
        {
            if (found->second != "true" && found->second != "false")
                return asked.refuse (400, "request.invalid",
                                     "all is true or false.", "all");
            all = found->second == "true";
        }
        json::array items;
        for (const auto& registration : store.registrations (all))
            items.push_back (registration_json (registration));
        return asked.give (200, json::object {{"items", items}});
    }
    auto found {store.registration (parts[1])};
    if (!found || found->state == "unconfirmed")
        return asked.refuse (404, "registration.not-found",
                             "There is no such registration.");
    if (parts.size () == 2)
    {
        if (method != "GET" && method != "HEAD")
            return asked.not_allowed ();
        return asked.give (200, registration_json (*found));
    }
    if (method != "POST")
        return asked.not_allowed ();
    /* As for an organisation that the owner makes by hand: from a person. */
    if (!asker.browser && !asker.device)
        return asked.forbidden ();
    auto body {asked.body ({"approve"})};
    std::optional<bool> approve;
    if (!body || !bool_member (*body, "approve", approve) || !approve)
        return asked.unreadable ();
    auto decided {store.decide_registration (found->id, *approve,
                                             asked.config.default_quotas (),
                                             asker.actor ())};
    if (!decided)
        return asked.refuse (decided.error ());
    /* The person is told by mail before the owner is answered, so that
     * the answer can say whether they were. */
    asked.outcome.decided = *decided;
    return asked.give (200, registration_json (decided->registration));
}

/* --- Mail accounts, and what was sent ----------------------------------- */

/* The server's account (owner empty) or a company's. */
Outcome
mail_account (Asked& asked, const std::string& owner, bool may_read, bool may_change)
{
    const auto& method {asked.request.method};
    auto& store {asked.store};
    if (method == "GET" || method == "HEAD")
    {
        if (!may_read)
            return asked.forbidden ();
        auto account {store.mail_account (owner)};
        if (!account)
            return asked.refuse (404, "mail.no-account", "There is no mail account.");
        return asked.give (200, mail_account_json (*account));
    }
    if (method != "PUT" && method != "DELETE")
        return asked.not_allowed ();
    if (!may_change)
        return asked.forbidden ();
    if (method == "DELETE")
    {
        auto removed {store.remove_mail_account (owner, asked.asker.actor ())};
        if (!removed)
            return asked.refuse (removed.error ());
        return asked.done ();
    }
    if (!is_json (asked.request.header ("content-type")))
        return asked.unreadable ();
    auto change {read_account_change (asked.request.body)};
    if (!change)
        return asked.refuse (change.error ());
    auto record {change->account};
    record.owner = owner;
    bool keep {!change->password.has_value ()};
    if (change->password && !change->password->empty ())
    {
        auto key {mail_key (asked.config.mail_key_file ())};
        if (!key)
        {
            forget (*change->password);
            return asked.refuse (503, "server.unavailable",
                                 "The key that the passwords of mail accounts are sealed "
                                 "with cannot be read or made.");
        }
        record.sealed_password = seal (*key, *change->password);
        forget (*key);
        forget (*change->password);
    }
    auto set {store.set_mail_account (record, keep, asked.asker.actor ())};
    if (!set)
        return asked.refuse (set.error ());
    return asked.give (200, mail_account_json (*set));
}

Outcome
sent_list (Asked& asked, const std::string& owner)
{
    const auto& query {asked.request.query};
    if (asked.request.method != "GET" && asked.request.method != "HEAD")
        return asked.not_allowed ();
    auto number {[&query] (const char* name, int64_t lowest, int64_t highest)
                     -> std::optional<int64_t>
                 {
                     auto found {query.find (name)};
                     if (found == query.end ())
                         return 0;
                     int64_t value {0};
                     auto first {found->second.data ()};
                     auto last {first + found->second.size ()};
                     auto [end, failure] {std::from_chars (first, last, value)};
                     if (failure != std::errc {} || end != last || value < lowest ||
                         value > highest)
                         return std::nullopt;
                     return value;
                 }};
    auto limit {number ("limit", 1, 1000)};
    auto before {number ("after", 1, INT64_MAX)};
    if (!limit)
        return asked.refuse (400, "request.invalid", "The limit is 1 to 1000.", "limit");
    if (!before)
        return asked.refuse (400, "cursor.invalid",
                             "The cursor is not one that this list gave.", "after");
    SentQuery wanted;
    wanted.owner = owner;
    wanted.limit = (*limit ? static_cast<int> (*limit) : 100) + 1;
    wanted.before = *before;
    auto sent {asked.store.sent_mail (wanted)};
    bool more {sent.size () == static_cast<size_t> (wanted.limit)};
    if (more)
        sent.pop_back ();
    json::array items;
    for (const auto& one : sent)
        items.push_back (sent_mail_json (one));
    json::object page {{"items", items}};
    if (more)
        page["next"] = std::to_string (sent.back ().id);
    return asked.give (200, page);
}

/* A company's account and what it sent: for those of its members who
 * may send, and its account for its administrator to change. Nobody
 * else is told that the company exists. */
Outcome
company_mail (Asked& asked, const std::vector<std::string>& parts)
{
    const auto& asker {asked.asker};
    const auto& company {parts[1]};
    auto found {asked.store.company (company)};
    if (!found || found->state != "active" || asker.role.empty ())
        return asked.refuse (404, "company.not-found", "There is no such company.");
    if (!may_send_mail (asker.role))
        return asked.forbidden ();
    if (parts[2] == "mail")
        return sent_list (asked, company);
    return mail_account (asked, company, true, may_manage_mail (asker.role));
}

} // namespace

bool
may_send_mail (const std::string& role)
{
    return role == "administrator" || role == "accountant";
}

bool
may_manage_mail (const std::string& role)
{
    return role == "administrator";
}

json::object
user_json (const User& user)
{
    json::object out {{"username", user.username},
                      {"display_name", user.display_name},
                      {"state", user.state},
                      {"administrator", user.administrator},
                      {"two_factor", user.two_factor},
                      {"created_at", rfc3339 (user.created_at)}};
    json::array services;
    for (const auto& service : user.sign_in_services)
        services.push_back (json::value (service));
    out["sign_in_services"] = std::move (services);
    if (user.last_login_at)
        out["last_login_at"] = rfc3339 (user.last_login_at);
    if (!user.email.empty ())
        out["email"] = user.email;
    /* One whose account another organisation looks after, and whether
     * they have said yes to being let in here. */
    out["guest"] = user.guest;
    if (user.pending)
    {
        out["pending"] = true;
        out["asked_as_administrator"] = user.asked_as_administrator;
    }
    return out;
}

json::object
api_key_json (const ApiKey& key)
{
    json::object out {{"id", key.id},
                      {"name", key.name},
                      {"created_at", rfc3339 (key.created_at)},
                      {"revoked", key.revoked_at != 0}};
    if (!key.company.empty ())
        out["company"] = key.company;
    if (!key.role_cap.empty ())
        out["role"] = key.role_cap;
    if (key.expires_at)
        out["expires_at"] = rfc3339 (key.expires_at);
    if (key.last_used_at)
        out["last_used_at"] = rfc3339 (key.last_used_at);
    return out;
}

json::object
registration_json (const Registration& registration)
{
    json::object out;
    out["id"] = registration.id;
    out["organisation"] = registration.organisation;
    out["username"] = registration.username;
    out["display_name"] = registration.display_name;
    out["email"] = registration.email;
    out["state"] = registration.state;
    out["created_at"] = rfc3339 (registration.created_at);
    if (registration.confirmed_at)
        out["confirmed_at"] = rfc3339 (registration.confirmed_at);
    if (registration.decided_at)
        out["decided_at"] = rfc3339 (registration.decided_at);
    if (!registration.decided_by.empty ())
        out["decided_by"] = registration.decided_by;
    if (!registration.organisation_id.empty ())
        out["organisation_id"] = registration.organisation_id;
    return out;
}

std::string
link_address (const Config& config, const PasswordLink& link)
{
    return config.public_url + "/#set-password=" + link.token;
}

json::object
link_json (const Config& config, const PasswordLink& link)
{
    return {{"url", link_address (config, link)},
            {"expires_at", rfc3339 (link.expires_at)}};
}

int
failure_status_of (const std::string& code)
{
    return status_of (code);
}

bool
admin_address (const std::string& rest)
{
    auto parts {parts_of (rest)};
    if (parts.empty ())
        return false;
    if (parts[0] == "account")
        return parts.size () >= 2 && parts.size () <= 3 &&
            (parts[1] == "sessions" || parts[1] == "api-keys" ||
             parts[1] == "organisations");
    if (parts[0] == "organisation")
        return parts.size () == 1;
    if (parts[0] == "organisations")
        return parts.size () <= 2;
    if (parts[0] == "registrations")
        return parts.size () <= 2 || (parts.size () == 3 && parts[2] == "decision");
    if (parts[0] == "server")
        return parts.size () == 2 && parts[1] == "audit-log";
    if (parts[0] == "users")
        return parts.size () <= 3 || (parts.size () == 4 && parts[2] == "identities");
    if (parts[0] == "sign-in-services")
        return parts.size () <= 2;
    if (parts[0] == "audit-log" || parts[0] == "mail-account" || parts[0] == "mail" ||
        parts[0] == "sign-in-settings")
        return parts.size () == 1;
    if (parts[0] == "companies" && parts.size () == 3 &&
        (parts[2] == "mail-account" || parts[2] == "mail"))
        return true;
    return parts[0] == "companies" && parts.size () >= 3 && parts.size () <= 4 &&
        parts[2] == "members";
}

Outcome
admin_request (Store& store, const Config& config, const Asker& asker,
               const Request& request, const std::string& rest)
{
    Asked asked {store, config, asker, request, {}};
    auto parts {parts_of (rest)};
    if (!admin_address (rest))
        return asked.nothing ();
    for (const auto& part : parts)
        if (part.empty ())
            return asked.nothing ();
    if (parts[0] == "account")
        return parts[1] == "sessions" ? own_sessions (asked, parts)
            : parts[1] == "api-keys" ? own_keys (asked, parts)
                                     : own_organisations (asked, parts);
    if (parts[0] == "organisation")
        return own_organisation (asked);
    if (parts[0] == "organisations")
        return organisations (asked, parts);
    if (parts[0] == "registrations")
        return registrations (asked, parts);
    if (parts[0] == "server")
        return audit_log (asked, true);
    if (parts[0] == "users")
        return users (asked, parts);
    if (parts[0] == "audit-log")
        return audit_log (asked);
    if (parts[0] == "sign-in-settings")
        return sign_in_settings (asked);
    if (parts[0] == "sign-in-services")
        return sign_in_services (asked, parts);
    /* The server's account sends invitations: a key does not change
     * where they go, since whoever reads them can choose passwords. */
    if (parts[0] == "mail-account")
        return mail_account (asked, "", asker.administrator (),
                             asker.administrator () && asker.browser);
    if (parts[0] == "mail")
    {
        if (!asker.administrator ())
            return asked.forbidden ();
        return sent_list (asked, "");
    }
    if (parts[2] == "mail-account" || parts[2] == "mail")
        return company_mail (asked, parts);
    return members (asked, parts);
}

} // namespace gcse::gateway
