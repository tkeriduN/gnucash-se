// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file front.cpp
 *  @brief The gateway between the transport and the book hosts.
 */

#include "front.hpp"

#include "secrets.hpp"

#include <http-message.hpp>
#include <log.hpp>
#include <roles.hpp>

#include <boost/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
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
    std::optional<ApiKey> key; ///< Set if a key let them in.
};

/* What the control database is asked about a request, in one go. */
struct Known
{
    std::optional<Caller> caller;
    /** The company that the request is for, as the caller reaches it;
     *  nothing if they do not. */
    std::optional<Reach> company;
    /** The companies that the caller reaches; filled in when asked for. */
    std::vector<Reach> companies;
};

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

/* What the caller may do that belongs to no company. */
json::array
server_permissions (const Caller& caller)
{
    json::array permissions;
    if (caller.user.administrator)
        for (const char* name : {"users.manage", "companies.create", "audit.read"})
            permissions.emplace_back (name);
    return permissions;
}

/* What a book host's answer may carry on to the caller. Everything that
 * every answer carries is put on by the gateway itself. */
const std::set<std::string> answer_headers {
    "content-type", "etag", "location", "retry-after", "allow",
    "idempotent-replay", "cache-control"};

/* What of a request is the book host's to know. Who the caller is, it is
 * told by the gateway; what the caller showed the gateway stays here. */
const std::vector<std::pair<const char*, const char*>> request_headers {
    {"accept", "Accept"},
    {"accept-language", "Accept-Language"},
    {"content-type", "Content-Type"},
    {"if-match", "If-Match"},
    {"if-none-match", "If-None-Match"},
    {"idempotency-key", "Idempotency-Key"},
    {"last-event-id", "Last-Event-ID"}};

} // namespace

struct Front::Impl : std::enable_shared_from_this<Front::Impl>
{
    Impl (asio::io_context& context, FrontSettings s, StoreThread& t, Supervisor& v)
        : net {context}, settings {std::move (s)}, store {t}, supervisor {v}
    {
        public_authority = settings.config.public_url.substr (
            settings.config.public_url.find ("://") + 3);
        boost::system::error_code unreadable;
        auto parsed {json::parse (settings.catalog, unreadable)};
        if (!unreadable && parsed.is_object ())
            catalog = parsed.as_object ();
    }

    asio::io_context& net;
    FrontSettings settings;
    StoreThread& store;
    Supervisor& supervisor;
    std::string public_authority;
    json::object catalog;
    bool stopping = false;

    /* Touched on the network thread only. */
    std::map<std::string, size_t> in_flight; ///< Requests, by company.
    std::map<std::string, size_t> streaming; ///< Streams, by company.
    std::set<std::shared_ptr<UpstreamStream>> streams;

    /* One request, from when it is read until it is answered. */
    struct Turn
    {
        std::shared_ptr<Exchange> exchange;
        Note note;
        Steady::time_point began {Steady::now ()};
        bool head = false;
    };
    using TurnPtr = std::shared_ptr<Turn>;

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
            for (auto& [name, value] : response.headers)
                if (name == "Retry-After")
                    value = std::to_string (retry_after);
        answer (turn, std::move (response));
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

        /* Who the caller is, the book host is told by the gateway and by
         * nobody else. A caller that tries to say it is refused, not
         * tidied up. */
        for (const auto& [name, value] : request.headers)
            if (name.rfind ("x-gcse-", 0) == 0 && name != "x-gcse-csrf")
                return refuse (turn, 400, "request.invalid",
                               "The header " + name + " is not for a caller to send.");
        if (request.header ("expect"))
            return refuse (turn, 417, "request.invalid", "Expect is not taken.");
        if (auto coding {request.header ("transfer-encoding")};
            coding && lower (*coding) != "chunked")
            return refuse (turn, 400, "request.invalid",
                           "The transfer encoding is not one that is taken.");

        /* Addressed to this server, by one of its two names: the one that
         * users open and the one it listens on. */
        auto host {request.header ("host")};
        auto port {settings.listen_authority.substr (
            settings.listen_authority.rfind (':'))};
        if (!host || (*host != public_authority && *host != settings.listen_authority &&
                      *host != "localhost" + port))
            return refuse (turn, 400, "request.host",
                           "The request is not addressed to this server.");

        /* Outside the API are the files of the web client, for anyone who
         * can reach the server: they hold no secrets. */
        if (request.path != "/api" && request.path.rfind ("/api/", 0) != 0)
        {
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
            *origin != "http://localhost" + port)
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
                return answer (turn, json_response (
                                         200, json::object {
                                                  {"name", "GnuCash SE"},
                                                  {"version", settings.version},
                                                  {"license", "AGPL-3.0-or-later"},
                                                  {"source", settings.source_url},
                                                  {"sign_in", json::array {"password"}}}));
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

        std::string token;
        if (auto authorization {request.header ("authorization")})
        {
            const std::string scheme {"Bearer "};
            if (authorization->rfind (scheme, 0) == 0)
                token = authorization->substr (scheme.size ());
        }
        if (token.empty ())
            return refuse (turn, 401, "auth.required",
                           "The request does not say who it is from.");

        bool list {rest == "/companies"};
        store.ask (
            [token, company, list] (Store& database)
            {
                Known known;
                auto holder {database.api_key_holder (token)};
                if (!holder)
                    return known;
                known.caller = Caller {holder->user, holder->key};
                const auto& key {holder->key};
                /* A key that is for one company reaches no other. */
                auto within {[&key] (const std::string& id)
                             { return key.company.empty () || key.company == id; }};
                if (!company.empty () && within (company))
                    if (auto found {database.company (company)};
                        found && found->state == "active")
                        if (auto role {database.member_role (holder->user.username,
                                                             company)})
                            known.company = Reach {*found, *role};
                if (list)
                    for (auto& reach : database.companies_of (holder->user.username))
                        if (within (reach.company.id) &&
                            reach.company.state == "active")
                            known.companies.push_back (std::move (reach));
                return known;
            },
            [self = shared_from_this (), turn, rest, company,
             reads] (std::optional<Known> known)
            {
                if (!known)
                    return self->refuse (turn, 503, "server.unavailable",
                                         "The server cannot answer right now.");
                if (!known->caller)
                    return self->refuse (turn, 401, "auth.required",
                                         "The request does not say who it is from.");
                turn->note.user = known->caller->user.username;
                self->known (turn, *known, rest, company, reads);
            });
    }

    /* The caller is known. */
    void known (const TurnPtr& turn, const Known& known, const std::string& rest,
                const std::string& company, bool reads)
    {
        const auto& request {turn->exchange->request ()};
        const auto& caller {*known.caller};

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
                return answer (turn, json_response (
                                         200, json::object {
                                                  {"user", caller.user.username},
                                                  {"display_name", caller.user.display_name},
                                                  {"login", "token"},
                                                  {"permissions", server_permissions (caller)}}));
            if (request.method == "DELETE")
            {
                /* Nothing happens to a caller that came with a key. */
                Response response;
                response.status = 204;
                return answer (turn, std::move (response));
            }
            return refuse (turn, 404, "session.unavailable",
                           "A browser cannot sign in here yet.");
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
            json::array items;
            for (const auto& reach : known.companies)
            {
                auto role {effective_role (reach, caller.key)};
                json::object item {{"id", reach.company.id},
                                   {"name", reach.company.name},
                                   {"state", state_of (reach.company.id)},
                                   {"role", role}};
                if (!reach.company.organisation_number.empty ())
                    item["organisation_number"] = reach.company.organisation_number;
                json::array permissions;
                if (auto parsed {gcse::http::parse_role (role)})
                    for (const auto& name : gcse::http::permission_names (*parsed))
                        permissions.emplace_back (name);
                item["permissions"] = std::move (permissions);
                items.push_back (std::move (item));
            }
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
        default:
            return "unavailable";
        }
    }

    /* --- To the book host ---------------------------------------------- */

    void pass_on (const TurnPtr& turn, const Caller& caller, const Reach& reach)
    {
        const auto& request {turn->exchange->request ()};
        const auto& id {reach.company.id};
        auto status {supervisor.status (id)};
        std::string state {state_of (id)};
        if (stopping || state == "unavailable")
            return refuse (turn, 503, "company.unavailable",
                           "The company's books cannot be opened right now.", 30);
        if (state == "loading")
            return refuse (turn, 503, "company.loading",
                           "The company's books are being read.", 1);
        /* Never more to a book host than it takes: beyond that it closes
         * connections without a word. */
        if (in_flight[id] >= settings.requests_per_company)
            return refuse (turn, 503, "server.busy",
                           "The server has too much to do right now.");
        ++in_flight[id];

        UpstreamRequest upstream;
        upstream.socket = status->socket;
        upstream.method = request.method;
        upstream.target = request.target;
        for (const auto& [name, sent_as] : request_headers)
            if (auto value {request.header (name)})
                upstream.headers.emplace_back (sent_as, *value);
        upstream.headers.emplace_back ("Host", "localhost");
        upstream.headers.emplace_back ("X-GCSE-User", caller.user.username);
        upstream.headers.emplace_back ("X-GCSE-Role", effective_role (reach, caller.key));
        upstream.headers.emplace_back ("X-GCSE-Request-Id", turn->note.request_id);
        upstream.body = request.body;
        bool changes {request.method != "GET" && request.method != "HEAD"};

        ask_book_host (
            net, std::move (upstream), settings.upstream,
            [self = shared_from_this (), turn, id, changes] (UpstreamAnswer answer)
            {
                self->leave (self->in_flight, id);
                self->answered (turn, std::move (answer), changes);
            },
            [self = shared_from_this (), turn, id] (UpstreamAnswer head,
                                                    std::shared_ptr<UpstreamStream> stream)
            {
                self->leave (self->in_flight, id);
                self->stream (turn, id, std::move (head), std::move (stream));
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
            {"cache-control", "Cache-Control"}};
        auto found {names.find (name)};
        return found == names.end () ? name : found->second;
    }

    /* The stream of events: what the book host sends is passed on as it
     * comes, until either end closes. */
    void stream (const TurnPtr& turn, const std::string& id, UpstreamAnswer,
                 std::shared_ptr<UpstreamStream> upstream)
    {
        if (stopping || streaming[id] >= settings.streams_per_company)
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
                [self = shared_from_this (), id, weak]
                {
                    /* The caller has gone: the book host need not go on. */
                    if (auto gone {weak.lock ()})
                    {
                        gone->close ();
                        if (self->streams.erase (gone))
                            self->leave (self->streaming, id);
                    }
                }))
        {
            upstream->close ();
            return refuse (turn, 503, "server.busy",
                           "Too many are listening for events.");
        }
        ++streaming[id];
        streams.insert (upstream);
        auto exchange {turn->exchange};
        upstream->pump (
            [exchange] (std::string bytes) { exchange->send (std::move (bytes)); },
            [self = shared_from_this (), id, weak, exchange]
            {
                /* The book host has gone: the caller is told by the end of
                 * the stream, and asks again. */
                if (auto ended {weak.lock ()}; ended && self->streams.erase (ended))
                    self->leave (self->streaming, id);
                exchange->close ();
            });
    }

    void stop ()
    {
        stopping = true;
        auto all {std::move (streams)};
        streams.clear ();
        streaming.clear ();
        for (const auto& stream : all)
            stream->close ();
    }
};

Front::Front (asio::io_context& net, FrontSettings settings, StoreThread& store,
              Supervisor& supervisor)
    : m_impl {std::make_shared<Impl> (net, std::move (settings), store, supervisor)}
{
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
