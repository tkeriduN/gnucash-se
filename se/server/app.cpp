// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file app.cpp
 *  @brief Routing, login, permissions, preconditions and the routes of
 *  API v1. Design: docs/design/08-book-host-and-api.md.
 */

#include "gcse-http.hpp"
#include "catalog.hpp"
#include "json-io.hpp"
#include "log.hpp"
#include "pdf.hpp"
#include "routes.hpp"
#include "static.hpp"

#include <vat.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <expected>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include <sstream>

namespace json = boost::json;

namespace gcse::http
{

/* --- Small things ----------------------------------------------------- */

namespace
{

std::string
random_hex (size_t bytes)
{
    std::random_device device;
    std::string text;
    char pair[3];
    for (size_t i = 0; i < bytes; ++i)
    {
        std::snprintf (pair, sizeof pair, "%02x", device () & 0xffU);
        text += pair;
    }
    return text;
}

/* A fingerprint of a request, to tell a repeated request from another
 * one that reuses its key. Not a secret. */
std::string
fingerprint_of (const Request& request)
{
    uint64_t hash = 1469598103934665603ULL;
    auto mix {[&hash] (const std::string& text)
              {
                  for (unsigned char c : text)
                      hash = (hash ^ c) * 1099511628211ULL;
                  hash = (hash ^ 0xffU) * 1099511628211ULL;
              }};
    mix (request.method);
    mix (request.path);
    mix (request.body);
    return std::to_string (hash);
}

/* The etag in If-Match or If-None-Match: one value, strong or weak. */
std::string
etag_in (const std::string* header)
{
    if (!header)
        return "";
    auto value {*header};
    if (value.rfind ("W/", 0) == 0)
        value.erase (0, 2);
    if (value.size () >= 2 && value.front () == '"' && value.back () == '"')
        value = value.substr (1, value.size () - 2);
    return value;
}

} // namespace

/* --- Problems --------------------------------------------------------- */

int
status_for (const gcse::Error& error)
{
    static const std::map<std::string, int> known {
        {"request.invalid", 400},
        {"cursor.invalid", 400},
        {"request.host", 400},
        {"auth.required", 401},
        {"session.ended", 401},
        {"session.code-invalid", 401},
        {"session.csrf", 403},
        {"session.unavailable", 404},
        {"documents.unavailable", 503},
        {"document.file-missing", 409},
        {"document.file-unreadable", 500},
        {"document.linked", 409},
        {"document.not-linked", 404},
        {"document.posted", 409},
        {"document.not-posted", 409},
        {"document.struck", 409},
        {"document.of-import", 409},
        {"document.of-invoice", 409},
        {"document.of-bank-statement", 409},
        {"account.in-bank", 409},
        {"bank.account-taken", 409},
        {"bank.number-taken", 409},
        {"bank.account-in-use", 409},
        {"bank.stopped", 409},
        {"bank.not-confirmed", 409},
        {"bank.failed", 503},
        {"bank.line-done", 409},
        {"bank.voucher-matched", 409},
        {"voucher.matched", 409},
        {"invoice.existing", 409},
        {"sie.stopped", 409},
        {"sie.chart-missing", 503},
        {"sie.not-confirmed", 409},
        {"sie.import-failed", 409},
        {"sie-export.account-number", 409},
        {"sie-export.currency", 409},
        {"auth.forbidden", 403},
        {"request.origin", 403},
        {"not-found", 404},
        {"method.not-allowed", 405},
        {"account.number-taken", 409},
        {"account.in-use", 409},
        {"account.in-template", 409},
        {"account.in-invoicing", 409},
        {"customer.number-taken", 409},
        {"customer.in-use", 409},
        {"supplier.number-taken", 409},
        {"supplier.in-use", 409},
        {"article.number-taken", 409},
        {"number-format.begun", 409},
        {"invoicing.failed", 503},
        {"chart.not-empty", 409},
        {"report-layout.missing", 503},
        {"template.name-taken", 409},
        {"template.too-many", 409},
        {"template.refused", 409},
        {"account.has-children", 409},
        {"series.exists", 409},
        {"voucher.posted", 409},
        {"voucher.voided", 409},
        {"voucher.not-posted", 409},
        {"voucher.already-corrected", 409},
        {"voucher.date-locked", 409},
        {"voucher.refused", 409},
        {"voucher.of-vat-return", 409},
        {"voucher.of-invoice", 409},
        {"voucher.of-payment", 409},
        {"voucher.of-supplier-invoice", 409},
        {"voucher.linked", 409},
        {"voucher.of-cash-closing", 409},
        {"cash-closing.too-early", 409},
        {"cash-closing.nothing", 409},
        {"cash-closing.posted", 409},
        {"cash-closing.used", 409},
        {"cash-closing.included", 409},
        {"invoice-settings.method-used", 409},
        {"document.of-supplier-invoice", 409},
        {"invoice.issued", 409},
        {"invoice.not-issued", 409},
        {"invoice.is-credit", 409},
        {"invoice.nothing-left", 409},
        {"invoice.number-taken", 409},
        {"invoice.settled", 409},
        {"invoice.reminded", 409},
        {"reminder.nothing-open", 409},
        {"reminder.sent", 409},
        {"reminder.not-last", 409},
        {"reminder.compensation-twice", 409},
        {"house-work.claim-not-found", 404},
        {"house-work.claim-decided", 409},
        {"house-work.not-claimable", 409},
        {"supplier-invoice.voided", 409},
        {"supplier-invoice.credited", 409},
        {"supplier-invoice.posted", 409},
        {"payment.undone", 409},
        {"payment.year-not-closed", 409},
        {"payment.is-undone", 409},
        {"lock.refused", 409},
        {"correction.refused", 409},
        {"fiscal-year.refused", 409},
        {"result.nothing-to-enter", 409},
        {"company.vat-start-fixed", 409},
        {"vat.suggestions-missing", 503},
        /* The period and the return are in the address. */
        {"vat.period-not-found", 404},
        {"vat.return-not-found", 404},
        {"vat.period-not-ended", 409},
        {"vat.unchanged", 409},
        {"vat.moved-not-posted", 409},
        {"vat.posting-refused", 409},
        {"vat.settlement-account-missing", 409},
        {"vat.rounding-account-missing", 409},
        {"vat.currency-not-sek", 409},
        {"vat.organisation-number-missing", 409},
        {"vat.check-failed", 409},
        {"chart-edition.year-closed", 409},
        {"chart-edition.day-before-edition", 409},
        {"chart-edition.balances-posted", 409},
        {"chart-edition.failed", 503},
        {"sru.suggestions-missing", 503},
        {"sru.no-form", 409},
        {"system-documentation.unchanged", 409},
        {"system-documentation.changed", 409},
        {"system-documentation.unavailable", 503},
        {"sru.stopped", 409},
        {"sru.unchanged", 409},
        {"conflict", 412},
        {"request.too-large", 413},
        {"request.media-type", 415},
        {"precondition.required", 428},
        {"company.loading", 503},
        {"server.busy", 503},
        {"reload-required", 503},
        {"storage.failed", 503},
    };
    if (auto found {known.find (error.code)}; found != known.end ())
        return found->second;
    /* "There is no such ...": the resource in the address (404), or an
     * identity inside the request that leads nowhere (422). */
    const std::string suffix {".not-found"};
    if (error.code.size () > suffix.size () &&
        error.code.compare (error.code.size () - suffix.size (), suffix.size (),
                            suffix) == 0)
        return error.field.empty () ? 404 : 422;
    return 422;
}

Response
problem (const gcse::Error& error, const std::string& request_id)
{
    return problem (status_for (error), error.code, error.message, error.field,
                    request_id);
}

/* --- The stream of events --------------------------------------------- */

ChangeJournal::ChangeJournal () : m_epoch {random_hex (8)} {}

void
ChangeJournal::append (std::vector<std::string> resources, std::string by,
                       std::string client)
{
    std::function<void ()> listener;
    {
        std::lock_guard lock {m_mutex};
        m_entries.push_back ({m_next++, std::move (resources), std::move (by),
                              std::move (client)});
        /* What is kept is enough for a client that was away for a
         * moment; one that was away longer reads everything again. */
        while (m_entries.size () > 1024)
            m_entries.pop_front ();
        listener = m_listener;
    }
    if (listener)
        listener ();
}

std::string
ChangeJournal::id_of (uint64_t number) const
{
    return m_epoch + "-" + std::to_string (number);
}

uint64_t
ChangeJournal::latest () const
{
    std::lock_guard lock {m_mutex};
    return m_next - 1;
}

std::optional<std::vector<ChangeJournal::Entry>>
ChangeJournal::since (const std::string& last_id) const
{
    std::lock_guard lock {m_mutex};
    if (last_id.empty ())
        return std::vector<Entry> {};
    auto dash {last_id.rfind ('-')};
    if (dash == std::string::npos || last_id.substr (0, dash) != m_epoch)
        return std::nullopt;
    uint64_t last = 0;
    for (char c : last_id.substr (dash + 1))
    {
        if (c < '0' || c > '9')
            return std::nullopt;
        last = last * 10 + static_cast<uint64_t> (c - '0');
    }
    if (last >= m_next)
        return std::nullopt;
    /* Everything after "last" must still be there. */
    auto oldest {m_entries.empty () ? m_next : m_entries.front ().number};
    if (last + 1 < oldest)
        return std::nullopt;
    std::vector<Entry> result;
    for (const auto& entry : m_entries)
        if (entry.number > last)
            result.push_back (entry);
    return result;
}

void
ChangeJournal::on_append (std::function<void ()> listener)
{
    std::lock_guard lock {m_mutex};
    m_listener = std::move (listener);
}

/* --- Who is here ------------------------------------------------------- */

bool
valid_client (std::string_view text)
{
    if (text.size () < 8 || text.size () > 64)
        return false;
    for (char c : text)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_'))
            return false;
    return true;
}

void
Presence::changed ()
{
    std::function<void ()> listener;
    {
        std::lock_guard lock {m_mutex};
        listener = m_listener;
    }
    if (listener)
        listener ();
}

bool
Presence::arrive (const std::string& user, const std::string& name,
                  const std::string& client)
{
    bool is_new = false;
    {
        std::lock_guard lock {m_mutex};
        auto& kept {m_present[{user, client}]};
        is_new = kept.streams++ == 0;
        if (is_new)
            kept.one = {client, user, name, "", false};
    }
    if (is_new)
        changed ();
    return is_new;
}

void
Presence::leave (const std::string& user, const std::string& client)
{
    {
        std::lock_guard lock {m_mutex};
        auto found {m_present.find ({user, client})};
        if (found == m_present.end ())
            return;
        /* A window that lost its stream and opened another one may have
         * both for a moment. */
        if (--found->second.streams > 0)
            return;
        m_present.erase (found);
    }
    changed ();
}

bool
Presence::place (const std::string& user, const std::string& client,
                 std::string resource, bool editing)
{
    {
        std::lock_guard lock {m_mutex};
        auto found {m_present.find ({user, client})};
        if (found == m_present.end ())
            return false;
        auto& one {found->second.one};
        if (one.resource == resource && one.editing == editing)
            return true;
        one.resource = std::move (resource);
        one.editing = editing;
    }
    changed ();
    return true;
}

std::vector<Presence::One>
Presence::all () const
{
    std::lock_guard lock {m_mutex};
    std::vector<One> result;
    result.reserve (m_present.size ());
    for (const auto& [key, kept] : m_present)
        result.push_back (kept.one);
    return result;
}

void
Presence::on_change (std::function<void ()> listener)
{
    std::lock_guard lock {m_mutex};
    m_listener = std::move (listener);
}

/* --- The routes ------------------------------------------------------- */

Response
xml_file (const std::string& name, const std::string& content)
{
    Response response;
    /* It says itself which character encoding it has. */
    response.headers.emplace_back ("Content-Type", "application/xml");
    response.headers.emplace_back ("Content-Disposition", disposition (name, false));
    response.headers.emplace_back ("Content-Security-Policy",
                                   "default-src 'none'; frame-ancestors 'none'");
    response.body = content;
    return response;
}

namespace
{

/* The vouchers as a PDF: the journal when they are in the order they were
 * entered, otherwise the list as it was asked for, which says what it was
 * narrowed to. */
Response
vouchers_pdf (gcse::Company& company, const AsPdf& wanted,
              const gcse::VoucherQuery& query,
              const std::vector<gcse::Voucher>& vouchers)
{
    /* The number of another voucher that one has to do with. */
    auto number_of {[&company] (const std::string& id) -> std::string
                    {
                        if (id.empty ())
                            return "";
                        auto other {company.voucher (id)};
                        return other ? other->voucher : std::string {};
                    }};
    json::array items;
    items.reserve (vouchers.size ());
    for (const auto& voucher : vouchers)
    {
        auto item {to_json (voucher)};
        item["entered_local"] = local_minute (voucher.entered);
        for (const auto& [key, id] :
             {std::pair {"corrects_voucher", &voucher.corrects},
              std::pair {"corrected_by_voucher", &voucher.corrected_by},
              std::pair {"replaces_voucher", &voucher.replaces}})
            if (auto number {number_of (*id)}; !number.empty ())
                item[key] = number;
        items.push_back (std::move (item));
    }

    json::object filters;
    if (!query.series.empty ())
        filters["series"] = query.series;
    if (!query.account.empty ())
    {
        auto account {company.account (query.account)};
        filters["account"] = account ? account->number : query.account;
    }
    if (!query.text.empty ())
        filters["text"] = query.text;
    if (!query.voucher.empty ())
        filters["voucher"] = query.voucher;
    if (!query.amount.empty ())
        filters["amount"] = query.amount;
    if (query.documents)
        filters["documents"] = *query.documents;
    json::object options {{"order", query.by_entry ? "entered" : "date"},
                          {"from", query.from},
                          {"to", query.to},
                          {"posted_only", query.posted == true},
                          {"filters", std::move (filters)}};
    return pdf_answer (company, wanted,
                       {"journal", query.by_entry ? "journal" : "vouchers", "",
                        query.from, query.to},
                       json::object {{"items", std::move (items)}},
                       std::move (options));
}

/* The balance report or the result report: the period, what is counted,
 * and the layout, which is the one asked for or else the company's. */
Made
statement (const Context& context, bool balance)
{
    gcse::ReportQuery wanted;
    wanted.from = query (context, "from");
    wanted.to = query (context, "to");
    if (wanted.from.empty ())
        return bad_query ("from", "The first date is needed.");
    if (wanted.to.empty ())
        return bad_query ("to", "The last date is needed.");
    auto posted {posted_only (context)};
    if (!posted)
        return bad_query ("posted", "true or false is expected.");
    wanted.posted_only = *posted;
    auto compare {query (context, "compare")};
    if (compare == "previous-year")
        wanted.compare_previous_year = true;
    else if (!compare.empty ())
        return bad_query ("compare", "previous-year is expected.");
    auto asked {query (context, "layout")};
    auto catalog {context.config.catalog};
    if (!asked.empty () && !(catalog && catalog->layout (asked)))
        return refuse ({"report-layout.unknown",
                        "There is no such layout of the reports.", "layout"});
    auto pdf {as_pdf (context, true)};
    if (!pdf)
        return std::unexpected (pdf.error ());
    return [wanted, asked, catalog, balance, pdf = *pdf] (gcse::Company& company)
    {
        /* What the request names, or what the company had chosen on the
         * last day of the report. */
        auto id {asked};
        if (id.empty ())
        {
            auto chosen {company.report_layout_on (wanted.to)};
            if (!chosen)
                return problem (chosen.error ());
            id = *chosen;
        }
        auto entry {catalog ? catalog->layout_or_default (id) : nullptr};
        if (!entry)
            return problem (gcse::Error {
                "report-layout.missing",
                "The server has no layouts of the reports.", ""});
        auto report {balance ? company.balance_report (entry->layout, wanted)
                             : company.result_report (entry->layout, wanted)};
        if (!pdf || !report)
            return answer (report);
        return pdf_answer (company, *pdf,
                           {"statement", balance ? "balance" : "result", "",
                            wanted.from, wanted.to},
                           to_json (*report), {{"accounts", pdf->accounts}});
    };
}

const gcse::Error chart_missing {
    "sie.chart-missing", "The server has no chart of accounts to take types from.", ""};

/* What is chosen for a SIE file, in the address of the request that brings
 * it. */
std::expected<gcse::SieChoices, Response>
sie_choices (const Context& context)
{
    if (!context.config.documents)
        return refuse ({"documents.unavailable",
                        "The company has no directory for documents.", ""});
    gcse::SieChoices choices;
    choices.encoding = query (context, "encoding");
    choices.kind = query (context, "kind");
    if (auto series {query (context, "series")}; !series.empty ())
    {
        auto read {read_sie_series (series)};
        if (!read)
            return refuse (read.error ());
        choices.series = std::move (*read);
    }
    choices.difference_account = query (context, "difference_account");
    choices.lock_date = query (context, "lock_date");
    auto redate {yes_or_no (context, "redate")};
    if (!redate)
        return bad_query ("redate", "true or false is expected.");
    choices.redate = redate->value_or (false);
    return choices;
}

/* The chart that accounts in a SIE file get their types and headings from:
 * the company's own if it has one, and otherwise BAS. */
std::shared_ptr<const gcse::ChartSource>
chart_for_sie (const gcse::Company& company,
               const std::shared_ptr<const Catalog>& catalog)
{
    if (!catalog)
        return nullptr;
    auto info {company.info ()};
    auto entry {info ? catalog->chart (chart_now (*info)) : nullptr};
    if (!entry)
        entry = catalog->chart ("bas-2026");
    return entry ? std::make_shared<gcse::ChartSource> (entry->source) : nullptr;
}

/* A SIE file is always to be saved. It is in codepage 437, which no browser
 * has a name for. */
Response
sie_file (const std::string& name, std::string content)
{
    Response response;
    response.headers.emplace_back ("Content-Type", "application/octet-stream");
    response.headers.emplace_back ("Content-Disposition", disposition (name, false));
    response.headers.emplace_back ("Content-Security-Policy",
                                   "default-src 'none'; frame-ancestors 'none'");
    response.body = std::move (content);
    return response;
}

/* The books of a year as a SIE file, or what such a file would hold.
 * Design: docs/design/20-sie-export.md. */
Made
sie_export (const Context& context, bool file)
{
    gcse::SieExportQuery wanted;
    if (auto type {query (context, "type")}; !type.empty ())
    {
        if (type.size () != 1 || type[0] < '1' || type[0] > '4')
            return bad_query ("type", "1, 2, 3 or 4 is expected.");
        wanted.type = type[0] - '0';
    }
    wanted.year = query (context, "year");
    if (wanted.year.empty ())
        return bad_query ("year",
                          "The key of a fiscal year, or a day in one, is needed.");
    auto preliminary {yes_or_no (context, "preliminary")};
    if (!preliminary)
        return bad_query ("preliminary", "true or false is expected.");
    wanted.posted_only = !preliminary->value_or (false);
    wanted.program = "GnuCash SE";
    wanted.program_version = GCSE_VERSION;
    wanted.written_by = context.identity.user;
    return [wanted, file] (gcse::Company& company)
    {
        auto made {company.sie_export (wanted)};
        if (!made)
        {
            /* The year is what the address asks for: one that is not
             * there is not found, as with a fiscal year by its key. */
            auto error {made.error ()};
            if (error.code == "fiscal-year.not-found")
                error.field.clear ();
            return problem (error);
        }
        return file ? sie_file (made->file_name, std::move (made->bytes))
                    : json_response (200, to_json (*made));
    };
}

/* A voucher after something was done about a document on it. */
Response
with_document (const gcse::Result<gcse::Voucher>& voucher, const std::string& id,
               const std::string& document)
{
    auto response {answer_with_etag (voucher)};
    response.changed = {"documents", "documents/" + document, "vouchers",
                        "vouchers/" + id, "history"};
    return response;
}

/* The boxes of the VAT return to suggest for a company: those for the chart
 * that it has now. */
gcse::Result<const VatEntry*>
vat_suggestions (gcse::Company& company, const Config& config)
{
    auto info {company.info ()};
    if (!info)
        return std::unexpected (info.error ());
    auto entry {config.catalog ? config.catalog->vat_for_chart (chart_now (*info))
                               : nullptr};
    if (!entry)
        return std::unexpected (gcse::Error {
            "vat.suggestions-missing",
            "The server has no suggestions for the boxes of the VAT return.", ""});
    return entry;
}

/* Reads every file through and says which are not what they were. */
Response
check_answer (std::vector<gcse::DocumentFile> listed,
              std::shared_ptr<const gcse::DocumentFiles> files)
{
    Response response;
    response.later = [listed = std::move (listed), files] (Response& whole)
    {
        json::array faults;
        std::set<std::string> known;
        for (const auto& one : listed)
        {
            known.insert (one.file.sha256);
            auto checked {files->check (one.file.sha256)};
            if (checked)
                continue;
            auto fault {checked.error () == gcse::FileFault::Missing ? "missing"
                        : checked.error () == gcse::FileFault::Changed
                            ? "changed" : "unreadable"};
            for (const auto& id : one.documents)
                faults.push_back (json::object {{"document", id},
                                                {"fault", fault}});
            /* A file of the invoicing: a logotype. */
            if (one.documents.empty ())
                faults.push_back (json::object {{"file", one.file.sha256},
                                                {"fault", fault}});
        }
        whole = json_response (
            200, json::object {{"files", listed.size ()},
                               {"faults", std::move (faults)},
                               {"unknown", files->unknown (known).size ()}});
    };
    return response;
}

/* The date that stands for a fiscal year in the command layer: its
 * first day. */
gcse::Result<std::string>
year_start (gcse::Company& company, const std::string& key)
{
    auto years {company.fiscal_years ()};
    if (!years)
        return std::unexpected (years.error ());
    for (const auto& year : *years)
        if (year.key == key)
            return year.start;
    return std::unexpected (
        gcse::Error {"fiscal-year.not-found", "There is no such fiscal year.", ""});
}

const std::array<Route, 69> routes_table {{
    {"GET", "/health", "getHealth", Permission::None, false, false, false,
     nullptr},
    {"GET", "/server", "getServer", Permission::None, false, false, false,
     nullptr},
    {"GET", "/openapi.yaml", "getOpenApi", Permission::None, false, false, false,
     nullptr},

    /* Who the caller is. Answered without the engine, in prepare(). */
    {"POST", "/session/codes", "createSessionCode", Permission::Session, false,
     false, true, nullptr},
    {"POST", "/session", "createSession", Permission::None, false, false, true,
     nullptr},
    {"GET", "/session", "getSession", Permission::Session, false, false, false,
     nullptr},
    {"DELETE", "/session", "deleteSession", Permission::Session, false, false,
     false, nullptr},

    {"GET", "/companies", "listCompanies", Permission::CompanyRead, false, false,
     false,
     [] (const Context& context) -> Made
     {
         /* The one company of this book host, as the caller reaches it:
          * with the role they have here and what it lets them do. Behind
          * the gateway the list is the gateway's, of several. */
         return [role = context.identity.role] (gcse::Company& company)
         {
             auto info {company.info ()};
             if (!info)
                 return problem (info.error ());
             json::object item {{"id", info->id},
                                {"name", info->name},
                                {"state", "ready"},
                                {"role", role_name (role)}};
             if (!info->organisation_number.empty ())
                 item["organisation_number"] = info->organisation_number;
             json::array permissions;
             for (const auto& name : permission_names (role))
                 permissions.emplace_back (name);
             item["permissions"] = std::move (permissions);
             return json_response (
                 200, json::object {{"items", json::array {std::move (item)}}});
         };
     }},
    {"GET", "/companies/{company}", "getCompany", Permission::CompanyRead, false,
     false, false,
     [] (const Context&) -> Made
     {
         return [] (gcse::Company& company)
         { return answer_with_etag (company.info ()); };
     }},
    {"PATCH", "/companies/{company}", "updateCompany", Permission::CompanyWrite,
     true, false, true,
     [] (const Context& context) -> Made
     {
         auto change {read_company_change (context.request.body)};
         if (!change)
             return refuse (change.error ());
         if (change->report_layout &&
             !(context.config.catalog &&
               context.config.catalog->layout (*change->report_layout)))
             return refuse ({"report-layout.unknown",
                             "There is no such layout of the reports.",
                             "report_layout"});
         return [change = *change, etag = context.etag] (gcse::Company& company)
         {
             auto response {
                 answer_with_etag (company.update_company (change, etag))};
             response.changed = {"company", "series", "history"};
             return response;
         };
     }},

    {"GET", "/companies/{company}/series", "listSeries", Permission::CompanyRead,
     false, false, false,
     [] (const Context&) -> Made
     {
         return [] (gcse::Company& company)
         {
             auto all {company.series ()};
             if (!all)
                 return problem (all.error ());
             return json_response (200, list_json (*all));
         };
     }},
    {"POST", "/companies/{company}/series", "createSeries",
     Permission::CompanyWrite, false, true, true,
     [] (const Context& context) -> Made
     {
         auto series {read_new_series (context.request.body)};
         if (!series)
             return refuse (series.error ());
         return [series = *series] (gcse::Company& company)
         {
             auto response {answer (company.add_series (series), 201)};
             response.changed = {"series", "history"};
             return response;
         };
     }},

    /* The charts of accounts that come with the program. */
    {"GET", "/chart-templates", "listChartTemplates", Permission::AccountsRead,
     false, false, false,
     [] (const Context& context) -> Made
     {
         json::array items;
         if (context.config.catalog)
             for (const auto& chart : context.config.catalog->charts ())
             {
                 json::object item {
                     {"id", chart.source.id},
                     {"title", in_language (chart.title, context.config.language)},
                     {"begin_with", chart.to_begin_with}};
                 auto description {
                     in_language (chart.description, context.config.language)};
                 if (!description.empty ())
                     item["description"] = description;
                 items.push_back (std::move (item));
             }
         return [items = std::move (items)] (gcse::Company&)
         { return json_response (200, json::object {{"items", items}}); };
     }},
    {"POST", "/companies/{company}/chart", "loadChart", Permission::AccountsWrite,
     false, true, true,
     [] (const Context& context) -> Made
     {
         auto wanted {read_chart_request (context.request.body)};
         if (!wanted)
             return refuse (wanted.error ());
         auto chart {context.config.catalog
                     ? context.config.catalog->chart (wanted->chart_template)
                     : nullptr};
         if (!chart)
             return refuse ({"chart.template-unknown",
                             "There is no such chart of accounts to start from.",
                             "template"});
         return [source = chart->source] (gcse::Company& company)
         {
             auto loaded {company.load_chart (source)};
             auto response {answer (loaded, 201)};
             if (loaded)
                 response.changed = {"accounts", "company", "history"};
             return response;
         };
     }},

    {"GET", "/companies/{company}/accounts", "listAccounts",
     Permission::AccountsRead, false, false, false,
     [] (const Context&) -> Made
     {
         return [] (gcse::Company& company)
         {
             auto all {company.accounts ()};
             if (!all)
                 return problem (all.error ());
             return json_response (200, list_json (*all));
         };
     }},
    {"POST", "/companies/{company}/accounts", "createAccount",
     Permission::AccountsWrite, false, true, true,
     [] (const Context& context) -> Made
     {
         auto account {read_new_account (context.request.body)};
         if (!account)
             return refuse (account.error ());
         return [account = *account, base = context.company] (
                    gcse::Company& company)
         {
             auto made {company.create_account (account)};
             auto response {answer_with_etag (made, 201)};
             if (made)
             {
                 response.headers.emplace_back ("Location",
                                                base + "/accounts/" + made->id);
                 response.changed = {"accounts", "history"};
             }
             return response;
         };
     }},
    {"GET", "/companies/{company}/accounts/{account}", "getAccount",
     Permission::AccountsRead, false, false, false,
     [] (const Context& context) -> Made
     {
         return [id = context.params[1]] (gcse::Company& company)
         { return answer_with_etag (company.account (id)); };
     }},
    {"PATCH", "/companies/{company}/accounts/{account}", "updateAccount",
     Permission::AccountsWrite, true, false, true,
     [] (const Context& context) -> Made
     {
         auto change {read_account_change (context.request.body)};
         if (!change)
             return refuse (change.error ());
         return [change = *change, id = context.params[1],
                 etag = context.etag] (gcse::Company& company)
         {
             auto response {
                 answer_with_etag (company.update_account (id, change, etag))};
             response.changed = {"accounts", "accounts/" + id, "history"};
             return response;
         };
     }},
    {"DELETE", "/companies/{company}/accounts/{account}", "deleteAccount",
     Permission::AccountsWrite, true, false, false,
     [] (const Context& context) -> Made
     {
         return [id = context.params[1], etag = context.etag] (
                    gcse::Company& company)
         {
             auto response {no_content (company.delete_account (id, etag))};
             response.changed = {"accounts", "accounts/" + id, "history"};
             return response;
         };
     }},

    {"GET", "/companies/{company}/vouchers", "listVouchers",
     Permission::VouchersRead, false, false, false,
     [] (const Context& context) -> Made
     {
         gcse::VoucherQuery wanted;
         wanted.from = query (context, "from");
         wanted.to = query (context, "to");
         wanted.series = query (context, "series");
         wanted.account = query (context, "account");
         wanted.after = query (context, "after");
         auto posted {query (context, "posted")};
         if (posted == "true")
             wanted.posted = true;
         else if (posted == "false")
             wanted.posted = false;
         else if (!posted.empty ())
             return bad_query ("posted", "true or false is expected.");
         auto order {query (context, "order")};
         if (order == "desc")
             wanted.descending = true;
         else if (!order.empty () && order != "asc")
             return bad_query ("order", "asc or desc is expected.");
         wanted.text = query (context, "text");
         wanted.voucher = query (context, "voucher");
         wanted.amount = query (context, "amount");
         auto documents {yes_or_no (context, "documents")};
         if (!documents)
             return bad_query ("documents", "true or false is expected.");
         wanted.documents = *documents;
         auto sort {query (context, "sort")};
         if (sort == "entered")
             wanted.by_entry = true;
         else if (!sort.empty () && sort != "date")
             return bad_query ("sort", "date or entered is expected.");
         auto limit {limit_of (context, 100)};
         if (!limit)
             return bad_query ("limit", "A number from 1 to 1000 is expected.");
         wanted.limit = *limit;
         auto pdf {as_pdf (context)};
         if (!pdf)
             return std::unexpected (pdf.error ());
         if (*pdf)
             wanted.whole = (*pdf)->lines;
         return [wanted, pdf = *pdf] (gcse::Company& company)
         {
             auto page {company.vouchers (wanted)};
             if (!page)
                 return problem (page.error ());
             if (!pdf)
                 return json_response (200, list_json (page->items, page->next));
             return vouchers_pdf (company, *pdf, wanted, page->items);
         };
     }},
    {"POST", "/companies/{company}/vouchers", "createVoucher",
     Permission::VouchersWrite, false, true, true,
     [] (const Context& context) -> Made
     {
         auto voucher {read_new_voucher (context.request.body)};
         if (!voucher)
             return refuse (voucher.error ());
         return [voucher = *voucher, base = context.company] (
                    gcse::Company& company)
         {
             auto made {company.create_voucher (voucher)};
             auto response {answer_with_etag (made, 201)};
             if (made)
             {
                 response.headers.emplace_back ("Location",
                                                base + "/vouchers/" + made->id);
                 response.changed = {"vouchers"};
             }
             return response;
         };
     }},
    {"GET", "/companies/{company}/vouchers/{voucher}", "getVoucher",
     Permission::VouchersRead, false, false, false,
     [] (const Context& context) -> Made
     {
         return [id = context.params[1]] (gcse::Company& company)
         { return answer_with_etag (company.voucher (id)); };
     }},
    {"PUT", "/companies/{company}/vouchers/{voucher}", "replaceVoucher",
     Permission::VouchersWrite, true, false, true,
     [] (const Context& context) -> Made
     {
         auto voucher {read_new_voucher (context.request.body)};
         if (!voucher)
             return refuse (voucher.error ());
         return [voucher = *voucher, id = context.params[1],
                 etag = context.etag] (gcse::Company& company)
         {
             auto response {
                 answer_with_etag (company.update_voucher (id, voucher, etag))};
             response.changed = {"vouchers", "vouchers/" + id};
             return response;
         };
     }},
    {"DELETE", "/companies/{company}/vouchers/{voucher}", "deleteVoucher",
     Permission::VouchersWrite, true, false, false,
     [] (const Context& context) -> Made
     {
         return [id = context.params[1], etag = context.etag] (
                    gcse::Company& company)
         {
             auto response {no_content (company.delete_voucher (id, etag))};
             response.changed = {"vouchers", "vouchers/" + id};
             return response;
         };
     }},
    {"POST", "/companies/{company}/vouchers/{voucher}/correction",
     "createCorrection", Permission::PostingCorrect, false, true, true,
     [] (const Context& context) -> Made
     {
         auto wanted {read_correction_request (context.request.body)};
         if (!wanted)
             return refuse (wanted.error ());
         return [wanted = *wanted, id = context.params[1],
                 base = context.company] (gcse::Company& company)
         {
             auto made {company.correct (id, wanted)};
             auto response {answer (made, 201)};
             if (made)
             {
                 response.headers.emplace_back (
                     "Location", base + "/vouchers/" + made->correction.id);
                 response.changed = {"vouchers", "vouchers/" + id, "history"};
             }
             return response;
         };
     }},

    {"GET", "/companies/{company}/documents", "listDocuments",
     Permission::VouchersRead, false, false, false,
     [] (const Context& context) -> Made
     {
         gcse::DocumentQuery wanted;
         auto inbox {yes_or_no (context, "inbox")};
         if (!inbox)
             return bad_query ("inbox", "true or false is expected.");
         wanted.inbox = *inbox;
         wanted.text = query (context, "text");
         wanted.after = query (context, "after");
         auto order {query (context, "order")};
         if (order == "desc")
             wanted.descending = true;
         else if (!order.empty () && order != "asc")
             return bad_query ("order", "asc or desc is expected.");
         auto limit {limit_of (context, 100)};
         if (!limit)
             return bad_query ("limit", "A number from 1 to 1000 is expected.");
         wanted.limit = *limit;
         return [wanted] (gcse::Company& company)
         {
             auto page {company.documents (wanted)};
             if (!page)
                 return problem (page.error ());
             return json_response (200, list_json (page->items, page->next));
         };
     }},
    {"POST", "/companies/{company}/documents", "uploadDocument",
     Permission::VouchersWrite, false, true, false,
     [] (const Context& context) -> Made
     {
         if (!context.config.documents)
             return refuse ({"documents.unavailable",
                             "The company has no directory for documents.", ""});
         gcse::NewDocument made;
         made.name = query (context, "name");
         made.note = query (context, "note");
         if (made.note.size () > 1000)
             return bad_query ("note", "The text is too long.");
         made.voucher = query (context, "voucher");
         /* Said before the file is sent, if it can be. */
         if (gcse::clean_file_name (made.name).empty ())
             return refuse ({"document.name-missing",
                             "The document needs a name.", "name"});
         return [made, file = context.file, base = context.company] (
                    gcse::Company& company) mutable
         {
             made.file = *file;
             auto added {company.add_document (made)};
             auto response {answer_with_etag (added, 201)};
             if (added)
             {
                 response.headers.emplace_back ("Location",
                                                base + "/documents/" + added->id);
                 response.changed = {"documents", "history"};
                 if (!made.voucher.empty ())
                 {
                     response.changed.push_back ("vouchers");
                     response.changed.push_back ("vouchers/" + made.voucher);
                 }
             }
             return response;
         };
     }, true},
    {"POST", "/companies/{company}/documents/check", "checkDocuments",
     Permission::BooksVerify, false, false, false,
     [] (const Context& context) -> Made
     {
         if (!context.config.documents)
             return refuse ({"documents.unavailable",
                             "The company has no directory for documents.", ""});
         return [files = context.config.documents] (gcse::Company& company)
         {
             auto listed {company.document_list ()};
             if (!listed)
                 return problem (listed.error ());
             return check_answer (std::move (*listed), files);
         };
     }},
    {"GET", "/companies/{company}/documents/{document}", "getDocument",
     Permission::VouchersRead, false, false, false,
     [] (const Context& context) -> Made
     {
         return [id = context.params[1]] (gcse::Company& company)
         { return answer_with_etag (company.document (id)); };
     }},
    {"PATCH", "/companies/{company}/documents/{document}", "updateDocument",
     Permission::VouchersWrite, true, false, true,
     [] (const Context& context) -> Made
     {
         auto change {read_document_change (context.request.body)};
         if (!change)
             return refuse (change.error ());
         return [change = *change, id = context.params[1],
                 etag = context.etag] (gcse::Company& company)
         {
             auto response {
                 answer_with_etag (company.update_document (id, change, etag))};
             response.changed = {"documents", "documents/" + id, "history"};
             return response;
         };
     }},
    {"DELETE", "/companies/{company}/documents/{document}", "deleteDocument",
     Permission::VouchersWrite, true, false, false,
     [] (const Context& context) -> Made
     {
         return [id = context.params[1], etag = context.etag] (
                    gcse::Company& company)
         {
             auto response {no_content (company.delete_document (id, etag))};
             /* It may have been on vouchers that are not posted. */
             response.changed = {"documents", "documents/" + id, "vouchers",
                                 "history"};
             return response;
         };
     }},
    {"GET", "/companies/{company}/documents/{document}/content",
     "getDocumentContent", Permission::VouchersRead, false, false, false,
     [] (const Context& context) -> Made
     {
         auto download {yes_or_no (context, "download")};
         if (!download)
             return bad_query ("download", "true or false is expected.");
         if (!context.config.documents)
             return refuse ({"documents.unavailable",
                             "The company has no directory for documents.", ""});
         return [id = context.params[1], download = download->value_or (false),
                 files = context.config.documents] (gcse::Company& company)
         {
             auto document {company.document (id)};
             if (!document)
                 return problem (document.error ());
             return file_answer (
                 {document->sha256, document->size, document->kind, false},
                 document->name, download, files);
         };
     }},
    {"PUT", "/companies/{company}/vouchers/{voucher}/documents/{document}",
     "linkDocument", Permission::VouchersWrite, false, false, false,
     [] (const Context& context) -> Made
     {
         return [voucher = context.params[1], document = context.params[2]] (
                    gcse::Company& company)
         {
             return with_document (company.link_document (document, voucher),
                                   voucher, document);
         };
     }},
    {"DELETE", "/companies/{company}/vouchers/{voucher}/documents/{document}",
     "unlinkDocument", Permission::VouchersWrite, false, false, false,
     [] (const Context& context) -> Made
     {
         return [voucher = context.params[1], document = context.params[2]] (
                    gcse::Company& company)
         {
             return with_document (company.unlink_document (document, voucher),
                                   voucher, document);
         };
     }},
    {"POST", "/companies/{company}/vouchers/{voucher}/documents/{document}/strike",
     "strikeDocument", Permission::PostingCorrect, false, false, true,
     [] (const Context& context) -> Made
     {
         auto reason {read_strike_request (context.request.body)};
         if (!reason)
             return refuse (reason.error ());
         return [voucher = context.params[1], document = context.params[2],
                 reason = *reason] (gcse::Company& company)
         {
             return with_document (
                 company.strike_document (document, voucher, reason), voucher,
                 document);
         };
     }},

    {"GET", "/companies/{company}/voucher-templates", "listVoucherTemplates",
     Permission::VouchersRead, false, false, false,
     [] (const Context&) -> Made
     {
         return [] (gcse::Company& company)
         {
             auto all {company.templates ()};
             if (!all)
                 return problem (all.error ());
             return json_response (200, list_json (*all));
         };
     }},
    {"POST", "/companies/{company}/voucher-templates", "createVoucherTemplate",
     Permission::TemplatesWrite, false, true, true,
     [] (const Context& context) -> Made
     {
         auto wanted {read_new_voucher_template (context.request.body)};
         if (!wanted)
             return refuse (wanted.error ());
         return [wanted = *wanted, base = context.company] (
                    gcse::Company& company)
         {
             auto made {company.create_template (wanted)};
             auto response {answer_with_etag (made, 201)};
             if (made)
             {
                 response.headers.emplace_back (
                     "Location", base + "/voucher-templates/" + made->id);
                 response.changed = {"voucher-templates", "history"};
             }
             return response;
         };
     }},
    {"GET", "/companies/{company}/voucher-templates/{template}",
     "getVoucherTemplate", Permission::VouchersRead, false, false, false,
     [] (const Context& context) -> Made
     {
         return [id = context.params[1]] (gcse::Company& company)
         { return answer_with_etag (company.voucher_template (id)); };
     }},
    {"PUT", "/companies/{company}/voucher-templates/{template}",
     "replaceVoucherTemplate", Permission::TemplatesWrite, true, false, true,
     [] (const Context& context) -> Made
     {
         auto wanted {read_new_voucher_template (context.request.body)};
         if (!wanted)
             return refuse (wanted.error ());
         return [wanted = *wanted, id = context.params[1],
                 etag = context.etag] (gcse::Company& company)
         {
             auto response {
                 answer_with_etag (company.update_template (id, wanted, etag))};
             response.changed = {"voucher-templates", "voucher-templates/" + id,
                                 "history"};
             return response;
         };
     }},
    {"DELETE", "/companies/{company}/voucher-templates/{template}",
     "deleteVoucherTemplate", Permission::TemplatesWrite, true, false, false,
     [] (const Context& context) -> Made
     {
         return [id = context.params[1], etag = context.etag] (
                    gcse::Company& company)
         {
             auto response {no_content (company.delete_template (id, etag))};
             response.changed = {"voucher-templates", "voucher-templates/" + id,
                                 "history"};
             return response;
         };
     }},

    {"GET", "/companies/{company}/lock", "getLock", Permission::CompanyRead,
     false, false, false,
     [] (const Context&) -> Made
     {
         return [] (gcse::Company& company)
         {
             auto info {company.info ()};
             auto overdue {company.overdue ()};
             if (!info)
                 return problem (info.error ());
             if (!overdue)
                 return problem (overdue.error ());
             json::object body {{"overdue", to_json (*overdue)}};
             if (!info->lock_date.empty ())
                 body["lock_date"] = info->lock_date;
             return json_response (200, body);
         };
     }},
    {"POST", "/companies/{company}/lock", "lock", Permission::PostingLock, false,
     false, true,
     [] (const Context& context) -> Made
     {
         auto wanted {read_lock_request (context.request.body)};
         if (!wanted)
             return refuse (wanted.error ());
         return [wanted = *wanted, &config = context.config] (
                    gcse::Company& company)
         {
             auto locked {company.lock_through (wanted.date, wanted.plan_etag)};
             auto response {answer (locked)};
             response.changed = {"lock", "company", "vouchers", "fiscal-years",
                                 "history"};
             if (locked && keep_documentation_when_posted (company, config))
                 response.changed.push_back ("system-documentation");
             return response;
         };
     }},
    {"GET", "/companies/{company}/lock/plan", "getLockPlan",
     Permission::PostingLock, false, false, false,
     [] (const Context& context) -> Made
     {
         auto date {query (context, "date")};
         if (date.empty ())
             return bad_query ("date", "The date to post through is needed.");
         return [date] (gcse::Company& company)
         { return answer (company.plan_lock (date)); };
     }},

    {"GET", "/companies/{company}/fiscal-years", "listFiscalYears",
     Permission::FiscalYearsRead, false, false, false,
     [] (const Context&) -> Made
     {
         return [] (gcse::Company& company)
         {
             auto all {company.fiscal_years ()};
             if (!all)
                 return problem (all.error ());
             return json_response (200, list_json (*all));
         };
     }},
    {"POST", "/companies/{company}/fiscal-years", "createFiscalYear",
     Permission::FiscalYearsWrite, false, true, true,
     [] (const Context& context) -> Made
     {
         auto wanted {read_new_fiscal_year (context.request.body)};
         if (!wanted)
             return refuse (wanted.error ());
         return [wanted = *wanted] (gcse::Company& company)
         {
             auto response {answer (
                 company.define_fiscal_year (wanted.start, wanted.end), 201)};
             response.changed = {"fiscal-years", "history"};
             return response;
         };
     }},
    {"POST", "/companies/{company}/fiscal-years/{year}/close", "closeFiscalYear",
     Permission::FiscalYearsWrite, false, false, false,
     [] (const Context& context) -> Made
     {
         return [key = context.params[1], &config = context.config] (
                    gcse::Company& company)
         {
             auto start {year_start (company, key)};
             if (!start)
                 return problem (start.error ());
             auto closed {company.close_fiscal_year (*start)};
             auto response {answer (closed)};
             response.changed = {"lock", "company", "vouchers", "fiscal-years",
                                 "history"};
             if (closed && keep_documentation_of_closed_year (company, config))
                 response.changed.push_back ("system-documentation");
             return response;
         };
     }},
    {"POST", "/companies/{company}/fiscal-years/{year}/result-voucher",
     "createResultVoucher", Permission::FiscalYearsWrite, false, true, true,
     [] (const Context& context) -> Made
     {
         auto wanted {read_result_voucher_request (context.request.body)};
         if (!wanted)
             return refuse (wanted.error ());
         return [wanted = *wanted, key = context.params[1],
                 base = context.company] (gcse::Company& company)
         {
             auto start {year_start (company, key)};
             if (!start)
                 return problem (start.error ());
             auto made {company.result_voucher (*start, wanted.result_account,
                                                wanted.equity_account,
                                                wanted.text)};
             auto response {answer_with_etag (made, 201)};
             if (made)
             {
                 response.headers.emplace_back ("Location",
                                                base + "/vouchers/" + made->id);
                 response.changed = {"vouchers"};
             }
             return response;
         };
     }},

    {"GET", "/companies/{company}/history", "listHistory",
     Permission::HistoryRead, false, false, false,
     [] (const Context& context) -> Made
     {
         auto limit {limit_of (context, 100)};
         if (!limit)
             return bad_query ("limit", "A number from 1 to 1000 is expected.");
         auto order {query (context, "order")};
         if (!order.empty () && order != "asc" && order != "desc")
             return bad_query ("order", "asc or desc is expected.");
         return [limit = *limit, after = query (context, "after"),
                 descending = order == "desc"] (gcse::Company& company)
         {
             auto page {company.history (limit, after, descending)};
             if (!page)
                 return problem (page.error ());
             return json_response (200, list_json (page->items, page->next));
         };
     }},
    {"POST", "/companies/{company}/verify", "verify", Permission::BooksVerify,
     false, false, false,
     [] (const Context&) -> Made
     {
         return [] (gcse::Company& company)
         {
             auto issues {company.verify ()};
             if (!issues)
                 return problem (issues.error ());
             json::array found;
             for (const auto& issue : *issues)
                 found.push_back (to_json (issue));
             auto response {json_response (
                 200, json::object {{"issues", std::move (found)}})};
             if (!issues->empty ())
                 response.changed = {"history"};
             return response;
         };
     }},

    {"GET", "/companies/{company}/reports/trial-balance", "getTrialBalance",
     Permission::ReportsRead, false, false, false,
     [] (const Context& context) -> Made
     {
         auto from {query (context, "from")};
         auto to {query (context, "to")};
         if (from.empty ())
             return bad_query ("from", "The first date is needed.");
         if (to.empty ())
             return bad_query ("to", "The last date is needed.");
         auto posted {posted_only (context)};
         if (!posted)
             return bad_query ("posted", "true or false is expected.");
         auto pdf {as_pdf (context)};
         if (!pdf)
             return std::unexpected (pdf.error ());
         return [from, to, posted = *posted, pdf = *pdf] (gcse::Company& company)
         {
             auto report {company.trial_balance (from, to, posted)};
             if (!pdf || !report)
                 return answer (report);
             return pdf_answer (company, *pdf,
                                {"trial-balance", "trial-balance", "", from, to},
                                to_json (*report), {{"posted_only", posted}});
         };
     }},
    {"GET", "/companies/{company}/reports/ledger", "getLedger",
     Permission::ReportsRead, false, false, false,
     [] (const Context& context) -> Made
     {
         gcse::LedgerQuery wanted;
         wanted.account = query (context, "account");
         wanted.from = query (context, "from");
         wanted.to = query (context, "to");
         wanted.after = query (context, "after");
         if (wanted.account.empty ())
             return bad_query ("account", "The account is needed.");
         if (wanted.from.empty ())
             return bad_query ("from", "The first date is needed.");
         if (wanted.to.empty ())
             return bad_query ("to", "The last date is needed.");
         auto limit {limit_of (context, 500)};
         if (!limit)
             return bad_query ("limit", "A number from 1 to 1000 is expected.");
         wanted.limit = *limit;
         auto posted {posted_only (context)};
         if (!posted)
             return bad_query ("posted", "true or false is expected.");
         wanted.posted_only = *posted;
         auto pdf {as_pdf (context)};
         if (!pdf)
             return std::unexpected (pdf.error ());
         if (*pdf)
             wanted.whole = (*pdf)->lines;
         return [wanted, pdf = *pdf] (gcse::Company& company)
         {
             auto report {company.ledger (wanted)};
             if (!pdf || !report)
                 return answer (report);
             return pdf_answer (company, *pdf,
                                {"ledger", "ledger", report->account.number,
                                 wanted.from, wanted.to},
                                to_json (*report),
                                {{"posted_only", wanted.posted_only}});
         };
     }},
    {"GET", "/companies/{company}/reports/general-ledger", "getGeneralLedger",
     Permission::ReportsRead, false, false, false,
     [] (const Context& context) -> Made
     {
         gcse::GeneralLedgerQuery wanted;
         wanted.from = query (context, "from");
         wanted.to = query (context, "to");
         wanted.after = query (context, "after");
         if (wanted.from.empty ())
             return bad_query ("from", "The first date is needed.");
         if (wanted.to.empty ())
             return bad_query ("to", "The last date is needed.");
         auto limit {limit_of (context, 500)};
         if (!limit)
             return bad_query ("limit", "A number from 1 to 1000 is expected.");
         wanted.limit = *limit;
         auto posted {posted_only (context)};
         if (!posted)
             return bad_query ("posted", "true or false is expected.");
         wanted.posted_only = *posted;
         auto pdf {as_pdf (context)};
         if (!pdf)
             return std::unexpected (pdf.error ());
         if (*pdf)
             wanted.whole = (*pdf)->lines;
         return [wanted, pdf = *pdf] (gcse::Company& company)
         {
             auto report {company.general_ledger (wanted)};
             if (!pdf || !report)
                 return answer (report);
             return pdf_answer (company, *pdf,
                                {"ledger", "ledger", "", wanted.from, wanted.to},
                                to_json (*report),
                                {{"posted_only", wanted.posted_only}});
         };
     }},

    {"GET", "/companies/{company}/reports/balance", "getBalanceReport",
     Permission::ReportsRead, false, false, false,
     [] (const Context& context) -> Made { return statement (context, true); }},
    {"GET", "/companies/{company}/reports/result", "getResultReport",
     Permission::ReportsRead, false, false, false,
     [] (const Context& context) -> Made { return statement (context, false); }},
    /* The layouts that the reports can be made with. */
    {"GET", "/report-layouts", "listReportLayouts", Permission::ReportsRead,
     false, false, false,
     [] (const Context& context) -> Made
     {
         json::array items;
         if (context.config.catalog)
             for (const auto& entry : context.config.catalog->layouts ())
                 items.push_back (json::object {
                     {"id", entry.layout.id},
                     {"title", in_language (entry.title, context.config.language)}});
         return [items = std::move (items)] (gcse::Company&)
         { return json_response (200, json::object {{"items", items}}); };
     }},

    /* SIE. Design: docs/design/14-sie-import.md. */
    {"POST", "/companies/{company}/sie/check", "checkSieFile",
     Permission::PostingLock, false, false, false,
     [] (const Context& context) -> Made
     {
         auto choices {sie_choices (context)};
         if (!choices)
             return std::unexpected (std::move (choices.error ()));
         return [choices = *choices, file = context.file,
                 files = context.config.documents,
                 catalog = context.config.catalog] (gcse::Company& company)
         {
             auto bytes {files->read (file->sha256)};
             auto chart {chart_for_sie (company, catalog)};
             if (!bytes)
                 return problem (gcse::Error {
                     "document.file-unreadable", "The file cannot be read.", ""});
             if (!chart)
                 return problem (chart_missing);
             return answer (company.check_sie (*bytes, choices, *chart));
         };
     }, true},
    {"GET", "/companies/{company}/sie/imports", "listSieImports",
     Permission::VouchersRead, false, false, false,
     [] (const Context&) -> Made
     {
         return [] (gcse::Company& company)
         {
             auto all {company.sie_imports ()};
             if (!all)
                 return problem (all.error ());
             return json_response (200, list_json (*all));
         };
     }},
    {"POST", "/companies/{company}/sie/imports", "importSieFile",
     Permission::PostingLock, false, true, false,
     [] (const Context& context) -> Made
     {
         auto choices {sie_choices (context)};
         if (!choices)
             return std::unexpected (std::move (choices.error ()));
         auto confirmed {yes_or_no (context, "confirmed")};
         if (!confirmed)
             return bad_query ("confirmed", "true or false is expected.");
         auto etag {query (context, "plan_etag")};
         if (etag.empty ())
             return bad_query ("plan_etag",
                               "The etag of the check of the file is needed.");
         gcse::NewDocument made;
         made.name = query (context, "name");
         if (gcse::clean_file_name (made.name).empty ())
             return refuse ({"document.name-missing",
                             "The document needs a name.", "name"});
         return [made, choices = *choices, confirmed = confirmed->value_or (false),
                 file = context.file, etag, catalog = context.config.catalog,
                 &config = context.config] (gcse::Company& company) mutable
         {
             auto chart {chart_for_sie (company, catalog)};
             if (!chart)
                 return problem (chart_missing);
             made.file = *file;
             auto imported {
                 company.import_sie (made, choices, *chart, etag, confirmed)};
             auto response {answer (imported, 201)};
             if (imported)
             {
                 response.changed = {"company", "accounts", "vouchers", "documents",
                                     "series", "fiscal-years", "lock", "vat",
                                     "history", "sie"};
                 /* A move from another program has posted its vouchers. */
                 auto info {company.info ()};
                 if (info && !info->lock_date.empty () &&
                     keep_documentation_when_posted (company, config))
                     response.changed.push_back ("system-documentation");
             }
             return response;
         };
     }, true},
    /* What the books are as a file. Design: docs/design/20-sie-export.md. */
    {"GET", "/companies/{company}/sie/export", "getSieExport",
     Permission::ReportsRead, false, false, false,
     [] (const Context& context) -> Made { return sie_export (context, false); }},
    {"GET", "/companies/{company}/sie/export/file", "getSieExportFile",
     Permission::ReportsRead, false, false, false,
     [] (const Context& context) -> Made { return sie_export (context, true); }},

    /* VAT. Design: docs/design/13-vat.md. */
    {"GET", "/companies/{company}/vat/boxes", "listVatBoxes",
     Permission::AccountsRead, false, false, false,
     [] (const Context& context) -> Made
     {
         json::array items;
         bool english {context.config.language == "en"};
         for (const auto& box : gcse::vat::boxes ())
             items.push_back (json::object {
                 {"number", box.number},
                 {"section", box.section},
                 {"title", english ? box.title_en : box.title_sv},
                 {"for_accounts", gcse::vat::is_account_box (box.number)}});
         return [items = std::move (items)] (gcse::Company&)
         { return json_response (200, json::object {{"items", items}}); };
     }},
    {"GET", "/companies/{company}/vat/suggestions", "listVatSuggestions",
     Permission::AccountsRead, false, false, false,
     [] (const Context& context) -> Made
     {
         return [&config = context.config] (gcse::Company& company)
         {
             auto from {vat_suggestions (company, config)};
             if (!from)
                 return problem (from.error ());
             auto found {company.vat_box_suggestions ((*from)->suggestions)};
             if (!found)
                 return problem (found.error ());
             auto body {list_json (found->items)};
             json::array left_out;
             for (const auto& one : (*from)->left_out)
                 left_out.push_back (json::object {
                     {"accounts", json::array (one.accounts.begin (),
                                               one.accounts.end ())},
                     {"why", in_language (one.why, config.language)}});
             body["left_out"] = std::move (left_out);
             body["title"] = in_language ((*from)->title, config.language);
             body["etag"] = found->etag;
             return json_response (200, body);
         };
     }},
    {"POST", "/companies/{company}/vat/suggestions", "acceptVatSuggestions",
     Permission::AccountsWrite, false, false, true,
     [] (const Context& context) -> Made
     {
         auto wanted {read_vat_boxes_request (context.request.body)};
         if (!wanted)
             return refuse (wanted.error ());
         return [wanted = *wanted, &config = context.config] (
                    gcse::Company& company)
         {
             auto from {vat_suggestions (company, config)};
             if (!from)
                 return problem (from.error ());
             auto changed {company.accept_vat_boxes (
                 (*from)->suggestions, wanted.accounts, wanted.etag)};
             if (!changed)
                 return problem (changed.error ());
             auto response {
                 json_response (200, json::object {{"changed", *changed}})};
             response.changed = {"accounts", "vat", "history"};
             return response;
         };
     }},
    {"GET", "/companies/{company}/vat/periods", "listVatPeriods",
     Permission::ReportsRead, false, false, false,
     [] (const Context&) -> Made
     {
         return [] (gcse::Company& company)
         {
             auto all {company.vat_periods ()};
             if (!all)
                 return problem (all.error ());
             return json_response (200, list_json (*all));
         };
     }},
    {"GET", "/companies/{company}/vat/periods/{period}", "getVatReport",
     Permission::ReportsRead, false, false, false,
     [] (const Context& context) -> Made
     {
         auto posted {posted_only (context)};
         if (!posted)
             return bad_query ("posted", "true or false is expected.");
         auto pdf {as_pdf (context, true)};
         if (!pdf)
             return std::unexpected (pdf.error ());
         return [key = context.params[1], posted = *posted, pdf = *pdf] (
                    gcse::Company& company)
         {
             auto report {company.vat_report (key, posted)};
             if (!pdf || !report)
                 return answer (report);
             /* When each return was made, by the clock of the company. */
             auto told {to_json (*report)};
             if (auto returns {told.at ("period").as_object ().if_contains ("returns")})
                 for (size_t index = 0; index < report->period.returns.size (); ++index)
                     returns->as_array ().at (index).as_object ()["made_local"] =
                         local_minute (report->period.returns[index].made);
             return pdf_answer (company, *pdf,
                                {"vat", "vat", "", report->period.start,
                                 report->period.end},
                                std::move (told), {{"accounts", pdf->accounts}});
         };
     }},
    {"POST", "/companies/{company}/vat/periods/{period}/returns",
     "createVatReturn", Permission::PostingLock, false, true, true,
     [] (const Context& context) -> Made
     {
         auto wanted {read_vat_return_request (context.request.body)};
         if (!wanted)
             return refuse (wanted.error ());
         return [wanted = *wanted, key = context.params[1],
                 &config = context.config] (gcse::Company& company)
         {
             auto filed {company.file_vat_return (key, wanted.plan_etag,
                                                  wanted.without_transfer)};
             auto response {answer (filed, 201)};
             response.changed = {"vat", "lock", "company", "vouchers",
                                 "fiscal-years", "history"};
             if (filed && keep_documentation_when_posted (company, config))
                 response.changed.push_back ("system-documentation");
             return response;
         };
     }},
    {"GET", "/companies/{company}/vat/periods/{period}/file", "getVatFile",
     Permission::ReportsRead, false, false, false,
     [] (const Context& context) -> Made
     {
         /* The number of a return that was made; without it a draft. */
         auto text {query (context, "return")};
         int number = 0;
         if (!text.empty ())
         {
             auto [end, failed] {std::from_chars (
                 text.data (), text.data () + text.size (), number)};
             if (failed != std::errc {} || end != text.data () + text.size () ||
                 number < 1)
                 return bad_query ("return", "The number of a return is expected.");
         }
         return [key = context.params[1], number] (gcse::Company& company)
         {
             auto file {company.vat_file (key, number)};
             return file ? xml_file (file->name, file->content)
                         : problem (file.error ());
         };
     }},

    {"GET", "/companies/{company}/events", "streamEvents",
     Permission::EventsRead, false, false, false, nullptr},
    {"PUT", "/companies/{company}/presence/{client}", "setPresence",
     Permission::EventsRead, false, false, true, nullptr},
}};

/* These, and those of the invoicing, the bank, the tax forms and the
 * editions of the chart. */
const std::vector<Route>&
all_routes ()
{
    static const auto all {[]
    {
        std::vector<Route> routes {routes_table.begin (), routes_table.end ()};
        auto more {invoicing_routes ()};
        routes.insert (routes.end (), more.begin (), more.end ());
        auto bank {bank_routes ()};
        routes.insert (routes.end (), bank.begin (), bank.end ());
        auto tax_forms {tax_form_routes ()};
        routes.insert (routes.end (), tax_forms.begin (), tax_forms.end ());
        auto editions {chart_edition_routes ()};
        routes.insert (routes.end (), editions.begin (), editions.end ());
        auto documentation {system_documentation_routes ()};
        routes.insert (routes.end (), documentation.begin (), documentation.end ());
        return routes;
    } ()};
    return all;
}

const std::string api_root {"/api/v1"};

/* The parts between the slashes; a slash at the end leaves an empty
 * part there, so that "/accounts/" is not "/accounts". */
std::vector<std::string>
split_path (const std::string& path)
{
    std::vector<std::string> parts;
    size_t start = 0;
    while (true)
    {
        auto slash {path.find ('/', start)};
        parts.push_back (path.substr (start, slash - start));
        if (slash == std::string::npos)
            break;
        start = slash + 1;
    }
    return parts;
}

/* Whether the path is one of the route's, and its parameters if so. */
std::optional<std::vector<std::string>>
match (const Route& route, const std::vector<std::string>& path)
{
    auto pattern {split_path (route.path)};
    if (pattern.size () != path.size ())
        return std::nullopt;
    std::vector<std::string> params;
    for (size_t i = 0; i < pattern.size (); ++i)
    {
        if (!pattern[i].empty () && pattern[i].front () == '{')
        {
            auto value {url_decode (path[i])};
            if (!value || value->empty () || value->size () > 64)
                return std::nullopt;
            params.push_back (*value);
        }
        else if (pattern[i] != path[i])
            return std::nullopt;
    }
    return params;
}

bool
is_json (const std::string* content_type)
{
    return content_type &&
        (*content_type == "application/json" ||
         content_type->rfind ("application/json;", 0) == 0);
}

void
finish (Response& response, const std::string& request_id)
{
    finish_response (response, request_id);
}

/* The cookie that names a browser's session. The port is in its name
 * since cookies do not tell ports apart: two book hosts on one machine
 * would otherwise write over each other's. */
std::string
cookie_name (const Config& config)
{
    auto colon {config.authority.rfind (':')};
    return "gcse_session_" +
        (colon == std::string::npos ? std::string {}
                                    : config.authority.substr (colon + 1));
}

std::string
session_cookie (const Config& config, const std::string& id)
{
    /* Not for scripts to read, not sent along from other sites, and of
     * no use outside the API. Without Max-Age it ends with the browser. */
    return cookie_name (config) + "=" + id +
        "; Path=/api; HttpOnly; SameSite=Strict" + (id.empty () ? "; Max-Age=0" : "");
}

const char*
login_name (Login login)
{
    switch (login)
    {
    case Login::Gateway: return "gateway";
    case Login::Token: return "token";
    case Login::Browser: return "browser";
    }
    return "token";
}

/* Who the caller is and what they may do, for the client to show the
 * right things; the server decides for itself with every request. */
json::object
session_json (const Identity& identity, const std::string& csrf)
{
    /* What the caller may do in the company is said with the company
     * (listCompanies). What is said here is what belongs to no company,
     * and a book host has nothing of that: users and companies are the
     * gateway's. */
    json::object session {{"user", identity.user},
                          {"display_name", identity.user},
                          {"login", login_name (identity.login)},
                          {"permissions", json::array {}}};
    if (!csrf.empty ())
        session["csrf_token"] = csrf;
    return session;
}

Prepared
immediately (Response response, const std::string& request_id, bool head)
{
    Prepared prepared;
    finish (response, request_id);
    prepared.response = std::move (response);
    prepared.identity.request_id = request_id;
    prepared.head = head;
    return prepared;
}

} // namespace

/* --- The application -------------------------------------------------- */

App::App (Config config, Sessions::Clock clock)
    : m_config {std::move (config)}, m_sessions {std::move (clock)}
{
}

void
App::set_company (const std::string& id)
{
    std::lock_guard lock {m_state};
    m_company = id;
    m_ready = true;
}

void
App::set_broken ()
{
    std::lock_guard lock {m_state};
    m_broken = true;
}

bool
App::broken () const
{
    std::lock_guard lock {m_state};
    return m_broken;
}

std::vector<RouteInfo>
App::routes ()
{
    std::vector<RouteInfo> result;
    for (const auto& route : all_routes ())
        result.push_back ({route.method, route.path, route.operation,
                           permission_name (route.permission), route.if_match,
                           route.idempotency_key});
    return result;
}

Prepared
App::prepare (const Request& request) const
{
    std::string company;
    bool ready = false;
    bool is_broken = false;
    {
        std::lock_guard lock {m_state};
        company = m_company;
        ready = m_ready;
        is_broken = m_broken;
    }

    /* The request's own id is only believed from the gateway. */
    std::string request_id;
    if (request.local_socket && m_config.trust_headers)
        if (auto given {request.header ("x-gcse-request-id")};
            given && valid_request_id (*given))
            request_id = *given;
    if (request_id.empty ())
        request_id = random_hex (8);

    bool head {request.method == "HEAD"};
    auto method {head ? std::string {"GET"} : request.method};
    auto fail {[&] (int status, const char* code, const char* detail,
                    const char* field = "")
               {
                   return immediately (
                       problem (status, code, detail, field, request_id),
                       request_id, head);
               }};

    /* Which transport says who the caller is; the two are never mixed. */
    bool trusted {request.local_socket && m_config.trust_headers};
    if (!trusted)
    {
        for (auto name : {"x-gcse-user", "x-gcse-user-name", "x-gcse-role",
                          "x-gcse-request-id"})
            if (request.header (name))
                return fail (400, "request.invalid",
                             "Headers that name the caller are only taken from "
                             "the gateway.");
        if (!request.local_socket)
        {
            /* A page somewhere else must not reach the book host through
             * the user's browser: the request has to be addressed to the
             * book host by its own address, and come from nowhere else. */
            auto host {request.header ("host")};
            auto port {m_config.authority.substr (
                std::min (m_config.authority.size (),
                          m_config.authority.rfind (':')))};
            if (!host || (*host != m_config.authority &&
                          *host != "localhost" + port))
                return fail (400, "request.host",
                             "The request is not addressed to this server.");
            if (auto origin {request.header ("origin")};
                origin && *origin != "http://" + m_config.authority &&
                *origin != "http://localhost" + port)
                return fail (403, "request.origin",
                             "Requests from other sites are not taken.");
        }
    }

    /* A browser gets a session only from a book host that serves one on
     * its own, over TCP. */
    bool browsers {m_config.web_sessions && !request.local_socket &&
                   !m_config.trust_headers};

    /* Outside the API are the files of the web client, for anyone who
     * can reach the server: they hold no secrets. What is under /api is
     * the API and never the client, also when there is nothing there. */
    if (request.path != "/api" && request.path.rfind ("/api/", 0) != 0)
    {
        if (!m_config.web || request.local_socket)
            return fail (404, "not-found", "There is nothing at this address.");
        if (method != "GET")
        {
            auto response {problem (405, "method.not-allowed",
                                    "The files of the web client are only read.",
                                    "", request_id)};
            response.headers.emplace_back ("Allow", "GET, HEAD");
            return immediately (std::move (response), request_id, head);
        }
        return immediately (
            m_config.web->get (request.path,
                               etag_in (request.header ("if-none-match"))),
            request_id, head);
    }
    if (request.path.compare (0, api_root.size (), api_root) != 0)
        return fail (404, "not-found", "There is nothing at this address.");
    /* A browser says where a request comes from. The API is asked by the
     * book host's own page or by a program that is no browser (which
     * says nothing); a page of another site is refused before anything
     * is said about who is logged in. */
    if (auto site {request.header ("sec-fetch-site")};
        !request.local_socket && site && *site != "same-origin" &&
        *site != "none")
        return fail (403, "request.origin",
                     "Requests from other sites are not taken.");
    auto path {split_path (request.path.substr (api_root.size ()))};

    const Route* route = nullptr;
    std::vector<std::string> params;
    std::string allowed;
    for (const auto& candidate : all_routes ())
    {
        auto matched {match (candidate, path)};
        if (!matched)
            continue;
        if (!allowed.empty ())
            allowed += ", ";
        allowed += candidate.method;
        if (method == candidate.method)
        {
            route = &candidate;
            params = *matched;
        }
    }
    if (allowed.empty ())
        return fail (404, "not-found", "There is nothing at this address.");
    if (allowed.find ("GET") != std::string::npos)
        allowed += ", HEAD";
    allowed += ", OPTIONS";
    if (method == "OPTIONS")
    {
        Response response;
        response.status = 204;
        response.headers.emplace_back ("Allow", allowed);
        return immediately (std::move (response), request_id, false);
    }
    if (!route)
    {
        auto response {problem (405, "method.not-allowed",
                                "The method is not one that this address takes.",
                                "", request_id)};
        response.headers.emplace_back ("Allow", allowed);
        return immediately (std::move (response), request_id, head);
    }

    /* The server's own information, for anyone who can reach it. */
    if (route->permission == Permission::None)
    {
        std::string operation {route->operation};
        if (operation == "getHealth")
            return immediately (
                json_response (200, json::object {
                    {"status", is_broken ? "reload-required"
                                         : ready ? "ok" : "loading"}}),
                request_id, head);
        if (operation == "createSession")
        {
            /* A one-time code for a session. The page that asks is the
             * book host's own: no other site logs a browser in here. */
            if (!browsers)
                return fail (404, "session.unavailable",
                             "This book host takes no browser sessions.");
            if (!request.header ("origin"))
                return fail (403, "request.origin",
                             "A browser says where its request comes from.");
            if (!is_json (request.header ("content-type")))
                return fail (415, "request.media-type",
                             "Content-Type: application/json is needed.");
            auto wanted {read_session_request (request.body)};
            if (!wanted)
                return immediately (problem (wanted.error (), request_id),
                                    request_id, head);
            /* Users and their passwords are the gateway's. */
            if (wanted->code.empty ())
                return fail (404, "session.unavailable",
                             "This book host signs a browser in with a one-time "
                             "code, not with a password.");
            auto session {m_sessions.redeem (wanted->code)};
            if (!session)
                return fail (401, "session.code-invalid",
                             "The code is not one that can be used (any more).");
            Identity who {m_config.user, "", m_config.role, Login::Browser, request_id,
                          ""};
            auto response {json_response (201, session_json (who, session->csrf))};
            response.headers.emplace_back ("Set-Cookie",
                                           session_cookie (m_config, session->id));
            return immediately (std::move (response), request_id, head);
        }
        if (operation == "getServer")
            return immediately (
                json_response (200, json::object {
                    {"name", "GnuCash SE"},
                    {"version", GCSE_VERSION},
                    {"license", "AGPL-3.0-or-later"},
                    {"source", m_config.source_url},
                    {"max_document_size", m_config.max_document},
                    {"pdf", m_config.pdf != nullptr},
                    {"sign_in", browsers ? json::array {"code"} : json::array {}}}),
                request_id, head);
        std::ifstream file {m_config.openapi_file, std::ios::binary};
        if (!file)
            return fail (404, "not-found", "The description is not installed.");
        Response response;
        response.headers.emplace_back ("Content-Type", "application/yaml");
        response.body.assign (std::istreambuf_iterator<char> {file}, {});
        return immediately (std::move (response), request_id, head);
    }

    /* Who is it? One way of saying so in each request. */
    Identity identity;
    identity.request_id = request_id;
    std::optional<Sessions::Session> session;
    auto cookie {browsers ? cookie_value (request, cookie_name (m_config))
                          : std::nullopt};
    if (trusted)
    {
        auto user {request.header ("x-gcse-user")};
        auto role {request.header ("x-gcse-role")};
        auto parsed {role ? parse_role (*role) : std::nullopt};
        if (!user || user->empty () || user->size () > 200 || !parsed)
            return fail (401, "auth.required",
                         "The gateway did not say who the caller is.");
        identity.user = *user;
        identity.role = *parsed;
        identity.login = Login::Gateway;
        /* What the user is called, for others to read: percent-encoded,
         * since a header is not for every character. One that cannot be
         * read is no name. */
        if (auto called {request.header ("x-gcse-user-name")})
            if (auto name {url_decode (*called)};
                name && name->size () <= 200 &&
                std::none_of (name->begin (), name->end (), [] (unsigned char c)
                              { return c < ' ' || c == 127; }))
                identity.name = *name;
    }
    else if (auto authorization {request.header ("authorization")})
    {
        if (cookie)
            return fail (400, "request.invalid",
                         "A token and a session cookie in one request are not "
                         "taken.");
        const std::string scheme {"Bearer "};
        if (authorization->compare (0, scheme.size (), scheme) != 0 ||
            !same_secret (authorization->substr (scheme.size ()), m_config.token))
            return fail (401, "auth.required", "A valid token is needed.");
        identity.user = m_config.user;
        identity.role = m_config.role;
        identity.login = Login::Token;
    }
    else if (cookie)
    {
        session = m_sessions.find (*cookie);
        if (!session)
            return fail (401, "session.ended", "The session has ended.");
        if (method != "GET")
        {
            /* A browser sends the cookie with whatever a page asks of
             * this address, also a page of another program on this
             * machine. So a change has to come from the book host's own
             * page (another origin was refused above), and carry the
             * value that only that page can have read. */
            auto site {request.header ("sec-fetch-site")};
            if (!request.header ("origin") || (site && *site != "same-origin"))
                return fail (403, "request.origin",
                             "A change from a browser comes from the book "
                             "host's own page.");
            auto csrf {request.header ("x-gcse-csrf")};
            if (!csrf || !same_secret (*csrf, session->csrf))
                return fail (403, "session.csrf",
                             "X-GCSE-CSRF with the session's value is needed.");
        }
        identity.user = m_config.user;
        identity.role = m_config.role;
        identity.login = Login::Browser;
    }
    else
        return fail (401, "auth.required", "A valid token is needed.");
    if (!role_has (identity.role, route->permission))
        return fail (403, "auth.forbidden",
                     "The caller's role does not allow this.");
    /* Which of the caller's windows it is: said by the window, and
     * believed only as far as telling the caller's own windows apart. */
    if (auto client {request.header ("x-gcse-client")})
    {
        if (!valid_client (*client))
            return fail (400, "request.invalid",
                         "X-GCSE-Client is 8 to 64 letters, digits, - and _.",
                         "X-GCSE-Client");
        identity.client = *client;
    }

    /* The session itself: answered here, also while the company is
     * being loaded, so that a client has something to show at once. */
    if (route->permission == Permission::Session)
    {
        std::string operation {route->operation};
        if (operation == "getSession")
            return immediately (
                json_response (200, session_json (identity,
                                                  session ? session->csrf : "")),
                request_id, head);
        if (operation == "deleteSession")
        {
            Response response;
            response.status = 204;
            if (session)
            {
                m_sessions.end (session->id);
                response.headers.emplace_back ("Set-Cookie",
                                               session_cookie (m_config, ""));
            }
            return immediately (std::move (response), request_id, head);
        }
        /* A code for a browser, for the one who holds the token. */
        if (!browsers)
            return fail (404, "session.unavailable",
                         "This book host takes no browser sessions.");
        if (identity.login != Login::Token)
            return fail (403, "auth.forbidden",
                         "Only the holder of the token asks for a code.");
        SessionCodeRequest wanted;
        if (!request.body.empty ())
        {
            if (!is_json (request.header ("content-type")))
                return fail (415, "request.media-type",
                             "Content-Type: application/json is needed.");
            auto read {read_session_code_request (request.body)};
            if (!read)
                return immediately (problem (read.error (), request_id),
                                    request_id, head);
            wanted = *read;
        }
        auto lifetime {std::chrono::seconds {
            wanted.expires_in ? *wanted.expires_in
                              : Sessions::code_lifetime.count ()}};
        auto code {m_sessions.new_code (lifetime)};
        if (!code)
            return fail (503, "server.busy",
                         "Too many codes are waiting to be used.");
        return immediately (
            json_response (201, json::object {
                {"code", *code},
                /* In the fragment, which a browser keeps to itself: it
                 * is not sent to the server and not passed on. */
                {"url", "http://" + m_config.authority + "/#code=" + *code},
                {"expires_in", lifetime.count ()}}),
            request_id, head);
    }

    if (is_broken)
        return fail (503, "reload-required",
                     "The company has to be loaded again.");
    if (!ready)
        return fail (503, "company.loading", "The company is being loaded.");
    if (std::string {route->path}.find ("{company}") != std::string::npos &&
        params[0] != company)
        return fail (404, "company.not-found", "There is no such company here.");

    std::string etag;
    if (route->if_match)
    {
        etag = etag_in (request.header ("if-match"));
        if (etag.empty () || etag == "*")
            return fail (428, "precondition.required",
                         "If-Match with the resource's ETag is needed.");
    }
    /* A body is JSON and says so. (A page on another site cannot make
     * a browser send that without asking first; it is not what keeps
     * such a page out, the token and the check of Origin are.) */
    if ((route->takes_body || !request.body.empty ()) && !route->takes_file &&
        !is_json (request.header ("content-type")))
        return fail (415, "request.media-type",
                     "Content-Type: application/json is needed.");
    if (!route->takes_body && !route->takes_file && !request.body.empty () &&
        request.body != "{}")
        return fail (400, "request.invalid", "No body is expected.");

    Prepared prepared;
    prepared.identity = identity;
    prepared.head = head;
    /* The resources that a client keeps and asks about again. */
    if (std::string operation {route->operation};
        operation == "getAccount" || operation == "getVoucher" ||
        operation == "getVoucherTemplate" || operation == "getDocument" ||
        operation == "getDocumentContent" ||
        route->permission == Permission::InvoicesRead)
        prepared.if_none_match = etag_in (request.header ("if-none-match"));
    if (route->idempotency_key)
        if (auto key {request.header ("idempotency-key")})
        {
            if (!valid_key (*key))
                return fail (400, "request.invalid",
                             "The Idempotency-Key is 8 to 128 letters, digits "
                             "and . _ ~ -.", "Idempotency-Key");
            prepared.idempotency_key = identity.user + "\n" + *key;
            prepared.fingerprint = fingerprint_of (request);
        }

    if (std::string {route->operation} == "streamEvents")
    {
        /* The window that listens, if it says which it is: it is then
         * among those who are here for as long as the stream is open. */
        if (auto client {request.query.find ("client")};
            client != request.query.end ())
        {
            if (!valid_client (client->second))
                return fail (400, "request.invalid",
                             "A client is 8 to 64 letters, digits, - and _.",
                             "client");
            prepared.identity.client = client->second;
        }
        else
            prepared.identity.client.clear ();
        Response response;
        response.event_stream = true;
        prepared.response = std::move (response);
        return prepared;
    }
    /* Where a window is: in memory only, and nothing for the engine. */
    if (std::string {route->operation} == "setPresence")
    {
        if (!valid_client (params[1]))
            return fail (404, "presence.not-found",
                         "No window with that name is listening.");
        auto place {read_presence_place (request.body)};
        if (!place)
            return immediately (problem (place.error (), request_id), request_id,
                                head);
        if (!m_presence.place (identity.user, params[1], place->resource,
                               place->editing))
            return fail (404, "presence.not-found",
                         "No window with that name is listening.");
        Response response;
        response.status = 204;
        auto done {immediately (std::move (response), request_id, head)};
        done.identity = identity;
        return done;
    }

    if (route->takes_file)
    {
        prepared.wants_file = true;
        prepared.file = std::make_shared<gcse::StoredFile> ();
        /* What it is of is known when the file is (take_file()); what the
         * address says besides is part of the request. */
        prepared.fingerprint += "\n" + request.target;
    }
    Context context {request, params, api_root + "/companies/" + company, etag,
                     m_config, prepared.identity, prepared.file};
    auto made {route->handler (context)};
    if (!made)
    {
        auto response {std::move (made.error ())};
        finish (response, request_id);
        prepared.response = std::move (response);
        return prepared;
    }
    prepared.work = std::move (*made);
    /* Only the reports take a format, and they were just asked. */
    static const std::set<std::string> reports {
        "getBalanceReport", "getResultReport", "getTrialBalance", "getLedger",
        "getGeneralLedger", "listVouchers", "getVatReport"};
    if (auto format {request.query.find ("format")};
        format != request.query.end () && format->second == "pdf" &&
        reports.contains (route->operation))
        prepared.heavy = true;
    return prepared;
}

std::optional<Response>
App::take_file (Prepared& prepared, const std::string& bytes) const
{
    const auto& request_id {prepared.identity.request_id};
    auto refused {[&request_id] (const gcse::Error& error)
                  {
                      auto response {problem (error, request_id)};
                      finish (response, request_id);
                      return response;
                  }};
    if (bytes.empty ())
        return refused ({"request.invalid", "The file is empty.", ""});
    if (bytes.size () > m_config.max_document)
        return refused ({"request.too-large", "The file is too large.", ""});
    auto stored {m_config.documents->store (bytes)};
    if (!stored)
    {
        log_event ({{"event", "error"},
                    {"code", "storage.failed"},
                    {"request_id", request_id}});
        return refused ({"storage.failed", "The file could not be stored.", ""});
    }
    *prepared.file = *stored;
    prepared.fingerprint += "\n" + stored->sha256;
    return std::nullopt;
}

Response
App::run (Prepared& prepared, gcse::Company& company)
{
    auto response {carry_out (prepared, company)};
    /* The file came before it was known whether anything would come of it:
     * nothing does if the request is refused, or is one that was answered
     * before. It is left if a document has it, or if it was there already:
     * a file that no document has may be all there is of one that was added
     * after the copy of the books that were put back. */
    if (prepared.file && prepared.file->added)
        company.drop_file (prepared.file->sha256);
    return response;
}

Response
App::carry_out (Prepared& prepared, gcse::Company& company)
{
    const auto& request_id {prepared.identity.request_id};
    auto drop_body {[&] (Response response)
                    {
                        if (!prepared.head)
                            return response;
                        /* A file is not read to say how long it is. */
                        if (response.later && response.content_length)
                        {
                            response.later = nullptr;
                            response.then = nullptr;
                        }
                        else if (response.later)
                            /* How long it is, is known when it is made. */
                            response.later =
                                [later = std::move (response.later)] (Response& whole)
                                {
                                    later (whole);
                                    gcse::http::drop_body (whole);
                                };
                        else
                            gcse::http::drop_body (response);
                        return response;
                    }};
    if (prepared.response)
        return drop_body (std::move (*prepared.response));
    if (broken ())
    {
        auto response {problem (503, "reload-required",
                                "The company has to be loaded again.", "",
                                request_id)};
        finish (response, request_id);
        return drop_body (std::move (response));
    }

    /* The same request again, as after a lost answer: the first answer
     * again, and nothing done twice. */
    auto now {std::chrono::steady_clock::now ()};
    if (!prepared.idempotency_key.empty ())
    {
        while (!m_remembered_order.empty ())
        {
            auto oldest {m_remembered.find (m_remembered_order.front ())};
            /* For a day, and no more of them than fit in a set space. */
            if (oldest != m_remembered.end () &&
                now - oldest->second.at < std::chrono::hours {24} &&
                m_remembered.size () <= 10000 &&
                m_remembered_bytes <= 32 * 1024 * 1024)
                break;
            if (oldest != m_remembered.end ())
            {
                m_remembered_bytes -= oldest->second.response.body.size ();
                m_remembered.erase (oldest);
            }
            m_remembered_order.pop_front ();
        }
        if (auto found {m_remembered.find (prepared.idempotency_key)};
            found != m_remembered.end ())
        {
            if (found->second.fingerprint != prepared.fingerprint)
            {
                auto response {problem (
                    422, "idempotency.key-reused",
                    "The Idempotency-Key was used for another request.",
                    "Idempotency-Key", request_id)};
                finish (response, request_id);
                return response;
            }
            auto response {found->second.response};
            response.headers.emplace_back ("Idempotent-Replay", "true");
            response.changed.clear ();
            finish (response, request_id);
            return response;
        }
    }

    company.set_actor (prepared.identity.user);
    auto response {guarded (request_id, [&] { return prepared.work (company); })};
    company.set_actor ("");
    if (company.needs_reload ())
        set_broken ();

    if (response.status >= 400)
    {
        /* A problem made in the routes does not know the request's id. */
        response.changed.clear ();
        std::error_code failure;
        auto parsed = json::parse (response.body, failure);
        if (!failure && parsed.is_object ())
        {
            parsed.as_object ()["request_id"] = request_id;
            response.body = json::serialize (parsed);
        }
    }
    else if (!prepared.if_none_match.empty ())
    {
        for (const auto& [name, value] : response.headers)
            if (name == "ETag" && value == "\"" + prepared.if_none_match + "\"")
            {
                response.status = 304;
                response.body.clear ();
                response.content_length.reset ();
                response.later = nullptr;
                response.then = nullptr;
                break;
            }
    }

    if (response.status < 300 && !response.changed.empty ())
        m_journal.append (response.changed, prepared.identity.user,
                          prepared.identity.client);
    /* For what is left to do for the answer, and changes something too. */
    response.changed_by = prepared.identity.user;
    response.changed_client = prepared.identity.client;
    /* Only what was done is remembered: a request that was refused did
     * nothing, and may be sent again with the same key once it is right. */
    if (!prepared.idempotency_key.empty () && response.status < 300)
    {
        m_remembered[prepared.idempotency_key] = {prepared.fingerprint, response,
                                                  now};
        m_remembered_order.push_back (prepared.idempotency_key);
        m_remembered_bytes += response.body.size ();
    }
    finish (response, request_id);
    return drop_body (std::move (response));
}

/* The last resort. An exception is a fault in the program: the one who asked is
 * told so, the log says what it was, and since nobody knows what it left behind
 * the company is loaded again. */
Response
App::guarded (const std::string& request_id, const std::function<Response ()>& work)
{
    std::string what;
    try
    {
        return work ();
    }
    catch (const std::exception& error)
    {
        what = error.what ();
    }
    catch (...)
    {
        what = "something that is no exception";
    }
    set_broken ();
    log_event ({{"event", "error"}, {"code", "server.failed"},
                {"request_id", request_id}, {"detail", what}});
    return problem (500, "server.failed",
                    "Something went wrong in the server. See what there is before "
                    "it is tried again.");
}

Response
App::handle (const Request& request, gcse::Company& company)
{
    auto prepared {prepare (request)};
    if (prepared.wants_file)
        if (auto refused {take_file (prepared, request.body)})
            return std::move (*refused);
    auto response {run (prepared, company)};
    do_later (response, prepared.identity.request_id);
    do_then (response, company);
    return response;
}

void
App::do_then (Response& response, gcse::Company& company)
{
    if (!response.then)
        return;
    auto then {std::move (response.then)};
    response.then = nullptr;
    /* A command since then may have stopped halfway. */
    if (broken ())
        return;
    response.changed.clear ();
    auto by {response.changed_by};
    auto client {response.changed_client};
    response = guarded ("", [&] {
        then (response, company);
        return std::move (response);
    });
    company.set_actor ("");
    if (company.needs_reload ())
        set_broken ();
    if (!response.changed.empty ())
        m_journal.append (response.changed, by, client);
}

void
App::do_later (Response& response, const std::string& request_id) const
{
    if (!response.later)
        return;
    auto later {std::move (response.later)};
    response.later = nullptr;
    later (response);
    /* It may have come to another answer altogether. */
    if (std::none_of (response.headers.begin (), response.headers.end (),
                      [] (const auto& header)
                      { return header.first == "X-Request-Id"; }))
        finish (response, request_id);
}

} // namespace gcse::http
