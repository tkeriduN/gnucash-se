// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "process.hpp"

#include <fcntl.h>
#include <linux/close_range.h>
#include <poll.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

namespace gcse
{

namespace
{

/* A pipe whose ends are closed on exec; the reading end does not block. */
bool
make_pipe (int ends[2])
{
    if (::pipe2 (ends, O_CLOEXEC) != 0)
        return false;
    ::fcntl (ends[0], F_SETFL, ::fcntl (ends[0], F_GETFL) | O_NONBLOCK);
    return true;
}

void
close_all (std::initializer_list<int> descriptors)
{
    for (auto descriptor : descriptors)
        if (descriptor >= 0)
            ::close (descriptor);
}

int
pidfd_open (pid_t pid)
{
    return static_cast<int> (::syscall (SYS_pidfd_open, pid, 0));
}

std::string
read_available (int descriptor)
{
    std::string text;
    char buffer[4096];
    while (true)
    {
        auto count {::read (descriptor, buffer, sizeof buffer)};
        if (count > 0)
            text.append (buffer, static_cast<size_t> (count));
        else if (count < 0 && errno == EINTR)
            continue;
        else
            break;
    }
    return text;
}

} // namespace

/* Found before the fork, where memory may be asked for. */
std::string
find_program (const std::string& program)
{
    if (program.find ('/') != std::string::npos)
        return program;
    auto path {std::getenv ("PATH")};
    std::string directories {path ? path : "/usr/local/bin:/usr/bin:/bin"};
    size_t start = 0;
    while (start <= directories.size ())
    {
        auto end {directories.find (':', start)};
        if (end == std::string::npos)
            end = directories.size ();
        auto candidate {directories.substr (start, end - start) + "/" + program};
        if (end > start && ::access (candidate.c_str (), X_OK) == 0)
            return candidate;
        start = end + 1;
    }
    return program;
}

std::string
installed (const std::string& below)
{
    /* Where the program itself is, links followed: an installation that is
     * moved as a whole still finds what belongs to it. */
    char self[4096];
    auto length {::readlink ("/proc/self/exe", self, sizeof self - 1)};
    if (length <= 0 || static_cast<size_t> (length) >= sizeof self - 1)
        return {};
    std::string path {self, static_cast<size_t> (length)};
    for (int levels = 0; levels < 2; ++levels)
    {
        auto slash {path.rfind ('/')};
        if (slash == std::string::npos || slash == 0)
            return {};
        path.erase (slash);
    }
    path += "/" + below;
    return ::access (path.c_str (), R_OK) == 0 ? path : std::string {};
}

std::expected<Child, std::string>
spawn (const Spawn& what)
{
    /* Everything that needs memory is made ready here: between fork and
     * exec the child may only do what a signal handler may. */
    auto program {find_program (what.program)};
    std::vector<std::string> argument_texts {what.program};
    argument_texts.insert (argument_texts.end (), what.arguments.begin (),
                           what.arguments.end ());
    std::vector<char*> argv;
    for (auto& text : argument_texts)
        argv.push_back (text.data ());
    argv.push_back (nullptr);
    std::vector<std::string> environment_texts;
    for (const auto& [name, value] : what.environment)
        environment_texts.push_back (name + "=" + value);
    std::vector<char*> envp;
    for (auto& text : environment_texts)
        envp.push_back (text.data ());
    envp.push_back (nullptr);

    int out[2] {-1, -1}, err[2] {-1, -1}, status[2] {-1, -1};
    auto null {::open ("/dev/null", O_RDONLY | O_CLOEXEC)};
    if (null < 0 || !make_pipe (out) || !make_pipe (err) || !make_pipe (status))
    {
        std::string why {std::strerror (errno)};
        close_all ({null, out[0], out[1], err[0], err[1], status[0], status[1]});
        return std::unexpected ("pipe: " + why);
    }
    auto parent {::getpid ()};
    auto highest {static_cast<int> (::sysconf (_SC_OPEN_MAX))};

    auto pid {::fork ()};
    if (pid < 0)
    {
        std::string why {std::strerror (errno)};
        close_all ({null, out[0], out[1], err[0], err[1], status[0], status[1]});
        return std::unexpected ("fork: " + why);
    }
    if (pid == 0)
    {
        /* The child. */
        if (what.die_with_parent)
        {
            ::prctl (PR_SET_PDEATHSIG, SIGTERM);
            /* If the parent went while this was being set up, the signal
             * was never sent. */
            if (::getppid () != parent)
                ::_exit (127);
        }
        /* A group of its own: a signal sent to the gateway from a
         * terminal is the gateway's to pass on in its own order. */
        ::setpgid (0, 0);
        bool ok {::dup2 (null, 0) >= 0 && ::dup2 (out[1], 1) >= 0 &&
                 ::dup2 (err[1], 2) >= 0};
        if (ok && !what.directory.empty ())
            ok = ::chdir (what.directory.c_str ()) == 0;
        for (const auto& [resource, most] :
             {std::pair<int, std::uint64_t> {RLIMIT_AS, what.limits.memory},
              std::pair<int, std::uint64_t> {RLIMIT_CPU, what.limits.cpu_seconds},
              std::pair<int, std::uint64_t> {RLIMIT_FSIZE, what.limits.file_size}})
        {
            if (!ok || most == 0)
                continue;
            struct rlimit limit {static_cast<rlim_t> (most),
                                 static_cast<rlim_t> (most)};
            ok = ::setrlimit (resource, &limit) == 0;
        }
        if (ok && what.limits.low_priority)
            ::setpriority (PRIO_PROCESS, 0, 19);
        int first_to_close = 3;
        if (ok && what.keep >= 0)
        {
            /* dup2 gives a descriptor that stays open over exec; if it
             * is 3 already, that has to be said of it. */
            if (what.keep == 3)
                ok = ::fcntl (3, F_SETFD, 0) == 0;
            else
                ok = ::dup2 (what.keep, 3) >= 0;
            first_to_close = 4;
        }
        if (ok)
        {
            /* Nothing else that the gateway has open is for the child:
             * not the control database, not other companies' locks, not
             * the sockets of its clients. Marked to close on exec, so
             * that the pipe that reports a failed exec lives until then. */
            if (::syscall (SYS_close_range, static_cast<unsigned> (first_to_close),
                           ~0U, CLOSE_RANGE_CLOEXEC) != 0)
                for (int descriptor = first_to_close; descriptor < highest;
                     ++descriptor)
                    ::fcntl (descriptor, F_SETFD, FD_CLOEXEC);
            ::execve (program.c_str (), argv.data (), envp.data ());
        }
        int failure {errno};
        auto unused {::write (status[1], &failure, sizeof failure)};
        (void) unused;
        ::_exit (127);
    }

    /* The gateway. */
    close_all ({null, out[1], err[1], status[1]});
    int failure = 0;
    ssize_t count;
    /* Blocks until the child has run the program (the pipe closes) or
     * has failed to (it says why). */
    ::fcntl (status[0], F_SETFL, ::fcntl (status[0], F_GETFL) & ~O_NONBLOCK);
    do
        count = ::read (status[0], &failure, sizeof failure);
    while (count < 0 && errno == EINTR);
    ::close (status[0]);
    if (count > 0)
    {
        close_all ({out[0], err[0]});
        ::waitpid (pid, nullptr, 0);
        return std::unexpected (program + ": " + std::strerror (failure));
    }
    auto pidfd {pidfd_open (pid)};
    if (pidfd < 0)
    {
        std::string why {std::strerror (errno)};
        ::kill (pid, SIGKILL);
        ::waitpid (pid, nullptr, 0);
        close_all ({out[0], err[0]});
        return std::unexpected ("pidfd_open: " + why);
    }
    ::fcntl (pidfd, F_SETFD, FD_CLOEXEC);
    return Child {pid, pidfd, out[0], err[0]};
}

Ended
collect (int pidfd)
{
    siginfo_t info {};
    int result;
    do
        result = ::waitid (P_PIDFD, static_cast<id_t> (pidfd), &info, WEXITED);
    while (result != 0 && errno == EINTR);
    Ended ended;
    if (result != 0)
        return ended;
    if (info.si_code == CLD_EXITED)
        ended.code = info.si_status;
    else
        ended.signal = info.si_status;
    return ended;
}

void
signal_child (int pidfd, int signal)
{
    if (pidfd >= 0)
        ::syscall (SYS_pidfd_send_signal, pidfd, signal, nullptr, 0);
}

std::expected<Finished, std::string>
run (const Spawn& what, std::chrono::milliseconds longest)
{
    auto finished {run_to_end (what, longest)};
    if (finished && finished->stopped)
        return std::unexpected (what.program + " took too long and was stopped.");
    return finished;
}

std::expected<Finished, std::string>
run_to_end (const Spawn& what, std::chrono::milliseconds longest)
{
    auto child {spawn (what)};
    if (!child)
        return std::unexpected (child.error ());
    Finished finished;
    auto deadline {std::chrono::steady_clock::now () + longest};
    bool out_open = true, err_open = true, stopped = false;
    while (out_open || err_open)
    {
        auto left {std::chrono::duration_cast<std::chrono::milliseconds> (
                       deadline - std::chrono::steady_clock::now ())
                       .count ()};
        if (left <= 0 && !stopped)
        {
            /* Too long: it is stopped, and what it wrote so far is all
             * there will be. */
            signal_child (child->pidfd, SIGKILL);
            stopped = true;
        }
        struct pollfd waiting[2] {{out_open ? child->out : -1, POLLIN, 0},
                                  {err_open ? child->err : -1, POLLIN, 0}};
        auto ready {::poll (waiting, 2, stopped ? 1000 : static_cast<int> (
                                                             std::min<long> (left, 1000)))};
        if (ready < 0 && errno != EINTR)
            break;
        for (int index = 0; index < 2; ++index)
        {
            if (!(waiting[index].revents & (POLLIN | POLLHUP | POLLERR)))
                continue;
            auto& text {index == 0 ? finished.out : finished.err};
            auto before {text.size ()};
            text += read_available (index == 0 ? child->out : child->err);
            /* Nothing to read on a pipe that is said to be readable is
             * its end. A program that writes without end is cut off. */
            if (text.size () == before || text.size () > 16 * 1024 * 1024)
                (index == 0 ? out_open : err_open) = false;
        }
        if (stopped && ready == 0)
            break;
    }
    finished.ended = collect (child->pidfd);
    close_all ({child->pidfd, child->out, child->err});
    finished.stopped = stopped;
    return finished;
}

void
keep_to_itself ()
{
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    /* Not dumpable: /proc/PID of this process is root's, ptrace is for
     * root alone, and nothing is written when it falls. It is set again
     * by the system at every exec, so each program says it for itself. */
    ::prctl (PR_SET_DUMPABLE, 0);
#endif
}

Environment
child_environment (const Environment& more)
{
    Environment environment;
    for (const char* name :
         {"PATH", "LANG", "LC_ALL", "LOCPATH", "TZ", "TZDIR", "LD_LIBRARY_PATH",
          "GNC_UNINSTALLED", "GNC_BUILDDIR", "ASAN_OPTIONS", "LSAN_OPTIONS",
          "UBSAN_OPTIONS", "GCSE_CHECK_REGISTERS"})
        if (auto value {std::getenv (name)})
            environment.emplace_back (name, value);
    for (const auto& entry : more)
        environment.push_back (entry);
    return environment;
}

} // namespace gcse
