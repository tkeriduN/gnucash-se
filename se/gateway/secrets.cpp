// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "secrets.hpp"

#include <sodium.h>

#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <thread>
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
random_letters (size_t count, const std::string& letters)
{
    std::string text;
    for (size_t i = 0; i < count; ++i)
        text += letters[randombytes_uniform (static_cast<uint32_t> (letters.size ()))];
    return text;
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

namespace
{

/* 32 bytes from 64 hexadecimal digits; false if they are not that. */
bool
raw_key (const std::string& key, unsigned char (&raw)[crypto_secretbox_KEYBYTES])
{
    size_t length = 0;
    return key.size () == 2 * sizeof raw &&
           sodium_hex2bin (raw, sizeof raw, key.data (), key.size (), nullptr, &length,
                           nullptr) == 0 &&
           length == sizeof raw;
}

/* The key in the file, if it is one and this user's alone. */
std::optional<std::string>
read_key (int descriptor)
{
    struct stat status {};
    if (::fstat (descriptor, &status) != 0 || !S_ISREG (status.st_mode) ||
        status.st_uid != ::geteuid () || (status.st_mode & 077) != 0)
        return std::nullopt;
    char text[80] {};
    auto got {::read (descriptor, text, sizeof text - 1)};
    if (got < 64)
        return std::nullopt;
    std::string key {text, 64};
    unsigned char raw[crypto_secretbox_KEYBYTES];
    bool good {raw_key (key, raw) &&
               (got == 64 || (got == 65 && text[64] == '\n'))};
    sodium_memzero (raw, sizeof raw);
    sodium_memzero (text, sizeof text);
    if (!good)
        return std::nullopt;
    return key;
}

} // namespace

std::optional<std::string>
mail_key (const std::string& path)
{
    /* Made with O_EXCL, so that of two processes that find no file one
     * makes it and the other reads what was made; that one waits a
     * little if it comes before the key has been written. */
    for (int attempt = 0; attempt < 40; ++attempt)
    {
        int made {::open (path.c_str (), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
                          0600)};
        if (made >= 0)
        {
            auto key {random_hex (crypto_secretbox_KEYBYTES)};
            auto line {key + "\n"};
            /* A default ACL of the directory can give more than the mode
             * asked for. */
            bool written {::fchmod (made, 0600) == 0 &&
                          ::write (made, line.data (), line.size ()) ==
                              static_cast<ssize_t> (line.size ()) &&
                          ::fsync (made) == 0};
            ::close (made);
            forget (line);
            if (!written)
            {
                ::unlink (path.c_str ());
                return std::nullopt;
            }
            return key;
        }
        if (errno != EEXIST)
            return std::nullopt;
        int descriptor {::open (path.c_str (), O_RDONLY | O_NOFOLLOW | O_CLOEXEC)};
        if (descriptor < 0)
            return std::nullopt;
        auto key {read_key (descriptor)};
        struct stat status {};
        bool still_empty {!key && ::fstat (descriptor, &status) == 0 && status.st_size < 64 &&
                          status.st_uid == ::geteuid ()};
        ::close (descriptor);
        if (key || !still_empty)
            return key;
        std::this_thread::sleep_for (std::chrono::milliseconds {50});
    }
    return std::nullopt;
}

std::string
seal (const std::string& key, const std::string& plain)
{
    unsigned char raw[crypto_secretbox_KEYBYTES];
    if (!raw_key (key, raw))
        return "";
    std::vector<unsigned char> sealed (crypto_secretbox_NONCEBYTES + crypto_secretbox_MACBYTES +
                                       plain.size ());
    randombytes_buf (sealed.data (), crypto_secretbox_NONCEBYTES);
    crypto_secretbox_easy (sealed.data () + crypto_secretbox_NONCEBYTES,
                           reinterpret_cast<const unsigned char*> (plain.data ()), plain.size (),
                           sealed.data (), raw);
    sodium_memzero (raw, sizeof raw);
    return hex (sealed.data (), sealed.size ());
}

std::optional<std::string>
unseal (const std::string& key, const std::string& sealed)
{
    unsigned char raw[crypto_secretbox_KEYBYTES];
    if (!raw_key (key, raw))
        return std::nullopt;
    std::vector<unsigned char> bytes (sealed.size () / 2);
    size_t length = 0;
    if (sealed.size () % 2 != 0 ||
        sodium_hex2bin (bytes.data (), bytes.size (), sealed.data (), sealed.size (), nullptr,
                        &length, nullptr) != 0 ||
        length < crypto_secretbox_NONCEBYTES + crypto_secretbox_MACBYTES)
    {
        sodium_memzero (raw, sizeof raw);
        return std::nullopt;
    }
    std::string plain (length - crypto_secretbox_NONCEBYTES - crypto_secretbox_MACBYTES, '\0');
    bool opened {crypto_secretbox_open_easy (
                     reinterpret_cast<unsigned char*> (plain.data ()),
                     bytes.data () + crypto_secretbox_NONCEBYTES,
                     length - crypto_secretbox_NONCEBYTES, bytes.data (), raw) == 0};
    sodium_memzero (raw, sizeof raw);
    if (!opened)
    {
        forget (plain);
        return std::nullopt;
    }
    return plain;
}

} // namespace gcse::gateway
