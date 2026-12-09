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

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include <libpq-fe.h>
#include <sodium.h>
#include <sqlite3.h>
#include <sys/stat.h>

namespace
{

/* How the process ends. The numbers that the book host also has mean the
 * same here. */
enum Exit
{
    exit_ok = 0,
    exit_failed = 1,
    exit_usage = 2,
};

const char* usage_text {
    "gcse-gateway, the gateway of GnuCash SE: users, companies and their book hosts.\n"
    "\n"
    "  gcse-gateway --version [--json]\n"
    "  gcse-gateway --help\n"
    "\n"
    "The commands that set up and run a gateway come with the branches of step 6\n"
    "(docs/design/11-gateway.md).\n"};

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
    auto pq {PQlibVersion ()};
    auto pq_version {std::to_string (pq / 10000) + "." + std::to_string (pq % 10000)};
    if (json)
        std::cout << "{\"name\":\"gcse-gateway\",\"version\":" << quoted (GCSE_VERSION)
                  << ",\"libraries\":{\"libsodium\":" << quoted (sodium_version_string ())
                  << ",\"sqlite\":" << quoted (sqlite3_libversion ())
                  << ",\"libpq\":" << quoted (pq_version) << "}}\n";
    else
        std::cout << "gcse-gateway (GnuCash SE) " << GCSE_VERSION << "\n"
                  << "libsodium " << sodium_version_string () << ", SQLite "
                  << sqlite3_libversion () << ", libpq " << pq_version << "\n";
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
    if (command == "--help" || command == "-h" || command == "help")
    {
        std::cout << usage_text;
        return exit_ok;
    }
    if (command == "--version")
        return version (more);
    return wrong_use (command.empty () ? "No command is given."
                                       : "There is no command " + command + ".");
}
