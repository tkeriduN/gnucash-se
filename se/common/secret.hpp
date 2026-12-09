// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file secret.hpp
 *  @brief Secrets: making them, comparing them, and writing them where
 *  this user alone can read them.
 */

#ifndef GCSE_SECRET_HPP
#define GCSE_SECRET_HPP

#include <cstddef>
#include <string>

namespace gcse::http
{

/** Text of @a bytes random bytes from the system, as hexadecimal digits;
 *  empty if the system gives none. For secrets. */
std::string secret_hex (size_t bytes);

/** Compares all of both texts whatever they hold, so that how long it
 *  takes says nothing about where they differ. An empty @a expected is
 *  never the same as anything. */
bool same_secret (const std::string& given, const std::string& expected);

/** Write @a content to a new file at @a path that this user alone can
 *  read, from the moment the file exists. A file that is there already
 *  is replaced; a link is never followed. False if it could not be done. */
bool write_private (const std::string& path, const std::string& content);

} // namespace gcse::http

#endif /* GCSE_SECRET_HPP */
