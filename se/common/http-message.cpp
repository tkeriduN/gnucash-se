// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "http-message.hpp"

#include <boost/json.hpp>

#include <algorithm>
#include <ctime>
#include <sstream>

namespace json = boost::json;

namespace gcse::http
{

const std::string*
Request::header (const std::string& name) const
{
    auto found {headers.find (name)};
    return found == headers.end () ? nullptr : &found->second;
}

std::optional<std::string>
cookie_value (const Request& request, const std::string& name)
{
    auto header {request.header ("cookie")};
    if (!header)
        return std::nullopt;
    size_t at {0};
    while (at < header->size ())
    {
        auto end {header->find (';', at)};
        if (end == std::string::npos)
            end = header->size ();
        auto start {header->find_first_not_of (' ', at)};
        auto equals {header->find ('=', at)};
        if (start != std::string::npos && equals != std::string::npos &&
            start < equals && equals < end &&
            header->compare (start, equals - start, name) == 0)
            return header->substr (equals + 1, end - equals - 1);
        at = end + 1;
    }
    return std::nullopt;
}

namespace
{

const char*
reason (int status)
{
    switch (status)
    {
    case 200: return "OK";
    case 201: return "Created";
    case 204: return "No Content";
    case 304: return "Not Modified";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 412: return "Precondition Failed";
    case 413: return "Content Too Large";
    case 415: return "Unsupported Media Type";
    case 417: return "Expectation Failed";
    case 422: return "Unprocessable Content";
    case 428: return "Precondition Required";
    case 429: return "Too Many Requests";
    case 431: return "Request Header Fields Too Large";
    case 501: return "Not Implemented";
    case 502: return "Bad Gateway";
    case 503: return "Service Unavailable";
    default: return "Error";
    }
}

} // namespace

bool
is_upload (const Request& request)
{
    const std::string before {"/api/v1/companies/"};
    const auto& path {request.path};
    if (path.compare (0, before.size (), before) != 0)
        return false;
    auto company_ends {path.find ('/', before.size ())};
    if (company_ends == std::string::npos || company_ends == before.size ())
        return false;
    auto what {path.substr (company_ends)};
    if (request.method == "PUT")
        return what == "/invoice-settings/logo";
    if (request.method != "POST")
        return false;
    if (what == "/documents" || what == "/sie/check" || what == "/sie/imports")
        return true;
    /* A statement of one account at a bank, to look at or to read in. */
    const std::string bank {"/bank-accounts/"};
    if (what.compare (0, bank.size (), bank) != 0)
        return false;
    auto account_ends {what.find ('/', bank.size ())};
    if (account_ends == std::string::npos || account_ends == bank.size ())
        return false;
    auto of_account {what.substr (account_ends)};
    return of_account == "/statement-check" || of_account == "/statements";
}

Response
problem (int status, const std::string& code, const std::string& detail,
         const std::string& field, const std::string& request_id)
{
    json::object body {{"type", "about:blank"},
                       {"title", reason (status)},
                       {"status", status},
                       {"code", code}};
    if (!detail.empty ())
        body["detail"] = detail;
    if (!field.empty ())
        body["field"] = field;
    if (!request_id.empty ())
        body["request_id"] = request_id;
    Response response;
    response.status = status;
    response.headers.emplace_back ("Content-Type", "application/problem+json");
    if (status == 503)
        response.headers.emplace_back ("Retry-After", "1");
    if (status == 401)
        response.headers.emplace_back ("WWW-Authenticate", "Bearer");
    response.body = json::serialize (body);
    return response;
}

void
drop_body (Response& response)
{
    response.content_length = response.body.size ();
    response.body.clear ();
}

void
finish_response (Response& response, const std::string& request_id)
{
    /* Nothing of the books is kept by a browser or a go-between; the
     * files of the web client say for themselves how long they hold. */
    if (std::none_of (response.headers.begin (), response.headers.end (),
                      [] (const auto& header)
                      { return header.first == "Cache-Control"; }))
        response.headers.emplace_back ("Cache-Control", "no-store");
    response.headers.emplace_back ("X-Content-Type-Options", "nosniff");
    /* No page of another site gets to read an answer, whatever it asks. */
    response.headers.emplace_back ("Cross-Origin-Resource-Policy", "same-origin");
    if (!request_id.empty ())
        response.headers.emplace_back ("X-Request-Id", request_id);
}

/* --- Addresses -------------------------------------------------------- */

bool
valid_utf8 (const std::string& text)
{
    auto byte {[&text] (size_t at) -> unsigned
               { return at < text.size () ? static_cast<unsigned char> (text[at]) : 0; }};
    for (size_t i = 0; i < text.size ();)
    {
        auto first {byte (i)};
        if (first < 0x80)
        {
            ++i;
            continue;
        }
        /* How many bytes follow, and between what the first of them is:
         * that is where the forms that are not taken are told apart. */
        size_t more = 0;
        unsigned lowest = 0x80;
        unsigned highest = 0xbf;
        if (first >= 0xc2 && first <= 0xdf)
            more = 1;
        else if (first >= 0xe0 && first <= 0xef)
        {
            more = 2;
            if (first == 0xe0)
                lowest = 0xa0;
            if (first == 0xed)
                highest = 0x9f;
        }
        else if (first >= 0xf0 && first <= 0xf4)
        {
            more = 3;
            if (first == 0xf0)
                lowest = 0x90;
            if (first == 0xf4)
                highest = 0x8f;
        }
        else
            return false;
        if (byte (i + 1) < lowest || byte (i + 1) > highest)
            return false;
        for (size_t next = 2; next <= more; ++next)
            if (byte (i + next) < 0x80 || byte (i + next) > 0xbf)
                return false;
        i += more + 1;
    }
    return true;
}

std::optional<std::string>
url_decode (const std::string& text)
{
    std::string decoded;
    for (size_t i = 0; i < text.size (); ++i)
    {
        if (text[i] == '%')
        {
            if (i + 2 >= text.size ())
                return std::nullopt;
            auto digit {[] (char c) -> int
                        {
                            if (c >= '0' && c <= '9') return c - '0';
                            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                            return -1;
                        }};
            auto high {digit (text[i + 1])};
            auto low {digit (text[i + 2])};
            if (high < 0 || low < 0 || (high == 0 && low == 0))
                return std::nullopt;
            decoded += static_cast<char> (high * 16 + low);
            i += 2;
        }
        else if (text[i] == '+')
            decoded += ' ';
        else
            decoded += text[i];
    }
    if (!valid_utf8 (decoded))
        return std::nullopt;
    return decoded;
}

std::optional<std::map<std::string, std::string>>
parse_query (const std::string& query)
{
    std::map<std::string, std::string> result;
    std::istringstream stream {query};
    std::string pair;
    while (std::getline (stream, pair, '&'))
    {
        if (pair.empty ())
            continue;
        auto equals {pair.find ('=')};
        auto name {url_decode (pair.substr (0, equals))};
        auto value {url_decode (equals == std::string::npos
                                    ? ""
                                    : pair.substr (equals + 1))};
        if (!name || !value || name->empty ())
            return std::nullopt;
        result[*name] = *value;
    }
    return result;
}

bool
valid_key (const std::string& key)
{
    return key.size () >= 8 && key.size () <= 128 &&
        std::all_of (key.begin (), key.end (), [] (unsigned char c)
                     {
                         return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                                (c >= 'A' && c <= 'Z') || c == '.' || c == '_' ||
                                c == '~' || c == '-';
                     });
}

bool
valid_request_id (const std::string& id)
{
    return !id.empty () && id.size () <= 64 &&
        std::all_of (id.begin (), id.end (), [] (unsigned char c)
                     {
                         return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                                (c >= 'A' && c <= 'Z') || c == '.' || c == '_' ||
                                c == '-';
                     });
}

std::string
rfc3339 (int64_t seconds)
{
    auto time {static_cast<std::time_t> (seconds)};
    std::tm parts {};
    gmtime_r (&time, &parts);
    char buffer[32];
    std::strftime (buffer, sizeof buffer, "%Y-%m-%dT%H:%M:%SZ", &parts);
    return buffer;
}

} // namespace gcse::http
