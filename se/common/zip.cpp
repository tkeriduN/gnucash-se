// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file zip.cpp
 *  @brief See zip.hpp. The layout is that of PKWARE's APPNOTE.TXT, sections
 *  4.3.7 (local file header), 4.3.12 (central directory header) and 4.3.16
 *  (end of central directory record).
 */

#include "zip.hpp"

#include <zlib.h>

namespace gcse::zip
{

namespace
{

constexpr uint32_t LOCAL_HEADER {0x04034b50};
constexpr uint32_t DIRECTORY_HEADER {0x02014b50};
constexpr uint32_t DIRECTORY_END {0x06054b50};
constexpr size_t LOCAL_HEADER_SIZE {30};
constexpr size_t DIRECTORY_HEADER_SIZE {46};
constexpr size_t DIRECTORY_END_SIZE {22};
constexpr size_t MOST_COMMENT {65535};
constexpr size_t MOST_NAME {1024};

uint32_t
number (std::string_view bytes, size_t at, int width)
{
    uint32_t value {0};
    for (int i = width - 1; i >= 0; --i)
        value = (value << 8) | static_cast<unsigned char> (bytes[at + i]);
    return value;
}

} // namespace

bool
is_zip (std::string_view bytes)
{
    return bytes.size () >= LOCAL_HEADER_SIZE &&
        number (bytes, 0, 4) == LOCAL_HEADER;
}

std::expected<std::vector<Entry>, Fault>
entries (std::string_view bytes, const Limits& limits)
{
    if (bytes.size () < DIRECTORY_END_SIZE)
        return std::unexpected (Fault::NOT_A_ZIP);
    /* The end record is last, before a comment of a length that only the
     * record itself says. */
    size_t end {bytes.size () - DIRECTORY_END_SIZE};
    size_t first {end > MOST_COMMENT ? end - MOST_COMMENT : 0};
    bool found {false};
    for (;; --end)
    {
        if (number (bytes, end, 4) == DIRECTORY_END &&
            end + DIRECTORY_END_SIZE + number (bytes, end + 20, 2) ==
                bytes.size ())
        {
            found = true;
            break;
        }
        if (end == first)
            break;
    }
    if (!found)
        return std::unexpected (Fault::NOT_A_ZIP);

    auto disk {number (bytes, end + 4, 2)};
    auto directory_disk {number (bytes, end + 6, 2)};
    auto here {number (bytes, end + 8, 2)};
    auto count {number (bytes, end + 10, 2)};
    uint64_t size {number (bytes, end + 12, 4)};
    uint64_t start {number (bytes, end + 16, 4)};
    if (count == 0xffff || size == 0xffffffff || start == 0xffffffff ||
        disk != 0 || directory_disk != 0 || here != count)
        return std::unexpected (Fault::UNSUPPORTED);
    if (count > limits.most_entries)
        return std::unexpected (Fault::TOO_MANY);
    if (start > end || size > end - start)
        return std::unexpected (Fault::DAMAGED);

    std::vector<Entry> found_entries;
    found_entries.reserve (count);
    size_t at {static_cast<size_t> (start)};
    for (uint32_t i = 0; i < count; ++i)
    {
        if (at > end || end - at < DIRECTORY_HEADER_SIZE ||
            number (bytes, at, 4) != DIRECTORY_HEADER)
            return std::unexpected (Fault::DAMAGED);
        Entry entry;
        auto flags {number (bytes, at + 8, 2)};
        entry.encrypted = (flags & 1) != 0;
        entry.method = static_cast<uint16_t> (number (bytes, at + 10, 2));
        entry.checksum = number (bytes, at + 16, 4);
        entry.packed = number (bytes, at + 20, 4);
        entry.size = number (bytes, at + 24, 4);
        size_t name {number (bytes, at + 28, 2)};
        size_t extra {number (bytes, at + 30, 2)};
        size_t comment {number (bytes, at + 32, 2)};
        entry.header = number (bytes, at + 42, 4);
        if (entry.packed == 0xffffffff || entry.size == 0xffffffff ||
            entry.header == 0xffffffff)
            return std::unexpected (Fault::UNSUPPORTED);
        if (name > MOST_NAME ||
            end - at - DIRECTORY_HEADER_SIZE < name + extra + comment)
            return std::unexpected (Fault::DAMAGED);
        entry.name = std::string {bytes.substr (at + DIRECTORY_HEADER_SIZE,
                                                name)};
        at += DIRECTORY_HEADER_SIZE + name + extra + comment;
        found_entries.push_back (std::move (entry));
    }
    return found_entries;
}

std::expected<std::string, Fault>
unpack (std::string_view bytes, const Entry& entry, const Limits& limits)
{
    if (entry.encrypted || (entry.method != 0 && entry.method != 8))
        return std::unexpected (Fault::UNSUPPORTED);
    if (entry.size > limits.most_unpacked)
        return std::unexpected (Fault::TOO_LARGE);
    if (entry.header > bytes.size () ||
        bytes.size () - entry.header < LOCAL_HEADER_SIZE ||
        number (bytes, entry.header, 4) != LOCAL_HEADER)
        return std::unexpected (Fault::DAMAGED);
    /* The lengths of the name and of the extra field are those of the local
     * header, which may differ from the directory's. */
    uint64_t data {entry.header + LOCAL_HEADER_SIZE +
                   number (bytes, entry.header + 26, 2) +
                   number (bytes, entry.header + 28, 2)};
    if (data > bytes.size () || entry.packed > bytes.size () - data)
        return std::unexpected (Fault::DAMAGED);
    auto packed {bytes.substr (data, entry.packed)};

    std::string out;
    if (entry.method == 0)
    {
        if (entry.packed != entry.size)
            return std::unexpected (Fault::DAMAGED);
        out = std::string {packed};
    }
    else
    {
        out.resize (entry.size);
        z_stream stream {};
        /* Negative window bits: deflate without the zlib header. */
        if (inflateInit2 (&stream, -MAX_WBITS) != Z_OK)
            return std::unexpected (Fault::DAMAGED);
        stream.next_in = reinterpret_cast<Bytef*> (
            const_cast<char*> (packed.data ()));
        stream.avail_in = static_cast<uInt> (packed.size ());
        /* One byte more than the archive says there is, so that a stream
         * with more in it is seen and not cut short. */
        char beyond {0};
        stream.next_out = reinterpret_cast<Bytef*> (out.data ());
        stream.avail_out = static_cast<uInt> (out.size ());
        int result {Z_OK};
        while (result == Z_OK)
        {
            if (stream.avail_out == 0)
            {
                if (stream.next_out == reinterpret_cast<Bytef*> (&beyond) + 1)
                    break;
                stream.next_out = reinterpret_cast<Bytef*> (&beyond);
                stream.avail_out = 1;
            }
            result = inflate (&stream, Z_FINISH);
            if (result == Z_BUF_ERROR && stream.avail_out == 0)
                result = Z_OK;
        }
        bool whole {result == Z_STREAM_END && stream.total_out == entry.size &&
                    stream.avail_in == 0};
        inflateEnd (&stream);
        if (!whole)
            return std::unexpected (Fault::DAMAGED);
    }
    auto checksum {crc32 (crc32 (0, nullptr, 0),
                          reinterpret_cast<const Bytef*> (out.data ()),
                          static_cast<uInt> (out.size ()))};
    if (checksum != entry.checksum)
        return std::unexpected (Fault::DAMAGED);
    return out;
}

} // namespace gcse::zip
