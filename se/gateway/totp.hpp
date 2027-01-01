// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file totp.hpp
 *  @brief The second factor: one-time codes from an authenticator app
 *  (RFC 6238 with HMAC-SHA-1, six digits and steps of 30 seconds, which is
 *  what every such app takes without being told), and recovery codes.
 *
 *  Design: docs/design/22-sign-in.md, section 2.
 */

#ifndef GCSE_GATEWAY_TOTP_HPP
#define GCSE_GATEWAY_TOTP_HPP

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gcse::gateway
{

constexpr int64_t totp_period = 30;
constexpr size_t totp_digits = 6;
constexpr size_t totp_secret_bytes = 20;
constexpr size_t recovery_codes = 10;

/** Bytes as base32 (RFC 4648), in capitals and without padding: how the
 *  secret is shown, and how an app is given it. */
std::string base32 (std::string_view bytes);
/** The bytes of a base32 text; spaces, hyphens, padding and the case of
 *  the letters are not held against it. Nothing if it is not base32. */
std::optional<std::string> from_base32 (std::string_view text);

/** A new secret: random bytes. */
std::string new_totp_secret ();

/** The step that the time @a now (seconds since 1970) is in. */
constexpr int64_t
totp_step_at (int64_t now)
{
    return now / totp_period;
}

/** The code of @a step for @a secret (the bytes, not base32). */
std::string totp_code (std::string_view secret, int64_t step);

/**
 * The step for which @a typed is the code of @a secret, among the step
 * that @a now is in and the one before and after it, and later than
 * @a last_step, the step of the last code that was accepted (a code is
 * taken once). Nothing if there is none. Spaces in what was typed are not
 * held against it.
 */
std::optional<int64_t> totp_accept (std::string_view secret, std::string_view typed,
                                    int64_t now, int64_t last_step);

/** The address that an authenticator app reads, as a QR code or typed:
 *  otpauth://totp/ISSUER:ACCOUNT?secret=…&issuer=ISSUER. */
std::string otpauth_address (const std::string& issuer, const std::string& account,
                             std::string_view secret);

/** A set of new recovery codes, as they are shown: "abcd-efgh-jkmn". */
std::vector<std::string> new_recovery_codes ();
/** A recovery code as it is compared and hashed: without spaces and
 *  hyphens, in small letters. Empty if what was typed cannot be one. */
std::string recovery_code_plain (std::string_view typed);
/** Whether what was typed has the shape of a code from an app: six
 *  digits, with or without spaces. */
bool looks_like_totp (std::string_view typed);

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_TOTP_HPP */
