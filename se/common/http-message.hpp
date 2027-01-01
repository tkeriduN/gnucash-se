// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file http-message.hpp
 *  @brief A request and an answer as the programs of GnuCash SE pass
 *  them around, and what every answer has in common: the problem
 *  answer (RFC 9457), the headers that all answers carry, and the
 *  reading of an address.
 *
 *  Nothing here knows about a company or the engine: the book host and
 *  the gateway both stand on it. Design: docs/design/08-book-host-and-api.md
 *  and docs/design/11-gateway.md.
 */

#ifndef GCSE_HTTP_MESSAGE_HPP
#define GCSE_HTTP_MESSAGE_HPP

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace gcse
{
class Company;
}

namespace gcse::http
{

/** A request as the transport hands it over. */
struct Request
{
    std::string method;                        ///< "GET", "POST", ...
    std::string path;                          ///< Without the query.
    std::string target;                        ///< As it came: the path and the query.
    std::map<std::string, std::string> query;  ///< Decoded.
    std::map<std::string, std::string> headers; ///< Names in lower case.
    std::string body;
    bool local_socket = false; ///< It came over the Unix socket.
    /** The address at the other end of the connection, as it is written:
     *  "127.0.0.1". Empty over the Unix socket. It is the last program
     *  that passed the request on, not where it first came from. */
    std::string peer;
    /** The user of this machine whose program holds the other end of the
     *  connection, when the listener was asked to find out
     *  (TransportLimits::peer_user) and the kernel says; -1 otherwise: not
     *  asked, another machine, or not known. Who is not known is nobody. */
    long peer_user = -1;

    /** The header, or nullptr. @a name is in lower case. */
    const std::string* header (const std::string& name) const;
};

struct Response
{
    int status = 200;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    /** The resources that the request changed, relative to the company:
     *  "vouchers/ID", "lock". For the stream of events; not sent. */
    std::vector<std::string> changed;
    /** Whose command it was, and which of their windows it came from, if
     *  that was said: told with what changed. Not sent. */
    std::string changed_by;
    std::string changed_client;
    /** The request asks for the stream of events; whoever handles the
     *  request takes the connection over from here. */
    bool event_stream = false;
    /** The answer to HEAD: the length that the body would have had. */
    std::optional<size_t> content_length;
    /** What remains to be done before the answer is whole, if anything:
     *  reading or writing a file, which is not for the thread that made
     *  the rest. Whoever handles the request calls it once, on a thread
     *  for such things. */
    std::function<void (Response&)> later;
    /** What @a later does takes seconds and much memory (a PDF is made):
     *  it is for a thread of its own kind, with few at a time. */
    bool heavy = false;
    /** The answer is one as it is: if there is no room for something heavy
     *  now, @a later and @a then are left out, and it can be done when it is
     *  asked for. */
    bool whole = false;
    /** What is to be entered in the books of what @a later made, on the
     *  engine thread, before the answer is given. @a later takes this away
     *  if nothing came of it. */
    std::function<void (Response&, gcse::Company&)> then;
};

/** Whether the request is to bring a file, whose body may be larger than
 *  others: POST to documents, sie/check or sie/imports of a company. */
bool is_upload (const Request& request);

/** A problem answer (RFC 9457). */
Response problem (int status, const std::string& code, const std::string& detail,
                  const std::string& field = "",
                  const std::string& request_id = "");

/** The value of the cookie @a name in the request, if it is there. */
std::optional<std::string> cookie_value (const Request& request,
                                         const std::string& name);

/** What every answer carries, and the answer to HEAD made of the answer
 *  to GET. */
void finish_response (Response& response, const std::string& request_id);
void drop_body (Response& response);

/** Whether the text is UTF-8 as it is to be: no code point written longer
 *  than it has to be, none of the surrogates, none above U+10FFFF. */
bool valid_utf8 (const std::string& text);

/** Percent-decoding and the splitting of a query. Nothing, for what
 *  cannot be read, holds a NUL or is not UTF-8: the databases and those
 *  who read JSON take nothing else. */
std::optional<std::string> url_decode (const std::string& text);
std::optional<std::map<std::string, std::string>>
parse_query (const std::string& query);

/** An Idempotency-Key that is taken: 8 to 128 of [A-Za-z0-9._~-]. */
bool valid_key (const std::string& key);
/** A request id that is taken from a trusted caller: 1 to 64 of
 *  [A-Za-z0-9._-]. */
bool valid_request_id (const std::string& id);

/** Seconds since 1970 as "2026-12-01T12:00:00Z". */
std::string rfc3339 (int64_t seconds);

} // namespace gcse::http

#endif /* GCSE_HTTP_MESSAGE_HPP */
