// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file cash-method.cpp
 *  @brief The cash method: an invoice is entered in the books when it is
 *  paid, and at the end of the year if it has not been. See invoicing.hpp.
 *
 *  An invoice has two parts at any time: what is owed of it on the accounts
 *  for that, and what is not in the books yet. All the lines that it is to be
 *  posted as are kept with it, and each payment takes its share of those that
 *  are left; the last one takes the rest. Design: docs/design/16-invoices.md,
 *  section 16.
 */

#include "document-files.hpp"
#include "invoicing-impl.hpp"

#include <gnc-se-documents.hpp>
#include <gnc-se.hpp>

#include <algorithm>
#include <cstdlib>

namespace gcse
{

namespace
{
int
sign (int64_t amount)
{
    return (amount > 0) - (amount < 0);
}

std::string
text_of (const GDate& date)
{
    return vat::format_date (std::chrono::year_month_day {
        std::chrono::year {static_cast<int> (g_date_get_year (&date))},
        std::chrono::month {static_cast<unsigned> (g_date_get_month (&date))},
        std::chrono::day {static_cast<unsigned> (g_date_get_day (&date))}});
}

int64_t
sum_of (const std::vector<KeptLine>& lines)
{
    int64_t sum {0};
    for (const auto& line : lines)
        sum += from_money (line.amount);
    return sum;
}

/* Adds some lines to others, by account. */
void
add (std::vector<KeptLine>& to, const std::vector<KeptLine>& more, int times)
{
    for (const auto& [account, amount] : more)
    {
        auto there {std::ranges::find (to, account, &KeptLine::account)};
        if (there == to.end ())
            there = to.insert (to.end (), {account, "0.00"});
        there->amount = money (from_money (there->amount) +
                               times * from_money (amount));
    }
}

/* The last days of the fiscal years from the one that @a from is in, up to
 * @a to, that are not posted. */
std::vector<std::string>
year_ends (const QofBook* book, const std::string& from, const std::string& to)
{
    std::vector<std::string> ends;
    if (from.empty () || from > to)
        return ends;
    auto day {g_date (from)};
    for (int years {0}; years < 200; ++years)
    {
        auto end {gnc_se_book_get_fiscal_year (book, day).end};
        auto text {text_of (end)};
        if (text > to)
            break;
        if (!gnc_se_date_is_locked (book, end))
            ends.push_back (text);
        day = end;
        g_date_add_days (&day, 1);
    }
    return ends;
}
} // namespace

/* So much of the lines as @a part is of @a whole, which is what they come to
 * the one way or the other: to the öre, with what the roundings leave on the
 * largest of them. */
std::vector<KeptLine>
part_of_lines (const std::vector<KeptLine>& lines, int64_t part, int64_t whole)
{
    if (!part || !whole)
        return {};
    if (part == whole)
        return lines;
    auto times {whole < 0 ? -part : part}, by {std::abs (whole)};
    auto left {reckon::part_of (sum_of (lines), times, by)};
    std::vector<KeptLine> result;
    std::pair<int64_t, size_t> largest {-1, 0};
    for (const auto& [account, amount] : lines)
    {
        auto share {reckon::part_of (from_money (amount), times, by)};
        largest = std::max (largest, {std::abs (from_money (amount)), result.size ()},
                            [] (const auto& a, const auto& b)
                            { return a.first < b.first; });
        left -= share;
        result.push_back ({account, money (share)});
    }
    if (!result.empty ())
    {
        auto& one {result[largest.second].amount};
        one = money (from_money (one) + left);
    }
    std::erase_if (result, [] (const KeptLine& line)
                   { return from_money (line.amount) == 0; });
    return result;
}

/* --- Kept up to date ---------------------------------------------------- */

void
Invoicing::Impl::Held_invoices::take_closing (const GncSeRecord& record)
{
    auto kept {from_kept<KeptClosing> (record.body)};
    if (!kept)
    {
        g_warning ("The end of the year %s cannot be read.", record.id.c_str ());
        return;
    }
    auto& of {closings[record.id]};
    for (const auto& part : kept->parts)
    {
        Closed one {kept->date, record.id, from_money (part.value),
                    from_money (part.state)};
        auto& all {closed[part.invoice]};
        all.insert (std::upper_bound (all.begin (), all.end (), one), one);
        of.push_back (part.invoice);
    }
}

void
Invoicing::Impl::Held_invoices::forget_closing (const std::string& id)
{
    auto found {closings.find (id)};
    if (found == closings.end ())
        return;
    for (const auto& invoice : found->second)
        if (auto of {closed.find (invoice)}; of != closed.end ())
        {
            std::erase_if (of->second,
                           [&] (const Closed& one) { return one.closing == id; });
            if (of->second.empty ())
                closed.erase (of);
        }
    closings.erase (found);
}

/* --- Which method ------------------------------------------------------- */

std::string
Invoicing::Impl::method_on (const std::vector<MethodChange>& methods,
                            const std::string& date)
{
    std::string method {"invoice"};
    for (const auto& change : methods)
        if (change.from <= date)
            method = change.method;
    return method;
}

bool
Invoicing::Impl::by_cash (const std::string& date, const std::string& credits) const
{
    if (auto of {invoices.all.find (credits)}; of != invoices.all.end ())
        return of->second.cash && !invoices.closed.contains (credits);
    return method_on (settings ().methods, date) == "cash";
}

std::optional<Error>
Invoicing::Impl::wrong_methods (std::vector<MethodChange>& methods,
                                const std::vector<MethodChange>& before) const
{
    auto book {books.engine_book ()};
    for (size_t i {0}; i < methods.size (); ++i)
    {
        auto& [from, method] {methods[i]};
        auto at {"methods[" + std::to_string (i) + "]."};
        if (auto wrong {tidy_date (from, "from")}; wrong || from.empty ())
            return Error {"date.invalid", "The date is not a date.", at + "from"};
        if (method != "cash" && method != "invoice")
            return Error {"request.invalid", "invoice or cash is expected.",
                          at + "method"};
        if (i && from <= methods[i - 1].from)
            return Error {"request.invalid", "They are expected in order.",
                          at + "from"};
        if (std::ranges::find (before, methods[i]) == before.end () &&
            text_of (gnc_se_book_get_fiscal_year (book, g_date (from)).start) != from)
            return Error {"invoice-settings.method-within-year",
                          "The method is changed at the beginning of a fiscal year.",
                          at + "from"};
    }
    if (methods == before)
        return std::nullopt;
    for (const auto& [id, held] : invoices.all)
        if (held.row.state == "issued" && !held.row.existing &&
            !invoices.voids.contains (id) &&
            method_on (methods, held.row.date) != method_on (before, held.row.date))
            return Error {"invoice-settings.method-used",
                          "There are invoices from that time, which have been "
                          "entered by the other method.", "methods"};
    return std::nullopt;
}

/* --- What is in the books ------------------------------------------------ */

Invoicing::Impl::Owed
Invoicing::Impl::in_books (const std::string& id, const std::string& date) const
{
    auto then {[&] (const std::string& when)
               { return date.empty () || when <= date; }};
    const auto& held {invoices.all.at (id)};
    Owed owed;
    if (!held.cash)
        return {open_of (id, date).value, of_state (id, date).open ()};
    if (auto of {invoices.closed.find (id)}; of != invoices.closed.end ())
        for (const auto& one : of->second)
            if (then (one.date))
            {
                owed.value += one.value;
                owed.state += one.state;
            }
    if (auto of {invoices.settled.find (id)}; of != invoices.settled.end ())
        for (const auto& one : of->second)
            if (then (one.date))
                owed.value -= one.value - one.cash;
    if (auto of {invoices.by_state.find (id)}; of != invoices.by_state.end ())
        for (const auto& one : of->second)
            if (then (one.date))
                owed.state -= one.state - one.cash;
    if (auto by {invoices.credited_by.find (id)}; by != invoices.credited_by.end ())
        for (const auto& note : by->second)
            if (const auto& credit {invoices.all.at (note)};
                !credit.cash && then (credit.row.date))
                owed.state -= credit.deduction;
    return owed;
}

Invoicing::Impl::Owed
Invoicing::Impl::not_in_books (const std::string& id, const std::string& date) const
{
    if (!invoices.all.at (id).cash)
        return {};
    auto open {open_of (id, date)};
    auto owed {in_books (id, date)};
    /* Of one in another currency that was paid the books have what came. */
    return {open.amount ? open.value - owed.value : 0,
            of_state (id, date).open () - owed.state};
}

std::vector<KeptLine>
Invoicing::Impl::lines_left (const std::string& id, const std::string& date) const
{
    auto then {[&] (const std::string& when)
               { return date.empty () || when <= date; }};
    std::vector<KeptLine> left;
    if (invoices.all.at (id).supplier)
        left = kept_bill (id).value_or (KeptBill {}).lines;
    else
        left = kept_invoice (id).value_or (KeptInvoice {}).lines;
    if (auto by {invoices.credited_by.find (id)}; by != invoices.credited_by.end ())
        for (const auto& note : by->second)
            if (const auto& credit {invoices.all.at (note)};
                credit.cash && credit.deduction && then (credit.row.date))
                add (left, kept_invoice (note).value_or (KeptInvoice {}).state_lines, 1);
    std::set<std::string> payments;
    if (auto of {invoices.settled.find (id)}; of != invoices.settled.end ())
        for (const auto& one : of->second)
            if (then (one.date))
                payments.insert (one.payment);
    if (auto of {invoices.by_state.find (id)}; of != invoices.by_state.end ())
        for (const auto& one : of->second)
            if (then (one.date))
                payments.insert (one.payment);
    for (const auto& payment : payments)
        if (auto kept {from_kept<KeptPayment> (records ().record (payment)->body)})
            for (const auto& part : kept->parts)
                if (part.invoice == id)
                    add (left, part.lines, -1);
    if (auto of {invoices.closed.find (id)}; of != invoices.closed.end ())
        for (const auto& one : of->second)
            if (then (one.date))
                if (auto kept {from_kept<KeptClosing> (
                        records ().record (one.closing)->body)})
                    for (const auto& part : kept->parts)
                        if (part.invoice == id)
                            add (left, part.lines, -1);
    std::erase_if (left, [] (const KeptLine& line)
                   { return from_money (line.amount) == 0; });
    return left;
}

std::vector<KeptLine>
Invoicing::Impl::lines_for (const std::string& id, int64_t value) const
{
    if (!value)
        return {};
    const auto& held {invoices.all.at (id)};
    auto whole {not_in_books (id).both ()};
    bool same {sign (whole) == sign (value)};
    if (same && std::abs (value) <= std::abs (whole))
        return part_of_lines (lines_left (id), value, whole);
    /* More than there is left, or the other way: by what it was. */
    auto first {held.supplier ? kept_bill (id).value_or (KeptBill {}).lines
                              : kept_invoice (id).value_or (KeptInvoice {}).lines};
    auto result {same ? lines_left (id) : std::vector<KeptLine> {}};
    add (result, part_of_lines (first, same ? value - whole : value,
                                held.value + held.deduction), 1);
    return result;
}

std::string
Invoicing::Impl::year_to_close (const std::string& id, const std::string& date) const
{
    const auto& held {invoices.all.at (id)};
    if (!held.cash || held.row.date >= date)
        return {};
    for (const auto& end : year_ends (books.engine_book (), held.row.date, date))
        if (end < date)
            if (auto left {not_in_books (id, end)}; left.value || left.state)
                return end;
    return {};
}

std::vector<std::string>
Invoicing::cash_closings_due (const std::string& date) const
{
    m->refresh ();
    std::string first;
    std::vector<const std::string*> cash;
    for (const auto& [id, held] : m->invoices.all)
        if (held.cash)
        {
            cash.push_back (&id);
            if (first.empty () || held.row.date < first)
                first = held.row.date;
        }
    std::vector<std::string> due;
    for (const auto& end : year_ends (m->books.engine_book (), first, date))
        if (std::any_of (cash.begin (), cash.end (), [&] (const std::string* id)
                         {
                             if (m->invoices.all.at (*id).row.date > end)
                                 return false;
                             auto left {m->not_in_books (*id, end)};
                             return left.value || left.state;
                         }))
            due.push_back (end);
    return due;
}

/* --- The papers ----------------------------------------------------------- */

bool
Invoicing::is_of_bill (const std::string& document) const
{
    m->refresh ();
    auto found {m->invoices.of_bill.lower_bound ({document, ""})};
    return found != m->invoices.of_bill.end () && found->first == document;
}

bool
Invoicing::Impl::link_papers (const std::string& invoice, Transaction* trans)
{
    auto book {books.engine_book ()};
    auto link {[&] (const std::string& document)
               {
                   auto fault {gnc_se_document_link (document, trans)};
                   return fault == GncSeDocumentFault::NONE ||
                       fault == GncSeDocumentFault::LINKED_ALREADY;
               }};
    const auto& held {invoices.all.at (invoice)};
    if (held.supplier)
    {
        auto kept {kept_bill (invoice)};
        return kept && std::ranges::all_of (kept->documents, link);
    }
    for (auto belongs : records ().of_owner (invoice))
        if (belongs->kind == kinds::invoice_file)
            if (auto file {from_kept<KeptInvoiceFile> (belongs->body)})
            {
                if (!file->document.empty ())
                    return link (file->document);
                for (const auto& [id, there] : gnc_se_book_get_documents (book)
                                                   .documents ())
                    if (there.sha256 == file->sha256)
                        return link (id);
                GncSeDocument made;
                made.name = clean_file_name (
                    said (held.row.credit ? _("Credit note %s") : _("Invoice %s"),
                          held.row.number) + ".pdf");
                made.kind = "application/pdf";
                made.size = file->size;
                made.sha256 = file->sha256;
                auto added {gnc_se_document_add (book, made)};
                return added && link (added->id);
            }
    return true;
}

std::vector<std::string>
Invoicing::Impl::papers_of (const Transaction* trans) const
{
    std::vector<std::string> papers;
    if (!trans)
        return papers;
    std::set<std::string> files;
    for (auto record : records ().of_kind (kinds::invoice_file))
        if (auto file {from_kept<KeptInvoiceFile> (record->body)};
            file && file->document.empty ())
            files.insert (file->sha256);
    const auto& store {gnc_se_book_get_documents (books.engine_book ())};
    for (auto link : store.links_of_trans (id_text (xaccTransGetGUID (trans))))
        if (auto document {store.document (link->document)};
            document && files.contains (document->sha256))
            papers.push_back (document->id);
    return papers;
}

void
Invoicing::Impl::forget_papers (const std::vector<std::string>& papers)
{
    auto book {books.engine_book ()};
    for (const auto& id : papers)
        if (gnc_se_book_get_documents (book).links_of_document (id).empty ())
            gnc_se_document_remove (book, id);
}

/* --- The end of the year --------------------------------------------------- */

std::string
Invoicing::Impl::closing_voucher (const std::string& invoice) const
{
    auto of {invoices.closed.find (invoice)};
    if (of == invoices.closed.end ())
        return {};
    auto record {records ().record (of->second.back ().closing)};
    return record ? record->trans : std::string {};
}

Invoicing::Impl::WorkedClosing
Invoicing::Impl::work_out_closing (const std::string& date, bool suppliers) const
{
    WorkedClosing worked;
    worked.kept.date = date;
    worked.kept.suppliers = suppliers;
    std::vector<KeptLine> owed, lines;
    int64_t total {0};
    for (const auto& place : suppliers ? invoices.bills : invoices.order)
    {
        const auto& held {invoices.all.at (std::get<3> (place))};
        const auto& row {held.row};
        if (!held.cash || row.date > date)
            continue;
        auto left {not_in_books (row.id, date)};
        if (!left.value && !left.state)
            continue;
        auto open {open_of (row.id, date)};
        KeptClosing::Part part {row.id, money (open.amount), money (left.value),
                                left.state ? money (left.state) : "",
                                lines_left (row.id, date)};
        /* A claim of the company in debit, what it owes in credit. */
        int way {held.supplier == row.credit ? 1 : -1};
        if (left.value)
            add (owed, {{held.receivable, money (left.value)}}, way);
        if (left.state)
            add (owed, {{held.state_account, money (left.state)}}, way);
        add (lines, part.lines, 1);
        auto value {(row.credit ? -1 : 1) * left.both ()};
        total += value;
        worked.told.invoices.push_back ({row.id, row.number, row.name, row.credit,
                                         row.date, row.currency, money (open.amount),
                                         money (value)});
        worked.kept.parts.push_back (std::move (part));
    }
    worked.told.total = money (total);
    owed.insert (owed.end (), lines.begin (), lines.end ());
    for (const auto& [id, amount] : owed)
    {
        if (from_money (amount) == 0)
            continue;
        worked.lines.push_back ({id, amount, "", "", "", ""});
        auto account {books.account_with_id (id)};
        worked.told.lines.push_back (
            {id, account ? xaccAccountGetCode (account) : "",
             account ? xaccAccountGetName (account) : "", amount});
    }
    return worked;
}

CashClosing
Invoicing::Impl::told_closing (const GncSeRecord& record) const
{
    auto kept {from_kept<KeptClosing> (record.body).value_or (KeptClosing {})};
    CashClosing told;
    told.id = record.id;
    told.of = kept.suppliers ? "suppliers" : "customers";
    told.date = kept.date;
    told.invoices = static_cast<int> (kept.parts.size ());
    int64_t total {0};
    for (const auto& part : kept.parts)
        if (auto held {invoices.all.find (part.invoice)}; held != invoices.all.end ())
            total += (held->second.row.credit ? -1 : 1) *
                (from_money (part.value) + from_money (part.state));
    told.total = money (total);
    told.voucher = record.trans;
    told.voucher_label = books.voucher_label (record.trans);
    told.made_at.seconds = record.made;
    told.made_by = record.made_by;
    told.etag = checksum_of (boost::json::serialize (to_told (told)), 20);
    return told;
}

CashClosingPlan
Invoicing::Impl::closing_plan (const std::string& year_end) const
{
    CashClosingPlan plan;
    plan.date = year_end;
    plan.cash = method_on (settings ().methods, year_end) == "cash";
    plan.posted = gnc_se_date_is_locked (books.engine_book (), g_date (year_end));
    plan.customers = work_out_closing (year_end, false).told;
    plan.suppliers = work_out_closing (year_end, true).told;
    for (auto record : records ().of_kind (kinds::cash_closing))
        if (auto told {told_closing (*record)}; told.date == year_end)
            plan.made.push_back (std::move (told));
    std::ranges::stable_sort (plan.made, {}, [] (const CashClosing& one)
                              { return std::pair {one.made_at.seconds, one.of}; });
    plan.etag = checksum_of (boost::json::serialize (to_told (plan)), 20);
    return plan;
}

Result<CashClosingPlan>
Invoicing::cash_closing (const std::string& date) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto wanted {date};
    if (auto wrong {tidy_date (wanted, "date")})
        return std::unexpected (*wrong);
    auto due {cash_closings_due (vat::format_date (m->today ()))};
    if (wanted.empty ())
        wanted = due.empty () ? vat::format_date (m->today ()) : due.front ();
    auto plan {m->closing_plan (text_of (
        gnc_se_book_get_fiscal_year (m->books.engine_book (), g_date (wanted)).end))};
    plan.due = std::move (due);
    return plan;
}

Result<CashClosings>
Invoicing::create_cash_closing (const NewCashClosing& wanted)
{
    auto plan {cash_closing (wanted.date)};
    if (!plan)
        return std::unexpected (plan.error ());
    if (plan->etag != wanted.etag)
        return refused ("conflict", "Something has been done with the invoices since "
                                    "it was looked at.");
    if (plan->posted)
        return refused ("voucher.date-locked",
                        "The date is in a period that is posted.", "date");
    if (plan->date > vat::format_date (m->today ()))
        return refused ("cash-closing.too-early", "The year has not ended.", "date");
    if (plan->customers.invoices.empty () && plan->suppliers.invoices.empty ())
        return refused ("cash-closing.nothing",
                        "Nothing is left to enter at the end of that year.", "date");
    auto chosen {m->settings ()};
    struct One
    {
        Impl::WorkedClosing worked;
        std::unique_ptr<Books::Ready> voucher;
    };
    std::vector<One> all;
    for (bool suppliers : {false, true})
    {
        auto worked {m->work_out_closing (plan->date, suppliers)};
        if (worked.kept.parts.empty ())
            continue;
        One one {std::move (worked), nullptr};
        /* Credit notes may come to as much as invoices on every account. */
        if (!one.worked.lines.empty ())
        {
            auto ready {m->books.ready (
                {plan->date,
                 suppliers ? _("Supplier invoices not paid at the end of the year")
                           : _("Customer invoices not paid at the end of the year"),
                 suppliers ? chosen.supplier_invoice_series : chosen.invoice_series,
                 one.worked.lines})};
            if (!ready)
                return std::unexpected (ready.error ());
            one.voucher = std::move (*ready);
        }
        all.push_back (std::move (one));
    }
    std::vector<std::string> made;
    auto done {m->books.command ([&] () -> Result<void> {
        for (const auto& one : all)
        {
            Transaction* trans {nullptr};
            if (one.voucher && !(trans = m->books.enter (*one.voucher)))
                return refused ("invoicing.failed", "They were not entered.");
            GncSeRecord record;
            record.kind = kinds::cash_closing;
            record.body = to_kept (one.worked.kept);
            /* Translators: the last day of the year, how many invoices, and
             * what they come to. */
            made.push_back (gnc_se_record_seal (
                m->books.engine_book (), record, trans,
                said (one.worked.kept.suppliers
                          ? _("Supplier invoices not paid on %s were entered: %s, %s.")
                          : _("Customer invoices not paid on %s were entered: %s, %s."),
                      plan->date, std::to_string (one.worked.kept.parts.size ()),
                      one.worked.told.total)));
            if (made.back ().empty ())
                return refused ("invoicing.failed", "They were not entered.");
        }
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    m->refresh ();
    CashClosings result;
    for (const auto& id : made)
        result.closings.push_back (m->told_closing (*m->records ().record (id)));
    return result;
}

Result<void>
Invoicing::delete_cash_closing (const std::string& id, const std::string& etag)
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto record {m->records ().record (id)};
    if (!record || record->kind != kinds::cash_closing)
        return refused ("cash-closing.not-found", "There is no such end of a year.");
    auto told {m->told_closing (*record)};
    if (told.etag != etag)
        return refused ("conflict", "Something has been done with it since it was "
                                    "looked at.");
    if (auto trans {m->books.transaction_with_id (record->trans)};
        trans && gnc_se_trans_is_locked (trans))
        return refused ("cash-closing.posted", "Its voucher is posted, and is as it "
                                               "is.");
    const auto& held {m->invoices};
    for (const auto& invoice : held.closings.at (id))
    {
        bool used {false};
        if (auto of {held.settled.find (invoice)}; of != held.settled.end ())
            used = std::ranges::any_of (of->second, [] (const Impl::Settled& one)
                                        { return one.value != one.cash; });
        if (auto of {held.by_state.find (invoice)}; of != held.by_state.end ())
            used = used ||
                std::ranges::any_of (of->second, [] (const Impl::SettledByState& one)
                                     { return one.state != one.cash; });
        if (auto by {held.credited_by.find (invoice)}; by != held.credited_by.end ())
            used = used ||
                std::ranges::any_of (by->second, [&] (const std::string& note)
                                     { return !held.all.at (note).cash; });
        if (used)
            return refused ("cash-closing.used",
                            "Something has been paid or credited of " +
                                held.all.at (invoice).row.number +
                                " since. Take that back first.");
    }
    return m->books.command ([&] () -> Result<void> {
        /* Translators: the last day of a year. */
        if (!gnc_se_record_withdraw (
                m->books.engine_book (), id,
                said (_("What was entered of invoices not paid on %s was taken away."),
                      told.date)))
            return refused ("invoicing.failed", "It was not taken away.");
        return {};
    });
}

} // namespace gcse
