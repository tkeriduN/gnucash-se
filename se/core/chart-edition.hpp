// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file chart-edition.hpp
 *  @brief What it would take to bring a company's chart of accounts to
 *  another edition of the chart: which accounts are added, which get other
 *  names, places and types, which are no longer in the chart, and what
 *  somebody has to look at afterwards. Knows the accounts it is given and
 *  nothing of the engine: it plans, and gcse-core.cpp carries the plan out.
 *  Accounts are held together by number.
 *  Design: docs/design/19-chart-editions.md section 5.
 */

#ifndef GCSE_CHART_EDITION_HPP
#define GCSE_CHART_EDITION_HPP

#include <cstdint>
#include <expected>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace gcse::chart
{

/** An account of a chart of accounts. */
struct Account
{
    std::string number;         ///< None for a heading of an older chart.
    std::string name;
    std::string type;           ///< As in the API.
    bool heading = false;
    std::string parent;         ///< The key of what it is under; none at the top.
    std::string vat_box;
    std::string reporting_code;
};

/** What an account is known by: its number; without one, the digits that
 *  its name begins with ("10 Immateriella ..." is 10); without them, its
 *  name. */
std::string key (const Account& account);

/** A name without the account's own number in front of it. */
std::string plain_name (const std::string& name, const std::string& key);

/** An account of the company. */
struct Held : Account
{
    std::string id;
    bool hidden = false;
    bool used = false;          ///< It has lines of vouchers.
    bool balance_sheet = false; ///< Its balance goes on from year to year.
    /** What stands on it at the end of the day before the change, in
     *  hundredths, debit as positive; nothing for an account of the result. */
    int64_t balance = 0;
    bool left = false;          ///< An earlier change marked it as not in the chart.
};

/** What the file of replacements says of an account that is taken away. */
struct Replacement
{
    std::string account;
    std::string by;
    std::string because;        ///< A word of why: same-name, moved, narrower.
    bool look = false;          ///< Not certain: somebody ought to look.
};

/** Something outside the vouchers that names an account. */
struct Pointer
{
    std::string kind;   ///< voucher-template, setting, article, party, bank-account, invoice.
    std::string id;
    std::string name;
    std::string account;        ///< The key of the account.
};

struct Given
{
    std::vector<Held> company;
    std::vector<Account> to;                    ///< The chart to change to.
    /** The chart that the company has now, when the server knows it.
     *  Without it no account can be said to be gone. */
    std::optional<std::vector<Account>> from;
    std::vector<Replacement> replacements;
    std::vector<Pointer> pointers;
};

/** In the new chart and not in the company. */
struct Added
{
    Account account;
};

/** In both, under different names, or a heading that gets its number. */
struct Renamed
{
    std::string id;
    std::string key;
    std::string old_name;
    std::string new_name;
    std::string number;         ///< Given to a heading that had none; else none.
    /** The old name is the new one with the account's number in front. */
    bool only_number = false;
};

/** In both, under different headings. */
struct Moved
{
    std::string id;
    std::string key;
    std::string from;           ///< Keys; none is the top.
    std::string to;
};

/** In both, as different types of account. */
struct Retyped
{
    std::string id;
    std::string key;
    std::string old_type;
    std::string new_type;
    bool changed = false;       ///< Only an account without vouchers.
};

/** In the chart the company has now, and not in the new one. */
struct Gone
{
    std::string id;
    std::string key;
    std::string name;
    bool heading = false;
    bool used = false;
    bool hidden = false;        ///< It was hidden before.
    bool balance_sheet = false;
    int64_t balance = 0;
    std::optional<Replacement> suggested;
};

/** Marked as no longer in the chart by an earlier change, and in the new
 *  one: the mark is taken away. */
struct Back
{
    std::string id;
    std::string key;
    std::string name;
};

/** In neither chart: the company's own. */
struct Own
{
    std::string id;
    std::string key;
    std::string name;
    bool heading = false;
    bool used = false;
    bool hidden = false;
};

struct Plan
{
    std::vector<Added> added;       ///< Those that are under others after them.
    std::vector<Renamed> names;
    std::vector<Moved> places;
    std::vector<Retyped> types;
    std::vector<Gone> gone;
    std::vector<Back> back;
    std::vector<Own> own;
    std::vector<Pointer> look;      ///< What names an account that is gone.
    /** Whether the chart the company has now was known. */
    bool from_known = false;
};

Plan plan (const Given& given);

/** Everything that the plan would do, as a text that is the same for the
 *  same plan: what its etag is made of. */
std::string as_text (const Plan& plan);

/** What somebody chose when the plan was looked at. */
struct Choices
{
    bool all_names = false;                 ///< Every new name is taken.
    std::set<std::string> names;            ///< Else those of these keys.
    /** The account that takes the place of one that is gone, by key. */
    std::map<std::string, std::string> replacements;
    /** The company's own accounts without vouchers are hidden as well. */
    bool hide_own_unused = false;
};

/** A line of the voucher that moves balances. */
struct Line
{
    std::string account;        ///< Key.
    int64_t amount = 0;         ///< Hundredths, debit as positive.
};

/** What is done, in the order it is done. */
struct Work
{
    std::vector<Added> added;
    std::vector<Renamed> names;
    std::vector<Moved> places;
    std::vector<Retyped> types;             ///< Those that are changed.
    std::vector<std::string> hidden;        ///< Ids.
    /** Ids of accounts that are kept and marked as not in the chart, each
     *  with the key of what takes its place, or nothing. */
    std::vector<std::pair<std::string, std::string>> left;
    std::vector<Back> back;                 ///< No longer marked.
    std::vector<Line> moved_balances;       ///< Sums to nothing; may be empty.
};

/** A choice that the plan does not allow. */
struct Wrong
{
    std::string code;
    std::string account;        ///< The key that it is about.
};

std::expected<Work, Wrong> settle (const Plan& plan, const Choices& choices,
                                   const Given& given);

} // namespace gcse::chart

#endif // GCSE_CHART_EDITION_HPP
