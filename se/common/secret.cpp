// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "secret.hpp"

#include <fcntl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <vector>

namespace gcse::http
{

std::string
secret_hex (size_t bytes)
{
    std::vector<unsigned char> buffer (bytes);
    if (::getrandom (buffer.data (), buffer.size (), 0) !=
        static_cast<ssize_t> (buffer.size ()))
        return "";
    std::string text;
    char pair[3];
    for (auto byte : buffer)
    {
        std::snprintf (pair, sizeof pair, "%02x", byte);
        text += pair;
    }
    return text;
}

bool
same_secret (const std::string& given, const std::string& expected)
{
    unsigned char difference = given.size () == expected.size () ? 0 : 1;
    for (size_t i = 0; i < expected.size (); ++i)
        difference |= static_cast<unsigned char> (
            (i < given.size () ? given[i] : 0) ^ expected[i]);
    return difference == 0 && !expected.empty ();
}

bool
write_private (const std::string& path, const std::string& content)
{
    ::unlink (path.c_str ());
    auto file {::open (path.c_str (),
                       O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600)};
    if (file < 0)
        return false;
    bool written {::fchmod (file, 0600) == 0 &&
                  ::write (file, content.data (), content.size ()) ==
                      static_cast<ssize_t> (content.size ())};
    return (::close (file) == 0) && written;
}

} // namespace gcse::http
