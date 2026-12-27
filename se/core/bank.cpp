// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file bank.cpp
 *  @brief The accounts at banks and the statements that are read in for
 *  them. See bank.hpp.
 *
 *  Design: docs/design/17-bank-import.md.
 */

#include "bank-impl.hpp"
#include "document-files.hpp"

#include <gnc-se-documents.hpp>
#include <gnc-se.h>

#include <algorithm>
#include <charconv>
#include <functional>

namespace gcse
{

namespace
{

/* So many lines are in one record. */
constexpr size_t LINES_IN_A_RECORD {500};
/* What files have called an account: so many are remembered. */
constexpr size_t MOST_NAMES {20};
constexpr int MOST_COLUMNS {64};
constexpr int MOST_ROWS {100000};
constexpr size_t FIRST_LINES {50};
constexpr int MOST_ON_A_PAGE {1000};

std::optional<bank::Date>
day_of (const std::string& text)
{
    if (text.size () != 10 || text[4] != '-' || text[7] != '-')
        return std::nullopt;
    int year {0};
    unsigned month {0}, day {0};
    auto read {[&] (size_t from, size_t count, auto& into)
               {
                   auto first {text.data () + from};
                   auto [end, wrong] = std::from_chars (first, first + count, into);
                   return wrong == std::errc {} && end == first + count;
               }};
    if (!read (0, 4, year) || !read (5, 2, month) || !read (8, 2, day))
        return std::nullopt;
    bank::Date date {std::chrono::year {year}, std::chrono::month {month},
                     std::chrono::day {day}};
    return date.ok () ? std::optional {date} : std::nullopt;
}

/* The columns as a client says them, and as the reader has them. */
bank::Layout
to_layout (const BankLayout& told)
{
    bank::Layout layout;
    layout.header_row = told.header_row - 1;
    layout.first_row = told.first_row > 0 ? told.first_row - 1
                                          : std::max (told.header_row, 0);
    layout.date = told.date - 1;
    layout.value_date = told.value_date - 1;
    for (auto one : told.text)
        layout.text.push_back (one - 1);
    layout.counterparty = told.counterparty - 1;
    layout.reference = told.reference - 1;
    layout.bank_id = told.bank_id - 1;
    layout.amount = told.amount - 1;
    layout.paid_in = told.paid_in - 1;
    layout.paid_out = told.paid_out - 1;
    layout.balance = told.balance - 1;
    layout.currency = told.currency - 1;
    layout.account = told.account - 1;
    layout.clearing = told.clearing - 1;
    layout.decimal = told.decimal.empty () ? '\0' : told.decimal[0];
    layout.date_order = told.date_order;
    layout.negate = told.negate;
    return layout;
}

BankLayout
from_layout (const bank::Layout& layout)
{
    BankLayout told;
    told.header_row = layout.header_row + 1;
    told.first_row = layout.first_row + 1;
    told.date = layout.date + 1;
    told.value_date = layout.value_date + 1;
    for (auto one : layout.text)
        told.text.push_back (one + 1);
    told.counterparty = layout.counterparty + 1;
    told.reference = layout.reference + 1;
    told.bank_id = layout.bank_id + 1;
    told.amount = layout.amount + 1;
    told.paid_in = layout.paid_in + 1;
    told.paid_out = layout.paid_out + 1;
    told.balance = layout.balance + 1;
    told.currency = layout.currency + 1;
    told.account = layout.account + 1;
    told.clearing = layout.clearing + 1;
    if (layout.decimal)
        told.decimal = std::string (1, layout.decimal);
    told.date_order = layout.date_order;
    told.negate = layout.negate;
    return told;
}

std::optional<Error>
wrong_layout (const BankLayout& layout)
{
    auto wrong {[] (const char* what, const char* at)
                { return Error {"bank.layout-invalid", what,
                                std::string {"layout."} + at}; }};
    for (auto [row, at] : {std::pair {layout.header_row, "header_row"},
                           std::pair {layout.first_row, "first_row"}})
        if (row < 0 || row > MOST_ROWS)
            return wrong ("There is no such row.", at);
    for (auto [column, at] :
         {std::pair {layout.date, "date"},
          std::pair {layout.value_date, "value_date"},
          std::pair {layout.counterparty, "counterparty"},
          std::pair {layout.reference, "reference"},
          std::pair {layout.bank_id, "bank_id"},
          std::pair {layout.amount, "amount"},
          std::pair {layout.paid_in, "paid_in"},
          std::pair {layout.paid_out, "paid_out"},
          std::pair {layout.balance, "balance"},
          std::pair {layout.currency, "currency"},
          std::pair {layout.account, "account"},
          std::pair {layout.clearing, "clearing"}})
        if (column < 0 || column > MOST_COLUMNS)
            return wrong ("There is no such column.", at);
    if (layout.text.size () > static_cast<size_t> (MOST_COLUMNS))
        return wrong ("There are too many columns of text.", "text");
    for (auto column : layout.text)
        if (column < 1 || column > MOST_COLUMNS)
            return wrong ("There is no such column.", "text");
    if (layout.date == 0)
        return wrong ("A column has to hold the day.", "date");
    if (layout.amount == 0 && layout.paid_in == 0 && layout.paid_out == 0)
        return wrong ("A column has to hold the amount.", "amount");
    if (!layout.decimal.empty () && layout.decimal != "," &&
        layout.decimal != ".")
        return wrong ("The decimal sign is a comma or a point.", "decimal");
    if (!layout.date_order.empty () && layout.date_order != "ymd" &&
        layout.date_order != "dmy" && layout.date_order != "mdy")
        return wrong ("The order of a day is ymd, dmy or mdy.", "date_order");
    return std::nullopt;
}

const char*
weight_name (bank::Weight weight)
{
    switch (weight)
    {
    case bank::Weight::STOPS:
        return "stops";
    case bank::Weight::CONFIRM:
        return "confirm";
    default:
        return "remark";
    }
}

/* A text that can be kept and read again: what is no text in it is made
 * blank. Before anything is planned, so that a line is known again by what
 * was kept of it. */
void
tidy (std::string& text)
{
    if (!g_utf8_validate (text.data (), static_cast<gssize> (text.size ()), nullptr))
    {
        auto valid {g_utf8_make_valid (text.data (),
                                       static_cast<gssize> (text.size ()))};
        text = valid;
        g_free (valid);
    }
    for (size_t i {0}; i < text.size (); ++i)
    {
        auto c {static_cast<unsigned char> (text[i])};
        if (c < 0x20 || c == 0x7f)
            text[i] = ' ';
        /* U+0080 to U+009F are control characters as well, in two bytes. */
        else if (c == 0xc2 && i + 1 < text.size () &&
                 static_cast<unsigned char> (text[i + 1]) < 0xa0)
        {
            text[i] = ' ';
            text.erase (i + 1, 1);
        }
    }
}

void
tidy (bank::File& file)
{
    for (auto& statement : file.statements)
    {
        tidy (statement.account);
        tidy (statement.currency);
        tidy (statement.id);
        for (auto& line : statement.lines)
        {
            for (auto text : {&line.text, &line.reference, &line.counterparty,
                              &line.counterparty_account, &line.bank_id})
                tidy (*text);
            for (auto& part : line.parts)
                for (auto text : {&part.text, &part.reference,
                                  &part.counterparty,
                                  &part.counterparty_account, &part.bank_id})
                    tidy (*text);
        }
    }
    for (auto& finding : file.findings)
        tidy (finding.detail);
    for (auto& row : file.preview.rows)
        for (auto& cell : row)
            tidy (cell.text);
}

KeptBankLine
kept_line (const bank::Line& line)
{
    KeptBankLine kept;
    kept.date = bank::format_date (line.date);
    if (line.value_date)
        kept.value_date = bank::format_date (*line.value_date);
    kept.amount = line.amount;
    kept.text = line.text;
    kept.reference = line.reference;
    kept.counterparty = line.counterparty;
    kept.counterparty_account = line.counterparty_account;
    kept.bank_id = line.bank_id;
    kept.balance = line.balance;
    for (const auto& part : line.parts)
        kept.parts.push_back ({part.amount, part.reference, part.text,
                               part.counterparty, part.counterparty_account,
                               part.bank_id});
    kept.row = line.row;
    return kept;
}

/* What a line says, but for where it is. */
BankLine
told_line (const KeptBankLine& line)
{
    BankLine told;
    told.date = line.date;
    told.value_date = line.value_date;
    told.amount = money (line.amount);
    told.text = line.text;
    told.reference = line.reference;
    told.counterparty = line.counterparty;
    told.counterparty_account = line.counterparty_account;
    told.bank_id = line.bank_id;
    if (line.balance)
        told.balance = money (*line.balance);
    for (const auto& part : line.parts)
        told.parts.push_back ({money (part.amount), part.reference, part.text,
                               part.counterparty, part.counterparty_account,
                               part.bank_id});
    told.row = line.row;
    return told;
}

/* The first and the last day that a statement is of: what it says, or
 * else those of its lines. */
std::optional<std::pair<bank::Date, bank::Date>>
period_of (const bank::Statement& statement)
{
    auto from {statement.from}, to {statement.to};
    for (const auto& line : statement.lines)
    {
        if (!statement.from && (!from || line.date < *from))
            from = line.date;
        if (!statement.to && (!to || line.date > *to))
            to = line.date;
    }
    if (!from || !to)
        return std::nullopt;
    return std::pair {*from, *to};
}

/* A checksum of one thing after the other. */
class Digest
{
public:
    Digest () : m_sum {g_checksum_new (G_CHECKSUM_SHA256)} {}
    ~Digest () { g_checksum_free (m_sum); }
    Digest (const Digest&) = delete;
    Digest& operator= (const Digest&) = delete;

    void add (std::string_view text)
    {
        auto size {std::to_string (text.size ()) + ":"};
        g_checksum_update (m_sum, reinterpret_cast<const guchar*> (size.data ()),
                           static_cast<gssize> (size.size ()));
        g_checksum_update (m_sum, reinterpret_cast<const guchar*> (text.data ()),
                           static_cast<gssize> (text.size ()));
    }
    void add (int64_t number) { add (std::to_string (number)); }

    std::string etag () const
    {
        return std::string {g_checksum_get_string (m_sum)}.substr (0, 20);
    }

private:
    GChecksum* m_sum;
};

std::string
sha256_of (std::string_view bytes)
{
    auto hex {g_compute_checksum_for_data (
        G_CHECKSUM_SHA256, reinterpret_cast<const guchar*> (bytes.data ()),
        bytes.size ())};
    std::string result {hex};
    g_free (hex);
    return result;
}

/* @a field: where a request names it, if it is not the address that does. */
std::unexpected<Error>
no_account (const char* field = "")
{
    return refused ("bank-account.not-found", "There is no such bank account.",
                    field);
}

std::unexpected<Error>
no_statement (const char* field = "")
{
    return refused ("bank-statement.not-found",
                    "There is no such bank statement.", field);
}

} // namespace

/* --- What is remembered ----------------------------------------------- */

int
Bank::Impl::Held::take (const GncSeRecord& record)
{
    auto unreadable {[&] { g_warning ("A record of the bank import, %s, cannot "
                                      "be read.", record.id.c_str ()); }};
    if (record.kind == bank_kinds::account)
    {
        auto read {from_kept<KeptBankAccount> (record.body)};
        if (!read)
        {
            unreadable ();
            read.emplace ();
        }
        accounts[record.id] = {std::move (*read),
                               checksum_of (record.id + record.body, 20)};
        return NOTHING;
    }
    if (record.kind == bank_kinds::statement)
    {
        auto read {from_kept<KeptBankStatement> (record.body)};
        if (!read)
        {
            unreadable ();
            read.emplace ();
        }
        statements[record.id] = {std::move (*read), record.owner, record.number,
                                 record.made, record.made_by};
        return LINES;
    }
    if (record.kind == bank_kinds::lines)
    {
        auto read {from_kept<KeptBankLines> (record.body)};
        if (!read)
        {
            unreadable ();
            read.emplace ();
        }
        lines[record.id] = {record.owner, std::move (*read)};
        return LINES;
    }
    if (record.kind == bank_kinds::match)
    {
        auto read {from_kept<KeptBankMatch> (record.body)};
        if (!read)
        {
            unreadable ();
            read.emplace ();
        }
        matches[record.id] = {std::move (*read), record.trans, record.made,
                              record.made_by};
        return MATCHES;
    }
    return NOTHING;
}

int
Bank::Impl::Held::forget (const std::string& id)
{
    accounts.erase (id);
    return (statements.erase (id) + lines.erase (id) > 0 ? LINES : NOTHING) |
           (matches.erase (id) > 0 ? MATCHES : NOTHING);
}

Bank::Impl::Impl (Books& of, Invoicing& with) : books {of}, invoicing {with}
{
    /* The records of a book are told of to one who asks: the invoicing,
     * which passes it on. */
    invoicing.listen ([this] (bool all, const std::vector<std::string>& ids)
                      { changed (all, ids); });
    /* A payment whose voucher a line is held against is not taken away. */
    invoicing.guard_vouchers ([this] (const std::string& voucher)
                              {
                                  refresh ();
                                  return kept_voucher (voucher, nullptr);
                              });
}

const GncSeRecordStore&
Bank::Impl::records () const
{
    return gnc_se_book_get_records (books.engine_book ());
}

void
Bank::Impl::changed (bool all, const std::vector<std::string>& ids) const
{
    if (all)
    {
        held = {};
        lines_changed = true;
        matches_changed = true;
    }
    for (const auto& id : ids)
    {
        /* What is worked out from the matches follows one that comes or
         * goes, as long as it is up to date: a company has many, and one
         * more is made with every line that is done. What is worked out
         * points into what is held, so the old one is taken out first. */
        bool follows {!lines_changed && !matches_changed};
        if (follows)
            if (auto was {held.matches.find (id)}; was != held.matches.end ())
                place_match (was->first, was->second, false);
        int what {held.forget (id)};
        if (auto record {records ().record (id)})
            what |= held.take (*record);
        if (what & Held::LINES)
            lines_changed = true;
        if (!(what & Held::MATCHES))
            continue;
        if (!follows || lines_changed)
            matches_changed = true;
        else if (auto now {held.matches.find (id)}; now != held.matches.end ())
            place_match (now->first, now->second, true);
    }
}

void
Bank::Impl::refresh () const
{
    invoicing.look ();
    /* As for the invoices: in the tests what is remembered is held against
     * what is stored, every time. */
    bool checking {g_getenv ("GCSE_CHECK_REGISTERS") != nullptr};
    if (checking)
    {
        Held fresh;
        for (auto kind : {bank_kinds::account, bank_kinds::statement,
                          bank_kinds::lines, bank_kinds::match})
            for (auto record : records ().of_kind (kind))
                fresh.take (*record);
        if (!(fresh == held))
            g_error ("The bank statements that are remembered are not those "
                     "that are stored.");
    }
    if (lines_changed)
    {
        put_in_order ();
        matches_changed = true;
    }
    if (matches_changed)
        put_matches_in_order ();
    else if (checking)
    {
        /* And what has followed the matches one at a time is held against
         * what all of them give. */
        auto followed {matches_as_text ()};
        put_matches_in_order ();
        if (followed != matches_as_text ())
            g_error ("What is remembered of the matches of the bank "
                     "statements is not what they give.");
    }
}

void
Bank::Impl::put_in_order () const
{
    lines_changed = false;
    text_keys.clear ();
    of_account.clear ();
    order.clear ();
    parts_of.clear ();
    of_document.clear ();
    for (const auto& [id, part] : held.lines)
        parts_of[part.statement].push_back (&part);
    for (auto& [statement, parts] : parts_of)
        std::sort (parts.begin (), parts.end (),
                   [] (const HeldLines* a, const HeldLines* b)
                   { return a->kept.first < b->kept.first; });
    for (const auto& [id, statement] : held.statements)
    {
        auto& account {of_account[statement.account]};
        ++account.statements;
        if (!statement.kept.document.empty ())
            of_document[statement.kept.document] = id;
        auto from {day_of (statement.kept.from)}, to {day_of (statement.kept.to)};
        if (from && to)
            account.read.push_back ({*from, *to});
        auto parts {parts_of.find (id)};
        if (parts == parts_of.end ())
            continue;
        for (auto part : parts->second)
            for (size_t i {0}; i < part->kept.lines.size (); ++i)
            {
                const auto& line {part->kept.lines[i]};
                auto date {day_of (line.date)};
                if (!date)
                    continue; /* Not as we wrote it. */
                account.order.push_back (
                    {*date, statement.number,
                     part->kept.first + static_cast<int> (i), &id, &statement,
                     &line});
                ++account.keys[bank::line_key (line.date, line.amount,
                                               line.bank_id, line.text)];
            }
    }
    auto before {[] (const Ref& a, const Ref& b)
                 { return a.place () < b.place (); }};
    for (auto& [id, account] : of_account)
    {
        std::sort (account.order.begin (), account.order.end (), before);
        order.insert (order.end (), account.order.begin (), account.order.end ());
    }
    std::sort (order.begin (), order.end (), before);
}

const std::string&
Bank::Impl::text_key (const KeptBankLine& line) const
{
    auto [found, fresh] = text_keys.try_emplace (&line);
    if (fresh)
        found->second = bank::text_key (line.counterparty, line.text);
    return found->second;
}

void
Bank::Impl::put_matches_in_order () const
{
    matches_changed = false;
    of_line.clear ();
    of_voucher.clear ();
    of_transaction.clear ();
    by_text.clear ();
    accounts_of.clear ();
    /* Without a match, a line that has an amount is to be done. */
    for (auto& [id, account] : of_account)
    {
        account.todo = 0;
        for (const auto& ref : account.order)
            account.todo += state_of (ref) == std::string_view {"todo"};
    }
    for (const auto& [id, match] : held.matches)
        place_match (id, match, true);
}

void
Bank::Impl::place_match (const std::string& id, const HeldMatch& match,
                         bool there) const
{
    /* Every list is in the order of the ids, as when all the matches are
     * gone through. */
    if (!match.voucher.empty ())
    {
        auto& list {of_voucher[match.voucher]};
        auto at {std::lower_bound (list.begin (), list.end (), id,
                                   [] (const MatchOf& one, const std::string& id)
                                   { return *one.id < id; })};
        if (there)
            list.insert (at, {&id, &match});
        else if (at != list.end () && *at->id == id)
            list.erase (at);
        GncGUID identity;
        bool is_one {string_to_guid (match.voucher.c_str (), &identity) != 0};
        if (list.empty ())
        {
            of_voucher.erase (match.voucher);
            if (is_one)
                of_transaction.erase (identity);
        }
        else if (is_one)
            of_transaction[identity] = &list;
    }
    bool struck {match.kept.how == "struck"};
    const KeptBankLine* only {nullptr};
    std::vector<std::string> accounts;
    for (const auto& taken : match.kept.lines)
    {
        auto ref {line_with_id (taken.line)};
        if (!ref)
            continue; /* Not as we wrote it. */
        if (std::ranges::find (accounts, ref->of->account) == accounts.end ())
            accounts.push_back (ref->of->account);
        bool was_todo {state_of (*ref) == std::string_view {"todo"}};
        if (there)
        {
            auto& line {of_line[ref->line]};
            auto at {std::lower_bound (
                line.taken.begin (), line.taken.end (), id,
                [] (const OfLine::Taken& one, const std::string& id)
                { return *one.match < id; })};
            line.taken.insert (at, {&id, &match, taken.amount});
            line.sum += taken.amount;
            line.struck = line.struck || struck;
        }
        else if (auto found {of_line.find (ref->line)}; found != of_line.end ())
        {
            auto& line {found->second};
            auto at {std::find_if (line.taken.begin (), line.taken.end (),
                                   [&] (const OfLine::Taken& one)
                                   {
                                       return *one.match == id &&
                                           one.amount == taken.amount;
                                   })};
            if (at != line.taken.end ())
            {
                line.taken.erase (at);
                line.sum -= taken.amount;
            }
            line.struck = std::ranges::any_of (
                line.taken, [] (const OfLine::Taken& one)
                { return one.of->kept.how == "struck"; });
            if (line.taken.empty ())
                of_line.erase (found);
        }
        if (auto account {of_account.find (ref->of->account)};
            account != of_account.end ())
            account->second.todo +=
                (state_of (*ref) == std::string_view {"todo"}) - was_todo;
        only = ref->line;
    }
    if (there)
        accounts_of[&match] = std::move (accounts);
    else
        accounts_of.erase (&match);
    /* How a line was entered says how lines like it can be: when it
     * was one line, and all of it, as a voucher of its own. */
    if (only && match.kept.lines.size () == 1 && match.kept.payment.empty () &&
        !struck && match.kept.lines.front ().amount == only->amount)
        if (const auto& key {text_key (*only)}; !key.empty ())
        {
            auto& list {by_text[key]};
            auto at {std::lower_bound (list.begin (), list.end (), id,
                                       [] (const std::string* one,
                                           const std::string& id)
                                       { return *one < id; })};
            if (there)
                list.insert (at, &id);
            else if (at != list.end () && **at == id)
                list.erase (at);
            if (list.empty ())
                by_text.erase (key);
        }
}

std::string
Bank::Impl::matches_as_text () const
{
    std::string text;
    auto add {[&text] (std::string_view part) { text.append (part).push_back (' '); }};
    for (const auto& ref : order)
    {
        auto done {of_line.find (ref.line)};
        if (done == of_line.end ())
            continue;
        add (*ref.id);
        add (std::to_string (ref.number));
        add (std::to_string (done->second.sum));
        add (done->second.struck ? "struck" : "-");
        for (const auto& taken : done->second.taken)
        {
            add (*taken.match);
            add (taken.of == &held.matches.at (*taken.match) ? "=" : "?");
            add (std::to_string (taken.amount));
        }
        text.push_back ('\n');
    }
    add (std::to_string (of_line.size ()));
    text.push_back ('\n');
    add (std::to_string (of_transaction.size ()));
    for (const auto& [voucher, list] : of_voucher)
    {
        add (voucher);
        GncGUID identity;
        auto by_identity {string_to_guid (voucher.c_str (), &identity)
                              ? of_transaction.find (identity)
                              : of_transaction.end ()};
        add (by_identity != of_transaction.end () && by_identity->second == &list
                 ? "=" : "?");
        for (const auto& one : list)
        {
            add (*one.id);
            add (one.match == &held.matches.at (*one.id) ? "=" : "?");
        }
        text.push_back ('\n');
    }
    for (const auto& [key, list] : by_text)
    {
        add (key);
        for (auto one : list)
            add (*one);
        text.push_back ('\n');
    }
    for (const auto& [id, match] : held.matches)
    {
        add (id);
        if (auto accounts {accounts_of.find (&match)}; accounts != accounts_of.end ())
            for (const auto& one : accounts->second)
                add (one);
        else
            add ("?");
        text.push_back ('\n');
    }
    add (std::to_string (accounts_of.size ()));
    for (const auto& [id, account] : of_account)
    {
        add (id);
        add (std::to_string (account.todo));
    }
    return text;
}

int64_t
Bank::Impl::left_of (const Ref& ref) const
{
    auto done {of_line.find (ref.line)};
    if (done == of_line.end ())
        return ref.line->amount;
    return done->second.struck ? 0 : ref.line->amount - done->second.sum;
}

const char*
Bank::Impl::state_of (const Ref& ref) const
{
    auto done {of_line.find (ref.line)};
    if (done == of_line.end ())
        return ref.line->amount == 0 ? "done" : "todo";
    if (done->second.struck)
        return "struck";
    return ref.line->amount == done->second.sum ? "done" : "todo";
}

std::optional<bank::Date>
bank_day (const std::string& text)
{
    return day_of (text);
}

/* --- As it is told ---------------------------------------------------- */

BankAccount
Bank::Impl::told (const std::string& id, const HeldAccount& account) const
{
    BankAccount result;
    static_cast<BankAccountContent&> (result) = account.kept;
    result.id = id;
    if (auto found {books.account_with_id (account.kept.account)})
    {
        result.account_number = xaccAccountGetCode (found);
        result.account_name = xaccAccountGetName (found);
    }
    result.known_as = account.kept.known_as;
    result.layout = account.kept.layout;
    if (auto has {of_account.find (id)}; has != of_account.end ())
    {
        result.statements = has->second.statements;
        result.lines = static_cast<int> (has->second.order.size ());
        result.todo = has->second.todo;
        if (!has->second.order.empty ())
        {
            const auto& last {has->second.order.back ()};
            result.last_date = last.line->date;
            if (last.line->balance)
                result.last_balance = money (*last.line->balance);
        }
    }
    result.etag = account.etag;
    return result;
}

BankStatement
Bank::Impl::told (const std::string& id, const HeldStatement& statement) const
{
    const auto& kept {statement.kept};
    BankStatement result;
    result.id = id;
    result.number = statement.number;
    result.bank_account = statement.account;
    result.kind = kept.kind;
    result.format = kept.format;
    result.bank_id = kept.bank_id;
    result.from = kept.from;
    result.to = kept.to;
    if (kept.opening)
        result.opening = money (*kept.opening);
    if (kept.closing)
        result.closing = money (*kept.closing);
    result.lines = kept.lines;
    result.known_lines = kept.known_lines;
    result.file_name = kept.file_name;
    result.sha256 = kept.sha256;
    result.document = kept.document;
    result.made_at = {statement.made};
    result.made_by = statement.made_by;
    return result;
}

BankLine
Bank::Impl::told (const Ref& ref) const
{
    auto result {told_line (*ref.line)};
    result.id = *ref.id + "-" + std::to_string (ref.number);
    result.statement = *ref.id;
    result.number = ref.number;
    result.bank_account = ref.of->account;
    result.state = state_of (ref);
    if (auto left {left_of (ref)})
        result.left = money (left);
    if (auto done {of_line.find (ref.line)}; done != of_line.end ())
        for (const auto& taken : done->second.taken)
        {
            BankLineMatch match;
            match.id = *taken.match;
            match.how = taken.of->kept.how;
            match.amount = money (taken.amount);
            match.voucher = taken.of->voucher;
            if (!match.voucher.empty ())
            {
                match.voucher_label = books.voucher_label (match.voucher);
                if (auto trans {books.transaction_with_id (match.voucher)})
                    match.voucher_date = date_of (trans);
            }
            match.payment = taken.of->kept.payment;
            match.reason = taken.of->kept.reason;
            result.matches.push_back (std::move (match));
        }
    return result;
}

std::optional<Bank::Impl::Ref>
Bank::Impl::line_with_id (const std::string& id) const
{
    auto dash {id.rfind ('-')};
    if (dash == std::string::npos)
        return std::nullopt;
    int number {0};
    auto first {id.data () + dash + 1}, last {id.data () + id.size ()};
    if (auto [end, wrong] = std::from_chars (first, last, number);
        wrong != std::errc {} || end != last || number < 1)
        return std::nullopt;
    auto statement {held.statements.find (id.substr (0, dash))};
    auto parts {parts_of.find (id.substr (0, dash))};
    if (statement == held.statements.end () || parts == parts_of.end ())
        return std::nullopt;
    for (auto part : parts->second)
    {
        auto index {number - part->kept.first};
        if (index < 0 || index >= static_cast<int> (part->kept.lines.size ()))
            continue;
        const auto& line {part->kept.lines[static_cast<size_t> (index)]};
        auto date {day_of (line.date)};
        if (!date)
            return std::nullopt;
        return Ref {*date, statement->second.number, number, &statement->first,
                    &statement->second, &line};
    }
    return std::nullopt;
}

/* --- Bank accounts ---------------------------------------------------- */

Result<KeptBankAccount>
Bank::Impl::check (const BankAccountContent& content, const std::string& id) const
{
    KeptBankAccount wanted;
    static_cast<BankAccountContent&> (wanted) = content;
    wanted.name = one_line (wanted.name);
    wanted.bank = one_line (wanted.bank);
    wanted.number = one_line (wanted.number);
    if (wanted.name.empty ())
        return refused ("bank.name-missing", "The bank account needs a name.",
                        "name");
    auto account {books.account_with_id (wanted.account)};
    if (!account)
        return refused ("account.not-found", "There is no such account.",
                        "account");
    if (xaccAccountGetPlaceholder (account))
        return refused ("voucher.heading-account",
                        "The account is a heading and takes no vouchers.",
                        "account");
    auto currency {gnc_commodity_get_mnemonic (xaccAccountGetCommodity (account))};
    if (!currency ||
        currency != gnc_se_book_get_setting (books.engine_book (), "currency"))
        return refused ("bank.account-currency",
                        "The account is not in the currency of the company.",
                        "account");
    if (!wanted.number.empty () && bank::account_key (wanted.number).size () < 4)
        return refused ("bank.number-invalid",
                        "It is not the number of an account at a bank.",
                        "number");
    for (const auto& [other, has] : held.accounts)
    {
        if (other == id)
            continue;
        if (has.kept.account == wanted.account)
            return refused ("bank.account-taken",
                            "Another bank account has the account.", "account");
        if (!wanted.number.empty () &&
            bank::same_account (has.kept.number, wanted.number))
            return refused ("bank.number-taken",
                            "Another bank account has the number.", "number");
    }
    if (auto before {held.accounts.find (id)}; before != held.accounts.end ())
    {
        wanted.known_as = before->second.kept.known_as;
        wanted.layout = before->second.kept.layout;
        /* The lines that were read in are held against the account of the
         * books, for as long as there have been any. */
        if (before->second.kept.account != wanted.account &&
            of_account.contains (id))
            return refused ("bank.account-in-use",
                            "Statements have been read in for the bank "
                            "account.", "account");
    }
    return wanted;
}

Bank::Bank (Books& books, Invoicing& invoicing)
    : m {std::make_unique<Impl> (books, invoicing)}
{
}

Bank::~Bank () = default;

void
Bank::set_formats (std::vector<bank::Format> formats)
{
    m->formats = std::move (formats);
}

void
Bank::set_matching (bank::Matching matching)
{
    m->matching = matching;
}

Result<std::vector<BankAccount>>
Bank::accounts () const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    std::vector<std::pair<std::string, BankAccount>> found;
    for (const auto& [id, account] : m->held.accounts)
    {
        auto key {g_utf8_collate_key (account.kept.name.c_str (), -1)};
        found.emplace_back (std::string {key} + '\0' + id, m->told (id, account));
        g_free (key);
    }
    std::sort (found.begin (), found.end (),
               [] (const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<BankAccount> result;
    for (auto& one : found)
        result.push_back (std::move (one.second));
    return result;
}

Result<BankAccount>
Bank::account (const std::string& id) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto found {m->held.accounts.find (id)};
    if (found == m->held.accounts.end ())
        return no_account ();
    return m->told (id, found->second);
}

Result<BankAccount>
Bank::create_account (const BankAccountContent& content)
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto wanted {m->check (content, "")};
    if (!wanted)
        return std::unexpected (wanted.error ());
    GncSeRecord made;
    made.kind = bank_kinds::account;
    made.body = to_kept (*wanted);
    auto done {m->books.command ([&] () -> Result<void> {
        made.id = gnc_se_record_add (
            m->books.engine_book (), made,
            /* Translators: the name of an account at a bank. */
            said (_("Bank account %s was entered."), wanted->name));
        return made.id.empty ()
            ? Result<void> {refused ("bank.failed", "It was not kept.")}
            : Result<void> {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return account (made.id);
}

Result<BankAccount>
Bank::update_account (const std::string& id, const BankAccountContent& content,
                      const std::string& etag)
{
    auto before {account (id)};
    if (!before)
        return before;
    if (before->etag != etag)
        return refused ("conflict", "It has been changed by someone else.");
    auto wanted {m->check (content, id)};
    if (!wanted)
        return std::unexpected (wanted.error ());
    auto body {to_kept (*wanted)};
    if (body == to_kept (m->held.accounts.at (id).kept))
        return before;
    auto done {m->books.command ([&] () -> Result<void> {
        if (!gnc_se_record_change (
                m->books.engine_book (), id, "", body,
                /* Translators: the name of an account at a bank. */
                said (_("Bank account %s was changed."), wanted->name)))
            return refused ("bank.failed", "It was not changed.");
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return account (id);
}

Result<void>
Bank::delete_account (const std::string& id, const std::string& etag)
{
    auto before {account (id)};
    if (!before)
        return std::unexpected (before.error ());
    if (before->etag != etag)
        return refused ("conflict", "It has been changed by someone else.");
    if (m->of_account.contains (id))
        return refused ("bank.account-in-use",
                        "Statements have been read in for the bank account.");
    return m->books.command ([&] () -> Result<void> {
        if (!gnc_se_record_remove (
                m->books.engine_book (), id,
                /* Translators: the name of an account at a bank. */
                said (_("Bank account %s was deleted."), before->name)))
            return refused ("bank.failed", "It was not deleted.");
        return {};
    });
}

bool
Bank::uses_account (const std::string& id) const
{
    m->refresh ();
    return std::any_of (m->held.accounts.begin (), m->held.accounts.end (),
                        [&] (const auto& one)
                        { return one.second.kept.account == id; });
}

std::string
Bank::statement_of_document (const std::string& document) const
{
    m->refresh ();
    auto found {m->of_document.find (document)};
    return found == m->of_document.end () ? "" : found->second;
}

/* --- Statements: look first ------------------------------------------- */

Result<Bank::Impl::Planned>
Bank::Impl::plan (const std::string& account, std::string_view bytes,
                  const BankChoices& choices) const
{
    auto found {held.accounts.find (account)};
    if (found == held.accounts.end ())
        return no_account ();
    const auto& kept {found->second.kept};
    if (choices.layout)
        if (auto wrong {wrong_layout (*choices.layout)})
            return std::unexpected (*wrong);

    Planned planned;
    bank::Options options;
    options.formats = &formats;
    if (choices.layout)
        options.layout = to_layout (*choices.layout);
    planned.file = bank::read (bytes, options);
    /* A table that says nothing of its columns is read as the last one
     * for the account was, if that can be done. */
    bool by_memory {false};
    bool is_table {planned.file.kind == bank::Kind::TABLE ||
                   planned.file.kind == bank::Kind::WORKBOOK};
    if (!choices.layout && kept.layout && !wrong_layout (*kept.layout) &&
        is_table &&
        (planned.file.format == "content" || planned.file.format.empty () ||
         std::any_of (planned.file.findings.begin (),
                      planned.file.findings.end (),
                      [] (const bank::Finding& finding)
                      { return finding.code == "bank.layout-unknown"; })))
    {
        options.layout = to_layout (*kept.layout);
        if (auto again {bank::read (bytes, options)}; !again.stopped ())
        {
            planned.file = std::move (again);
            by_memory = true;
        }
    }
    tidy (planned.file);

    bank::Known known;
    known.number = kept.number;
    known.known_as = kept.known_as;
    for (const auto& [other, has] : held.accounts)
        if (other != account)
        {
            if (!has.kept.number.empty ())
                known.others.push_back (has.kept.number);
            known.others.insert (known.others.end (), has.kept.known_as.begin (),
                                 has.kept.known_as.end ());
        }
    known.currency = gnc_se_book_get_setting (books.engine_book (), "currency");
    const OfAccount* has {nullptr};
    if (auto mine {of_account.find (account)}; mine != of_account.end ())
        has = &mine->second;
    known.lines_with = [has] (const std::string& key)
    {
        if (!has)
            return 0;
        auto with {has->keys.find (key)};
        return with == has->keys.end () ? 0 : with->second;
    };
    if (has)
    {
        known.read = has->read;
        if (!has->order.empty ())
        {
            known.last_date = has->order.back ().date;
            known.last_balance = has->order.back ().line->balance;
        }
    }
    planned.plan = bank::make_plan (planned.file, known);

    /* What the account remembers of it: what the file calls it, and the
     * columns that somebody pointed out or agreed to. */
    planned.account = kept;
    auto& names {planned.account.known_as};
    if (const auto& name {planned.plan.learn};
        !name.empty () && !bank::same_account (name, kept.number) &&
        std::none_of (names.begin (), names.end (), [&] (const std::string& one)
                      { return bank::account_key (one) == bank::account_key (name); }))
    {
        if (names.size () >= MOST_NAMES)
            names.erase (names.begin ());
        names.push_back (name.substr (0, 40));
    }
    if (choices.layout)
        planned.account.layout = choices.layout;
    else if (planned.file.format == "content")
        planned.account.layout = from_layout (planned.file.layout);

    Digest digest;
    digest.add ("bank-statement-1");
    digest.add (account);
    digest.add (found->second.etag);
    digest.add (sha256_of (bytes));
    digest.add (by_memory ? "memory" : "");
    digest.add (choices.layout ? to_kept (*choices.layout) : "");
    digest.add (to_kept (planned.account));
    for (auto index : planned.plan.fresh)
        digest.add (index);
    digest.add (planned.plan.known);
    for (const auto& finding : planned.plan.findings)
    {
        digest.add (weight_name (finding.weight));
        digest.add (finding.code);
        digest.add (finding.row);
        digest.add (finding.detail);
    }
    digest.add (planned.plan.more_findings);
    planned.etag = digest.etag ();
    return planned;
}

BankCheck
Bank::Impl::to_check (const Planned& planned, const std::string& account) const
{
    const auto& file {planned.file};
    const auto& plan {planned.plan};
    const auto& statement {plan.statement};
    BankCheck check;
    check.kind = bank::kind_name (file.kind);
    check.format = file.format;
    check.bank = file.bank;
    check.encoding = file.encoding;
    check.account = statement.account;
    check.currency = statement.currency;
    if (auto period {period_of (statement)})
    {
        check.from = bank::format_date (period->first);
        check.to = bank::format_date (period->second);
    }
    if (statement.opening)
        check.opening = money (*statement.opening);
    if (statement.closing)
        check.closing = money (*statement.closing);
    check.rows = file.rows;
    check.skipped = file.skipped;
    check.lines = static_cast<int> (statement.lines.size ());
    check.new_lines = static_cast<int> (plan.fresh.size ());
    check.known_lines = plan.known;
    int64_t in {0}, out {0};
    for (auto index : plan.fresh)
    {
        const auto& line {statement.lines[static_cast<size_t> (index)]};
        auto& sum {line.amount > 0 ? in : out};
        sum = bank::added (sum, line.amount);
        if (check.first_lines.size () < FIRST_LINES)
        {
            auto told {told_line (kept_line (line))};
            told.number = static_cast<int> (check.first_lines.size ()) + 1;
            told.bank_account = account;
            check.first_lines.push_back (std::move (told));
        }
    }
    check.money_in = money (in);
    check.money_out = money (-out);
    for (const auto& row : file.preview.rows)
    {
        auto& cells {check.preview.emplace_back ()};
        for (const auto& cell : row)
            cells.push_back (cell.text);
    }
    check.preview_rows = file.preview.numbers;
    if (!file.preview.rows.empty ())
        check.layout = from_layout (file.layout);
    for (const auto& finding : plan.findings)
        check.findings.push_back ({weight_name (finding.weight), finding.code,
                                   finding.row, finding.detail});
    check.more_findings = plan.more_findings;
    check.stopped = plan.stopped ();
    check.to_confirm = plan.to_confirm ();
    check.etag = planned.etag;
    return check;
}

Result<BankCheck>
Bank::check_statement (const std::string& account, std::string_view bytes,
                       const BankChoices& choices) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto planned {m->plan (account, bytes, choices)};
    if (!planned)
        return std::unexpected (planned.error ());
    return m->to_check (*planned, account);
}

/* --- And then read it in ---------------------------------------------- */

Result<BankStatement>
Bank::import_statement (const std::string& account, const NewDocument& file,
                        const BankChoices& choices, const std::string& etag,
                        bool confirmed)
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto files {m->books.document_directory ()};
    if (!files)
        return refused ("documents.unavailable",
                        "The company has no directory for documents.");
    auto name {clean_file_name (file.name)};
    if (name.empty ())
        return refused ("document.name-missing", "The document needs a name.",
                        "name");
    auto bytes {files->read (file.file.sha256)};
    if (!bytes)
        return refused ("document.file-missing",
                        "The file of the document is not in place.");
    auto planned {m->plan (account, *bytes, choices)};
    if (!planned)
        return std::unexpected (planned.error ());
    bytes->clear ();
    bytes->shrink_to_fit ();
    if (planned->etag != etag)
        return refused ("conflict", "What reading the statement in would do has "
                                    "changed since it was looked at.");
    const auto& plan {planned->plan};
    if (plan.stopped ())
        return refused ("bank.stopped", "The file cannot be read in as it is.");
    if (plan.to_confirm () && !confirmed)
        return refused ("bank.not-confirmed",
                        "There is something in the file that has to be confirmed.",
                        "confirmed");

    const auto& statement {plan.statement};
    auto period {period_of (statement)};
    KeptBankStatement head;
    head.kind = bank::kind_name (planned->file.kind);
    head.format = planned->file.format;
    head.bank_id = statement.id.substr (0, 100);
    head.account = statement.account.substr (0, 40);
    if (period)
    {
        head.from = bank::format_date (period->first);
        head.to = bank::format_date (period->second);
    }
    head.opening = statement.opening;
    head.closing = statement.closing;
    head.lines = static_cast<int> (plan.fresh.size ());
    head.known_lines = plan.known;
    head.file_name = name;
    head.sha256 = file.file.sha256;

    /* The lines as they are kept, so many to a record. */
    std::vector<KeptBankLines> parts;
    for (auto index : plan.fresh)
    {
        if (parts.empty () || parts.back ().lines.size () >= LINES_IN_A_RECORD)
            parts.push_back ({static_cast<int> (parts.size () *
                                                LINES_IN_A_RECORD) + 1, {}});
        parts.back ().lines.push_back (
            kept_line (statement.lines[static_cast<size_t> (index)]));
    }

    const auto& before {m->held.accounts.at (account).kept};
    auto account_name {before.name};
    auto remembered {to_kept (planned->account)};
    bool remember {remembered != to_kept (before)};
    std::string made;
    auto done {m->books.command ([&] () -> Result<void> {
        /* Whatever is refused from here on was looked into before, so it
         * has stopped halfway. */
        auto halfway {[] (const char* what)
                      { return refused ("bank.failed", what); }};
        auto book {m->books.engine_book ()};
        GncSeDocument kept;
        kept.name = name;
        kept.kind = file.file.kind;
        kept.size = file.file.size;
        kept.sha256 = file.file.sha256;
        auto document {gnc_se_document_add (book, kept)};
        if (!document)
            return halfway ("The file could not be kept.");
        head.document = document->id;

        GncSeRecord record;
        record.kind = bank_kinds::statement;
        record.number = gnc_se_record_next_number (book, bank_kinds::statement);
        record.owner = account;
        record.body = to_kept (head);
        auto number {std::to_string (record.number)};
        made = gnc_se_record_seal (
            book, record, nullptr,
            /* Translators: the number of a bank statement, the name of the
             * account at the bank, how many lines, the first and the last
             * day, and the name of the file. */
            said (_("Bank statement %s was read in for %s: %s lines, %s to "
                    "%s, from the file %s."),
                  number, account_name, std::to_string (head.lines), head.from,
                  head.to, name));
        if (made.empty ())
            return halfway ("The statement could not be kept.");
        for (const auto& part : parts)
        {
            GncSeRecord lines;
            lines.kind = bank_kinds::lines;
            lines.owner = made;
            lines.body = to_kept (part);
            auto last {part.first + static_cast<int> (part.lines.size ()) - 1};
            if (gnc_se_record_seal (
                    book, lines, nullptr,
                    /* Translators: the numbers of the first and the last of
                     * some lines, and the number of the bank statement. */
                    said (_("Lines %s to %s of bank statement %s."),
                          std::to_string (part.first), std::to_string (last),
                          number)).empty ())
                return halfway ("The lines could not be kept.");
        }
        if (remember && !gnc_se_record_change (book, account, "", remembered))
            return halfway ("The bank account could not be changed.");
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return this->statement (made);
}

/* --- What has been read in -------------------------------------------- */

Result<Page<BankStatement>>
Bank::statements (const BankStatementQuery& query) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    if (!query.bank_account.empty () &&
        !m->held.accounts.contains (query.bank_account))
        return no_account ("bank_account");
    int64_t after {0};
    if (!query.after.empty ())
    {
        auto first {query.after.data ()}, last {first + query.after.size ()};
        if (auto [end, wrong] = std::from_chars (first, last, after);
            wrong != std::errc {} || end != last || after < 1)
            return refused ("cursor.invalid",
                            "The list has changed; begin from the start.",
                            "after");
    }
    /* The newest first. */
    std::vector<std::pair<int64_t, const std::string*>> found;
    for (const auto& [id, statement] : m->held.statements)
        if ((query.bank_account.empty () ||
             statement.account == query.bank_account) &&
            (after == 0 || statement.number < after))
            found.emplace_back (statement.number, &id);
    std::sort (found.begin (), found.end (), std::greater<> {});
    auto limit {static_cast<size_t> (std::clamp (query.limit, 1, MOST_ON_A_PAGE))};
    Page<BankStatement> page;
    for (const auto& [number, id] : found)
    {
        if (page.items.size () == limit)
        {
            page.next = std::to_string (page.items.back ().number);
            break;
        }
        page.items.push_back (m->told (*id, m->held.statements.at (*id)));
    }
    return page;
}

Result<BankStatement>
Bank::statement (const std::string& id) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto found {m->held.statements.find (id)};
    if (found == m->held.statements.end ())
        return no_statement ();
    return m->told (id, found->second);
}

Result<Page<BankLine>>
Bank::lines (const BankLineQuery& query) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    static const std::vector<Impl::Ref> none;
    const auto* all {&m->order};
    if (!query.bank_account.empty ())
    {
        if (!m->held.accounts.contains (query.bank_account))
            return no_account ("bank_account");
        auto has {m->of_account.find (query.bank_account)};
        all = has == m->of_account.end () ? &none : &has->second.order;
    }
    if (!query.statement.empty () && !m->held.statements.contains (query.statement))
        return no_statement ("statement");
    if (!query.state.empty () && query.state != "todo" && query.state != "done" &&
        query.state != "struck")
        return refused ("request.invalid", "There is no such state.", "state");
    std::optional<bank::Date> from, to;
    if (!query.from.empty () && !(from = day_of (query.from)))
        return refused ("request.invalid", "It is not a date.", "from");
    if (!query.to.empty () && !(to = day_of (query.to)))
        return refused ("request.invalid", "It is not a date.", "to");

    /* The lines from @a low up to @a high are those of the days. */
    auto by_day {[] (const Impl::Ref& ref, const bank::Date& day)
                 { return ref.date < day; }};
    auto after_day {[] (const bank::Date& day, const Impl::Ref& ref)
                    { return day < ref.date; }};
    auto low {from ? std::lower_bound (all->begin (), all->end (), *from, by_day)
                   : all->begin ()};
    auto high {to ? std::upper_bound (all->begin (), all->end (), *to, after_day)
                  : all->end ()};
    if (!query.after.empty ())
    {
        auto last {m->line_with_id (query.after)};
        if (!last)
            return refused ("cursor.invalid",
                            "The list has changed; begin from the start.",
                            "after");
        auto before {[] (const Impl::Ref& a, const Impl::Ref& b)
                     { return a.place () < b.place (); }};
        if (query.newest_first)
            high = std::min (high, std::lower_bound (all->begin (), all->end (),
                                                     *last, before));
        else
            low = std::max (low, std::upper_bound (all->begin (), all->end (),
                                                   *last, before));
    }

    if (high < low)
        high = low;

    auto wanted {folded_text (trimmed (query.text))};
    auto fits {[&] (const Impl::Ref& ref)
               {
                   if (!query.statement.empty () && *ref.id != query.statement)
                       return false;
                   if (!query.state.empty () && query.state != m->state_of (ref))
                       return false;
                   if (wanted.empty ())
                       return true;
                   for (auto text : {&ref.line->text, &ref.line->counterparty,
                                     &ref.line->reference})
                       if (folded_text (*text).find (wanted) != std::string::npos)
                           return true;
                   return false;
               }};
    auto limit {static_cast<size_t> (std::clamp (query.limit, 1, MOST_ON_A_PAGE))};
    Page<BankLine> page;
    std::unique_ptr<Impl::Suggesting> with;
    if (query.suggestions)
        with = m->suggesting ();
    /* True when the page is full and there is one more. */
    auto take {[&] (const Impl::Ref& ref)
               {
                   if (!fits (ref))
                       return false;
                   if (page.items.size () == limit)
                   {
                       page.next = page.items.back ().id;
                       return true;
                   }
                   page.items.push_back (m->told (ref));
                   if (with)
                       page.items.back ().suggestions = m->suggest (*with, ref);
                   return false;
               }};
    if (query.newest_first)
    {
        for (auto one {high}; one != low;)
            if (take (*--one))
                break;
    }
    else
    {
        for (auto one {low}; one < high; ++one)
            if (take (*one))
                break;
    }
    return page;
}

Result<BankLine>
Bank::line (const std::string& id) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto found {m->line_with_id (id)};
    if (!found)
        return refused ("bank-line.not-found", "There is no such line.");
    auto told {m->told (*found)};
    auto with {m->suggesting ()};
    told.suggestions = m->suggest (*with, *found);
    return told;
}

} // namespace gcse
