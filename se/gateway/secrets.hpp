// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file secrets.hpp
 *  @brief Passwords, tokens and their checksums: everything in the
 *  gateway that is cryptography, in one place and all of it libsodium.
 *  Design: docs/design/11-gateway.md, section 8.
 */

#ifndef GCSE_GATEWAY_SECRETS_HPP
#define GCSE_GATEWAY_SECRETS_HPP

#include <cstddef>
#include <optional>
#include <string>

namespace gcse::gateway
{

/** Start libsodium. Once, before anything else here; false if it cannot
 *  be started, and then the program does not go on. */
bool start_secrets ();

/** A password that is taken: 12 to 1024 bytes. Nothing more is asked of
 *  it; length is what makes a password hard to guess. */
constexpr size_t shortest_password = 12;
constexpr size_t longest_password = 1024;
bool password_is_taken (const std::string& password);

/** The password as it is stored: argon2id with its salt and its cost,
 *  in the text form of libsodium. Nothing if memory for it is lacking.
 *  Takes a tenth of a second or so and 64 MiB: never on a thread that
 *  others wait for. */
std::optional<std::string> hash_password (const std::string& password);

/** Whether @a password is the one that @a stored was made of. Costs what
 *  hash_password costs. */
bool verify_password (const std::string& stored, const std::string& password);

/** The cost of a verification, with nothing to verify: for a user that
 *  does not exist, so that the answer takes as long as for one that does. */
void spend_a_verification (const std::string& password);

/** Whether @a stored was made with another cost than the one used now,
 *  and so is to be made again at the next login. */
bool password_needs_rehash (const std::string& stored);

/** @a bytes random bytes as hexadecimal digits. */
std::string random_hex (size_t bytes);

/** @a count random letters out of @a letters, each as likely as any
 *  other. */
std::string random_letters (size_t count, const std::string& letters);

/** SHA-256 of @a text, as hexadecimal digits: how a token is stored, so
 *  that whoever reads the database cannot use what is in it. A token is
 *  256 random bits, which needs no slow hash. */
std::string token_hash (const std::string& text);

/** A keyed checksum of @a text (BLAKE2b), as hexadecimal digits: a value
 *  that only the holder of @a key can make. @a key is 32 bytes as 64
 *  hexadecimal digits. */
std::string keyed_hash (const std::string& key, const std::string& text);

/** Compares all of both texts whatever they hold. An empty @a expected
 *  is never the same as anything. */
bool same_secret (const std::string& given, const std::string& expected);

/** Write over a text that held a secret, and empty it. */
void forget (std::string& secret);

/** The key that the passwords of mail accounts are sealed with, from the
 *  file at @a path: 32 random bytes as 64 hexadecimal digits. Made there
 *  if there is no file, readable by this user alone; two processes that
 *  make it at once get the same key. Nothing if the file cannot be read
 *  or made, holds something else, is someone else's or can be read by
 *  others. Design 15, section 7. */
std::optional<std::string> mail_key (const std::string& path);

/** @a plain sealed with @a key (crypto_secretbox: XSalsa20 and Poly1305),
 *  as hexadecimal digits: a nonce of its own and the box. */
std::string seal (const std::string& key, const std::string& plain);

/** What seal() sealed; nothing if @a sealed was not sealed with @a key or
 *  has been changed. */
std::optional<std::string> unseal (const std::string& key, const std::string& sealed);

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_SECRETS_HPP */
