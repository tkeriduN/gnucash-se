// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file claims.cpp
 *  @brief ROT and RUT: what the customer does not pay of an invoice, and how
 *  the tax agency is asked for it. See invoicing.hpp.
 *
 *  What the agency owes of an invoice is the deduction on it, less what has
 *  been credited, paid and refused. Design: docs/design/16-invoices.md,
 *  section 15.
 */

#include "invoicing-impl.hpp"
#include "payment-reference.hpp"

#include <gnc-se.hpp>

#include <algorithm>
#include <cctype>

namespace gcse
{

namespace
{
constexpr int64_t krona {100};
constexpr size_t most_cases {100};  /* In one file. */
constexpr size_t longest_name {16}; /* Of a request. */

/* The same person, with or without the century: the last ten digits. */
std::string
person_of (const std::string& number)
{
    std::string digits;
    for (unsigned char c : number)
        if (std::isdigit (c))
            digits += static_cast<char> (c);
    return digits.size () > 10 ? digits.substr (digits.size () - 10) : digits;
}

size_t
characters (const std::string& text)
{
    return static_cast<size_t> (std::count_if (
        text.begin (), text.end (), [] (unsigned char c) { return (c & 0xc0) != 0x80; }));
}

int64_t
in_kronor (int64_t amount)
{
    return amount / krona * krona;
}

/* So much of @a value as @a part is of @a whole, rounded down. */
int64_t
share_of (int64_t value, int64_t part, int64_t whole)
{
    return whole <= 0 ? 0 : static_cast<int64_t> (
        static_cast<__int128> (value) * part / whole);
}

bool
is_hours (const std::string& unit)
{
    auto text {folded_text (unit)};
    if (text.ends_with ('.'))
        text.pop_back ();
    for (auto one : {"h", "tim", "timme", "timmar", "hour", "hours", "hrs"})
        if (text == one)
            return true;
    return false;
}

int
year_of (const std::string& date)
{
    auto day {vat::parse_date (date)};
    return day ? static_cast<int> (day->year ()) : 0;
}

constexpr const char* no_such_claim {"There is no such request."};
} // namespace

/* --- Kept up to date ---------------------------------------------------- */

void
Invoicing::Impl::Held_invoices::take_claim (const GncSeRecord& record)
{
    auto kept {from_kept<KeptClaim> (record.body)};
    if (!kept)
    {
        g_warning ("The request %s cannot be read.", record.id.c_str ());
        kept.emplace ();
    }
    HeldClaim held {kept->kind, kept->year, record.made, 0, {}};
    for (const auto& one : kept->cases)
    {
        auto amount {from_money (one.amount)};
        held.amount += amount;
        held.cases[one.invoice][person_of (one.personal_number)] += amount;
        claimed_by[one.invoice].insert (record.id);
    }
    claims[record.id] = std::move (held);
}

void
Invoicing::Impl::Held_invoices::forget_claim (const std::string& id)
{
    auto found {claims.find (id)};
    if (found == claims.end ())
        return;
    for (const auto& [invoice, buyers] : found->second.cases)
        if (auto by {claimed_by.find (invoice)};
            by != claimed_by.end () && by->second.erase (id) && by->second.empty ())
            claimed_by.erase (by);
    claims.erase (found);
}

/* --- On the invoice ----------------------------------------------------- */

std::optional<Error>
Invoicing::Impl::check_house_work (InvoiceContent& content) const
{
    if (!content.house_work)
    {
        for (auto& line : content.lines)
        {
            line.cost.clear ();
            line.work.clear ();
            line.hours.clear ();
        }
        return std::nullopt;
    }
    auto& work {*content.house_work};
    if (work.kind != "rot" && work.kind != "rut")
        return Error {"request.invalid", "rot or rut is expected.",
                      "house_work.kind"};
    work.property = one_line (work.property);
    work.apartment = one_line (work.apartment);
    work.association = one_line (work.association);
    if (work.kind == "rut")
    {
        work.property.clear ();
        work.apartment.clear ();
        work.association.clear ();
    }
    if (!work.association.empty ())
    {
        auto number {reference::swedish_number (work.association)};
        if (!number || reference::is_personal (*number))
            return Error {"house-work.association-invalid",
                          "It is not the number of a housing association.",
                          "house_work.association"};
        work.association = *number;
    }
    for (size_t i {0}; i < work.buyers.size (); ++i)
    {
        auto& buyer {work.buyers[i]};
        auto at {"house_work.buyers[" + std::to_string (i) + "]."};
        buyer.name = one_line (buyer.name);
        buyer.personal_number = one_line (buyer.personal_number);
        if (!buyer.personal_number.empty ())
        {
            auto number {reference::swedish_number (buyer.personal_number)};
            if (!number || !reference::is_personal (*number))
                return Error {"house-work.personal-number-invalid",
                              "It is not a personal identity number.",
                              at + "personal_number"};
            buyer.personal_number = *number;
        }
        if (auto wrong {tidy_number (buyer.amount, 2, 2, at + "amount")})
            return wrong;
        if (auto amount {from_money (buyer.amount)}; amount < 0 || amount % krona)
            return Error {"house-work.amount-invalid",
                          "What is taken off is in whole kronor.", at + "amount"};
    }
    for (size_t i {0}; i < content.lines.size (); ++i)
    {
        auto& line {content.lines[i]};
        if (line.cost == "other")
            line.cost.clear ();
        if (!line.cost.empty () && line.cost != "labour" && line.cost != "material")
            return Error {"request.invalid", "labour, material or other is expected.",
                          at_line (i, "cost")};
        if (line.cost.empty ())
            line.work.clear ();
        if (!line.work.empty () && !rules ().house_work.work (line.work))
            return Error {"house-work.work-unknown", "There is no such kind of work.",
                          at_line (i, "work")};
        if (line.cost != "labour")
            line.hours.clear ();
        if (auto wrong {tidy_number (line.hours, 2, 0, at_line (i, "hours"))})
            return wrong;
        if (from_money (line.hours) < 0)
            return Error {"amount.invalid", "It is less than nothing.",
                          at_line (i, "hours")};
    }
    return std::nullopt;
}

void
Invoicing::Impl::work_out_house_work (Worked& worked, const KeptInvoice* original,
                                      const std::vector<Credited>& before,
                                      const std::vector<Credited>& after) const
{
    auto& filled {worked.filled};
    auto& told {worked.told};
    if (original && !original->amounts.house_work)
        filled.house_work.reset ();
    if (!filled.house_work)
        return;
    auto stops {[&] (const char* code, const char* detail, std::string field)
                { told.hindrances.push_back ({code, detail, std::move (field)}); }};
    auto& work {*filled.house_work};
    HouseWorkAmounts amounts;
    auto line_of {[&] (const InvoiceLine& line, int64_t amount, int64_t hours)
                  {
                      auto sale {rules ().sale (line.vat)};
                      return house_work::Line {line.cost, line.work, hours,
                                               sale ? sale->rate : 0, amount};
                  }};
    house_work::Sums sums;
    std::vector<int64_t> shares;

    if (original)
    {
        const auto& of {*original->amounts.house_work};
        amounts.percent = of.percent;
        auto credited_sums {[&] (const std::vector<Credited>& credits, bool left)
                            {
                                std::vector<house_work::Line> lines;
                                for (size_t n {0}; n < credits.size (); ++n)
                                {
                                    auto amount {credits[n].amount};
                                    if (left)
                                        amount = from_money (
                                                     original->amounts.lines[n]) -
                                            amount;
                                    lines.push_back (line_of (
                                        original->content.lines[n], amount, 0));
                                }
                                return house_work::add_up (
                                    lines, original->content.prices_with_vat);
                            }};
        sums = credited_sums (after, false);
        auto had {credited_sums (before, false)};
        sums.labour -= had.labour;
        sums.material -= had.material;
        sums.other -= had.other;
        for (auto& [code, one] : sums.works)
        {
            one.labour -= had.works[code].labour;
            one.material -= had.works[code].material;
        }
        /* No more is taken off than what is left of the labour allows. */
        auto whole {from_money (of.deduction)};
        auto left {std::min (whole, house_work::deduction (
                                        credited_sums (after, true).labour,
                                        of.percent))};
        worked.deduction = std::max<int64_t> (
            whole - left - of_state (filled.credits).credited, 0);
        std::vector<int64_t> weights;
        for (const auto& [person, share] : shares_left (filled.credits))
            weights.push_back (share);
        shares = house_work::share_out (worked.deduction, weights);
        for (auto& buyer : work.buyers)
            buyer.amount.clear ();
        if (invoices.claimed_by.contains (filled.credits))
            told.remarks.push_back ("house-work.credited-after-claim");
    }
    else
    {
        auto rate {rules ().house_work.rate (filled.date)};
        if (!rate)
            stops ("house-work.no-rate", "It is not known what is taken off for work "
                                         "on that day.", "date");
        else
            amounts.percent = work.kind == "rot" ? rate->rot : rate->rut;
        if (filled.currency != gnc_se_book_get_setting (books.engine_book (),
                                                        "currency"))
            stops ("house-work.currency", "The invoice is in the currency of the "
                                          "company.", "currency");
        if (worked.customer && !worked.customer->person)
            stops ("house-work.not-person", "Only a private person gets it.",
                   "customer");

        /* The lines. */
        std::vector<house_work::Line> lines;
        for (size_t i {0}; i < filled.lines.size (); ++i)
        {
            auto& line {filled.lines[i]};
            if (line.quantity.empty ())
                continue;
            auto kind {rules ().house_work.work (line.work)};
            if (!line.cost.empty () && !kind)
                stops ("house-work.work-missing", "It is not said what kind of work it "
                                                  "is.", at_line (i, "work"));
            else if (kind && kind->kind != work.kind)
                stops ("house-work.work-other-kind",
                       "ROT and RUT are not on the same invoice.", at_line (i, "work"));
            if (line.cost == "labour" && line.hours.empty () && is_hours (line.unit) &&
                !line.quantity.starts_with ('-'))
                line.hours = write_scaled (
                    (*parse_scaled (line.quantity, 4) + 50) / 100, 2, 0);
            if (kind && kind->flat)
                line.hours.clear ();
            else if (line.cost == "labour" && from_money (line.hours) == 0 &&
                     !line.quantity.starts_with ('-'))
                stops ("house-work.hours-missing",
                       "How many hours the work took is to be on the invoice.",
                       at_line (i, "hours"));
            lines.push_back (line_of (line, from_money (told.amounts.lines[i]),
                                      from_money (line.hours)));
        }
        sums = house_work::add_up (lines, filled.prices_with_vat);
        auto most {house_work::deduction (sums.labour, amounts.percent)};
        if (sums.labour <= 0)
            stops ("house-work.no-labour", "None of the lines is for labour, and only "
                                           "that gives a deduction.", "lines");

        /* Who gets it. */
        if (work.buyers.empty () && worked.customer)
            work.buyers.push_back ({worked.customer->name,
                                    worked.customer->person
                                        ? worked.customer->organisation_number
                                        : std::string {}, ""});
        auto seller {gnc_se_book_get_setting (books.engine_book (),
                                              "organisation-number")};
        int64_t said {0};
        std::vector<int64_t> weights;
        std::set<std::string> persons;
        for (size_t i {0}; i < work.buyers.size (); ++i)
        {
            const auto& buyer {work.buyers[i]};
            auto at {"house_work.buyers[" + std::to_string (i) + "]."};
            if (buyer.name.empty ())
                stops ("house-work.buyer-name-missing", "Whose it is is not said.",
                       at + "name");
            auto person {person_of (buyer.personal_number)};
            if (person.empty ())
                stops ("house-work.personal-number-missing",
                       "The personal identity number of the one who gets the "
                       "reduction is needed.", at + "personal_number");
            else if (!persons.insert (person).second)
                stops ("house-work.buyer-twice", "The same person is there twice.",
                       at + "personal_number");
            else if (person == person_of (seller))
                stops ("house-work.buyer-is-seller",
                       "Work for oneself gives no reduction.", at + "personal_number");
            shares.push_back (from_money (buyer.amount));
            said += shares.back ();
            weights.push_back (buyer.amount.empty () ? 1 : 0);
        }
        if (said > most)
            stops ("house-work.too-much", "More is taken off than the labour gives.",
                   "house_work.buyers");
        else
        {
            auto rest {house_work::share_out (most - said, weights)};
            for (size_t i {0}; i < shares.size (); ++i)
                shares[i] += rest[i];
        }
        for (auto share : shares)
            worked.deduction += share;
        if (work.kind == "rot")
        {
            bool flat {!work.association.empty () || !work.apartment.empty ()};
            if (flat && !work.property.empty ())
                stops ("house-work.property-and-flat",
                       "It is a property or a flat, and not both.",
                       "house_work.property");
            else if (work.property.empty () &&
                     (work.association.empty () || work.apartment.empty ()))
                stops ("house-work.property-missing",
                       "Which property it is, or which flat in which housing "
                       "association, has to be on the invoice.",
                       !flat                          ? "house_work.property"
                       : work.association.empty () ? "house_work.association"
                                                   : "house_work.apartment");
        }

        /* What a person gets in a year, as far as it is known here. */
        if (rate)
        {
            auto year {year_of (filled.date)};
            std::map<std::string, std::pair<int64_t, int64_t>> all;
            auto count {[&] (const std::string& kind, const std::string& person,
                             int64_t amount)
                        {
                            all[person].first += amount;
                            if (kind == "rot")
                                all[person].second += amount;
                        }};
            for (const auto& id : invoices.house_work)
                if (const auto& held {invoices.all.at (id)};
                    !held.row.credit && year_of (held.row.date) == year)
                    for (const auto& [person, share] : shares_left (id))
                        count (held.house_work, person, share);
            bool over {false};
            for (size_t i {0}; i < shares.size (); ++i)
            {
                auto person {person_of (work.buyers[i].personal_number)};
                if (person.empty ())
                    continue;
                count (work.kind, person, shares[i]);
                over = over || all[person].first > from_money (rate->limit) ||
                    all[person].second > from_money (rate->rot_limit);
            }
            if (over)
                told.remarks.push_back ("house-work.over-limit");
        }
        if (worked.sums.total > 0 && worked.to_pay () <= 0)
            stops ("invoice.total-negative", "Nothing is left for the customer to "
                                             "pay.", "lines");
    }

    for (const auto& [code, one] : sums.works)
    {
        auto kind {rules ().house_work.work (code)};
        if (!kind || (!one.labour && !one.material))
            continue;
        amounts.works.push_back ({code, in_language (kind->title, filled.language),
                                  one.hours ? write_scaled (one.hours, 2, 0) : "",
                                  money (one.labour), money (one.material)});
    }
    amounts.labour = money (sums.labour);
    amounts.material = money (sums.material);
    amounts.other = money (sums.other);
    amounts.deduction = money (worked.deduction);
    amounts.to_pay = money (worked.to_pay ());
    for (auto share : shares)
        amounts.shares.push_back (money (share));
    told.amounts.house_work = std::move (amounts);
}

/* --- What the agency owes ----------------------------------------------- */

Invoicing::Impl::OfState
Invoicing::Impl::of_state (const std::string& id, const std::string& date) const
{
    OfState result;
    auto found {invoices.all.find (id)};
    if (found == invoices.all.end ())
        return result;
    result.deduction = found->second.deduction;
    if (auto by {invoices.credited_by.find (id)}; by != invoices.credited_by.end ())
        for (const auto& note : by->second)
            if (const auto& held {invoices.all.at (note)};
                date.empty () || held.row.date <= date)
                result.credited += held.deduction;
    if (auto of {invoices.by_state.find (id)}; of != invoices.by_state.end ())
        for (const auto& one : of->second)
            if (date.empty () || one.date <= date)
            {
                result.received += one.received;
                result.refused += one.state - one.received;
            }
    return result;
}

std::optional<HouseWorkStatus>
Invoicing::Impl::house_work_status (const std::string& id) const
{
    const auto& held {invoices.all.at (id)};
    if (held.row.credit || !held.deduction)
        return std::nullopt;
    auto state {of_state (id)};
    int64_t claimed {0};
    if (auto by {invoices.claimed_by.find (id)}; by != invoices.claimed_by.end ())
        for (const auto& claim : by->second)
            for (const auto& [person, amount] : invoices.claims.at (claim).cases.at (id))
                claimed += amount;
    return HouseWorkStatus {money (state.deduction), money (state.credited),
                            money (claimed), money (state.received),
                            money (state.refused), money (state.open ())};
}

std::vector<std::pair<std::string, int64_t>>
Invoicing::Impl::shares_left (const std::string& id) const
{
    auto found {invoices.all.find (id)};
    if (found == invoices.all.end ())
        return {};
    std::vector<std::pair<std::string, int64_t>> shares;
    for (const auto& [number, share] : found->second.shares)
        shares.emplace_back (person_of (number), share);
    if (auto by {invoices.credited_by.find (id)}; by != invoices.credited_by.end ())
        for (const auto& note : by->second)
        {
            const auto& credited {invoices.all.at (note).shares};
            for (size_t i {0}; i < std::min (shares.size (), credited.size ()); ++i)
                shares[i].second -= credited[i].second;
        }
    return shares;
}

std::vector<Claimable>
Invoicing::Impl::claimable () const
{
    std::vector<Claimable> result;
    for (const auto& id : invoices.house_work)
    {
        const auto& held {invoices.all.at (id)};
        if (held.row.credit)
            continue;
        auto state {of_state (id)};
        auto deduction {state.deduction - state.credited};
        auto to_pay {held.total};
        if (auto by {invoices.credited_by.find (id)}; by != invoices.credited_by.end ())
            for (const auto& note : by->second)
                to_pay -= invoices.all.at (note).total;
        auto of {invoices.settled.find (id)};
        if (deduction <= 0 || to_pay <= 0 || of == invoices.settled.end ())
            continue;
        /* What has been paid by the end of each year, and when at last. */
        std::map<int, std::pair<int64_t, std::string>> years;
        for (const auto& one : of->second)
        {
            auto payment {&invoices.payments.at (one.payment)};
            if (auto undone {invoices.payments.find (payment->undoes)};
                undone != invoices.payments.end ())
                payment = &undone->second;
            if (payment->type != "payment" && payment->type != "linked")
                continue;
            auto& [amount, last] {years[year_of (one.date)]};
            amount += one.amount;
            if (one.amount > 0)
                last = std::max (last, one.date);
        }
        std::map<int, int64_t> claimed;
        int64_t claimed_in_all {0};
        if (auto by {invoices.claimed_by.find (id)}; by != invoices.claimed_by.end ())
            for (const auto& claim : by->second)
            {
                const auto& made {invoices.claims.at (claim)};
                for (const auto& [person, amount] : made.cases.at (id))
                {
                    claimed[made.year] += amount;
                    claimed_in_all += amount;
                }
            }
        int64_t paid {0}, before {0};
        for (const auto& [year, one] : years)
        {
            paid += one.first;
            /* As large a part of the deduction as was paid of the rest. */
            auto earned {in_kronor (share_of (
                deduction, std::clamp<int64_t> (paid, 0, to_pay), to_pay))};
            auto amount {std::min (earned - before - claimed[year],
                                   deduction - claimed_in_all)};
            before = earned;
            if (amount < krona || one.second.empty ())
                continue;
            claimed_in_all += amount;
            auto shares {shares_left (id)};
            result.push_back (
                {id, held.row.number, held.row.customer, held.row.name, held.row.date,
                 held.house_work, year, one.second, money (amount),
                 static_cast<int> (std::ranges::count_if (
                     shares, [] (const auto& share) { return share.second > 0; }))});
        }
    }
    std::ranges::sort (result, {}, [] (const Claimable& one)
                       { return std::tie (one.year, one.kind, one.paid_on, one.number); });
    return result;
}

std::string
Invoicing::Impl::settled_claim (const std::string& id) const
{
    const auto& cases {invoices.claims.at (id).cases};
    if (cases.empty ())
        return {};
    auto of {invoices.by_state.find (cases.begin ()->first)};
    if (of != invoices.by_state.end ())
        for (const auto& one : of->second)
            if (invoices.payments.at (one.payment).claim == id &&
                !invoices.undone_by.contains (one.payment))
                return one.payment;
    return {};
}

ClaimRow
Invoicing::Impl::claim_row (const std::string& id) const
{
    auto record {records ().record (id)};
    auto kept {from_kept<KeptClaim> (record->body).value_or (KeptClaim {})};
    ClaimRow row;
    row.id = id;
    row.kind = kept.kind;
    row.year = kept.year;
    row.name = kept.name;
    row.buyers = static_cast<int> (kept.cases.size ());
    row.amount = money (invoices.claims.at (id).amount);
    row.payment = settled_claim (id);
    row.state = row.payment.empty () ? "made" : "decided";
    if (!row.payment.empty ())
        if (auto payment {from_kept<KeptPayment> (
                records ().record (row.payment)->body)})
            row.received = payment->amount;
    row.made_at.seconds = record->made;
    row.made_by = record->made_by;
    return row;
}

HouseWorkClaim
Invoicing::Impl::told_claim (const GncSeRecord& record) const
{
    HouseWorkClaim told;
    static_cast<ClaimRow&> (told) = claim_row (record.id);
    auto kept {from_kept<KeptClaim> (record.body).value_or (KeptClaim {})};
    told.seller = kept.seller;
    told.cases = kept.cases;
    told.etag = checksum_of (boost::json::serialize (to_told (told)), 20);
    return told;
}

/* --- Asked for ----------------------------------------------------------- */

Result<ClaimableList>
Invoicing::claimable () const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    ClaimableList list;
    list.invoices = m->claimable ();
    int64_t total {0};
    for (const auto& one : list.invoices)
        total += from_money (one.amount);
    list.total = money (total);
    return list;
}

Result<ClaimList>
Invoicing::claims () const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    ClaimList list;
    auto all {m->records ().of_kind (kinds::claim)};
    for (auto one {all.rbegin ()}; one != all.rend (); ++one)
        list.claims.push_back (m->claim_row ((*one)->id));
    return list;
}

Result<HouseWorkClaim>
Invoicing::claim (const std::string& id) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto record {m->records ().record (id)};
    if (!record || record->kind != kinds::claim)
        return refused ("house-work.claim-not-found", no_such_claim);
    return m->told_claim (*record);
}

/* --- Done ---------------------------------------------------------------- */

Result<HouseWorkClaim>
Invoicing::create_claim (const NewHouseWorkClaim& wanted)
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    if (wanted.kind != "rot" && wanted.kind != "rut")
        return refused ("request.invalid", "rot or rut is expected.", "kind");
    KeptClaim kept;
    kept.kind = wanted.kind;
    kept.year = wanted.year;
    kept.name = one_line (wanted.name);
    std::string upper {wanted.kind == "rot" ? "ROT" : "RUT"};
    if (kept.name.empty ())
        kept.name = upper + " " + vat::format_date (m->today ());
    if (characters (kept.name) > longest_name)
        return refused ("house-work.name-too-long",
                        "The name has at most 16 characters.", "name");
    kept.seller = gnc_se_book_get_setting (m->books.engine_book (),
                                           "organisation-number");
    auto number {reference::swedish_number (kept.seller)};
    if (!number)
        return refused (kept.seller.empty () ? "invoice.seller-number-missing"
                                             : "house-work.seller-number-invalid",
                        "The tax agency needs the organisation number of the "
                        "company, with the right check digit.",
                        "settings.organisation_number");
    kept.seller = *number;
    if (wanted.invoices.empty ())
        return refused ("house-work.no-invoices", "It is not said which invoices it is "
                                                  "for.", "invoices");

    auto claimable {m->claimable ()};
    std::set<std::string> there;
    int64_t total {0};
    for (size_t i {0}; i < wanted.invoices.size (); ++i)
    {
        const auto& one {wanted.invoices[i]};
        auto found {std::ranges::find_if (
            claimable, [&] (const Claimable& row)
            { return row.invoice == one.invoice && row.kind == wanted.kind &&
                  row.year == wanted.year; })};
        if (found == claimable.end () || !there.insert (one.invoice).second)
            return refused ("house-work.not-claimable",
                            "Nothing can be asked for of the invoice, of that kind and "
                            "for that year.",
                            "invoices[" + std::to_string (i) + "].invoice");
        auto invoice {m->kept_invoice (one.invoice)};
        if (!invoice || !invoice->amounts.house_work || !invoice->content.house_work)
            return refused ("invoicing.failed", "The invoice cannot be read.");
        const auto& work {*invoice->content.house_work};
        auto left {*invoice->amounts.house_work};
        auto labour {from_money (left.labour)}, other {from_money (left.other)};
        struct Of_work
        {
            int64_t hours, labour, material, left;
        };
        std::map<std::string, Of_work> works;
        for (const auto& each : left.works)
        {
            auto cost {from_money (each.labour)};
            works[each.work] = {from_money (each.hours), cost,
                                from_money (each.material), cost};
        }
        if (auto by {m->invoices.credited_by.find (one.invoice)};
            by != m->invoices.credited_by.end ())
            for (const auto& note : by->second)
                if (auto credit {m->kept_invoice (note)};
                    credit && credit->amounts.house_work)
                {
                    const auto& back {*credit->amounts.house_work};
                    labour -= from_money (back.labour);
                    other -= from_money (back.other);
                    for (const auto& each : back.works)
                    {
                        works[each.work].left -= from_money (each.labour);
                        works[each.work].material -= from_money (each.material);
                    }
                }

        /* Each of the buyers, by what is left of the share of each. */
        auto shares {m->shares_left (one.invoice)};
        int64_t deduction {0};
        std::vector<int64_t> weights;
        auto by {m->invoices.claimed_by.find (one.invoice)};
        for (const auto& [person, share] : shares)
        {
            deduction += share;
            auto rest {share};
            if (by != m->invoices.claimed_by.end ())
                for (const auto& claim : by->second)
                {
                    const auto& of {m->invoices.claims.at (claim).cases.at (one.invoice)};
                    if (auto had {of.find (person)}; had != of.end ())
                        rest -= had->second;
                }
            weights.push_back (std::max<int64_t> (rest, 0));
        }
        auto amounts {house_work::share_out (from_money (found->amount), weights)};
        for (size_t n {0}; n < amounts.size (); ++n)
        {
            auto amount {amounts[n]};
            if (amount <= 0)
                continue;
            auto part {[&] (int64_t value)
                       { return in_kronor (share_of (std::max<int64_t> (value, 0),
                                                     amount, deduction)); }};
            ClaimCase made;
            made.invoice = one.invoice;
            made.number = invoice->number;
            made.name = work.buyers[n].name;
            made.personal_number = work.buyers[n].personal_number;
            made.property = work.property;
            made.association = work.association;
            made.apartment = work.apartment;
            bool hours_told {false};
            for (const auto& [code, each] : works)
            {
                if (each.left <= 0 && each.material <= 0)
                    continue;
                ClaimWork told {code, std::nullopt, ""};
                if (auto kind {m->rules ().house_work.work (code)}; !kind || !kind->flat)
                {
                    auto hours {share_of (share_of (each.hours, each.left, each.labour),
                                          amount, deduction)};
                    told.hours = static_cast<int> (house_work::whole_hours (hours));
                    told.material = money (part (each.material));
                    hours_told = true;
                }
                made.works.push_back (std::move (told));
            }
            if (hours_told)
                made.other = money (part (other));
            made.paid_on = found->paid_on;
            made.labour = money (part (labour));
            made.paid = money (part (labour) - amount);
            made.amount = money (amount);
            made.subcontractor = one.subcontractor;
            made.staffing = one.staffing;
            total += amount;
            kept.cases.push_back (std::move (made));
        }
    }
    if (kept.cases.size () > most_cases)
        return refused ("house-work.too-many",
                        "There are more than 100 buyers in it. Make several.",
                        "invoices");

    GncSeRecord made;
    made.kind = kinds::claim;
    made.body = to_kept (kept);
    auto done {m->books.command ([&] () -> Result<void> {
        /* Translators: ROT or RUT, the name of the request, and what is asked
         * for in kronor. */
        made.id = gnc_se_record_seal (
            m->books.engine_book (), made, nullptr,
            said (_("A request to the tax agency for %s was made: %s, %s."), upper,
                  kept.name, money (total)));
        if (made.id.empty ())
            return refused ("invoicing.failed", "The request was not made.");
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return claim (made.id);
}

Result<void>
Invoicing::delete_claim (const std::string& id, const std::string& etag)
{
    auto before {claim (id)};
    if (!before)
        return std::unexpected (before.error ());
    if (before->etag != etag)
        return refused ("conflict", "Something has been done with the request since it "
                                    "was looked at.");
    if (before->state != "made")
        return refused ("house-work.claim-decided",
                        "The tax agency has decided on it.");
    return m->books.command ([&] () -> Result<void> {
        /* Translators: the name of a request to the tax agency. */
        if (!gnc_se_record_withdraw (
                m->books.engine_book (), id,
                said (_("The request to the tax agency was taken away: %s."),
                      before->name)))
            return refused ("invoicing.failed", "It was not taken away.");
        return {};
    });
}

/* --- What the agency paid ------------------------------------------------ */

Result<Invoicing::Impl::WorkedPayment>
Invoicing::Impl::work_out_of_state (const NewPayment& wanted) const
{
    WorkedPayment worked;
    auto& kept {worked.kept};
    kept.type = trimmed (wanted.type);
    kept.date = wanted.date;
    kept.note = trimmed (wanted.note);
    kept.claim = wanted.claim;
    bool repaid {kept.type == "repaid"};
    if (auto wrong {tidy_date (kept.date, "date")})
        return std::unexpected (*wrong);
    if (kept.date.empty ())
        kept.date = vat::format_date (today ());
    for (auto [text, field] :
         std::initializer_list<std::pair<const std::string*, const char*>> {
             {&wanted.charge, "charge"}, {&wanted.interest, "interest"},
             {&wanted.fee, "fee"}, {&wanted.voucher, "voucher"},
             {&wanted.account_amount, "account_amount"}})
        if (!text->empty ())
            return refused ("request.invalid", "This does not go with what the tax "
                                               "agency pays.", field);

    /* By invoice: what was asked for, and what came in. */
    struct Part
    {
        std::string invoice;
        int64_t received;
        int64_t state;
    };
    std::vector<Part> parts;
    std::map<std::string, int64_t> said;
    for (size_t i {0}; i < wanted.parts.size (); ++i)
    {
        auto at {"parts[" + std::to_string (i) + "]."};
        const auto& part {wanted.parts[i]};
        auto text {part.amount};
        if (auto wrong {tidy_number (text, 2, 2, at + "amount")})
            return std::unexpected (*wrong);
        if (text.empty () || from_money (text) < 0 || (repaid && !from_money (text)))
            return refused ("amount.invalid", "How much it is is needed.",
                            at + "amount");
        if (!said.emplace (part.invoice, from_money (text)).second)
            return refused ("payment.invoice-twice", "The invoice is there twice.",
                            at + "invoice");
    }
    if (repaid)
    {
        if (!wanted.claim.empty ())
            return refused ("request.invalid", "What is paid back is of an invoice.",
                            "claim");
        if (wanted.parts.empty ())
            return refused ("payment.no-parts", "It is not said which invoice it is "
                                                "for.", "parts");
        for (size_t i {0}; i < wanted.parts.size (); ++i)
        {
            const auto& id {wanted.parts[i].invoice};
            auto at {"parts[" + std::to_string (i) + "]."};
            if (!invoices.house_work.contains (id) || invoices.all.at (id).row.credit)
                return refused ("invoice.not-found", "There is no such invoice with "
                                                     "house work.", at + "invoice");
            auto amount {said.at (id)};
            auto state {of_state (id)};
            if (amount > state.received)
                return refused ("payment.part-too-large",
                                "The tax agency has not paid that much of it.",
                                at + "amount");
            /* What had been paid too much, after a credit note; the rest the
             * customer owes instead. */
            auto too_much {std::clamp<int64_t> (-state.open (), 0, amount)};
            parts.push_back ({id, -amount, -too_much});
        }
    }
    else
    {
        auto found {invoices.claims.find (wanted.claim)};
        if (found == invoices.claims.end ())
            return refused ("house-work.claim-not-found", no_such_claim, "claim");
        if (!settled_claim (wanted.claim).empty ())
            return refused ("house-work.claim-decided",
                            "The decision on it has been entered already.", "claim");
        auto where_said {[&] (const std::string& invoice)
                         {
                             return std::ranges::find (wanted.parts, invoice,
                                                       &PaymentPart::invoice) -
                                 wanted.parts.begin ();
                         }};
        for (const auto& [invoice, buyers] : found->second.cases)
        {
            int64_t claimed {0};
            for (const auto& [person, amount] : buyers)
                claimed += amount;
            auto one {said.find (invoice)};
            auto received {one == said.end () ? claimed : one->second};
            if (received > claimed)
                return refused ("payment.part-too-large",
                                "More was paid than what was asked for of " +
                                    invoices.all.at (invoice).row.number + ".",
                                "parts[" + std::to_string (where_said (invoice)) +
                                    "].amount");
            parts.push_back ({invoice, received, claimed});
            if (one != said.end ())
                said.erase (one);
        }
        if (!said.empty ())
            return refused ("invoice.not-found", "The request is not for that "
                                                 "invoice.",
                            "parts[" + std::to_string (where_said (said.begin ()->first)) +
                                "].invoice");
    }

    int64_t received {0};
    std::vector<std::pair<std::string, int64_t>> posted;
    auto post {[&] (const std::string& account, int64_t value)
               {
                   auto there {std::ranges::find (posted, account,
                                                  &std::pair<std::string, int64_t>::first)};
                   if (there == posted.end ())
                       posted.emplace_back (account, value);
                   else
                       there->second += value;
               }};
    for (const auto& part : parts)
        received += part.received;
    auto amount {wanted.amount};
    if (auto wrong {tidy_number (amount, 2, 2, "amount")})
        return std::unexpected (*wrong);
    if (!amount.empty () && from_money (amount) != std::abs (received))
        return refused ("payment.difference", "The invoices come to " +
                                                  money (std::abs (received)) +
                                                  " and not to " + amount + ".",
                        "amount");
    kept.amount = money (received);
    kept.account = wanted.account;
    if (kept.account.empty ())
        kept.account = account_for ("bank", settings ());
    if (received)
    {
        if (kept.account.empty ())
            return refused ("invoice.account-missing",
                            "There is no account for it in the chart of accounts; "
                            "choose one in the settings.", "bank");
        if (auto wrong {wrong_account (kept.account, "account")})
            return std::unexpected (*wrong);
        post (kept.account, received);
    }
    else
        kept.account.clear ();
    auto currency {gnc_se_book_get_setting (books.engine_book (), "currency")};
    for (const auto& part : parts)
    {
        const auto& held {invoices.all.at (part.invoice)};
        auto refusal {part.state - part.received};
        /* What of it was in the books: with the cash method nothing, until the
         * end of a year. The rest is posted now, as what was sold. */
        auto state_there {part.state}, refused_there {refusal};
        if (held.cash)
        {
            if (auto end {year_to_close (part.invoice, kept.date)}; !end.empty ())
                return refused ("payment.year-not-closed",
                                "What was not paid of " + held.row.number + " on " + end +
                                    " has to be entered in the books first.", "date");
            if (!invoices.closed.contains (part.invoice))
                state_there = refused_there = 0;
            else if (!repaid)
            {
                state_there = std::clamp<int64_t> (in_books (part.invoice).state, 0,
                                                   part.state);
                refused_there = std::min (refusal, state_there);
            }
        }
        post (held.state_account, -state_there);
        post (held.receivable, refused_there);
        kept.parts.push_back ({part.invoice, money (-refusal), money (-refusal),
                               money (part.received), money (part.state)});
        if (held.cash)
        {
            auto& one {kept.parts.back ()};
            one.cash = money (refused_there - refusal);
            one.state_cash = money (part.state - state_there);
            one.lines = lines_for (part.invoice,
                                   part.received + refused_there - state_there);
            for (const auto& line : one.lines)
                post (line.account, from_money (line.amount));
        }
        worked.told.parts.push_back (
            {part.invoice, held.row.number, false, currency, money (-refusal),
             money (-refusal), money (open_of (part.invoice).amount + refusal),
             money (part.state)});
        if (refusal)
            worked.told.remarks = {"house-work.refused"};
    }
    for (const auto& [account, value] : posted)
    {
        if (!value)
            continue;
        auto of {books.account_with_id (account)};
        if (!of)
            return refused ("account.not-found", "The account of the invoice is not "
                                                 "there any more.", "parts");
        worked.lines.push_back ({account, money (value), "", "", "", ""});
        worked.told.lines.push_back ({account, xaccAccountGetCode (of),
                                      xaccAccountGetName (of), money (value)});
    }
    worked.told.date = kept.date;
    worked.told.amount = kept.amount;
    return worked;
}

} // namespace gcse
