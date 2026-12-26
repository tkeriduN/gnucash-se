// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/* Writes a zip archive in memory, for the tests of what reads them: the
 * archives of the tests are made here and none is kept in the tree. */

#ifndef GCSE_TEST_ZIP_MAKER_HPP
#define GCSE_TEST_ZIP_MAKER_HPP

#include <zlib.h>

#include <cstdint>
#include <string>
#include <vector>

namespace gcse::test
{

struct ZipFile
{
    std::string name;
    std::string content;
    bool deflated {true};
};

inline void
put_number (std::string& out, uint32_t value, int width)
{
    for (int i = 0; i < width; ++i)
        out += static_cast<char> ((value >> (8 * i)) & 0xff);
}

inline std::string
deflated (const std::string& content)
{
    z_stream stream {};
    deflateInit2 (&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8,
                  Z_DEFAULT_STRATEGY);
    std::string out (deflateBound (&stream, content.size ()), '\0');
    stream.next_in = reinterpret_cast<Bytef*> (
        const_cast<char*> (content.data ()));
    stream.avail_in = static_cast<uInt> (content.size ());
    stream.next_out = reinterpret_cast<Bytef*> (out.data ());
    stream.avail_out = static_cast<uInt> (out.size ());
    deflate (&stream, Z_FINISH);
    out.resize (stream.total_out);
    deflateEnd (&stream);
    return out;
}

inline std::string
make_zip (const std::vector<ZipFile>& files)
{
    std::string out, directory;
    for (const auto& file : files)
    {
        auto packed {file.deflated ? deflated (file.content) : file.content};
        auto checksum {static_cast<uint32_t> (
            crc32 (crc32 (0, nullptr, 0),
                   reinterpret_cast<const Bytef*> (file.content.data ()),
                   static_cast<uInt> (file.content.size ())))};
        auto header {static_cast<uint32_t> (out.size ())};
        auto common {[&] (std::string& to) {
            put_number (to, 20, 2);                       /* version needed */
            put_number (to, 0, 2);                        /* flags */
            put_number (to, file.deflated ? 8 : 0, 2);    /* method */
            put_number (to, 0, 2);                        /* time */
            put_number (to, 0x21, 2);                     /* date */
            put_number (to, checksum, 4);
            put_number (to, static_cast<uint32_t> (packed.size ()), 4);
            put_number (to, static_cast<uint32_t> (file.content.size ()), 4);
            put_number (to, static_cast<uint32_t> (file.name.size ()), 2);
            put_number (to, 0, 2);                        /* extra */
        }};
        put_number (out, 0x04034b50, 4);
        common (out);
        out += file.name;
        out += packed;

        put_number (directory, 0x02014b50, 4);
        put_number (directory, 20, 2);                    /* made by */
        common (directory);
        put_number (directory, 0, 2);                     /* comment */
        put_number (directory, 0, 2);                     /* disk */
        put_number (directory, 0, 2);                     /* attributes */
        put_number (directory, 0, 4);
        put_number (directory, header, 4);
        directory += file.name;
    }
    auto start {static_cast<uint32_t> (out.size ())};
    out += directory;
    put_number (out, 0x06054b50, 4);
    put_number (out, 0, 2);
    put_number (out, 0, 2);
    put_number (out, static_cast<uint32_t> (files.size ()), 2);
    put_number (out, static_cast<uint32_t> (files.size ()), 2);
    put_number (out, static_cast<uint32_t> (directory.size ()), 4);
    put_number (out, start, 4);
    put_number (out, 0, 2);
    return out;
}

} // namespace gcse::test

#endif // GCSE_TEST_ZIP_MAKER_HPP
