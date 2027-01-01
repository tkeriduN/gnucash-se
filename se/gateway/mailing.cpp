// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "mailing.hpp"

#include "secrets.hpp"

#include <http-message.hpp>

#include <algorithm>
#include <ctime>
#include <initializer_list>

namespace json = boost::json;
using gcse::http::rfc3339;

namespace gcse::gateway
{

namespace
{

Failure
refused (std::string code, std::string detail, std::string field = "")
{
    return {std::move (code), std::move (detail), std::move (field)};
}

/* The body as an object with no other members than these; nothing if it
 * is anything else. */
std::optional<json::object>
object_of (const std::string& body, std::initializer_list<const char*> members)
{
    boost::system::error_code unreadable;
    auto parsed {json::parse (body, unreadable)};
    if (unreadable || !parsed.is_object ())
        return std::nullopt;
    for (const auto& member : parsed.as_object ())
        if (std::none_of (members.begin (), members.end (),
                          [&member] (const char* name) { return member.key () == name; }))
            return std::nullopt;
    return parsed.as_object ();
}

/* A text member, if it is there; false if it is there and is something
 * else, or longer than any text that is taken. */
bool
text_of (const json::object& body, const char* name, std::string& into)
{
    auto found {body.if_contains (name)};
    if (!found)
        return true;
    if (!found->is_string () || found->as_string ().size () > 400'000)
        return false;
    into = std::string {found->as_string ()};
    return true;
}

bool
is_letter_or_digit (char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

/* An address of a PDF below a company: a path of plain segments and a
 * query that asks for format=pdf, once. Nothing that a book host or the
 * way there could take for another place: no "." or ".." segment, no
 * escaped slash or dot, no fragment. */
bool
pdf_address (const std::string& address)
{
    if (address.empty () || address.size () > 2048 || address.front () != '/')
        return false;
    /* These are nothing but a PDF. */
    if (letter_of (address))
        return true;
    auto question {address.find ('?')};
    if (question == std::string::npos)
        return false;
    auto path {address.substr (0, question)};
    auto query {address.substr (question + 1)};
    size_t at {1};
    while (at <= path.size ())
    {
        auto end {path.find ('/', at)};
        if (end == std::string::npos)
            end = path.size ();
        auto segment {path.substr (at, end - at)};
        if (segment.empty () || segment == "." || segment == ".." ||
            !std::all_of (segment.begin (), segment.end (), [] (char c)
                          { return is_letter_or_digit (c) || c == '-' || c == '_' ||
                                c == '.'; }))
            return false;
        at = end + 1;
    }
    if (!std::all_of (query.begin (), query.end (), [] (char c)
                      { return is_letter_or_digit (c) || c == '=' || c == '&' || c == '-' ||
                            c == '_' || c == '.' || c == '~' || c == ':' || c == ',' ||
                            c == '%' || c == '+'; }))
        return false;
    size_t formats {0};
    bool pdf {false};
    at = 0;
    while (at <= query.size ())
    {
        auto end {query.find ('&', at)};
        if (end == std::string::npos)
            end = query.size ();
        auto pair {query.substr (at, end - at)};
        /* A name is as it is written, so that format is counted however
         * the rest is encoded. */
        if (pair.substr (0, pair.find ('=')).find ('%') != std::string::npos)
            return false;
        if (pair.rfind ("format=", 0) == 0)
        {
            ++formats;
            pdf = pair == "format=pdf";
        }
        at = end + 1;
    }
    return formats == 1 && pdf;
}

int
hex_value (char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

std::string
utc_minute (int64_t seconds)
{
    auto time {static_cast<std::time_t> (seconds)};
    std::tm when {};
    gmtime_r (&time, &when);
    char text[32];
    std::strftime (text, sizeof text, "%Y-%m-%d %H:%M", &when);
    return text;
}

} // namespace

json::object
mail_account_json (const MailAccountRecord& account)
{
    json::object out {{"host", account.host},
                      {"port", account.port},
                      {"security", account.security},
                      {"password_set", !account.sealed_password.empty ()},
                      {"from_address", account.from_address},
                      {"updated_at", rfc3339 (account.updated_at)},
                      {"updated_by", account.updated_by}};
    if (!account.username.empty ())
        out["username"] = account.username;
    if (!account.from_name.empty ())
        out["from_name"] = account.from_name;
    if (!account.reply_to.empty ())
        out["reply_to"] = account.reply_to;
    if (!account.signature.empty ())
        out["signature"] = account.signature;
    return out;
}

json::object
sent_mail_json (const SentMail& mail)
{
    json::array to;
    for (const auto& address : mail.to)
        to.emplace_back (address);
    json::array attachments;
    for (const auto& attached : mail.attachments)
        attachments.emplace_back (json::object {{"name", attached.name},
                                                {"size", attached.size},
                                                {"sha256", attached.sha256}});
    json::object out {{"id", std::to_string (mail.id)},
                      {"at", rfc3339 (mail.at)},
                      {"kind", mail.kind},
                      {"sender", mail.sender},
                      {"to", to},
                      {"subject", mail.subject},
                      {"attachments", attachments},
                      {"sent", mail.sent}};
    if (!mail.code.empty ())
        out["code"] = mail.code;
    if (!mail.reply.empty ())
        out["reply"] = mail.reply;
    if (!mail.message_id.empty ())
        out["message_id"] = mail.message_id;
    return out;
}

Result<AccountChange>
read_account_change (const std::string& body)
{
    auto object {object_of (body, {"host", "port", "security", "username", "password",
                                   "from_name", "from_address", "reply_to", "signature"})};
    AccountChange change;
    auto& account {change.account};
    std::string password;
    bool readable {object.has_value ()};
    if (readable)
    {
        readable = text_of (*object, "host", account.host) &&
            text_of (*object, "security", account.security) &&
            text_of (*object, "username", account.username) &&
            text_of (*object, "password", password) &&
            text_of (*object, "from_name", account.from_name) &&
            text_of (*object, "from_address", account.from_address) &&
            text_of (*object, "reply_to", account.reply_to) &&
            text_of (*object, "signature", account.signature) &&
            object->contains ("host") && object->contains ("from_address");
        if (auto port {object->if_contains ("port")})
        {
            if (!port->is_int64 () || port->as_int64 () < 0 || port->as_int64 () > 65535)
                return std::unexpected (refused ("mail.port-invalid",
                                                 "The port is a number from 1 to 65535.",
                                                 "port"));
            account.port = static_cast<int> (port->as_int64 ());
        }
        if (object->contains ("password"))
            change.password = password;
    }
    if (!readable)
        return std::unexpected (refused ("request.invalid",
                                         "The body is not what a mail account is set with: "
                                         "host and from_address at least."));
    mail::Account checked {account.host,      account.port,         account.security,
                           account.username,  password,             account.from_name,
                           account.from_address, account.reply_to,  account.signature};
    auto wrong {mail::check_account (checked)};
    forget (checked.password);
    forget (password);
    if (wrong)
    {
        if (change.password)
            forget (*change.password);
        return std::unexpected (*wrong);
    }
    return change;
}

Result<NewMail>
read_new_mail (const std::string& body)
{
    auto object {object_of (body, {"to", "subject", "text", "attachments"})};
    NewMail wanted;
    bool readable {object && text_of (*object, "subject", wanted.subject) &&
                   text_of (*object, "text", wanted.text)};
    if (readable)
    {
        auto to {object->if_contains ("to")};
        readable = to && to->is_array () && to->as_array ().size () <= 1000;
        if (readable)
            for (const auto& address : to->as_array ())
            {
                if (!address.is_string () || address.as_string ().size () > 1000)
                {
                    readable = false;
                    break;
                }
                wanted.to.emplace_back (address.as_string ());
            }
    }
    if (readable)
        if (auto attachments {object->if_contains ("attachments")})
        {
            readable = attachments->is_array () &&
                attachments->as_array ().size () <= 1000;
            if (readable)
                for (const auto& address : attachments->as_array ())
                {
                    if (!address.is_string () || address.as_string ().size () > 4096)
                    {
                        readable = false;
                        break;
                    }
                    wanted.attachments.emplace_back (address.as_string ());
                }
        }
    if (!readable)
        return std::unexpected (refused ("request.invalid",
                                         "The body is not what a message is sent with: to "
                                         "as a list of addresses, and a subject."));
    mail::Message message {wanted.to, wanted.subject, wanted.text, {}};
    if (auto wrong {mail::check_message (message)})
        return std::unexpected (*wrong);
    if (wanted.attachments.size () > most_attachments)
        return std::unexpected (refused ("mail.attachment-invalid",
                                         "A message has at most ten attachments.",
                                         "attachments"));
    for (size_t i = 0; i < wanted.attachments.size (); ++i)
        if (!pdf_address (wanted.attachments[i]))
            return std::unexpected (refused (
                "mail.attachment-invalid",
                "An attachment is the address of a PDF in the same company, such as "
                "/reports/balance?from=2026-01-01&to=2026-12-31&format=pdf or "
                "/invoices/ID/pdf.",
                "attachments[" + std::to_string (i) + "]"));
    return wanted;
}

Result<std::string>
read_test_mail (const std::string& body)
{
    auto object {object_of (body, {"to"})};
    std::string to;
    if (!object || !text_of (*object, "to", to) || !object->contains ("to"))
        return std::unexpected (refused ("request.invalid",
                                         "The body is the address that the test is sent to."));
    if (!mail::valid_address (to))
        return std::unexpected (refused ("mail.address-invalid",
                                         "Not an address that mail can be sent to: an address "
                                         "is local@domain, without a name.",
                                         "to"));
    return to;
}

std::optional<std::string>
attachment_target (const std::string& company, const std::string& address)
{
    if (!pdf_address (address))
        return std::nullopt;
    return "/api/v1/companies/" + company + address;
}

std::optional<Letter>
letter_of (const std::string& address)
{
    for (const auto& [before, reminder] : {std::pair {std::string {"/invoices/"}, false},
                                           std::pair {std::string {"/reminders/"}, true}})
    {
        const std::string after {"/pdf"};
        if (address.size () <= before.size () + after.size () ||
            !address.starts_with (before) || !address.ends_with (after))
            continue;
        auto id {address.substr (before.size (),
                                 address.size () - before.size () - after.size ())};
        if (id.size () <= 64 &&
            std::all_of (id.begin (), id.end (), is_letter_or_digit))
            return Letter {reminder, std::move (id)};
    }
    return std::nullopt;
}

std::string
disposition_name (const std::string& value)
{
    /* The full name, as RFC 6266 and 2231 have it, before the plain one. */
    const std::string extended {"filename*=UTF-8''"};
    if (auto at {value.find (extended)}; at != std::string::npos)
    {
        std::string name;
        for (auto i = at + extended.size (); i < value.size () && value[i] != ';'; ++i)
        {
            if (value[i] == '%' && i + 2 < value.size () && hex_value (value[i + 1]) >= 0 &&
                hex_value (value[i + 2]) >= 0)
            {
                name += static_cast<char> (hex_value (value[i + 1]) * 16 +
                                           hex_value (value[i + 2]));
                i += 2;
            }
            else
                name += value[i];
        }
        if (mail::valid_utf8 (name))
            return name;
    }
    const std::string plain {"filename=\""};
    if (auto at {value.find (plain)}; at != std::string::npos)
    {
        std::string name;
        for (auto i = at + plain.size (); i < value.size () && value[i] != '"'; ++i)
            name += value[i] == '\\' && i + 1 < value.size () ? value[++i] : value[i];
        return name;
    }
    return "";
}

Delivery
deliver (const Config& config, const MailAccountRecord& record, const mail::Message& message)
{
    Delivery delivery;
    for (const auto& attachment : message.attachments)
        delivery.attached.push_back ({attachment.name,
                                      static_cast<int64_t> (attachment.content.size ()),
                                      token_hash (attachment.content)});
    mail::Account account {record.host,      record.port,         record.security,
                           record.username,  "",                  record.from_name,
                           record.from_address, record.reply_to,  record.signature};
    if (!record.sealed_password.empty ())
    {
        auto key {mail_key (config.mail_key_file ())};
        auto plain {key ? unseal (*key, record.sealed_password) : std::nullopt};
        if (key)
            forget (*key);
        if (!plain)
        {
            delivery.outcome = {false, "mail.password-unreadable", ""};
            return delivery;
        }
        account.password = std::move (*plain);
    }
    auto id {random_hex (16)};
    auto text {mail::compose (account, message, static_cast<int64_t> (std::time (nullptr)),
                              id)};
    delivery.outcome = mail::send (account, message.to, text,
                                   {config.mail.allow_private_hosts, config.mail.ca_file,
                                    config.mail.timeout});
    if (delivery.outcome.sent)
        delivery.message_id = mail::message_id (account, id);
    forget (account.password);
    return delivery;
}

mail::Message
invitation (const Config& config, const User& user, const std::string& url, int64_t expires_at)
{
    auto name {user.display_name.empty () ? user.username : user.display_name};
    auto until {utc_minute (expires_at)};
    mail::Message message;
    message.to = {user.email};
    message.subject = "Inbjudan till GnuCash SE / Invitation to GnuCash SE";
    message.text =
        "Hej " + name + "!\n\n"
        "Du har fått ett konto i GnuCash SE på " + config.public_url +
        " med användarnamnet " + user.username + ". Välj ditt lösenord här:\n\n" + url +
        "\n\n"
        "Länken kan användas en gång och gäller till " + until +
        " (UTC). Har du inte väntat dig det här brevet kan du bortse från det.\n\n"
        "* * *\n\n"
        "Hello " + name + ",\n\n"
        "you have been given an account in GnuCash SE at " + config.public_url +
        ", with the user name " + user.username + ". Choose your password here:\n\n" + url +
        "\n\n"
        "The link can be used once and holds until " + until +
        " (UTC). If you did not expect this message, you can ignore it.\n";
    return message;
}

Delivery
deliver_from_server (const Config& config, const mail::Message& message)
{
    Delivery delivery;
    const auto& own {config.server_mail};
    mail::Account account {own.host,      own.port,         own.security,
                           own.username,  own.password,     own.from_name,
                           own.from_address, "",            ""};
    if (!own.any ())
    {
        delivery.outcome = {false, "mail.no-account", ""};
        return delivery;
    }
    auto id {random_hex (16)};
    auto text {mail::compose (account, message, static_cast<int64_t> (std::time (nullptr)),
                              id)};
    delivery.outcome = mail::send (account, message.to, text,
                                   {config.mail.allow_private_hosts, config.mail.ca_file,
                                    config.mail.timeout});
    if (delivery.outcome.sent)
        delivery.message_id = mail::message_id (account, id);
    forget (account.password);
    return delivery;
}

mail::Message
registration_confirmation (const Config& config, const Registration& asked,
                           const std::string& url)
{
    auto until {utc_minute (asked.expires_at)};
    mail::Message message;
    message.to = {asked.email};
    message.subject = "Bekräfta din registrering / Confirm your registration";
    message.text =
        "Hej " + asked.display_name + "!\n\n"
        "Någon har bett om att registrera " + asked.organisation +
        " i GnuCash SE på " + config.public_url + " med den här adressen och "
        "användarnamnet " + asked.username + ". Var det du, bekräfta adressen här:\n\n" +
        url + "\n\n"
        "Länken kan användas en gång och gäller till " + until +
        " (UTC). Var det inte du kan du bortse från brevet: ingenting läggs upp "
        "utan bekräftelsen.\n\n"
        "* * *\n\n"
        "Hello " + asked.display_name + ",\n\n"
        "somebody has asked to register " + asked.organisation +
        " in GnuCash SE at " + config.public_url + " with this address and the user "
        "name " + asked.username + ". If it was you, confirm the address here:\n\n" +
        url + "\n\n"
        "The link can be used once and holds until " + until +
        " (UTC). If it was not you, you can ignore this message: nothing is made "
        "without the confirmation.\n";
    return message;
}

mail::Message
registration_decided (const Config& config, const Registration& asked,
                      const std::string& url, int64_t expires_at)
{
    mail::Message message;
    message.to = {asked.email};
    if (url.empty ())
    {
        message.subject = "Din registrering / Your registration";
        message.text =
            "Hej " + asked.display_name + "!\n\n"
            "Registreringen av " + asked.organisation + " i GnuCash SE på " +
            config.public_url + " har inte godkänts. Ingenting har lagts upp.\n\n"
            "* * *\n\n"
            "Hello " + asked.display_name + ",\n\n"
            "the registration of " + asked.organisation + " in GnuCash SE at " +
            config.public_url + " has not been approved. Nothing has been made.\n";
        return message;
    }
    auto until {utc_minute (expires_at)};
    message.subject = "Din registrering är godkänd / Your registration is approved";
    message.text =
        "Hej " + asked.display_name + "!\n\n" +
        asked.organisation + " är upplagd i GnuCash SE på " + config.public_url +
        ", och du är dess administratör med användarnamnet " + asked.username +
        ". Välj ditt lösenord här:\n\n" + url + "\n\n"
        "Länken kan användas en gång och gäller till " + until + " (UTC).\n\n"
        "* * *\n\n"
        "Hello " + asked.display_name + ",\n\n" +
        asked.organisation + " has been made in GnuCash SE at " + config.public_url +
        ", and you are its administrator, with the user name " + asked.username +
        ". Choose your password here:\n\n" + url + "\n\n"
        "The link can be used once and holds until " + until + " (UTC).\n";
    return message;
}

mail::Message
test_message (const std::string& to, const std::string& language,
              const std::string& company_name)
{
    mail::Message message;
    message.to = {to};
    const std::string sv {
        "Det här är ett provmeddelande från GnuCash SE" +
        (company_name.empty () ? std::string {" för serverns e-postkonto"}
                               : " för " + company_name) +
        ". Har det kommit fram fungerar e-postkontot.\n"};
    const std::string en {
        "This is a test message from GnuCash SE" +
        (company_name.empty () ? std::string {" for the server's mail account"}
                               : " for " + company_name) +
        ". If it has arrived, the mail account works.\n"};
    if (language == "sv")
    {
        message.subject = "Provmeddelande från GnuCash SE";
        message.text = sv;
    }
    else if (language == "en")
    {
        message.subject = "Test message from GnuCash SE";
        message.text = en;
    }
    else
    {
        message.subject = "Provmeddelande från GnuCash SE / Test message from GnuCash SE";
        message.text = sv + "\n* * *\n\n" + en;
    }
    return message;
}

int
failure_status (const std::string& code)
{
    if (code == "mail.password-unreadable")
        return 409;
    if (code == "mail.too-large")
        return 413;
    if (code == "server.busy")
        return 503;
    for (const char* delivered : {"mail.private-host", "mail.unreachable", "mail.no-answer",
                                  "mail.tls-failed", "mail.login-failed", "mail.refused",
                                  "mail.failed"})
        if (code == delivered)
            return 502;
    return 400;
}

std::string
failure_detail (const mail::Outcome& outcome)
{
    std::string detail;
    const auto& code {outcome.code};
    if (code == "mail.private-host")
        detail = "The mail server is on a private network, which the settings of this "
                 "server do not allow.";
    else if (code == "mail.unreachable")
        detail = "The mail server could not be reached.";
    else if (code == "mail.no-answer")
        detail = "The mail server did not answer in time.";
    else if (code == "mail.tls-failed")
        detail = "No encrypted connection could be made to the mail server, or its "
                 "certificate is not trusted.";
    else if (code == "mail.login-failed")
        detail = "The mail server did not take the account and the password.";
    else if (code == "mail.refused")
        detail = "The mail server refused the message.";
    else if (code == "mail.password-unreadable")
        detail = "The password of the mail account cannot be read any more: set it again.";
    else if (code == "mail.too-large")
        detail = "The attachments are more than 20 MB together.";
    else if (code == "server.busy")
        detail = "Too many messages are being sent right now. Try again in a moment.";
    else
        detail = "The message could not be handed in.";
    if (!outcome.reply.empty ())
        detail += " The server said: " + outcome.reply;
    return detail;
}

} // namespace gcse::gateway
