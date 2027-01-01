// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "sign-in.hpp"

#include <ctime>
#include <utility>

#include <boost/json.hpp>

#include "secrets.hpp"

namespace json = boost::json;

namespace gcse::gateway
{

namespace
{

Failure
refused (const char* code, std::string detail)
{
    return {code, std::move (detail), ""};
}

/* What went wrong when a server was asked, in a sentence. */
std::string
said (const std::string& what, const Failure& failure)
{
    return what + " could not be read: " + failure.code +
        (failure.detail.empty () ? "" : " (" + failure.detail + ")");
}

} // namespace

SignInServices::SignInServices (https::Options options, Clock clock)
    : m_options {std::move (options)},
      m_clock {clock ? std::move (clock)
                     : Clock {[] { return static_cast<int64_t> (std::time (nullptr)); }}}
{
}

Result<oidc::Description>
SignInServices::description (const std::string& issuer, bool anew)
{
    if (!oidc::issuer_address (issuer))
        return std::unexpected (refused ("sign-in-service.unreachable",
                                         "The issuer is not an https address."));
    auto now {m_clock ()};
    if (!anew)
    {
        std::lock_guard lock {m_mutex};
        auto known {m_known.find (issuer)};
        if (known != m_known.end () && now - known->second.read_at < kept)
            return known->second.description;
    }
    /* Asked without the lock: another sign-in does not wait for this
     * service. Two that ask at once both ask, and the last one is kept. */
    auto answer {https::get (oidc::description_address (issuer), m_options)};
    if (!answer)
        return std::unexpected (refused ("sign-in-service.unreachable",
                                         said ("The service's description",
                                               answer.error ())));
    if (answer->status != 200)
        return std::unexpected (refused (
            "sign-in-service.unreachable",
            "The service's description was answered with status " +
                std::to_string (answer->status) + "."));
    auto read {oidc::read_description (answer->body, issuer)};
    if (!read)
        return std::unexpected (refused ("sign-in-service.unreachable",
                                         "The service's description is not one: " +
                                             read.error ().detail));
    std::lock_guard lock {m_mutex};
    /* No more are kept than an organisation or two have: what was only
     * tried is forgotten with the rest. */
    if (m_known.size () >= 50 && !m_known.contains (issuer))
        m_known.clear ();
    auto& known {m_known[issuer]};
    known.description = *read;
    known.read_at = now;
    return *read;
}

Result<std::shared_ptr<const oidc::Keys>>
SignInServices::keys (const oidc::Description& service, const std::string& kid)
{
    auto now {m_clock ()};
    {
        std::lock_guard lock {m_mutex};
        auto& known {m_known[service.issuer]};
        if (known.keys && now - known.keys_at < kept)
        {
            /* A key that is not among them may be a new one of the
             * service's, or made up: asked about, but not at every
             * token. */
            if (kid.empty () || known.keys->has (kid) ||
                now - known.keys_asked_at < asked_again)
                return known.keys;
        }
        known.keys_asked_at = now;
    }
    auto answer {https::get (service.jwks_uri, m_options)};
    if (!answer)
        return std::unexpected (refused ("unavailable",
                                         said ("The service's keys", answer.error ())));
    if (answer->status != 200)
        return std::unexpected (refused (
            "unavailable", "The service's keys were answered with status " +
                               std::to_string (answer->status) + "."));
    auto read {oidc::Keys::read (answer->body)};
    if (!read)
        return std::unexpected (refused ("unavailable", read.error ().detail));
    auto fresh {std::make_shared<const oidc::Keys> (std::move (*read))};
    std::lock_guard lock {m_mutex};
    auto& known {m_known[service.issuer]};
    known.keys = fresh;
    known.keys_at = now;
    return fresh;
}

Result<oidc::Claims>
SignInServices::who (const Returned& returned)
{
    auto service {description (returned.issuer)};
    if (!service)
        return std::unexpected (refused ("unavailable", service.error ().detail));

    std::vector<std::pair<std::string, std::string>> form {
        {"grant_type", "authorization_code"},
        {"code", returned.code},
        {"redirect_uri", returned.redirect},
        {"code_verifier", returned.verifier}};
    std::optional<std::pair<std::string, std::string>> basic;
    if (service->basic)
        /* In the header the two are written as in a form first (RFC 6749,
         * section 2.3.1). */
        basic = {oidc::url_encoded (returned.client_id),
                 oidc::url_encoded (returned.client_secret)};
    else
    {
        form.emplace_back ("client_id", returned.client_id);
        form.emplace_back ("client_secret", returned.client_secret);
    }
    auto answer {https::post_form (service->token_endpoint, form, basic, m_options)};
    for (auto& [name, value] : form)
        forget (value);
    if (basic)
        forget (basic->second);
    if (!answer)
        return std::unexpected (refused ("unavailable",
                                         said ("The service's token", answer.error ())));
    boost::system::error_code unreadable;
    auto parsed {json::parse (answer->body, unreadable)};
    if (answer->status != 200)
    {
        /* What the service calls its refusal is a word of a few that the
         * specification lists; it is logged, and nothing else of what it
         * answered. */
        std::string word;
        if (!unreadable && parsed.is_object ())
            if (auto error {parsed.as_object ().if_contains ("error")};
                error && error->is_string () && error->as_string ().size () <= 40)
                for (unsigned char c : error->as_string ())
                    if ((c >= 'a' && c <= 'z') || c == '_')
                        word.push_back (static_cast<char> (c));
        return std::unexpected (refused (
            answer->status >= 500 ? "unavailable" : "denied",
            "The service answered the code with status " +
                std::to_string (answer->status) +
                (word.empty () ? "." : " (" + word + ").")));
    }
    auto token {!unreadable && parsed.is_object ()
                    ? parsed.as_object ().if_contains ("id_token")
                    : nullptr};
    if (!token || !token->is_string ())
        return std::unexpected (refused (
            "unavailable", "The service's answer to the code has no ID token."));
    std::string id_token {token->as_string ()};

    auto keys_now {keys (*service, oidc::key_id (id_token))};
    if (!keys_now)
        return std::unexpected (keys_now.error ());
    auto claims {oidc::check_id_token (
        id_token, **keys_now,
        {returned.issuer, returned.client_id, returned.nonce, m_clock ()})};
    if (!claims)
        return std::unexpected (refused (
            "invalid", claims.error ().code + ": " + claims.error ().detail));
    return claims;
}

} // namespace gcse::gateway
