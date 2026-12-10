// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file transport.hpp
 *  @brief HTTP/1.1 over TCP on the loopback and over a Unix socket: the
 *  one transport of GnuCash SE. A request is read whole and handed
 *  over; what handles it answers at once, later, or takes the
 *  connection over for a stream.
 *
 *  What is refused here is refused for the book host and the gateway
 *  alike: a body with two lengths, a second request sent before the
 *  first is answered, a header that may be given once given twice,
 *  more than the limits take. Design: docs/design/08-book-host-and-api.md,
 *  section 4, and docs/design/11-gateway.md, section 7.
 */

#ifndef GCSE_TRANSPORT_HPP
#define GCSE_TRANSPORT_HPP

#include "http-message.hpp"

#include <boost/asio/io_context.hpp>

#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace gcse::http
{

/** Where to listen: a Unix socket, or TCP on the loopback. */
struct Listen
{
    bool unix_socket = false;
    std::string path;     ///< The socket file.
    uint16_t port = 0;    ///< On 127.0.0.1; 0 lets the system choose.
};

/** "unix:PATH" or "127.0.0.1:PORT"; nothing for anything else, among
 *  them every address that is not the loopback. */
std::optional<Listen> parse_listen (const std::string& text);

struct TransportLimits
{
    size_t header = 16 * 1024;
    size_t body = 1024 * 1024;
    size_t connections = 256;
    size_t streams = 64;        ///< Connections taken over for a stream.
    std::chrono::milliseconds read {30000};   ///< For a whole request.
    std::chrono::milliseconds write {30000};
    std::chrono::milliseconds drain {10000};  ///< For what is under way at a stop.
    bool log = true;            ///< A line of JSON per request on standard error.
};

/** What the log line of a request says that only the handler knows. */
struct Note
{
    std::string request_id;
    std::string user;
    /** Time waited for the engine and time in it, in milliseconds; less
     *  than zero where there was none. */
    double queue = -1;
    double engine = -1;
};

/** One request on a connection, from when it has been read until it is
 *  answered. */
class Exchange
{
public:
    virtual ~Exchange () = default;

    virtual const Request& request () const = 0;

    /** Answer. Any thread; once, and not after stream(). */
    virtual void respond (Response response, Note note = {}) = 0;

    /** Take the connection over for a stream of bytes. @a head is the
     *  whole head of the answer as it goes on the wire, with the empty
     *  line that ends it. False if no more streams are taken, or the
     *  listener is stopping: the request is then still to be answered.
     *  @a on_closed is called once, on the network thread, when the
     *  connection is gone. Network thread. */
    virtual bool stream (std::string head, Note note,
                         std::function<void ()> on_closed) = 0;

    /** More of the stream. A listener that does not read is not waited
     *  for: with too much unsent the connection is closed. Network
     *  thread. */
    virtual void send (std::string bytes) = 0;

    /** Close the connection: the end of a stream. Network thread. */
    virtual void close () = 0;
};

class Listener
{
public:
    /** Called on the network thread for every request that was read. */
    using Handler = std::function<void (std::shared_ptr<Exchange>)>;

    /** @a net is the context of the network thread, which the owner
     *  runs; everything here happens on it. */
    Listener (boost::asio::io_context& net, TransportLimits limits);
    ~Listener ();
    Listener (const Listener&) = delete;
    Listener& operator= (const Listener&) = delete;

    /** Bind and listen. Gives the address that requests are to be
     *  addressed to ("127.0.0.1:PORT", or the path of the socket), or
     *  why it could not be done. Nothing is accepted yet. Over a Unix
     *  socket only the user that this process runs as is let in. */
    std::expected<std::string, std::string> listen (const Listen& where);

    /** Begin to accept connections. Before the network thread runs, or
     *  on it. */
    void start (Handler handler);

    /** No new connections; a connection with nothing under way is
     *  closed, the others when they are done or, at the latest, when
     *  the time to drain is out. @a on_drained is called once, when no
     *  connection is left. Network thread. */
    void stop (std::function<void ()> on_drained);

    bool stopping () const;
    const TransportLimits& limits () const;

    struct Impl; ///< Known to transport.cpp alone.

private:
    std::unique_ptr<Impl> m_impl;
};

} // namespace gcse::http

#endif /* GCSE_TRANSPORT_HPP */
