// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file sign-in.hpp
 *  The gateway asking a sign-in service: what it says of itself, its
 *  keys, and who a code that a browser came back with is about. What is
 *  read is kept a while. Everything here waits for another server: never
 *  on a thread that others wait for. Design: docs/design/22-sign-in.md,
 *  section 3. */

#ifndef GCSE_GATEWAY_SIGN_IN_HPP
#define GCSE_GATEWAY_SIGN_IN_HPP

#include <map>
#include <memory>
#include <mutex>
#include <string>

#include "https.hpp"
#include "oidc.hpp"
#include "store.hpp"

namespace gcse::gateway
{

class SignInServices
{
public:
    /** A description and a set of keys are good for so long, in seconds, */
    static constexpr int64_t kept = 3600;
    /** and keys are read again for a key that is not among them at most
     *  so often. */
    static constexpr int64_t asked_again = 60;

    explicit SignInServices (https::Options options, Clock clock = {});

    /** What the service at @a issuer says of itself; read if what is
     *  kept is too old, or if @a anew: an administrator who enters a
     *  service is told how it is now. Refused with
     *  "sign-in-service.unreachable": the detail says what went wrong,
     *  for an administrator and the log. */
    Result<oidc::Description> description (const std::string& issuer,
                                           bool anew = false);

    /** A code that a browser came back with, and what was kept for it. */
    struct Returned
    {
        std::string issuer;
        std::string client_id;
        std::string client_secret;
        std::string code;
        std::string verifier;
        std::string nonce;
        std::string redirect;
    };

    /** Exchange the code for an ID token and check it. Refused with
     *  "unavailable" (the service cannot be asked, or answers what is no
     *  answer), "denied" (it does not take the code) or "invalid" (its
     *  token does not pass); the detail is for the log and never for a
     *  page. */
    Result<oidc::Claims> who (const Returned& returned);

private:
    struct Known
    {
        oidc::Description description;
        int64_t read_at = 0;
        std::shared_ptr<const oidc::Keys> keys;
        int64_t keys_at = 0;
        int64_t keys_asked_at = 0;
    };

    Result<std::shared_ptr<const oidc::Keys>> keys (const oidc::Description& service,
                                                    const std::string& kid);

    https::Options m_options;
    Clock m_clock;
    std::mutex m_mutex;
    std::map<std::string, Known> m_known; ///< By issuer.
};

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_SIGN_IN_HPP */
