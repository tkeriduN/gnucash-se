// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file mailing.hpp
 *  @brief What the API of mail is made of, between the front and mail.hpp:
 *  the forms of a mail account and of what was sent, what a request to
 *  send asks for, where its attachments are fetched from, and the handing
 *  in itself, on a thread that nobody waits for.
 *
 *  Nothing here touches the network thread or the database: the front
 *  asks, and does what it is told. Design: docs/design/15-pdf-and-mail.md,
 *  sections 7 to 10.
 */

#ifndef GCSE_GATEWAY_MAILING_HPP
#define GCSE_GATEWAY_MAILING_HPP

#include "config.hpp"
#include "mail.hpp"
#include "store.hpp"

#include <boost/json.hpp>

#include <optional>
#include <string>
#include <vector>

namespace gcse::gateway
{

/** A mail account as the API gives it: whether there is a password, and
 *  never the password. */
boost::json::object mail_account_json (const MailAccountRecord& account);

/** A message in the log of what was sent. */
boost::json::object sent_mail_json (const SentMail& mail);

/** What setting an account asks for. The owner, the sealed password and
 *  when it was set are not in @a account. */
struct AccountChange
{
    MailAccountRecord account;
    /** Nothing: the password that is set stays. Empty: there is none. */
    std::optional<std::string> password;
};

/** The body of PUT …/mail-account, checked as mail::check_account()
 *  checks an account. */
Result<AccountChange> read_account_change (const std::string& body);

/** What a request to send asks for. */
struct NewMail
{
    std::vector<std::string> to;
    std::string subject;
    std::string text;
    /** Addresses of PDFs in the same company, below its own address:
     *  "/reports/balance?from=2026-01-01&to=2026-12-31&format=pdf" or
     *  "/invoices/0123456789abcdef0123456789abcdef/pdf". */
    std::vector<std::string> attachments;
};

/** The most attachments that one message has. */
constexpr size_t most_attachments = 10;

/** The body of POST …/mail, with what can be checked before anything is
 *  fetched: the recipients, the subject and the text as
 *  mail::check_message() has them, and that each attachment is an
 *  address of a PDF. */
Result<NewMail> read_new_mail (const std::string& body);

/** The body of POST …/mail-account/test: the address it is sent to. */
Result<std::string> read_test_mail (const std::string& body);

/** The target at the book host of @a company of an attachment's address:
 *  a GET of something below the company that is answered as a PDF.
 *  Nothing if the address is not that. */
std::optional<std::string> attachment_target (const std::string& company,
                                              const std::string& address);

/** What is noted as sent when it has been mailed. */
struct Letter
{
    bool reminder = false; ///< And not an invoice.
    std::string id;
};

/** The invoice or the reminder that the address of an attachment is the PDF
 *  of; nothing if it is of something else. */
std::optional<Letter> letter_of (const std::string& address);

/** The name of the file that a Content-Disposition gives, as UTF-8;
 *  empty if it gives none. */
std::string disposition_name (const std::string& value);

/** How handing in a message went. */
struct Delivery
{
    mail::Outcome outcome;
    std::string message_id;
    std::vector<SentMail::Attached> attached;
};

/** Hand @a message in with @a account, which is the record as it is
 *  stored: its password is unsealed here, used, and forgotten. Blocks for
 *  as long as the server takes; for a thread of its own. */
Delivery deliver (const Config& config, const MailAccountRecord& account,
                  const mail::Message& message);

/** The message that invites @a user to choose a password with @a url, in
 *  Swedish and in English, since the user has no language here. */
mail::Message invitation (const Config& config, const User& user, const std::string& url,
                          int64_t expires_at);

/** Hand @a message in with the server's own account ([server-mail]). */
Delivery deliver_from_server (const Config& config, const mail::Message& message);

/** The message that asks one who registered to confirm their address with
 *  @a url, and the one that says what the server's owner decided: with a
 *  @a url to choose a password with for a yes, and without for a no. */
mail::Message registration_confirmation (const Config& config, const Registration& asked,
                                         const std::string& url);
mail::Message registration_decided (const Config& config, const Registration& asked,
                                    const std::string& url, int64_t expires_at);

/** A message that says nothing but that the account works, in @a language
 *  ("sv" or "en"; both for anything else). */
mail::Message test_message (const std::string& to, const std::string& language,
                            const std::string& company_name);

/** What a message that was not sent is refused with: the status and the
 *  text, which has what the server said. */
int failure_status (const std::string& code);
std::string failure_detail (const mail::Outcome& outcome);

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_MAILING_HPP */
