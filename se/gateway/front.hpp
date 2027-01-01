// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file front.hpp
 *  @brief What the gateway does with a request: says who the caller is,
 *  answers what is its own to answer (who you are, which companies you
 *  reach, the files of the web client), and passes the rest on to the
 *  company's book host with the caller's name and role.
 *  Design: docs/design/11-gateway.md, sections 5 and 7.
 */

#ifndef GCSE_GATEWAY_FRONT_HPP
#define GCSE_GATEWAY_FRONT_HPP

#include "config.hpp"
#include "store-thread.hpp"
#include "supervisor.hpp"
#include "upstream.hpp"

#include <static.hpp>
#include <transport.hpp>

#include <chrono>
#include <functional>
#include <memory>
#include <string>

namespace gcse::gateway
{

struct FrontSettings
{
    Config config;
    std::string listen_authority; ///< "127.0.0.1:PORT", as it is listened on.
    std::string version;
    std::string openapi_file;     ///< se/api/openapi.yaml, to serve it.
    std::string source_url = "https://github.com/tkeriduN/gnucash-se";
    /** What gcse-server says of its catalog ("catalog --json"). */
    std::string catalog;
    /** The files of the web client; none if there are none to serve. */
    std::shared_ptr<const gcse::http::StaticFiles> web;
    /** At most so many requests at a time to one company's book host,
     *  and so many streams of events: below what the book host takes. */
    size_t requests_per_company = 128;
    size_t streams_per_company = 240;
    /** A browser that is signed in listens to at most so many streams. */
    size_t streams_per_session = 16;
    /** The key that the values against requests from other sites are
     *  derived with: Store::secret ("csrf"). */
    std::string csrf_key;
    /** How often the streams that are open are looked over: whether what
     *  each was opened with is still good. */
    std::chrono::milliseconds sweep {5000};
    /** How often what the companies store is measured (design 24, section
     *  3.1), besides when the gateway starts and when a file is taken. */
    std::chrono::seconds measure {600};
    UpstreamLimits upstream;
    /** On a person's own machine (profile = local): what the program that
     *  started the gateway shows to be given a one-time code for a
     *  browser, and what ends the gateway. Design 23, section 3. */
    std::string local_secret;
    std::function<void ()> quit;
};

class Front
{
public:
    Front (boost::asio::io_context& net, FrontSettings settings, StoreThread& store,
           Supervisor& supervisor);
    ~Front ();
    Front (const Front&) = delete;
    Front& operator= (const Front&) = delete;

    /** A request that the transport has read. Network thread. */
    void handle (std::shared_ptr<gcse::http::Exchange> exchange);

    /** Close the streams of events: the gateway is stopping. */
    void stop ();

    struct Impl; ///< Known to front.cpp alone.

private:
    std::shared_ptr<Impl> m_impl;
};

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_FRONT_HPP */
