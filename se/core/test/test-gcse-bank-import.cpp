// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/* What reading a statement in would do to a bank account that has lines
 * already. Needs neither engine nor company: the files are made here as the
 * reader would have read them.
 * Design: docs/design/17-bank-import.md. */

#include <bank-import.hpp>

#include <gtest/gtest.h>

#include <map>
#include <string>

using namespace gcse::bank;

static Date
day (int year, unsigned month, unsigned day_of_month)
{
    return Date {std::chrono::year {year}, std::chrono::month {month},
                 std::chrono::day {day_of_month}};
}

static Line
line (Date date, int64_t amount, const std::string& text,
      const std::string& bank_id = {}, std::optional<int64_t> balance = {})
{
    Line made;
    made.date = date;
    made.amount = amount;
    made.text = text;
    made.bank_id = bank_id;
    made.balance = balance;
    return made;
}

static File
file_with (std::vector<Statement> statements)
{
    File file;
    file.kind = Kind::TABLE;
    file.format = "headings";
    file.statements = std::move (statements);
    int row {1};
    for (auto& statement : file.statements)
        for (auto& one : statement.lines)
            one.row = ++row;
    return file;
}

static Statement
march ()
{
    Statement statement;
    statement.lines = {line (day (2026, 3, 2), -150'00, "Hyra"),
                       line (day (2026, 3, 5), 1250'00, "Kund AB"),
                       line (day (2026, 3, 5), -99'00, "Kortköp"),
                       line (day (2026, 3, 9), -99'00, "Kortköp")};
    return statement;
}

/* An account that has the lines that it is given. */
struct Has
{
    std::map<std::string, int> keys;
    Known known;

    explicit Has (const std::vector<Line>& lines = {})
    {
        for (const auto& one : lines)
            ++keys[line_key (one)];
        known.currency = "SEK";
        known.lines_with = [this] (const std::string& key)
        {
            auto found {keys.find (key)};
            return found == keys.end () ? 0 : found->second;
        };
    }
};

static const Finding*
found (const Plan& plan, const std::string& code)
{
    for (const auto& finding : plan.findings)
        if (finding.code == code)
            return &finding;
    return nullptr;
}

static std::string
codes (const Plan& plan)
{
    std::string out;
    for (const auto& finding : plan.findings)
        out += finding.code + "[" + finding.detail + "] ";
    return out;
}

TEST (BankKeys, ALineIsKnownByItsDayItsAmountAndTheBanksNameForIt)
{
    auto one {line (day (2026, 3, 2), -150'00, "Hyra", "REF-1")};
    auto same {line (day (2026, 3, 2), -150'00, "HYRA MARS", "REF-1")};
    EXPECT_EQ (line_key (one), line_key (same));
    auto other {line (day (2026, 3, 2), -150'00, "Hyra", "REF-2")};
    EXPECT_NE (line_key (one), line_key (other));
    EXPECT_NE (line_key (one), line_key (line (day (2026, 3, 3), -150'00, "Hyra", "REF-1")));
    EXPECT_NE (line_key (one), line_key (line (day (2026, 3, 2), 150'00, "Hyra", "REF-1")));
}

TEST (BankKeys, WithoutSuchANameTheTextTellsLinesApart)
{
    auto one {line (day (2026, 3, 2), -150'00, "Hyra")};
    EXPECT_EQ (line_key (one), line_key (line (day (2026, 3, 2), -150'00, "Hyra")));
    EXPECT_NE (line_key (one), line_key (line (day (2026, 3, 2), -150'00, "Hyran")));
    /* A text is not taken for the bank's name for a line. */
    EXPECT_NE (line_key (one), line_key (line (day (2026, 3, 2), -150'00, "", "Hyra")));
    /* As it is kept. */
    EXPECT_EQ (line_key (one), line_key ("2026-03-02", -150'00, "", "Hyra"));
}

TEST (BankKeys, AnAccountIsComparedWithoutWhatIsWrittenAroundIt)
{
    EXPECT_EQ (account_key ("SE45 5000 0000 0583 9825 7466"),
               "SE4550000000058398257466");
    EXPECT_EQ (account_key ("se45 5000 0000 0583 9825 7466"),
               "SE4550000000058398257466");
    EXPECT_EQ (account_key ("8327-9, 123 456 789-0"), "832791234567890");
    EXPECT_EQ (account_key ("Konto: 5001 12 345 67"), "50011234567");
    EXPECT_EQ (account_key (""), "");
    EXPECT_EQ (account_key ("Företagskonto"), "");
}

TEST (BankKeys, AnIbanAndTheNumberItWasMadeFromAreTheSameAccount)
{
    EXPECT_TRUE (same_account ("5000 05839825746 6", "50000583 9825 7466"));
    EXPECT_TRUE (same_account ("SE45 5000 0000 0583 9825 7466",
                               "5000 0583 9825 7466"));
    EXPECT_TRUE (same_account ("0583 9825 7466", "SE4550000000058398257466"));
    EXPECT_FALSE (same_account ("SE45 5000 0000 0583 9825 7466",
                                "5000 0583 9825 7467"));
    EXPECT_FALSE (same_account ("SE45 5000 0000 0583 9825 7466",
                                "SE35 5000 0000 0549 1000 0003"));
    EXPECT_FALSE (same_account ("", ""));
    EXPECT_FALSE (same_account ("123 456", ""));
    /* A few digits alike at the end are not enough. */
    EXPECT_FALSE (same_account ("SE45 5000 0000 0583 9825 7466", "7466"));
}

TEST (BankPlan, TheFirstFileOfAnAccountIsNewLinesOnly)
{
    Has account;
    auto plan {make_plan (file_with ({march ()}), account.known)};
    EXPECT_FALSE (plan.stopped ()) << codes (plan);
    EXPECT_FALSE (plan.to_confirm ()) << codes (plan);
    EXPECT_EQ (plan.fresh, (std::vector<int> {0, 1, 2, 3}));
    EXPECT_EQ (plan.known, 0);
    EXPECT_TRUE (plan.findings.empty ()) << codes (plan);
    EXPECT_TRUE (plan.learn.empty ());
}

TEST (BankPlan, WhatTheFileCallsTheAccountIsRemembered)
{
    Has account;
    auto statement {march ()};
    statement.account = "50000583982574";
    auto plan {make_plan (file_with ({statement}), account.known)};
    EXPECT_FALSE (plan.to_confirm ()) << codes (plan);
    EXPECT_EQ (plan.learn, "50000583982574");

    /* Once the account has a number, another one has to be agreed to. */
    account.known.number = "8327-9 123 456 789-0";
    plan = make_plan (file_with ({statement}), account.known);
    ASSERT_TRUE (found (plan, "bank.account-differs")) << codes (plan);
    EXPECT_EQ (found (plan, "bank.account-differs")->weight, Weight::CONFIRM);
    EXPECT_EQ (found (plan, "bank.account-differs")->detail, "50000583982574");
    EXPECT_EQ (plan.learn, "50000583982574");
    EXPECT_FALSE (plan.stopped ());

    /* And when it is the account's own, there is nothing to say. */
    account.known.number = "5000 0583 9825 74";
    plan = make_plan (file_with ({statement}), account.known);
    EXPECT_TRUE (plan.findings.empty ()) << codes (plan);
    EXPECT_TRUE (plan.learn.empty ());
    account.known.number = "";
    account.known.known_as = {"50000583982574"};
    plan = make_plan (file_with ({statement}), account.known);
    EXPECT_TRUE (plan.findings.empty ()) << codes (plan);
    EXPECT_TRUE (plan.learn.empty ());
}

TEST (BankPlan, AFileOfAnotherOfTheCompanysAccountsIsRefused)
{
    Has account;
    account.known.number = "8327-9 123 456 789-0";
    account.known.others = {"5000 0583 9825 74"};
    auto statement {march ()};
    statement.account = "50000583982574";
    auto plan {make_plan (file_with ({statement}), account.known)};
    ASSERT_TRUE (found (plan, "bank.wrong-account")) << codes (plan);
    EXPECT_EQ (found (plan, "bank.wrong-account")->weight, Weight::STOPS);
    EXPECT_TRUE (plan.stopped ());
    EXPECT_TRUE (plan.fresh.empty ());
}

TEST (BankPlan, OfSeveralAccountsInAFileTheOneOfTheAccountIsTaken)
{
    Has account;
    auto ours {march ()}, theirs {march ()};
    ours.account = "50000583982574";
    theirs.account = "50000549100000";
    theirs.lines.push_back (line (day (2026, 3, 10), 5'00, "Ränta"));

    /* Nothing says which it is. */
    auto plan {make_plan (file_with ({ours, theirs}), account.known)};
    ASSERT_TRUE (found (plan, "bank.account-unclear")) << codes (plan);
    EXPECT_EQ (found (plan, "bank.account-unclear")->weight, Weight::STOPS);
    EXPECT_EQ (found (plan, "bank.account-unclear")->detail,
               "50000549100000, 50000583982574");

    account.known.number = "5000 0583 9825 74";
    plan = make_plan (file_with ({theirs, ours}), account.known);
    EXPECT_FALSE (plan.stopped ()) << codes (plan);
    EXPECT_EQ (plan.statement.account, "50000583982574");
    EXPECT_EQ (plan.statement.lines.size (), 4u);
    EXPECT_EQ (plan.fresh.size (), 4u);
}

TEST (BankPlan, StatementsOfTheSameAccountAreReadAsOne)
{
    Has account;
    Statement first, second;
    first.account = second.account = "50000583982574";
    first.id = "2026-03-02";
    first.from = first.to = day (2026, 3, 2);
    first.opening = 1000'00;
    first.closing = 850'00;
    first.lines = {line (day (2026, 3, 2), -150'00, "Hyra")};
    second.id = "2026-03-05";
    second.from = second.to = day (2026, 3, 5);
    second.opening = 850'00;
    second.closing = 2001'00;
    second.lines = {line (day (2026, 3, 5), 1250'00, "Kund AB"),
                    line (day (2026, 3, 5), -99'00, "Kortköp")};
    auto plan {make_plan (file_with ({first, second}), account.known)};
    EXPECT_FALSE (plan.stopped ()) << codes (plan);
    const auto& joined {plan.statement};
    EXPECT_EQ (joined.id, "2026-03-02");
    EXPECT_EQ (joined.from, day (2026, 3, 2));
    EXPECT_EQ (joined.to, day (2026, 3, 5));
    EXPECT_EQ (joined.opening, 1000'00);
    EXPECT_EQ (joined.closing, 2001'00);
    ASSERT_EQ (joined.lines.size (), 3u);
    /* What there was before and after says what there was in between. */
    EXPECT_EQ (joined.lines[0].balance, 850'00);
    EXPECT_EQ (joined.lines[1].balance, 2100'00);
    EXPECT_EQ (joined.lines[2].balance, 2001'00);
}

TEST (BankPlan, BalancesAreNotWorkedOutWhenTheyDoNotAgreeWithTheLines)
{
    Has account;
    auto statement {march ()};
    statement.opening = 1000'00;
    statement.closing = 1000'00; /* The lines come to 902.00. */
    auto plan {make_plan (file_with ({statement}), account.known)};
    for (const auto& one : plan.statement.lines)
        EXPECT_FALSE (one.balance.has_value ());

    /* Nor when the bank says some of them itself. */
    statement.closing = 1902'00;
    statement.lines[1].balance = 7'00;
    plan = make_plan (file_with ({statement}), account.known);
    EXPECT_FALSE (plan.statement.lines[0].balance.has_value ());
    EXPECT_EQ (plan.statement.lines[1].balance, 7'00);

    statement.lines[1].balance.reset ();
    plan = make_plan (file_with ({statement}), account.known);
    EXPECT_EQ (plan.statement.lines[3].balance, 1902'00);
}

TEST (BankPlan, LinesThatAreThereAlreadyAreNotReadInAgain)
{
    auto statement {march ()};
    Has account {{statement.lines[0], statement.lines[1]}};
    auto plan {make_plan (file_with ({statement}), account.known)};
    EXPECT_FALSE (plan.stopped ()) << codes (plan);
    EXPECT_FALSE (plan.to_confirm ()) << codes (plan);
    EXPECT_EQ (plan.fresh, (std::vector<int> {2, 3}));
    EXPECT_EQ (plan.known, 2);
    ASSERT_TRUE (found (plan, "bank.known-lines"));
    EXPECT_EQ (found (plan, "bank.known-lines")->weight, Weight::REMARK);
    EXPECT_EQ (found (plan, "bank.known-lines")->detail, "2");
}

TEST (BankPlan, TwoPaymentsThatAreAlikeAreTwoLines)
{
    Statement statement;
    statement.lines = {line (day (2026, 3, 5), -99'00, "Kortköp"),
                       line (day (2026, 3, 5), -99'00, "Kortköp"),
                       line (day (2026, 3, 5), -99'00, "Kortköp")};
    Has none;
    EXPECT_EQ (make_plan (file_with ({statement}), none.known).fresh.size (), 3u);

    /* The account has one of them: the file has two more. */
    Has one {{statement.lines[0]}};
    auto plan {make_plan (file_with ({statement}), one.known)};
    EXPECT_EQ (plan.fresh, (std::vector<int> {1, 2}));
    EXPECT_EQ (plan.known, 1);

    Has all {statement.lines};
    plan = make_plan (file_with ({statement}), all.known);
    ASSERT_TRUE (found (plan, "bank.nothing-new")) << codes (plan);
    EXPECT_EQ (found (plan, "bank.nothing-new")->weight, Weight::STOPS);
    EXPECT_TRUE (plan.fresh.empty ());
    EXPECT_EQ (plan.known, 3);
}

TEST (BankPlan, AFileInAnotherCurrencyIsRefused)
{
    Has account;
    auto statement {march ()};
    statement.currency = "EUR";
    auto plan {make_plan (file_with ({statement}), account.known)};
    ASSERT_TRUE (found (plan, "bank.other-currency")) << codes (plan);
    EXPECT_EQ (found (plan, "bank.other-currency")->weight, Weight::STOPS);
    EXPECT_EQ (found (plan, "bank.other-currency")->detail, "EUR");

    statement.currency = "SEK";
    EXPECT_FALSE (make_plan (file_with ({statement}), account.known).stopped ());
}

TEST (BankPlan, ANewLineOnADayThatWasReadBeforeHasToBeAgreedTo)
{
    auto statement {march ()};
    Has account {{statement.lines[0], statement.lines[1], statement.lines[3]}};
    account.known.read = {{day (2026, 3, 1), day (2026, 3, 9)}};
    auto plan {make_plan (file_with ({statement}), account.known)};
    ASSERT_TRUE (found (plan, "bank.new-in-read-period")) << codes (plan);
    EXPECT_EQ (found (plan, "bank.new-in-read-period")->weight, Weight::CONFIRM);
    EXPECT_EQ (found (plan, "bank.new-in-read-period")->detail, "1");
    EXPECT_EQ (plan.fresh, (std::vector<int> {2}));

    /* The last day of a statement may not have been over when it was made. */
    Has earlier {{statement.lines[0], statement.lines[1], statement.lines[2]}};
    earlier.known.read = {{day (2026, 3, 1), day (2026, 3, 9)}};
    plan = make_plan (file_with ({statement}), earlier.known);
    EXPECT_FALSE (found (plan, "bank.new-in-read-period")) << codes (plan);
    EXPECT_EQ (plan.fresh, (std::vector<int> {3}));
}

TEST (BankPlan, ABalanceThatDoesNotFollowOnTheLastOneHasToBeAgreedTo)
{
    Statement statement;
    statement.lines = {line (day (2026, 4, 1), -100'00, "Hyra", "", 900'00),
                       line (day (2026, 4, 2), 50'00, "Kund", "", 950'00)};
    Has account;
    account.known.last_date = day (2026, 3, 31);
    account.known.last_balance = 1000'00;
    auto plan {make_plan (file_with ({statement}), account.known)};
    EXPECT_FALSE (found (plan, "bank.gap")) << codes (plan);

    /* Something is missing in between: 200.00 more had come in. */
    account.known.last_balance = 800'00;
    plan = make_plan (file_with ({statement}), account.known);
    ASSERT_TRUE (found (plan, "bank.gap")) << codes (plan);
    EXPECT_EQ (found (plan, "bank.gap")->weight, Weight::CONFIRM);
    EXPECT_EQ (found (plan, "bank.gap")->detail, "200.00");
    EXPECT_EQ (found (plan, "bank.gap")->row, statement.lines[0].row + 2);

    /* A file of an earlier time says nothing of it. */
    account.known.last_date = day (2026, 4, 30);
    plan = make_plan (file_with ({statement}), account.known);
    EXPECT_FALSE (found (plan, "bank.gap")) << codes (plan);

    /* Without balances on the lines, what the file begins with is held
     * against it. */
    Statement plain;
    plain.opening = 700'00;
    plain.lines = {line (day (2026, 4, 1), -100'00, "Hyra")};
    account.known.last_date = day (2026, 3, 31);
    plan = make_plan (file_with ({plain}), account.known);
    ASSERT_TRUE (found (plan, "bank.gap")) << codes (plan);
    EXPECT_EQ (found (plan, "bank.gap")->detail, "-100.00");
}

TEST (BankPlan, AFileThatCannotBeReadIsNotPlanned)
{
    File file;
    file.findings = {{Weight::STOPS, "bank.not-a-statement", 0, ""}};
    Has account;
    auto plan {make_plan (file, account.known)};
    EXPECT_TRUE (plan.stopped ());
    EXPECT_EQ (plan.findings, file.findings);
    EXPECT_TRUE (plan.fresh.empty ());
    EXPECT_TRUE (plan.statement.lines.empty ());
}

TEST (BankPlan, WhatWasFoundInTheFileComesFirst)
{
    auto statement {march ()};
    auto file {file_with ({statement})};
    file.findings = {{Weight::CONFIRM, "bank.layout-guessed", 0, ""}};
    file.more_findings = 3;
    Has account {{statement.lines[0]}};
    auto plan {make_plan (file, account.known)};
    ASSERT_EQ (plan.findings.size (), 2u) << codes (plan);
    EXPECT_EQ (plan.findings[0].code, "bank.layout-guessed");
    EXPECT_EQ (plan.findings[1].code, "bank.known-lines");
    EXPECT_EQ (plan.more_findings, 3);
    EXPECT_TRUE (plan.to_confirm ());
    EXPECT_FALSE (plan.stopped ());
}
