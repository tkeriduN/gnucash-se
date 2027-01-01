// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file logins.hpp
 *  @brief What keeps a login from being guessed, and from being a way to
 *  wear the server out: a count of the tries that failed, by user name,
 *  and the few threads that passwords are computed on.
 *
 *  A password costs 64 MiB and a good part of a second to verify. That is
 *  the point of it, and also what a stranger could use: so two are
 *  computed at a time, a few more wait, and the rest are told that the
 *  server is busy. Design: docs/design/11-gateway.md, section 8.
 */

#ifndef GCSE_GATEWAY_LOGINS_HPP
#define GCSE_GATEWAY_LOGINS_HPP

#include "store.hpp"

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace gcse::gateway
{

/** The tries to log in that failed, by the name that was given, whether
 *  or not there is such a user: a name that is refused says nothing of
 *  whether it is one.
 *
 *  Ten tries are free. From then on every failure shuts the name out for
 *  a while, twice as long each time, up to a quarter of an hour. A login
 *  that succeeds forgets it all, and so does an hour without a failure.
 *  A try that is being computed counts as one that failed until it is
 *  known, so that many at once get no more guesses than many in a row.
 *
 *  Kept in memory: a gateway that is started again has forgotten, which
 *  is not for a stranger to bring about. Belongs to one thread. */
class Throttle
{
public:
    static constexpr int free_tries = 10;
    static constexpr int64_t first_wait = 30;
    static constexpr int64_t longest_wait = 15 * 60;
    static constexpr int64_t forgotten_after = 3600;

    explicit Throttle (Clock clock = nullptr, size_t most_names = 10000);

    /** Whether a login as @a name may be tried now. If so it is counted
     *  as begun, and one of failed(), succeeded() and dropped() has to
     *  follow. If not, @a wait is the seconds until it may. */
    bool admit (const std::string& name, int64_t& wait);
    /** The try that was admitted failed. Gives the seconds that the name
     *  is shut out for now; 0 if it is not. */
    int64_t failed (const std::string& name);
    /** The try that was admitted let the user in. */
    void succeeded (const std::string& name);
    /** The try that was admitted was never judged. */
    void dropped (const std::string& name);

    size_t names () const { return m_names.size (); }

private:
    struct Tries
    {
        int failures = 0;
        int pending = 0;
        int64_t last_failure = 0;
        int64_t shut_until = 0;
    };

    int64_t now () const;
    void forget (int64_t now);

    Clock m_clock;
    size_t m_most;
    std::map<std::string, Tries> m_names;
};

/** The tries to log in that failed, by the address that they came from:
 *  what one address gets to guess at across all the names there are. It
 *  is known only where a go-between that is believed says it (design 22,
 *  section 4); without an address nothing is counted here.
 *
 *  Thirty tries that failed within a quarter of an hour shut the address
 *  out for the rest of it. One that lets a user in forgets nothing: an
 *  address with one user of its own gets no more guesses at the others.
 *  Many people can share an address, so the count is far above what a
 *  name is given. A try counts when it is known to have failed, so a few
 *  more than thirty get through if they come at once: as many as are
 *  computed at a time.
 *
 *  With more addresses than there is room for, the ones that are new are
 *  not counted: the names still are, and a stranger with that many
 *  addresses is not stopped by this anyway. Kept in memory; belongs to
 *  one thread. */
class Addresses
{
public:
    static constexpr int most_failures = 30;
    static constexpr int64_t period = 15 * 60;

    explicit Addresses (Clock clock = nullptr, size_t most_addresses = 20000);

    /** Whether a login from @a address may be tried now. If not, @a wait
     *  is the seconds until it may. An empty address always may. */
    bool admit (const std::string& address, int64_t& wait);
    /** A try from @a address failed. */
    void failed (const std::string& address);

    size_t addresses () const { return m_addresses.size (); }

private:
    struct Tries
    {
        int failures = 0;
        int64_t since = 0;
    };

    int64_t now () const;

    Clock m_clock;
    size_t m_most;
    std::map<std::string, Tries> m_addresses;
};

/** The threads that passwords are computed on. What is asked is done in
 *  turn; the answer is given on the network thread. */
class Hashers
{
public:
    /** @a waiting is how many may wait while the threads are at work. */
    explicit Hashers (boost::asio::io_context& net, int threads = 2,
                      size_t waiting = 8);
    /** What has been asked is done first. */
    ~Hashers ();
    Hashers (const Hashers&) = delete;
    Hashers& operator= (const Hashers&) = delete;

    /** Do @a task on one of the threads, then call @a then on the network
     *  thread with what it gave. False, and nothing is done, if too many
     *  wait already. Called on the network thread. */
    template <typename Task, typename Then>
    bool ask (Task task, Then then)
    {
        if (*m_asked >= m_most)
            return false;
        ++*m_asked;
        /* The answer may be given after this object is gone: what it
         * needs, it holds itself. */
        boost::asio::post (
            m_io, [&net = m_net, asked = m_asked, task = std::move (task),
                   then = std::move (then)] () mutable
            {
                auto value {task ()};
                boost::asio::post (
                    net, [asked = std::move (asked), then = std::move (then),
                          value = std::move (value)] () mutable
                    {
                        --*asked;
                        then (std::move (value));
                    });
            });
        return true;
    }

    /** How many are being computed or wait. Network thread. */
    size_t asked () const { return *m_asked; }

private:
    boost::asio::io_context& m_net;
    boost::asio::io_context m_io;
    boost::asio::executor_work_guard<boost::asio::io_context::executor_type> m_work;
    std::vector<std::thread> m_threads;
    size_t m_most;
    /** How many are asked and not answered. Network thread only. */
    std::shared_ptr<size_t> m_asked {std::make_shared<size_t> (0)};
};

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_LOGINS_HPP */
