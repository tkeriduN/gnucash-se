// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file log.hpp
 *  @brief The log: a line of JSON per event on standard error.
 */

#ifndef GCSE_LOG_HPP
#define GCSE_LOG_HPP

#include <boost/json.hpp>

namespace gcse::http
{

/** A line of the log: the entry and the time, as JSON on standard
 *  error. Any thread. Never a body, a token, a password or where the
 *  books are. */
void log_event (boost::json::object entry);

} // namespace gcse::http

#endif /* GCSE_LOG_HPP */
