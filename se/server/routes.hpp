// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file routes.hpp
 *  @brief What the files with routes share: what a route is, what its
 *  handler gets, and the usual ways to read a request and to answer. For
 *  the book host itself; see gcse-http.hpp for what others use.
 */

#ifndef GCSE_ROUTES_HPP
#define GCSE_ROUTES_HPP

#include "gcse-http.hpp"
#include "json-io.hpp"
#include "pdf.hpp"

#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace gcse::http
{

Response json_response (int status, const boost::json::value& value);
void set_etag (Response& response, const std::string& etag);

struct Context
{
    const Request& request;
    std::vector<std::string> params; /* {company}, then the others. */
    std::string company;             /* The path up to the company. */
    std::string etag;                /* From If-Match. */
    const Config& config;
    const Identity& identity;        /* Who asks. */
    std::shared_ptr<gcse::StoredFile> file; /* The one that it brings. */
};

using Made = std::expected<Prepared::Work, Response>;
using Handler = Made (*) (const Context&);

struct Route
{
    const char* method;
    const char* path;      /* As in openapi.yaml. */
    const char* operation;
    Permission permission;
    bool if_match;
    bool idempotency_key;
    bool takes_body;
    Handler handler;
    bool takes_file = false; /* The body is a file, of any kind. */
};

/** The routes of the invoicing (invoicing-routes.cpp). */
std::span<const Route> invoicing_routes ();
/** The routes of the accounts at banks (bank-routes.cpp). */
std::span<const Route> bank_routes ();
/** The routes of the tax forms (tax-form-routes.cpp). */
std::span<const Route> tax_form_routes ();
/** The routes of the change of the chart to another edition
 *  (chart-edition-routes.cpp). */
std::span<const Route> chart_edition_routes ();
/** The routes of the system documentation (system-documentation.cpp). */
std::span<const Route> system_documentation_routes ();

/** Vouchers have been posted: keep the system documentation as it is, if no
 *  version of it has been kept. Whether one was kept. Design:
 *  docs/design/25-system-documentation.md, section 4. */
bool keep_documentation_when_posted (gcse::Company& company, const Config& config);
/** A fiscal year has been closed: keep the system documentation, if it says
 *  something else than the last version that was kept. */
bool keep_documentation_of_closed_year (gcse::Company& company,
                                        const Config& config);

/** The chart of accounts that a company has now: the one of its last
 *  change to another edition, or the one it began with. Empty if it began
 *  with none. */
std::string chart_now (const gcse::CompanyInfo& info);

/* An answer made of a result of the command layer. */
template <typename T>
Response
answer (const gcse::Result<T>& result, int status = 200)
{
    if (!result)
        return problem (result.error ());
    return json_response (status, to_json (*result));
}

template <typename T>
Response
answer_with_etag (const gcse::Result<T>& result, int status = 200)
{
    auto response {answer (result, status)};
    if (result)
        set_etag (response, result->etag);
    return response;
}

Response no_content (const gcse::Result<void>& result);
std::unexpected<Response> refuse (const gcse::Error& error);
std::unexpected<Response> bad_query (const char* name, const char* detail);

/* A parameter in the address, or an empty text. */
std::string query (const Context& context, const char* name);
/* "limit", or the default; nothing if it is not a number in range. */
std::optional<int> limit_of (const Context& context, int fallback);
/* "posted" on a report: true leaves out the vouchers that are not posted;
 * nothing if it is neither true nor false. */
std::optional<bool> posted_only (const Context& context);
/* "documents" and the like: true, false, or not said; nothing if it is
 * neither. */
std::optional<std::optional<bool>> yes_or_no (const Context& context,
                                              const char* name);
/* The name of a file in Content-Disposition (RFC 6266). */
std::string disposition (const std::string& name, bool shown);

/* The content of a file that is among the documents: read by the thread for
 * files, after this. */
Response file_answer (const gcse::StoredFile& file, const std::string& name,
                      bool download,
                      std::shared_ptr<const gcse::DocumentFiles> files);

/* What is asked of a report as a file. */
struct AsPdf
{
    std::shared_ptr<const gcse::pdf::Renderer> renderer;
    size_t lines = 0;      /* The most that the report may have. */
    std::string language;
    bool download = false;
    bool accounts = true;  /* With the accounts under the headings. */
};

/* "format" and what goes with it: nothing for JSON, which is what is
 * answered when nothing is said; how the PDF is to be; or why there is
 * none. */
std::expected<std::optional<AsPdf>, Response>
as_pdf (const Context& context, bool has_headings = false);
/* A point in time as the company reads its clock: "2026-03-02 10:11". */
std::string local_minute (int64_t seconds);
/* A part of the name of a file: without what a file system or a shell
 * could take for something else, and not too long. */
std::string name_part (const std::string& text);

/* What a PDF is of. */
struct PdfOf
{
    const char* layout;    /* The template. */
    std::string kind;      /* For the name of the file. */
    std::string about;     /* More for the name: an account, a period. */
    std::string from;
    std::string to;
};

/* Why there is no PDF: for the log, and for the one who asked. */
Response pdf_problem (const gcse::pdf::Failure& failure, const std::string& report);
/* A file for an e-service of the tax agency. It is always to be saved: what is
 * in it is shown by the program. */
Response xml_file (const std::string& name, const std::string& content);
/* An answer that is a PDF, but for its body. */
Response pdf_head (const std::string& name, bool download);

/* The answer that becomes a PDF. */
Response pdf_answer (gcse::Company& company, const AsPdf& wanted, const PdfOf& of,
                     boost::json::object report, boost::json::object options);

} // namespace gcse::http

#endif /* GCSE_ROUTES_HPP */
