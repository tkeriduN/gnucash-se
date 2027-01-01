// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file backup.cpp
 *  @brief Writing a company to one file, and reading such a file in.
 */

#include "backup.hpp"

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
#include <set>

namespace json = boost::json;
namespace fs = std::filesystem;

namespace gcse::gateway
{

namespace
{

const char* book_name {"book.sqlite"};
const char* manifest_name {"manifest.json"};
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
        if (first ? *file_name != book_name : !names_a_document (*file_name))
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
    Descriptor in {::open (path.c_str (), O_RDONLY | O_CLOEXEC)};
    struct stat status {};
    if (!in || ::fstat (in.get (), &status) != 0 || !S_ISREG (status.st_mode))
        return std::unexpected (Failure {"backup.missing", path + " cannot be read.", "file"});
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
            if (expected.name != book_name)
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
    if (company->storage_kind != "sqlite")
        return std::unexpected (Failure {
            "backup.not-a-file",
            "The company's books are in a database, and are backed up with the "
            "database.",
            ""});
    std::error_code fault;
    if (!fs::is_directory (directory, fault))
        return std::unexpected (Failure {
            "backup.directory", directory + " is not a directory that can be written to.",
            "directory"});
    auto home {company_directory (config, *company)};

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
    auto books {path + ".books"};
    auto give_up {[&] (Failure failure) -> Result<BackupMade>
                  {
                      ::unlink (path.c_str ());
                      ::unlink (books.c_str ());
                      return std::unexpected (std::move (failure));
                  }};
    ::unlink (books.c_str ());
    if (auto copied {copy_books (home + "/" + company->storage_name, books)}; !copied)
        return give_up (copied.error ());
    ::chmod (books.c_str (), 0600);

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
    auto measured_books {measured (books, book_name)};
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
            put (file.name, file.name == book_name ? books : home + "/" + file.name,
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

Result<BackupManifest>
read_backup (const std::string& path)
{
    return read_through (path, "");
}

std::optional<BackupManifest>
peek_backup (const std::string& path)
{
    Descriptor in {::open (path.c_str (), O_RDONLY | O_CLOEXEC)};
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
    existing.file = unpacked + "/" + book_name;
    /* Nobody has these books open: they were unpacked a moment ago, where
     * only the gateway gets in. A mark in them that says otherwise came
     * with a copy that another program took. */
    forget_lock_in (existing.file);
    std::error_code none;
    if (fs::is_directory (unpacked + "/documents", none))
        existing.documents = unpacked + "/documents";
    existing.language = manifest->language;
    existing.timezone = manifest->timezone;
    existing.administrator = administrator;
    auto adopted {adopt_company (config, store, existing, actor)};
    remove_all (unpacked);
    return adopted;
}

} // namespace gcse::gateway
