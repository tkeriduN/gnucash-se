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
     *  database itself failed (which is logged). */
    template <typename Task, typename Then>
    void ask (Task task, Then then)
    {
        boost::asio::post (
            m_io, [this, task = std::move (task), then = std::move (then)] () mutable
            {
                using Value = std::invoke_result_t<Task&, Store&>;
                std::optional<Value> value;
                try
                {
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
     *  for what is noted along the way. */
    template <typename Task>
    void note (Task task)
    {
        boost::asio::post (m_io, [this, task = std::move (task)] () mutable
                           {
                               try
                               {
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
