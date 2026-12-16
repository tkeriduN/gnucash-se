// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file document-files.hpp
 *  @brief The files of the supporting documents: one directory per
 *  company, each file named after the SHA-256 of what is in it and never
 *  changed. What the files are called and which vouchers they belong to is
 *  in the company's database and known to the command layer.
 *  Design: docs/design/12-supporting-documents.md, sections 2 and 4.
 *
 *  Nothing here knows the engine, and everything but the constructor can
 *  be called from any thread: reading and writing a file is slow next to
 *  a command, and is not for the thread that the engine runs on.
 */

#ifndef GCSE_DOCUMENT_FILES_HPP
#define GCSE_DOCUMENT_FILES_HPP

#include <cstdint>
#include <expected>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace gcse
{

/** A file that is in place. */
struct StoredFile
{
    std::string sha256; ///< 64 characters of 0-9 and a-f.
    int64_t size = 0;
    /** What it is, judged by what is in it: "application/pdf". */
    std::string kind;
    /** It was not there before: store() put it there. */
    bool added = false;
};

enum class FileFault
{
    Missing, ///< There is no such file.
    Changed, ///< It is not what its name says: changed or cut short.
    Failed,  ///< The disk did not do as it was told.
};

/** The kind of file that begins with, or is, @a bytes. What is not
 *  recognised is "text/plain" if it can be read as text and
 *  "application/octet-stream" if not. A page or a drawing that can carry
 *  a program (HTML, SVG) is text here: it is never to be shown as one. */
std::string kind_of_file (std::string_view bytes);

/** Whether a browser may show a file of this kind by itself. */
bool is_shown_by_browsers (const std::string& kind);

/** The name that a file was given, fit to be kept and shown: without any
 *  path before it and without control characters, at most 200 bytes, and
 *  valid UTF-8. Empty if nothing is left. */
std::string clean_file_name (const std::string& name);

/** A note as it is kept: lines of text. Control characters are left out,
 *  so that it can be shown anywhere, also in a terminal. */
std::string clean_note (const std::string& note);

class DocumentFiles
{
public:
    /** @a directory is made when the first file is stored. */
    explicit DocumentFiles (std::string directory);

    /** Put the bytes in place and make sure of them on the disk. A file
     *  that is there already is left as it is, if it is whole. */
    std::expected<StoredFile, FileFault> store (std::string_view bytes) const;

    /** What is in the file, held against its name. */
    std::expected<std::string, FileFault> read (const std::string& sha256) const;

    /** Read it through without keeping it. */
    std::expected<void, FileFault> check (const std::string& sha256) const;

    /** The size of the file; less than zero if it is not there. Quick. */
    int64_t size (const std::string& sha256) const;

    /** Remove it. One that is not there is removed already. */
    bool remove (const std::string& sha256) const;

    /** Remove what was being written when a process ended. Before
     *  anything else is done with the files. */
    void remove_drafts () const;

    /** The files that are not among @a known. They are told of and never
     *  removed by themselves: if the database has been put back from an
     *  older copy than the files, they are the latest documents. */
    std::vector<std::string> unknown (const std::set<std::string>& known) const;

    const std::string& directory () const { return m_directory; }

private:
    std::string path_of (const std::string& sha256) const;

    std::string m_directory;
};

} // namespace gcse

#endif /* GCSE_DOCUMENT_FILES_HPP */
