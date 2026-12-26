// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file bank-routes.cpp
 *  @brief The routes of the bank import. Design: docs/design/17-bank-import.md.
 */

#include "routes.hpp"

#include <bank-fields.hpp>
#include <bank.hpp>
#include <document-files.hpp>

namespace json = boost::json;

namespace gcse::http
{

namespace
{

const char* const accounts {"bank-accounts"};

/* The file is in place before the request is looked at: without a
 * directory for documents nothing came. */
std::optional<gcse::Error>
no_documents (const Context& context)
{
    if (context.config.documents)
        return std::nullopt;
    return gcse::Error {"documents.unavailable",
                        "The company has no directory for documents.", ""};
}

/* What is chosen for a statement, in the address of the request that
 * brings it: the columns, as JSON. */
std::expected<gcse::BankChoices, Response>
bank_choices (const Context& context)
{
    gcse::BankChoices choices;
    if (auto layout {query (context, "layout")}; !layout.empty ())
    {
        auto read {gcse::from_request<gcse::BankLayout> (layout)};
        if (!read)
        {
            auto error {read.error ()};
            error.field = error.field.empty () ? "layout" : "layout." + error.field;
            return refuse (error);
        }
        choices.layout = std::move (*read);
    }
    return choices;
}

Made
list_accounts (const Context&)
{
    return [] (gcse::Company& company)
    {
        auto all {company.bank ().accounts ()};
        return all ? json_response (200, list_json (*all)) : problem (all.error ());
    };
}

Made
create_account (const Context& context)
{
    auto wanted {gcse::from_request<gcse::BankAccountContent> (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    return [wanted = *wanted, base = context.company] (gcse::Company& company)
    {
        auto made {company.bank ().create_account (wanted)};
        auto response {answer_with_etag (made, 201)};
        if (made)
        {
            response.headers.emplace_back (
                "Location", base + "/" + accounts + "/" + made->id);
            response.changed = {accounts, std::string {accounts} + "/" + made->id,
                                "history"};
        }
        return response;
    };
}

Made
get_account (const Context& context)
{
    return [id = context.params[1]] (gcse::Company& company)
    { return answer_with_etag (company.bank ().account (id)); };
}

Made
replace_account (const Context& context)
{
    auto wanted {gcse::from_request<gcse::BankAccountContent> (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    return [wanted = *wanted, id = context.params[1],
            etag = context.etag] (gcse::Company& company)
    {
        auto response {
            answer_with_etag (company.bank ().update_account (id, wanted, etag))};
        if (response.status < 300)
            response.changed = {accounts, std::string {accounts} + "/" + id,
                                "history"};
        return response;
    };
}

Made
delete_account (const Context& context)
{
    return [id = context.params[1], etag = context.etag] (gcse::Company& company)
    {
        auto response {no_content (company.bank ().delete_account (id, etag))};
        if (response.status < 300)
            response.changed = {accounts, std::string {accounts} + "/" + id,
                                "history"};
        return response;
    };
}

Made
check_statement (const Context& context)
{
    if (auto none {no_documents (context)})
        return refuse (*none);
    auto choices {bank_choices (context)};
    if (!choices)
        return std::unexpected (std::move (choices.error ()));
    return [choices = *choices, id = context.params[1], file = context.file,
            files = context.config.documents] (gcse::Company& company)
    {
        auto bytes {files->read (file->sha256)};
        if (!bytes)
            return problem (gcse::Error {"document.file-unreadable",
                                         "The file cannot be read.", ""});
        return answer (company.bank ().check_statement (id, *bytes, choices));
    };
}

Made
import_statement (const Context& context)
{
    if (auto none {no_documents (context)})
        return refuse (*none);
    auto choices {bank_choices (context)};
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
        return refuse ({"document.name-missing", "The document needs a name.",
                        "name"});
    return [made, choices = *choices, confirmed = confirmed->value_or (false),
            id = context.params[1], file = context.file, etag,
            base = context.company] (gcse::Company& company) mutable
    {
        made.file = *file;
        auto read_in {
            company.bank ().import_statement (id, made, choices, etag, confirmed)};
        auto response {answer (read_in, 201)};
        if (read_in)
        {
            response.headers.emplace_back (
                "Location", base + "/bank-statements/" + read_in->id);
            response.changed = {accounts, std::string {accounts} + "/" + id,
                                "bank-statements", "bank-lines", "documents",
                                "history"};
        }
        return response;
    };
}

Made
list_statements (const Context& context)
{
    gcse::BankStatementQuery wanted;
    wanted.bank_account = query (context, "bank_account");
    wanted.after = query (context, "after");
    auto limit {limit_of (context, 100)};
    if (!limit)
        return bad_query ("limit", "A number from 1 to 1000 is expected.");
    wanted.limit = *limit;
    return [wanted] (gcse::Company& company)
    {
        auto page {company.bank ().statements (wanted)};
        return page ? json_response (200, list_json (page->items, page->next))
                    : problem (page.error ());
    };
}

Made
get_statement (const Context& context)
{
    return [id = context.params[1]] (gcse::Company& company)
    { return answer (company.bank ().statement (id)); };
}

Made
list_lines (const Context& context)
{
    gcse::BankLineQuery wanted;
    wanted.bank_account = query (context, "bank_account");
    wanted.statement = query (context, "statement");
    wanted.from = query (context, "from");
    wanted.to = query (context, "to");
    wanted.state = query (context, "state");
    wanted.text = query (context, "text");
    wanted.after = query (context, "after");
    auto order {query (context, "order")};
    if (order == "desc")
        wanted.newest_first = true;
    else if (!order.empty () && order != "asc")
        return bad_query ("order", "asc or desc is expected.");
    auto suggestions {yes_or_no (context, "suggestions")};
    if (!suggestions)
        return bad_query ("suggestions", "true or false is expected.");
    wanted.suggestions = suggestions->value_or (false);
    auto limit {limit_of (context, 100)};
    if (!limit)
        return bad_query ("limit", "A number from 1 to 1000 is expected.");
    wanted.limit = *limit;
    return [wanted] (gcse::Company& company)
    {
        auto page {company.bank ().lines (wanted)};
        return page ? json_response (200, list_json (page->items, page->next))
                    : problem (page.error ());
    };
}

Made
get_line (const Context& context)
{
    return [id = context.params[1]] (gcse::Company& company)
    { return answer (company.bank ().line (id)); };
}

/* What changes when something is done with lines, or that is taken back:
 * the lines and their accounts, and the voucher and the invoices if there
 * are any. */
std::vector<std::string>
changed_by (const gcse::BankMatch& match)
{
    std::vector<std::string> changed {accounts, "bank-lines", "bank-matches",
                                      "history"};
    if (!match.voucher.empty ())
    {
        changed.push_back ("vouchers");
        changed.push_back ("vouchers/" + match.voucher);
    }
    if (!match.payment.empty ())
        for (const char* more : {"payments", "invoices", "supplier-invoices"})
            changed.push_back (more);
    return changed;
}

Made
create_match (const Context& context)
{
    auto wanted {gcse::from_request<gcse::NewBankMatch> (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    /* A payment of invoices is entered by one who may enter payments. */
    if (wanted->how == "payment" &&
        !role_has (context.identity.role, Permission::InvoicesIssue))
        return std::unexpected (problem (
            gcse::Error {"auth.forbidden",
                         "The caller's role does not allow payments of invoices.",
                         ""},
            context.identity.request_id));
    return [wanted = *wanted, base = context.company] (gcse::Company& company)
    {
        auto made {company.bank ().create_match (wanted)};
        auto response {answer_with_etag (made, 201)};
        if (made)
        {
            response.headers.emplace_back ("Location",
                                           base + "/bank-matches/" + made->id);
            response.changed = changed_by (*made);
        }
        return response;
    };
}

Made
get_match (const Context& context)
{
    return [id = context.params[1]] (gcse::Company& company)
    { return answer_with_etag (company.bank ().match (id)); };
}

Made
delete_match (const Context& context)
{
    return [id = context.params[1], etag = context.etag] (gcse::Company& company)
    {
        auto before {company.bank ().match (id)};
        auto response {no_content (company.bank ().delete_match (id, etag))};
        if (response.status < 300 && before)
            response.changed = changed_by (*before);
        return response;
    };
}

/* The bank's balance and that of the books on a day, and what explains the
 * difference. */
Made
reconciliation (const Context& context)
{
    auto pdf {as_pdf (context)};
    if (!pdf)
        return std::unexpected (pdf.error ());
    return [id = context.params[1], date = query (context, "date"),
            pdf = *pdf] (gcse::Company& company)
    {
        /* On paper all of it is listed; a screen shows the first of each. */
        auto told {company.bank ().reconciliation (id, date,
                                                   pdf ? pdf->lines + 1 : 1000)};
        if (!pdf || !told)
            return answer (told);
        if (told->bank_only.size () + told->book_only.size () > pdf->lines)
            return problem (gcse::Error {"report.too-large",
                                         "The report has more lines than can be made "
                                         "in one piece. Do something with the lines "
                                         "first.", ""});
        return pdf_answer (company, *pdf,
                           {"bank-reconciliation", "bank-reconciliation", told->name,
                            "", told->date},
                           gcse::to_told (*told), {});
    };
}

const Route table[] {
    {"GET", "/companies/{company}/bank-accounts", "listBankAccounts",
     Permission::BankRead, false, false, false, list_accounts},
    {"POST", "/companies/{company}/bank-accounts", "createBankAccount",
     Permission::BankWrite, false, true, true, create_account},
    {"GET", "/companies/{company}/bank-accounts/{bank_account}", "getBankAccount",
     Permission::BankRead, false, false, false, get_account},
    {"PUT", "/companies/{company}/bank-accounts/{bank_account}",
     "replaceBankAccount", Permission::BankWrite, true, false, true,
     replace_account},
    {"DELETE", "/companies/{company}/bank-accounts/{bank_account}",
     "deleteBankAccount", Permission::BankWrite, true, false, false,
     delete_account},
    {"POST", "/companies/{company}/bank-accounts/{bank_account}/statement-check",
     "checkBankStatement", Permission::BankWrite, false, false, false,
     check_statement, true},
    {"POST", "/companies/{company}/bank-accounts/{bank_account}/statements",
     "importBankStatement", Permission::BankWrite, false, true, false,
     import_statement, true},
    {"GET", "/companies/{company}/bank-statements", "listBankStatements",
     Permission::BankRead, false, false, false, list_statements},
    {"GET", "/companies/{company}/bank-statements/{bank_statement}",
     "getBankStatement", Permission::BankRead, false, false, false,
     get_statement},
    {"GET", "/companies/{company}/bank-lines", "listBankLines",
     Permission::BankRead, false, false, false, list_lines},
    {"GET", "/companies/{company}/bank-lines/{bank_line}", "getBankLine",
     Permission::BankRead, false, false, false, get_line},
    {"POST", "/companies/{company}/bank-matches", "createBankMatch",
     Permission::BankWrite, false, true, true, create_match},
    {"GET", "/companies/{company}/bank-matches/{bank_match}", "getBankMatch",
     Permission::BankRead, false, false, false, get_match},
    {"DELETE", "/companies/{company}/bank-matches/{bank_match}", "deleteBankMatch",
     Permission::BankWrite, true, false, false, delete_match},
    {"GET", "/companies/{company}/bank-accounts/{bank_account}/reconciliation",
     "getBankReconciliation", Permission::BankRead, false, false, false,
     reconciliation},
};

} // namespace

std::span<const Route>
bank_routes ()
{
    return table;
}

} // namespace gcse::http
