// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file invoices.cpp
 *  @brief Customer invoices, from draft to issued. See invoicing.hpp.
 *
 *  Design: docs/design/16-invoices.md, sections 5, 6 and 9.
 */

#include "invoicing-impl.hpp"
#include "payment-qr.hpp"
#include "payment-reference.hpp"

#include <gnc-se.hpp>
#include <gnc-se-documents.hpp>

#include <algorithm>
#include <array>

namespace gcse
{

namespace
{
constexpr int quantity_decimals {4};
constexpr int price_decimals {4};
constexpr int discount_decimals {2};
constexpr int money_decimals {2};

/* Which line it credits, counted from 1; 0 for none. */
size_t
line_credited (const InvoiceLine& line)
{
    return static_cast<size_t> (std::max (line.credits.value_or (0), 0));
}
} // namespace

std::string
money (int64_t amount)
{
    return write_scaled (amount, money_decimals, money_decimals);
}

int64_t
from_money (const std::string& text)
{
    return parse_scaled (text, money_decimals).value_or (0);
}

bool
is_sane (int64_t amount)
{
    return amount <= reckon::ten_thousand_million &&
        amount >= -reckon::ten_thousand_million;
}

bool
is_rate (const std::string& text)
{
    auto rate {parse_scaled (text, reckon::rate_decimals)};
    return rate && *rate > 0 && *rate <= 10'000 * int64_t {1'000'000};
}

std::optional<Error>
tidy_number (std::string& text, int decimals, int least, const std::string& at)
{
    text = trimmed (text);
    if (text.empty ())
        return std::nullopt;
    auto value {parse_scaled (text, decimals)};
    if (!value)
        return Error {"amount.invalid", "It is not a number, or has too many "
                                        "decimals.", at};
    if (decimals == money_decimals && !is_sane (*value))
        return Error {"invoice.too-large", "The amount is too large.", at};
    text = write_scaled (*value, decimals, least);
    return std::nullopt;
}

std::optional<Error>
tidy_date (std::string& text, const char* at)
{
    text = trimmed (text);
    if (text.empty ())
        return std::nullopt;
    auto date {vat::parse_date (text)};
    if (!date)
        return Error {"date.invalid", "The date is not a date.", at};
    text = vat::format_date (*date);
    return std::nullopt;
}

GDate
g_date (const std::string& text)
{
    GDate day;
    g_date_clear (&day, 1);
    if (auto date {vat::parse_date (text)})
        g_date_set_dmy (&day, static_cast<GDateDay> (static_cast<unsigned> (date->day ())),
                        static_cast<GDateMonth> (static_cast<unsigned> (date->month ())),
                        static_cast<GDateYear> (static_cast<int> (date->year ())));
    return day;
}

int64_t
minor_value (const Split* split)
{
    return gnc_numeric_convert (xaccSplitGetValue (split), 100,
                                GNC_HOW_RND_ROUND_HALF_UP).num;
}

std::string
date_of (const Transaction* trans)
{
    auto day {xaccTransGetDatePostedGDate (trans)};
    return vat::format_date (std::chrono::year_month_day {
        std::chrono::year {static_cast<int> (g_date_get_year (&day))},
        std::chrono::month {static_cast<unsigned> (g_date_get_month (&day))},
        std::chrono::day {static_cast<unsigned> (g_date_get_day (&day))}});
}

std::string
at_line (size_t i, const char* field)
{
    return "lines[" + std::to_string (i) + "]" + (*field ? "." : "") + field;
}

std::string
days_after (const std::string& date, int days)
{
    auto from {vat::parse_date (date)};
    return from ? vat::format_date (std::chrono::sys_days {*from} +
                                    std::chrono::days {days})
                : date;
}

namespace
{

/* The amount that a line of an invoice comes to. */
int64_t
amount_of (const InvoiceLine& line)
{
    auto quantity {parse_scaled (line.quantity, quantity_decimals)};
    auto price {parse_scaled (line.price, price_decimals)};
    if (!quantity || !price)
        return 0;
    return reckon::line_amount (*quantity, *price,
                                parse_scaled (line.discount, discount_decimals)
                                    .value_or (0))
        .value_or (0);
}

/* Whether @a part is of the same sign as @a whole and no more than it. */
bool
is_within (int64_t part, int64_t whole)
{
    return whole < 0 ? part <= 0 && part >= whole : part >= 0 && part <= whole;
}

const char* no_such_invoice {"There is no such invoice."};

} // namespace

/* --- What is remembered ----------------------------------------------- */

void
Invoicing::Impl::Held_invoices::forget (const std::string& id)
{
    auto found {all.find (id)};
    if (found == all.end ())
        return;
    if (const auto& of {found->second.row.credits}; !of.empty ())
        if (auto by {credited_by.find (of)}; by != credited_by.end ())
        {
            by->second.erase (id);
            if (by->second.empty ())
                credited_by.erase (by);
        }
    (found->second.supplier ? bills : order).erase (places.at (id));
    places.erase (id);
    drafts.erase (id);
    house_work.erase (id);
    if (found->second.supplier && found->second.cash)
        std::erase_if (of_bill, [&] (const auto& one) { return one.second == id; });
    all.erase (found);
}

void
Invoicing::Impl::Held_invoices::take (const GncSeRecord& record)
{
    Held held;
    held.row.id = record.id;
    held.row.state = record.sealed ? "issued" : "draft";
    if (record.sealed)
    {
        auto kept {from_kept<KeptInvoice> (record.body)};
        if (!kept)
        {
            g_warning ("The invoice %s cannot be read.", record.id.c_str ());
            kept.emplace ();
        }
        auto& row {held.row};
        row.credit = kept->content.credit;
        row.existing = kept->existing;
        row.number = kept->number;
        row.customer = kept->content.customer;
        row.name = kept->buyer.name;
        row.date = held.booked = kept->content.date;
        row.due = kept->content.due;
        row.currency = kept->content.currency;
        row.total = kept->amounts.total;
        row.credits = kept->content.credits;
        held.cash = kept->cash;
        held.reference = kept->reference;
        held.receivable = kept->receivable;
        const auto& in_books {kept->amounts.total_value};
        held.total = from_money (kept->existing ? kept->open
                                                : kept->amounts.to_pay ());
        held.value = kept->existing      ? from_money (kept->open_value)
            : in_books.empty ()          ? held.total
                                         : from_money (in_books);
        if (const auto& of {kept->amounts.house_work}; of && kept->content.house_work)
        {
            row.to_pay = of->to_pay;
            held.deduction = from_money (of->deduction);
            held.state_account = kept->house_work;
            held.house_work = kept->content.house_work->kind;
            const auto& buyers {kept->content.house_work->buyers};
            for (size_t i {0}; i < std::min (buyers.size (), of->shares.size ()); ++i)
                held.shares.emplace_back (buyers[i].personal_number,
                                          from_money (of->shares[i]));
            house_work.insert (record.id);
        }
        if (!row.credits.empty ())
            credited_by[row.credits].insert (record.id);
    }
    else
        drafts.insert (record.id);
    Place place {!record.sealed, held.row.date,
                 record.sealed ? record.number : record.made, record.id};
    order.insert (place);
    places[record.id] = std::move (place);
    all[record.id] = std::move (held);
}

void
Invoicing::Impl::Held_invoices::take_file (const GncSeRecord& record)
{
    if (auto kept {from_kept<KeptInvoiceFile> (record.body)};
        kept && !kept->document.empty ())
        of_document[kept->document] = record.owner;
}

std::optional<KeptInvoice>
Invoicing::Impl::kept_invoice (const std::string& id) const
{
    auto record {records ().record (id)};
    if (!record || record->kind != kinds::invoice || !record->sealed)
        return std::nullopt;
    return from_kept<KeptInvoice> (record->body);
}

bool
Invoicing::Impl::number_is_taken (const std::string& number) const
{
    auto wanted {folded_text (number)};
    return std::any_of (invoices.all.begin (), invoices.all.end (),
                        [&] (const auto& one)
                        { return !one.second.supplier &&
                              !one.second.row.number.empty () &&
                              folded_text (one.second.row.number) == wanted; });
}

/* --- Checked and worked out ------------------------------------------- */

/* The content as it is to be kept, or why it cannot be read. */
Result<InvoiceContent>
Invoicing::Impl::check (const InvoiceContent& content) const
{
    auto wanted {content};
    for (auto text : {&wanted.credits_text, &wanted.your_reference,
                      &wanted.our_reference, &wanted.order})
        *text = one_line (*text);
    for (auto text : {&wanted.text, &wanted.exempt_note, &wanted.currency})
        *text = trimmed (*text);
    for (auto wrong : {tidy_date (wanted.date, "date"),
                       tidy_date (wanted.delivered_from, "delivered_from"),
                       tidy_date (wanted.delivered, "delivered"),
                       tidy_date (wanted.due, "due"),
                       wrong_days (wanted.payment_days.value_or (0)),
                       tidy_number (wanted.rate, reckon::rate_decimals, 0, "rate"),
                       wrong_currency (wanted.currency)})
        if (wrong)
            return std::unexpected (*wrong);
    if (!wanted.rate.empty () &&
        !is_rate (wanted.rate))
        return refused ("invoice.rate-invalid", "A rate is more than 0, and at "
                                                "most 10,000.", "rate");
    if (!wanted.language.empty () && !is_language (wanted.language))
        return refused ("language.invalid", "sv or en is expected.", "language");
    if (!wanted.customer.empty () && !customers.contains (wanted.customer))
        return refused ("customer.not-found", "There is no such customer.",
                        "customer");
    if (!wanted.credit && !(wanted.credits.empty () && wanted.credits_text.empty ()))
        return refused ("request.invalid", "Only a credit note credits an "
                                           "invoice.", "credits");

    std::optional<KeptInvoice> original;
    if (!wanted.credits.empty ())
    {
        original = kept_invoice (wanted.credits);
        if (!original)
            return refused ("invoice.not-found", no_such_invoice, "credits");
        if (original->content.credit)
            return refused ("invoice.is-credit", "A credit note is not credited.",
                            "credits");
        const auto& of {original->content};
        wanted.customer = of.customer;
        wanted.currency = of.currency;
        wanted.rate = of.rate;
        wanted.prices_with_vat = of.prices_with_vat;
        wanted.house_work = of.house_work;
        wanted.credits_text.clear ();
    }
    /* One from another program has no lines here to credit. */
    bool by_line {original && !original->existing};

    for (size_t i {0}; i < wanted.lines.size (); ++i)
    {
        auto& line {wanted.lines[i]};
        line.text = trimmed (line.text);
        line.unit = one_line (line.unit);
        if (!line.article.empty () && !articles.contains (line.article))
            line.article.clear ();
        for (auto wrong :
             {tidy_number (line.quantity, quantity_decimals, 0,
                           at_line (i, "quantity")),
              tidy_number (line.price, price_decimals, 2, at_line (i, "price")),
              tidy_number (line.discount, discount_decimals, 0,
                           at_line (i, "discount")),
              tidy_number (line.amount, money_decimals, 2, at_line (i, "amount"))})
            if (wrong)
                return std::unexpected (*wrong);
        if (by_line)
        {
            const auto& lines {original->content.lines};
            if (!line.credits && line.quantity.empty () && line.amount.empty ())
            {
                line = {.text = line.text};
                continue;
            }
            auto nth {line_credited (line)};
            if (!nth || nth > lines.size () || lines[nth - 1].quantity.empty ())
                return refused ("invoice.no-such-line",
                                "The invoice has no such line to credit.",
                                at_line (i, "credits"));
            if (!line.quantity.empty () && !line.amount.empty ())
                return refused ("request.invalid",
                                "A quantity or an amount is credited, not both.",
                                at_line (i, "amount"));
            const auto& of {lines[nth - 1]};
            line.article = of.article;
            line.unit = of.unit;
            line.price = of.price;
            line.discount = of.discount;
            line.vat = of.vat;
            line.account = of.account;
            line.cost = of.cost;
            line.work = of.work;
            line.hours.clear ();
            if (line.text.empty ())
                line.text = of.text;
            continue;
        }
        if (line.credits || !line.amount.empty ())
            return refused ("request.invalid", "There is no invoice whose lines "
                                               "are credited.",
                            at_line (i, line.credits ? "credits" : "amount"));
        if (auto discount {parse_scaled (line.discount, discount_decimals)};
            discount && (*discount < 0 || *discount > 10000))
            return refused ("invoice.discount-invalid",
                            "A discount is from 0 to 100 percent.",
                            at_line (i, "discount"));
        if (!line.vat.empty () && !rules ().sale (line.vat))
            return refused ("vat-code.unknown", "There is no such VAT code.",
                            at_line (i, "vat"));
        if (!line.account.empty ())
            if (auto wrong {wrong_account (line.account, at_line (i, "account"))})
                return std::unexpected (*wrong);
        auto quantity {parse_scaled (line.quantity, quantity_decimals)};
        auto price {parse_scaled (line.price, price_decimals)};
        if (quantity && price && !reckon::line_amount (*quantity, *price, 0))
            return refused ("invoice.too-large", "The amount is too large.",
                            at_line (i, "price"));
    }
    if (wanted.credit)
    {
        if (!by_line)
            wanted.house_work.reset ();
    }
    else if (auto wrong {check_house_work (wanted)})
        return std::unexpected (*wrong);
    return wanted;
}

std::vector<Invoicing::Impl::Credited>
Invoicing::Impl::credited (const std::string& id, const KeptInvoice& invoice) const
{
    std::vector<Credited> result (invoice.content.lines.size ());
    auto by {invoices.credited_by.find (id)};
    if (by == invoices.credited_by.end ())
        return result;
    for (const auto& note : by->second)
        if (auto kept {kept_invoice (note)})
            for (size_t i {0}; i < kept->content.lines.size (); ++i)
            {
                const auto& line {kept->content.lines[i]};
                auto nth {line_credited (line)};
                if (!nth || nth > result.size () ||
                    i >= kept->amounts.lines.size ())
                    continue;
                auto& of {result[nth - 1]};
                auto amount {from_money (kept->amounts.lines[i])};
                of.amount += amount;
                if (line.quantity.empty ())
                    of.by_amount += amount;
                else
                    of.quantity += *parse_scaled (line.quantity, quantity_decimals);
            }
    return result;
}

InvoiceSeller
Invoicing::Impl::seller_now (const InvoiceSettings& chosen) const
{
    auto book {books.engine_book ()};
    InvoiceSeller seller;
    seller.name = gnc_se_book_get_setting (book, "company-name");
    seller.organisation_number =
        gnc_se_book_get_setting (book, "organisation-number");
    if (auto number {reference::swedish_number (seller.organisation_number)})
        seller.organisation_number = *number;
    seller.address = chosen.address;
    seller.seat = chosen.seat;
    seller.vat_number = chosen.vat_number;
    seller.f_tax = chosen.f_tax;
    seller.email = chosen.email;
    seller.phone = chosen.phone;
    seller.website = chosen.website;
    seller.pay_to = chosen.pay_to;
    seller.text = chosen.text;
    seller.late_interest = chosen.late_interest;
    seller.late_interest_rate = chosen.late_interest_rate;
    seller.reminder_fee = chosen.reminder_fee;
    if (chosen.late_compensation)
        seller.late_compensation = money (compensation_by_law);
    if (auto logo {current_logo ()})
    {
        seller.logo = logo->sha256;
        seller.logo_size = logo->size;
        seller.logo_kind = logo->kind;
    }
    return seller;
}

std::string
Invoicing::Impl::seller_record (const InvoiceSeller& seller) const
{
    std::string found;
    for (auto record : records ().of_kind (kinds::seller))
        if (from_kept<InvoiceSeller> (record->body) == seller)
            found = record->id;
    return found;
}

std::string
Invoicing::Impl::keep_seller (const InvoiceSeller& seller)
{
    if (auto there {seller_record (seller)}; !there.empty ())
        return there;
    GncSeRecord made;
    made.kind = kinds::seller;
    made.body = to_kept (seller);
    return gnc_se_record_seal (
        books.engine_book (), made, nullptr,
        _("From now on the invoices say other things of the company."));
}

/* Content that has been through check(). Nothing is refused: what stops it
 * from being issued is told, the first thing first. */
Invoicing::Impl::Worked
Invoicing::Impl::work_out (const InvoiceContent& content) const
{
    Worked worked;
    worked.filled = content;
    auto& filled {worked.filled};
    auto& told {worked.told};
    auto stops {[&] (const char* code, const char* detail, std::string field)
                { told.hindrances.push_back ({code, detail, std::move (field)}); }};
    auto remark {[&] (const char* code)
                 {
                     if (std::find (told.remarks.begin (), told.remarks.end (),
                                    code) == told.remarks.end ())
                         told.remarks.push_back (code);
                 }};
    auto chosen {settings ()};
    if (auto found {customers.find (content.customer)}; found != customers.end ())
        worked.customer = &found->second;
    static const Party nobody;
    const auto& customer {worked.customer ? *worked.customer : nobody};
    if (!worked.customer)
        stops ("invoice.customer-missing", "The invoice has no customer.",
               "customer");

    auto company_currency {gnc_se_book_get_setting (books.engine_book (),
                                                    "currency")};
    if (filled.date.empty ())
        filled.date = vat::format_date (today ());
    if (filled.language.empty ())
        filled.language = customer.language.empty () ? chosen.language
                                                     : customer.language;
    if (filled.currency.empty ())
        filled.currency = customer.currency.empty () ? company_currency
                                                     : customer.currency;
    if (filled.your_reference.empty ())
        filled.your_reference = customer.contact;
    if (!filled.payment_days)
        filled.payment_days = customer.payment_days.value_or (chosen.payment_days);
    if (filled.credit)
    {
        filled.due.clear ();
        filled.payment_days.reset ();
    }
    else if (filled.due.empty ())
        filled.due = days_after (filled.date, *filled.payment_days);
    told.date = filled.date;
    told.due = filled.due;
    told.language = filled.language;
    told.currency = filled.currency;

    told.cash = by_cash (filled.date, filled.credits);
    if (told.cash && !invoices.all.contains (filled.credits) &&
        std::ranges::any_of (filled.lines, [&] (const InvoiceLine& line)
                             {
                                 auto sale {rules ().sale (line.vat)};
                                 return sale && sale->by_invoice;
                             }))
    {
        told.cash = false;
        remark ("invoice.entered-at-once");
    }
    if (auto of {invoices.all.find (filled.credits)};
        of != invoices.all.end () && told.cash &&
        !year_to_close (filled.credits, filled.date).empty ())
        stops ("invoice.year-not-closed",
               "The invoice was not paid at the end of its year. What was not paid "
               "then has to be entered first.", "credits");

    /* With the cash method nothing is posted now. */
    auto date {g_date (filled.date)};
    if (!told.cash && gnc_se_date_is_locked (books.engine_book (), date))
        stops ("voucher.date-locked", "The date is in a period that is posted.",
               "date");
    if (!filled.due.empty () && filled.due < filled.date)
        stops ("invoice.due-before-date", "It is due before its date.", "due");
    if (!filled.delivered_from.empty () &&
        (filled.delivered.empty () || filled.delivered_from > filled.delivered))
        stops ("invoice.delivery-invalid",
               "The delivery ends before it begins.", "delivered");

    reckon::Way way;
    way.with_vat = filled.prices_with_vat;
    bool foreign {filled.currency != company_currency};
    if (!foreign)
        filled.rate.clear ();
    else if (auto rate {parse_scaled (filled.rate, reckon::rate_decimals)};
             rate && *rate > 0)
        way.rate = *rate;
    else
        stops ("invoice.rate-missing",
               "The rate of the currency is needed for the books.", "rate");

    std::optional<KeptInvoice> original;
    if (filled.credit && !filled.credits.empty ())
        original = kept_invoice (filled.credits);
    bool by_line {original && !original->existing};
    if (filled.credit && !original && filled.credits_text.empty ())
        stops ("invoice.credits-missing",
               "A credit note says which invoice it credits.", "credits");
    if (filled.prices_with_vat && worked.customer && !customer.person)
        stops ("invoice.prices-with-vat",
               "An invoice to a company has its prices without VAT.",
               "prices_with_vat");

    /* The lines. */
    std::vector<reckon::Line> lines;
    std::vector<const InvoicingRules::Sale*> used;
    auto to_line {[&] (const InvoiceLine& line, int64_t amount) -> reckon::Line
                  {
                      auto sale {rules ().sale (line.vat)};
                      auto account {line.account};
                      if (account.empty () && sale)
                          account = account_for (sale->sales, chosen);
                      return {line.vat, sale ? sale->rate : 0, account, amount};
                  }};
    std::vector<Credited> before, after;
    if (by_line)
        after = before = credited (filled.credits, *original);
    bool any {false};
    for (size_t i {0}; i < filled.lines.size (); ++i)
    {
        const auto& line {filled.lines[i]};
        told.amounts.lines.emplace_back ();
        if (line.text.empty ())
            stops ("invoice.text-missing", "A line says what it is for.",
                   at_line (i, "text"));
        if (line.quantity.empty () && line.amount.empty ())
        {
            if (!line.price.empty ())
                stops ("invoice.quantity-missing", "How many is not said.",
                       at_line (i, "quantity"));
            continue;
        }
        any = true;
        if (line.price.empty ())
            stops ("invoice.price-missing", "The line has no price.",
                   at_line (i, "price"));
        auto sale {rules ().sale (line.vat)};
        if (!sale)
            stops ("invoice.vat-missing", "It is not said how the line is taxed.",
                   at_line (i, "vat"));
        else if (std::find (used.begin (), used.end (), sale) == used.end ())
            used.push_back (sale);
        int64_t amount {0};
        if (by_line)
        {
            auto n {line_credited (line) - 1};
            const auto& of {original->content.lines[n]};
            auto& now {after[n]};
            auto was {now.amount};
            auto whole {amount_of (of)};
            auto sold {*parse_scaled (of.quantity, quantity_decimals)};
            if (line.quantity.empty ())
                now.by_amount += from_money (line.amount);
            else
                now.quantity += *parse_scaled (line.quantity, quantity_decimals);
            now.amount = now.by_amount +
                reckon::line_amount (
                    now.quantity,
                    parse_scaled (of.price, price_decimals).value_or (0),
                    parse_scaled (of.discount, discount_decimals).value_or (0))
                    .value_or (0);
            amount = now.amount - was;
            if (!is_within (now.quantity, sold) || !is_within (now.amount, whole) ||
                !is_within (amount, whole))
                stops ("invoice.credited-too-much",
                       "More is credited than there is left of the line.",
                       at_line (i, line.quantity.empty () ? "amount"
                                                          : "quantity"));
        }
        else
        {
            amount = amount_of (line);
            lines.push_back (to_line (line, amount));
        }
        told.amounts.lines.back () = money (amount);
    }
    if (by_line)
    {
        /* Everything that has been credited, less what had been before. The
         * rounding of the total goes with the last of it. */
        auto summed {[&] (const std::vector<Credited>& credits)
                     {
                         std::vector<reckon::Line> all;
                         auto how {way};
                         how.round_total = original->round_total;
                         for (size_t n {0}; n < credits.size (); ++n)
                         {
                             const auto& of {original->content.lines[n]};
                             if (of.quantity.empty ())
                                 continue;
                             all.push_back (to_line (of, credits[n].amount));
                             how.round_total = how.round_total &&
                                 credits[n].amount == amount_of (of);
                         }
                         return reckon::add_up (all, how);
                     }};
        worked.sums = reckon::less (summed (after), summed (before));
    }
    else
    {
        way.round_total = worked.round_total = chosen.round_total;
        worked.sums = reckon::add_up (lines, way);
    }
    const auto& sums {worked.sums};
    if (!is_sane (sums.total) || !is_sane (sums.total_value))
        stops ("invoice.too-large", "The amount is too large.", "lines");

    /* What it comes to, per VAT code in the order of the rules. */
    auto& amounts {told.amounts};
    amounts.net = money (sums.net ());
    amounts.vat_total = money (sums.vat_total ());
    if (sums.rounding)
        amounts.rounding = money (sums.rounding);
    amounts.total = money (sums.total);
    if (foreign && way.rate)
    {
        amounts.vat_value = money (sums.vat_total_value ());
        amounts.total_value = money (sums.total_value);
    }
    for (const auto& sale : rules ().sales)
    {
        auto found {sums.vat.find (sale.code)};
        if (found == sums.vat.end () || (by_line && found->second.net == 0 &&
                                         found->second.vat == 0))
            continue;
        InvoiceVat one;
        one.code = sale.code;
        one.title = in_language (sale.title, filled.language);
        one.rate = sale.rate;
        one.net = money (found->second.net);
        one.vat = money (found->second.vat);
        if (foreign && way.rate)
        {
            one.net_value = money (found->second.net_value);
            one.vat_value = money (found->second.vat_value);
        }
        one.note = sale.code == "exempt" && !filled.exempt_note.empty ()
            ? filled.exempt_note : in_language (sale.note, filled.language);
        amounts.vat.push_back (std::move (one));
    }
    if (!any)
        stops ("invoice.no-lines", "The invoice has nothing to charge for.",
               "lines");
    else if (sums.total <= 0)
        stops (sums.total == 0 ? "invoice.total-zero" : "invoice.total-negative",
               "The total has to be more than zero; what is paid back goes on a "
               "credit note.", "lines");

    work_out_house_work (worked, by_line ? &*original : nullptr, before, after);

    /* What the law asks for (design 16, section 5). */
    bool taxable {false}, reverse {false};
    for (auto sale : used)
    {
        taxable = taxable || sale->code != "exempt";
        reverse = reverse || sale->buyer_vat;
        if (!worked.customer)
            continue;
        const auto& country {customer.address.country};
        if (sale->taxed != customer.vat)
            remark ("invoice.vat-unusual");
        else if ((sale->taxed == "eu" && !reference::is_other_eu_country (country)) ||
                 (sale->taxed == "export" &&
                  (country.empty () || reference::is_other_eu_country (country))))
            remark ("invoice.country-unusual");
        if (sale->taxed == "eu" && !customer.vat_number.empty () &&
            !reference::is_other_eu_country (
                reference::country_of_vat_number (customer.vat_number)))
            stops ("invoice.buyer-vat-wrong",
                   "The VAT number of the customer is not from another EU "
                   "country.", "customer");
    }
    if (reverse && worked.customer && customer.vat_number.empty ())
        stops ("invoice.buyer-vat-missing",
               "The customer accounts for the VAT, and its VAT number has to be "
               "on the invoice.", "customer");
    auto seller {seller_now (chosen)};
    if (seller.name.empty ())
        stops ("invoice.seller-name-missing", "The company has no name.",
               "settings.name");
    if (seller.organisation_number.empty ())
        stops ("invoice.seller-number-missing",
               "The company has no organisation number.",
               "settings.organisation_number");
    if (seller.address.city.empty ())
        stops ("invoice.seller-address-missing", "The company has no address.",
               "settings.address");
    if (taxable && seller.vat_number.empty ())
        stops ("invoice.seller-vat-missing",
               "The VAT number of the company has to be on the invoice.",
               "settings.vat_number");
    /* An organisation number that begins with 5 is that of a limited company. */
    if (seller.organisation_number.starts_with ("5") && seller.seat.empty ())
        stops ("invoice.seat-missing",
               "A limited company says where its board has its seat.",
               "settings.seat");
    /* A simplified invoice, up to 4 000 kronor within Sweden, can do without
     * where the buyer is (ML 17:20 and 17:31). */
    bool simplified {!reverse && sums.total_value <= 400'000 &&
                     (!worked.customer || customer.address.country.empty ())};
    if (worked.customer && customer.address.city.empty ())
    {
        if (simplified)
            remark ("invoice.customer-address-missing");
        else
            stops ("invoice.customer-address-missing",
                   "The address of the customer has to be on the invoice.",
                   "customer");
    }
    if (!filled.credit && seller.pay_to == PaymentMeans {})
        remark ("invoice.no-payment-means");

    /* Where it is posted. */
    auto needs {[&] (const std::string& key)
                {
                    if (account_for (key, chosen).empty ())
                        stops ("invoice.account-missing",
                               "There is no account for it in the chart of "
                               "accounts; choose one in the settings.", key);
                }};
    needs ("receivable");
    if (worked.deduction)
        needs ("house-work");
    if (sums.rounding)
        needs ("rounding");
    for (auto sale : used)
    {
        if (!sale->vat.empty () && sums.vat.at (sale->code).vat_value)
            needs (sale->vat);
        for (const auto& [key, amount] : sums.sales)
            if (key.first == sale->code && key.second.empty ())
                needs (sale->sales);
    }
    return worked;
}

/* The lines of the voucher: what the customer owes in debit, what was sold
 * and the VAT in credit; a credit note the other way round. */
std::vector<VoucherLine>
Invoicing::Impl::posting_of (const Worked& worked, bool owed) const
{
    auto chosen {settings ()};
    std::vector<std::pair<std::string, int64_t>> amounts;
    auto post {[&] (const std::string& account, int64_t amount)
               {
                   auto found {std::find_if (amounts.begin (), amounts.end (),
                                             [&] (const auto& one)
                                             { return one.first == account; })};
                   if (found == amounts.end ())
                       amounts.emplace_back (account, amount);
                   else
                       found->second += amount;
               }};
    const auto& sums {worked.sums};
    if (owed)
    {
        post (account_for ("receivable", chosen), worked.to_pay_value ());
        post (account_for ("house-work", chosen), worked.deduction);
    }
    for (const auto& [key, sale] : sums.sales)
        post (key.second, -sale.value);
    for (const auto& [code, vat] : sums.vat)
        if (auto sale {rules ().sale (code)}; sale && !sale->vat.empty ())
            post (account_for (sale->vat, chosen), -vat.vat_value);
    post (account_for ("rounding", chosen), -sums.rounding_value);
    std::vector<VoucherLine> lines;
    for (const auto& [account, amount] : amounts)
        if (amount)
            lines.push_back ({account, money (worked.filled.credit ? -amount : amount),
                              "", "", "", ""});
    return lines;
}

/* --- Asked for -------------------------------------------------------- */

InvoiceRow
Invoicing::Impl::row_of (const std::string& id) const
{
    auto row {invoices.all.at (id).row};
    if (row.state != "draft")
    {
        row.open = money (open_of (id).amount);
        if (auto sent {invoices.deliveries.find (id)};
            sent != invoices.deliveries.end ())
            for (const auto& one : sent->second)
                if (one.reminder.empty ())
                    row.sent = one.date;
        if (auto of {invoices.reminders.find (id)}; of != invoices.reminders.end ())
        {
            row.reminders = static_cast<int> (of->second.size ());
            row.reminded = of->second.rbegin ()->date;
        }
        return row;
    }
    auto content {from_kept<InvoiceContent> (records ().record (id)->body)};
    if (!content)
        return row;
    auto worked {work_out (*content)};
    row.credit = content->credit;
    row.customer = content->customer;
    row.name = worked.customer ? worked.customer->name : "";
    row.date = worked.told.date;
    row.due = worked.told.due;
    row.currency = worked.told.currency;
    row.total = worked.told.amounts.total;
    if (worked.told.amounts.house_work)
        row.to_pay = worked.told.amounts.house_work->to_pay;
    row.credits = content->credits;
    return row;
}

Invoice
Invoicing::Impl::told (const GncSeRecord& record) const
{
    Invoice result;
    result.id = record.id;
    if (record.sealed)
    {
        auto kept {from_kept<KeptInvoice> (record.body).value_or (KeptInvoice {})};
        static_cast<InvoiceContent&> (result) = kept.content;
        result.state = "issued";
        result.existing = kept.existing;
        result.number = kept.number;
        result.reference = kept.reference;
        result.worked_out = {kept.content.date, kept.content.due,
                             kept.content.language, kept.content.currency,
                             kept.cash, kept.amounts, {}, {}};
        result.buyer = kept.buyer;
        if (auto from {records ().record (kept.seller)})
            result.seller = from_kept<InvoiceSeller> (from->body);
        result.voucher = kept.cash ? closing_voucher (record.id) : record.trans;
        result.voucher_label = books.voucher_label (result.voucher);
        result.issued_at.seconds = record.made;
        result.issued_by = record.made_by;
        if (auto by {invoices.credited_by.find (record.id)};
            by != invoices.credited_by.end ())
        {
            std::vector<Place> places;
            for (const auto& note : by->second)
                places.push_back (invoices.places.at (note));
            std::sort (places.begin (), places.end ());
            for (const auto& place : places)
                result.credit_notes.push_back (row_of (std::get<3> (place)));
        }
        for (auto belongs : records ().of_owner (record.id))
            if (belongs->kind == kinds::invoice_file)
                if (auto file {from_kept<KeptInvoiceFile> (belongs->body)})
                    result.file = {file->document, file->sha256, file->size,
                                   {belongs->made}};
        auto open {open_of (record.id)};
        result.open = money (open.amount);
        if (kept.content.currency !=
            gnc_se_book_get_setting (books.engine_book (), "currency"))
            result.open_value = money (open.value);
        if (auto of {invoices.settled.find (record.id)}; of != invoices.settled.end ())
            for (const auto& one : of->second)
                result.settled.push_back ({one.payment,
                                           invoices.payments.at (one.payment).type,
                                           one.date, money (one.amount)});
        tell_happened (result);
        result.house_work_status = house_work_status (record.id);
    }
    else
    {
        auto content {from_kept<InvoiceContent> (record.body)
                          .value_or (InvoiceContent {})};
        static_cast<InvoiceContent&> (result) = content;
        result.state = "draft";
        result.worked_out = work_out (content).told;
    }
    /* Of everything that is told: who issues it has seen what it comes to. */
    result.etag = checksum_of (record.body + boost::json::serialize (to_told (result)),
                               20);
    return result;
}

Result<Page<InvoiceRow>>
Invoicing::invoices (const InvoiceQuery& query) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto from {query.from}, to {query.to};
    for (auto wrong : {tidy_date (from, "from"), tidy_date (to, "to")})
        if (wrong)
            return std::unexpected (*wrong);
    if (!query.state.empty () && query.state != "draft" && query.state != "issued")
        return refused ("request.invalid", "draft or issued is expected.", "state");
    auto wanted {folded_text (trimmed (query.text))};
    auto today {vat::format_date (m->today ())};

    const auto& order {m->invoices.order};
    auto at {order.rbegin ()};
    if (!query.after.empty ())
    {
        auto place {m->invoices.places.find (query.after)};
        if (place == m->invoices.places.end ())
            return refused ("cursor.invalid",
                            "The list has changed; begin from the start.", "after");
        at = std::make_reverse_iterator (order.find (place->second));
    }
    Page<InvoiceRow> page;
    for (; at != order.rend (); ++at)
    {
        const auto& id {std::get<3> (*at)};
        const auto& held {m->invoices.all.at (id)};
        if (!query.state.empty () && held.row.state != query.state)
            continue;
        if (query.open || query.overdue)
        {
            if (held.row.state == "draft" || m->open_of (id).amount == 0 ||
                (query.overdue && (held.row.due.empty () || held.row.due >= today)))
                continue;
        }
        std::optional<InvoiceRow> draft;
        if (held.row.state == "draft")
            draft = m->row_of (id);
        const auto& row {draft ? *draft : held.row};
        if ((!query.customer.empty () && row.customer != query.customer) ||
            (!from.empty () && row.date < from) || (!to.empty () && row.date > to))
            continue;
        if (!wanted.empty () &&
            folded_text (row.number).find (wanted) == std::string::npos &&
            folded_text (row.name).find (wanted) == std::string::npos &&
            held.reference.find (wanted) == std::string::npos)
            continue;
        if (page.items.size () == static_cast<size_t> (query.limit))
        {
            page.next = page.items.back ().id;
            break;
        }
        page.items.push_back (draft ? row : m->row_of (id));
    }
    return page;
}

Result<Invoice>
Invoicing::invoice (const std::string& id) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto record {m->records ().record (id)};
    if (!record || record->kind != kinds::invoice)
        return refused ("invoice.not-found", no_such_invoice);
    return m->told (*record);
}

Result<InvoiceWorkedOut>
Invoicing::work_out (const InvoiceContent& content) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto wanted {m->check (content)};
    if (!wanted)
        return std::unexpected (wanted.error ());
    return m->work_out (*wanted).told;
}

std::optional<VoucherOf>
Invoicing::voucher_of (const std::string& record) const
{
    auto found {m->records ().record (record)};
    if (!found)
        return std::nullopt;
    m->refresh ();
    if (auto held {m->invoices.all.find (record)}; held != m->invoices.all.end ())
        return VoucherOf {held->second.supplier ? "supplier-invoice" : "invoice",
                          record, held->second.row.number};
    /* What takes an invoice from a supplier back goes with that. */
    if (auto held {m->invoices.payments.find (record)};
        held != m->invoices.payments.end () && held->second.type == voided)
        return voucher_of (held->second.invoices.front ());
    return VoucherOf {found->kind == kinds::settlement ? "payment" : found->kind,
                      record, ""};
}

std::string
Invoicing::invoice_of_document (const std::string& document) const
{
    m->refresh ();
    auto found {m->invoices.of_document.find (document)};
    return found == m->invoices.of_document.end () ? std::string {} : found->second;
}

Result<InvoicePrint>
Invoicing::print_invoice (const std::string& id) const
{
    auto found {invoice (id)};
    if (!found)
        return std::unexpected (found.error ());
    if (found->existing)
        return refused ("invoice.existing", "The invoice was issued by another "
                                            "program, and its PDF is there.");
    InvoicePrint print;
    print.invoice = std::move (*found);
    auto& invoice {print.invoice};
    if (invoice.state == "draft")
    {
        auto worked {m->work_out (invoice)};
        static_cast<InvoiceContent&> (invoice) = worked.filled;
        InvoiceBuyer buyer;
        if (worked.customer)
            buyer = {worked.customer->number, worked.customer->name,
                     worked.customer->person, worked.customer->organisation_number,
                     worked.customer->vat_number, worked.customer->address,
                     worked.customer->email};
        invoice.buyer = std::move (buyer);
        invoice.seller = m->seller_now (m->settings ());
    }
    if (!invoice.seller)
        invoice.seller.emplace ();
    print.company_currency = gnc_se_book_get_setting (m->books.engine_book (),
                                                      "currency");
    if (auto of {m->kept_invoice (invoice.credits)})
    {
        print.credits = of->number;
        print.credits_date = of->content.date;
    }
    else
        print.credits = invoice.credits_text;
    if (invoice.state == "issued" && !invoice.credit)
    {
        const auto& seller {*invoice.seller};
        const auto& country {invoice.buyer->address.country};
        print.qr = payment_qr::svg_of (payment_qr::text_of (
            {seller.name, seller.organisation_number, seller.address, seller.pay_to,
             invoice.reference, invoice.date, invoice.due,
             invoice.worked_out.amounts.to_pay (), invoice.worked_out.amounts.vat_total,
             invoice.currency,
             invoice.currency == print.company_currency &&
                 (country.empty () || country == "SE")}));
    }
    return print;
}

/* --- Done -------------------------------------------------------------- */

Result<Invoice>
Invoicing::create_invoice (const InvoiceContent& content)
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto wanted {m->check (content)};
    if (!wanted)
        return std::unexpected (wanted.error ());
    GncSeRecord made;
    made.kind = kinds::invoice;
    made.owner = wanted->customer;
    made.body = to_kept (*wanted);
    auto done {m->books.command ([&] () -> Result<void> {
        /* A draft is nothing yet: it is not in the processing history. */
        made.id = gnc_se_record_add (m->books.engine_book (), made);
        if (made.id.empty ())
            return refused ("invoicing.failed", "The draft was not kept.");
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return invoice (made.id);
}

Result<Invoice>
Invoicing::update_invoice (const std::string& id, const InvoiceContent& content,
                           const std::string& etag)
{
    auto before {invoice (id)};
    if (!before)
        return before;
    if (before->state != "draft")
        return refused ("invoice.issued", "An invoice that has been issued is not "
                                          "changed. It can be credited.");
    if (before->etag != etag)
        return refused ("conflict", "The invoice has been changed by someone "
                                    "else, or comes to something else now.");
    auto wanted {m->check (content)};
    if (!wanted)
        return std::unexpected (wanted.error ());
    auto done {m->books.command ([&] () -> Result<void> {
        if (!gnc_se_record_change (m->books.engine_book (), id, wanted->customer,
                                   to_kept (*wanted)))
            return refused ("invoicing.failed", "The draft was not kept.");
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return invoice (id);
}

Result<void>
Invoicing::delete_invoice (const std::string& id, const std::string& etag,
                           bool only_a_draft)
{
    auto before {invoice (id)};
    if (!before)
        return std::unexpected (before.error ());
    if (before->state != "draft" &&
        (!before->existing || !before->credit_notes.empty ()))
        return refused ("invoice.issued", "An invoice that has been issued is not "
                                          "deleted. It can be credited.");
    if (only_a_draft && before->existing)
        return refused ("auth.forbidden", "Only somebody who may issue invoices "
                                          "removes one that is owed.");
    if (before->etag != etag)
        return refused ("conflict", "The invoice has been changed by someone "
                                    "else, or comes to something else now.");
    if (!before->settled.empty ())
        return refused ("invoice.settled", "Payments go with the invoice. Take "
                                           "them back first.");
    if (!before->reminders.empty () || !before->deliveries.empty ())
        return refused ("invoice.reminded", "The customer has been reminded of the "
                                            "invoice.");
    return m->books.command ([&] () -> Result<void> {
        auto book {m->books.engine_book ()};
        /* Translators: the number of an invoice, and its customer. */
        auto text {said (_("Invoice %s to %s, from another program, was taken "
                           "away."), before->number,
                         before->buyer ? before->buyer->name : std::string {})};
        if (!(before->existing ? gnc_se_record_withdraw (book, id, text)
                               : gnc_se_record_remove (book, id)))
            return refused ("invoicing.failed", "It was not removed.");
        return {};
    });
}

Result<Invoice>
Invoicing::issue_invoice (const std::string& id, const std::string& etag)
{
    auto before {invoice (id)};
    if (!before)
        return before;
    if (before->state != "draft")
        return refused ("invoice.issued", "The invoice has been issued already.");
    if (before->etag != etag)
        return refused ("conflict", "The invoice has been changed by someone "
                                    "else, or comes to something else now.");
    /* The registers may have changed since the draft was saved. */
    auto content {m->check (*before)};
    if (!content)
        return std::unexpected (content.error ());
    auto worked {m->work_out (*content)};
    if (!worked.told.hindrances.empty ())
    {
        const auto& first {worked.told.hindrances.front ()};
        return refused (first.code, first.detail, first.field);
    }

    auto book {m->books.engine_book ()};
    auto chosen {m->settings ()};
    auto format {numbering::Format::read (chosen.invoice_numbers.format,
                                          numbering::Use::Invoice)};
    if (!format)
        return refused (format.error (), "The format of the numbers is wrong.");
    auto number {gnc_se_record_next_number (book, kinds::invoice)};
    const auto& customer {*worked.customer};
    KeptInvoice kept;
    kept.content = worked.filled;
    kept.number = format->write (number, m->about (*vat::parse_date (worked.filled.date),
                                                   worked.filled.credit,
                                                   customer.number));
    if (m->number_is_taken (kept.number))
        return refused ("invoice.number-taken",
                        "Another invoice has the number " + kept.number +
                            ". Choose another format for the numbers.");
    if (!worked.filled.credit)
        kept.reference = reference::ocr (number);
    kept.buyer = {customer.number, customer.name, customer.person,
                  customer.organisation_number, customer.vat_number,
                  customer.address, customer.email};
    kept.round_total = worked.round_total;
    kept.amounts = worked.told.amounts;
    kept.receivable = m->account_for ("receivable", chosen);
    if (worked.deduction)
        kept.house_work = m->account_for ("house-work", chosen);

    /* Translators: the text of a voucher: the number of the invoice and the
     * name of the customer. */
    auto name {said (worked.filled.credit ? _("Credit note %s, %s")
                                          : _("Invoice %s, %s"),
                     kept.number, customer.name)};
    std::unique_ptr<Books::Ready> voucher, offset_voucher;
    if (kept.cash = worked.told.cash; kept.cash)
    {
        for (const auto& line : m->posting_of (worked, false))
            kept.lines.push_back ({line.account, line.amount});
        if (worked.filled.credit && worked.deduction)
        {
            auto whole {worked.to_pay_value () + worked.deduction};
            kept.state_lines = part_of_lines (kept.lines, worked.deduction, whole);
            for (const auto& line : kept.state_lines)
                for (auto& of : kept.lines)
                    if (of.account == line.account)
                        of.amount = money (from_money (of.amount) -
                                           from_money (line.amount));
        }
    }
    else
    {
        auto ready {m->books.ready ({worked.filled.date, name, chosen.invoice_series,
                                     m->posting_of (worked)})};
        if (!ready)
            return std::unexpected (ready.error ());
        voucher = std::move (*ready);
    }

    std::optional<Impl::WorkedPayment> offset;
    if (worked.filled.credit)
        offset = m->settled_by_credit ({worked.filled.credits, worked.filled.date,
                                        worked.to_pay (), worked.to_pay_value (),
                                        id, kept.number, kept.cash, kept.lines});
    if (offset && !offset->lines.empty ())
    {
        auto ready {m->books.ready ({worked.filled.date, name, chosen.payment_series,
                                     offset->lines})};
        if (!ready)
            return std::unexpected (ready.error ());
        offset_voucher = std::move (*ready);
    }
    auto seller {m->seller_now (chosen)};

    auto done {m->books.command ([&] () -> Result<void> {
        kept.seller = m->keep_seller (seller);
        auto trans {voucher ? m->books.enter (*voucher) : nullptr};
        GncSeRecord issued;
        issued.id = id;
        issued.kind = kinds::invoice;
        issued.number = number;
        issued.owner = customer.id;
        issued.body = to_kept (kept);
        /* Translators: the number of the invoice, the customer, and the
         * total with its currency. */
        auto event {said (worked.filled.credit
                              ? _("Credit note %s was issued to %s: %s %s.")
                              : _("Invoice %s was issued to %s: %s %s."),
                          kept.number, customer.name, kept.amounts.total,
                          worked.filled.currency)};
        if (kept.seller.empty () || (voucher && !trans) ||
            gnc_se_record_seal (book, issued, trans, event).empty () ||
            (offset && m->enter_payment (*offset, offset_voucher.get ()).empty ()))
            return refused ("invoicing.failed", "The invoice was not issued.");
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return invoice (id);
}

Result<Invoice>
Invoicing::credit_invoice (const std::string& id)
{
    auto of {invoice (id)};
    if (!of)
        return of;
    if (of->state != "issued")
        return refused ("invoice.not-issued", "A draft is changed, not credited.");
    if (of->credit)
        return refused ("invoice.is-credit", "A credit note is not credited.");
    InvoiceContent note;
    note.customer = of->customer;
    note.credit = true;
    note.credits = id;
    note.language = of->language;
    note.your_reference = of->your_reference;
    note.our_reference = of->our_reference;
    note.order = of->order;
    note.exempt_note = of->exempt_note;
    if (auto kept {m->kept_invoice (id)}; kept && !kept->existing)
    {
        auto credited {m->credited (id, *kept)};
        for (size_t i {0}; i < credited.size (); ++i)
        {
            const auto& line {kept->content.lines[i]};
            auto quantity {parse_scaled (line.quantity, quantity_decimals)};
            auto left {amount_of (line) - credited[i].amount};
            if (!quantity || left == 0)
                continue;
            InvoiceLine back;
            back.credits = static_cast<int> (i) + 1;
            back.text = line.text;
            if (credited[i].by_amount)
                back.amount = money (left);
            else
                back.quantity = write_scaled (*quantity - credited[i].quantity,
                                              quantity_decimals, 0);
            note.lines.push_back (std::move (back));
        }
        if (note.lines.empty ())
            return refused ("invoice.nothing-left", "All of the invoice has been "
                                                    "credited.");
    }
    return create_invoice (note);
}

Result<Invoice>
Invoicing::enter_existing (const ExistingInvoice& what)
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto wanted {what};
    wanted.number = one_line (wanted.number);
    wanted.reference = one_line (wanted.reference);
    auto found {m->customers.find (wanted.customer)};
    if (found == m->customers.end ())
        return refused ("customer.not-found", "There is no such customer.",
                        "customer");
    if (wanted.number.empty ())
        return refused ("invoice.number-missing", "The number of the invoice is "
                                                  "needed.", "number");
    if (m->number_is_taken (wanted.number))
        return refused ("invoice.number-taken",
                        "Another invoice has the number " + wanted.number + ".",
                        "number");
    for (auto wrong : {tidy_date (wanted.date, "date"), tidy_date (wanted.due, "due"),
                       m->wrong_currency (wanted.currency),
                       tidy_number (wanted.total, money_decimals, 2, "total"),
                       tidy_number (wanted.open, money_decimals, 2, "open"),
                       tidy_number (wanted.value, money_decimals, 2, "value")})
        if (wrong)
            return std::unexpected (*wrong);
    if (wanted.date.empty ())
        return refused ("date.invalid", "The date is needed.", "date");
    if (wanted.credit)
        wanted.due.clear ();
    else if (wanted.due.empty ())
        wanted.due = days_after (wanted.date, found->second.payment_days.value_or (
                                                  m->settings ().payment_days));
    if (!wanted.credit && wanted.due < wanted.date)
        return refused ("invoice.due-before-date", "It is due before its date.",
                        "due");
    auto total {from_money (wanted.total)};
    if (wanted.open.empty ())
        wanted.open = wanted.total;
    auto open {from_money (wanted.open)};
    if (total <= 0)
        return refused ("invoice.total-zero", "The total is more than zero.",
                        "total");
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

    const auto& customer {found->second};
    KeptInvoice kept;
    kept.existing = true;
    kept.receivable = m->account_for ("receivable", m->settings ());
    if (kept.receivable.empty ())
        return refused ("invoice.account-missing",
                        "There is no account for it in the chart of accounts; "
                        "choose one in the settings.", "receivable");
    kept.number = wanted.number;
    kept.reference = wanted.reference;
    kept.content.customer = customer.id;
    kept.content.credit = wanted.credit;
    kept.content.date = wanted.date;
    kept.content.due = wanted.due;
    kept.content.currency = wanted.currency;
    kept.content.language = customer.language.empty () ? m->settings ().language
                                                       : customer.language;
    kept.buyer = {customer.number, customer.name, customer.person,
                  customer.organisation_number, customer.vat_number,
                  customer.address, customer.email};
    kept.amounts.total = wanted.total;
    kept.open = wanted.open;
    kept.open_value = wanted.value;
    GncSeRecord made;
    made.kind = kinds::invoice;
    made.owner = customer.id;
    made.body = to_kept (kept);
    auto done {m->books.command ([&] () -> Result<void> {
        /* Translators: the number of the invoice, the customer, and what is
         * left to pay with its currency. */
        made.id = gnc_se_record_seal (
            m->books.engine_book (), made, nullptr,
            said (_("Invoice %s to %s, from another program, was entered with "
                    "%s %s left to pay."), kept.number, customer.name, kept.open,
                  wanted.currency));
        if (made.id.empty ())
            return refused ("invoicing.failed", "The invoice was not kept.");
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return invoice (made.id);
}

Result<Invoice>
Invoicing::keep_invoice_file (const std::string& id, const StoredFile& file,
                              const std::string& name)
{
    auto before {invoice (id)};
    if (!before)
        return before;
    if (before->state != "issued")
        return refused ("invoice.not-issued", "A draft has no PDF to be kept.");
    if (before->existing)
        return refused ("invoice.existing", "The invoice was issued by another "
                                            "program, and its PDF is there.");
    /* Two may have asked for it at the same time. */
    if (before->file)
        return before;
    auto files {m->books.document_directory ()};
    if (!files)
        return refused ("documents.unavailable",
                        "The company has no directory for documents.");
    if (file.size <= 0 || files->size (file.sha256) != file.size)
        return refused ("document.file-missing",
                        "The file of the document is not in place.");
    auto book {m->books.engine_book ()};
    bool cash {before->worked_out.cash};
    auto trans {before->voucher.empty () || cash
                    ? nullptr : m->books.transaction_with_id (before->voucher)};
    auto done {m->books.command ([&] () -> Result<void> {
        KeptInvoiceFile kept {"", file.sha256, file.size};
        /* Without a voucher it is in no place where documents are looked
         * for: the invoice has it. */
        if (trans)
        {
            GncSeDocument made;
            made.name = clean_file_name (name);
            made.kind = "application/pdf";
            made.size = file.size;
            made.sha256 = file.sha256;
            auto added {gnc_se_document_add (book, made)};
            if (!added || gnc_se_document_link (added->id, trans) !=
                              GncSeDocumentFault::NONE)
                return refused ("invoicing.failed", "The PDF was not kept.");
            kept.document = added->id;
        }
        GncSeRecord record;
        record.kind = kinds::invoice_file;
        record.owner = id;
        record.body = to_kept (kept);
        /* Translators: the number of an invoice. */
        if (gnc_se_record_seal (book, record, nullptr,
                                said (_("The PDF of invoice %s was made."),
                                      before->number)).empty ())
            return refused ("invoicing.failed", "The PDF was not kept.");
        /* It may have been paid already. */
        if (cash)
            for (const auto& paid : before->settled)
                if (auto with {m->books.transaction_with_id (
                        m->records ().record (paid.id)->trans)};
                    with && !m->link_papers (id, with))
                    return refused ("invoicing.failed", "The PDF was not kept.");
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return invoice (id);
}

} // namespace gcse
