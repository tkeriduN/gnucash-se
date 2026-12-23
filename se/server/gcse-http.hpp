// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file gcse-http.hpp
 *  @brief The book host without its sockets: a request in, a response
 *  out. Routing, who the caller is and what they may do, JSON, the
 *  status code for each error, preconditions and repeated requests.
 *
 *  Nothing here knows about Boost.Beast or a network, so all of it is
 *  tested by calling it. What a request and an answer are, and the roles,
 *  are shared with the gateway and come from se/common. Design: docs/design/08-book-host-and-api.md.
 */

#ifndef GCSE_HTTP_HPP
#define GCSE_HTTP_HPP

#include <gcse-core.hpp>

#include <http-message.hpp>
#include <roles.hpp>

#include "session.hpp"

#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace gcse::pdf
{
class Renderer;
}

namespace gcse::http
{

class StaticFiles;
class Catalog;

/* --- Who the caller is and what they may do --------------------------- */

/** How the caller showed who they are. The three are never mixed in
 *  one request. */
enum class Login
{
    Gateway, ///< Headers that the gateway set, over the Unix socket.
    Token,   ///< The token that the book host was started with.
    Browser, ///< The cookie of a session that a one-time code opened.
};

struct Identity
{
    std::string user;
    Role role = Role::Reader;
    Login login = Login::Token;
    std::string request_id;
};

/* --- The stream of events --------------------------------------------- */

/** What has changed, for the clients that listen. In memory: a client
 *  that comes back after the book host has been started again, or with
 *  a number that is no longer kept, is told to read everything again. */
class ChangeJournal
{
public:
    struct Entry
    {
        uint64_t number;
        std::vector<std::string> resources;
    };

    ChangeJournal ();

    /** New every time the book host starts. */
    const std::string& epoch () const { return m_epoch; }

    /** Record what a command changed; calls the listener, if one is set. */
    void append (std::vector<std::string> resources);

    /** The entries after the one with @a last_id ("EPOCH-NUMBER"), or
     *  nothing if that id is not one that the journal can continue from
     *  and the client has to start over. An empty id starts from now. */
    std::optional<std::vector<Entry>> since (const std::string& last_id) const;

    std::string id_of (uint64_t number) const;
    uint64_t latest () const;

    /** Called after every append, on the thread that appended. */
    void on_append (std::function<void ()> listener);

private:
    std::string m_epoch;
    mutable std::mutex m_mutex;
    std::deque<Entry> m_entries;
    uint64_t m_next = 1;
    std::function<void ()> m_listener;
};

/* --- The application -------------------------------------------------- */

struct Config
{
    /** The Unix socket: who the caller is comes in headers that only the
     *  gateway can set. */
    bool trust_headers = false;
    /** TCP on the loopback: the caller shows this token, and is @a user
     *  with @a role. */
    std::string token;
    std::string user = "local";
    Role role = Role::Administrator;
    /** The address the book host listens on, "127.0.0.1:PORT"; requests
     *  over TCP must be addressed to it. */
    std::string authority;
    /** Where se/api/openapi.yaml is, to serve it. */
    std::string openapi_file;
    /** Where the source code of this very program is offered. */
    std::string source_url = "https://github.com/tkeriduN/gnucash-se";
    /** The web client's files, served outside /api. Over TCP only. */
    std::shared_ptr<const StaticFiles> web;
    /** Whether a browser can get a session for a one-time code. Over TCP
     *  only, and never together with trust_headers. */
    bool web_sessions = false;
    /** What comes with the program as data: the charts of accounts to
     *  start from. Nothing, if not set. */
    std::shared_ptr<const Catalog> catalog;
    /** The language of the process, "sv" or "en": the company's. Texts
     *  that the server has in several languages are given in it. */
    std::string language = "sv";
    /** Where the files of the supporting documents are: the directory
     *  that the company is opened with. None: no documents are taken. */
    std::shared_ptr<const gcse::DocumentFiles> documents;
    /** The most that one file may be, in bytes. */
    size_t max_document = 25 * 1024 * 1024;
    /** Makes the reports into PDFs. None: a report is not to be had as
     *  one (pdf.unavailable). */
    std::shared_ptr<const gcse::pdf::Renderer> pdf;
    /** The most lines of a report that is made into a PDF. */
    size_t pdf_lines = 10'000;
};

/** What a request comes to before the engine is asked: an answer, or a
 *  piece of work for the engine thread. */
class Prepared
{
public:
    using Work = std::move_only_function<Response (gcse::Company&)>;

    std::optional<Response> response; ///< Set: answer this, do no work.
    Work work;
    Identity identity;
    std::string idempotency_key;  ///< Empty: not a request to remember.
    std::string fingerprint;      ///< Of the request, with the key.
    std::string if_none_match;    ///< The ETag that the caller already has.
    /** The request brings a file: its body is to be given to
     *  App::take_file() before the work is done. */
    bool wants_file = false;
    std::shared_ptr<gcse::StoredFile> file; ///< Where the work finds it.
    bool head = false;            ///< Answer without the body.
    /** The answer is a PDF, which is slow to make: whoever handles the
     *  request lets only so many of them be under way. */
    bool heavy = false;
};

/** One route, for the comparison with the description of the API. */
struct RouteInfo
{
    std::string method;
    std::string path;       ///< As in openapi.yaml, relative to /api/v1.
    std::string operation;  ///< The operationId.
    std::string permission;
    bool if_match;
    bool idempotency_key;
};

class App
{
public:
    /** @a clock is the clock of the browser sessions, for tests. */
    explicit App (Config config, Sessions::Clock clock = nullptr);

    /** The company that is served. Until it is set, everything but the
     *  server's own information is answered with "company.loading". */
    void set_company (const std::string& id);
    /** From now on everything is answered with "reload-required". */
    void set_broken ();
    bool broken () const;

    /** Everything that can be done without the engine: routing, login,
     *  permission, parsing. Any thread, one call at a time. */
    Prepared prepare (const Request& request) const;

    /** Put the file that a request brings in its place. Any thread, but
     *  not one that others wait for: it is written to the disk. An
     *  answer if that could not be done. */
    std::optional<Response> take_file (Prepared& prepared,
                                       const std::string& bytes) const;

    /** Do the work, on the engine thread, and nowhere else. The answer
     *  may have something left to do: Response::later. */
    Response run (Prepared& prepared, gcse::Company& company);

    /** What is left to do for an answer from run(), if anything: on a
     *  thread for files. */
    void do_later (Response& response, const std::string& request_id) const;

    /** And what that is to leave in the books, if anything (Response::then):
     *  on the engine thread, after do_later(). */
    void do_then (Response& response, gcse::Company& company);

    /** All of it in one: for tests and simple callers. */
    Response handle (const Request& request, gcse::Company& company);

    ChangeJournal& journal () { return m_journal; }
    const Config& config () const { return m_config; }

    static std::vector<RouteInfo> routes ();

private:
    Response carry_out (Prepared& prepared, gcse::Company& company);
    /** Does it, and answers for an exception that nobody else caught. */
    Response guarded (const std::string& request_id,
                      const std::function<Response ()>& work);

    struct Remembered
    {
        std::string fingerprint;
        Response response;
        std::chrono::steady_clock::time_point at;
    };

    Config m_config;
    std::string m_company;
    bool m_ready = false;
    bool m_broken = false;
    mutable std::mutex m_state;
    ChangeJournal m_journal;
    mutable Sessions m_sessions; /* Has a lock of its own. */
    /* Repeated requests; touched on the engine thread only. */
    std::map<std::string, Remembered> m_remembered;
    std::deque<std::string> m_remembered_order;
    size_t m_remembered_bytes = 0;
};

/** A problem answer (RFC 9457) with the status that the code maps to. */
Response problem (const gcse::Error& error, const std::string& request_id = "");
int status_for (const gcse::Error& error);

} // namespace gcse::http

#endif /* GCSE_HTTP_HPP */
