// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file main.cpp
 *  @brief gcse-server, the book host: one company's books over HTTP.
 *
 *      gcse-server create --name NAME [...]
 *      gcse-server serve --listen unix:PATH | 127.0.0.1:PORT [...]
 *      gcse-server routes [--json]
 *
 *  Where the books are stored is given in the environment variable
 *  GCSE_STORAGE_URI or in a file, since the address of a database holds
 *  a password and a command line is there for all to read.
 *  Design: docs/design/08-book-host-and-api.md, section 4.6.
 */

#include "catalog.hpp"
#include "gcse-http.hpp"
#include "json-io.hpp"
#include "pdf.hpp"
#include "process.hpp"
#include "server.hpp"

#include <bank.hpp>
#include <invoicing.hpp>
#include <log.hpp>
#include <secret.hpp>
#include <static.hpp>

#include <boost/json.hpp>
#include <boost/program_options.hpp>

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace po = boost::program_options;
namespace json = boost::json;
using namespace gcse::http;

namespace
{

/* How the process ends. */
enum Exit
{
    exit_ok = 0,
    exit_failed = 1,
    exit_usage = 2,
    exit_reload = 3,  /* The company has to be loaded again: start me again. */
    exit_locked = 4,  /* Another process has the company. */
    exit_storage = 5, /* The storage is missing, exists already or is not ours. */
    exit_listen = 6,
};

const char* usage_text {
    "gcse-server, the book host of GnuCash SE: one company's books over HTTP.\n"
    "\n"
    "  gcse-server create --name NAME [--organisation-number NUMBER]\n"
    "                     [--currency SEK] [--fiscal-year-start MM-DD]\n"
    "                     [--chart ID] [--legal-form limited-company|sole-trader]\n"
    "                     [--language sv] [--timezone Europe/Stockholm]\n"
    "  gcse-server serve  --listen unix:PATH | 127.0.0.1:PORT\n"
    "                     [--connection-file FILE] [--user NAME] [--role ROLE]\n"
    "                     [--trust-headers] [--break-lock] [--web-root DIRECTORY]\n"
    "                     [--documents DIRECTORY] [--max-document-size BYTES]\n"
    "                     [--typst PROGRAM] [--pdf-jobs 1] [--pdf-lines 10000]\n"
    "                     [--pdf-work DIRECTORY]\n"
    "                     [--language sv] [--timezone Europe/Stockholm]\n"
    "  gcse-server routes [--json]\n"
    "  gcse-server catalog [--json] [--data-dir DIRECTORY] [--typst PROGRAM]\n"
    "  gcse-server info   [--documents DIRECTORY]\n"
    "                     [--language sv] [--timezone Europe/Stockholm]\n"
    "\n"
    "Where the books are stored: the environment variable GCSE_STORAGE_URI,\n"
    "or --storage-uri-file FILE, or --storage URI for an address without a\n"
    "password (sqlite3:///PATH, xml:///PATH, postgres://USER@HOST/DATABASE).\n"
    "\n"
    "With --chart the company starts with the chart of accounts of a\n"
    "template: bas-2026-ab-k2, bas-2026-ef or bas-2026. Without it the chart\n"
    "is empty. The templates are listed in charts.json in the directory of\n"
    "data files, share/gnucash/se (--data-dir says otherwise).\n"
    "\n"
    "The reports are made into PDFs by Typst (typst.app), 0.15 or later: the\n"
    "program that --typst names, else the one that was installed with this\n"
    "program, else typst in PATH. Without it everything\n"
    "but the PDFs works. --pdf-jobs is how many are made at the same time,\n"
    "--pdf-lines the most lines of one report, and --pdf-work a directory that\n"
    "the book host makes for the files it gives Typst (otherwise one beside\n"
    "the connection file or the socket).\n"
    "\n"
    "With --web-root the web client in that directory is served, and a browser\n"
    "gets a session for a one-time code: \"gcse open\" gives one.\n"
    "\n"
    "It ends with 0, or: 1 failure, 2 wrong use, 3 the company has to be\n"
    "loaded again (start it again), 4 the company is locked by another\n"
    "process, 5 the storage is missing, exists already or is not a GnuCash SE\n"
    "company, 6 cannot listen.\n"};

int
wrong_use (const std::string& what)
{
    std::cerr << "gcse-server: " << what << "\n\n" << usage_text;
    return exit_usage;
}

/* A line of the log: JSON, as the lines about the requests are. */
void
log_line (json::object entry)
{
    log_event (std::move (entry));
}

int
exit_for (const gcse::Error& error)
{
    if (error.code == "storage.locked")
        return exit_locked;
    if (error.code.rfind ("storage.", 0) == 0 ||
        error.code == "company.not-gnucash-se")
        return exit_storage;
    return exit_failed;
}

/* Why the program ends without having done what it was asked: a line
 * of the log, for a person and for the program that started this one,
 * and the code to end with. */
int
failed (const gcse::Error& error)
{
    log_line ({{"event", "error"}, {"code", error.code}, {"detail", error.message}});
    return exit_for (error);
}

/* Whether the address carries a password: scheme://user:password@host. */
bool
has_password (const std::string& uri)
{
    auto scheme {uri.find ("://")};
    if (scheme == std::string::npos)
        return false;
    auto rest {uri.substr (scheme + 3)};
    auto authority {rest.substr (0, rest.find ('/'))};
    auto at {authority.rfind ('@')};
    return at != std::string::npos &&
        authority.substr (0, at).find (':') != std::string::npos;
}

void
add_storage_options (po::options_description& options)
{
    options.add_options ()
        ("storage", po::value<std::string> (), "")
        ("storage-uri-file", po::value<std::string> (), "")
        ("language", po::value<std::string> ()->default_value ("sv"), "")
        ("timezone", po::value<std::string> ()->default_value ("Europe/Stockholm"),
         "")
        ("data-dir", po::value<std::string> (), "");
}

/* Where what comes with the program as data is: --data-dir, or where the
 * program is installed (or built). */
std::string
data_directory_of (const po::variables_map& given)
{
    return given.count ("data-dir") ? given["data-dir"].as<std::string> ()
                                    : gcse::data_directory () + "/se";
}

std::expected<std::shared_ptr<const Catalog>, std::string>
load_catalog (const po::variables_map& given)
{
    return Catalog::load (data_directory_of (given));
}

/* Typst, as --typst names it, as it came with this program, or as it is
 * found in PATH. */
std::expected<gcse::pdf::Program, std::string>
find_typst (const po::variables_map& given)
{
    return gcse::pdf::find_program (
        given.count ("typst") ? given["typst"].as<std::string> ()
                              : gcse::installed ("libexec/gnucash-se/typst"));
}

/* The description of the API: the one that was installed with this
 * program, and for a program that is run where it was built the one of
 * the source tree. */
std::string
openapi_file ()
{
    auto with_the_program {gcse::installed ("share/gnucash-se/api/openapi.yaml")};
    return with_the_program.empty () ? GCSE_OPENAPI_FILE : with_the_program;
}

/* Where the books are; an error text for the user if that is not said
 * in a way that is taken. */
std::expected<std::string, std::string>
storage_uri (const po::variables_map& given)
{
    if (given.count ("storage") && given.count ("storage-uri-file"))
        return std::unexpected ("--storage and --storage-uri-file are two answers "
                                "to one question.");
    if (given.count ("storage-uri-file"))
    {
        std::ifstream file {given["storage-uri-file"].as<std::string> ()};
        std::string uri;
        if (!file || !std::getline (file, uri) || uri.empty ())
            return std::unexpected ("The file of --storage-uri-file cannot be read.");
        return uri;
    }
    if (given.count ("storage"))
    {
        auto uri {given["storage"].as<std::string> ()};
        if (has_password (uri))
            return std::unexpected (
                "An address with a password is not taken on the command line, "
                "where every user of the machine can read it. Use "
                "GCSE_STORAGE_URI or --storage-uri-file.");
        return uri;
    }
    if (auto uri {std::getenv ("GCSE_STORAGE_URI")}; uri && *uri)
    {
        std::string address {uri};
        /* The address may carry a password. Once it is read it is wiped
         * from where the process was given it, which is what
         * /proc/PID/environ shows, and is not passed on to anything
         * this process starts. */
        std::fill (uri, uri + address.size (), '\0');
        ::unsetenv ("GCSE_STORAGE_URI");
        return address;
    }
    return std::unexpected ("Where the books are stored is not said.");
}

std::optional<po::variables_map>
parse (int argc, char** argv, const po::options_description& options,
       std::string& problem)
{
    po::variables_map given;
    try
    {
        po::store (po::command_line_parser (argc, argv).options (options).run (),
                   given);
        po::notify (given);
    }
    catch (const po::error& error)
    {
        problem = error.what ();
        return std::nullopt;
    }
    return given;
}

/* --- routes ----------------------------------------------------------- */

int
routes (int argc, char** argv)
{
    po::options_description options;
    options.add_options () ("json", "");
    std::string problem;
    auto given {parse (argc, argv, options, problem)};
    if (!given)
        return wrong_use (problem);
    if (given->count ("json"))
    {
        json::array all;
        for (const auto& route : App::routes ())
            all.push_back (json::object {
                {"method", route.method},
                {"path", route.path},
                {"operation", route.operation},
                {"permission", route.permission},
                {"if_match", route.if_match},
                {"idempotency_key", route.idempotency_key}});
        std::cout << json::serialize (all) << std::endl;
        return exit_ok;
    }
    for (const auto& route : App::routes ())
        std::printf ("%-7s %-58s %-20s %s\n", route.method.c_str (),
                     route.path.c_str (), route.operation.c_str (),
                     route.permission.c_str ());
    return exit_ok;
}

/* --- catalog ---------------------------------------------------------- */

json::object
texts_json (const Texts& texts)
{
    json::object out;
    for (const auto& [language, text] : texts)
        out[language] = text;
    return out;
}

/* What comes with the program as data, for a program that has none of
 * the engine in it and so cannot read and check the files itself: the
 * gateway asks once, when it starts. */
int
catalog (int argc, char** argv)
{
    po::options_description options;
    options.add_options () ("json", "") ("data-dir", po::value<std::string> (), "")
        ("typst", po::value<std::string> (), "");
    std::string problem;
    auto given {parse (argc, argv, options, problem)};
    if (!given)
        return wrong_use (problem);
    auto loaded {load_catalog (*given)};
    if (!loaded)
        return failed ({"catalog.invalid", loaded.error (), ""});
    const auto& all {**loaded};
    /* Whether the reports can be had as PDF: a book host that is started
     * the same way finds the same Typst and the same templates. */
    auto typst {find_typst (*given)};
    auto templates {data_directory_of (*given) + "/pdf"};
    std::string no_pdf;
    if (!typst)
        no_pdf = typst.error ();
    else if (std::error_code failure;
             !std::filesystem::is_regular_file (templates + "/base.typ", failure))
        no_pdf = "The templates of the reports are not in " + templates + ".";
    if (given->count ("json"))
    {
        json::object pdf {{"available", no_pdf.empty ()}};
        if (no_pdf.empty ())
            pdf["typst"] = typst->version;
        else
            pdf["detail"] = no_pdf;
        json::array charts;
        for (const auto& chart : all.charts ())
            charts.push_back (json::object {
                {"id", chart.source.id},
                {"title", texts_json (chart.title)},
                {"description", texts_json (chart.description)},
                {"report_layout", chart.source.report_layout},
                {"begin_with", chart.to_begin_with}});
        json::array layouts;
        for (const auto& layout : all.layouts ())
            layouts.push_back (json::object {{"id", layout.layout.id},
                                             {"title", texts_json (layout.title)}});
        std::cout << json::serialize (json::object {
                         {"charts", std::move (charts)},
                         {"layouts", std::move (layouts)},
                         {"pdf", std::move (pdf)}})
                  << std::endl;
        return exit_ok;
    }
    for (const auto& chart : all.charts ())
        std::printf ("chart   %-18s %s\n", chart.source.id.c_str (),
                     in_language (chart.title, "en").c_str ());
    for (const auto& layout : all.layouts ())
        std::printf ("layout  %-18s %s\n", layout.layout.id.c_str (),
                     in_language (layout.title, "en").c_str ());
    if (no_pdf.empty ())
        std::printf ("pdf     Typst %s\n", typst->version.c_str ());
    else
        std::printf ("pdf     none: %s\n", no_pdf.c_str ());
    return exit_ok;
}

/* --- create ----------------------------------------------------------- */

int
create (int argc, char** argv)
{
    po::options_description options;
    add_storage_options (options);
    options.add_options ()
        ("name", po::value<std::string> (), "")
        ("organisation-number", po::value<std::string> ()->default_value (""), "")
        ("currency", po::value<std::string> ()->default_value ("SEK"), "")
        ("fiscal-year-start", po::value<std::string> ()->default_value ("01-01"), "")
        ("chart", po::value<std::string> (), "")
        ("legal-form", po::value<std::string> ()->default_value (""), "");
    std::string problem;
    auto given {parse (argc, argv, options, problem)};
    if (!given)
        return wrong_use (problem);
    if (!given->count ("name"))
        return wrong_use ("The company needs a name: --name.");
    auto uri {storage_uri (*given)};
    if (!uri)
        return wrong_use (uri.error ());

    gcse::NewCompany company;
    company.name = (*given)["name"].as<std::string> ();
    company.organisation_number = (*given)["organisation-number"].as<std::string> ();
    company.currency = (*given)["currency"].as<std::string> ();
    company.legal_form = (*given)["legal-form"].as<std::string> ();
    company.language = (*given)["language"].as<std::string> ();
    auto start {(*given)["fiscal-year-start"].as<std::string> ()};
    if (start.size () != 5 || start[2] != '-' ||
        start.find_first_not_of ("0123456789-") != std::string::npos)
        return wrong_use ("--fiscal-year-start is a month and a day: MM-DD.");
    company.fiscal_year_start_month = std::stoi (start.substr (0, 2));
    company.fiscal_year_start_day = std::stoi (start.substr (3, 2));
    if (given->count ("chart"))
    {
        auto catalog {load_catalog (*given)};
        if (!catalog)
            return failed ({"catalog.invalid", catalog.error (), ""});
        auto wanted {(*given)["chart"].as<std::string> ()};
        auto chart {(*catalog)->chart (wanted)};
        if (!chart)
        {
            std::string known;
            for (const auto& one : (*catalog)->charts ())
                known += (known.empty () ? "" : ", ") + one.source.id;
            return wrong_use ("There is no chart of accounts \"" + wanted +
                              "\" to start from. There is: " +
                              (known.empty () ? "none" : known) + ".");
        }
        company.chart = chart->source;
    }

    auto ready {gcse::init_process (
        {company.language, (*given)["timezone"].as<std::string> ()})};
    if (!ready)
        return failed (ready.error ());
    auto created {gcse::Company::create (*uri, company)};
    if (!created)
        return failed (created.error ());
    auto info {(*created)->info ()};
    if (!info)
        return failed (info.error ());
    std::cout << json::serialize (to_json (*info)) << std::endl;
    return exit_ok;
}

/* --- info ------------------------------------------------------------- */

/* Which company the books at the address are: for a program that takes a
 * company in whose books exist, and has none of the engine in it. The
 * books are opened as a book host opens them, so they must not be open
 * anywhere else.
 *
 * With --documents the files of the supporting documents that are to be in
 * that directory are read through as well, and the answer has how many
 * there are to be, how many are not there and how many are not what they
 * were. */
int
info (int argc, char** argv)
{
    po::options_description options;
    add_storage_options (options);
    options.add_options () ("documents", po::value<std::string> (), "");
    std::string problem;
    auto given {parse (argc, argv, options, problem)};
    if (!given)
        return wrong_use (problem);
    auto uri {storage_uri (*given)};
    if (!uri)
        return wrong_use (uri.error ());
    auto ready {gcse::init_process ({(*given)["language"].as<std::string> (),
                                     (*given)["timezone"].as<std::string> ()})};
    if (!ready)
        return failed (ready.error ());
    auto opened {gcse::Company::open (*uri)};
    if (!opened)
        return failed (opened.error ());
    auto company {(*opened)->info ()};
    if (!company)
        return failed (company.error ());
    auto out = to_json (*company);
    if (given->count ("documents"))
    {
        const gcse::DocumentFiles files {(*given)["documents"].as<std::string> ()};
        auto listed {(*opened)->document_list ()};
        if (!listed)
            return failed (listed.error ());
        int64_t missing = 0;
        int64_t changed = 0;
        for (const auto& one : *listed)
            if (auto whole {files.check (one.file.sha256)}; !whole)
                ++(whole.error () == gcse::FileFault::Missing ? missing : changed);
        out["documents"] = json::object {{"files", listed->size ()},
                                         {"missing", missing},
                                         {"changed", changed}};
    }
    std::cout << json::serialize (out) << std::endl;
    return exit_ok;
}

/* --- serve ------------------------------------------------------------ */

struct RemoveAtExit
{
    std::string path;
    ~RemoveAtExit ()
    {
        if (!path.empty ())
            ::unlink (path.c_str ());
    }
};

int
serve (int argc, char** argv)
{
    po::options_description options;
    add_storage_options (options);
    options.add_options ()
        ("listen", po::value<std::string> (), "")
        ("trust-headers", "")
        ("connection-file", po::value<std::string> (), "")
        ("user", po::value<std::string> ()->default_value ("local"), "")
        ("role", po::value<std::string> ()->default_value ("administrator"), "")
        ("break-lock", "")
        ("web-root", po::value<std::string> (), "")
        ("openapi", po::value<std::string> ()->default_value (openapi_file ()), "")
        ("heartbeat", po::value<int> ()->default_value (25), "")
        ("documents", po::value<std::string> (), "")
        ("max-document-size", po::value<size_t> ()->default_value (25 * 1024 * 1024), "")
        ("typst", po::value<std::string> (), "")
        ("pdf-jobs", po::value<int> ()->default_value (1), "")
        ("pdf-lines", po::value<size_t> ()->default_value (10'000), "")
        ("pdf-work", po::value<std::string> (), "")
        /* For tests: how long one PDF may take, in milliseconds. */
        ("pdf-timeout", po::value<int> ()->default_value (60'000), "")
        ("quiet", "");
    std::string problem;
    auto given {parse (argc, argv, options, problem)};
    if (!given)
        return wrong_use (problem);
    auto option {[&] (const char* name)
                 { return (*given)[name].as<std::string> (); }};

    if (!given->count ("listen"))
        return wrong_use ("Where to listen is not said: --listen.");
    auto where {parse_listen (option ("listen"))};
    if (!where)
        return wrong_use ("--listen takes unix:PATH or 127.0.0.1:PORT; the book "
                          "host listens on this machine alone.");
    Config config;
    config.trust_headers = given->count ("trust-headers") > 0;
    if (config.trust_headers && !where->unix_socket)
        return wrong_use ("--trust-headers is for a Unix socket: over TCP any "
                          "program on the machine could say that it is anyone.");
    if (given->count ("web-root") && (where->unix_socket || config.trust_headers))
        return wrong_use ("--web-root is for a book host on its own, on "
                          "127.0.0.1: behind the gateway, the gateway serves "
                          "the web client and holds the sessions.");
    auto role {parse_role (option ("role"))};
    if (!role)
        return wrong_use ("--role is administrator, accountant, clerk or reader.");
    config.user = option ("user");
    config.role = *role;
    config.openapi_file = option ("openapi");
    config.language = option ("language");
    auto catalog {load_catalog (*given)};
    if (!catalog)
        return failed ({"catalog.invalid", catalog.error (), ""});
    config.catalog = *catalog;
    if (config.user.empty ())
        return wrong_use ("--user is empty.");
    if (!config.trust_headers && !given->count ("connection-file"))
        return wrong_use ("--connection-file says where the token is written "
                          "that callers show; without it nobody could call.");
    auto heartbeat {(*given)["heartbeat"].as<int> ()};
    if (heartbeat < 1 || heartbeat > 3600)
        return wrong_use ("--heartbeat is a number of seconds.");
    auto uri {storage_uri (*given)};
    if (!uri)
        return wrong_use (uri.error ());

    /* The files of the supporting documents: where it is said, or beside
     * a book that is a file. */
    std::string documents;
    if (given->count ("documents"))
        documents = option ("documents");
    else if (const std::string sqlite {"sqlite3://"}; uri->rfind (sqlite, 0) == 0)
        documents = uri->substr (sqlite.size ()) + ".documents";
    if (!documents.empty ())
        config.documents = std::make_shared<gcse::DocumentFiles> (documents);
    /* What the books are kept in, for the system documentation. */
    config.storage = uri->rfind ("sqlite3://", 0) == 0 ? "sqlite"
        : uri->rfind ("postgres://", 0) == 0 ? "postgres"
        : uri->rfind ("xml://", 0) == 0 || uri->rfind ("file://", 0) == 0 ? "xml"
        : "";
    config.max_document = (*given)["max-document-size"].as<size_t> ();
    if (config.max_document < 1 || config.max_document > 1024UL * 1024 * 1024)
        return wrong_use ("--max-document-size is a number of bytes, at most a "
                          "gigabyte.");

    auto pdf_jobs {(*given)["pdf-jobs"].as<int> ()};
    if (pdf_jobs < 1 || pdf_jobs > 16)
        return wrong_use ("--pdf-jobs is a number from 1 to 16.");
    config.pdf_lines = (*given)["pdf-lines"].as<size_t> ();
    if (config.pdf_lines < 1 || config.pdf_lines > 1'000'000)
        return wrong_use ("--pdf-lines is a number from 1 to 1000000.");
    auto pdf_timeout {(*given)["pdf-timeout"].as<int> ()};
    if (pdf_timeout < 1 || pdf_timeout > 3'600'000)
        return wrong_use ("--pdf-timeout is a number of milliseconds.");

    auto fail {[] (const gcse::Error& error) { return failed (error); }};
    auto ready {gcse::init_process ({option ("language"), option ("timezone")})};
    if (!ready)
        return fail (ready.error ());

    /* The web client, read once and for all: what is wrong with it is
     * said now, not to the first one who opens it. */
    if (given->count ("web-root"))
    {
        auto web {StaticFiles::load (option ("web-root"))};
        if (!web)
            return fail ({"web-root.invalid", web.error (), ""});
        config.web = *web;
        config.web_sessions = true;
    }

    Limits limits;
    limits.heartbeat = std::chrono::seconds {heartbeat};
    limits.log = !given->count ("quiet");
    limits.pdf_jobs = pdf_jobs;

    /* The PDFs: with Typst, if it is there. A book host without it does
     * everything else, and says in its log why it makes none. */
    std::shared_ptr<gcse::pdf::Renderer> renderer;
    {
        std::string why;
        if (auto typst {find_typst (*given)}; !typst)
            why = typst.error ();
        else
        {
            gcse::pdf::Settings settings;
            settings.program = typst->path;
            settings.templates = data_directory_of (*given) + "/pdf";
            settings.fonts = settings.templates + "/fonts";
            /* Beside what this book host has for itself already, under a
             * name that is the same each time: what a host that was killed
             * left is taken away by the next one. */
            settings.work = given->count ("pdf-work")
                                ? option ("pdf-work")
                                : (given->count ("connection-file")
                                       ? option ("connection-file")
                                       : where->path) + ".pdf-work";
            settings.longest = std::chrono::milliseconds {pdf_timeout};
            settings.lines = config.pdf_lines;
            auto made {gcse::pdf::Renderer::make (std::move (settings))};
            if (made)
                renderer = std::move (*made);
            else
                why = made.error ();
            if (renderer && limits.log)
                log_line ({{"event", "pdf"}, {"typst", typst->version}});
        }
        if (!renderer && limits.log)
            log_line ({{"event", "pdf-unavailable"}, {"detail", why}});
        config.pdf = renderer;
    }
    limits.large_body = config.max_document;
    limits.large_bodies = std::max (limits.large_bodies, config.max_document);

    /* The order matters at the end: the server's thread uses the
     * application, so the server goes first. */
    std::optional<App> app;
    RemoveAtExit connection_file;
    Server server {limits};
    auto address {server.listen (*where)};
    if (!address)
    {
        log_line ({{"event", "error"},
                   {"code", "listen.failed"},
                   {"detail", address.error ()}});
        return exit_listen;
    }
    auto url {where->unix_socket ? "unix:" + *address : "http://" + *address};
    if (!where->unix_socket)
        config.authority = *address;
    if (!config.trust_headers)
    {
        /* 256 bits from the system. */
        config.token = secret_hex (32);
        if (config.token.empty ())
            return fail ({"token.failed", "The system gave no random numbers.", ""});
    }
    if (given->count ("connection-file"))
    {
        json::object connection {{"url", url}};
        if (!config.token.empty ())
            connection["token"] = config.token;
        if (!write_private (option ("connection-file"),
                            json::serialize (connection) + "\n"))
            return fail ({"connection-file.failed",
                          "The connection file cannot be written.", ""});
        connection_file.path = option ("connection-file");
    }
    app.emplace (config);
    /* Answering starts before the company is read, so that a caller is
     * told that it is being loaded instead of being left waiting. */
    server.start (*app);
    if (limits.log)
        log_line ({{"event", "listening"}, {"url", url}});

    gcse::OpenOptions how;
    how.break_lock = given->count ("break-lock") > 0;
    how.documents = documents;
    auto opened {gcse::Company::open (*uri, how)};
    if (!opened)
        return fail (opened.error ());
    auto info {(*opened)->info ()};
    if (!info)
        return fail (info.error ());
    if (config.catalog)
    {
        if (auto rules {config.catalog->invoicing ()})
            (*opened)->invoicing ().set_rules (*rules);
        /* What goes with each chart: a company has the accounts and the
         * rules of the chart that it has on the day (design 19). */
        (*opened)->invoicing ().set_rules_of_charts (
            config.catalog->invoicing_by_id ());
        (*opened)->set_charts (config.catalog->chart_facts ());
        (*opened)->bank ().set_formats (config.catalog->bank_formats ());
        (*opened)->bank ().set_matching (config.catalog->bank_matching ());
    }
    /* What the first caller would otherwise wait for. */
    (*opened)->warm ();
    app->set_company (info->id);
    /* For whoever started the book host: it is ready. Never the token. */
    std::cout << json::serialize (json::object {
                     {"event", "ready"},
                     {"url", url},
                     {"company", info->id},
                     {"epoch", app->journal ().epoch ()}})
              << std::endl;

    auto code {server.run (**opened)};
    /* Closing the company saves nothing new, and lets go of its lock. */
    opened->reset ();
    if (limits.log)
        log_line ({{"event", "stopped"}, {"code", code}});
    return code;
}

} // namespace

int
main (int argc, char** argv)
{
    std::string command {argc > 1 ? argv[1] : ""};
    /* What this process makes is a company's books, a token, a socket:
     * for the user it runs as, and nobody else. */
    ::umask (0077);
    /* And what it holds in memory is not read by another process of that
     * user: the other companies' book hosts run as the same one. */
    gcse::keep_to_itself ();
    if (command == "--help" || command == "-h" || command == "help")
    {
        std::cout << usage_text;
        return exit_ok;
    }
    if (command == "--version")
    {
        std::cout << "gcse-server (GnuCash SE) " << GCSE_VERSION << "\n";
        return exit_ok;
    }
    /* The command is argv[0] of its own options. */
    if (command == "routes")
        return routes (argc - 1, argv + 1);
    if (command == "catalog")
        return catalog (argc - 1, argv + 1);
    if (command == "info")
        return info (argc - 1, argv + 1);
    if (command == "create")
        return create (argc - 1, argv + 1);
    if (command == "serve")
        return serve (argc - 1, argv + 1);
    return wrong_use (command.empty () ? "No command is given."
                                       : "There is no command " + command + ".");
}
