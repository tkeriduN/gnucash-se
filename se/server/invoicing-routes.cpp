// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file invoicing-routes.cpp
 *  @brief The routes of the invoicing. Design: docs/design/16-invoices.md.
 */

#include "routes.hpp"

#include "catalog.hpp"
#include "pdf.hpp"

#include <cash-fields.hpp>
#include <claim-fields.hpp>
#include <house-work.hpp>
#include <invoice-fields.hpp>
#include <invoicing.hpp>
#include <payment-fields.hpp>
#include <supplier-invoice-fields.hpp>
#include <log.hpp>

#include <charconv>

namespace json = boost::json;

namespace gcse::http
{

namespace
{

using gcse::PartyKind;

/* What an answer changes, when it is one: the clients are told. */
Response
changing (Response response, std::vector<std::string> changed)
{
    if (response.status < 300)
        response.changed = std::move (changed);
    return response;
}

/* An answer to a request that made something, with where it is. */
template <typename T>
Response
made_at (const gcse::Result<T>& made, const std::string& base,
         const std::string& list)
{
    auto response {answer_with_etag (made, 201)};
    if (made)
    {
        response.headers.emplace_back ("Location",
                                       base + "/" + list + "/" + made->id);
        response.changed = {list, list + "/" + made->id, "history"};
    }
    return response;
}

/* What one that is posted changes, besides itself. */
std::vector<std::string>
issued_changes (const gcse::Invoice& invoice)
{
    std::vector<std::string> changed {"invoices", "invoices/" + invoice.id,
                                      "customers/" + invoice.customer, "vouchers",
                                      "history"};
    if (!invoice.voucher.empty ())
        changed.push_back ("vouchers/" + invoice.voucher);
    if (!invoice.credits.empty ())
        changed.push_back ("invoices/" + invoice.credits);
    return changed;
}

/* --- The PDF of an invoice --------------------------------------------- */

using Renderer = std::shared_ptr<const gcse::pdf::Renderer>;
using Files = std::shared_ptr<const gcse::DocumentFiles>;

std::string
invoice_file_name (const gcse::Invoice& invoice)
{
    bool swedish {invoice.language == "sv"};
    std::string name;
    if (invoice.state == "draft")
        name = swedish ? "Utkast" : "Draft";
    else
        name = invoice.credit ? (swedish ? "Kreditfaktura" : "Credit note")
                              : (swedish ? "Faktura" : "Invoice");
    if (auto part {name_part (invoice.state == "draft" ? invoice.buyer->name
                                                       : invoice.number)};
        !part.empty ())
        name += " " + part;
    return name + ".pdf";
}

/* With the logotype of the seller, on the thread for PDFs. */
std::expected<std::string, gcse::pdf::Failure>
render_letter (const gcse::pdf::Renderer& renderer, const gcse::DocumentFiles* files,
               gcse::pdf::Job job, const gcse::InvoiceSeller& seller)
{
    if (files && !seller.logo.empty ())
        if (auto bytes {files->read (seller.logo)})
        {
            job.picture = std::move (*bytes);
            job.picture_kind = seller.logo_kind == "image/png" ? "png" : "jpg";
        }
    auto made {renderer.render (job)};
    if (made || job.picture.empty () ||
        made.error ().trouble == gcse::pdf::Trouble::TooLong)
        return made;
    /* A picture that a browser shows may still be one that Typst cannot
     * read. The invoice has the name of the company in its place. */
    log_event ({{"event", "warning"},
                {"code", "invoice.logo-unreadable"},
                {"detail", made.error ().detail}});
    job.picture.clear ();
    job.picture_kind.clear ();
    return renderer.render (job);
}

std::expected<std::string, gcse::pdf::Failure>
render_invoice (const gcse::pdf::Renderer& renderer, const gcse::DocumentFiles* files,
                const gcse::InvoicePrint& print)
{
    const auto& invoice {print.invoice};
    json::object data {{"language", invoice.language},
                       {"program", std::string {"GnuCash SE "} + GCSE_VERSION},
                       {"company_currency", print.company_currency},
                       {"credits", print.credits},
                       {"credits_date", print.credits_date},
                       {"qr", print.qr},
                       {"invoice", gcse::to_told (invoice)}};
    /* As of the day that it was issued: the same invoice is the same file. */
    return render_letter (renderer, files,
                          {"invoice", json::serialize (data),
                           invoice.issued_at.seconds
                               ? invoice.issued_at.seconds
                               : static_cast<int64_t> (std::time (nullptr)),
                           "", ""},
                          *invoice.seller);
}

/* The PDF of an issued invoice, put among the documents. The later part of
 * an answer: the file is where @a then finds it. */
std::function<void (Response&, gcse::Company&)>
keep_file (const gcse::InvoicePrint& print, std::shared_ptr<gcse::StoredFile> file,
           bool tell)
{
    return [id = print.invoice.id, by = print.invoice.issued_by,
            name = invoice_file_name (print.invoice), file,
            tell] (Response& response, gcse::Company& company)
    {
        /* It is part of issuing, whoever asked for it first. */
        company.set_actor (by);
        auto kept {company.invoicing ().keep_invoice_file (id, *file, name)};
        if (!kept)
        {
            log_event ({{"event", "error"},
                        {"code", kept.error ().code},
                        {"detail", kept.error ().message}});
            return;
        }
        response.changed = {"invoices", "invoices/" + id, "documents", "vouchers",
                            "history"};
        if (!kept->voucher.empty ())
            response.changed.push_back ("vouchers/" + kept->voucher);
        if (!tell)
            return;
        auto again {answer_with_etag (kept)};
        response.body = std::move (again.body);
        std::erase_if (response.headers, [] (const auto& header)
                       { return header.first == "ETag"; });
        set_etag (response, kept->etag);
    };
}

/* What is done with the bytes, once there are any. */
std::shared_ptr<gcse::StoredFile>
store_pdf (const Files& files, const std::string& bytes)
{
    if (!files)
        return nullptr;
    auto stored {files->store (bytes)};
    if (stored)
        return std::make_shared<gcse::StoredFile> (std::move (*stored));
    log_event ({{"event", "error"},
                {"code", "document.file-unwritable"},
                {"detail", "The PDF of an invoice could not be written."}});
    return nullptr;
}

Made
invoice_pdf (const Context& context)
{
    auto download {yes_or_no (context, "download")};
    if (!download)
        return bad_query ("download", "true or false is expected.");
    return [id = context.params[1], download = download->value_or (false),
            renderer = context.config.pdf,
            files = context.config.documents] (gcse::Company& company)
    {
        auto print {company.invoicing ().print_invoice (id)};
        if (!print)
            return problem (print.error ());
        auto name {invoice_file_name (print->invoice)};
        if (const auto& kept {print->invoice.file}; kept && files)
            return file_answer ({kept->sha256, kept->size, "application/pdf", false},
                                name, download, files);
        if (!renderer)
            return problem (501, "pdf.unavailable",
                            "This server makes no PDFs: Typst is not installed "
                            "with it.");
        auto response {pdf_head (name, download)};
        bool keep {print->invoice.state == "issued" && files};
        auto file {std::make_shared<gcse::StoredFile> ()};
        if (keep)
            response.then = keep_file (*print, file, false);
        response.later = [print = std::move (*print), renderer, files, keep,
                          file] (Response& whole)
        {
            auto made {render_invoice (*renderer, files.get (), print)};
            if (!made)
            {
                whole = pdf_problem (made.error (), "invoice");
                return;
            }
            if (auto stored {keep ? store_pdf (files, *made) : nullptr})
                *file = *stored;
            else
                whole.then = nullptr;
            whole.body = std::move (*made);
        };
        return response;
    };
}

/* The PDF of a reminder. It is not kept: the reminder is, and the same one
 * gives the same page. */
Made
reminder_pdf (const Context& context)
{
    auto download {yes_or_no (context, "download")};
    if (!download)
        return bad_query ("download", "true or false is expected.");
    return [id = context.params[1], download = download->value_or (false),
            renderer = context.config.pdf,
            files = context.config.documents] (gcse::Company& company)
    {
        auto print {company.invoicing ().print_reminder (id)};
        if (!print)
            return problem (print.error ());
        if (!renderer)
            return problem (501, "pdf.unavailable",
                            "This server makes no PDFs: Typst is not installed "
                            "with it.");
        const auto& reminder {print->reminder};
        std::string name {reminder.language == "sv" ? "Påminnelse" : "Reminder"};
        if (reminder.ordinal > 1)
            name += " " + std::to_string (reminder.ordinal);
        if (auto number {name_part (reminder.number)}; !number.empty ())
            name += " " + number;
        auto response {pdf_head (name + ".pdf", download)};
        response.later = [print = std::move (*print), renderer,
                          files] (Response& whole)
        {
            json::array earlier;
            for (const auto& one : print.earlier)
                earlier.push_back (gcse::to_told (one));
            json::object data {{"language", print.reminder.language},
                               {"company_currency", print.company_currency},
                               {"qr", print.qr},
                               {"reminder", gcse::to_told (print.reminder)},
                               {"invoice", gcse::to_told (print.invoice)},
                               {"buyer", gcse::to_told (print.buyer)},
                               {"seller", gcse::to_told (print.seller)},
                               {"earlier", std::move (earlier)}};
            auto made {render_letter (*renderer, files.get (),
                                      {"reminder", json::serialize (data),
                                       print.reminder.made_at.seconds, "", ""},
                                      print.seller)};
            if (made)
                whole.body = std::move (*made);
            else
                whole = pdf_problem (made.error (), "reminder");
        };
        return response;
    };
}

/* The invoice is issued, and its PDF made before the answer is given. If
 * that fails the invoice is issued all the same: the PDF is made when it is
 * asked for. */
Made
issue_invoice (const Context& context)
{
    return [id = context.params[1], etag = context.etag,
            renderer = context.config.pdf,
            files = context.config.documents] (gcse::Company& company)
    {
        auto issued {company.invoicing ().issue_invoice (id, etag)};
        auto response {answer_with_etag (issued)};
        if (!issued)
            return response;
        response.changed = issued_changes (*issued);
        auto print {company.invoicing ().print_invoice (id)};
        if (!renderer || !files || !print)
            return response;
        response.heavy = true;
        response.whole = true;
        auto file {std::make_shared<gcse::StoredFile> ()};
        response.then = keep_file (*print, file, true);
        response.later = [print = std::move (*print), renderer, files,
                          file] (Response& whole)
        {
            auto made {render_invoice (*renderer, files.get (), print)};
            if (!made)
                pdf_problem (made.error (), "invoice");
            auto stored {made ? store_pdf (files, *made) : nullptr};
            if (stored)
                *file = *stored;
            else
                whole.then = nullptr;
        };
        return response;
    };
}

/* Another logotype, or none. The file of the one before is dropped, unless
 * something else has it. */
template <typename Change>
Response
with_logo (gcse::Company& company, Change change)
{
    auto before {company.invoicing ().settings ()};
    auto after {change ()};
    if (before && after && !before->logo.empty () && before->logo != after->logo)
        company.drop_file (before->logo);
    return changing (answer_with_etag (after), {"invoice-settings", "history"});
}

/* The query of a register: "text", "hidden", "limit" and "after". */
std::expected<gcse::RegisterQuery, Response>
register_query (const Context& context)
{
    gcse::RegisterQuery wanted;
    wanted.text = query (context, "text");
    wanted.after = query (context, "after");
    auto hidden {yes_or_no (context, "hidden")};
    if (!hidden)
        return bad_query ("hidden", "true or false is expected.");
    wanted.hidden = hidden->value_or (false);
    auto limit {limit_of (context, 100)};
    if (!limit)
        return bad_query ("limit", "A number from 1 to 1000 is expected.");
    wanted.limit = *limit;
    return wanted;
}

/* --- Customers, suppliers and articles, which are all handled alike --- */

struct Articles
{
    using Content = gcse::ArticleContent;
    static constexpr const char* list {"articles"};
    static auto page (gcse::Invoicing& in, const gcse::RegisterQuery& query)
    { return in.articles (query); }
    static auto get (gcse::Invoicing& in, const std::string& id)
    { return in.article (id); }
    static auto create (gcse::Invoicing& in, const Content& content)
    { return in.create_article (content); }
    static auto update (gcse::Invoicing& in, const std::string& id,
                        const Content& content, const std::string& etag)
    { return in.update_article (id, content, etag); }
    static auto remove (gcse::Invoicing& in, const std::string& id,
                        const std::string& etag)
    { return in.delete_article (id, etag); }
};

template <PartyKind kind> struct Parties
{
    using Content = gcse::PartyContent;
    static constexpr const char* list {
        kind == PartyKind::Customer ? "customers" : "suppliers"};
    static auto page (gcse::Invoicing& in, const gcse::RegisterQuery& query)
    { return in.parties (kind, query); }
    static auto get (gcse::Invoicing& in, const std::string& id)
    { return in.party (kind, id); }
    static auto create (gcse::Invoicing& in, const Content& content)
    { return in.create_party (kind, content); }
    static auto update (gcse::Invoicing& in, const std::string& id,
                        const Content& content, const std::string& etag)
    { return in.update_party (kind, id, content, etag); }
    static auto remove (gcse::Invoicing& in, const std::string& id,
                        const std::string& etag)
    { return in.delete_party (kind, id, etag); }
};

template <typename Register>
Made
list_of (const Context& context)
{
    auto wanted {register_query (context)};
    if (!wanted)
        return std::unexpected (wanted.error ());
    return [wanted = *wanted] (gcse::Company& company)
    {
        auto page {Register::page (company.invoicing (), wanted)};
        return page ? json_response (200, list_json (page->items, page->next))
                    : problem (page.error ());
    };
}

template <typename Register>
Made
one_of (const Context& context)
{
    return [id = context.params[1]] (gcse::Company& company)
    { return answer_with_etag (Register::get (company.invoicing (), id)); };
}

template <typename Register>
Made
create_in (const Context& context)
{
    auto wanted {
        gcse::from_request<typename Register::Content> (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    return [wanted = *wanted, base = context.company] (gcse::Company& company)
    {
        return made_at (Register::create (company.invoicing (), wanted), base,
                        Register::list);
    };
}

template <typename Register>
Made
replace_in (const Context& context)
{
    auto wanted {
        gcse::from_request<typename Register::Content> (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    return [wanted = *wanted, id = context.params[1],
            etag = context.etag] (gcse::Company& company)
    {
        std::string list {Register::list};
        return changing (answer_with_etag (Register::update (company.invoicing (),
                                                             id, wanted, etag)),
                         {list, list + "/" + id, "history"});
    };
}

template <typename Register>
Made
delete_in (const Context& context)
{
    return [id = context.params[1], etag = context.etag] (gcse::Company& company)
    {
        std::string list {Register::list};
        return changing (no_content (Register::remove (company.invoicing (), id,
                                                       etag)),
                         {list, list + "/" + id, "history"});
    };
}

/* --- Customer invoices ------------------------------------------------ */

Made
list_invoices (const Context& context)
{
    gcse::InvoiceQuery wanted;
    wanted.text = query (context, "text");
    wanted.state = query (context, "state");
    wanted.customer = query (context, "customer");
    wanted.from = query (context, "from");
    wanted.to = query (context, "to");
    wanted.after = query (context, "after");
    auto limit {limit_of (context, 100)};
    if (!limit)
        return bad_query ("limit", "A number from 1 to 1000 is expected.");
    wanted.limit = *limit;
    auto open {yes_or_no (context, "open")}, overdue {yes_or_no (context, "overdue")};
    if (!open || !overdue)
        return bad_query (open ? "overdue" : "open", "true or false is expected.");
    wanted.open = open->value_or (false);
    wanted.overdue = overdue->value_or (false);
    return [wanted] (gcse::Company& company)
    {
        auto page {company.invoicing ().invoices (wanted)};
        return page ? json_response (200, list_json (page->items, page->next))
                    : problem (page.error ());
    };
}

/* An invoice that is made: of a draft, a credit note or an existing one. */
template <typename Content, auto make>
Made
make_invoice (const Context& context)
{
    auto wanted {gcse::from_request<Content> (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    return [wanted = *wanted, base = context.company] (gcse::Company& company)
    { return made_at ((company.invoicing ().*make) (wanted), base, "invoices"); };
}

/* --- Sent, and asked for again ----------------------------------------- */

Made
add_delivery (const Context& context)
{
    auto wanted {gcse::from_request<gcse::NewDelivery> (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    return [wanted = *wanted, id = context.params[1]] (gcse::Company& company)
    {
        auto made {company.invoicing ().add_delivery (id, wanted)};
        if (!made)
            return problem (made.error ());
        return changing (json_response (201, gcse::to_told (*made)),
                         {"invoices", "invoices/" + id, "history"});
    };
}

Made
create_reminder (const Context& context)
{
    auto wanted {gcse::from_request<gcse::NewReminder> (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    return [wanted = *wanted, id = context.params[1],
            base = context.company] (gcse::Company& company)
    {
        auto made {company.invoicing ().create_reminder (id, wanted)};
        auto response {made_at (made, base, "reminders")};
        if (made)
            response.changed = {"invoices", "invoices/" + id, "history"};
        return response;
    };
}

/* --- ROT and RUT -------------------------------------------------------- */

std::vector<std::string>
claim_changes (const gcse::HouseWorkClaim& claim)
{
    std::vector<std::string> changed {"house-work", "house-work/claims/" + claim.id,
                                      "history"};
    for (const auto& one : claim.cases)
        changed.push_back ("invoices/" + one.invoice);
    return changed;
}

Made
create_claim (const Context& context)
{
    auto wanted {gcse::from_request<gcse::NewHouseWorkClaim> (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    return [wanted = *wanted, base = context.company] (gcse::Company& company)
    {
        auto made {company.invoicing ().create_claim (wanted)};
        auto response {made_at (made, base, "house-work/claims")};
        if (made)
            response.changed = claim_changes (*made);
        return response;
    };
}

Made
delete_claim (const Context& context)
{
    return [id = context.params[1], etag = context.etag] (gcse::Company& company)
    {
        auto before {company.invoicing ().claim (id)};
        return changing (no_content (company.invoicing ().delete_claim (id, etag)),
                         before ? claim_changes (*before) : std::vector<std::string> {});
    };
}

/* The file for the e-service of the tax agency. It has personal identity
 * numbers in it, and is for those who may ask the agency for money. */
Made
claim_file (const Context& context)
{
    return [id = context.params[1]] (gcse::Company& company)
    {
        auto claim {company.invoicing ().claim (id)};
        return claim ? xml_file (name_part (claim->name) + ".xml",
                                 gcse::house_work::file_of (*claim))
                     : problem (claim.error ());
    };
}

/* --- The end of a year with the cash method --------------------------- */

Made
create_cash_closing (const Context& context)
{
    auto wanted {gcse::from_request<gcse::NewCashClosing> (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    return [wanted = *wanted] (gcse::Company& company)
    {
        auto made {company.invoicing ().create_cash_closing (wanted)};
        if (!made)
            return problem (made.error ());
        return changing (json_response (201, gcse::to_told (*made)),
                         {"cash-closing", "invoices", "supplier-invoices", "vouchers",
                          "documents", "history"});
    };
}

Made
delete_cash_closing (const Context& context)
{
    return [id = context.params[1], etag = context.etag] (gcse::Company& company)
    {
        return changing (
            no_content (company.invoicing ().delete_cash_closing (id, etag)),
            {"cash-closing", "invoices", "supplier-invoices", "vouchers", "documents",
             "history"});
    };
}

/* --- Payments --------------------------------------------------------- */

std::vector<std::string>
payment_changes (const gcse::Payment& payment)
{
    std::string list {payment.supplier ? "supplier-invoices" : "invoices"};
    std::vector<std::string> changed {"payments", "payments/" + payment.id, list,
                                      "vouchers", "documents", "history"};
    for (const auto& part : payment.parts)
        changed.push_back (list + "/" + part.invoice);
    if (!payment.supplier)
        changed.push_back ("house-work");
    if (!payment.voucher.empty ())
        changed.push_back ("vouchers/" + payment.voucher);
    return changed;
}

Made
list_payments (const Context& context)
{
    gcse::PaymentQuery wanted;
    wanted.of = query (context, "of");
    wanted.party = query (context, "customer");
    if (auto supplier {query (context, "supplier")}; !supplier.empty ())
        wanted.party = supplier;
    wanted.invoice = query (context, "invoice");
    wanted.from = query (context, "from");
    wanted.to = query (context, "to");
    wanted.after = query (context, "after");
    auto limit {limit_of (context, 100)};
    if (!limit)
        return bad_query ("limit", "A number from 1 to 1000 is expected.");
    wanted.limit = *limit;
    return [wanted] (gcse::Company& company)
    {
        auto page {company.invoicing ().payments (wanted)};
        return page ? json_response (200, list_json (page->items, page->next))
                    : problem (page.error ());
    };
}

Made
create_payment (const Context& context)
{
    auto wanted {gcse::from_request<gcse::NewPayment> (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    return [wanted = *wanted, base = context.company] (gcse::Company& company)
    {
        auto made {company.invoicing ().create_payment (wanted)};
        auto response {made_at (made, base, "payments")};
        if (made)
            response.changed = payment_changes (*made);
        return response;
    };
}

Made
undo_payment (const Context& context)
{
    auto wanted {gcse::from_request<gcse::UndoPayment> (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    return [wanted = *wanted, id = context.params[1],
            etag = context.etag] (gcse::Company& company)
    {
        auto before {company.invoicing ().payment (id)};
        auto undone {company.invoicing ().undo_payment (id, wanted, etag)};
        if (!undone)
            return problem (undone.error ());
        json::object outcome;
        auto changed {payment_changes (*before)};
        if (*undone)
        {
            outcome["payment"] = gcse::to_told (**undone);
            changed.push_back ("payments/" + (*undone)->id);
            changed.push_back ("vouchers/" + (*undone)->voucher);
        }
        return changing (json_response (200, outcome), std::move (changed));
    };
}

/* What the customers owe, or what is owed to the suppliers. */
template <PartyKind kind>
Made
open_items (const Context& context)
{
    static constexpr bool of_customers {kind == PartyKind::Customer};
    static constexpr const char* one {of_customers ? "customer" : "supplier"};
    static constexpr const char* name {of_customers ? "receivables" : "payables"};
    auto pdf {as_pdf (context)};
    if (!pdf)
        return std::unexpected (pdf.error ());
    return [date = query (context, "date"), party = query (context, one),
            pdf = *pdf] (gcse::Company& company)
    {
        auto report {of_customers ? company.invoicing ().receivables (date, party)
                                  : company.invoicing ().payables (date, party)};
        if (!pdf || !report)
            return answer (report);
        size_t lines {0};
        for (const auto& each : report->parties)
            lines += each.items.size ();
        if (lines > pdf->lines)
            return problem (gcse::Error {"report.too-large",
                                         "The report has more lines than can be made "
                                         "in one piece. Choose one " +
                                             std::string {one} + ".", one});
        return pdf_answer (company, *pdf,
                           {"open-items", name,
                            party.empty () || report->parties.empty ()
                                ? "" : report->parties.front ().name,
                            "", report->date},
                           gcse::to_told (*report), {{"kind", name}});
    };
}

/* --- Invoices from suppliers ------------------------------------------- */

std::vector<std::string>
bill_changes (const gcse::Bill& bill)
{
    std::vector<std::string> changed {"supplier-invoices",
                                      "supplier-invoices/" + bill.id,
                                      "suppliers/" + bill.supplier, "vouchers",
                                      "documents", "history"};
    if (!bill.credits.empty ())
        changed.push_back ("supplier-invoices/" + bill.credits);
    if (!bill.voucher.empty ())
        changed.push_back ("vouchers/" + bill.voucher);
    return changed;
}

Made
list_bills (const Context& context)
{
    gcse::BillQuery wanted;
    wanted.text = query (context, "text");
    wanted.supplier = query (context, "supplier");
    wanted.from = query (context, "from");
    wanted.to = query (context, "to");
    wanted.order = query (context, "order");
    wanted.after = query (context, "after");
    auto limit {limit_of (context, 100)};
    if (!limit)
        return bad_query ("limit", "A number from 1 to 1000 is expected.");
    wanted.limit = *limit;
    auto open {yes_or_no (context, "open")}, overdue {yes_or_no (context, "overdue")};
    if (!open || !overdue)
        return bad_query (open ? "overdue" : "open", "true or false is expected.");
    wanted.open = open->value_or (false);
    wanted.overdue = overdue->value_or (false);
    return [wanted] (gcse::Company& company)
    {
        auto page {company.invoicing ().bills (wanted)};
        return page ? json_response (200, list_json (page->items, page->next))
                    : problem (page.error ());
    };
}

template <typename Content, auto make>
Made
make_bill (const Context& context)
{
    auto wanted {gcse::from_request<Content> (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    return [wanted = *wanted, base = context.company] (gcse::Company& company)
    {
        auto made {(company.invoicing ().*make) (wanted)};
        auto response {made_at (made, base, "supplier-invoices")};
        if (made)
            response.changed = bill_changes (*made);
        return response;
    };
}

/* The one that takes its place has an id of its own. */
Made
replace_bill (const Context& context)
{
    auto wanted {gcse::from_request<gcse::NewBill> (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    return [wanted = *wanted, id = context.params[1],
            etag = context.etag] (gcse::Company& company)
    {
        auto made {company.invoicing ().replace_bill (id, wanted, etag)};
        auto response {answer_with_etag (made)};
        if (made)
        {
            response.changed = bill_changes (*made);
            response.changed.push_back ("supplier-invoices/" + id);
        }
        return response;
    };
}

Made
withdraw_bill (const Context& context)
{
    auto wanted {gcse::from_request<gcse::UndoPayment> (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    return [wanted = *wanted, id = context.params[1],
            etag = context.etag] (gcse::Company& company)
    {
        auto before {company.invoicing ().bill (id)};
        auto left {company.invoicing ().withdraw_bill (id, wanted, etag)};
        if (!left)
            return problem (left.error ());
        json::object outcome;
        if (*left)
            outcome["supplier_invoice"] = gcse::to_told (**left);
        return changing (json_response (200, outcome), bill_changes (*before));
    };
}

using Customers = Parties<PartyKind::Customer>;
using Suppliers = Parties<PartyKind::Supplier>;

const Route table[] {
    {"GET", "/companies/{company}/invoice-settings", "getInvoiceSettings",
     Permission::InvoicesRead, false, false, false,
     [] (const Context&) -> Made
     {
         return [] (gcse::Company& company)
         { return answer_with_etag (company.invoicing ().settings ()); };
     }},
    /* Where the company is paid to is on every invoice: not for everyone to
     * change. */
    {"PUT", "/companies/{company}/invoice-settings", "replaceInvoiceSettings",
     Permission::CompanyWrite, true, false, true,
     [] (const Context& context) -> Made
     {
         auto wanted {gcse::from_request<gcse::InvoiceSettingsContent> (
             context.request.body)};
         if (!wanted)
             return refuse (wanted.error ());
         return [wanted = *wanted, etag = context.etag] (gcse::Company& company)
         {
             return changing (answer_with_etag (
                                  company.invoicing ().update_settings (wanted, etag)),
                              {"invoice-settings", "history"});
         };
     }},
    {"GET", "/companies/{company}/invoice-settings/logo", "getInvoiceLogo",
     Permission::InvoicesRead, false, false, false,
     [] (const Context& context) -> Made
     {
         return [files = context.config.documents] (gcse::Company& company)
         {
             auto settings {company.invoicing ().settings ()};
             if (!settings)
                 return problem (settings.error ());
             for (const auto& file : company.invoicing ().files ())
                 if (files && file.sha256 == settings->logo)
                     return file_answer (
                         file, file.kind == "image/png" ? "logo.png" : "logo.jpg",
                         false, files);
             return problem (gcse::Error {"logo.not-found",
                                          "There is no logotype.", ""});
         };
     }},
    {"PUT", "/companies/{company}/invoice-settings/logo", "setInvoiceLogo",
     Permission::CompanyWrite, false, false, false,
     [] (const Context& context) -> Made
     {
         if (!context.config.documents)
             return refuse ({"documents.unavailable",
                             "The company has no directory for documents.", ""});
         return [file = context.file] (gcse::Company& company)
         {
             return with_logo (company, [&]
                               { return company.invoicing ().set_logo (*file); });
         };
     }, true},
    {"DELETE", "/companies/{company}/invoice-settings/logo", "deleteInvoiceLogo",
     Permission::CompanyWrite, false, false, false,
     [] (const Context&) -> Made
     {
         return [] (gcse::Company& company)
         {
             return with_logo (company, [&]
                               { return company.invoicing ().remove_logo (); });
         };
     }},
    {"GET", "/companies/{company}/invoice-rules", "getInvoiceRules",
     Permission::InvoicesRead, false, false, false,
     [] (const Context& context) -> Made
     {
         return [language = context.config.language] (gcse::Company& company)
         { return answer (company.invoicing ().rules_told (language)); };
     }},
    {"GET", "/companies/{company}/number-example", "getNumberExample",
     Permission::InvoicesRead, false, false, false,
     [] (const Context& context) -> Made
     {
         auto use {query (context, "use")};
         if (use != "invoice" && use != "register")
             return bad_query ("use", "invoice or register is expected.");
         auto text {query (context, "number")};
         int64_t number {0};
         auto end {text.data () + text.size ()};
         if (auto read {std::from_chars (text.data (), end, number)};
             read.ptr != end || read.ec != std::errc {})
             return bad_query ("number", "A number is expected.");
         return [use, number, format = query (context, "format")] (
                    gcse::Company& company)
         {
             auto example {
                 company.invoicing ().number_example (format, number, use)};
             if (!example)
                 return problem (example.error ());
             return json_response (200, json::object {{"example", *example}});
         };
     }},

    {"GET", "/companies/{company}/customers", "listCustomers",
     Permission::InvoicesRead, false, false, false, list_of<Customers>},
    {"POST", "/companies/{company}/customers", "createCustomer",
     Permission::InvoicesWrite, false, true, true, create_in<Customers>},
    {"GET", "/companies/{company}/customers/{customer}", "getCustomer",
     Permission::InvoicesRead, false, false, false, one_of<Customers>},
    {"PUT", "/companies/{company}/customers/{customer}", "replaceCustomer",
     Permission::InvoicesWrite, true, false, true, replace_in<Customers>},
    {"DELETE", "/companies/{company}/customers/{customer}", "deleteCustomer",
     Permission::InvoicesWrite, true, false, false, delete_in<Customers>},

    {"GET", "/companies/{company}/suppliers", "listSuppliers",
     Permission::InvoicesRead, false, false, false, list_of<Suppliers>},
    {"POST", "/companies/{company}/suppliers", "createSupplier",
     Permission::InvoicesWrite, false, true, true, create_in<Suppliers>},
    {"GET", "/companies/{company}/suppliers/{supplier}", "getSupplier",
     Permission::InvoicesRead, false, false, false, one_of<Suppliers>},
    {"PUT", "/companies/{company}/suppliers/{supplier}", "replaceSupplier",
     Permission::InvoicesWrite, true, false, true, replace_in<Suppliers>},
    {"DELETE", "/companies/{company}/suppliers/{supplier}", "deleteSupplier",
     Permission::InvoicesWrite, true, false, false, delete_in<Suppliers>},

    {"GET", "/companies/{company}/articles", "listArticles",
     Permission::InvoicesRead, false, false, false, list_of<Articles>},
    {"POST", "/companies/{company}/articles", "createArticle",
     Permission::InvoicesWrite, false, true, true, create_in<Articles>},
    {"GET", "/companies/{company}/articles/{article}", "getArticle",
     Permission::InvoicesRead, false, false, false, one_of<Articles>},
    {"PUT", "/companies/{company}/articles/{article}", "replaceArticle",
     Permission::InvoicesWrite, true, false, true, replace_in<Articles>},
    {"DELETE", "/companies/{company}/articles/{article}", "deleteArticle",
     Permission::InvoicesWrite, true, false, false, delete_in<Articles>},

    {"GET", "/companies/{company}/invoices", "listInvoices",
     Permission::InvoicesRead, false, false, false, list_invoices},
    {"POST", "/companies/{company}/invoices", "createInvoice",
     Permission::InvoicesWrite, false, true, true,
     make_invoice<gcse::InvoiceContent, &gcse::Invoicing::create_invoice>},
    {"GET", "/companies/{company}/invoices/{invoice}", "getInvoice",
     Permission::InvoicesRead, false, false, false,
     [] (const Context& context) -> Made
     {
         return [id = context.params[1]] (gcse::Company& company)
         { return answer_with_etag (company.invoicing ().invoice (id)); };
     }},
    {"PUT", "/companies/{company}/invoices/{invoice}", "replaceInvoice",
     Permission::InvoicesWrite, true, false, true,
     [] (const Context& context) -> Made
     {
         auto wanted {
             gcse::from_request<gcse::InvoiceContent> (context.request.body)};
         if (!wanted)
             return refuse (wanted.error ());
         return [wanted = *wanted, id = context.params[1],
                 etag = context.etag] (gcse::Company& company)
         {
             return changing (answer_with_etag (
                                  company.invoicing ().update_invoice (id, wanted, etag)),
                              {"invoices", "invoices/" + id});
         };
     }},
    {"DELETE", "/companies/{company}/invoices/{invoice}", "deleteInvoice",
     Permission::InvoicesWrite, true, false, false,
     [] (const Context& context) -> Made
     {
         /* A draft is anybody's who writes them. One from another program is
          * something that a customer owes. */
         bool only_a_draft {
             !role_has (context.identity.role, Permission::InvoicesIssue)};
         return [id = context.params[1], etag = context.etag,
                 only_a_draft] (gcse::Company& company)
         {
             return changing (
                 no_content (
                     company.invoicing ().delete_invoice (id, etag, only_a_draft)),
                 {"invoices", "invoices/" + id, "history"});
         };
     }},
    {"POST", "/companies/{company}/invoice-calculation", "calculateInvoice",
     Permission::InvoicesRead, false, false, true,
     [] (const Context& context) -> Made
     {
         auto wanted {
             gcse::from_request<gcse::InvoiceContent> (context.request.body)};
         if (!wanted)
             return refuse (wanted.error ());
         return [wanted = *wanted] (gcse::Company& company)
         { return answer (company.invoicing ().work_out (wanted)); };
     }},
    {"POST", "/companies/{company}/invoices/{invoice}/issue", "issueInvoice",
     Permission::InvoicesIssue, true, false, false, issue_invoice},
    {"GET", "/companies/{company}/invoices/{invoice}/pdf", "getInvoicePdf",
     Permission::InvoicesRead, false, false, false, invoice_pdf},
    {"POST", "/companies/{company}/invoices/{invoice}/credit-note",
     "createCreditNote", Permission::InvoicesWrite, false, true, false,
     [] (const Context& context) -> Made
     {
         return [id = context.params[1],
                 base = context.company] (gcse::Company& company)
         {
             return made_at (company.invoicing ().credit_invoice (id), base,
                             "invoices");
         };
     }},
    {"POST", "/companies/{company}/invoices/{invoice}/deliveries",
     "addInvoiceDelivery", Permission::InvoicesIssue, false, true, true,
     add_delivery},
    {"POST", "/companies/{company}/invoices/{invoice}/reminder-calculation",
     "calculateReminder", Permission::InvoicesRead, false, false, true,
     [] (const Context& context) -> Made
     {
         auto wanted {gcse::from_request<gcse::NewReminder> (context.request.body)};
         if (!wanted)
             return refuse (wanted.error ());
         return [wanted = *wanted, id = context.params[1]] (gcse::Company& company)
         { return answer (company.invoicing ().work_out (id, wanted)); };
     }},
    {"POST", "/companies/{company}/invoices/{invoice}/reminders", "createReminder",
     Permission::InvoicesIssue, false, true, true, create_reminder},
    {"GET", "/companies/{company}/reminders/{reminder}", "getReminder",
     Permission::InvoicesRead, false, false, false,
     [] (const Context& context) -> Made
     {
         return [id = context.params[1]] (gcse::Company& company)
         { return answer_with_etag (company.invoicing ().reminder (id)); };
     }},
    {"DELETE", "/companies/{company}/reminders/{reminder}", "deleteReminder",
     Permission::InvoicesIssue, true, false, false,
     [] (const Context& context) -> Made
     {
         return [id = context.params[1], etag = context.etag] (gcse::Company& company)
         {
             auto before {company.invoicing ().reminder (id)};
             return changing (
                 no_content (company.invoicing ().delete_reminder (id, etag)),
                 {"invoices", before ? "invoices/" + before->invoice : "invoices",
                  "history"});
         };
     }},
    {"GET", "/companies/{company}/reminders/{reminder}/pdf", "getReminderPdf",
     Permission::InvoicesRead, false, false, false, reminder_pdf},
    {"GET", "/companies/{company}/house-work", "getHouseWork",
     Permission::InvoicesRead, false, false, false,
     [] (const Context&) -> Made
     {
         return [] (gcse::Company& company)
         { return answer (company.invoicing ().claimable ()); };
     }},
    {"GET", "/companies/{company}/house-work/claims", "listHouseWorkClaims",
     Permission::InvoicesRead, false, false, false,
     [] (const Context&) -> Made
     {
         return [] (gcse::Company& company)
         { return answer (company.invoicing ().claims ()); };
     }},
    {"POST", "/companies/{company}/house-work/claims", "createHouseWorkClaim",
     Permission::InvoicesIssue, false, true, true, create_claim},
    {"GET", "/companies/{company}/house-work/claims/{claim}", "getHouseWorkClaim",
     Permission::InvoicesRead, false, false, false,
     [] (const Context& context) -> Made
     {
         return [id = context.params[1]] (gcse::Company& company)
         { return answer_with_etag (company.invoicing ().claim (id)); };
     }},
    {"DELETE", "/companies/{company}/house-work/claims/{claim}",
     "deleteHouseWorkClaim", Permission::InvoicesIssue, true, false, false,
     delete_claim},
    {"GET", "/companies/{company}/house-work/claims/{claim}/file",
     "getHouseWorkFile", Permission::InvoicesIssue, false, false, false, claim_file},
    {"GET", "/companies/{company}/cash-closing", "getCashClosing",
     Permission::InvoicesRead, false, false, false,
     [] (const Context& context) -> Made
     {
         return [date = query (context, "date")] (gcse::Company& company)
         { return answer (company.invoicing ().cash_closing (date)); };
     }},
    {"POST", "/companies/{company}/cash-closing", "createCashClosing",
     Permission::InvoicesIssue, false, true, true, create_cash_closing},
    {"DELETE", "/companies/{company}/cash-closing/{closing}", "deleteCashClosing",
     Permission::InvoicesIssue, true, false, false, delete_cash_closing},
    /* What is open on one of these is what will be paid: not for everyone. */
    {"POST", "/companies/{company}/existing-invoices", "createExistingInvoice",
     Permission::InvoicesIssue, false, true, true,
     make_invoice<gcse::ExistingInvoice,
                  static_cast<gcse::Result<gcse::Invoice> (gcse::Invoicing::*) (
                      const gcse::ExistingInvoice&)> (
                      &gcse::Invoicing::enter_existing)>},

    {"GET", "/companies/{company}/payments", "listPayments",
     Permission::InvoicesRead, false, false, false, list_payments},
    {"POST", "/companies/{company}/payments", "createPayment",
     Permission::InvoicesIssue, false, true, true, create_payment},
    {"GET", "/companies/{company}/payments/{payment}", "getPayment",
     Permission::InvoicesRead, false, false, false,
     [] (const Context& context) -> Made
     {
         return [id = context.params[1]] (gcse::Company& company)
         { return answer_with_etag (company.invoicing ().payment (id)); };
     }},
    {"POST", "/companies/{company}/payments/{payment}/undo", "undoPayment",
     Permission::InvoicesIssue, true, false, true, undo_payment},
    {"POST", "/companies/{company}/payment-calculation", "calculatePayment",
     Permission::InvoicesRead, false, false, true,
     [] (const Context& context) -> Made
     {
         auto wanted {gcse::from_request<gcse::NewPayment> (context.request.body)};
         if (!wanted)
             return refuse (wanted.error ());
         return [wanted = *wanted] (gcse::Company& company)
         { return answer (company.invoicing ().work_out (wanted)); };
     }},
    {"GET", "/companies/{company}/reports/receivables", "getReceivables",
     Permission::InvoicesRead, false, false, false, open_items<PartyKind::Customer>},
    {"GET", "/companies/{company}/reports/payables", "getPayables",
     Permission::InvoicesRead, false, false, false, open_items<PartyKind::Supplier>},
    {"GET", "/companies/{company}/reports/eu-sales", "getEuSales",
     Permission::InvoicesRead, false, false, false,
     [] (const Context& context) -> Made
     {
         return [from = query (context, "from"),
                 to = query (context, "to")] (gcse::Company& company)
         { return answer (company.invoicing ().eu_sales (from, to)); };
     }},

    {"GET", "/companies/{company}/supplier-invoices", "listSupplierInvoices",
     Permission::InvoicesRead, false, false, false, list_bills},
    {"POST", "/companies/{company}/supplier-invoices", "createSupplierInvoice",
     Permission::InvoicesWrite, false, true, true,
     make_bill<gcse::NewBill, &gcse::Invoicing::create_bill>},
    {"GET", "/companies/{company}/supplier-invoices/{invoice}", "getSupplierInvoice",
     Permission::InvoicesRead, false, false, false,
     [] (const Context& context) -> Made
     {
         return [id = context.params[1]] (gcse::Company& company)
         { return answer_with_etag (company.invoicing ().bill (id)); };
     }},
    {"POST", "/companies/{company}/supplier-invoices/{invoice}/replacement",
     "replaceSupplierInvoice", Permission::InvoicesIssue, true, false, true,
     replace_bill},
    {"POST", "/companies/{company}/supplier-invoices/{invoice}/withdrawal",
     "withdrawSupplierInvoice", Permission::InvoicesIssue, true, false, true,
     withdraw_bill},
    {"POST", "/companies/{company}/supplier-invoice-calculation",
     "calculateSupplierInvoice", Permission::InvoicesRead, false, false, true,
     [] (const Context& context) -> Made
     {
         auto wanted {gcse::from_request<gcse::BillContent> (context.request.body)};
         if (!wanted)
             return refuse (wanted.error ());
         return [wanted = *wanted,
                 replaces = query (context, "replaces")] (gcse::Company& company)
         { return answer (company.invoicing ().work_out (wanted, replaces)); };
     }},
    {"POST", "/companies/{company}/existing-supplier-invoices",
     "createExistingSupplierInvoice", Permission::InvoicesIssue, false, true, true,
     make_bill<gcse::ExistingBill,
               static_cast<gcse::Result<gcse::Bill> (gcse::Invoicing::*) (
                   const gcse::ExistingBill&)> (&gcse::Invoicing::enter_existing)>},
};

} // namespace

std::span<const Route>
invoicing_routes ()
{
    return table;
}

} // namespace gcse::http
