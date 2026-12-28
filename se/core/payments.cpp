// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file payments.cpp
 *  @brief What settles invoices, and what is left of them. See
 *  invoicing.hpp.
 *
 *  An invoice has no balance of its own: what is open of it is its total
 *  less all that has been settled, up to a day or altogether. Design:
 *  docs/design/16-invoices.md.
 */

#include "invoicing-impl.hpp"
#include "payment-reference.hpp"

#include <gnc-se.hpp>
#include <gnc-se-documents.hpp>

#include <algorithm>
#include <cstdlib>

namespace gcse
{

namespace
{

/* A payment that is off by less than this is rounded off; one that is off by
 * more is of something else. */
constexpr int64_t largest_rounding {100};

constexpr const char* no_such_payment {"There is no such payment."};

bool
are_opposite (int64_t one, int64_t other)
{
    return (one < 0) != (other < 0);
}

/* Whether what is owed on it is a claim of the company or on it: what is open
 * of a credit note takes away from what the customer owes, and an invoice from
 * a supplier is the other way around. */
int64_t
sign_of (const auto& held)
{
    return held.supplier == held.row.credit ? 1 : -1;
}

std::vector<KeptLine>
the_other_way (std::vector<KeptLine> lines)
{
    for (auto& line : lines)
        line.amount = money (-from_money (line.amount));
    return lines;
}

std::string
unless_nothing (int64_t amount)
{
    return amount ? money (amount) : "";
}

} // namespace

/* --- Kept up to date ---------------------------------------------------- */

void
Invoicing::Impl::Held_invoices::take_payment (const GncSeRecord& record)
{
    auto kept {from_kept<KeptPayment> (record.body)};
    if (!kept)
    {
        g_warning ("The payment %s cannot be read.", record.id.c_str ());
        return;
    }
    HeldPayment held {kept->type, record.owner, kept->date, record.made,
                      kept->type == "linked" ? record.trans : std::string {},
                      kept->undoes, {}, from_money (kept->interest),
                      from_money (kept->fee), kept->claim};
    for (const auto& part : kept->parts)
    {
        Settled one {kept->date, record.id, from_money (part.amount),
                     from_money (part.value), from_money (part.cash)};
        if (!part.state.empty ())
        {
            SettledByState by {kept->date, record.id, from_money (part.received),
                               from_money (part.state),
                               from_money (part.state_cash)};
            auto& of {by_state[part.invoice]};
            of.insert (std::upper_bound (of.begin (), of.end (), by), by);
        }
        if (one.amount || part.state.empty ())
        {
            auto& all {settled[part.invoice]};
            all.insert (std::upper_bound (all.begin (), all.end (), one), one);
        }
        held.invoices.push_back (part.invoice);
        if (held.type == voided)
            voids.insert (part.invoice);
    }
    if (held.type != voided)
        payment_order.insert ({held.date, held.made, record.id});
    if (!held.linked.empty ())
        linked[held.linked].insert (record.id);
    if (!held.undoes.empty ())
        undone_by[held.undoes] = record.id;
    payments[record.id] = std::move (held);
}

void
Invoicing::Impl::Held_invoices::forget_payment (const std::string& id)
{
    auto found {payments.find (id)};
    if (found == payments.end ())
        return;
    const auto& held {found->second};
    for (const auto& invoice : held.invoices)
    {
        if (held.type == voided)
            voids.erase (invoice);
        if (auto of {settled.find (invoice)}; of != settled.end ())
        {
            std::erase_if (of->second,
                           [&] (const Settled& one) { return one.payment == id; });
            if (of->second.empty ())
                settled.erase (of);
        }
        if (auto of {by_state.find (invoice)}; of != by_state.end ())
        {
            std::erase_if (of->second, [&] (const SettledByState& one)
                           { return one.payment == id; });
            if (of->second.empty ())
                by_state.erase (of);
        }
    }
    payment_order.erase ({held.date, held.made, id});
    if (auto by {linked.find (held.linked)};
        by != linked.end () && by->second.erase (id) && by->second.empty ())
        linked.erase (by);
    undone_by.erase (held.undoes);
    payments.erase (found);
}

Invoicing::Impl::Open
Invoicing::Impl::open_of (const std::string& id, const std::string& date) const
{
    auto found {invoices.all.find (id)};
    if (found == invoices.all.end ())
        return {};
    Open open {found->second.total, found->second.value};
    if (auto of {invoices.settled.find (id)}; of != invoices.settled.end ())
        for (const auto& one : of->second)
            if (date.empty () || one.date <= date)
            {
                open.amount -= one.amount;
                open.value -= one.value;
            }
    return open;
}

/* --- Worked out --------------------------------------------------------- */

Result<Invoicing::Impl::WorkedPayment>
Invoicing::Impl::work_out (const NewPayment& wanted) const
{
    auto book {books.engine_book ()};
    auto chosen {settings ()};
    auto company_currency {gnc_se_book_get_setting (book, "currency")};
    WorkedPayment worked;
    auto& kept {worked.kept};
    kept.type = trimmed (wanted.type);
    kept.date = wanted.date;
    if (is_of_state (kept.type))
        return work_out_of_state (wanted);
    bool payment {kept.type == "payment"}, linked {kept.type == "linked"},
        offset {kept.type == "offset"}, loss {kept.type == "loss"};
    if (!payment && !linked && !offset && !loss)
        return refused ("request.invalid", "payment, linked, offset, loss, claim or "
                                           "repaid is expected.", "type");
    if (!wanted.claim.empty ())
        return refused ("request.invalid", "This goes with what the tax agency "
                                           "paid.", "claim");
    if (auto wrong {tidy_date (kept.date, "date")})
        return std::unexpected (*wrong);
    if (kept.date.empty ())
        kept.date = vat::format_date (today ());
    kept.note = trimmed (wanted.note);

    auto amount {wanted.amount}, charge {wanted.charge}, interest {wanted.interest},
        fee {wanted.fee}, account_amount {wanted.account_amount};
    for (auto wrong : {tidy_number (amount, 2, 2, "amount"),
                       tidy_number (charge, 2, 2, "charge"),
                       tidy_number (interest, 2, 2, "interest"),
                       tidy_number (fee, 2, 2, "fee"),
                       tidy_number (account_amount, 2, 2, "account_amount")})
        if (wrong)
            return std::unexpected (*wrong);
    if (!payment)
        for (auto [text, field] :
             std::initializer_list<std::pair<const std::string*, const char*>> {
                 {&amount, "amount"}, {&charge, "charge"}, {&interest, "interest"},
                 {&fee, "fee"}, {&account_amount, "account_amount"}, {&wanted.account, "account"}})
            if (!text->empty ())
                return refused ("request.invalid", "This goes with money that is "
                                                   "paid.", field);
    auto charged {from_money (charge)}, earned {from_money (interest)},
        reminded {from_money (fee)};
    if (charged < 0 || earned < 0 || reminded < 0)
        return refused ("amount.invalid", "It is less than nothing.",
                        charged < 0 ? "charge" : earned < 0 ? "interest" : "fee");
    /* What is paid to a supplier is said as more than nothing. Below, more
     * than nothing is always money that comes in. */
    bool supplier {false};
    int64_t way {1};

    /* The invoices. */
    if (wanted.parts.empty ())
        return refused ("payment.no-parts", "It is not said which invoice it is "
                                            "for.", "parts");
    struct Part
    {
        const Held* held;
        Open open;
        int64_t amount {0};
        int64_t value {0};
        bool foreign {false};
        /* With the cash method: what was not in the books, and as what it is
         * posted now. */
        int64_t cash {0};
        std::vector<KeptLine> lines {};
    };
    std::vector<Part> parts;
    bool foreign {false};
    for (size_t i {0}; i < wanted.parts.size (); ++i)
    {
        const auto& part {wanted.parts[i]};
        auto at {[i] (const char* field)
                 { return "parts[" + std::to_string (i) + "]." + field; }};
        auto found {invoices.all.find (part.invoice)};
        if (found == invoices.all.end ())
            return refused ("invoice.not-found", "There is no such invoice.",
                            at ("invoice"));
        const auto& held {found->second};
        if (held.row.state != "issued")
            return refused ("invoice.not-issued", "A draft is not paid.",
                            at ("invoice"));
        for (const auto& other : parts)
        {
            if (other.held == &held)
                return refused ("payment.invoice-twice", "The invoice is there "
                                                         "twice.", at ("invoice"));
            if (other.held->row.customer != held.row.customer)
                return refused ("payment.several-customers",
                                "The invoices are of different customers or "
                                "suppliers.", at ("invoice"));
        }
        if (held.supplier && loss)
            return refused ("payment.loss-of-supplier",
                            "Only what a customer owes is written off.", "type");
        parts.push_back ({&held, open_of (part.invoice), 0, 0,
                          held.row.currency != company_currency});
        foreign = foreign || parts.back ().foreign;
        worked.party = held.row.customer;
        supplier = held.supplier;
    }
    way = supplier ? -1 : 1;
    earned *= way;
    reminded *= way;

    /* One against another: as much as there is of both. */
    std::optional<int64_t> both;
    if (offset && parts.size () == 2 &&
        are_opposite (sign_of (*parts[0].held) * parts[0].open.amount,
                      sign_of (*parts[1].held) * parts[1].open.amount))
        both = std::min (std::abs (parts[0].open.amount),
                         std::abs (parts[1].open.amount));
    /* What came in for a single invoice is what is settled of it, when it is
     * not said and it is not all but some öre. */
    std::optional<int64_t> came_in;
    if (payment && !foreign && parts.size () == 1 && !amount.empty ())
    {
        auto got {sign_of (*parts[0].held) *
                  (way * from_money (amount) - earned - reminded + charged)};
        if (std::abs (got - parts[0].open.amount) >= largest_rounding)
            came_in = got;
    }
    for (size_t i {0}; i < parts.size (); ++i)
    {
        auto& part {parts[i]};
        auto at {"parts[" + std::to_string (i) + "].amount"};
        auto text {wanted.parts[i].amount};
        if (auto wrong {tidy_number (text, 2, 2, at)})
            return std::unexpected (*wrong);
        const auto& open {part.open};
        part.amount = !text.empty () ? from_money (text)
            : both                   ? (open.amount < 0 ? -*both : *both)
            : came_in                ? *came_in
                                     : open.amount;
        if (part.amount == 0)
            return refused ("payment.nothing-open",
                            "Nothing is open of " + part.held->row.number + ".", at);
        /* What was paid too much can be given back, and no more. */
        if (part.amount < 0 &&
            (part.held->row.credit || loss || part.amount < open.amount))
            return refused ("payment.part-invalid",
                            "No more can be given back than was paid too much.", at);
        bool more {part.amount > std::max<int64_t> (open.amount, 0)};
        if (more && (part.held->row.credit || offset || loss))
            return refused ("payment.part-too-large",
                            "More is settled than there is open of " +
                                part.held->row.number + ".", at);
        if (loss && part.held->row.credit)
            return refused ("invoice.is-credit", "A credit note is not lost.", at);
        /* What it is in the books: all that is left when all is paid. */
        if (!part.foreign)
            part.value = part.amount;
        else if (part.amount == open.amount)
            part.value = open.value;
        else if (open.amount != 0 && !more && !are_opposite (part.amount, open.amount))
            part.value = reckon::part_of (open.value, std::abs (part.amount),
                                          std::abs (open.amount));
        else
            part.value = reckon::part_of (part.held->value, part.amount,
                                          part.held->total);
    }

    /* With the cash method: first what has been entered at the end of a year,
     * then what is not in the books yet. Too much goes where it is owed. */
    auto not_there {[&] (Part& part)
    {
        if (!part.held->cash)
            return;
        const auto& id {part.held->row.id};
        auto there {in_books (id).value}, left {not_in_books (id).value};
        auto nearest {[] (int64_t value, int64_t most)
                      {
                          return are_opposite (value, most) ? 0
                              : value < 0 ? std::max (value, most)
                                          : std::min (value, most);
                      }};
        part.cash = part.amount == part.open.amount && part.value == part.open.value
            ? left : nearest (part.value - nearest (part.value, there), left);
        part.lines = lines_for (id, part.cash);
    }};
    for (auto& part : parts)
        not_there (part);
    /* A credit note takes the lines that it credits, and not a share of all;
     * the last of the invoice is what is left of it. */
    if (offset && parts.size () == 2)
        for (auto [invoice, note] : {std::pair {&parts[0], &parts[1]},
                                     std::pair {&parts[1], &parts[0]}})
            if (note->held->row.credits == invoice->held->row.id &&
                note->cash && note->cash == invoice->cash &&
                not_in_books (invoice->held->row.id).both () != invoice->cash)
                invoice->lines = the_other_way (note->lines);

    int64_t owed {0};        /* What the customer owes less, in the books. */
    int64_t owed_there {0};  /* And of that, what was there already. */
    std::map<std::string, int64_t> receivables;
    std::vector<std::pair<std::string, int64_t>> as_sold;
    auto add_up {[&]
                 {
                     owed = owed_there = 0;
                     receivables.clear ();
                     as_sold.clear ();
                     for (const auto& part : parts)
                     {
                         auto value {sign_of (*part.held) * part.value};
                         auto there {sign_of (*part.held) * (part.value - part.cash)};
                         owed += value;
                         owed_there += there;
                         if (there || !part.cash)
                             receivables[part.held->receivable] += there;
                         for (const auto& line : part.lines)
                         {
                             auto one {std::ranges::find (
                                 as_sold, line.account,
                                 &std::pair<std::string, int64_t>::first)};
                             if (one == as_sold.end ())
                                 one = as_sold.insert (as_sold.end (), {line.account, 0});
                             one->second += from_money (line.amount);
                         }
                     }
                 }};
    add_up ();
    std::vector<std::pair<std::string, int64_t>> posted;
    auto post {[&] (const std::string& account, int64_t value)
               {
                   if (value)
                       posted.emplace_back (account, value);
               }};
    auto account_or_not {[&] (const char* key) -> Result<std::string>
                         {
                             auto account {account_for (key, chosen)};
                             if (account.empty ())
                                 return refused (
                                     "invoice.account-missing",
                                     "There is no account for it in the chart of "
                                     "accounts; choose one in the settings.", key);
                             return account;
                         }};
    /* What is not what the books say it should be, by an account of its own. */
    auto differs {[&] (const char* key, int64_t value) -> std::optional<Error>
                  {
                      if (!value)
                          return std::nullopt;
                      auto account {account_or_not (key)};
                      if (!account)
                          return account.error ();
                      post (*account, value);
                      return std::nullopt;
                  }};

    if (payment)
    {
        kept.account = wanted.account;
        if (kept.account.empty ())
        {
            auto account {account_or_not ("bank")};
            if (!account)
                return std::unexpected (account.error ());
            kept.account = *account;
        }
        if (auto wrong {wrong_account (kept.account, "account")})
            return std::unexpected (*wrong);
        auto expected {owed + earned + reminded - charged};
        if (amount.empty () && foreign)
            return refused ("payment.amount-missing",
                            "How much was paid is needed, in the currency of the "
                            "company.", "amount");
        auto money_in {amount.empty () ? expected : way * from_money (amount)};
        if (money_in == 0)
            return refused ("payment.amount-zero", "Nothing is paid. A credit note "
                                                   "is offset against an invoice.",
                            "amount");
        auto over {money_in - expected};
        if (!foreign && std::abs (over) >= largest_rounding)
            return refused ("payment.difference",
                            "The invoices, the interest, the fee and the charge come to " +
                                money (way * expected) + " and not to " +
                                money (way * money_in) + ".", "amount");
        kept.amount = money (way * money_in);
        kept.charge = unless_nothing (charged);
        kept.interest = unless_nothing (way * earned);
        kept.fee = unless_nothing (way * reminded);
        if (foreign)
            kept.exchange = unless_nothing (over);
        else
            kept.rounding = unless_nothing (way * over);
        posted.emplace_back (kept.account, money_in);
        for (auto wrong : {differs ("bank-charge", charged),
                           differs (supplier ? "interest-expense"
                                             : "interest-income", -earned),
                           differs (supplier ? "reminder-expense"
                                             : "reminder-fee", -reminded),
                           differs (!foreign ? "rounding"
                                             : over > 0 ? "exchange-gain"
                                                        : "exchange-loss", -over)})
            if (wrong)
                return std::unexpected (*wrong);
    }
    else if (offset)
    {
        int64_t left {0};
        for (const auto& part : parts)
        {
            left += sign_of (*part.held) * part.amount;
            if (part.held->row.currency != parts.front ().held->row.currency)
                return refused ("payment.several-currencies",
                                "What is offset is in one currency.", "parts");
        }
        if (left)
            return refused ("payment.offset-unbalanced",
                            "As much has to be settled of the credit notes as of "
                            "the invoices.", "parts");
        /* They were not worth the same in the books. */
        kept.exchange = unless_nothing (-owed);
        if (auto wrong {differs (owed < 0 ? "exchange-gain" : "exchange-loss", owed)})
            return std::unexpected (*wrong);
    }
    else if (loss)
    {
        std::map<std::string, int64_t> vat;
        int64_t back {0};
        for (size_t i {0}; i < parts.size (); ++i)
        {
            const auto& part {parts[i]};
            auto of {kept_invoice (wanted.parts[i].invoice)};
            if (!of || of->existing)
            {
                worked.told.remarks.push_back ("payment.loss-without-vat");
                continue;
            }
            for (const auto& one : of->amounts.vat)
            {
                auto sale {rules ().sale (one.code)};
                if (!sale || sale->vat.empty ())
                    continue;
                auto share {reckon::part_of (
                    from_money (one.vat_value.empty () ? one.vat : one.vat_value),
                    part.value == part.cash
                        ? 0 : reckon::part_of (part.amount, part.value - part.cash,
                                               part.value),
                    part.held->total + part.held->deduction)};
                vat[sale->vat] += share;
                back += share;
            }
        }
        /* What was never entered as sold is not lost in the books. */
        as_sold.clear ();
        if (auto wrong {differs ("loss", owed_there - back)})
            return std::unexpected (*wrong);
        for (const auto& [key, value] : vat)
            if (auto wrong {differs (key.c_str (), value)})
                return std::unexpected (*wrong);
    }
    else
    {
        auto trans {books.transaction_with_id (wanted.voucher)};
        if (!trans)
            return refused ("voucher.not-found", "There is no such voucher.",
                            "voucher");
        if (!gnc_se_trans_get_record (trans).empty ())
            return refused ("payment.voucher-of-invoice",
                            "The voucher goes with an invoice already.", "voucher");
        kept.date = date_of (trans);
        std::set<std::string> theirs;
        for (const auto& [account, value] : receivables)
            theirs.insert (account);
        for (const auto& [account, value] : as_sold)
            theirs.insert (account);
        as_sold.clear ();
        int64_t credited {0};
        for (auto node {xaccTransGetSplitList (trans)}; node; node = node->next)
        {
            auto split {static_cast<Split*> (node->data)};
            if (theirs.contains (
                    id_text (xaccAccountGetGUID (xaccSplitGetAccount (split)))))
                credited -= minor_value (split);
        }
        /* The same voucher may have been linked to other invoices. */
        for (const auto& [id, held] : invoices.payments)
            if (held.linked == wanted.voucher)
                for (const auto& invoice : held.invoices)
                    for (const auto& one : invoices.settled.at (invoice))
                        if (one.payment == id)
                            credited -= sign_of (invoices.all.at (invoice)) *
                                one.value;
        if (foreign && parts.size () == 1 && credited &&
            !are_opposite (owed, credited))
        {
            /* How the rate had changed is in the voucher. */
            parts[0].value = sign_of (*parts[0].held) * credited;
            not_there (parts[0]);
            add_up ();
            as_sold.clear ();
        }
        if (owed == 0 || are_opposite (owed, credited) ||
            std::abs (owed) > std::abs (credited))
            return refused ("payment.voucher-differs",
                            "The voucher has " + money (credited) +
                                " on the account of the invoices that is not of "
                                "others, and not " + money (owed) + ".", "voucher");
        worked.linked = trans;
    }

    for (const auto& part : parts)
        if (auto end {year_to_close (part.held->row.id, kept.date)}; !end.empty ())
            return refused ("payment.year-not-closed",
                            "What was not paid of " + part.held->row.number + " on " +
                                end + " has to be entered in the books first.", "date");

    /* Posted: nothing when nothing changes in the books. */
    std::erase_if (as_sold, [] (const auto& one) { return one.second == 0; });
    posted.insert (posted.end (), as_sold.begin (), as_sold.end ());
    if (!posted.empty ())
        for (const auto& [account, value] : receivables)
            if (value)
                posted.emplace_back (account, -value);
    for (const auto& [account, value] : posted)
    {
        VoucherLine line {account, money (value), "", "", "", ""};
        if (payment && account == kept.account &&
            value == way * from_money (kept.amount) && !account_amount.empty ())
            line.foreign_amount = money (way * from_money (account_amount));
        worked.lines.push_back (std::move (line));
        auto of {books.account_with_id (account)};
        if (!of)
            return refused ("account.not-found", "The account of the invoice is not "
                                                 "there any more.", "parts");
        worked.told.lines.push_back ({account, xaccAccountGetCode (of),
                                      xaccAccountGetName (of), money (value)});
    }

    for (size_t i {0}; i < parts.size (); ++i)
    {
        const auto& part {parts[i]};
        const auto& row {part.held->row};
        kept.parts.push_back ({row.id, money (part.amount), money (part.value)});
        if (part.cash)
        {
            kept.parts.back ().cash = money (part.cash);
            kept.parts.back ().lines = part.lines;
        }
        worked.told.parts.push_back ({row.id, row.number, row.credit, row.currency,
                                      money (part.amount), money (part.value),
                                      money (part.open.amount - part.amount)});
        if (part.amount > part.open.amount && !row.credit)
            worked.told.remarks.push_back (supplier ? "payment.overpaid-supplier"
                                                    : "payment.overpaid");
    }
    std::sort (worked.told.remarks.begin (), worked.told.remarks.end ());
    worked.told.remarks.erase (std::unique (worked.told.remarks.begin (),
                                            worked.told.remarks.end ()),
                               worked.told.remarks.end ());
    worked.told.date = kept.date;
    worked.told.amount = kept.amount;
    worked.told.rounding = kept.rounding;
    worked.told.exchange = kept.exchange;
    return worked;
}

std::optional<Invoicing::Impl::WorkedPayment>
Invoicing::Impl::settled_by_credit (const CreditNote& note) const
{
    const auto& [credits, date, total, total_value, id, number, cash, lines] {note};
    if (credits.empty ())
        return std::nullopt;
    auto open {open_of (credits)};
    auto amount {std::min (open.amount, total)};
    if (amount <= 0 || (!cash && not_in_books (credits).value))
        return std::nullopt;
    auto value {reckon::part_of (total_value, amount, total)};
    /* What is left in the books when all is settled takes a voucher. */
    if (amount == open.amount && value != open.value)
        return std::nullopt;
    WorkedPayment worked;
    const auto& of {invoices.all.at (credits).row};
    worked.party = of.customer;
    worked.kept.type = "offset";
    worked.kept.date = date;
    worked.kept.parts = {{credits, money (amount), money (value)},
                         {id, money (amount), money (value)}};
    if (cash)
    {
        auto& of_invoice {worked.kept.parts[0]};
        auto& of_note {worked.kept.parts[1]};
        of_invoice.cash = of_note.cash = money (value);
        of_note.lines = part_of_lines (lines, value, total_value);
        of_invoice.lines = not_in_books (credits).both () == value
            ? lines_left (credits) : the_other_way (of_note.lines);
        /* What had been paid was a share of all the lines: when the credit note
         * settles the rest, they may not take each other out. */
        std::map<std::string, int64_t> together;
        for (const auto& part : worked.kept.parts)
            for (const auto& line : part.lines)
                together[line.account] += from_money (line.amount);
        for (const auto& [account, left] : together)
            if (left)
                worked.lines.push_back ({account, money (left), "", "", "", ""});
    }
    worked.told.parts = {{credits, of.number, false, of.currency, money (amount),
                          money (value), ""},
                         {id, number, true, of.currency, money (amount),
                          money (value), ""}};
    return worked;
}

/* --- Asked for ---------------------------------------------------------- */

Payment
Invoicing::Impl::told_payment (const GncSeRecord& record) const
{
    auto kept {from_kept<KeptPayment> (record.body).value_or (KeptPayment {})};
    Payment told;
    told.id = record.id;
    told.type = kept.type;
    told.date = kept.date;
    told.party = record.owner;
    if (auto found {customers.find (record.owner)}; found != customers.end ())
        told.name = found->second.name;
    else if (auto one {suppliers.find (record.owner)}; one != suppliers.end ())
    {
        told.supplier = true;
        told.name = one->second.name;
    }
    else if (record.owner.empty ())
        told.name = tax_agency;
    told.account = kept.account;
    told.amount = kept.amount;
    told.charge = kept.charge;
    told.interest = kept.interest;
    told.fee = kept.fee;
    told.rounding = kept.rounding;
    told.exchange = kept.exchange;
    told.note = kept.note;
    told.claim = kept.claim;
    for (const auto& part : kept.parts)
    {
        SettledPart one;
        one.invoice = part.invoice;
        one.amount = part.amount;
        one.value = part.value;
        one.state = part.state;
        if (auto held {invoices.all.find (part.invoice)}; held != invoices.all.end ())
        {
            one.number = held->second.row.number;
            one.credit = held->second.row.credit;
            one.currency = held->second.row.currency;
        }
        told.parts.push_back (std::move (one));
    }
    told.voucher = record.trans;
    told.voucher_label = books.voucher_label (record.trans);
    told.undoes = kept.undoes;
    if (auto by {invoices.undone_by.find (record.id)}; by != invoices.undone_by.end ())
        told.undone_by = by->second;
    told.made_at.seconds = record.made;
    told.made_by = record.made_by;
    told.etag = checksum_of (boost::json::serialize (to_told (told)), 20);
    return told;
}

Result<Page<Payment>>
Invoicing::payments (const PaymentQuery& query) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto from {query.from}, to {query.to};
    for (auto wrong : {tidy_date (from, "from"), tidy_date (to, "to")})
        if (wrong)
            return std::unexpected (*wrong);
    const auto& held {m->invoices};
    auto at {held.payment_order.rbegin ()};
    if (!query.after.empty ())
    {
        auto last {held.payments.find (query.after)};
        if (last == held.payments.end ())
            return refused ("cursor.invalid",
                            "The list has changed; begin from the start.", "after");
        at = std::make_reverse_iterator (held.payment_order.find (
            {last->second.date, last->second.made, query.after}));
    }
    if (!query.of.empty () && query.of != "customers" && query.of != "suppliers")
        return refused ("request.invalid", "customers or suppliers is expected.",
                        "of");
    Page<Payment> page;
    for (; at != held.payment_order.rend (); ++at)
    {
        const auto& [date, made, id] {*at};
        const auto& one {held.payments.at (id)};
        if ((!query.of.empty () &&
             (query.of == "suppliers") != m->suppliers.contains (one.party)) ||
            (!query.party.empty () && one.party != query.party &&
             !(one.party.empty () &&
               std::any_of (one.invoices.begin (), one.invoices.end (),
                            [&] (const std::string& of)
                            {
                                return held.all.at (of).row.customer == query.party;
                            }))) ||
            (!from.empty () && date < from) || (!to.empty () && date > to) ||
            (!query.invoice.empty () &&
             std::find (one.invoices.begin (), one.invoices.end (), query.invoice) ==
                 one.invoices.end ()))
            continue;
        if (page.items.size () == static_cast<size_t> (query.limit))
        {
            page.next = page.items.back ().id;
            break;
        }
        page.items.push_back (m->told_payment (*m->records ().record (id)));
    }
    return page;
}

Result<Payment>
Invoicing::payment (const std::string& id) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto record {m->records ().record (id)};
    if (auto held {m->invoices.payments.find (id)};
        !record || held == m->invoices.payments.end () ||
        held->second.type == voided)
        return refused ("payment.not-found", no_such_payment);
    return m->told_payment (*record);
}

Result<PaymentWorkedOut>
Invoicing::work_out (const NewPayment& payment) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto worked {m->work_out (payment)};
    if (!worked)
        return std::unexpected (worked.error ());
    return worked->told;
}

std::string
Invoicing::payment_of_voucher (const std::string& voucher) const
{
    m->refresh ();
    auto found {m->invoices.linked.find (voucher)};
    return found == m->invoices.linked.end () ? std::string {}
                                              : *found->second.begin ();
}

/* --- Done ---------------------------------------------------------------- */

std::string
Invoicing::Impl::enter_payment (const WorkedPayment& payment,
                                const Books::Ready* voucher)
{
    auto book {books.engine_book ()};
    const auto& type {payment.kept.type};
    std::string numbers;
    int64_t sum {0};
    for (const auto& part : payment.told.parts)
    {
        numbers += (numbers.empty () ? "" : ", ") + part.number;
        auto amount {from_money (part.amount) * (part.credit ? -1 : 1)};
        /* What is offset is as much on the one side as on the other. */
        if (type != "offset" || amount > 0)
            sum += amount;
    }
    if (is_of_state (type))
        sum = from_money (payment.kept.amount);
    auto total {money (sum) + " " + payment.told.parts.front ().currency};
    /* Translators: the numbers of the invoices, and the amount with its
     * currency. */
    auto event {said (type == "offset" ? _("Invoices were offset: %s, %s.")
                      : type == "loss" ? _("Invoices were written off: %s, %s.")
                      : type == "linked"
                          ? _("A voucher was linked to invoices: %s, %s.")
                      : type == "undone"
                          ? _("A payment was taken back: %s, %s.")
                      : type == "claim"
                          ? _("The tax agency paid for house work: %s, %s.")
                      : type == "repaid"
                          ? _("The tax agency was paid back for house work: %s, %s.")
                          : _("A payment was entered: %s, %s."),
                      numbers, total)};
    GncSeRecord record;
    record.kind = kinds::settlement;
    record.owner = payment.party;
    record.body = to_kept (payment.kept);
    Transaction* trans {nullptr};
    if (voucher)
    {
        trans = books.enter (*voucher);
        if (!trans)
            return {};
        /* What an invoice is posted with has its papers. */
        for (const auto& part : payment.kept.parts)
            if (!part.lines.empty () && invoices.all.contains (part.invoice) &&
                !link_papers (part.invoice, trans))
                return {};
    }
    return gnc_se_record_seal (book, record, trans, event, payment.linked);
}

Result<std::unique_ptr<Invoicing::Impl::Prepared>>
Invoicing::Impl::prepare (const NewPayment& payment) const
{
    auto worked {work_out (payment)};
    if (!worked)
        return std::unexpected (worked.error ());
    auto prepared {std::make_unique<Prepared> ()};
    prepared->told = worked->told;
    if (!worked->lines.empty ())
    {
        std::string numbers;
        for (const auto& part : worked->told.parts)
            if (numbers.size () < 60)
                numbers += (numbers.empty () ? "" : ", ") + part.number;
            else if (!numbers.ends_with ("…"))
                numbers += ", …";
        std::string name;
        if (auto one {customers.find (worked->party)}; one != customers.end ())
            name = one->second.name;
        else if (auto other {suppliers.find (worked->party)};
                 other != suppliers.end ())
            name = other->second.name;
        else
            name = tax_agency;
        /* Translators: the text of a voucher: the numbers of the invoices, and
         * the name of the customer or the supplier. */
        auto text {said (payment.type == "loss" ? _("Written off %s, %s")
                         : payment.type == "offset" ? _("Offset %s, %s")
                                                    : _("Payment %s, %s"),
                         numbers, name)};
        auto ready {books.ready ({worked->kept.date, text,
                                  settings ().payment_series, worked->lines})};
        if (!ready)
            return std::unexpected (ready.error ());
        prepared->voucher = std::move (*ready);
    }
    prepared->worked = std::move (*worked);
    return prepared;
}

Result<std::unique_ptr<Invoicing::ReadyPayment>>
Invoicing::ready (const NewPayment& payment) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto prepared {m->prepare (payment)};
    if (!prepared)
        return std::unexpected (prepared.error ());
    return std::unique_ptr<ReadyPayment> {std::move (*prepared)};
}

std::string
Invoicing::enter (const ReadyPayment& payment)
{
    auto prepared {dynamic_cast<const Impl::Prepared*> (&payment)};
    return prepared
        ? m->enter_payment (prepared->worked, prepared->voucher.get ())
        : std::string {};
}

Result<Payment>
Invoicing::create_payment (const NewPayment& payment)
{
    auto prepared {ready (payment)};
    if (!prepared)
        return std::unexpected (prepared.error ());
    std::string made;
    auto done {m->books.command ([&] () -> Result<void> {
        made = enter (**prepared);
        if (made.empty ())
            return refused ("invoicing.failed", "The payment was not entered.");
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return this->payment (made);
}

std::vector<UnpaidInvoice>
Invoicing::unpaid () const
{
    m->refresh ();
    auto company_currency {
        gnc_se_book_get_setting (m->books.engine_book (), "currency")};
    std::vector<UnpaidInvoice> found;
    for (const auto& [id, held] : m->invoices.all)
    {
        if (held.row.state != "issued" || held.row.credit ||
            m->invoices.voids.contains (id))
            continue;
        auto open {m->open_of (id).amount};
        if (open <= 0)
            continue;
        UnpaidInvoice one;
        one.id = id;
        one.supplier = held.supplier;
        one.number = held.row.number;
        one.reference = held.reference;
        one.party = held.row.customer;
        one.name = held.row.name;
        one.currency = held.row.currency;
        one.open = open;
        one.foreign = held.row.currency != company_currency;
        one.date = held.row.date;
        one.due = held.row.due;
        if (held.supplier)
        {
            /* Where the supplier is paid now, and where it was to be paid
             * when the invoice came. */
            std::vector<const PaymentMeans*> means;
            if (auto supplier {m->suppliers.find (held.row.customer)};
                supplier != m->suppliers.end ())
            {
                means.push_back (&supplier->second.pay_to);
                if (one.name.empty ())
                    one.name = supplier->second.name;
            }
            if (held.pay_to)
                means.push_back (&*held.pay_to);
            for (auto to : means)
                for (auto account : {&to->bankgiro, &to->plusgiro, &to->iban})
                    if (!account->empty () &&
                        std::ranges::find (one.accounts, *account) ==
                            one.accounts.end ())
                        one.accounts.push_back (*account);
        }
        found.push_back (std::move (one));
    }
    std::stable_sort (found.begin (), found.end (),
                      [] (const UnpaidInvoice& a, const UnpaidInvoice& b)
                      { return a.date < b.date; });
    return found;
}

Result<std::optional<Payment>>
Invoicing::undo_payment (const std::string& id, const UndoPayment& how,
                         const std::string& etag)
{
    auto before {payment (id)};
    if (!before)
        return std::unexpected (before.error ());
    if (before->etag != etag)
        return refused ("conflict", "Something has been done with the payment since "
                                    "it was looked at.");
    if (!before->undone_by.empty ())
        return refused ("payment.undone", "The payment has been taken back "
                                          "already.");
    auto book {m->books.engine_book ()};
    std::string numbers;
    for (const auto& part : before->parts)
        numbers += (numbers.empty () ? "" : ", ") + part.number;
    /* A linked voucher is there on its own account. */
    auto trans {before->type == "linked"
                    ? nullptr : m->books.transaction_with_id (before->voucher)};
    if (!trans || !gnc_se_trans_is_locked (trans))
    {
        /* Its voucher goes with it. */
        if (trans && m->guard)
            if (auto kept {m->guard (before->voucher)})
                return std::unexpected (*kept);
        auto papers {m->papers_of (trans)};
        auto done {m->books.command ([&] () -> Result<void> {
            /* Translators: the numbers of the invoices. */
            if (!gnc_se_record_withdraw (
                    book, id, said (_("A payment was taken away: %s."), numbers)))
                return refused ("invoicing.failed", "It was not taken away.");
            m->forget_papers (papers);
            return {};
        })};
        if (!done)
            return std::unexpected (done.error ());
        return std::nullopt;
    }

    if (before->type == "undone")
        return refused ("payment.is-undone", "What takes a payment back is posted. "
                                             "Enter the payment again.");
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
    auto kept {from_kept<KeptPayment> (m->records ().record (id)->body)};
    if (!kept)
        return refused ("invoicing.failed", "The payment cannot be read.");
    KeptPayment back;
    back.type = "undone";
    back.date = date;
    back.undoes = id;
    back.account = kept->account;
    back.note = trimmed (how.reason);
    auto other_way {[] (const std::string& amount)
                    { return amount.empty () ? amount : money (-from_money (amount)); }};
    back.amount = other_way (kept->amount);
    back.charge = other_way (kept->charge);
    back.interest = other_way (kept->interest);
    back.fee = other_way (kept->fee);
    back.rounding = other_way (kept->rounding);
    back.exchange = other_way (kept->exchange);
    for (const auto& part : kept->parts)
        back.parts.push_back ({part.invoice, other_way (part.amount),
                               other_way (part.value), other_way (part.received),
                               other_way (part.state), other_way (part.cash),
                               other_way (part.state_cash),
                               the_other_way (part.lines)});
    GncSeRecord record;
    record.kind = kinds::settlement;
    record.owner = before->party;
    record.body = to_kept (back);
    std::string made;
    auto done {m->books.command ([&] () -> Result<void> {
        auto corrected {gnc_se_correct (trans, day, gnc_se_get_actor (), back.note,
                                        false)};
        if (corrected.ok)
            made = gnc_se_record_seal (
                book, record, corrected.correction,
                said (_("A payment was taken back: %s, %s."), numbers,
                      other_way (kept->amount)));
        if (made.empty ())
            return refused ("invoicing.failed", "The payment was not taken back.");
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return payment (made).transform ([] (Payment one)
                                     { return std::optional {std::move (one)}; });
}

/* --- What is open --------------------------------------------------------- */

Result<OpenItemsReport>
Invoicing::receivables (const std::string& date, const std::string& customer) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    return m->open_items (PartyKind::Customer, date, customer);
}

Result<OpenItemsReport>
Invoicing::payables (const std::string& date, const std::string& supplier) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    return m->open_items (PartyKind::Supplier, date, supplier);
}

Result<OpenItemsReport>
Invoicing::Impl::open_items (PartyKind kind, const std::string& date,
                             const std::string& party_id) const
{
    bool of_customers {kind == PartyKind::Customer};
    const auto& register_of_them {register_of (kind)};
    OpenItemsReport report;
    report.date = date;
    if (auto wrong {tidy_date (report.date, "date")})
        return std::unexpected (*wrong);
    if (report.date.empty ())
        report.date = vat::format_date (today ());
    if (!party_id.empty () && !register_of_them.contains (party_id))
        return of_customers
            ? refused ("customer.not-found", "There is no such customer.", "customer")
            : refused ("supplier.not-found", "There is no such supplier.", "supplier");
    report.currency = gnc_se_book_get_setting (books.engine_book (), "currency");
    std::chrono::sys_days day {*vat::parse_date (report.date)};

    constexpr size_t all_ages {5};
    struct Sums
    {
        int64_t value {0};
        std::array<int64_t, all_ages> ages {};
        void add (int64_t more, size_t age)
        {
            value += more;
            ages[age] += more;
        }
        Ages told () const
        {
            Ages texts;
            for (auto one : ages)
                texts.push_back (money (one));
            return texts;
        }
    };
    std::map<std::string, std::pair<OpenParty, Sums>> parties;
    std::set<std::string> accounts;
    if (auto now {account_for (of_customers ? "receivable" : "payable", settings ())}; !now.empty ())
        accounts.insert (now);
    Sums sums;
    int64_t outside {0}; /* What is not in the books. */
    for (const auto& place : of_customers ? invoices.order : invoices.bills)
    {
        const auto& held {invoices.all.at (std::get<3> (place))};
        const auto& row {held.row};
        if (row.state != "issued")
            continue;
        auto open {open_of (row.id, report.date)};
        if (held.cash)
        {
            auto there {in_books (row.id, report.date).value};
            if (row.date > report.date)
                open = {0, there};
            else if (!open.amount)
                open.value = there;
            if (party_id.empty () || row.customer == party_id)
                outside += (row.credit ? -1 : 1) * (open.value - there);
        }
        else if (held.booked > report.date)
        {
            /* Of one that comes later there is what was paid in advance. */
            open.amount -= held.total;
            open.value -= held.value;
            if (!open.amount && !open.value)
                continue;
        }
        accounts.insert (held.receivable);
        if (!party_id.empty () && row.customer != party_id)
            continue;
        if (!open.amount && !open.value)
            continue;
        int64_t sign {row.credit ? -1 : 1};
        OpenItem item {row.id, row.number, row.credit, row.date, row.due, 0,
                       row.currency, money (held.total), money (open.amount),
                       money (sign * open.value)};
        if (auto due {vat::parse_date (row.due)}; due && std::chrono::sys_days {*due} < day)
            item.overdue = static_cast<int> (
                (day - std::chrono::sys_days {*due}).count ());
        auto age {item.overdue == 0 ? size_t {0}
                                    : std::min<size_t> (
                                          (static_cast<size_t> (item.overdue) - 1) / 30 + 1,
                                          all_ages - 1)};
        auto& [party, own] {parties[row.customer]};
        party.items.push_back (std::move (item));
        own.add (sign * open.value, age);
        sums.add (sign * open.value, age);
    }
    /* What the tax agency owes of the same invoices. */
    if (of_customers && party_id.empty ())
    {
        OpenParty agency;
        agency.name = tax_agency;
        Sums own;
        for (const auto& id : invoices.house_work)
        {
            const auto& held {invoices.all.at (id)};
            if (held.row.credit || held.row.date > report.date)
                continue;
            accounts.insert (held.state_account);
            auto open {of_state (id, report.date).open ()};
            if (held.cash)
                outside += open - in_books (id, report.date).state;
            if (!open)
                continue;
            agency.items.push_back ({id, held.row.number, false, held.row.date, "", 0,
                                     held.row.currency, money (held.deduction),
                                     money (open), money (open)});
            own.add (open, 0);
            sums.add (open, 0);
        }
        std::sort (agency.items.begin (), agency.items.end (),
                   [] (const OpenItem& a, const OpenItem& b)
                   { return std::tie (a.date, a.number) < std::tie (b.date, b.number); });
        if (!agency.items.empty ())
        {
            agency.value = money (own.value);
            agency.ages = own.told ();
            report.parties.push_back (std::move (agency));
        }
    }
    for (auto& [id, one] : parties)
    {
        auto& [party, own] {one};
        party.id = id;
        if (auto found {register_of_them.find (id)}; found != register_of_them.end ())
        {
            party.number = found->second.number;
            party.name = found->second.name;
        }
        party.value = money (own.value);
        party.ages = own.told ();
        report.parties.push_back (std::move (party));
    }
    std::sort (report.parties.begin (), report.parties.end (),
               [] (const OpenParty& a, const OpenParty& b)
               {
                   auto fa {folded_text (a.name)}, fb {folded_text (b.name)};
                   return std::tie (fa, a.id) < std::tie (fb, b.id);
               });
    report.ages = sums.told ();
    report.total = money (sums.value);
    report.not_in_books = unless_nothing (outside);
    /* Of one of them there is nothing in the books to hold it against. */
    if (!party_id.empty ())
        return report;
    int64_t ledger {0};
    for (const auto& id : accounts)
        if (auto account {books.account_with_id (id)})
        {
            auto balance {books.balance_on (id, report.date) *
                          (of_customers ? 1 : -1)};
            ledger += balance;
            /* Under the name it had that day (design 19). */
            report.accounts.push_back (
                {id, xaccAccountGetCode (account),
                 gnc_se_account_name_at (account, report.date), money (balance)});
        }
    std::sort (report.accounts.begin (), report.accounts.end (),
               [] (const LedgerAccount& a, const LedgerAccount& b)
               { return a.number < b.number; });
    report.ledger = money (ledger);
    report.difference = money (ledger - (sums.value - outside));
    return report;
}

Result<EuSalesReport>
Invoicing::eu_sales (const std::string& from, const std::string& to) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    EuSalesReport report;
    report.from = from;
    report.to = to;
    for (auto wrong : {tidy_date (report.from, "from"), tidy_date (report.to, "to")})
        if (wrong)
            return std::unexpected (*wrong);
    if (report.from.empty () || report.to.empty () || report.to < report.from)
        return refused ("date.invalid", "A first and a last day are needed.",
                        report.from.empty () ? "from" : "to");
    report.currency = gnc_se_book_get_setting (m->books.engine_book (), "currency");
    struct Sold
    {
        std::string name;
        int64_t goods {0};
        int64_t services {0};
    };
    std::map<std::string, Sold> buyers;
    Sold all;
    for (const auto& place : m->invoices.order)
    {
        const auto& row {m->invoices.all.at (std::get<3> (place)).row};
        if (row.state != "issued" || row.existing || row.date < report.from ||
            row.date > report.to)
            continue;
        auto kept {m->kept_invoice (row.id)};
        if (!kept)
            continue;
        for (const auto& one : kept->amounts.vat)
        {
            auto sale {m->rules ().sale (one.code)};
            if (!sale || sale->taxed != "eu")
                continue;
            auto net {(row.credit ? -1 : 1) *
                      from_money (one.net_value.empty () ? one.net : one.net_value)};
            auto& sold {buyers[kept->buyer.vat_number]};
            sold.name = kept->buyer.name; /* The latest. */
            bool goods {sale->kind == "goods"};
            (goods ? sold.goods : sold.services) += net;
            (goods ? all.goods : all.services) += net;
        }
    }
    for (const auto& [number, sold] : buyers)
        report.buyers.push_back ({number, sold.name, money (sold.goods),
                                  money (sold.services)});
    report.goods = money (all.goods);
    report.services = money (all.services);
    return report;
}

} // namespace gcse
