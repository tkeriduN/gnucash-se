// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file transport.cpp
 *  @brief HTTP/1.1 with Boost.Beast over TCP on the loopback and over a
 *  Unix socket. A request is read, handed over and answered; nothing
 *  about what it means is decided here.
 */

#include "transport.hpp"

#include "log.hpp"

#include <boost/asio/dispatch.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/local/stream_protocol.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/write.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/json.hpp>

#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <set>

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
parse_listen (const std::string& text, bool network)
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
    for (const std::string host : {"127.0.0.1:", "localhost:", "0.0.0.0:"})
        if (text.rfind (host, 0) == 0)
        {
            where.every_address = host == "0.0.0.0:";
            if (where.every_address && !network)
                return std::nullopt;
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

int64_t
microseconds (Clock::duration duration)
{
    return std::chrono::duration_cast<std::chrono::microseconds> (duration)
        .count ();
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
    virtual void shut () = 0;
};

} // namespace

struct Listener::Impl
{
    Impl (asio::io_context& context, TransportLimits l)
        : net {context}, limits {l}
    {
    }

    asio::io_context& net;
    TransportLimits limits;
    Handler handler;
    std::function<bool (const Request&)> leaves_body;

    tcp::acceptor tcp_acceptor {net};
    local::acceptor unix_acceptor {net};
    bool unix_socket = false;
    std::string unix_path;
    asio::steady_timer drain {net};
    asio::steady_timer retry {net};

    /* Touched on the network thread only. */
    std::set<std::shared_ptr<ConnectionBase>> connections;
    size_t streams = 0;
    size_t held = 0; /* Bytes of large bodies, from when they are read
                      * until their requests have been answered. */
    bool stopping = false;
    std::function<void ()> on_drained;

    void accept ();
    template <typename Socket> void admit (Socket socket);
    void closed (const std::shared_ptr<ConnectionBase>& connection);
    void drained ();
};

namespace
{

/* The address at the other end of a connection, as it is written; empty
 * over a Unix socket, and if it cannot be asked for any more. */
std::string
peer_of (const tcp::socket& socket)
{
    beast::error_code failure;
    auto other {socket.remote_endpoint (failure)};
    return failure ? std::string {} : other.address ().to_string ();
}

std::string
peer_of (const local::socket&)
{
    return {};
}

/* The user whose program holds the other end of a connection between two
 * addresses of this machine: the owner of that socket in the kernel's
 * table of TCP sockets, which every process may read. -1 when it is not
 * said there: another machine, IPv6, a system without the table. A socket
 * is its maker's, so a program of another user cannot appear as this one's.
 *
 * The table writes an address as its four bytes read as a number of this
 * machine, and a port as the number it is. */
long
user_of (const tcp::socket& socket)
{
    beast::error_code failure;
    auto here {socket.local_endpoint (failure)};
    if (failure)
        return -1;
    auto there {socket.remote_endpoint (failure)};
    if (failure || !here.address ().is_v4 () || !there.address ().is_v4 ())
        return -1;
    auto written = [] (const tcp::endpoint& end)
    {
        auto bytes {end.address ().to_v4 ().to_bytes ()};
        std::uint32_t raw {0};
        std::memcpy (&raw, bytes.data (), sizeof raw);
        char text[16];
        std::snprintf (text, sizeof text, "%08X:%04X", static_cast<unsigned> (raw),
                       static_cast<unsigned> (end.port ()));
        return std::string {text};
    };
    auto theirs {written (there)};
    auto ours {written (here)};
    std::ifstream table {"/proc/net/tcp"};
    std::string line;
    std::getline (table, line); /* The headings. */
    while (std::getline (table, line))
    {
        std::istringstream fields {line};
        std::string number, local_end, remote_end, state, queues, timer, again;
        long user {-1};
        if (fields >> number >> local_end >> remote_end >> state >> queues >> timer >>
                again >> user &&
            local_end == theirs && remote_end == ours)
            return user;
    }
    return -1;
}

long
user_of (const local::socket&)
{
    return -1;
}

/* One connection, and the exchange that is under way on it: there is
 * never more than one. @a Protocol is tcp or local. */
template <typename Protocol>
class Connection : public ConnectionBase,
                   public Exchange,
                   public std::enable_shared_from_this<Connection<Protocol>>
{
public:
    using Socket = typename Protocol::socket;

    Connection (Listener::Impl& listener, Socket socket, bool is_local)
        : m_listener {listener}, m_stream {std::move (socket)}, m_local {is_local}
    {
        m_peer = peer_of (m_stream.socket ());
        if (listener.limits.peer_user)
            m_peer_user = user_of (m_stream.socket ());
    }

    void start () { read (); }

    void stop () override
    {
        if (m_state == State::Reading || m_state == State::Receiving ||
            m_state == State::Streaming || m_state == State::Lingering)
            shut ();
        /* Otherwise the answer under way is the last one. */
    }

    void shut () override
    {
        if (m_state == State::Closed)
            return;
        bool streaming {m_state == State::Streaming};
        m_state = State::Closed;
        beast::error_code ignored;
        m_stream.socket ().shutdown (Socket::shutdown_both, ignored);
        m_stream.close ();
        if (streaming)
            --m_listener.streams;
        let_go ();
        auto closed {std::move (m_on_closed)};
        m_on_closed = nullptr;
        /* Keeps this object alive until the end of the function. */
        auto self {this->shared_from_this ()};
        m_listener.closed (self);
        if (closed)
            closed ();
    }

    /* --- Exchange ------------------------------------------------------ */

    const Request& request () const override { return m_request; }

    bool body_pending () const override { return m_body_pending; }

    std::string take_body () override { return std::move (m_request.body); }

    BodyRead read_body (std::function<void ()> then) override
    {
        auto length {m_parser->content_length ()};
        if (!length)
            return BodyRead::NoLength;
        const auto& limits {m_listener.limits};
        if (*length > limits.large_body)
            return BodyRead::TooLarge;
        if (m_listener.stopping || m_listener.held + *length > limits.large_bodies)
            return BodyRead::Busy;
        m_held = static_cast<size_t> (*length);
        m_listener.held += m_held;
        m_body_pending = false;
        m_state = State::Receiving;
        m_deadline = Clock::now () + limits.large;
        m_then = std::move (then);
        /* A client that asked before sending is told to go on. */
        if (m_parser->get ().count (bhttp::field::expect))
        {
            static const std::string go_on {"HTTP/1.1 100 Continue\r\n\r\n"};
            m_stream.expires_after (limits.stall);
            asio::async_write (
                m_stream, asio::buffer (go_on),
                [self = this->shared_from_this ()] (beast::error_code failure, size_t)
                {
                    if (failure)
                        return self->shut ();
                    self->receive ();
                });
        }
        else
            receive ();
        return BodyRead::Reading;
    }

    void respond (Response response, Note note) override
    {
        asio::dispatch (
            m_listener.net,
            [self = this->shared_from_this (), response = std::move (response),
             note = std::move (note)] () mutable
            {
                if (self->m_state != State::Working)
                    return; /* Closed meanwhile, or answered already. */
                self->m_note = std::move (note);
                self->write (std::move (response));
            });
    }

    bool stream (std::string head, Note note,
                 std::function<void ()> on_closed) override
    {
        if (m_state != State::Working ||
            m_listener.streams >= m_listener.limits.streams ||
            m_listener.stopping)
            return false;
        m_state = State::Streaming;
        ++m_listener.streams;
        m_note = std::move (note);
        m_on_closed = std::move (on_closed);
        log (200);
        m_out = std::move (head);
        flush ();
        /* Nothing more is expected from the client; what comes is its
         * closing of the connection. */
        m_stream.expires_never ();
        m_stream.async_read_some (
            m_buffer.prepare (64),
            [self = this->shared_from_this ()] (beast::error_code, size_t)
            { self->shut (); });
        return true;
    }

    void send (std::string bytes) override
    {
        if (m_state != State::Streaming)
            return;
        m_out += bytes;
        flush ();
    }

    void close () override { shut (); }

private:
    enum class State
    {
        Reading,   /* A request, or waiting for one. */
        Receiving, /* The body that the handler asked for. */
        Working,
        Writing,
        Lingering,
        Streaming,
        Closed
    };

    void read ()
    {
        m_state = State::Reading;
        m_parser.emplace ();
        m_parser->header_limit (static_cast<std::uint32_t> (m_listener.limits.header));
        /* The limit of the body is held against its length when the
         * headers have been read: which one it is depends on them. */
        m_parser->body_limit (boost::none);
        m_body_pending = false;
        m_stream.expires_after (m_listener.limits.read);
        bhttp::async_read_header (
            m_stream, m_buffer, *m_parser,
            [self = this->shared_from_this ()] (beast::error_code failure, size_t)
            { self->on_header (failure); });
    }

    void on_header (beast::error_code failure)
    {
        if (m_state == State::Closed)
            return;
        m_started = Clock::now ();
        m_note = {};
        m_request = {};
        if (failure)
            return on_read (failure);
        if (!understand ())
            return;
        if (!m_parser->is_done () && m_listener.leaves_body &&
            m_listener.leaves_body (m_request))
        {
            m_body_pending = true;
            return hand_over ();
        }
        auto length {m_parser->content_length ()};
        if (length && *length > m_listener.limits.body)
            return on_read (bhttp::error::body_limit);
        m_parser->body_limit (m_listener.limits.body);
        if (m_parser->is_done ())
            return on_read ({});
        /* Within the time that the whole request has. */
        bhttp::async_read (
            m_stream, m_buffer, *m_parser,
            [self = this->shared_from_this ()] (beast::error_code failed, size_t)
            { self->on_read (failed); });
    }

    void on_read (beast::error_code failure)
    {
        if (m_state == State::Closed)
            return;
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
            return shut ();
        }
        if (!whole ())
            return;
        hand_over ();
    }

    /* The body has been read with the request. */
    bool whole ()
    {
        /* One request at a time: more bytes after the request are not
         * a request that was asked for. */
        if (m_buffer.size () > 0)
        {
            refuse (400, "request.invalid",
                    "One request at a time is taken on a connection.");
            return false;
        }
        m_request.body = std::move (m_parser->get ().body ());
        return true;
    }

    /* From here it is for the handler to answer; however long it takes
     * is its business. */
    void hand_over ()
    {
        m_state = State::Working;
        m_stream.expires_never ();
        m_listener.handler (this->shared_from_this ());
    }

    /* A large body, piece by piece: each one resets the time. */
    void receive ()
    {
        if (m_state != State::Receiving)
            return;
        if (m_parser->is_done ())
        {
            m_state = State::Working;
            m_stream.expires_never ();
            if (!whole ())
                return;
            auto then {std::move (m_then)};
            m_then = nullptr;
            return then ();
        }
        if (Clock::now () > m_deadline)
            return shut ();
        m_stream.expires_after (m_listener.limits.stall);
        bhttp::async_read_some (
            m_stream, m_buffer, *m_parser,
            [self = this->shared_from_this ()] (beast::error_code failure, size_t)
            {
                if (failure)
                    return self->shut ();
                self->receive ();
            });
    }

    void let_go ()
    {
        m_listener.held -= m_held;
        m_held = 0;
        m_then = nullptr;
    }

    /* The headers, as the handler gets them. False if they are refused,
     * and then that has been answered. */
    bool understand ()
    {
        auto not_taken {[this] (const char* why)
                        {
                            refuse (400, "request.invalid", why);
                            return false;
                        }};
        const auto& message {m_parser->get ()};
        m_keep_alive = message.keep_alive ();
        m_request.method = std::string {message.method_string ()};
        /* A body with two lengths is a body that a go-between and this
         * server may cut in two places. */
        if (message.count (bhttp::field::content_length) &&
            message.count (bhttp::field::transfer_encoding))
            return not_taken ("Content-Length and Transfer-Encoding together are "
                              "not taken.");

        m_request.local_socket = m_local;
        m_request.peer = m_peer;
        m_request.peer_user = m_peer_user;
        m_request.target = std::string {message.target ()};
        const auto& target {m_request.target};
        if (target.empty () || target.front () != '/')
            return not_taken ("The address of the request is not a path.");
        auto mark {target.find ('?')};
        m_request.path = target.substr (0, mark);
        if (mark != std::string::npos)
        {
            auto query {parse_query (target.substr (mark + 1))};
            if (!query)
                return not_taken ("The query of the address cannot be read.");
            m_request.query = std::move (*query);
        }
        for (const auto& field : message)
        {
            std::string name {field.name_string ()};
            for (auto& letter : name)
                if (letter >= 'A' && letter <= 'Z')
                    letter = static_cast<char> (letter - 'A' + 'a');
            std::string value {field.value ()};
            auto [place, added] {m_request.headers.emplace (name, value)};
            if (added)
                continue;
            if (only_once (name))
                return not_taken ("A header that may be given once is given twice.");
            place->second += ", " + value;
        }
        return true;
    }

    /* An answer that the transport makes itself; the connection is
     * closed after it, since what follows on it cannot be trusted. */
    void refuse (int status, const char* code, const char* detail)
    {
        m_note.request_id = "-";
        auto response {problem (status, code, detail, "", "")};
        finish_response (response, "");
        m_keep_alive = false;
        m_linger = true;
        write (std::move (response));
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
                    return self->shut ();
                self->discard ();
            });
    }

    void write (Response response)
    {
        if (m_state == State::Closed)
            return;
        /* The client may be sending a body that nobody asked for. */
        if (m_body_pending)
        {
            m_keep_alive = false;
            m_linger = true;
        }
        m_state = State::Writing;
        auto message {std::make_shared<bhttp::response<bhttp::string_body>> ()};
        message->version (11);
        message->result (static_cast<unsigned> (response.status));
        for (const auto& [name, value] : response.headers)
            message->insert (name, value);
        bool keep {m_keep_alive && !m_listener.stopping};
        message->keep_alive (keep);
        if (response.content_length)
            message->content_length (*response.content_length);
        else if (response.status != 204 && response.status != 304)
        {
            message->body () = std::move (response.body);
            message->prepare_payload ();
        }
        log (response.status);
        if (message->body ().size () > 1024 * 1024)
        {
            m_deadline = Clock::now () + m_listener.limits.large;
            return write_some (
                message,
                std::make_shared<bhttp::response_serializer<bhttp::string_body>> (
                    *message),
                keep);
        }
        m_stream.expires_after (m_listener.limits.write);
        bhttp::async_write (
            m_stream, *message,
            [self = this->shared_from_this (), message, keep] (
                beast::error_code failure, size_t)
            { self->written (failure, keep); });
    }

    /* A large answer, piece by piece: each one resets the time. */
    void write_some (
        std::shared_ptr<bhttp::response<bhttp::string_body>> message,
        std::shared_ptr<bhttp::response_serializer<bhttp::string_body>> serializer,
        bool keep)
    {
        m_stream.expires_after (m_listener.limits.stall);
        bhttp::async_write_some (
            m_stream, *serializer,
            [self = this->shared_from_this (), message, serializer, keep] (
                beast::error_code failure, size_t)
            {
                if (failure || serializer->is_done () ||
                    self->m_state == State::Closed)
                    return self->written (failure, keep);
                if (Clock::now () > self->m_deadline)
                    return self->shut ();
                self->write_some (message, serializer, keep);
            });
    }

    void written (beast::error_code failure, bool keep)
    {
        if (m_state == State::Closed)
            return;
        let_go ();
        if (!failure && m_linger)
            return linger ();
        if (failure || !keep || m_listener.stopping)
            return shut ();
        read ();
    }

    void flush ()
    {
        if (m_state != State::Streaming || m_writing || m_out.empty ())
            return;
        /* A listener that does not read is not waited for. */
        if (m_out.size () > 1024 * 1024)
            return shut ();
        m_writing = true;
        m_sending = std::move (m_out);
        m_out.clear ();
        m_stream.expires_after (m_listener.limits.write);
        asio::async_write (
            m_stream, asio::buffer (m_sending),
            [self = this->shared_from_this ()] (beast::error_code failure, size_t)
            {
                self->m_writing = false;
                if (self->m_state != State::Streaming)
                    return;
                if (failure)
                    return self->shut ();
                /* Nothing is under way: the stream waits for however
                 * long it takes until there is more to send. */
                self->m_stream.expires_never ();
                self->flush ();
            });
    }

    /* One line per request: never a body, a token or a query. */
    void log (int status)
    {
        if (!m_listener.limits.log)
            return;
        json::object entry {{"event", "request"},
                            {"method", m_request.method},
                            {"path", m_request.path},
                            {"status", status},
                            {"request_id", m_note.request_id},
                            {"us", microseconds (Clock::now () - m_started)}};
        if (!m_note.user.empty ())
            entry["user"] = m_note.user;
        if (!m_note.client.empty ())
            entry["client"] = m_note.client;
        if (m_note.engine >= 0)
        {
            entry["queue_us"] = static_cast<int64_t> (m_note.queue * 1000);
            entry["engine_us"] = static_cast<int64_t> (m_note.engine * 1000);
        }
        if (m_note.pdf >= 0)
            entry["pdf_us"] = static_cast<int64_t> (m_note.pdf * 1000);
        log_event (std::move (entry));
    }

    Listener::Impl& m_listener;
    beast::basic_stream<Protocol> m_stream;
    bool m_local;
    std::string m_peer; ///< The address at the other end; empty over a Unix socket.
    long m_peer_user = -1; ///< Whose program it is, where that was asked for.
    beast::flat_buffer m_buffer;
    std::optional<bhttp::request_parser<bhttp::string_body>> m_parser;
    State m_state = State::Reading;
    bool m_keep_alive = false;
    bool m_linger = false;
    size_t m_discarded = 0;

    /* The exchange under way, and what the log says of it. */
    Request m_request;
    bool m_body_pending = false;
    size_t m_held = 0;
    std::function<void ()> m_then;
    Clock::time_point m_deadline {};
    Note m_note;
    Clock::time_point m_started {Clock::now ()};

    /* A stream. */
    std::string m_out;
    std::string m_sending;
    bool m_writing = false;
    std::function<void ()> m_on_closed;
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
Listener::Impl::admit (Socket socket)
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
Listener::Impl::accept ()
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
Listener::Impl::closed (const std::shared_ptr<ConnectionBase>& connection)
{
    connections.erase (connection);
    if (stopping && connections.empty ())
    {
        drain.cancel ();
        drained ();
    }
}

void
Listener::Impl::drained ()
{
    auto done {std::move (on_drained)};
    on_drained = nullptr;
    if (done)
        done ();
}

Listener::Listener (asio::io_context& net, TransportLimits limits)
    : m_impl {std::make_unique<Impl> (net, limits)}
{
}

Listener::~Listener ()
{
    if (m_impl->unix_socket && !m_impl->unix_path.empty ())
        ::unlink (m_impl->unix_path.c_str ());
}

std::expected<std::string, std::string>
Listener::listen (const Listen& where)
{
    beast::error_code failure;
    auto& impl {*m_impl};
    if (where.unix_socket)
    {
        impl.unix_socket = true;
        /* A socket file that nobody listens on is what a program that
         * was killed left behind; one that answers is another program. */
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

    /* Requests are addressed to the machine's own address either way: what
     * comes from elsewhere comes through something that says which server
     * it is for. */
    tcp::endpoint endpoint {where.every_address ? asio::ip::address_v4::any ()
                                                : asio::ip::address_v4::loopback (),
                            where.port};
    impl.tcp_acceptor.open (endpoint.protocol (), failure);
    if (failure)
        return std::unexpected (failure.message ());
    impl.tcp_acceptor.set_option (asio::socket_base::reuse_address (true), failure);
    impl.tcp_acceptor.bind (endpoint, failure);
    if (failure)
    {
        /* Closed again, so that another port can be tried. */
        beast::error_code ignored;
        impl.tcp_acceptor.close (ignored);
        return std::unexpected ("127.0.0.1:" + std::to_string (where.port) + ": " +
                                failure.message ());
    }
    impl.tcp_acceptor.listen (asio::socket_base::max_listen_connections, failure);
    if (failure)
        return std::unexpected (failure.message ());
    return "127.0.0.1:" +
        std::to_string (impl.tcp_acceptor.local_endpoint ().port ());
}

void
Listener::leave_body (std::function<bool (const Request&)> which)
{
#ifdef __GLIBC__
    /* Memory for a large body is to go back to the system when the body is
     * done with. By itself the library learns from the first one that such
     * blocks are common, and keeps them from then on. */
    ::mallopt (M_MMAP_THRESHOLD, 1024 * 1024);
#endif
    m_impl->leaves_body = std::move (which);
}

void
Listener::start (Handler handler)
{
    m_impl->handler = std::move (handler);
    /* A client that has gone away is an error on a write, not a signal. */
    std::signal (SIGPIPE, SIG_IGN);
    m_impl->accept ();
}

void
Listener::stop (std::function<void ()> on_drained)
{
    auto& impl {*m_impl};
    if (impl.stopping)
        return;
    impl.stopping = true;
    impl.on_drained = std::move (on_drained);
    beast::error_code ignored;
    impl.tcp_acceptor.close (ignored);
    impl.unix_acceptor.close (ignored);
    impl.retry.cancel ();
    auto all = impl.connections;
    for (const auto& connection : all)
        connection->stop ();
    if (impl.connections.empty ())
        return impl.drained ();
    /* What is under way gets some time to finish. */
    impl.drain.expires_after (impl.limits.drain);
    impl.drain.async_wait ([&impl] (beast::error_code failure)
                           {
                               if (failure)
                                   return;
                               auto rest = impl.connections;
                               for (const auto& connection : rest)
                                   connection->shut ();
                           });
}

bool
Listener::stopping () const
{
    return m_impl->stopping;
}

const TransportLimits&
Listener::limits () const
{
    return m_impl->limits;
}

} // namespace gcse::http
