// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "config.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fstream>

namespace gcse::gateway
{

namespace
{

std::string
trimmed (const std::string& text)
{
    auto first {text.find_first_not_of (" \t\r")};
    if (first == std::string::npos)
        return "";
    auto last {text.find_last_not_of (" \t\r")};
    return text.substr (first, last - first + 1);
}

Failure
wrong (const std::string& path, int line, const std::string& what)
{
    return {"config.invalid",
            path + (line ? ":" + std::to_string (line) : "") + ": " + what, ""};
}

std::optional<bool>
yes_or_no (const std::string& value)
{
    if (value == "yes" || value == "true")
        return true;
    if (value == "no" || value == "false")
        return false;
    return std::nullopt;
}

/* A host name with an optional port, and nothing else: no user, no
 * path, no query. */
bool
plain_authority (const std::string& text)
{
    if (text.empty () || text.size () > 255)
        return false;
    auto colon {text.rfind (':')};
    auto host {text.substr (0, colon)};
    if (colon != std::string::npos)
    {
        auto port {text.substr (colon + 1)};
        if (port.empty () || port.size () > 5 ||
            port.find_first_not_of ("0123456789") != std::string::npos ||
            std::stoi (port) > 65535)
            return false;
    }
    if (host.empty () || host.front () == '.' || host.front () == '-')
        return false;
    return std::all_of (host.begin (), host.end (), [] (char c)
                        {
                            return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                                   c == '.' || c == '-';
                        });
}

} // namespace

bool
valid_public_url (const std::string& url, bool allow_insecure)
{
    const std::string https {"https://"};
    const std::string http {"http://"};
    if (url.rfind (https, 0) == 0)
        return plain_authority (url.substr (https.size ()));
    if (url.rfind (http, 0) != 0)
        return false;
    auto authority {url.substr (http.size ())};
    if (!plain_authority (authority))
        return false;
    auto host {authority.substr (0, authority.rfind (':'))};
    if (authority.find (':') == std::string::npos)
        host = authority;
    return allow_insecure || host == "127.0.0.1" || host == "localhost";
}

Result<void>
private_directory (const std::string& path, bool make)
{
    if (make && ::mkdir (path.c_str (), 0700) != 0 && errno != EEXIST)
        return std::unexpected (Failure {
            "data-dir.failed", path + " cannot be made: " + std::strerror (errno),
            ""});
    struct stat status {};
    if (::lstat (path.c_str (), &status) != 0 || !S_ISDIR (status.st_mode))
        return std::unexpected (Failure {
            "data-dir.failed",
            path + " is not a directory" +
                (make ? "." : ". Has \"gcse-gateway init\" been run?"),
            ""});
    if (status.st_uid != ::geteuid () || (status.st_mode & 0077) != 0)
        return std::unexpected (Failure {
            "data-dir.open",
            path + " must belong to the user that the gateway runs as and be "
                   "closed to everybody else (chmod 700).",
            ""});
    return {};
}

Result<Config>
load_config (const std::string& path)
{
    struct stat status {};
    if (::stat (path.c_str (), &status) != 0 || !S_ISREG (status.st_mode))
        return std::unexpected (wrong (path, 0, "the file cannot be read"));
    /* It may hold the password of a database. */
    if (status.st_uid != ::geteuid () || (status.st_mode & 0077) != 0)
        return std::unexpected (wrong (
            path, 0,
            "the file must belong to the user that the gateway runs as and be "
            "readable by nobody else (chmod 600)"));
    std::ifstream file {path};
    if (!file)
        return std::unexpected (wrong (path, 0, "the file cannot be read"));

    Config config;
    Config::Postgres postgres;
    bool has_postgres = false;
    std::string section;
    std::string line;
    int number = 0;
    while (std::getline (file, line))
    {
        ++number;
        line = trimmed (line);
        if (line.empty () || line.front () == '#')
            continue;
        if (line.front () == '[')
        {
            if (line == "[postgres]")
                has_postgres = true;
            else if (line != "[book-hosts]" && line != "[documents]" && line != "[pdf]" &&
                     line != "[mail]" && line != "[sign-in]")
                return std::unexpected (wrong (path, number, "there is no section " + line));
            section = line.substr (1, line.size () - 2);
            continue;
        }
        auto equals {line.find ('=')};
        if (equals == std::string::npos)
            return std::unexpected (wrong (path, number, "a setting is written name = value"));
        auto name {trimmed (line.substr (0, equals))};
        auto value {trimmed (line.substr (equals + 1))};
        if (value.empty ())
            return std::unexpected (wrong (path, number, name + " has no value"));
        auto full {section.empty () ? name : section + "." + name};
        if (full == "data-dir")
            config.data_dir = value;
        else if (full == "listen")
            config.listen = value;
        else if (full == "public-url")
            config.public_url = value;
        else if (full == "server-binary")
            config.server_binary = value;
        else if (full == "web-root")
            config.web_root = value;
        else if (full == "openapi-file")
            config.openapi_file = value;
        else if (full == "allow-insecure-public-url")
        {
            auto answer {yes_or_no (value)};
            if (!answer)
                return std::unexpected (wrong (path, number, name + " is yes or no"));
            config.allow_insecure_public_url = *answer;
        }
        else if (full == "postgres.host")
            postgres.host = value;
        else if (full == "postgres.user")
            postgres.user = value;
        else if (full == "postgres.password")
            postgres.password = value;
        else if (full == "postgres.port")
        {
            if (value.size () > 5 ||
                value.find_first_not_of ("0123456789") != std::string::npos ||
                std::stoi (value) < 1 || std::stoi (value) > 65535)
                return std::unexpected (wrong (path, number, "the port is a number from 1 to 65535"));
            postgres.port = std::stoi (value);
        }
        else if (full == "book-hosts.loading-at-once" ||
                 full == "book-hosts.start-timeout-ms" ||
                 full == "book-hosts.stop-timeout-ms" ||
                 full == "book-hosts.first-backoff-ms")
        {
            if (value.size () > 7 ||
                value.find_first_not_of ("0123456789") != std::string::npos ||
                std::stoi (value) < 1)
                return std::unexpected (wrong (path, number, name + " is a number, at least 1"));
            auto amount {std::stoi (value)};
            if (full == "book-hosts.loading-at-once")
                config.book_hosts.loading_at_once = amount;
            else if (full == "book-hosts.start-timeout-ms")
                config.book_hosts.start_timeout = amount;
            else if (full == "book-hosts.stop-timeout-ms")
                config.book_hosts.stop_timeout = amount;
            else
                config.book_hosts.first_backoff = amount;
        }
        else if (full == "documents.max-size")
        {
            if (value.size () > 4 ||
                value.find_first_not_of ("0123456789") != std::string::npos ||
                std::stoi (value) < 1 || std::stoi (value) > 1024)
                return std::unexpected (wrong (
                    path, number, name + " is a number of megabytes from 1 to 1024"));
            config.max_document = static_cast<size_t> (std::stoi (value)) * 1024 * 1024;
        }
        else if (full == "pdf.typst")
            config.pdf.typst = value;
        else if (full == "pdf.jobs" || full == "pdf.lines")
        {
            int most {full == "pdf.jobs" ? 16 : 1000000};
            if (value.size () > 7 ||
                value.find_first_not_of ("0123456789") != std::string::npos ||
                std::stoi (value) < 1 || std::stoi (value) > most)
                return std::unexpected (wrong (
                    path, number,
                    name + " is a number from 1 to " + std::to_string (most)));
            (full == "pdf.jobs" ? config.pdf.jobs : config.pdf.lines) = std::stoi (value);
        }
        else if (full == "mail.allow-private-hosts")
        {
            auto answer {yes_or_no (value)};
            if (!answer)
                return std::unexpected (wrong (path, number, name + " is yes or no"));
            config.mail.allow_private_hosts = *answer;
        }
        else if (full == "mail.ca-file")
        {
            if (value.front () != '/')
                return std::unexpected (wrong (path, number, name + " is a whole path"));
            config.mail.ca_file = value;
        }
        else if (full == "mail.timeout" || full == "mail.per-hour")
        {
            int most {full == "mail.timeout" ? 600 : 100000};
            if (value.size () > 6 ||
                value.find_first_not_of ("0123456789") != std::string::npos ||
                std::stoi (value) < 1 || std::stoi (value) > most)
                return std::unexpected (wrong (
                    path, number,
                    name + " is a number from 1 to " + std::to_string (most)));
            (full == "mail.timeout" ? config.mail.timeout : config.mail.per_hour) =
                std::stoi (value);
        }
        else if (full == "sign-in.allow-private-hosts")
        {
            auto answer {yes_or_no (value)};
            if (!answer)
                return std::unexpected (wrong (path, number, name + " is yes or no"));
            config.sign_in.allow_private_hosts = *answer;
        }
        else if (full == "sign-in.ca-file")
        {
            if (value.front () != '/')
                return std::unexpected (wrong (path, number, name + " is a whole path"));
            config.sign_in.ca_file = value;
        }
        else if (full == "sign-in.timeout")
        {
            if (value.size () > 3 ||
                value.find_first_not_of ("0123456789") != std::string::npos ||
                std::stoi (value) < 1 || std::stoi (value) > 120)
                return std::unexpected (wrong (
                    path, number, name + " is a number from 1 to 120"));
            config.sign_in.timeout = std::stoi (value);
        }
        else
            return std::unexpected (wrong (path, number, "there is no setting " + full));
    }

    if (config.data_dir.empty () || config.data_dir.front () != '/')
        return std::unexpected (wrong (path, 0, "data-dir is needed, as a whole path"));
    while (config.data_dir.size () > 1 && config.data_dir.back () == '/')
        config.data_dir.pop_back ();
    if (config.public_url.empty ())
        return std::unexpected (wrong (path, 0, "public-url is needed: the address that users open"));
    if (!valid_public_url (config.public_url, config.allow_insecure_public_url))
        return std::unexpected (wrong (
            path, 0,
            "public-url is https://HOST[:PORT] without a path. An address that is "
            "not https is taken for this machine only (http://127.0.0.1:PORT), "
            "unless allow-insecure-public-url = yes: passwords would cross the "
            "network in the clear"));
    if (has_postgres)
    {
        if (postgres.host.empty () || postgres.user.empty ())
            return std::unexpected (wrong (path, 0, "[postgres] needs host and user"));
        config.postgres = postgres;
    }
    return config;
}

} // namespace gcse::gateway
