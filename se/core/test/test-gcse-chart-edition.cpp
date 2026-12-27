// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/* The plan of a change of chart edition, which needs neither engine nor
 * company. Design: docs/design/19-chart-editions.md section 5. */

#include <chart-edition.hpp>

#include <gtest/gtest.h>

#include <algorithm>

using namespace gcse::chart;

namespace
{

Account
heading (const std::string& number, const std::string& name,
         const std::string& parent = "", const std::string& type = "asset")
{
    return {number, name, type, true, parent, "", ""};
}

Account
account (const std::string& number, const std::string& name,
         const std::string& parent, const std::string& type = "asset")
{
    return {number, name, type, false, parent, "", ""};
}

Held
held (const Account& of, bool used = false, int64_t balance = 0)
{
    Held made;
    static_cast<Account&> (made) = of;
    made.id = "id-" + key (of);
    made.used = used;
    made.balance_sheet = of.type != "income" && of.type != "expense";
    made.balance = balance;
    return made;
}

/* An older chart as BAS 2019 is here: headings without numbers, and the
 * number in front of every name. */
std::vector<Account>
older ()
{
    return {
        heading ("", "1 TILLGÅNGAR"),
        heading ("", "15 Kundfordringar", "1"),
        account ("1510", "1510 Kundfordringar", "15"),
        account ("1580", "1580 Fordringar för kontokort och kuponger", "15"),
        heading ("", "19 Kassa och bank", "1"),
        account ("1930", "1930 Företagskonto/checkkonto/affärskonto", "19", "bank"),
        heading ("", "6 ÖVRIGA EXTERNA RÖRELSEUTGIFTER", "", "expense"),
        heading ("", "64 Förvaltningskostnader", "6", "expense"),
        account ("6410", "6410 Styrelsearvoden som inte är lön", "64", "expense"),
        account ("6420", "6420 Ersättningar till revisor", "64", "expense"),
    };
}

/* A newer one as BAS 2026 is here: headings with their numbers at the top,
 * and accounts under accounts. */
std::vector<Account>
newer ()
{
    return {
        heading ("15", "Kundfordringar"),
        account ("1510", "Kundfordringar", "15", "receivable"),
        account ("1511", "Kundfordringar", "1510", "receivable"),
        heading ("16", "Övriga kortfristiga fordringar"),
        account ("1686", "Fordringar för kontokort och kuponger", "16"),
        heading ("19", "Kassa och bank"),
        account ("1930", "Företagskonto", "19", "bank"),
        heading ("64", "Förvaltningskostnader", "", "expense"),
        account ("6420", "Ersättningar till revisor", "64", "expense"),
        heading ("72", "Löner till tjänstemän", "", "expense"),
        account ("7240", "Styrelsearvoden", "72", "expense"),
    };
}

Given
moving ()
{
    Given given;
    for (const auto& one : older ())
        given.company.push_back (held (one));
    given.to = newer ();
    given.from = older ();
    given.replacements = {{"1580", "1686", "same-name", false},
                          {"6410", "7240", "moved", false}};
    return given;
}

Held&
its (Given& given, const std::string& of)
{
    auto found {std::find_if (given.company.begin (), given.company.end (),
                              [&] (const Held& one) { return key (one) == of; })};
    EXPECT_NE (found, given.company.end ()) << of;
    return *found;
}

template <typename T>
const T*
of_key (const std::vector<T>& list, const std::string& wanted)
{
    for (const auto& one : list)
        if (one.key == wanted)
            return &one;
    return nullptr;
}

std::vector<std::string>
numbers (const std::vector<Added>& added)
{
    std::vector<std::string> found;
    for (const auto& one : added)
        found.push_back (key (one.account));
    return found;
}

bool
has (const std::vector<std::string>& list, const std::string& wanted)
{
    return std::find (list.begin (), list.end (), wanted) != list.end ();
}

} // namespace

TEST (ChartEdition, an_account_is_known_by_its_number_or_the_digits_of_its_name)
{
    EXPECT_EQ (key (account ("1930", "Företagskonto", "19")), "1930");
    EXPECT_EQ (key (heading ("", "19 Kassa och bank")), "19");
    EXPECT_EQ (key (heading ("", "1 TILLGÅNGAR")), "1");
    EXPECT_EQ (key (heading ("", "Tillgångar")), "Tillgångar");
    EXPECT_EQ (key (heading ("", "19Kassa")), "19Kassa");
    EXPECT_EQ (key (heading ("", "2026")), "2026");

    EXPECT_EQ (plain_name ("1930 Företagskonto", "1930"), "Företagskonto");
    EXPECT_EQ (plain_name ("1930  Företagskonto", "1930"), "Företagskonto");
    EXPECT_EQ (plain_name ("19300 Företagskonto", "1930"), "19300 Företagskonto");
    EXPECT_EQ (plain_name ("Företagskonto", "1930"), "Företagskonto");
    EXPECT_EQ (plain_name ("1930", "1930"), "1930");
    EXPECT_EQ (plain_name ("1930 ", "1930"), "1930 ");
}

TEST (ChartEdition, a_company_that_has_the_chart_already_has_nothing_to_do)
{
    Given given;
    for (const auto& one : newer ())
        given.company.push_back (held (one, true));
    given.to = newer ();
    given.from = newer ();
    auto made {plan (given)};
    EXPECT_TRUE (made.added.empty ());
    EXPECT_TRUE (made.names.empty ());
    EXPECT_TRUE (made.places.empty ());
    EXPECT_TRUE (made.types.empty ());
    EXPECT_TRUE (made.gone.empty ());
    EXPECT_TRUE (made.own.empty ());
    EXPECT_TRUE (made.look.empty ());
    EXPECT_TRUE (made.from_known);

    auto work {settle (made, {}, given)};
    ASSERT_TRUE (work.has_value ());
    EXPECT_TRUE (work->added.empty ());
    EXPECT_TRUE (work->hidden.empty ());
    EXPECT_TRUE (work->left.empty ());
    EXPECT_TRUE (work->moved_balances.empty ());
}

TEST (ChartEdition, what_the_company_lacks_is_added_with_what_it_is_under_first)
{
    auto given {moving ()};
    auto made {plan (given)};
    auto added {numbers (made.added)};
    EXPECT_EQ (added, (std::vector<std::string> {"1511", "16", "1686", "72", "7240"}));

    /* Given in another order, a heading still comes before what is under
     * it. */
    std::reverse (given.to.begin (), given.to.end ());
    added = numbers (plan (given).added);
    auto at {[&] (const std::string& one)
             { return std::find (added.begin (), added.end (), one) - added.begin (); }};
    EXPECT_EQ (added.size (), 5u);
    EXPECT_LT (at ("16"), at ("1686"));
    EXPECT_LT (at ("72"), at ("7240"));
}

TEST (ChartEdition, a_name_with_the_number_in_front_is_told_from_another_name)
{
    auto given {moving ()};
    auto made {plan (given)};

    auto receivables {of_key (made.names, "1510")};
    ASSERT_NE (receivables, nullptr);
    EXPECT_EQ (receivables->old_name, "1510 Kundfordringar");
    EXPECT_EQ (receivables->new_name, "Kundfordringar");
    EXPECT_TRUE (receivables->only_number);
    EXPECT_EQ (receivables->number, "");

    auto bank {of_key (made.names, "1930")};
    ASSERT_NE (bank, nullptr);
    EXPECT_EQ (bank->new_name, "Företagskonto");
    EXPECT_FALSE (bank->only_number);

    /* A heading gets its number. */
    auto cash {of_key (made.names, "19")};
    ASSERT_NE (cash, nullptr);
    EXPECT_EQ (cash->old_name, "19 Kassa och bank");
    EXPECT_EQ (cash->new_name, "Kassa och bank");
    EXPECT_EQ (cash->number, "19");
    EXPECT_TRUE (cash->only_number);

    /* The same name is no change. */
    its (given, "6420").name = "Ersättningar till revisor";
    EXPECT_EQ (of_key (plan (given).names, "6420"), nullptr);
}

TEST (ChartEdition, an_account_with_a_free_number_keeps_what_the_company_calls_it)
{
    auto given {moving ()};
    for (auto& one : given.to)
        if (one.number == "1930")
            one.name = "(Fritt konto 1930 för Kassa och bank)";
    auto made {plan (given)};
    /* Only the number in front is taken away. */
    auto bank {of_key (made.names, "1930")};
    ASSERT_NE (bank, nullptr);
    EXPECT_EQ (bank->new_name, "Företagskonto/checkkonto/affärskonto");
    EXPECT_TRUE (bank->only_number);

    its (given, "1930").name = "Företagskonto";
    its (given, "1930").number = "1930";
    made = plan (given);
    EXPECT_EQ (of_key (made.names, "1930"), nullptr);
}

TEST (ChartEdition, names_are_taken_one_by_one_or_all_and_a_heading_gets_its_number_anyway)
{
    auto given {moving ()};
    auto made {plan (given)};

    auto none {settle (made, {}, given)};
    ASSERT_TRUE (none.has_value ());
    /* Only the headings, for their numbers, under the names they had. */
    ASSERT_EQ (none->names.size (), 3u);
    for (const auto& name : none->names)
    {
        EXPECT_FALSE (name.number.empty ()) << name.key;
        EXPECT_EQ (name.new_name, name.old_name) << name.key;
    }

    Choices one;
    one.names = {"1930"};
    auto some {settle (made, one, given)};
    ASSERT_TRUE (some.has_value ());
    ASSERT_EQ (some->names.size (), 4u);
    auto bank {of_key (some->names, "1930")};
    ASSERT_NE (bank, nullptr);
    EXPECT_EQ (bank->new_name, "Företagskonto");

    Choices all;
    all.all_names = true;
    auto every {settle (made, all, given)};
    ASSERT_TRUE (every.has_value ());
    EXPECT_EQ (every->names.size (), made.names.size ());
    EXPECT_EQ (of_key (every->names, "19")->new_name, "Kassa och bank");

    Choices unknown;
    unknown.names = {"1999"};
    auto refused {settle (made, unknown, given)};
    ASSERT_FALSE (refused.has_value ());
    EXPECT_EQ (refused.error ().code, "chart-edition.name-not-in-plan");
    EXPECT_EQ (refused.error ().account, "1999");
}

TEST (ChartEdition, an_account_moves_to_where_the_new_chart_has_it)
{
    auto given {moving ()};
    auto made {plan (given)};
    /* The headings 15, 19 and 64 were under 1 and 6, and are at the top. */
    auto cash {of_key (made.places, "19")};
    ASSERT_NE (cash, nullptr);
    EXPECT_EQ (cash->from, "1");
    EXPECT_EQ (cash->to, "");
    /* The accounts stay under their headings. */
    EXPECT_EQ (of_key (made.places, "1930"), nullptr);
    EXPECT_EQ (of_key (made.places, "1510"), nullptr);
    EXPECT_EQ (made.places.size (), 3u);
}

TEST (ChartEdition, a_type_is_changed_only_while_the_account_is_unused)
{
    auto given {moving ()};
    auto made {plan (given)};
    auto receivables {of_key (made.types, "1510")};
    ASSERT_NE (receivables, nullptr);
    EXPECT_EQ (receivables->old_type, "asset");
    EXPECT_EQ (receivables->new_type, "receivable");
    EXPECT_TRUE (receivables->changed);
    EXPECT_EQ (settle (made, {}, given)->types.size (), 1u);

    its (given, "1510").used = true;
    made = plan (given);
    EXPECT_FALSE (of_key (made.types, "1510")->changed);
    EXPECT_TRUE (settle (made, {}, given)->types.empty ());
}

TEST (ChartEdition, what_is_gone_and_unused_is_hidden_and_what_is_used_is_kept)
{
    auto given {moving ()};
    its (given, "1580").used = true;
    its (given, "1580").balance = 250000;
    auto made {plan (given)};

    auto cards {of_key (made.gone, "1580")};
    ASSERT_NE (cards, nullptr);
    EXPECT_TRUE (cards->used);
    ASSERT_TRUE (cards->suggested.has_value ());
    EXPECT_EQ (cards->suggested->by, "1686");
    auto fees {of_key (made.gone, "6410")};
    ASSERT_NE (fees, nullptr);
    EXPECT_FALSE (fees->used);
    EXPECT_EQ (fees->suggested->by, "7240");
    /* The headings 1 and 6 are gone as well. */
    EXPECT_EQ (made.gone.size (), 4u);
    EXPECT_TRUE (of_key (made.gone, "1")->heading);

    auto work {settle (made, {}, given)};
    ASSERT_TRUE (work.has_value ());
    /* The unused account, and the two headings that nothing is left under. */
    EXPECT_TRUE (has (work->hidden, "id-6410"));
    EXPECT_TRUE (has (work->hidden, "id-1"));
    EXPECT_TRUE (has (work->hidden, "id-6"));
    EXPECT_FALSE (has (work->hidden, "id-1580"));
    EXPECT_EQ (work->hidden.size (), 3u);
    /* Kept, with nothing in its place until somebody says so. */
    ASSERT_EQ (work->left.size (), 1u);
    EXPECT_EQ (work->left[0].first, "id-1580");
    EXPECT_EQ (work->left[0].second, "");
    EXPECT_TRUE (work->moved_balances.empty ());
}

TEST (ChartEdition, a_replacement_that_is_confirmed_moves_the_balance)
{
    auto given {moving ()};
    its (given, "1580").used = true;
    its (given, "1580").balance = 250000;
    auto made {plan (given)};

    Choices choices;
    choices.replacements = {{"1580", "1686"}};
    auto work {settle (made, choices, given)};
    ASSERT_TRUE (work.has_value ());
    ASSERT_EQ (work->left.size (), 1u);
    EXPECT_EQ (work->left[0].second, "1686");
    ASSERT_EQ (work->moved_balances.size (), 2u);
    int64_t sum = 0;
    for (const auto& line : work->moved_balances)
    {
        sum += line.amount;
        EXPECT_EQ (line.amount, line.account == "1580" ? -250000 : 250000);
    }
    EXPECT_EQ (sum, 0);

    /* Nothing stands on it: it is replaced, and no voucher is needed. */
    its (given, "1580").balance = 0;
    work = settle (plan (given), choices, given);
    ASSERT_TRUE (work.has_value ());
    EXPECT_EQ (work->left[0].second, "1686");
    EXPECT_TRUE (work->moved_balances.empty ());
}

TEST (ChartEdition, an_account_of_the_result_is_replaced_without_a_voucher)
{
    auto given {moving ()};
    its (given, "6410").used = true;
    auto made {plan (given)};
    Choices choices;
    choices.replacements = {{"6410", "7240"}};
    auto work {settle (made, choices, given)};
    ASSERT_TRUE (work.has_value ());
    ASSERT_EQ (work->left.size (), 1u);
    EXPECT_EQ (work->left[0].second, "7240");
    EXPECT_TRUE (work->moved_balances.empty ());
    /* The heading 6 is gone, and 64 has moved to the top: nothing shows
     * under 6. */
    EXPECT_TRUE (has (work->hidden, "id-6"));
}

TEST (ChartEdition, a_replacement_has_to_be_an_account_of_the_same_kind_that_is_there)
{
    auto given {moving ()};
    its (given, "1580").used = true;
    auto made {plan (given)};

    auto refused {[&] (const std::string& account, const std::string& by)
    {
        Choices choices;
        choices.replacements = {{account, by}};
        auto work {settle (made, choices, given)};
        EXPECT_FALSE (work.has_value ()) << account << " by " << by;
        return work ? std::string {} : work.error ().code;
    }};
    /* A heading, an account that is gone too, itself, one that does not
     * exist, one of the result for one of the balance sheet, nothing. */
    EXPECT_EQ (refused ("1580", "16"), "chart-edition.replacement-invalid");
    EXPECT_EQ (refused ("1580", "6410"), "chart-edition.replacement-invalid");
    EXPECT_EQ (refused ("1580", "1580"), "chart-edition.replacement-invalid");
    EXPECT_EQ (refused ("1580", "1999"), "chart-edition.replacement-invalid");
    EXPECT_EQ (refused ("1580", "7240"), "chart-edition.replacement-invalid");
    EXPECT_EQ (refused ("1580", ""), "chart-edition.replacement-invalid");
    /* An account that is not gone, one that is unused, a heading. */
    EXPECT_EQ (refused ("1930", "1686"), "chart-edition.replacement-not-in-plan");
    EXPECT_EQ (refused ("6410", "7240"), "chart-edition.replacement-not-in-plan");
    EXPECT_EQ (refused ("1", "16"), "chart-edition.replacement-not-in-plan");

    /* Another account than the one that is suggested is allowed: one that
     * the company has, or one that is added. */
    Choices own;
    own.replacements = {{"1580", "1510"}};
    EXPECT_TRUE (settle (made, own, given).has_value ());
    own.replacements = {{"1580", "1511"}};
    EXPECT_TRUE (settle (made, own, given).has_value ());
}

TEST (ChartEdition, a_balance_is_not_moved_between_boxes_of_the_vat_return)
{
    auto given {moving ()};
    its (given, "1580").used = true;
    its (given, "1580").balance = 250000;
    its (given, "1580").vat_box = "48";
    Choices choices;
    choices.replacements = {{"1580", "1686"}};
    auto work {settle (plan (given), choices, given)};
    ASSERT_FALSE (work.has_value ());
    EXPECT_EQ (work.error ().code, "chart-edition.replacement-vat");
    EXPECT_EQ (work.error ().account, "1580");

    /* The other way around: into a box, on an account that is added. */
    its (given, "1580").vat_box.clear ();
    given.to[4].vat_box = "48";
    work = settle (plan (given), choices, given);
    ASSERT_FALSE (work.has_value ());
    EXPECT_EQ (work.error ().code, "chart-edition.replacement-vat");

    /* The same box, or nothing to move. */
    its (given, "1580").vat_box = "48";
    EXPECT_TRUE (settle (plan (given), choices, given).has_value ());
    its (given, "1580").vat_box.clear ();
    its (given, "1580").balance = 0;
    EXPECT_TRUE (settle (plan (given), choices, given).has_value ());
}

TEST (ChartEdition, an_account_that_comes_back_is_no_longer_marked)
{
    auto given {moving ()};
    EXPECT_TRUE (plan (given).back.empty ());
    its (given, "1930").left = true;
    /* One that is not in the new chart either stays as it is marked. */
    its (given, "1580").left = true;
    auto made {plan (given)};
    ASSERT_EQ (made.back.size (), 1u);
    EXPECT_EQ (made.back[0].key, "1930");
    auto work {settle (made, {}, given)};
    ASSERT_TRUE (work.has_value ());
    ASSERT_EQ (work->back.size (), 1u);
    EXPECT_EQ (work->back[0].id, "id-1930");
}

TEST (ChartEdition, a_suggestion_is_only_made_for_an_account_of_the_new_chart)
{
    auto given {moving ()};
    given.replacements = {{"1580", "1999", "same-name", false},
                          {"1580", "16", "same-name", false},
                          {"6410", "7240", "moved", true}};
    auto made {plan (given)};
    EXPECT_FALSE (of_key (made.gone, "1580")->suggested.has_value ());
    ASSERT_TRUE (of_key (made.gone, "6410")->suggested.has_value ());
    EXPECT_TRUE (of_key (made.gone, "6410")->suggested->look);
}

TEST (ChartEdition, without_the_chart_it_has_now_nothing_of_the_company_is_gone)
{
    auto given {moving ()};
    given.from.reset ();
    its (given, "1580").used = true;
    auto made {plan (given)};
    EXPECT_FALSE (made.from_known);
    EXPECT_TRUE (made.gone.empty ());
    EXPECT_EQ (made.own.size (), 4u);
    EXPECT_NE (of_key (made.own, "1580"), nullptr);

    /* Left as they are, unless hiding the unused ones is asked for. */
    auto work {settle (made, {}, given)};
    ASSERT_TRUE (work.has_value ());
    EXPECT_TRUE (work->hidden.empty ());
    EXPECT_TRUE (work->left.empty ());

    Choices hide;
    hide.hide_own_unused = true;
    work = settle (made, hide, given);
    ASSERT_TRUE (work.has_value ());
    EXPECT_EQ (work->hidden, (std::vector<std::string> {"id-6410"}));

    /* No replacement for what is not gone. */
    hide.replacements = {{"1580", "1686"}};
    auto refused {settle (made, hide, given)};
    ASSERT_FALSE (refused.has_value ());
    EXPECT_EQ (refused.error ().code, "chart-edition.replacement-not-in-plan");
}

TEST (ChartEdition, the_companys_own_accounts_are_left_and_a_heading_with_one_stays)
{
    auto given {moving ()};
    /* An account of its own under the heading 1, which is gone. */
    given.company.push_back (held (account ("1999", "Eget konto", "1"), true));
    auto made {plan (given)};
    ASSERT_EQ (made.own.size (), 1u);
    EXPECT_EQ (made.own[0].key, "1999");
    EXPECT_TRUE (made.own[0].used);

    auto work {settle (made, {}, given)};
    ASSERT_TRUE (work.has_value ());
    EXPECT_FALSE (has (work->hidden, "id-1"));
    EXPECT_TRUE (has (work->hidden, "id-6"));
    EXPECT_FALSE (has (work->hidden, "id-1999"));

    /* Unused and hidden with the rest, nothing shows under the heading. */
    its (given, "1999").used = false;
    Choices hide;
    hide.hide_own_unused = true;
    work = settle (plan (given), hide, given);
    ASSERT_TRUE (work.has_value ());
    EXPECT_TRUE (has (work->hidden, "id-1999"));
    EXPECT_TRUE (has (work->hidden, "id-1"));
}

TEST (ChartEdition, what_is_hidden_already_is_not_hidden_again)
{
    auto given {moving ()};
    its (given, "6410").hidden = true;
    its (given, "6").hidden = true;
    auto work {settle (plan (given), {}, given)};
    ASSERT_TRUE (work.has_value ());
    EXPECT_FALSE (has (work->hidden, "id-6410"));
    EXPECT_FALSE (has (work->hidden, "id-6"));
    EXPECT_TRUE (has (work->hidden, "id-1"));
}

TEST (ChartEdition, a_second_account_with_the_same_number_is_the_companys_own)
{
    auto given {moving ()};
    auto twin {held (account ("1930", "Ett konto till", "19", "bank"), true)};
    twin.id = "id-twin";
    given.company.push_back (twin);
    auto made {plan (given)};
    ASSERT_EQ (made.own.size (), 1u);
    EXPECT_EQ (made.own[0].id, "id-twin");
    /* The first one is the one that the chart is held against. */
    EXPECT_EQ (of_key (made.names, "1930")->id, "id-1930");
}

TEST (ChartEdition, what_names_an_account_that_is_gone_is_to_look_at)
{
    auto given {moving ()};
    given.pointers = {{"voucher-template", "t1", "Kortköp", "1580"},
                      {"article", "a1", "Konsulttid", "1930"},
                      {"setting", "invoicing.rounding", "", "6410"}};
    auto made {plan (given)};
    ASSERT_EQ (made.look.size (), 2u);
    EXPECT_EQ (made.look[0].id, "t1");
    EXPECT_EQ (made.look[1].kind, "setting");
}

TEST (ChartEdition, the_text_of_a_plan_changes_with_what_would_be_done)
{
    auto given {moving ()};
    auto text {as_text (plan (given))};
    EXPECT_EQ (text, as_text (plan (given)));

    auto changed {[&] (auto change)
    {
        auto other {moving ()};
        change (other);
        return as_text (plan (other)) != text;
    }};
    EXPECT_TRUE (changed ([] (Given& g) { its (g, "1580").used = true; }));
    EXPECT_TRUE (changed ([] (Given& g) { its (g, "1580").balance = 1; }));
    EXPECT_TRUE (changed ([] (Given& g) { its (g, "1930").name = "Bank"; }));
    EXPECT_TRUE (changed ([] (Given& g) { its (g, "6410").hidden = true; }));
    EXPECT_TRUE (changed ([] (Given& g) { its (g, "1930").left = true; }));
    EXPECT_TRUE (changed ([] (Given& g) { its (g, "1580").name = "1580 Kort"; }));
    EXPECT_TRUE (changed ([] (Given& g) { g.to.pop_back (); }));
    EXPECT_TRUE (changed ([] (Given& g) { g.to[4].reporting_code = "7261"; }));
    EXPECT_TRUE (changed ([] (Given& g) { g.replacements.clear (); }));
    EXPECT_TRUE (changed ([] (Given& g) { g.from.reset (); }));
    EXPECT_TRUE (changed ([] (Given& g)
                          { g.pointers = {{"article", "a", "A", "1580"}}; }));
    /* What does not change the plan does not change the text. */
    EXPECT_FALSE (changed ([] (Given& g)
                           { g.pointers = {{"article", "a", "A", "1930"}}; }));
    EXPECT_FALSE (changed ([] (Given& g) { its (g, "1930").balance = 5; }));

    /* Fields cannot run into each other. */
    auto one {moving ()};
    auto two {moving ()};
    its (one, "1930").id = "ab";
    its (one, "1930").name = "c 1930";
    its (two, "1930").id = "a";
    its (two, "1930").name = "bc 1930";
    EXPECT_NE (as_text (plan (one)), as_text (plan (two)));
}
