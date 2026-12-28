// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "sru.hpp"

#include <boost/json.hpp>

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>

namespace gcse::sru
{

namespace
{

namespace json = boost::json;

std::string
text_of (const json::string& string)
{
    return {string.data (), string.size ()};
}

/* The string of a member; empty if it is not there or not a string. */
std::string
string_in (const json::object& object, std::string_view name)
{
    auto value = object.if_contains (name);
    auto string = value ? value->if_string () : nullptr;
    return string ? text_of (*string) : std::string {};
}

bool
is_code (std::string_view text)
{
    return text.size () == 4 &&
        std::all_of (text.begin (), text.end (),
                     [] (char c) { return c >= '0' && c <= '9'; });
}

/* The number that four digits are. */
int
number_of (std::string_view digits)
{
    int value {0};
    for (auto c : digits)
        value = value * 10 + (c - '0');
    return value;
}

/* "1000-1079" or "1088": nothing if it is neither. */
std::optional<std::pair<int, int>>
range_of (std::string_view text)
{
    auto dash {text.find ('-')};
    auto first {text.substr (0, dash)};
    auto last {dash == std::string_view::npos ? first : text.substr (dash + 1)};
    if (!is_code (first) || !is_code (last) ||
        number_of (last) < number_of (first))
        return std::nullopt;
    return std::pair {number_of (first), number_of (last)};
}

std::optional<int>
account_number (std::string_view number)
{
    return is_code (number) ? std::optional {number_of (number)} : std::nullopt;
}

bool
of_balance (const Field& field)
{
    return field.part == "assets" || field.part == "equity-liabilities";
}

} // namespace

/* --- Forms ------------------------------------------------------------ */

const Field*
Form::find (std::string_view code) const
{
    auto found {std::find_if (fields.begin (), fields.end (),
                              [code] (const Field& field)
                              { return field.code == code; })};
    return found == fields.end () ? nullptr : &*found;
}

bool
Form::one_row (std::string_view income, std::string_view cost) const
{
    return std::any_of (pairs.begin (), pairs.end (), [&] (const auto& pair)
                        { return pair.first == income && pair.second == cost; });
}

std::expected<Form, std::string>
form_from_json (std::string_view text)
{
    boost::system::error_code failure;
    auto document = json::parse (text, failure);
    if (failure)
        return std::unexpected ("it is not JSON: " + failure.message ());
    auto root = document.if_object ();
    auto version = root ? root->if_contains ("format") : nullptr;
    if (!version || !version->is_int64 () || version->as_int64 () != 1)
        return std::unexpected ("its \"format\" is not 1");

    Form form;
    form.form = string_in (*root, "form");
    form.period = string_in (*root, "period");
    form.first_day = string_in (*root, "first_day");
    form.last_day = string_in (*root, "last_day");
    if (form.form.empty ())
        return std::unexpected ("it has no \"form\"");
    if (form.period.size () != 6 || !is_code (form.period.substr (0, 4)) ||
        form.period[4] != 'P' || form.period[5] < '1' || form.period[5] > '4')
        return std::unexpected ("its \"period\" is not like 2026P4");
    if (!is_code (form.first_day) || !is_code (form.last_day))
        return std::unexpected ("it has no \"first_day\" and \"last_day\"");

    auto list = root->if_contains ("fields");
    if (!list || !list->is_array () || list->as_array ().empty ())
        return std::unexpected ("it has no \"fields\"");
    for (const auto& item : list->as_array ())
    {
        auto object = item.if_object ();
        Field field;
        field.code = object ? string_in (*object, "code") : std::string {};
        if (!is_code (field.code))
            return std::unexpected ("a field has no \"code\" of four digits");
        auto wrong {[&] (std::string_view what) {
            return std::unexpected ("the field " + field.code + " " +
                                    std::string {what});
        }};
        if (form.find (field.code) || field.code == form.first_day ||
            field.code == form.last_day)
            return wrong ("is there twice");
        field.row = string_in (*object, "row");
        field.part = string_in (*object, "part");
        if (field.row.empty ())
            return wrong ("has no \"row\"");
        if (field.part != "assets" && field.part != "equity-liabilities" &&
            field.part != "result" && field.part != "year")
            return wrong ("has an unknown \"part\"");
        auto negative = object->if_contains ("negative");
        if (!negative || !negative->is_bool ())
            return wrong ("has no \"negative\" that is true or false");
        field.negative = negative->as_bool ();
        auto sign {string_in (*object, "sign")};
        if (sign != "*" && sign != "+" && sign != "-")
            return wrong ("has a \"sign\" that is not *, + or -");
        field.sign = sign[0];
        if (of_balance (field) && field.sign != '*')
            return wrong ("is of the balance sheet and has a sign");
        auto title = object->if_contains ("title");
        if (auto titles = title ? title->if_object () : nullptr)
        {
            field.title_sv = string_in (*titles, "sv");
            field.title_en = string_in (*titles, "en");
        }
        if (field.title_sv.empty () || field.title_en.empty ())
            return wrong ("has no \"title\" in sv and en");
        form.fields.push_back (std::move (field));
    }

    if (auto pairs = root->if_contains ("pairs"))
    {
        if (!pairs->is_array ())
            return std::unexpected ("its \"pairs\" is not a list");
        for (const auto& item : pairs->as_array ())
        {
            auto two = item.if_array ();
            if (!two || two->size () != 2 || !(*two)[0].is_string () ||
                !(*two)[1].is_string ())
                return std::unexpected ("a pair is not two codes");
            auto income {text_of ((*two)[0].as_string ())};
            auto cost {text_of ((*two)[1].as_string ())};
            auto first {form.find (income)}, second {form.find (cost)};
            if (!first || !second || first->sign != '+' || second->sign != '-' ||
                first->part != second->part)
                return std::unexpected ("the pair " + income + "/" + cost +
                                        " is not a field for income and one "
                                        "for a cost of the same part");
            form.pairs.emplace_back (income, cost);
        }
    }

    auto result = root->if_contains ("result");
    auto named = result ? result->if_object () : nullptr;
    if (!named)
        return std::unexpected ("it has no \"result\"");
    form.profit = string_in (*named, "profit");
    form.loss = string_in (*named, "loss");
    form.equity = string_in (*named, "equity");
    auto profit {form.find (form.profit)};
    auto loss {form.loss.empty () ? nullptr : form.find (form.loss)};
    auto equity {form.find (form.equity)};
    if (!profit || profit->part != "year")
        return std::unexpected ("the \"profit\" of its result is not a field "
                                "of the part year");
    if (!form.loss.empty () && (!loss || loss->part != "year"))
        return std::unexpected ("the \"loss\" of its result is not a field of "
                                "the part year");
    if (form.loss.empty () && !profit->negative)
        return std::unexpected ("its result has no \"loss\", and the field of "
                                "the profit takes no negative amount");
    if (!equity || equity->part != "equity-liabilities")
        return std::unexpected ("the \"equity\" of its result is not a field "
                                "of the part equity-liabilities");
    for (const auto& field : form.fields)
        if (field.part == "year" && field.code != form.profit &&
            field.code != form.loss)
            return std::unexpected ("the field " + field.code + " is of the "
                                    "part year and is not named by the result");
    return form;
}

std::string
period_of (const Date& last_day)
{
    auto month {static_cast<unsigned> (last_day.month ())};
    int part {month <= 4 ? 1 : month <= 6 ? 2 : month <= 8 ? 3 : 4};
    char buffer[24];
    std::snprintf (buffer, sizeof buffer, "%04dP%d",
                   static_cast<int> (last_day.year ()), part);
    return buffer;
}

const Form*
form_for (std::span<const Form> forms, std::string_view form,
          std::string_view period)
{
    const Form* best {nullptr};
    const Form* first {nullptr};
    for (const auto& one : forms)
    {
        if (one.form != form)
            continue;
        if (one.period <= period && (!best || best->period < one.period))
            best = &one;
        if (!first || one.period < first->period)
            first = &one;
    }
    return best ? best : first;
}

/* --- From account to field -------------------------------------------- */

std::string_view
Table::code_of (std::string_view number) const
{
    auto value {account_number (number)};
    if (!value)
        return {};
    for (const auto& span : spans)
        if (span.first <= *value && *value <= span.last)
            return span.code;
    return {};
}

const Table::Review*
Table::to_review (std::string_view number) const
{
    auto value {account_number (number)};
    if (!value)
        return nullptr;
    for (const auto& one : review)
        for (const auto& [first, last] : one.accounts)
            if (first <= *value && *value <= last)
                return &one;
    return nullptr;
}

std::expected<Table, std::string>
table_from_json (std::string_view text)
{
    boost::system::error_code failure;
    auto document = json::parse (text, failure);
    if (failure)
        return std::unexpected ("it is not JSON: " + failure.message ());
    auto root = document.if_object ();
    auto version = root ? root->if_contains ("format") : nullptr;
    if (!version || !version->is_int64 () || version->as_int64 () != 1)
        return std::unexpected ("its \"format\" is not 1");

    Table table;
    table.id = string_in (*root, "id");
    table.form = string_in (*root, "form");
    if (table.id.empty () || table.form.empty ())
        return std::unexpected ("it has no \"id\" and \"form\"");
    auto codes = root->if_contains ("codes");
    if (!codes || !codes->is_object () || codes->as_object ().empty ())
        return std::unexpected ("it has no \"codes\"");
    for (const auto& member : codes->as_object ())
    {
        std::string code (member.key ().data (), member.key ().size ());
        auto slash {code.find ('/')};
        bool right {slash == std::string::npos
                        ? is_code (code)
                        : is_code (std::string_view {code}.substr (0, slash)) &&
                          is_code (std::string_view {code}.substr (slash + 1))};
        if (!right)
            return std::unexpected ("the code " + code + " is not a field "
                                    "code, or two with / between");
        auto ranges = member.value ().if_array ();
        if (!ranges || ranges->empty ())
            return std::unexpected ("the code " + code + " has no accounts");
        for (const auto& item : *ranges)
        {
            auto range {item.is_string () ? range_of (text_of (item.as_string ()))
                                          : std::nullopt};
            if (!range)
                return std::unexpected ("the code " + code + " has accounts "
                                        "that are not like 1000-1079 or 1088");
            for (const auto& span : table.spans)
                if (range->first <= span.last && span.first <= range->second)
                    return std::unexpected (
                        "the accounts " + std::to_string (range->first) + "-" +
                        std::to_string (range->second) + " of the code " +
                        code + " are also of the code " + span.code);
            table.spans.push_back ({range->first, range->second, code});
        }
    }
    std::sort (table.spans.begin (), table.spans.end (),
               [] (const Table::Span& a, const Table::Span& b)
               { return a.first < b.first; });

    if (auto review = root->if_contains ("review"))
    {
        if (!review->is_array ())
            return std::unexpected ("its \"review\" is not a list");
        for (const auto& item : review->as_array ())
        {
            auto object = item.if_object ();
            auto accounts = object ? object->if_contains ("accounts") : nullptr;
            auto why = object ? object->if_contains ("why") : nullptr;
            if (!accounts || !accounts->is_array () || !why || !why->is_object ())
                return std::unexpected ("a part of its \"review\" has no "
                                        "\"accounts\" and \"why\"");
            Table::Review one;
            for (const auto& account : accounts->as_array ())
            {
                auto range {account.is_string ()
                                ? range_of (text_of (account.as_string ()))
                                : std::nullopt};
                if (!range)
                    return std::unexpected ("its \"review\" has accounts that "
                                            "are not like 1000-1079 or 1088");
                one.accounts.push_back (*range);
            }
            one.why_sv = string_in (why->as_object (), "sv");
            one.why_en = string_in (why->as_object (), "en");
            if (one.accounts.empty () || one.why_sv.empty () ||
                one.why_en.empty ())
                return std::unexpected ("a part of its \"review\" has no "
                                        "accounts, or no reason in sv and en");
            table.review.push_back (std::move (one));
        }
    }
    return table;
}

std::string_view
code_for (const Form& form, std::string_view codes)
{
    while (!codes.empty ())
    {
        auto space {codes.find (' ')};
        auto one {codes.substr (0, space)};
        codes = space == std::string_view::npos ? std::string_view {}
                                                : codes.substr (space + 1);
        auto slash {one.find ('/')};
        if (slash == std::string_view::npos)
        {
            if (form.find (one))
                return one;
            continue;
        }
        auto income {form.find (one.substr (0, slash))};
        auto cost {form.find (one.substr (slash + 1))};
        if (income && cost && income->sign == '+' && cost->sign == '-' &&
            income->part == cost->part)
            return one;
    }
    return {};
}

/* --- The rows of a year ------------------------------------------------ */

const Row*
Statement::find (std::string_view code) const
{
    auto found {std::find_if (rows.begin (), rows.end (), [code] (const Row& row)
                              { return row.code == code; })};
    return found == rows.end () ? nullptr : &*found;
}

bool
Statement::stopped () const
{
    return std::any_of (findings.begin (), findings.end (),
                        [] (const Finding& finding) { return finding.stops; });
}

Statement
work_out (const Form& form, std::span<const AccountAmount> accounts,
          int fraction)
{
    Statement result;
    std::map<std::string_view, size_t> places;
    for (const auto& field : form.fields)
    {
        places.emplace (field.code, result.rows.size ());
        result.rows.push_back ({field.code});
    }
    auto row_of {[&] (const Field& field) -> Row&
                 { return result.rows[places.at (field.code)]; }};
    /* An amount as the row of the field has it. */
    auto in_sign {[] (const Field& field, int64_t debit) {
        return field.part == "assets" || field.sign == '-' ? debit : -debit;
    }};
    auto add {[&] (const Field& field, const AccountAmount& account) {
        auto amount {in_sign (field, account.amount)};
        auto& row {row_of (field)};
        row.exact += amount;
        row.accounts.push_back ({account.id, account.number, account.name,
                                 amount});
    }};

    /* The accounts of a pair that is one row go the way of their sum. */
    struct Group
    {
        const Field* income;
        const Field* cost;
        int64_t credit {0};
        std::vector<const AccountAmount*> accounts {};
    };
    std::map<std::string_view, Group> groups;
    std::vector<std::string> without, other_part;
    int64_t debit_of_balance {0};

    for (const auto& account : accounts)
    {
        if (account.balance)
            debit_of_balance += account.amount;
        auto code {code_for (form, account.codes)};
        if (code.empty ())
        {
            if (!account.balance)
                result.result -= account.amount;
            if (account.amount != 0)
                without.push_back (account.number);
            continue;
        }
        auto slash {code.find ('/')};
        auto first {form.find (code.substr (0, slash))};
        auto second {slash == std::string_view::npos
                         ? nullptr : form.find (code.substr (slash + 1))};
        if (first->part == "year")
        {
            /* Where the result of the year is moved from: it is not a part
             * of the result. */
            if (account.balance && account.amount != 0)
                other_part.push_back (account.number);
            continue;
        }
        if (!account.balance)
            result.result -= account.amount;
        if (of_balance (*first) != account.balance)
        {
            if (account.amount != 0)
                other_part.push_back (account.number);
            continue;
        }
        if (account.amount == 0)
            continue;
        if (!second)
            add (*first, account);
        else if (form.one_row (first->code, second->code))
        {
            auto& group {groups.try_emplace (code, Group {first, second})
                             .first->second};
            group.credit -= account.amount;
            group.accounts.push_back (&account);
        }
        else
            add (account.amount < 0 ? *first : *second, account);
    }
    for (const auto& [code, group] : groups)
        for (auto account : group.accounts)
            add (group.credit >= 0 ? *group.income : *group.cost, *account);
    /* The groups were added after the others: put each row in the order
     * of the account numbers again. */
    for (auto& row : result.rows)
        std::stable_sort (row.accounts.begin (), row.accounts.end (),
                          [] (const RowAccount& a, const RowAccount& b)
                          { return a.number < b.number; });

    if (form.loss.empty () || result.result >= 0)
        row_of (*form.find (form.profit)).exact = result.result;
    else
        row_of (*form.find (form.loss)).exact = -result.result;

    bool result_added {false};
    if (debit_of_balance != 0 && debit_of_balance == result.result)
    {
        auto& row {row_of (*form.find (form.equity))};
        row.exact += result.result;
        row.result_added = result.result;
        result_added = true;
    }
    for (const auto& field : form.fields)
    {
        auto& row {row_of (field)};
        if (field.part == "assets")
            result.assets += row.exact;
        else if (field.part == "equity-liabilities")
            result.equity_liabilities += row.exact;
        row.amount = vat::whole (row.exact, fraction);
    }

    if (!without.empty ())
        result.findings.push_back ({"sru.account-without-code", true, without});
    if (!other_part.empty ())
        result.findings.push_back ({"sru.code-of-other-part", true, other_part});
    if (debit_of_balance != 0 && !result_added)
        result.findings.push_back ({"sru.balance-differs", true, {}, {},
                                    debit_of_balance});
    constexpr int64_t most {999'999'999'999};
    std::vector<std::string> negative, large;
    for (const auto& field : form.fields)
    {
        const auto& row {row_of (field)};
        if (row.amount < 0 && !field.negative)
            negative.push_back (field.code);
        if (row.amount > most || row.amount < -most)
            large.push_back (field.code);
    }
    if (!negative.empty ())
        result.findings.push_back ({"sru.negative-not-allowed", true, {},
                                    negative});
    if (!large.empty ())
        result.findings.push_back ({"sru.amount-too-large", true, {}, large});
    if (result_added)
        result.findings.push_back ({"sru.result-not-moved", false, {}, {},
                                    result.result});
    return result;
}

std::string_view
remark_text (std::string_view id, std::string_view language)
{
    struct Text
    {
        std::string_view id;
        std::string_view sv;
        std::string_view en;
    };
    static constexpr Text texts[] {
        {"sru.form-unknown",
         "Företaget har ingen företagsform som det finns ett räkenskapsschema "
         "för.",
         "The company has no form that there are rows for."},
        {"sru.account-without-code",
         "Det finns konton med belopp som saknar fältkod i blanketten.",
         "There are accounts with amounts that have no field code of the "
         "form."},
        {"sru.code-of-other-part",
         "Det finns balanskonton med en fältkod i resultaträkningen, eller "
         "resultatkonton med en fältkod i balansräkningen.",
         "There are accounts of the balance sheet with a field code of the "
         "income statement, or the other way round."},
        {"sru.balance-differs",
         "Tillgångarna skiljer sig från eget kapital och skulder med något "
         "annat än årets resultat. Tidigare års resultat kan vara oförda.",
         "The assets differ from equity and liabilities by something else "
         "than the result of the year. The result of an earlier year may not "
         "have been moved."},
        {"sru.negative-not-allowed",
         "Ett fält som inte får vara negativt har fått ett negativt belopp.",
         "A field that takes no negative amount has got one."},
        {"sru.amount-too-large",
         "Ett belopp har fler siffror än blanketten tar emot.",
         "An amount has more digits than the form takes."},
        {"sru.year-not-ended",
         "Räkenskapsåret är inte slut.",
         "The fiscal year has not ended."},
        {"sru.year-not-posted",
         "Räkenskapsåret är inte bokfört till och med sin sista dag.",
         "The fiscal year is not posted through its last day."},
        {"sru.identity-missing",
         "Organisationsnumret saknas eller är fel. För en enskild firma "
         "skrivs personnumret med sekel.",
         "The organisation number is missing or wrong. That of a sole trader "
         "is written with its century."},
        {"sru.sender-incomplete",
         "Företagets namn, postnummer eller postort saknas.",
         "The name, the postal code or the town of the company is missing."},
        {"sru.not-in-kronor",
         "Bokföringen är inte i svenska kronor.",
         "The books are not in Swedish kronor."},
        {"sru.result-not-moved",
         "Årets resultat är inte omfört till eget kapital. Det har lagts "
         "till raden för eget kapital.",
         "The result of the year has not been moved to equity. It has been "
         "added to the row for equity."},
        {"sru.fields-of-other-period",
         "Fälten är de som gäller en annan period. Skatteverkets fält för "
         "årets period finns inte i den här versionen av programmet.",
         "The fields are those of another period. Skatteverket's fields for "
         "the period of the year are not in this version of the program."},
        {"sru.changed",
         "Bokföringen ger något annat än det som senast sparades som "
         "lämnat.",
         "The books give something else than what was last saved as "
         "filed."}};
    for (const auto& text : texts)
        if (text.id == id)
            return language == "en" ? text.en : text.sv;
    return {};
}

/* --- The company ------------------------------------------------------ */

namespace
{

/* The digits of a number that has nothing but digits, hyphens, blanks and
 * a plus sign. */
std::optional<std::string>
digits_of (std::string_view text)
{
    std::string digits;
    for (auto c : text)
        if (c >= '0' && c <= '9')
            digits += c;
        else if (c != '-' && c != ' ' && c != '+')
            return std::nullopt;
    return digits;
}

/* The check digit of the ten digits of a Swedish identity number. */
bool
check_digit_agrees (std::string_view ten)
{
    int sum {0};
    for (size_t i = 0; i < 10; ++i)
    {
        int digit {(ten[i] - '0') * (i % 2 == 0 ? 2 : 1)};
        sum += digit / 10 + digit % 10;
    }
    return sum % 10 == 0;
}

} // namespace

std::string
suggested_legal_form (std::string_view organisation_number,
                std::string_view chart_template)
{
    std::string by_number;
    if (auto digits {digits_of (organisation_number)})
    {
        bool person {false}, legal {false};
        if (digits->size () == 12)
        {
            person = !digits->starts_with ("16");
            legal = !person;
            digits->erase (0, 2);
        }
        else if (digits->size () == 10)
        {
            /* A legal person's number has 20 or more where a person's has
             * the month. */
            legal = (*digits)[2] >= '2';
            person = !legal;
        }
        if (person)
            by_number = "sole-trader";
        else if (legal && (*digits)[0] == '5')
            by_number = "limited-company";
        else if (legal)
            return {}; /* Another kind of legal person. */
    }
    std::string by_chart;
    if (chart_template.find ("-ab-") != std::string_view::npos ||
        chart_template.ends_with ("-ab"))
        by_chart = "limited-company";
    else if (chart_template.ends_with ("-ef") ||
             chart_template.find ("-ef-") != std::string_view::npos)
        by_chart = "sole-trader";
    if (by_number.empty ())
        return by_chart;
    if (by_chart.empty () || by_chart == by_number)
        return by_number;
    return {};
}

std::string_view
form_of_legal_form (std::string_view legal_form)
{
    if (legal_form == "limited-company")
        return "INK2R";
    if (legal_form == "sole-trader")
        return "NE";
    return {};
}

std::optional<std::string>
identity (std::string_view number, bool person)
{
    auto digits {digits_of (number)};
    if (!digits)
        return std::nullopt;
    if (person)
    {
        if (digits->size () != 12 ||
            (!digits->starts_with ("18") && !digits->starts_with ("19") &&
             !digits->starts_with ("20")))
            return std::nullopt;
    }
    else if (digits->size () == 10)
        digits->insert (0, "16");
    else if (digits->size () != 12 || !digits->starts_with ("16"))
        return std::nullopt;
    if (!check_digit_agrees (std::string_view {*digits}.substr (2)))
        return std::nullopt;
    return digits;
}

/* --- The files -------------------------------------------------------- */

namespace
{

constexpr std::string_view line_end {"\r\n"};

/* UTF-8 as ISO 8859-1, on one line and without blanks at its ends: what
 * the character set lacks becomes a question mark, and what is not UTF-8
 * as well. At most @a most characters. */
std::string
latin1 (std::string_view text, size_t most = 250)
{
    std::string result;
    for (size_t i = 0; i < text.size () && result.size () < most;)
    {
        auto lead {static_cast<unsigned char> (text[i])};
        size_t length {lead < 0x80 ? 1u : lead >> 5 == 0x6 ? 2u
                           : lead >> 4 == 0xe ? 3u : lead >> 3 == 0x1e ? 4u : 0u};
        if (length == 0 || i + length > text.size ())
        {
            result += '?';
            ++i;
            continue;
        }
        unsigned point {length == 1 ? lead
                            : lead & (0xffu >> (length + 1))};
        bool whole {true};
        for (size_t k = 1; k < length; ++k)
        {
            auto next {static_cast<unsigned char> (text[i + k])};
            whole = whole && next >> 6 == 0x2;
            point = point << 6 | (next & 0x3fu);
        }
        if (!whole)
        {
            result += '?';
            ++i;
            continue;
        }
        i += length;
        if (point < 0x20 || (point >= 0x7f && point < 0xa0))
            result += ' ';
        else if (point <= 0xff)
            result += static_cast<char> (point);
        else
            result += '?';
    }
    auto first {result.find_first_not_of (' ')};
    if (first == std::string::npos)
        return {};
    auto last {result.find_last_not_of (' ')};
    return result.substr (first, last - first + 1);
}

std::string
day_of (const Date& day)
{
    char buffer[24];
    std::snprintf (buffer, sizeof buffer, "%04d%02u%02u",
                   static_cast<int> (day.year ()),
                   static_cast<unsigned> (day.month ()),
                   static_cast<unsigned> (day.day ()));
    return buffer;
}

std::string
moment_of (const Moment& made)
{
    char buffer[24];
    std::snprintf (buffer, sizeof buffer, " %02d%02d%02d", made.hour % 100,
                   made.minute % 100, made.second % 100);
    return day_of (made.day) + buffer;
}

std::string
only_digits (std::string_view text)
{
    std::string digits;
    for (auto c : text)
        if (c >= '0' && c <= '9')
            digits += c;
    return digits;
}

void
record (std::string& file, std::string_view name, std::string_view value = {})
{
    file += name;
    if (!value.empty ())
    {
        file += ' ';
        file += value;
    }
    file += line_end;
}

} // namespace

std::vector<std::string>
missing_of (const Sender& sender)
{
    std::vector<std::string> missing;
    if (latin1 (sender.name).empty ())
        missing.push_back ("name");
    if (only_digits (sender.postal_code).empty ())
        missing.push_back ("postal_code");
    if (latin1 (sender.city).empty ())
        missing.push_back ("city");
    return missing;
}

std::string
info_file (const Sender& sender, const Moment& made, std::string_view program)
{
    std::string file;
    record (file, "#DATABESKRIVNING_START");
    record (file, "#PRODUKT", "SRU");
    record (file, "#SKAPAD", moment_of (made));
    record (file, "#PROGRAM", latin1 (program));
    record (file, "#FILNAMN", "BLANKETTER.SRU");
    record (file, "#DATABESKRIVNING_SLUT");
    record (file, "#MEDIELEV_START");
    record (file, "#ORGNR", sender.identity);
    record (file, "#NAMN", latin1 (sender.name));
    /* A record without a value is not sent. */
    auto optional {[&file] (std::string_view name, const std::string& value) {
        if (!value.empty ())
            record (file, name, value);
    }};
    optional ("#ADRESS", latin1 (sender.address));
    record (file, "#POSTNR", only_digits (sender.postal_code));
    record (file, "#POSTORT", latin1 (sender.city));
    optional ("#KONTAKT", latin1 (sender.contact));
    optional ("#EMAIL", latin1 (sender.email));
    optional ("#TELEFON", latin1 (sender.phone, 15));
    record (file, "#MEDIELEV_SLUT");
    return file;
}

std::string
forms_file (const Form& form, std::string_view period,
            const std::string& identity, const std::string& name,
            const Date& first_day, const Date& last_day,
            std::span<const std::pair<std::string, int64_t>> amounts,
            const Moment& made)
{
    std::string file;
    record (file, "#BLANKETT", form.form + "-" + std::string {period});
    record (file, "#IDENTITET", identity + " " + moment_of (made));
    if (auto written {latin1 (name)}; !written.empty ())
        record (file, "#NAMN", written);
    record (file, "#UPPGIFT", form.first_day + " " + day_of (first_day));
    record (file, "#UPPGIFT", form.last_day + " " + day_of (last_day));
    for (const auto& field : form.fields)
    {
        auto found {std::find_if (amounts.begin (), amounts.end (),
                                  [&field] (const auto& one)
                                  { return one.first == field.code; })};
        if (found != amounts.end () && found->second != 0)
            record (file, "#UPPGIFT",
                    field.code + " " + std::to_string (found->second));
    }
    record (file, "#BLANKETTSLUT");
    record (file, "#FIL_SLUT");
    return file;
}

std::vector<std::pair<std::string, int64_t>>
amounts_of (const Statement& rows)
{
    std::vector<std::pair<std::string, int64_t>> amounts;
    for (const auto& row : rows.rows)
        if (row.amount != 0)
            amounts.emplace_back (row.code, row.amount);
    return amounts;
}

} // namespace gcse::sru
