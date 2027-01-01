// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file server.cpp
 *  @brief The book host between the transport and the engine: a request
 *  that the transport has read is prepared on the network thread, done
 *  on the engine thread and answered; a stream of events is fed from
 *  the journal. All that is decided about a request is decided in
 *  gcse-http.
 */

#include "server.hpp"

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/signal_set.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/thread_pool.hpp>
#include <boost/json.hpp>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <map>
#include <thread>

namespace asio = boost::asio;
namespace json = boost::json;
using Clock = std::chrono::steady_clock;
using error_code = boost::system::error_code;

namespace gcse::http
{

namespace
{

double
milliseconds (Clock::duration duration)
{
    return std::chrono::duration<double, std::milli> (duration).count ();
}

std::string
one_decimal (double value)
{
    char text[32];
    std::snprintf (text, sizeof text, "%.1f", value);
    return text;
}

} // namespace

struct Server::Impl
{
    explicit Impl (Limits l)
        : limits {l}, pdfs {static_cast<size_t> (std::max (1, l.pdf_jobs))},
          listener {net, l}
    {
    }

    Limits limits;
    asio::io_context net {1};
    asio::io_context engine {1};
    std::optional<asio::executor_work_guard<asio::io_context::executor_type>>
        engine_work;
    std::thread thread;
    /* Reading and writing files: slow next to everything else here. */
    asio::thread_pool files {2};
    /* Making PDFs: each takes seconds and much memory, so there are few
     * at a time, and they do not keep the files waiting. */
    asio::thread_pool pdfs;
    App* app = nullptr;
    gcse::Company* company = nullptr;

    Listener listener;
    asio::signal_set signals {net};
    asio::steady_timer heartbeat {net};

    /* Those who listen for events: where each of them is in the journal,
     * and which window it is, if it said so. Touched on the network thread
     * only. */
    struct Listening
    {
        std::string position;
        std::string user;
        std::string client; ///< Empty: not one of those who are here.
    };
    std::map<std::shared_ptr<Exchange>, Listening> listeners;

    std::atomic<int> queued {0};
    /* Requests for a PDF that are under way, from the queue of the engine
     * until the answer is given. */
    std::atomic<int> pdf_requests {0};
    std::atomic<int> exit_code {0};

    void handle (std::shared_ptr<Exchange> exchange);
    void receive (std::shared_ptr<Exchange> exchange, Prepared prepared, Note note);
    void work (std::shared_ptr<Exchange> exchange, Prepared prepared, Note note);
    void stream (const std::shared_ptr<Exchange>& exchange, const Note& note,
                 const Identity& identity);
    void forget (const std::shared_ptr<Exchange>& exchange);
    std::string present () const;
    void tell_present ();
    void push (const std::shared_ptr<Exchange>& exchange, std::string& position);
    void push_all ();
    void beat ();
    void begin_stop ();

    /* What is in memory is no longer what is stored: whoever started this
     * process starts it again. */
    void stop_broken ()
    {
        exit_code = 3;
        asio::post (net, [this] { begin_stop (); });
    }
};

/* On the network thread: everything that needs no engine is answered
 * here, the rest is queued for the engine thread. */
void
Server::Impl::handle (std::shared_ptr<Exchange> exchange)
{
    auto prepared {app->prepare (exchange->request ())};
    Note note {prepared.identity.request_id, prepared.identity.user};
    if (prepared.response)
    {
        auto response {std::move (*prepared.response)};
        if (response.event_stream)
            return stream (exchange, note, prepared.identity);
        if (prepared.head)
            drop_body (response);
        return exchange->respond (std::move (response), std::move (note));
    }

    if (prepared.wants_file)
        return receive (std::move (exchange), std::move (prepared),
                        std::move (note));
    work (std::move (exchange), std::move (prepared), std::move (note));
}

/* On the network thread: the caller may send the file, so it is read, put
 * in its place by a thread for files, and then the rest is done. */
void
Server::Impl::receive (std::shared_ptr<Exchange> exchange, Prepared prepared,
                       Note note)
{
    auto refuse {[exchange, note] (int status, const char* code, const char* detail)
                 {
                     auto response {problem (status, code, detail, "",
                                             note.request_id)};
                     finish_response (response, note.request_id);
                     exchange->respond (std::move (response), note);
                 }};
    auto held {std::make_shared<Prepared> (std::move (prepared))};
    auto store {[this, exchange, held, note] ()
                {
                    asio::post (files, [this, exchange, held, note] () mutable
                                {
                                    auto refused {app->take_file (
                                        *held, exchange->take_body ())};
                                    if (refused)
                                        return exchange->respond (
                                            std::move (*refused), std::move (note));
                                    asio::post (net, [this, exchange, held, note] ()
                                                {
                                                    work (exchange,
                                                          std::move (*held), note);
                                                });
                                });
                }};
    if (!exchange->body_pending ())
        return store (); /* Read already: it was empty. */
    switch (exchange->read_body (store))
    {
    case BodyRead::Reading: return;
    case BodyRead::NoLength:
        return refuse (411, "request.length-required",
                       "Content-Length is needed with a file.");
    case BodyRead::TooLarge:
        return refuse (413, "request.too-large", "The file is too large.");
    case BodyRead::Busy:
        return refuse (503, "server.busy",
                       "Too many files are being received right now.");
    }
}

/* On the network thread: work for the engine thread. */
void
Server::Impl::work (std::shared_ptr<Exchange> exchange, Prepared prepared,
                    Note note)
{
    if (queued >= limits.queue || !engine_work)
    {
        auto response {problem (503, "server.busy",
                                "The server has too much to do right now.", "",
                                note.request_id)};
        finish_response (response, note.request_id);
        return exchange->respond (std::move (response), std::move (note));
    }
    /* A PDF that there is no room for is refused before the engine has put
     * its report together. */
    bool heavy {prepared.heavy};
    if (heavy && pdf_requests >= limits.pdf_jobs + limits.pdf_waiting)
    {
        auto response {problem (503, "server.busy",
                                "Too many reports are being made right now.", "",
                                note.request_id)};
        finish_response (response, note.request_id);
        return exchange->respond (std::move (response), std::move (note));
    }
    if (heavy)
        ++pdf_requests;
    ++queued;
    asio::post (
        engine,
        [this, heavy, exchange = std::move (exchange),
         prepared = std::move (prepared), note = std::move (note),
         queued_at = Clock::now ()] () mutable
        {
            --queued;
            auto begun {Clock::now ()};
            auto response {app->run (prepared, *company)};
            auto done {Clock::now ()};
            note.queue = milliseconds (begun - queued_at);
            note.engine = milliseconds (done - begun);
            response.headers.emplace_back (
                "Server-Timing", "queue;dur=" + one_decimal (note.queue) +
                                     ", engine;dur=" + one_decimal (note.engine));
            bool broken {app->broken ()};
            /* What turned out to be heavy only now: the PDF of an invoice may
             * have been made already. */
            if (response.heavy && response.later && !heavy)
            {
                if (pdf_requests < limits.pdf_jobs + limits.pdf_waiting)
                {
                    ++pdf_requests;
                    heavy = true;
                }
                else if (response.whole)
                {
                    response.later = nullptr;
                    response.then = nullptr;
                }
                else
                {
                    response = problem (503, "server.busy",
                                        "Too many reports are being made right "
                                        "now.", "", note.request_id);
                    finish_response (response, note.request_id);
                }
            }
            if (response.later)
            {
                /* A file is to be read, or a PDF made: the engine does not
                 * wait for it. */
                bool made_slowly {response.heavy};
                /* The engine stays for what comes of it. */
                auto rest {[this, heavy, exchange, response = std::move (response),
                            note, stay = asio::make_work_guard (engine)] () mutable
                           {
                               auto begun {Clock::now ()};
                               bool slow {response.heavy};
                               app->do_later (response, note.request_id);
                               if (slow)
                               {
                                   note.pdf = milliseconds (Clock::now () - begun);
                                   for (auto& [name, value] : response.headers)
                                       if (name == "Server-Timing")
                                           value += ", pdf;dur=" +
                                               one_decimal (note.pdf);
                               }
                               if (heavy)
                                   --pdf_requests;
                               if (!response.then)
                                   return exchange->respond (std::move (response),
                                                             std::move (note));
                               asio::post (
                                   engine,
                                   [this, exchange, response = std::move (response),
                                    note = std::move (note)] () mutable
                                   {
                                       app->do_then (response, *company);
                                       bool broken {app->broken ()};
                                       exchange->respond (std::move (response),
                                                          std::move (note));
                                       if (broken)
                                           stop_broken ();
                                   });
                           }};
                if (made_slowly)
                    asio::post (pdfs, std::move (rest));
                else
                    asio::post (files, std::move (rest));
            }
            else
            {
                exchange->respond (std::move (response), std::move (note));
                if (heavy)
                    --pdf_requests;
            }
            if (broken)
                stop_broken ();
        });
}

/* The stream of events: the head, what the client missed, and then
 * whatever the journal gets, until either side closes. A window that says
 * which it is, is among those who are here for as long. */
void
Server::Impl::stream (const std::shared_ptr<Exchange>& exchange, const Note& note,
                      const Identity& identity)
{
    std::string head {"HTTP/1.1 200 OK\r\n"
                      "Content-Type: text/event-stream\r\n"
                      "Cache-Control: no-store\r\n"
                      "X-Content-Type-Options: nosniff\r\n"
                      "X-Accel-Buffering: no\r\n"
                      "X-Request-Id: " + note.request_id + "\r\n"
                      "Connection: close\r\n\r\n"};
    if (!exchange->stream (std::move (head), note,
                           [this, weak = std::weak_ptr<Exchange> {exchange}]
                           {
                               if (auto gone {weak.lock ()})
                                   forget (gone);
                           }))
    {
        auto response {problem (503, "server.busy",
                                "Too many are listening for events.", "",
                                note.request_id)};
        finish_response (response, note.request_id);
        return exchange->respond (std::move (response), note);
    }
    auto& journal {app->journal ()};
    auto& listening {listeners[exchange]};
    listening.user = identity.user;
    listening.client = identity.client;
    auto last {exchange->request ().header ("last-event-id")};
    if (last && !last->empty ())
    {
        listening.position = *last;
        push (exchange, listening.position); /* What was missed, or "reset". */
    }
    else
    {
        /* A new listener: from now. The id alone is where a client that
         * loses the connection asks to go on from. */
        listening.position = journal.id_of (journal.latest ());
        exchange->send ("id: " + listening.position + "\n\n");
    }
    /* Who is here. When the window is new here everyone is told, the new
     * one too. */
    if (listening.client.empty () ||
        !app->presence ().arrive (identity.user, identity.name, identity.client))
        if (auto who {present ()}; !who.empty ())
            exchange->send (std::move (who));
}

/* A listener has gone, and with its last stream the window that it was. */
void
Server::Impl::forget (const std::shared_ptr<Exchange>& exchange)
{
    auto found {listeners.find (exchange)};
    if (found == listeners.end ())
        return;
    auto gone {std::move (found->second)};
    listeners.erase (found);
    if (!gone.client.empty ())
        app->presence ().leave (gone.user, gone.client);
}

/* Who is here, as an event; nothing when nobody is and nobody was told
 * otherwise. It has no id: where a listener is in the journal is not
 * moved by it. */
std::string
Server::Impl::present () const
{
    json::array all;
    for (const auto& one : app->presence ().all ())
    {
        json::object item {{"client", one.client}, {"user", one.user}};
        if (!one.name.empty ())
            item["name"] = one.name;
        if (!one.resource.empty ())
            item["resource"] = one.resource;
        if (one.editing)
            item["editing"] = true;
        all.emplace_back (std::move (item));
    }
    if (all.empty ())
        return {};
    return "event: presence\ndata: " +
        json::serialize (json::object {{"present", std::move (all)}}) + "\n\n";
}

/* On the network thread: someone came, went or moved. */
void
Server::Impl::tell_present ()
{
    auto who {present ()};
    if (who.empty ())
        who = "event: presence\ndata: {\"present\":[]}\n\n";
    auto all = listeners;
    for (auto& [exchange, unused] : all)
        if (listeners.contains (exchange))
            exchange->send (std::string {who});
}

/* Send what the journal has got since @a position. */
void
Server::Impl::push (const std::shared_ptr<Exchange>& exchange,
                    std::string& position)
{
    auto& journal {app->journal ()};
    auto entries {journal.since (position)};
    std::string out;
    if (!entries)
    {
        /* What the client last saw is no longer kept. */
        position = journal.id_of (journal.latest ());
        out += "event: reset\nid: " + position + "\ndata: {}\n\n";
    }
    else
        for (const auto& entry : *entries)
        {
            position = journal.id_of (entry.number);
            json::array resources;
            for (const auto& resource : entry.resources)
                resources.emplace_back (resource);
            json::object data {{"resources", std::move (resources)}};
            /* Whose command it was, and from which of their windows. */
            if (!entry.by.empty ())
                data["by"] = entry.by;
            if (!entry.client.empty ())
                data["client"] = entry.client;
            out += "event: change\nid: " + position + "\ndata: " +
                json::serialize (data) + "\n\n";
        }
    if (!out.empty ())
        exchange->send (std::move (out));
}

void
Server::Impl::push_all ()
{
    /* A listener that is closed while it is sent to leaves the map. */
    auto all = listeners;
    for (auto& [exchange, unused] : all)
    {
        auto found {listeners.find (exchange)};
        if (found != listeners.end ())
            push (exchange, found->second.position);
    }
}

/* Say to those who listen that the connection is alive. */
void
Server::Impl::beat ()
{
    heartbeat.expires_after (limits.heartbeat);
    heartbeat.async_wait ([this] (error_code failure)
                          {
                              if (failure || listener.stopping ())
                                  return;
                              auto all = listeners;
                              for (auto& [exchange, unused] : all)
                                  exchange->send (": \n\n");
                              beat ();
                          });
}

/* On the network thread. */
void
Server::Impl::begin_stop ()
{
    if (listener.stopping ())
        return;
    if (limits.log)
        log_event ({{"event", "stopping"}});
    error_code ignored;
    signals.cancel (ignored);
    heartbeat.cancel ();
    /* Once no connection is left nothing more can be asked of the
     * engine: let it finish. */
    listener.stop ([this] { engine_work.reset (); });
}

Server::Server (Limits limits) : m_impl {std::make_unique<Impl> (limits)} {}

Server::~Server ()
{
    m_impl->files.join ();
    m_impl->pdfs.join ();
    m_impl->net.stop ();
    if (m_impl->thread.joinable ())
        m_impl->thread.join ();
}

std::expected<std::string, std::string>
Server::listen (const Listen& where)
{
    return m_impl->listener.listen (where);
}

void
Server::start (App& app, bool handle_signals)
{
    auto& impl {*m_impl};
    impl.app = &app;
    impl.engine_work.emplace (impl.engine.get_executor ());
    if (handle_signals)
    {
        impl.signals.add (SIGINT);
        impl.signals.add (SIGTERM);
        impl.signals.async_wait ([&impl] (error_code failure, int)
                                 {
                                     if (!failure)
                                         impl.begin_stop ();
                                 });
    }
    /* What a command changed is told to those who listen: the journal
     * calls on the engine thread, the connections live on this one. */
    app.journal ().on_append (
        [&impl] { asio::post (impl.net, [&impl] { impl.push_all (); }); });
    /* And who is here: said on whichever thread it changed. */
    app.presence ().on_change (
        [&impl] { asio::post (impl.net, [&impl] { impl.tell_present (); }); });
    impl.listener.leave_body (is_upload);
    impl.listener.start (
        [&impl] (std::shared_ptr<Exchange> exchange)
        { impl.handle (std::move (exchange)); });
    impl.beat ();
    impl.thread = std::thread {[&impl] { impl.net.run (); }};
}

int
Server::run (gcse::Company& company)
{
    auto& impl {*m_impl};
    impl.company = &company;
    impl.engine.run ();
    /* The engine has nothing left to do and nothing more can come. */
    impl.app->journal ().on_append (nullptr);
    impl.app->presence ().on_change (nullptr);
    impl.files.join ();
    impl.pdfs.join ();
    impl.net.stop ();
    if (impl.thread.joinable ())
        impl.thread.join ();
    return impl.exit_code;
}

void
Server::stop ()
{
    asio::post (m_impl->net, [impl = m_impl.get ()] { impl->begin_stop (); });
}

} // namespace gcse::http
