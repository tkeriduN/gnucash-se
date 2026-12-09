// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "log.hpp"

#include "http-message.hpp"

#include <chrono>
#include <iostream>
#include <mutex>

namespace json = boost::json;

namespace gcse::http
{

namespace
{

std::mutex log_mutex;

} // namespace

void
log_event (json::object entry)
{
    auto now {std::chrono::duration_cast<std::chrono::seconds> (
        std::chrono::system_clock::now ().time_since_epoch ())};
    entry["time"] = rfc3339 (now.count ());
    std::lock_guard lock {log_mutex};
    std::cerr << json::serialize (entry) << std::endl;
}

} // namespace gcse::http
