// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "static.hpp"

#include "http-message.hpp"

#include <boost/json.hpp>

#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>

namespace json = boost::json;
namespace fs = std::filesystem;

namespace gcse::http
{

namespace
{

/* The file in the web root that says what the build needs of the
 * content security policy. It is read, never served. */
const std::string settings_name {"/gcse-web.json"};

const char*
type_of (const std::string& path)
{
    static const std::map<std::string, const char*> types {
        {".html", "text/html; charset=utf-8"},
        {".js", "text/javascript; charset=utf-8"},
        {".mjs", "text/javascript; charset=utf-8"},
        {".css", "text/css; charset=utf-8"},
        {".json", "application/json"},
        {".map", "application/json"},
        {".webmanifest", "application/manifest+json"},
        {".svg", "image/svg+xml"},
        {".png", "image/png"},
        {".jpg", "image/jpeg"},
        {".jpeg", "image/jpeg"},
        {".webp", "image/webp"},
        {".avif", "image/avif"},
        {".ico", "image/x-icon"},
        {".woff2", "font/woff2"},
        {".woff", "font/woff"},
        {".txt", "text/plain; charset=utf-8"},
        {".xml", "application/xml"},
        {".wasm", "application/wasm"},
    };
    auto dot {path.rfind ('.')};
    auto slash {path.rfind ('/')};
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash))
        return "application/octet-stream";
    auto found {types.find (path.substr (dot))};
    return found == types.end () ? "application/octet-stream" : found->second;
}

/* A name for this content: the same for the same bytes. Not a secret. */
std::string
etag_of (const std::string& body)
{
    uint64_t hash = 1469598103934665603ULL;
    for (unsigned char c : body)
        hash = (hash ^ c) * 1099511628211ULL;
    char text[32];
    std::snprintf (text, sizeof text, "\"%016llx\"",
                   static_cast<unsigned long long> (hash));
    return text;
}

/* What the build may add to one directive of the policy: checksums of
 * what it wrote into the page, and nothing that would let anything
 * else in. */
std::expected<std::string, std::string>
additions (const json::object& settings, const char* directive,
           bool inline_styles)
{
    static const std::regex checksum {
        "'sha(256|384|512)-[A-Za-z0-9+/]+={0,2}'"};
    auto found {settings.if_contains (directive)};
    if (!found)
        return "";
    if (!found->is_array ())
        return std::unexpected (std::string {directive} + " is not a list");
    std::string result;
    for (const auto& item : found->as_array ())
    {
        std::string source {item.is_string () ? std::string {item.as_string ()}
                                              : std::string {}};
        if (!std::regex_match (source, checksum) &&
            !(inline_styles && source == "'unsafe-inline'"))
            return std::unexpected (std::string {directive} +
                                    " may only hold checksums");
        result += " " + source;
    }
    return result;
}

std::expected<std::string, std::string>
policy_from (const std::string* settings_text)
{
    json::object settings;
    if (settings_text)
    {
        std::error_code failure;
        auto parsed = json::parse (*settings_text, failure);
        if (failure || !parsed.is_object ())
            return std::unexpected (std::string {"it is not a JSON object"});
        settings = parsed.as_object ();
        for (const auto& member : settings)
            if (member.key () != "script-src" && member.key () != "style-src" &&
                member.key () != "style-src-attr")
                return std::unexpected ("it has the unknown key " +
                                        std::string {member.key ()});
    }
    auto scripts {additions (settings, "script-src", false)};
    auto styles {additions (settings, "style-src", false)};
    auto attributes {additions (settings, "style-src-attr", true)};
    for (const auto* part : {&scripts, &styles, &attributes})
        if (!*part)
            return std::unexpected (part->error ());
    std::string policy {"default-src 'self'; script-src 'self'" + *scripts +
                        "; style-src 'self'" + *styles};
    if (!attributes->empty ())
        policy += "; style-src-attr" + *attributes;
    policy += "; img-src 'self' data:; font-src 'self'; connect-src 'self'; "
              "object-src 'none'; base-uri 'none'; form-action 'self'; "
              "frame-ancestors 'none'";
    return policy;
}

} // namespace

std::expected<std::shared_ptr<const StaticFiles>, std::string>
StaticFiles::load (const std::string& root)
{
    auto files {std::make_shared<StaticFiles> ()};
    std::error_code failure;
    fs::path base {root};
    if (!fs::is_directory (base, failure))
        return std::unexpected (root + " is not a directory.");
    size_t bytes = 0;
    std::optional<std::string> settings;
    /* Links are not followed, so nothing outside the directory can be
     * read through it. */
    for (fs::recursive_directory_iterator entry {base, failure}, end;
         !failure && entry != end; entry.increment (failure))
    {
        if (entry->is_symlink (failure) || !entry->is_regular_file (failure))
            continue;
        auto name {"/" + fs::relative (entry->path (), base, failure)
                             .generic_string ()};
        std::ifstream in {entry->path (), std::ios::binary};
        std::ostringstream content;
        content << in.rdbuf ();
        if (failure || !in)
            return std::unexpected (entry->path ().string () +
                                    " cannot be read.");
        auto body {content.str ()};
        bytes += body.size ();
        if (files->m_files.size () >= most_files || bytes > most_bytes)
            return std::unexpected (root + " holds more than a web client is "
                                    "taken to be.");
        if (name == settings_name)
        {
            settings = std::move (body);
            continue;
        }
        File file;
        file.type = type_of (name);
        file.etag = etag_of (body);
        file.immutable = name.rfind ("/_app/immutable/", 0) == 0;
        file.body = std::move (body);
        files->m_files.emplace (std::move (name), std::move (file));
    }
    if (failure)
        return std::unexpected (root + " cannot be read: " + failure.message ());
    if (!files->m_files.contains ("/index.html"))
        return std::unexpected (root + " has no index.html.");
    auto policy {policy_from (settings ? &*settings : nullptr)};
    if (!policy)
        return std::unexpected (root + settings_name + ": " + policy.error () +
                                ".");
    files->m_policy = *policy;
    return files;
}

Response
StaticFiles::get (const std::string& path, const std::string& if_none_match) const
{
    Response response;
    auto headers {[&] (const char* cache)
                  {
                      response.headers.emplace_back ("Cache-Control", cache);
                      response.headers.emplace_back ("Content-Security-Policy",
                                                     m_policy);
                      response.headers.emplace_back ("Referrer-Policy",
                                                     "no-referrer");
                      response.headers.emplace_back (
                          "Cross-Origin-Opener-Policy", "same-origin");
                      /* Not to be shown inside another page (for browsers
                       * that do not read the policy's frame-ancestors),
                       * and with no use for what a page can ask of the
                       * machine it is shown on. */
                      response.headers.emplace_back ("X-Frame-Options", "DENY");
                      response.headers.emplace_back (
                          "Permissions-Policy",
                          "camera=(), geolocation=(), microphone=(), payment=(), "
                          "usb=()");
                  }};
    auto decoded {url_decode (path)};
    auto found {m_files.end ()};
    /* Only what was read from the directory can be found, so no address
     * leads out of it; one that tries is still not given the client. */
    if (decoded && decoded->find ("/../") == std::string::npos &&
        decoded->find ("//") == std::string::npos &&
        !(decoded->size () >= 3 &&
          decoded->compare (decoded->size () - 3, 3, "/..") == 0))
    {
        const auto& name {*decoded};
        bool directory {!name.empty () && name.back () == '/'};
        found = m_files.find (directory ? name + "index.html" : name);
        /* An address of the client's own, such as /c/…/vouchers: the
         * client is given, and shows what belongs there. A file that is
         * asked for by name and is missing, is missing. */
        auto last {name.substr (name.rfind ('/') + 1)};
        if (found == m_files.end () && last.find ('.') == std::string::npos)
            found = m_files.find ("/index.html");
    }
    if (found == m_files.end ())
    {
        response.status = 404;
        response.headers.emplace_back ("Content-Type",
                                       "text/plain; charset=utf-8");
        headers ("no-store");
        response.body = "There is nothing at this address.\n";
        return response;
    }
    const auto& file {found->second};
    response.headers.emplace_back ("Content-Type", file.type);
    response.headers.emplace_back ("ETag", file.etag);
    /* A file whose name carries its checksum never changes; anything
     * else is asked about every time, so that a new version of the
     * client is the one that is shown. */
    headers (file.immutable ? "public, max-age=31536000, immutable"
                            : "no-cache");
    if (!if_none_match.empty () && "\"" + if_none_match + "\"" == file.etag)
        response.status = 304;
    else
        response.body = file.body;
    return response;
}

} // namespace gcse::http
