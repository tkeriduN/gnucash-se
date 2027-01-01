// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file mail.cpp
 *  @brief A message put together, and handed to an SMTP server.
 */

#include "mail.hpp"

#include <curl/curl.h>
#include <sodium.h>

#include <netinet/in.h>
#include <sys/socket.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <memory>
#include <vector>

namespace gcse::gateway::mail
{

bool
start ()
{
    return curl_global_init (CURL_GLOBAL_DEFAULT) == CURLE_OK;
}

namespace
{

Failure
problem (std::string code, std::string detail, std::string field)
{
    return {std::move (code), std::move (detail), std::move (field)};
}

bool
letter_or_digit (char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

/* A character of the local part that needs no quoting (RFC 5322 atext). */
bool
atext (char c)
{
    static constexpr std::string_view others {"!#$%&'*+/=?^_`{|}~-"};
    return letter_or_digit (c) || others.find (c) != std::string_view::npos;
}

bool
control (unsigned char c)
{
    return c < 0x20 || c == 0x7f;
}

/* Text for a header: no control character at all, so nothing in it can
 * end the line. */
bool
one_line (std::string_view text)
{
    return std::none_of (text.begin (), text.end (),
                         [] (char c) { return control (static_cast<unsigned char> (c)); });
}

/* Text for the body: lines and tabs, and no other control character. */
bool
lines_of_text (std::string_view text)
{
    return std::none_of (text.begin (), text.end (), [] (char c)
                         {
                             auto byte {static_cast<unsigned char> (c)};
                             return control (byte) && c != '\n' && c != '\r' && c != '\t';
                         });
}

/* A domain of labels: letters, digits and '-', which neither begins nor
 * ends a label. */
bool
labels (std::string_view name, size_t fewest)
{
    if (name.empty () || name.size () > 253)
        return false;
    size_t count {0};
    size_t start {0};
    while (true)
    {
        auto end {name.find ('.', start)};
        auto label {name.substr (start, end == std::string_view::npos ? std::string_view::npos
                                                                      : end - start)};
        if (label.empty () || label.size () > 63 || label.front () == '-' ||
            label.back () == '-' ||
            !std::all_of (label.begin (), label.end (),
                          [] (char c) { return letter_or_digit (c) || c == '-'; }))
            return false;
        ++count;
        if (end == std::string_view::npos)
            break;
        start = end + 1;
    }
    return count >= fewest;
}

/* How many characters the UTF-8 text has. */
size_t
characters (std::string_view text)
{
    return static_cast<size_t> (std::count_if (text.begin (), text.end (), [] (char c)
                                                { return (static_cast<unsigned char> (c) & 0xc0) != 0x80; }));
}

std::string
base64 (std::string_view bytes)
{
    if (bytes.empty ())
        return {};
    std::string out (sodium_base64_encoded_len (bytes.size (), sodium_base64_VARIANT_ORIGINAL),
                     '\0');
    sodium_bin2base64 (out.data (), out.size (),
                       reinterpret_cast<const unsigned char*> (bytes.data ()), bytes.size (),
                       sodium_base64_VARIANT_ORIGINAL);
    out.resize (std::strlen (out.c_str ()));
    return out;
}

/* Base64 in lines of 76 characters, as MIME has it. */
std::string
base64_lines (std::string_view bytes)
{
    auto all {base64 (bytes)};
    std::string out;
    out.reserve (all.size () + all.size () / 76 * 2 + 2);
    for (size_t at = 0; at < all.size (); at += 76)
        out.append (all, at, 76).append ("\r\n");
    return out;
}

const char hex_digits[] {"0123456789ABCDEF"};

/* The text as quoted-printable: what is not plain ASCII as =XX, lines of
 * at most 76 characters, and every line ending with CRLF. */
std::string
quoted_printable (std::string_view text)
{
    std::string out;
    size_t start {0};
    while (start <= text.size ())
    {
        auto end {text.find ('\n', start)};
        auto line {text.substr (start, end == std::string_view::npos ? std::string_view::npos
                                                                     : end - start)};
        if (!line.empty () && line.back () == '\r')
            line.remove_suffix (1);
        size_t column {0};
        for (size_t i = 0; i < line.size (); ++i)
        {
            auto byte {static_cast<unsigned char> (line[i])};
            bool last {i + 1 == line.size ()};
            std::string piece;
            if ((byte >= 33 && byte <= 126 && byte != '=' && !(byte == '.' && column == 0)) ||
                ((byte == ' ' || byte == '\t') && !last))
                piece = static_cast<char> (byte);
            else
                piece = {'=', hex_digits[byte >> 4], hex_digits[byte & 15]};
            if (column + piece.size () > 75)
            {
                out += "=\r\n";
                column = 0;
            }
            out += piece;
            column += piece.size ();
        }
        out += "\r\n";
        if (end == std::string_view::npos)
            break;
        start = end + 1;
    }
    return out;
}

/* A phrase that a header can have as it is, in quotes. */
bool
plain_phrase (std::string_view text)
{
    return std::all_of (text.begin (), text.end (), [] (char c)
                        {
                            auto byte {static_cast<unsigned char> (c)};
                            return byte >= 0x20 && byte < 0x7f;
                        }) &&
           text.find ("=?") == std::string_view::npos;
}

/* Name <address>, the name quoted or encoded. */
std::string
mailbox (std::string_view name, std::string_view address)
{
    if (name.empty ())
        return "<" + std::string {address} + ">";
    std::string shown;
    if (plain_phrase (name))
    {
        shown = "\"";
        for (char c : name)
        {
            if (c == '"' || c == '\\')
                shown += '\\';
            shown += c;
        }
        shown += "\"";
    }
    else
        shown = encode_header (name);
    return shown + " <" + std::string {address} + ">";
}

std::string
date_of (int64_t now)
{
    static const char* const days[] {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char* const months[] {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                       "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    std::time_t time {static_cast<std::time_t> (now)};
    std::tm parts {};
    ::gmtime_r (&time, &parts);
    char text[40];
    std::snprintf (text, sizeof text, "%s, %02d %s %04d %02d:%02d:%02d +0000",
                   days[parts.tm_wday], parts.tm_mday, months[parts.tm_mon],
                   parts.tm_year + 1900, parts.tm_hour, parts.tm_min, parts.tm_sec);
    return text;
}

/* The name of a file in a parameter: as it is, in quotes, when it is
 * plain ASCII; otherwise in UTF-8 as RFC 2231 has it, which is what mail
 * programs read. A long name is cut in pieces on lines of their own (RFC
 * 2231, section 3), never inside a %XX. */
std::string
file_parameters (std::string_view parameter, std::string_view name)
{
    bool plain {std::all_of (name.begin (), name.end (), [] (char c)
                             {
                                 auto byte {static_cast<unsigned char> (c)};
                                 return byte >= 0x20 && byte < 0x7f && c != '"' && c != '\\';
                             })};
    std::string value;
    for (char c : name)
    {
        auto byte {static_cast<unsigned char> (c)};
        if (plain || letter_or_digit (c) || c == '.' || c == '-' || c == '_')
            value += c;
        else
            value += {'%', hex_digits[byte >> 4], hex_digits[byte & 15]};
    }
    std::vector<std::string> pieces;
    for (size_t at = 0; at < value.size ();)
    {
        auto taken {std::min<size_t> (50, value.size () - at)};
        if (!plain && at + taken < value.size ())
            for (size_t back = 1; back <= 2 && taken > back; ++back)
                if (value[at + taken - back] == '%')
                    taken -= back;
        pieces.push_back (value.substr (at, taken));
        at += taken;
    }
    auto quoted {[plain] (const std::string& piece)
                 { return plain ? "\"" + piece + "\"" : piece; }};
    if (pieces.size () == 1)
        return std::string {parameter} + (plain ? "=" : "*=UTF-8''") + quoted (pieces[0]);
    std::string out;
    for (size_t i = 0; i < pieces.size (); ++i)
        out += (i ? ";\r\n " : "") + std::string {parameter} + "*" + std::to_string (i) +
               (plain ? "=" : i ? "*=" : "*=UTF-8''") + quoted (pieces[i]);
    return out;
}

/* What the server said, as a line that can be shown and logged: no
 * control characters, ASCII, at most 300 characters. */
std::string
one_reply (std::string_view said)
{
    std::string line;
    for (char c : said)
    {
        auto byte {static_cast<unsigned char> (c)};
        if (byte == '\r' || byte == '\n')
            continue;
        line += control (byte) ? ' ' : byte >= 0x80 ? '?' : c;
    }
    auto first {line.find_first_not_of (' ')};
    if (first == std::string::npos)
        return {};
    line.erase (0, first);
    while (!line.empty () && line.back () == ' ')
        line.pop_back ();
    if (line.size () > 300)
        line.resize (300);
    return line;
}

/* What a transfer knows while libcurl runs it. */
struct Transfer
{
    const std::string* text = nullptr;
    size_t at = 0;
    bool allow_private = false;
    bool refused_private = false;
    std::string taken;   ///< The last reply that took something (250).
    std::string refusal; ///< The last reply that refused something (4xx, 5xx).
};

size_t
read_text (char* buffer, size_t size, size_t count, void* data)
{
    auto* transfer {static_cast<Transfer*> (data)};
    auto left {transfer->text->size () - transfer->at};
    auto taken {std::min (left, size * count)};
    std::memcpy (buffer, transfer->text->data () + transfer->at, taken);
    transfer->at += taken;
    return taken;
}

/* The address that libcurl connects to is the one checked: a name that
 * gives another address the second time it is asked changes nothing.
 * The socket is closed in the book hosts that the gateway starts. */
curl_socket_t
open_socket (void* data, curlsocktype, curl_sockaddr* address)
{
    auto* transfer {static_cast<Transfer*> (data)};
    if (!transfer->allow_private && private_address (&address->addr))
    {
        transfer->refused_private = true;
        return CURL_SOCKET_BAD;
    }
    return ::socket (address->family, address->socktype | SOCK_CLOEXEC, address->protocol);
}

/* Keeps what the server said last when it took something, and when it
 * refused something: the reply to QUIT, which comes after either, is
 * neither. What libcurl says to the server, which has the login in it,
 * is not looked at. */
int
listen_to (CURL*, curl_infotype type, char* data, size_t size, void* user)
{
    if (type == CURLINFO_HEADER_IN)
    {
        auto* transfer {static_cast<Transfer*> (user)};
        auto line {one_reply ({data, size})};
        if (line.starts_with ("250"))
            transfer->taken = std::move (line);
        else if (line.starts_with ('4') || line.starts_with ('5'))
            transfer->refusal = std::move (line);
    }
    return 0;
}

} // namespace

bool
valid_address (std::string_view address)
{
    if (address.size () > 254)
        return false;
    auto at {address.rfind ('@')};
    if (at == std::string_view::npos || at == 0 || at > 64)
        return false;
    auto local {address.substr (0, at)};
    if (local.front () == '.' || local.back () == '.' ||
        local.find ("..") != std::string_view::npos ||
        !std::all_of (local.begin (), local.end (), [] (char c) { return atext (c) || c == '.'; }))
        return false;
    return labels (address.substr (at + 1), 2);
}

bool
valid_host (std::string_view host)
{
    return labels (host, 1);
}

bool
valid_utf8 (std::string_view text)
{
    size_t i {0};
    while (i < text.size ())
    {
        auto byte {static_cast<unsigned char> (text[i])};
        size_t more;
        uint32_t code;
        if (byte < 0x80)
        {
            ++i;
            continue;
        }
        else if ((byte & 0xe0) == 0xc0)
            more = 1, code = byte & 0x1f;
        else if ((byte & 0xf0) == 0xe0)
            more = 2, code = byte & 0x0f;
        else if ((byte & 0xf8) == 0xf0)
            more = 3, code = byte & 0x07;
        else
            return false;
        if (i + more >= text.size ())
            return false;
        for (size_t k = 1; k <= more; ++k)
        {
            auto next {static_cast<unsigned char> (text[i + k])};
            if ((next & 0xc0) != 0x80)
                return false;
            code = (code << 6) | (next & 0x3f);
        }
        static constexpr uint32_t least[] {0, 0x80, 0x800, 0x10000};
        if (code < least[more] || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff))
            return false;
        i += more + 1;
    }
    return true;
}

std::optional<Failure>
check_account (const Account& account)
{
    if (!valid_host (account.host))
        return problem ("mail.host-invalid",
                        "The server is a name of a host or an IPv4 address.", "host");
    if (account.port < 1 || account.port > 65535)
        return problem ("mail.port-invalid", "The port is a number from 1 to 65535.", "port");
    if (account.security != "tls" && account.security != "starttls")
        return problem ("mail.security-invalid",
                        "The connection is encrypted with TLS from the start (tls) or with "
                        "STARTTLS (starttls).",
                        "security");
    if (account.username.size () > 256 || !one_line (account.username) ||
        !valid_utf8 (account.username))
        return problem ("mail.username-invalid", "The account is at most 256 characters on one line.",
                        "username");
    if (account.password.size () > 1024 ||
        account.password.find_first_of (std::string_view {"\0\r\n", 3}) != std::string::npos)
        return problem ("mail.password-invalid",
                        "The password is at most 1024 characters on one line.", "password");
    if (characters (account.from_name) > longest_name || !one_line (account.from_name) ||
        !valid_utf8 (account.from_name))
        return problem ("mail.name-invalid", "The name is at most 200 characters on one line.",
                        "from_name");
    if (!valid_address (account.from_address))
        return problem ("mail.address-invalid", "The address is not one that mail can be sent from.",
                        "from_address");
    if (!account.reply_to.empty () && !valid_address (account.reply_to))
        return problem ("mail.address-invalid", "The address for replies is not an address.",
                        "reply_to");
    if (characters (account.signature) > longest_signature || !lines_of_text (account.signature) ||
        !valid_utf8 (account.signature))
        return problem ("mail.signature-invalid", "The signature is at most 2 000 characters of text.",
                        "signature");
    return std::nullopt;
}

std::optional<Failure>
check_message (const Message& message)
{
    if (message.to.empty ())
        return problem ("mail.recipients-missing", "Whom is the message to?", "to");
    if (message.to.size () > most_recipients)
        return problem ("mail.too-many-recipients", "A message is for at most 20 recipients.", "to");
    for (const auto& address : message.to)
        if (!valid_address (address))
            return problem ("mail.address-invalid",
                            "Not an address that mail can be sent to: an address is "
                            "local@domain, without a name.",
                            "to");
    if (message.subject.empty () || characters (message.subject) > longest_subject ||
        !one_line (message.subject) || !valid_utf8 (message.subject))
        return problem ("mail.subject-invalid", "The subject is 1 to 200 characters on one line.",
                        "subject");
    if (characters (message.text) > longest_text || !lines_of_text (message.text) ||
        !valid_utf8 (message.text))
        return problem ("mail.text-invalid", "The text is at most 100 000 characters of text.",
                        "text");
    size_t total {0};
    for (const auto& attachment : message.attachments)
    {
        if (attachment.name.empty () || characters (attachment.name) > longest_name ||
            !one_line (attachment.name) || !valid_utf8 (attachment.name))
            return problem ("mail.attachment-invalid",
                            "The name of an attachment is 1 to 200 characters on one line.",
                            "attachments");
        auto slash {attachment.content_type.find ('/')};
        if (slash == std::string::npos || slash == 0 ||
            slash + 1 == attachment.content_type.size () ||
            !std::all_of (attachment.content_type.begin (), attachment.content_type.end (),
                          [] (char c)
                          { return letter_or_digit (c) || c == '/' || c == '.' || c == '-' || c == '+'; }))
            return problem ("mail.attachment-invalid", "The type of an attachment is not one.",
                            "attachments");
        total += attachment.content.size ();
    }
    if (total > most_attachment_bytes)
        return problem ("mail.too-large", "The attachments of a message are at most 20 MB.",
                        "attachments");
    return std::nullopt;
}

std::string
encode_header (std::string_view text)
{
    if (plain_phrase (text))
        return std::string {text};
    /* At most 45 bytes in a word, so that it is at most 75 characters, and
     * never a character cut in two. */
    std::string out;
    size_t at {0};
    while (at < text.size ())
    {
        auto taken {std::min<size_t> (45, text.size () - at)};
        while (at + taken < text.size () && taken > 1 &&
               (static_cast<unsigned char> (text[at + taken]) & 0xc0) == 0x80)
            --taken;
        if (!out.empty ())
            out += "\r\n ";
        out += "=?UTF-8?B?" + base64 (text.substr (at, taken)) + "?=";
        at += taken;
    }
    return out;
}

std::string
message_id (const Account& account, const std::string& id)
{
    auto at {account.from_address.rfind ('@')};
    return id + "@" + account.from_address.substr (at + 1);
}

std::string
compose (const Account& account, const Message& message, int64_t now, const std::string& id)
{
    std::string text {message.text};
    std::erase (text, '\r');
    if (!account.signature.empty ())
    {
        std::string signature {account.signature};
        std::erase (signature, '\r');
        text += "\n\n-- \n" + signature;
    }

    std::string out;
    out += "Date: " + date_of (now) + "\r\n";
    out += "From: " + mailbox (account.from_name, account.from_address) + "\r\n";
    if (!account.reply_to.empty ())
        out += "Reply-To: <" + account.reply_to + ">\r\n";
    out += "To: ";
    for (size_t i = 0; i < message.to.size (); ++i)
        out += (i ? ",\r\n " : "") + std::string {"<"} + message.to[i] + ">";
    out += "\r\n";
    out += "Subject: " + encode_header (message.subject) + "\r\n";
    out += "Message-ID: <" + message_id (account, id) + ">\r\n";
    out += "MIME-Version: 1.0\r\n";
    auto text_headers {"Content-Type: text/plain; charset=UTF-8\r\n"
                       "Content-Transfer-Encoding: quoted-printable\r\n"};
    if (message.attachments.empty ())
    {
        out += text_headers;
        out += "\r\n" + quoted_printable (text);
        return out;
    }
    /* Neither quoted-printable nor base64 can have "=_" in it. */
    auto boundary {"=_gcse_" + id};
    out += "Content-Type: multipart/mixed;\r\n boundary=\"" + boundary + "\"\r\n";
    out += "\r\nThis is a message in MIME format.\r\n";
    out += "--" + boundary + "\r\n" + text_headers + "\r\n" + quoted_printable (text);
    for (const auto& attachment : message.attachments)
    {
        out += "--" + boundary + "\r\n";
        out += "Content-Type: " + attachment.content_type + ";\r\n " +
               file_parameters ("name", attachment.name) + "\r\n";
        out += "Content-Disposition: attachment;\r\n " +
               file_parameters ("filename", attachment.name) + "\r\n";
        out += "Content-Transfer-Encoding: base64\r\n\r\n";
        out += base64_lines (attachment.content);
    }
    out += "--" + boundary + "--\r\n";
    return out;
}

bool
private_address (const sockaddr* address)
{
    auto v4 {[] (uint32_t ip)
             {
                 auto in {[ip] (uint32_t network, int bits)
                          { return (ip >> (32 - bits)) == (network >> (32 - bits)); }};
                 return in (0x00000000, 8) ||  /* 0/8: this network */
                        in (0x0a000000, 8) ||  /* 10/8 */
                        in (0x64400000, 10) || /* 100.64/10: shared, behind a carrier's NAT */
                        in (0x7f000000, 8) ||  /* 127/8: loopback */
                        in (0xa9fe0000, 16) || /* 169.254/16: link-local */
                        in (0xac100000, 12) || /* 172.16/12 */
                        in (0xc0000000, 24) || /* 192.0.0/24: protocol assignments */
                        in (0xc0a80000, 16) || /* 192.168/16 */
                        in (0xc6120000, 15) || /* 198.18/15: benchmarking */
                        in (0xe0000000, 3);    /* 224/3: multicast and reserved */
             }};
    if (address->sa_family == AF_INET)
    {
        const auto* in {reinterpret_cast<const sockaddr_in*> (address)};
        return v4 (ntohl (in->sin_addr.s_addr));
    }
    if (address->sa_family == AF_INET6)
    {
        const auto* bytes {reinterpret_cast<const sockaddr_in6*> (address)->sin6_addr.s6_addr};
        static constexpr unsigned char zero[16] {};
        static constexpr unsigned char mapped[12] {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
        static constexpr unsigned char nat64[12] {0, 0x64, 0xff, 0x9b, 0, 0, 0, 0, 0, 0, 0, 0};
        if (std::memcmp (bytes, zero, 15) == 0 && (bytes[15] == 0 || bytes[15] == 1))
            return true; /* :: and ::1 */
        if (std::memcmp (bytes, mapped, 12) == 0 || std::memcmp (bytes, nat64, 12) == 0)
            return v4 ((uint32_t {bytes[12]} << 24) | (uint32_t {bytes[13]} << 16) |
                       (uint32_t {bytes[14]} << 8) | bytes[15]);
        /* 2002::/16 carries an IPv4 address that the packet is sent on to. */
        if (bytes[0] == 0x20 && bytes[1] == 0x02)
            return v4 ((uint32_t {bytes[2]} << 24) | (uint32_t {bytes[3]} << 16) |
                       (uint32_t {bytes[4]} << 8) | bytes[5]);
        /* 64:ff9b:1::/48 is translated to IPv4 inside a network of one's own. */
        static constexpr unsigned char local_nat64[6] {0, 0x64, 0xff, 0x9b, 0, 1};
        if (std::memcmp (bytes, local_nat64, 6) == 0)
            return true;
        return (bytes[0] & 0xfe) == 0xfc ||                    /* fc00::/7: unique local */
               (bytes[0] == 0xfe && (bytes[1] & 0x80) == 0x80) || /* fe80::/9: link and site local */
               bytes[0] == 0xff;                                  /* ff00::/8: multicast */
    }
    return true;
}

Outcome
send (const Account& account, const std::vector<std::string>& recipients,
      const std::string& text, const Options& options)
{
    /* What libcurl is given to read and write is made before it, so that
     * it is there until libcurl is cleaned up (which may say QUIT). */
    Transfer transfer;
    transfer.text = &text;
    transfer.allow_private = options.allow_private_hosts;
    auto url {(account.security == "tls" ? "smtps://" : "smtp://") + account.host + ":" +
              std::to_string (account.port)};
    std::string from {"<" + account.from_address + ">"};
    curl_slist* to {nullptr};
    for (const auto& recipient : recipients)
        to = curl_slist_append (to, ("<" + recipient + ">").c_str ());
    std::unique_ptr<curl_slist, decltype (&curl_slist_free_all)> to_list {to, curl_slist_free_all};
    char error[CURL_ERROR_SIZE] {};
    auto timeout {static_cast<long> (std::max (1, options.timeout))};

    std::unique_ptr<CURL, decltype (&curl_easy_cleanup)> curl {curl_easy_init (),
                                                               curl_easy_cleanup};
    if (!curl)
        return {false, "mail.failed", "libcurl could not be started"};
    CURL* handle {curl.get ()};

    curl_easy_setopt (handle, CURLOPT_URL, url.c_str ());
    /* SMTP and nothing else, past no proxy, and TLS that holds. */
    curl_easy_setopt (handle, CURLOPT_PROTOCOLS_STR, "smtp,smtps");
    curl_easy_setopt (handle, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt (handle, CURLOPT_PROXY, "");
    curl_easy_setopt (handle, CURLOPT_NOPROXY, "*");
    curl_easy_setopt (handle, CURLOPT_USE_SSL, static_cast<long> (CURLUSESSL_ALL));
    curl_easy_setopt (handle, CURLOPT_SSLVERSION, static_cast<long> (CURL_SSLVERSION_TLSv1_2));
    curl_easy_setopt (handle, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt (handle, CURLOPT_SSL_VERIFYHOST, 2L);
    if (!options.ca_file.empty ())
        curl_easy_setopt (handle, CURLOPT_CAINFO, options.ca_file.c_str ());
    if (!account.username.empty ())
    {
        curl_easy_setopt (handle, CURLOPT_USERNAME, account.username.c_str ());
        curl_easy_setopt (handle, CURLOPT_PASSWORD, account.password.c_str ());
    }
    curl_easy_setopt (handle, CURLOPT_MAIL_FROM, from.c_str ());
    curl_easy_setopt (handle, CURLOPT_MAIL_RCPT, to);
    curl_easy_setopt (handle, CURLOPT_UPLOAD, 1L);
    curl_easy_setopt (handle, CURLOPT_READFUNCTION, read_text);
    curl_easy_setopt (handle, CURLOPT_READDATA, &transfer);
    curl_easy_setopt (handle, CURLOPT_INFILESIZE_LARGE, static_cast<curl_off_t> (text.size ()));
    curl_easy_setopt (handle, CURLOPT_OPENSOCKETFUNCTION, open_socket);
    curl_easy_setopt (handle, CURLOPT_OPENSOCKETDATA, &transfer);
    curl_easy_setopt (handle, CURLOPT_VERBOSE, 1L);
    curl_easy_setopt (handle, CURLOPT_DEBUGFUNCTION, listen_to);
    curl_easy_setopt (handle, CURLOPT_DEBUGDATA, &transfer);
    curl_easy_setopt (handle, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt (handle, CURLOPT_CONNECTTIMEOUT, std::min (15L, timeout));
    curl_easy_setopt (handle, CURLOPT_TIMEOUT, timeout);
    curl_easy_setopt (handle, CURLOPT_ERRORBUFFER, error);

    auto result {curl_easy_perform (handle)};
    long code {0};
    curl_easy_getinfo (handle, CURLINFO_RESPONSE_CODE, &code);

    if (result == CURLE_OK)
        return {true, "", transfer.taken};
    std::string why {one_reply (error[0] ? error : curl_easy_strerror (result))};
    if (transfer.refused_private)
        return {false, "mail.private-host",
                "The server is on a private network, which the gateway's settings do not allow."};
    switch (result)
    {
    case CURLE_LOGIN_DENIED:
        return {false, "mail.login-failed", transfer.refusal.empty () ? why : transfer.refusal};
    case CURLE_OPERATION_TIMEDOUT:
        return {false, "mail.no-answer", why};
    case CURLE_PEER_FAILED_VERIFICATION:
    case CURLE_SSL_CONNECT_ERROR:
    case CURLE_USE_SSL_FAILED:
    case CURLE_SSL_CERTPROBLEM:
    case CURLE_SSL_CIPHER:
    case CURLE_SSL_CACERT_BADFILE:
    case CURLE_SSL_ISSUER_ERROR:
        return {false, "mail.tls-failed", why};
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_CONNECT:
        return {false, "mail.unreachable", why};
    default:
        break;
    }
    if (code >= 400)
        return {false, "mail.refused", transfer.refusal.empty () ? why : transfer.refusal};
    return {false, "mail.failed", why};
}

} // namespace gcse::gateway::mail
