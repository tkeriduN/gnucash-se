// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "companies.hpp"

#include "backup.hpp"

#include "process.hpp"
#include "secrets.hpp"

#include <http-message.hpp>

#include <boost/json.hpp>

#include <libpq-fe.h>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <thread>

namespace json = boost::json;

namespace gcse::gateway
{

namespace
{

const char* documents_directory {"documents"};

/* What the file of a company's books is called. On a person's own
 * machine it says what it is to whoever looks in the directory. */
std::string
book_file_of (const Config& config)
{
    return config.local ? "book.sqlite" : "book.gnucash";
}

/* The name of a new company's directory: random, and on a person's own
 * machine with what the company is called before it, so that it can be
 * seen which directory is which company's. The random part is last: the
 * company's socket is named by it (Supervisor::socket_path). */
std::string
new_slug (const Config& config, const std::string& name)
{
    auto random {random_hex (6)};
    return config.local ? plain_file_name (name, 40) + "-" + random : random;
}

/* How long gcse-server may take to make a company with a full chart of
 * accounts, or to open one to say what it is. */
const std::chrono::milliseconds longest_task {300000};

std::string
company_directory (const Config& config, const std::string& slug)
{
    return config.data_dir + "/companies/" + slug;
}

/* The last line that a program wrote to its standard error that is the
 * JSON of an error, as a Failure; or @a otherwise. */
Failure
failure_of (const Finished& finished, const Failure& otherwise)
{
    std::istringstream lines {finished.err};
    std::string line;
    Failure found {otherwise};
    while (std::getline (lines, line))
    {
        boost::system::error_code unreadable;
        auto value {json::parse (line, unreadable)};
        if (unreadable || !value.is_object ())
            continue;
        const auto& object {value.as_object ()};
        auto code {object.if_contains ("code")};
        auto event {object.if_contains ("event")};
        if (!code || !code->is_string () || !event || !event->is_string () ||
            event->as_string () != "error")
            continue;
        found.code = std::string {code->as_string ()};
        auto detail {object.if_contains ("detail")};
        found.detail = detail && detail->is_string ()
            ? std::string {detail->as_string ()}
            : std::string {};
    }
    return found;
}

/* A connection to the database server of the settings, to its
 * maintenance database: for making and removing the companies' own. */
class Maintenance
{
public:
    explicit Maintenance (const Config::Postgres& server)
    {
        auto port {std::to_string (server.port)};
        const char* keywords[] {"host", "port", "user", "password", "dbname",
                                "connect_timeout", "application_name", nullptr};
        const char* values[] {server.host.c_str (), port.c_str (),
                              server.user.c_str (), server.password.c_str (),
                              "postgres", "10", "gcse-gateway", nullptr};
        m_connection = PQconnectdbParams (keywords, values, 0);
    }
    ~Maintenance ()
    {
        if (m_connection)
            PQfinish (m_connection);
    }
    Maintenance (const Maintenance&) = delete;
    Maintenance& operator= (const Maintenance&) = delete;

    bool connected () const
    {
        return m_connection && PQstatus (m_connection) == CONNECTION_OK;
    }

    /* Why the last thing failed, in the server's words: they name the
     * database and the role, never the password. */
    std::string why () const
    {
        std::string text {m_connection ? PQerrorMessage (m_connection)
                                       : "out of memory"};
        while (!text.empty () && (text.back () == '\n' || text.back () == ' '))
            text.pop_back ();
        return text;
    }

    bool execute (const std::string& statement)
    {
        auto result {PQexec (m_connection, statement.c_str ())};
        bool ok {result && PQresultStatus (result) == PGRES_COMMAND_OK};
        PQclear (result);
        return ok;
    }

    /* Whether there is a database of this name; nothing if the server did
     * not say. */
    std::optional<bool> has_database (const std::string& name)
    {
        const char* values[] {name.c_str ()};
        auto result {PQexecParams (m_connection,
                                   "SELECT 1 FROM pg_database WHERE datname = $1", 1,
                                   nullptr, values, nullptr, nullptr, 0)};
        std::optional<bool> there;
        if (result && PQresultStatus (result) == PGRES_TUPLES_OK)
            there = PQntuples (result) > 0;
        PQclear (result);
        return there;
    }

    /* How many bytes the database takes; nothing if the server did not
     * say. */
    std::optional<int64_t> database_size (const std::string& name)
    {
        const char* values[] {name.c_str ()};
        auto result {PQexecParams (m_connection,
                                   "SELECT pg_database_size (oid)::text FROM pg_database"
                                   " WHERE datname = $1",
                                   1, nullptr, values, nullptr, nullptr, 0)};
        std::optional<int64_t> size;
        if (result && PQresultStatus (result) == PGRES_TUPLES_OK &&
            PQntuples (result) == 1)
        {
            std::string text {PQgetvalue (result, 0, 0)};
            if (!text.empty () && text.size () < 19 &&
                text.find_first_not_of ("0123456789") == std::string::npos)
                size = std::stoll (text);
        }
        PQclear (result);
        return size;
    }

    /* The name as an identifier of SQL, quoted by the server's own rules. */
    std::string identifier (const std::string& name) const
    {
        auto quoted {PQescapeIdentifier (m_connection, name.data (), name.size ())};
        std::string text {quoted ? quoted : ""};
        PQfreemem (quoted);
        return text;
    }

    /* A text as a literal of SQL, likewise. */
    std::string literal (const std::string& text) const
    {
        auto quoted {PQescapeLiteral (m_connection, text.data (), text.size ())};
        std::string made {quoted ? quoted : ""};
        PQfreemem (quoted);
        return made;
    }

    /* One text that the server answers with; nothing if it did not answer,
     * or with no row. */
    std::optional<std::string> one_text (const char* statement, const std::string& value)
    {
        const char* values[] {value.c_str ()};
        auto result {PQexecParams (m_connection, statement, 1, nullptr, values, nullptr,
                                   nullptr, 0)};
        std::optional<std::string> text;
        if (result && PQresultStatus (result) == PGRES_TUPLES_OK && PQntuples (result) == 1)
            text = PQgetvalue (result, 0, 0);
        PQclear (result);
        return text;
    }

    /* Whether there is a role of this name; nothing if the server did not
     * say. */
    std::optional<bool> has_role (const std::string& name)
    {
        const char* values[] {name.c_str ()};
        auto result {PQexecParams (m_connection,
                                   "SELECT 1 FROM pg_roles WHERE rolname = $1", 1, nullptr,
                                   values, nullptr, nullptr, 0)};
        std::optional<bool> there;
        if (result && PQresultStatus (result) == PGRES_TUPLES_OK)
            there = PQntuples (result) > 0;
        PQclear (result);
        return there;
    }

    /* The role that owns the database; nothing if there is no such
     * database, or the server did not say. */
    std::optional<std::string> owner_of (const std::string& database)
    {
        return one_text ("SELECT r.rolname FROM pg_database d"
                         "  JOIN pg_roles r ON r.oid = d.datdba WHERE d.datname = $1",
                         database);
    }

    /* Make the role if it is not there, and give it this password, which
     * is sent as what the server stores of it and never as itself: no log
     * of statements holds it. The role signs in and can do nothing else
     * that a role can be let to. The gateway's role is made a member of
     * it, so that it can own a database in its name and look after it. */
    bool set_role (const std::string& role, const std::string& password, bool* made)
    {
        auto there {has_role (role)};
        if (!there)
            return false;
        auto stored {PQencryptPasswordConn (m_connection, password.c_str (), role.c_str (),
                                            nullptr)};
        if (!stored)
            return false;
        std::string statement {
            (*there ? "ALTER ROLE " : "CREATE ROLE ") + identifier (role) +
            (*there ? std::string {}
                    : std::string {" LOGIN NOSUPERUSER NOCREATEDB NOCREATEROLE"
                                   " NOREPLICATION"}) +
            " PASSWORD " + literal (stored)};
        PQfreemem (stored);
        if (!execute (statement))
            return false;
        if (made)
            *made = !*there;
        /* From version 16 the one who makes a role may hand it on but is
         * not in it; before, whoever may make roles may do either. */
        auto grant {"GRANT " + identifier (role) + " TO CURRENT_USER" +
                    (PQserverVersion (m_connection) >= 160000
                         ? " WITH INHERIT TRUE, SET TRUE"
                         : "")};
        return execute (grant);
    }

private:
    PGconn* m_connection = nullptr;
};

/* The name of a database that is one: what the gateway makes itself is
 * "gcse_" and hexadecimal digits; one that is taken in was named by
 * whoever runs the server, and is held to the same plain letters. */
bool
plain_database_name (const std::string& name)
{
    return !name.empty () && name.size () <= 63 &&
        std::all_of (name.begin (), name.end (), [] (char c)
                     {
                         return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                                c == '_';
                     });
}

/* The key that what a company's role signs in with is made from. */
std::optional<std::string>
role_key (const Config& config)
{
    return mail_key (config.mail_key_file ());
}

Result<void>
create_database (const Config& config, const std::string& name,
                 const std::string& role = "")
{
    Maintenance server {*config.postgres};
    if (!server.connected ())
        return std::unexpected (
            Failure {"storage.unreachable",
                     "The database server cannot be reached: " + server.why (), ""});
    bool made_role {false};
    if (!role.empty ())
    {
        auto key {role_key (config)};
        if (!key)
            return std::unexpected (Failure {
                "storage.failed",
                "The key of the server (mail.key in the data directory) cannot be "
                "read or made.",
                ""});
        if (!server.set_role (role, keyed_hash (*key, "postgres-role:" + role),
                              &made_role))
            return std::unexpected (Failure {
                "storage.failed",
                "The role of the company's database could not be made: " + server.why () +
                    " (the gateway's role needs CREATEROLE; or say company-roles = no "
                    "under [postgres])",
                ""});
    }
    auto failed {[&] (const char* what) -> Result<void>
                 {
                     auto why {server.why ()};
                     server.execute ("DROP DATABASE IF EXISTS " + server.identifier (name));
                     if (made_role)
                         server.execute ("DROP ROLE IF EXISTS " + server.identifier (role));
                     return std::unexpected (Failure {
                         "storage.failed", std::string {what} + why, ""});
                 }};
    if (!server.execute ("CREATE DATABASE " + server.identifier (name) +
                         (role.empty () ? std::string {}
                                        : " OWNER " + server.identifier (role)) +
                         " ENCODING 'UTF8' TEMPLATE template0"))
    {
        auto why {server.why ()};
        if (made_role)
            server.execute ("DROP ROLE IF EXISTS " + server.identifier (role));
        return std::unexpected (Failure {
            "storage.failed", "The database could not be made: " + why, ""});
    }
    /* Nobody gets into it but its owner, and those who are its owner by
     * being in that role: not the other companies' roles. That holds for
     * the gateway's own database and for one without a role of its own
     * too, which the gateway's role owns. */
    if (!server.execute ("REVOKE CONNECT, TEMPORARY ON DATABASE " +
                         server.identifier (name) + " FROM PUBLIC"))
        return failed ("The database could not be closed to others: ");
    return {};
}

/* Take away a database that was made a moment ago, and the role that was
 * made for it. */
void
drop_database (const Config& config, const std::string& name,
               const std::string& role = "")
{
    Maintenance server {*config.postgres};
    if (!server.connected ())
        return;
    server.execute ("DROP DATABASE IF EXISTS " + server.identifier (name));
    if (!role.empty ())
        server.execute ("DROP ROLE IF EXISTS " + server.identifier (role));
}

/* A role that the gateway made for a company is named as the company's
 * database is. */
bool
names_a_company_role (const std::string& role)
{
    return role.rfind ("gcse_", 0) == 0 && plain_database_name (role);
}

} // namespace

Result<bool>
control_database_set_up (const Config& config)
{
    /* A database that is not on the server at all is none that is set
     * up; a server that does not answer is something else. */
    if (config.postgres && !config.postgres->control_database.empty ())
    {
        Maintenance server {*config.postgres};
        if (!server.connected ())
            return std::unexpected (Failure {
                "storage.unreachable",
                "The database server cannot be reached: " + server.why (), ""});
        auto there {server.has_database (config.postgres->control_database)};
        if (!there)
            return std::unexpected (Failure {
                "storage.failed", "The database server did not answer: " + server.why (),
                ""});
        if (!*there)
            return false;
    }
    auto opened {Store::open (config.control_database ())};
    if (opened)
        return true;
    if (opened.error ().code == "store.missing")
        return false;
    return std::unexpected (opened.error ());
}

Result<void>
ensure_control_database (const Config& config)
{
    if (!config.postgres || config.postgres->control_database.empty ())
        return {};
    Maintenance server {*config.postgres};
    if (!server.connected ())
        return std::unexpected (
            Failure {"storage.unreachable",
                     "The database server cannot be reached: " + server.why (), ""});
    auto there {server.has_database (config.postgres->control_database)};
    if (!there)
        return std::unexpected (Failure {
            "storage.failed", "The database server did not answer: " + server.why (), ""});
    if (*there)
        return {};
    return create_database (config, config.postgres->control_database);
}

namespace
{

/* When a company was removed, in the name of what is left of it. */
std::string
stamp (int64_t seconds)
{
    auto when {static_cast<std::time_t> (seconds)};
    std::tm parts {};
    ::gmtime_r (&when, &parts);
    char text[32];
    std::strftime (text, sizeof text, "%Y%m%dT%H%M%SZ", &parts);
    return text;
}

/* The name of the database of a company that was removed: 59 characters,
 * of the 63 that there is room for. */
std::string
trash_database (const CompanyRecord& company)
{
    auto when {stamp (company.removed_at)};
    std::transform (when.begin (), when.end (), when.begin (), [] (char c)
                    { return c >= 'A' && c <= 'Z' ? static_cast<char> (c - 'A' + 'a') : c; });
    return "gcse_trash_" + company.id + "_" + when;
}

/* Give the database its name in the trash. One that has no database of
 * the old name any more was given it before. */
Result<void>
rename_database (const Config& config, const CompanyRecord& company)
{
    if (!config.postgres)
        return std::unexpected (Failure {
            "storage.unreachable", "The settings name no database server ([postgres]).",
            ""});
    Maintenance server {*config.postgres};
    if (!server.connected ())
        return std::unexpected (Failure {
            "storage.unreachable",
            "The database server cannot be reached: " + server.why (), ""});
    /* The book host has just let go of it, and the server may need a
     * moment to notice. */
    constexpr int tries = 10;
    for (int one = 1;; ++one)
    {
        auto there {server.has_database (company.storage_name)};
        if (there && !*there)
            return {};
        if (there && server.execute ("ALTER DATABASE " +
                                     server.identifier (company.storage_name) +
                                     " RENAME TO " +
                                     server.identifier (trash_database (company))))
            return {};
        if (one == tries)
            return std::unexpected (Failure {
                "storage.failed",
                "The database could not be put in the trash: " + server.why (), ""});
        std::this_thread::sleep_for (std::chrono::milliseconds {300});
    }
}

/* What the company was, beside its books, for whoever looks in the trash. */
void
write_label (const CompanyRecord& company, const std::string& directory)
{
    json::object label {{"id", company.id},
                        {"name", company.name},
                        {"organisation_number", company.organisation_number},
                        {"language", company.language},
                        {"timezone", company.timezone},
                        {"removed_at", gcse::http::rfc3339 (company.removed_at)},
                        {"removed_by", company.removed_by},
                        /* If not, the books may be locked still. */
                        {"clean_stop", company.clean_stop}};
    if (company.storage_kind == "postgres")
        label["database"] = trash_database (company);
    else
        label["file"] = company.storage_name;
    auto descriptor {::open ((directory + "/company.json").c_str (),
                             O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600)};
    if (descriptor < 0)
        return;
    auto text {json::serialize (label) + "\n"};
    [[maybe_unused]] auto written {::write (descriptor, text.data (), text.size ())};
    ::close (descriptor);
}

/* Move what there is of a removed company to the trash. Its directory
 * goes last: as long as that is where it was, this is not finished. */
Result<void>
put_in_trash (const Config& config, const CompanyRecord& company)
{
    auto directory {company_directory (config, company.slug)};
    struct stat there {};
    if (::lstat (directory.c_str (), &there) != 0 && errno == ENOENT)
        return {};
    auto target {trash_directory (config, company)};
    if (::lstat (target.c_str (), &there) == 0)
    {
        /* It has been moved: what is here was made afterwards, by a gateway
         * that was about to open the books. Nothing but its lock file is
         * taken away. */
        ::unlink ((directory + "/lock").c_str ());
        if (::rmdir (directory.c_str ()) != 0)
            return std::unexpected (Failure {
                "data-dir.failed",
                directory + " is left, though " + target + " is there: " +
                    std::strerror (errno), ""});
        return {};
    }
    if (company.storage_kind == "postgres")
        if (auto renamed {rename_database (config, company)}; !renamed)
            return renamed;
    auto trash {config.data_dir + "/trash"};
    if (::mkdir (trash.c_str (), 0700) != 0 && errno != EEXIST)
        return std::unexpected (Failure {
            "data-dir.failed", trash + " cannot be made: " + std::strerror (errno), ""});
    write_label (company, directory);
    if (::rename (directory.c_str (), target.c_str ()) != 0)
        return std::unexpected (Failure {
            "data-dir.failed",
            directory + " cannot be moved to the trash: " + std::strerror (errno), ""});
    return {};
}

/* The company's lock, held for as long as this lives: the one that the
 * gateway and the company's book host hold while either has its books. */
class CompanyLock
{
public:
    explicit CompanyLock (const std::string& directory)
        : m_descriptor {::open ((directory + "/lock").c_str (),
                                O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600)},
          m_missing {m_descriptor < 0 && errno == ENOENT}
    {
        m_held = m_descriptor >= 0 && ::flock (m_descriptor, LOCK_EX | LOCK_NB) == 0;
    }
    ~CompanyLock ()
    {
        if (m_descriptor >= 0)
            ::close (m_descriptor);
    }
    CompanyLock (const CompanyLock&) = delete;
    CompanyLock& operator= (const CompanyLock&) = delete;

    /* A company without a directory has no books that anyone can hold. */
    bool ours () const { return m_held || m_missing; }

private:
    int m_descriptor;
    bool m_missing;
    bool m_held = false;
};

Result<void>
private_directory (const std::string& path)
{
    if (::mkdir (path.c_str (), 0700) != 0)
        return std::unexpected (Failure {
            "data-dir.failed", path + " cannot be made: " + std::strerror (errno),
            ""});
    return {};
}

/* Take away what was put in place for a company that could not be made. */
void
undo (const Config& config, const CompanyRecord& company)
{
    auto directory {company_directory (config, company.slug)};
    if (company.storage_kind == "postgres")
        drop_database (config, company.storage_name, company.storage_role);
    else
        for (const char* suffix : {"", "-journal", "-wal", "-shm", ".LCK"})
            ::unlink ((directory + "/" + company.storage_name + suffix).c_str ());
    ::unlink ((directory + "/lock").c_str ());
    ::rmdir (directory.c_str ());
}

/* Copy a file to a place where there is none, for its owner alone, and
 * make sure of it on the disk. What is there if it fails is taken away. */
bool
copy_file (const std::string& source, const std::string& target)
{
    std::ifstream from {source, std::ios::binary};
    if (!from)
        return false;
    auto descriptor {::open (target.c_str (),
                             O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600)};
    if (descriptor < 0)
        return false;
    bool copied = true;
    char buffer[65536];
    while (copied && from)
    {
        from.read (buffer, sizeof buffer);
        auto count {from.gcount ()};
        copied = count == 0 || ::write (descriptor, buffer,
                                        static_cast<size_t> (count)) == count;
    }
    copied = copied && !from.bad ();
    copied = (::fsync (descriptor) == 0) && copied;
    ::close (descriptor);
    if (!copied)
        ::unlink (target.c_str ());
    return copied;
}

/* Whether the name is one that the book host gives the file of a
 * supporting document: 64 characters of 0-9 and a-f, on the shelf of the
 * first two of them. */
bool
names_a_document (const std::string& shelf, const std::string& name)
{
    return name.size () == 64 && name.compare (0, 2, shelf) == 0 &&
        name.find_first_not_of ("0123456789abcdef") == std::string::npos;
}

/* Copy the files of the supporting documents. Only files that have such a
 * name are taken, and no links: what else is in the directory that was
 * said is nothing to the company. What was copied is left for the caller
 * to take away if this fails. */
Result<void>
copy_documents (const std::string& source, const std::string& target)
{
    namespace fs = std::filesystem;
    auto failed {[] (const std::string& what)
                 {
                     return std::unexpected (Failure {
                         "storage.failed",
                         "The supporting documents could not be copied: " + what,
                         "documents"});
                 }};
    std::error_code fault;
    if (auto made {private_directory (target)}; !made)
        return std::unexpected (made.error ());
    for (fs::directory_iterator shelves {source, fault}, end;
         !fault && shelves != end; shelves.increment (fault))
    {
        auto shelf {shelves->path ().filename ().string ()};
        std::error_code unknown;
        if (shelf.size () != 2 || shelves->is_symlink (unknown) ||
            !shelves->is_directory (unknown))
            continue;
        std::error_code inner;
        bool made = false;
        for (fs::directory_iterator files {shelves->path (), inner};
             !inner && files != end; files.increment (inner))
        {
            auto name {files->path ().filename ().string ()};
            if (!names_a_document (shelf, name) || files->is_symlink (unknown) ||
                !files->is_regular_file (unknown))
                continue;
            if (!made)
                if (auto here {private_directory (target + "/" + shelf)}; !here)
                    return std::unexpected (here.error ());
            made = true;
            if (!copy_file (files->path ().string (),
                            target + "/" + shelf + "/" + name))
                return failed (name);
        }
        if (inner)
            return failed (inner.message ());
    }
    if (fault)
        return failed (fault.message ());
    return {};
}

/* Run gcse-server for a task on a company's books, and read the company
 * that it says it made or found. With @a told, all that it said. */
Result<CompanyRecord>
ask_book_host (const Config& config, CompanyRecord company,
               std::vector<std::string> arguments, json::object* told = nullptr)
{
    Spawn what;
    what.program = config.server_binary;
    what.arguments = std::move (arguments);
    what.arguments.insert (what.arguments.end (),
                           {"--language", company.language, "--timezone",
                            company.timezone});
    what.environment =
        child_environment ({{"GCSE_STORAGE_URI", storage_uri (config, company)}});
    auto done {run (what, longest_task)};
    if (!done)
        return std::unexpected (Failure {"host.not-started", done.error (), ""});
    if (done->ended.code != 0)
        return std::unexpected (failure_of (
            *done, {"host.failed",
                    "gcse-server ended with " +
                        (done->ended.signal
                             ? "signal " + std::to_string (done->ended.signal)
                             : "code " + std::to_string (done->ended.code)) +
                        ".",
                    ""}));
    boost::system::error_code unreadable;
    auto value {json::parse (done->out, unreadable)};
    auto text {[&] (const char* key) -> std::string
               {
                   if (unreadable || !value.is_object ())
                       return "";
                   auto found {value.as_object ().if_contains (key)};
                   return found && found->is_string ()
                       ? std::string {found->as_string ()}
                       : std::string {};
               }};
    company.id = text ("id");
    company.name = text ("name");
    company.organisation_number = text ("organisation_number");
    /* The id becomes a part of addresses and is looked up by: only what
     * the book host is known to make is taken. */
    if (company.id.size () != 32 ||
        company.id.find_first_not_of ("0123456789abcdef") != std::string::npos ||
        company.name.empty ())
        return std::unexpected (Failure {
            "host.failed", "gcse-server did not say which company it is.", ""});
    if (told)
        *told = value.as_object ();
    return company;
}

bool
known_language (const std::string& language)
{
    return language == "sv" || language == "en";
}

/* A time zone by its name in the system's own list, e.g.
 * "Europe/Stockholm": letters, digits and a few signs, and no way out of
 * the directory that the names are files in. */
bool
plain_timezone (const std::string& name)
{
    return !name.empty () && name.size () <= 64 && name.front () != '/' &&
        name.find ("..") == std::string::npos &&
        std::all_of (name.begin (), name.end (), [] (char c)
                     {
                         return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                                (c >= '0' && c <= '9') || c == '/' || c == '_' ||
                                c == '-' || c == '+';
                     });
}

Result<void>
check_where (const std::string& language, const std::string& timezone)
{
    if (!known_language (language))
        return std::unexpected (Failure {
            "company.language-unknown", "The language is sv or en.", "language"});
    if (!plain_timezone (timezone))
        return std::unexpected (Failure {
            "company.timezone-unknown",
            "The time zone is a name such as Europe/Stockholm.", "timezone"});
    return {};
}

/* One step of a path and nothing else: no way up, down or out. */
bool
one_step (const std::string& name)
{
    if (name.empty () || name.size () > 200 || name.front () == '.')
        return false;
    return std::none_of (name.begin (), name.end (), [] (unsigned char c)
                         { return c == '/' || c == '\\' || c < 0x20 || c == 0x7f; });
}

} // namespace

bool
plausible_company (const CompanyRecord& company)
{
    if (!one_step (company.slug))
        return false;
    if (company.storage_kind != "postgres" && !one_step (company.storage_name))
        return false;
    return check_where (company.language, company.timezone).has_value ();
}

std::string
company_directory (const Config& config, const CompanyRecord& company)
{
    return company_directory (config, company.slug);
}

std::map<std::string, int64_t>
measure_storage (const Config& config, const std::vector<CompanyRecord>& companies)
{
    std::map<std::string, int64_t> sizes;
    std::unique_ptr<Maintenance> server;
    for (const auto& company : companies)
    {
        /* The files of the company: its documents, and its books if they
         * are a file. Links are not followed, and what cannot be read is
         * not counted: a company that cannot be measured is none that
         * takes nothing, so it is left as it was measured last. */
        int64_t bytes {0};
        bool measured {true};
        std::error_code failure;
        std::filesystem::recursive_directory_iterator
            files {company_directory (config, company),
                   std::filesystem::directory_options::skip_permission_denied, failure},
            end;
        if (failure)
            measured = false;
        for (; !failure && files != end; files.increment (failure))
        {
            std::error_code unreadable;
            if (files->is_regular_file (unreadable) && !files->is_symlink (unreadable))
            {
                auto size {files->file_size (unreadable)};
                if (!unreadable)
                    bytes += static_cast<int64_t> (size);
            }
        }
        if (company.storage_kind == "postgres" && config.postgres)
        {
            if (!server)
                server = std::make_unique<Maintenance> (*config.postgres);
            auto size {server->connected () ? server->database_size (company.storage_name)
                                            : std::nullopt};
            if (size)
                bytes += *size;
            else
                measured = false;
        }
        if (measured)
            sizes.emplace (company.id, bytes);
    }
    return sizes;
}

std::optional<DatabaseLogin>
database_login (const Config& config, const CompanyRecord& company)
{
    if (company.storage_kind != "postgres" || !config.postgres)
        return std::nullopt;
    DatabaseLogin login;
    login.host = config.postgres->host;
    login.port = config.postgres->port;
    login.database = company.storage_name;
    if (company.storage_role.empty ())
    {
        login.user = config.postgres->user;
        login.password = config.postgres->password;
        return login;
    }
    /* What the role signs in with is made again each time, from the key
     * of the server and the name of the role: it is stored nowhere. */
    auto key {role_key (config)};
    if (!key)
        return std::nullopt;
    login.user = company.storage_role;
    login.password = keyed_hash (*key, "postgres-role:" + company.storage_role);
    return login;
}

std::string
storage_uri (const Config& config, const CompanyRecord& company)
{
    if (company.storage_kind == "postgres" && config.postgres)
    {
        /* Without the key nobody signs in as the company's role: the book
         * host is told of a database that it will not get into, and says
         * so. */
        auto login {database_login (config, company)};
        return "postgres://" + (login ? login->user : company.storage_role) + ":" +
            (login ? login->password : std::string {}) + "@" + config.postgres->host +
            ":" + std::to_string (config.postgres->port) + "/" + company.storage_name;
    }
    return "sqlite3://" + company_directory (config, company.slug) + "/" +
        company.storage_name;
}

Result<void>
make_company_database (const Config& config, const std::string& name,
                       const std::string& role)
{
    if (!config.postgres)
        return std::unexpected (Failure {
            "storage.unreachable", "The settings name no database server ([postgres]).",
            ""});
    if (!plain_database_name (name) || (!role.empty () && !plain_database_name (role)))
        return std::unexpected (Failure {
            "company.storage-unknown",
            "The name of a database is of a-z, 0-9 and '_'.", "database"});
    if (name == config.postgres->control_database)
        return std::unexpected (Failure {
            "company.storage-unknown",
            "That is the gateway's own database, not a company's.", "database"});
    return create_database (config, name, role);
}

void
forget_company_database (const Config& config, const std::string& name,
                         const std::string& role)
{
    if (config.postgres)
        drop_database (config, name, role);
}

void
forget_database_lock (const Config& config, const CompanyRecord& company)
{
    auto login {database_login (config, company)};
    if (!login)
        return;
    auto port {std::to_string (login->port)};
    const char* keywords[] {"host", "port", "user", "password", "dbname",
                            "connect_timeout", "application_name", nullptr};
    const char* values[] {login->host.c_str (), port.c_str (), login->user.c_str (),
                          login->password.c_str (), login->database.c_str (), "10",
                          "gcse-gateway", nullptr};
    auto connection {PQconnectdbParams (keywords, values, 0)};
    if (connection && PQstatus (connection) == CONNECTION_OK)
        PQclear (PQexec (connection, "DELETE FROM gnclock"));
    PQfinish (connection);
}

std::string
new_company_role (const Config& config, const std::string& database)
{
    return config.postgres && config.postgres->company_roles ? database : std::string {};
}

Result<int>
set_company_roles (const Config& config, const std::vector<CompanyRecord>& companies)
{
    int set {0};
    std::unique_ptr<Maintenance> server;
    for (const auto& company : companies)
    {
        if (company.storage_kind != "postgres" || company.storage_role.empty ())
            continue;
        if (!config.postgres)
            return std::unexpected (Failure {
                "storage.unreachable",
                "The settings name no database server ([postgres]).", ""});
        if (!server)
            server = std::make_unique<Maintenance> (*config.postgres);
        if (!server->connected ())
            return std::unexpected (Failure {
                "storage.unreachable",
                "The database server cannot be reached: " + server->why (), ""});
        auto key {role_key (config)};
        if (!key)
            return std::unexpected (Failure {
                "storage.failed",
                "The key of the server (mail.key in the data directory) cannot be "
                "read or made.",
                ""});
        if (!server->set_role (company.storage_role,
                               keyed_hash (*key, "postgres-role:" + company.storage_role),
                               nullptr))
            return std::unexpected (Failure {
                "storage.failed",
                "The role " + company.storage_role + " could not be given its password: " +
                    server->why (),
                ""});
        ++set;
    }
    return set;
}

Result<CompanyRecord>
create_company (const Config& config, Store& store, const NewCompany& wanted,
                const Actor& actor)
{
    if (!wanted.key.empty ())
        if (auto made {store.company_by_key (wanted.key)})
            return *made;
    /* Said before anything is put on the disk. */
    for (const char* what : {"companies", "storage"})
        if (auto no_more {store.full (what)})
            return std::unexpected (*no_more);
    if (wanted.name.empty () || wanted.name.size () > 200)
        return std::unexpected (
            Failure {"company.name-missing", "The company needs a name.", "name"});
    if (auto where {check_where (wanted.language, wanted.timezone)}; !where)
        return std::unexpected (where.error ());
    if (!wanted.administrator.empty () && !store.user (wanted.administrator))
        return std::unexpected (
            Failure {"user.not-found", "There is no such user.", "administrator"});

    CompanyRecord company;
    company.slug = new_slug (config, wanted.name);
    company.language = wanted.language;
    company.timezone = wanted.timezone;
    company.storage_kind = config.postgres ? "postgres" : "sqlite";
    company.storage_name =
        config.postgres ? "gcse_" + company.slug : book_file_of (config);
    company.storage_role = new_company_role (config, company.storage_name);
    if (auto made {private_directory (company_directory (config, company.slug))};
        !made)
        return std::unexpected (made.error ());
    if (config.postgres)
        if (auto made {create_database (config, company.storage_name,
                                        company.storage_role)};
            !made)
        {
            ::rmdir (company_directory (config, company.slug).c_str ());
            return std::unexpected (made.error ());
        }

    std::vector<std::string> arguments {
        "create",     "--name",     wanted.name,
        "--currency", wanted.currency, "--fiscal-year-start",
        wanted.fiscal_year_start};
    if (!wanted.organisation_number.empty ())
        arguments.insert (arguments.end (),
                          {"--organisation-number", wanted.organisation_number});
    if (!wanted.chart.empty ())
        arguments.insert (arguments.end (), {"--chart", wanted.chart});
    auto created {ask_book_host (config, company, std::move (arguments))};
    if (!created)
    {
        undo (config, company);
        return std::unexpected (created.error ());
    }
    auto added {store.add_company (*created, wanted.key, wanted.administrator, actor)};
    if (!added)
        undo (config, company);
    return added;
}

Result<AdoptedCompany>
adopt_company (const Config& config, Store& store, const ExistingCompany& existing,
               const Actor& actor)
{
    if (existing.file.empty () == existing.database.empty ())
        return std::unexpected (Failure {
            "company.storage-unknown",
            "Either a file or the name of a database says where the books are.",
            ""});
    if (auto where {check_where (existing.language, existing.timezone)}; !where)
        return std::unexpected (where.error ());
    if (!existing.administrator.empty () && !store.user (existing.administrator))
        return std::unexpected (
            Failure {"user.not-found", "There is no such user.", "administrator"});
    std::error_code unreadable;
    auto documents {existing.documents};
    if (documents.empty () && !existing.file.empty () &&
        std::filesystem::is_directory (existing.file + ".documents", unreadable))
        documents = existing.file + ".documents";
    if (!documents.empty () && !std::filesystem::is_directory (documents, unreadable))
        return std::unexpected (Failure {
            "storage.missing", documents + " is not a directory that can be read.",
            "documents"});

    CompanyRecord company;
    company.slug = random_hex (6);
    company.language = existing.language;
    company.timezone = existing.timezone;
    auto directory {company_directory (config, company.slug)};
    const auto book_file {book_file_of (config)};
    if (!existing.database.empty ())
    {
        if (!config.postgres)
            return std::unexpected (Failure {
                "company.storage-unknown",
                "The settings name no database server ([postgres]).", "database"});
        if (!plain_database_name (existing.database))
            return std::unexpected (Failure {
                "company.storage-unknown",
                "The name of a database is of a-z, 0-9 and '_'.", "database"});
        /* The gateway's own database holds no books. */
        if (existing.database == config.postgres->control_database)
            return std::unexpected (Failure {
                "company.storage-unknown",
                "That is the gateway's own database, not a company's.", "database"});
        company.storage_kind = "postgres";
        company.storage_name = existing.database;
        /* A database that a role of the gateway's making owns is reached
         * as that role again: one that was in the trash, or that came with
         * a backup. The role gets the password that this server makes for
         * it. Any other database is reached as the gateway's role, as it
         * was before there were such roles. */
        if (config.postgres->company_roles)
        {
            Maintenance server {*config.postgres};
            auto owner {server.connected () ? server.owner_of (existing.database)
                                            : std::nullopt};
            auto key {role_key (config)};
            if (owner && key && *owner != config.postgres->user &&
                names_a_company_role (*owner) &&
                server.set_role (*owner, keyed_hash (*key, "postgres-role:" + *owner),
                                 nullptr))
                company.storage_role = *owner;
        }
        if (auto made {private_directory (directory)}; !made)
            return std::unexpected (made.error ());
    }
    else
    {
        /* The book is copied: the gateway keeps its companies in its own
         * directory, and what it was given stays as it was. */
        if (!std::ifstream {existing.file, std::ios::binary})
            return std::unexpected (Failure {
                "storage.missing", existing.file + " cannot be read.", "file"});
        company.storage_kind = "sqlite";
        company.storage_name = book_file;
        if (auto made {private_directory (directory)}; !made)
            return std::unexpected (made.error ());
        /* After a stop that was not in good order, SQLite has what it needs
         * to put the book right in a file beside it. Without that file the
         * copy would be a book that is half written. */
        auto copied {copy_file (existing.file, directory + "/" + book_file)};
        for (const char* suffix : {"-journal", "-wal"})
            if (std::error_code none;
                copied && std::filesystem::exists (existing.file + suffix, none))
                copied = copy_file (existing.file + suffix,
                                    directory + "/" + book_file + suffix);
        if (!copied)
        {
            undo (config, company);
            return std::unexpected (Failure {
                "storage.failed", "The book could not be copied.", "file"});
        }
    }

    /* Only what is taken away on failure is what was put here: a
     * database that was there before is not the gateway's to remove. */
    auto files {directory + "/" + documents_directory};
    auto forget {[&]
                 {
                     std::error_code ignored;
                     std::filesystem::remove_all (files, ignored);
                     if (company.storage_kind == "sqlite")
                         undo (config, company);
                     else
                         ::rmdir (directory.c_str ());
                 }};
    if (!documents.empty ())
        if (auto copied {copy_documents (documents, files)}; !copied)
        {
            forget ();
            return std::unexpected (copied.error ());
        }
    json::object told;
    auto found {ask_book_host (config, company, {"info", "--documents", files}, &told)};
    if (!found)
    {
        forget ();
        return std::unexpected (found.error ());
    }
    if (store.company (found->id))
    {
        forget ();
        return std::unexpected (Failure {
            "company.exists", "The company is in the register already.", ""});
    }
    if (config.local)
    {
        /* Now it is known what the company is called, and its directory
         * is named after it. */
        auto named {plain_file_name (found->name, 40) + "-" + company.slug};
        auto target {company_directory (config, named)};
        if (::rename (directory.c_str (), target.c_str ()) != 0)
        {
            forget ();
            return std::unexpected (Failure {
                "data-dir.failed",
                target + " cannot be made: " + std::strerror (errno), ""});
        }
        company.slug = found->slug = named;
        directory = target;
        files = directory + "/" + documents_directory;
    }
    auto added {store.add_company (*found, "", existing.administrator, actor)};
    if (!added)
    {
        forget ();
        return std::unexpected (added.error ());
    }
    AdoptedCompany adopted;
    adopted.company = *added;
    if (auto about {told.if_contains ("documents")}; about && about->is_object ())
    {
        auto number {[&] (const char* key) -> int64_t
                     {
                         auto value {about->as_object ().if_contains (key)};
                         return value && value->is_int64 () ? value->as_int64 () : 0;
                     }};
        adopted.files = number ("files");
        adopted.missing = number ("missing");
        adopted.changed = number ("changed");
    }
    return adopted;
}

std::string
trash_directory (const Config& config, const CompanyRecord& company)
{
    return config.data_dir + "/trash/" + company.id + "-" + stamp (company.removed_at);
}

Result<CompanyRecord>
remove_company (const Config& config, Store& store, const std::string& id,
                const std::string& name, const Actor& actor,
                std::optional<Failure>* problem)
{
    auto company {store.company (id)};
    if (!company)
        return std::unexpected (
            Failure {"company.not-found", "There is no such company.", ""});
    if (name != company->name)
        return std::unexpected (Failure {
            "company.name-differs", "The name is not that of the company.", "name"});
    CompanyLock lock {company_directory (config, company->slug)};
    if (!lock.ours ())
        return std::unexpected (Failure {
            "company.lock-held",
            "The company's books are open: a gateway or a book host has them.", ""});
    /* One that was taken back from the trash and is removed again in the
     * same second would get the name of what is there already. */
    for (auto next {*company};; std::this_thread::sleep_for (std::chrono::milliseconds {100}))
    {
        next.removed_at = std::time (nullptr);
        struct stat there {};
        if (::lstat (trash_directory (config, next).c_str (), &there) != 0)
            break;
    }
    auto removed {store.remove_company (id, actor)};
    if (!removed)
        return removed;
    if (auto moved {put_in_trash (config, *removed)}; !moved && problem)
        *problem = moved.error ();
    return removed;
}

std::vector<Failure>
finish_removals (const Config& config, const Store& store)
{
    std::vector<Failure> failed;
    for (const auto& company : store.removed_companies ())
    {
        CompanyLock lock {company_directory (config, company.slug)};
        if (!lock.ours ())
            continue;
        if (auto moved {put_in_trash (config, company)}; !moved)
        {
            auto failure {moved.error ()};
            failure.detail = company.id + ": " + failure.detail;
            failed.push_back (std::move (failure));
        }
    }
    return failed;
}

Result<std::string>
read_catalog (const Config& config)
{
    Spawn what;
    what.program = config.server_binary;
    what.arguments = {"catalog", "--json"};
    /* It says whether it finds Typst too: the one that the book hosts will
     * be told of. */
    if (!config.pdf.typst.empty ())
    {
        what.arguments.push_back ("--typst");
        what.arguments.push_back (config.pdf.typst);
    }
    what.environment = child_environment ();
    auto done {run (what, std::chrono::seconds {60})};
    if (!done)
        return std::unexpected (Failure {"host.not-started", done.error (), ""});
    if (done->ended.code != 0)
        return std::unexpected (failure_of (
            *done, {"catalog.invalid", "gcse-server could not tell its catalog.", ""}));
    return done->out;
}

} // namespace gcse::gateway
