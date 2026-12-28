// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file bank-match.cpp
 *  @brief What a line of a bank statement could be in the books. See
 *  bank-match.hpp.
 */

#include "bank-match.hpp"

#include "bank-import.hpp"

#include <boost/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <map>
#include <set>

namespace gcse::bank
{

namespace
{

unsigned char
byte (char c)
{
    return static_cast<unsigned char> (c);
}

/* Lower case of ASCII and of the letters of Latin-1, which is what Swedish
 * banks write with. */
std::string
lower (std::string_view text)
{
    std::string out {text};
    for (size_t i = 0; i < out.size (); ++i)
    {
        auto c {byte (out[i])};
        if (c >= 'A' && c <= 'Z')
            out[i] = static_cast<char> (c + 0x20);
        else if (c == 0xc3 && i + 1 < out.size ())
        {
            auto next {byte (out[i + 1])};
            if (next >= 0x80 && next <= 0x9e && next != 0x97)
                out[i + 1] = static_cast<char> (next + 0x20);
            ++i;
        }
    }
    return out;
}

/* A letter or a digit: of ASCII, or any character beyond it. */
bool
in_word (char c)
{
    auto b {byte (c)};
    return b >= 0x80 || (b >= '0' && b <= '9') || (b >= 'a' && b <= 'z') ||
           (b >= 'A' && b <= 'Z');
}

bool
is_digit (char c)
{
    return c >= '0' && c <= '9';
}

std::vector<std::string>
words (std::string_view text)
{
    std::vector<std::string> found;
    std::string word;
    for (auto c : text)
        if (in_word (c))
            word += c;
        else if (!word.empty ())
            found.push_back (std::move (word)), word.clear ();
    if (!word.empty ())
        found.push_back (std::move (word));
    return found;
}

std::string
joined (const std::vector<std::string>& words)
{
    std::string text;
    for (const auto& word : words)
        text += (text.empty () ? "" : " ") + word;
    return text;
}

/* Runs of blanks as one space, none at the ends, and no control
 * characters. */
std::string
squeezed (std::string_view text)
{
    std::string out;
    bool gap {false};
    for (auto c : text)
    {
        if (c == ' ' || byte (c) < 0x20 || byte (c) == 0x7f)
        {
            gap = !out.empty ();
            continue;
        }
        if (gap)
            out += ' ';
        gap = false;
        out += c;
    }
    return out;
}

/* At most @a most bytes, cut where a character ends. */
std::string
cut (std::string text, size_t most)
{
    if (text.size () <= most)
        return text;
    while (most > 0 && (byte (text[most]) & 0xc0) == 0x80)
        --most;
    text.resize (most);
    while (!text.empty () && text.back () == ' ')
        text.pop_back ();
    return text;
}

/* A name as two of them are compared: its words in lower case, without
 * those that say what kind of company it is. */
std::string
name_key (std::string_view name)
{
    static const std::set<std::string> forms {"ab", "hb", "kb", "aktiebolag",
                                              "aktiebolaget", "publ"};
    auto all {words (lower (name))};
    std::erase_if (all, [] (const std::string& word)
                   { return forms.contains (word); });
    return joined (all);
}

/* Whether @a part is in @a text where a word begins and ends. */
bool
has_words (std::string_view text, std::string_view part)
{
    if (part.empty ())
        return false;
    for (auto at {text.find (part)}; at != std::string_view::npos;
         at = text.find (part, at + 1))
    {
        auto end {at + part.size ()};
        if ((at == 0 || !in_word (text[at - 1])) &&
            (end == text.size () || !in_word (text[end])))
            return true;
    }
    return false;
}

int64_t
days_between (const Date& one, const Date& other)
{
    return std::abs ((std::chrono::sys_days {one} -
                      std::chrono::sys_days {other}).count ());
}

} // namespace

std::expected<Matching, std::string>
matching_from_json (std::string_view text)
{
    namespace json = boost::json;
    boost::system::error_code failure;
    auto document = json::parse (text, failure);
    if (failure)
        return std::unexpected ("it is not JSON: " + failure.message ());
    Matching matching;
    auto root = document.if_object ();
    auto said = root ? root->if_contains ("matching") : nullptr;
    if (!said)
        return matching;
    auto object = said->if_object ();
    if (!object)
        return std::unexpected ("its \"matching\" is not an object");
    for (auto [name, into, most] :
         {std::tuple {"days", &matching.days, 31},
          std::tuple {"history", &matching.history, 200},
          std::tuple {"certain_after", &matching.certain_after, 100}})
        if (auto value = object->if_contains (name))
        {
            if (!value->is_int64 () || value->as_int64 () < 1 ||
                value->as_int64 () > most)
                return std::unexpected (std::string {"its \"matching\" has a \""} +
                                        name + "\" that is not a number from 1 to " +
                                        std::to_string (most));
            *into = static_cast<int> (value->as_int64 ());
        }
    return matching;
}

/* --- Texts ------------------------------------------------------------- */

std::string
text_key (std::string_view counterparty, std::string_view text)
{
    auto all {words (lower (text))};
    std::erase_if (all, [] (const std::string& word)
                   { return std::any_of (word.begin (), word.end (), is_digit); });
    auto who {name_key (counterparty)};
    auto what {joined (all)};
    if (who.empty () && what.empty ())
        return "";
    return who + "|" + what;
}

std::string
voucher_text (std::string_view counterparty, std::string_view text, size_t most)
{
    auto what {squeezed (text)}, who {squeezed (counterparty)};
    if (what.empty ())
        return cut (std::move (who), most);
    if (who.empty () || lower (what).find (lower (who)) != std::string::npos)
        return cut (std::move (what), most);
    return cut (who + ", " + what, most);
}

bool
has_number (std::string_view text, std::string_view number)
{
    auto wanted {lower (squeezed (number))};
    return has_words (lower (text), wanted);
}

bool
names_alike (std::string_view one, std::string_view other)
{
    auto a {name_key (one)}, b {name_key (other)};
    if (a.size () < 3 || b.size () < 3)
        return false;
    if (a == b)
        return true;
    const auto& shorter {a.size () < b.size () ? a : b};
    const auto& longer {a.size () < b.size () ? b : a};
    /* A name that was cut short is the beginning of the whole one. */
    return shorter.size () >= 5 && longer.starts_with (shorter);
}

/* --- Vouchers that are there ------------------------------------------- */

std::vector<Paired>
pair_up (const std::vector<Dated>& lines, const std::vector<Dated>& vouchers,
         int days)
{
    std::vector<Paired> result (lines.size ());
    auto by_amount {[] (const std::vector<Dated>& all)
    {
        std::map<int64_t, std::vector<size_t>> found;
        for (size_t i {0}; i < all.size (); ++i)
            found[all[i].amount].push_back (i);
        for (auto& [amount, those] : found)
            std::stable_sort (those.begin (), those.end (),
                              [&] (size_t a, size_t b)
                              { return all[a].date < all[b].date; });
        return found;
    }};
    auto of_lines {by_amount (lines)};
    auto of_vouchers {by_amount (vouchers)};
    for (const auto& [amount, those] : of_lines)
    {
        auto same {of_vouchers.find (amount)};
        if (amount == 0 || same == of_vouchers.end ())
            continue;
        const auto& with {same->second};
        std::vector<bool> taken (with.size (), false);
        for (auto line : those)
        {
            const auto& day {lines[line].date};
            auto near {[&] (const Date& other)
                       { return days_between (day, other) <= days; }};
            /* The oldest line takes the oldest voucher that is near it and
             * that no line before it took. */
            std::optional<size_t> first;
            for (size_t i {0}; i < with.size () && !first; ++i)
                if (!taken[i] && near (vouchers[with[i]].date))
                    first = i;
            auto& paired {result[line]};
            if (first)
            {
                taken[*first] = true;
                paired.with.push_back (with[*first]);
            }
            /* And the others that are near, the nearest first. */
            std::vector<size_t> others;
            for (size_t i {0}; i < with.size (); ++i)
                if (i != first && near (vouchers[with[i]].date))
                    others.push_back (with[i]);
            std::stable_sort (others.begin (), others.end (),
                              [&] (size_t a, size_t b)
                              {
                                  return days_between (day, vouchers[a].date) <
                                         days_between (day, vouchers[b].date);
                              });
            paired.with.insert (paired.with.end (), others.begin (), others.end ());
            auto lines_near {std::count_if (those.begin (), those.end (),
                                            [&] (size_t other)
                                            { return near (lines[other].date); })};
            paired.own = first.has_value ();
            paired.certain =
                first && lines_near == static_cast<long> (others.size ()) + 1;
        }
    }
    return result;
}

/* --- Invoices that are not paid ---------------------------------------- */

std::vector<InvoiceHit>
invoices_for (const Paid& paid, const std::vector<OpenInvoice>& open,
              int64_t rounding, size_t most)
{
    std::vector<InvoiceHit> hits;
    if (paid.amount == 0)
        return hits;
    bool supplier {paid.amount < 0};
    auto want {std::abs (paid.amount)};
    auto said {lower (paid.text + " " + paid.reference)};
    auto said_name {name_key (paid.text)};
    auto account {account_key (paid.counterparty_account)};

    struct Seen
    {
        size_t at;
        bool reference, number, name, account, agrees;
    };
    std::vector<Seen> seen;
    std::map<std::string, std::vector<size_t>> of_party;
    for (size_t i {0}; i < open.size (); ++i)
    {
        const auto& invoice {open[i]};
        if (invoice.supplier != supplier || invoice.open <= 0)
            continue;
        if (!invoice.foreign)
            of_party[invoice.party].push_back (i);
        Seen one {i, false, false, false, false, false};
        one.reference = invoice.reference.size () >= 2 &&
                        has_words (said, lower (squeezed (invoice.reference)));
        one.number = invoice.number.size () >= 3 &&
                     has_words (said, lower (squeezed (invoice.number)));
        auto name {name_key (invoice.name)};
        one.name = names_alike (paid.counterparty, invoice.name) ||
                   (name.size () >= 4 && has_words (said_name, name));
        one.account = !account.empty () &&
                      std::ranges::find (invoice.accounts, account) !=
                          invoice.accounts.end ();
        one.agrees = !invoice.foreign && std::abs (want - invoice.open) < rounding;
        if (one.reference || one.number || one.name || one.account)
            seen.push_back (one);
    }

    /* One invoice. */
    for (const auto& one : seen)
    {
        if (!(one.reference ||
              (one.number && (one.agrees || open[one.at].foreign)) ||
              (one.agrees && (one.name || one.account))))
            continue;
        InvoiceHit hit;
        hit.invoices = {one.at};
        hit.by_reference = one.reference;
        hit.by_number = one.number;
        hit.by_name = one.name;
        hit.by_account = one.account;
        hit.amount_agrees = one.agrees;
        hits.push_back (std::move (hit));
    }
    auto by_number_only {std::count_if (hits.begin (), hits.end (),
                                        [] (const InvoiceHit& hit)
                                        {
                                            return hit.by_number &&
                                                   !hit.by_reference &&
                                                   hit.amount_agrees;
                                        })};
    for (auto& hit : hits)
        hit.certain = hit.amount_agrees &&
                      (hit.by_reference || (hit.by_number && by_number_only == 1));

    /* Several of one party. */
    auto add {[&] (InvoiceHit hit)
    {
        std::sort (hit.invoices.begin (), hit.invoices.end ());
        if (std::none_of (hits.begin (), hits.end (), [&] (const InvoiceHit& other)
                          { return other.invoices == hit.invoices; }))
            hits.push_back (std::move (hit));
    }};
    for (const auto& [party, all] : of_party)
    {
        /* Those that the line names. */
        InvoiceHit named;
        named.by_reference = true;
        int64_t sum {0};
        bool knows_party {false};
        for (const auto& one : seen)
        {
            if (open[one.at].foreign || open[one.at].party != party)
                continue;
            knows_party = knows_party || one.name || one.account;
            named.by_name = named.by_name || one.name;
            named.by_account = named.by_account || one.account;
            if (!one.reference && !one.number)
                continue;
            named.invoices.push_back (one.at);
            named.by_reference = named.by_reference && one.reference;
            named.by_number = named.by_number || one.number;
            sum += open[one.at].open;
        }
        if (named.invoices.size () >= 2 && std::abs (want - sum) < rounding)
        {
            named.amount_agrees = true;
            named.certain = named.by_reference;
            add (named);
        }
        /* The line says who paid, or who was paid: all that is open, or
         * the only ones of them that come to the amount. */
        if (!knows_party || all.size () < 2)
            continue;
        InvoiceHit some;
        some.by_name = named.by_name;
        some.by_account = named.by_account;
        some.amount_agrees = true;
        int64_t total {0};
        for (auto at : all)
            total += open[at].open;
        if (std::abs (want - total) < rounding)
        {
            some.invoices = all;
            add (some);
        }
        else if (all.size () <= 12)
        {
            int found {0};
            for (unsigned chosen {1}; chosen < (1u << all.size ()) && found < 2;
                 ++chosen)
            {
                if (__builtin_popcount (chosen) < 2)
                    continue;
                int64_t these {0};
                for (size_t i {0}; i < all.size (); ++i)
                    if (chosen & (1u << i))
                        these += open[all[i]].open;
                if (these != want)
                    continue;
                if (++found == 1)
                {
                    some.invoices.clear ();
                    for (size_t i {0}; i < all.size (); ++i)
                        if (chosen & (1u << i))
                            some.invoices.push_back (all[i]);
                }
            }
            if (found == 1)
                add (some);
        }
    }

    auto weight {[] (const InvoiceHit& hit)
                 {
                     return (hit.certain ? 16 : 0) + (hit.by_reference ? 8 : 0) +
                            (hit.by_number ? 4 : 0) + (hit.amount_agrees ? 3 : 0) +
                            (hit.by_account ? 2 : 0) + (hit.by_name ? 1 : 0);
                 }};
    std::stable_sort (hits.begin (), hits.end (),
                      [&] (const InvoiceHit& a, const InvoiceHit& b)
                      { return weight (a) > weight (b); });
    if (hits.size () > most)
        hits.resize (most);
    return hits;
}

/* --- As it was entered before ------------------------------------------ */

std::optional<std::vector<Share>>
scaled (const std::vector<Share>& earlier, int64_t was, int64_t is)
{
    if (was == 0 || is == 0 || (was < 0) != (is < 0))
        return std::nullopt;
    int64_t before {0};
    for (const auto& line : earlier)
        before += line.amount;
    if (before != -was)
        return std::nullopt;
    auto to {static_cast<__int128> (std::abs (is))};
    auto from {static_cast<__int128> (std::abs (was))};
    std::vector<Share> result;
    int64_t sum {0};
    for (const auto& line : earlier)
    {
        auto size {static_cast<__int128> (std::abs (line.amount))};
        auto amount {static_cast<int64_t> ((size * to + from / 2) / from)};
        if (amount == 0)
            continue;
        result.push_back ({line.account, line.amount < 0 ? -amount : amount,
                           line.text});
        sum += result.back ().amount;
    }
    if (result.empty ())
        return std::nullopt;
    /* What rounding left over goes where it is seen the least. */
    auto largest {std::max_element (result.begin (), result.end (),
                                    [] (const Share& a, const Share& b)
                                    {
                                        return std::abs (a.amount) <
                                               std::abs (b.amount);
                                    })};
    bool side {largest->amount < 0};
    largest->amount += -is - sum;
    if (largest->amount == 0 || (largest->amount < 0) != side)
        return std::nullopt;
    return result;
}

std::string
way_of (const std::vector<Share>& lines)
{
    std::set<std::string> ways;
    for (const auto& line : lines)
        ways.insert (line.account + (line.amount < 0 ? "-" : "+"));
    std::string way;
    for (const auto& one : ways)
        way += one + ",";
    return way;
}

/* --- The bank's balance and that of the books -------------------------- */

Reconciliation
reconcile (const std::vector<ReconciledLine>& lines,
           const std::vector<ReconciledMatch>& matches,
           const std::vector<ReconciledVoucher>& vouchers, const Date& day)
{
    Reconciliation result;
    if (lines.empty ())
        return result;
    result.first = lines.front ().date;

    /* The matches that are all there on the day, and those of them whose
     * voucher was in the books before the first line. */
    std::vector<bool> there (matches.size (), false);
    std::vector<bool> early (matches.size (), false);
    for (size_t i {0}; i < matches.size (); ++i)
    {
        const auto& match {matches[i]};
        there[i] = match.voucher && *match.voucher <= day &&
                   std::all_of (match.lines.begin (), match.lines.end (),
                                [&] (const Date& date) { return date <= day; });
        early[i] = there[i] && *match.voucher < *result.first;
    }

    /* A line that says the balance after it says what there was before
     * the first line, when the lines up to it are taken away. Where that
     * changes, something that the bank did was not read in. */
    std::optional<int64_t> first_said, last_said, next_said;
    int64_t sum {0}, counted_sum {0};
    for (size_t i {0}; i < lines.size (); ++i)
    {
        const auto& line {lines[i]};
        sum = added (sum, line.amount);
        bool counted {line.date <= day};
        if (line.balance)
        {
            auto before {added (*line.balance, -sum)};
            if (!first_said)
                first_said = before;
            if (counted)
                last_said = before;
            else if (!next_said)
                next_said = before;
        }
        if (!counted)
            continue;
        counted_sum = added (counted_sum, line.amount);
        if (!result.bank_date || *result.bank_date < line.date)
            result.bank_date = line.date;
        /* Less what there was before, so far. */
        result.bank_balance = counted_sum;
        auto left {line.amount};
        for (const auto& taken : line.taken)
            if (taken.match < there.size () && there[taken.match])
            {
                left = added (left, -taken.amount);
                if (early[taken.match])
                    result.early = added (result.early, taken.amount);
            }
        if (left != 0)
        {
            result.bank_only.push_back ({i, left});
            result.bank_only_sum = added (result.bank_only_sum, left);
        }
    }
    auto before {last_said ? last_said : next_said};
    if (before)
    {
        result.bank_balance = added (result.bank_balance.value_or (0), *before);
        result.bank_opening = first_said;
        result.unread = added (*before, -*first_said);
    }
    else
        result.bank_balance.reset ();

    for (size_t i {0}; i < vouchers.size (); ++i)
    {
        const auto& voucher {vouchers[i]};
        if (voucher.date < *result.first || voucher.date > day ||
            voucher.amount == 0)
            continue;
        if (voucher.match && *voucher.match < there.size () &&
            there[*voucher.match])
            continue;
        result.book_only.push_back (i);
        result.book_only_sum = added (result.book_only_sum, voucher.amount);
    }
    return result;
}

} // namespace gcse::bank
