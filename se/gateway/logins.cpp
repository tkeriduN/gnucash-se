// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file logins.cpp
 *  @brief The count of failed logins and the threads for passwords.
 */

#include "logins.hpp"

#include <algorithm>
#include <ctime>

namespace gcse::gateway
{

Throttle::Throttle (Clock clock, size_t most_names)
    : m_clock {std::move (clock)}, m_most {std::max<size_t> (most_names, 1)}
{
}

int64_t
Throttle::now () const
{
    return m_clock ? m_clock () : static_cast<int64_t> (std::time (nullptr));
}

/* Make room: first what an hour has passed for, then, if there are still
 * too many names, the ones that failed the longest ago and are neither
 * shut out nor being tried. A name that is shut out stays so, however
 * many other names a stranger comes up with. */
void
Throttle::forget (int64_t now)
{
    std::erase_if (m_names, [now] (const auto& entry)
                   {
                       const auto& tries {entry.second};
                       return tries.pending == 0 && tries.shut_until <= now &&
                           tries.last_failure + forgotten_after <= now;
                   });
    while (m_names.size () >= m_most)
    {
        auto oldest {m_names.end ()};
        for (auto entry {m_names.begin ()}; entry != m_names.end (); ++entry)
        {
            const auto& tries {entry->second};
            if (tries.pending != 0 || tries.shut_until > now)
                continue;
            if (oldest == m_names.end () ||
                tries.last_failure < oldest->second.last_failure)
                oldest = entry;
        }
        if (oldest == m_names.end ())
            break;
        m_names.erase (oldest);
    }
}

bool
Throttle::admit (const std::string& name, int64_t& wait)
{
    auto at {now ()};
    wait = 0;
    auto found {m_names.find (name)};
    if (found == m_names.end ())
    {
        if (m_names.size () >= m_most)
            forget (at);
        /* Every name is shut out or being tried: nothing is forgotten
         * for this one, and it is not let in uncounted. */
        if (m_names.size () >= m_most)
        {
            wait = 1;
            return false;
        }
        found = m_names.emplace (name, Tries {}).first;
    }
    auto& tries {found->second};
    if (tries.pending == 0 && tries.shut_until <= at &&
        tries.last_failure + forgotten_after <= at)
        tries.failures = 0;
    if (tries.shut_until > at)
    {
        wait = tries.shut_until - at;
        return false;
    }
    /* Once the free tries are spent, one at a time: the next has to wait
     * for how this one goes. */
    if (tries.failures + tries.pending >= free_tries && tries.pending > 0)
    {
        wait = 1;
        return false;
    }
    ++tries.pending;
    return true;
}

int64_t
Throttle::failed (const std::string& name)
{
    auto found {m_names.find (name)};
    if (found == m_names.end ())
        return 0;
    auto& tries {found->second};
    auto at {now ()};
    if (tries.pending > 0)
        --tries.pending;
    ++tries.failures;
    tries.last_failure = at;
    if (tries.failures < free_tries)
        return 0;
    int doublings {std::min (tries.failures - free_tries, 10)};
    auto wait {std::min (longest_wait, first_wait << doublings)};
    tries.shut_until = at + wait;
    return wait;
}

void
Throttle::succeeded (const std::string& name)
{
    auto found {m_names.find (name)};
    if (found == m_names.end ())
        return;
    /* What is still being tried is still counted. */
    if (found->second.pending > 1)
    {
        --found->second.pending;
        found->second.failures = 0;
        found->second.shut_until = 0;
        return;
    }
    m_names.erase (found);
}

void
Throttle::dropped (const std::string& name)
{
    auto found {m_names.find (name)};
    if (found == m_names.end ())
        return;
    if (found->second.pending > 0)
        --found->second.pending;
    if (found->second.pending == 0 && found->second.failures == 0)
        m_names.erase (found);
}

Addresses::Addresses (Clock clock, size_t most_addresses)
    : m_clock {std::move (clock)}, m_most {std::max<size_t> (most_addresses, 1)}
{
}

int64_t
Addresses::now () const
{
    return m_clock ? m_clock () : static_cast<int64_t> (std::time (nullptr));
}

bool
Addresses::admit (const std::string& address, int64_t& wait)
{
    wait = 0;
    auto found {m_addresses.find (address)};
    if (address.empty () || found == m_addresses.end ())
        return true;
    auto at {now ()};
    const auto& tries {found->second};
    if (tries.since + period <= at)
    {
        m_addresses.erase (found);
        return true;
    }
    if (tries.failures < most_failures)
        return true;
    wait = tries.since + period - at;
    return false;
}

void
Addresses::failed (const std::string& address)
{
    if (address.empty ())
        return;
    auto at {now ()};
    auto found {m_addresses.find (address)};
    if (found == m_addresses.end ())
    {
        if (m_addresses.size () >= m_most)
            std::erase_if (m_addresses, [at] (const auto& entry)
                           { return entry.second.since + period <= at; });
        if (m_addresses.size () >= m_most)
            return;
        found = m_addresses.emplace (address, Tries {0, at}).first;
    }
    auto& tries {found->second};
    if (tries.since + period <= at)
        tries = Tries {0, at};
    ++tries.failures;
}

Hashers::Hashers (boost::asio::io_context& net, int threads, size_t waiting)
    : m_net {net}, m_io {std::max (threads, 1)},
      m_work {boost::asio::make_work_guard (m_io)},
      m_most {static_cast<size_t> (std::max (threads, 1)) + waiting}
{
    for (int number {0}; number < std::max (threads, 1); ++number)
        m_threads.emplace_back ([this] { m_io.run (); });
}

Hashers::~Hashers ()
{
    m_work.reset ();
    for (auto& thread : m_threads)
        if (thread.joinable ())
            thread.join ();
}

} // namespace gcse::gateway
