// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file proxy-trust.hpp
 *  @brief What a reverse proxy in front of the gateway is believed about:
 *  which address a request first came from, and, where the proxy signs
 *  users in, who the user is.
 *
 *  Nothing here is believed of anybody but the proxy. Which connections
 *  are the proxy's is said in the gateway's settings ([trusted-proxy]):
 *  the addresses that it calls from and, on a machine that others have
 *  programs on, a secret that it sends with every request. A header from
 *  anybody else is as if it had not been sent.
 *
 *  Nothing of the network or of the control database is known here.
 *  Design: docs/design/22-sign-in.md, section 4.
 */

#ifndef GCSE_GATEWAY_PROXY_TRUST_HPP
#define GCSE_GATEWAY_PROXY_TRUST_HPP

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gcse::gateway
{

/** An address of version 4 or 6. One of version 4 that is written as one
 *  of version 6 ("::ffff:192.0.2.1") is of version 4. */
struct Address
{
    std::array<uint8_t, 16> bytes {}; ///< Of version 4: the first four.
    bool v4 = false;

    bool operator== (const Address&) const = default;
};

/** "192.0.2.1", "2001:db8::1", and as go-betweens write them with a
 *  port: "192.0.2.1:4711", "[2001:db8::1]", "[2001:db8::1]:4711". Nothing
 *  for anything else, among them names and addresses with a zone. */
std::optional<Address> parse_address (std::string_view text);

/** As it is written in the log: without brackets and port. */
std::string address_text (const Address& address);

/** Whether it is this machine's own: 127.0.0.0/8 or ::1. */
bool loopback (const Address& address);

/** Addresses that begin alike: "10.0.0.0/8", "fd00::/8", or one address. */
struct Range
{
    Address base;
    int bits = 0;
};

/** Nothing for what is no range, or one whose address has bits set after
 *  the ones that count ("10.1.0.0/8"): that is most often a slip. */
std::optional<Range> parse_range (std::string_view text);

bool within (const Range& range, const Address& address);

/** The [trusted-proxy] section of the settings. */
struct TrustedProxy
{
    /** Where the proxy calls from. */
    std::vector<Range> addresses;
    /** The proxy calls over the gateway's Unix socket ("unix" among the
     *  addresses). The socket lets nobody in but the user that the
     *  gateway runs as. */
    bool unix_socket = false;
    /** A header that the proxy sends with every request, and what it
     *  holds. Empty if none is asked for. */
    std::string secret_header;
    std::string secret;
    /** The header with the address that the request first came from;
     *  empty if the proxy is not asked. In lower case, as all of them. */
    std::string client_address_header;
    /** The header that names the user whom the proxy has signed in; empty
     *  if the proxy signs nobody in. */
    std::string user_header;
    std::string name_header;
    std::string email_header;
    /** A user that the proxy names and that is not there is made, without
     *  a role in any company. */
    bool create_users = false;
    /** The short name of the organisation that such a user is made in.
     *  Empty: the only one there is; where there are several, nobody is
     *  made (design 24, section 2.5). */
    std::string organisation;
    /** Where a browser is sent to sign out at the proxy. */
    std::string sign_out_url;

    /** Whether anything at all is believed of anybody. */
    bool any () const { return unix_socket || !addresses.empty (); }
    /** Whether the proxy signs users in. */
    bool signs_in () const { return any () && !user_header.empty (); }
};

/** Whether a request is the proxy's. @a peer is the address at the other
 *  end of the connection, empty over the Unix socket; @a headers are the
 *  request's, with names in lower case. */
bool from_proxy (const TrustedProxy& proxy, const std::string& peer, bool unix_socket,
                 const std::map<std::string, std::string>& headers);

/** The address that a request first came from, for a request that is the
 *  proxy's: the last one in @a forwarded that is not the proxy's own.
 *  Each go-between adds the address that it was called from last, so what
 *  stands before the last one that a proxy of ours added is whatever the
 *  caller chose to send, and is not looked at. Empty if there is none
 *  that can be read. */
std::string client_address (const TrustedProxy& proxy, std::string_view forwarded);

/** What tries are counted by: an address of version 4 as it is, one of
 *  version 6 by its first 64 bits, since that much is one subscriber's to
 *  choose from. Empty for what is no address. */
std::string counted_as (const std::string& address);

/** A name that a header can have here: letters, digits and hyphens, and
 *  none of those that mean something else to the gateway. */
bool valid_proxy_header (const std::string& name);

/** What a proxy says of a user in a header, as it is kept: nothing for
 *  what is empty, too long, not UTF-8 or holds control characters. */
std::optional<std::string> header_said (const std::string* value, size_t longest);

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_PROXY_TRUST_HPP */
