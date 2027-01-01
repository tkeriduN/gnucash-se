// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file config.hpp
 *  @brief The settings of a gateway: one file, read once.
 *
 *  The file may hold the password of the database that the companies'
 *  books are kept in, so it is taken only if nobody but its owner can
 *  read it. Design: docs/design/11-gateway.md, section 2.4.
 */

#ifndef GCSE_GATEWAY_CONFIG_HPP
#define GCSE_GATEWAY_CONFIG_HPP

#include "proxy-trust.hpp"
#include "store.hpp"

#include <optional>
#include <string>

namespace gcse::gateway
{

struct Config
{
    /** Where the gateway keeps what is its own: the control database,
     *  the companies kept in SQLite, the sockets of the book hosts. */
    std::string data_dir;
    /** Where it listens: "127.0.0.1:PORT". A reverse proxy with TLS in
     *  front is what the network reaches. */
    std::string listen = "127.0.0.1:8743";
    /** "0.0.0.0:PORT" is taken for listen: every address of the machine.
     *  For a gateway in a container, where the network of the container is
     *  what reaches it and the port is published to the proxy only. The
     *  gateway speaks HTTP and nothing else. */
    bool listen_on_network = false;
    /** The address that users open, without a path: "https://bok.example.se".
     *  Links are built from it, and requests have to be addressed to it. */
    std::string public_url;
    /** An address that is not https and not this machine sends passwords
     *  and cookies in the clear; it is taken only if this says so. */
    bool allow_insecure_public_url = false;
    /** The program that is started for each company. */
    std::string server_binary = "gcse-server";
    /** The files of the web client. */
    std::string web_root;
    /** The description of the API, to serve it; where the program was
     *  built from, if nothing else is said. */
    std::string openapi_file;

    /** Where companies are made if they are not kept in SQLite. */
    struct Postgres
    {
        std::string host;
        int port = 5432;
        std::string user;
        std::string password;
        /** The database on that server that the gateway keeps what is its
         *  own in; empty when that is the file in the data directory. */
        std::string control_database;
        /** Whether a new company gets a role of its own on the server,
         *  which owns its database and is what its book host signs in as:
         *  the gateway's role then has to be allowed to make roles
         *  (CREATEROLE). Without it every book host signs in as the
         *  gateway's role. Design 24, section 5.2. */
        bool company_roles = true;
    };
    std::optional<Postgres> postgres;

    /** How the book hosts are run ([book-hosts]); times in milliseconds.
     *  What is given here is right for a server; tests wait less. */
    struct BookHosts
    {
        int loading_at_once = 2;
        int start_timeout = 120000;
        int stop_timeout = 20000;
        int first_backoff = 1000;
        /** A company's books are read in when somebody asks for them, and
         *  put away when nothing has used them for @a idle_stop. */
        bool on_demand = false;
        int idle_stop = 600000;
        /** On demand: the most book hosts at once; 0 is no limit. */
        int most_running = 0;
    };
    BookHosts book_hosts;

    /** The most that one supporting document may be, in bytes
     *  ([documents] max-size, in megabytes). */
    size_t max_document = 25 * 1024 * 1024;

    /** The reports as PDF ([pdf]): the Typst that the book hosts run,
     *  empty for the one in PATH; how many PDFs a book host makes at the
     *  same time; and the most lines of one report. */
    struct Pdf
    {
        std::string typst;
        int jobs = 1;
        int lines = 10000;
    };
    Pdf pdf;

    /** How e-mail is sent ([mail]); design 15, section 8. A server on a
     *  private network is refused unless allowed; certificates in ca-file
     *  are trusted beside the system's; a message may take timeout
     *  seconds; a company or the server sends at most per-hour messages
     *  in an hour. */
    struct Mail
    {
        bool allow_private_hosts = false;
        std::string ca_file;
        int timeout = 60;
        int per_hour = 100;
    };
    Mail mail;

    /** How a sign-in service is asked ([sign-in]); design 22, section
     *  3.5. A service on a private network is refused unless allowed;
     *  certificates in ca-file are trusted beside the system's; a request
     *  to a service may take timeout seconds. */
    struct SignIn
    {
        bool allow_private_hosts = false;
        std::string ca_file;
        int timeout = 10;
    };
    SignIn sign_in;

    /** What an organisation may have when it is made ([quotas]); design
     *  24, section 3.1. Nothing is no limit. They are copied to the
     *  organisation then, and are the owner's to change for each. */
    struct QuotaDefaults
    {
        std::optional<int64_t> companies;
        std::optional<int64_t> users;
        std::optional<int64_t> storage_mb;
        std::optional<int64_t> mail_per_hour;
    };
    QuotaDefaults quotas;
    /** Those, as an organisation keeps them: the storage in bytes. */
    Quotas default_quotas () const
    {
        Quotas out;
        out.companies = quotas.companies;
        out.users = quotas.users;
        if (quotas.storage_mb)
            out.storage = *quotas.storage_mb * 1024 * 1024;
        out.mail = quotas.mail_per_hour;
        return out;
    }

    /** Whether somebody can ask for an organisation of their own
     *  ([registration]); design 24, section 3.2. "closed", "approval"
     *  (the server's owner says yes) or "open"; and the most requests in
     *  an hour on the whole server. */
    struct Registration
    {
        std::string mode = "closed";
        int per_hour = 20;
        bool on () const { return mode != "closed"; }
    };
    Registration registration;

    /** The account that the server's own messages are sent with
     *  ([server-mail]): the links that confirm the address of one who
     *  registers, and what the owner decided. */
    struct ServerMail
    {
        std::string host;
        int port = 587;
        std::string security = "starttls";
        std::string username;
        std::string password;
        std::string from_name;
        std::string from_address;
        bool any () const { return !host.empty (); }
    };
    ServerMail server_mail;

    /** What a reverse proxy in front is believed about ([trusted-proxy]);
     *  design 22, section 4. Nothing, unless the section is there. */
    TrustedProxy trusted_proxy;

    /** Run on a person's own machine (profile = local, [local]); design
     *  23, section 3. One user, who is never asked who they are: the
     *  program that starts the gateway hands the browser a code. Only
     *  this machine is listened to. */
    bool local = false;
    struct Local
    {
        /** The gateway ends when no window has been open for this long,
         *  in milliseconds; 0 for never. */
        int quit_after = 300000;
        /** The one user. */
        std::string user = "local";
        /** Where backups are written and looked for; DATA/backups if
         *  nothing is said. */
        std::string backup_dir;
        /** Only programs of the user that runs the gateway are let in:
         *  whose the other end of every connection is, is asked of the
         *  kernel. Turned off only where the kernel does not say. */
        bool own_user_only = true;
    };
    Local local_mode;
    /** Where the program that starts the gateway finds it ("run/local.json"
     *  below the data directory): the address, and a secret that changes
     *  with every start. */
    std::string local_file () const { return data_dir + "/run/local.json"; }
    std::string backup_directory () const
    {
        return local_mode.backup_dir.empty () ? data_dir + "/backups"
                                              : local_mode.backup_dir;
    }

    /** The key that the passwords of the mail accounts are sealed with. */
    std::string mail_key_file () const { return data_dir + "/mail.key"; }

    /** The control database as a file of SQLite: where it is unless the
     *  settings name a database on the server. */
    std::string control_file () const { return data_dir + "/control.sqlite"; }
    /** Where the control database is (database.hpp): the file, or the
     *  database of [postgres] control-database. The text may hold the
     *  password of the server; show it with shown(). */
    std::string control_database () const;
    /** Whether the public address is one that cookies are marked Secure
     *  for. */
    bool secure () const { return public_url.rfind ("https://", 0) == 0; }
};

/** Whether @a name can be the name of a database of the gateway's own on
 *  the server of [postgres]: a-z, 0-9 and _, none of the names that the
 *  companies' databases get, and none of the server's own. */
bool own_database_name (const std::string& name);

/** Read the file at @a path. Refused, with why, if it cannot be read, is
 *  readable by others than its owner, has a setting that is not known,
 *  or lacks one that is needed. */
Result<Config> load_config (const std::string& path);

/** A directory that is this user's and nobody else's: the control
 *  database, the companies' books and the sockets of their book hosts
 *  are below it. With @a make it is made if it is not there. Refused if
 *  it is someone else's, or others can get into it. */
Result<void> private_directory (const std::string& path, bool make);

/** Whether @a url is an address without a path that a browser can be
 *  sent to: https anywhere, http on this machine, and http elsewhere
 *  only with @a allow_insecure. */
bool valid_public_url (const std::string& url, bool allow_insecure);

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_CONFIG_HPP */
