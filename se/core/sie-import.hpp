// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file sie-import.hpp
 *  @brief What a SIE file becomes in a company's books: which accounts,
 *  series and vouchers, with which numbers, and what stands in the way.
 *  Knows what the company has (Books), and nothing of the engine: it plans,
 *  and gcse-core.cpp carries the plan out.
 *  Design: docs/design/14-sie-import.md.
 */

#ifndef GCSE_SIE_IMPORT_HPP
#define GCSE_SIE_IMPORT_HPP

#include "chart-roles.hpp"
#include "sie.hpp"

#include <functional>
#include <set>

namespace gcse::sie
{

/** A file with balances is of a company's books, which are posted as they
 *  are; another one holds vouchers, which are entered as preliminary. */
enum class Kind
{
    BOOKS,
    VOUCHERS,
};

/** An account in the company, or in the chart of accounts that gives
 *  headings and types. The types are those of the API. */
struct KnownAccount
{
    std::string name;
    std::string type;
    bool heading = false;
    bool foreign = false;         ///< In another currency than the company's.
    std::string reporting_code;
    bool hidden = false;
};
using KnownAccounts = std::map<std::string, KnownAccount>; ///< By number.

/** What the company has that the file meets. */
struct Books
{
    struct Series
    {
        std::string code;
        bool continuous;
    };

    std::string organisation_number;
    std::string currency = "SEK";
    Date today;
    KnownAccounts accounts;
    /** The accounts of the company's chart that have a part to play: where
     *  the result of a year is, and the equity that it is carried to. */
    chart::Roles roles {};
    std::vector<Series> series;
    std::string default_series = "A";
    std::vector<Year> years;      ///< Those that are set up, in order.
    std::vector<Year> closed;     ///< Those of them that are closed.
    std::optional<Date> lock_date;
    /** Whether there are vouchers from a day through another. */
    std::function<bool (const Date&, const Date&)> any_vouchers;
    /** Whether there are vouchers through a day that are not posted. */
    std::function<bool (const Date&)> any_preliminary;
    /** What the accounts that are not at zero come to before a day. */
    std::function<std::map<std::string, int64_t> (const Date&)> standing;
    /** The next number of a series for a voucher of that day. */
    std::function<int64_t (const std::string&, const Date&)> next_number;
    /** The day that a file with the same content was read in. */
    std::optional<Date> read_before;
};

/** What whoever imports has chosen; the rest is suggested. */
struct Choices
{
    std::optional<Kind> kind;
    /** Series here by those of the file. */
    std::map<std::string, std::string> series;
    /** The number of the account for what the opening balances do not come
     *  to. */
    std::string difference_account;
    std::optional<Date> lock_date;
    /** Date vouchers that are in a posted period the first open day. */
    bool redate = false;
};

struct PlannedObject
{
    std::string dimension;
    std::string code;
    std::string name;
};

struct PlannedRow
{
    std::string account;          ///< By number.
    int64_t amount;
    std::string text;
    std::vector<PlannedObject> objects;
};

struct PlannedAccount
{
    std::string number;
    std::string name;
    std::string type;
    bool heading = false;
    std::string parent;           ///< By number; empty for one at the top.
    std::string reporting_code;
    /** Nothing in the file is on it: it is made, but not offered. */
    bool hidden = false;
};

struct PlannedVoucher
{
    std::string series;
    int64_t number = 0;           ///< 0 for one that is not posted.
    Date date;
    std::string text;
    /** None: the voucher was voided, and is kept as that. */
    std::vector<PlannedRow> rows;
    /** Series and number in the file; or for one that is made from balances
     *  their label, "#IB", and no other begins with "#". */
    std::string origin;
    std::optional<Date> entered;
    std::string signature;
    bool moves_result = false;    ///< Carries the year's result to equity.
    int place = 0;                ///< In the order of entry, from 0.
};

struct PlannedSeries
{
    std::string in_file;
    std::string code;             ///< Here.
    bool make = false;            ///< The company does not have it.
    int vouchers = 0;
    int64_t first = 0;
    int64_t last = 0;
    std::string gaps;             ///< Numbers the file lacks: "5–7, 12".
    /** Numbers of vouchers without rows in the file, which are kept as
     *  voided: "19, 143–152". */
    std::string voided;
    bool renumbered = false;
};

/** An account that has another name here than in the file. */
struct OtherName
{
    std::string number;
    std::string here;
    std::string in_file;
};

/** Why the kind is what it is. */
enum class KindReason
{
    CHOSEN,
    BALANCES,     ///< The file has balances: it is a company's books.
    NO_BALANCES,  ///< The file has vouchers only.
};

/** How what the file says it ends with compares with what its vouchers
 *  come to, and what it opens with with what stands here. */
enum class Agreement
{
    AGREES,
    DIFFERS,
    NOT_IN_FILE,   ///< The file says nothing of it.
    FROM_BALANCES, ///< The vouchers are made from the balances: they agree.
    FROM_FILE,     ///< Of the opening: nothing here before; the file's is used.
    NOT_CHECKED,   ///< A file of vouchers, or one that stops before.
};

struct Difference
{
    std::string account;
    int64_t in_file;
    int64_t here;                 ///< What the vouchers come to.
};

struct Reconciliation
{
    /** The balances (#UB) and results (#RES) of the year of the file. */
    Agreement closing = Agreement::NOT_CHECKED;
    int compared = 0;             ///< Accounts.
    int differing = 0;
    std::vector<Difference> differences; ///< The first ones.
    /** The opening balances (#IB) against what stands here. */
    Agreement opening = Agreement::NOT_CHECKED;
    int opening_differing = 0;
};

/** What a finding is about, for somebody to see what matters. */
enum class Effect
{
    BALANCES,     ///< What is on the accounts, or when.
    NUMBERING,    ///< The numbers of vouchers.
    NONE,         ///< Neither.
};
/** The effect of findings with a code; std::nullopt for one that is not
 *  known. */
std::optional<Effect> effect_of (std::string_view code);

struct Plan
{
    Kind kind = Kind::BOOKS;
    KindReason kind_reason = KindReason::CHOSEN;
    /** Whether the company here has vouchers already. */
    bool has_vouchers = false;
    /** Fiscal years to set up, in order; they may be there already. */
    std::vector<Year> years;
    std::vector<PlannedAccount> accounts; ///< To make: headings first.
    /** Reporting codes for accounts here that have none. */
    std::map<std::string, std::string> reporting_codes;
    std::vector<OtherName> other_names;
    /** Accounts here that are hidden, and that the file uses. */
    std::set<std::string> to_show;
    std::vector<Dimension> dimensions;
    std::vector<PlannedSeries> series; ///< Those of the file.
    /** The series for opening balances and for years that are known by
     *  their balances only; empty if it is not needed. */
    std::string balance_series;
    bool make_balance_series = false;
    /** In the order they are to be posted. */
    std::vector<PlannedVoucher> vouchers;
    int posts = 0;                ///< Those of the file that have rows.
    int64_t difference = 0;       ///< What the opening balances come to.
    std::string difference_account;
    std::optional<Date> lock_date;
    /** Vouchers in a posted period (for Kind::VOUCHERS), and the first open
     *  day. */
    int in_posted_period = 0;
    std::optional<Date> open_day;
    Reconciliation reconciliation;
    /** Those of the reader and those of the plan. */
    std::vector<Finding> findings;
    int more_findings = 0;
    FindingCounts counts;

    bool stopped () const;
    bool to_confirm () const;
};

/** @a chart is a chart of accounts after BAS. */
Plan make_plan (const File& file, const Books& books, const Choices& choices,
                const KnownAccounts& chart);

/** The code of a voucher series: 1 to 8 letters a-z and digits. */
bool series_code_is_valid (std::string_view code);

/** One code for a tax return (SRU) and the like: letters a-z and digits,
 *  or two such with "/" between, the first for a balance above zero and the
 *  second for one below, as in "7411/7510". */
bool reporting_code_is_valid (std::string_view code);

} // namespace gcse::sie

#endif // GCSE_SIE_IMPORT_HPP
