// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file supplier-invoices.cpp
 *  @brief The invoices that the company gets: what they come to, where they
 *  are posted, and how one is replaced or taken back.
 *
 *  Design: docs/design/16-invoices.md.
 */

#include <config.h>

#include "invoicing-impl.hpp"

#include "payment-reference.hpp"

#include <gnc-se-documents.hpp>
#include <gnc-se.hpp>

#include <algorithm>

namespace gcse
{

namespace
{

constexpr int money_decimals {2};
/* The terms when the supplier has none: those of the Interest Act. */
constexpr int usual_days {30};
/* What the lines may differ from the total without an explanation. */
constexpr int64_t largest_rounding {100};

const char* no_such_bill {"There is no such invoice."};

} // namespace

/* --- What is remembered ----------------------------------------------- */

int64_t
Invoicing::Impl::Held_invoices::last_serial () const
{
    int64_t last {0};
    for (const auto& place : bills)
        last = std::max (last, all.at (std::get<3> (place)).serial);
    return last;
}

void
Invoicing::Impl::Held_invoices::take_bill (const GncSeRecord& record)
{
    auto kept {from_kept<KeptBill> (record.body)};
    if (!kept)
    {
        g_warning ("The invoice %s cannot be read.", record.id.c_str ());
        kept.emplace ();
    }
    Held held;
    auto& row {held.row};
    row.id = record.id;
    row.state = "issued";
    row.credit = kept->content.credit;
    row.existing = kept->existing;
    row.number = kept->content.number;
    row.customer = kept->content.supplier;
    row.name = kept->name;
    row.date = kept->content.date;
    row.due = kept->content.due;
    row.currency = kept->content.currency;
    row.total = kept->amounts.total;
    row.credits = kept->content.credits;
    held.supplier = true;
    held.cash = kept->cash;
    for (const auto& document : kept->documents)
        of_bill.insert ({document, record.id});
    held.serial = kept->serial;
    held.booked = kept->content.booked;
    held.reference = kept->content.reference;
    held.pay_to = kept->pay_to;
    held.receivable = kept->payable;
    const auto& in_books {kept->amounts.total_value};
    held.total = from_money (kept->existing ? kept->open : row.total);
    held.value = kept->existing ? from_money (kept->open_value)
        : in_books.empty ()     ? held.total
                                : from_money (in_books);
    if (!row.credits.empty ())
        credited_by[row.credits].insert (record.id);
    Place place {false, row.date, kept->serial, record.id};
    bills.insert (place);
    places[record.id] = std::move (place);
    all[record.id] = std::move (held);
}

std::optional<KeptBill>
Invoicing::Impl::kept_bill (const std::string& id) const
{
    auto record {records ().record (id)};
    if (!record || record->kind != kinds::supplier_invoice)
        return std::nullopt;
    return from_kept<KeptBill> (record->body);
}

/* --- Checked and worked out ------------------------------------------- */

/* The content as it is to be kept, or why it cannot be read. */
Result<BillContent>
Invoicing::Impl::check (const BillContent& content) const
{
    auto wanted {content};
    wanted.number = one_line (wanted.number);
    wanted.reference = one_line (wanted.reference);
    wanted.note = trimmed (wanted.note);
    wanted.currency = trimmed (wanted.currency);
    for (auto wrong : {tidy_date (wanted.date, "date"),
                       tidy_date (wanted.booked, "booked"),
                       tidy_date (wanted.due, "due"),
                       tidy_number (wanted.rate, reckon::rate_decimals, 0, "rate"),
                       tidy_number (wanted.total, money_decimals, 2, "total"),
                       wrong_currency (wanted.currency)})
        if (wrong)
            return std::unexpected (*wrong);
    if (!wanted.rate.empty () &&
        !is_rate (wanted.rate))
        return refused ("invoice.rate-invalid", "A rate is more than 0, and at "
                                                "most 10,000.", "rate");
    if (!wanted.supplier.empty () && !suppliers.contains (wanted.supplier))
        return refused ("supplier.not-found", "There is no such supplier.",
                        "supplier");
    if (!wanted.credits.empty ())
    {
        if (!wanted.credit)
            return refused ("request.invalid", "Only a credit note credits an "
                                               "invoice.", "credits");
        auto of {invoices.all.find (wanted.credits)};
        if (of == invoices.all.end () || !of->second.supplier)
            return refused ("invoice.not-found", no_such_bill, "credits");
        const auto& row {of->second.row};
        if (row.credit)
            return refused ("invoice.is-credit", "A credit note is not credited.",
                            "credits");
        if (invoices.voids.contains (row.id))
            return refused ("supplier-invoice.voided",
                            "The invoice has been taken back.", "credits");
        if (!wanted.supplier.empty () && wanted.supplier != row.customer)
            return refused ("supplier-invoice.other-supplier",
                            "The invoice that it credits is from another "
                            "supplier.", "credits");
        wanted.supplier = row.customer;
        if (!wanted.currency.empty () && wanted.currency != row.currency)
            return refused ("supplier-invoice.other-currency",
                            "The invoice that it credits is in another currency.",
                            "currency");
        wanted.currency = row.currency;
    }
    for (size_t i {0}; i < wanted.lines.size (); ++i)
    {
        auto& line {wanted.lines[i]};
        line.text = one_line (line.text);
        for (auto wrong : {tidy_number (line.amount, money_decimals, 2,
                                        at_line (i, "amount")),
                           tidy_number (line.vat_amount, money_decimals, 2,
                                        at_line (i, "vat_amount"))})
            if (wrong)
                return std::unexpected (*wrong);
        if (!line.vat.empty () && !rules ().purchase (line.vat))
            return refused ("vat-code.unknown", "There is no such VAT code.",
                            at_line (i, "vat"));
        if (!line.account.empty ())
            if (auto wrong {wrong_account (line.account, at_line (i, "account"))})
                return std::unexpected (*wrong);
    }
    return wanted;
}

/* Content that has been through check(). Nothing is refused: what stops it
 * from being entered is told, the first thing first. */
Invoicing::Impl::WorkedBill
Invoicing::Impl::work_out (const BillContent& content,
                           const std::string& instead_of) const
{
    WorkedBill worked;
    worked.filled = content;
    auto& filled {worked.filled};
    auto& told {worked.told};
    auto book {books.engine_book ()};
    auto stops {[&] (const char* code, std::string detail, std::string field)
                { told.hindrances.push_back ({code, std::move (detail),
                                              std::move (field)}); }};
    auto remark {[&] (const char* code)
                 {
                     if (std::find (told.remarks.begin (), told.remarks.end (),
                                    code) == told.remarks.end ())
                         told.remarks.push_back (code);
                 }};
    auto chosen {settings ()};
    if (auto found {suppliers.find (content.supplier)}; found != suppliers.end ())
        worked.supplier = &found->second;
    static const Party nobody;
    const auto& supplier {worked.supplier ? *worked.supplier : nobody};
    if (!worked.supplier)
        stops ("supplier-invoice.supplier-missing", "It is not said who it is from.",
               "supplier");
    if (filled.number.empty ())
        stops ("supplier-invoice.number-missing",
               "The number of the invoice is needed.", "number");
    else if (worked.supplier)
        for (const auto& place : invoices.bills)
        {
            const auto& row {invoices.all.at (std::get<3> (place)).row};
            if (row.customer == supplier.id && row.id != instead_of &&
                !invoices.voids.contains (row.id) &&
                folded_text (row.number) == folded_text (filled.number))
            {
                remark ("supplier-invoice.number-used");
                break;
            }
        }

    worked.cash = !filled.date.empty () && by_cash (filled.date, filled.credits);
    if (worked.cash && !invoices.all.contains (filled.credits) &&
        std::ranges::any_of (filled.lines, [&] (const BillLine& line)
                             {
                                 auto purchase {rules ().purchase (line.vat)};
                                 return purchase && purchase->by_invoice;
                             }))
    {
        worked.cash = false;
        remark ("invoice.entered-at-once");
    }
    told.cash = worked.cash;
    if (worked.cash && invoices.all.contains (filled.credits) &&
        !year_to_close (filled.credits, filled.date).empty ())
        stops ("invoice.year-not-closed",
               "The invoice was not paid at the end of its year. What was not paid "
               "then has to be entered first.", "credits");

    /* When. A voucher is not entered in a period that is posted: the
     * invoice keeps its date, and is posted on the first day that is open. */
    if (filled.date.empty ())
        stops ("supplier-invoice.date-missing", "The date of the invoice is needed.",
               "date");
    else if (worked.cash)
        filled.booked = filled.date;
    else if (filled.booked.empty ())
    {
        filled.booked = filled.date;
        if (auto locked {gnc_se_book_get_lock_date (book)};
            locked && gnc_se_date_is_locked (book, g_date (filled.date)))
        {
            g_date_add_days (&*locked, 1);
            filled.booked = vat::format_date (std::chrono::year_month_day {
                std::chrono::year {static_cast<int> (g_date_get_year (&*locked))},
                std::chrono::month {static_cast<unsigned> (g_date_get_month (&*locked))},
                std::chrono::day {static_cast<unsigned> (g_date_get_day (&*locked))}});
            remark ("supplier-invoice.booked-later");
        }
    }
    if (!filled.booked.empty () && !worked.cash &&
        gnc_se_date_is_locked (book, g_date (filled.booked)))
        stops ("voucher.date-locked", "The date is in a period that is posted.",
               "booked");
    if (filled.credit)
        filled.due.clear ();
    else if (filled.due.empty () && !filled.date.empty ())
        filled.due = days_after (filled.date,
                                 supplier.payment_days.value_or (usual_days));
    if (!filled.due.empty () && filled.due < filled.date)
        stops ("invoice.due-before-date", "It is due before its date.", "due");

    auto company_currency {gnc_se_book_get_setting (book, "currency")};
    if (filled.currency.empty ())
        filled.currency = supplier.currency.empty () ? company_currency
                                                     : supplier.currency;
    bool foreign {filled.currency != company_currency};
    if (!foreign)
        filled.rate.clear ();
    else if (filled.rate.empty ())
        stops ("invoice.rate-missing", "The rate of exchange is needed.", "rate");
    auto rate {parse_scaled (filled.rate, reckon::rate_decimals).value_or (0)};
    told.date = filled.date;
    told.booked = filled.booked;
    told.due = filled.due;
    told.currency = filled.currency;

    /* How to pay it. */
    const auto& reference {filled.reference};
    if (!reference.empty () &&
        std::all_of (reference.begin (), reference.end (),
                     [] (char c) { return c >= '0' && c <= '9'; }) &&
        !reference::has_check_digit (reference))
        remark ("supplier-invoice.reference-check-digit");
    if (worked.supplier && !filled.credit && supplier.pay_to == PaymentMeans {})
        remark ("supplier-invoice.no-payment-means");

    /* What the lines come to. The VAT of a reverse charge is not on the
     * invoice; it is worked out below, on what is in the books. */
    auto total {from_money (filled.total)};
    if (total <= 0)
        stops ("supplier-invoice.total-missing",
               "The total of the invoice is more than zero.", "total");
    if (filled.lines.empty ())
        stops ("supplier-invoice.no-lines", "It is not said what it is for.",
               "lines");
    struct Line
    {
        const InvoicingRules::Purchase* vat_rule;
        int64_t net {0};
        int64_t vat {0};
        int64_t net_value {0};
        int64_t vat_value {0};
        bool reverse () const { return vat_rule && !vat_rule->owed.empty (); }
        /* Of the VAT that is on the invoice. */
        int rate () const { return vat_rule && !reverse () ? vat_rule->rate : 0; }
    };
    std::vector<Line> lines;
    std::optional<size_t> rest;
    int64_t sum {0};
    for (size_t i {0}; i < filled.lines.size (); ++i)
    {
        const auto& line {filled.lines[i]};
        auto& one {lines.emplace_back (Line {rules ().purchase (line.vat)})};
        if (line.account.empty ())
            stops ("supplier-invoice.account-missing", "The line has no account.",
                   at_line (i, "account"));
        if (!one.vat_rule)
            stops ("supplier-invoice.vat-missing", "The line has no VAT code.",
                   at_line (i, "vat"));
        else if (worked.supplier && line.vat != "none" &&
                 one.vat_rule->taxed != supplier.vat)
            remark ("supplier-invoice.vat-unusual");
        if (one.rate () == 0 && from_money (line.vat_amount) != 0)
            stops ("supplier-invoice.no-vat-there",
                   "With this VAT code there is no VAT on the invoice.",
                   at_line (i, "vat_amount"));
        if (line.amount.empty ())
        {
            if (rest)
                stops ("supplier-invoice.amount-missing",
                       "One line can take what is left of the total; the others "
                       "need an amount.", at_line (i, "amount"));
            else
                rest = i;
            continue;
        }
        one.net = from_money (line.amount);
        one.vat = line.vat_amount.empty ()
            ? reckon::part_of (one.net, one.rate (), 100)
            : from_money (line.vat_amount);
        sum += one.net + one.vat;
    }
    int64_t rounding {0};
    if (rest)
    {
        auto& one {lines[*rest]};
        const auto& given {filled.lines[*rest].vat_amount};
        auto left {total - sum};
        one.net = given.empty () ? reckon::part_of (left, 100, 100 + one.rate ())
                                 : left - from_money (given);
        one.vat = left - one.net;
        if (left == 0 && total > 0)
            stops ("supplier-invoice.nothing-left",
                   "The other lines come to the whole total.",
                   at_line (*rest, "amount"));
    }
    else if (!lines.empty () && total > 0)
    {
        rounding = total - sum;
        if (std::abs (rounding) >= largest_rounding)
            stops ("supplier-invoice.difference",
                   "The lines come to " + money (sum) + ", and the total is " +
                       money (total) + ".", "total");
    }

    /* The same in the currency of the company. What the rounding of the
     * parts leaves goes with the largest one. */
    auto valued {[&] (int64_t amount)
                 { return foreign ? reckon::in_company_currency (amount, rate)
                                  : amount; }};
    worked.total = total;
    worked.value = valued (total);
    if (!is_sane (worked.value))
        stops ("invoice.too-large", "The amount is too large.", "total");
    auto rounding_value {valued (rounding)};
    auto left {worked.value - rounding_value};
    for (auto& one : lines)
    {
        one.net_value = valued (one.net);
        one.vat_value = valued (one.vat);
        left -= one.net_value + one.vat_value;
    }
    if (foreign && !lines.empty ())
        std::max_element (lines.begin (), lines.end (),
                          [] (const Line& a, const Line& b)
                          { return std::abs (a.net) < std::abs (b.net); })
            ->net_value += left;

    auto& amounts {told.amounts};
    int64_t net {0}, vat {0};
    for (const auto& one : lines)
    {
        amounts.lines.push_back ({money (one.net),
                                  money (one.reverse ()
                                             ? reckon::part_of (
                                                   one.net, one.vat_rule->rate, 100)
                                             : one.vat)});
        net += one.net;
        vat += one.vat;
    }
    amounts.net = money (net);
    amounts.vat = money (vat);
    if (rounding)
        amounts.rounding = money (rounding);
    amounts.total = money (total);
    if (foreign && rate)
        amounts.total_value = money (worked.value);

    /* Where it is posted: what is owed first, then what was bought line by
     * line, and the VAT of all of them. */
    auto account {[&] (const std::string& key)
                  {
                      auto id {account_for (key, chosen)};
                      if (id.empty ())
                          stops ("invoice.account-missing",
                                 "There is no account for it in the chart of "
                                 "accounts; choose one in the settings.", key);
                      return id;
                  }};
    auto post {[&] (const std::string& id, int64_t value, const std::string& text)
               {
                   if (!id.empty () && value)
                       worked.lines.push_back (
                           {id, money (filled.credit ? -value : value), "", text,
                            "", ""});
               }};
    std::vector<std::pair<std::string, int64_t>> together;
    auto gather {[&] (const std::string& id, int64_t value)
                 {
                     auto found {std::find_if (together.begin (), together.end (),
                                               [&] (const auto& one)
                                               { return one.first == id; })};
                     if (found == together.end ())
                         together.emplace_back (id, value);
                     else
                         found->second += value;
                 }};
    auto box {[&] (const std::string& id)
              {
                  auto of {books.account_with_id (id)};
                  return of ? gnc_se_account_get_vat_box (of) : std::string {};
              }};
    worked.payable = account ("payable");
    post (worked.payable, -worked.value, "");
    for (size_t i {0}; i < lines.size (); ++i)
    {
        const auto& one {lines[i]};
        const auto& line {filled.lines[i]};
        post (line.account, one.net_value, line.text);
        if (!one.vat_rule || one.vat_rule->vat.empty ())
            continue;
        auto taken {one.reverse ()
                        ? reckon::part_of (one.net_value, one.vat_rule->rate, 100)
                        : one.vat_value};
        if (taken)
            gather (account (one.vat_rule->vat), taken);
        if (!one.reverse () || !one.net_value)
            continue;
        gather (account (one.vat_rule->owed), -taken);
        /* The VAT return tells what was bought, by the box of the account. */
        if (line.account.empty ())
            continue;
        auto bought {account_for (one.vat_rule->bought, chosen)},
            contra {account_for ("bought-contra", chosen)};
        auto wanted {box (bought)};
        if (!wanted.empty () && box (line.account) == wanted)
            continue;
        if (wanted.empty () || contra.empty ())
            remark ("supplier-invoice.no-vat-box");
        else
        {
            gather (bought, one.net_value);
            gather (contra, -one.net_value);
        }
    }
    for (const auto& [id, value] : together)
        post (id, value, "");
    if (rounding_value)
        post (account ("rounding"), rounding_value, "");
    for (const auto& line : worked.lines)
        if (auto of {books.account_with_id (line.account)})
            told.posting.push_back ({line.account, xaccAccountGetCode (of),
                                     xaccAccountGetName (of), line.amount});
    return worked;
}

/* --- Asked for -------------------------------------------------------- */

BillRow
Invoicing::Impl::bill_row (const std::string& id) const
{
    const auto& held {invoices.all.at (id)};
    const auto& row {held.row};
    BillRow told;
    told.id = id;
    told.serial = held.serial;
    told.credit = row.credit;
    told.existing = row.existing;
    told.voided = invoices.voids.contains (id);
    told.number = row.number;
    told.supplier = row.customer;
    told.name = row.name;
    told.date = row.date;
    told.due = row.due;
    told.currency = row.currency;
    told.total = row.total;
    told.credits = row.credits;
    told.reference = held.reference;
    if (auto found {suppliers.find (row.customer)}; found != suppliers.end ())
        told.pay_to = found->second.pay_to;
    told.pay_to_changed = held.pay_to && *held.pay_to != told.pay_to;
    told.open = money (open_of (id).amount);
    return told;
}

Bill
Invoicing::Impl::told_bill (const GncSeRecord& record) const
{
    auto kept {from_kept<KeptBill> (record.body).value_or (KeptBill {})};
    Bill bill;
    static_cast<BillContent&> (bill) = kept.content;
    bill.id = record.id;
    bill.serial = kept.serial;
    bill.existing = kept.existing;
    bill.voided = invoices.voids.contains (record.id);
    bill.name = kept.name;
    if (auto found {suppliers.find (kept.content.supplier)};
        found != suppliers.end ())
        bill.pay_to = found->second.pay_to;
    bill.pay_to_changed = kept.pay_to && *kept.pay_to != bill.pay_to;
    bill.worked_out = {kept.content.date, kept.content.booked, kept.content.due,
                       kept.content.currency, kept.cash, kept.amounts, {}, {}, {}};
    bill.voucher = kept.cash ? closing_voucher (record.id) : record.trans;
    bill.voucher_label = books.voucher_label (bill.voucher);
    bill.documents = kept.documents;
    bill.made_at.seconds = record.made;
    bill.made_by = record.made_by;
    if (auto by {invoices.credited_by.find (record.id)};
        by != invoices.credited_by.end ())
        for (const auto& note : by->second)
            bill.credit_notes.push_back (bill_row (note));
    std::sort (bill.credit_notes.begin (), bill.credit_notes.end (),
               [] (const BillRow& a, const BillRow& b)
               { return a.serial < b.serial; });
    auto open {open_of (record.id)};
    bill.open = money (open.amount);
    if (kept.content.currency !=
        gnc_se_book_get_setting (books.engine_book (), "currency"))
        bill.open_value = money (open.value);
    if (auto of {invoices.settled.find (record.id)}; of != invoices.settled.end ())
        for (const auto& one : of->second)
            if (const auto& type {invoices.payments.at (one.payment).type};
                type != voided)
                bill.settled.push_back ({one.payment, type, one.date,
                                         money (one.amount)});
    bill.etag = checksum_of (record.body + boost::json::serialize (to_told (bill)),
                             20);
    return bill;
}

Result<Page<BillRow>>
Invoicing::bills (const BillQuery& query) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto from {query.from}, to {query.to};
    for (auto wrong : {tidy_date (from, "from"), tidy_date (to, "to")})
        if (wrong)
            return std::unexpected (*wrong);
    if (!query.order.empty () && query.order != "date" && query.order != "due")
        return refused ("request.invalid", "date or due is expected.", "order");
    auto wanted {folded_text (trimmed (query.text))};
    auto today {vat::format_date (m->today ())};
    const auto& all {m->invoices.all};
    if (!query.after.empty ())
        if (auto last {all.find (query.after)};
            last == all.end () || !last->second.supplier)
            return refused ("cursor.invalid",
                            "The list has changed; begin from the start.", "after");

    auto is_wanted {[&] (const Impl::Held& held)
    {
        const auto& row {held.row};
        if ((!query.supplier.empty () && row.customer != query.supplier) ||
            (!from.empty () && row.date < from) || (!to.empty () && row.date > to) ||
            (query.overdue && (row.due.empty () || row.due >= today)))
            return false;
        if ((query.open || query.overdue) && m->open_of (row.id).amount == 0)
            return false;
        return wanted.empty () || std::to_string (held.serial) == wanted ||
            folded_text (row.number).find (wanted) != std::string::npos ||
            folded_text (row.name).find (wanted) != std::string::npos ||
            folded_text (held.reference).find (wanted) != std::string::npos;
    }};
    Page<BillRow> page;
    /* False when there is no more room. */
    auto put {[&] (const std::string& id)
    {
        if (page.items.size () == static_cast<size_t> (query.limit))
        {
            page.next = page.items.back ().id;
            return false;
        }
        page.items.push_back (m->bill_row (id));
        return true;
    }};
    if (query.order != "due")
    {
        const auto& order {m->invoices.bills};
        auto at {query.after.empty ()
                     ? order.rbegin ()
                     : std::make_reverse_iterator (
                           order.find (m->invoices.places.at (query.after)))};
        for (; at != order.rend (); ++at)
            if (const auto& held {all.at (std::get<3> (*at))};
                is_wanted (held) && !put (held.row.id))
                break;
        return page;
    }
    /* A credit note is not due: it stands by its date. */
    auto due_place {[] (const Impl::Held& held)
                    {
                        return std::tuple {held.row.due.empty () ? held.row.date
                                                                 : held.row.due,
                                           held.serial, held.row.id};
                    }};
    std::vector<std::tuple<std::string, int64_t, std::string>> found;
    for (const auto& place : m->invoices.bills)
        if (const auto& held {all.at (std::get<3> (place))}; is_wanted (held))
            if (auto one {due_place (held)};
                query.after.empty () || one > due_place (all.at (query.after)))
                found.push_back (std::move (one));
    std::sort (found.begin (), found.end ());
    for (const auto& [due, serial, id] : found)
        if (!put (id))
            break;
    return page;
}

Result<Bill>
Invoicing::bill (const std::string& id) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto record {m->records ().record (id)};
    if (!record || record->kind != kinds::supplier_invoice)
        return refused ("invoice.not-found", no_such_bill);
    return m->told_bill (*record);
}

Result<BillWorkedOut>
Invoicing::work_out (const BillContent& content, const std::string& replaces) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto wanted {m->check (content)};
    if (!wanted)
        return std::unexpected (wanted.error ());
    return m->work_out (*wanted, replaces).told;
}

/* --- Done -------------------------------------------------------------- */

Result<Bill>
Invoicing::Impl::enter_bill (const NewBill& bill, const std::string& instead_of)
{
    auto content {check (bill)};
    if (!content)
        return std::unexpected (content.error ());
    auto worked {work_out (*content, instead_of)};
    if (!worked.told.hindrances.empty ())
    {
        const auto& first {worked.told.hindrances.front ()};
        return refused (first.code, first.detail, first.field);
    }
    auto book {books.engine_book ()};
    const auto& store {gnc_se_book_get_documents (book)};
    std::vector<std::string> documents;
    auto with {[&] (const std::string& id)
               {
                   if (std::find (documents.begin (), documents.end (), id) ==
                       documents.end ())
                       documents.push_back (id);
               }};
    for (size_t i {0}; i < bill.documents.size (); ++i)
    {
        if (!store.document (bill.documents[i]))
            return refused ("document.not-found", "There is no such document.",
                            "documents[" + std::to_string (i) + "]");
        with (bill.documents[i]);
    }

    KeptBill kept;
    kept.content = worked.filled;
    kept.name = worked.supplier->name;
    kept.pay_to = worked.supplier->pay_to;
    kept.amounts = worked.told.amounts;
    kept.payable = worked.payable;
    kept.serial = invoices.last_serial () + 1;
    std::string before;
    if (!instead_of.empty ())
    {
        const auto& was {invoices.all.at (instead_of)};
        kept.serial = was.serial;
        before = was.row.number;
        for (auto link : store.links_of_trans (records ().record (instead_of)->trans))
            with (link->document);
        for (const auto& document : kept_bill (instead_of).value_or (KeptBill {}).documents)
            with (document);
    }
    if (kept.cash = worked.cash; kept.cash)
    {
        kept.documents = documents;
        /* All but what is owed, by account. */
        for (size_t i {0}; i < worked.lines.size (); ++i)
        {
            const auto& [account, amount] {std::tie (worked.lines[i].account,
                                                     worked.lines[i].amount)};
            if (i == 0)
                continue;
            auto there {std::ranges::find (kept.lines, account, &KeptLine::account)};
            if (there == kept.lines.end ())
                kept.lines.push_back ({account, amount});
            else
                there->amount = money (from_money (there->amount) +
                                       from_money (amount));
        }
        std::erase_if (kept.lines, [] (const KeptLine& line)
                       { return from_money (line.amount) == 0; });
    }

    const auto& filled {worked.filled};
    /* Translators: the text of a voucher: the number that the supplier has
     * given the invoice, and the name of the supplier. */
    auto text {said (filled.credit ? _("Credit note %s from %s")
                                   : _("Supplier invoice %s from %s"),
                     filled.number, kept.name)};
    std::unique_ptr<Books::Ready> voucher, offset_voucher;
    if (!kept.cash)
    {
        auto ready {books.ready ({filled.booked, text,
                                  settings ().supplier_invoice_series, worked.lines})};
        if (!ready)
            return std::unexpected (ready.error ());
        voucher = std::move (*ready);
    }
    std::optional<WorkedPayment> offset;
    if (filled.credit)
        offset = settled_by_credit ({filled.credits, filled.booked, worked.total,
                                     worked.value, "", filled.number, kept.cash,
                                     kept.lines});
    if (offset && !offset->lines.empty ())
    {
        auto ready {books.ready ({filled.booked, text, settings ().payment_series,
                                  offset->lines})};
        if (!ready)
            return std::unexpected (ready.error ());
        offset_voucher = std::move (*ready);
    }
    std::string made;
    auto done {books.command ([&] () -> Result<void> {
        auto failed {[] { return refused ("invoicing.failed",
                                          "The invoice was not entered."); }};
        /* Translators: the number that the supplier has given the invoice,
         * and the name of the supplier. */
        if (!instead_of.empty () &&
            !gnc_se_record_withdraw (
                book, instead_of,
                said (_("Invoice %s from %s was taken away, to be entered again."),
                      before, kept.name)))
            return failed ();
        auto trans {voucher ? books.enter (*voucher) : nullptr};
        if (voucher && !trans)
            return failed ();
        GncSeRecord record;
        record.kind = kinds::supplier_invoice;
        record.owner = filled.supplier;
        record.body = to_kept (kept);
        /* Translators: the number that the supplier has given the invoice,
         * the name of the supplier, and the total with its currency. */
        made = gnc_se_record_seal (
            book, record, trans,
            said (filled.credit ? _("Credit note %s from %s was entered: %s %s.")
                                : _("Invoice %s from %s was entered: %s %s."),
                  filled.number, kept.name, kept.amounts.total, filled.currency));
        if (made.empty ())
            return failed ();
        for (const auto& document : documents)
            if (trans && gnc_se_document_link (document, trans) !=
                             GncSeDocumentFault::NONE)
                return failed ();
        if (offset)
        {
            offset->kept.parts[1].invoice = offset->told.parts[1].invoice = made;
            if (enter_payment (*offset, offset_voucher.get ()).empty ())
                return failed ();
        }
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    refresh ();
    return told_bill (*records ().record (made));
}

Result<Bill>
Invoicing::create_bill (const NewBill& bill)
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    return m->enter_bill (bill, "");
}

Result<Bill>
Invoicing::Impl::bill_to_undo (const std::string& id, const std::string& etag) const
{
    auto record {records ().record (id)};
    if (!record || record->kind != kinds::supplier_invoice)
        return refused ("invoice.not-found", no_such_bill);
    auto bill {told_bill (*record)};
    if (bill.etag != etag)
        return refused ("conflict", "Something has been done with the invoice since "
                                    "it was looked at.");
    if (bill.voided)
        return refused ("supplier-invoice.voided", "The invoice has been taken back "
                                                   "already.");
    if (invoices.closed.contains (id))
        return refused ("cash-closing.included",
                        "The invoice was entered at the end of the year, when it had "
                        "not been paid. Take that back first.");
    if (!bill.settled.empty ())
        return refused ("invoice.settled", "Payments go with the invoice. Take "
                                           "them back first.");
    if (std::any_of (bill.credit_notes.begin (), bill.credit_notes.end (),
                     [] (const BillRow& note) { return !note.voided; }))
        return refused ("supplier-invoice.credited",
                        "A credit note goes with the invoice. Take that back "
                        "first.");
    return bill;
}

Result<Bill>
Invoicing::replace_bill (const std::string& id, const NewBill& bill,
                         const std::string& etag)
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto before {m->bill_to_undo (id, etag)};
    if (!before)
        return before;
    if (before->existing)
        return refused ("invoice.existing", "The invoice was entered by another "
                                            "program. Take it back and enter it "
                                            "again.");
    if (before->worked_out.cash)
        return m->enter_bill (bill, id);
    if (auto trans {m->books.transaction_with_id (before->voucher)};
        !trans || gnc_se_trans_is_locked (trans))
        return refused ("supplier-invoice.posted",
                        "The voucher of the invoice is posted. Take the invoice "
                        "back and enter it again.");
    return m->enter_bill (bill, id);
}

Result<std::optional<Bill>>
Invoicing::withdraw_bill (const std::string& id, const UndoPayment& how,
                          const std::string& etag)
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto before {m->bill_to_undo (id, etag)};
    if (!before)
        return std::unexpected (before.error ());
    auto book {m->books.engine_book ()};
    auto trans {m->books.transaction_with_id (before->voucher)};
    if (!trans || !gnc_se_trans_is_locked (trans))
    {
        auto done {m->books.command ([&] () -> Result<void> {
            if (!gnc_se_record_withdraw (
                    book, id, said (_("Invoice %s from %s was taken away."),
                                    before->number, before->name)))
                return refused ("invoicing.failed", "It was not taken away.");
            return {};
        })};
        if (!done)
            return std::unexpected (done.error ());
        return std::nullopt;
    }

    auto date {how.date};
    if (auto wrong {tidy_date (date, "date")})
        return std::unexpected (*wrong);
    if (date.empty ())
        date = vat::format_date (m->today ());
    auto day {g_date (date)};
    if (gnc_se_date_is_locked (book, day))
        return refused ("voucher.date-locked",
                        "The date is in a period that is posted.", "date");
    if (gnc_se_trans_get_correction (trans))
        return refused ("voucher.already-corrected",
                        "The voucher already has a correcting entry.");
    auto open {m->open_of (id)};
    KeptPayment away;
    away.type = voided;
    away.date = date;
    away.note = trimmed (how.reason);
    away.parts = {{id, money (open.amount), money (open.value)}};
    GncSeRecord record;
    record.kind = kinds::settlement;
    record.owner = before->supplier;
    record.body = to_kept (away);
    auto done {m->books.command ([&] () -> Result<void> {
        auto corrected {gnc_se_correct (trans, day, gnc_se_get_actor (), away.note,
                                        false)};
        if (!corrected.ok ||
            gnc_se_record_seal (book, record, corrected.correction,
                                said (_("Invoice %s from %s was taken back."),
                                      before->number, before->name))
                .empty ())
            return refused ("invoicing.failed", "The invoice was not taken back.");
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return bill (id).transform ([] (Bill one)
                                { return std::optional {std::move (one)}; });
}

Result<Bill>
Invoicing::enter_existing (const ExistingBill& what)
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto wanted {what};
    wanted.number = one_line (wanted.number);
    wanted.reference = one_line (wanted.reference);
    auto found {m->suppliers.find (wanted.supplier)};
    if (found == m->suppliers.end ())
        return refused ("supplier.not-found", "There is no such supplier.",
                        "supplier");
    if (wanted.number.empty ())
        return refused ("supplier-invoice.number-missing",
                        "The number of the invoice is needed.", "number");
    for (auto wrong : {tidy_date (wanted.date, "date"), tidy_date (wanted.due, "due"),
                       m->wrong_currency (wanted.currency),
                       tidy_number (wanted.total, money_decimals, 2, "total"),
                       tidy_number (wanted.open, money_decimals, 2, "open"),
                       tidy_number (wanted.value, money_decimals, 2, "value")})
        if (wrong)
            return std::unexpected (*wrong);
    if (wanted.date.empty ())
        return refused ("supplier-invoice.date-missing",
                        "The date of the invoice is needed.", "date");
    if (wanted.credit)
        wanted.due.clear ();
    else if (wanted.due.empty ())
        wanted.due = days_after (wanted.date,
                                 found->second.payment_days.value_or (usual_days));
    if (!wanted.credit && wanted.due < wanted.date)
        return refused ("invoice.due-before-date", "It is due before its date.",
                        "due");
    auto total {from_money (wanted.total)};
    if (wanted.open.empty ())
        wanted.open = wanted.total;
    auto open {from_money (wanted.open)};
    if (total <= 0)
        return refused ("supplier-invoice.total-missing",
                        "The total of the invoice is more than zero.", "total");
    if (open <= 0 || open > total)
        return refused ("invoice.open-invalid",
                        "What is left to pay is more than zero, and no more than "
                        "the total.", "open");
    auto company_currency {gnc_se_book_get_setting (m->books.engine_book (),
                                                    "currency")};
    if (wanted.currency.empty ())
        wanted.currency = company_currency;
    if (wanted.currency == company_currency)
        wanted.value = wanted.open;
    else if (from_money (wanted.value) <= 0)
        return refused ("invoice.value-missing",
                        "What it is worth in the books is needed.", "value");

    const auto& supplier {found->second};
    KeptBill kept;
    kept.existing = true;
    kept.payable = m->account_for ("payable", m->settings ());
    if (kept.payable.empty ())
        return refused ("invoice.account-missing",
                        "There is no account for it in the chart of accounts; "
                        "choose one in the settings.", "payable");
    kept.serial = m->invoices.last_serial () + 1;
    kept.name = supplier.name;
    kept.pay_to = supplier.pay_to;
    auto& content {kept.content};
    content.supplier = supplier.id;
    content.credit = wanted.credit;
    content.number = wanted.number;
    content.date = content.booked = wanted.date;
    content.due = wanted.due;
    content.reference = wanted.reference;
    content.currency = wanted.currency;
    content.total = kept.amounts.total = wanted.total;
    kept.open = wanted.open;
    kept.open_value = wanted.value;
    GncSeRecord made;
    made.kind = kinds::supplier_invoice;
    made.owner = supplier.id;
    made.body = to_kept (kept);
    auto done {m->books.command ([&] () -> Result<void> {
        /* Translators: the number of the invoice, the supplier, and what is
         * left to pay with its currency. */
        made.id = gnc_se_record_seal (
            m->books.engine_book (), made, nullptr,
            said (_("Invoice %s from %s, entered by another program, was entered "
                    "with %s %s left to pay."), kept.content.number, kept.name,
                  kept.open, wanted.currency));
        if (made.id.empty ())
            return refused ("invoicing.failed", "The invoice was not kept.");
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return bill (made.id);
}

} // namespace gcse
