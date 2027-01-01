// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file backup.hpp
 *  @brief A company as one file: its books and its supporting documents,
 *  to keep somewhere else and to read in again, here or on another
 *  machine.
 *
 *  The file is a tar archive, uncompressed, that any tool reads:
 *  manifest.json first, which says what the file is and lists every file
 *  in it with its size and SHA-256; then book.sqlite; then the files of
 *  the supporting documents. Design:
 *  docs/design/23-local-mode-and-packages.md, section 3.8.
 */

#ifndef GCSE_GATEWAY_BACKUP_HPP
#define GCSE_GATEWAY_BACKUP_HPP

#include "companies.hpp"
#include "config.hpp"
#include "store.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gcse::gateway
{

/** The end of the name of such a file. */
inline constexpr const char* backup_suffix {".gcse-backup"};

struct BackupFile
{
    std::string name;   ///< "book.sqlite", or "documents/ab/ab…" (64 digits).
    uint64_t size = 0;
    std::string sha256; ///< As hexadecimal digits.
};

/** What a backup says of itself. */
struct BackupManifest
{
    int format = 1;
    std::string id;     ///< The company's id.
    std::string name;
    std::string organisation_number;
    std::string language;
    std::string timezone;
    int64_t made_at = 0;   ///< Seconds since 1970.
    std::string made_by;   ///< The version of the program that made it.
    std::vector<BackupFile> files; ///< The books first.
};

struct BackupMade
{
    std::string path;
    uint64_t size = 0;
    BackupManifest manifest;
};

/** Write the company with this id to a new file in @a directory, named
 *  after the company and the day. The books are copied as they are at
 *  one moment, also while the company's book host runs. Only a company
 *  whose books are in SQLite: one in a database is backed up with the
 *  database. A file that is there is never written over. */
Result<BackupMade> back_up_company (const Config& config, const Store& store,
                                    const std::string& id,
                                    const std::string& directory, int64_t now);

/** Read the file at @a path through and say what it holds. Everything in
 *  it is checked against what it says of itself: a file that is not the
 *  one that the manifest lists, in that order, with that size and that
 *  sum, is refused ("backup.invalid"). Nothing is written anywhere. */
Result<BackupManifest> read_backup (const std::string& path);

/** What the file at @a path says of itself, by its manifest alone: for a
 *  list of the backups there are. Nothing of the rest is read, so
 *  nothing is known of whether the file is whole. Nothing if it is no
 *  backup. */
std::optional<BackupManifest> peek_backup (const std::string& path);

/** Whether @a name is what a backup in a directory is called: no path,
 *  nothing hidden, and the end of the name that backups have. */
bool names_a_backup (const std::string& name);

/** Make a company out of the file at @a path: it is checked as by
 *  read_backup() while it is unpacked into a directory of the gateway's
 *  own, and what was unpacked is then taken in as books that exist
 *  (adopt_company). A company that is in the register already is not
 *  replaced ("company.exists"). Whatever happens, nothing of what was
 *  unpacked is left behind. */
Result<AdoptedCompany> restore_company (const Config& config, Store& store,
                                        const std::string& path,
                                        const std::string& administrator,
                                        const Actor& actor);

/** A name for a file or a directory out of what something is called: the
 *  letters and digits of ASCII, with å, ä, ö and the like as their
 *  nearest, and one hyphen for whatever else there was; at most
 *  @a longest characters, and "company" if nothing is left. */
std::string plain_file_name (const std::string& name, size_t longest);

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_BACKUP_HPP */
