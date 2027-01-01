// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file main.cpp
 *  @brief gcse-gateway: the program in front of the book hosts.
 *
 *  Design: docs/design/11-gateway.md. The gateway is what the network
 *  reaches. It links nothing of the engine: a company's books are only ever
 *  touched by that company's book host, which the gateway starts and
 *  speaks to over a socket of its own.
 */

#include "process.hpp"
#include "commands.hpp"
#include "mail.hpp"
#include "secrets.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include <curl/curl.h>
#include <libpq-fe.h>
#include <sodium.h>
#include <sqlite3.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace gcse::gateway;

namespace
{

const char* usage_text {
    "gcse-gateway, the gateway of GnuCash SE: users, companies and their book hosts.\n"
    "\n"
    "  gcse-gateway init --organisation NAME [--short-name TEXT]\n"
    "  gcse-gateway user add NAME [--display-name TEXT] [--admin] [--email ADDRESS]\n"
    "  gcse-gateway user link NAME\n"
    "  gcse-gateway user reset-two-factor NAME\n"
    "  gcse-gateway user set NAME [--display-name TEXT] [--administrator yes|no]\n"
    "                             [--disabled yes|no] [--email ADDRESS]\n"
    "  gcse-gateway user list\n"
    "  gcse-gateway user set NAME --server-owner yes|no\n"
    "  gcse-gateway organisation add --name NAME [--short-name TEXT] [QUOTAS]\n"
    "  gcse-gateway organisation set ORGANISATION [--name NAME] [--short-name TEXT]\n"
    "                                             [--suspended yes|no] [QUOTAS]\n"
    "  gcse-gateway organisation list\n"
    "  gcse-gateway registration list [--all] | approve ID | refuse ID\n"
    "  gcse-gateway company add --name NAME [--organisation-number NUMBER]\n"
    "                           [--chart ID] [--currency SEK] [--fiscal-year-start MM-DD]\n"
    "                           [--language sv] [--timezone Europe/Stockholm]\n"
    "                           [--administrator USER]\n"
    "  gcse-gateway company adopt --file FILE | --database NAME\n"
    "                           [--documents DIRECTORY]\n"
    "                           [--language sv] [--timezone Europe/Stockholm]\n"
    "                           [--administrator USER]\n"
    "  gcse-gateway company list | remove ID --confirm NAME\n"
    "  gcse-gateway company backup ID [--to DIRECTORY] | restore FILE\n"
    "  gcse-gateway member set COMPANY USER ROLE | remove COMPANY USER | list COMPANY\n"
    "  gcse-gateway key add USER [--name TEXT] [--company ID] [--role ROLE]\n"
    "  gcse-gateway key list USER | revoke USER KEY\n"
    "  gcse-gateway database show | move [--from-postgres NAME] | roles\n"
    "  gcse-gateway backup --to DIRECTORY [--with-key]\n"
    "  gcse-gateway restore DIRECTORY\n"
    "  gcse-gateway serve [--quiet]\n"
    "  gcse-gateway --version [--json]\n"
    "\n"
    "Every command but --version takes --config FILE (or the environment\n"
    "variable GCSE_GATEWAY_CONFIG) and --json. The file of settings has lines\n"
    "of the form name = value:\n"
    "\n"
    "  data-dir = /var/lib/gcse          where the gateway keeps what is its own\n"
    "  public-url = https://bok.example  the address that users open\n"
    "  listen = 127.0.0.1:8743\n"
    "  server-binary = gcse-server\n"
    "  web-root = /usr/share/gcse/web\n"
    "  [postgres]                        if companies are kept in PostgreSQL\n"
    "  host = ...  port = 5432  user = ...  password = ...  (a line each)\n"
    "  control-database = gcse_control   and the gateway's own database too\n"
    "  [documents]\n"
    "  max-size = 25                     the largest supporting document, in MB\n"
    "\n"
    "The file must be readable by its owner alone. \"user add\" and \"user link\"\n"
    "write out an address where the user chooses a password; it is good once,\n"
    "for 72 hours. The first administrator is made with \"user add NAME --admin\".\n"
    "\n"
    "\"serve\" runs the gateway: a book host is started for every company and\n"
    "kept running. A company's books are in SQLite in the data directory, or,\n"
    "with [postgres] in the settings, in a database of its own on that server.\n"
    "\"company adopt\" takes in books that exist: a file is copied, a database\n"
    "is used where it is. The files of the supporting documents are copied from\n"
    "--documents; without it, from FILE.documents if that is there.\n"
    "\"company remove\" takes a company away from everyone who had a role in it\n"
    "and puts its books in the directory trash; nothing is deleted.\n"
    "\n"
    "A server has one organisation or several, each with its own companies,\n"
    "users and log. With several, user, company, member and key take\n"
    "--organisation SHORT-NAME; a company says by itself which it belongs to.\n"
    "The owner of the server looks after the organisations, and sees no books:\n"
    "who that is, is set here with --server-owner and nowhere else.\n"
    "\n"
    "QUOTAS are what an organisation may have: --companies, --users,\n"
    "--storage-mb and --mail-per-hour, each a number or none for no limit. A\n"
    "new organisation gets those of [quotas] in the settings. With\n"
    "[registration] mode = approval or open, people ask for an organisation of\n"
    "their own; \"registration\" lists the ones that wait and answers them.\n"
    "\n"
    "What the gateway keeps of its own (users, companies, roles, logs) is in\n"
    "the file control.sqlite in the data directory, or, with control-database\n"
    "in [postgres], in that database on the server. \"database move\" copies it\n"
    "to where the settings say it is, from the other place, while no gateway\n"
    "runs: from the file, or from the database that --from-postgres names.\n"
    "\n"
    "\"backup\" writes the whole server to a new directory in the one named,\n"
    "while the gateway runs or not: the control database, and every company\n"
    "with its books and its supporting documents. \"restore\" reads such a\n"
    "directory into a server that has nothing, while no gateway runs. The\n"
    "settings and the key that secrets are sealed with (mail.key in the data\n"
    "directory) are not in a backup, unless --with-key says that the key is to\n"
    "be. With company-roles = yes under [postgres] (which is what holds if\n"
    "nothing is said) a new company's database has a role of its own, and the\n"
    "gateway's role needs CREATEROLE; \"database roles\" gives those roles the\n"
    "passwords that this server makes for them.\n"
    "\n"
    "A role is administrator, accountant, clerk or reader. A key is what a\n"
    "program shows in place of a password (Authorization: Bearer KEY); it is\n"
    "written out once, when it is made.\n"
    "\n"
    "It ends with 0, or: 1 failure, 2 wrong use, 4 another gateway runs on the\n"
    "same data directory, 6 the address to listen on cannot be had.\n"};

int
wrong_use (const std::string& what)
{
    std::cerr << "gcse-gateway: " << what << "\n"
              << "Try: gcse-gateway --help\n";
    return exit_usage;
}

/* A text as a JSON string. What is written here is a version number or
 * the name of a library, but nothing is assumed about it. */
std::string
quoted (const std::string& text)
{
    std::string out {"\""};
    for (unsigned char c : text)
    {
        if (c == '"' || c == '\\')
        {
            out += '\\';
            out += static_cast<char> (c);
        }
        else if (c < 0x20)
        {
            static const char* hex {"0123456789abcdef"};
            out += "\\u00";
            out += hex[c >> 4];
            out += hex[c & 0xf];
        }
        else
            out += static_cast<char> (c);
    }
    return out + "\"";
}

int
version (const std::vector<std::string>& more)
{
    bool json = false;
    for (const auto& argument : more)
    {
        if (argument == "--json")
            json = true;
        else
            return wrong_use ("--version takes --json and nothing else.");
    }
    /* The libraries the gateway stands on are asked what they are, so that
     * what is printed is what the program really runs with. */
    if (sodium_init () < 0)
    {
        std::cerr << "gcse-gateway: libsodium could not be started.\n";
        return exit_failed;
    }
    if (!mail::start ())
    {
        std::cerr << "gcse-gateway: libcurl could not be started.\n";
        return exit_failed;
    }
    auto pq {PQlibVersion ()};
    auto pq_version {std::to_string (pq / 10000) + "." + std::to_string (pq % 10000)};
    if (json)
        std::cout << "{\"name\":\"gcse-gateway\",\"version\":" << quoted (GCSE_VERSION)
                  << ",\"libraries\":{\"libsodium\":" << quoted (sodium_version_string ())
                  << ",\"sqlite\":" << quoted (sqlite3_libversion ())
                  << ",\"libpq\":" << quoted (pq_version)
                  << ",\"libcurl\":" << quoted (curl_version_info (CURLVERSION_NOW)->version)
                  << "}}\n";
    else
        std::cout << "gcse-gateway (GnuCash SE) " << GCSE_VERSION << "\n"
                  << "libsodium " << sodium_version_string () << ", SQLite "
                  << sqlite3_libversion () << ", libpq " << pq_version << ", libcurl "
                  << curl_version_info (CURLVERSION_NOW)->version << "\n";
    return exit_ok;
}

} // namespace

int
main (int argc, char** argv)
{
    std::string command {argc > 1 ? argv[1] : ""};
    std::vector<std::string> more;
    for (int i = 2; i < argc; ++i)
        more.emplace_back (argv[i]);
    /* What this process makes is a database of users, sockets and files of
     * companies: for the user it runs as, and nobody else. */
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
        return version (more);
    if (command != "init" && command != "user" && command != "company" &&
        command != "member" && command != "key" && command != "organisation" &&
        command != "registration" && command != "database" && command != "backup" &&
        command != "restore" && command != "serve")
        return wrong_use (command.empty () ? "No command is given."
                                           : "There is no command " + command + ".");
    /* The gateway is what the network reaches. It has no use for the
     * rights of root, and what it made as root nobody else could run. In
     * a container, where root is the only user there is and is root of
     * nothing else, GCSE_GATEWAY_ALLOW_ROOT=yes says so. */
    auto allowed {std::getenv ("GCSE_GATEWAY_ALLOW_ROOT")};
    if (::geteuid () == 0 && !(allowed && std::string {allowed} == "yes"))
    {
        std::cerr << "gcse-gateway: not to be run as root. Give it a user of "
                     "its own.\n";
        return exit_failed;
    }
    if (!start_secrets ())
    {
        std::cerr << "gcse-gateway: libsodium could not be started.\n";
        return exit_failed;
    }
    if (!mail::start ())
    {
        std::cerr << "gcse-gateway: libcurl could not be started.\n";
        return exit_failed;
    }
    /* The command is argv[0] of its own options. */
    try
    {
        if (command == "init")
            return command_init (argc - 1, argv + 1);
        if (command == "user")
            return command_user (argc - 1, argv + 1);
        if (command == "company")
            return command_company (argc - 1, argv + 1);
        if (command == "member")
            return command_member (argc - 1, argv + 1);
        if (command == "key")
            return command_key (argc - 1, argv + 1);
        if (command == "organisation")
            return command_organisation (argc - 1, argv + 1);
        if (command == "registration")
            return command_registration (argc - 1, argv + 1);
        if (command == "database")
            return command_database (argc - 1, argv + 1);
        if (command == "backup")
            return command_backup (argc - 1, argv + 1);
        if (command == "restore")
            return command_restore (argc - 1, argv + 1);
        return command_serve (argc - 1, argv + 1);
    }
    catch (const std::exception& error)
    {
        /* The control database could not do what it was asked. */
        std::cerr << "gcse-gateway: store.failed: " << error.what () << "\n";
        return exit_failed;
    }
}
