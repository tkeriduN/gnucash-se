// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file bank-matching.cpp
 *  @brief What is done with the lines of bank statements: what each could
 *  be in the books, holding it against a voucher, entering it, striking it
 *  out and taking that back; and the bank's balance against that of the
 *  books. What a line could be is worked out in bank-match.cpp, which knows
 *  nothing of the books. See bank.hpp.
 *
 *  Design: docs/design/17-bank-import.md.
 */

#include "bank-impl.hpp"

#include <Account.hpp>
#include <gnc-se.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <tuple>
#include <unordered_set>

namespace gcse
{

namespace
{

/* As for a payment (payments.cpp): what is less than this from what is
 * open of an invoice is rounding. */
constexpr int64_t LARGEST_ROUNDING {100};
constexpr size_t MOST_SUGGESTIONS {5};
constexpr size_t MOST_VOUCHERS {3};
constexpr size_t MOST_LINES {100};

bank::Date
today ()
{
    GDate date;
    gnc_gdate_set_today (&date);
    return bank::Date {std::chrono::year {g_date_get_year (&date)},
                       std::chrono::month {g_date_get_month (&date)},
                       std::chrono::day {static_cast<unsigned> (g_date_get_day (&date))}};
}

std::string
id_of_trans (const Transaction* trans)
{
    return id_text (xaccTransGetGUID (trans));
}

VoucherLine
line_on (const std::string& account, int64_t amount)
{
    VoucherLine line;
    line.account = account;
    line.amount = money (amount);
    return line;
}

bool
same_invoices (const BankPayment& one, const BankPayment& other)
{
    return std::ranges::equal (one.parts, other.parts, {}, &PaymentPart::invoice,
                               &PaymentPart::invoice);
}

std::string
with_prefix (const char* prefix, const std::string& field)
{
    return field.empty () ? std::string {prefix}
                          : std::string {prefix} + "." + field;
}

} // namespace

/* --- What there is to hold the lines against ---------------------------- */

std::vector<Bank::Impl::Entry>
Bank::Impl::entries_of (const std::string& account) const
{
    return books.vouchers_on (account);
}

int64_t
Bank::Impl::amount_on (const Transaction* trans, const std::string& account) const
{
    auto wanted {books.account_with_id (account)};
    int64_t sum {0};
    for (auto node {xaccTransGetSplitList (trans)}; node; node = node->next)
        if (auto split {GNC_SPLIT (node->data)};
            xaccSplitGetAccount (split) == wanted)
            sum += minor_value (split);
    return sum;
}

const Bank::Impl::MatchOf*
Bank::Impl::match_on (const std::string& voucher,
                      const std::string& bank_account) const
{
    auto found {of_voucher.find (voucher)};
    return found == of_voucher.end () ? nullptr
                                      : match_among (found->second, bank_account);
}

const Bank::Impl::MatchOf*
Bank::Impl::match_on (const Transaction* voucher,
                      const std::string& bank_account) const
{
    auto found {of_transaction.find (*xaccTransGetGUID (voucher))};
    return found == of_transaction.end ()
               ? nullptr : match_among (*found->second, bank_account);
}

const Bank::Impl::MatchOf*
Bank::Impl::match_among (const std::vector<MatchOf>& matches,
                         const std::string& bank_account) const
{
    for (const auto& one : matches)
        if (auto accounts {accounts_of.find (one.match)};
            accounts != accounts_of.end () &&
            std::ranges::find (accounts->second, bank_account) !=
                accounts->second.end ())
            return &one;
    return nullptr;
}

std::string
Bank::Impl::named (const std::vector<KeptMatchedLine>& lines) const
{
    std::string names;
    size_t said {0};
    for (const auto& taken : lines)
    {
        if (said == 5)
        {
            names += ", …";
            break;
        }
        auto ref {line_with_id (taken.line)};
        names += (names.empty () ? "" : ", ") +
                 (ref ? std::to_string (ref->statement) + "/" +
                            std::to_string (ref->number)
                      : taken.line);
        ++said;
    }
    return names;
}

BankMatch
Bank::Impl::told (const std::string& id, const HeldMatch& match) const
{
    BankMatch result;
    result.id = id;
    result.how = match.kept.how;
    for (const auto& taken : match.kept.lines)
        result.lines.push_back ({taken.line, money (taken.amount)});
    result.voucher = match.voucher;
    if (auto trans {match.voucher.empty ()
                        ? nullptr : books.transaction_with_id (match.voucher)})
    {
        result.voucher_label = gnc_se_trans_get_voucher (trans);
        result.voucher_date = date_of (trans);
        result.voucher_text = xaccTransGetDescription (trans);
    }
    result.payment = match.kept.payment;
    result.reason = match.kept.reason;
    result.made_at = {match.made};
    result.made_by = match.made_by;
    result.etag = checksum_of ("bank-match" + id, 20);
    return result;
}

/* --- What a line could be ---------------------------------------------- */

std::unique_ptr<Bank::Impl::Suggesting>
Bank::Impl::suggesting () const
{
    auto with {std::make_unique<Suggesting> ()};
    for (const auto& [id, account] : of_account)
    {
        auto kept {held.accounts.find (id)};
        if (kept == held.accounts.end () || account.todo == 0)
            continue;
        auto& mine {with->accounts[id]};
        mine.book_account = kept->second.kept.account;
        mine.name = kept->second.kept.name;
        std::vector<bank::Dated> lines;
        for (const auto& ref : account.order)
            if (state_of (ref) == std::string_view {"todo"})
            {
                mine.todo.push_back (ref);
                lines.push_back ({ref.date, left_of (ref)});
            }
        /* A line is only held against a voucher of its amount that is
         * within some days of it, so the others need not be looked at:
         * the account may have tens of thousands, and the lines that are
         * left are few and late. */
        std::unordered_set<int64_t> amounts;
        std::chrono::sys_days first {}, last {};
        for (const auto& line : lines)
        {
            auto day {std::chrono::sys_days {line.date}};
            if (amounts.empty () || day < first)
                first = day;
            if (amounts.empty () || day > last)
                last = day;
            amounts.insert (line.amount);
        }
        first -= std::chrono::days {matching.days};
        last += std::chrono::days {matching.days};
        std::vector<bank::Dated> vouchers;
        for (const auto& entry : entries_of (mine.book_account))
            if (auto day {std::chrono::sys_days {entry.date}};
                entry.amount != 0 && day >= first && day <= last &&
                amounts.contains (entry.amount) && !match_on (entry.trans, id))
            {
                mine.free.push_back (entry);
                vouchers.push_back ({entry.date, entry.amount});
            }
        auto paired {bank::pair_up (lines, vouchers, matching.days)};
        for (size_t i {0}; i < paired.size (); ++i)
            if (!paired[i].with.empty ())
                mine.paired.emplace (mine.todo[i].line, std::move (paired[i]));
    }

    /* Money that leaves one of the company's accounts and comes to
     * another: the lines that are no voucher yet. */
    for (auto one {with->accounts.begin ()}; one != with->accounts.end (); ++one)
        for (auto other {std::next (one)}; other != with->accounts.end (); ++other)
        {
            if (one->second.book_account == other->second.book_account)
                continue;
            auto unpaired {[&] (const Suggesting::OfAccount& account, int64_t way)
            {
                std::pair<std::vector<Ref>, std::vector<bank::Dated>> found;
                for (const auto& ref : account.todo)
                    if (auto paired {account.paired.find (ref.line)};
                        paired == account.paired.end () || !paired->second.own)
                    {
                        found.first.push_back (ref);
                        found.second.push_back ({ref.date, way * left_of (ref)});
                    }
                return found;
            }};
            auto [lines, days] = unpaired (one->second, 1);
            auto [others, other_days] = unpaired (other->second, -1);
            auto paired {bank::pair_up (days, other_days, matching.days)};
            for (size_t i {0}; i < paired.size (); ++i)
            {
                if (!paired[i].own)
                    continue;
                const auto& end {others[paired[i].with.front ()]};
                if (one->second.other_end.contains (lines[i].line) ||
                    other->second.other_end.contains (end.line))
                    continue;
                one->second.other_end.emplace (
                    lines[i].line, Suggesting::OfAccount::OtherEnd {end, paired[i].certain});
                other->second.other_end.emplace (
                    end.line, Suggesting::OfAccount::OtherEnd {lines[i], paired[i].certain});
            }
        }

    with->unpaid = invoicing.unpaid ();
    for (const auto& invoice : with->unpaid)
    {
        bank::OpenInvoice open;
        open.supplier = invoice.supplier;
        open.number = invoice.number;
        open.reference = invoice.reference;
        open.party = invoice.party;
        open.name = invoice.name;
        open.open = invoice.open;
        open.foreign = invoice.foreign;
        for (const auto& account : invoice.accounts)
            open.accounts.push_back (bank::account_key (account));
        with->open.push_back (std::move (open));
    }
    return with;
}

std::vector<BankSuggestion>
Bank::Impl::suggest (Suggesting& with, const Ref& ref) const
{
    std::vector<BankSuggestion> result;
    if (state_of (ref) != std::string_view {"todo"})
        return result;
    auto found {with.accounts.find (ref.of->account)};
    if (found == with.accounts.end ())
        return result;
    const auto& account {found->second};
    const auto& line {*ref.line};
    auto left {left_of (ref)};
    auto line_id {*ref.id + "-" + std::to_string (ref.number)};
    bool has_voucher {false};

    /* 1. A voucher that is there. */
    if (auto paired {account.paired.find (&line)}; paired != account.paired.end ())
        for (size_t i {0}; i < paired->second.with.size () && i < MOST_VOUCHERS; ++i)
        {
            auto trans {account.free[paired->second.with[i]].trans};
            BankSuggestion one;
            one.kind = "voucher";
            one.certain = i == 0 && paired->second.certain;
            one.match.how = "voucher";
            one.match.lines = {{line_id, money (left)}};
            one.match.voucher = id_of_trans (trans);
            one.voucher_label = gnc_se_trans_get_voucher (trans);
            one.voucher_date = date_of (trans);
            one.voucher_text = xaccTransGetDescription (trans);
            result.push_back (std::move (one));
            has_voucher = has_voucher || (i == 0 && paired->second.own);
        }

    /* 2 to 4. Invoices that are not paid: for all of the line, and for
     * each part that the bank says it is made up of. */
    auto pay {[&] (const bank::Paid& paid)
    {
        for (const auto& hit :
             bank::invoices_for (paid, with.open, LARGEST_ROUNDING, MOST_VOUCHERS))
        {
            bool supplier {with.unpaid[hit.invoices.front ()].supplier};
            BankPayment settles;
            for (auto at : hit.invoices)
                settles.parts.push_back ({with.unpaid[at].id, ""});
            NewPayment payment;
            payment.date = line.date;
            payment.account = account.book_account;
            payment.amount = money (supplier ? -paid.amount : paid.amount);
            payment.parts = settles.parts;
            auto worked {invoicing.work_out (payment)};
            if (!worked)
                continue;
            BankSuggestion one;
            one.kind = supplier ? "supplier-invoice" : "invoice";
            one.certain = hit.certain;
            one.match.how = "payment";
            one.match.lines = {{line_id, money (paid.amount)}};
            one.match.settles = std::move (settles);
            for (auto at : hit.invoices)
            {
                const auto& invoice {with.unpaid[at]};
                one.invoices.push_back ({invoice.id, invoice.supplier,
                                         invoice.number, invoice.name,
                                         invoice.currency, money (invoice.open),
                                         invoice.due});
            }
            for (auto [is, name] : {std::pair {hit.by_reference, "reference"},
                                    std::pair {hit.by_number, "number"},
                                    std::pair {hit.by_name, "name"},
                                    std::pair {hit.by_account, "account"},
                                    std::pair {hit.amount_agrees, "amount"}})
                if (is)
                    one.by.push_back (name);
            one.rounding = worked->rounding;
            one.exchange = worked->exchange;
            /* The same invoices are not said twice. */
            if (std::none_of (result.begin (), result.end (),
                              [&] (const BankSuggestion& other)
                              {
                                  return other.match.settles &&
                                         same_invoices (*other.match.settles,
                                                        *one.match.settles);
                              }))
                result.push_back (std::move (one));
        }
    }};
    if (!has_voucher)
    {
        pay ({left, line.text, line.reference, line.counterparty,
              line.counterparty_account});
        if (line.parts.size () >= 2)
            for (const auto& part : line.parts)
                if (part.amount != 0 && (part.amount < 0) == (left < 0) &&
                    std::abs (part.amount) <= std::abs (left))
                    pay ({part.amount, part.text, part.reference,
                          part.counterparty, part.counterparty_account});
    }

    auto text {bank::voucher_text (line.counterparty, line.text)};
    auto usable {[&] (const NewVoucher& entry)
                 { return books.ready (entry).has_value (); }};

    /* 5. The other end of a transfer between two of the company's
     * accounts. */
    if (auto end {account.other_end.find (&line)};
        !has_voucher && end != account.other_end.end ())
    {
        const auto& other {end->second.line};
        const auto& other_account {with.accounts.at (other.of->account)};
        BankSuggestion one;
        one.kind = "transfer";
        one.certain = end->second.certain;
        one.other_line = *other.id + "-" + std::to_string (other.number);
        one.other_bank_account = other_account.name;
        one.match.how = "entered";
        one.match.lines = {{line_id, money (left)},
                           {one.other_line, money (left_of (other))}};
        NewVoucher entry;
        entry.date = std::min (line.date, other.line->date);
        entry.text = text;
        entry.lines.push_back (line_on (account.book_account, left));
        entry.lines.push_back (line_on (other_account.book_account, -left));
        if (usable (entry))
        {
            one.match.entry = std::move (entry);
            result.push_back (std::move (one));
        }
    }

    /* 6. As lines like it were entered before. */
    const auto& key {text_key (line)};
    if (auto like {key.empty () ? by_text.end () : by_text.find (key)};
        !has_voucher && like != by_text.end ())
    {
        /* The newest first. */
        std::vector<std::pair<const std::string*, const HeldMatch*>> earlier;
        for (auto id : like->second)
            earlier.emplace_back (id, &held.matches.at (*id));
        std::sort (earlier.begin (), earlier.end (),
                   [] (const auto& a, const auto& b)
                   {
                       return std::tie (b.second->made, *b.first) <
                              std::tie (a.second->made, *a.first);
                   });
        struct Model
        {
            std::vector<bank::Share> shares;
            int64_t was;
            std::string series;
            int times;
        };
        /* By the accounts and which way each was entered: in the order
         * that they were first seen, which is the newest first. */
        std::vector<std::pair<std::string, Model>> ways;
        int looked_at {0};
        auto currency {gnc_se_book_get_setting (books.engine_book (), "currency")};
        auto bank_account {books.account_with_id (account.book_account)};
        for (const auto& [id, match] : earlier)
        {
            if (looked_at == matching.history)
                break;
            auto was {match->kept.lines.front ().amount};
            auto trans {books.transaction_with_id (match->voucher)};
            if (!trans || (was < 0) != (left < 0))
                continue;
            std::vector<bank::Share> shares;
            int64_t on_bank {0};
            bool plain {true};
            for (auto node {xaccTransGetSplitList (trans)}; node; node = node->next)
            {
                auto split {GNC_SPLIT (node->data)};
                auto of {xaccSplitGetAccount (split)};
                auto in {of ? gnc_commodity_get_mnemonic (xaccAccountGetCommodity (of))
                            : nullptr};
                plain = plain && in && currency == in;
                if (of == bank_account)
                    on_bank += minor_value (split);
                else if (of)
                    shares.push_back ({id_text (xaccAccountGetGUID (of)),
                                       minor_value (split), ""});
            }
            /* One that the line was all of, in the company's currency. */
            if (!plain || on_bank != was || shares.empty ())
                continue;
            ++looked_at;
            auto way {bank::way_of (shares)};
            auto seen {std::ranges::find (ways, way,
                                          &std::pair<std::string, Model>::first)};
            if (seen == ways.end ())
                ways.push_back ({way, {std::move (shares), was,
                                       gnc_se_trans_get_series (trans), 1}});
            else
                ++seen->second.times;
        }
        /* The way that was the most usual, and of them the newest. */
        auto best {std::max_element (ways.begin (), ways.end (),
                                     [] (const auto& a, const auto& b)
                                     { return a.second.times < b.second.times; })};
        if (best != ways.end ())
            if (auto shares {bank::scaled (best->second.shares, best->second.was,
                                           left)})
            {
                BankSuggestion one;
                one.kind = "history";
                one.times = best->second.times;
                one.of = looked_at;
                one.certain = one.times >= matching.certain_after &&
                              one.times == one.of;
                one.match.how = "entered";
                one.match.lines = {{line_id, money (left)}};
                NewVoucher entry;
                entry.date = line.date;
                entry.text = text;
                entry.series = best->second.series;
                entry.lines.push_back (line_on (account.book_account, left));
                for (const auto& share : *shares)
                    entry.lines.push_back (line_on (share.account, share.amount));
                if (usable (entry))
                {
                    one.match.entry = std::move (entry);
                    result.push_back (std::move (one));
                }
            }
    }

    if (result.size () > MOST_SUGGESTIONS)
        result.resize (MOST_SUGGESTIONS);
    return result;
}

/* --- Doing it ---------------------------------------------------------- */

Result<BankMatch>
Bank::match (const std::string& id) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto found {m->held.matches.find (id)};
    if (found == m->held.matches.end ())
        return refused ("bank-match.not-found",
                        "Nothing has been done with a line by that name.");
    return m->told (id, found->second);
}

Result<BankMatch>
Bank::create_match (const NewBankMatch& wanted)
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    const auto& how {wanted.how};
    bool voucher {how == "voucher"}, entered {how == "entered"},
        payment {how == "payment"}, struck {how == "struck"};
    if (!voucher && !entered && !payment && !struck)
        return refused ("request.invalid",
                        "voucher, entered, payment or struck is expected.", "how");
    for (auto [given, is, field] :
         {std::tuple {!wanted.voucher.empty (), voucher, "voucher"},
          std::tuple {wanted.entry.has_value (), entered, "entry"},
          std::tuple {wanted.settles.has_value (), payment, "settles"},
          std::tuple {!wanted.reason.empty (), struck, "reason"}})
        if (given != is && (given || field != std::string_view {"reason"}))
            return refused ("request.invalid",
                            is ? "It is needed for this." : "It does not go with this.",
                            field);
    if (wanted.lines.empty () || wanted.lines.size () > MOST_LINES)
        return refused ("request.invalid", "From 1 to 100 lines are expected.",
                        "lines");
    if (struck && wanted.lines.size () != 1)
        return refused ("request.invalid", "One line is struck out at a time.",
                        "lines");

    /* The lines, and what they come to on each account of the books. */
    KeptBankMatch kept;
    kept.how = how;
    std::vector<std::pair<std::string, int64_t>> needed; /* By account. */
    std::vector<std::string> bank_accounts;
    std::string first_date;
    int64_t total {0};
    for (size_t i {0}; i < wanted.lines.size (); ++i)
    {
        const auto& line {wanted.lines[i]};
        auto at {[i] (const char* field)
                 { return "lines[" + std::to_string (i) + "]." + field; }};
        auto ref {m->line_with_id (line.line)};
        if (!ref)
            return refused ("bank-line.not-found", "There is no such line.",
                            at ("line"));
        for (const auto& other : kept.lines)
            if (other.line == line.line)
                return refused ("request.invalid", "The line is there twice.",
                                at ("line"));
        auto left {m->left_of (*ref)};
        if (left == 0)
            return refused ("bank.line-done",
                            "Nothing is left to do with the line.", at ("line"));
        auto amount {left};
        if (!line.amount.empty ())
        {
            auto text {line.amount};
            if (auto wrong {tidy_number (text, 2, 2, at ("amount"))})
                return std::unexpected (*wrong);
            amount = from_money (text);
            if (amount == 0 || (amount < 0) != (left < 0) ||
                std::abs (amount) > std::abs (left))
                return refused ("bank.amount-too-large",
                                "It is more than is left of the line, or the "
                                "other way.", at ("amount"));
        }
        if (struck && amount != left)
            return refused ("bank.amount-too-large",
                            "All that is left of a line is struck out.",
                            at ("amount"));
        kept.lines.push_back ({line.line, amount});
        total = bank::added (total, amount);
        if (first_date.empty () || ref->line->date < first_date)
            first_date = ref->line->date;
        const auto& bank_account {ref->of->account};
        auto of {m->held.accounts.find (bank_account)};
        if (of == m->held.accounts.end ())
            return refused ("bank-account.not-found",
                            "There is no such bank account.", at ("line"));
        if (std::ranges::find (bank_accounts, bank_account) == bank_accounts.end ())
            bank_accounts.push_back (bank_account);
        const auto& account {of->second.kept.account};
        auto sum {std::ranges::find (needed, account,
                                     &std::pair<std::string, int64_t>::first)};
        if (sum == needed.end ())
            needed.emplace_back (account, amount);
        else
            sum->second = bank::added (sum->second, amount);
    }
    /* What the lines come to on an account, and what a voucher does. */
    auto differs {[&] (const std::function<int64_t (const std::string&)>& puts,
                       const char* field) -> std::optional<Error>
    {
        for (const auto& [account, amount] : needed)
            if (auto there {puts (account)}; there != amount)
            {
                auto of {m->books.account_with_id (account)};
                return Error {"bank.amount-differs",
                              "The lines come to " + money (amount) + " on " +
                                  (of ? xaccAccountGetCode (of) : "the account") +
                                  " and the voucher to " + money (there) + ".",
                              field};
            }
        return std::nullopt;
    }};

    auto book {m->books.engine_book ()};
    Transaction* there {nullptr};
    std::unique_ptr<Books::Ready> entry;
    std::unique_ptr<Invoicing::ReadyPayment> settles;
    std::string event;
    auto names {m->named (kept.lines)};
    if (voucher)
    {
        there = m->books.transaction_with_id (wanted.voucher);
        if (!there)
            return refused ("voucher.not-found", "There is no such voucher.",
                            "voucher");
        if (xaccTransGetVoidStatus (there))
            return refused ("voucher.voided", "The voucher is voided.", "voucher");
        for (const auto& bank_account : bank_accounts)
            if (m->match_on (wanted.voucher, bank_account))
                return refused ("bank.voucher-matched",
                                "A line of the bank account is held against the "
                                "voucher already.", "voucher");
        if (auto wrong {differs ([&] (const std::string& account)
                                 { return m->amount_on (there, account); },
                                 "voucher")})
            return std::unexpected (*wrong);
        /* Translators: the lines, as the numbers of their statements and
         * of themselves ("3/12, 3/13"), and what they come to. */
        event = said (_("Bank lines were held against a voucher: %s, %s."), names,
                      money (total));
    }
    else if (entered)
    {
        auto voucher_wanted {*wanted.entry};
        if (voucher_wanted.date.empty ())
            voucher_wanted.date = first_date;
        auto ready {m->books.ready (voucher_wanted)};
        if (!ready)
        {
            auto error {ready.error ()};
            error.field = with_prefix ("entry", error.field);
            return std::unexpected (error);
        }
        if (auto wrong {differs (
                [&] (const std::string& account)
                {
                    int64_t sum {0};
                    for (const auto& line : voucher_wanted.lines)
                        if (line.account == account)
                            sum = bank::added (sum, from_money (line.amount));
                    return sum;
                },
                "entry")})
            return std::unexpected (*wrong);
        entry = std::move (*ready);
        /* Translators: as above. */
        event = said (_("A voucher was entered for bank lines: %s, %s."), names,
                      money (total));
    }
    else if (payment)
    {
        if (bank_accounts.size () != 1)
            return refused ("bank.several-accounts",
                            "A payment is of one bank account.", "lines");
        NewPayment made;
        made.date = first_date;
        made.account = needed.front ().first;
        made.parts = wanted.settles->parts;
        made.charge = wanted.settles->charge;
        made.interest = wanted.settles->interest;
        made.fee = wanted.settles->fee;
        made.note = wanted.settles->note;
        /* What is paid to a supplier is said as more than nothing. */
        bool supplier {!made.parts.empty () &&
                       m->invoicing.bill (made.parts.front ().invoice).has_value ()};
        made.amount = money (supplier ? -total : total);
        auto ready {m->invoicing.ready (made)};
        if (!ready)
        {
            auto error {ready.error ()};
            error.field = error.field == "amount" || error.field == "date" ||
                                  error.field == "account"
                              ? "lines" : with_prefix ("settles", error.field);
            return std::unexpected (error);
        }
        if (auto wrong {differs (
                [&] (const std::string& account)
                {
                    int64_t sum {0};
                    for (const auto& line : (*ready)->told.lines)
                        if (line.account == account)
                            sum = bank::added (sum, from_money (line.amount));
                    return sum;
                },
                "settles")})
            return std::unexpected (*wrong);
        settles = std::move (*ready);
        /* Translators: as above. */
        event = said (_("A payment of invoices was entered for bank lines: %s, "
                        "%s."), names, money (total));
    }
    else
    {
        kept.reason = one_line (wanted.reason);
        if (kept.reason.empty ())
            return refused ("bank.reason-missing",
                            "Why the line is struck out has to be said.", "reason");
        /* Translators: the line, as the numbers of its statement and of
         * itself ("3/12"), its amount, and why. */
        event = said (_("A bank line was struck out: %s, %s. Reason: %s"), names,
                      money (total), kept.reason);
    }

    std::string made;
    auto done {m->books.command ([&] () -> Result<void> {
        auto halfway {[] (const char* what)
                      { return refused ("bank.failed", what); }};
        const Transaction* trans {there};
        if (entry)
        {
            trans = m->books.enter (*entry);
            if (!trans)
                return halfway ("The voucher was not entered.");
        }
        else if (settles)
        {
            kept.payment = m->invoicing.enter (*settles);
            auto record {kept.payment.empty ()
                             ? nullptr : m->records ().record (kept.payment)};
            trans = record ? m->books.transaction_with_id (record->trans) : nullptr;
            if (!trans)
                return halfway ("The payment was not entered.");
        }
        GncSeRecord record;
        record.kind = bank_kinds::match;
        record.body = to_kept (kept);
        made = gnc_se_record_seal (book, record, nullptr, event, trans);
        if (made.empty ())
            return halfway ("It was not kept.");
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return match (made);
}

Result<void>
Bank::delete_match (const std::string& id, const std::string& etag)
{
    auto before {match (id)};
    if (!before)
        return std::unexpected (before.error ());
    if (before->etag != etag)
        return refused ("conflict", "It has been changed by someone else.");
    const auto& kept {m->held.matches.at (id).kept};
    int64_t total {0};
    for (const auto& line : kept.lines)
        total = bank::added (total, line.amount);
    /* Translators: the lines, as the numbers of their statements and of
     * themselves ("3/12, 3/13"), and what they come to. */
    auto event {said (_("What was done with bank lines was taken back: %s, %s."),
                      m->named (kept.lines), money (total))};
    return m->books.command ([&] () -> Result<void> {
        if (!gnc_se_record_withdraw (m->books.engine_book (), id, event))
            return refused ("bank.failed", "It was not taken back.");
        return {};
    });
}

/* --- What the vouchers have to do with it ------------------------------ */

std::optional<Error>
Bank::Impl::kept_voucher (const std::string& id, const NewVoucher* wanted) const
{
    auto found {of_voucher.find (id)};
    if (found == of_voucher.end ())
        return std::nullopt;
    if (!wanted)
        return Error {"voucher.matched",
                      "A line of a bank statement is held against the voucher. "
                      "Take that back first.", ""};
    std::map<std::string, int64_t> needed;
    for (const auto& one : found->second)
        for (const auto& taken : one.match->kept.lines)
            if (auto ref {line_with_id (taken.line)})
                if (auto account {held.accounts.find (ref->of->account)};
                    account != held.accounts.end ())
                {
                    auto& sum {needed[account->second.kept.account]};
                    sum = bank::added (sum, taken.amount);
                }
    for (const auto& [account, amount] : needed)
    {
        int64_t sum {0};
        for (const auto& line : wanted->lines)
            if (line.account == account)
                sum = bank::added (sum, from_money (line.amount));
        if (sum != amount)
            return Error {"voucher.matched",
                          "A line of a bank statement is held against the "
                          "voucher, which has to put " + money (amount) +
                              " on the bank account as before. Take that back "
                              "first.", ""};
    }
    return std::nullopt;
}

std::optional<Error>
Bank::keeps_voucher (const std::string& id, const NewVoucher* wanted) const
{
    m->refresh ();
    return m->kept_voucher (id, wanted);
}

std::vector<std::string>
Bank::lines_of_voucher (const std::string& id) const
{
    m->refresh ();
    std::vector<std::string> lines;
    if (auto found {m->of_voucher.find (id)}; found != m->of_voucher.end ())
        for (const auto& one : found->second)
            for (const auto& taken : one.match->kept.lines)
                lines.push_back (taken.line);
    return lines;
}

/* --- The bank and the books -------------------------------------------- */

Result<BankReconciliation>
Bank::reconciliation (const std::string& account, const std::string& date,
                      size_t most) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto found {m->held.accounts.find (account)};
    if (found == m->held.accounts.end ())
        return refused ("bank-account.not-found", "There is no such bank account.");
    const auto& kept {found->second.kept};
    static const std::vector<Impl::Ref> none;
    auto has {m->of_account.find (account)};
    const auto& order {has == m->of_account.end () ? none : has->second.order};

    std::optional<bank::Date> day;
    if (!date.empty ())
    {
        if (!(day = bank_day (date)))
            return refused ("request.invalid", "It is not a date.", "date");
    }
    else if (!order.empty ())
        day = order.back ().date;
    else
        day = today ();

    BankReconciliation result;
    result.bank_account = account;
    result.name = kept.name;
    if (auto of {m->books.account_with_id (kept.account)})
    {
        result.account_number = xaccAccountGetCode (of);
        /* Under the name it had that day (design 19). */
        result.account_name = gnc_se_account_name_at (of, bank::format_date (*day));
    }
    result.date = bank::format_date (*day);
    result.currency = gnc_se_book_get_setting (m->books.engine_book (), "currency");
    auto in_books {m->books.balance_on (kept.account, result.date)};
    result.book_balance = money (in_books);
    /* Nothing is known of the bank before its first line. */
    if (order.empty () || *day < order.front ().date)
        return result;

    /* The vouchers on the account, and the match that each has here. Its
     * day is known from that: only for a voucher that is not on the account
     * any more, or is voided, are the books asked. */
    auto entries {m->entries_of (kept.account)};
    std::vector<const Impl::MatchOf*> held_against (entries.size (), nullptr);
    std::unordered_map<const Impl::HeldMatch*, bank::Date> day_of_voucher;
    day_of_voucher.reserve (entries.size ());
    for (size_t i {0}; i < entries.size (); ++i)
        if ((held_against[i] = m->match_on (entries[i].trans, account)))
            day_of_voucher.emplace (held_against[i]->match, entries[i].date);

    /* The lines, and what has been done with them. */
    std::vector<bank::ReconciledLine> lines;
    lines.reserve (order.size ());
    std::vector<bank::ReconciledMatch> matches;
    std::unordered_map<const Impl::HeldMatch*, size_t> place;
    place.reserve (order.size ());
    for (const auto& ref : order)
    {
        auto& line {lines.emplace_back ()};
        line.date = ref.date;
        line.amount = ref.line->amount;
        line.balance = ref.line->balance;
        auto done {m->of_line.find (ref.line)};
        if (done == m->of_line.end ())
            continue;
        for (const auto& taken : done->second.taken)
        {
            auto [at, fresh] = place.try_emplace (taken.of, matches.size ());
            if (fresh)
            {
                auto& match {matches.emplace_back ()};
                if (auto known {day_of_voucher.find (taken.of)};
                    known != day_of_voucher.end ())
                    match.voucher = known->second;
                else if (auto trans {taken.of->voucher.empty ()
                                         ? nullptr
                                         : m->books.transaction_with_id (taken.of->voucher)})
                    match.voucher = m->books.day_of (trans);
            }
            matches[at->second].lines.push_back (ref.date);
            line.taken.push_back ({at->second, taken.amount});
        }
    }
    std::vector<bank::ReconciledVoucher> vouchers;
    vouchers.reserve (entries.size ());
    for (size_t i {0}; i < entries.size (); ++i)
    {
        const auto& entry {entries[i]};
        auto& voucher {vouchers.emplace_back ()};
        voucher.date = entry.date;
        voucher.amount = entry.amount;
        if (entry.date < order.front ().date || entry.date > *day)
            continue;
        if (held_against[i])
            if (auto at {place.find (held_against[i]->match)}; at != place.end ())
                voucher.match = at->second;
    }
    auto reconciled {bank::reconcile (lines, matches, vouchers, *day)};

    result.first_date = bank::format_date (*reconciled.first);
    if (reconciled.bank_date)
        result.bank_date = bank::format_date (*reconciled.bank_date);
    for (const auto& left : reconciled.bank_only)
    {
        if (result.bank_only.size () == most)
            break;
        const auto& ref {order[left.line]};
        ReconciliationItem item;
        item.date = ref.line->date;
        item.amount = money (left.amount);
        item.text = bank::voucher_text (ref.line->counterparty, ref.line->text);
        item.line = *ref.id + "-" + std::to_string (ref.number);
        auto done {m->of_line.find (ref.line)};
        item.state = done == m->of_line.end () ? "todo"
            : done->second.struck ? "struck"
            : done->second.sum == ref.line->amount ? "later" : "todo";
        result.bank_only.push_back (std::move (item));
    }
    result.bank_only_count = static_cast<int> (reconciled.bank_only.size ());
    result.bank_only_sum = money (reconciled.bank_only_sum);
    for (auto at : reconciled.book_only)
    {
        if (result.book_only.size () == most)
            break;
        const auto& entry {entries[at]};
        ReconciliationItem item;
        item.date = date_of (entry.trans);
        item.amount = money (entry.amount);
        item.text = xaccTransGetDescription (entry.trans);
        item.voucher = id_of_trans (entry.trans);
        item.voucher_label = gnc_se_trans_get_voucher (entry.trans);
        item.later = m->match_on (item.voucher, account) != nullptr;
        result.book_only.push_back (std::move (item));
    }
    std::stable_sort (result.book_only.begin (), result.book_only.end (),
                      [] (const ReconciliationItem& a, const ReconciliationItem& b)
                      { return a.date < b.date; });
    result.book_only_count = static_cast<int> (reconciled.book_only.size ());
    result.book_only_sum = money (reconciled.book_only_sum);
    if (reconciled.unread != 0)
        result.unread = money (reconciled.unread);
    if (!reconciled.bank_balance)
        return result;

    result.bank_balance = money (*reconciled.bank_balance);
    /* No amount here is the smallest number there is, so that each can have
     * its sign changed. */
    auto difference {bank::added (in_books, -*reconciled.bank_balance)};
    result.difference = money (difference);
    auto before {m->books.balance_on (kept.account,
                                      days_after (result.first_date, -1))};
    /* Less what has been found at the bank since: a voucher from before
     * the first line that a line is held against. */
    auto opening {bank::added (bank::added (before, -*reconciled.bank_opening),
                               -reconciled.early)};
    result.opening_difference = money (opening);
    auto explained {bank::added (
        bank::added (opening, reconciled.book_only_sum),
        -bank::added (reconciled.bank_only_sum, reconciled.unread))};
    result.unexplained = money (bank::added (difference, -explained));
    return result;
}

} // namespace gcse
