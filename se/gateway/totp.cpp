// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "totp.hpp"

#include "secrets.hpp"

#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <sodium.h>

#include <array>

namespace gcse::gateway
{

namespace
{

constexpr std::string_view base32_letters {"ABCDEFGHIJKLMNOPQRSTUVWXYZ234567"};
/* Without the letters and digits that are taken for each other when a
 * code is read from paper: i, l, o, 0 and 1. */
constexpr std::string_view recovery_letters {"abcdefghjkmnpqrstuvwxyz23456789"};
constexpr size_t recovery_length = 12;

std::string
without_spaces (std::string_view typed)
{
    std::string plain;
    for (char c : typed)
        if (c != ' ' && c != '\t')
            plain += c;
    return plain;
}

/* What may stand in an address without being written as %XX. */
std::string
in_address (const std::string& text)
{
    static constexpr char hex[] {"0123456789ABCDEF"};
    std::string written;
    for (unsigned char c : text)
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '.' || c == '_' || c == '~')
            written += static_cast<char> (c);
        else
        {
            written += '%';
            written += hex[c >> 4];
            written += hex[c & 15];
        }
    return written;
}

} // namespace

std::string
base32 (std::string_view bytes)
{
    std::string text;
    uint32_t held {0};
    int bits {0};
    for (unsigned char byte : bytes)
    {
        held = (held << 8) | byte;
        bits += 8;
        while (bits >= 5)
        {
            text += base32_letters[(held >> (bits - 5)) & 31];
            bits -= 5;
        }
    }
    if (bits > 0)
        text += base32_letters[(held << (5 - bits)) & 31];
    return text;
}

std::optional<std::string>
from_base32 (std::string_view text)
{
    std::string bytes;
    uint32_t held {0};
    int bits {0};
    bool ended {false};
    for (char c : text)
    {
        if (c == ' ' || c == '-' || c == '\t')
            continue;
        if (c == '=')
        {
            ended = true;
            continue;
        }
        if (ended)
            return std::nullopt;
        if (c >= 'a' && c <= 'z')
            c = static_cast<char> (c - 'a' + 'A');
        auto at {base32_letters.find (c)};
        if (at == std::string_view::npos)
            return std::nullopt;
        held = (held << 5) | static_cast<uint32_t> (at);
        bits += 5;
        if (bits >= 8)
        {
            bytes += static_cast<char> ((held >> (bits - 8)) & 255);
            bits -= 8;
        }
    }
    /* What is left over is the padding of the last letter, and is zeros. */
    if (bits >= 5 || (held & ((1u << bits) - 1)) != 0)
        return std::nullopt;
    return bytes;
}

std::string
new_totp_secret ()
{
    std::string secret (totp_secret_bytes, '\0');
    randombytes_buf (secret.data (), secret.size ());
    return secret;
}

std::string
totp_code (std::string_view secret, int64_t step)
{
    std::array<unsigned char, 8> counter;
    auto value {static_cast<uint64_t> (step)};
    for (size_t at = counter.size (); at-- > 0; value >>= 8)
        counter[at] = static_cast<unsigned char> (value & 255);
    std::array<unsigned char, EVP_MAX_MD_SIZE> mac;
    unsigned int length {0};
    if (!HMAC (EVP_sha1 (), secret.data (), static_cast<int> (secret.size ()),
               counter.data (), counter.size (), mac.data (), &length) ||
        length < 20)
        return "";
    /* RFC 4226, section 5.3: four bytes from where the last nibble says. */
    size_t offset {static_cast<size_t> (mac[length - 1] & 15)};
    uint32_t number {(static_cast<uint32_t> (mac[offset] & 127) << 24) |
                     (static_cast<uint32_t> (mac[offset + 1]) << 16) |
                     (static_cast<uint32_t> (mac[offset + 2]) << 8) |
                     static_cast<uint32_t> (mac[offset + 3])};
    sodium_memzero (mac.data (), mac.size ());
    auto digits {std::to_string (number % 1000000)};
    return std::string (totp_digits - digits.size (), '0') + digits;
}

bool
looks_like_totp (std::string_view typed)
{
    auto plain {without_spaces (typed)};
    if (plain.size () != totp_digits)
        return false;
    for (char c : plain)
        if (c < '0' || c > '9')
            return false;
    return true;
}

std::optional<int64_t>
totp_accept (std::string_view secret, std::string_view typed, int64_t now,
             int64_t last_step)
{
    if (!looks_like_totp (typed))
        return std::nullopt;
    auto plain {without_spaces (typed)};
    auto current {totp_step_at (now)};
    std::optional<int64_t> accepted;
    /* All three are computed and compared, whichever is right. */
    for (auto step : {current - 1, current, current + 1})
    {
        auto code {totp_code (secret, step)};
        if (!code.empty () && same_secret (plain, code) && step > last_step && !accepted)
            accepted = step;
    }
    return accepted;
}

std::string
otpauth_address (const std::string& issuer, const std::string& account,
                 std::string_view secret)
{
    return "otpauth://totp/" + in_address (issuer) + ":" + in_address (account) +
        "?secret=" + base32 (secret) + "&issuer=" + in_address (issuer) +
        "&algorithm=SHA1&digits=6&period=30";
}

std::vector<std::string>
new_recovery_codes ()
{
    std::vector<std::string> codes;
    for (size_t one = 0; one < recovery_codes; ++one)
    {
        std::string code;
        for (size_t at = 0; at < recovery_length; ++at)
        {
            if (at > 0 && at % 4 == 0)
                code += '-';
            code += recovery_letters[randombytes_uniform (
                static_cast<uint32_t> (recovery_letters.size ()))];
        }
        codes.push_back (std::move (code));
    }
    return codes;
}

std::string
recovery_code_plain (std::string_view typed)
{
    std::string plain;
    for (char c : typed)
    {
        if (c == ' ' || c == '-' || c == '\t')
            continue;
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char> (c - 'A' + 'a');
        if (recovery_letters.find (c) == std::string_view::npos)
            return "";
        plain += c;
    }
    return plain.size () == recovery_length ? plain : std::string {};
}

} // namespace gcse::gateway
