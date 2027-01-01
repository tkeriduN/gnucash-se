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
    /** On every address of the machine and not only its own (IPv4): for a
     *  program in a container, whose network is what reaches it. */
    bool every_address = false;
};

/** "unix:PATH" or "127.0.0.1:PORT"; nothing for anything else, among
 *  them every address that is not the loopback. With @a network,
 *  "0.0.0.0:PORT" is taken too: every address of the machine. */
std::optional<Listen> parse_listen (const std::string& text, bool network = false);

struct TransportLimits
{
    size_t header = 16 * 1024;
    size_t body = 1024 * 1024;
    size_t connections = 512;
    size_t streams = 256;       ///< Connections taken over for a stream.
    std::chrono::milliseconds read {30000};   ///< For a whole request.
    std::chrono::milliseconds write {30000};
    std::chrono::milliseconds drain {10000};  ///< For what is under way at a stop.
    /** Bodies that are read when the handler asks for them (see
     *  Listener::leave_body()): the most that one may be, and that all
     *  of those held at one time may be together. */
    size_t large_body = 0;
    size_t large_bodies = 128 * 1024 * 1024;
    /** What is large takes as long as the line is slow. It may take
     *  this long to get any further, and this long in all; so also an
     *  answer of more than a megabyte. */
    std::chrono::milliseconds stall {30000};
    std::chrono::milliseconds large {30 * 60 * 1000};
    bool log = true;            ///< A line of JSON per request on standard error.
    /** Find out which user of this machine holds the other end of each
     *  connection (Request::peer_user). For a listener on the machine's own
     *  address that lets in nobody else: the table of the kernel is read
     *  once for every connection. */
    bool peer_user = false;
};

/** What the log line of a request says that only the handler knows. */
struct Note
{
    std::string request_id;
    std::string user;
    /** The address that the request first came from, where a go-between
     *  that is believed says so. */
    std::string client;
    /** Time waited for the engine and time in it, in milliseconds; less
     *  than zero where there was none. */
    double queue = -1;
    double engine = -1;
    /** Time it took to make a PDF, likewise. */
    double pdf = -1;
};

/** What came of asking for a body that was left unread. */
enum class BodyRead
{
    Reading,  ///< It is being read.
    NoLength, ///< The request does not say how long it is.
    TooLarge, ///< It is longer than is taken.
    Busy,     ///< Too much is being held already.
};

/** One request on a connection, from when it has been read until it is
 *  answered. */
class Exchange
{
public:
    virtual ~Exchange () = default;

    virtual const Request& request () const = 0;

    /** Whether the request has a body that has not been read: see
     *  Listener::leave_body(). A request that is answered without it
     *  having been read is the last one on its connection. */
    virtual bool body_pending () const = 0;

    /** Read the body that was left. @a then is called on the network
     *  thread when request() has it, and never if the client goes away
     *  or is too slow. With any other outcome than Reading nothing is
     *  read and the request is still to be answered. Network thread. */
    virtual BodyRead read_body (std::function<void ()> then) = 0;

    /** The body, taken out of the request and not copied. */
    virtual std::string take_body () = 0;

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

    /** Which requests are handed over as soon as their headers are read,
     *  with the body left for the handler to ask for. It is for bodies
     *  that are larger than others may be: who the caller is, and whether
     *  they may, is then known before the first byte is taken. Asked on
     *  the network thread, with a request without its body. Before
     *  start(). */
    void leave_body (std::function<bool (const Request&)> which);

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
