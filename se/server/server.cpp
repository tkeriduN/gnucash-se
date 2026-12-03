// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file server.cpp
 *  @brief The transport: HTTP/1.1 with Boost.Beast over TCP on the
 *  loopback and over a Unix socket. All that is decided about a request
 *  is decided in gcse-http; here it is read, handed over and answered.
 */

#include "server.hpp"

#include "json-io.hpp"

#include <boost/asio/dispatch.hpp>
#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/local/stream_protocol.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/signal_set.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/write.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/json.hpp>

#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <csignal>
#include <iostream>
#include <mutex>
#include <set>
#include <thread>

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace bhttp = boost::beast::http;
namespace json = boost::json;
using tcp = asio::ip::tcp;
using local = asio::local::stream_protocol;
using Clock = std::chrono::steady_clock;

namespace gcse::http
{

std::optional<Listen>
parse_listen (const std::string& text)
{
    Listen where;
    const std::string unix_prefix {"unix:"};
    if (text.rfind (unix_prefix, 0) == 0)
    {
        where.unix_socket = true;
        where.path = text.substr (unix_prefix.size ());
        /* The path has to fit in the address of a socket. */
        if (where.path.empty () || where.path.size () > 100)
            return std::nullopt;
        return where;
    }
    for (const std::string host : {"127.0.0.1:", "localhost:"})
        if (text.rfind (host, 0) == 0)
        {
            auto port {text.substr (host.size ())};
            if (port.empty () || port.size () > 5 ||
                port.find_first_not_of ("0123456789") != std::string::npos)
                return std::nullopt;
            auto number {std::stoi (port)};
            if (number > 65535)
                return std::nullopt;
            where.port = static_cast<uint16_t> (number);
            return where;
        }
    return std::nullopt;
}

namespace
{

std::mutex log_mutex;

} // namespace

void
log_event (json::object entry)
{
    auto now {std::chrono::duration_cast<std::chrono::seconds> (
        std::chrono::system_clock::now ().time_since_epoch ())};
    entry["time"] = rfc3339 (now.count ());
    std::lock_guard lock {log_mutex};
    std::cerr << json::serialize (entry) << std::endl;
}

namespace
{

double
milliseconds (Clock::duration duration)
{
    return std::chrono::duration<double, std::milli> (duration).count ();
}

int64_t
microseconds (Clock::duration duration)
{
    return std::chrono::duration_cast<std::chrono::microseconds> (duration)
        .count ();
}

std::string
one_decimal (double value)
{
    char text[32];
    std::snprintf (text, sizeof text, "%.1f", value);
    return text;
}

/* Headers that say who the caller is or what the request is. One of
 * them given twice is a request that two programs may read in two
 * ways, and is refused. */
bool
only_once (const std::string& name)
{
    static const std::set<std::string> names {
        "host",          "authorization",   "content-type",   "content-length",
        "transfer-encoding", "if-match",    "if-none-match",  "idempotency-key",
        "origin",        "last-event-id",   "cookie"};
    return names.contains (name) || name.rfind ("x-gcse-", 0) == 0;
}

class ConnectionBase
{
public:
    virtual ~ConnectionBase () = default;
    /** Close now if nothing is under way; otherwise once it is done. */
    virtual void stop () = 0;
    /** Close now. */
    virtual void close () = 0;
    /** A stream of events: send what the journal has got since. */
    virtual void push () = 0;
    /** A stream of events: say that the connection is alive. */
    virtual void beat () = 0;
};

} // namespace

struct Server::Impl
{
    explicit Impl (Limits l) : limits {l} {}

    Limits limits;
    asio::io_context net {1};
    asio::io_context engine {1};
    std::optional<asio::executor_work_guard<asio::io_context::executor_type>>
        engine_work;
    std::thread thread;
    App* app = nullptr;
    gcse::Company* company = nullptr;

    tcp::acceptor tcp_acceptor {net};
    local::acceptor unix_acceptor {net};
    bool unix_socket = false;
    std::string unix_path;
    asio::signal_set signals {net};
    asio::steady_timer heartbeat {net};
    asio::steady_timer drain {net};
    asio::steady_timer retry {net};

    /* Touched on the network thread only. */
    std::set<std::shared_ptr<ConnectionBase>> connections;
    size_t streams = 0;
    bool stopping = false;

    std::atomic<int> queued {0};
    std::atomic<int> exit_code {0};

    void accept ();
    template <typename Socket> void admit (Socket socket);
    void beat ();
    void begin_stop ();
    void closed (const std::shared_ptr<ConnectionBase>& connection);
};

namespace
{

/* One connection. @a Protocol is tcp or local. */
template <typename Protocol>
class Connection : public ConnectionBase,
                   public std::enable_shared_from_this<Connection<Protocol>>
{
public:
    using Socket = typename Protocol::socket;

    Connection (Server::Impl& server, Socket socket, bool is_local)
        : m_server {server}, m_stream {std::move (socket)}, m_local {is_local}
    {
    }

    void start () { read (); }

    void stop () override
    {
        if (m_state == State::Reading || m_state == State::Streaming ||
            m_state == State::Lingering)
            close ();
        /* Otherwise the answer under way is the last one. */
    }

    void close () override
    {
        if (m_state == State::Closed)
            return;
        bool streaming {m_state == State::Streaming};
        m_state = State::Closed;
        beast::error_code ignored;
        m_stream.socket ().shutdown (Socket::shutdown_both, ignored);
        m_stream.close ();
        if (streaming)
            --m_server.streams;
        m_server.closed (this->shared_from_this ());
    }

    void push () override
    {
        if (m_state != State::Streaming)
            return;
        auto& journal {m_server.app->journal ()};
        auto entries {journal.since (m_position)};
        if (!entries)
        {
            /* What the client last saw is no longer kept. */
            m_position = journal.id_of (journal.latest ());
            m_out += "event: reset\nid: " + m_position + "\ndata: {}\n\n";
        }
        else
            for (const auto& entry : *entries)
            {
                m_position = journal.id_of (entry.number);
                json::array resources;
                for (const auto& resource : entry.resources)
                    resources.emplace_back (resource);
                m_out += "event: change\nid: " + m_position + "\ndata: " +
                    json::serialize (json::object {
                        {"resources", std::move (resources)}}) + "\n\n";
            }
        flush ();
    }

    void beat () override
    {
        if (m_state != State::Streaming)
            return;
        m_out += ": \n\n";
        flush ();
    }

private:
    enum class State { Reading, Working, Writing, Lingering, Streaming, Closed };

    void read ()
    {
        m_state = State::Reading;
        m_parser.emplace ();
        m_parser->header_limit (static_cast<std::uint32_t> (m_server.limits.header));
        m_parser->body_limit (m_server.limits.body);
        m_stream.expires_after (m_server.limits.read);
        bhttp::async_read (
            m_stream, m_buffer, *m_parser,
            [self = this->shared_from_this ()] (beast::error_code failure, size_t)
            { self->on_read (failure); });
    }

    void on_read (beast::error_code failure)
    {
        if (m_state == State::Closed)
            return;
        m_started = Clock::now ();
        m_request_id.clear ();
        m_user.clear ();
        m_method.clear ();
        m_path.clear ();
        if (failure == bhttp::error::header_limit)
            return refuse (431, "request.too-large",
                           "The headers of the request are too large.");
        if (failure == bhttp::error::body_limit)
            return refuse (413, "request.too-large",
                           "The body of the request is too large.");
        if (failure)
        {
            /* A request that cannot be read is answered; a connection
             * that ended, or took too long, is closed. */
            if (failure.category () == bhttp::make_error_code (
                    bhttp::error::bad_method).category () &&
                failure != bhttp::error::end_of_stream &&
                failure != bhttp::error::partial_message)
                return refuse (400, "request.invalid",
                               "The request is not HTTP that can be read.");
            return close ();
        }

        const auto& message {m_parser->get ()};
        m_keep_alive = message.keep_alive ();
        m_method = std::string {message.method_string ()};
        /* A body with two lengths is a body that a go-between and this
         * server may cut in two places. */
        if (message.count (bhttp::field::content_length) &&
            message.count (bhttp::field::transfer_encoding))
            return refuse (400, "request.invalid",
                           "Content-Length and Transfer-Encoding together are "
                           "not taken.");
        /* One request at a time: more bytes after the request are not
         * a request that was asked for. */
        if (m_buffer.size () > 0)
            return refuse (400, "request.invalid",
                           "One request at a time is taken on a connection.");

        Request request;
        request.method = m_method;
        request.local_socket = m_local;
        std::string target {message.target ()};
        if (target.empty () || target.front () != '/')
            return refuse (400, "request.invalid",
                           "The address of the request is not a path.");
        auto mark {target.find ('?')};
        request.path = target.substr (0, mark);
        m_path = request.path;
        if (mark != std::string::npos)
        {
            auto query {parse_query (target.substr (mark + 1))};
            if (!query)
                return refuse (400, "request.invalid",
                               "The query of the address cannot be read.");
            request.query = std::move (*query);
        }
        for (const auto& field : message)
        {
            std::string name {field.name_string ()};
            for (auto& letter : name)
                if (letter >= 'A' && letter <= 'Z')
                    letter = static_cast<char> (letter - 'A' + 'a');
            std::string value {field.value ()};
            auto [place, added] {request.headers.emplace (name, value)};
            if (added)
                continue;
            if (only_once (name))
                return refuse (400, "request.invalid",
                               "A header that may be given once is given twice.");
            place->second += ", " + value;
        }
        request.body = message.body ();

        auto prepared {m_server.app->prepare (request)};
        m_request_id = prepared.identity.request_id;
        m_user = prepared.identity.user;
        if (prepared.response)
        {
            auto response {std::move (*prepared.response)};
            if (response.event_stream)
                return stream (request);
            if (prepared.head)
                drop_body (response);
            return respond (std::move (response));
        }

        /* Work for the engine thread. */
        if (m_server.queued >= m_server.limits.queue || !m_server.engine_work)
        {
            auto response {problem (503, "server.busy",
                                    "The server has too much to do right now.",
                                    "", m_request_id)};
            finish_response (response, m_request_id);
            return respond (std::move (response));
        }
        m_state = State::Working;
        m_stream.expires_never ();
        ++m_server.queued;
        asio::post (
            m_server.engine,
            [self = this->shared_from_this (), prepared = std::move (prepared),
             queued_at = Clock::now ()] () mutable
            {
                auto& server {self->m_server};
                --server.queued;
                auto begun {Clock::now ()};
                auto response {server.app->run (prepared, *server.company)};
                auto done {Clock::now ()};
                response.headers.emplace_back (
                    "Server-Timing",
                    "queue;dur=" + one_decimal (milliseconds (begun - queued_at)) +
                        ", engine;dur=" + one_decimal (milliseconds (done - begun)));
                bool broken {server.app->broken ()};
                asio::post (server.net,
                            [self, response = std::move (response),
                             queue = milliseconds (begun - queued_at),
                             engine = milliseconds (done - begun)] () mutable
                            {
                                self->m_queue = queue;
                                self->m_engine = engine;
                                self->respond (std::move (response));
                            });
                if (broken)
                {
                    /* What is in memory is no longer what is stored:
                     * whoever started this process starts it again. */
                    server.exit_code = 3;
                    asio::post (server.net, [&server] { server.begin_stop (); });
                }
            });
    }

    /* An answer that the transport makes itself; the connection is
     * closed after it, since what follows on it cannot be trusted. */
    void refuse (int status, const char* code, const char* detail)
    {
        if (m_request_id.empty ())
            m_request_id = "-";
        auto response {problem (status, code, detail, "", "")};
        finish_response (response, "");
        m_keep_alive = false;
        m_linger = true;
        respond (std::move (response));
    }

    /* The client may still be sending what was refused. Closing now
     * would throw away the answer on its way to it: say that nothing
     * more comes, and take what it sends for a moment before closing. */
    void linger ()
    {
        m_state = State::Lingering;
        beast::error_code ignored;
        m_stream.socket ().shutdown (Socket::shutdown_send, ignored);
        m_stream.expires_after (std::chrono::seconds {2});
        discard ();
    }

    void discard ()
    {
        m_buffer.consume (m_buffer.size ());
        m_stream.async_read_some (
            m_buffer.prepare (16 * 1024),
            [self = this->shared_from_this ()] (beast::error_code failure,
                                                size_t count)
            {
                self->m_discarded += count;
                if (failure || self->m_discarded > 4 * 1024 * 1024 ||
                    self->m_state != State::Lingering)
                    return self->close ();
                self->discard ();
            });
    }

    void respond (Response response)
    {
        if (m_state == State::Closed)
            return;
        m_state = State::Writing;
        auto message {std::make_shared<bhttp::response<bhttp::string_body>> ()};
        message->version (11);
        message->result (static_cast<unsigned> (response.status));
        for (const auto& [name, value] : response.headers)
            message->insert (name, value);
        bool keep {m_keep_alive && !m_server.stopping};
        message->keep_alive (keep);
        if (response.content_length)
            message->content_length (*response.content_length);
        else if (response.status != 204 && response.status != 304)
        {
            message->body () = std::move (response.body);
            message->prepare_payload ();
        }
        log (response.status);
        m_stream.expires_after (m_server.limits.write);
        bhttp::async_write (
            m_stream, *message,
            [self = this->shared_from_this (), message, keep] (
                beast::error_code failure, size_t)
            {
                if (self->m_state == State::Closed)
                    return;
                if (!failure && self->m_linger)
                    return self->linger ();
                if (failure || !keep || self->m_server.stopping)
                    return self->close ();
                self->read ();
            });
    }

    /* The stream of events: the header, what the client missed, and
     * then whatever the journal gets, until either side closes. */
    void stream (const Request& request)
    {
        if (m_server.streams >= m_server.limits.streams || m_server.stopping)
        {
            auto response {problem (503, "server.busy",
                                    "Too many are listening for events.", "",
                                    m_request_id)};
            finish_response (response, m_request_id);
            return respond (std::move (response));
        }
        m_state = State::Streaming;
        ++m_server.streams;
        log (200);
        m_out = "HTTP/1.1 200 OK\r\n"
                "Content-Type: text/event-stream\r\n"
                "Cache-Control: no-store\r\n"
                "X-Content-Type-Options: nosniff\r\n"
                "X-Accel-Buffering: no\r\n"
                "X-Request-Id: " + m_request_id + "\r\n"
                "Connection: close\r\n\r\n";
        auto& journal {m_server.app->journal ()};
        auto last {request.header ("last-event-id")};
        if (last && !last->empty ())
        {
            m_position = *last;
            push (); /* What was missed, or "reset". */
        }
        else
        {
            /* A new listener: from now. The id alone is where a client
             * that loses the connection asks to go on from. */
            m_position = journal.id_of (journal.latest ());
            m_out += "id: " + m_position + "\n\n";
            flush ();
        }
        /* Nothing more is expected from the client; what comes is its
         * closing of the connection. */
        m_stream.expires_never ();
        m_stream.async_read_some (
            m_buffer.prepare (64),
            [self = this->shared_from_this ()] (beast::error_code, size_t)
            { self->close (); });
    }

    void flush ()
    {
        if (m_state != State::Streaming || m_writing || m_out.empty ())
            return;
        /* A listener that does not read is not waited for. */
        if (m_out.size () > 1024 * 1024)
            return close ();
        m_writing = true;
        m_sending = std::move (m_out);
        m_out.clear ();
        m_stream.expires_after (m_server.limits.write);
        asio::async_write (
            m_stream, asio::buffer (m_sending),
            [self = this->shared_from_this ()] (beast::error_code failure, size_t)
            {
                self->m_writing = false;
                if (self->m_state != State::Streaming)
                    return;
                if (failure)
                    return self->close ();
                self->flush ();
            });
    }

    /* One line per request: never a body, a token or a query. */
    void log (int status)
    {
        if (!m_server.limits.log)
            return;
        json::object entry {{"event", "request"},
                            {"method", m_method},
                            {"path", m_path},
                            {"status", status},
                            {"request_id", m_request_id},
                            {"us", microseconds (Clock::now () - m_started)}};
        if (!m_user.empty ())
            entry["user"] = m_user;
        if (m_engine >= 0)
        {
            entry["queue_us"] = static_cast<int64_t> (m_queue * 1000);
            entry["engine_us"] = static_cast<int64_t> (m_engine * 1000);
        }
        m_queue = m_engine = -1;
        log_event (std::move (entry));
    }

    Server::Impl& m_server;
    beast::basic_stream<Protocol> m_stream;
    bool m_local;
    beast::flat_buffer m_buffer;
    std::optional<bhttp::request_parser<bhttp::string_body>> m_parser;
    State m_state = State::Reading;
    bool m_keep_alive = false;
    bool m_linger = false;
    size_t m_discarded = 0;

    /* For the log. */
    Clock::time_point m_started {Clock::now ()};
    std::string m_method;
    std::string m_path;
    std::string m_request_id;
    std::string m_user;
    double m_queue = -1;
    double m_engine = -1;

    /* The stream of events. */
    std::string m_position;
    std::string m_out;
    std::string m_sending;
    bool m_writing = false;
};

/* Whether the other end of a Unix socket is run by this user. */
bool
same_user (local::socket& socket)
{
    struct ucred peer {};
    socklen_t size = sizeof peer;
    return getsockopt (socket.native_handle (), SOL_SOCKET, SO_PEERCRED, &peer,
                       &size) == 0 &&
        peer.uid == geteuid ();
}

bool
same_user (tcp::socket&)
{
    return true;
}

} // namespace

template <typename Socket>
void
Server::Impl::admit (Socket socket)
{
    beast::error_code ignored;
    if (stopping || connections.size () >= limits.connections ||
        !same_user (socket))
    {
        socket.close (ignored);
        return;
    }
    auto connection {std::make_shared<Connection<typename Socket::protocol_type>> (
        *this, std::move (socket), unix_socket)};
    connections.insert (connection);
    connection->start ();
}

void
Server::Impl::accept ()
{
    auto again {[this] (beast::error_code failure)
                {
                    if (stopping || failure == asio::error::operation_aborted)
                        return;
                    if (!failure)
                        return accept ();
                    /* Out of file descriptors, most likely: wait for
                     * some to come back. */
                    retry.expires_after (std::chrono::milliseconds {100});
                    retry.async_wait ([this] (beast::error_code waited)
                                      {
                                          if (!waited)
                                              accept ();
                                      });
                }};
    if (unix_socket)
        unix_acceptor.async_accept (
            [this, again] (beast::error_code failure, local::socket socket)
            {
                if (!failure)
                    admit (std::move (socket));
                again (failure);
            });
    else
        tcp_acceptor.async_accept (
            [this, again] (beast::error_code failure, tcp::socket socket)
            {
                if (!failure)
                    admit (std::move (socket));
                again (failure);
            });
}

void
Server::Impl::beat ()
{
    heartbeat.expires_after (limits.heartbeat);
    heartbeat.async_wait ([this] (beast::error_code failure)
                          {
                              if (failure || stopping)
                                  return;
                              auto all = connections;
                              for (const auto& connection : all)
                                  connection->beat ();
                              beat ();
                          });
}

void
Server::Impl::closed (const std::shared_ptr<ConnectionBase>& connection)
{
    connections.erase (connection);
    if (stopping && connections.empty ())
    {
        drain.cancel ();
        /* Nothing more can be asked of the engine: let it finish. */
        engine_work.reset ();
    }
}

/* On the network thread. */
void
Server::Impl::begin_stop ()
{
    if (stopping)
        return;
    stopping = true;
    if (limits.log)
        log_event ({{"event", "stopping"}});
    beast::error_code ignored;
    tcp_acceptor.close (ignored);
    unix_acceptor.close (ignored);
    signals.cancel (ignored);
    heartbeat.cancel ();
    retry.cancel ();
    auto all = connections;
    for (const auto& connection : all)
        connection->stop ();
    if (connections.empty ())
    {
        engine_work.reset ();
        return;
    }
    /* What is under way gets some time to finish. */
    drain.expires_after (limits.drain);
    drain.async_wait ([this] (beast::error_code failure)
                      {
                          if (failure)
                              return;
                          auto rest = connections;
                          for (const auto& connection : rest)
                              connection->close ();
                      });
}

Server::Server (Limits limits) : m_impl {std::make_unique<Impl> (limits)} {}

Server::~Server ()
{
    m_impl->net.stop ();
    if (m_impl->thread.joinable ())
        m_impl->thread.join ();
    if (m_impl->unix_socket && !m_impl->unix_path.empty ())
        ::unlink (m_impl->unix_path.c_str ());
}

std::expected<std::string, std::string>
Server::listen (const Listen& where)
{
    beast::error_code failure;
    auto& impl {*m_impl};
    if (where.unix_socket)
    {
        impl.unix_socket = true;
        /* A socket file that nobody listens on is what a book host that
         * was killed left behind; one that answers is another book host. */
        struct stat status {};
        if (::lstat (where.path.c_str (), &status) == 0)
        {
            if (!S_ISSOCK (status.st_mode))
                return std::unexpected (where.path + " is not a socket.");
            local::socket probe {impl.net};
            probe.connect (local::endpoint {where.path}, failure);
            if (!failure)
                return std::unexpected ("Something already listens on " +
                                        where.path + ".");
            ::unlink (where.path.c_str ());
            failure = {};
        }
        impl.unix_acceptor.open (local (), failure);
        if (failure)
            return std::unexpected (failure.message ());
        /* Made for this user alone, from the first moment. */
        auto mask {::umask (0177)};
        impl.unix_acceptor.bind (local::endpoint {where.path}, failure);
        ::umask (mask);
        if (failure)
            return std::unexpected (where.path + ": " + failure.message ());
        impl.unix_path = where.path;
        impl.unix_acceptor.listen (asio::socket_base::max_listen_connections,
                                   failure);
        if (failure)
            return std::unexpected (failure.message ());
        return where.path;
    }

    tcp::endpoint endpoint {asio::ip::address_v4::loopback (), where.port};
    impl.tcp_acceptor.open (endpoint.protocol (), failure);
    if (failure)
        return std::unexpected (failure.message ());
    impl.tcp_acceptor.set_option (asio::socket_base::reuse_address (true), failure);
    impl.tcp_acceptor.bind (endpoint, failure);
    if (failure)
        return std::unexpected ("127.0.0.1:" + std::to_string (where.port) + ": " +
                                failure.message ());
    impl.tcp_acceptor.listen (asio::socket_base::max_listen_connections, failure);
    if (failure)
        return std::unexpected (failure.message ());
    return "127.0.0.1:" +
        std::to_string (impl.tcp_acceptor.local_endpoint ().port ());
}

void
Server::start (App& app, bool handle_signals)
{
    auto& impl {*m_impl};
    impl.app = &app;
    impl.engine_work.emplace (impl.engine.get_executor ());
    /* A client that has gone away is an error on a write, not a signal. */
    std::signal (SIGPIPE, SIG_IGN);
    if (handle_signals)
    {
        impl.signals.add (SIGINT);
        impl.signals.add (SIGTERM);
        impl.signals.async_wait ([&impl] (beast::error_code failure, int)
                                 {
                                     if (!failure)
                                         impl.begin_stop ();
                                 });
    }
    /* What a command changed is told to those who listen: the journal
     * calls on the engine thread, the connections live on this one. */
    app.journal ().on_append (
        [&impl]
        {
            asio::post (impl.net, [&impl]
                        {
                            auto all = impl.connections;
                            for (const auto& connection : all)
                                connection->push ();
                        });
        });
    impl.accept ();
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
