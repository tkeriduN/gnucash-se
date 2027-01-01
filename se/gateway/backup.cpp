// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file backup.cpp
 *  @brief Writing a company to one file, and reading such a file in.
 */

#include "backup.hpp"

#include "process.hpp"
#include "secrets.hpp"

#include <boost/json.hpp>

#include <sodium.h>
#include <sqlite3.h>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace json = boost::json;
namespace fs = std::filesystem;

namespace gcse::gateway
{

namespace
{

const char* book_name {"book.sqlite"};
/* Books that are in a database of PostgreSQL, as pg_dump writes them in
 * its own format (-Fc), which pg_restore reads. */
const char* dump_name {"book.pgdump"};
const char* manifest_name {"manifest.json"};
/* A database of many years is dumped and read in again within this. */
constexpr std::chrono::minutes longest_dump {120};

/* Whether the file of a backup is the books, in either form. */
bool
is_books (const std::string& name)
{
    return name == book_name || name == dump_name;
}
constexpr size_t block = 512;
/* What the eleven octal digits of a tar header hold. */
constexpr uint64_t largest_file = 077777777777ULL;
constexpr uint64_t largest_manifest = 64 * 1024 * 1024;
/* As many files of supporting documents as anybody has, and then some. */
constexpr size_t most_files = 2'000'000;

Failure
invalid (const std::string& what)
{
    return {"backup.invalid", "The file is not a backup that can be read: " + what, "file"};
}

Failure
failed (const std::string& what)
{
    return {"backup.failed", what, ""};
}

/* A file that is closed when it is let go of. */
class Descriptor
{
public:
    explicit Descriptor (int descriptor = -1) : m_descriptor {descriptor} {}
    ~Descriptor () { close (); }
    Descriptor (const Descriptor&) = delete;
    Descriptor& operator= (const Descriptor&) = delete;
    Descriptor (Descriptor&& other) noexcept : m_descriptor {other.m_descriptor}
    {
        other.m_descriptor = -1;
    }
    Descriptor& operator= (Descriptor&& other) noexcept
    {
        if (this != &other)
        {
            close ();
            m_descriptor = other.m_descriptor;
            other.m_descriptor = -1;
        }
        return *this;
    }
    explicit operator bool () const { return m_descriptor >= 0; }
    int get () const { return m_descriptor; }
    void close ()
    {
        if (m_descriptor >= 0)
            ::close (m_descriptor);
        m_descriptor = -1;
    }

private:
    int m_descriptor;
};

bool
write_all (int descriptor, const char* data, size_t count)
{
    while (count > 0)
    {
        auto written {::write (descriptor, data, count)};
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0)
            return false;
        data += written;
        count -= static_cast<size_t> (written);
    }
    return true;
}

/* Up to @a count bytes; fewer only at the end of the file, -1 on failure. */
ssize_t
read_some (int descriptor, char* data, size_t count)
{
    size_t got = 0;
    while (got < count)
    {
        auto more {::read (descriptor, data + got, count - got)};
        if (more < 0 && errno == EINTR)
            continue;
        if (more < 0)
            return -1;
        if (more == 0)
            break;
        got += static_cast<size_t> (more);
    }
    return static_cast<ssize_t> (got);
}

std::string
hex (const unsigned char* bytes, size_t count)
{
    static const char digits[] {"0123456789abcdef"};
    std::string text;
    text.reserve (count * 2);
    for (size_t at = 0; at < count; ++at)
    {
        text.push_back (digits[bytes[at] >> 4]);
        text.push_back (digits[bytes[at] & 15]);
    }
    return text;
}

class Sum
{
public:
    Sum () { crypto_hash_sha256_init (&m_state); }
    void add (const char* data, size_t count)
    {
        crypto_hash_sha256_update (&m_state,
                                   reinterpret_cast<const unsigned char*> (data), count);
    }
    std::string done ()
    {
        unsigned char out[crypto_hash_sha256_BYTES];
        crypto_hash_sha256_final (&m_state, out);
        return hex (out, sizeof out);
    }

private:
    crypto_hash_sha256_state m_state;
};

/* The size and the sum of a file that is this user's to read, and no
 * link. */
std::optional<BackupFile>
measured (const std::string& path, const std::string& name)
{
    Descriptor file {::open (path.c_str (), O_RDONLY | O_CLOEXEC | O_NOFOLLOW)};
    struct stat status {};
    if (!file || ::fstat (file.get (), &status) != 0 || !S_ISREG (status.st_mode))
        return std::nullopt;
    BackupFile found;
    found.name = name;
    Sum sum;
    std::array<char, 65536> buffer;
    while (true)
    {
        auto count {read_some (file.get (), buffer.data (), buffer.size ())};
        if (count < 0)
            return std::nullopt;
        if (count == 0)
            break;
        sum.add (buffer.data (), static_cast<size_t> (count));
        found.size += static_cast<uint64_t> (count);
    }
    found.sha256 = sum.done ();
    return found;
}

bool
all_of (const std::string& text, const char* allowed)
{
    return text.find_first_not_of (allowed) == std::string::npos;
}

/* Whether the name is that of the file of a supporting document, as it
 * is in the archive: documents/ab/ab… (64 digits). */
bool
names_a_document (const std::string& name)
{
    const std::string prefix {"documents/"};
    return name.size () == prefix.size () + 2 + 1 + 64 &&
        name.compare (0, prefix.size (), prefix) == 0 &&
        name[prefix.size () + 2] == '/' &&
        all_of (name.substr (prefix.size (), 2), "0123456789abcdef") &&
        all_of (name.substr (prefix.size () + 3), "0123456789abcdef") &&
        name.compare (prefix.size (), 2, name, prefix.size () + 3, 2) == 0;
}

/* --- The archive -------------------------------------------------------- */

/* The header of a file in a tar archive (POSIX ustar): its name and its
 * size, and nothing that says whose it was. */
std::array<char, block>
header_of (const std::string& name, uint64_t size, int64_t when)
{
    std::array<char, block> header {};
    auto put {[&] (size_t at, size_t width, const std::string& text)
              { std::memcpy (header.data () + at, text.data (), std::min (width, text.size ())); }};
    auto octal {[] (uint64_t value, size_t digits)
                {
                    std::string text (digits, '0');
                    for (size_t at = digits; at-- > 0; value >>= 3)
                        text[at] = static_cast<char> ('0' + (value & 7));
                    return text;
                }};
    put (0, 100, name);
    put (100, 8, "0000600");
    put (108, 8, "0000000");
    put (116, 8, "0000000");
    put (124, 12, octal (size, 11));
    put (136, 12, octal (static_cast<uint64_t> (std::max<int64_t> (when, 0)), 11));
    std::memset (header.data () + 148, ' ', 8);
    header[156] = '0';
    put (257, 6, "ustar");
    put (263, 2, "00");
    unsigned sum = 0;
    for (unsigned char byte : header)
        sum += byte;
    put (148, 8, octal (sum, 6));
    header[154] = '\0';
    header[155] = ' ';
    return header;
}

bool
pad (int out, uint64_t size)
{
    static const char zeros[block] {};
    auto over {size % block};
    return over == 0 || write_all (out, zeros, block - over);
}

/* What the header of a file in the archive says, if it is one that this
 * program writes: a plain file with a name and a size, and nothing else. */
struct Entry
{
    std::string name;
    uint64_t size = 0;
};

std::optional<Entry>
entry_of (const std::array<char, block>& header)
{
    unsigned stored = 0, sum = 0;
    for (size_t at = 148; at < 156; ++at)
    {
        char digit {header[at]};
        if (digit >= '0' && digit <= '7')
            stored = stored * 8 + static_cast<unsigned> (digit - '0');
        else if (digit != ' ' && digit != '\0')
            return std::nullopt;
    }
    for (size_t at = 0; at < block; ++at)
        sum += at >= 148 && at < 156 ? static_cast<unsigned char> (' ')
                                     : static_cast<unsigned char> (header[at]);
    if (sum != stored)
        return std::nullopt;
    /* A plain file, with the whole of its name here: no link, no
     * directory, no name that goes on in another field. */
    if ((header[156] != '0' && header[156] != '\0') || header[345] != '\0')
        return std::nullopt;
    Entry entry;
    entry.name.assign (header.data (), ::strnlen (header.data (), 100));
    for (size_t at = 124; at < 135; ++at)
    {
        char digit {header[at]};
        if (digit < '0' || digit > '7')
            return std::nullopt;
        entry.size = entry.size * 8 + static_cast<uint64_t> (digit - '0');
    }
    return entry;
}

bool
is_zero (const std::array<char, block>& header)
{
    return std::all_of (header.begin (), header.end (), [] (char byte) { return byte == 0; });
}

/* --- The manifest ------------------------------------------------------- */

std::string
manifest_text (const BackupManifest& manifest)
{
    json::array files;
    for (const auto& file : manifest.files)
        files.push_back (json::object {
            {"name", file.name}, {"size", file.size}, {"sha256", file.sha256}});
    char day[32] {};
    std::time_t when {static_cast<std::time_t> (manifest.made_at)};
    struct tm parts {};
    ::gmtime_r (&when, &parts);
    std::strftime (day, sizeof day, "%Y-%m-%dT%H:%M:%SZ", &parts);
    json::object text {{"format", manifest.format},
                       {"kind", "gnucash-se-company-backup"},
                       {"company",
                        json::object {{"id", manifest.id},
                                      {"name", manifest.name},
                                      {"organisation_number", manifest.organisation_number},
                                      {"language", manifest.language},
                                      {"timezone", manifest.timezone}}},
                       {"made_at", day},
                       {"made_at_seconds", manifest.made_at},
                       {"made_by", "GnuCash SE " + manifest.made_by},
                       {"files", std::move (files)}};
    return json::serialize (text) + "\n";
}

Result<BackupManifest>
manifest_of (const std::string& text)
{
    boost::system::error_code unreadable;
    auto parsed = json::parse (text, unreadable);
    if (unreadable || !parsed.is_object ())
        return std::unexpected (invalid ("its manifest is not JSON."));
    const auto& said {parsed.as_object ()};
    auto string_of {[] (const json::object& object, const char* key) -> std::optional<std::string>
                    {
                        auto value {object.if_contains (key)};
                        if (!value || !value->is_string ())
                            return std::nullopt;
                        const auto& text {value->as_string ()};
                        return std::string (text.data (), text.size ());
                    }};
    BackupManifest manifest;
    auto format {said.if_contains ("format")};
    auto kind {string_of (said, "kind")};
    if (!kind || *kind != "gnucash-se-company-backup")
        return std::unexpected (invalid ("it is not the backup of a company."));
    if (!format || !format->is_int64 () || format->as_int64 () != 1)
        return std::unexpected (Failure {
            "backup.newer",
            "The backup was made by a newer version of the program than this one "
            "reads.",
            "file"});
    auto company {said.if_contains ("company")};
    auto files {said.if_contains ("files")};
    if (!company || !company->is_object () || !files || !files->is_array ())
        return std::unexpected (invalid ("its manifest lacks the company or the files."));
    const auto& of {company->as_object ()};
    auto id {string_of (of, "id")};
    auto name {string_of (of, "name")};
    auto language {string_of (of, "language")};
    auto timezone {string_of (of, "timezone")};
    if (!id || id->size () != 32 || !all_of (*id, "0123456789abcdef") || !name ||
        name->empty () || name->size () > 500 || !language || !timezone)
        return std::unexpected (invalid ("its manifest does not say which company it is."));
    manifest.id = *id;
    manifest.name = *name;
    manifest.organisation_number = string_of (of, "organisation_number").value_or ("");
    manifest.language = *language;
    manifest.timezone = *timezone;
    if (auto when {said.if_contains ("made_at_seconds")}; when && when->is_int64 ())
        manifest.made_at = when->as_int64 ();
    manifest.made_by = string_of (said, "made_by").value_or ("");
    if (files->as_array ().empty () || files->as_array ().size () > most_files + 1)
        return std::unexpected (invalid ("its manifest lists no files, or too many."));
    std::set<std::string> seen;
    for (const auto& item : files->as_array ())
    {
        if (!item.is_object ())
            return std::unexpected (invalid ("its manifest lists something that is no file."));
        const auto& one {item.as_object ()};
        auto file_name {string_of (one, "name")};
        auto sum {string_of (one, "sha256")};
        auto size {one.if_contains ("size")};
        bool first {manifest.files.empty ()};
        if (!file_name || !sum || sum->size () != 64 || !all_of (*sum, "0123456789abcdef") ||
            !size || !(size->is_int64 () || size->is_uint64 ()) ||
            (size->is_int64 () && size->as_int64 () < 0))
            return std::unexpected (invalid ("its manifest lists a file without a size or a sum."));
        /* The books, then the supporting documents by the names that
         * the book host gives them: nothing with a path of its own. */
        if (first ? !is_books (*file_name) : !names_a_document (*file_name))
            return std::unexpected (invalid ("its manifest lists a file that does not belong "
                                             "in a backup."));
        if (!seen.insert (*file_name).second)
            return std::unexpected (invalid ("its manifest lists a file twice."));
        BackupFile file;
        file.name = *file_name;
        file.size = size->is_uint64 () ? size->as_uint64 ()
                                       : static_cast<uint64_t> (size->as_int64 ());
        file.sha256 = *sum;
        if (file.size > largest_file)
            return std::unexpected (invalid ("its manifest lists a file that is too large."));
        manifest.files.push_back (std::move (file));
    }
    return manifest;
}

/* --- Reading ------------------------------------------------------------ */

/* Read the archive through. With @a into, every file is written below
 * that directory as it is read; without, nothing is written. */
Result<BackupManifest>
read_through (const std::string& path, const std::string& into)
{
    /* The file itself and not what a link in its place leads to: the
     * folder can be one that others put things in. */
    Descriptor in {::open (path.c_str (), O_RDONLY | O_CLOEXEC | O_NOFOLLOW)};
    struct stat status {};
    if (!in || ::fstat (in.get (), &status) != 0 || !S_ISREG (status.st_mode))
        return std::unexpected (Failure {
            "backup.missing", path + " cannot be read, or is a link and not a file.",
            "file"});
    std::array<char, block> header;
    auto next {[&] () -> bool
               { return read_some (in.get (), header.data (), block) == static_cast<ssize_t> (block); }};
    if (!next ())
        return std::unexpected (invalid ("it is too short."));
    auto first {entry_of (header)};
    if (!first || first->name != manifest_name || first->size == 0 ||
        first->size > largest_manifest)
        return std::unexpected (invalid ("it does not begin with a manifest."));
    std::string text (first->size, '\0');
    if (read_some (in.get (), text.data (), text.size ()) != static_cast<ssize_t> (text.size ()))
        return std::unexpected (invalid ("it ends in its manifest."));
    std::array<char, block> filler;
    if (auto over {first->size % block};
        over != 0 && read_some (in.get (), filler.data (), block - over) !=
                         static_cast<ssize_t> (block - over))
        return std::unexpected (invalid ("it ends after its manifest."));
    auto manifest {manifest_of (text)};
    if (!manifest)
        return manifest;

    std::array<char, 65536> buffer;
    std::set<std::string> shelves;
    for (const auto& expected : manifest->files)
    {
        if (!next ())
            return std::unexpected (invalid ("it ends before " + expected.name + "."));
        auto entry {entry_of (header)};
        /* Exactly the files that the manifest lists, in its order: what
         * is unpacked is what was checked, and nothing more. */
        if (!entry || entry->name != expected.name || entry->size != expected.size)
            return std::unexpected (invalid ("it holds something else than its manifest "
                                             "lists, at " + expected.name + "."));
        Descriptor out;
        if (!into.empty ())
        {
            if (!is_books (expected.name))
            {
                auto shelf {into + "/" + expected.name.substr (0, std::strlen ("documents/ab"))};
                if (shelves.empty ())
                    if (auto made {private_directory (into + "/documents", true)}; !made)
                        return std::unexpected (made.error ());
                if (shelves.insert (shelf).second)
                    if (auto made {private_directory (shelf, true)}; !made)
                        return std::unexpected (made.error ());
            }
            out = Descriptor {::open ((into + "/" + expected.name).c_str (),
                                      O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW,
                                      0600)};
            if (!out)
                return std::unexpected (failed ("The backup could not be unpacked: " +
                                                std::string {std::strerror (errno)}));
        }
        Sum sum;
        for (uint64_t left = expected.size; left > 0;)
        {
            auto want {static_cast<size_t> (std::min<uint64_t> (left, buffer.size ()))};
            if (read_some (in.get (), buffer.data (), want) != static_cast<ssize_t> (want))
                return std::unexpected (invalid ("it ends in " + expected.name + "."));
            sum.add (buffer.data (), want);
            if (out && !write_all (out.get (), buffer.data (), want))
                return std::unexpected (failed ("The backup could not be unpacked: " +
                                                std::string {std::strerror (errno)}));
            left -= want;
        }
        if (sum.done () != expected.sha256)
            return std::unexpected (invalid (expected.name + " is not what it was when the "
                                             "backup was made."));
        if (out && ::fsync (out.get ()) != 0)
            return std::unexpected (failed ("The backup could not be unpacked."));
        if (auto over {expected.size % block};
            over != 0 && read_some (in.get (), filler.data (), block - over) !=
                             static_cast<ssize_t> (block - over))
            return std::unexpected (invalid ("it ends after " + expected.name + "."));
    }
    /* The end: nothing but the empty blocks that end an archive. */
    while (true)
    {
        auto count {read_some (in.get (), header.data (), block)};
        if (count == 0)
            break;
        if (count != static_cast<ssize_t> (block) || !is_zero (header))
            return std::unexpected (invalid ("it holds more than its manifest lists."));
    }
    return manifest;
}

/* A directory and all in it, away. */
void
remove_all (const std::string& directory)
{
    std::error_code ignored;
    fs::remove_all (directory, ignored);
}

/* The mark of who has the books open belongs to the books that are open.
 * In a copy it names nobody, and would keep everybody out of it. (The
 * table is not there in books that no program has opened yet.) */
void
forget_lock (sqlite3* books)
{
    sqlite3_exec (books, "DELETE FROM gnclock", nullptr, nullptr, nullptr);
}

void
forget_lock_in (const std::string& file)
{
    sqlite3* books = nullptr;
    if (sqlite3_open_v2 (file.c_str (), &books, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK)
        forget_lock (books);
    sqlite3_close (books);
}

/* The books as they are at one moment, copied by SQLite itself: also
 * while the book host has them open. */
Result<void>
copy_books (const std::string& from, const std::string& to)
{
    sqlite3* source = nullptr;
    sqlite3* target = nullptr;
    auto closed {[&] (Result<void> result)
                 {
                     sqlite3_close (source);
                     sqlite3_close (target);
                     if (!result)
                         ::unlink (to.c_str ());
                     return result;
                 }};
    /* Opened to be written as well, though nothing is: what a book host
     * that ended badly left half done is put right by whoever opens the
     * file next, and that takes the right to write. */
    if (sqlite3_open_v2 (from.c_str (), &source, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK)
        return closed (std::unexpected (failed ("The company's books cannot be opened.")));
    sqlite3_busy_timeout (source, 20000);
    if (sqlite3_open_v2 (to.c_str (), &target, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
                         nullptr) != SQLITE_OK)
        return closed (std::unexpected (failed ("The copy of the books cannot be written.")));
    auto backup {sqlite3_backup_init (target, "main", source, "main")};
    if (!backup)
        return closed (std::unexpected (failed ("The company's books cannot be copied.")));
    int step {SQLITE_OK};
    int waited {0};
    while ((step = sqlite3_backup_step (backup, 4096)) == SQLITE_OK ||
           ((step == SQLITE_BUSY || step == SQLITE_LOCKED) && ++waited < 400))
        if (step != SQLITE_OK)
            sqlite3_sleep (50);
    sqlite3_backup_finish (backup);
    if (step != SQLITE_DONE)
        return closed (std::unexpected (failed ("The company's books could not be copied: " +
                                                std::string {sqlite3_errstr (step)})));
    forget_lock (target);
    return closed ({});
}

/* Run a tool of PostgreSQL on the database of a company's books, signed
 * in as @a login. The password is in the environment of the tool and
 * nowhere else. */
Result<void>
run_tool (const char* tool, const DatabaseLogin& login,
          std::vector<std::string> arguments)
{
    auto program {gcse::find_program (tool)};
    if (program.find ('/') == std::string::npos)
        return std::unexpected (Failure {
            "backup.tool-missing",
            std::string {tool} + " is not found. Books that are in PostgreSQL are backed "
                                 "up and read in with the client programs of PostgreSQL "
                                 "(the package postgresql-client).",
            ""});
    gcse::Spawn what;
    what.program = program;
    what.arguments = {"--host", login.host, "--port", std::to_string (login.port),
                      "--username", login.user, "--no-password"};
    what.arguments.insert (what.arguments.end (), arguments.begin (), arguments.end ());
    what.environment = gcse::child_environment (
        {{"PGPASSWORD", login.password}, {"PGCONNECT_TIMEOUT", "10"}});
    auto done {gcse::run (what, longest_dump)};
    if (!done)
        return std::unexpected (failed (std::string {tool} + ": " + done.error ()));
    if (done->ended.code != 0)
    {
        /* What the tool said last: it names the database and the role, and
         * never the password. */
        auto said {done->err};
        while (!said.empty () && (said.back () == '\n' || said.back () == ' '))
            said.pop_back ();
        if (auto line {said.rfind ('\n')}; line != std::string::npos)
            said = said.substr (line + 1);
        if (said.size () > 400)
            said.resize (400);
        return std::unexpected (failed (std::string {tool} + " failed: " + said));
    }
    return {};
}

/* The books of a company that are in PostgreSQL, as they are at one
 * moment, to the file @a to: also while the book host has them open. */
Result<void>
dump_books (const Config& config, const CompanyRecord& company, const std::string& to)
{
    auto login {database_login (config, company)};
    if (!login)
        return std::unexpected (Failure {
            "storage.unreachable",
            "How the company's database is signed in to is not known: the settings "
            "have no [postgres], or the key of the server cannot be read.",
            ""});
    return run_tool ("pg_dump", *login,
                     {"--format=custom", "--no-owner", "--no-privileges", "--file", to,
                      login->database});
}

/* Read what dump_books() wrote into the company's database, which is
 * empty: everything or nothing. */
Result<void>
load_books (const Config& config, const CompanyRecord& company, const std::string& from)
{
    auto login {database_login (config, company)};
    if (!login)
        return std::unexpected (Failure {
            "storage.unreachable",
            "How the company's database is signed in to is not known: the settings "
            "have no [postgres], or the key of the server cannot be read.",
            ""});
    return run_tool ("pg_restore", *login,
                     {"--no-owner", "--no-privileges", "--single-transaction", "--dbname",
                      login->database, from});
}

/* Write the company to the file @a path, which was made for it a moment
 * ago and is open as @a out. On failure the file is taken away. */
Result<BackupMade>
fill_backup (const Config& config, const CompanyRecord& found, const std::string& path,
             Descriptor& out, int64_t now)
{
    const auto* company {&found};
    bool in_database {company->storage_kind == "postgres"};
    auto home {company_directory (config, *company)};
    std::error_code fault;
    auto books {path + ".books"};
    auto give_up {[&] (Failure failure) -> Result<BackupMade>
                  {
                      ::unlink (path.c_str ());
                      ::unlink (books.c_str ());
                      return std::unexpected (std::move (failure));
                  }};
    ::unlink (books.c_str ());
    /* The copy is this user's alone from its first byte, whatever the
     * program that writes it would have made it. */
    {
        Descriptor mine {::open (books.c_str (),
                                 O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600)};
        if (!mine)
            return give_up (failed ("The copy of the books cannot be written: " +
                                    std::string {std::strerror (errno)}));
    }
    if (auto copied {in_database ? dump_books (config, *company, books)
                                 : copy_books (home + "/" + company->storage_name, books)};
        !copied)
        return give_up (copied.error ());
    ::chmod (books.c_str (), 0600);
    const std::string books_as {in_database ? dump_name : book_name};

    BackupMade made;
    made.path = path;
    auto& manifest {made.manifest};
    manifest.id = company->id;
    manifest.name = company->name;
    manifest.organisation_number = company->organisation_number;
    manifest.language = company->language;
    manifest.timezone = company->timezone;
    manifest.made_at = now;
    manifest.made_by = GCSE_VERSION;
    auto measured_books {measured (books, books_as)};
    if (!measured_books)
        return give_up (failed ("The copy of the books cannot be read."));
    manifest.files.push_back (*measured_books);
    /* The files of the supporting documents: those with the names that
     * the book host gives them, and no links. They are written once and
     * never changed. */
    std::vector<std::string> names;
    auto documents {home + "/documents"};
    for (fs::directory_iterator shelves {documents, fault}, end; !fault && shelves != end;
         shelves.increment (fault))
    {
        std::error_code unknown;
        auto shelf {shelves->path ().filename ().string ()};
        if (shelf.size () != 2 || shelves->is_symlink (unknown) ||
            !shelves->is_directory (unknown))
            continue;
        std::error_code inner;
        for (fs::directory_iterator files {shelves->path (), inner}; !inner && files != end;
             files.increment (inner))
        {
            auto name {"documents/" + shelf + "/" + files->path ().filename ().string ()};
            if (names_a_document (name) && !files->is_symlink (unknown) &&
                files->is_regular_file (unknown))
                names.push_back (std::move (name));
        }
    }
    if (names.size () > most_files)
        return give_up (failed ("The company has more supporting documents than a "
                                "backup holds."));
    std::sort (names.begin (), names.end ());
    for (const auto& name : names)
    {
        auto file {measured (home + "/" + name, name)};
        if (!file)
            return give_up (failed ("A supporting document cannot be read: " + name));
        manifest.files.push_back (std::move (*file));
    }
    for (const auto& file : manifest.files)
        if (file.size > largest_file)
            return give_up (failed (file.name + " is larger than a backup holds."));

    auto put {[&] (const std::string& name, const std::string& from, uint64_t size,
                   const std::string* text) -> bool
              {
                  auto header {header_of (name, size, now)};
                  if (!write_all (out.get (), header.data (), block))
                      return false;
                  if (text)
                      return write_all (out.get (), text->data (), text->size ()) &&
                          pad (out.get (), size);
                  Descriptor in {::open (from.c_str (), O_RDONLY | O_CLOEXEC | O_NOFOLLOW)};
                  if (!in)
                      return false;
                  std::array<char, 65536> buffer;
                  uint64_t left {size};
                  while (left > 0)
                  {
                      auto want {static_cast<size_t> (std::min<uint64_t> (left, buffer.size ()))};
                      if (read_some (in.get (), buffer.data (), want) !=
                              static_cast<ssize_t> (want) ||
                          !write_all (out.get (), buffer.data (), want))
                          return false;
                      left -= want;
                  }
                  return pad (out.get (), size);
              }};
    auto text {manifest_text (manifest)};
    bool written {put (manifest_name, "", text.size (), &text)};
    for (const auto& file : manifest.files)
        written = written &&
            put (file.name, is_books (file.name) ? books : home + "/" + file.name,
                 file.size, nullptr);
    static const char end[2 * block] {};
    written = written && write_all (out.get (), end, sizeof end) &&
        ::fsync (out.get ()) == 0;
    ::unlink (books.c_str ());
    if (!written)
        return give_up (failed ("The backup could not be written: " +
                                std::string {std::strerror (errno)}));
    struct stat status {};
    if (::fstat (out.get (), &status) == 0)
        made.size = static_cast<uint64_t> (status.st_size);
    return made;
}

} // namespace

std::string
plain_file_name (const std::string& name, size_t longest)
{
    /* The letters of Swedish and their neighbours, as UTF-8, and what
     * they are written as where only ASCII will do. */
    static const std::pair<const char*, char> nearest[] {
        {"å", 'a'}, {"ä", 'a'}, {"ö", 'o'}, {"Å", 'A'}, {"Ä", 'A'}, {"Ö", 'O'},
        {"é", 'e'}, {"è", 'e'}, {"É", 'E'}, {"ü", 'u'}, {"Ü", 'U'}, {"ø", 'o'},
        {"Ø", 'O'}, {"æ", 'a'}, {"Æ", 'A'}, {"á", 'a'}, {"à", 'a'}, {"ñ", 'n'}};
    std::string plain;
    bool gap = false;
    for (size_t at = 0; at < name.size () && plain.size () < longest;)
    {
        unsigned char byte {static_cast<unsigned char> (name[at])};
        char letter = 0;
        size_t width = 1;
        if (byte < 128)
        {
            if ((byte >= '0' && byte <= '9') || (byte >= 'a' && byte <= 'z') ||
                (byte >= 'A' && byte <= 'Z'))
                letter = static_cast<char> (byte);
        }
        else
        {
            width = byte >= 0xf0 ? 4 : byte >= 0xe0 ? 3 : byte >= 0xc0 ? 2 : 1;
            for (const auto& [from, to] : nearest)
                if (name.compare (at, std::strlen (from), from) == 0)
                    letter = to;
        }
        at += width;
        if (!letter)
        {
            gap = !plain.empty ();
            continue;
        }
        if (gap && plain.size () + 1 < longest)
            plain.push_back ('-');
        gap = false;
        plain.push_back (letter);
    }
    return plain.empty () ? "company" : plain;
}

Result<BackupMade>
back_up_company (const Config& config, const Store& store, const std::string& id,
                 const std::string& directory, int64_t now)
{
    auto company {store.company (id)};
    if (!company)
        return std::unexpected (
            Failure {"company.not-found", "There is no such company.", ""});
    std::error_code fault;
    if (!fs::is_directory (directory, fault))
        return std::unexpected (Failure {
            "backup.directory", directory + " is not a directory that can be written to.",
            "directory"});
    /* A name that says what it is and of which day; never one that is
     * taken. */
    char day[16] {};
    std::time_t when {static_cast<std::time_t> (now)};
    struct tm parts {};
    ::localtime_r (&when, &parts);
    std::strftime (day, sizeof day, "%Y-%m-%d", &parts);
    auto stem {directory + "/" + plain_file_name (company->name, 60) + "-" + day};
    Descriptor out;
    std::string path;
    for (int number = 1; number < 1000 && !out; ++number)
    {
        path = stem + (number > 1 ? "-" + std::to_string (number) : "") + backup_suffix;
        out = Descriptor {::open (path.c_str (),
                                  O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600)};
        if (!out && errno != EEXIST)
            return std::unexpected (Failure {
                "backup.directory",
                path + " cannot be written: " + std::strerror (errno), "directory"});
    }
    if (!out)
        return std::unexpected (failed ("There are too many backups of this day."));
    return fill_backup (config, *company, path, out, now);
}

Result<BackupManifest>
read_backup (const std::string& path)
{
    return read_through (path, "");
}

std::optional<BackupManifest>
peek_backup (const std::string& path)
{
    Descriptor in {::open (path.c_str (), O_RDONLY | O_CLOEXEC | O_NOFOLLOW)};
    struct stat status {};
    if (!in || ::fstat (in.get (), &status) != 0 || !S_ISREG (status.st_mode))
        return std::nullopt;
    std::array<char, block> header;
    if (read_some (in.get (), header.data (), block) != static_cast<ssize_t> (block))
        return std::nullopt;
    auto first {entry_of (header)};
    if (!first || first->name != manifest_name || first->size == 0 ||
        first->size > largest_manifest)
        return std::nullopt;
    std::string text (first->size, '\0');
    if (read_some (in.get (), text.data (), text.size ()) != static_cast<ssize_t> (text.size ()))
        return std::nullopt;
    auto manifest {manifest_of (text)};
    if (!manifest)
        return std::nullopt;
    return *manifest;
}

bool
names_a_backup (const std::string& name)
{
    const std::string suffix {backup_suffix};
    return name.size () > suffix.size () && name.size () <= 255 &&
        name.front () != '.' && name.find ('/') == std::string::npos &&
        name.find ('\0') == std::string::npos &&
        name.compare (name.size () - suffix.size (), suffix.size (), suffix) == 0;
}

Result<AdoptedCompany>
restore_company (const Config& config, Store& store, const std::string& path,
                 const std::string& administrator, const Actor& actor)
{
    /* Unpacked into a place of the gateway's own that nobody else gets
     * into, and taken away again whatever becomes of it. */
    auto unpacked {config.data_dir + "/tmp"};
    if (auto made {private_directory (unpacked, true)}; !made)
        return std::unexpected (made.error ());
    unpacked += "/restore-" + random_hex (8);
    if (auto made {private_directory (unpacked, true)}; !made)
        return std::unexpected (made.error ());
    auto manifest {read_through (path, unpacked)};
    if (!manifest)
    {
        remove_all (unpacked);
        return std::unexpected (manifest.error ());
    }
    if (auto there {store.company (manifest->id)})
    {
        remove_all (unpacked);
        return std::unexpected (Failure {
            "company.exists",
            "The company is here already, as " + there->name +
                ". A backup is not read in over a company: take the company "
                "away first, if the backup is what is to be kept.",
            ""});
    }
    ExistingCompany existing;
    std::error_code none;
    if (fs::is_directory (unpacked + "/documents", none))
        existing.documents = unpacked + "/documents";
    existing.language = manifest->language;
    existing.timezone = manifest->timezone;
    existing.administrator = administrator;
    if (manifest->files.front ().name == dump_name)
    {
        /* Books that were in a database get a new one here, with a role
         * of its own where companies have them, and are read into it. */
        if (!config.postgres)
        {
            remove_all (unpacked);
            return std::unexpected (Failure {
                "backup.needs-postgres",
                "The books of this backup were in PostgreSQL, and are read into a "
                "database: the settings name no database server ([postgres]).",
                ""});
        }
        CompanyRecord into;
        into.storage_kind = "postgres";
        into.storage_name = "gcse_" + random_hex (6);
        into.storage_role = new_company_role (config, into.storage_name);
        auto made {make_company_database (config, into.storage_name, into.storage_role)};
        if (made)
            made = load_books (config, into, unpacked + "/" + dump_name);
        if (!made)
        {
            forget_company_database (config, into.storage_name, into.storage_role);
            remove_all (unpacked);
            return std::unexpected (made.error ());
        }
        forget_database_lock (config, into);
        existing.database = into.storage_name;
        auto adopted {adopt_company (config, store, existing, actor)};
        if (!adopted)
            forget_company_database (config, into.storage_name, into.storage_role);
        remove_all (unpacked);
        return adopted;
    }
    existing.file = unpacked + "/" + book_name;
    /* Nobody has these books open: they were unpacked a moment ago, where
     * only the gateway gets in. A mark in them that says otherwise came
     * with a copy that another program took. */
    forget_lock_in (existing.file);
    auto adopted {adopt_company (config, store, existing, actor)};
    remove_all (unpacked);
    return adopted;
}

/* --- The whole server ------------------------------------------------------ */

namespace
{

const char* server_kind {"gnucash-se-server-backup"};
const char* control_name {"control.sqlite"};
const char* key_name {"mail.key"};
const char* server_manifest {"manifest.json"};

/* "companies/ID.gcse-backup", for the company with that id. */
std::string
company_file (const std::string& id)
{
    return "companies/" + id + backup_suffix;
}

/* The id, if the name is that of the backup of a company in the backup of
 * a server. */
std::optional<std::string>
company_of_file (const std::string& name)
{
    const std::string prefix {"companies/"}, suffix {backup_suffix};
    if (name.size () != prefix.size () + 32 + suffix.size () ||
        name.compare (0, prefix.size (), prefix) != 0 ||
        name.compare (name.size () - suffix.size (), suffix.size (), suffix) != 0)
        return std::nullopt;
    auto id {name.substr (prefix.size (), 32)};
    if (!all_of (id, "0123456789abcdef"))
        return std::nullopt;
    return id;
}

bool
write_file (const std::string& path, const std::string& text)
{
    Descriptor out {::open (path.c_str (),
                            O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600)};
    return out && ::fchmod (out.get (), 0600) == 0 &&
        write_all (out.get (), text.data (), text.size ()) && ::fsync (out.get ()) == 0;
}

/* Copy a file that is this user's to a place where there is none. */
bool
copy_plain (const std::string& from, const std::string& to)
{
    Descriptor in {::open (from.c_str (), O_RDONLY | O_CLOEXEC | O_NOFOLLOW)};
    Descriptor out {::open (to.c_str (),
                            O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600)};
    /* A default ACL of the directory can give more than the mode asked
     * for. */
    if (!in || !out || ::fchmod (out.get (), 0600) != 0)
        return false;
    std::array<char, 65536> buffer;
    while (true)
    {
        auto count {read_some (in.get (), buffer.data (), buffer.size ())};
        if (count < 0)
            return false;
        if (count == 0)
            break;
        if (!write_all (out.get (), buffer.data (), static_cast<size_t> (count)))
            return false;
    }
    return ::fsync (out.get ()) == 0;
}

void
sync_directory (const std::string& path)
{
    Descriptor directory {::open (path.c_str (), O_RDONLY | O_DIRECTORY | O_CLOEXEC)};
    if (directory)
        ::fsync (directory.get ());
}

/* What SQLite keeps beside a database while it is open. */
void
forget_beside (const std::string& file)
{
    for (const char* suffix : {"-wal", "-shm", "-journal"})
        ::unlink ((file + suffix).c_str ());
}

std::string
as_utc (int64_t seconds, const char* form)
{
    char text[40] {};
    std::time_t when {static_cast<std::time_t> (seconds)};
    struct tm parts {};
    ::gmtime_r (&when, &parts);
    std::strftime (text, sizeof text, form, &parts);
    return text;
}

/* What the manifest of the backup of a server says, checked as far as its
 * own words go. */
struct ServerManifest
{
    int64_t made_at = 0;
    std::vector<BackupFile> files;
    /* The companies, by id: the name that they had. */
    std::map<std::string, std::string> companies;
    bool key = false;
};

Result<ServerManifest>
server_manifest_of (const std::string& text)
{
    boost::system::error_code unreadable;
    auto parsed = json::parse (text, unreadable);
    if (unreadable || !parsed.is_object ())
        return std::unexpected (invalid ("its manifest is not JSON."));
    const auto& said {parsed.as_object ()};
    auto text_of {[] (const json::object& object, const char* key) -> std::string
                  {
                      auto value {object.if_contains (key)};
                      if (!value || !value->is_string ())
                          return {};
                      const auto& found {value->as_string ()};
                      return std::string (found.data (), found.size ());
                  }};
    if (text_of (said, "kind") != server_kind)
        return std::unexpected (invalid ("it is not the backup of a server."));
    auto format {said.if_contains ("format")};
    if (!format || !format->is_int64 () || format->as_int64 () != 1)
        return std::unexpected (Failure {
            "backup.newer",
            "The backup was made by a newer version of the program than this one "
            "reads.",
            "file"});
    ServerManifest manifest;
    if (auto when {said.if_contains ("made_at_seconds")}; when && when->is_int64 ())
        manifest.made_at = when->as_int64 ();
    auto files {said.if_contains ("files")};
    if (!files || !files->is_array () || files->as_array ().size () > 1'000'000)
        return std::unexpected (invalid ("its manifest lists no files."));
    std::set<std::string> seen;
    for (const auto& item : files->as_array ())
    {
        if (!item.is_object ())
            return std::unexpected (invalid ("its manifest lists something that is no file."));
        const auto& one {item.as_object ()};
        BackupFile file;
        file.name = text_of (one, "name");
        file.sha256 = text_of (one, "sha256");
        auto size {one.if_contains ("size")};
        if (file.sha256.size () != 64 || !all_of (file.sha256, "0123456789abcdef") ||
            !size || !size->is_int64 () || size->as_int64 () < 0)
            return std::unexpected (invalid ("its manifest lists a file without a size or a sum."));
        file.size = static_cast<uint64_t> (size->as_int64 ());
        /* Only the names that such a backup has: nothing with a path of
         * its own. */
        auto company {company_of_file (file.name)};
        if (file.name != control_name && file.name != key_name && !company)
            return std::unexpected (invalid ("its manifest lists a file that does not belong "
                                             "in a backup."));
        if (!seen.insert (file.name).second)
            return std::unexpected (invalid ("its manifest lists a file twice."));
        if (company)
            manifest.companies.emplace (*company, std::string {});
        manifest.key = manifest.key || file.name == key_name;
        manifest.files.push_back (std::move (file));
    }
    if (!seen.count (control_name))
        return std::unexpected (invalid ("it lacks the control database."));
    return manifest;
}

/* Whether the directory has anything in it. */
bool
holds_something (const std::string& directory)
{
    std::error_code fault;
    fs::directory_iterator entries {directory, fault};
    return !fault && entries != fs::directory_iterator {};
}

} // namespace

Result<ServerBackupMade>
back_up_server (const Config& config, const std::string& directory, int64_t now,
                bool with_key)
{
    std::error_code fault;
    if (!fs::is_directory (directory, fault))
        return std::unexpected (Failure {
            "backup.directory", directory + " is not a directory that can be written to.",
            "directory"});
    ServerBackupMade made;
    made.made_at = now;
    made.path = directory + "/" + server_backup_prefix + as_utc (now, "%Y%m%dT%H%M%SZ");
    /* Under another name until all of it is there: what has the name of a
     * backup is a whole one. */
    auto partial {made.path + ".partial"};
    struct stat status {};
    if (::lstat (made.path.c_str (), &status) == 0)
        return std::unexpected (Failure {
            "backup.directory", made.path + " is there already: a backup of this second.",
            "directory"});
    /* (A default ACL of the directory can give more than the mode asked
     * for: the modes are set once more, here and below.) */
    if (::mkdir (partial.c_str (), 0700) != 0 || ::chmod (partial.c_str (), 0700) != 0)
        return std::unexpected (Failure {
            "backup.directory",
            partial + " cannot be made: " + std::strerror (errno), "directory"});
    auto give_up {[&] (Failure failure) -> Result<ServerBackupMade>
                  {
                      remove_all (partial);
                      return std::unexpected (std::move (failure));
                  }};

    /* The gateway's own database first, as it is at one moment: the
     * companies that are backed up are those that it knows of then. */
    auto control {partial + "/" + control_name};
    auto rows {Store::copy (config.control_database (), control)};
    if (!rows)
        return give_up (rows.error ());
    made.rows = *rows;
    std::vector<CompanyRecord> companies;
    {
        auto copy {Store::open (control)};
        if (!copy)
            return give_up (copy.error ());
        for (auto& hosted : (*copy)->all_companies ())
            companies.push_back (std::move (hosted.company));
    }
    forget_beside (control);
    ::chmod (control.c_str (), 0600);

    json::array files, listed;
    auto add {[&] (const std::string& name) -> bool
              {
                  auto file {measured (partial + "/" + name, name)};
                  if (!file)
                      return false;
                  made.size += file->size;
                  files.push_back (json::object {
                      {"name", file->name}, {"size", file->size}, {"sha256", file->sha256}});
                  return true;
              }};
    if (!add (control_name))
        return give_up (failed ("The copy of the control database cannot be read."));

    if (::mkdir ((partial + "/companies").c_str (), 0700) != 0 ||
        ::chmod ((partial + "/companies").c_str (), 0700) != 0)
        return give_up (failed ("The backup could not be written: " +
                                std::string {std::strerror (errno)}));
    for (const auto& company : companies)
    {
        auto name {company_file (company.id)};
        auto path {partial + "/" + name};
        Descriptor out {::open (path.c_str (),
                                O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600)};
        if (!out || ::fchmod (out.get (), 0600) != 0)
            return give_up (failed ("The backup could not be written: " +
                                    std::string {std::strerror (errno)}));
        auto written {fill_backup (config, company, path, out, now)};
        if (!written)
        {
            auto failure {written.error ()};
            failure.detail = company.name + " (" + company.id + "): " + failure.detail;
            return give_up (std::move (failure));
        }
        out.close ();
        if (!add (name))
            return give_up (failed ("The backup of " + company.name + " cannot be read."));
        listed.push_back (json::object {{"id", company.id},
                                        {"name", company.name},
                                        {"organisation", company.organisation},
                                        {"storage", company.storage_kind},
                                        {"file", name}});
        made.companies.emplace_back (company.id, company.name);
    }

    /* The key that secrets in the control database are sealed with, only
     * for the one who asks for it: with it, whoever has the backup reads
     * them. */
    if (with_key && ::lstat (config.mail_key_file ().c_str (), &status) == 0)
    {
        if (!copy_plain (config.mail_key_file (), partial + "/" + key_name) ||
            !add (key_name))
            return give_up (failed ("The key of the server could not be copied."));
        made.key = true;
    }

    json::object manifest {{"format", 1},
                           {"kind", server_kind},
                           {"made_at", as_utc (now, "%Y-%m-%dT%H:%M:%SZ")},
                           {"made_at_seconds", now},
                           {"made_by", std::string {"GnuCash SE "} + GCSE_VERSION},
                           {"control", json::object {{"rows", made.rows}}},
                           {"companies", std::move (listed)},
                           {"files", std::move (files)}};
    if (!write_file (partial + "/" + server_manifest, json::serialize (manifest) + "\n"))
        return give_up (failed ("The backup could not be written: " +
                                std::string {std::strerror (errno)}));
    sync_directory (partial + "/companies");
    sync_directory (partial);
    if (::rename (partial.c_str (), made.path.c_str ()) != 0)
        return give_up (failed ("The backup could not be given its name: " +
                                std::string {std::strerror (errno)}));
    sync_directory (directory);
    return made;
}

Result<ServerRestored>
restore_server (const Config& config, const std::string& directory)
{
    /* What the backup says of itself, and whether every file of it is
     * what it was: before anything is put anywhere. */
    std::string text;
    {
        std::ifstream in {directory + "/" + server_manifest, std::ios::binary};
        std::ostringstream all;
        if (!in || !(all << in.rdbuf ()))
            return std::unexpected (Failure {
                "backup.missing",
                directory + " is not the backup of a server: it has no manifest.json.",
                "directory"});
        text = all.str ();
    }
    if (text.size () > largest_manifest)
        return std::unexpected (invalid ("its manifest is too large."));
    auto manifest {server_manifest_of (text)};
    if (!manifest)
        return std::unexpected (manifest.error ());
    for (const auto& file : manifest->files)
    {
        auto found {measured (directory + "/" + file.name, file.name)};
        if (!found)
            return std::unexpected (invalid (file.name + " is not there."));
        if (found->size != file.size || found->sha256 != file.sha256)
            return std::unexpected (invalid (file.name + " is not what it was when the "
                                             "backup was made."));
    }
    bool needs_postgres {false};
    for (auto& [id, name] : manifest->companies)
    {
        auto inside {read_backup (directory + "/" + company_file (id))};
        if (!inside)
        {
            auto failure {inside.error ()};
            failure.detail = company_file (id) + ": " + failure.detail;
            return std::unexpected (std::move (failure));
        }
        if (inside->id != id)
            return std::unexpected (invalid (company_file (id) + " is the backup of "
                                                                 "another company."));
        name = inside->name;
        needs_postgres = needs_postgres || inside->files.front ().name == dump_name;
    }
    if (needs_postgres && !config.postgres)
        return std::unexpected (Failure {
            "backup.needs-postgres",
            "Companies of this backup had their books in PostgreSQL, and are read into "
            "databases: the settings name no database server ([postgres]).",
            ""});

    /* Into a server that has nothing: no control database, and no
     * company. */
    auto set_up {control_database_set_up (config)};
    if (!set_up)
        return std::unexpected (set_up.error ());
    if (*set_up)
        return std::unexpected (Failure {
            "store.exists",
            "The gateway is set up already. A backup of a server is read into one that "
            "has nothing.",
            ""});
    for (const auto& made : {config.data_dir, config.data_dir + "/companies",
                             config.data_dir + "/run", config.data_dir + "/tmp"})
        if (auto done {private_directory (made, true)}; !done)
            return std::unexpected (done.error ());
    if (holds_something (config.data_dir + "/companies"))
        return std::unexpected (Failure {
            "store.exists",
            "There are companies in " + config.data_dir +
                "/companies already. A backup of a server is read into one that has "
                "nothing.",
            ""});

    /* The control database of the backup, in a copy that may be brought
     * to the version of this program: the backup itself is not written
     * to. It says where every company's books are to be. */
    auto work {config.data_dir + "/tmp/restore-" + random_hex (8)};
    if (auto done {private_directory (work, true)}; !done)
        return std::unexpected (done.error ());
    std::vector<std::string> directories;
    std::vector<std::pair<std::string, std::string>> databases;
    struct stat status {};
    const bool key_here {::lstat (config.mail_key_file ().c_str (), &status) == 0};
    auto give_up {[&] (Failure failure) -> Result<ServerRestored>
                  {
                      for (const auto& one : directories)
                          remove_all (one);
                      for (const auto& [name, role] : databases)
                          forget_company_database (config, name, role);
                      /* A key that was not here before is the backup's, or
                       * one that was made for the roles of the companies:
                       * neither is left by what did nothing. */
                      if (!key_here)
                          ::unlink (config.mail_key_file ().c_str ());
                      remove_all (work);
                      return std::unexpected (std::move (failure));
                  }};
    ServerRestored restored;

    /* The key first, if it came with the backup and there is none here:
     * the passwords of the companies' roles are made from it. */
    if (manifest->key && !key_here)
    {
        if (!copy_plain (directory + "/" + key_name, config.mail_key_file ()))
            return give_up (failed ("The key of the server could not be put in place."));
        restored.key = true;
    }
    restored.key_missing = !manifest->key && !key_here;
    auto control {work + "/" + control_name};
    if (!copy_plain (directory + "/" + control_name, control))
        return give_up (failed ("The control database of the backup could not be copied."));
    std::vector<CompanyRecord> companies;
    {
        auto copy {Store::open (control)};
        if (!copy)
            return give_up (copy.error ());
        for (auto& hosted : (*copy)->all_companies ())
            companies.push_back (std::move (hosted.company));
    }
    for (const auto& company : companies)
        if (!manifest->companies.count (company.id))
            return give_up (invalid ("it lacks the books of " + company.name + "."));
    /* Where each company is put is what the control database of the backup
     * says, and a backup may have been where others could write: nothing
     * is put anywhere before every one of them is a place that this
     * program would have named, below the directory of the companies. */
    for (const auto& company : companies)
        if (!plausible_company (company))
            return give_up (invalid ("its control database names a place, a language "
                                     "or a time zone for the company " + company.id +
                                     " that this program does not."));

    for (const auto& company : companies)
    {
        auto named {[&] (Failure failure)
                    {
                        failure.detail = company.name + " (" + company.id + "): " +
                            failure.detail;
                        return failure;
                    }};
        auto home {company_directory (config, company)};
        if (::mkdir (home.c_str (), 0700) != 0)
            return give_up (named (failed (home + " cannot be made: " +
                                           std::strerror (errno))));
        directories.push_back (home);
        auto unpacked {read_through (directory + "/" + company_file (company.id), home)};
        if (!unpacked)
            return give_up (named (unpacked.error ()));
        bool dumped {unpacked->files.front ().name == dump_name};
        if (dumped != (company.storage_kind == "postgres"))
            return give_up (named (invalid ("its books are not kept the way that the "
                                            "control database says.")));
        if (dumped)
        {
            auto made {make_company_database (config, company.storage_name,
                                              company.storage_role)};
            if (!made)
                return give_up (named (made.error ()));
            databases.emplace_back (company.storage_name, company.storage_role);
            auto dump {home + "/" + dump_name};
            if (auto loaded {load_books (config, company, dump)}; !loaded)
                return give_up (named (loaded.error ()));
            ::unlink (dump.c_str ());
            forget_database_lock (config, company);
            if (!company.storage_role.empty ())
                ++restored.roles;
        }
        else
        {
            auto books {home + "/" + book_name};
            if (company.storage_name != book_name &&
                ::rename (books.c_str (), (home + "/" + company.storage_name).c_str ()) != 0)
                return give_up (named (failed ("The books could not be put in place: " +
                                               std::string {std::strerror (errno)})));
            forget_lock_in (home + "/" + company.storage_name);
        }
        restored.companies.emplace_back (company.id, company.name);
    }

    /* Last, what makes this a server that is set up. */
    forget_beside (control);
    if (auto there {ensure_control_database (config)}; !there)
        return give_up (there.error ());
    auto rows {Store::copy (control, config.control_database ())};
    if (!rows)
        return give_up (rows.error ());
    restored.rows = *rows;
    restored.made_at = manifest->made_at;
    remove_all (work);
    return restored;
}

} // namespace gcse::gateway
