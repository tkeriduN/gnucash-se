// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file zip.hpp
 *  @brief Reads the files out of a zip archive that is held in memory, as
 *  much of the format as an Excel workbook (xlsx) uses: entries that are
 *  stored or deflated, no encryption, no zip64, one disk. An archive comes
 *  from somebody else, so every size is checked before it is believed, and
 *  nothing is unpacked beyond the limits that the caller gives.
 *  Design: docs/design/17-bank-import.md.
 */

#ifndef GCSE_ZIP_HPP
#define GCSE_ZIP_HPP

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

namespace gcse::zip
{

/** One file in an archive, as its directory describes it. */
struct Entry
{
    std::string name;
    uint64_t packed {0};      ///< Bytes in the archive.
    uint64_t size {0};        ///< Bytes when unpacked, as the archive says.
    uint32_t checksum {0};    ///< CRC-32 of the unpacked bytes.
    uint16_t method {0};      ///< 0 is stored, 8 deflated.
    bool encrypted {false};
    uint64_t header {0};      ///< Where its local header begins.
};

enum class Fault
{
    NOT_A_ZIP,    ///< There is no directory where one should be.
    DAMAGED,      ///< A size or an offset points outside, or a checksum is wrong.
    UNSUPPORTED,  ///< Encrypted, zip64, several disks or another method.
    TOO_MANY,     ///< More entries than the limit.
    TOO_LARGE,    ///< An entry is larger unpacked than the limit.
};

struct Limits
{
    size_t most_entries {2000};
    uint64_t most_unpacked {32u * 1024 * 1024}; ///< For one entry.
};

/** Whether the bytes begin as a zip archive with at least one file does. */
bool is_zip (std::string_view bytes);

/** The entries of an archive, in the order of its directory. */
std::expected<std::vector<Entry>, Fault>
entries (std::string_view bytes, const Limits& limits = {});

/** The bytes of one entry. The size and the checksum that the archive
 *  gives have to be those of what comes out. */
std::expected<std::string, Fault>
unpack (std::string_view bytes, const Entry& entry, const Limits& limits = {});

} // namespace gcse::zip

#endif // GCSE_ZIP_HPP
