// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file tax-form-routes.cpp
 *  @brief The routes of the rows of the tax forms and their files. Design:
 *  docs/design/18-sru.md.
 */

#include "routes.hpp"

#include "catalog.hpp"

#include <sru.hpp>
#include <tax-form-fields.hpp>

#include <charconv>

namespace json = boost::json;

namespace gcse::http
{

namespace
{

/* The fields of the forms that the server has; none without a catalog, and
 * then a statement says that there is no form. */
std::span<const gcse::sru::Form>
forms_of (const Config& config)
{
    if (!config.catalog)
        return {};
    return config.catalog->tax_forms ();
}

/* The table to suggest codes from: the one of the company's form that goes
 * with the chart it was created from. */
gcse::Result<const gcse::sru::Table*>
table_for (gcse::Company& company, const Config& config)
{
    auto info {company.info ()};
    if (!info)
        return std::unexpected (info.error ());
    auto form {gcse::sru::form_of_legal_form (info->legal_form)};
    if (form.empty ())
        return std::unexpected (gcse::Error {
            "sru.no-form",
            "The company has no tax form here: say what kind of company it "
            "is first.", ""});
    auto table {config.catalog
                    ? config.catalog->tax_form_table (info->chart_template, form)
                    : nullptr};
    if (!table)
        return std::unexpected (gcse::Error {
            "sru.suggestions-missing",
            "The server has no table of reporting codes for the tax form.", ""});
    return table;
}

/* The number of a filing in the address; nothing if it is none. */
std::optional<int64_t>
filing_number (const std::string& text)
{
    int64_t number = 0;
    auto [end, failed] {
        std::from_chars (text.data (), text.data () + text.size (), number)};
    if (failed != std::errc {} || end != text.data () + text.size () || number < 1)
        return std::nullopt;
    return number;
}

const gcse::Error no_filing {"sru-filing.not-found",
                             "There are no such files for a tax return.", ""};

/* One of the files for the tax agency. It is always to be saved, and it is
 * in the character set that the agency asks for. */
Response
sru_file (const std::string& name, const std::string& content)
{
    Response response;
    response.headers.emplace_back ("Content-Type",
                                   "text/plain; charset=iso-8859-1");
    response.headers.emplace_back ("Content-Disposition", disposition (name, false));
    response.headers.emplace_back ("Content-Security-Policy",
                                   "default-src 'none'; frame-ancestors 'none'");
    response.body = content;
    return response;
}

Made
list_suggestions (const Context& context)
{
    return [&config = context.config] (gcse::Company& company)
    {
        auto table {table_for (company, config)};
        if (!table)
            return problem (table.error ());
        auto found {company.tax_form_suggestions (**table)};
        if (!found)
            return problem (found.error ());
        auto body {list_json (found->items)};
        body["form"] = found->form;
        body["table"] = found->table;
        body["etag"] = found->etag;
        return json_response (200, body);
    };
}

Made
accept_suggestions (const Context& context)
{
    auto wanted {read_vat_boxes_request (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    return [wanted = *wanted, &config = context.config] (gcse::Company& company)
    {
        auto table {table_for (company, config)};
        if (!table)
            return problem (table.error ());
        auto changed {
            company.accept_tax_form_codes (**table, wanted.accounts, wanted.etag)};
        if (!changed)
            return problem (changed.error ());
        auto response {json_response (200, json::object {{"changed", *changed}})};
        response.changed = {"accounts", "sru", "history"};
        return response;
    };
}

Made
list_years (const Context& context)
{
    return [&config = context.config] (gcse::Company& company)
    { return answer (company.tax_form_years (forms_of (config))); };
}

/* The rows of a year, as JSON or on paper. */
Made
get_statement (const Context& context)
{
    auto pdf {as_pdf (context, true)};
    if (!pdf)
        return std::unexpected (pdf.error ());
    return [year = context.params[1], pdf = *pdf,
            &config = context.config] (gcse::Company& company)
    {
        auto rows {company.tax_form_statement (forms_of (config), year)};
        if (!pdf || !rows)
            return answer_with_etag (rows);
        size_t lines = rows->rows.size () + rows->findings.size ();
        if (pdf->accounts)
            for (const auto& row : rows->rows)
                lines += row.accounts.size ();
        if (lines > pdf->lines)
            return problem (gcse::Error {"report.too-large",
                                         "The report has more lines than can be made "
                                         "in one piece. Leave out the accounts.", ""});
        /* When the files were made, by the clock of the company. */
        auto told {gcse::to_told (*rows)};
        if (auto filings {told.if_contains ("filings")})
            for (size_t index = 0; index < rows->filings.size (); ++index)
                filings->as_array ().at (index).as_object ()["made_local"] =
                    local_minute (rows->filings[index].made_at.seconds);
        return pdf_answer (company, *pdf,
                           {"sru", "sru", rows->form, rows->start, rows->end},
                           std::move (told), {{"accounts", pdf->accounts}});
    };
}

/* Make the files of the rows as they were looked at. */
Made
create_filing (const Context& context)
{
    auto wanted {read_tax_form_filing_request (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    return [year = context.params[1], etag = wanted->statement_etag,
            base = context.company, &config = context.config] (
               gcse::Company& company)
    {
        auto made {company.file_tax_form (forms_of (config), year, etag,
                                          "GnuCash SE " GCSE_VERSION)};
        auto response {answer (made, 201)};
        if (made)
        {
            response.headers.emplace_back (
                "Location",
                base + "/sru/filings/" + std::to_string (made->number));
            response.changed = {"sru", "history"};
        }
        return response;
    };
}

Made
get_filing (const Context& context)
{
    auto number {filing_number (context.params[1])};
    if (!number)
        return refuse (no_filing);
    return [number = *number] (gcse::Company& company)
    { return answer (company.tax_form_filing (number)); };
}

Made
get_file (const Context& context)
{
    auto number {filing_number (context.params[1])};
    if (!number)
        return refuse (no_filing);
    return [number = *number, name = context.params[2]] (gcse::Company& company)
    {
        auto file {company.tax_form_file (number, name)};
        return file ? sru_file (file->name, file->content) : problem (file.error ());
    };
}

const Route table[] {
    {"GET", "/companies/{company}/sru/suggestions", "listSruSuggestions",
     Permission::AccountsRead, false, false, false, list_suggestions},
    {"POST", "/companies/{company}/sru/suggestions", "acceptSruSuggestions",
     Permission::AccountsWrite, false, false, true, accept_suggestions},
    {"GET", "/companies/{company}/sru/years", "listSruYears",
     Permission::ReportsRead, false, false, false, list_years},
    {"GET", "/companies/{company}/sru/years/{year}", "getSruStatement",
     Permission::ReportsRead, false, false, false, get_statement},
    {"POST", "/companies/{company}/sru/years/{year}/filings", "createSruFiling",
     Permission::SruFile, false, true, true, create_filing},
    {"GET", "/companies/{company}/sru/filings/{filing}", "getSruFiling",
     Permission::ReportsRead, false, false, false, get_filing},
    {"GET", "/companies/{company}/sru/filings/{filing}/files/{file}", "getSruFile",
     Permission::ReportsRead, false, false, false, get_file},
};

} // namespace

std::span<const Route>
tax_form_routes ()
{
    return table;
}

} // namespace gcse::http
