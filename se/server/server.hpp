// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file server.hpp
 *  @brief The book host's threads: connections on a network thread, the
 *  company's work on the thread that calls run(). The transport itself
 *  is the one in se/common, shared with the gateway.
 *  Design: docs/design/08-book-host-and-api.md, section 4.
 */

#ifndef GCSE_SERVER_HPP
#define GCSE_SERVER_HPP

#include "gcse-http.hpp"

#include <log.hpp>
#include <transport.hpp>

#include <chrono>
#include <expected>
#include <memory>
#include <string>

namespace gcse::http
{

/** What the transport takes, and what the book host adds to it. */
struct Limits : TransportLimits
{
    int queue = 256;            ///< Requests waiting for the engine.
    std::chrono::milliseconds heartbeat {25000}; ///< On a stream of events.
    int pdf_jobs = 1;           ///< PDFs that are made at the same time.
    int pdf_waiting = 4;        ///< Requests for a PDF that wait for their turn.
};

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
