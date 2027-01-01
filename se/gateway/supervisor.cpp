// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file supervisor.cpp
 *  @brief Starting, watching, restarting and stopping the book hosts.
 */

#include "supervisor.hpp"

#include <log.hpp>

#include <boost/asio/posix/stream_descriptor.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/json.hpp>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <deque>
#include <map>

namespace asio = boost::asio;
namespace json = boost::json;
using Clock = std::chrono::steady_clock;
using error_code = boost::system::error_code;
using gcse::http::log_event;

namespace gcse::gateway
{

const char*
host_state_name (HostState state)
{
    switch (state)
    {
    case HostState::Waiting: return "waiting";
    case HostState::Starting: return "starting";
    case HostState::Ready: return "ready";
    case HostState::Backoff: return "backoff";
    case HostState::Stopping: return "stopping";
    case HostState::Stopped: return "stopped";
    case HostState::Failed: return "failed";
    case HostState::Locked: return "locked";
    case HostState::Resting: return "resting";
    }
    return "failed";
}

namespace
{

/* The codes that a book host ends with (se/server/main.cpp). */
enum HostExit
{
    host_ok = 0,
    host_failed = 1,
    host_usage = 2,
    host_reload = 3,
    host_locked = 4,
    host_storage = 5,
    host_listen = 6,
};

struct Host
{
    Host (asio::io_context& net, HostSpec company)
        : spec {std::move (company)}, out {net}, err {net}, ended {net},
          timer {net}, steady {net}, idle {net}
    {
    }

    HostSpec spec;
    HostStatus status;
    int lock = -1;     ///< The company's lock file, locked by this process.
    Child child;       ///< pid -1 when no process runs.
    asio::posix::stream_descriptor out, err, ended;
    std::string out_text, err_text;
    char out_buffer[4096];
    char err_buffer[4096];
    asio::steady_timer timer;  ///< Whatever this host is waiting for now.
    asio::steady_timer steady; ///< Ready long enough to forget its failures.
    asio::steady_timer idle;   ///< On demand: looks now and then whether it is used.
    Clock::time_point started;
    Clock::time_point last_used; ///< On demand: when somebody last used it.
    bool to_rest = false;      ///< It is being stopped to rest, not for good.
    bool wanted = false;       ///< Asked for while it was being stopped to rest.
    bool said_ready = false;   ///< In this run.
    bool break_lock = false;   ///< The next start breaks the engine's lock.
    bool noting = false;       ///< Started when it is remembered that it is.
    bool loading = false;      ///< Counted among those that load.
    int failures = 0;          ///< In a row; decides how long to wait.
    int never_ready = 0;       ///< In a row, without getting ready.
    std::deque<Clock::time_point> reloads;
    std::string fatal;         ///< Why this run is the last, if it is.
    int evictions = 0;         ///< Tries to get the lock from a host left behind.
    /** Told when the host has stopped, if the company is being removed. */
    std::vector<std::function<void (std::optional<HostSpec>)>> removed;
};

/* The process at the other end of a Unix socket, if it is this user's:
 * a book host that an earlier gateway left behind. */
pid_t
owner_of_socket (const std::string& path)
{
    auto descriptor {::socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0)};
    if (descriptor < 0)
        return -1;
    struct sockaddr_un address {};
    address.sun_family = AF_UNIX;
    if (path.size () >= sizeof address.sun_path)
    {
        ::close (descriptor);
        return -1;
    }
    std::memcpy (address.sun_path, path.data (), path.size ());
    pid_t pid = -1;
    if (::connect (descriptor, reinterpret_cast<struct sockaddr*> (&address),
                   sizeof address) == 0)
    {
        struct ucred peer {};
        socklen_t size = sizeof peer;
        if (::getsockopt (descriptor, SOL_SOCKET, SO_PEERCRED, &peer, &size) == 0 &&
            peer.uid == ::geteuid ())
            pid = peer.pid;
    }
    ::close (descriptor);
    return pid;
}

} // namespace

struct Supervisor::Impl : std::enable_shared_from_this<Supervisor::Impl>
{
    Impl (asio::io_context& context, SupervisorSettings s, SupervisorEvents e)
        : net {context}, settings {std::move (s)}, events {std::move (e)}
    {
    }

    asio::io_context& net;
    SupervisorSettings settings;
    SupervisorEvents events;
    std::map<std::string, std::shared_ptr<Host>> hosts;
    std::deque<std::string> waiting;
    size_t loading = 0;
    bool stopping = false;
    std::function<void ()> stopped;
    std::function<bool (const std::string&)> in_use;

    std::string socket_path (const std::string& slug) const
    {
        /* By the random end of the name: the path of a socket is short,
         * and the name of a directory may say what the company is called. */
        auto last {slug.size () > 12 ? slug.substr (slug.size () - 12) : slug};
        return settings.run_dir + "/" + last + ".sock";
    }

    void change (Host& host, HostState state, const std::string& reason = "")
    {
        host.status.state = state;
        host.status.reason = reason;
        if (settings.log)
        {
            json::object entry {{"event", "company"},
                                {"company", host.spec.id},
                                {"state", host_state_name (state)}};
            if (!reason.empty ())
                entry["reason"] = reason;
            if (state == HostState::Ready)
                entry["load_ms"] = host.status.load_ms;
            log_event (std::move (entry));
        }
        if (events.changed)
            events.changed (host.spec.id, host.status);
    }

    /* The host no longer counts among those that load: the next one that
     * waits gets its turn. */
    void loaded_or_gone (Host& host)
    {
        if (!host.loading)
            return;
        host.loading = false;
        --loading;
        pump ();
    }

    /* Whether the host has a process, or its turn to get one. */
    static bool takes_a_place (const Host& host)
    {
        switch (host.status.state)
        {
        case HostState::Starting:
        case HostState::Ready:
        case HostState::Backoff:
        case HostState::Stopping:
            return true;
        case HostState::Waiting:
            return host.loading;
        default:
            return false;
        }
    }

    size_t places_taken () const
    {
        return static_cast<size_t> (
            std::count_if (hosts.begin (), hosts.end (), [] (const auto& entry)
                           { return takes_a_place (*entry.second); }));
    }

    bool room () const
    {
        return !settings.on_demand || settings.most_running == 0 ||
            places_taken () < settings.most_running;
    }

    void pump ()
    {
        while (!stopping && loading < settings.loading_at_once && !waiting.empty () &&
               room ())
        {
            auto id {waiting.front ()};
            waiting.pop_front ();
            auto found {hosts.find (id)};
            if (found == hosts.end () ||
                found->second->status.state != HostState::Waiting ||
                found->second->loading)
                continue;
            found->second->loading = true;
            ++loading;
            begin (found->second);
        }
    }

    void enqueue (const std::shared_ptr<Host>& host)
    {
        change (*host, HostState::Waiting);
        waiting.push_back (host->spec.id);
        pump ();
    }

    void fail (const std::shared_ptr<Host>& host, HostState state,
               const std::string& reason)
    {
        host->timer.cancel ();
        host->steady.cancel ();
        host->idle.cancel ();
        host->to_rest = host->wanted = false;
        change (*host, state, reason);
        loaded_or_gone (*host);
        /* On demand its place is free for another. */
        pump ();
    }

    /* --- On demand ------------------------------------------------------ */

    bool used_now (const Host& host) const
    {
        return in_use && in_use (host.spec.id);
    }

    /* How often it is looked at whether a host is used: often enough for
     * the time that is set to be about right, seldom enough to cost
     * nothing. */
    std::chrono::milliseconds look_every () const
    {
        return std::clamp<std::chrono::milliseconds> (
            settings.idle_stop / 4, std::chrono::milliseconds {50},
            std::chrono::milliseconds {30000});
    }

    /* The host is ready: from now on it is looked at now and then, and
     * when nothing has used it for the time that is set, it is put to
     * rest. */
    void watch_idle (const std::shared_ptr<Host>& host)
    {
        if (!settings.on_demand || stopping)
            return;
        host->idle.expires_after (look_every ());
        host->idle.async_wait (
            [self = shared_from_this (), host] (error_code failure)
            {
                if (failure || self->stopping ||
                    host->status.state != HostState::Ready)
                    return;
                auto now {Clock::now ()};
                if (self->used_now (*host))
                    host->last_used = now;
                else if (now - host->last_used >= self->settings.idle_stop)
                    return self->rest (host);
                self->watch_idle (host);
            });
    }

    /* Stop the host in good order; the company then rests. */
    void rest (const std::shared_ptr<Host>& host)
    {
        host->steady.cancel ();
        host->idle.cancel ();
        host->to_rest = true;
        host->wanted = false;
        ask_to_stop (host);
    }

    /* The host has no process and wants none: the company rests, with
     * its lock free. */
    void rests (const std::shared_ptr<Host>& host)
    {
        host->to_rest = false;
        unlock (*host);
        loaded_or_gone (*host);
        if (host->wanted)
        {
            host->wanted = false;
            return enqueue (host);
        }
        change (*host, HostState::Resting);
        pump ();
    }

    Supervisor::Woken wake (const std::string& id)
    {
        auto found {hosts.find (id)};
        if (found == hosts.end () || stopping)
            return Supervisor::Woken::Unknown;
        auto host {found->second};
        host->last_used = Clock::now ();
        if (host->status.state == HostState::Stopping && host->to_rest)
        {
            /* It is on its way to rest: it is started again when it has
             * stopped. Its place is its own. */
            host->wanted = true;
            return Supervisor::Woken::Started;
        }
        if (host->status.state != HostState::Resting)
            return Supervisor::Woken::Already;
        if (settings.most_running > 0)
        {
            /* Those that have a place, those that wait for one, and those
             * that are giving theirs up. */
            size_t wanting = 0, leaving = 0;
            std::shared_ptr<Host> idlest;
            for (const auto& [other_id, other] : hosts)
            {
                if (takes_a_place (*other) ||
                    other->status.state == HostState::Waiting)
                    ++wanting;
                if (other->status.state == HostState::Stopping && other->to_rest &&
                    !other->wanted)
                    ++leaving;
                if (other->status.state == HostState::Ready && !used_now (*other) &&
                    (!idlest || other->last_used < idlest->last_used))
                    idlest = other;
            }
            if (wanting - leaving >= settings.most_running)
            {
                if (!idlest)
                    return Supervisor::Woken::Full;
                rest (idlest);
            }
        }
        host->failures = host->never_ready = host->evictions = 0;
        enqueue (host);
        return Supervisor::Woken::Started;
    }

    /* Take the company's lock, then start its book host. The lock is a
     * file of the gateway's own, apart from the one that the engine
     * keeps in the storage: it is held by the gateway and by the book
     * host it starts, so it is free exactly when neither lives. */
    void begin (const std::shared_ptr<Host>& host)
    {
        if (host->lock < 0)
        {
            auto directory {settings.companies_dir + "/" + host->spec.slug};
            if (::mkdir (directory.c_str (), 0700) != 0 && errno != EEXIST)
                return fail (host, HostState::Failed, "data-dir.failed");
            host->lock = ::open ((directory + "/lock").c_str (),
                                 O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
            if (host->lock < 0)
                return fail (host, HostState::Failed, "data-dir.failed");
        }
        if (::flock (host->lock, LOCK_EX | LOCK_NB) != 0)
            return evict (host);
        launch (host);
    }

    /* The lock is taken: a book host of this company lives, started by a
     * gateway that is gone. It is told to stop, and if it does not, it is
     * stopped; then the lock is free. What it leaves in the storage is
     * ours to break. */
    void evict (const std::shared_ptr<Host>& host)
    {
        constexpr int tries_before_kill = 10; /* Half a second each. */
        constexpr int most_tries = 40;
        if (stopping)
            return;
        if (++host->evictions > most_tries)
        {
            ::close (host->lock);
            host->lock = -1;
            return fail (host, HostState::Locked, "company.lock-held");
        }
        auto pid {owner_of_socket (socket_path (host->spec.slug))};
        if (pid > 0 && pid != ::getpid ())
        {
            if (host->evictions == 1 && settings.log)
                log_event ({{"event", "company"},
                            {"company", host->spec.id},
                            {"state", "evicting"},
                            {"pid", static_cast<int64_t> (pid)}});
            ::kill (pid, host->evictions > tries_before_kill ? SIGKILL : SIGTERM);
        }
        host->break_lock = true;
        host->timer.expires_after (std::chrono::milliseconds {500});
        host->timer.async_wait (
            [self = shared_from_this (), host] (error_code failure)
            {
                /* The company may have been taken out while this was on its
                 * way: the lock is given back then. */
                if (failure || self->stopping || host->lock < 0 ||
                    host->status.state != HostState::Waiting)
                    return;
                if (::flock (host->lock, LOCK_EX | LOCK_NB) != 0)
                    return self->evict (host);
                host->evictions = 0;
                self->launch (host);
            });
    }

    void launch (const std::shared_ptr<Host>& host)
    {
        if (stopping)
            return;
        /* A stop that was not in good order may have left the engine's
         * lock in the storage. Holding the company's own lock, the gateway
         * knows that no book host of its own has the books open, so what
         * is left can only be left over. After a stop in good order there
         * is nothing of ours to break: a lock then is someone else's. */
        if (!host->spec.clean_stop)
            host->break_lock = true;
        else if (events.starting)
        {
            /* Until it is stopped in good order, it has not been. The next
             * gateway has to know that also if this one ends right after
             * the book host has begun, so it is remembered first. */
            host->noting = true;
            events.starting (
                host->spec.id,
                [self = shared_from_this (), host]
                {
                    /* The company may have been taken out meanwhile, or the
                     * gateway told to stop. */
                    if (!host->noting || self->stopping)
                        return;
                    host->noting = false;
                    self->start (host);
                });
            return;
        }
        start (host);
    }

    /* The host is not started after all: nothing of ours is left in the
     * storage, and the next start has nothing to break. */
    void not_started (Host& host)
    {
        if (!host.noting)
            return;
        host.noting = false;
        if (!host.break_lock && events.clean_stop)
            events.clean_stop (host.spec.id);
    }

    void start (const std::shared_ptr<Host>& host)
    {
        auto socket {socket_path (host->spec.slug)};
        host->status.socket = socket;
        Spawn what;
        what.program = settings.server_binary;
        what.arguments = {"serve",          "--listen",   "unix:" + socket,
                          "--trust-headers", "--language", host->spec.language,
                          "--timezone",      host->spec.timezone,
                          /* Beside the books, also where those are in a
                           * database. */
                          "--documents",
                          settings.companies_dir + "/" + host->spec.slug +
                              "/documents",
                          "--max-document-size",
                          std::to_string (settings.max_document),
                          "--pdf-jobs",
                          std::to_string (settings.pdf_jobs),
                          "--pdf-lines",
                          std::to_string (settings.pdf_lines)};
        if (!settings.typst.empty ())
        {
            what.arguments.push_back ("--typst");
            what.arguments.push_back (settings.typst);
        }
        if (host->break_lock)
            what.arguments.push_back ("--break-lock");
        what.environment =
            child_environment ({{"GCSE_STORAGE_URI", host->spec.storage_uri}});
        what.keep = host->lock;

        host->spec.clean_stop = false;
        host->break_lock = false;

        auto child {spawn (what)};
        if (!child)
        {
            if (settings.log)
                log_event ({{"event", "error"},
                            {"code", "host.not-started"},
                            {"company", host->spec.id},
                            {"detail", child.error ()}});
            return fail (host, HostState::Failed, "host.not-started");
        }
        host->child = *child;
        host->out.assign (child->out);
        host->err.assign (child->err);
        host->ended.assign (child->pidfd);
        host->out_text.clear ();
        host->err_text.clear ();
        host->said_ready = false;
        host->fatal.clear ();
        host->started = Clock::now ();
        change (*host, HostState::Starting);

        read_out (host);
        read_err (host);
        host->ended.async_wait (
            asio::posix::stream_descriptor::wait_read,
            [self = shared_from_this (), host] (error_code failure)
            {
                if (!failure)
                    self->ended (host);
            });
        /* A book host that never gets ready is not waited for forever. */
        host->timer.expires_after (settings.start_timeout);
        host->timer.async_wait (
            [self = shared_from_this (), host] (error_code failure)
            {
                if (failure || host->status.state != HostState::Starting)
                    return;
                host->fatal.clear ();
                if (self->settings.log)
                    log_event ({{"event", "error"},
                                {"code", "host.start-timeout"},
                                {"company", host->spec.id}});
                signal_child (host->child.pidfd, SIGKILL);
            });
    }

    /* --- What the book host writes ------------------------------------ */

    void read_out (const std::shared_ptr<Host>& host)
    {
        host->out.async_read_some (
            asio::buffer (host->out_buffer),
            [self = shared_from_this (), host] (error_code failure, size_t count)
            {
                if (failure)
                    return;
                host->out_text.append (host->out_buffer, count);
                self->take_lines (host->out_text, [&] (const std::string& line)
                                  { self->said (host, line); });
                self->read_out (host);
            });
    }

    void read_err (const std::shared_ptr<Host>& host)
    {
        host->err.async_read_some (
            asio::buffer (host->err_buffer),
            [self = shared_from_this (), host] (error_code failure, size_t count)
            {
                if (failure)
                    return;
                host->err_text.append (host->err_buffer, count);
                self->take_lines (host->err_text, [&] (const std::string& line)
                                  { self->logged (*host, line); });
                self->read_err (host);
            });
    }

    template <typename Each>
    void take_lines (std::string& text, Each each)
    {
        size_t start = 0;
        while (true)
        {
            auto end {text.find ('\n', start)};
            if (end == std::string::npos)
                break;
            each (text.substr (start, end - start));
            start = end + 1;
        }
        text.erase (0, start);
        /* A line without an end is not kept without an end. */
        if (text.size () > 64 * 1024)
            text.clear ();
    }

    /* A line on the book host's standard output. The first one that
     * matters says that the company is read and which company it is. */
    void said (const std::shared_ptr<Host>& host, const std::string& line)
    {
        if (host->said_ready || host->status.state != HostState::Starting)
            return;
        boost::system::error_code failure;
        auto value {json::parse (line, failure)};
        if (failure || !value.is_object ())
            return;
        const auto& object {value.as_object ()};
        auto event {object.if_contains ("event")};
        if (!event || !event->is_string () || event->as_string () != "ready")
            return;
        auto company {object.if_contains ("company")};
        if (!company || !company->is_string () ||
            company->as_string () != host->spec.id)
        {
            /* The books at that address are another company's than the
             * register says. Nobody is let near them. */
            host->fatal = "company.mismatch";
            signal_child (host->child.pidfd, SIGKILL);
            return;
        }
        host->said_ready = true;
        host->timer.cancel ();
        host->never_ready = 0;
        host->status.load_ms =
            std::chrono::duration_cast<std::chrono::milliseconds> (
                Clock::now () - host->started)
                .count ();
        if (events.loaded)
            events.loaded (host->spec.id, host->status.load_ms);
        change (*host, HostState::Ready);
        loaded_or_gone (*host);
        host->last_used = Clock::now ();
        watch_idle (host);
        host->steady.expires_after (settings.steady);
        host->steady.async_wait ([host] (error_code waited)
                                 {
                                     if (!waited)
                                         host->failures = 0;
                                 });
    }

    /* A line of the book host's log, passed on with whose it is. */
    void logged (const Host& host, const std::string& line)
    {
        if (!settings.log || line.empty ())
            return;
        boost::system::error_code failure;
        auto value {json::parse (line, failure)};
        if (!failure && value.is_object ())
        {
            auto entry {value.as_object ()};
            entry["company"] = host.spec.id;
            return log_event (std::move (entry));
        }
        log_event ({{"event", "book-host"},
                    {"company", host.spec.id},
                    {"line", line.substr (0, 2000)}});
    }

    /* --- The end of a process ----------------------------------------- */

    void release (Host& host)
    {
        error_code ignored;
        /* What it wrote last is read before the pipes are closed. */
        for (auto* pipe : {&host.out, &host.err})
        {
            if (!pipe->is_open ())
                continue;
            pipe->cancel (ignored);
            char buffer[4096];
            auto& text {pipe == &host.out ? host.out_text : host.err_text};
            while (true)
            {
                auto count {::read (pipe->native_handle (), buffer, sizeof buffer)};
                if (count <= 0)
                    break;
                text.append (buffer, static_cast<size_t> (count));
            }
            pipe->close (ignored);
        }
        take_lines (host.err_text,
                    [&] (const std::string& line) { logged (host, line); });
        host.ended.close (ignored);
        host.child = {};
    }

    void ended (const std::shared_ptr<Host>& host)
    {
        auto how {collect (host->child.pidfd)};
        bool was_stopping {host->status.state == HostState::Stopping};
        bool got_ready {host->said_ready};
        release (*host);
        host->timer.cancel ();
        host->steady.cancel ();
        host->idle.cancel ();
        if (settings.log)
        {
            json::object entry {{"event", "book-host-ended"},
                                {"company", host->spec.id}};
            if (how.signal)
                entry["signal"] = how.signal;
            else
                entry["code"] = how.code;
            log_event (std::move (entry));
        }

        if (was_stopping || stopping)
        {
            if (how.code == host_ok)
            {
                host->spec.clean_stop = true;
                if (events.clean_stop)
                    events.clean_stop (host->spec.id);
            }
            /* Stopped to rest, and neither the gateway nor the company is
             * on its way out: it rests. One that did not stop in good order
             * has its lock in the storage broken when it is next started. */
            if (host->to_rest && !stopping && host->removed.empty ())
                return rests (host);
            host->to_rest = host->wanted = false;
            change (*host, HostState::Stopped);
            loaded_or_gone (*host);
            unlock (*host);
            taken_out (host);
            return all_stopped ();
        }

        if (!host->fatal.empty ())
            return fail (host, HostState::Failed, host->fatal);
        switch (how.signal ? -1 : how.code)
        {
        case host_locked:
            /* Something else has the books open, and it is not a book
             * host of ours: the lock is never broken by itself. */
            return fail (host, HostState::Locked, "storage.locked");
        case host_usage:
            return fail (host, HostState::Failed, "host.usage");
        case host_storage:
            return fail (host, HostState::Failed, "storage.failed");
        case host_listen:
            return fail (host, HostState::Failed, "host.listen");
        case host_reload:
        {
            /* "Start me again": what it had in memory was no longer what
             * is stored. It stopped in good order. */
            auto now {Clock::now ()};
            host->reloads.push_back (now);
            while (!host->reloads.empty () &&
                   now - host->reloads.front () > std::chrono::minutes {10})
                host->reloads.pop_front ();
            if (static_cast<int> (host->reloads.size ()) > settings.most_reloads)
                return fail (host, HostState::Failed, "host.reload-loop");
            host->spec.clean_stop = true;
            /* On demand, with nobody there: it is read again when somebody
             * asks for it. */
            if (settings.on_demand && got_ready && !used_now (*host))
            {
                if (events.clean_stop)
                    events.clean_stop (host->spec.id);
                return rests (host);
            }
            return again (host, std::chrono::milliseconds {0});
        }
        default:
            break;
        }

        /* It ended without being asked to: a crash, or a failure that the
         * next try may not meet. Started again at once the first time,
         * then with a growing wait; one that never gets ready is given
         * up on. */
        ++host->failures;
        if (!got_ready && ++host->never_ready >= settings.most_failures)
            return fail (host, HostState::Failed, "host.failed");
        /* It did not release what it held in the storage. */
        host->break_lock = true;
        /* On demand, a host that had got ready and that nobody was using
         * is not started again for nobody: the company rests, and what the
         * host left is broken when it is next asked for. */
        if (settings.on_demand && got_ready && !used_now (*host))
            return rests (host);
        std::chrono::milliseconds wait {0};
        if (host->failures > 1)
        {
            wait = settings.first_backoff;
            for (int doubled = 2; doubled < host->failures &&
                                  wait < settings.longest_backoff;
                 ++doubled)
                wait *= 2;
            wait = std::min (wait, settings.longest_backoff);
        }
        again (host, wait);
    }

    /* Start the host again in a while. It keeps its place among those
     * that load, so that a host that keeps failing does not let more
     * than the limit load beside it. */
    void again (const std::shared_ptr<Host>& host, std::chrono::milliseconds wait)
    {
        ++host->status.restarts;
        change (*host, HostState::Backoff);
        if (!host->loading)
        {
            host->loading = true;
            ++loading;
        }
        host->timer.expires_after (wait);
        host->timer.async_wait (
            [self = shared_from_this (), host] (error_code failure)
            {
                if (failure || self->stopping ||
                    host->status.state != HostState::Backoff)
                    return;
                self->launch (host);
            });
    }

    void unlock (Host& host)
    {
        if (host.lock >= 0)
        {
            ::close (host.lock);
            host.lock = -1;
        }
    }

    /* The host of a company that is being removed has stopped. */
    void taken_out (const std::shared_ptr<Host>& host)
    {
        if (host->removed.empty ())
            return;
        hosts.erase (host->spec.id);
        auto told {std::move (host->removed)};
        for (const auto& done : told)
            done (host->spec);
    }

    /* Ask the host to stop; one that does not is stopped. That was then
     * not in good order, and is remembered as such. */
    void ask_to_stop (const std::shared_ptr<Host>& host)
    {
        change (*host, HostState::Stopping);
        signal_child (host->child.pidfd, SIGTERM);
        host->timer.expires_after (settings.stop_timeout);
        host->timer.async_wait (
            [host] (error_code failure)
            {
                if (!failure && host->child.pid > 0)
                    signal_child (host->child.pidfd, SIGKILL);
            });
    }

    void remove (const std::string& id,
                 std::function<void (std::optional<HostSpec>)> done)
    {
        auto found {hosts.find (id)};
        if (found == hosts.end ())
            return done (std::nullopt);
        auto host {found->second};
        host->removed.push_back (std::move (done));
        if (host->status.state == HostState::Stopping)
            return;
        host->timer.cancel ();
        host->steady.cancel ();
        host->idle.cancel ();
        if (host->child.pid > 0)
            return ask_to_stop (host);
        not_started (*host);
        change (*host, HostState::Stopped);
        loaded_or_gone (*host);
        unlock (*host);
        taken_out (host);
    }

    void all_stopped ()
    {
        if (!stopping)
            return;
        for (const auto& [id, host] : hosts)
            if (host->child.pid > 0)
                return;
        auto done {std::move (stopped)};
        stopped = nullptr;
        if (done)
            done ();
    }

    void stop (std::function<void ()> done)
    {
        stopping = true;
        stopped = std::move (done);
        waiting.clear ();
        for (const auto& [id, host] : hosts)
        {
            host->timer.cancel ();
            host->steady.cancel ();
            host->idle.cancel ();
            if (host->child.pid <= 0)
            {
                not_started (*host);
                if (host->status.state != HostState::Failed &&
                    host->status.state != HostState::Locked)
                    change (*host, HostState::Stopped);
                loaded_or_gone (*host);
                unlock (*host);
                continue;
            }
            ask_to_stop (host);
        }
        all_stopped ();
    }
};

Supervisor::Supervisor (asio::io_context& net, SupervisorSettings settings,
                        SupervisorEvents events)
    : m_impl {std::make_shared<Impl> (net, std::move (settings), std::move (events))}
{
}

Supervisor::~Supervisor ()
{
    /* Without a stop in good order: nothing is left running. The book
     * hosts would end with the gateway anyway; this is sooner. */
    for (const auto& [id, host] : m_impl->hosts)
        if (host->child.pid > 0)
            signal_child (host->child.pidfd, SIGKILL);
}

void
Supervisor::add (HostSpec company, bool now)
{
    auto id {company.id};
    if (m_impl->hosts.contains (id) || m_impl->stopping)
        return;
    auto host {std::make_shared<Host> (m_impl->net, std::move (company))};
    host->status.socket = m_impl->socket_path (host->spec.slug);
    m_impl->hosts[id] = host;
    if (!m_impl->settings.on_demand)
        return m_impl->enqueue (host);
    m_impl->change (*host, HostState::Resting);
    if (now)
        m_impl->wake (id);
}

Supervisor::Woken
Supervisor::wake (const std::string& id)
{
    return m_impl->wake (id);
}

bool
Supervisor::wake_would_start (const std::string& id) const
{
    auto found {m_impl->hosts.find (id)};
    if (found == m_impl->hosts.end () || m_impl->stopping)
        return false;
    const auto& host {*found->second};
    return host.status.state == HostState::Resting ||
        (host.status.state == HostState::Stopping && host.to_rest &&
         host.removed.empty ());
}

void
Supervisor::used (const std::string& id)
{
    auto found {m_impl->hosts.find (id)};
    if (found != m_impl->hosts.end ())
        found->second->last_used = Clock::now ();
}

void
Supervisor::in_use_by (std::function<bool (const std::string& id)> asked)
{
    m_impl->in_use = std::move (asked);
}

std::optional<HostStatus>
Supervisor::status (const std::string& id) const
{
    auto found {m_impl->hosts.find (id)};
    if (found == m_impl->hosts.end ())
        return std::nullopt;
    return found->second->status;
}

std::vector<std::string>
Supervisor::companies () const
{
    std::vector<std::string> ids;
    for (const auto& [id, host] : m_impl->hosts)
        ids.push_back (id);
    return ids;
}

void
Supervisor::retry (const std::string& id)
{
    auto found {m_impl->hosts.find (id)};
    if (found == m_impl->hosts.end () || m_impl->stopping)
        return;
    auto& host {found->second};
    if (host->status.state != HostState::Failed &&
        host->status.state != HostState::Locked)
        return;
    host->failures = host->never_ready = host->evictions = 0;
    host->reloads.clear ();
    m_impl->enqueue (host);
}

void
Supervisor::remove (const std::string& id,
                    std::function<void (std::optional<HostSpec>)> done)
{
    m_impl->remove (id, std::move (done));
}

void
Supervisor::stop (std::function<void ()> done)
{
    m_impl->stop (std::move (done));
}

std::string
Supervisor::socket_path (const std::string& slug) const
{
    return m_impl->socket_path (slug);
}

} // namespace gcse::gateway
