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
#include "front.hpp"
#include "process.hpp"
#include "secrets.hpp"
#include "store-thread.hpp"
#include "store.hpp"
#include "supervisor.hpp"

#include <log.hpp>
#include <static.hpp>
#include <transport.hpp>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/signal_set.hpp>
#include <boost/json.hpp>
#include <boost/program_options.hpp>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <thread>

#include <csignal>
#include <cstdlib>
#include <functional>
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
    /* A program that only looks whether a gateway runs (gcse-desktop) holds
     * the lock for an instant: that is not another gateway. */
    bool locked {lock >= 0 && ::flock (lock, LOCK_EX | LOCK_NB) == 0};
    for (int tries = 0; lock >= 0 && !locked && tries < 5; ++tries)
    {
        std::this_thread::sleep_for (std::chrono::milliseconds {50});
        locked = ::flock (lock, LOCK_EX | LOCK_NB) == 0;
    }
    if (!locked)
        return stopped_by ({"gateway.running",
                            "Another gateway runs on " + config->data_dir + ".", ""},
                           exit_locked);

    auto opened {Store::open (config->control_database ())};
    if (!opened)
        return stopped_by (opened.error ());
    auto& store {**opened};

    /* What the web client is and what comes with the book host as data,
     * read once. The gateway has none of the engine in it, so the second
     * is asked of the book host. */
    FrontSettings front_settings;
    front_settings.config = *config;
    front_settings.version = GCSE_VERSION;
    front_settings.openapi_file = config->openapi_file;
    if (front_settings.openapi_file.empty ())
        front_settings.openapi_file = gcse::installed ("share/gnucash-se/api/openapi.yaml");
    if (front_settings.openapi_file.empty ())
        front_settings.openapi_file = GCSE_OPENAPI_FILE;
    if (!config->web_root.empty ())
    {
        auto web {gcse::http::StaticFiles::load (config->web_root)};
        if (!web)
            return stopped_by ({"web-root.invalid", web.error (), ""});
        front_settings.web = *web;
    }
    auto catalog {read_catalog (*config)};
    if (!catalog)
        return stopped_by (catalog.error ());
    front_settings.catalog = *catalog;

    asio::io_context net {1};
    auto work {asio::make_work_guard (net)};
    auto where {gcse::http::parse_listen (config->listen, config->listen_on_network)};
    if (!where || where->unix_socket)
        return stopped_by ({"listen.invalid",
                            "listen is 127.0.0.1:PORT: what the network reaches "
                            "is a proxy with TLS in front. In a container it is "
                            "0.0.0.0:PORT with listen-on-network = yes.",
                            ""},
                           exit_usage);
    gcse::http::TransportLimits limits;
    limits.connections = 2048;
    limits.streams = 1024;
    /* A browser keeps a connection for the next request. */
    limits.read = std::chrono::seconds {75};
    limits.log = !quiet;
    /* On a person's own machine nobody else on it is let in: whose program
     * it is that connects is asked of the kernel (front.cpp). */
    limits.peer_user = config->local && config->local_mode.own_user_only;
    limits.large_body = config->max_document;
    limits.large_bodies = std::max (limits.large_bodies, config->max_document);
    /* A file that is asked for comes back through here whole. */
    front_settings.upstream.body =
        std::max (front_settings.upstream.body, config->max_document + 1024 * 1024);
    gcse::http::Listener listener {net, limits};
    /* Who sends a file, and whether they may, is settled before it is
     * read (front.cpp). */
    listener.leave_body (gcse::http::is_upload);
    auto address {listener.listen (*where)};
    if (!address && config->local)
    {
        /* On a person's own machine the port is the one of last time if
         * it is free, so that the browser knows the place again; if
         * something else has it, any port will do. */
        where->port = 0;
        address = listener.listen (*where);
    }
    if (!address)
        return stopped_by ({"listen.failed", address.error (), ""}, exit_listen);
    front_settings.listen_authority = *address;
    std::string local_file;
    if (config->local)
    {
        if (!store.user (config->local_mode.user))
            return stopped_by ({"local.user-missing",
                                "There is no user " + config->local_mode.user +
                                    ". Has \"gcse-gateway init\" been run with "
                                    "profile = local?",
                                ""});
        /* A window belongs to the run that let it in: what an earlier run
         * let in is not let in by this one, so that a cookie that went
         * astray while nothing ran is of no use. */
        store.end_local_sessions ();
        /* It is opened at the address that it listens on, whichever that
         * turned out to be. */
        front_settings.config.public_url = "http://" + *address;
        /* For the program that starts the gateway and opens a browser:
         * where the gateway is, and a secret of this run that it shows
         * to be given a code. Only this user reads the file. */
        front_settings.local_secret = random_hex (32);
        local_file = config->local_file ();
        auto text {json::serialize (json::object {
                       {"url", "http://" + *address},
                       {"pid", static_cast<int64_t> (::getpid ())},
                       {"secret", front_settings.local_secret}}) + "\n"};
        auto partial {local_file + ".new"};
        ::unlink (partial.c_str ());
        auto file {::open (partial.c_str (),
                           O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600)};
        bool written {file >= 0 &&
                      ::write (file, text.data (), text.size ()) ==
                          static_cast<ssize_t> (text.size ())};
        if (file >= 0)
            ::close (file);
        if (!written || ::rename (partial.c_str (), local_file.c_str ()) != 0)
            return stopped_by ({"data-dir.failed",
                                local_file + " cannot be written.", ""});
    }
    front_settings.csrf_key = store.secret ("csrf");

    /* What could not be put in the trash when a company was removed, in
     * each organisation. */
    {
        auto entered {store.organisation ()};
        for (const auto& organisation : store.organisations ())
        {
            store.enter (organisation.id);
            for (const auto& failure : finish_removals (*config, store))
                log_event ({{"event", "error"},
                            {"code", failure.code},
                            {"detail", failure.detail}});
        }
        store.enter (entered);
    }

    /* Read here, before the database is handed to its thread: from then
     * on this thread asks nothing of it. A connection is one thread's at a
     * time. */
    const auto hosted_companies {store.all_companies ()};

    /* The control database has a thread of its own: the network thread
     * never waits for the disk. */
    StoreThread store_thread {store, net};
    /* A client or a book host that has gone away is an error on a write,
     * not a signal. */
    std::signal (SIGPIPE, SIG_IGN);

    SupervisorSettings settings;
    settings.server_binary = config->server_binary;
    settings.companies_dir = companies_dir;
    settings.run_dir = run_dir;
    settings.max_document = config->max_document;
    settings.typst = config->pdf.typst;
    settings.pdf_jobs = config->pdf.jobs;
    settings.pdf_lines = config->pdf.lines;
    settings.loading_at_once = static_cast<size_t> (config->book_hosts.loading_at_once);
    settings.start_timeout = std::chrono::milliseconds {config->book_hosts.start_timeout};
    settings.stop_timeout = std::chrono::milliseconds {config->book_hosts.stop_timeout};
    settings.first_backoff = std::chrono::milliseconds {config->book_hosts.first_backoff};
    settings.on_demand = config->book_hosts.on_demand;
    settings.idle_stop = std::chrono::milliseconds {config->book_hosts.idle_stop};
    settings.most_running = static_cast<size_t> (config->book_hosts.most_running);
    settings.log = !quiet;
    SupervisorEvents events;
    events.starting = [&store_thread] (const std::string& id,
                                       std::function<void ()> then)
    {
        /* A control database that fails is in the log, and keeps no books
         * from being served. */
        store_thread.ask ([id] (Store& database)
                          {
                              database.set_clean_stop (id, false);
                              return true;
                          },
                          [then = std::move (then)] (std::optional<bool>)
                          { then (); });
    };
    events.clean_stop = [&store_thread] (const std::string& id)
    {
        store_thread.note ([id] (Store& database)
                           { database.set_clean_stop (id, true); });
    };
    events.loaded = [&store_thread] (const std::string& id, int64_t milliseconds)
    {
        store_thread.note ([id, milliseconds] (Store& database)
                           { database.set_load_time (id, milliseconds); });
    };
    Supervisor supervisor {net, settings, events};
    /* Set when the gateway is told to stop: by a signal, or on a person's
     * own machine by the page or by nobody having a window open. */
    std::function<void ()> stop;
    front_settings.quit = [&stop]
    {
        if (stop)
            stop ();
    };
    Front front {net, std::move (front_settings), store_thread, supervisor};
    listener.start ([&front] (std::shared_ptr<gcse::http::Exchange> exchange)
                    { front.handle (std::move (exchange)); });

    /* The companies of every organisation that lets anybody in: one that
     * is shut runs nothing. */
    size_t started = 0;
    for (const auto& hosted : hosted_companies)
    {
        const auto& company {hosted.company};
        if (hosted.suspended || company.state != "active")
            continue;
        supervisor.add ({company.id, company.slug, company.language,
                         company.timezone, storage_uri (*config, company),
                         company.clean_stop});
        ++started;
    }

    asio::signal_set signals {net, SIGINT, SIGTERM};
    bool stopping {false};
    stop = [&]
    {
        if (stopping)
            return;
        stopping = true;
        if (!quiet)
            log_event ({{"event", "stopping"}});
        /* Where the gateway was is not where the next one will be. */
        if (!local_file.empty ())
            ::unlink (local_file.c_str ());
        /* Nothing new is taken; what is under way gets to finish; then
         * the book hosts are stopped, and last the gateway itself. */
        signals.cancel ();
        front.stop ();
        listener.stop ([&] { supervisor.stop ([&] { work.reset (); }); });
    };
    signals.async_wait (
        [&] (boost::system::error_code failure, int)
        {
            if (!failure)
                stop ();
        });

    /* For the program that started this one: the gateway runs. */
    std::cout << json::serialize (json::object {
                     {"event", "ready"},
                     {"url", "http://" + *address},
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
