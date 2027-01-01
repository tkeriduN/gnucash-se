// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file supervisor.hpp
 *  @brief The book hosts: one process for each company, started with
 *  the gateway and kept running. A host that ends is started again; one
 *  that cannot be is said to have failed, and why.
 *
 *  On demand, a company rests until somebody asks for it: its book host
 *  is started then, and stopped again when nobody has used it for a
 *  while.
 *
 *  Everything here happens on the network thread. Design:
 *  docs/design/11-gateway.md, section 6, and
 *  docs/design/23-local-mode-and-packages.md, section 2.
 */

#ifndef GCSE_GATEWAY_SUPERVISOR_HPP
#define GCSE_GATEWAY_SUPERVISOR_HPP

#include "process.hpp"

#include <boost/asio/io_context.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace gcse::gateway
{

/** What the supervisor needs to know of a company to run its book host. */
struct HostSpec
{
    std::string id;        ///< The company's id, as the book host will say it.
    std::string slug;      ///< Its name on disk: directory, socket.
    std::string language;  ///< The book host runs in the company's language.
    std::string timezone;
    /** Where the books are, with the password if there is one. Given to
     *  the book host in its environment and to nothing else. */
    std::string storage_uri;
    /** Whether the book host of this company was stopped in good order
     *  the last time it ran. If not, the lock that the engine keeps in
     *  the storage may still be there, and is ours to break. */
    bool clean_stop = true;
};

enum class HostState
{
    Waiting,  ///< Its turn to be started has not come.
    Starting, ///< The process runs and is reading the books.
    Ready,
    Backoff,  ///< It ended; it is started again in a while.
    Stopping,
    Stopped,
    Failed,   ///< It could not be run; someone has to look at why.
    Locked,   ///< Something else has the company's books open.
    Resting,  ///< No process: it is started when somebody asks for the company.
};

const char* host_state_name (HostState state);

struct HostStatus
{
    HostState state = HostState::Waiting;
    std::string socket;    ///< Where the book host listens.
    std::string reason;    ///< For Failed and Locked: a code, e.g. "storage.locked".
    int64_t load_ms = 0;   ///< How long the last start took, once ready.
    int restarts = 0;      ///< Times it has been started again since the gateway started.
};

struct SupervisorSettings
{
    std::string server_binary = "gcse-server";
    std::string companies_dir; ///< DATA/companies: a directory for each slug.
    std::string run_dir;       ///< DATA/run: the sockets.
    size_t max_document = 25 * 1024 * 1024; ///< Told to the book hosts.
    std::string typst;         ///< Told to the book hosts, if it is said.
    int pdf_jobs = 1;          ///< PDFs that a book host makes at the same time.
    int pdf_lines = 10000;     ///< The most lines of a report as a PDF.
    size_t loading_at_once = 2;
    std::chrono::milliseconds start_timeout {120000};
    std::chrono::milliseconds stop_timeout {20000};
    std::chrono::milliseconds first_backoff {1000};
    std::chrono::milliseconds longest_backoff {60000};
    /** A host that has been ready this long has its failures forgotten. */
    std::chrono::milliseconds steady {300000};
    int most_failures = 5;     ///< In a row, without getting ready.
    /** "Start me again" more often than this in ten minutes is a failure. */
    int most_reloads = 5;
    /** A company rests until it is asked for, and again when nothing has
     *  used it for @a idle_stop. */
    bool on_demand = false;
    std::chrono::milliseconds idle_stop {600000};
    /** On demand: the most book hosts that run at once; 0 is as many as
     *  are asked for. */
    size_t most_running = 0;
    bool log = true;
};

/** What the supervisor tells whoever keeps the register of companies.
 *  Called on the network thread. */
struct SupervisorEvents
{
    /** The book host of the company is about to be started, and from then on
     *  has not been stopped in good order. That is remembered before it is
     *  started, however the gateway itself may end: @a then is called on the
     *  network thread when it is. */
    std::function<void (const std::string& id, std::function<void ()> then)> starting;
    /** It was stopped in good order, or was not started after all: what to
     *  remember until the next start. */
    std::function<void (const std::string& id)> clean_stop;
    /** The company got ready, in so many milliseconds. */
    std::function<void (const std::string& id, int64_t milliseconds)> loaded;
    /** The state of a company's book host changed. */
    std::function<void (const std::string& id, const HostStatus& status)> changed;
};

class Supervisor
{
public:
    Supervisor (boost::asio::io_context& net, SupervisorSettings settings,
                SupervisorEvents events = {});
    ~Supervisor ();
    Supervisor (const Supervisor&) = delete;
    Supervisor& operator= (const Supervisor&) = delete;

    /** Run a book host for this company from now on. On demand it rests
     *  until it is asked for, unless it is said to be wanted @a now. */
    void add (HostSpec company, bool now = false);

    /** What became of asking for a company. */
    enum class Woken
    {
        Unknown, ///< No such company here.
        Started, ///< It rested; its book host is on its way.
        Already, ///< It did not rest.
        Full,    ///< As many as may run are running, and all of them are in use.
    };

    /** Somebody asks for the company: if it rests, its book host is
     *  started. At the limit of how many may run, the one that has gone
     *  unused the longest gives way; one that is in use never does. */
    Woken wake (const std::string& id);

    /** Whether asking for the company would get its book host started:
     *  it rests, or is on its way to. */
    bool wake_would_start (const std::string& id) const;

    /** Somebody used the company's book host just now. */
    void used (const std::string& id);

    /** How the supervisor learns whether a company's book host is being
     *  used right now: a request that it has not answered, a stream that
     *  is open. Asked on the network thread; without it, nothing is. */
    void in_use_by (std::function<bool (const std::string& id)> asked);

    /** How the company's book host is doing; nothing for a company that
     *  was never added. */
    std::optional<HostStatus> status (const std::string& id) const;
    std::vector<std::string> companies () const;

    /** Try again with a company that failed or was locked. */
    void retry (const std::string& id);

    /** Stop the company's book host and run none for it from now on. The
     *  company's lock is released, and @a done is called with what it was
     *  run with, so that it can be added again; with nothing for a company
     *  that was not here. */
    void remove (const std::string& id,
                 std::function<void (std::optional<HostSpec>)> done);

    /** Stop every book host, in good order where that can be had within
     *  the time to stop. @a done is called when none is left. */
    void stop (std::function<void ()> done);

    /** Where the book host of a company with this slug listens. */
    std::string socket_path (const std::string& slug) const;

    struct Impl; ///< Known to supervisor.cpp alone.

private:
    std::shared_ptr<Impl> m_impl;
};

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_SUPERVISOR_HPP */
