// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file document-files.cpp
 *  @brief Implementation of document-files.hpp.
 */

#include "document-files.hpp"

#include <glib.h>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <memory>
#include <vector>

namespace gcse
{

namespace
{

/* Files that are being written have names that no SHA-256 has. */
const std::string being_written {"new-"};

/* An open file, closed when it goes. */
class Descriptor
{
public:
    explicit Descriptor (int number) : m_number {number} {}
    ~Descriptor ()
    {
        if (m_number >= 0)
            ::close (m_number);
    }
    Descriptor (const Descriptor&) = delete;
    Descriptor& operator= (const Descriptor&) = delete;
    operator int () const { return m_number; }

private:
    int m_number;
};

class Sha256
{
public:
    Sha256 () : m_sum {g_checksum_new (G_CHECKSUM_SHA256), g_checksum_free} {}
    void add (std::string_view bytes)
    {
        g_checksum_update (m_sum.get (),
                           reinterpret_cast<const guchar*> (bytes.data ()),
                           static_cast<gssize> (bytes.size ()));
    }
    std::string hex () { return g_checksum_get_string (m_sum.get ()); }

private:
    std::unique_ptr<GChecksum, decltype (&g_checksum_free)> m_sum;
};

bool
is_sha256 (const std::string& text)
{
    return text.size () == 64 &&
        text.find_first_not_of ("0123456789abcdef") == std::string::npos;
}

/* A directory for this user alone; one that is there is taken as it is. */
bool
make_directory (const std::string& path)
{
    return ::mkdir (path.c_str (), 0700) == 0 || errno == EEXIST;
}

/* What was renamed into a directory is only sure to be there once the
 * directory has been written too. */
bool
make_sure_of (const std::string& directory)
{
    Descriptor open {::open (directory.c_str (), O_RDONLY | O_DIRECTORY | O_CLOEXEC)};
    return open >= 0 && ::fsync (open) == 0;
}

bool
write_whole (int file, std::string_view bytes)
{
    while (!bytes.empty ())
    {
        auto count {::write (file, bytes.data (), bytes.size ())};
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            return false;
        bytes.remove_prefix (static_cast<size_t> (count));
    }
    return true;
}

/* Reads the file through, a piece at a time. */
template <typename Piece>
std::expected<void, FileFault>
read_through (const std::string& path, const std::string& sha256, Piece&& piece)
{
    Descriptor file {::open (path.c_str (), O_RDONLY | O_CLOEXEC | O_NOFOLLOW)};
    if (file < 0)
        return std::unexpected (errno == ENOENT ? FileFault::Missing
                                                : FileFault::Failed);
    Sha256 sum;
    std::vector<char> buffer (256 * 1024);
    for (;;)
    {
        auto count {::read (file, buffer.data (), buffer.size ())};
        if (count < 0 && errno == EINTR)
            continue;
        if (count < 0)
            return std::unexpected (FileFault::Failed);
        if (count == 0)
            break;
        std::string_view bytes {buffer.data (), static_cast<size_t> (count)};
        sum.add (bytes);
        piece (bytes);
    }
    if (sum.hex () != sha256)
        return std::unexpected (FileFault::Changed);
    return {};
}

std::vector<std::string>
names_in (const std::string& directory)
{
    std::vector<std::string> names;
    auto open {::opendir (directory.c_str ())};
    if (!open)
        return names;
    while (auto entry {::readdir (open)})
        if (std::string name {entry->d_name}; name != "." && name != "..")
            names.push_back (std::move (name));
    ::closedir (open);
    return names;
}

} // namespace

std::string
kind_of_file (std::string_view bytes)
{
    auto begins {[&bytes] (std::string_view with, size_t at = 0)
                 { return bytes.substr (std::min (at, bytes.size ()), with.size ()) == with; }};
    if (begins ("%PDF-"))
        return "application/pdf";
    if (begins ("\x89PNG\r\n\x1a\n"))
        return "image/png";
    if (begins ("\xff\xd8\xff"))
        return "image/jpeg";
    if (begins ("GIF87a") || begins ("GIF89a"))
        return "image/gif";
    if (begins ("RIFF") && begins ("WEBP", 8))
        return "image/webp";
    if (begins ("ftyp", 4))
        for (std::string_view brand : {"heic", "heix", "hevc", "heim", "heis", "mif1"})
            if (begins (brand, 8))
                return "image/heic";
    using namespace std::string_view_literals;
    if (begins ("II*\0"sv) || begins ("MM\0*"sv))
        return "image/tiff";
    if (begins ("PK\x03\x04"))
        return "application/zip";
    /* Text: valid UTF-8 without the control characters that no text has. */
    bool plain {std::none_of (bytes.begin (), bytes.end (), [] (char letter) {
        auto code {static_cast<unsigned char> (letter)};
        return code < 0x20 && code != '\t' && code != '\n' && code != '\r' &&
            code != '\f';
    })};
    if (!bytes.empty () && plain &&
        g_utf8_validate (bytes.data (), static_cast<gssize> (bytes.size ()), nullptr))
        return "text/plain";
    return "application/octet-stream";
}

bool
is_shown_by_browsers (const std::string& kind)
{
    static const std::set<std::string> shown {
        "application/pdf", "image/png", "image/jpeg", "image/gif", "image/webp"};
    return shown.contains (kind);
}

std::string
clean_file_name (const std::string& name)
{
    /* Whatever was before it, on any system. */
    auto mark {name.find_last_of ("/\\")};
    auto last {mark == std::string::npos ? name : name.substr (mark + 1)};
    auto valid {g_utf8_make_valid (last.data (), static_cast<gssize> (last.size ()))};
    std::string result;
    for (auto at = valid; *at; at = g_utf8_next_char (at))
    {
        auto letter {g_utf8_get_char (at)};
        /* Control characters, and the marks that turn the direction of
         * writing: with them "gpj.exe" can be made to look like "exe.jpg". */
        bool turns {(letter >= 0x202a && letter <= 0x202e) ||
                    (letter >= 0x2066 && letter <= 0x2069) || letter == 0x200e ||
                    letter == 0x200f};
        if (g_unichar_iscntrl (letter) || turns)
            continue;
        auto next {g_utf8_next_char (at)};
        if (result.size () + static_cast<size_t> (next - at) > 200)
            break;
        result.append (at, next);
    }
    g_free (valid);
    auto first {result.find_first_not_of (' ')};
    if (first == std::string::npos)
        return "";
    result = result.substr (first, result.find_last_not_of (' ') - first + 1);
    return result == "." || result == ".." ? "" : result;
}

std::string
clean_note (const std::string& note)
{
    auto valid {g_utf8_make_valid (note.data (), static_cast<gssize> (note.size ()))};
    std::string result;
    for (auto at = valid; *at; at = g_utf8_next_char (at))
        if (*at == '\n' || *at == '\t' || !g_unichar_iscntrl (g_utf8_get_char (at)))
            result.append (at, g_utf8_next_char (at));
    g_free (valid);
    return result;
}

DocumentFiles::DocumentFiles (std::string directory)
    : m_directory {std::move (directory)}
{
}

std::string
DocumentFiles::path_of (const std::string& sha256) const
{
    return m_directory + "/" + sha256.substr (0, 2) + "/" + sha256;
}

std::expected<StoredFile, FileFault>
DocumentFiles::store (std::string_view bytes) const
{
    Sha256 sum;
    sum.add (bytes);
    StoredFile result {sum.hex (), static_cast<int64_t> (bytes.size ()),
                       kind_of_file (bytes), false};
    auto path {path_of (result.sha256)};
    /* There already, and whole: one that is not is put right. */
    if (check (result.sha256))
        return result;

    auto shelf {path.substr (0, path.rfind ('/'))};
    if (!make_directory (m_directory) || !make_directory (shelf))
        return std::unexpected (FileFault::Failed);
    static std::atomic<unsigned> count {0};
    auto draft {m_directory + "/" + being_written + std::to_string (::getpid ()) +
                "-" + std::to_string (++count)};
    bool written = false;
    {
        Descriptor file {::open (draft.c_str (),
                                 O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600)};
        if (file < 0)
            return std::unexpected (FileFault::Failed);
        written = write_whole (file, bytes) && ::fchmod (file, 0600) == 0 &&
            ::fsync (file) == 0;
    }
    if (!written || ::rename (draft.c_str (), path.c_str ()) != 0)
    {
        ::unlink (draft.c_str ());
        return std::unexpected (FileFault::Failed);
    }
    if (!make_sure_of (shelf) || !make_sure_of (m_directory))
        return std::unexpected (FileFault::Failed);
    result.added = true;
    return result;
}

std::expected<std::string, FileFault>
DocumentFiles::read (const std::string& sha256) const
{
    if (!is_sha256 (sha256))
        return std::unexpected (FileFault::Missing);
    std::string bytes;
    bytes.reserve (static_cast<size_t> (std::max<int64_t> (size (sha256), 0)));
    auto through {read_through (path_of (sha256), sha256,
                                [&bytes] (std::string_view piece)
                                { bytes.append (piece); })};
    if (!through)
        return std::unexpected (through.error ());
    return bytes;
}

std::expected<void, FileFault>
DocumentFiles::check (const std::string& sha256) const
{
    if (!is_sha256 (sha256))
        return std::unexpected (FileFault::Missing);
    return read_through (path_of (sha256), sha256, [] (std::string_view) {});
}

int64_t
DocumentFiles::size (const std::string& sha256) const
{
    struct stat status {};
    if (!is_sha256 (sha256) || ::lstat (path_of (sha256).c_str (), &status) != 0 ||
        !S_ISREG (status.st_mode))
        return -1;
    return status.st_size;
}

bool
DocumentFiles::remove (const std::string& sha256) const
{
    return is_sha256 (sha256) &&
        (::unlink (path_of (sha256).c_str ()) == 0 || errno == ENOENT);
}

void
DocumentFiles::remove_drafts () const
{
    for (const auto& name : names_in (m_directory))
        if (name.rfind (being_written, 0) == 0)
            ::unlink ((m_directory + "/" + name).c_str ());
}

std::vector<std::string>
DocumentFiles::unknown (const std::set<std::string>& known) const
{
    std::vector<std::string> found;
    for (const auto& shelf : names_in (m_directory))
        if (shelf.size () == 2)
            for (auto& file : names_in (m_directory + "/" + shelf))
                if (is_sha256 (file) && file.compare (0, 2, shelf) == 0 &&
                    !known.contains (file))
                    found.push_back (std::move (file));
    std::sort (found.begin (), found.end ());
    return found;
}

} // namespace gcse
