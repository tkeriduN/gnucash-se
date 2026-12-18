// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file mail-probe.cpp
 *  @brief For the tests: the gateway's mail module, run on what is given
 *  as JSON on standard input, with what came of it as JSON on standard
 *  output. test-mail.py runs it against smtp-sink.py.
 *
 *  In:  {"account": {...}, "message": {"to": [...], "subject", "text",
 *        "attachments": [{"name", "content_type", "content" | "size"}]},
 *        "options": {"allow_private_hosts", "ca_file", "timeout"},
 *        "now": SECONDS, "id": "HEX", "compose": true|false}
 *  Out: {"problem": {"code", "field"}} when the account or the message is
 *       refused; otherwise {"text": ...} with "compose", or
 *       {"sent", "code", "reply", "message_id", "seconds"}.
 */

#include <mail.hpp>
#include <secrets.hpp>

#include <boost/json.hpp>

#include <chrono>
#include <iostream>
#include <iterator>
#include <string>

namespace json = boost::json;
using namespace gcse::gateway;

namespace
{

std::string
text_of (const json::object& object, const char* name, const std::string& otherwise = "")
{
    auto found {object.if_contains (name)};
    return found && found->is_string () ? std::string {found->as_string ()} : otherwise;
}

} // namespace

int
main ()
{
    if (!start_secrets () || !mail::start ())
        return 2;
    std::string input {std::istreambuf_iterator<char> {std::cin}, {}};
    auto given {json::parse (input).as_object ()};

    const auto& about {given.at ("account").as_object ()};
    mail::Account account;
    account.host = text_of (about, "host");
    if (auto port {about.if_contains ("port")})
        account.port = static_cast<int> (port->to_number<int64_t> ());
    account.security = text_of (about, "security", "starttls");
    account.username = text_of (about, "username");
    account.password = text_of (about, "password");
    account.from_name = text_of (about, "from_name");
    account.from_address = text_of (about, "from_address");
    account.reply_to = text_of (about, "reply_to");
    account.signature = text_of (about, "signature");

    const auto& what {given.at ("message").as_object ()};
    mail::Message message;
    if (auto to {what.if_contains ("to")})
        for (const auto& address : to->as_array ())
            message.to.emplace_back (address.as_string ());
    message.subject = text_of (what, "subject");
    message.text = text_of (what, "text");
    if (auto attachments {what.if_contains ("attachments")})
        for (const auto& item : attachments->as_array ())
        {
            const auto& one {item.as_object ()};
            mail::Attachment attachment;
            attachment.name = text_of (one, "name");
            attachment.content_type = text_of (one, "content_type", "application/pdf");
            if (auto size {one.if_contains ("size")})
            {
                auto bytes {static_cast<size_t> (size->to_number<int64_t> ())};
                attachment.content.resize (bytes);
                for (size_t i = 0; i < bytes; ++i)
                    attachment.content[i] = static_cast<char> (i * 7 % 256);
            }
            else
                attachment.content = text_of (one, "content");
            message.attachments.push_back (std::move (attachment));
        }

    auto problem {mail::check_account (account)};
    if (!problem)
        problem = mail::check_message (message);
    if (problem)
    {
        std::cout << json::serialize (json::object {
                         {"problem", {{"code", problem->code}, {"field", problem->field}}}})
                  << "\n";
        return 0;
    }

    mail::Options options;
    if (auto set {given.if_contains ("options")})
    {
        const auto& chosen {set->as_object ()};
        if (auto allow {chosen.if_contains ("allow_private_hosts")})
            options.allow_private_hosts = allow->as_bool ();
        options.ca_file = text_of (chosen, "ca_file");
        if (auto timeout {chosen.if_contains ("timeout")})
            options.timeout = static_cast<int> (timeout->to_number<int64_t> ());
    }
    auto now {given.if_contains ("now") ? given.at ("now").to_number<int64_t> () : 1797620000};
    auto id {text_of (given, "id", random_hex (16))};
    auto text {mail::compose (account, message, now, id)};
    if (given.if_contains ("compose") && given.at ("compose").as_bool ())
    {
        std::cout << json::serialize (json::object {{"text", text}}) << "\n";
        return 0;
    }
    auto started {std::chrono::steady_clock::now ()};
    auto outcome {mail::send (account, message.to, text, options)};
    std::chrono::duration<double> took {std::chrono::steady_clock::now () - started};
    std::cout << json::serialize (json::object {{"sent", outcome.sent},
                                                {"code", outcome.code},
                                                {"reply", outcome.reply},
                                                {"message_id", mail::message_id (account, id)},
                                                {"seconds", took.count ()}})
              << "\n";
    return 0;
}
