// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file static.hpp
 *  @brief The files of the web client, read into memory once and served
 *  from there. Design: docs/design/09-webbklient.md, section 3.1.
 */

#ifndef GCSE_STATIC_HPP
#define GCSE_STATIC_HPP

#include "http-message.hpp"

#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <string>

namespace gcse::http
{

class StaticFiles
{
public:
    static constexpr size_t most_files = 5000;
    static constexpr size_t most_bytes = 64 * 1024 * 1024;

    /** Read every file below @a root. Refused, with why, if the
     *  directory cannot be read, has no index.html, holds more than is
     *  taken, or its gcse-web.json asks for more than is allowed. */
    static std::expected<std::shared_ptr<const StaticFiles>, std::string>
    load (const std::string& root);

    /** The answer to GET @a path (as it came, not decoded). A path
     *  without a file name extension that is no file is the client's own
     *  address, and gets index.html; anything else that is no file is
     *  404. @a if_none_match is the ETag that the caller has, if any. */
    Response get (const std::string& path, const std::string& if_none_match) const;

    size_t files () const { return m_files.size (); }
    const std::string& content_security_policy () const { return m_policy; }

private:
    struct File
    {
        std::string body;
        std::string type;
        std::string etag;
        bool immutable;
    };

    std::map<std::string, File> m_files; ///< By path, with the first slash.
    std::string m_policy;
};

} // namespace gcse::http

#endif /* GCSE_STATIC_HPP */
