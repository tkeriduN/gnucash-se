// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "chart-edition.hpp"

#include <algorithm>
#include <functional>

namespace gcse::chart
{

namespace
{

bool
is_digit (char c)
{
    return c >= '0' && c <= '9';
}

/* Whether what stands on an account of that type goes on to the next
 * year. */
bool
of_balance_sheet (const std::string& type)
{
    return type != "income" && type != "expense";
}

template <typename T>
std::map<std::string, const T*>
by_key (const std::vector<T>& accounts)
{
    std::map<std::string, const T*> found;
    for (const auto& account : accounts)
        found.try_emplace (key (account), &account);
    return found;
}

/* A field of the text that an etag is made of: no field can run into the
 * next one. */
void
put (std::string& text, const std::string& field)
{
    text += std::to_string (field.size ());
    text += ':';
    text += field;
}

void
put (std::string& text, int64_t number)
{
    put (text, std::to_string (number));
}

void
put (std::string& text, bool yes)
{
    text += yes ? 'y' : 'n';
}

} // namespace

std::string
key (const Account& account)
{
    if (!account.number.empty ())
        return account.number;
    size_t digits = 0;
    while (digits < account.name.size () && is_digit (account.name[digits]))
        ++digits;
    if (digits > 0 &&
        (digits == account.name.size () || account.name[digits] == ' '))
        return account.name.substr (0, digits);
    return account.name;
}

std::string
plain_name (const std::string& name, const std::string& key)
{
    if (key.empty () || name.size () <= key.size () + 1 ||
        name.compare (0, key.size (), key) != 0 || name[key.size ()] != ' ')
        return name;
    auto from {name.find_first_not_of (' ', key.size ())};
    return from == std::string::npos ? name : name.substr (from);
}

/* BAS writes "(Fritt konto 1240 for ...)" where a number is free for the
 * company to use as it likes. That is no name of an account. */
static bool
is_free (const std::string& name)
{
    return name.starts_with ("(Fritt konto ");
}

Plan
plan (const Given& given)
{
    Plan made;
    made.from_known = given.from.has_value ();
    auto has {by_key (given.company)};
    auto to {by_key (given.to)};
    std::map<std::string, const Account*> from;
    if (given.from)
        from = by_key (*given.from);

    /* What is added, with what it is under before it. */
    std::set<std::string> put_in;
    std::function<void (const Account&)> add = [&] (const Account& account)
    {
        auto its_key {key (account)};
        if (has.contains (its_key) || !put_in.insert (its_key).second)
            return;
        if (auto parent {to.find (account.parent)};
            !account.parent.empty () && parent != to.end ())
            add (*parent->second);
        made.added.push_back ({account});
    };

    for (const auto& account : given.to)
    {
        auto its_key {key (account)};
        auto found {has.find (its_key)};
        if (found == has.end ())
        {
            add (account);
            continue;
        }
        const auto& held {*found->second};
        auto number {held.number.empty () ? account.number : std::string {}};
        /* What the company calls an account with a free number stays. */
        const auto plain {plain_name (held.name, its_key)};
        const auto& name {is_free (account.name) ? plain : account.name};
        if (held.name != name || !number.empty ())
            made.names.push_back ({held.id, its_key, held.name, name, number,
                                   held.name != name && plain == name});
        if (held.parent != account.parent)
            made.places.push_back (
                {held.id, its_key, held.parent, account.parent});
        if (held.type != account.type)
            made.types.push_back (
                {held.id, its_key, held.type, account.type, !held.used});
        if (held.left)
            made.back.push_back ({held.id, its_key, held.name});
    }

    std::set<std::string> gone;
    for (const auto& held : given.company)
    {
        auto its_key {key (held)};
        /* A second account with a number that another one has is the
         * company's own, whatever the charts say of the number. */
        bool second {has.at (its_key) != &held};
        if (to.contains (its_key) && !second)
            continue;
        if (second || !from.contains (its_key))
        {
            made.own.push_back ({held.id, its_key, held.name, held.heading,
                                 held.used, held.hidden});
            continue;
        }
        Gone one {held.id, its_key, held.name, held.heading, held.used,
                  held.hidden, held.balance_sheet, held.balance, std::nullopt};
        for (const auto& replacement : given.replacements)
        {
            auto by {to.find (replacement.by)};
            if (replacement.account == its_key && by != to.end () &&
                !by->second->heading)
            {
                one.suggested = replacement;
                break;
            }
        }
        gone.insert (its_key);
        made.gone.push_back (std::move (one));
    }

    for (const auto& pointer : given.pointers)
        if (gone.contains (pointer.account))
            made.look.push_back (pointer);
    return made;
}

std::string
as_text (const Plan& plan)
{
    std::string text {"chart-edition 1 "};
    put (text, plan.from_known);
    text += " added ";
    for (const auto& one : plan.added)
    {
        const auto& account {one.account};
        put (text, account.number);
        put (text, account.name);
        put (text, account.type);
        put (text, account.heading);
        put (text, account.parent);
        put (text, account.vat_box);
        put (text, account.reporting_code);
    }
    text += " names ";
    for (const auto& one : plan.names)
    {
        put (text, one.id);
        put (text, one.old_name);
        put (text, one.new_name);
        put (text, one.number);
    }
    text += " places ";
    for (const auto& one : plan.places)
    {
        put (text, one.id);
        put (text, one.from);
        put (text, one.to);
    }
    text += " types ";
    for (const auto& one : plan.types)
    {
        put (text, one.id);
        put (text, one.old_type);
        put (text, one.new_type);
        put (text, one.changed);
    }
    text += " gone ";
    for (const auto& one : plan.gone)
    {
        put (text, one.id);
        put (text, one.key);
        put (text, one.name);
        put (text, one.heading);
        put (text, one.used);
        put (text, one.hidden);
        put (text, one.balance);
        put (text, one.suggested ? one.suggested->by : std::string {});
    }
    text += " back ";
    for (const auto& one : plan.back)
    {
        put (text, one.id);
        put (text, one.key);
    }
    text += " own ";
    for (const auto& one : plan.own)
    {
        put (text, one.id);
        put (text, one.key);
        put (text, one.name);
        put (text, one.heading);
        put (text, one.used);
        put (text, one.hidden);
    }
    text += " look ";
    for (const auto& one : plan.look)
    {
        put (text, one.kind);
        put (text, one.id);
        put (text, one.account);
    }
    return text;
}

std::expected<Work, Wrong>
settle (const Plan& plan, const Choices& choices, const Given& given)
{
    Work work;
    work.added = plan.added;

    /* The names. A heading always gets its number. */
    std::set<std::string> offered;
    for (const auto& name : plan.names)
        if (name.old_name != name.new_name)
            offered.insert (name.key);
    for (const auto& chosen : choices.names)
        if (!offered.contains (chosen))
            return std::unexpected (Wrong {"chart-edition.name-not-in-plan", chosen});
    for (const auto& name : plan.names)
    {
        bool taken {name.old_name != name.new_name &&
                    (choices.all_names || choices.names.contains (name.key))};
        if (taken)
            work.names.push_back (name);
        else if (!name.number.empty ())
        {
            auto only_number {name};
            only_number.new_name = name.old_name;
            only_number.only_number = false;
            work.names.push_back (std::move (only_number));
        }
    }

    work.places = plan.places;
    work.back = plan.back;
    for (const auto& type : plan.types)
        if (type.changed)
            work.types.push_back (type);

    /* What an account that is gone can be replaced by: an account that is
     * there afterwards, and no heading. */
    struct There
    {
        bool balance_sheet;
        std::string vat_box;
    };
    std::map<std::string, There> there; /* By key. */
    std::map<std::string, std::string> boxes; /* Of what is gone, by key. */
    std::set<std::string> gone;
    for (const auto& one : plan.gone)
        gone.insert (one.key);
    for (const auto& held : given.company)
    {
        if (!held.heading && !gone.contains (key (held)))
            there.try_emplace (key (held),
                               There {held.balance_sheet, held.vat_box});
        boxes.try_emplace (key (held), held.vat_box);
    }
    for (const auto& one : plan.added)
        if (!one.account.heading)
            there.try_emplace (key (one.account),
                               There {of_balance_sheet (one.account.type),
                                      one.account.vat_box});

    std::set<std::string> replaceable;
    for (const auto& one : plan.gone)
        if (one.used && !one.heading)
            replaceable.insert (one.key);
    for (const auto& [account, by] : choices.replacements)
    {
        if (!replaceable.contains (account))
            return std::unexpected (
                Wrong {"chart-edition.replacement-not-in-plan", account});
        if (by.empty ())
            return std::unexpected (
                Wrong {"chart-edition.replacement-invalid", account});
    }

    std::map<std::string, int64_t> moved;
    std::set<std::string> hidden_now; /* Keys. */
    for (const auto& one : plan.gone)
    {
        if (one.heading)
            continue; /* Below, when it is known what is left under them. */
        if (!one.used)
        {
            if (!one.hidden)
                work.hidden.push_back (one.id);
            hidden_now.insert (one.key);
            continue;
        }
        std::string by;
        if (auto chosen {choices.replacements.find (one.key)};
            chosen != choices.replacements.end ())
        {
            by = chosen->second;
            auto found {there.find (by)};
            if (found == there.end () || by == one.key ||
                found->second.balance_sheet != one.balance_sheet)
                return std::unexpected (
                    Wrong {"chart-edition.replacement-invalid", one.key});
            if (one.balance_sheet && one.balance != 0)
            {
                /* A balance that goes from one box of the VAT return to
                 * another, or in or out of them, would be VAT of the first
                 * period of the year. */
                if (boxes[one.key] != found->second.vat_box)
                    return std::unexpected (
                        Wrong {"chart-edition.replacement-vat", one.key});
                moved[one.key] -= one.balance;
                moved[by] += one.balance;
            }
        }
        work.left.emplace_back (one.id, by);
    }

    if (choices.hide_own_unused)
        for (const auto& one : plan.own)
            if (!one.heading && !one.used)
            {
                if (!one.hidden)
                    work.hidden.push_back (one.id);
                hidden_now.insert (one.key);
            }

    /* A heading that is gone is hidden when nothing that shows is left
     * under it: what was under it has moved, or is hidden as well. */
    std::map<std::string, std::string> under; /* Key, and the key above it. */
    std::set<std::string> shown;
    for (const auto& held : given.company)
    {
        under[key (held)] = held.parent;
        if (!held.hidden)
            shown.insert (key (held));
    }
    for (const auto& place : plan.places)
        under[place.key] = place.to;
    for (const auto& one : plan.added)
    {
        under[key (one.account)] = one.account.parent;
        shown.insert (key (one.account));
    }
    for (const auto& one : hidden_now)
        shown.erase (one);
    for (bool changed = true; changed;)
    {
        changed = false;
        for (const auto& one : plan.gone)
        {
            if (!one.heading || !shown.contains (one.key))
                continue;
            bool empty {std::none_of (
                under.begin (), under.end (), [&] (const auto& entry)
                {
                    return entry.second == one.key &&
                           shown.contains (entry.first);
                })};
            if (!empty)
                continue;
            shown.erase (one.key);
            work.hidden.push_back (one.id);
            changed = true;
        }
    }

    for (const auto& [account, amount] : moved)
        if (amount != 0)
            work.moved_balances.push_back ({account, amount});
    return work;
}

} // namespace gcse::chart
