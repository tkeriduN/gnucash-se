// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file server.hpp
 *  @brief The book host's sockets and threads: connections on a network
 *  thread, the company's work on the thread that calls run().
 *  Design: docs/design/08-bokvard-och-api.md, section 4.
 */

#ifndef GCSE_SERVER_HPP
#define GCSE_SERVER_HPP

#include "gcse-http.hpp"

#include <boost/json.hpp>

#include <chrono>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>

namespace gcse::http
{

/** Where to listen: a Unix socket for the gateway, or TCP on the
 *  loopback for a book host on its own. */
struct Listen
{
    bool unix_socket = false;
    std::string path;     ///< The socket file.
    uint16_t port = 0;    ///< On 127.0.0.1; 0 lets the system choose.
};

/** "unix:PATH" or "127.0.0.1:PORT"; nothing for anything else, among
 *  them every address that is not the loopback. */
std::optional<Listen> parse_listen (const std::string& text);

struct Limits
{
    size_t header = 16 * 1024;
    size_t body = 1024 * 1024;
    size_t connections = 256;
    size_t streams = 64;        ///< Streams of events.
    int queue = 256;            ///< Requests waiting for the engine.
    std::chrono::milliseconds read {30000};   ///< For a whole request.
    std::chrono::milliseconds write {30000};
    std::chrono::milliseconds heartbeat {25000};
    std::chrono::milliseconds drain {10000};  ///< For what is under way at a stop.
    bool log = true;            ///< A line of JSON per request on standard error.
};

/** A line of the log: the entry and the time, as JSON on standard
 *  error. Any thread. Never a body, a token or where the books are. */
void log_event (boost::json::object entry);

class Server
{
public:
    explicit Server (Limits limits = {});
    ~Server ();
    Server (const Server&) = delete;
    Server& operator= (const Server&) = delete;

    /** Bind and listen. Gives the address that requests are to be
     *  addressed to ("127.0.0.1:PORT", or the path of the socket), or
     *  why it could not be done. Nothing is accepted yet. */
    std::expected<std::string, std::string> listen (const Listen& where);

    /** Start the network thread. From now on requests are answered: by
     *  @a app alone until run() is called, which is how a caller is told
     *  that the company is being loaded. With @a handle_signals SIGINT
     *  and SIGTERM stop the server. */
    void start (App& app, bool handle_signals = true);

    /** Do the company's work on this thread until the server is stopped.
     *  Gives the code that the process is to end with: 0, or 3 if the
     *  company has to be loaded again. */
    int run (gcse::Company& company);

    /** Stop: no new connections, what is under way is finished. Any
     *  thread; returns at once. */
    void stop ();

    struct Impl; ///< Known to server.cpp alone.

private:
    std::unique_ptr<Impl> m_impl;
};

} // namespace gcse::http

#endif /* GCSE_SERVER_HPP */
