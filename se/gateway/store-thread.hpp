// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file store-thread.hpp
 *  @brief The one thread that the control database is used on while the
 *  gateway runs. The network thread asks, and is told the answer when
 *  there is one; it never waits for the disk.
 *  Design: docs/design/11-gateway.md, section 2.2.
 */

#ifndef GCSE_GATEWAY_STORE_THREAD_HPP
#define GCSE_GATEWAY_STORE_THREAD_HPP

#include "store.hpp"

#include <log.hpp>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>

#include <exception>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>

namespace gcse::gateway
{

class StoreThread
{
public:
    /** @a net is where the answers are given. */
    StoreThread (Store& store, boost::asio::io_context& net)
        : m_store {store}, m_net {net},
          m_work {boost::asio::make_work_guard (m_io)},
          m_thread {[this] { m_io.run (); }}
    {
    }

    /** What has been asked is done first. */
    ~StoreThread ()
    {
        m_work.reset ();
        if (m_thread.joinable ())
            m_thread.join ();
    }

    StoreThread (const StoreThread&) = delete;
    StoreThread& operator= (const StoreThread&) = delete;

    /** Do @a task with the database, on its thread; then call @a then on
     *  the network thread with what the task gave, or with nothing if the
     *  database itself failed (which is logged).
     *
     *  The task asks in no organisation: what belongs to one is not there
     *  for it, and cannot be written. A task that finds out which
     *  organisation it is about enters it itself (Store::enter); one that
     *  is known beforehand to be about one is asked with ask_in(). */
    template <typename Task, typename Then>
    void ask (Task task, Then then)
    {
        ask_in (std::string {}, std::move (task), std::move (then));
    }

    /** As ask(), in the organisation with this id (design 24, section
     *  2.3). */
    template <typename Task, typename Then>
    void ask_in (std::string organisation, Task task, Then then)
    {
        boost::asio::post (
            m_io, [this, organisation = std::move (organisation),
                   task = std::move (task), then = std::move (then)] () mutable
            {
                using Value = std::invoke_result_t<Task&, Store&>;
                std::optional<Value> value;
                try
                {
                    m_store.enter (organisation);
                    value.emplace (task (m_store));
                }
                catch (const std::exception& error)
                {
                    gcse::http::log_event ({{"event", "error"},
                                            {"code", "store.failed"},
                                            {"detail", error.what ()}});
                }
                boost::asio::post (
                    m_net, [then = std::move (then), value = std::move (value)] () mutable
                    { then (std::move (value)); });
            });
    }

    /** Do @a task with the database, and say nothing of how it went:
     *  for what is noted along the way. In no organisation, as ask(). */
    template <typename Task>
    void note (Task task)
    {
        boost::asio::post (m_io, [this, task = std::move (task)] () mutable
                           {
                               try
                               {
                                   m_store.enter ("");
                                   task (m_store);
                               }
                               catch (const std::exception& error)
                               {
                                   gcse::http::log_event (
                                       {{"event", "error"},
                                        {"code", "store.failed"},
                                        {"detail", error.what ()}});
                               }
                           });
    }

private:
    Store& m_store;
    boost::asio::io_context& m_net;
    boost::asio::io_context m_io {1};
    boost::asio::executor_work_guard<boost::asio::io_context::executor_type> m_work;
    std::thread m_thread;
};

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_STORE_THREAD_HPP */
