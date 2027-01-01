// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file front.cpp
 *  @brief The gateway between the transport and the book hosts.
 */

#include "front.hpp"

#include "backup.hpp"

#include "admin.hpp"
#include "companies.hpp"
#include "logins.hpp"
#include "mail.hpp"
#include "mailing.hpp"
#include "proxy-trust.hpp"
#include "secrets.hpp"
#include "sign-in.hpp"
#include "two-factor.hpp"

#include <http-message.hpp>
#include <log.hpp>
#include <roles.hpp>

#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/json.hpp>

#include <sys/stat.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <ctime>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>

namespace asio = boost::asio;
namespace json = boost::json;
using Steady = std::chrono::steady_clock;
using gcse::http::Exchange;
using gcse::http::Note;
using gcse::http::Request;
using gcse::http::Response;
using gcse::http::finish_response;
using gcse::http::problem;

namespace gcse::gateway
{

namespace
{

const std::string api_root {"/api/v1"};

/* Who a request is from, once that is known. */
struct Caller
{
    User user;
    std::optional<ApiKey> key;       ///< Set if a key let them in.
    std::optional<Session> session;  ///< Set if a browser's cookie did.
    std::string cookie;              ///< The value of that cookie.
    /** The organisation asks for a second factor and the user has none:
     *  the session reaches nothing but where one is turned on. */
    bool limited = false;
    /** Set if the token of a program that the user let in with a code
     *  did (design 22, section 5). Such a caller is as one with a key
     *  that reaches everything its owner does: what is for a browser
     *  alone is not for it. */
    std::optional<Session> device;
    std::string token;               ///< The value of that token.
    /** The organisation that the request is in (design 24, section 2.3):
     *  the user is as that organisation sees them. */
    std::optional<Organisation> organisation;
};

/* Whether a session is one that has to turn a second factor on before
 * it reaches anything else (design 22, section 2.4). One that was begun
 * some other way than with a password is not asked: the second factor is
 * then for whoever let the user in to ask for. */
bool
limited_session (const Store& database, const User& user, const Session& session)
{
    /* Asked of the user by any organisation that they are a member of:
     * the session is one, whichever of them it is used in. */
    return session.via == "password" && !user.two_factor &&
        database.two_factor_asked_of (user.username);
}

/* What the control database is asked about a request, in one go. */
struct Known
{
    std::optional<Caller> caller;
    /** The request came with a cookie that is no session (any more). */
    bool session_ended = false;
    /** The company that the request is for, as the caller reaches it;
     *  nothing if they do not. */
    std::optional<Reach> company;
    /** The companies that the caller reaches; filled in when asked for. */
    std::vector<Reach> companies;
    /** The other companies there are; filled in when an administrator of
     *  the organisation asks for all of them. */
    std::vector<CompanyRecord> others;
    /** The organisations that the caller is in; filled in with the
     *  companies, which say which of them they belong to. */
    std::vector<Belonging> organisations;
    /** The request names an organisation that is not the caller's to ask
     *  in, or is none. */
    bool elsewhere = false;
};

/* Ask in the organisation that a request from nobody yet is about: the
 * one that it names, or the only one there is. Nothing if there is no
 * such organisation that lets anybody in; no organisation is then asked
 * in. */
std::optional<Organisation>
enter_named (Store& database, const std::string& named, bool short_name_only = false)
{
    std::optional<Organisation> found;
    if (!named.empty ())
        found = database.organisation_by (named, short_name_only);
    else if (auto all {database.organisations ()}; all.size () == 1)
        found = all.front ();
    if (found && found->state != "active")
        found.reset ();
    database.enter (found ? found->id : std::string {});
    return found;
}

std::string
lower (std::string text)
{
    for (auto& letter : text)
        if (letter >= 'A' && letter <= 'Z')
            letter = static_cast<char> (letter - 'A' + 'a');
    return text;
}

bool
is_company_id (const std::string& text)
{
    return text.size () == 32 &&
        text.find_first_not_of ("0123456789abcdef") == std::string::npos;
}

/* The address as it came is passed on to the book host as it is. That is
 * only safe if it cannot be read in two ways: nothing encoded that would
 * change which path it is, nothing that leads out of the company. */
bool
plain_target (const std::string& target)
{
    auto path {lower (target.substr (0, target.find ('?')))};
    for (const char* refused : {"%2f", "%5c", "%2e", "%00", "//", "/../", "\\"})
        if (path.find (refused) != std::string::npos)
            return false;
    if (path.size () >= 3 && path.compare (path.size () - 3, 3, "/..") == 0)
        return false;
    return std::none_of (target.begin (), target.end (), [] (unsigned char c)
                         { return c < 0x21 || c == 0x7f; });
}

std::string
one_decimal (double value)
{
    char text[32];
    std::snprintf (text, sizeof text, "%.1f", value);
    return text;
}

Response
json_response (int status, const json::value& value)
{
    Response response;
    response.status = status;
    response.headers.emplace_back ("Content-Type", "application/json");
    response.body = json::serialize (value);
    return response;
}

/* The role that the book host is told: what the caller's membership
 * gives, and no more than the key they came with may do. */
std::string
effective_role (const Reach& reach, const std::optional<ApiKey>& key)
{
    if (!key || key->role_cap.empty ())
        return reach.role;
    auto has {gcse::http::parse_role (reach.role)};
    auto cap {gcse::http::parse_role (key->role_cap)};
    if (!has || !cap)
        return "reader";
    return gcse::http::role_name (gcse::http::lower_role (*has, *cap));
}

/* Whether the caller asks as an administrator of the organisation. A key
 * that is for one company, or may do no more than a role, has nothing to
 * do with what belongs to no company, whoever its owner is. */
bool
administrator (const Caller& caller)
{
    return caller.user.administrator &&
        (!caller.key || (caller.key->company.empty () && caller.key->role_cap.empty ()));
}

/* Whether the caller asks as the one who looks after the server's
 * organisations (design 24, section 2.6). A key is of one organisation and
 * has nothing to do with the others. */
bool
server_owner (const Caller& caller)
{
    return caller.user.server_owner && !caller.key;
}

/* What the caller may do that belongs to no company. */
json::array
server_permissions (const Caller& caller)
{
    json::array permissions;
    if (administrator (caller))
        for (const std::string_view name :
             {"users.manage", "companies.create", "companies.remove", "audit.read",
              "mail.manage"})
            /* A key does not take a company away, and neither does a
             * program that was let in with a code. */
            if ((!caller.key && !caller.device) || name != "companies.remove")
                permissions.emplace_back (name);
    if (server_owner (caller))
        permissions.emplace_back ("organisations.manage");
    return permissions;
}

/* What the caller may do in a company with this role: what the role lets
 * them do with its books, and, for its administrator, to see to who its
 * members are. That last one is the gateway's alone to give. */
json::array
company_permissions (const std::string& role)
{
    json::array permissions;
    if (auto parsed {gcse::http::parse_role (role)})
        for (const auto& name : gcse::http::permission_names (*parsed))
            permissions.emplace_back (name);
    if (role == "administrator")
        permissions.emplace_back ("members.manage");
    if (may_send_mail (role))
        permissions.emplace_back ("mail.send");
    if (may_manage_mail (role))
        permissions.emplace_back ("mail.manage");
    return permissions;
}

json::object
organisation_json (const Organisation& organisation)
{
    return json::object {{"id", organisation.id},
                         {"short_name", organisation.slug},
                         {"name", organisation.name}};
}

json::object
access_json (const CompanyRecord& company, const std::string& role, const char* state,
             const std::vector<Belonging>& organisations = {})
{
    json::object item {{"id", company.id},
                       {"name", company.name},
                       {"state", state},
                       {"role", role}};
    if (!company.organisation_number.empty ())
        item["organisation_number"] = company.organisation_number;
    item["permissions"] = company_permissions (role);
    for (const auto& belonging : organisations)
        if (belonging.organisation.id == company.organisation)
            item["organisation"] = organisation_json (belonging.organisation);
    return item;
}

/* What a book host's answer may carry on to the caller. Everything that
 * every answer carries is put on by the gateway itself. */
const std::set<std::string> answer_headers {
    "content-type", "etag", "location", "retry-after", "allow",
    "idempotent-replay", "cache-control",
    /* Only a file has these: see content_answer() of the book host. */
    "content-disposition", "content-security-policy"};

/* What of a request is the book host's to know. Who the caller is, it is
 * told by the gateway; what the caller showed the gateway stays here. */
const std::vector<std::pair<const char*, const char*>> request_headers {
    {"accept", "Accept"},
    {"accept-language", "Accept-Language"},
    {"content-type", "Content-Type"},
    {"if-match", "If-Match"},
    {"if-none-match", "If-None-Match"},
    {"idempotency-key", "Idempotency-Key"},
    {"last-event-id", "Last-Event-ID"},
    /* Which of the caller's windows it is: what it changes is told with
     * it. It names nobody. */
    {"x-gcse-client", "X-GCSE-Client"}};

/* A text for a header of a request to a book host: percent-encoded, since
 * a header is not for every character. */
std::string
header_text (const std::string& text)
{
    static const char digits[] {"0123456789ABCDEF"};
    std::string out;
    for (unsigned char c : text)
    {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')
            out += static_cast<char> (c);
        else
        {
            out += '%';
            out += digits[c >> 4];
            out += digits[c & 15];
        }
    }
    return out;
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

/* The body of a request as an object with exactly these texts in it, each
 * of 1 to its longest in bytes; nothing if it is anything else. */
std::optional<std::map<std::string, std::string>>
read_texts (const std::string& body,
            const std::vector<std::pair<const char*, size_t>>& wanted)
{
    boost::system::error_code unreadable;
    auto parsed {json::parse (body, unreadable)};
    if (unreadable || !parsed.is_object () ||
        parsed.as_object ().size () != wanted.size ())
        return std::nullopt;
    std::map<std::string, std::string> texts;
    for (const auto& [name, longest] : wanted)
    {
        auto value {parsed.as_object ().if_contains (name)};
        if (!value || !value->is_string () || value->as_string ().empty () ||
            value->as_string ().size () > longest ||
            value->as_string ().find ('\0') != json::string::npos)
            return std::nullopt;
        texts[name] = std::string {value->as_string ()};
    }
    return texts;
}

/* A session that was just begun, and whose it is. */
struct LetIn
{
    NewSession made;
    User user;
    bool limited = false;
    std::optional<Organisation> organisation; ///< Where the user is seen from.
};

/* How the password of a login was judged, off the network thread. */
struct Judged
{
    bool right = false;
    /** The same password stored with the cost of today, if the stored
     *  form is of an older one. */
    std::optional<std::string> stored_anew;
};

} // namespace

struct Front::Impl : std::enable_shared_from_this<Front::Impl>
{
    Impl (asio::io_context& context, FrontSettings s, StoreThread& t, Supervisor& v)
        : net {context}, settings {std::move (s)}, store {t}, supervisor {v}
    {
        public_authority = settings.config.public_url.substr (
            settings.config.public_url.find ("://") + 3);
        /* A cookie whose name begins with __Host- is taken by a browser
         * only over TLS, for this host alone and for all of its paths: no
         * other site on a neighbouring name can plant one. Without TLS
         * (this machine itself) the port is in the name, since cookies do
         * not tell ports apart. */
        port = settings.listen_authority.substr (settings.listen_authority.rfind (':'));
        cookie_name = settings.config.secure ()
            ? std::string {"__Host-gcse_session"}
            : "gcse_session_" + port.substr (1);
        sign_in_cookie_name = settings.config.secure ()
            ? std::string {"__Host-gcse_sign_in"}
            : "gcse_sign_in_" + port.substr (1);
        https::Options asking;
        asking.allow_private_hosts = settings.config.sign_in.allow_private_hosts;
        asking.ca_file = settings.config.sign_in.ca_file;
        asking.timeout = settings.config.sign_in.timeout;
        services = std::make_shared<SignInServices> (std::move (asking));
        boost::system::error_code unreadable;
        auto parsed {json::parse (settings.catalog, unreadable)};
        if (!unreadable && parsed.is_object ())
            catalog = parsed.as_object ();
    }

    /* Whether the book hosts make PDFs: what gcse-server said when it was
     * asked for its catalog. */
    bool makes_pdfs () const
    {
        auto pdf {catalog.if_contains ("pdf")};
        auto available {pdf && pdf->is_object ()
                            ? pdf->as_object ().if_contains ("available")
                            : nullptr};
        return available && available->is_bool () && available->as_bool ();
    }

    asio::io_context& net;
    FrontSettings settings;
    StoreThread& store;
    Supervisor& supervisor;
    std::string public_authority;
    std::string port; ///< ":PORT", as it is listened on.
    std::string cookie_name;
    std::string sign_in_cookie_name;
    json::object catalog;
    bool stopping = false;
    /* The companies of organisations that were shut, as their book hosts
     * were when they ended. */
    std::map<std::string, HostSpec> shut_out;

    /* A stream of events that is open, and what it was opened with. */
    struct Open
    {
        Listening listening;
        std::shared_ptr<Exchange> exchange;
    };

    /* Touched on the network thread only. */
    std::map<std::string, size_t> in_flight; ///< Requests, by company.
    std::map<std::string, size_t> streaming; ///< Streams, by company.
    std::map<std::string, size_t> listening; ///< Streams, by session.
    std::map<std::shared_ptr<UpstreamStream>, Open> streams;
    Throttle throttle;
    /* Codes of the second factor that were wrong, by user: counted apart
     * from the passwords, so that a right password never opens the way
     * to more guesses at a code. Only a right code forgets them. */
    Throttle codes;
    /* Short codes of programs that ask to be let in, typed wrong, by the
     * user who typed them. A right one forgets nothing. */
    Throttle device_tries;
    /* Tries that failed, by the address they came from, where that is
     * known: across all names. */
    Addresses addresses;
    Hashers hashers {net};
    /* Where companies are made: one at a time, a few may wait. */
    Hashers makers {net, 1, 4};
    /* Where messages are handed in: each may take a minute. */
    Hashers mailers {net, 2, 8};
    /* Where sign-in services are asked: a slow one holds up nothing but
     * sign-ins through services. What is asked there holds the services
     * and nothing else of this object. */
    Hashers fetchers {net, 2, 8};
    std::shared_ptr<SignInServices> services;

    /* A sign-in through a service that is on its way: what the browser
     * was sent off with, until it comes back or ten minutes have gone. */
    struct SigningIn
    {
        std::string service;
        std::string issuer;
        std::string nonce;
        std::string verifier;
        std::string binding; ///< The checksum of the browser's cookie.
        Steady::time_point began;
        std::string organisation; ///< Whose service it is: its id.
    };
    static constexpr size_t most_signing_in = 1000;
    static constexpr std::chrono::minutes signing_in_for {10};
    std::map<std::string, SigningIn> signing_in; ///< By the checksum of the state.
    std::deque<std::pair<std::string, Steady::time_point>> signing_in_order;
    /* How much the companies store (design 24, section 3.1): measured on
     * a thread of its own, one measuring at a time, all of them or the
     * ones that were just added to. And the organisations that store as
     * much as they may, as it was last measured: a file is not read from
     * the network to be refused afterwards. */
    Hashers measurers {net, 1, 2};
    asio::steady_timer measure_timer {net};
    bool measuring = false;
    bool measure_all = false;
    std::map<std::string, CompanyRecord> to_measure;
    std::set<std::string> stored_full;
    std::map<std::string, size_t> mailing; ///< Messages on their way, by account.
    std::set<std::string> mailing_keys;    ///< Their Idempotency-Keys, by account.
    asio::steady_timer sweep_timer {net};
    bool sweeping = false;
    /* On a person's own machine: the codes that let a browser in, by
     * their checksums, with when each stops being good; when something
     * was last asked of the gateway; and the clock that ends it when
     * nobody has a window open. */
    static constexpr size_t most_local_codes = 16;
    static constexpr std::chrono::seconds local_code_for {60};
    std::map<std::string, Steady::time_point> local_codes;
    Steady::time_point last_asked {Steady::now ()};
    asio::steady_timer quit_timer {net};
    bool quitting = false;

    /* One request, from when it is read until it is answered. */
    struct Turn
    {
        std::shared_ptr<Exchange> exchange;
        Note note;
        Steady::time_point began {Steady::now ()};
        bool head = false;
        bool file_read = false; ///< A file came with it, and has been read.
        /** It came from the reverse proxy that the settings say is
         *  believed. Of no other request is any of the proxy's headers
         *  looked at. */
        bool proxied = false;
        /** The address that it first came from, if that is known. */
        std::string client;
        /** The id of the organisation that it is in, once that is settled;
         *  empty before, and for what is in none. */
        std::string organisation;
    };
    using TurnPtr = std::shared_ptr<Turn>;

    /* Ask the control database in the organisation that the request is
     * in. What is asked straight of the store is asked in none. */
    template <typename Task, typename Then>
    void ask (const TurnPtr& turn, Task task, Then then)
    {
        store.ask_in (turn->organisation, std::move (task), std::move (then));
    }

    /* --- Answers ------------------------------------------------------- */

    void answer (const TurnPtr& turn, Response response)
    {
        finish_response (response, turn->note.request_id);
        if (turn->head)
            gcse::http::drop_body (response);
        turn->exchange->respond (std::move (response), turn->note);
    }

    void refuse (const TurnPtr& turn, int status, const char* code,
                 const std::string& detail, int retry_after = 0)
    {
        auto response {problem (status, code, detail, "", turn->note.request_id)};
        if (retry_after)
        {
            std::erase_if (response.headers, [] (const auto& header)
                           { return header.first == "Retry-After"; });
            response.headers.emplace_back ("Retry-After", std::to_string (retry_after));
        }
        answer (turn, std::move (response));
    }

    void refuse (const TurnPtr& turn, const Failure& failure, int status)
    {
        answer (turn, problem (status, failure.code, failure.detail, failure.field,
                               turn->note.request_id));
    }

    /* --- The cookie ---------------------------------------------------- */

    /* Not for scripts to read, not sent along from other sites. Without
     * Max-Age it ends with the browser; the session itself ends on the
     * server. An empty value asks the browser to forget it. */
    std::string session_cookie (const std::string& value) const
    {
        return cookie_name + "=" + value + "; Path=/" +
            (settings.config.secure () ? "; Secure" : "") +
            "; HttpOnly; SameSite=Strict" + (value.empty () ? "; Max-Age=0" : "");
    }

    /* The value that a page of the server's own sends with every change:
     * derived from the cookie with a key that only the gateway has, so
     * that nothing is stored and no other site can come by it. */
    std::string csrf_of (const std::string& cookie) const
    {
        return keyed_hash (settings.csrf_key, cookie);
    }

    /* A browser sends a cookie with whatever a page asks of this address,
     * also a page of another site. What changes something, or signs in,
     * has to come from the server's own page: a browser says where a
     * request comes from, and another origin was refused already. */
    bool from_own_page (const Request& request) const
    {
        auto site {request.header ("sec-fetch-site")};
        return request.header ("origin") && (!site || *site == "same-origin");
    }

    json::object session_json (const Caller& caller) const
    {
        json::object session {{"user", caller.user.username},
                              {"display_name", caller.user.display_name},
                              {"login", caller.session ? "browser"
                                        : caller.device ? "device" : "token"},
                              {"permissions", server_permissions (caller)}};
        if (caller.session)
        {
            session["csrf_token"] = csrf_of (caller.cookie);
            session["via"] = caller.session->via;
            /* A session that the proxy began ends at the proxy: here it
             * would only be begun again. */
            if (caller.session->via == "proxy" &&
                !settings.config.trusted_proxy.sign_out_url.empty ())
                session["sign_out_url"] = settings.config.trusted_proxy.sign_out_url;
        }
        if (caller.limited)
            session["enrolment_required"] = true;
        if (caller.organisation)
        {
            session["organisation"] = organisation_json (*caller.organisation);
            session["organisation"].as_object ()["administrator"] =
                administrator (caller);
        }
        return session;
    }

    Actor actor (const TurnPtr& turn, const std::string& name, const char* login) const
    {
        return Actor {name, login, turn->note.request_id, turn->client};
    }

    /* --- A request ----------------------------------------------------- */

    void handle (std::shared_ptr<Exchange> exchange)
    {
        auto turn {std::make_shared<Turn> ()};
        turn->exchange = std::move (exchange);
        /* The id of the request is the gateway's own. One that a caller
         * sends is not taken: it would be in the book host's log as if
         * the gateway had said it. */
        turn->note.request_id = random_hex (8);
        const auto& request {turn->exchange->request ()};
        turn->head = request.method == "HEAD";
        last_asked = Steady::now ();
        whose_connection (turn);
        take_up (turn);
    }

    /* --- The reverse proxy (design 22, section 4) ---------------------- */

    /* Whether the request is the proxy's, and where it first came from.
     * Settled once, before anything else looks at the request. */
    void whose_connection (const TurnPtr& turn) const
    {
        const auto& request {turn->exchange->request ()};
        const auto& trust {settings.config.trusted_proxy};
        turn->proxied = trust.any () &&
            from_proxy (trust, request.peer, request.local_socket, request.headers);
        if (turn->proxied && !trust.client_address_header.empty ())
        {
            if (auto forwarded {request.header (trust.client_address_header)})
                turn->client = client_address (trust, *forwarded);
        }
        else if (!turn->proxied && !request.local_socket)
        {
            /* Called straight from another machine: the caller is at the
             * other end. From this machine itself there is no telling
             * which program it is, and no address worth the name. */
            if (auto peer {parse_address (request.peer)}; peer && !loopback (*peer))
                turn->client = address_text (*peer);
        }
        turn->note.client = turn->client;
    }

    /* The user that the proxy has signed in, as the proxy says it. Nothing
     * unless the request is the proxy's: a header that anybody else sends
     * is never read. */
    std::optional<std::string> proxy_user (const TurnPtr& turn) const
    {
        const auto& trust {settings.config.trusted_proxy};
        if (!turn->proxied || trust.user_header.empty ())
            return std::nullopt;
        auto said {header_said (turn->exchange->request ().header (trust.user_header),
                                64)};
        if (!said)
            return std::nullopt;
        return lower (std::move (*said));
    }

    /* Begin a session for the user that the proxy names, and answer with
     * it as a session that is read. */
    void sign_in_by_proxy (const TurnPtr& turn, const std::string& username)
    {
        const auto& request {turn->exchange->request ()};
        const auto& trust {settings.config.trusted_proxy};
        auto said {[&] (const std::string& header, size_t longest)
                   {
                       return header.empty ()
                           ? std::string {}
                           : header_said (request.header (header), longest)
                                 .value_or (std::string {});
                   }};
        auto name {said (trust.name_header, 200)};
        auto email {said (trust.email_header, 254)};
        auto user_agent {request.header ("user-agent")};
        std::string agent {user_agent ? *user_agent : std::string {}};
        store.ask (
            [username, name, email, agent, create = trust.create_users,
             organisation = trust.organisation,
             by = actor (turn, username, "proxy")] (Store& database)
            {
                /* A user that the proxy is the first to name is made in
                 * the organisation that the settings say, or in the only
                 * one there is; where there is neither, nobody is made. */
                enter_named (database, organisation);
                return database.sign_in_by_proxy (username, name, email, create, agent, by);
            },
            [self = shared_from_this (), turn] (std::optional<Result<SignedIn>> in)
            {
                if (!in)
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The server cannot answer right now.");
                if (!*in)
                {
                    /* Nobody here, as far as the gateway goes: the proxy
                     * let in one that has no user, or one that is shut
                     * out. Not an entry of the log each time a page is
                     * opened; a line where the server's own are. */
                    gcse::http::log_event ({{"event", "sign-in"},
                                            {"way", "proxy"},
                                            {"outcome", in->error ().code},
                                            {"request_id", turn->note.request_id}});
                    auto response {problem (403, in->error ().code.c_str (),
                                            in->error ().detail, "",
                                            turn->note.request_id)};
                    response.headers.emplace_back ("Set-Cookie",
                                                   self->session_cookie (""));
                    return self->answer (turn, std::move (response));
                }
                turn->note.user = (*in)->user.username;
                const auto& made {(*in)->made};
                Caller caller {(*in)->user, std::nullopt, made.session, made.token,
                               false};
                caller.organisation = (*in)->organisation;
                auto response {json_response (200, self->session_json (caller))};
                response.headers.emplace_back ("Set-Cookie",
                                               self->session_cookie (made.token));
                self->answer (turn, std::move (response));
            });
    }

    /* A session that the proxy began is good for as long as the proxy
     * says that the same user is signed in. When it says another, or
     * nobody, or the request is not the proxy's at all, the session is
     * over: the cookie alone lets nobody in. */
    void proxy_session_over (const TurnPtr& turn, const Caller& caller, bool begin_anew)
    {
        store.ask (
            [cookie = caller.cookie,
             by = actor (turn, caller.user.username, "proxy")] (Store& database)
            { return database.end_session (cookie, by); },
            [self = shared_from_this (), turn, begin_anew,
             handle = caller.session->handle] (std::optional<bool> ended)
            {
                if (!ended)
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The server cannot answer right now.");
                self->end_streams ([&] (const Open& open)
                                   { return open.listening.session == handle; });
                if (begin_anew)
                    if (auto user {self->proxy_user (turn)})
                        return self->sign_in_by_proxy (turn, *user);
                auto response {problem (401, "session.ended", "The session has ended.",
                                        "", turn->note.request_id)};
                response.headers.emplace_back ("Set-Cookie", self->session_cookie (""));
                self->answer (turn, std::move (response));
            });
    }

    /* Settle what is asked, by whom, and whether it is theirs to ask. For
     * a file this is done twice: before it is read, and when it has come,
     * since the caller may have lost what they had meanwhile. */
    void take_up (const TurnPtr& turn)
    {
        const auto& request {turn->exchange->request ()};

        /* Who the caller is, the book host is told by the gateway and by
         * nobody else. A caller that tries to say it is refused, not
         * tidied up. */
        for (const auto& [name, value] : request.headers)
            if (name.rfind ("x-gcse-", 0) == 0 && name != "x-gcse-csrf" &&
                name != "x-gcse-client" && name != "x-gcse-organisation")
                return refuse (turn, 400, "request.invalid",
                               "The header " + name + " is not for a caller to send.");
        if (request.header ("expect") && !turn->exchange->body_pending () &&
            !turn->file_read)
            return refuse (turn, 417, "request.invalid", "Expect is not taken.");
        if (auto coding {request.header ("transfer-encoding")};
            coding && lower (*coding) != "chunked")
            return refuse (turn, 400, "request.invalid",
                           "The transfer encoding is not one that is taken.");

        /* Addressed to this server, by one of its two names: the one that
         * users open and the one it listens on. */
        /* On a person's own machine the page is only ever opened at the
         * address that is listened on, so the other name is not taken. */
        auto host {request.header ("host")};
        if (!host || (*host != public_authority && *host != settings.listen_authority &&
                      (settings.config.local || *host != "localhost" + port)))
            return refuse (turn, 400, "request.host",
                           "The request is not addressed to this server.");

        /* On a person's own machine there is no sign-in, so nobody else
         * on the machine is let in at all: the program at the other end has
         * to be one of the user that runs this one. It is the kernel that
         * says whose it is, and who it does not say is nobody. A code or a
         * cookie that another user of the machine got hold of is then of
         * no use to a program of theirs. */
        if (settings.config.local && settings.config.local_mode.own_user_only &&
            request.peer_user != static_cast<long> (::geteuid ()))
            return refuse (turn, 403, "request.other-user",
                           "Only the user that runs the program is let in.");

        /* Outside the API are the files of the web client, for anyone who
         * can reach the server: they hold no secrets. */
        if (request.path != "/api" && request.path.rfind ("/api/", 0) != 0)
        {
            /* To a sign-in service and back from it: the one thing that a
             * browser asks of the gateway on its way from another site. */
            if (request.path.rfind ("/sign-in/", 0) == 0)
                return through_service (turn);
            if (!settings.web || (request.method != "GET" && request.method != "HEAD"))
                return refuse (turn, 404, "not-found", "There is nothing at this address.");
            auto if_none_match {request.header ("if-none-match")};
            auto etag {if_none_match ? *if_none_match : std::string {}};
            if (etag.size () >= 2 && etag.front () == '"' && etag.back () == '"')
                etag = etag.substr (1, etag.size () - 2);
            auto response {settings.web->get (request.path, etag)};
            /* The files say for themselves how long they hold; the rest
             * is what every answer carries. */
            return answer (turn, std::move (response));
        }

        /* No page of another site gets to call the API with what a
         * browser sends along by itself. */
        if (auto origin {request.header ("origin")};
            origin && *origin != settings.config.public_url &&
            *origin != "http://" + settings.listen_authority &&
            (settings.config.local || *origin != "http://localhost" + port))
            return refuse (turn, 403, "request.origin",
                           "Requests from other sites are not taken.");
        if (auto site {request.header ("sec-fetch-site")};
            site && *site != "same-origin" && *site != "none")
            return refuse (turn, 403, "request.origin",
                           "Requests from other sites are not taken.");

        if (request.path.rfind (api_root + "/", 0) != 0)
            return refuse (turn, 404, "not-found", "There is nothing at this address.");
        auto rest {request.path.substr (api_root.size ())};
        bool reads {request.method == "GET" || request.method == "HEAD"};

        /* The server's own information: for anyone, logged in or not. */
        if (rest == "/health" || rest == "/server" || rest == "/openapi.yaml")
        {
            if (!reads)
                return refuse (turn, 405, "method.not-allowed",
                               "The address is only read.");
            if (rest == "/health")
                return answer (turn, json_response (200, json::object {{"status", "ok"}}));
            if (rest == "/server")
                return about_server (turn);
            std::ifstream file {settings.openapi_file, std::ios::binary};
            if (!file)
                return refuse (turn, 404, "not-found",
                               "The description of the API is not at hand.");
            std::ostringstream text;
            text << file.rdbuf ();
            Response response;
            response.headers.emplace_back ("Content-Type", "application/yaml");
            response.body = text.str ();
            return answer (turn, std::move (response));
        }

        /* Everything else is for someone, and the company it is for has
         * to be one that they reach. */
        std::string company;
        if (rest.rfind ("/companies/", 0) == 0)
        {
            auto after {rest.substr (std::string {"/companies/"}.size ())};
            company = after.substr (0, after.find ('/'));
            /* An id is 32 hexadecimal digits. Anything else is no company,
             * whoever asks: it is never looked up, and never a part of an
             * address that is passed on. */
            if (!is_company_id (company) || !plain_target (request.target))
                return refuse (turn, 404, "company.not-found",
                               "There is no such company.");
        }

        /* Signing in and choosing a password: for one who is nobody yet.
         * A cookie that comes along is not looked at. */
        if (rest == "/session" && request.method == "POST")
            return sign_in (turn);
        if (rest == "/session" && !reads && request.method != "DELETE")
            return refuse (turn, 405, "method.not-allowed",
                           "A session is begun, read and ended.");
        if (rest == "/password-link" && !settings.config.local)
        {
            if (request.method != "POST")
                return refuse (turn, 405, "method.not-allowed",
                               "A link is used, and nothing else.");
            return choose_password (turn);
        }

        /* One who asks for an organisation of their own, and the link that
         * shows the address to be theirs (design 24, section 3.2): nobody
         * yet, either. What the server's owner does with them is further
         * down, for one who is signed in. */
        if (settings.config.registration.on () &&
            ((rest == "/registrations" && request.method == "POST") ||
             rest == "/registrations/confirmation"))
        {
            if (request.method != "POST")
                return refuse (turn, 405, "method.not-allowed",
                               "A registration is confirmed with POST.");
            return rest == "/registrations" ? ask_to_register (turn)
                                            : confirm_registration (turn);
        }

        /* The program that started the gateway on a person's own machine
         * asks for a code to open a browser with. */
        if (rest == "/local/codes")
        {
            if (!settings.config.local)
                return refuse (turn, 404, "not-found", "There is nothing at this address.");
            if (request.method != "POST")
                return refuse (turn, 405, "method.not-allowed",
                               "A code is asked for with POST.");
            return local_code (turn);
        }
        if (settings.config.local && rest == "/password-link")
            return refuse (turn, 404, "not-found", "There is nothing at this address.");

        /* A program that asks to be let in with a code, and asks how
         * that has gone: nobody yet, either. */
        if (rest == "/device-codes" || rest == "/device-codes/token")
        {
            if (request.method != "POST")
                return refuse (turn, 405, "method.not-allowed",
                               "A request to be let in is made, and asked about, "
                               "with POST.");
            return rest == "/device-codes" ? begin_device (turn) : ask_device (turn);
        }

        /* Who is it? One way of saying so in each request. */
        std::string token;
        auto authorization {request.header ("authorization")};
        auto cookie {gcse::http::cookie_value (request, cookie_name)};
        if (authorization)
        {
            if (cookie)
                return refuse (turn, 400, "request.invalid",
                               "A key and a session cookie in one request are not "
                               "taken.");
            const std::string scheme {"Bearer "};
            if (authorization->rfind (scheme, 0) == 0)
                token = authorization->substr (scheme.size ());
            if (token.empty ())
                return refuse (turn, 401, "auth.required",
                               "The request does not say who it is from.");
        }
        else if (!cookie)
        {
            /* Nothing of the caller's own says who it is. Where a proxy
             * signs users in, the session is begun when it is first asked
             * for; everything else then comes with its cookie. */
            if (rest == "/session" && request.method == "GET")
                if (auto user {proxy_user (turn)})
                    return sign_in_by_proxy (turn, *user);
            return refuse (turn, 401, "auth.required",
                           "The request does not say who it is from.");
        }

        /* Which organisation it is asked in, where the address does not
         * say (design 24, section 2.3). */
        std::string named;
        if (auto said {request.header ("x-gcse-organisation")})
        {
            if (!names_organisation (*said))
                return refuse (turn, 404, "organisation.not-found",
                               "There is no such organisation.");
            named = *said;
        }

        bool list {rest == "/companies"};
        auto all {request.query.find ("all")};
        bool every {list && all != request.query.end () && all->second == "true"};
        store.ask (
            [token, cookie, company, list, every, named] (Store& database)
            {
                Known known;
                std::optional<ApiKey> key;
                if (cookie)
                {
                    auto holder {database.session_holder (*cookie)};
                    if (!holder)
                    {
                        known.session_ended = true;
                        return known;
                    }
                    known.caller = Caller {holder->user, std::nullopt,
                                           holder->session, *cookie};
                }
                else if (token.rfind (Store::device_prefix, 0) == 0)
                {
                    /* The token of a program that was let in with a code:
                     * a session, but none that a cookie opens. */
                    auto holder {database.device_holder (token)};
                    if (!holder)
                        return known;
                    known.caller = Caller {holder->user, std::nullopt, std::nullopt, ""};
                    known.caller->device = holder->session;
                    known.caller->token = token;
                }
                else
                {
                    auto holder {database.api_key_holder (token)};
                    if (!holder)
                        return known;
                    known.caller = Caller {holder->user, holder->key, std::nullopt, ""};
                    key = holder->key;
                }
                const auto username {known.caller->user.username};
                /* The organisation: the company's, the one that is named,
                 * or the caller's own. A key is of one organisation and
                 * asks in no other; a user asks in those that they are a
                 * member of. What is not theirs to ask in is as if it were
                 * not there. */
                auto home {key ? key->organisation
                               : database.default_organisation (username)};
                auto where {home};
                bool reached {true};
                if (!company.empty ())
                    where = database.organisation_of_company (company);
                else if (!named.empty ())
                {
                    auto found {database.organisation_by (named)};
                    where = found ? found->id : std::string {};
                }
                if (where != home)
                {
                    reached = !where.empty () && !key;
                    if (reached)
                    {
                        database.enter (where);
                        auto there {database.user (username)};
                        reached = there && there->member;
                    }
                    known.elsewhere = !reached && company.empty ();
                    if (!reached)
                        where = home;
                }
                database.enter (where);
                if (auto seen {database.user (username)}; seen && seen->member)
                    known.caller->user = *seen;
                known.caller->organisation = database.this_organisation ();
                if (known.caller->session)
                    known.caller->limited = limited_session (
                        database, known.caller->user, *known.caller->session);
                /* A key that is for one company reaches no other. */
                auto within {[&key] (const std::string& id)
                             { return !key || key->company.empty () ||
                                   key->company == id; }};
                if (!company.empty () && reached && within (company))
                    if (auto found {database.company (company)};
                        found && found->state == "active")
                        if (auto role {database.member_role (username, company)})
                            known.company = Reach {*found, *role};
                if (list)
                {
                    for (auto& reach : database.companies_of (username))
                        if (within (reach.company.id) &&
                            (!key || reach.company.organisation == key->organisation) &&
                            reach.company.state == "active")
                            known.companies.push_back (std::move (reach));
                    known.organisations = database.organisations_of (username);
                }
                /* Every company there is, for an administrator of the
                 * organisation who asks for them: the ones they have no
                 * role in come without one. */
                if (every)
                    for (auto& one : database.companies ())
                        if (one.state == "active" &&
                            std::none_of (known.companies.begin (),
                                          known.companies.end (),
                                          [&one] (const Reach& reach)
                                          { return reach.company.id == one.id; }))
                            known.others.push_back (std::move (one));
                return known;
            },
            [self = shared_from_this (), turn, rest, company,
             reads] (std::optional<Known> known)
            {
                if (!known)
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The server cannot answer right now.");
                bool asks_who {rest == "/session" &&
                               turn->exchange->request ().method == "GET"};
                if (known->session_ended && asks_who)
                    if (auto user {self->proxy_user (turn)})
                        return self->sign_in_by_proxy (turn, *user);
                if (known->session_ended)
                {
                    /* The browser is asked to forget what is no session. */
                    auto response {problem (401, "session.ended",
                                            "The session has ended.", "",
                                            turn->note.request_id)};
                    response.headers.emplace_back ("Set-Cookie",
                                                   self->session_cookie (""));
                    return self->answer (turn, std::move (response));
                }
                if (!known->caller)
                    return self->refuse (turn, 401, "auth.required",
                                         "The request does not say who it is from.");
                turn->note.user = known->caller->user.username;
                if (known->caller->organisation)
                    turn->organisation = known->caller->organisation->id;
                if (known->caller->session && known->caller->session->via == "proxy")
                    if (auto user {self->proxy_user (turn)};
                        !user || *user != known->caller->user.username)
                    {
                        turn->note.user.clear ();
                        return self->proxy_session_over (turn, *known->caller, asks_who);
                    }
                if (known->caller->session && !reads)
                {
                    const auto& request {turn->exchange->request ()};
                    if (!self->from_own_page (request))
                        return self->refuse (turn, 403, "request.origin",
                                             "A change from a browser comes from "
                                             "the server's own page.");
                    auto csrf {request.header ("x-gcse-csrf")};
                    if (!csrf ||
                        !same_secret (*csrf, self->csrf_of (known->caller->cookie)))
                        return self->refuse (turn, 403, "session.csrf",
                                             "X-GCSE-CSRF with the session's value "
                                             "is needed.");
                }
                if (known->elsewhere)
                    return self->refuse (turn, 404, "organisation.not-found",
                                         "There is no such organisation.");
                self->known (turn, *known, rest, company, reads);
            });
    }

    /* --- Signing in ---------------------------------------------------- */

    /* What signs in or chooses a password is JSON from the server's own
     * page. False if it is not, and then it has been answered. */
    bool from_a_form (const TurnPtr& turn)
    {
        const auto& request {turn->exchange->request ()};
        if (!from_own_page (request))
        {
            refuse (turn, 403, "request.origin",
                    "A browser says where its request comes from, and this one "
                    "is not from the server's own page.");
            return false;
        }
        if (!is_json (request.header ("content-type")))
        {
            refuse (turn, 415, "request.media-type",
                    "Content-Type: application/json is needed.");
            return false;
        }
        return true;
    }

    void sign_in (const TurnPtr& turn)
    {
        if (!from_a_form (turn))
            return;
        const auto& request {turn->exchange->request ()};
        /* A one-time code is how a book host that is run on its own signs
         * a browser in, and how the gateway does on a person's own
         * machine. */
        auto one_time {read_texts (request.body, {{"code", 128}})};
        if (settings.config.local)
        {
            if (!one_time)
                return refuse (turn, 404, "session.unavailable",
                               "Here a browser is let in by the program that "
                               "started the server, with a one-time code.");
            return sign_in_locally (turn, (*one_time)["code"]);
        }
        if (one_time)
            return refuse (turn, 404, "session.unavailable",
                           "Here a browser signs in with a user name and a "
                           "password, not with a one-time code.");
        /* With a code from the user's app, or one of their recovery
         * codes, when they have a second factor. */
        auto texts {read_texts (request.body, {{"username", 64},
                                               {"password", longest_password},
                                               {"code", 64}})};
        if (!texts)
            texts = read_texts (request.body, {{"username", 64},
                                               {"password", longest_password}});
        if (!texts)
            return refuse (turn, 400, "request.invalid",
                           "A user name and a password are needed, with a code "
                           "for a user who has a second factor, and nothing else.");
        auto name {lower ((*texts)["username"])};
        auto password {std::make_shared<std::string> (std::move ((*texts)["password"]))};
        std::optional<std::string> code;
        if (texts->contains ("code"))
            code = (*texts)["code"];

        /* Before anything is looked up or computed: a name that has been
         * guessed at too often waits, whether or not it is a user's. */
        int64_t wait {0};
        if (!addresses.admit (counted_as (turn->client), wait) ||
            !throttle.admit (name, wait))
            return refuse (turn, 429, "auth.throttled",
                           "Too many tries to log in have failed. Wait a while.",
                           static_cast<int> (wait));

        auto user_agent {request.header ("user-agent")};
        std::string agent {user_agent ? *user_agent : std::string {}};
        store.ask (
            [name] (Store& database) { return database.credentials (name); },
            [self = shared_from_this (), turn, name, password, agent,
             code] (std::optional<Store::Credentials> found)
            {
                if (!found)
                {
                    self->throttle.dropped (name);
                    forget (*password);
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The server cannot answer right now.");
                }
                self->judge (turn, name, password, agent, code, *found);
            });
    }

    void judge (const TurnPtr& turn, const std::string& name,
                const std::shared_ptr<std::string>& password, const std::string& agent,
                const std::optional<std::string>& code,
                const Store::Credentials& found)
    {
        /* The password is computed whoever it is said to be: a name that
         * is no user's, a user who has not chosen a password and one who
         * is shut out all cost what a wrong password costs, and are
         * answered as one. */
        bool asked {hashers.ask (
            [stored = found.hash, password]
            {
                Judged judged;
                if (stored)
                {
                    judged.right = verify_password (*stored, *password);
                    if (judged.right && password_needs_rehash (*stored))
                        judged.stored_anew = hash_password (*password);
                }
                else
                    spend_a_verification (*password);
                forget (*password);
                return judged;
            },
            [self = shared_from_this (), turn, name, agent, code,
             exists = found.exists] (Judged judged)
            {
                if (!judged.right)
                    return self->turned_away (turn, name, exists);
                self->let_in (turn, name, agent, code,
                              std::move (judged.stored_anew));
            })};
        if (!asked)
        {
            /* Too many are being computed already. Nothing is held
             * against the name: it was never judged. */
            throttle.dropped (name);
            forget (*password);
            refuse (turn, 503, "auth.busy",
                    "Too many are logging in right now. Try again in a moment.", 1);
        }
    }

    /* With @a code it was the code of the second factor that was wrong:
     * the password was right, and is not held against the name. */
    void turned_away (const TurnPtr& turn, const std::string& name, bool exists,
                      bool code = false)
    {
        auto shut_out_for {code ? codes.failed (name) : throttle.failed (name)};
        if (code)
            throttle.dropped (name);
        addresses.failed (counted_as (turn->client));
        /* Answered when it is in the log, and whether or not it got
         * there. */
        store.ask (
            [name, exists, shut_out_for, code,
             by = actor (turn, "", "browser")] (Store& database)
            {
                database.login_failed (exists ? name : "", shut_out_for, by, code);
                return true;
            },
            [self = shared_from_this (), turn, code] (std::optional<bool>)
            {
                if (code)
                    return self->refuse (turn, 401, "auth.second-factor-invalid",
                                         "The code is not one that is good now.");
                self->refuse (turn, 401, "auth.credentials-invalid",
                              "The user name or the password is not right.");
            });
    }

    /* The password was right. A user with a second factor is let in with
     * a code, and told that one is needed when there is none. */
    void let_in (const TurnPtr& turn, const std::string& name, const std::string& agent,
                 const std::optional<std::string>& code,
                 std::optional<std::string> stored_anew)
    {
        /* A code is guessed at no more often than a password is. Whether
         * the user has a factor is not known yet; a code that comes for
         * one who has none is not looked at and costs nothing. */
        bool counted {false};
        if (code)
        {
            int64_t wait {0};
            if (!codes.admit (name, wait))
            {
                throttle.dropped (name);
                return refuse (turn, 429, "auth.throttled",
                               "Too many tries to log in have failed. Wait a while.",
                               static_cast<int> (wait));
            }
            counted = true;
        }
        store.ask (
            [name, agent, code, stored_anew = std::move (stored_anew),
             config = settings.config,
             by = actor (turn, name, "browser")] (Store& database) -> Result<LetIn>
            {
                if (stored_anew)
                    database.rehash_password (name, *stored_anew);
                auto user {database.at_home (name)};
                if (!user)
                    return std::unexpected (Failure {"auth.credentials-invalid", "", ""});
                if (user->two_factor)
                {
                    if (!code)
                        return std::unexpected (
                            Failure {"auth.second-factor-required", "", ""});
                    auto judged {judge_code (database, config, name, *code, by)};
                    if (judged.unavailable)
                        return std::unexpected (Failure {"server.unavailable", "", ""});
                    if (!judged.right)
                        return std::unexpected (
                            Failure {"auth.second-factor-invalid", "", ""});
                }
                auto made {database.create_session (name, agent, by)};
                if (!made)
                    return std::unexpected (made.error ());
                bool limited {limited_session (database, *user, made->session)};
                return LetIn {std::move (*made), std::move (*user), limited,
                              database.organisation_by (
                                  database.default_organisation (name))};
            },
            [self = shared_from_this (), turn, name,
             counted] (std::optional<Result<LetIn>> in)
            {
                if (!in || (!*in && in->error ().code == "server.unavailable"))
                {
                    self->throttle.dropped (name);
                    if (counted)
                        self->codes.dropped (name);
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The server cannot answer right now.");
                }
                if (!*in && in->error ().code == "auth.second-factor-required")
                {
                    /* Nothing is held against the name, and nothing is
                     * forgotten: the password alone lets nobody in. */
                    self->throttle.dropped (name);
                    return self->refuse (turn, 401, "auth.second-factor-required",
                                         "A code from the user's authenticator app "
                                         "is needed too.");
                }
                if (!*in && in->error ().code == "auth.second-factor-invalid")
                    return self->turned_away (turn, name, true, true);
                /* Shut out between the two questions. */
                if (!*in)
                {
                    if (counted)
                        self->codes.dropped (name);
                    return self->turned_away (turn, name, true);
                }
                self->throttle.succeeded (name);
                /* A code that was not looked at, since the user has no
                 * factor, says nothing of the codes that were wrong. */
                if (counted)
                {
                    if ((*in)->user.two_factor)
                        self->codes.succeeded (name);
                    else
                        self->codes.dropped (name);
                }
                turn->note.user = name;
                const auto& made {(*in)->made};
                Caller caller {(*in)->user, std::nullopt, made.session, made.token,
                               (*in)->limited};
                caller.organisation = (*in)->organisation;
                auto response {json_response (201, self->session_json (caller))};
                response.headers.emplace_back ("Set-Cookie",
                                               self->session_cookie (made.token));
                self->answer (turn, std::move (response));
            });
    }

    /* --- On a person's own machine (design 23, section 3) -------------- */

    /* A code for the program that started the gateway: it shows the
     * secret that the gateway wrote where only its user reads
     * (run/local.json), and opens a browser with what it is given. No page
     * in a browser has the secret, and a request that says it comes from
     * a page is not taken. */
    void local_code (const TurnPtr& turn)
    {
        const auto& request {turn->exchange->request ()};
        const std::string scheme {"Bearer "};
        auto authorization {request.header ("authorization")};
        if (request.header ("origin") || request.header ("cookie") || !authorization ||
            authorization->rfind (scheme, 0) != 0 || settings.local_secret.empty () ||
            !same_secret (authorization->substr (scheme.size ()), settings.local_secret))
            return refuse (turn, 401, "auth.required",
                           "A code is for the program that started the server.");
        auto now {Steady::now ()};
        std::erase_if (local_codes, [now] (const auto& code) { return code.second <= now; });
        if (local_codes.size () >= most_local_codes)
            return refuse (turn, 429, "auth.throttled",
                           "Too many codes are waiting to be used.", 5);
        auto code {random_hex (16)};
        local_codes[token_hash (code)] = now + local_code_for;
        answer (turn, json_response (
                          201, json::object {{"code", code},
                                             {"expires_in", local_code_for.count ()}}));
    }

    /* The browser that the program opened hands the code in, once, and is
     * the user of this machine from then on. */
    void sign_in_locally (const TurnPtr& turn, const std::string& code)
    {
        const auto& request {turn->exchange->request ()};
        auto found {local_codes.find (token_hash (code))};
        bool good {found != local_codes.end () && found->second > Steady::now ()};
        if (found != local_codes.end ())
            local_codes.erase (found);
        if (!good)
            return refuse (turn, 401, "session.code-invalid",
                           "The code has been used or is too old. Open the program "
                           "again.");
        auto user_agent {request.header ("user-agent")};
        std::string agent {user_agent ? *user_agent : std::string {}};
        store.ask (
            [name = settings.config.local_mode.user, agent,
             by = actor (turn, settings.config.local_mode.user, "local")] (Store& database)
            { return database.sign_in_locally (name, agent, by); },
            [self = shared_from_this (), turn] (std::optional<Result<SignedIn>> in)
            {
                if (!in)
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The server cannot answer right now.");
                if (!*in)
                    return self->refuse (turn, in->error (), 401);
                turn->note.user = (*in)->user.username;
                const auto& made {(*in)->made};
                Caller caller {(*in)->user, std::nullopt, made.session, made.token,
                               false};
                caller.organisation = (*in)->organisation;
                auto response {json_response (201, self->session_json (caller))};
                response.headers.emplace_back ("Set-Cookie",
                                               self->session_cookie (made.token));
                self->answer (turn, std::move (response));
            });
    }

    static json::object backup_json (const std::string& file, uint64_t size,
                                     const BackupManifest& manifest)
    {
        return json::object {{"file", file},
                             {"size", size},
                             {"company", manifest.id},
                             {"name", manifest.name},
                             {"organisation_number", manifest.organisation_number},
                             {"made_at", gcse::http::rfc3339 (manifest.made_at)},
                             {"documents", manifest.files.empty ()
                                               ? 0 : manifest.files.size () - 1}};
    }

    /* What is the machine's own to ask: where things are, the backups,
     * and the end of the program. For its user, in a browser. */
    void local_request (const TurnPtr& turn, const Caller& caller, const std::string& rest)
    {
        const auto& request {turn->exchange->request ()};
        const auto& config {settings.config};
        if (!config.local)
            return refuse (turn, 404, "not-found", "There is nothing at this address.");
        if (!administrator (caller) || !caller.session)
            return refuse (turn, 403, "auth.forbidden",
                           "This is for the user of the machine, in a browser.");
        bool reads {request.method == "GET" || request.method == "HEAD"};
        auto posted {[&] () -> bool
                     {
                         if (request.method == "POST")
                             return true;
                         refuse (turn, 405, "method.not-allowed",
                                 "There is nothing to read at this address.");
                         return false;
                     }};
        if (rest == "/local")
        {
            if (!reads)
                return refuse (turn, 405, "method.not-allowed",
                               "The address is only read.");
            return answer (turn, json_response (
                                     200, json::object {
                                              {"data_dir", config.data_dir},
                                              {"companies_dir", config.data_dir + "/companies"},
                                              {"trash_dir", config.data_dir + "/trash"},
                                              {"backup_dir", config.backup_directory ()},
                                              {"quit_after_ms", config.local_mode.quit_after}}));
        }
        if (rest == "/local/quit")
        {
            if (!posted ())
                return;
            Response response;
            response.status = 202;
            answer (turn, std::move (response));
            return quit ();
        }
        if (rest == "/local/backups" && reads)
        {
            /* Read off the disk: not on the network thread. */
            /* (In a struct: a JSON array that is handed on by itself may
             * come out as an array within an array.) */
            struct Listed
            {
                json::array items;
            };
            bool asked {makers.ask (
                [directory = config.backup_directory ()] ()
                {
                    json::array items;
                    std::vector<std::pair<std::string, uint64_t>> files;
                    std::error_code fault;
                    for (std::filesystem::directory_iterator each {directory, fault}, end;
                         !fault && each != end && files.size () < 500; each.increment (fault))
                    {
                        std::error_code unknown;
                        auto name {each->path ().filename ().string ()};
                        if (names_a_backup (name) && each->is_regular_file (unknown))
                            files.emplace_back (name, each->file_size (unknown));
                    }
                    std::sort (files.begin (), files.end ());
                    for (const auto& [name, size] : files)
                        if (auto manifest {peek_backup (directory + "/" + name)})
                            items.push_back (backup_json (name, size, *manifest));
                    return Listed {std::move (items)};
                },
                [self = shared_from_this (), turn, directory = config.backup_directory ()]
                (Listed listed)
                {
                    json::object all {{"directory", directory}};
                    all["items"] = std::move (listed.items);
                    self->answer (turn, json_response (200, std::move (all)));
                })};
            if (!asked)
                refuse (turn, 503, "server.busy", "Try again in a moment.", 2);
            return;
        }
        if (rest != "/local/backups" && rest != "/local/backups/restore")
            return refuse (turn, 404, "not-found", "There is nothing at this address.");
        if (!posted ())
            return;
        if (!is_json (request.header ("content-type")))
            return refuse (turn, 415, "request.media-type",
                           "Content-Type: application/json is needed.");
        auto by {actor (turn, caller.user.username, "browser")};
        if (rest == "/local/backups")
        {
            auto texts {read_texts (request.body, {{"company", 32}})};
            if (!texts || !is_company_id ((*texts)["company"]))
                return refuse (turn, 400, "request.invalid",
                               "The company to back up is named by its id, and "
                               "nothing else is said.");
            bool asked {makers.ask (
                [config, by, company = (*texts)["company"]] () -> Result<BackupMade>
                {
                    try
                    {
                        auto directory {config.backup_directory ()};
                        if (::mkdir (directory.c_str (), 0700) != 0 && errno != EEXIST)
                            return std::unexpected (Failure {
                                "backup.directory",
                                directory + " cannot be made: " + std::strerror (errno),
                                ""});
                        auto database {Store::open (config.control_database ())};
                        if (!database)
                            return std::unexpected (database.error ());
                        auto made {back_up_company (config, **database, company, directory,
                                                    std::time (nullptr))};
                        if (made)
                            (*database)->audit (by, "company.backed-up", "company",
                                                company, company);
                        return made;
                    }
                    catch (const std::exception& error)
                    {
                        return std::unexpected (Failure {"store.failed", error.what (), ""});
                    }
                },
                [self = shared_from_this (), turn] (Result<BackupMade> made)
                {
                    if (!made)
                        return self->backup_refused (turn, made.error ());
                    auto name {made->path.substr (made->path.rfind ('/') + 1)};
                    self->answer (turn, json_response (
                                            201, backup_json (name, made->size,
                                                              made->manifest)));
                })};
            if (!asked)
                refuse (turn, 503, "server.busy",
                        "Something else is being made. Try again in a moment.", 2);
            return;
        }
        auto texts {read_texts (request.body, {{"file", 255}})};
        if (!texts || !names_a_backup ((*texts)["file"]))
            return refuse (turn, 400, "request.invalid",
                           "The backup to read in is named as the list of backups "
                           "names it, and nothing else is said.");
        bool asked {makers.ask (
            [config, by, file = (*texts)["file"],
             user = caller.user.username] () -> Result<AdoptedCompany>
            {
                try
                {
                    auto database {Store::open (config.control_database ())};
                    if (!database)
                        return std::unexpected (database.error ());
                    return restore_company (config, **database,
                                            config.backup_directory () + "/" + file,
                                            user, by);
                }
                catch (const std::exception& error)
                {
                    return std::unexpected (Failure {"store.failed", error.what (), ""});
                }
            },
            [self = shared_from_this (), turn] (Result<AdoptedCompany> taken)
            {
                if (!taken)
                    return self->backup_refused (turn, taken.error ());
                const auto& made {taken->company};
                if (!self->stopping && !self->supervisor.status (made.id))
                    self->supervisor.add ({made.id, made.slug, made.language,
                                           made.timezone,
                                           storage_uri (self->settings.config, made),
                                           made.clean_stop});
                json::object item;
                item["company"] =
                    access_json (made, "administrator", self->state_of (made.id));
                item["documents"] = json::object {{"files", taken->files},
                                                  {"missing", taken->missing},
                                                  {"changed", taken->changed}};
                auto response {json_response (201, std::move (item))};
                response.headers.emplace_back ("Location",
                                               api_root + "/companies/" + made.id);
                self->answer (turn, std::move (response));
            })};
        if (!asked)
            refuse (turn, 503, "server.busy",
                    "Something else is being made. Try again in a moment.", 2);
    }

    /* Why a backup was not made or not read in: what was asked wrong is
     * said as it is, the rest is the server's and in its log. */
    void backup_refused (const TurnPtr& turn, const Failure& failure)
    {
        const auto& code {failure.code};
        if (code == "company.not-found" || code == "backup.missing")
            return refuse (turn, failure, 404);
        if (code == "company.exists")
            return refuse (turn, failure, 409);
        /* (A program of the database server that is not installed is the
         * server's matter, as what failed is.) */
        if (code.rfind ("backup.", 0) == 0 && code != "backup.failed" &&
            code != "backup.tool-missing")
            return refuse (turn, failure, 422);
        gcse::http::log_event ({{"event", "error"},
                                {"code", code},
                                {"detail", failure.detail},
                                {"request_id", turn->note.request_id}});
        refuse (turn, 503, "server.unavailable", "It could not be done right now.");
    }

    /* End the gateway, as a signal to stop would. */
    void quit ()
    {
        if (quitting || !settings.quit)
            return;
        quitting = true;
        quit_timer.cancel ();
        asio::post (net, settings.quit);
    }

    /* On a person's own machine the gateway ends when nobody has had a
     * window open for a while: no stream is open, nothing is being
     * answered, and nothing has been asked for that long. A page that is
     * open asks now and then. */
    void watch_for_quit ()
    {
        const auto& local {settings.config.local_mode};
        if (!settings.config.local || local.quit_after <= 0 || quitting || stopping)
            return;
        std::chrono::milliseconds after {local.quit_after};
        auto look {std::clamp (after / 4, std::chrono::milliseconds {50},
                               std::chrono::milliseconds {15000})};
        quit_timer.expires_after (look);
        quit_timer.async_wait (
            [self = shared_from_this (), after] (boost::system::error_code cancelled)
            {
                if (cancelled)
                    return;
                bool answering {std::any_of (self->in_flight.begin (),
                                             self->in_flight.end (),
                                             [] (const auto& one) { return one.second > 0; })};
                if (self->streams.empty () && !answering && self->makers.asked () == 0 &&
                    Steady::now () - self->last_asked >= after)
                {
                    gcse::http::log_event ({{"event", "quitting"},
                                            {"reason", "nobody has a window open"}});
                    return self->quit ();
                }
                self->watch_for_quit ();
            });
    }

    /* --- Through a sign-in service (design 22, section 3) -------------- */

    /* The server's own description, with how one signs in: the services
     * that are on have a button each on the page where one does. */
    void about_server (const TurnPtr& turn)
    {
        /* The services are an organisation's: the one whose page it is, or
         * the only one there is. Where neither is so, there is the
         * password, which is the same for all. */
        std::string named;
        if (auto asked {turn->exchange->request ().query.find ("organisation")};
            asked != turn->exchange->request ().query.end ())
        {
            if (!names_organisation (asked->second))
                return refuse (turn, 400, "request.invalid",
                               "organisation is an organisation's short name.");
            named = asked->second;
        }
        struct About
        {
            std::optional<Organisation> organisation;
            std::vector<SignInService> services;
        };
        store.ask (
            [named] (Store& database)
            {
                About about;
                /* By the short name, which is the one that is meant to be
                 * known by those who are not signed in. */
                about.organisation = enter_named (database, named, true);
                if (about.organisation)
                    about.services = database.sign_in_services ();
                return about;
            },
            [self = shared_from_this (), turn, named] (std::optional<About> about)
            {
                if (about && !named.empty () && !about->organisation)
                    return self->refuse (turn, 404, "organisation.not-found",
                                         "There is no such organisation.");
                std::optional<std::vector<SignInService>> found;
                if (about)
                    found = std::move (about->services);
                bool local {self->settings.config.local};
                json::array ways;
                ways.push_back (local ? "code" : "password");
                json::array buttons;
                if (found && !local)
                    for (const auto& service : *found)
                        if (service.enabled)
                            buttons.push_back (json::object {{"id", service.id},
                                                             {"name", service.name}});
                if (!buttons.empty ())
                    ways.push_back ("oidc");
                if (self->settings.config.trusted_proxy.signs_in ())
                    ways.push_back ("proxy");
                json::object described {
                                       {"name", "GnuCash SE"},
                                       {"profile", local ? "local" : "server"},
                                       {"version", self->settings.version},
                                       {"license", "AGPL-3.0-or-later"},
                                       {"source", self->settings.source_url},
                                       {"max_document_size",
                                        self->settings.config.max_document},
                                       {"pdf", self->makes_pdfs ()},
                                       {"sign_in", std::move (ways)},
                                       {"sign_in_services", std::move (buttons)},
                                       {"registration",
                                        self->settings.config.registration.mode}};
                /* Whose page it is, for one that named it. */
                if (about && about->organisation && !named.empty ())
                    described["organisation"] = json::object {
                        {"short_name", about->organisation->slug},
                        {"name", about->organisation->name}};
                self->answer (turn, json_response (200, std::move (described)));
            });
    }

    /* The cookie that ties what a service sends back to the browser that
     * was sent to it. It has to come along on the way back from another
     * site, which the session's cookie does not. */
    std::string sign_in_cookie (const std::string& value) const
    {
        return sign_in_cookie_name + "=" + value + "; Path=/" +
            (settings.config.secure () ? "; Secure" : "") +
            "; HttpOnly; SameSite=Lax; Max-Age=" + (value.empty () ? "0" : "600");
    }

    std::string callback_of (const std::string& service) const
    {
        return settings.config.public_url + "/sign-in/" + service + "/callback";
    }

    /* Send the browser to another address. */
    static Response sent_to (const std::string& address)
    {
        Response response;
        response.status = 303;
        response.headers.emplace_back ("Location", address);
        response.headers.emplace_back ("Content-Type", "text/plain; charset=utf-8");
        response.body = "See " + address + "\n";
        return response;
    }

    /* The sign-in came to nothing: back to the web client, which says why
     * in words. @a why is one of a few words of the gateway's own; what
     * went wrong is in the logs, with @a detail in the server's. */
    void back_with (const TurnPtr& turn, const std::string& service, const char* why,
                    const std::string& detail = "")
    {
        gcse::http::log_event ({{"event", "sign-in"},
                                {"service", service},
                                {"code", why},
                                {"detail", detail},
                                {"request_id", turn->note.request_id}});
        auto response {sent_to (std::string {"/#sign-in-error="} + why)};
        response.headers.emplace_back ("Set-Cookie", sign_in_cookie (""));
        ask (
            turn,
            [service, code = std::string {why},
             by = actor (turn, "", "oidc")] (Store& database)
            {
                database.audit (by, "sign-in.failed", "sign-in-service", service, "",
                                json::serialize (json::object {{"code", code}}));
                return true;
            },
            [self = shared_from_this (), turn,
             response = std::move (response)] (std::optional<bool>) mutable
            { self->answer (turn, std::move (response)); });
    }

    void through_service (const TurnPtr& turn)
    {
        const auto& request {turn->exchange->request ()};
        auto id {request.path.substr (std::string {"/sign-in/"}.size ())};
        bool back {false};
        if (auto slash {id.find ('/')}; slash != std::string::npos)
        {
            back = id.substr (slash) == "/callback";
            if (!back)
                return refuse (turn, 404, "not-found", "There is nothing at this address.");
            id.resize (slash);
        }
        if (!valid_service_id (id))
            return refuse (turn, 404, "not-found", "There is nothing at this address.");
        if (request.method != "GET")
            return refuse (turn, 405, "method.not-allowed",
                           "The address is opened by a browser, and nothing else.");
        if (back)
            return from_service (turn, id);
        to_service (turn, id);
    }

    /* The browser asks to sign in through the service: it is sent there,
     * with what the service is to send back and a cookie to know the
     * browser by when it does. */
    void to_service (const TurnPtr& turn, const std::string& id)
    {
        /* A service is an organisation's, and two organisations may call
         * theirs the same: the address says whose it is, unless there is
         * only one. */
        std::string named;
        if (auto asked {turn->exchange->request ().query.find ("organisation")};
            asked != turn->exchange->request ().query.end ())
        {
            if (!names_organisation (asked->second))
                return refuse (turn, 404, "not-found", "There is nothing at this address.");
            named = asked->second;
        }
        struct Asked
        {
            std::string organisation;
            std::optional<SignInService> service;
        };
        store.ask (
            [id, named] (Store& database)
            {
                Asked asked;
                if (auto organisation {enter_named (database, named, true)})
                {
                    asked.organisation = organisation->id;
                    asked.service = database.sign_in_service (id);
                }
                return asked;
            },
            [self = shared_from_this (), turn, id] (std::optional<Asked> found)
            {
                if (!found)
                    return self->back_with (turn, id, "unavailable",
                                            "The control database did not answer.");
                if (!found->service || !found->service->enabled)
                    return self->refuse (turn, 404, "not-found",
                                         "There is nothing at this address.");
                turn->organisation = found->organisation;
                auto service {*found->service};
                bool asked {self->fetchers.ask (
                    [services = self->services, issuer = service.issuer]
                    { return services->description (issuer); },
                    [self, turn, service] (Result<oidc::Description> description)
                    {
                        if (!description)
                            return self->back_with (turn, service.id, "unavailable",
                                                    description.error ().detail);
                        self->send_off (turn, service, *description);
                    })};
                if (!asked)
                    self->back_with (turn, id, "busy");
            });
    }

    void send_off (const TurnPtr& turn, const SignInService& service,
                   const oidc::Description& description)
    {
        /* What has waited too long is forgotten, and the oldest give way
         * when there are too many. */
        auto now {Steady::now ()};
        while (!signing_in_order.empty () &&
               (signing_in_order.size () >= most_signing_in ||
                now - signing_in_order.front ().second > signing_in_for))
        {
            signing_in.erase (signing_in_order.front ().first);
            signing_in_order.pop_front ();
        }
        auto state {random_hex (32)}, binding {random_hex (32)};
        SigningIn begun {service.id, service.issuer, random_hex (32), random_hex (32),
                         token_hash (binding), now, turn->organisation};
        auto response {sent_to (oidc::authorization_address (
            description, service.client_id, callback_of (service.id), state, begun.nonce,
            oidc::challenge_of (begun.verifier)))};
        response.headers.emplace_back ("Set-Cookie", sign_in_cookie (binding));
        auto key {token_hash (state)};
        signing_in_order.emplace_back (key, now);
        signing_in.emplace (std::move (key), std::move (begun));
        answer (turn, std::move (response));
    }

    /* What the control database gave for a code that came back. */
    struct ServiceAsked
    {
        SignInService service;
        std::string secret;
    };

    /* The browser is back from the service. */
    void from_service (const TurnPtr& turn, const std::string& id)
    {
        const auto& request {turn->exchange->request ()};
        auto value {[&request] (const char* name)
                    {
                        auto found {request.query.find (name)};
                        return found == request.query.end () ? std::string {}
                                                             : found->second;
                    }};
        /* What was kept for the state is taken out, so that it is used
         * once whatever comes of it. */
        std::optional<SigningIn> begun;
        auto state {value ("state")};
        if (!state.empty () && state.size () <= 128)
            if (auto found {signing_in.find (token_hash (state))};
                found != signing_in.end ())
            {
                begun = std::move (found->second);
                signing_in.erase (found);
            }
        /* The browser that began is the one that has the cookie: a link
         * to this address that somebody else made signs nobody in. */
        auto cookie {gcse::http::cookie_value (request, sign_in_cookie_name)};
        if (begun)
            turn->organisation = begun->organisation;
        if (!begun || Steady::now () - begun->began > signing_in_for ||
            begun->service != id || !cookie ||
            !same_secret (token_hash (*cookie), begun->binding))
            return back_with (turn, id, "expired");
        if (request.query.contains ("error"))
            return back_with (turn, id, "denied", "The service sent an error back.");
        auto code {value ("code")};
        if (code.empty () || code.size () > 2048)
            return back_with (turn, id, "invalid", "The service sent no code back.");

        auto user_agent {request.header ("user-agent")};
        std::string agent {user_agent ? *user_agent : std::string {}};
        ask (
            turn,
            [id, config = settings.config] (Store& database) -> std::optional<ServiceAsked>
            {
                auto service {database.sign_in_service (id)};
                if (!service || !service->enabled)
                    return std::nullopt;
                auto key {mail_key (config.mail_key_file ())};
                auto secret {key ? unseal (*key, service->sealed_secret) : std::nullopt};
                if (key)
                    forget (*key);
                if (!secret)
                    return std::nullopt;
                return ServiceAsked {std::move (*service), std::move (*secret)};
            },
            [self = shared_from_this (), turn, id, agent, code,
             begun = std::move (*begun)] (
                std::optional<std::optional<ServiceAsked>> found) mutable
            {
                /* A service that was changed or taken away meanwhile is
                 * not the one that the browser was sent to. */
                if (!found || !*found || (*found)->service.issuer != begun.issuer)
                    return self->back_with (turn, id, "unavailable",
                                            "The service is not there as it was.");
                SignInServices::Returned returned {
                    begun.issuer, (*found)->service.client_id,
                    std::move ((*found)->secret), code, begun.verifier, begun.nonce,
                    self->callback_of (id)};
                bool asked {self->fetchers.ask (
                    [services = self->services, returned = std::move (returned)] () mutable
                    {
                        auto claims {services->who (returned)};
                        forget (returned.client_secret);
                        return claims;
                    },
                    [self, turn, id, agent] (Result<oidc::Claims> claims)
                    {
                        if (!claims)
                            return self->back_with (turn, id,
                                                    claims.error ().code == "denied"
                                                        ? "denied"
                                                        : claims.error ().code == "invalid"
                                                              ? "invalid"
                                                              : "unavailable",
                                                    claims.error ().detail);
                        self->let_in_through (turn, id, agent, *claims);
                    })};
                if (!asked)
                    self->back_with (turn, id, "busy");
            });
    }

    /* The service has said who it is, and its word has been checked. */
    void let_in_through (const TurnPtr& turn, const std::string& id,
                         const std::string& agent, const oidc::Claims& claims)
    {
        Identity identity {id, claims.subject, claims.email, claims.email_verified,
                           claims.name};
        ask (
            turn,
            [identity, agent, by = actor (turn, "", "oidc")] (Store& database)
            { return database.sign_in_through (identity, agent, by); },
            [self = shared_from_this (), turn, id] (std::optional<Result<SignedIn>> in)
            {
                if (!in)
                    return self->back_with (turn, id, "unavailable",
                                            "The control database did not answer.");
                if (!*in)
                {
                    const auto& code {in->error ().code};
                    return self->back_with (turn, id,
                                            code == "sign-in.no-user"
                                                ? "no-user"
                                                : code == "sign-in.unavailable"
                                                      ? "unavailable"
                                                      : "disabled",
                                            in->error ().detail);
                }
                turn->note.user = (*in)->user.username;
                auto response {sent_to ("/")};
                response.headers.emplace_back (
                    "Set-Cookie", self->session_cookie ((*in)->made.token));
                response.headers.emplace_back ("Set-Cookie", self->sign_in_cookie (""));
                self->answer (turn, std::move (response));
            });
    }

    /* --- The gateway's own answers out of its database ----------------- */

    Asker asker (const TurnPtr& turn, const Caller& caller,
                 const std::optional<Reach>& reach) const
    {
        Asker asker;
        asker.user = caller.user;
        asker.browser = caller.session.has_value ();
        asker.session = caller.session ? caller.session->handle : std::string {};
        asker.device = caller.device.has_value ();
        asker.whole_key = asker.device ||
            (caller.key && caller.key->company.empty () && caller.key->role_cap.empty ());
        asker.role = reach ? effective_role (*reach, caller.key) : std::string {};
        asker.request_id = turn->note.request_id;
        asker.ip = turn->client;
        return asker;
    }

    void ask_admin (const TurnPtr& turn, const Caller& caller,
                    const std::optional<Reach>& reach, const std::string& rest,
                    const std::string& issuer_read = "")
    {
        auto who {asker (turn, caller, reach)};
        who.issuer_read = issuer_read;
        ask (
            turn,
            [turn, rest, who, config = settings.config] (Store& database)
            { return admin_request (database, config, who, turn->exchange->request (),
                                    rest); },
            [self = shared_from_this (), turn, caller, reach, rest,
             issuer_read] (std::optional<Outcome> outcome)
            {
                if (!outcome)
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The server cannot answer right now.");
                /* A sign-in service is read before it is entered. What
                 * was asked is asked again when it has been, and judged
                 * anew: nothing is taken from the first time. */
                if (!outcome->issuer_to_read.empty ())
                {
                    auto issuer {outcome->issuer_to_read};
                    if (issuer == issuer_read)
                        return self->refuse (turn, 503, "server.unavailable",
                                             "The server cannot answer right now.");
                    bool asked {self->fetchers.ask (
                        [services = self->services, issuer]
                        { return services->description (issuer, true); },
                        [self, turn, caller, reach, rest,
                         issuer] (Result<oidc::Description> description)
                        {
                            if (!description)
                                return self->answer (
                                    turn, problem (422, "sign-in-service.unreachable",
                                                   description.error ().detail, "issuer",
                                                   turn->note.request_id));
                            self->ask_admin (turn, caller, reach, rest, issuer);
                        })};
                    if (!asked)
                        self->refuse (turn, 503, "server.busy",
                                      "Too much is being asked of sign-in services right "
                                      "now. Try again in a moment.",
                                      1);
                    return;
                }
                /* Who was shut out, taken out of a company or signed out
                 * listens to it no more, from now. */
                for (const auto& username : outcome->shut_out)
                    self->end_streams ([&] (const Open& open)
                                       { return open.listening.username == username; });
                for (const auto& left : outcome->left)
                    self->end_streams ([&] (const Open& open)
                                       {
                                           return open.listening.username == left.username &&
                                               open.listening.company == left.company;
                                       });
                for (const auto& session : outcome->ended_sessions)
                    self->end_streams ([&] (const Open& open)
                                       { return open.listening.session == session; });
                /* An organisation was shut: its companies run no more,
                 * and nobody listens to them. Or it is let in again. */
                for (const auto& id : outcome->stopped)
                {
                    self->end_streams ([&id] (const Open& open)
                                       { return open.listening.company == id; });
                    self->supervisor.remove (
                        id, [self, id] (std::optional<HostSpec> host)
                        {
                            if (host)
                                self->shut_out.insert_or_assign (id, std::move (*host));
                        });
                }
                /* One that is let in again while its book host is still on
                 * its way down is started when that has ended, and with
                 * what is known here of how it ended: the control database
                 * may not have heard yet. */
                for (const auto& company : outcome->started)
                {
                    if (self->stopping)
                        break;
                    HostSpec spec {company.id, company.slug, company.language,
                                   company.timezone,
                                   storage_uri (self->settings.config, company),
                                   company.clean_stop};
                    if (self->supervisor.status (company.id))
                    {
                        self->supervisor.remove (
                            company.id, [self, spec] (std::optional<HostSpec> host)
                            {
                                self->shut_out.erase (spec.id);
                                if (!self->stopping)
                                    self->supervisor.add (host ? *host : spec);
                            });
                        continue;
                    }
                    if (auto was {self->shut_out.extract (company.id)})
                        spec.clean_stop = was.mapped ().clean_stop;
                    self->supervisor.add (std::move (spec));
                }
                if (outcome->own_session_ended)
                    outcome->response.headers.emplace_back ("Set-Cookie",
                                                            self->session_cookie (""));
                /* What an organisation may store was perhaps changed. */
                if (rest.rfind ("/organisations/", 0) == 0 &&
                    turn->exchange->request ().method == "PATCH")
                    self->measure ();
                if (outcome->invite)
                    return self->send_invitation (turn, std::move (*outcome->invite));
                if (outcome->decided)
                    return self->tell_decided (turn, std::move (*outcome->decided),
                                               std::move (outcome->response));
                self->answer (turn, std::move (outcome->response));
            });
    }

    /* --- The second factor of one who is signed in --------------------- */

    /* Ask for the password again: what changes how a user signs in is
     * done by one who knows the password, not by whoever sits down at a
     * browser that was left open. @a then is called if it is right, and
     * settles the try with the lock (succeeded or dropped): a right
     * password alone forgets nothing where a code is still to be judged. */
    void with_password (const TurnPtr& turn, const std::string& name,
                        const std::shared_ptr<std::string>& password,
                        std::function<void ()> then)
    {
        int64_t wait {0};
        if (!throttle.admit (name, wait))
        {
            forget (*password);
            return refuse (turn, 429, "auth.throttled",
                           "Too many tries have failed. Wait a while.",
                           static_cast<int> (wait));
        }
        store.ask (
            [name] (Store& database) { return database.credentials (name); },
            [self = shared_from_this (), turn, name, password,
             then = std::move (then)] (std::optional<Store::Credentials> found)
            {
                bool asked {found && found->hash &&
                            self->hashers.ask (
                                [stored = *found->hash, password]
                                {
                                    bool right {verify_password (stored, *password)};
                                    forget (*password);
                                    return right;
                                },
                                [self, turn, name, then] (bool right)
                                {
                                    if (right)
                                        return then ();
                                    self->throttle.failed (name);
                                    self->answer (
                                        turn, problem (400, "password.incorrect",
                                                       "That is not the password.",
                                                       "password",
                                                       turn->note.request_id));
                                })};
                if (!asked)
                {
                    self->throttle.dropped (name);
                    forget (*password);
                    self->refuse (turn, 503, found && found->hash ? "auth.busy"
                                                                  : "server.unavailable",
                                  "The server cannot do this right now. Try again in "
                                  "a moment.",
                                  1);
                }
            });
    }

    /* What a change of the second factor came to, from the thread of the
     * control database. */
    struct FactorChange
    {
        Result<json::object> answer;
        /** A code was judged, and it was wrong. */
        bool code_wrong = false;
        /** A code was judged, and it was right. */
        bool code_right = false;
        std::vector<std::string> ended_sessions;
    };

    void two_factor (const TurnPtr& turn, const Caller& caller, const std::string& rest)
    {
        const auto& request {turn->exchange->request ()};
        /* A key is what a program has: it neither has a second factor
         * nor changes its owner's. */
        if (!caller.session)
            return refuse (turn, 403, "auth.forbidden",
                           "The second factor is for one who is signed in with a "
                           "browser.");
        auto what {rest.substr (std::string {"/account/two-factor"}.size ())};
        if (what != "" && what != "/setup" && what != "/recovery-codes" &&
            what != "/removal")
            return refuse (turn, 404, "not-found", "There is nothing at this address.");
        const auto& name {caller.user.username};
        bool reads {request.method == "GET" || request.method == "HEAD"};
        if (what.empty () && reads)
            return store.ask (
                [name] (Store& database) { return two_factor_json (database, name); },
                [self = shared_from_this (), turn] (std::optional<json::object> found)
                {
                    if (!found)
                        return self->refuse (turn, 503, "server.unavailable",
                                             "The server cannot answer right now.");
                    self->answer (turn, json_response (200, *found));
                });
        if (request.method != "POST")
            return refuse (turn, 405, "method.not-allowed",
                           "The address does not take this method.");
        if (!is_json (request.header ("content-type")))
            return refuse (turn, 415, "request.media-type",
                           "Content-Type: application/json is needed.");
        auto by {actor (turn, name, "browser")};

        /* Prove that the app has the secret that was shown. */
        if (what.empty ())
        {
            auto texts {read_texts (request.body, {{"code", 64}})};
            if (!texts)
                return refuse (turn, 400, "request.invalid",
                               "The code that the app shows is needed, and nothing "
                               "else.");
            return store.ask (
                [user = caller.user, code = (*texts)["code"], by,
                 session = caller.session->handle,
                 config = settings.config] (Store& database)
                { return prove_two_factor (database, config, user, code, session, by); },
                [self = shared_from_this (),
                 turn] (std::optional<Result<TurnedOn>> on)
                {
                    if (!on)
                        return self->refuse (turn, 503, "server.unavailable",
                                             "The server cannot answer right now.");
                    if (!*on)
                        return self->refuse (turn, on->error (),
                                             factor_status (on->error ().code));
                    for (const auto& session : (*on)->ended_sessions)
                        self->end_streams ([&] (const Open& open)
                                           { return open.listening.session == session; });
                    self->answer (turn, json_response (200, (*on)->answer));
                });
        }

        /* The rest asks for the password again. */
        bool with_code {what != "/setup"};
        auto texts {with_code
                        ? read_texts (request.body, {{"password", longest_password},
                                                     {"code", 64}})
                        : read_texts (request.body, {{"password", longest_password}})};
        if (!texts)
            return refuse (turn, 400, "request.invalid",
                           with_code ? "The password and a code are needed, and "
                                       "nothing else."
                                     : "The password is needed, and nothing else.");
        auto password {std::make_shared<std::string> (std::move ((*texts)["password"]))};
        auto code {with_code ? (*texts)["code"] : std::string {}};
        with_password (
            turn, name, password,
            [self = shared_from_this (), turn, what, code, by, user = caller.user]
            {
                const auto& name {user.username};
                /* The code is guessed at no more often here than where it
                 * is signed in with. */
                bool counted {false};
                if (what != "/setup")
                {
                    int64_t wait {0};
                    if (!self->codes.admit (name, wait))
                    {
                        self->throttle.dropped (name);
                        return self->refuse (turn, 429, "auth.throttled",
                                             "Too many tries have failed. Wait a "
                                             "while.",
                                             static_cast<int> (wait));
                    }
                    counted = true;
                }
                self->store.ask (
                    [what, code, by, user,
                     config = self->settings.config] (Store& database)
                    { return change_factor (database, config, user, what, code, by); },
                    [self, turn, name, counted] (std::optional<FactorChange> change)
                    {
                        /* The password was right, which says nothing of
                         * the codes; and where a code was still to be
                         * judged, nothing is forgotten of the passwords
                         * either unless it was right. */
                        if (change && change->code_right)
                        {
                            self->throttle.succeeded (name);
                            self->codes.succeeded (name);
                        }
                        else
                        {
                            self->throttle.dropped (name);
                            if (change && change->code_wrong)
                                self->codes.failed (name);
                            else if (counted)
                                self->codes.dropped (name);
                        }
                        if (!change)
                            return self->refuse (turn, 503, "server.unavailable",
                                                 "The server cannot answer right now.");
                        if (!change->answer)
                            return self->refuse (
                                turn, change->answer.error (),
                                factor_status (change->answer.error ().code));
                        if (change->answer->empty ())
                        {
                            Response response;
                            response.status = 204;
                            return self->answer (turn, std::move (response));
                        }
                        self->answer (turn, json_response (200, *change->answer));
                    });
            });
    }

    static int factor_status (const std::string& code)
    {
        if (code == "two-factor.code-incorrect")
            return 400;
        if (code == "two-factor.required")
            return 403;
        if (code == "server.unavailable")
            return 503;
        if (code == "user.not-found")
            return 404;
        /* Already on, not on, or nothing to prove (any more). */
        return 409;
    }

    /* A change that the password was asked for: a new secret to prove, a
     * new set of recovery codes, or the factor turned off. On the thread
     * of the control database. */
    static FactorChange change_factor (Store& database, const Config& config,
                                       const User& user, const std::string& what,
                                       const std::string& code, const Actor& by)
    {
        FactorChange change {json::object {}};
        const auto& name {user.username};
        if (what == "/setup")
        {
            change.answer = begin_two_factor (database, config, user);
            return change;
        }
        auto factor {database.second_factor (name)};
        if (!factor || !factor->on)
        {
            change.answer = std::unexpected (Failure {
                "two-factor.not-on", "The second factor is not on.", ""});
            return change;
        }
        /* Said before the code is looked at: a recovery code is not used
         * up for what cannot be done. */
        if (what == "/removal" && database.two_factor_asked_of (name))
        {
            change.answer = std::unexpected (Failure {
                "two-factor.required",
                "The organisation asks for a second factor: it cannot be turned "
                "off.",
                ""});
            return change;
        }
        auto judged {judge_code (database, config, name, code, by)};
        if (judged.unavailable)
        {
            change.answer = std::unexpected (Failure {
                "server.unavailable", "The server cannot answer right now.", ""});
            return change;
        }
        if (!judged.right)
        {
            change.code_wrong = true;
            change.answer = std::unexpected (Failure {
                "two-factor.code-incorrect", "The code is not one that is good now.",
                "code"});
            return change;
        }
        change.code_right = true;
        if (what == "/removal")
        {
            auto off {database.disable_second_factor (name, false, by)};
            if (!off)
                change.answer = std::unexpected (off.error ());
            return change; /* An empty answer: nothing to say. */
        }
        change.answer = renew_recovery_codes (database, config, name, by);
        return change;
    }

    /* --- A new password for one who is signed in ----------------------- */

    /* --- Programs that are let in with a code (design 22, section 5) ---- */

    /* A program asks to be let in. Anyone can: what it gets opens nothing
     * until a user who is signed in has said yes to it. */
    void begin_device (const TurnPtr& turn)
    {
        const auto& request {turn->exchange->request ()};
        if (!is_json (request.header ("content-type")))
            return refuse (turn, 415, "request.media-type",
                           "Content-Type: application/json is needed.");
        auto texts {read_texts (request.body, {{"name", 64}})};
        if (!texts)
            return refuse (turn, 400, "request.invalid",
                           "What the program calls itself is needed, in at most "
                           "64 characters, and nothing else.");
        store.ask (
            [name = (*texts)["name"],
             by = actor (turn, "", "device")] (Store& database)
            { return database.begin_device_request (name, by); },
            [self = shared_from_this (),
             turn] (std::optional<Result<NewDeviceRequest>> made)
            {
                if (!made)
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The server cannot answer right now.");
                if (!*made && made->error ().code == "device.too-many")
                    return self->refuse (turn, 429, "device.too-many",
                                         made->error ().detail, 60);
                if (!*made)
                    return self->refuse (turn, made->error (), 400);
                const auto& request {(*made)->request};
                self->answer (
                    turn,
                    json_response (
                        201,
                        json::object {
                            {"device_code", (*made)->device_code},
                            {"user_code", request.user_code},
                            {"verification_uri",
                             self->settings.config.public_url + "/device"},
                            {"expires_in", Store::device_request_life},
                            {"interval", Store::device_poll_interval}}));
            });
    }

    /* The program asks how its request has gone, with the code that only
     * it has. The token is in the answer once. */
    void ask_device (const TurnPtr& turn)
    {
        const auto& request {turn->exchange->request ()};
        if (!is_json (request.header ("content-type")))
            return refuse (turn, 415, "request.media-type",
                           "Content-Type: application/json is needed.");
        auto texts {read_texts (request.body, {{"device_code", 64}})};
        if (!texts)
            return refuse (turn, 400, "request.invalid",
                           "The code of the program is needed, and nothing else.");
        store.ask (
            [code = (*texts)["device_code"],
             by = actor (turn, "", "device")] (Store& database)
            { return database.ask_device_request (code, by); },
            [self = shared_from_this (), turn] (std::optional<DeviceAnswer> found)
            {
                if (!found)
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The server cannot answer right now.");
                if (found->state == "slow-down")
                    return self->refuse (
                        turn, 429, "device.slow-down",
                        "The program asks too often.",
                        static_cast<int> (Store::device_poll_interval));
                if (found->state == "denied")
                    return self->refuse (turn, 403, "device.denied",
                                         "The program was not let in.");
                if (found->state == "pending")
                    return self->answer (
                        turn, json_response (
                                  200, json::object {
                                           {"status", "pending"},
                                           {"interval", Store::device_poll_interval}}));
                if (found->state != "approved" || !found->made)
                    return self->refuse (turn, 404, "device.unknown",
                                         "The code is none that waits: it is too "
                                         "old, or has been used.");
                const auto& made {*found->made};
                turn->note.user = made.session.username;
                self->answer (
                    turn, json_response (
                              200, json::object {
                                       {"status", "approved"},
                                       {"token", made.token},
                                       {"user", made.session.username},
                                       {"display_name", found->display_name},
                                       {"expires_at",
                                        gcse::http::rfc3339 (made.session.expires_at)}}));
            });
    }

    /* The user looks at what asks to be let in with the short code that
     * the program showed them, and says yes or no. Only at a browser: a
     * key or a program lets no other program in. */
    void settle_device (const TurnPtr& turn, const Caller& caller,
                        const std::string& rest)
    {
        const auto& request {turn->exchange->request ()};
        if (!caller.session)
            return refuse (turn, 403, "auth.forbidden",
                           "A program is let in by one who is signed in with a "
                           "browser.");
        auto code {rest.substr (std::string {"/device-codes/"}.size ())};
        const std::string approval {"/approval"};
        bool settles {code.size () > approval.size () && code.ends_with (approval)};
        if (settles)
            code.erase (code.size () - approval.size ());
        if (code.empty () || code.size () > 32 || code.find ('/') != std::string::npos)
            return refuse (turn, 404, "not-found", "There is nothing at this address.");
        bool reads {request.method == "GET" || request.method == "HEAD"};
        if (settles ? request.method != "POST" : !reads)
            return refuse (turn, 405, "method.not-allowed",
                           "A request to be let in is read, and settled with POST.");
        std::optional<bool> approved;
        if (settles)
        {
            if (!is_json (request.header ("content-type")))
                return refuse (turn, 415, "request.media-type",
                               "Content-Type: application/json is needed.");
            boost::system::error_code unreadable;
            auto parsed {json::parse (request.body, unreadable)};
            const json::value* said {nullptr};
            if (!unreadable && parsed.is_object () && parsed.as_object ().size () == 1)
                said = parsed.as_object ().if_contains ("approved");
            if (!said || !said->is_bool ())
                return refuse (turn, 400, "request.invalid",
                               "Whether the program is let in is needed, as "
                               "\"approved\", and nothing else.");
            approved = said->as_bool ();
        }
        /* A code is guessed at no more often than a password. */
        const auto name {caller.user.username};
        int64_t wait {0};
        if (!device_tries.admit (name, wait))
            return refuse (turn, 429, "auth.throttled",
                           "Too many codes have been wrong. Wait a while.",
                           static_cast<int> (wait));
        store.ask (
            [code, name, approved,
             by = actor (turn, name, "browser")] (Store& database)
                -> Result<DeviceRequest>
            {
                if (approved)
                    return database.settle_device_request (code, name, *approved, by);
                if (auto found {database.device_request (code)})
                    return *found;
                return std::unexpected (Failure {
                    "device.unknown",
                    "No program is waiting with this code. A code is good for ten "
                    "minutes.",
                    ""});
            },
            [self = shared_from_this (), turn, name,
             settles] (std::optional<Result<DeviceRequest>> found)
            {
                if (!found)
                {
                    self->device_tries.dropped (name);
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The server cannot answer right now.");
                }
                if (!*found)
                {
                    self->device_tries.failed (name);
                    return self->refuse (turn, found->error (), 404);
                }
                self->device_tries.dropped (name);
                if (settles)
                {
                    Response response;
                    response.status = 204;
                    return self->answer (turn, std::move (response));
                }
                const auto& asks {**found};
                json::object out {
                    {"user_code", asks.user_code},
                    {"name", asks.name},
                    {"created_at", gcse::http::rfc3339 (asks.created_at)},
                    {"expires_at", gcse::http::rfc3339 (asks.expires_at)}};
                if (!asks.address.empty ())
                    out["address"] = asks.address;
                self->answer (turn, json_response (200, out));
            });
    }

    void change_password (const TurnPtr& turn, const Caller& caller)
    {
        const auto& request {turn->exchange->request ()};
        if (request.method != "PUT")
            return refuse (turn, 405, "method.not-allowed",
                           "A password is changed, and nothing else.");
        /* A key changes no password: whoever came by one would otherwise
         * make the account their own. */
        if (!caller.session)
            return refuse (turn, 403, "auth.forbidden",
                           "A password is changed by one who is signed in with it.");
        if (!is_json (request.header ("content-type")))
            return refuse (turn, 415, "request.media-type",
                           "Content-Type: application/json is needed.");
        auto texts {read_texts (request.body, {{"current_password", longest_password},
                                               {"new_password", 1024 * 1024}})};
        if (!texts)
            return refuse (turn, 400, "request.invalid",
                           "The password of now and the new one are needed, and "
                           "nothing else.");
        auto current {std::make_shared<std::string> (
            std::move ((*texts)["current_password"]))};
        auto wanted {std::make_shared<std::string> (std::move ((*texts)["new_password"]))};
        if (!password_is_taken (*wanted))
        {
            forget (*current);
            forget (*wanted);
            return answer (turn, problem (400, "password.unacceptable",
                                          "A password is at least " +
                                              std::to_string (shortest_password) +
                                              " characters, and at most " +
                                              std::to_string (longest_password) +
                                              " bytes.",
                                          "new_password", turn->note.request_id));
        }
        /* The password of now is guessed at no more often here than
         * where it is signed in with. */
        const auto& name {caller.user.username};
        int64_t wait {0};
        if (!throttle.admit (name, wait))
        {
            forget (*current);
            forget (*wanted);
            return refuse (turn, 429, "auth.throttled",
                           "Too many tries have failed. Wait a while.",
                           static_cast<int> (wait));
        }
        auto user_agent {request.header ("user-agent")};
        std::string agent {user_agent ? *user_agent : std::string {}};
        store.ask (
            [name] (Store& database) { return database.credentials (name); },
            [self = shared_from_this (), turn, name, current, wanted,
             agent] (std::optional<Store::Credentials> found)
            {
                bool asked {found && found->hash &&
                            self->hashers.ask (
                                [stored = *found->hash, current, wanted]
                                {
                                    std::optional<std::string> hash;
                                    if (verify_password (stored, *current))
                                        hash = hash_password (*wanted);
                                    forget (*current);
                                    forget (*wanted);
                                    return hash;
                                },
                                [self, turn, name, agent] (std::optional<std::string> hash)
                                {
                                    if (!hash)
                                    {
                                        self->throttle.failed (name);
                                        return self->answer (
                                            turn,
                                            problem (400, "password.incorrect",
                                                     "That is not the password of now.",
                                                     "current_password",
                                                     turn->note.request_id));
                                    }
                                    self->throttle.succeeded (name);
                                    self->store_new_password (turn, name, agent, *hash);
                                })};
                if (!asked)
                {
                    self->throttle.dropped (name);
                    forget (*current);
                    forget (*wanted);
                    self->refuse (turn, 503, found && found->hash ? "auth.busy"
                                                                  : "server.unavailable",
                                  "The server cannot do this right now. Try again in "
                                  "a moment.",
                                  1);
                }
            });
    }

    void store_new_password (const TurnPtr& turn, const std::string& name,
                             const std::string& agent, const std::string& hash)
    {
        ask (
            turn,
            [name, agent, hash,
             by = actor (turn, name, "browser")] (Store& database) -> Result<LetIn>
            {
                /* Whatever the old password let in ends here, the session
                 * that asks among it: it goes on under an id that nobody
                 * has seen who saw the old one. */
                if (auto set {database.set_password (name, hash, by)}; !set)
                    return std::unexpected (set.error ());
                auto made {database.create_session (name, agent, by, false)};
                if (!made)
                    return std::unexpected (made.error ());
                auto user {database.user (name)};
                if (!user)
                    return std::unexpected (Failure {"user.not-found", "", ""});
                bool limited {limited_session (database, *user, made->session)};
                return LetIn {std::move (*made), std::move (*user), limited,
                              database.this_organisation ()};
            },
            [self = shared_from_this (), turn, name] (std::optional<Result<LetIn>> in)
            {
                if (!in || !*in)
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The server cannot answer right now.");
                self->end_streams ([&] (const Open& open)
                                   { return open.listening.username == name; });
                const auto& made {(*in)->made};
                Caller caller {(*in)->user, std::nullopt, made.session, made.token,
                               (*in)->limited};
                caller.organisation = (*in)->organisation;
                auto response {json_response (200, self->session_json (caller))};
                response.headers.emplace_back ("Set-Cookie",
                                               self->session_cookie (made.token));
                self->answer (turn, std::move (response));
            });
    }

    /* --- A new company ------------------------------------------------- */

    /* The Idempotency-Key of the request, which is needed to @a what;
     * nothing, and it has been answered, if there is none or it is not
     * one. */
    std::optional<std::string> idempotency_key (const TurnPtr& turn, const char* what)
    {
        auto key {turn->exchange->request ().header ("idempotency-key")};
        if (!key)
        {
            answer (turn, problem (400, "idempotency.key-missing",
                                   std::string {"Idempotency-Key is needed to "} + what + ".",
                                   "Idempotency-Key", turn->note.request_id));
            return std::nullopt;
        }
        if (key->size () < 8 || key->size () > 128 ||
            key->find_first_not_of ("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
                                    "0123456789._~-") != std::string::npos)
        {
            answer (turn, problem (400, "request.invalid",
                                   "The Idempotency-Key is 8 to 128 letters, digits and "
                                   ". _ ~ -.",
                                   "Idempotency-Key", turn->note.request_id));
            return std::nullopt;
        }
        return *key;
    }

    void make_company (const TurnPtr& turn, const Caller& caller)
    {
        const auto& request {turn->exchange->request ()};
        if (!administrator (caller))
            return refuse (turn, 403, "auth.forbidden",
                           "Companies are made by an administrator of the "
                           "organisation.");
        if (!is_json (request.header ("content-type")))
            return refuse (turn, 415, "request.media-type",
                           "Content-Type: application/json is needed.");
        /* Making a company takes a while, and an answer that got lost
         * must not make a second one when it is asked for again. */
        auto key {idempotency_key (turn, "make a company")};
        if (!key)
            return;
        boost::system::error_code unreadable;
        auto parsed {json::parse (request.body, unreadable)};
        NewCompany wanted;
        const std::vector<std::pair<const char*, std::string*>> members {
            {"name", &wanted.name},
            {"organisation_number", &wanted.organisation_number},
            {"currency", &wanted.currency},
            {"fiscal_year_start", &wanted.fiscal_year_start},
            {"chart", &wanted.chart},
            {"language", &wanted.language},
            {"timezone", &wanted.timezone}};
        bool readable {!unreadable && parsed.is_object ()};
        if (readable)
            for (const auto& member : parsed.as_object ())
            {
                auto known {std::find_if (members.begin (), members.end (),
                                          [&member] (const auto& one)
                                          { return member.key () == one.first; })};
                if (known == members.end () || !member.value ().is_string () ||
                    member.value ().as_string ().size () > 200)
                {
                    readable = false;
                    break;
                }
                *known->second = std::string {member.value ().as_string ()};
            }
        if (!readable)
            return refuse (turn, 400, "request.invalid",
                           "The body is not what a new company is made from.");
        /* The chart is one of those that come with the program: said
         * here, before anything is put on the disk. */
        if (!wanted.chart.empty ())
        {
            bool known {false};
            if (auto charts {catalog.if_contains ("charts")}; charts && charts->is_array ())
                for (const auto& chart : charts->as_array ())
                    known = known || (chart.is_object () &&
                                      chart.as_object ().contains ("id") &&
                                      chart.as_object ().at ("id") == wanted.chart.c_str ());
            if (!known)
                return answer (turn, problem (400, "chart.template-unknown",
                                              "There is no such chart of accounts.",
                                              "chart", turn->note.request_id));
        }
        wanted.administrator = caller.user.username;
        /* The key is the caller's own: another user's is another key. */
        wanted.key = caller.user.username + ":" + *key;
        /* The books are made by gcse-server, which takes its time: on a
         * thread of its own, with the database opened for it, one company
         * at a time. */
        bool asked {makers.ask (
            [wanted, config = settings.config, organisation = turn->organisation,
             by = actor (turn, caller.user.username,
                         caller.session ? "browser"
                         : caller.device ? "device" : "key")] () -> Result<CompanyRecord>
            {
                /* On a thread of its own: what the database cannot do
                 * right now (it is held too long, the disk is full) is an
                 * answer, not the end of the gateway. */
                try
                {
                    auto database {Store::open (config.control_database ())};
                    if (!database)
                        return std::unexpected (database.error ());
                    (*database)->enter (organisation);
                    return create_company (config, **database, wanted, by);
                }
                catch (const std::exception& error)
                {
                    return std::unexpected (Failure {"store.failed", error.what (), ""});
                }
            },
            [self = shared_from_this (), turn] (Result<CompanyRecord> made)
            {
                if (!made)
                {
                    const auto& code {made.error ().code};
                    bool asked_wrong {code.rfind ("company.", 0) == 0 ||
                                      code.rfind ("chart.", 0) == 0 ||
                                      code.rfind ("user.", 0) == 0 ||
                                      code.rfind ("quota.", 0) == 0};
                    if (!asked_wrong)
                        gcse::http::log_event ({{"event", "error"},
                                                {"code", code},
                                                {"detail", made.error ().detail},
                                                {"request_id", turn->note.request_id}});
                    return asked_wrong
                        ? self->refuse (turn, made.error (),
                                        failure_status_of (made.error ().code))
                        : self->refuse (turn, 503, "server.unavailable",
                                        "The company could not be made right now.");
                }
                self->measure (*made);
                /* A company that is there already was made with this key
                 * before: it is the answer, and nothing was made. */
                bool replayed {self->supervisor.status (made->id).has_value ()};
                if (!replayed && !self->stopping)
                    /* Whoever made it is about to open it. */
                    self->supervisor.add ({made->id, made->slug, made->language,
                                           made->timezone,
                                           storage_uri (self->settings.config, *made),
                                           made->clean_stop},
                                          true);
                auto response {json_response (
                    201, access_json (*made, "administrator", self->state_of (made->id)))};
                response.headers.emplace_back ("Location",
                                               api_root + "/companies/" + made->id);
                if (replayed)
                    response.headers.emplace_back ("Idempotent-Replay", "true");
                self->answer (turn, std::move (response));
            })};
        if (!asked)
            refuse (turn, 503, "server.busy",
                    "Companies are being made already. Try again in a moment.", 2);
    }

    /* Take a company away: its book host is stopped, it is out of the
     * register and its books are in the trash. For an administrator of the
     * organisation who sits at a browser and types the company's name; a
     * key does not do it, and neither does the company's own administrator. */
    void remove_company (const TurnPtr& turn, const Caller& caller,
                         const std::string& company)
    {
        const auto& request {turn->exchange->request ()};
        if (!administrator (caller) || !caller.session)
            return refuse (turn, 403, "auth.forbidden",
                           "Companies are removed by an administrator of the "
                           "organisation who has signed in.");
        if (request.method != "POST")
            return refuse (turn, 405, "method.not-allowed",
                           "A company is removed with POST.");
        if (!is_json (request.header ("content-type")))
            return refuse (turn, 415, "request.media-type",
                           "Content-Type: application/json is needed.");
        auto texts {read_texts (request.body, {{"name", 1000}})};
        if (!texts)
            return refuse (turn, 400, "request.invalid",
                           "The name of the company is needed, and nothing else.");
        auto name {(*texts)["name"]};
        ask (
            turn,
            [company] (Store& database) { return database.company (company); },
            [self = shared_from_this (), turn, name,
             by = actor (turn, caller.user.username, "browser")] (
                std::optional<std::optional<CompanyRecord>> found)
            {
                if (!found || self->stopping)
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The server cannot answer right now.");
                if (!*found)
                    return self->refuse (turn, 404, "company.not-found",
                                         "There is no such company.");
                /* Nothing is stopped for a name that is wrong. */
                if ((*found)->name != name)
                    return self->refuse (turn,
                                         {"company.name-differs",
                                          "The name is not that of the company.", "name"},
                                         409);
                const auto& id {(*found)->id};
                /* The books are open in something that is not ours to stop. */
                if (auto status {self->supervisor.status (id)};
                    status && status->state == HostState::Locked)
                    return self->refuse (turn, 409, "company.lock-held",
                                         "Another program has the company's books open.");
                self->end_streams ([&id] (const Open& open)
                                   { return open.listening.company == id; });
                self->supervisor.remove (
                    id, [self, turn, id, name, by] (std::optional<HostSpec> host)
                    { self->trash_company (turn, id, name, by, std::move (host)); });
            });
    }

    /* The company's book host has stopped. If the company stays after all,
     * it is started again. */
    void trash_company (const TurnPtr& turn, const std::string& id,
                        const std::string& name, const Actor& by,
                        std::optional<HostSpec> host)
    {
        struct Removed
        {
            Result<CompanyRecord> company {std::unexpected (Failure {})};
            std::optional<Failure> problem;
        };
        auto log {[turn] (const Failure& failure)
                  {
                      gcse::http::log_event ({{"event", "error"},
                                              {"code", failure.code},
                                              {"detail", failure.detail},
                                              {"request_id", turn->note.request_id}});
                  }};
        /* How the book host stopped is on its way to the control database
         * by another thread, and may not be there yet: what is put in the
         * trash says it, so it is written here first. */
        std::optional<bool> clean;
        if (host)
            clean = host->clean_stop;
        bool asked {makers.ask (
            [id, name, by, clean, config = settings.config,
             organisation = turn->organisation] () -> Removed
            {
                Removed removed;
                try
                {
                    auto database {Store::open (config.control_database ())};
                    if (!database)
                        removed.company = std::unexpected (database.error ());
                    else
                    {
                        (*database)->enter (organisation);
                        if (clean)
                            (*database)->set_clean_stop (id, *clean);
                        removed.company = gcse::gateway::remove_company (
                            config, **database, id, name, by, &removed.problem);
                    }
                }
                catch (const std::exception& error)
                {
                    removed.company =
                        std::unexpected (Failure {"store.failed", error.what (), ""});
                }
                return removed;
            },
            [self = shared_from_this (), turn, host, log] (Removed removed)
            {
                if (!removed.company)
                {
                    const auto& failure {removed.company.error ()};
                    if (failure.code == "company.not-found")
                        return self->refuse (turn, failure, 404);
                    if (host)
                        self->supervisor.add (*host);
                    if (failure.code == "company.name-differs" ||
                        failure.code == "company.lock-held")
                        return self->refuse (turn, failure, 409);
                    log (failure);
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The company could not be removed right now.");
                }
                /* It is removed. That its books are still where they were
                 * is for whoever runs the server; the move is made when the
                 * gateway starts the next time. */
                if (removed.problem)
                    log (*removed.problem);
                Response response;
                response.status = 204;
                self->answer (turn, std::move (response));
            })};
        if (asked)
            return;
        if (host)
            supervisor.add (*host);
        refuse (turn, 503, "server.busy",
                "Companies are being made or removed already. Try again in a moment.", 2);
    }

    /* --- Choosing a password with a link ------------------------------- */

    void choose_password (const TurnPtr& turn)
    {
        if (!from_a_form (turn))
            return;
        const auto& request {turn->exchange->request ()};
        /* The password may be anything at all here, so that what is wrong
         * with it can be said. */
        auto texts {read_texts (request.body, {{"token", 4096},
                                               {"password", 1024 * 1024}})};
        if (!texts)
            return refuse (turn, 400, "request.invalid",
                           "The token of the link and a password are needed, and "
                           "nothing else.");
        auto token {(*texts)["token"]};
        auto password {std::make_shared<std::string> (std::move ((*texts)["password"]))};
        if (!password_is_taken (*password))
        {
            forget (*password);
            return answer (turn, problem (400, "password.unacceptable",
                                          "A password is at least " +
                                              std::to_string (shortest_password) +
                                              " characters, and at most " +
                                              std::to_string (longest_password) +
                                              " bytes.",
                                          "password", turn->note.request_id));
        }
        /* Whether the link is good is asked first: the password takes its
         * time to compute, and only one who holds a link gets to ask for
         * that. */
        store.ask (
            [token] (Store& database) { return database.password_link_user (token); },
            [self = shared_from_this (), turn, token,
             password] (std::optional<std::optional<std::string>> whose)
            {
                if (!whose)
                {
                    forget (*password);
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The server cannot answer right now.");
                }
                if (!*whose)
                {
                    forget (*password);
                    return self->refuse (turn, 404, "link.invalid",
                                         "The link is not one that can be used "
                                         "(any more).");
                }
                bool asked {self->hashers.ask (
                    [password]
                    {
                        auto hash {hash_password (*password)};
                        forget (*password);
                        return hash;
                    },
                    [self, turn, token] (std::optional<std::string> hash)
                    {
                        if (!hash)
                            return self->refuse (turn, 503, "server.unavailable",
                                                 "The server cannot answer right "
                                                 "now.");
                        self->store_password (turn, token, *hash);
                    })};
                if (!asked)
                {
                    forget (*password);
                    self->refuse (turn, 503, "auth.busy",
                                  "Too many are logging in right now. Try again in "
                                  "a moment.",
                                  1);
                }
            });
    }

    void store_password (const TurnPtr& turn, const std::string& token,
                         const std::string& hash)
    {
        store.ask (
            [token, hash, by = actor (turn, "", "link")] (Store& database)
            { return database.use_password_link (token, hash, by); },
            [self = shared_from_this (), turn] (
                std::optional<Result<std::string>> used)
            {
                if (!used)
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The server cannot answer right now.");
                if (!*used)
                    return self->refuse (turn, used->error (), 404);
                /* Whatever the old password let in is let in no more; the
                 * new one is not signed in with here. */
                turn->note.user = **used;
                self->end_streams ([&] (const Open& open)
                                   { return open.listening.username == **used; });
                Response response;
                response.status = 204;
                self->answer (turn, std::move (response));
            });
    }

    /* --- Mail ---------------------------------------------------------- */

    /* A message on its way: it counts against its account's limit, and
     * its key against being sent twice, until it is answered. */
    struct Mailing
    {
        std::string owner; ///< The account's: a company's id, or empty.
        std::string key;   ///< The caller's Idempotency-Key with their name, or empty.
        bool ended = false;
    };
    using MailingPtr = std::shared_ptr<Mailing>;

    MailingPtr begin_mailing (const std::string& owner, const std::string& key)
    {
        ++mailing[owner];
        if (!key.empty ())
            mailing_keys.insert (owner + "\n" + key);
        return std::make_shared<Mailing> (Mailing {owner, key, false});
    }

    void end_mailing (const MailingPtr& on_way)
    {
        if (on_way->ended)
            return;
        on_way->ended = true;
        leave (mailing, on_way->owner);
        if (!on_way->key.empty ())
            mailing_keys.erase (on_way->owner + "\n" + on_way->key);
    }

    /* What is known of an account before a message is sent with it. */
    struct MailPrepared
    {
        std::optional<MailAccountRecord> account;
        std::optional<SentMail> replay;
        int64_t count = 0;
        /** The organisation has sent as much in an hour as it may. */
        bool spent = false;
    };

    /* Ask for the account, whether the key has sent already and how many
     * were sent in the last hour; then @a go on with the account, or the
     * request has been answered. */
    void prepare_mail (const TurnPtr& turn, const MailingPtr& on_way,
                       std::function<void (MailAccountRecord)> go)
    {
        auto since {static_cast<int64_t> (std::time (nullptr)) - 3600};
        /* What is on its way counts too, this one aside. */
        int64_t going {0};
        for (const auto& [account, messages] : mailing)
            going += static_cast<int64_t> (messages);
        ask (
            turn,
            [owner = on_way->owner, key = on_way->key, since,
             going = going - 1] (Store& database)
            {
                MailPrepared prepared;
                prepared.account = database.mail_account (owner);
                prepared.replay = database.sent_with_key (owner, key);
                prepared.count = database.mail_count_since (owner, since);
                prepared.spent = database.mail_spent (going);
                return prepared;
            },
            [self = shared_from_this (), turn, on_way,
             go = std::move (go)] (std::optional<MailPrepared> prepared)
            {
                if (!prepared)
                {
                    self->end_mailing (on_way);
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The server cannot answer right now.");
                }
                /* Sent with this key before: that is the answer, and
                 * nothing is sent. */
                if (prepared->replay)
                {
                    self->end_mailing (on_way);
                    auto response {json_response (201, sent_mail_json (*prepared->replay))};
                    response.headers.emplace_back ("Idempotent-Replay", "true");
                    return self->answer (turn, std::move (response));
                }
                if (!prepared->account)
                {
                    self->end_mailing (on_way);
                    return self->refuse (turn, 409, "mail.no-account",
                                         on_way->owner.empty ()
                                             ? "The server has no mail account."
                                             : "The company has no mail account.");
                }
                /* What is on its way counts too, this one aside. */
                auto counted {prepared->count +
                              static_cast<int64_t> (self->mailing[on_way->owner]) - 1};
                if (counted >= self->settings.config.mail.per_hour)
                {
                    self->end_mailing (on_way);
                    return self->refuse (turn, 429, "mail.limit",
                                         "As many messages as may be sent in an hour have "
                                         "been sent. Try again later.",
                                         60);
                }
                if (prepared->spent)
                {
                    self->end_mailing (on_way);
                    return self->refuse (turn, 429, "quota.mail",
                                         "The organisation has sent as many messages as "
                                         "it may in an hour. Try again later.",
                                         60);
                }
                go (std::move (*prepared->account));
            });
    }

    /* A message that was not sent, refused as what went wrong. */
    void mail_failed (const TurnPtr& turn, const SentMail& sent)
    {
        auto status {failure_status (sent.code)};
        refuse (turn, status, sent.code.c_str (),
                failure_detail ({false, sent.code, sent.reply}), status == 503 ? 5 : 0);
    }

    /* Hand @a message in with @a account on a thread of its own, write it
     * down, and give @a answered what the log has of it. One that never
     * got to the server (it is too large, too many are being sent) is
     * given to @a answered as not sent, and is not written down. */
    void hand_in (const TurnPtr& turn, const std::string& sender, const std::string& kind,
                  const MailAccountRecord& account,
                  std::shared_ptr<mail::Message> message, const MailingPtr& on_way,
                  std::function<void (const SentMail&)> answered)
    {
        SentMail record;
        record.owner = account.owner;
        record.kind = kind;
        record.sender = sender;
        record.to = message->to;
        record.subject = message->subject;
        record.request_id = turn->note.request_id;
        record.idempotency_key = on_way->key;
        if (auto wrong {mail::check_message (*message)})
        {
            end_mailing (on_way);
            record.code = wrong->code;
            return answered (record);
        }
        bool asked {mailers.ask (
            [config = settings.config, account, message]
            { return deliver (config, account, *message); },
            [self = shared_from_this (), turn, record, on_way,
             answered] (Delivery delivery) mutable
            {
                record.at = static_cast<int64_t> (std::time (nullptr));
                record.attachments = std::move (delivery.attached);
                record.sent = delivery.outcome.sent;
                record.code = delivery.outcome.code;
                record.reply = delivery.outcome.reply;
                record.message_id = delivery.message_id;
                self->ask (
                    turn,
                    [record] (Store& database) { return database.record_mail (record); },
                    [self, turn, record, on_way,
                     answered] (std::optional<int64_t> id) mutable
                    {
                        self->end_mailing (on_way);
                        /* What went, went, whether or not it got into the
                         * log: the server's log says that it did not. */
                        if (!id)
                            gcse::http::log_event ({{"event", "error"},
                                                    {"detail", "A message was handed in and not written down."},
                                                    {"request_id", turn->note.request_id}});
                        else
                            record.id = *id;
                        answered (record);
                    });
            })};
        if (!asked)
        {
            end_mailing (on_way);
            record.code = "server.busy";
            answered (record);
        }
    }

    void send_mail (const TurnPtr& turn, const Caller& caller, const Reach& reach)
    {
        const auto& request {turn->exchange->request ()};
        if (request.method != "POST")
            return refuse (turn, 405, "method.not-allowed",
                           "Messages are sent and listed.");
        if (!may_send_mail (effective_role (reach, caller.key)))
            return refuse (turn, 403, "auth.forbidden",
                           "The caller's role does not allow this.");
        if (!is_json (request.header ("content-type")))
            return refuse (turn, 415, "request.media-type",
                           "Content-Type: application/json is needed.");
        auto key {idempotency_key (turn, "send a message")};
        if (!key)
            return;
        auto wanted {read_new_mail (request.body)};
        if (!wanted)
            return refuse (turn, wanted.error (), 400);
        const auto& id {reach.company.id};
        /* The key is the caller's own: another user's is another key. */
        auto own_key {caller.user.username + ":" + *key};
        if (mailing_keys.contains (id + "\n" + own_key))
            return refuse (turn, 409, "idempotency.in-progress",
                           "A message with this Idempotency-Key is being sent.", 1);
        auto on_way {begin_mailing (id, own_key)};
        auto message {std::make_shared<mail::Message> (
            mail::Message {wanted->to, wanted->subject, wanted->text, {}})};
        prepare_mail (
            turn, on_way,
            [self = shared_from_this (), turn, caller, reach, on_way, message,
             addresses = wanted->attachments] (MailAccountRecord account)
            {
                self->attach (turn, caller, reach, addresses, 0, std::move (account),
                              message, on_way);
            });
    }

    /* Fetch the attachments one after the other from the company's book
     * host, as the caller: nobody attaches what they could not read. */
    void attach (const TurnPtr& turn, const Caller& caller, const Reach& reach,
                 const std::vector<std::string>& addresses, size_t at,
                 MailAccountRecord account, std::shared_ptr<mail::Message> message,
                 const MailingPtr& on_way)
    {
        if (at == addresses.size ())
            return hand_in (turn, caller.user.username, "message", account, message, on_way,
                            [self = shared_from_this (), turn, caller, reach,
                             addresses] (const SentMail& sent)
                            {
                                if (!sent.sent)
                                    return self->mail_failed (turn, sent);
                                self->note_sent (turn, caller, reach, addresses, 0, sent);
                            });
        const auto& id {reach.company.id};
        auto field {"attachments[" + std::to_string (at) + "]"};
        auto status {supervisor.status (id)};
        std::string state {state_of (id)};
        if (stopping || state != "ready" || !status)
        {
            end_mailing (on_way);
            return not_ready (turn, id, state);
        }
        if (in_flight[id] >= settings.requests_per_company)
        {
            end_mailing (on_way);
            return refuse (turn, 503, "server.busy",
                           "The server has too much to do right now.");
        }
        ++in_flight[id];
        supervisor.used (id);
        UpstreamRequest upstream;
        upstream.socket = status->socket;
        upstream.method = "GET";
        upstream.target = *attachment_target (id, addresses[at]);
        upstream.headers.emplace_back ("Host", "localhost");
        upstream.headers.emplace_back ("Accept", "application/pdf");
        upstream.headers.emplace_back ("X-GCSE-User", caller.user.username);
        upstream.headers.emplace_back ("X-GCSE-User-Name",
                                       header_text (caller.user.display_name));
        upstream.headers.emplace_back ("X-GCSE-Role", effective_role (reach, caller.key));
        upstream.headers.emplace_back ("X-GCSE-Request-Id", turn->note.request_id);
        auto limits {settings.upstream};
        limits.answer = limits.pdf;
        auto failed {[self = shared_from_this (), turn, on_way, field] (
                         int status, const char* code, const std::string& detail)
                     {
                         self->end_mailing (on_way);
                         self->answer (turn, problem (status, code, detail, field,
                                                      turn->note.request_id));
                     }};
        ask_book_host (
            net, std::move (upstream), limits,
            [self = shared_from_this (), turn, caller, reach, addresses, at,
             account = std::move (account), message, on_way, failed,
             field] (UpstreamAnswer answer) mutable
            {
                self->leave (self->in_flight, reach.company.id);
                if (answer.failure == UpstreamFailure::NotReached ||
                    answer.failure == UpstreamFailure::Lost)
                    return failed (503, "company.loading",
                                   "The company's books are being read.");
                if (answer.failure != UpstreamFailure::None || answer.status == 401)
                    return failed (502, "upstream.failed",
                                   "The company's books could not be asked.");
                /* What the book host refused the report with is what the
                 * message is refused with, at the attachment. */
                if (answer.status != 200)
                {
                    boost::system::error_code unreadable;
                    auto parsed {json::parse (answer.body, unreadable)};
                    const json::object* said {!unreadable && parsed.is_object ()
                                                  ? &parsed.as_object () : nullptr};
                    auto text {[said] (const char* name)
                               {
                                   auto found {said ? said->if_contains (name) : nullptr};
                                   return found && found->is_string ()
                                       ? std::string {found->as_string ()} : std::string {};
                               }};
                    auto code {text ("code")};
                    if (code.empty () || answer.status < 400 || answer.status > 599)
                        return failed (502, "upstream.failed",
                                       "The company's books could not be asked.");
                    return failed (answer.status, code.c_str (), text ("detail"));
                }
                auto type {answer.header ("content-type")};
                if (!type || lower (type->substr (0, type->find (';'))) != "application/pdf")
                    return failed (400, "mail.attachment-invalid",
                                   "The attachment is not a PDF.");
                auto disposition {answer.header ("content-disposition")};
                auto name {disposition ? disposition_name (*disposition) : std::string {}};
                if (name.empty ())
                    name = "attachment-" + std::to_string (at + 1) + ".pdf";
                message->attachments.push_back ({name, "application/pdf",
                                                 std::move (answer.body)});
                self->attach (turn, caller, reach, addresses, at + 1, std::move (account),
                              message, on_way);
            },
            [self = shared_from_this (), id, failed] (
                UpstreamAnswer, std::shared_ptr<UpstreamStream> stream)
            {
                stream->close ();
                self->leave (self->in_flight, id);
                failed (400, "mail.attachment-invalid", "The attachment is not a PDF.");
            });
    }

    /* A question of the gateway's own to a book host, as the caller. */
    std::optional<UpstreamRequest> as_caller (const TurnPtr& turn, const Caller& caller,
                                              const Reach& reach, const char* method,
                                              const std::string& below)
    {
        auto status {supervisor.status (reach.company.id)};
        if (stopping || !status || std::string {state_of (reach.company.id)} != "ready")
            return std::nullopt;
        UpstreamRequest upstream;
        upstream.socket = status->socket;
        upstream.method = method;
        upstream.target = "/api/v1/companies/" + reach.company.id + below;
        upstream.headers.emplace_back ("Host", "localhost");
        upstream.headers.emplace_back ("Accept", "application/json");
        upstream.headers.emplace_back ("X-GCSE-User", caller.user.username);
        upstream.headers.emplace_back ("X-GCSE-User-Name",
                                       header_text (caller.user.display_name));
        upstream.headers.emplace_back ("X-GCSE-Role", effective_role (reach, caller.key));
        upstream.headers.emplace_back ("X-GCSE-Request-Id", turn->note.request_id);
        return upstream;
    }

    /* The message has gone. Say so of the invoices and the reminders that
     * were in it, one after the other, and give the answer. It is the same
     * answer if that cannot be noted: what went, went. A draft and what
     * another program issued are not noted; nor is it an error. */
    void note_sent (const TurnPtr& turn, const Caller& caller, const Reach& reach,
                    const std::vector<std::string>& addresses, size_t at,
                    const SentMail& sent)
    {
        std::optional<Letter> letter;
        while (at < addresses.size () && !(letter = letter_of (addresses[at])))
            ++at;
        if (!letter)
            return answer (turn, json_response (201, sent_mail_json (sent)));
        auto next {[self = shared_from_this (), turn, caller, reach, addresses, at, sent]
                   { self->note_sent (turn, caller, reach, addresses, at + 1, sent); }};
        if (!letter->reminder)
            return note_letter (turn, caller, reach, letter->id, "", at, sent, next);
        /* The reminder knows its invoice. */
        auto asked {as_caller (turn, caller, reach, "GET", "/reminders/" + letter->id)};
        auto said {[self = shared_from_this (), turn, caller, reach, at, sent, next,
                    id = letter->id] (const UpstreamAnswer& answer)
                   {
                       boost::system::error_code unreadable;
                       auto parsed {json::parse (answer.body, unreadable)};
                       auto of {!unreadable && parsed.is_object ()
                                    ? parsed.as_object ().if_contains ("invoice")
                                    : nullptr};
                       if (answer.status != 200 || !of || !of->is_string ())
                       {
                           self->not_noted (turn, answer.status);
                           return next ();
                       }
                       self->note_letter (turn, caller, reach,
                                          std::string {of->as_string ()}, id, at, sent,
                                          next);
                   }};
        note_by (turn, std::move (asked), std::move (said));
    }

    void note_letter (const TurnPtr& turn, const Caller& caller, const Reach& reach,
                      const std::string& invoice, const std::string& reminder, size_t at,
                      const SentMail& sent, std::function<void ()> next)
    {
        auto request {as_caller (turn, caller, reach, "POST",
                                 "/invoices/" + invoice + "/deliveries")};
        if (request)
        {
            json::object body {{"way", "mail"},
                               {"to", json::value_from (sent.to)},
                               {"message_id", sent.message_id}};
            if (!reminder.empty ())
                body["reminder"] = reminder;
            request->body = json::serialize (body);
            request->headers.emplace_back ("Content-Type", "application/json");
            request->headers.emplace_back ("Idempotency-Key", "mail-" + random_hex (8) + "-" +
                                                                  std::to_string (at));
        }
        note_by (turn, std::move (request),
                 [self = shared_from_this (), turn, next] (const UpstreamAnswer& answer)
                 {
                     if (answer.status != 201 && answer.status != 409)
                         self->not_noted (turn, answer.status);
                     next ();
                 });
    }

    /* Ask, for a short while: whoever sent the message waits for it. */
    void note_by (const TurnPtr& turn, std::optional<UpstreamRequest> request,
                  std::function<void (const UpstreamAnswer&)> said)
    {
        if (!request)
            return said ({UpstreamFailure::NotReached, 0, {}, {}, {}});
        auto limits {settings.upstream};
        limits.answer = std::min<std::chrono::milliseconds> (
            limits.answer, std::chrono::seconds {20});
        ask_book_host (net, std::move (*request), limits,
                       [said] (UpstreamAnswer answer) { said (answer); },
                       [said, self = shared_from_this (), turn] (
                           UpstreamAnswer, std::shared_ptr<UpstreamStream> stream)
                       {
                           stream->close ();
                           said ({UpstreamFailure::Lost, 0, {}, {}, {}});
                       });
    }

    void not_noted (const TurnPtr& turn, int status)
    {
        gcse::http::log_event ({{"event", "error"},
                                {"detail", "What was mailed was not noted as sent."},
                                {"status", status},
                                {"request_id", turn->note.request_id}});
    }

    /* A message that only says that the account works, to an address that
     * whoever sees to the account gives. */
    void test_mail (const TurnPtr& turn, const Caller& caller,
                    const std::optional<Reach>& reach)
    {
        const auto& request {turn->exchange->request ()};
        if (request.method != "POST")
            return refuse (turn, 405, "method.not-allowed", "A test message is sent.");
        if (reach ? !may_manage_mail (effective_role (*reach, caller.key))
                  : !administrator (caller))
            return refuse (turn, 403, "auth.forbidden", "The caller may not do this.");
        if (!is_json (request.header ("content-type")))
            return refuse (turn, 415, "request.media-type",
                           "Content-Type: application/json is needed.");
        auto to {read_test_mail (request.body)};
        if (!to)
            return refuse (turn, to.error (), 400);
        auto message {std::make_shared<mail::Message> (
            test_message (*to, reach ? reach->company.language : std::string {},
                          reach ? reach->company.name : std::string {}))};
        auto on_way {begin_mailing (reach ? reach->company.id : std::string {}, "")};
        prepare_mail (turn, on_way,
                      [self = shared_from_this (), turn, on_way, message,
                       sender = caller.user.username] (MailAccountRecord account)
                      {
                          self->hand_in (turn, sender, "test", account, message, on_way,
                                         [self, turn] (const SentMail& sent)
                                         {
                                             if (!sent.sent)
                                                 return self->mail_failed (turn, sent);
                                             self->answer (turn, json_response (
                                                                     200, sent_mail_json (sent)));
                                         });
                      });
    }

    /* The link that an administrator made, sent from the server's account.
     * The answer has the link only if it was not sent, so that whoever
     * made it can hand it over in another way. */
    void send_invitation (const TurnPtr& turn, Outcome::Invite invite)
    {
        auto message {std::make_shared<mail::Message> (
            invitation (settings.config, invite.user,
                        link_address (settings.config, invite.link), invite.link.expires_at))};
        auto on_way {begin_mailing ("", "")};
        hand_in (turn, turn->note.user, "invitation", invite.account, message, on_way,
                 [self = shared_from_this (), turn, invite] (const SentMail& sent)
                 {
                     auto link {link_json (self->settings.config, invite.link)};
                     json::object invitation {{"to", invite.user.email}, {"sent", sent.sent}};
                     if (!sent.code.empty ())
                         invitation["code"] = sent.code;
                     if (!sent.reply.empty ())
                         invitation["reply"] = sent.reply;
                     if (sent.sent)
                         link.erase ("url");
                     link["invitation"] = std::move (invitation);
                     if (!invite.with_user)
                         return self->answer (turn, json_response (201, link));
                     self->answer (turn, json_response (
                                             201, json::object {{"user", user_json (invite.user)},
                                                                {"link", link}}));
                 });
    }

    /* The caller is known. */
    void known (const TurnPtr& turn, const Known& known, const std::string& rest,
                const std::string& company, bool reads)
    {
        const auto& request {turn->exchange->request ()};
        const auto& caller {*known.caller};

        /* A session that has to turn a second factor on reaches that, its
         * own description and its end, and nothing else. */
        bool own_factor {rest == "/account/two-factor" ||
                         rest.rfind ("/account/two-factor/", 0) == 0};
        if (caller.limited && rest != "/session" && !own_factor)
            return refuse (turn, 403, "two-factor.enrolment-required",
                           "The organisation asks for a second factor. Turn one on "
                           "to go on.");
        if (own_factor)
            return two_factor (turn, caller, rest);

        /* An organisation that is shut lets nobody do anything in it. What
         * is the user's own whatever organisation they are in stays: who
         * they are, their organisations (where they may choose another)
         * and, for the one who looks after the server, the organisations
         * themselves. */
        bool own {rest == "/session" || rest == "/account/organisations" ||
                  rest.rfind ("/account/organisations/", 0) == 0};
        bool servers {rest == "/organisations" || rest.rfind ("/organisations/", 0) == 0 ||
                      rest == "/registrations" ||
                      rest.rfind ("/registrations/", 0) == 0 ||
                      rest == "/server/audit-log"};
        if (!own && !servers)
        {
            if (!caller.organisation)
                return refuse (turn, 404, "organisation.not-found",
                               "There is no such organisation.");
            if (caller.organisation->state != "active")
                return refuse (turn, 403, "organisation.suspended",
                               "The organisation is shut. Whoever looks after the "
                               "server can say why.");
        }

        /* Mail is the gateway's: it sends, with the accounts that it keeps.
         * What it only reads out of its database is among the rest. */
        const auto company_root {"/companies/" + company};
        if (rest == "/mail-account/test")
            return test_mail (turn, caller, std::nullopt);
        if (!company.empty () && (rest == company_root + "/mail-account/test" ||
                                  (rest == company_root + "/mail" &&
                                   request.method != "GET" && request.method != "HEAD")))
        {
            if (!known.company)
                return refuse (turn, 404, "company.not-found", "There is no such company.");
            if (rest == company_root + "/mail")
                return send_mail (turn, caller, *known.company);
            return test_mail (turn, caller, known.company);
        }

        /* What the gateway answers out of its own database. The members
         * of a company are among it: that part of a company's address
         * never reaches its book host. */
        if (admin_address (rest))
            return ask_admin (turn, caller, known.company, rest);
        if (rest == "/account/password")
            return change_password (turn, caller);
        if (rest.rfind ("/device-codes/", 0) == 0)
            return settle_device (turn, caller, rest);
        if (rest == "/local" || rest.rfind ("/local/", 0) == 0)
            return local_request (turn, caller, rest);
        if (rest == "/companies" && request.method == "POST")
            return make_company (turn, caller);
        /* For one who need not have a role in the company, and never the
         * book host's to answer. */
        if (!company.empty () && rest == company_root + "/removal")
            return remove_company (turn, caller, company);

        if (!company.empty ())
        {
            /* A company that the caller has no role in does not exist, as
             * far as they are told: that it does is not theirs to know. */
            if (!known.company)
                return refuse (turn, 404, "company.not-found",
                               "There is no such company.");
            return pass_on (turn, caller, *known.company);
        }

        if (rest == "/session")
        {
            if (reads)
                return answer (turn, json_response (200, session_json (caller)));
            /* A program that was let in with a code signs out: its token
             * is worth nothing from now. */
            if (caller.device)
                return store.ask (
                    [token = caller.token,
                     by = actor (turn, caller.user.username, "device")] (Store& database)
                    { return database.end_device_session (token, by); },
                    [self = shared_from_this (), turn,
                     handle = caller.device->handle] (std::optional<bool> ended)
                    {
                        if (!ended)
                            return self->refuse (turn, 503, "server.unavailable",
                                                 "The server cannot answer right now.");
                        self->end_streams ([&] (const Open& open)
                                           { return open.listening.session == handle; });
                        Response response;
                        response.status = 204;
                        self->answer (turn, std::move (response));
                    });
            /* Nothing happens to a caller that came with a key. */
            if (!caller.session)
            {
                Response response;
                response.status = 204;
                return answer (turn, std::move (response));
            }
            return store.ask (
                [cookie = caller.cookie,
                 by = actor (turn, caller.user.username, "browser")] (Store& database)
                { return database.end_session (cookie, by); },
                [self = shared_from_this (), turn,
                 handle = caller.session->handle] (std::optional<bool> ended)
                {
                    if (!ended)
                        return self->refuse (turn, 503, "server.unavailable",
                                             "The server cannot answer right now.");
                    /* What the session was listening to, it listens to no
                     * more. */
                    self->end_streams ([&] (const Open& open)
                                       { return open.listening.session == handle; });
                    Response response;
                    response.status = 204;
                    response.headers.emplace_back ("Set-Cookie",
                                                   self->session_cookie (""));
                    self->answer (turn, std::move (response));
                });
        }
        if (!reads)
            return refuse (turn, rest == "/companies" || rest == "/chart-templates" ||
                                     rest == "/report-layouts"
                                     ? 405 : 404,
                           rest == "/companies" || rest == "/chart-templates" ||
                                   rest == "/report-layouts"
                               ? "method.not-allowed" : "not-found",
                           "There is nothing to do at this address.");
        if (rest == "/companies")
        {
            auto all {request.query.find ("all")};
            if (all != request.query.end ())
            {
                if (all->second != "true" && all->second != "false")
                    return refuse (turn, 400, "request.invalid", "all is true or false.");
                if (all->second == "true" && !administrator (caller))
                    return refuse (turn, 403, "auth.forbidden",
                                   "All the companies are for an administrator of "
                                   "the organisation.");
            }
            json::array items;
            for (const auto& reach : known.companies)
                items.push_back (access_json (reach.company,
                                              effective_role (reach, caller.key),
                                              state_of (reach.company.id),
                                              known.organisations));
            /* A company that the administrator has no role in: its books
             * are not theirs to open, its members are theirs to see to. */
            for (const auto& other : known.others)
            {
                auto item {access_json (other, "", state_of (other.id),
                                        known.organisations)};
                item.erase ("role");
                item["permissions"] = json::array {"members.manage"};
                items.push_back (std::move (item));
            }
            if (!known.others.empty ())
                std::sort (items.begin (), items.end (),
                           [] (const json::value& a, const json::value& b)
                           { return a.at ("name").as_string () < b.at ("name").as_string (); });
            return answer (turn, json_response (200, json::object {{"items", items}}));
        }
        if (rest == "/chart-templates" || rest == "/report-layouts")
        {
            /* What comes with the program as data, in the language asked
             * for: the gateway has no language of its own. */
            std::string language {"sv"};
            if (auto asked {request.query.find ("language")};
                asked != request.query.end ())
            {
                if (asked->second != "sv" && asked->second != "en")
                    return refuse (turn, 400, "request.invalid",
                                   "The language is sv or en.");
                language = asked->second;
            }
            bool charts {rest == "/chart-templates"};
            json::array items;
            if (auto entries {catalog.if_contains (charts ? "charts" : "layouts")};
                entries && entries->is_array ())
                for (const auto& entry : entries->as_array ())
                {
                    if (!entry.is_object ())
                        continue;
                    const auto& object {entry.as_object ()};
                    auto text {[&] (const char* field) -> std::string
                               {
                                   auto texts {object.if_contains (field)};
                                   if (!texts || !texts->is_object ())
                                       return "";
                                   auto found {texts->as_object ().if_contains (language)};
                                   return found && found->is_string ()
                                       ? std::string {found->as_string ()}
                                       : std::string {};
                               }};
                    json::object item {{"id", object.at ("id")},
                                       {"title", text ("title")}};
                    if (auto description {text ("description")}; !description.empty ())
                        item["description"] = description;
                    /* An older edition is there for the companies that
                     * have it. */
                    if (charts)
                    {
                        auto begin {object.if_contains ("begin_with")};
                        item["begin_with"] = !begin || !begin->is_bool () ||
                            begin->as_bool ();
                    }
                    items.push_back (std::move (item));
                }
            return answer (turn, json_response (200, json::object {{"items", items}}));
        }
        refuse (turn, 404, "not-found", "There is nothing at this address.");
    }

    /* Whether the company's books can be worked with right now, in the
     * words of the API. */
    const char* state_of (const std::string& company) const
    {
        auto status {supervisor.status (company)};
        if (!status)
            return "unavailable";
        switch (status->state)
        {
        case HostState::Ready:
            return "ready";
        case HostState::Waiting:
        case HostState::Starting:
        case HostState::Backoff:
            return "loading";
        case HostState::Resting:
            return "resting";
        case HostState::Stopping:
            /* On its way to rest: it is started again by whoever asks. */
            return supervisor.wake_would_start (company) ? "resting" : "unavailable";
        default:
            return "unavailable";
        }
    }

    /* The company's books cannot be asked right now: say why, and how soon
     * it is worth asking again. One that rests is woken by the asking. */
    void not_ready (const TurnPtr& turn, const std::string& id, const std::string& state)
    {
        if (!stopping && state == "resting")
            switch (supervisor.wake (id))
            {
            case Supervisor::Woken::Full:
                return refuse (turn, 503, "company.too-many-open",
                               "As many companies as the server keeps open at once "
                               "are in use. Try again in a moment.",
                               5);
            case Supervisor::Woken::Unknown:
                break;
            default:
                return refuse (turn, 503, "company.loading",
                               "The company's books are being read.", 1);
            }
        if (!stopping && state == "loading")
            return refuse (turn, 503, "company.loading",
                           "The company's books are being read.", 1);
        refuse (turn, 503, "company.unavailable",
                "The company's books cannot be opened right now.", 30);
    }

    /* --- To the book host ---------------------------------------------- */

    void pass_on (const TurnPtr& turn, const Caller& caller, const Reach& reach)
    {
        const auto& request {turn->exchange->request ()};
        const auto& id {reach.company.id};
        auto status {supervisor.status (id)};
        std::string state {state_of (id)};
        if (stopping || state != "ready")
            return not_ready (turn, id, state);
        /* Never more to a book host than it takes: beyond that it closes
         * connections without a word. */
        if (in_flight[id] >= settings.requests_per_company)
            return refuse (turn, 503, "server.busy",
                           "The server has too much to do right now.");
        /* A file is read now that it is known who sends it and that they
         * reach the company. The book host judges what they may do there,
         * but one who may not is not let send it. */
        if (turn->exchange->body_pending ())
        {
            auto role {gcse::http::parse_role (effective_role (reach, caller.key))};
            if (!role || !gcse::http::role_has (
                             *role, gcse::http::Permission::VouchersWrite))
                return refuse (turn, 403, "auth.forbidden",
                               "The caller's role does not allow this.");
            /* An organisation that stores as much as it may takes in no
             * more files. What is bookkeeping alone is never refused. */
            if (stored_full.contains (reach.company.organisation))
                return refuse (turn, 403, "quota.storage",
                               "The organisation stores as much as it may. Nothing "
                               "more is taken in as a file.");
            switch (turn->exchange->read_body (
                [self = shared_from_this (), turn]
                {
                    turn->file_read = true;
                    self->take_up (turn);
                }))
            {
            case gcse::http::BodyRead::Reading: return;
            case gcse::http::BodyRead::NoLength:
                return refuse (turn, 411, "request.length-required",
                               "Content-Length is needed with a file.");
            case gcse::http::BodyRead::TooLarge:
                return refuse (turn, 413, "request.too-large",
                               "The file is too large.");
            case gcse::http::BodyRead::Busy:
                return refuse (turn, 503, "server.busy",
                               "Too many files are being received right now.", 5);
            }
        }
        ++in_flight[id];
        supervisor.used (id);

        UpstreamRequest upstream;
        upstream.socket = status->socket;
        upstream.method = request.method;
        upstream.target = request.target;
        for (const auto& [name, sent_as] : request_headers)
            if (auto value {request.header (name)})
                upstream.headers.emplace_back (sent_as, *value);
        upstream.headers.emplace_back ("Host", "localhost");
        upstream.headers.emplace_back ("X-GCSE-User", caller.user.username);
        upstream.headers.emplace_back ("X-GCSE-User-Name",
                                       header_text (caller.user.display_name));
        upstream.headers.emplace_back ("X-GCSE-Role", effective_role (reach, caller.key));
        upstream.headers.emplace_back ("X-GCSE-Request-Id", turn->note.request_id);
        upstream.body = turn->exchange->take_body ();
        bool changes {request.method != "GET" && request.method != "HEAD"};
        Listening listening {caller.user.username,
                             caller.session ? caller.session->handle
                             : caller.device ? caller.device->handle : std::string {},
                             caller.key ? caller.key->id : std::string {}, id};

        /* Reading in a company's books is one request, and the book host does
         * nothing else until all of it is there. */
        auto limits {settings.upstream};
        if (request.path.ends_with ("/sie/imports"))
            limits.answer = limits.sie_import;
        else if (request.path.contains ("/invoices/") &&
                 (request.path.ends_with ("/pdf") ||
                  request.path.ends_with ("/issue")))
            limits.answer = limits.pdf;
        else if (auto format {request.query.find ("format")};
                 format != request.query.end () && format->second == "pdf")
            limits.answer = limits.pdf;
        ask_book_host (
            net, std::move (upstream), limits,
            [self = shared_from_this (), turn, id, changes,
             filed = turn->file_read ? std::optional<CompanyRecord> {reach.company}
                                     : std::nullopt] (UpstreamAnswer answer)
            {
                self->leave (self->in_flight, id);
                /* A file was taken: the company stores more than it did. */
                if (filed)
                    self->measure (*filed);
                self->answered (turn, std::move (answer), changes);
            },
            [self = shared_from_this (), turn, listening] (
                UpstreamAnswer head, std::shared_ptr<UpstreamStream> stream)
            {
                self->leave (self->in_flight, listening.company);
                self->stream (turn, listening, std::move (head), std::move (stream));
            });
    }

    void leave (std::map<std::string, size_t>& counted, const std::string& id)
    {
        auto found {counted.find (id)};
        if (found != counted.end () && --found->second == 0)
            counted.erase (found);
    }

    void answered (const TurnPtr& turn, UpstreamAnswer upstream, bool changes)
    {
        switch (upstream.failure)
        {
        case UpstreamFailure::None:
            break;
        case UpstreamFailure::NotReached:
            /* The book host was not there to take it: it is being started
             * again, and nothing was done. */
            return refuse (turn, 503, "company.loading",
                           "The company's books are being read.", 1);
        case UpstreamFailure::Lost:
            /* It took the request and did not answer. What was only read
             * can be read again; what was to change something may or may
             * not have. */
            if (!changes)
                return refuse (turn, 503, "company.loading",
                               "The company's books are being read.", 1);
            return refuse (turn, 503, "company.interrupted",
                           "The server was interrupted. Whether the change was "
                           "made is not known: read again before trying again.",
                           1);
        case UpstreamFailure::TooLarge:
            return refuse (turn, 502, "upstream.failed",
                           "The answer was more than is passed on.");
        }
        /* The book host does not know the caller it was told about: that
         * is the gateway's fault and not the caller's, whose browser
         * would otherwise take it for the end of the session. */
        if (upstream.status == 401)
            return refuse (turn, 502, "upstream.failed",
                           "The company's books could not be asked.");
        Response response;
        response.status = upstream.status;
        std::string timing;
        for (auto& [name, value] : upstream.headers)
        {
            if (name == "server-timing")
                timing = value;
            else if (answer_headers.contains (name))
                response.headers.emplace_back (canonical (name), std::move (value));
        }
        auto spent {std::chrono::duration<double, std::milli> (
                        Steady::now () - turn->began).count ()};
        response.headers.emplace_back (
            "Server-Timing", (timing.empty () ? "" : timing + ", ") + "gateway;dur=" +
                                 one_decimal (spent));
        response.body = std::move (upstream.body);
        if (turn->head)
        {
            /* The length is the one that the book host said. */
            finish_response (response, turn->note.request_id);
            response.content_length = upstream.content_length.value_or (0);
            response.body.clear ();
            return turn->exchange->respond (std::move (response), turn->note);
        }
        answer (turn, std::move (response));
    }

    static std::string canonical (const std::string& name)
    {
        static const std::map<std::string, std::string> names {
            {"content-type", "Content-Type"},
            {"etag", "ETag"},
            {"location", "Location"},
            {"retry-after", "Retry-After"},
            {"allow", "Allow"},
            {"idempotent-replay", "Idempotent-Replay"},
            {"cache-control", "Cache-Control"},
            {"content-disposition", "Content-Disposition"},
            {"content-security-policy", "Content-Security-Policy"}};
        auto found {names.find (name)};
        return found == names.end () ? name : found->second;
    }

    /* The stream of events: what the book host sends is passed on as it
     * comes, until either end closes, or what it was opened with is good
     * no more. */
    void stream (const TurnPtr& turn, const Listening& who, UpstreamAnswer,
                 std::shared_ptr<UpstreamStream> upstream)
    {
        const auto& id {who.company};
        if (stopping || streaming[id] >= settings.streams_per_company ||
            (!who.session.empty () &&
             listening[who.session] >= settings.streams_per_session))
        {
            upstream->close ();
            return refuse (turn, 503, "server.busy",
                           "Too many are listening for events.");
        }
        std::string head {"HTTP/1.1 200 OK\r\n"
                          "Content-Type: text/event-stream\r\n"
                          "Cache-Control: no-store\r\n"
                          "X-Content-Type-Options: nosniff\r\n"
                          "X-Accel-Buffering: no\r\n"
                          "X-Request-Id: " + turn->note.request_id + "\r\n"
                          "Connection: close\r\n\r\n"};
        std::weak_ptr<UpstreamStream> weak {upstream};
        if (!turn->exchange->stream (
                std::move (head), turn->note,
                [self = shared_from_this (), weak]
                {
                    /* The caller has gone: the book host need not go on. */
                    if (auto gone {weak.lock ()})
                    {
                        gone->close ();
                        self->forget_stream (gone);
                    }
                }))
        {
            upstream->close ();
            return refuse (turn, 503, "server.busy",
                           "Too many are listening for events.");
        }
        ++streaming[id];
        if (!who.session.empty ())
            ++listening[who.session];
        auto exchange {turn->exchange};
        streams.emplace (upstream, Open {who, exchange});
        upstream->pump (
            [exchange] (std::string bytes) { exchange->send (std::move (bytes)); },
            [self = shared_from_this (), weak, exchange]
            {
                /* The book host has gone: the caller is told by the end of
                 * the stream, and asks again. */
                if (auto ended {weak.lock ()})
                    self->forget_stream (ended);
                exchange->close ();
            });
        sweep_later ();
    }

    /* The stream is no longer one of those that are open. */
    void forget_stream (const std::shared_ptr<UpstreamStream>& stream)
    {
        auto found {streams.find (stream)};
        if (found == streams.end ())
            return;
        leave (streaming, found->second.listening.company);
        if (!found->second.listening.session.empty ())
            leave (listening, found->second.listening.session);
        streams.erase (found);
    }

    /* Close the streams that @a which says yes to, at both ends. */
    template <typename Which> void end_streams (Which which)
    {
        std::vector<std::pair<std::shared_ptr<UpstreamStream>, std::shared_ptr<Exchange>>>
            ended;
        for (const auto& [stream, open] : streams)
            if (which (open))
                ended.emplace_back (stream, open.exchange);
        for (const auto& [stream, exchange] : ended)
        {
            forget_stream (stream);
            stream->close ();
            exchange->close ();
        }
    }

    /* A stream is opened with what is good at the time. A session ends, a
     * key is revoked, a user is taken out of a company: so the database is
     * asked now and then whether each stream would still be opened, and
     * the ones that would not are closed. Only while there are streams. */
    void sweep_later ()
    {
        if (sweeping || stopping || streams.empty ())
            return;
        sweeping = true;
        sweep_timer.expires_after (settings.sweep);
        sweep_timer.async_wait (
            [self = shared_from_this ()] (boost::system::error_code cancelled)
            {
                if (cancelled || self->stopping)
                {
                    self->sweeping = false;
                    return;
                }
                std::vector<Listening> open;
                for (const auto& entry : self->streams)
                    open.push_back (entry.second.listening);
                self->store.ask (
                    [open] (Store& database)
                    {
                        std::vector<Listening> gone;
                        for (const auto& one : open)
                            if (!database.still_listens (one))
                                gone.push_back (one);
                        return gone;
                    },
                    [self] (std::optional<std::vector<Listening>> gone)
                    {
                        self->sweeping = false;
                        if (gone)
                            for (const auto& one : *gone)
                                self->end_streams (
                                    [&one] (const Open& open)
                                    {
                                        const auto& has {open.listening};
                                        return has.username == one.username &&
                                            has.session == one.session &&
                                            has.key == one.key &&
                                            has.company == one.company;
                                    });
                        self->sweep_later ();
                    });
            });
    }

    /* --- How much is stored (design 24, section 3.1) -------------------- */

    /* Measure what @a one company stores, or what all of them do, and find
     * out which organisations store as much as they may. Asked for as often
     * as anything changes; done one measuring at a time. */
    void measure (std::optional<CompanyRecord> one = std::nullopt)
    {
        /* On a person's own machine there is nobody to set a limit. */
        if (settings.config.local || stopping)
            return;
        if (one)
            to_measure.insert_or_assign (one->id, std::move (*one));
        else
            measure_all = true;
        if (!measuring)
            measure_next ();
    }

    void measure_next ()
    {
        measuring = false;
        if (stopping || (!measure_all && to_measure.empty ()))
            return;
        measuring = true;
        if (!measure_all)
        {
            std::vector<CompanyRecord> some;
            for (auto& entry : to_measure)
                some.push_back (std::move (entry.second));
            to_measure.clear ();
            return measure_these (std::move (some));
        }
        measure_all = false;
        to_measure.clear ();
        store.ask ([] (Store& database) { return database.companies_everywhere (); },
                   [self = shared_from_this ()] (
                       std::optional<std::vector<CompanyRecord>> found)
                   {
                       if (!found)
                       {
                           self->measuring = false;
                           return;
                       }
                       self->measure_these (std::move (*found));
                   });
    }

    void measure_these (std::vector<CompanyRecord> companies)
    {
        bool asked {measurers.ask (
            [config = settings.config, companies = std::move (companies)]
            { return measure_storage (config, companies); },
            [self = shared_from_this ()] (std::map<std::string, int64_t> sizes)
            {
                self->store.ask (
                    [sizes = std::move (sizes)] (Store& database)
                    {
                        for (const auto& [id, bytes] : sizes)
                            database.set_stored (id, bytes);
                        std::set<std::string> full;
                        for (const auto& organisation : database.organisations ())
                            if (organisation.quotas.storage &&
                                database.usage_of (organisation.id).stored >=
                                    *organisation.quotas.storage)
                                full.insert (organisation.id);
                        return full;
                    },
                    [self] (std::optional<std::set<std::string>> full)
                    {
                        if (full)
                            self->stored_full = std::move (*full);
                        self->measure_next ();
                    });
            })};
        if (!asked)
            measuring = false;
    }

    /* All of it when the gateway starts, and then now and again: what a
     * book host writes by itself is seen that way. */
    void measure_regularly ()
    {
        if (settings.config.local || stopping)
            return;
        measure ();
        measure_timer.expires_after (settings.measure);
        measure_timer.async_wait (
            [self = shared_from_this ()] (boost::system::error_code cancelled)
            {
                if (!cancelled && !self->stopping)
                    self->measure_regularly ();
            });
    }

    /* --- Registration (design 24, section 3.2) -------------------------- */

    /* Hand @a message in with the server's own account, on a thread of its
     * own, and say to @a then whether it went. */
    void from_the_server (const TurnPtr& turn, std::shared_ptr<mail::Message> message,
                          std::function<void (bool)> then)
    {
        bool asked {mailers.ask (
            [config = settings.config, message]
            { return deliver_from_server (config, *message); },
            [turn, then] (Delivery delivery)
            {
                if (!delivery.outcome.sent)
                    gcse::http::log_event ({{"event", "error"},
                                            {"code", delivery.outcome.code},
                                            {"detail", "A message of the server's own was "
                                                       "not sent: " +
                                                           delivery.outcome.reply},
                                            {"request_id", turn->note.request_id}});
                then (delivery.outcome.sent);
            })};
        if (!asked)
            then (false);
    }

    /* Somebody asks for an organisation of their own. The request is kept,
     * and a link is sent to the address: nothing is made until it has been
     * followed. */
    void ask_to_register (const TurnPtr& turn)
    {
        if (!from_a_form (turn))
            return;
        const auto& request {turn->exchange->request ()};
        boost::system::error_code unreadable;
        auto parsed {json::parse (request.body, unreadable)};
        NewRegistration wanted;
        const std::vector<std::pair<const char*, std::string*>> members {
            {"organisation", &wanted.organisation},
            {"username", &wanted.username},
            {"display_name", &wanted.display_name},
            {"email", &wanted.email}};
        bool readable {!unreadable && parsed.is_object ()};
        if (readable)
            for (const auto& member : parsed.as_object ())
            {
                auto known {std::find_if (members.begin (), members.end (),
                                          [&member] (const auto& one)
                                          { return member.key () == one.first; })};
                if (known == members.end () || !member.value ().is_string () ||
                    member.value ().as_string ().size () > 1000)
                {
                    readable = false;
                    break;
                }
                *known->second = std::string {member.value ().as_string ()};
            }
        if (!readable || wanted.organisation.empty () || wanted.username.empty () ||
            wanted.email.empty ())
            return refuse (turn, 400, "request.invalid",
                           "The name of the organisation, a user name and an e-mail "
                           "address are needed, and a name of one's own may come along.");
        wanted.username = lower (wanted.username);
        wanted.address = turn->client;
        constexpr int64_t good_for {24 * 3600};
        store.ask (
            [wanted, most = settings.config.registration.per_hour] (Store& database)
            {
                database.enter ("");
                return database.request_registration (wanted, good_for, most);
            },
            [self = shared_from_this (), turn] (
                std::optional<Result<std::pair<Registration, std::string>>> kept)
            {
                if (!kept)
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The server cannot answer right now.");
                if (!*kept)
                {
                    auto status {failure_status_of (kept->error ().code)};
                    if (status == 429)
                        return self->refuse (turn, 429, kept->error ().code.c_str (),
                                             kept->error ().detail, 600);
                    return self->refuse (turn, kept->error (), status);
                }
                const auto& [registration, token] {**kept};
                auto message {std::make_shared<mail::Message> (registration_confirmation (
                    self->settings.config, registration,
                    self->settings.config.public_url + "/register#confirm=" + token))};
                self->from_the_server (
                    turn, message,
                    [self, turn, expires_at = registration.expires_at] (bool sent)
                    {
                        if (!sent)
                            return self->refuse (turn, 503, "registration.mail-failed",
                                                 "The message with the link could not be "
                                                 "sent right now. Try again later.",
                                                 60);
                        self->answer (turn,
                                      json_response (
                                          202, json::object {{"expires_at",
                                                              gcse::http::rfc3339 (expires_at)}}));
                    });
            });
    }

    /* The link was followed: the address is the person's. Where anyone may
     * register, the organisation is made now, and the answer has the link
     * that its administrator chooses a password with. */
    void confirm_registration (const TurnPtr& turn)
    {
        if (!from_a_form (turn))
            return;
        auto texts {read_texts (turn->exchange->request ().body, {{"token", 256}})};
        if (!texts)
            return refuse (turn, 400, "request.invalid",
                           "The token of the link is needed, and nothing else.");
        store.ask (
            [token = (*texts)["token"],
             approval = settings.config.registration.mode == "approval",
             quotas = settings.config.default_quotas (),
             by = actor (turn, "", "registration")] (Store& database)
            {
                database.enter ("");
                return database.confirm_registration (token, approval, quotas, by);
            },
            [self = shared_from_this (), turn] (std::optional<Result<Registered>> done)
            {
                if (!done)
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The server cannot answer right now.");
                if (!*done)
                    return self->refuse (turn, done->error (),
                                         failure_status_of (done->error ().code));
                const auto& registration {(*done)->registration};
                turn->note.user = registration.username;
                json::object answer {{"state", registration.state},
                                     {"organisation", registration.organisation},
                                     {"username", registration.username}};
                if ((*done)->link)
                    answer["link"] = link_json (self->settings.config, *(*done)->link);
                self->answer (turn, json_response (200, std::move (answer)));
            });
    }

    /* The server's owner has said yes or no: the person is told, and the
     * owner's answer says whether they were. With a yes that could not be
     * sent, the answer has the link, to be handed over in another way. */
    void tell_decided (const TurnPtr& turn, Registered decided, Response response)
    {
        const auto& registration {decided.registration};
        auto message {std::make_shared<mail::Message> (registration_decided (
            settings.config, registration,
            decided.link ? link_address (settings.config, *decided.link) : std::string {},
            decided.link ? decided.link->expires_at : 0))};
        from_the_server (
            turn, message,
            [self = shared_from_this (), turn, decided,
             response = std::move (response)] (bool sent) mutable
            {
                json::object answer;
                answer["registration"] = registration_json (decided.registration);
                answer["told"] = sent;
                if (!sent && decided.link)
                    answer["link"] = link_json (self->settings.config, *decided.link);
                auto status {response.status};
                self->answer (turn, json_response (status, std::move (answer)));
            });
    }

    void stop ()
    {
        stopping = true;
        quit_timer.cancel ();
        sweep_timer.cancel ();
        measure_timer.cancel ();
        end_streams ([] (const Open&) { return true; });
    }
};

Front::Front (asio::io_context& net, FrontSettings settings, StoreThread& store,
              Supervisor& supervisor)
    : m_impl {std::make_shared<Impl> (net, std::move (settings), store, supervisor)}
{
    /* On demand, a book host is put to rest when nothing uses it: a
     * request that it has not answered and a stream that is open are
     * uses. */
    supervisor.in_use_by (
        [front = std::weak_ptr<Impl> {m_impl}] (const std::string& id)
        {
            auto self {front.lock ()};
            if (!self)
                return false;
            auto counted {[&id] (const std::map<std::string, size_t>& by_company)
                          {
                              auto found {by_company.find (id)};
                              return found != by_company.end () && found->second > 0;
                          }};
            return counted (self->in_flight) || counted (self->streaming);
        });
    m_impl->watch_for_quit ();
    m_impl->measure_regularly ();
}

Front::~Front () = default;

void
Front::handle (std::shared_ptr<Exchange> exchange)
{
    m_impl->handle (std::move (exchange));
}

void
Front::stop ()
{
    m_impl->stop ();
}

} // namespace gcse::gateway
