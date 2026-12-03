// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "session.hpp"

#include <sys/random.h>

#include <algorithm>
#include <cstdio>

namespace gcse::http
{

std::string
secret_hex (size_t bytes)
{
    std::vector<unsigned char> buffer (bytes);
    if (::getrandom (buffer.data (), buffer.size (), 0) !=
        static_cast<ssize_t> (buffer.size ()))
        return "";
    std::string text;
    char pair[3];
    for (auto byte : buffer)
    {
        std::snprintf (pair, sizeof pair, "%02x", byte);
        text += pair;
    }
    return text;
}

bool
same_secret (const std::string& given, const std::string& expected)
{
    unsigned char difference = given.size () == expected.size () ? 0 : 1;
    for (size_t i = 0; i < expected.size (); ++i)
        difference |= static_cast<unsigned char> (
            (i < given.size () ? given[i] : 0) ^ expected[i]);
    return difference == 0 && !expected.empty ();
}

Sessions::Sessions (Clock clock)
    : m_clock {clock ? std::move (clock)
                     : Clock {[] { return std::chrono::steady_clock::now (); }}}
{
}

void
Sessions::forget_old (Time now)
{
    std::erase_if (m_codes, [now] (const Code& code)
                   { return code.expires <= now; });
    std::erase_if (m_sessions, [now] (const Kept& kept)
                   { return now - kept.last_used >= idle_lifetime; });
}

std::optional<std::string>
Sessions::new_code (std::chrono::seconds lifetime)
{
    auto code {secret_hex (32)};
    if (code.empty ())
        return std::nullopt;
    lifetime = std::clamp (lifetime, std::chrono::seconds {1},
                           std::chrono::seconds {longest_code_lifetime});
    std::lock_guard lock {m_mutex};
    auto now {m_clock ()};
    forget_old (now);
    if (m_codes.size () >= most_codes)
        return std::nullopt;
    m_codes.push_back ({code, now + lifetime});
    return code;
}

std::optional<Sessions::Session>
Sessions::redeem (const std::string& code)
{
    Session session {secret_hex (32), secret_hex (32)};
    if (session.id.empty () || session.csrf.empty ())
        return std::nullopt;
    std::lock_guard lock {m_mutex};
    auto now {m_clock ()};
    forget_old (now);
    /* Every outstanding code is compared, so that the time taken says
     * nothing about which one, if any, it was. */
    auto found {m_codes.end ()};
    for (auto candidate {m_codes.begin ()}; candidate != m_codes.end ();
         ++candidate)
        if (same_secret (code, candidate->code))
            found = candidate;
    if (found == m_codes.end ())
        return std::nullopt;
    m_codes.erase (found);
    /* Room is made by ending the session that was idle the longest. */
    if (m_sessions.size () >= most_sessions)
        m_sessions.erase (std::min_element (
            m_sessions.begin (), m_sessions.end (),
            [] (const Kept& a, const Kept& b)
            { return a.last_used < b.last_used; }));
    m_sessions.push_back ({session, now});
    return session;
}

std::optional<Sessions::Session>
Sessions::find (const std::string& id)
{
    std::lock_guard lock {m_mutex};
    auto now {m_clock ()};
    forget_old (now);
    Kept* found = nullptr;
    for (auto& kept : m_sessions)
        if (same_secret (id, kept.session.id))
            found = &kept;
    if (!found)
        return std::nullopt;
    found->last_used = now;
    return found->session;
}

void
Sessions::end (const std::string& id)
{
    std::lock_guard lock {m_mutex};
    std::erase_if (m_sessions, [&id] (const Kept& kept)
                   { return same_secret (id, kept.session.id); });
}

} // namespace gcse::http
