// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file oidc.hpp
 *  What signing in through a sign-in service (OpenID Connect) takes that
 *  needs no network: what a service says of itself, its keys, the address
 *  that a browser is sent to, and the check of an ID token. Nothing here
 *  is believed because a service says so: each point of the check is this
 *  file's own. Design: docs/design/22-sign-in.md, section 3. */

#ifndef GCSE_GATEWAY_OIDC_HPP
#define GCSE_GATEWAY_OIDC_HPP

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "store.hpp"

namespace gcse::gateway::oidc
{

/** The bytes as base64 with the alphabet for addresses, without padding. */
std::string base64url (const std::string& bytes);
/** What base64url() was given; nothing if @a text is not that, also if
 *  it is padded or has a character of the ordinary alphabet. */
std::optional<std::string> from_base64url (const std::string& text);

/** @a text as it is written in a query or a form. */
std::string url_encoded (const std::string& text);

/** Whether @a address is "https://host[:port][/path]": no user, no
 *  query, no fragment, nothing but printable ASCII, at most 500 bytes.
 *  What an issuer has to be. */
bool issuer_address (const std::string& address);
/** The same, but a query is taken: what an address in a service's
 *  description has to be. */
bool https_address (const std::string& address);

/** What a service says of itself, at
 *  {issuer}/.well-known/openid-configuration. */
struct Description
{
    std::string issuer;
    std::string authorization_endpoint;
    std::string token_endpoint;
    std::string jwks_uri;
    /** The client shows who it is in the Authorization header of the
     *  request for a token; false if the service only takes it in the
     *  form. */
    bool basic = true;
};

/** Where the description of @a issuer is read. */
std::string description_address (const std::string& issuer);

/** The description in @a body, which has to be that of @a issuer and no
 *  other, with addresses that are https. Refused with the code
 *  "description". */
Result<Description> read_description (const std::string& body,
                                      const std::string& issuer);

/** The keys that a service signs with (a JWKS): those that are RSA of
 *  2 048 bits or more, or EC on P-256, and are not marked for something
 *  else than signing. Others are left out. */
class Keys
{
public:
    Keys ();
    ~Keys ();
    Keys (Keys&&) noexcept;
    Keys& operator= (Keys&&) noexcept;

    /** Refused with the code "keys" if @a body is not a set of keys. A
     *  set without a key that can be used is a set. */
    static Result<Keys> read (const std::string& body);

    size_t size () const;
    /** Whether there is a key with this id. */
    bool has (const std::string& kid) const;

    struct Impl;
    const Impl& impl () const { return *m_impl; }

private:
    std::unique_ptr<Impl> m_impl;
};

/** What a token has to say to be taken. */
struct Expected
{
    std::string issuer;
    std::string client_id;
    std::string nonce;
    int64_t now = 0; ///< Seconds since 1970.
};

/** Who a token is about. */
struct Claims
{
    std::string subject;
    std::string email;          ///< Empty if the token has none.
    bool email_verified = false;
    std::string name;           ///< Empty if the token has none.
};

/** How far clocks may differ, in seconds. */
constexpr int64_t clock_allowance = 60;
/** The longest token that is looked at, in bytes. */
constexpr size_t longest_token = 16 * 1024;

/** The id of the key that the token says it was signed with; empty if it
 *  says none or is no token. Nothing of the token is believed by this. */
std::string key_id (const std::string& token);

/** Check an ID token, point by point (design 22, section 3.3). Refused
 *  with one of the codes "token.shape", "token.algorithm", "token.key",
 *  "token.signature", "token.issuer", "token.audience", "token.expired",
 *  "token.future", "token.nonce" and "token.subject"; the detail is for
 *  the server's log and never for a page. */
Result<Claims> check_id_token (const std::string& token, const Keys& keys,
                               const Expected& expected);

/** The challenge of PKCE (S256) for @a verifier. */
std::string challenge_of (const std::string& verifier);

/** The address that the browser is sent to, to say who it is. */
std::string authorization_address (const Description& service,
                                   const std::string& client_id,
                                   const std::string& redirect,
                                   const std::string& state,
                                   const std::string& nonce,
                                   const std::string& challenge);

} // namespace gcse::gateway::oidc

#endif /* GCSE_GATEWAY_OIDC_HPP */
