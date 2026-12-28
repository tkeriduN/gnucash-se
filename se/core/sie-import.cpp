// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "sie-import.hpp"

#include <algorithm>
#include <numeric>

namespace gcse::sie
{

namespace
{

using Amounts = std::map<std::string, int64_t>; /* By account; none at zero. */

constexpr int MOST_OF_A_KIND {1000}; /* Findings with the same code. */
constexpr int MOST_DIFFERENCES {1000};
/* What the books keep of the codes of an account, as the engine has it. */
constexpr size_t MOST_REPORTING_CODE {60};
constexpr size_t MOST_RANGES {2000}; /* Characters of a list of numbers. */

/* What the books hold of where a voucher was, and of the objects of a line:
 * one slot each, in which some characters take three. */
constexpr size_t MOST_NAME {500};
constexpr size_t MOST_OBJECTS {3400};

size_t
size_in_slot (const std::string& text)
{
    return text.size () + 1 + 2 * static_cast<size_t> (
        std::count_if (text.begin (), text.end (),
                       [] (char c) { return c == ';' || c == '%'; }));
}

/* Numbers, given in order, as ranges: "5–7, 12". */
class Ranges
{
public:
    void add (int64_t first, int64_t last)
    {
        if (last < first)
            return;
        if (!m_list.empty () && m_list.back ().second + 1 == first)
            m_list.back ().second = last;
        else
            m_list.emplace_back (first, last);
    }

    std::string text () const
    {
        std::string result;
        for (const auto& [first, last] : m_list)
        {
            if (result.size () > MOST_RANGES)
                return result + " ...";
            result += (result.empty () ? "" : ", ") + std::to_string (first) +
                (last > first ? "\u2013" + std::to_string (last) : "");
        }
        return result;
    }

private:
    std::vector<std::pair<int64_t, int64_t>> m_list;
};

Date
day_after (const Date& date, int days)
{
    return Date {std::chrono::sys_days {date} + std::chrono::days {days}};
}

bool
within (const Date& date, const Year& year)
{
    return year.start <= date && date <= year.end;
}

std::string
digits_of (std::string_view text)
{
    std::string result;
    for (auto c : text)
        if (c >= '0' && c <= '9')
            result += c;
    return result;
}

/* Corporate identity numbers without the century that some write first. */
std::string
last_ten (std::string_view number)
{
    auto result {digits_of (number)};
    return result.size () > 10 ? result.substr (result.size () - 10) : result;
}

std::optional<int64_t>
whole_number (std::string_view text)
{
    if (text.empty () || text.size () > 12 ||
        !std::all_of (text.begin (), text.end (),
                      [] (char c) { return c >= '0' && c <= '9'; }))
        return std::nullopt;
    int64_t value {0};
    for (auto c : text)
        value = value * 10 + (c - '0');
    return value;
}

bool
of_result (const std::string& type)
{
    return type == "income" || type == "expense";
}

/* The accounts that BAS has for the result of the year: 8990-8999. */
bool
takes_result (const std::string& number)
{
    return number.size () == 4 && number.starts_with ("899");
}

const char*
type_of_kind (char kind, const std::string& number)
{
    switch (kind)
    {
    case 'T': return "asset";
    case 'S': return number.starts_with ("20") ? "equity" : "liability";
    case 'I': return "income";
    default: return "expense";
    }
}

/* What an account is by its number alone, as in BAS. */
char
kind_of_number (const std::string& number)
{
    switch (number.empty () ? '0' : number[0])
    {
    case '1': return 'T';
    case '2': return 'S';
    case '3': return 'I';
    case '8': return number.size () > 1 && number[1] <= '3' ? 'I' : 'K';
    default: return 'K';
    }
}

/* Names that the standard has for dimensions (8.17), for a file that uses
 * one without saying what it is. */
const std::map<std::string, std::string> standard_dimensions {
    {"1", "Kostnadsställe"}, {"2", "Kostnadsbärare"}, {"6", "Projekt"},
    {"7", "Anställd"}, {"8", "Kund"}, {"9", "Leverantör"}, {"10", "Faktura"}};

class Planner
{
public:
    Planner (const File& file, const Books& books, const Choices& choices,
             const KnownAccounts& chart)
        : m_file {file}, m_books {books}, m_choices {choices}, m_chart {chart}
    {}

    Plan make ()
    {
        if (m_choices.kind)
            m_plan.kind = *m_choices.kind;
        else
        {
            m_plan.kind = m_file.has_balances () ? Kind::BOOKS : Kind::VOUCHERS;
            m_plan.kind_reason = m_file.has_balances () ? KindReason::BALANCES
                                                        : KindReason::NO_BALANCES;
        }
        m_plan.findings = m_file.findings;
        m_plan.more_findings = m_file.more_findings;
        m_plan.counts = m_file.counts;
        if (m_file.stopped ())
            return std::move (m_plan);
        common ();
        declared_accounts ();
        if (m_plan.kind == Kind::BOOKS)
            move ();
        else
            enter ();
        finish_accounts ();
        dimensions ();
        if (m_overflow)
            find (Weight::STOPS, "sie.amount-too-large");
        return std::move (m_plan);
    }

private:
    const File& m_file;
    const Books& m_books;
    const Choices& m_choices;
    const KnownAccounts& m_chart;
    Plan m_plan;
    bool m_overflow = false;
    /* What the file says of its accounts, and those that are made. */
    std::map<std::string, const Account*> m_declared;
    std::set<std::string> m_in_results, m_in_balances;
    std::map<std::string, PlannedAccount> m_make;
    std::set<std::string> m_unknown; /* Said already. */
    std::map<std::pair<std::string, std::string>, std::string> m_object_names;
    std::map<std::string, std::string> m_dimensions_used;
    /* When vouchers were entered: what their places are from. */
    std::vector<std::pair<Date, size_t>> m_entered;

    void find (Weight weight, const char* code, std::string detail = {},
               int line = 0)
    {
        if (++m_plan.counts[{code, weight}] > MOST_OF_A_KIND)
            ++m_plan.more_findings;
        else
            m_plan.findings.push_back ({weight, code, line, std::move (detail)});
    }

    int64_t sum (int64_t a, int64_t b)
    {
        int64_t result;
        /* The least of them has no counterpart with the other sign. */
        if (__builtin_add_overflow (a, b, &result) || result == INT64_MIN)
        {
            m_overflow = true;
            return 0;
        }
        return result;
    }

    void add (Amounts& to, const std::string& account, int64_t amount)
    {
        auto& at {to[account]};
        at = sum (at, amount);
        if (at == 0)
            to.erase (account);
    }

    int64_t total (const Amounts& amounts)
    {
        int64_t result {0};
        for (const auto& [account, amount] : amounts)
            result = sum (result, amount);
        return result;
    }

    /* --- What holds for both kinds ------------------------------------ */

    void common ()
    {
        if (m_books.any_vouchers)
            m_plan.has_vouchers = m_books.any_vouchers (
                Date {std::chrono::year {1}, std::chrono::January,
                      std::chrono::day {1}},
                Date {std::chrono::year {9999}, std::chrono::December,
                      std::chrono::day {31}});
        if (m_file.currency != m_books.currency)
            find (Weight::STOPS, "sie.currency-differs", m_file.currency);
        auto theirs {last_ten (m_file.organisation_number)};
        auto ours {last_ten (m_books.organisation_number)};
        if (!theirs.empty () && !ours.empty () && theirs != ours)
            find (Weight::CONFIRM, "sie.organisation-differs",
                  m_file.organisation_number);
        if (m_books.read_before)
            find (Weight::CONFIRM, "sie.imported-before",
                  format_date (*m_books.read_before));
        for (const auto& [from, to] : m_choices.series)
            if (!series_code_is_valid (to))
                find (Weight::STOPS, "sie.series-invalid", to);
        for (const auto& object : m_file.objects)
            m_object_names[{object.dimension, object.code}] = object.name;
        /* Rows with another day than their voucher get that of the voucher:
         * here a voucher has one. */
        int other_day {0}, line {0};
        for (const auto& voucher : m_file.vouchers)
            if (auto row {std::find_if (voucher.rows.begin (), voucher.rows.end (),
                                        [] (const Row& one)
                                        { return one.date.has_value (); })};
                row != voucher.rows.end () && ++other_day == 1)
                line = row->line;
        if (other_day > 0)
            find (Weight::REMARK, "sie.row-dates-differ",
                  std::to_string (other_day), line);
    }

    /* --- Accounts ----------------------------------------------------- */

    void declared_accounts ()
    {
        for (const auto& account : m_file.accounts)
            m_declared.emplace (account.number, &account);
        for (const auto& one : m_file.results)
            m_in_results.insert (one.account);
        for (const auto* list : {&m_file.opening, &m_file.closing})
            for (const auto& one : *list)
                m_in_balances.insert (one.account);
    }

    std::string type_of (const std::string& number)
    {
        auto declared {m_declared.find (number)};
        char kind {declared == m_declared.end () ? char {} : declared->second->type};
        auto in_chart {m_chart.find (number)};
        bool known {kind != 0 || m_in_results.contains (number) ||
                    m_in_balances.contains (number)};
        bool result {kind ? kind == 'K' || kind == 'I'
                          : m_in_results.contains (number)};
        if (in_chart != m_chart.end () && !in_chart->second.heading &&
            (!known || of_result (in_chart->second.type) == result))
            return in_chart->second.type;
        if (!kind)
        {
            kind = kind_of_number (number);
            if (known && (kind == 'K' || kind == 'I') != result)
                kind = result ? 'K' : 'T';
        }
        return type_of_kind (kind, number);
    }

    /* What an account is here, or will be. */
    std::string type_here (const std::string& number)
    {
        auto here {m_books.accounts.find (number)};
        return here == m_books.accounts.end () ? type_of (number)
                                               : here->second.type;
    }

    void make_account (const std::string& number)
    {
        if (m_books.accounts.contains (number) || m_make.contains (number))
            return;
        auto declared {m_declared.find (number)};
        std::string name {declared == m_declared.end () ? ""
                                                        : declared->second->name};
        if (name.empty ())
            if (auto known {m_chart.find (number)}; known != m_chart.end ())
                name = known->second.name;
        if (name.empty ())
            name = number;
        m_make[number] = {number, name, type_of (number), false, "",
                          reporting_code (number)};
    }

    std::string reporting_code (const std::string& number)
    {
        auto declared {m_declared.find (number)};
        std::string result;
        if (declared == m_declared.end ())
            return result;
        for (const auto& code : declared->second->sru)
        {
            if (!reporting_code_is_valid (code) ||
                result.size () + code.size () + 1 > MOST_REPORTING_CODE)
            {
                find (Weight::REMARK, "sie.reporting-code-not-read",
                      number + ": " + code, declared->second->line);
                continue;
            }
            result += (result.empty () ? "" : " ") + code;
        }
        return result;
    }

    /* An account that a row is on. @return false if it cannot take one. */
    void use_account (const std::string& number, int line)
    {
        if (auto here {m_books.accounts.find (number)};
            here != m_books.accounts.end ())
        {
            if ((here->second.heading || here->second.foreign) &&
                m_unknown.insert (number).second)
                find (Weight::STOPS, here->second.heading
                                         ? "sie.account-is-heading"
                                         : "sie.account-in-other-currency",
                      number, line);
            return;
        }
        if (!m_declared.contains (number) && m_unknown.insert (number).second)
            find (m_plan.kind == Kind::BOOKS ? Weight::REMARK : Weight::STOPS,
                  "sie.account-not-declared", number, line);
        make_account (number);
    }

    void finish_accounts ()
    {
        if (m_plan.kind == Kind::BOOKS)
            for (const auto& account : m_file.accounts)
            {
                make_account (account.number);
                auto here {m_books.accounts.find (account.number)};
                if (here == m_books.accounts.end ())
                    continue;
                if (!account.name.empty () && here->second.name != account.name)
                    m_plan.other_names.push_back (
                        {account.number, here->second.name, account.name});
                if (here->second.reporting_code.empty ())
                    if (auto code {reporting_code (account.number)}; !code.empty ())
                        m_plan.reporting_codes[account.number] = code;
            }

        /* Headings are the groups of BAS, with two digits. Where there are
         * accounts but no such headings, none are made. */
        auto is_group {[] (const std::string& number)
                       { return number.size () == 2; }};
        bool headings {m_books.accounts.empty () ||
                       std::any_of (m_books.accounts.begin (),
                                    m_books.accounts.end (), [&] (const auto& one)
                                    { return one.second.heading &&
                                             is_group (one.first); })};
        std::map<std::string, PlannedAccount> groups;
        for (auto& [number, account] : m_make)
        {
            if (!headings || number.size () < 3)
                continue;
            auto group {number.substr (0, 2)};
            if (auto here {m_books.accounts.find (group)};
                here != m_books.accounts.end ())
            {
                if (here->second.heading)
                    account.parent = group;
                continue;
            }
            auto known {m_chart.find (group)};
            if (known == m_chart.end () || m_make.contains (group))
                continue;
            groups[group] = {group, known->second.name, known->second.type,
                             true, "", ""};
            account.parent = group;
        }
        hide_unused (groups);
        for (auto& [number, account] : groups)
            m_plan.accounts.push_back (std::move (account));
        for (auto& [number, account] : m_make)
            m_plan.accounts.push_back (std::move (account));
    }

    /* Accounts that nothing in the file is on are made hidden, and so are
     * headings with no other; hidden ones here that it uses are shown. */
    void hide_unused (std::map<std::string, PlannedAccount>& groups)
    {
        std::set<std::string> used {m_plan.difference_account};
        for (const auto& voucher : m_plan.vouchers)
            for (const auto& row : voucher.rows)
                used.insert (row.account);
        for (const auto* list : {&m_file.opening, &m_file.closing, &m_file.results})
            for (const auto& one : *list)
                used.insert (one.account);
        for (const auto& one : m_file.periods)
            used.insert (one.account);
        for (const auto& number : used)
            if (auto here {m_books.accounts.find (number)};
                here != m_books.accounts.end () && here->second.hidden)
                m_plan.to_show.insert (number);
        std::set<std::string> shown;
        for (auto& [number, account] : m_make)
        {
            account.hidden = !used.contains (number);
            if (!account.hidden)
                shown.insert (account.parent);
        }
        for (auto& [number, group] : groups)
            group.hidden = !shown.contains (number);
    }

    void dimensions ()
    {
        std::map<std::string, Dimension> all;
        for (const auto& one : m_file.dimensions)
            all[one.number] = one;
        for (const auto& [number, name] : m_dimensions_used)
            all.try_emplace (number, Dimension {number, name, ""});
        for (auto& [number, one] : all)
        {
            auto value {whole_number (number)};
            if (!value || *value < 1 || *value > 999)
            {
                find (Weight::REMARK, "sie.dimension-not-read", number);
                continue;
            }
            one.number = std::to_string (*value);
            if (one.name.empty ())
                one.name = one.number;
            if (!all.contains (one.parent))
                one.parent.clear ();
            m_plan.dimensions.push_back (one);
        }
    }

    /* --- Vouchers ------------------------------------------------------ */

    std::vector<PlannedRow> rows_of (const Voucher& voucher, bool with_zero)
    {
        std::vector<PlannedRow> rows;
        for (const auto& row : voucher.rows)
        {
            if (row.amount == 0 && !with_zero)
                continue;
            use_account (row.account, row.line);
            PlannedRow made {row.account, row.amount, row.text, {}};
            for (const auto& ref : row.objects)
            {
                auto number {whole_number (ref.dimension)};
                if (!number || *number < 1 || *number > 999)
                    continue; /* Said with the dimensions. */
                auto name {m_object_names.find ({ref.dimension, ref.code})};
                made.objects.push_back (
                    {std::to_string (*number), ref.code,
                     name == m_object_names.end () ? "" : name->second});
            }
            size_t size {0};
            for (const auto& one : made.objects)
                size += size_in_slot (one.dimension) + size_in_slot (one.code) +
                    size_in_slot (one.name);
            if (size > MOST_OBJECTS)
                find (Weight::STOPS, "sie.text-too-long", row.account, row.line);
            for (const auto& ref : row.objects)
                if (!m_dimensions_used.contains (ref.dimension))
                {
                    auto standard {standard_dimensions.find (ref.dimension)};
                    m_dimensions_used[ref.dimension] =
                        standard == standard_dimensions.end () ? ""
                                                               : standard->second;
                }
            rows.push_back (std::move (made));
        }
        return rows;
    }

    static std::string name_of (const Voucher& voucher)
    {
        auto between {voucher.series.empty () || voucher.number.empty ()};
        auto name {voucher.series + (between ? "" : " ") + voucher.number};
        /* Not to be taken for one that is made from balances. */
        return name.starts_with ('#') ? "\"" + name + "\"" : name;
    }

    void check_balanced (const Voucher& voucher)
    {
        if (auto off {voucher.sum ()}; off != 0)
            find (Weight::STOPS, "sie.voucher-not-balanced",
                  name_of (voucher) + ": " + format_amount (off), voucher.line);
    }

    /* What a voucher was in the file, to be told what it is here. */
    PlannedVoucher from_file (const Voucher& voucher, std::string series,
                              int64_t number, bool with_zero)
    {
        PlannedVoucher made;
        made.series = std::move (series);
        made.number = number;
        made.date = voucher.date;
        made.text = voucher.text;
        made.rows = rows_of (voucher, with_zero);
        made.origin = name_of (voucher);
        made.entered = voucher.entered;
        made.signature = voucher.signature;
        if (made.origin.size () > MOST_NAME || made.signature.size () > MOST_NAME)
            find (Weight::STOPS, "sie.text-too-long", {}, voucher.line);
        return made;
    }

    /* The order of entry is the order of the days of entry, and that of the
     * plan within a day. */
    void give_places ()
    {
        std::vector<size_t> order (m_plan.vouchers.size ());
        std::iota (order.begin (), order.end (), size_t {0});
        std::stable_sort (order.begin (), order.end (), [this] (size_t a, size_t b)
                          {
                              const auto& one {m_plan.vouchers[a]};
                              const auto& two {m_plan.vouchers[b]};
                              return one.entered.value_or (one.date) <
                                     two.entered.value_or (two.date);
                          });
        for (size_t place = 0; place < order.size (); ++place)
            m_plan.vouchers[order[place]].place = static_cast<int> (place);
    }

    /* --- A file of vouchers -------------------------------------------- */

    bool is_here (const std::string& series) const
    {
        return series == m_books.default_series ||
            std::any_of (m_books.series.begin (), m_books.series.end (),
                         [&] (const Books::Series& one)
                         { return one.code == series; });
    }

    void enter ()
    {
        std::map<std::string, size_t> at;
        if (m_books.lock_date)
            m_plan.open_day = day_after (*m_books.lock_date, 1);
        for (const auto& voucher : m_file.vouchers)
        {
            auto [where, fresh] = at.try_emplace (voucher.series,
                                                  m_plan.series.size ());
            if (fresh)
            {
                PlannedSeries made;
                made.in_file = voucher.series;
                auto chosen {m_choices.series.find (voucher.series)};
                made.code = chosen != m_choices.series.end () ? chosen->second
                    : is_here (voucher.series) ? voucher.series
                    : m_books.default_series;
                if (!is_here (made.code))
                    find (Weight::STOPS, "sie.series-not-here", made.code);
                m_plan.series.push_back (std::move (made));
            }
            auto& series {m_plan.series[where->second]};
            check_balanced (voucher);
            auto made {from_file (voucher, series.code, 0, false)};
            if (made.rows.empty ())
            {
                find (Weight::REMARK, "sie.voucher-without-rows",
                      name_of (voucher), voucher.line);
                continue;
            }
            if (m_plan.open_day && made.date < *m_plan.open_day)
            {
                ++m_plan.in_posted_period;
                if (m_choices.redate)
                {
                    made.text += (made.text.empty () ? "(" : " (") +
                        format_date (made.date) + ")";
                    made.date = *m_plan.open_day;
                }
                else
                    find (Weight::STOPS, "sie.date-in-posted-period",
                          name_of (voucher) + ": " + format_date (made.date),
                          voucher.line);
            }
            ++series.vouchers;
            m_plan.vouchers.push_back (std::move (made));
        }
        m_plan.posts = static_cast<int> (m_plan.vouchers.size ());
        if (m_plan.vouchers.empty ())
            find (Weight::STOPS, "sie.nothing-to-import");
        give_places ();
    }

    /* --- A move -------------------------------------------------------- */

    void move ()
    {
        auto found {m_file.years.find (0)};
        if (found == m_file.years.end ())
            return find (Weight::STOPS, "sie.year-missing");
        auto year {found->second};
        if (!fits (year))
            return;
        if (m_books.any_vouchers (year.start, year.end))
            find (Weight::STOPS, "sie.year-has-vouchers",
                  format_date (year.start) + " – " + format_date (year.end));
        m_plan.years = {year};

        auto before {day_after (year.start, -1)};
        bool earlier {m_books.any_vouchers (
            Date {std::chrono::year {1}, std::chrono::January,
                  std::chrono::day {1}}, before)};
        choose_balance_series ();
        auto opening {balances (m_file.opening, 0)};
        auto& done {m_plan.reconciliation};
        if (earlier)
            compare_opening (opening, before);
        else
        {
            done.opening = m_file.opening_years.contains (0)
                ? Agreement::FROM_FILE : Agreement::NOT_IN_FILE;
            if (!year_before (year, opening))
                open_with (opening, before);
        }

        if (m_file.vouchers.empty ())
            year_by_balances (0, year, last_day (year));
        else
        {
            vouchers_of_year (year);
            compare_closing (opening);
        }
        if (std::all_of (m_plan.vouchers.begin (), m_plan.vouchers.end (),
                         [] (const PlannedVoucher& one)
                         { return one.rows.empty (); }))
            find (Weight::STOPS, "sie.nothing-to-import");
        order_vouchers ();
        choose_lock_date (year);
        what_is_done (year);
    }

    /* What is posted here is posted whatever the lock date is. That it
     * changes what somebody has been done with is for them to say. */
    void what_is_done (const Year& year)
    {
        for (const auto& one : m_books.closed)
            if (std::any_of (m_plan.vouchers.begin (), m_plan.vouchers.end (),
                             [&] (const PlannedVoucher& voucher)
                             { return !voucher.rows.empty () &&
                                      within (voucher.date, one); }))
                find (Weight::CONFIRM, "sie.year-closed",
                      format_date (one.start) + " – " + format_date (one.end));
        if (m_books.any_vouchers (
                day_after (year.end, 1),
                Date {std::chrono::year {9999}, std::chrono::December,
                      std::chrono::day {31}}))
            find (Weight::CONFIRM, "sie.later-vouchers", format_date (year.end));
    }

    /* Whether the year of the file has a place among those here. */
    bool fits (const Year& year)
    {
        auto limit {std::chrono::sys_days {
            (year.start.year () / year.start.month () + std::chrono::months {18}) /
            std::min (year.start.day (), std::chrono::day {28})}};
        auto text {format_date (year.start) + " – " + format_date (year.end)};
        if (std::chrono::sys_days {year.end} >= limit)
        {
            find (Weight::STOPS, "sie.year-too-long", text);
            return false;
        }
        for (const auto& one : m_books.years)
            if (one.start == year.start && one.end == year.end)
                return true;
        for (const auto& one : m_books.years)
            if (one.start <= year.end && year.start <= one.end)
            {
                find (Weight::STOPS, "sie.year-differs",
                      format_date (one.start) + " – " + format_date (one.end));
                return false;
            }
        if (m_books.years.empty () ||
            day_after (m_books.years.back ().end, 1) == year.start)
            return true;
        find (Weight::STOPS, "sie.year-does-not-follow",
              format_date (day_after (m_books.years.back ().end, 1)));
        return false;
    }

    /* The balances of a year for the accounts of the balance sheet. */
    Amounts balances (const std::vector<Balance>& from, int year)
    {
        Amounts result;
        for (const auto& one : from)
            if (one.year == year)
            {
                if (of_result (type_here (one.account)))
                    find (Weight::REMARK, "sie.balance-of-result-account",
                          one.account);
                else
                    add (result, one.account, one.amount);
            }
        return result;
    }
    Amounts results (int year)
    {
        Amounts result;
        for (const auto& one : m_file.results)
            if (one.year == year)
            {
                if (of_result (type_here (one.account)))
                    add (result, one.account, one.amount);
                else
                    find (Weight::REMARK, "sie.result-of-balance-account",
                          one.account);
            }
        return result;
    }

    void choose_balance_series ()
    {
        std::set<std::string> in_file;
        for (const auto& voucher : m_file.vouchers)
        {
            in_file.insert (voucher.series);
            if (auto chosen {m_choices.series.find (voucher.series)};
                chosen != m_choices.series.end ())
                in_file.insert (chosen->second);
        }
        for (int i = 1;; ++i)
        {
            auto code {i == 1 ? std::string {"IB"} : "IB" + std::to_string (i)};
            if (in_file.contains (code) || code == m_books.default_series)
                continue;
            auto here {std::find_if (m_books.series.begin (),
                                     m_books.series.end (),
                                     [&] (const Books::Series& one)
                                     { return one.code == code; })};
            if (here != m_books.series.end () && !here->continuous)
                continue;
            m_plan.balance_series = code;
            m_plan.make_balance_series = here == m_books.series.end ();
            return;
        }
    }

    /* A voucher that the file has as balances only. */
    enum class Of { OPENING, YEAR, MONTH, RESULT };
    void balance_voucher (Of of, const Date& date, const Amounts& amounts)
    {
        if (amounts.empty ())
            return;
        PlannedVoucher made;
        made.series = m_plan.balance_series;
        made.date = date;
        made.moves_result = of == Of::RESULT;
        switch (of)
        {
        case Of::OPENING: made.origin = "#IB"; break;
        case Of::YEAR: made.origin = "#UB"; break;
        case Of::MONTH: made.origin = "#PSALDO"; break;
        case Of::RESULT: made.origin = "#RES"; break;
        }
        for (const auto& [account, amount] : amounts)
        {
            use_account (account, 0);
            made.rows.push_back ({account, amount, "", {}});
        }
        m_plan.vouchers.push_back (std::move (made));
    }

    /* The opening balances as a voucher, with an account for what they do
     * not come to. */
    void open_with (Amounts opening, const Date& date)
    {
        if (auto off {total (opening)}; off != 0)
        {
            m_plan.difference = off;
            auto account {m_choices.difference_account};
            if (account.empty ())
                for (const auto& one : m_books.roles.equity_for_the_result)
                    if (m_declared.contains (one) || m_books.accounts.contains (one))
                    {
                        account = one;
                        break;
                    }
            if (account.empty () && !m_books.roles.equity_for_the_result.empty ())
                account = m_books.roles.equity_for_the_result.front ();
            m_plan.difference_account = account;
            if (!m_declared.contains (account) && !m_chart.contains (account) &&
                !m_books.accounts.contains (account))
                find (Weight::STOPS, "sie.account-unknown", account);
            else
            {
                find (Weight::CONFIRM, "sie.opening-not-balanced",
                      format_amount (off) + " → " + account);
                m_declared.try_emplace (account, account_of_chart (account));
                add (opening, account, -off);
                m_put_on = {{account, -off}};
            }
        }
        balance_voucher (Of::OPENING, date, opening);
    }
    Amounts m_put_on; /* What open_with() added, and where. */

    /* What the balances of a year lack to come to zero. Some programs move
     * the result to equity without saying so among the results: then the
     * balances come to zero by themselves, and the row that the result was
     * moved with is what is missing. */
    int64_t balances_lack (const Amounts& opened, const Amounts& closed,
                           Amounts& result)
    {
        auto changed {sum (total (closed), -total (opened))};
        auto off {sum (changed, total (result))};
        const auto& of_result {m_books.roles.result_of_the_year};
        if (off != 0 && changed == 0 && !of_result.empty () &&
            !result.contains (of_result))
        {
            find (Weight::REMARK, "sie.result-row-missing",
                  of_result + ": " + format_amount (-off));
            m_declared.try_emplace (of_result, account_of_chart (of_result));
            result[of_result] = -off;
            return 0;
        }
        return off;
    }

    /* Accounts of the chart that the file does not have. */
    std::map<std::string, Account> m_from_chart;
    const Account* account_of_chart (const std::string& number)
    {
        auto& made {m_from_chart[number]};
        made.number = number;
        return &made;
    }

    /* What a year changed, as vouchers: what moves its result to equity by
     * itself, and the rest by month where the file has that. */
    void year_changes (int index, const Year& year, const Date& last,
                       const Amounts& opening, const Amounts& closing,
                       const Amounts& results)
    {
        Amounts changes {results};
        for (const auto& [account, amount] : closing)
            add (changes, account, amount);
        for (const auto& [account, amount] : opening)
            add (changes, account, -amount);

        /* By month, if that comes to the same. */
        std::map<std::chrono::year_month, Amounts> months;
        Amounts of_months;
        bool listed {false};
        for (const auto& one : m_file.periods)
            if (one.year == index)
            {
                listed = true;
                add (months[one.period], one.account, one.amount);
                add (of_months, one.account, one.amount);
            }
        bool by_month {listed && of_months == changes};
        for (auto& [month, amounts] : months)
        {
            Date first {month / 1};
            by_month = by_month && total (amounts) == 0 && first <= last &&
                Date {month / std::chrono::last} >= year.start;
        }
        if (listed && !by_month)
            find (Weight::REMARK, "sie.periods-differ");
        if (!by_month)
        {
            months.clear ();
            months[last.year () / last.month ()] = changes;
        }
        for (auto& [month, amounts] : months)
        {
            auto date {std::min (Date {month / std::chrono::last}, last)};
            Amounts moved;
            int64_t result {0};
            for (const auto& [account, amount] : amounts)
                if (takes_result (account) && of_result (type_here (account)))
                {
                    moved[account] = amount;
                    result = sum (result, amount);
                }
            if (result != 0)
                if (auto equity {equity_of (amounts)}; !equity.empty ())
                {
                    add (moved, equity, -result);
                    for (const auto& [account, amount] : moved)
                        add (amounts, account, -amount);
                }
                else
                    moved.clear ();
            else
                moved.clear ();
            balance_voucher (by_month ? Of::MONTH : Of::YEAR, date, amounts);
            balance_voucher (Of::RESULT, date, moved);
        }
    }

    /* The account for equity that the result of a year was moved to. */
    std::string equity_of (const Amounts& amounts)
    {
        for (const auto& one : m_books.roles.equity_for_the_result)
            if (amounts.contains (one))
                return one;
        for (const auto& [account, amount] : amounts)
            if (type_here (account) == "equity")
                return account;
        return {};
    }

    /* The year before that of the file, which is known by its balances. It
     * is read if it holds together with what the file opens with.
     * @return false if it is not. */
    bool year_before (const Year& year, const Amounts& opening)
    {
        auto found {m_file.years.find (-1)};
        if (found == m_file.years.end () || !m_file.closing_years.contains (-1))
            return false;
        auto before {found->second};
        bool right {m_file.opening_years.contains (-1) &&
                    day_after (before.end, 1) == year.start &&
                    std::chrono::sys_days {before.end} -
                            std::chrono::sys_days {before.start} <
                        std::chrono::days {540}};
        for (const auto& one : m_books.years)
            right = right && one.start == before.start && one.end == before.end;
        auto opened {balances (m_file.opening, -1)};
        auto closed {balances (m_file.closing, -1)};
        auto result {results (-1)};
        auto off {balances_lack (opened, closed, result)};
        Amounts moved;
        if (!right || off != 0 || total (opened) != 0 ||
            !same_but_result (opening, closed, total (result), moved))
        {
            find (Weight::REMARK, "sie.year-before-not-read",
                  format_date (before.start) + " – " + format_date (before.end));
            return false;
        }
        m_plan.years.insert (m_plan.years.begin (), before);
        balance_voucher (Of::OPENING, day_after (before.start, -1), opened);
        year_changes (-1, before, before.end, opened, closed, result);
        balance_voucher (Of::RESULT, before.end, moved);
        return true;
    }

    /* Whether what a year opens with is what stood when the one before it
     * ended, but for the result: that has been moved to one account for
     * equity, and @a moved is the voucher for it. */
    bool same_but_result (const Amounts& opening, const Amounts& closed,
                          int64_t result, Amounts& moved)
    {
        Amounts off {opening};
        for (const auto& [account, amount] : closed)
            add (off, account, -amount);
        if (off.empty ())
            return true;
        if (off.size () != 1 || result == 0 || off.begin ()->second != result ||
            type_here (off.begin ()->first) != "equity")
            return false;
        const auto& of_result {m_books.roles.result_of_the_year};
        if (of_result.empty ())
            return false;
        moved[off.begin ()->first] = result;
        moved[of_result] = -result;
        m_declared.try_emplace (of_result, account_of_chart (of_result));
        return true;
    }

    void compare_opening (const Amounts& opening, const Date& before)
    {
        auto& done {m_plan.reconciliation};
        done.opening = Agreement::NOT_IN_FILE;
        if (!m_file.opening_years.contains (0))
            return;
        done.opening = Agreement::AGREES;
        Amounts here;
        int64_t result {0};
        for (const auto& [account, amount] :
             m_books.standing (day_after (before, 1)))
            if (of_result (type_here (account)))
                result = sum (result, amount);
            else
                here[account] = amount;
        Amounts moved;
        if (same_but_result (opening, here, result, moved))
        {
            if (!moved.empty ())
            {
                find (Weight::REMARK, "sie.result-moved",
                      format_amount (-result) + " → " + moved.begin ()->first);
                balance_voucher (Of::RESULT, before, moved);
            }
            return;
        }
        std::set<std::string> accounts;
        for (const auto& [account, amount] : opening)
            accounts.insert (account);
        for (const auto& [account, amount] : here)
            accounts.insert (account);
        auto at {[] (const Amounts& amounts, const std::string& account)
                 {
                     auto one {amounts.find (account)};
                     return one == amounts.end () ? 0 : one->second;
                 }};
        done.opening = Agreement::DIFFERS;
        for (const auto& account : accounts)
            if (at (opening, account) != at (here, account))
            {
                ++done.opening_differing;
                find (Weight::CONFIRM, "sie.opening-differs",
                      account + ": " + format_amount (at (opening, account)) +
                      " / " + format_amount (at (here, account)));
            }
    }

    /* The last day that the balances of a year are from. */
    Date last_day (const Year& year)
    {
        if (m_file.covers && within (*m_file.covers, year))
            return *m_file.covers;
        if (m_books.today >= year.end)
            return year.end;
        if (m_file.written && within (*m_file.written, year))
            return *m_file.written;
        return std::max (m_books.today, year.start);
    }

    void year_by_balances (int index, const Year& year, const Date& last)
    {
        if (!m_file.closing_years.contains (index))
            return;
        auto opened {balances (m_file.opening, index)};
        auto closed {balances (m_file.closing, index)};
        auto result {results (index)};
        /* An opening balance that was put right is what the year began with,
         * if the file ends it that way. */
        if (index == 0 && !m_put_on.empty () &&
            sum (total (closed), total (result)) == 0)
            for (const auto& [account, amount] : m_put_on)
                add (opened, account, amount);
        if (auto off {balances_lack (opened, closed, result)}; off != 0)
            return find (Weight::STOPS, "sie.balances-do-not-add-up",
                         format_amount (off));
        if (index == 0)
            m_plan.reconciliation.closing = Agreement::FROM_BALANCES;
        year_changes (index, year, last, opened, closed, result);
    }

    /* A code for a series that cannot keep the one that it has. */
    std::string propose (const std::string& code, const std::set<std::string>& taken)
    {
        std::string base;
        for (size_t i = 0; i < code.size () && base.size () < 6; ++i)
        {
            auto c {code[i]};
            if (c == '\xc3' && i + 1 < code.size ())
                switch (code[++i])
                {
                case '\x85': case '\x84': c = 'A'; break;
                case '\xa5': case '\xa4': c = 'a'; break;
                case '\x96': c = 'O'; break;
                case '\xb6': c = 'o'; break;
                default: continue;
                }
            if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
                (c >= 'a' && c <= 'z'))
                base += c;
        }
        if (base.empty ())
            base = m_books.default_series;
        auto result {base};
        for (int i = 2; taken.contains (result); ++i)
            result = base.substr (0, 8 - std::to_string (i).size ()) +
                std::to_string (i);
        return result;
    }

    void vouchers_of_year (const Year& year)
    {
        struct Group
        {
            PlannedSeries series;
            std::vector<std::pair<int64_t, const Voucher*>> vouchers;
        };
        std::vector<Group> groups;
        std::map<std::string, size_t> at;
        std::set<std::string> taken {m_plan.balance_series};
        for (const auto& voucher : m_file.vouchers)
        {
            auto [where, fresh] = at.try_emplace (voucher.series, groups.size ());
            if (fresh)
            {
                groups.push_back ({});
                groups.back ().series.in_file = voucher.series;
                /* A series that can keep its code has it, before others are
                 * given one. */
                if (!m_choices.series.contains (voucher.series) &&
                    series_code_is_valid (voucher.series))
                    taken.insert (voucher.series);
            }
            groups[where->second].vouchers.emplace_back (
                whole_number (voucher.number).value_or (0), &voucher);
            check_balanced (voucher);
            if (!within (voucher.date, year))
                find (Weight::STOPS, "sie.date-outside-year",
                      name_of (voucher) + ": " + format_date (voucher.date),
                      voucher.line);
        }
        for (const auto& [from, to] : m_choices.series)
            if (at.contains (from) && !taken.insert (to).second)
                find (Weight::STOPS, "sie.series-taken-twice", to);

        for (auto& group : groups)
        {
            auto& series {group.series};
            if (auto chosen {m_choices.series.find (series.in_file)};
                chosen != m_choices.series.end ())
                series.code = chosen->second;
            else if (series_code_is_valid (series.in_file))
                series.code = series.in_file;
            else
            {
                series.code = propose (series.in_file, taken);
                taken.insert (series.code);
                find (Weight::CONFIRM, "sie.series-renamed",
                      "\"" + series.in_file + "\" → " + series.code);
            }
            series.make = std::none_of (
                m_books.series.begin (), m_books.series.end (),
                [&] (const Books::Series& one) { return one.code == series.code; });
            number_group (series, group.vouchers);
            auto next {series.make ? 1 : m_books.next_number (series.code,
                                                              year.start)};
            if (!group.vouchers.empty () && group.vouchers.front ().first < next)
                find (Weight::STOPS, "sie.series-numbers-used",
                      series.code + " " +
                      std::to_string (group.vouchers.front ().first));
            take_group (series, group.vouchers, next);
            m_plan.series.push_back (series);
        }
    }

    /* Puts vouchers in the order of their numbers, or gives them new ones if
     * those that they have cannot be used. */
    void number_group (PlannedSeries& series,
                       std::vector<std::pair<int64_t, const Voucher*>>& vouchers)
    {
        std::stable_sort (vouchers.begin (), vouchers.end (),
                          [] (const auto& a, const auto& b)
                          { return a.first < b.first; });
        bool usable {vouchers.empty () || vouchers.front ().first > 0};
        for (size_t i = 1; i < vouchers.size (); ++i)
            usable = usable && vouchers[i].first != vouchers[i - 1].first;
        if (usable)
            return;
        series.renumbered = true;
        find (Weight::CONFIRM, "sie.series-renumbered", series.code);
        /* By date, and then in the order of the file. */
        std::sort (vouchers.begin (), vouchers.end (),
                   [] (const auto& a, const auto& b)
                   {
                       if (a.second->date != b.second->date)
                           return a.second->date < b.second->date;
                       return a.second->line < b.second->line;
                   });
        int64_t number {m_books.next_number && !series.make
                        ? m_books.next_number (series.code,
                                               vouchers.front ().second->date)
                        : 1};
        for (auto& one : vouchers)
            one.first = number++;
    }

    void take_group (PlannedSeries& series,
                     const std::vector<std::pair<int64_t, const Voucher*>>& vouchers,
                     int64_t next)
    {
        Ranges gaps, voided;
        for (const auto& [number, voucher] : vouchers)
        {
            auto made {from_file (*voucher, series.code, number, true)};
            gaps.add (next, number - 1);
            next = std::max (next, number + 1);
            if (made.rows.empty ())
            {
                find (Weight::REMARK, "sie.voucher-voided", name_of (*voucher),
                      voucher->line);
                voided.add (number, number);
            }
            else
            {
                if (series.vouchers++ == 0)
                    series.first = number;
                series.last = number;
                ++m_plan.posts;
                made.moves_result = moves_result (made);
            }
            m_plan.vouchers.push_back (std::move (made));
        }
        series.gaps = gaps.text ();
        series.voided = voided.text ();
    }

    bool moves_result (const PlannedVoucher& voucher)
    {
        bool from {false}, to {false};
        for (const auto& row : voucher.rows)
            if (row.amount != 0)
            {
                auto type {type_here (row.account)};
                if (takes_result (row.account) && of_result (type))
                    from = true;
                else if (type == "equity")
                    to = true;
                else
                    return false;
            }
        return from && to;
    }

    /* Whether the balances of the file are what its vouchers come to. */
    void compare_closing (const Amounts& opening)
    {
        auto& done {m_plan.reconciliation};
        if (!m_file.closing_years.contains (0))
        {
            done.closing = Agreement::NOT_IN_FILE;
            return;
        }
        Amounts come_to {opening}, changed;
        for (const auto& voucher : m_file.vouchers)
            for (const auto& row : voucher.rows)
                add (of_result (type_here (row.account)) ? changed : come_to,
                     row.account, row.amount);
        compare (balances (m_file.closing, 0), come_to);
        compare (results (0), changed);
        done.closing = done.differing > 0 ? Agreement::DIFFERS : Agreement::AGREES;
        if (done.differing > 0)
            find (Weight::CONFIRM, "sie.closing-differs",
                  std::to_string (done.differing));
    }
    void compare (const Amounts& said, const Amounts& come_to)
    {
        auto& done {m_plan.reconciliation};
        std::set<std::string> accounts;
        for (const auto* amounts : {&said, &come_to})
            for (const auto& [account, amount] : *amounts)
                accounts.insert (account);
        for (const auto& account : accounts)
        {
            ++done.compared;
            auto in_file {said.find (account)};
            auto here {come_to.find (account)};
            Difference one {account, in_file == said.end () ? 0 : in_file->second,
                            here == come_to.end () ? 0 : here->second};
            if (one.in_file == one.here)
                continue;
            if (++done.differing <= MOST_DIFFERENCES)
                done.differences.push_back (std::move (one));
        }
    }

    void order_vouchers ()
    {
        /* Those of the balance series are in the order they were made. */
        if (std::none_of (m_plan.vouchers.begin (), m_plan.vouchers.end (),
                          [this] (const PlannedVoucher& one)
                          { return one.series == m_plan.balance_series; }))
        {
            m_plan.balance_series.clear ();
            m_plan.make_balance_series = false;
        }
        int64_t number {0};
        for (auto& voucher : m_plan.vouchers)
            if (voucher.number == 0)
            {
                if (number == 0)
                    number = m_plan.make_balance_series
                        ? 1 : m_books.next_number (voucher.series, voucher.date);
                voucher.number = number++;
            }
        give_places ();
    }

    void choose_lock_date (const Year& year)
    {
        std::optional<Date> last;
        for (const auto& voucher : m_plan.vouchers)
            if (!voucher.rows.empty () && voucher.date <= m_books.today &&
                (!last || *last < voucher.date))
                last = voucher.date;
        if (m_choices.lock_date)
        {
            last = m_choices.lock_date;
            if (*last > m_books.today || *last < day_after (year.start, -1))
                find (Weight::STOPS, "sie.lock-date-invalid", format_date (*last));
        }
        if (m_books.lock_date && (!last || *last < *m_books.lock_date))
            last = m_books.lock_date;
        m_plan.lock_date = last;
        if (last && m_books.any_preliminary (*last))
            find (Weight::STOPS, "sie.preliminary-before-lock-date",
                  format_date (*last));
    }
};

} // namespace

bool
series_code_is_valid (std::string_view code)
{
    return !code.empty () && code.size () <= 8 &&
        std::all_of (code.begin (), code.end (), [] (char c)
                     { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                              (c >= 'A' && c <= 'Z'); });
}

bool
reporting_code_is_valid (std::string_view code)
{
    auto letters {[] (std::string_view part)
                  {
                      return !part.empty () &&
                          std::all_of (part.begin (), part.end (), [] (char c)
                                       { return (c >= '0' && c <= '9') ||
                                                (c >= 'a' && c <= 'z') ||
                                                (c >= 'A' && c <= 'Z'); });
                  }};
    auto slash {code.find ('/')};
    if (slash == std::string_view::npos)
        return letters (code);
    return letters (code.substr (0, slash)) && letters (code.substr (slash + 1));
}

std::optional<Effect>
effect_of (std::string_view code)
{
    using enum Effect;
    static const std::map<std::string_view, Effect> effects {
        /* The reader. */
        {"sie.not-a-sie-file", NONE}, {"sie.type-unknown", NONE},
        {"sie.cut-short", BALANCES}, {"sie.checksum-wrong", BALANCES},
        {"sie.line-too-long", NONE}, {"sie.text-too-long", NONE},
        {"sie.record-malformed", BALANCES}, {"sie.row-outside-voucher", BALANCES},
        {"sie.date-invalid", BALANCES}, {"sie.amount-invalid", BALANCES},
        {"sie.control-characters", NONE}, {"sie.quote-unclosed", NONE},
        {"sie.object-list-odd", NONE}, {"sie.read-before", NONE},
        {"sie.budget-not-read", NONE}, {"sie.changed-rows", NONE},
        {"sie.unknown-record", NONE}, {"sie.year-unreadable", NONE},
        {"sie.account-twice", NONE}, {"sie.account-type-unknown", BALANCES},
        {"sie.voucher-not-ended", BALANCES},
        /* The plan. */
        {"sie.amount-too-large", BALANCES}, {"sie.currency-differs", BALANCES},
        {"sie.organisation-differs", NONE}, {"sie.imported-before", BALANCES},
        {"sie.series-invalid", NUMBERING}, {"sie.series-taken-twice", NUMBERING},
        {"sie.series-not-here", NUMBERING}, {"sie.series-numbers-used", NUMBERING},
        {"sie.series-renamed", NUMBERING}, {"sie.series-renumbered", NUMBERING},
        {"sie.row-dates-differ", BALANCES}, {"sie.account-not-declared", NONE},
        {"sie.account-unknown", BALANCES}, {"sie.account-is-heading", BALANCES},
        {"sie.account-in-other-currency", BALANCES},
        {"sie.reporting-code-not-read", NONE}, {"sie.dimension-not-read", NONE},
        {"sie.voucher-not-balanced", BALANCES}, {"sie.voucher-without-rows", NONE},
        {"sie.voucher-voided", NUMBERING},
        {"sie.date-in-posted-period", BALANCES}, {"sie.date-outside-year", BALANCES},
        {"sie.nothing-to-import", NONE}, {"sie.year-missing", NONE},
        {"sie.year-too-long", NONE}, {"sie.year-differs", NONE},
        {"sie.year-does-not-follow", NONE}, {"sie.year-has-vouchers", BALANCES},
        {"sie.year-before-not-read", BALANCES},
        {"sie.balances-do-not-add-up", BALANCES},
        {"sie.balance-of-result-account", BALANCES},
        {"sie.result-of-balance-account", BALANCES},
        {"sie.opening-not-balanced", BALANCES}, {"sie.opening-differs", BALANCES},
        {"sie.closing-differs", BALANCES}, {"sie.result-row-missing", BALANCES},
        {"sie.result-moved", BALANCES}, {"sie.periods-differ", BALANCES},
        {"sie.year-closed", BALANCES}, {"sie.later-vouchers", NUMBERING},
        {"sie.lock-date-invalid", NONE},
        {"sie.preliminary-before-lock-date", NUMBERING},
    };
    auto found {effects.find (code)};
    if (found == effects.end ())
        return std::nullopt;
    return found->second;
}

bool
Plan::stopped () const
{
    return std::any_of (findings.begin (), findings.end (), [] (const Finding& one)
                        { return one.weight == Weight::STOPS; });
}

bool
Plan::to_confirm () const
{
    return std::any_of (findings.begin (), findings.end (), [] (const Finding& one)
                        { return one.weight == Weight::CONFIRM; });
}

Plan
make_plan (const File& file, const Books& books, const Choices& choices,
           const KnownAccounts& chart)
{
    return Planner {file, books, choices, chart}.make ();
}

} // namespace gcse::sie
