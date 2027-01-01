// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file backup.hpp
 *  @brief A company as one file: its books and its supporting documents,
 *  to keep somewhere else and to read in again, here or on another
 *  machine.
 *
 *  The file is a tar archive, uncompressed, that any tool reads:
 *  manifest.json first, which says what the file is and lists every file
 *  in it with its size and SHA-256; then the books (book.sqlite, or
 *  book.pgdump for books that are in PostgreSQL); then the files of the
 *  supporting documents. Design:
 *  docs/design/23-local-mode-and-packages.md, section 3.8, and for the
 *  whole server docs/design/24-organisations-and-operation.md, section 5.
 */

#ifndef GCSE_GATEWAY_BACKUP_HPP
#define GCSE_GATEWAY_BACKUP_HPP

#include "companies.hpp"
#include "config.hpp"
#include "store.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace gcse::gateway
{

/** The end of the name of such a file. */
inline constexpr const char* backup_suffix {".gcse-backup"};

struct BackupFile
{
    std::string name;   ///< "book.sqlite" or "book.pgdump", or "documents/ab/ab…" (64 digits).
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
 *  one moment, also while the company's book host runs: a file of SQLite
 *  is copied by SQLite itself, a database of PostgreSQL is dumped by
 *  pg_dump. A file that is there is never written over. */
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

/** What the backup of a whole server is called, before the moment that it
 *  was made: a directory. */
inline constexpr const char* server_backup_prefix {"gcse-backup-"};

struct ServerBackupMade
{
    std::string path;      ///< The directory.
    int64_t made_at = 0;
    int64_t rows = 0;      ///< Of the control database.
    uint64_t size = 0;     ///< Bytes, in all.
    bool key = false;      ///< Whether the key of the server is in it.
    std::vector<std::pair<std::string, std::string>> companies; ///< Id and name.
};

/** Write the whole server to a new directory in @a directory, named
 *  gcse-backup- and the moment: the gateway's own database (always as a
 *  file of SQLite, wherever it is kept), and every company that is not in
 *  the trash as the file that back_up_company() writes, with its books and
 *  its supporting documents; manifest.json lists every file with its size
 *  and SHA-256. Made while the gateway runs or not. Books in PostgreSQL
 *  are dumped with pg_dump. With @a with_key the key that secrets in the
 *  control database are sealed with comes along (mail.key): without it
 *  they are not read by whoever has the backup, nor by the server that it
 *  is read into unless the key is put there. The settings, the trash and
 *  the logs are not in it. All or nothing: a backup that could not be
 *  finished leaves nothing behind. Design 24, section 5.1. */
Result<ServerBackupMade> back_up_server (const Config& config,
                                         const std::string& directory, int64_t now,
                                         bool with_key);

struct ServerRestored
{
    int64_t made_at = 0;   ///< When the backup was made.
    int64_t rows = 0;
    int roles = 0;         ///< Roles of companies that were made or given a password.
    bool key = false;      ///< The key came with the backup and was put in place.
    /** There is no key, neither in the backup nor here: what was sealed
     *  cannot be read. */
    bool key_missing = false;
    std::vector<std::pair<std::string, std::string>> companies;
};

/** Read the backup of a server in @a directory into a server that has
 *  nothing: no control database where the settings say that it is, and no
 *  company in the data directory. Every file is held against the manifest
 *  first, and every company's file is read through. Books go where the
 *  control database of the backup says: files into the data directory,
 *  dumps into new databases on the server of the settings, each with its
 *  role if it had one. The control database is put in place last, in
 *  SQLite or PostgreSQL as the settings say. All or nothing. The caller
 *  sees to it that no gateway runs. */
Result<ServerRestored> restore_server (const Config& config,
                                       const std::string& directory);

/** A name for a file or a directory out of what something is called: the
 *  letters and digits of ASCII, with å, ä, ö and the like as their
 *  nearest, and one hyphen for whatever else there was; at most
 *  @a longest characters, and "company" if nothing is left. */
std::string plain_file_name (const std::string& name, size_t longest);

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_BACKUP_HPP */
