// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file two-factor.hpp
 *  @brief The second factor of a user, between the control database,
 *  which keeps what is sealed and hashed, and the front, which asks.
 *  Everything here is done on the thread of the control database.
 *
 *  Design: docs/design/22-sign-in.md, section 2.
 */

#ifndef GCSE_GATEWAY_TWO_FACTOR_HPP
#define GCSE_GATEWAY_TWO_FACTOR_HPP

#include "config.hpp"
#include "store.hpp"

#include <boost/json.hpp>

#include <string>
#include <vector>

namespace gcse::gateway
{

/** How what was typed as a code was judged. */
struct CodeJudged
{
    bool right = false;
    /** It was a recovery code, which is used up now; so many are left. */
    bool recovery = false;
    int64_t left = 0;
    /** The server's key could not be read: nothing was judged. */
    bool unavailable = false;
};

/** Judge what @a username typed as their code: a code from the app, for
 *  the time that is now and not used before, or a recovery code, which is
 *  used up. Wrong for a user without the factor. */
CodeJudged judge_code (Store& store, const Config& config, const std::string& username,
                       const std::string& typed, const Actor& actor);

/** What a user is told of their own factor. */
boost::json::object two_factor_json (const Store& store, const std::string& username);

/** A new secret for @a user, shown once and not yet in use: the answer
 *  has it as text, as the address an app reads and as a QR code. */
Result<boost::json::object> begin_two_factor (Store& store, const Config& config,
                                              const User& user);

/** The factor that was just turned on. */
struct TurnedOn
{
    boost::json::object answer; ///< With the recovery codes, shown once.
    std::vector<std::string> ended_sessions;
};

/** @a typed proves that the user's app has the secret that was shown:
 *  the factor is on from now. The session that asks stays. */
Result<TurnedOn> prove_two_factor (Store& store, const Config& config, const User& user,
                                   const std::string& typed, const std::string& session,
                                   const Actor& actor);

/** A new set of recovery codes for a user whose code was just judged
 *  right. */
Result<boost::json::object> renew_recovery_codes (Store& store, const Config& config,
                                                  const std::string& username,
                                                  const Actor& actor);

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_TWO_FACTOR_HPP */
