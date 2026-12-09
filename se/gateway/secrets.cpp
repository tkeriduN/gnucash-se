// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "secrets.hpp"

#include <sodium.h>

#include <vector>

namespace gcse::gateway
{

namespace
{

/* The cost of a password: what libsodium calls interactive, 2 passes
 * over 64 MiB. Two of them at a time is what the gateway allows itself
 * (design 11, section 2.2). */
constexpr auto ops_limit = crypto_pwhash_OPSLIMIT_INTERACTIVE;
constexpr auto mem_limit = crypto_pwhash_MEMLIMIT_INTERACTIVE;

std::string
hex (const unsigned char* bytes, size_t count)
{
    std::string text (count * 2, '\0');
    sodium_bin2hex (text.data (), text.size () + 1, bytes, count);
    return text;
}

/* A hash that no password was ever stored as, made once: what an
 * unknown user's password is verified against. */
const std::string&
decoy ()
{
    static const std::string made {
        hash_password ("no user has this password " + random_hex (16))
            .value_or ("")};
    return made;
}

} // namespace

bool
start_secrets ()
{
    return sodium_init () >= 0;
}

bool
password_is_taken (const std::string& password)
{
    return password.size () >= shortest_password &&
        password.size () <= longest_password;
}

std::optional<std::string>
hash_password (const std::string& password)
{
    char stored[crypto_pwhash_STRBYTES];
    if (crypto_pwhash_str (stored, password.data (), password.size (), ops_limit,
                           mem_limit) != 0)
        return std::nullopt;
    return std::string {stored};
}

bool
verify_password (const std::string& stored, const std::string& password)
{
    /* The text form ends with a NUL within its fixed length, which
     * libsodium reads up to; anything longer was never made by it. */
    if (stored.empty () || stored.size () >= crypto_pwhash_STRBYTES)
        return false;
    char text[crypto_pwhash_STRBYTES] {};
    stored.copy (text, stored.size ());
    return crypto_pwhash_str_verify (text, password.data (), password.size ()) == 0;
}

void
spend_a_verification (const std::string& password)
{
    verify_password (decoy (), password);
}

bool
password_needs_rehash (const std::string& stored)
{
    if (stored.empty () || stored.size () >= crypto_pwhash_STRBYTES)
        return true;
    char text[crypto_pwhash_STRBYTES] {};
    stored.copy (text, stored.size ());
    return crypto_pwhash_str_needs_rehash (text, ops_limit, mem_limit) != 0;
}

std::string
random_hex (size_t bytes)
{
    std::vector<unsigned char> buffer (bytes);
    randombytes_buf (buffer.data (), buffer.size ());
    return hex (buffer.data (), buffer.size ());
}

std::string
token_hash (const std::string& text)
{
    unsigned char sum[crypto_hash_sha256_BYTES];
    crypto_hash_sha256 (sum, reinterpret_cast<const unsigned char*> (text.data ()),
                        text.size ());
    return hex (sum, sizeof sum);
}

std::string
keyed_hash (const std::string& key, const std::string& text)
{
    unsigned char raw_key[crypto_generichash_KEYBYTES] {};
    size_t length = 0;
    if (sodium_hex2bin (raw_key, sizeof raw_key, key.data (), key.size (), nullptr,
                        &length, nullptr) != 0 ||
        length != sizeof raw_key)
        return "";
    unsigned char sum[crypto_generichash_BYTES];
    crypto_generichash (sum, sizeof sum,
                        reinterpret_cast<const unsigned char*> (text.data ()),
                        text.size (), raw_key, sizeof raw_key);
    sodium_memzero (raw_key, sizeof raw_key);
    return hex (sum, sizeof sum);
}

bool
same_secret (const std::string& given, const std::string& expected)
{
    if (expected.empty () || given.size () != expected.size ())
        return false;
    return sodium_memcmp (given.data (), expected.data (), expected.size ()) == 0;
}

void
forget (std::string& secret)
{
    if (!secret.empty ())
        sodium_memzero (secret.data (), secret.size ());
    secret.clear ();
}

} // namespace gcse::gateway
