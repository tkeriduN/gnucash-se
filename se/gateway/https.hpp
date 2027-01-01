// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file https.hpp
 *  The gateway asking another server something over HTTPS: what a sign-in
 *  service says of itself, its keys, and a token for a code. Only https,
 *  no redirects, no proxy, an answer of a limited size, and never a
 *  server on a private network unless the settings allow it. Design:
 *  docs/design/22-sign-in.md, section 3.5. */

#ifndef GCSE_GATEWAY_HTTPS_HPP
#define GCSE_GATEWAY_HTTPS_HPP

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "store.hpp"

namespace gcse::gateway::https
{

struct Options
{
    bool allow_private_hosts = false;
    std::string ca_file;      ///< Trusted beside the system's; empty for none.
    int timeout = 10;         ///< Seconds, for all of a request.
    size_t most = 1024 * 1024; ///< The longest answer that is read, in bytes.
};

struct Answer
{
    long status = 0;
    std::string body;
};

/** Ask for @a address. Blocks until it is answered or not: never on a
 *  thread that others wait for. An answer with any status is an answer.
 *  Refused with "private-host", "unreachable", "no-answer", "tls",
 *  "too-large" or "failed"; the detail is libcurl's, for the log. */
Result<Answer> get (const std::string& address, const Options& options);

/** Post @a fields as a form, with @a basic (a name and a password) in the
 *  Authorization header if it is given. */
Result<Answer> post_form (const std::string& address,
                          const std::vector<std::pair<std::string, std::string>>& fields,
                          const std::optional<std::pair<std::string, std::string>>& basic,
                          const Options& options);

} // namespace gcse::gateway::https

#endif /* GCSE_GATEWAY_HTTPS_HPP */
