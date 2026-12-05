// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file session.hpp
 *  @brief The sessions of web browsers on a book host that runs on its
 *  own: a one-time code, shown by whoever holds the token, is exchanged
 *  for a session that a cookie names.
 *  Design: docs/design/09-webbklient.md, section 3.2.
 */

#ifndef GCSE_SESSION_HPP
#define GCSE_SESSION_HPP

#include <chrono>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace gcse::http
{

/** Text of @a bytes random bytes from the system, as hexadecimal digits;
 *  empty if the system gives none. For secrets. */
std::string secret_hex (size_t bytes);

/** Compares all of both texts whatever they hold, so that how long it
 *  takes says nothing about where they differ. An empty @a expected is
 *  never the same as anything. */
bool same_secret (const std::string& given, const std::string& expected);

/** Codes and sessions, in memory. They are gone when the book host
 *  stops: a browser then shows a new code. Any thread. */
class Sessions
{
public:
    using Time = std::chrono::steady_clock::time_point;
    using Clock = std::function<Time ()>;

    struct Session
    {
        std::string id;   ///< What the cookie holds.
        std::string csrf; ///< What the page sends back with every change.
    };

    static constexpr std::chrono::seconds code_lifetime {60};
    static constexpr std::chrono::seconds longest_code_lifetime {600};
    static constexpr std::chrono::hours idle_lifetime {12};
    static constexpr size_t most_codes = 8;
    static constexpr size_t most_sessions = 64;

    /** @a clock is for tests; the usual one is the steady clock. */
    explicit Sessions (Clock clock = nullptr);

    /** A new code, good once and for @a lifetime (at most
     *  longest_code_lifetime); nothing if as many as may be are
     *  outstanding, or the system gives no random numbers. */
    std::optional<std::string>
    new_code (std::chrono::seconds lifetime = code_lifetime);

    /** Exchange a code for a session. A code is spent by being shown,
     *  right or wrong in its time. */
    std::optional<Session> redeem (const std::string& code);

    /** The session with this id, if it is still alive; it is then alive
     *  for another idle_lifetime. */
    std::optional<Session> find (const std::string& id);

    void end (const std::string& id);

private:
    struct Code
    {
        std::string code;
        Time expires;
    };
    struct Kept
    {
        Session session;
        Time last_used;
    };

    void forget_old (Time now);

    Clock m_clock;
    std::mutex m_mutex;
    std::vector<Code> m_codes;
    std::vector<Kept> m_sessions;
};

} // namespace gcse::http

#endif /* GCSE_SESSION_HPP */
