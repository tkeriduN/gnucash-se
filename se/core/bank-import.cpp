// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file bank-import.cpp
 *  @brief See bank-import.hpp.
 */

#include "bank-import.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace gcse::bank
{

namespace
{

constexpr size_t MOST_FINDINGS {2000};

bool
is_digit (char c)
{
    return c >= '0' && c <= '9';
}

bool
is_letter (char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

bool
is_iban (std::string_view key)
{
    return key.size () > 4 && is_letter (key[0]) && is_letter (key[1]);
}

void
note (Plan& plan, Weight weight, std::string code, int row = 0,
      std::string detail = {})
{
    /* What stops the import is always kept, as in the reader. */
    if (weight != Weight::STOPS && plan.findings.size () >= MOST_FINDINGS)
    {
        ++plan.more_findings;
        return;
    }
    plan.findings.push_back ({weight, std::move (code), row,
                              std::move (detail)});
}

/* The digits of a Swedish IBAN that are the account: seventeen of them,
 * filled out with zeros in front. */
std::string
swedish_number (std::string_view iban)
{
    if (iban.size () != 24 || iban.substr (0, 2) != "SE")
        return {};
    auto digits {iban.substr (7)};
    auto first {digits.find_first_not_of ('0')};
    return first == std::string_view::npos ? std::string {}
                                           : std::string {digits.substr (first)};
}

/* Whether the statement is of the account. */
bool
is_of (const Statement& statement, const Known& known)
{
    if (statement.account.empty ())
        return false;
    if (same_account (statement.account, known.number))
        return true;
    return std::any_of (known.known_as.begin (), known.known_as.end (),
                        [&] (const std::string& name)
                        { return account_key (name) == statement.account; });
}

/* One statement after another of the same account, as a bank that sends
 * one for each day has them. */
void
join (Statement& to, const Statement& more)
{
    if (to.lines.empty () && !to.opening)
        to.opening = more.opening;
    if (more.closing || !more.lines.empty ())
        to.closing = more.closing;
    if (more.from && (!to.from || *more.from < *to.from))
        to.from = more.from;
    if (more.to && (!to.to || *more.to > *to.to))
        to.to = more.to;
    if (to.id.empty ())
        to.id = more.id;
    if (to.currency.empty ())
        to.currency = more.currency;
    to.lines.insert (to.lines.end (), more.lines.begin (), more.lines.end ());
}

/* A statement that says what there was before its lines and after them,
 * and nothing in between, says the balance after each line all the same
 * when the two agree with the lines. */
void
say_balances (Statement& statement)
{
    if (!statement.opening || !statement.closing ||
        std::any_of (statement.lines.begin (), statement.lines.end (),
                     [] (const Line& line) { return line.balance.has_value (); }))
        return;
    auto balance {*statement.opening};
    for (const auto& line : statement.lines)
        if (__builtin_add_overflow (balance, line.amount, &balance))
            return;
    if (balance != *statement.closing)
        return;
    balance = *statement.opening;
    for (auto& line : statement.lines)
    {
        balance += line.amount;
        line.balance = balance;
    }
}

} // namespace

std::string
line_key (std::string_view date, int64_t amount, std::string_view bank_id,
          std::string_view text)
{
    std::string key {date};
    key += "|" + std::to_string (amount);
    key += bank_id.empty () ? "|t|" : "|i|";
    key += bank_id.empty () ? text : bank_id;
    return key;
}

std::string
line_key (const Line& line)
{
    return line_key (format_date (line.date), line.amount, line.bank_id,
                     line.text);
}

std::string
account_key (std::string_view written)
{
    size_t first {0};
    while (first < written.size () && !is_digit (written[first]) &&
           !is_letter (written[first]))
        ++first;
    /* An IBAN begins with the letters of a country and two digits; other
     * letters are words around a number. */
    bool iban {first + 3 < written.size () && is_letter (written[first]) &&
               is_letter (written[first + 1]) && is_digit (written[first + 2]) &&
               is_digit (written[first + 3])};
    std::string key;
    for (auto c : written.substr (first))
        if (is_digit (c))
            key += c;
        else if (iban && is_letter (c))
            key += c >= 'a' && c <= 'z' ? static_cast<char> (c - 0x20) : c;
    return key.size () > 34 ? key.substr (0, 34) : key;
}

bool
same_account (std::string_view one, std::string_view other)
{
    auto a {account_key (one)}, b {account_key (other)};
    if (a.empty () || b.empty ())
        return false;
    if (a == b)
        return true;
    if (is_iban (a) == is_iban (b))
        return false;
    /* The number is in the IBAN, but each bank puts it there in its own
     * way: with or without the clearing number or its last digit. The
     * ends agree when it is the same account. */
    auto number {swedish_number (is_iban (a) ? a : b)};
    const auto& digits {is_iban (a) ? b : a};
    size_t alike {0};
    while (alike < number.size () && alike < digits.size () &&
           number[number.size () - 1 - alike] ==
           digits[digits.size () - 1 - alike])
        ++alike;
    return alike >= 7;
}

bool
Plan::stopped () const
{
    return std::any_of (findings.begin (), findings.end (),
                        [] (const Finding& finding)
                        { return finding.weight == Weight::STOPS; });
}

bool
Plan::to_confirm () const
{
    return std::any_of (findings.begin (), findings.end (),
                        [] (const Finding& finding)
                        { return finding.weight == Weight::CONFIRM; });
}

Plan
make_plan (const File& file, const Known& known)
{
    Plan plan;
    plan.findings = file.findings;
    plan.more_findings = file.more_findings;
    if (file.stopped ())
        return plan;

    /* Which of the file's statements is the account's. */
    std::vector<const Statement*> ours;
    std::set<std::string> named;
    for (const auto& statement : file.statements)
    {
        if (!statement.account.empty ())
            named.insert (statement.account);
        if (is_of (statement, known))
            ours.push_back (&statement);
    }
    if (ours.empty ())
    {
        if (named.size () > 1)
        {
            /* Nothing says which of them it is. */
            std::string all;
            for (const auto& name : named)
                all += (all.empty () ? "" : ", ") + name;
            note (plan, Weight::STOPS, "bank.account-unclear", 0,
                  all.size () > 200 ? all.substr (0, 200) : all);
            return plan;
        }
        for (const auto& statement : file.statements)
            ours.push_back (&statement);
        if (!named.empty ())
        {
            const auto& name {*named.begin ()};
            if (std::any_of (known.others.begin (), known.others.end (),
                             [&] (const std::string& other)
                             { return same_account (other, name); }))
            {
                note (plan, Weight::STOPS, "bank.wrong-account", 0, name);
                return plan;
            }
            if (!known.number.empty () || !known.known_as.empty ())
                note (plan, Weight::CONFIRM, "bank.account-differs", 0, name);
            plan.learn = name;
        }
    }
    for (auto statement : ours)
        join (plan.statement, *statement);
    if (plan.statement.account.empty () && !ours.empty ())
        plan.statement.account = ours.front ()->account;
    say_balances (plan.statement);
    const auto& lines {plan.statement.lines};

    if (!plan.statement.currency.empty () && !known.currency.empty () &&
        plan.statement.currency != known.currency)
    {
        note (plan, Weight::STOPS, "bank.other-currency", 0,
              plan.statement.currency);
        return plan;
    }

    /* A line is there already when the account has as many with its key as
     * the file has up to and including it: statements may overlap, and two
     * payments that are alike are two lines. */
    std::map<std::string, int> seen;
    for (size_t i = 0; i < lines.size (); ++i)
    {
        auto key {line_key (lines[i])};
        auto place {++seen[key]};
        if (known.lines_with && place <= known.lines_with (key))
            ++plan.known;
        else
            plan.fresh.push_back (static_cast<int> (i));
    }
    if (plan.known > 0)
        note (plan, Weight::REMARK, "bank.known-lines", 0,
              std::to_string (plan.known));
    if (plan.fresh.empty ())
    {
        note (plan, Weight::STOPS, "bank.nothing-new");
        return plan;
    }

    /* A new line on a day that a statement covered already: the bank
     * booked it late, or the same line is written differently in this
     * file and would come twice. The last day of a statement may not have
     * been over when it was made. */
    int late {0};
    for (auto index : plan.fresh)
        late += std::any_of (known.read.begin (), known.read.end (),
                             [&] (const Known::Period& period)
                             { return lines[index].date >= period.from &&
                                   lines[index].date < period.to; });
    if (late > 0)
        note (plan, Weight::CONFIRM, "bank.new-in-read-period", 0,
              std::to_string (late));

    /* The balance before the first new line is the one after the last
     * line that there was, when the file follows on what has been read. */
    const auto& first {lines[plan.fresh.front ()]};
    std::optional<int64_t> before;
    if (first.balance)
        before = *first.balance - first.amount;
    else if (plan.fresh.front () == 0)
        before = plan.statement.opening;
    if (before && known.last_balance && known.last_date &&
        first.date >= *known.last_date && *before != *known.last_balance)
        note (plan, Weight::CONFIRM, "bank.gap", first.row,
              format_amount (*before - *known.last_balance));
    return plan;
}

} // namespace gcse::bank
