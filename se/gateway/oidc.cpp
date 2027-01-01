// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "oidc.hpp"

#include <algorithm>
#include <cmath>
#include <map>

#include <boost/json.hpp>
#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>
#include <sodium.h>

namespace json = boost::json;

namespace gcse::gateway::oidc
{

namespace
{

const char alphabet[] {
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"};

Failure
refused (const char* code, std::string detail)
{
    return {code, std::move (detail), ""};
}

/* What OpenSSL makes is given back to it. */
struct Freed
{
    void operator() (EVP_PKEY* key) const { EVP_PKEY_free (key); }
    void operator() (EVP_PKEY_CTX* context) const { EVP_PKEY_CTX_free (context); }
    void operator() (EVP_MD_CTX* context) const { EVP_MD_CTX_free (context); }
    void operator() (BIGNUM* number) const { BN_free (number); }
    void operator() (OSSL_PARAM_BLD* builder) const { OSSL_PARAM_BLD_free (builder); }
    void operator() (OSSL_PARAM* params) const { OSSL_PARAM_free (params); }
    void operator() (ECDSA_SIG* signature) const { ECDSA_SIG_free (signature); }
};
template <typename T> using Held = std::unique_ptr<T, Freed>;

Held<BIGNUM>
number_of (const std::string& bytes)
{
    return Held<BIGNUM> {BN_bin2bn (
        reinterpret_cast<const unsigned char*> (bytes.data ()),
        static_cast<int> (bytes.size ()), nullptr)};
}

/* A text member of an object; nothing if it is not there or is something
 * else. */
std::optional<std::string>
text_of (const json::object& object, const char* name)
{
    auto found {object.if_contains (name)};
    if (!found || !found->is_string ())
        return std::nullopt;
    return std::string {found->as_string ()};
}

/* A member that is a moment: seconds since 1970, which some services
 * write with decimals. */
std::optional<int64_t>
moment_of (const json::object& object, const char* name)
{
    auto found {object.if_contains (name)};
    if (!found)
        return std::nullopt;
    if (found->is_int64 ())
        return found->as_int64 ();
    if (found->is_uint64 () && found->as_uint64 () < (1ULL << 62))
        return static_cast<int64_t> (found->as_uint64 ());
    if (found->is_double () && std::isfinite (found->as_double ()) &&
        std::fabs (found->as_double ()) < 4e18)
        return static_cast<int64_t> (found->as_double ());
    return std::nullopt;
}

std::optional<json::object>
object_of (const std::string& text)
{
    boost::system::error_code unreadable;
    auto parsed {json::parse (text, unreadable)};
    if (unreadable || !parsed.is_object ())
        return std::nullopt;
    return parsed.as_object ();
}

bool
address_of_kind (const std::string& address, bool with_query)
{
    const std::string scheme {"https://"};
    if (address.size () > 500 || address.rfind (scheme, 0) != 0)
        return false;
    for (unsigned char c : address)
        if (c <= ' ' || c >= 127 || c == '"' || c == '<' || c == '>' || c == '\\' ||
            c == '^' || c == '`' || c == '{' || c == '|' || c == '}')
            return false;
    if (address.find ('#') != std::string::npos ||
        (!with_query && address.find ('?') != std::string::npos))
        return false;
    auto end {address.find_first_of ("/?", scheme.size ())};
    auto host {address.substr (scheme.size (), end == std::string::npos
                                                   ? std::string::npos
                                                   : end - scheme.size ())};
    /* No user, and a host that is a name or an address with a port at
     * most. */
    if (host.empty () || host.find ('@') != std::string::npos)
        return false;
    auto colon {host.rfind (':')};
    if (colon != std::string::npos && host.back () != ']')
    {
        auto port {host.substr (colon + 1)};
        if (port.empty () || port.size () > 5 ||
            !std::all_of (port.begin (), port.end (),
                          [] (unsigned char c) { return c >= '0' && c <= '9'; }))
            return false;
        host.resize (colon);
    }
    return !host.empty ();
}

/* One key of a service. */
struct Key
{
    std::string kid;
    std::string algorithm; ///< "RS256" or "ES256": the only one it verifies.
    Held<EVP_PKEY> key;
};

Held<EVP_PKEY>
key_from (const char* type, OSSL_PARAM_BLD* builder)
{
    Held<OSSL_PARAM> params {OSSL_PARAM_BLD_to_param (builder)};
    Held<EVP_PKEY_CTX> context {EVP_PKEY_CTX_new_from_name (nullptr, type, nullptr)};
    EVP_PKEY* made {nullptr};
    if (!params || !context || EVP_PKEY_fromdata_init (context.get ()) <= 0 ||
        EVP_PKEY_fromdata (context.get (), &made, EVP_PKEY_PUBLIC_KEY, params.get ()) <= 0)
        return nullptr;
    return Held<EVP_PKEY> {made};
}

Held<EVP_PKEY>
rsa_key (const json::object& jwk)
{
    auto n {text_of (jwk, "n")}, e {text_of (jwk, "e")};
    if (!n || !e)
        return nullptr;
    auto modulus {from_base64url (*n)}, exponent {from_base64url (*e)};
    if (!modulus || !exponent || modulus->empty () || exponent->empty () ||
        modulus->size () > 1024 || exponent->size () > 8)
        return nullptr;
    auto big_n {number_of (*modulus)}, big_e {number_of (*exponent)};
    Held<OSSL_PARAM_BLD> builder {OSSL_PARAM_BLD_new ()};
    if (!big_n || !big_e || !builder ||
        !OSSL_PARAM_BLD_push_BN (builder.get (), OSSL_PKEY_PARAM_RSA_N, big_n.get ()) ||
        !OSSL_PARAM_BLD_push_BN (builder.get (), OSSL_PKEY_PARAM_RSA_E, big_e.get ()))
        return nullptr;
    auto key {key_from ("RSA", builder.get ())};
    /* A short key is no key. */
    if (!key || EVP_PKEY_get_bits (key.get ()) < 2048)
        return nullptr;
    return key;
}

Held<EVP_PKEY>
ec_key (const json::object& jwk)
{
    auto curve {text_of (jwk, "crv")}, x {text_of (jwk, "x")}, y {text_of (jwk, "y")};
    if (!curve || *curve != "P-256" || !x || !y)
        return nullptr;
    auto bytes_x {from_base64url (*x)}, bytes_y {from_base64url (*y)};
    if (!bytes_x || !bytes_y || bytes_x->size () != 32 || bytes_y->size () != 32)
        return nullptr;
    auto point {std::string {"\x04"} + *bytes_x + *bytes_y};
    Held<OSSL_PARAM_BLD> builder {OSSL_PARAM_BLD_new ()};
    if (!builder ||
        !OSSL_PARAM_BLD_push_utf8_string (builder.get (), OSSL_PKEY_PARAM_GROUP_NAME,
                                          "prime256v1", 0) ||
        !OSSL_PARAM_BLD_push_octet_string (builder.get (), OSSL_PKEY_PARAM_PUB_KEY,
                                           point.data (), point.size ()))
        return nullptr;
    /* A point that is not on the curve does not become a key. */
    return key_from ("EC", builder.get ());
}

/* The three parts of a token, the first two also as they came. */
struct Parts
{
    std::string signed_text;
    json::object header;
    json::object payload;
    std::string signature;
};

std::optional<Parts>
parts_of (const std::string& token)
{
    if (token.empty () || token.size () > longest_token)
        return std::nullopt;
    auto first {token.find ('.')};
    auto second {first == std::string::npos ? first : token.find ('.', first + 1)};
    if (second == std::string::npos || token.find ('.', second + 1) != std::string::npos)
        return std::nullopt;
    auto header {from_base64url (token.substr (0, first))};
    auto payload {from_base64url (token.substr (first + 1, second - first - 1))};
    auto signature {from_base64url (token.substr (second + 1))};
    if (!header || !payload || !signature)
        return std::nullopt;
    auto head {object_of (*header)}, body {object_of (*payload)};
    if (!head || !body)
        return std::nullopt;
    return Parts {token.substr (0, second), std::move (*head), std::move (*body),
                  std::move (*signature)};
}

/* Whether @a signature is that of @a text by the holder of @a key. For
 * ECDSA a token has the two numbers one after the other, and OpenSSL
 * wants them as DER. */
bool
signed_by (const Key& key, const std::string& text, const std::string& signature)
{
    std::string given {signature};
    if (key.algorithm == "ES256")
    {
        if (signature.size () != 64)
            return false;
        auto r {number_of (signature.substr (0, 32))};
        auto s {number_of (signature.substr (32))};
        Held<ECDSA_SIG> both {ECDSA_SIG_new ()};
        if (!r || !s || !both || !ECDSA_SIG_set0 (both.get (), r.get (), s.get ()))
            return false;
        r.release ();
        s.release ();
        unsigned char* der {nullptr};
        auto length {i2d_ECDSA_SIG (both.get (), &der)};
        if (length <= 0)
            return false;
        given.assign (reinterpret_cast<const char*> (der), static_cast<size_t> (length));
        OPENSSL_free (der);
    }
    Held<EVP_MD_CTX> context {EVP_MD_CTX_new ()};
    if (!context ||
        EVP_DigestVerifyInit (context.get (), nullptr, EVP_sha256 (), nullptr,
                              key.key.get ()) <= 0)
        return false;
    return EVP_DigestVerify (
               context.get (),
               reinterpret_cast<const unsigned char*> (given.data ()), given.size (),
               reinterpret_cast<const unsigned char*> (text.data ()), text.size ()) == 1;
}

} // namespace

std::string
base64url (const std::string& bytes)
{
    std::string text;
    text.reserve ((bytes.size () + 2) / 3 * 4);
    unsigned int held {0};
    int bits {0};
    for (unsigned char byte : bytes)
    {
        held = (held << 8) | byte;
        bits += 8;
        while (bits >= 6)
        {
            bits -= 6;
            text.push_back (alphabet[(held >> bits) & 63]);
        }
    }
    if (bits > 0)
        text.push_back (alphabet[(held << (6 - bits)) & 63]);
    return text;
}

std::optional<std::string>
from_base64url (const std::string& text)
{
    if (text.size () % 4 == 1)
        return std::nullopt;
    std::string bytes;
    bytes.reserve (text.size () * 3 / 4);
    unsigned int held {0};
    int bits {0};
    for (char c : text)
    {
        auto found {std::find (alphabet, alphabet + 64, c)};
        if (found == alphabet + 64)
            return std::nullopt;
        held = (held << 6) | static_cast<unsigned int> (found - alphabet);
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            bytes.push_back (static_cast<char> ((held >> bits) & 255));
        }
    }
    /* What is left over is nothing: two texts are not one value. */
    if (held & ((1U << bits) - 1))
        return std::nullopt;
    return bytes;
}

std::string
url_encoded (const std::string& text)
{
    static const char digits[] {"0123456789ABCDEF"};
    std::string encoded;
    for (unsigned char c : text)
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '.' || c == '_' || c == '~')
            encoded.push_back (static_cast<char> (c));
        else
        {
            encoded.push_back ('%');
            encoded.push_back (digits[c >> 4]);
            encoded.push_back (digits[c & 15]);
        }
    return encoded;
}

bool
issuer_address (const std::string& address)
{
    return address_of_kind (address, false);
}

bool
https_address (const std::string& address)
{
    return address_of_kind (address, true);
}

std::string
description_address (const std::string& issuer)
{
    return issuer + (issuer.back () == '/' ? "" : "/") +
        ".well-known/openid-configuration";
}

Result<Description>
read_description (const std::string& body, const std::string& issuer)
{
    auto said {object_of (body)};
    if (!said)
        return std::unexpected (refused ("description", "It is not a JSON object."));
    Description description;
    auto own {text_of (*said, "issuer")};
    /* The issuer is the one that was asked, to the letter: a description
     * that names another one is another service's. */
    if (!own || *own != issuer)
        return std::unexpected (
            refused ("description", "It is the description of another issuer."));
    description.issuer = *own;
    for (auto [name, into] : {std::pair {"authorization_endpoint",
                                         &description.authorization_endpoint},
                              std::pair {"token_endpoint", &description.token_endpoint},
                              std::pair {"jwks_uri", &description.jwks_uri}})
    {
        auto address {text_of (*said, name)};
        if (!address || !https_address (*address))
            return std::unexpected (refused (
                "description", std::string {name} + " is not an https address."));
        *into = *address;
    }
    /* Without a list the service takes the header: that is what the
     * specification says a service does. */
    if (auto methods {said->if_contains ("token_endpoint_auth_methods_supported")};
        methods && methods->is_array ())
    {
        bool basic {false}, post {false};
        for (const auto& method : methods->as_array ())
            if (method.is_string ())
            {
                basic = basic || method.as_string () == "client_secret_basic";
                post = post || method.as_string () == "client_secret_post";
            }
        if (!basic && !post)
            return std::unexpected (refused (
                "description", "The service takes no client secret the ways known here."));
        description.basic = basic;
    }
    return description;
}

struct Keys::Impl
{
    std::vector<Key> keys;
};

Keys::Keys () : m_impl {std::make_unique<Impl> ()} {}
Keys::~Keys () = default;
Keys::Keys (Keys&&) noexcept = default;
Keys& Keys::operator= (Keys&&) noexcept = default;

Result<Keys>
Keys::read (const std::string& body)
{
    auto said {object_of (body)};
    auto list {said ? said->if_contains ("keys") : nullptr};
    if (!list || !list->is_array ())
        return std::unexpected (refused ("keys", "It is not a set of keys."));
    Keys keys;
    for (const auto& one : list->as_array ())
    {
        if (!one.is_object () || keys.m_impl->keys.size () >= 50)
            continue;
        const auto& jwk {one.as_object ()};
        auto type {text_of (jwk, "kty")};
        auto use {text_of (jwk, "use")};
        auto algorithm {text_of (jwk, "alg")};
        if (!type || (use && *use != "sig"))
            continue;
        Key key;
        if (*type == "RSA")
        {
            key.algorithm = "RS256";
            key.key = rsa_key (jwk);
        }
        else if (*type == "EC")
        {
            key.algorithm = "ES256";
            key.key = ec_key (jwk);
        }
        /* A key that says it is for another algorithm is for that. */
        if (!key.key || (algorithm && *algorithm != key.algorithm))
            continue;
        key.kid = text_of (jwk, "kid").value_or ("");
        keys.m_impl->keys.push_back (std::move (key));
    }
    return keys;
}

size_t
Keys::size () const
{
    return m_impl->keys.size ();
}

bool
Keys::has (const std::string& kid) const
{
    return std::any_of (m_impl->keys.begin (), m_impl->keys.end (),
                        [&kid] (const Key& key) { return key.kid == kid; });
}

std::string
key_id (const std::string& token)
{
    auto parts {parts_of (token)};
    if (!parts)
        return {};
    return text_of (parts->header, "kid").value_or ("");
}

Result<Claims>
check_id_token (const std::string& token, const Keys& keys, const Expected& expected)
{
    auto parts {parts_of (token)};
    if (!parts)
        return std::unexpected (refused ("token.shape", "It is not a signed token."));

    /* The algorithm is one of the two, and the key decides which: what
     * the header says is only compared with it. "none" and the symmetric
     * ones are among everything else. */
    auto algorithm {text_of (parts->header, "alg")};
    if (!algorithm || (*algorithm != "RS256" && *algorithm != "ES256"))
        return std::unexpected (refused (
            "token.algorithm", "The algorithm is " + algorithm.value_or ("missing") + "."));
    if (parts->header.contains ("crit"))
        return std::unexpected (refused (
            "token.shape", "The token asks for something that is not known here."));

    const Key* key {nullptr};
    auto kid {text_of (parts->header, "kid")};
    if (!kid && parts->header.contains ("kid"))
        return std::unexpected (refused (
            "token.shape", "The id of the key is not a text."));
    for (const auto& one : keys.impl ().keys)
    {
        if (one.algorithm != *algorithm || (kid && one.kid != *kid))
            continue;
        /* Without an id, only if no other key could be meant. */
        if (key)
            return std::unexpected (refused (
                "token.key", "More than one key fits, and the token names none."));
        key = &one;
    }
    if (!key)
        return std::unexpected (refused (
            "token.key", "The service has no such key for " + *algorithm + "."));
    if (!signed_by (*key, parts->signed_text, parts->signature))
        return std::unexpected (refused ("token.signature", "The signature is not right."));

    /* From here on the token is the service's own. What it says has to
     * be about this client, now, and the sign-in that was begun. */
    const auto& said {parts->payload};
    auto issuer {text_of (said, "iss")};
    if (!issuer || *issuer != expected.issuer)
        return std::unexpected (refused ("token.issuer", "It is from another issuer."));

    auto audience {said.if_contains ("aud")};
    size_t audiences {0};
    bool ours {false};
    if (audience && audience->is_string ())
    {
        audiences = 1;
        ours = audience->as_string () == expected.client_id;
    }
    else if (audience && audience->is_array ())
        for (const auto& one : audience->as_array ())
        {
            ++audiences;
            ours = ours || (one.is_string () && one.as_string () == expected.client_id);
        }
    auto party {text_of (said, "azp")};
    if (!ours || (audiences > 1 && !party) || (party && *party != expected.client_id))
        return std::unexpected (refused ("token.audience", "It is for another client."));

    auto expires {moment_of (said, "exp")};
    if (!expires || *expires + clock_allowance <= expected.now)
        return std::unexpected (refused ("token.expired", "It is no longer good."));
    for (const char* name : {"iat", "nbf"})
        if (said.contains (name))
        {
            auto moment {moment_of (said, name)};
            if (!moment || *moment - clock_allowance > expected.now)
                return std::unexpected (
                    refused ("token.future", "It is from a time that has not come."));
        }

    auto nonce {text_of (said, "nonce")};
    if (expected.nonce.empty () || !nonce || nonce->size () != expected.nonce.size () ||
        sodium_memcmp (nonce->data (), expected.nonce.data (), nonce->size ()) != 0)
        return std::unexpected (
            refused ("token.nonce", "It is not for the sign-in that was begun."));

    Claims claims;
    auto subject {text_of (said, "sub")};
    if (!subject || subject->empty () || subject->size () > 255)
        return std::unexpected (refused ("token.subject", "It does not say who."));
    claims.subject = *subject;
    claims.email = text_of (said, "email").value_or ("");
    /* Verified is the word true, and nothing that looks like it. */
    auto verified {said.if_contains ("email_verified")};
    claims.email_verified = verified && verified->is_bool () && verified->as_bool ();
    claims.name = text_of (said, "name").value_or ("");
    return claims;
}

std::string
challenge_of (const std::string& verifier)
{
    unsigned char hash[crypto_hash_sha256_BYTES];
    crypto_hash_sha256 (hash, reinterpret_cast<const unsigned char*> (verifier.data ()),
                        verifier.size ());
    return base64url (std::string {reinterpret_cast<const char*> (hash), sizeof hash});
}

std::string
authorization_address (const Description& service, const std::string& client_id,
                       const std::string& redirect, const std::string& state,
                       const std::string& nonce, const std::string& challenge)
{
    auto address {service.authorization_endpoint};
    address += address.find ('?') == std::string::npos ? '?' : '&';
    address += "response_type=code&scope=" + url_encoded ("openid email profile") +
        "&client_id=" + url_encoded (client_id) +
        "&redirect_uri=" + url_encoded (redirect) + "&state=" + url_encoded (state) +
        "&nonce=" + url_encoded (nonce) + "&code_challenge=" + url_encoded (challenge) +
        "&code_challenge_method=S256";
    return address;
}

} // namespace gcse::gateway::oidc
