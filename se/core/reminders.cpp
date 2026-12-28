// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file reminders.cpp
 *  @brief That an invoice was sent, and that it was asked for again. See
 *  invoicing.hpp.
 *
 *  A reminder is no voucher: the interest and the fee that it asks for are in
 *  the books once they are paid. Design: docs/design/16-invoices.md.
 */

#include "invoicing-impl.hpp"

#include "late-interest.hpp"
#include "payment-qr.hpp"

#include <gnc-se.hpp>

#include <algorithm>

namespace gcse
{

namespace
{

constexpr const char* no_such_reminder {"There is no such reminder."};

/* The amount in the currency of the invoice for one in the books. */
int64_t
in_that_of (const auto& held, int64_t value)
{
    return held.value == held.total || held.value <= 0
        ? value : reckon::part_of (value, held.total, held.value);
}

} // namespace

/* --- Kept up to date ---------------------------------------------------- */

void
Invoicing::Impl::Held_invoices::take_happened (const GncSeRecord& record)
{
    Happened one;
    one.made = record.made;
    one.id = record.id;
    if (record.kind == kinds::delivery)
    {
        auto kept {from_kept<KeptDelivery> (record.body).value_or (KeptDelivery {})};
        one.ordinal = kept.ordinal;
        one.date = kept.date;
        one.reminder = kept.reminder;
        one.message_id = kept.message_id;
        deliveries[record.owner].insert (std::move (one));
    }
    else
    {
        auto kept {from_kept<KeptReminder> (record.body).value_or (KeptReminder {})};
        one.ordinal = kept.worked.ordinal;
        one.date = kept.worked.date;
        one.fee = from_money (kept.worked.fee);
        one.interest = from_money (kept.worked.interest) +
            from_money (kept.worked.interest_paid);
        one.compensation = from_money (kept.worked.compensation);
        reminders[record.owner].insert (std::move (one));
    }
    happened_to[record.id] = record.owner;
}

void
Invoicing::Impl::Held_invoices::forget_happened (const std::string& id)
{
    auto found {happened_to.find (id)};
    if (found == happened_to.end ())
        return;
    for (auto all : {&deliveries, &reminders})
        if (auto of {all->find (found->second)}; of != all->end ())
        {
            std::erase_if (of->second,
                           [&] (const Happened& one) { return one.id == id; });
            if (of->second.empty ())
                all->erase (of);
        }
    happened_to.erase (found);
}

/* --- Rates --------------------------------------------------------------- */

std::optional<Error>
Invoicing::Impl::tidy (std::vector<ReferenceRate>& rates)
{
    for (size_t i {0}; i < rates.size (); ++i)
    {
        auto at {"reference_rates[" + std::to_string (i) + "]."};
        auto& one {rates[i]};
        if (auto wrong {tidy_date (one.from, "from")})
            return Error {wrong->code, wrong->message, at + "from"};
        if (one.from.size () != 10 || (one.from.substr (5) != "01-01" &&
                                       one.from.substr (5) != "07-01"))
            return Error {"reference-rate.day-invalid",
                          "The reference rate changes on the first of January and "
                          "of July.", at + "from"};
        if (auto wrong {tidy_number (one.rate, 2, 0, at + "rate")})
            return wrong;
        auto rate {from_money (one.rate)};
        if (one.rate.empty () || rate < -100'00 || rate > 100'00)
            return Error {"amount.invalid", "A rate in percent is needed.",
                          at + "rate"};
    }
    std::stable_sort (rates.begin (), rates.end (),
                      [] (const ReferenceRate& a, const ReferenceRate& b)
                      { return a.from < b.from; });
    for (size_t i {1}; i < rates.size (); ++i)
        if (rates[i].from == rates[i - 1].from)
            return Error {"reference-rate.twice", "There are two for the same half "
                                                  "year.", "reference_rates"};
    return std::nullopt;
}

std::vector<ReferenceRate>
Invoicing::Impl::reference_rates (const InvoiceSettingsContent& chosen) const
{
    std::map<std::string, std::string> all;
    for (const auto* some : {&rules ().reference_rates, &chosen.reference_rates})
        for (const auto& one : *some)
            all[one.from] = one.rate;
    std::vector<ReferenceRate> rates;
    for (const auto& [from, rate] : all)
        rates.push_back ({from, rate});
    return rates;
}

/* --- Worked out ---------------------------------------------------------- */

Invoicing::Impl::Claims
Invoicing::Impl::claims_on (const std::string& id) const
{
    Claims claims;
    if (auto of {invoices.reminders.find (id)}; of != invoices.reminders.end ())
    {
        for (const auto& one : of->second)
        {
            claims.fee += one.fee;
            claims.compensation += one.compensation;
        }
        claims.interest = of->second.rbegin ()->interest;
    }
    claims.compensated = claims.compensation > 0;
    int64_t fees_paid {0};
    if (auto of {invoices.settled.find (id)}; of != invoices.settled.end ())
        for (const auto& one : of->second)
        {
            /* Of a payment for several invoices it is not known which one the
             * interest was for. */
            const auto& payment {invoices.payments.at (one.payment)};
            if (payment.invoices.size () != 1)
                continue;
            claims.interest_paid += payment.interest;
            fees_paid += payment.fee;
        }
    const auto& held {invoices.all.at (id)};
    claims.interest_paid = in_that_of (held, claims.interest_paid);
    claims.fees_paid = in_that_of (held, fees_paid);
    /* Fees for reminders are owed only as far as they come to more than the
     * compensation (§ 5), and no fee does: so they are not owed besides it,
     * and what was paid of them was paid of it. */
    if (claims.compensated)
    {
        claims.fee = 0;
        claims.compensation =
            std::max<int64_t> (claims.compensation - claims.fees_paid, 0);
    }
    else
        claims.fee = std::max<int64_t> (claims.fee - claims.fees_paid, 0);
    claims.interest = std::max<int64_t> (claims.interest - claims.interest_paid, 0);
    return claims;
}

Result<KeptReminder>
Invoicing::Impl::work_out (const Invoice& invoice, const NewReminder& wanted) const
{
    if (invoice.state != "issued")
        return refused ("invoice.not-issued", "A draft is not reminded of.");
    if (invoice.credit)
        return refused ("invoice.is-credit", "Nothing is to be paid of a credit "
                                             "note.");
    auto open {open_of (invoice.id).amount};
    if (open <= 0)
        return refused ("reminder.nothing-open", "The invoice is paid.");
    auto chosen {settings ()};
    /* What was said on the invoice is what was agreed. */
    auto terms {invoice.seller ? *invoice.seller : seller_now (chosen)};
    KeptReminder kept;
    auto& worked {kept.worked};
    worked.date = wanted.date;
    worked.due = wanted.due;
    for (auto wrong : {tidy_date (worked.date, "date"), tidy_date (worked.due, "due")})
        if (wrong)
            return std::unexpected (*wrong);
    if (worked.date.empty ())
        worked.date = vat::format_date (today ());
    if (worked.date <= invoice.due)
        return refused ("reminder.not-overdue", "The invoice is not overdue then.",
                        "date");
    if (worked.due.empty ())
        worked.due = days_after (worked.date, chosen.reminder_days);
    if (worked.due < worked.date)
        return refused ("invoice.due-before-date", "It is due before its date.",
                        "due");
    if (auto of {invoices.reminders.find (invoice.id)}; of != invoices.reminders.end ())
    {
        const auto& last {*of->second.rbegin ()};
        worked.ordinal = last.ordinal + 1;
        if (worked.date < last.date)
            return refused ("reminder.before-last",
                            "There is a reminder with a later date.", "date");
    }
    worked.currency = invoice.currency;
    worked.open = money (open);
    auto company_currency {gnc_se_book_get_setting (books.engine_book (), "currency")};

    int64_t interest {0};
    if (wanted.interest.value_or (terms.late_interest != "none"))
    {
        std::vector<late::From> left {{"", invoices.all.at (invoice.id).total}};
        if (auto of {invoices.settled.find (invoice.id)};
            of != invoices.settled.end ())
            for (const auto& one : of->second)
                /* What is paid on a day was owed that day. */
                left.push_back ({days_after (one.date, 1),
                                 left.back ().value - one.amount});
        std::vector<late::From> rates;
        if (terms.late_interest == "agreed")
            rates = {{"", from_money (terms.late_interest_rate)}};
        else
        {
            for (const auto& one : reference_rates (chosen))
                rates.push_back ({one.from, from_money (one.rate) + late::added_by_law});
            if (!late::is_known (invoice.due, worked.date, rates))
                worked.remarks.push_back ("reference-rate.unknown");
        }
        for (const auto& one : late::interest (invoice.due, worked.date, left, rates))
        {
            worked.periods.push_back ({one.from, one.to, one.days, money (one.amount),
                                       write_scaled (one.rate, 2, 0),
                                       money (one.interest)});
            interest += one.interest;
        }
    }
    auto claims {claims_on (invoice.id)};
    auto paid {std::min (claims.interest_paid, interest)};
    if (paid > 0)
        worked.interest_paid = money (paid);
    interest -= std::max<int64_t> (paid, 0);
    if (interest)
        worked.interest = money (interest);

    kept.buyer = invoice.buyer.value_or (InvoiceBuyer {});
    /* It goes to where the customer is now. */
    if (auto found {customers.find (invoice.customer)}; found != customers.end ())
    {
        const auto& customer {found->second};
        kept.buyer = {customer.number, customer.name, customer.person,
                      customer.organisation_number, customer.vat_number,
                      customer.address, customer.email};
    }

    /* The law gives it between businesses, and to a business of a public
     * body, in kronor and once for a debt (lag 1981:739 § 4 a). It takes no
     * agreement. */
    bool given {!kept.buyer.person && worked.currency == "SEK" &&
                company_currency == "SEK"};
    bool compensated {wanted.compensation.value_or (
        chosen.late_compensation && given && !claims.compensated)};
    if (compensated)
    {
        if (kept.buyer.person)
            return refused ("reminder.compensation-consumer",
                            "The compensation for late payment is for businesses "
                            "and public bodies, and not for private persons.",
                            "compensation");
        if (!given)
            return refused ("reminder.compensation-currency",
                            "The compensation for late payment is in kronor, for "
                            "an invoice in kronor.", "compensation");
        if (claims.compensated)
            return refused ("reminder.compensation-twice",
                            "The compensation for late payment has been asked for "
                            "with an earlier reminder.", "compensation");
        worked.compensation = money (compensation_by_law);
    }

    std::string fee;
    if (wanted.fee)
        fee = *wanted.fee;
    else if (worked.ordinal == 1 && worked.currency == company_currency &&
             !compensated)
        fee = terms.reminder_fee;
    if (auto wrong {tidy_number (fee, 2, 2, "fee")})
        return std::unexpected (*wrong);
    auto asked {from_money (fee)};
    if (asked < 0 || (worked.currency == "SEK" && asked > highest_fee))
        return refused ("reminder.fee-too-high",
                        "The law sets the fee for a reminder to at most 60 kronor.",
                        "fee");
    /* Not both: a fee is owed only as far as it is more than the
     * compensation (§ 5). */
    if (asked && (compensated || claims.compensated))
        return refused ("reminder.fee-with-compensation",
                        "A fee for the reminder is not owed besides the "
                        "compensation for late payment.", "fee");
    if (asked)
        worked.fee = fee;
    int64_t compensation {claims.compensation}, fees {claims.fee};
    if (compensated)
    {
        /* What was paid for the reminders before counts. */
        auto paid {std::min (claims.fees_paid, compensation_by_law)};
        if (paid)
            worked.fees_paid = money (paid);
        compensation = compensation_by_law - paid;
        fees = 0;
    }
    else if (claims.compensation)
        worked.earlier_compensation = money (claims.compensation);
    if (fees)
        worked.earlier_fees = money (fees);
    if (asked && worked.ordinal > 1)
        worked.remarks.push_back ("reminder.fee-again");
    /* It takes an agreement, made at the latest when the debt arose. */
    if (asked && terms.reminder_fee.empty ())
        worked.remarks.push_back ("reminder.fee-not-agreed");
    if (!invoice.existing && !invoices.deliveries.contains (invoice.id))
        worked.remarks.push_back ("reminder.invoice-not-sent");
    worked.total = money (open + interest + asked + fees + compensation);

    kept.text = trimmed (wanted.text);
    kept.language = invoice.language;
    return kept;
}

/* --- Asked for ----------------------------------------------------------- */

Reminder
Invoicing::Impl::told_reminder (const GncSeRecord& record) const
{
    auto kept {from_kept<KeptReminder> (record.body).value_or (KeptReminder {})};
    Reminder told;
    static_cast<ReminderWorkedOut&> (told) = std::move (kept.worked);
    told.remarks.clear ();
    told.id = record.id;
    told.invoice = record.owner;
    if (auto of {invoices.all.find (record.owner)}; of != invoices.all.end ())
        told.number = of->second.row.number;
    told.text = kept.text;
    told.language = kept.language;
    if (auto of {invoices.deliveries.find (record.owner)};
        of != invoices.deliveries.end ())
        for (const auto& one : of->second)
            told.sent = told.sent || one.reminder == record.id;
    told.made_at.seconds = record.made;
    told.made_by = record.made_by;
    told.etag = checksum_of (boost::json::serialize (to_told (told)), 20);
    return told;
}

void
Invoicing::Impl::tell_happened (Invoice& invoice) const
{
    if (auto of {invoices.deliveries.find (invoice.id)};
        of != invoices.deliveries.end ())
        for (const auto& one : of->second)
        {
            auto record {records ().record (one.id)};
            Delivery told;
            static_cast<NewDelivery&> (told) =
                from_kept<NewDelivery> (record->body).value_or (NewDelivery {});
            told.id = record->id;
            told.made_at.seconds = record->made;
            told.made_by = record->made_by;
            invoice.deliveries.push_back (std::move (told));
        }
    if (auto of {invoices.reminders.find (invoice.id)}; of != invoices.reminders.end ())
    {
        for (const auto& one : of->second)
            invoice.reminders.push_back (told_reminder (*records ().record (one.id)));
        auto claims {claims_on (invoice.id)};
        if (claims.fee || claims.interest || claims.compensation)
            invoice.claimed = {claims.interest ? money (claims.interest) : "",
                               claims.fee ? money (claims.fee) : "",
                               claims.compensation ? money (claims.compensation)
                                                   : ""};
    }
}

Result<ReminderWorkedOut>
Invoicing::work_out (const std::string& id, const NewReminder& reminder) const
{
    auto of {invoice (id)};
    if (!of)
        return std::unexpected (of.error ());
    return m->work_out (*of, reminder)
        .transform ([] (KeptReminder kept) { return std::move (kept.worked); });
}

Result<Reminder>
Invoicing::reminder (const std::string& id) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto record {m->records ().record (id)};
    if (!record || record->kind != kinds::reminder)
        return refused ("reminder.not-found", no_such_reminder);
    return m->told_reminder (*record);
}

Result<ReminderPrint>
Invoicing::print_reminder (const std::string& id) const
{
    auto found {reminder (id)};
    if (!found)
        return std::unexpected (found.error ());
    auto of {invoice (found->invoice)};
    auto kept {from_kept<KeptReminder> (m->records ().record (id)->body)};
    if (!of || !kept)
        return refused ("reminder.not-found", no_such_reminder);
    ReminderPrint print;
    print.reminder = std::move (*found);
    print.buyer = kept->buyer;
    if (auto from {m->records ().record (kept->seller)})
        print.seller = from_kept<InvoiceSeller> (from->body).value_or (InvoiceSeller {});
    for (const auto& one : of->reminders)
        if (one.ordinal < print.reminder.ordinal)
            print.earlier.push_back (one);
    print.company_currency = gnc_se_book_get_setting (m->books.engine_book (),
                                                      "currency");
    const auto& country {print.buyer.address.country};
    print.qr = payment_qr::svg_of (payment_qr::text_of (
        {print.seller.name, print.seller.organisation_number, print.seller.address,
         print.seller.pay_to, of->reference.empty () ? of->number : of->reference,
         print.reminder.date, print.reminder.due, print.reminder.total, "",
         print.reminder.currency,
         print.reminder.currency == print.company_currency &&
             (country.empty () || country == "SE")}));
    print.invoice = std::move (*of);
    return print;
}

/* --- Done ---------------------------------------------------------------- */

Result<Delivery>
Invoicing::add_delivery (const std::string& id, const NewDelivery& delivery)
{
    auto of {invoice (id)};
    if (!of)
        return std::unexpected (of.error ());
    if (of->state != "issued")
        return refused ("invoice.not-issued", "A draft is not sent.");
    auto wanted {delivery};
    wanted.message_id = trimmed (wanted.message_id);
    if (!wanted.message_id.empty ())
        for (const auto& one : of->deliveries)
            if (one.message_id == wanted.message_id && one.reminder == wanted.reminder)
                return one;
    if (wanted.way != "mail" && wanted.way != "post" && wanted.way != "other")
        return refused ("request.invalid", "mail, post or other is expected.", "way");
    if (auto wrong {tidy_date (wanted.date, "date")})
        return std::unexpected (*wrong);
    if (wanted.date.empty ())
        wanted.date = vat::format_date (m->today ());
    for (auto& address : wanted.to)
        address = one_line (address);
    std::erase (wanted.to, "");
    std::string ordinal;
    if (!wanted.reminder.empty ())
    {
        for (const auto& one : of->reminders)
            if (one.id == wanted.reminder)
                ordinal = std::to_string (one.ordinal);
        if (ordinal.empty ())
            return refused ("reminder.not-found", no_such_reminder, "reminder");
    }
    else if (of->existing)
        return refused ("invoice.existing", "The invoice was sent by the program that "
                                            "issued it.");
    KeptDelivery kept {std::move (wanted), static_cast<int> (of->deliveries.size ()) + 1};
    GncSeRecord record;
    record.kind = kinds::delivery;
    record.owner = id;
    record.body = to_kept (kept);
    /* Not to whom: the processing history is for good, and an address is about
     * a person. Translators: the number of an invoice, and of a reminder. */
    auto event {ordinal.empty ()
                    ? said (kept.way == "mail" ? _("Invoice %s was sent by e-mail.")
                                               : _("Invoice %s was sent."),
                            of->number)
                    : said (_("Reminder %s of invoice %s was sent."), ordinal,
                            of->number)};
    auto done {m->books.command ([&] () -> Result<void> {
        record.id = gnc_se_record_seal (m->books.engine_book (), record, nullptr, event);
        if (record.id.empty ())
            return refused ("invoicing.failed", "It was not entered.");
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    auto after {invoice (id)};
    if (!after)
        return std::unexpected (after.error ());
    for (const auto& one : after->deliveries)
        if (one.id == record.id)
            return one;
    return refused ("invoicing.failed", "It was not entered.");
}

Result<Reminder>
Invoicing::create_reminder (const std::string& id, const NewReminder& wanted)
{
    auto of {invoice (id)};
    if (!of)
        return std::unexpected (of.error ());
    auto worked {m->work_out (*of, wanted)};
    if (!worked)
        return std::unexpected (worked.error ());
    auto& kept {*worked};
    auto seller {m->seller_now (m->settings ())};
    std::string made;
    auto done {m->books.command ([&] () -> Result<void> {
        kept.seller = m->keep_seller (seller);
        GncSeRecord record;
        record.kind = kinds::reminder;
        record.owner = id;
        record.body = to_kept (kept);
        /* Translators: the number of the reminder and of the invoice, and what is
         * to be paid with its currency. */
        if (!kept.seller.empty ())
            made = gnc_se_record_seal (
                m->books.engine_book (), record, nullptr,
                said (_("Reminder %s of invoice %s was made: %s %s."),
                      std::to_string (kept.worked.ordinal), of->number,
                      kept.worked.total, kept.worked.currency));
        if (made.empty ())
            return refused ("invoicing.failed", "The reminder was not made.");
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return reminder (made);
}

Result<void>
Invoicing::delete_reminder (const std::string& id, const std::string& etag)
{
    auto before {reminder (id)};
    if (!before)
        return std::unexpected (before.error ());
    if (before->etag != etag)
        return refused ("conflict", "Something has been done with the reminder since "
                                    "it was looked at.");
    if (before->sent)
        return refused ("reminder.sent", "The customer has it.");
    if (m->invoices.reminders.at (before->invoice).rbegin ()->id != id)
        return refused ("reminder.not-last", "There is a later reminder.");
    return m->books.command ([&] () -> Result<void> {
        /* Translators: the number of a reminder, and of its invoice. */
        if (!gnc_se_record_withdraw (
                m->books.engine_book (), id,
                said (_("Reminder %s of invoice %s was taken away."),
                      std::to_string (before->ordinal), before->number)))
            return refused ("invoicing.failed", "It was not taken away.");
        return {};
    });
}

} // namespace gcse
