// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file routes.cpp
 *  @brief See routes.hpp.
 */

#include "routes.hpp"

#include "log.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>

namespace json = boost::json;

namespace gcse::http
{

Response
json_response (int status, const json::value& value)
{
    Response response;
    response.status = status;
    response.headers.emplace_back ("Content-Type", "application/json");
    response.body = json::serialize (value);
    return response;
}

void
set_etag (Response& response, const std::string& etag)
{
    response.headers.emplace_back ("ETag", "\"" + etag + "\"");
}

Response
no_content (const gcse::Result<void>& result)
{
    if (!result)
        return problem (result.error ());
    Response response;
    response.status = 204;
    return response;
}

std::unexpected<Response>
refuse (const gcse::Error& error)
{
    return std::unexpected (problem (error));
}

std::string
chart_now (const gcse::CompanyInfo& info)
{
    return info.chart_editions.empty () ? info.chart_template
                                        : info.chart_editions.back ().chart;
}

std::unexpected<Response>
bad_query (const char* name, const char* detail)
{
    return std::unexpected (problem (400, "request.invalid", detail, name));
}

std::string
query (const Context& context, const char* name)
{
    auto found {context.request.query.find (name)};
    return found == context.request.query.end () ? "" : found->second;
}

/* "limit", or the default; nothing if it is not a number in range. */
std::optional<int>
limit_of (const Context& context, int fallback)
{
    auto text {query (context, "limit")};
    if (text.empty ())
        return fallback;
    if (text.size () > 4 ||
        !std::all_of (text.begin (), text.end (),
                      [] (char c) { return c >= '0' && c <= '9'; }))
        return std::nullopt;
    auto value {std::stoi (text)};
    if (value < 1 || value > 1000)
        return std::nullopt;
    return value;
}

/* "posted" on a report: true leaves out the vouchers that are not posted;
 * nothing if it is neither true nor false. */
std::optional<bool>
posted_only (const Context& context)
{
    auto text {query (context, "posted")};
    if (text.empty () || text == "false")
        return false;
    if (text == "true")
        return true;
    return std::nullopt;
}

/* "documents" and the like: true, false, or not said; nothing if it is
 * neither. */
std::optional<std::optional<bool>>
yes_or_no (const Context& context, const char* name)
{
    auto text {query (context, name)};
    if (text.empty ())
        return std::optional<bool> {};
    if (text == "true" || text == "false")
        return std::optional<bool> {text == "true"};
    return std::nullopt;
}

/* The name of a file in Content-Disposition (RFC 6266): as it is, with
 * everything but plain letters and digits encoded. */
std::string
disposition (const std::string& name, bool shown)
{
    std::string encoded;
    for (unsigned char c : name)
        if (std::isalnum (c) || c == '.' || c == '-' || c == '_')
            encoded += static_cast<char> (c);
        else
        {
            char hex[4];
            std::snprintf (hex, sizeof hex, "%%%02X", c);
            encoded += hex;
        }
    return std::string {shown ? "inline" : "attachment"} + "; filename*=UTF-8''" +
        encoded;
}

/* --- The reports as PDF ----------------------------------------------- */

/* "format" and what goes with it: nothing for JSON, which is what is
 * answered when nothing is said; how the PDF is to be; or why there is
 * none. */
std::expected<std::optional<AsPdf>, Response>
as_pdf (const Context& context, bool has_headings)
{
    /* Only the balance report and the result report have headings to show
     * alone, the VAT report its boxes and the rows of a tax form its fields. */
    if (!has_headings && !query (context, "accounts").empty ())
        return bad_query ("accounts", "This report is not shown without its accounts.");
    auto format {query (context, "format")};
    if (format.empty () || format == "json")
    {
        for (const char* only : {"language", "download", "accounts"})
            if (!query (context, only).empty ())
                return bad_query (only, "This goes with format=pdf.");
        return std::optional<AsPdf> {};
    }
    if (format != "pdf")
        return bad_query ("format", "json or pdf is expected.");
    for (const char* paged : {"limit", "after"})
        if (!query (context, paged).empty ())
            return bad_query (paged, "A PDF is the whole report: it has no pages.");
    AsPdf wanted;
    wanted.lines = context.config.pdf_lines;
    wanted.language = query (context, "language");
    if (wanted.language.empty ())
        wanted.language = context.config.language;
    else if (wanted.language != "sv" && wanted.language != "en")
        return bad_query ("language", "sv or en is expected.");
    auto download {yes_or_no (context, "download")};
    if (!download)
        return bad_query ("download", "true or false is expected.");
    wanted.download = download->value_or (false);
    auto accounts {yes_or_no (context, "accounts")};
    if (!accounts)
        return bad_query ("accounts", "true or false is expected.");
    wanted.accounts = accounts->value_or (true);
    /* What is asked for is right; whether it can be had comes last. */
    if (!context.config.pdf)
        return std::unexpected (problem (
            501, "pdf.unavailable",
            "This server makes no PDFs: Typst is not installed with it."));
    wanted.renderer = context.config.pdf;
    return std::optional<AsPdf> {std::move (wanted)};
}

/* A point in time as the company reads its clock: "2026-03-02 10:11". */
std::string
local_minute (int64_t seconds)
{
    std::time_t time {static_cast<std::time_t> (seconds)};
    std::tm parts {};
    char text[32] = "";
    if (::localtime_r (&time, &parts))
        std::strftime (text, sizeof text, "%Y-%m-%d %H:%M", &parts);
    return text;
}

/* The name of a report, for the name of its file. */
static std::string
report_name (const std::string& kind, const std::string& language)
{
    static const std::map<std::string, std::pair<const char*, const char*>> names {
        {"balance", {"Balansrapport", "Balance report"}},
        {"result", {"Resultatrapport", "Result report"}},
        {"trial-balance", {"Saldobalans", "Trial balance"}},
        {"ledger", {"Huvudbok", "General ledger"}},
        {"journal", {"Grundbok", "Journal"}},
        {"vouchers", {"Verifikationslista", "Vouchers"}},
        {"vat", {"Momsrapport", "VAT report"}},
        {"receivables", {"Kundreskontra", "Accounts receivable"}},
        {"payables", {"Leverantörsreskontra", "Accounts payable"}},
        {"bank-reconciliation", {"Bankavstämning", "Bank reconciliation"}},
        {"sru", {"Räkenskapsschema", "Tax form rows"}},
        {"system-documentation", {"Systemdokumentation", "System documentation"}},
    };
    auto found {names.find (kind)};
    if (found == names.end ())
        return kind;
    return language == "sv" ? found->second.first : found->second.second;
}

/* A part of the name of a file: without what a file system or a shell
 * could take for something else, and not too long. */
std::string
name_part (const std::string& text)
{
    std::string part;
    for (unsigned char c : text)
    {
        if (c < 0x20 || c == 0x7f || std::strchr ("/\\:*?\"<>|", c))
            c = ' ';
        if (c == ' ' && (part.empty () || part.back () == ' '))
            continue;
        part += static_cast<char> (c);
    }
    /* Cut between characters, not within one. */
    size_t length {std::min<size_t> (part.size (), 60)};
    while (length < part.size () && length > 0 &&
           (static_cast<unsigned char> (part[length]) & 0xc0) == 0x80)
        --length;
    part.resize (length);
    while (!part.empty () && (part.back () == ' ' || part.back () == '.'))
        part.pop_back ();
    return part;
}

Response
pdf_problem (const gcse::pdf::Failure& failure, const std::string& report)
{
    bool slow {failure.trouble == gcse::pdf::Trouble::TooLong};
    /* What Typst said can quote the books: it is for the log of the server,
     * and not for the one who asked. */
    log_event ({{"event", "error"},
                {"code", slow ? "pdf.too-slow" : "pdf.failed"},
                {"report", report},
                {"detail", failure.detail}});
    return slow ? problem (503, "pdf.too-slow",
                           "The report took too long to make. Choose a shorter "
                           "period.")
                : problem (500, "pdf.failed", "The PDF could not be made.");
}

Response
pdf_head (const std::string& name, bool download)
{
    Response response;
    response.headers.emplace_back ("Content-Type", "application/pdf");
    response.headers.emplace_back ("Content-Disposition",
                                   disposition (name, !download));
    /* As for a supporting document: it may be shown in a frame of our own
     * page, and nothing in it gets to load or run anything. */
    response.headers.emplace_back (
        "Content-Security-Policy",
        "default-src 'none'; style-src 'unsafe-inline'; object-src 'self'; "
        "frame-ancestors 'self'");
    /* It is made anew each time, of the books as they are then. */
    response.headers.emplace_back ("Cache-Control", "private, no-store");
    response.heavy = true;
    return response;
}

/* The answer that becomes a PDF. What the template reads is put together
 * here, on the engine thread; Typst sets it afterwards, on a thread of
 * its own, which is what "later" is. */
Response
pdf_answer (gcse::Company& company, const AsPdf& wanted, const PdfOf& of,
            json::object report, json::object options)
{
    auto info {company.info ()};
    if (!info)
        return problem (info.error ());
    auto now {static_cast<int64_t> (std::time (nullptr))};
    json::object data {{"language", wanted.language},
                       {"made", local_minute (now)},
                       {"program", std::string {"GnuCash SE "} + GCSE_VERSION},
                       {"company", json::object {
                            {"name", info->name},
                            {"organisation_number", info->organisation_number}}},
                       {"report", std::move (report)},
                       {"options", std::move (options)}};

    std::string name {report_name (of.kind, wanted.language)};
    for (const auto& more : {of.about, info->name})
        if (auto part {name_part (more)}; !part.empty ())
            name += " " + part;
    if (!of.to.empty ())
        name += " " + (of.from.empty () || of.from == of.to ? of.to
                                                            : of.from + "_" + of.to);
    name += ".pdf";

    auto response {pdf_head (name, wanted.download)};
    response.later = [renderer = wanted.renderer,
                      job = gcse::pdf::Job {of.layout, json::serialize (data), now}] (
                         Response& whole)
    {
        auto made {renderer->render (job)};
        if (made)
        {
            whole.body = std::move (*made);
            return;
        }
        whole = pdf_problem (made.error (), job.report);
    };
    return response;
}

/* The content of a file. Only what a browser can show without running
 * anything is said to be what it is; the rest is bytes to be saved. And
 * whatever it is, nothing in it gets to load or run anything: the file
 * came from someone else. It may be shown in a frame of our own page. */
Response
file_answer (const gcse::StoredFile& file, const std::string& name, bool download,
             std::shared_ptr<const gcse::DocumentFiles> files)
{
    bool shown {gcse::is_shown_by_browsers (file.kind)};
    Response response;
    response.headers.emplace_back (
        "Content-Type", shown ? file.kind : "application/octet-stream");
    response.headers.emplace_back ("Content-Disposition",
                                   disposition (name, shown && !download));
    response.headers.emplace_back (
        "Content-Security-Policy",
        "default-src 'none'; style-src 'unsafe-inline'; object-src 'self'; "
        "frame-ancestors 'self'");
    /* The file is never another one; but whether the caller may see it is
     * to be asked each time. */
    response.headers.emplace_back ("Cache-Control", "private, no-cache");
    set_etag (response, file.sha256);
    response.content_length = static_cast<size_t> (file.size);
    response.later = [files, sha256 = file.sha256] (Response& whole)
    {
        auto bytes {files->read (sha256)};
        if (!bytes)
        {
            log_event ({{"event", "error"},
                        {"code", "document.file-unreadable"},
                        {"sha256", sha256}});
            whole = problem (500, "document.file-unreadable",
                             "The file of the document cannot be read, or is not "
                             "what it was.");
            return;
        }
        whole.content_length.reset ();
        whole.body = std::move (*bytes);
    };
    return response;
}

} // namespace gcse::http
