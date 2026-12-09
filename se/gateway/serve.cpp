// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file serve.cpp
 *  @brief "gcse-gateway serve": the gateway as a running program. It
 *  takes the data directory for itself, starts a book host for every
 *  company and keeps them running until it is told to stop.
 *  Design: docs/design/11-gateway.md, section 6.
 */

#include "commands.hpp"

#include "companies.hpp"
#include "config.hpp"
#include "store.hpp"
#include "supervisor.hpp"

#include <log.hpp>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/signal_set.hpp>
#include <boost/json.hpp>
#include <boost/program_options.hpp>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <csignal>
#include <cstdlib>
#include <iostream>

namespace asio = boost::asio;
namespace json = boost::json;
namespace po = boost::program_options;
using gcse::http::log_event;

namespace gcse::gateway
{

namespace
{

int
stopped_by (const Failure& failure, int code = exit_failed)
{
    log_event ({{"event", "error"}, {"code", failure.code}, {"detail", failure.detail}});
    return code;
}

} // namespace

int
command_serve (int argc, char** argv)
{
    po::options_description options;
    options.add_options () ("config", po::value<std::string> (), "") ("quiet", "");
    po::variables_map given;
    try
    {
        po::store (po::command_line_parser (argc, argv).options (options).run (),
                   given);
        po::notify (given);
    }
    catch (const po::error& error)
    {
        std::cerr << "gcse-gateway: " << error.what () << "\n"
                  << "Try: gcse-gateway --help\n";
        return exit_usage;
    }
    std::string path;
    if (given.count ("config"))
        path = given["config"].as<std::string> ();
    else if (auto named {std::getenv ("GCSE_GATEWAY_CONFIG")}; named && *named)
        path = named;
    else
        return stopped_by ({"config.missing",
                            "Where the settings are is not said: --config FILE, or "
                            "GCSE_GATEWAY_CONFIG.",
                            ""});
    auto config {load_config (path)};
    if (!config)
        return stopped_by (config.error ());
    bool quiet {given.count ("quiet") != 0};

    /* The directories are the ones that "init" made, and still nobody
     * else's: the sockets below them are how the book hosts are reached. */
    auto companies_dir {config->data_dir + "/companies"};
    auto run_dir {config->data_dir + "/run"};
    for (const auto& directory : {config->data_dir, companies_dir, run_dir})
        if (auto checked {private_directory (directory, false)}; !checked)
            return stopped_by (checked.error ());
    /* A socket's address has room for about a hundred bytes. */
    if (run_dir.size () + sizeof "/0123456789ab.sock" > 100)
        return stopped_by ({"data-dir.failed",
                            "The data directory has too long a path for the "
                            "sockets of the book hosts: " + run_dir,
                            ""});

    /* One gateway for a data directory: two would start two book hosts
     * for every company. */
    auto lock {::open ((config->data_dir + "/gateway.lock").c_str (),
                       O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600)};
    if (lock < 0 || ::flock (lock, LOCK_EX | LOCK_NB) != 0)
        return stopped_by ({"gateway.running",
                            "Another gateway runs on " + config->data_dir + ".", ""},
                           exit_locked);

    auto opened {Store::open (config->control_database ())};
    if (!opened)
        return stopped_by (opened.error ());
    auto& store {**opened};

    asio::io_context net {1};
    auto work {asio::make_work_guard (net)};
    /* A client or a book host that has gone away is an error on a write,
     * not a signal. */
    std::signal (SIGPIPE, SIG_IGN);

    SupervisorSettings settings;
    settings.server_binary = config->server_binary;
    settings.companies_dir = companies_dir;
    settings.run_dir = run_dir;
    settings.loading_at_once = static_cast<size_t> (config->book_hosts.loading_at_once);
    settings.start_timeout = std::chrono::milliseconds {config->book_hosts.start_timeout};
    settings.stop_timeout = std::chrono::milliseconds {config->book_hosts.stop_timeout};
    settings.first_backoff = std::chrono::milliseconds {config->book_hosts.first_backoff};
    settings.log = !quiet;
    SupervisorEvents events;
    events.clean_stop = [&store] (const std::string& id, bool clean)
    { store.set_clean_stop (id, clean); };
    events.loaded = [&store] (const std::string& id, int64_t milliseconds)
    { store.set_load_time (id, milliseconds); };
    Supervisor supervisor {net, settings, events};

    size_t started = 0;
    for (const auto& company : store.companies ())
    {
        if (company.state != "active")
            continue;
        supervisor.add ({company.id, company.slug, company.language,
                         company.timezone, storage_uri (*config, company),
                         company.clean_stop});
        ++started;
    }

    asio::signal_set signals {net, SIGINT, SIGTERM};
    signals.async_wait (
        [&] (boost::system::error_code failure, int)
        {
            if (failure)
                return;
            if (!quiet)
                log_event ({{"event", "stopping"}});
            supervisor.stop ([&] { work.reset (); });
        });

    /* For the program that started this one: the gateway runs. */
    std::cout << json::serialize (json::object {
                     {"event", "ready"},
                     {"companies", static_cast<int64_t> (started)}})
              << std::endl;
    try
    {
        net.run ();
    }
    catch (const std::exception& error)
    {
        return stopped_by ({"store.failed", error.what (), ""});
    }
    return exit_ok;
}

} // namespace gcse::gateway
