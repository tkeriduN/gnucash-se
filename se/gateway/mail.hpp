// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file mail.hpp
 *  @brief E-mail: a message put together as plain text in UTF-8 with its
 *  attachments, and handed to an SMTP server with libcurl. Nothing else
 *  of the gateway is known here, so that it can be tested by itself.
 *  Design: docs/design/15-pdf-and-mail.md, sections 7 and 8.
 *
 *  What is checked here, before anything is sent: that an address is
 *  local@domain and nothing else, that nothing that goes in a header can
 *  break a line, that the server is reached with TLS and a certificate
 *  that holds, and (unless allowed) that the address connected to is not
 *  one of a private network.
 */

#ifndef GCSE_GATEWAY_MAIL_HPP
#define GCSE_GATEWAY_MAIL_HPP

#include "store.hpp"

#include <sys/socket.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gcse::gateway::mail
{

/** Start libcurl. Once, before any thread sends; false if it cannot be
 *  started. */
bool start ();

/** Where messages are handed in, and who they are from. */
struct Account
{
    std::string host;
    int port = 587;
    std::string security = "starttls"; ///< "starttls", or "tls" from the start.
    std::string username;              ///< Empty: the server asks for no login.
    std::string password;
    std::string from_name;
    std::string from_address;
    std::string reply_to;              ///< Empty: replies go to from_address.
    std::string signature;             ///< Ends every message; may be empty.
};

struct Attachment
{
    std::string name;                  ///< The name of the file, as the reader sees it.
    std::string content_type = "application/pdf";
    std::string content;
};

struct Message
{
    std::vector<std::string> to;
    std::string subject;
    std::string text;
    std::vector<Attachment> attachments;
};

/** What one message may have; texts in characters. */
constexpr size_t most_recipients = 20;
constexpr size_t most_attachment_bytes = 20 * 1024 * 1024;
constexpr size_t longest_subject = 200;
constexpr size_t longest_text = 100'000;
constexpr size_t longest_signature = 2'000;
constexpr size_t longest_name = 200;

/** Whether @a address is local@domain: ASCII, a local part of the
 *  characters RFC 5322 allows without quoting, and a domain of at least
 *  two labels. Nothing that could end a header or begin another. */
bool valid_address (std::string_view address);

/** Whether @a host is a name of a host or an IPv4 address: letters,
 *  digits, '-' and '.'. Nothing that could make an address of a URL
 *  something else. */
bool valid_host (std::string_view host);

/** Whether @a text is UTF-8. */
bool valid_utf8 (std::string_view text);

/** Why an account cannot be used as it is; nothing if it can. The field
 *  is the name of the account's field in the API. */
std::optional<Failure> check_account (const Account& account);

/** Why a message cannot be sent as it is; nothing if it can. */
std::optional<Failure> check_message (const Message& message);

/** A header's text as it is written: as it is when it is plain ASCII,
 *  otherwise as encoded words (RFC 2047, UTF-8 and base64), each at most
 *  75 characters, folded onto lines of their own. */
std::string encode_header (std::string_view text);

/** The message as it is handed in: headers, the text with the account's
 *  signature, and the attachments; lines end with CRLF. @a now is the
 *  time of the Date header (seconds since 1970); @a id is the left part
 *  of the Message-ID, whose right part is the domain of the sender. */
std::string compose (const Account& account, const Message& message, int64_t now,
                     const std::string& id);

/** The Message-ID of what compose() makes with @a id, without <>. */
std::string message_id (const Account& account, const std::string& id);

/** How messages are sent, from the gateway's settings ([mail]). */
struct Options
{
    /** Whether a server on a private network may be connected to. */
    bool allow_private_hosts = false;
    /** Certificates to trust beside those of the system; empty for none. */
    std::string ca_file;
    /** The longest a message may take to hand in, in seconds. */
    int timeout = 60;
};

/** How a message went. */
struct Outcome
{
    bool sent = false;
    /** Why it was not sent: "mail.private-host", "mail.unreachable",
     *  "mail.no-answer", "mail.tls-failed", "mail.login-failed",
     *  "mail.refused" or "mail.failed". Empty when it was. */
    std::string code;
    /** What the server said last, on one line; or what went wrong before
     *  it said anything. Never the password. */
    std::string reply;
};

/** Hand @a text, made by compose(), to the account's server for
 *  @a recipients. Blocks until the server has taken it or not, at most
 *  Options::timeout: never on a thread that others wait for. */
Outcome send (const Account& account, const std::vector<std::string>& recipients,
              const std::string& text, const Options& options);

/** Whether @a address is one of a private network: loopback, 10/8,
 *  172.16/12, 192.168/16, 100.64/10, link-local, unspecified, and the
 *  same in IPv6 (::1, fc00::/7, fe80::/10, IPv4 mapped). */
bool private_address (const sockaddr* address);

} // namespace gcse::gateway::mail

#endif /* GCSE_GATEWAY_MAIL_HPP */
