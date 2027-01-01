// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "two-factor.hpp"

#include "secrets.hpp"
#include "totp.hpp"

#include <http-message.hpp>
#include <qr.hpp>

namespace json = boost::json;

namespace gcse::gateway
{

namespace
{

Failure
unavailable ()
{
    return {"server.unavailable", "The server's key cannot be read.", ""};
}

/* A recovery code as it is kept: only the holder of the server's key can
 * tell what is a code from the database, and a code is its user's alone. */
std::string
recovery_hash (const std::string& key, const std::string& username,
               const std::string& plain)
{
    return keyed_hash (key, "recovery:" + username + ":" + plain);
}

struct NewCodes
{
    std::vector<std::string> shown;
    std::vector<std::string> hashes;
};

NewCodes
make_codes (const std::string& key, const std::string& username)
{
    NewCodes codes;
    codes.shown = new_recovery_codes ();
    for (const auto& code : codes.shown)
        codes.hashes.push_back (
            recovery_hash (key, username, recovery_code_plain (code)));
    return codes;
}

json::array
as_array (const std::vector<std::string>& texts)
{
    json::array array;
    for (const auto& text : texts)
        array.emplace_back (text);
    return array;
}

/* What the app calls the account: the user at this server, so that the
 * same name on two servers is two entries in the app. */
std::string
account_of (const Config& config, const User& user)
{
    auto host {config.public_url.substr (config.public_url.find ("://") + 3)};
    return user.username + "@" + host;
}

} // namespace

CodeJudged
judge_code (Store& store, const Config& config, const std::string& username,
            const std::string& typed, const Actor& actor)
{
    CodeJudged judged;
    auto factor {store.second_factor (username)};
    if (!factor || !factor->on)
        return judged;
    auto key {mail_key (config.mail_key_file ())};
    if (!key)
    {
        judged.unavailable = true;
        return judged;
    }
    if (looks_like_totp (typed))
    {
        auto secret {unseal (*key, factor->sealed_secret)};
        if (!secret)
        {
            judged.unavailable = true;
            return judged;
        }
        auto step {totp_accept (*secret, typed, store.now (), factor->last_step)};
        forget (*secret);
        /* Two requests with the same code at once: one of them notes the
         * step, and the other finds it noted. */
        judged.right = step && store.accept_totp_step (username, *step);
        return judged;
    }
    auto plain {recovery_code_plain (typed)};
    if (plain.empty ())
        return judged;
    auto left {store.use_recovery_code (username, recovery_hash (*key, username, plain),
                                        actor)};
    if (!left)
        return judged;
    judged.right = true;
    judged.recovery = true;
    judged.left = *left;
    return judged;
}

json::object
two_factor_json (const Store& store, const std::string& username)
{
    auto factor {store.second_factor (username)};
    json::object out {{"enabled", factor && factor->on},
                      {"required", store.two_factor_asked_of (username)}};
    if (factor && factor->on)
    {
        out["since"] = gcse::http::rfc3339 (factor->since);
        out["recovery_codes_left"] = factor->recovery_left;
    }
    return out;
}

Result<json::object>
begin_two_factor (Store& store, const Config& config, const User& user)
{
    auto key {mail_key (config.mail_key_file ())};
    if (!key)
        return std::unexpected (unavailable ());
    auto secret {new_totp_secret ()};
    if (auto kept {store.begin_second_factor (user.username, seal (*key, secret))};
        !kept)
    {
        forget (secret);
        return std::unexpected (kept.error ());
    }
    auto address {otpauth_address ("GnuCash SE", account_of (config, user), secret)};
    json::object out {{"secret", base32 (secret)},
                      {"address", address},
                      {"qr_svg", gcse::qr_svg (address)},
                      {"expires_at",
                       gcse::http::rfc3339 (store.now () + Store::pending_lifetime)}};
    forget (secret);
    return out;
}

Result<TurnedOn>
prove_two_factor (Store& store, const Config& config, const User& user,
                  const std::string& typed, const std::string& session,
                  const Actor& actor)
{
    auto factor {store.second_factor (user.username)};
    if (factor && factor->on)
        return std::unexpected (
            Failure {"two-factor.already-on", "The second factor is on already.", ""});
    if (!factor || factor->sealed_pending.empty () ||
        factor->pending_until <= store.now ())
        return std::unexpected (Failure {
            "two-factor.setup-expired",
            "There is no secret to prove (any more). Begin again.", ""});
    auto key {mail_key (config.mail_key_file ())};
    auto secret {key ? unseal (*key, factor->sealed_pending) : std::nullopt};
    if (!secret)
        return std::unexpected (unavailable ());
    auto step {looks_like_totp (typed)
                   ? totp_accept (*secret, typed, store.now (), 0)
                   : std::nullopt};
    forget (*secret);
    if (!step)
        return std::unexpected (Failure {
            "two-factor.code-incorrect",
            "That is not the code that the app shows now.", "code"});
    auto codes {make_codes (*key, user.username)};
    auto ended {store.enable_second_factor (user.username, *step, codes.hashes, session,
                                            actor)};
    if (!ended)
        return std::unexpected (ended.error ());
    TurnedOn on;
    on.answer = two_factor_json (store, user.username);
    on.answer["recovery_codes"] = as_array (codes.shown);
    on.ended_sessions = std::move (*ended);
    return on;
}

Result<json::object>
renew_recovery_codes (Store& store, const Config& config, const std::string& username,
                      const Actor& actor)
{
    auto key {mail_key (config.mail_key_file ())};
    if (!key)
        return std::unexpected (unavailable ());
    auto codes {make_codes (*key, username)};
    if (auto kept {store.replace_recovery_codes (username, codes.hashes, actor)}; !kept)
        return std::unexpected (kept.error ());
    auto out {two_factor_json (store, username)};
    out["recovery_codes"] = as_array (codes.shown);
    return out;
}

} // namespace gcse::gateway
