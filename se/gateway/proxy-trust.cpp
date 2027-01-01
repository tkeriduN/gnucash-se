// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "proxy-trust.hpp"

#include "http-message.hpp"
#include "secret.hpp"

#include <arpa/inet.h>

#include <algorithm>
#include <cstring>
#include <set>

namespace gcse::gateway
{

namespace
{

std::string_view
trimmed (std::string_view text)
{
    while (!text.empty () && (text.front () == ' ' || text.front () == '\t'))
        text.remove_prefix (1);
    while (!text.empty () && (text.back () == ' ' || text.back () == '\t'))
        text.remove_suffix (1);
    return text;
}

bool
digits (std::string_view text)
{
    return !text.empty () && text.size () <= 5 &&
        std::all_of (text.begin (), text.end (),
                     [] (char c) { return c >= '0' && c <= '9'; });
}

/* The bare address, as inet_pton() reads it. */
std::optional<Address>
parse_bare (std::string_view text)
{
    if (text.empty () || text.size () > 45)
        return std::nullopt;
    std::string plain {text};
    Address address;
    if (plain.find (':') == std::string::npos)
    {
        /* inet_pton() takes four numbers and nothing else: no octal, no
         * short forms. */
        if (::inet_pton (AF_INET, plain.c_str (), address.bytes.data ()) != 1)
            return std::nullopt;
        address.v4 = true;
        return address;
    }
    if (plain.find ('%') != std::string::npos ||
        ::inet_pton (AF_INET6, plain.c_str (), address.bytes.data ()) != 1)
        return std::nullopt;
    /* ::ffff:a.b.c.d is the address a.b.c.d. */
    static const std::array<uint8_t, 12> mapped {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
    if (std::equal (mapped.begin (), mapped.end (), address.bytes.begin ()))
    {
        Address plain4;
        std::copy (address.bytes.begin () + 12, address.bytes.end (),
                   plain4.bytes.begin ());
        plain4.v4 = true;
        return plain4;
    }
    return address;
}

} // namespace

std::optional<Address>
parse_address (std::string_view text)
{
    text = trimmed (text);
    if (text.empty ())
        return std::nullopt;
    if (text.front () == '[')
    {
        auto end {text.find (']')};
        if (end == std::string_view::npos)
            return std::nullopt;
        auto rest {text.substr (end + 1)};
        if (!rest.empty () && (rest.front () != ':' || !digits (rest.substr (1))))
            return std::nullopt;
        auto inside {text.substr (1, end - 1)};
        if (inside.find (':') == std::string_view::npos)
            return std::nullopt;
        return parse_bare (inside);
    }
    /* One colon: an address of version 4 with a port. */
    if (std::count (text.begin (), text.end (), ':') == 1)
    {
        auto colon {text.find (':')};
        if (!digits (text.substr (colon + 1)))
            return std::nullopt;
        return parse_bare (text.substr (0, colon));
    }
    return parse_bare (text);
}

std::string
address_text (const Address& address)
{
    char text[INET6_ADDRSTRLEN] {};
    if (!::inet_ntop (address.v4 ? AF_INET : AF_INET6, address.bytes.data (), text,
                      sizeof text))
        return {};
    return text;
}

bool
loopback (const Address& address)
{
    if (address.v4)
        return address.bytes[0] == 127;
    Address own;
    own.bytes[15] = 1;
    return address == own;
}

std::optional<Range>
parse_range (std::string_view text)
{
    text = trimmed (text);
    auto slash {text.find ('/')};
    auto base {parse_bare (text.substr (0, slash))};
    if (!base)
        return std::nullopt;
    Range range {*base, base->v4 ? 32 : 128};
    if (slash != std::string_view::npos)
    {
        auto bits {text.substr (slash + 1)};
        if (bits.empty () || bits.size () > 3 ||
            !std::all_of (bits.begin (), bits.end (),
                          [] (char c) { return c >= '0' && c <= '9'; }))
            return std::nullopt;
        int count {std::stoi (std::string {bits})};
        if (count > range.bits)
            return std::nullopt;
        range.bits = count;
    }
    /* Nothing set after the bits that count. */
    for (int bit {range.bits}; bit < (base->v4 ? 32 : 128); ++bit)
        if (base->bytes[static_cast<size_t> (bit / 8)] & (0x80 >> (bit % 8)))
            return std::nullopt;
    return range;
}

bool
within (const Range& range, const Address& address)
{
    if (range.base.v4 != address.v4)
        return false;
    auto whole {static_cast<size_t> (range.bits / 8)};
    if (!std::equal (range.base.bytes.begin (), range.base.bytes.begin () + whole,
                     address.bytes.begin ()))
        return false;
    int left {range.bits % 8};
    if (left == 0)
        return true;
    auto mask {static_cast<uint8_t> (0xff << (8 - left))};
    return (range.base.bytes[whole] & mask) == (address.bytes[whole] & mask);
}

namespace
{

bool
ours (const TrustedProxy& proxy, const Address& address)
{
    return std::any_of (proxy.addresses.begin (), proxy.addresses.end (),
                        [&] (const Range& range) { return within (range, address); });
}

} // namespace

bool
from_proxy (const TrustedProxy& proxy, const std::string& peer, bool unix_socket,
            const std::map<std::string, std::string>& headers)
{
    if (unix_socket)
    {
        if (!proxy.unix_socket)
            return false;
    }
    else
    {
        auto address {parse_address (peer)};
        if (!address || !ours (proxy, *address))
            return false;
    }
    if (proxy.secret_header.empty ())
        return true;
    auto sent {headers.find (proxy.secret_header)};
    return sent != headers.end () && gcse::http::same_secret (sent->second, proxy.secret);
}

std::string
client_address (const TrustedProxy& proxy, std::string_view forwarded)
{
    /* From the right: each go-between of ours added the address that it
     * was called from. The first that is not one of ours is the caller's;
     * what stands before it is the caller's own tale. */
    while (!forwarded.empty ())
    {
        auto comma {forwarded.rfind (',')};
        auto last {comma == std::string_view::npos ? forwarded
                                                   : forwarded.substr (comma + 1)};
        forwarded = comma == std::string_view::npos ? std::string_view {}
                                                    : forwarded.substr (0, comma);
        auto address {parse_address (last)};
        /* What cannot be read is where the chain ends: nothing before it
         * is believed. */
        if (!address)
            return {};
        if (!ours (proxy, *address))
            return address_text (*address);
    }
    return {};
}

std::string
counted_as (const std::string& text)
{
    auto address {parse_address (text)};
    if (!address)
        return {};
    if (address->v4)
        return address_text (*address);
    Address subscriber {*address};
    std::fill (subscriber.bytes.begin () + 8, subscriber.bytes.end (), 0);
    return address_text (subscriber) + "/64";
}

bool
valid_proxy_header (const std::string& name)
{
    if (name.empty () || name.size () > 64)
        return false;
    if (!std::all_of (name.begin (), name.end (), [] (char c)
                      {
                          return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                                 c == '-';
                      }))
        return false;
    /* What the gateway, a browser or HTTP itself gives a meaning. */
    static const std::set<std::string> taken {
        "host", "authorization", "cookie", "origin", "referer", "content-type",
        "content-length", "transfer-encoding", "connection", "accept",
        "accept-language", "user-agent", "if-match", "if-none-match",
        "idempotency-key", "last-event-id", "expect", "upgrade", "te", "trailer",
        "sec-fetch-site", "sec-fetch-mode", "sec-fetch-dest"};
    return !taken.contains (name) && name.rfind ("x-gcse-", 0) != 0;
}

std::optional<std::string>
header_said (const std::string* value, size_t longest)
{
    if (!value)
        return std::nullopt;
    std::string said {trimmed (*value)};
    if (said.empty () || said.size () > longest || !gcse::http::valid_utf8 (said) ||
        std::any_of (said.begin (), said.end (), [] (unsigned char c)
                     { return c < ' ' || c == 127; }))
        return std::nullopt;
    return said;
}

} // namespace gcse::gateway
