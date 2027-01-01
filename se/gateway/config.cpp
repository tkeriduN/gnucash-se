// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "config.hpp"

#include "database.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>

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
    TrustedProxy proxy;
    bool has_proxy = false;
    std::string secret_file;
    bool said_on_demand = false, said_idle_stop = false, has_local = false;
    bool said_server_binary = false;
    bool has_server_mail = false;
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
            else if (line == "[trusted-proxy]")
                has_proxy = true;
            else if (line == "[local]")
                has_local = true;
            else if (line == "[server-mail]")
                has_server_mail = true;
            else if (line != "[book-hosts]" && line != "[documents]" && line != "[pdf]" &&
                     line != "[mail]" && line != "[sign-in]" && line != "[local]" &&
                     line != "[trusted-proxy]" && line != "[quotas]" &&
                     line != "[registration]")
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
        else if (full == "listen-on-network")
        {
            auto answer {yes_or_no (value)};
            if (!answer)
                return std::unexpected (wrong (path, number, name + " is yes or no"));
            config.listen_on_network = *answer;
        }
        else if (full == "public-url")
            config.public_url = value;
        else if (full == "server-binary")
        {
            config.server_binary = value;
            said_server_binary = true;
        }
        else if (full == "web-root")
            config.web_root = value;
        else if (full == "openapi-file")
            config.openapi_file = value;
        else if (full == "profile")
        {
            if (value != "server" && value != "local")
                return std::unexpected (wrong (path, number, name + " is server or local"));
            config.local = value == "local";
        }
        else if (full == "local.quit-after-ms")
        {
            if (value.size () > 8 ||
                value.find_first_not_of ("0123456789") != std::string::npos)
                return std::unexpected (wrong (
                    path, number, name + " is a number; 0 is never"));
            config.local_mode.quit_after = std::stoi (value);
        }
        else if (full == "local.user")
            config.local_mode.user = value;
        else if (full == "local.own-user-only")
        {
            auto answer {yes_or_no (value)};
            if (!answer)
                return std::unexpected (wrong (path, number, name + " is yes or no"));
            config.local_mode.own_user_only = *answer;
        }
        else if (full == "local.backup-dir")
        {
            if (value.front () != '/')
                return std::unexpected (wrong (path, number, name + " is a whole path"));
            config.local_mode.backup_dir = value;
            while (config.local_mode.backup_dir.size () > 1 &&
                   config.local_mode.backup_dir.back () == '/')
                config.local_mode.backup_dir.pop_back ();
        }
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
        else if (full == "postgres.control-database")
        {
            if (!own_database_name (value))
                return std::unexpected (wrong (
                    path, number,
                    name + " is the name of a database of the gateway's own: a-z, "
                           "0-9 and _, as in gcse_control"));
            postgres.control_database = value;
        }
        else if (full == "postgres.company-roles")
        {
            auto answer {yes_or_no (value)};
            if (!answer)
                return std::unexpected (wrong (path, number, name + " is yes or no"));
            postgres.company_roles = *answer;
        }
        else if (full == "postgres.port")
        {
            if (value.size () > 5 ||
                value.find_first_not_of ("0123456789") != std::string::npos ||
                std::stoi (value) < 1 || std::stoi (value) > 65535)
                return std::unexpected (wrong (path, number, "the port is a number from 1 to 65535"));
            postgres.port = std::stoi (value);
        }
        else if (full == "book-hosts.on-demand")
        {
            auto answer {yes_or_no (value)};
            if (!answer)
                return std::unexpected (wrong (path, number, name + " is yes or no"));
            config.book_hosts.on_demand = *answer;
            said_on_demand = true;
        }
        else if (full == "book-hosts.most-running")
        {
            if (value.size () > 5 ||
                value.find_first_not_of ("0123456789") != std::string::npos)
                return std::unexpected (wrong (
                    path, number, name + " is a number; 0 is as many as are asked for"));
            config.book_hosts.most_running = std::stoi (value);
        }
        else if (full == "book-hosts.loading-at-once" ||
                 full == "book-hosts.start-timeout-ms" ||
                 full == "book-hosts.stop-timeout-ms" ||
                 full == "book-hosts.first-backoff-ms" ||
                 full == "book-hosts.idle-stop-ms")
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
            else if (full == "book-hosts.idle-stop-ms")
            {
                config.book_hosts.idle_stop = amount;
                said_idle_stop = true;
            }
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
        else if (full == "trusted-proxy.addresses")
        {
            /* Where the proxy calls from: addresses and ranges, and "unix"
             * for the gateway's own socket. */
            std::istringstream parts {value};
            std::string part;
            while (std::getline (parts, part, ','))
            {
                part = trimmed (part);
                if (part == "unix")
                {
                    proxy.unix_socket = true;
                    continue;
                }
                auto range {parse_range (part)};
                if (!range)
                    return std::unexpected (wrong (
                        path, number,
                        name + " is a list of addresses and ranges (192.0.2.1, "
                               "10.0.0.0/8, ::1) and \"unix\"; \"" + part +
                               "\" is neither"));
                /* Everybody is nobody in particular. */
                if (range->bits == 0)
                    return std::unexpected (wrong (
                        path, number, name + " cannot be every address there is"));
                proxy.addresses.push_back (*range);
            }
        }
        else if (full == "trusted-proxy.user-header" ||
                 full == "trusted-proxy.name-header" ||
                 full == "trusted-proxy.email-header" ||
                 full == "trusted-proxy.client-address-header" ||
                 full == "trusted-proxy.secret-header")
        {
            std::string header {value};
            for (auto& letter : header)
                if (letter >= 'A' && letter <= 'Z')
                    letter = static_cast<char> (letter - 'A' + 'a');
            if (!valid_proxy_header (header))
                return std::unexpected (wrong (
                    path, number,
                    name + " is the name of a header of the proxy's own, such as "
                           "Remote-User: letters, digits and hyphens, and not one "
                           "that means something else"));
            (full == "trusted-proxy.user-header" ? proxy.user_header
             : full == "trusted-proxy.name-header" ? proxy.name_header
             : full == "trusted-proxy.email-header" ? proxy.email_header
             : full == "trusted-proxy.client-address-header"
                 ? proxy.client_address_header
                 : proxy.secret_header) = header;
        }
        else if (full == "trusted-proxy.secret-file")
        {
            if (value.front () != '/')
                return std::unexpected (wrong (path, number, name + " is a whole path"));
            secret_file = value;
        }
        else if (full == "trusted-proxy.create-users")
        {
            auto answer {yes_or_no (value)};
            if (!answer)
                return std::unexpected (wrong (path, number, name + " is yes or no"));
            proxy.create_users = *answer;
        }
        else if (full == "trusted-proxy.organisation")
        {
            bool plain {value.size () >= 2 && value.size () <= 40 &&
                        std::all_of (value.begin (), value.end (), [] (unsigned char c)
                                     {
                                         return (c >= 'a' && c <= 'z') ||
                                                (c >= '0' && c <= '9') || c == '-';
                                     }) &&
                        value.front () != '-' && value.back () != '-'};
            if (!plain)
                return std::unexpected (wrong (
                    path, number, name + " is the short name of an organisation"));
            proxy.organisation = value;
        }
        else if (full == "trusted-proxy.sign-out-url")
        {
            bool plain {std::all_of (value.begin (), value.end (), [] (unsigned char c)
                                     {
                                         return c > ' ' && c < 127 && c != '"' &&
                                                c != '<' && c != '>' && c != '\\';
                                     })};
            bool web {value.rfind ("https://", 0) == 0 || value.rfind ("http://", 0) == 0};
            if (!plain || !web || value.size () > 2000 ||
                value.find ("://") + 3 >= value.size ())
                return std::unexpected (wrong (
                    path, number, name + " is the address of a page: https://HOST/PATH"));
            proxy.sign_out_url = value;
        }
        else if (full == "quotas.companies" || full == "quotas.users" ||
                 full == "quotas.storage-mb" || full == "quotas.mail-per-hour")
        {
            /* Users: the one who is made with the organisation is one. */
            int least {full == "quotas.users" ? 1 : 0};
            if (value.size () > 9 ||
                value.find_first_not_of ("0123456789") != std::string::npos ||
                std::stoi (value) < least)
                return std::unexpected (wrong (
                    path, number,
                    name + " is a number, at least " + std::to_string (least) +
                        "; left out, there is no limit"));
            (full == "quotas.companies" ? config.quotas.companies
             : full == "quotas.users" ? config.quotas.users
             : full == "quotas.storage-mb" ? config.quotas.storage_mb
             : config.quotas.mail_per_hour) = std::stoi (value);
        }
        else if (full == "registration.mode")
        {
            if (value != "closed" && value != "approval" && value != "open")
                return std::unexpected (
                    wrong (path, number, name + " is closed, approval or open"));
            config.registration.mode = value;
        }
        else if (full == "registration.per-hour")
        {
            if (value.size () > 5 ||
                value.find_first_not_of ("0123456789") != std::string::npos ||
                std::stoi (value) < 1 || std::stoi (value) > 10000)
                return std::unexpected (
                    wrong (path, number, name + " is a number from 1 to 10000"));
            config.registration.per_hour = std::stoi (value);
        }
        else if (full == "server-mail.host")
            config.server_mail.host = value;
        else if (full == "server-mail.port")
        {
            if (value.size () > 5 ||
                value.find_first_not_of ("0123456789") != std::string::npos ||
                std::stoi (value) < 1 || std::stoi (value) > 65535)
                return std::unexpected (
                    wrong (path, number, name + " is a number from 1 to 65535"));
            config.server_mail.port = std::stoi (value);
        }
        else if (full == "server-mail.security")
        {
            if (value != "starttls" && value != "tls")
                return std::unexpected (wrong (path, number, name + " is starttls or tls"));
            config.server_mail.security = value;
        }
        else if (full == "server-mail.username")
            config.server_mail.username = value;
        else if (full == "server-mail.password")
            config.server_mail.password = value;
        else if (full == "server-mail.from-name")
            config.server_mail.from_name = value;
        else if (full == "server-mail.from-address")
            config.server_mail.from_address = value;
        else
            return std::unexpected (wrong (path, number, "there is no setting " + full));
    }

    if (has_server_mail &&
        (config.server_mail.host.empty () || config.server_mail.from_address.empty ()))
        return std::unexpected (
            wrong (path, 0, "[server-mail] needs host and from-address"));
    /* An address that nobody has confirmed is nobody's: without an account
     * to send the link with, nobody registers. */
    if (config.registration.on () && !config.server_mail.any ())
        return std::unexpected (wrong (
            path, 0,
            "[registration] mode = " + config.registration.mode +
                " needs [server-mail]: the account that the links are sent with"));

    if (has_proxy)
    {
        const std::string section_name {"[trusted-proxy]"};
        if (!proxy.any ())
            return std::unexpected (wrong (
                path, 0,
                section_name + " needs addresses: where the proxy calls from"));
        if (proxy.user_header.empty () && proxy.client_address_header.empty ())
            return std::unexpected (wrong (
                path, 0,
                section_name + " needs user-header or client-address-header: "
                               "without them nothing is asked of the proxy"));
        if (proxy.user_header.empty () &&
            (!proxy.name_header.empty () || !proxy.email_header.empty () ||
             proxy.create_users || !proxy.sign_out_url.empty () ||
             !proxy.organisation.empty ()))
            return std::unexpected (wrong (
                path, 0,
                section_name + ": name-header, email-header, create-users, "
                               "organisation and sign-out-url are for a proxy that "
                               "signs users in, and need user-header"));
        if (proxy.secret_header.empty () != secret_file.empty ())
            return std::unexpected (wrong (
                path, 0,
                section_name + ": secret-header and secret-file come together"));
        /* An address of this machine is every program's on it to call
         * from. What says who the user is has to be the proxy's and nobody
         * else's: there the secret is not for leaving out. */
        bool this_machine {std::any_of (
            proxy.addresses.begin (), proxy.addresses.end (), [] (const Range& range)
            {
                return loopback (range.base) ||
                    within (range, *parse_address ("127.0.0.1")) ||
                    within (range, *parse_address ("::1"));
            })};
        /* And with a gateway that the network of a container reaches,
         * whatever else is on that network can say that it calls from
         * wherever the proxy is not looked for: the secret is needed there
         * too. */
        if (config.listen_on_network && !proxy.user_header.empty () &&
            secret_file.empty ())
            return std::unexpected (wrong (
                path, 0,
                section_name + ": with listen-on-network, the proxy shows that it is "
                               "the proxy with a secret: secret-header and secret-file "
                               "are needed with user-header"));
        if (this_machine && !proxy.user_header.empty () && secret_file.empty ())
            return std::unexpected (wrong (
                path, 0,
                section_name + ": every program on this machine can call from an "
                               "address of the machine's own. With user-header, the "
                               "proxy shows that it is the proxy with a secret: "
                               "secret-header and secret-file are needed"));
        /* One header says one thing. */
        std::set<std::string> said;
        for (const auto* header : {&proxy.user_header, &proxy.name_header,
                                   &proxy.email_header, &proxy.client_address_header,
                                   &proxy.secret_header})
            if (!header->empty () && !said.insert (*header).second)
                return std::unexpected (wrong (
                    path, 0, section_name + ": " + *header + " is named twice"));
        if (!secret_file.empty ())
        {
            /* As the settings themselves: nobody else's to read. */
            struct stat held {};
            if (::stat (secret_file.c_str (), &held) != 0 || !S_ISREG (held.st_mode))
                return std::unexpected (wrong (path, 0, secret_file + " cannot be read"));
            if (held.st_uid != ::geteuid () || (held.st_mode & 0077) != 0)
                return std::unexpected (wrong (
                    path, 0,
                    secret_file + " must belong to the user that the gateway runs "
                                  "as and be readable by nobody else (chmod 600)"));
            std::ifstream secret {secret_file, std::ios::binary};
            std::string held_text ((std::istreambuf_iterator<char> (secret)),
                                   std::istreambuf_iterator<char> ());
            while (!held_text.empty () &&
                   (held_text.back () == '\n' || held_text.back () == '\r'))
                held_text.pop_back ();
            proxy.secret = held_text;
            bool plain {std::all_of (proxy.secret.begin (), proxy.secret.end (),
                                     [] (unsigned char c) { return c > ' ' && c < 127; })};
            if (!secret || proxy.secret.size () < 24 || proxy.secret.size () > 512 ||
                !plain)
                return std::unexpected (wrong (
                    path, 0,
                    secret_file + " holds the secret that the proxy sends: one line "
                                  "of 24 to 512 characters without spaces"));
        }
        config.trusted_proxy = std::move (proxy);
    }

    if (config.data_dir.empty () || config.data_dir.front () != '/')
        return std::unexpected (wrong (path, 0, "data-dir is needed, as a whole path"));
    while (config.data_dir.size () > 1 && config.data_dir.back () == '/')
        config.data_dir.pop_back ();
    if (config.local)
    {
        /* On a person's own machine: nothing but this machine is listened
         * to, the books are files, and nobody stands in front. */
        const std::string here {"127.0.0.1:"};
        if (config.listen.rfind (here, 0) != 0)
            return std::unexpected (wrong (
                path, 0, "profile = local listens to this machine only: listen = "
                         "127.0.0.1:PORT"));
        if (has_postgres || has_proxy)
            return std::unexpected (wrong (
                path, 0, "profile = local has no [postgres] and no [trusted-proxy]"));
        if (config.registration.on ())
            return std::unexpected (
                wrong (path, 0, "profile = local has no registration"));
        if (config.public_url.empty ())
            config.public_url = "http://" + config.listen;
        else if (config.public_url.rfind ("http://" + here, 0) != 0)
            return std::unexpected (wrong (
                path, 0, "profile = local is opened at http://127.0.0.1:PORT, and "
                         "public-url is not needed"));
        /* Only what is open is kept running, unless something else is
         * said: thirty companies cost nothing until they are opened. */
        if (!said_on_demand)
            config.book_hosts.on_demand = true;
        if (!said_idle_stop)
            config.book_hosts.idle_stop = 120000;
    }
    else if (has_local)
        return std::unexpected (wrong (path, 0, "[local] is for profile = local"));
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
    /* What came with this program is where this program is: the book
     * host beside it, and the web client below share/ next to bin/. The
     * settings say otherwise if they say anything. */
    std::error_code unknown;
    auto self {std::filesystem::read_symlink ("/proc/self/exe", unknown)};
    if (!unknown)
    {
        auto beside {self.parent_path () / "gcse-server"};
        if (!said_server_binary && ::access (beside.c_str (), X_OK) == 0)
            config.server_binary = beside.string ();
        auto web {self.parent_path ().parent_path () / "share" / "gnucash-se" / "web"};
        if (config.web_root.empty () && std::filesystem::exists (web / "index.html", unknown))
            config.web_root = web.string ();
    }
    return config;
}

bool
own_database_name (const std::string& value)
{
    /* The names that the gateway gives the companies' databases are
     * "gcse_" and hexadecimal digits: this is none of them. */
    bool plain {!value.empty () && value.size () <= 63 &&
                std::all_of (value.begin (), value.end (), [] (char c)
                             {
                                 return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                                     c == '_';
                             })};
    bool a_company {value.rfind ("gcse_", 0) == 0 &&
                    value.find_first_not_of ("0123456789abcdef", 5) == std::string::npos};
    return plain && !a_company && value != "postgres" && value != "template0" &&
        value != "template1";
}

std::string
Config::control_database () const
{
    if (postgres && !postgres->control_database.empty ())
        return postgres_location (postgres->host, postgres->port, postgres->user,
                                  postgres->password, postgres->control_database);
    return control_file ();
}

} // namespace gcse::gateway
