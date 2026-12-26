// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/* What a line of a bank statement could be in the books, and what explains
 * the difference between the bank's balance and that of the books. Needs
 * neither engine nor company.
 * Design: docs/design/17-bank-import.md. */

#include <bank-import.hpp>
#include <bank-match.hpp>

#include <gtest/gtest.h>

#include <numeric>
#include <random>
#include <string>

using namespace gcse::bank;

static Date
day (int year, unsigned month, unsigned day_of_month)
{
    return Date {std::chrono::year {year}, std::chrono::month {month},
                 std::chrono::day {day_of_month}};
}

static Date
later (const Date& date, int days)
{
    return Date {std::chrono::sys_days {date} + std::chrono::days {days}};
}

/* --- The data ---------------------------------------------------------- */

TEST (Matching, IsAsTheProgramSaysWhenTheFileSaysNothing)
{
    auto read {matching_from_json ("{\"formats\": []}")};
    ASSERT_TRUE (read) << read.error ();
    EXPECT_EQ (*read, Matching {});
    EXPECT_EQ (read->days, 5);
}

TEST (Matching, IsWhatTheFileSays)
{
    auto read {matching_from_json (
        "{\"matching\": {\"days\": 3, \"history\": 50, \"certain_after\": 2}}")};
    ASSERT_TRUE (read) << read.error ();
    EXPECT_EQ (read->days, 3);
    EXPECT_EQ (read->history, 50);
    EXPECT_EQ (read->certain_after, 2);

    auto some {matching_from_json ("{\"matching\": {\"days\": 7}}")};
    ASSERT_TRUE (some) << some.error ();
    EXPECT_EQ (some->days, 7);
    EXPECT_EQ (some->history, Matching {}.history);
}

TEST (Matching, IsRefusedWhenItCannotBe)
{
    EXPECT_FALSE (matching_from_json ("not json"));
    EXPECT_FALSE (matching_from_json ("{\"matching\": 5}"));
    EXPECT_FALSE (matching_from_json ("{\"matching\": {\"days\": 0}}"));
    EXPECT_FALSE (matching_from_json ("{\"matching\": {\"days\": 400}}"));
    EXPECT_FALSE (matching_from_json ("{\"matching\": {\"days\": \"5\"}}"));
    EXPECT_FALSE (matching_from_json ("{\"matching\": {\"history\": -1}}"));
}

/* --- Texts ------------------------------------------------------------- */

TEST (Texts, LinesThatAreAlikeHaveOneKey)
{
    auto one {text_key ("", "KORTKÖP 261203 ICA NÄRA")};
    EXPECT_EQ (one, "|kortköp ica nära");
    EXPECT_EQ (text_key ("", "Kortköp 261210 Ica Nära"), one);
    EXPECT_NE (text_key ("", "Kortköp 261210 Coop"), one);
    /* Who it was is part of it, without the kind of company. */
    EXPECT_EQ (text_key ("Hyresvärden AB", "Hyra mars 2026"),
               text_key ("HYRESVÄRDEN", "HYRA MARS 2027"));
    EXPECT_NE (text_key ("Hyresvärden AB", "Hyra"), text_key ("", "Hyra"));
    /* Nothing but numbers is nothing to go by. */
    EXPECT_EQ (text_key ("", "123456 99"), "");
    EXPECT_EQ (text_key ("", ""), "");
}

TEST (Texts, AVoucherIsNamedAfterTheLineOfTheBank)
{
    EXPECT_EQ (voucher_text ("Hyresvärden AB", "Hyra mars"),
               "Hyresvärden AB, Hyra mars");
    EXPECT_EQ (voucher_text ("ICA", "Kortköp  ICA\tNära"), "Kortköp ICA Nära");
    EXPECT_EQ (voucher_text ("Hyresvärden AB", ""), "Hyresvärden AB");
    EXPECT_EQ (voucher_text ("", " Bankavgift "), "Bankavgift");
    EXPECT_EQ (voucher_text ("", ""), "");
    /* It is cut where a character ends. */
    EXPECT_EQ (voucher_text ("", "åäö åäö", 5), "åä");
    EXPECT_EQ (voucher_text ("", "abc def", 4), "abc");
    EXPECT_LE (voucher_text ("Någon", std::string (300, 'x')).size (), 100u);
}

TEST (Texts, ANumberIsThereAsAWordOfItsOwn)
{
    EXPECT_TRUE (has_number ("Faktura 1042 tack", "1042"));
    EXPECT_TRUE (has_number ("1042", "1042"));
    EXPECT_TRUE (has_number ("Betalning:1042.", "1042"));
    EXPECT_FALSE (has_number ("Faktura 11042", "1042"));
    EXPECT_FALSE (has_number ("Faktura 10421", "1042"));
    EXPECT_TRUE (has_number ("ref ab-12 tack", "AB-12"));
    EXPECT_FALSE (has_number ("Faktura", ""));
}

TEST (Texts, NamesAreAlikeAsBanksWriteThem)
{
    EXPECT_TRUE (names_alike ("KUNDEN I STOCKHOLM", "Kunden i Stockholm AB"));
    EXPECT_TRUE (names_alike ("KUNDEN I STOCKH", "Kunden i Stockholm AB"));
    EXPECT_TRUE (names_alike ("Aktiebolaget Kunden", "Kunden AB"));
    EXPECT_FALSE (names_alike ("Kund", "Kunden AB"));
    EXPECT_FALSE (names_alike ("AB", "HB"));
    EXPECT_FALSE (names_alike ("", ""));
    EXPECT_FALSE (names_alike ("Kunden AB", "Leverantören AB"));
}

/* --- Vouchers that are there ------------------------------------------- */

TEST (Vouchers, OneOnAnotherDayIsTheLines)
{
    auto pairs {pair_up ({{day (2026, 3, 5), -1500'00}},
                         {{day (2026, 3, 9), -200'00},
                          {day (2026, 3, 2), -1500'00}},
                         5)};
    ASSERT_EQ (pairs.size (), 1u);
    EXPECT_EQ (pairs[0].with, std::vector<size_t> {1});
    EXPECT_TRUE (pairs[0].own);
    EXPECT_TRUE (pairs[0].certain);
}

TEST (Vouchers, OneThatIsTooFarAwayOrTheOtherWayIsNot)
{
    auto pairs {pair_up ({{day (2026, 3, 5), -1500'00}},
                         {{day (2026, 2, 27), -1500'00},
                          {day (2026, 3, 5), 1500'00}},
                         5)};
    ASSERT_EQ (pairs.size (), 1u);
    EXPECT_TRUE (pairs[0].with.empty ());
    EXPECT_FALSE (pairs[0].own);
    EXPECT_FALSE (pairs[0].certain);
    /* The number of days is what is said. */
    pairs = pair_up ({{day (2026, 3, 5), -1500'00}},
                     {{day (2026, 2, 27), -1500'00}}, 6);
    EXPECT_EQ (pairs[0].with, std::vector<size_t> {0});
}

TEST (Vouchers, TwoPaymentsThatAreAlikeGetOneEach)
{
    auto pairs {pair_up ({{day (2026, 3, 5), -99'00}, {day (2026, 3, 5), -99'00}},
                         {{day (2026, 3, 6), -99'00}, {day (2026, 3, 5), -99'00}},
                         5)};
    ASSERT_EQ (pairs.size (), 2u);
    ASSERT_EQ (pairs[0].with.size (), 2u);
    ASSERT_EQ (pairs[1].with.size (), 2u);
    EXPECT_EQ (pairs[0].with[0], 1u); /* The older voucher. */
    EXPECT_EQ (pairs[1].with[0], 0u);
    EXPECT_TRUE (pairs[0].own);
    EXPECT_TRUE (pairs[1].own);
    EXPECT_TRUE (pairs[0].certain);
    EXPECT_TRUE (pairs[1].certain);
}

TEST (Vouchers, OneForTwoLinesIsNotCertainForEither)
{
    auto pairs {pair_up ({{day (2026, 3, 5), -99'00}, {day (2026, 3, 6), -99'00}},
                         {{day (2026, 3, 6), -99'00}}, 5)};
    ASSERT_EQ (pairs.size (), 2u);
    EXPECT_EQ (pairs[0].with, std::vector<size_t> {0});
    EXPECT_TRUE (pairs[0].own);
    EXPECT_FALSE (pairs[0].certain);
    /* The second line is shown it, but it is the first one's. */
    EXPECT_EQ (pairs[1].with, std::vector<size_t> {0});
    EXPECT_FALSE (pairs[1].own);
    EXPECT_FALSE (pairs[1].certain);
}

TEST (Vouchers, TwoForOneLineAreBothShownTheNearestAfterItsOwn)
{
    auto pairs {pair_up ({{day (2026, 3, 5), 250'00}},
                         {{day (2026, 3, 1), 250'00},
                          {day (2026, 3, 5), 250'00},
                          {day (2026, 3, 20), 250'00}},
                         5)};
    ASSERT_EQ (pairs.size (), 1u);
    EXPECT_EQ (pairs[0].with, (std::vector<size_t> {0, 1}));
    EXPECT_TRUE (pairs[0].own);
    EXPECT_FALSE (pairs[0].certain);
}

TEST (Vouchers, NothingIsNoAmount)
{
    auto pairs {pair_up ({{day (2026, 3, 5), 0}}, {{day (2026, 3, 5), 0}}, 5)};
    ASSERT_EQ (pairs.size (), 1u);
    EXPECT_TRUE (pairs[0].with.empty ());
    EXPECT_TRUE (pair_up ({}, {{day (2026, 3, 5), 1}}, 5).empty ());
}

/* --- Invoices ---------------------------------------------------------- */

static OpenInvoice
to_customer (const std::string& number, const std::string& reference,
             const std::string& party, const std::string& name, int64_t open)
{
    OpenInvoice invoice;
    invoice.number = number;
    invoice.reference = reference;
    invoice.party = party;
    invoice.name = name;
    invoice.open = open;
    return invoice;
}

static OpenInvoice
from_supplier (const std::string& number, const std::string& reference,
               const std::string& party, const std::string& name, int64_t open,
               std::vector<std::string> accounts = {})
{
    auto invoice {to_customer (number, reference, party, name, open)};
    invoice.supplier = true;
    for (const auto& account : accounts)
        invoice.accounts.push_back (account_key (account));
    return invoice;
}

static Paid
paid (int64_t amount, const std::string& text, const std::string& reference = {},
      const std::string& counterparty = {}, const std::string& account = {})
{
    Paid one;
    one.amount = amount;
    one.text = text;
    one.reference = reference;
    one.counterparty = counterparty;
    one.counterparty_account = account;
    return one;
}

static const int64_t rounding {100};

static std::vector<OpenInvoice>
the_open ()
{
    return {to_customer ("1042", "104250", "c1", "Kunden AB", 1250'00),
            to_customer ("1043", "104359", "c1", "Kunden AB", 800'00),
            to_customer ("1044", "104458", "c2", "Annan Kund HB", 1250'00),
            from_supplier ("F-778", "7780012", "s1", "Leverantören AB", 3125'00,
                           {"5050-1055"}),
            from_supplier ("F-779", "", "s1", "Leverantören AB", 500'00,
                           {"5050-1055"})};
}

TEST (Invoices, TheReferenceSaysWhichOne)
{
    auto hits {invoices_for (paid (1250'00, "Bankgiroinsättning", "104458"),
                             the_open (), rounding)};
    ASSERT_EQ (hits.size (), 1u);
    EXPECT_EQ (hits[0].invoices, std::vector<size_t> {2});
    EXPECT_TRUE (hits[0].by_reference);
    EXPECT_TRUE (hits[0].amount_agrees);
    EXPECT_TRUE (hits[0].certain);
}

TEST (Invoices, TheReferenceSaysWhichOneAlsoWhenTheAmountIsAnother)
{
    auto hits {invoices_for (paid (1000'00, "Bankgiroinsättning 104250"),
                             the_open (), rounding)};
    ASSERT_EQ (hits.size (), 1u);
    EXPECT_EQ (hits[0].invoices, std::vector<size_t> {0});
    EXPECT_TRUE (hits[0].by_reference);
    EXPECT_FALSE (hits[0].amount_agrees);
    EXPECT_FALSE (hits[0].certain); /* Someone has to look at it. */
}

TEST (Invoices, TheNumberAndTheAmountSayWhichOne)
{
    auto hits {invoices_for (paid (800'00, "Faktura 1043 tack"), the_open (),
                             rounding)};
    ASSERT_EQ (hits.size (), 1u);
    EXPECT_EQ (hits[0].invoices, std::vector<size_t> {1});
    EXPECT_TRUE (hits[0].by_number);
    EXPECT_FALSE (hits[0].by_reference);
    EXPECT_TRUE (hits[0].certain);
    /* The number with another amount is nothing to go by. */
    EXPECT_TRUE (invoices_for (paid (810'00, "Faktura 1043"), the_open (),
                               rounding).empty ());
    /* Nor a number that is part of a longer one. */
    EXPECT_TRUE (invoices_for (paid (800'00, "Faktura 21043"), the_open (),
                               rounding).empty ());
}

TEST (Invoices, WhatIsLessThanTheRoundingAwayIsAllOfIt)
{
    auto hits {invoices_for (paid (799'60, "1043"), the_open (), rounding)};
    ASSERT_EQ (hits.size (), 1u);
    EXPECT_TRUE (hits[0].amount_agrees);
    EXPECT_TRUE (invoices_for (paid (799'00, "1043"), the_open (), rounding)
                     .empty ());
}

TEST (Invoices, TheNameAndTheAmountSayWhichOneButNotForCertain)
{
    auto hits {invoices_for (paid (800'00, "Insättning", "", "KUNDEN"),
                             the_open (), rounding)};
    ASSERT_EQ (hits.size (), 1u);
    EXPECT_EQ (hits[0].invoices, std::vector<size_t> {1});
    EXPECT_TRUE (hits[0].by_name);
    EXPECT_TRUE (hits[0].amount_agrees);
    EXPECT_FALSE (hits[0].certain);
    /* The name can be in the text. */
    hits = invoices_for (paid (800'00, "Insättning Kunden AB"), the_open (),
                         rounding);
    ASSERT_EQ (hits.size (), 1u);
    EXPECT_EQ (hits[0].invoices, std::vector<size_t> {1});
    /* The amount alone says nothing: two customers owe 1 250. */
    EXPECT_TRUE (invoices_for (paid (1250'00, "Insättning"), the_open (),
                               rounding).empty ());
}

TEST (Invoices, SeveralCanBePaidAtOnceWhenTheLineNamesThem)
{
    auto hits {invoices_for (paid (2050'00, "Fakt 1042, 1043"), the_open (),
                             rounding)};
    ASSERT_EQ (hits.size (), 1u);
    EXPECT_EQ (hits[0].invoices, (std::vector<size_t> {0, 1}));
    EXPECT_TRUE (hits[0].by_number);
    EXPECT_TRUE (hits[0].amount_agrees);
    /* By their references it is certain. */
    hits = invoices_for (paid (2050'00, "104250 104359"), the_open (), rounding);
    ASSERT_FALSE (hits.empty ());
    EXPECT_EQ (hits[0].invoices, (std::vector<size_t> {0, 1}));
    EXPECT_TRUE (hits[0].by_reference);
    EXPECT_TRUE (hits[0].certain);
}

TEST (Invoices, SeveralCanBePaidAtOnceWhenTheLineSaysWho)
{
    /* All that the customer owes. */
    auto hits {invoices_for (paid (2050'00, "Insättning", "", "Kunden AB"),
                             the_open (), rounding)};
    ASSERT_EQ (hits.size (), 1u);
    EXPECT_EQ (hits[0].invoices, (std::vector<size_t> {0, 1}));
    EXPECT_TRUE (hits[0].by_name);
    EXPECT_TRUE (hits[0].amount_agrees);
    EXPECT_FALSE (hits[0].certain);

    /* Or the only ones of them that come to the amount. */
    std::vector<OpenInvoice> three {
        to_customer ("1", "", "c1", "Kunden AB", 100'00),
        to_customer ("2", "", "c1", "Kunden AB", 250'00),
        to_customer ("3", "", "c1", "Kunden AB", 400'00)};
    hits = invoices_for (paid (650'00, "Insättning", "", "Kunden AB"), three,
                         rounding);
    ASSERT_EQ (hits.size (), 1u);
    EXPECT_EQ (hits[0].invoices, (std::vector<size_t> {1, 2}));

    /* Not when there are two ways to it. */
    three[0].open = 150'00; /* 150 + 250 = 400, and so is the third. */
    hits = invoices_for (paid (400'00, "Insättning", "", "Kunden AB"), three,
                         rounding);
    ASSERT_EQ (hits.size (), 2u);
    EXPECT_EQ (hits[0].invoices, std::vector<size_t> {2});
    EXPECT_EQ (hits[1].invoices, (std::vector<size_t> {0, 1}));
    three.push_back (to_customer ("4", "", "c1", "Kunden AB", 400'00));
    hits = invoices_for (paid (800'00, "Insättning", "", "Kunden AB"), three,
                         rounding);
    /* 3 + 4, or 1 + 2 + 3, or 1 + 2 + 4. */
    EXPECT_TRUE (hits.empty ());
}

TEST (Invoices, ASupplierIsKnownByWhereItWasPaid)
{
    auto hits {invoices_for (
        paid (-3125'00, "Bg-bet via internet", "", "", "5050-1055"), the_open (),
        rounding)};
    ASSERT_FALSE (hits.empty ());
    EXPECT_EQ (hits[0].invoices, std::vector<size_t> {3});
    EXPECT_TRUE (hits[0].by_account);
    EXPECT_TRUE (hits[0].amount_agrees);
    EXPECT_FALSE (hits[0].certain);
    /* Both of them in one payment. */
    hits = invoices_for (paid (-3625'00, "Bg-bet", "", "", "50501055"),
                         the_open (), rounding);
    ASSERT_EQ (hits.size (), 1u);
    EXPECT_EQ (hits[0].invoices, (std::vector<size_t> {3, 4}));
    /* And by its reference. */
    hits = invoices_for (paid (-3125'00, "7780012"), the_open (), rounding);
    ASSERT_EQ (hits.size (), 1u);
    EXPECT_TRUE (hits[0].certain);
}

TEST (Invoices, MoneyInIsNotForASupplierNorMoneyOutForACustomer)
{
    EXPECT_TRUE (invoices_for (paid (3125'00, "7780012"), the_open (), rounding)
                     .empty ());
    EXPECT_TRUE (invoices_for (paid (-1250'00, "104458"), the_open (), rounding)
                     .empty ());
    EXPECT_TRUE (invoices_for (paid (0, "104458"), the_open (), rounding)
                     .empty ());
}

TEST (Invoices, OneInAnotherCurrencyIsKnownByItsNumber)
{
    auto open {the_open ()};
    open.push_back (to_customer ("1050", "", "c3", "Kunde GmbH", 100'00));
    open.back ().foreign = true;
    auto hits {invoices_for (paid (1143'27, "Invoice 1050"), open, rounding)};
    ASSERT_EQ (hits.size (), 1u);
    EXPECT_EQ (hits[0].invoices, std::vector<size_t> {5});
    EXPECT_TRUE (hits[0].by_number);
    EXPECT_FALSE (hits[0].amount_agrees);
    EXPECT_FALSE (hits[0].certain);
}

TEST (Invoices, NoMoreThanAskedForAreGiven)
{
    std::vector<OpenInvoice> many;
    for (int i {0}; i < 9; ++i)
        many.push_back (to_customer (std::to_string (2000 + i), "",
                                     "c" + std::to_string (i), "Kunden AB",
                                     500'00));
    EXPECT_EQ (invoices_for (paid (500'00, "", "", "Kunden AB"), many, rounding)
                   .size (), 5u);
    EXPECT_EQ (invoices_for (paid (500'00, "", "", "Kunden AB"), many, rounding, 2)
                   .size (), 2u);
}

/* --- As it was entered before ------------------------------------------ */

static int64_t
sum_of (const std::vector<Share>& lines)
{
    return std::accumulate (lines.begin (), lines.end (), int64_t {0},
                            [] (int64_t sum, const Share& line)
                            { return sum + line.amount; });
}

TEST (Before, TheSharesAreKeptWhenTheAmountIsAnother)
{
    std::vector<Share> earlier {{"5010", 8000'00, "Hyra"}, {"2640", 2000'00, ""}};
    auto now {scaled (earlier, -10000'00, -12345'67)};
    ASSERT_TRUE (now);
    ASSERT_EQ (now->size (), 2u);
    EXPECT_EQ ((*now)[0], (Share {"5010", 9876'54, "Hyra"}));
    EXPECT_EQ ((*now)[1], (Share {"2640", 2469'13, ""}));
    EXPECT_EQ (sum_of (*now), 12345'67);
    /* The same amount gives the same lines. */
    EXPECT_EQ (*scaled (earlier, -10000'00, -10000'00), earlier);
}

TEST (Before, WhatRoundingLeavesGoesOnTheLargestLine)
{
    std::vector<Share> earlier {{"3001", -100, ""}, {"3002", -100, ""},
                                {"3003", -100, ""}};
    auto now {scaled (earlier, 300, 100)};
    ASSERT_TRUE (now);
    EXPECT_EQ (sum_of (*now), -100);
    EXPECT_EQ ((*now)[0].amount, -34);
    EXPECT_EQ ((*now)[1].amount, -33);
    EXPECT_EQ ((*now)[2].amount, -33);
}

TEST (Before, ALineThatWouldBeNothingIsLeftOut)
{
    auto now {scaled ({{"6570", 99999, ""}, {"3740", 1, ""}}, -100000, -10)};
    ASSERT_TRUE (now);
    ASSERT_EQ (now->size (), 1u);
    EXPECT_EQ ((*now)[0], (Share {"6570", 10, ""}));
}

TEST (Before, ThereIsNothingToGoByTheOtherWayOrFromAVoucherThatDoesNotAgree)
{
    std::vector<Share> earlier {{"5010", 8000'00, ""}, {"2640", 2000'00, ""}};
    EXPECT_FALSE (scaled (earlier, -10000'00, 500'00));
    EXPECT_FALSE (scaled (earlier, -10000'00, 0));
    EXPECT_FALSE (scaled (earlier, 0, -500'00));
    EXPECT_FALSE (scaled (earlier, -9000'00, -500'00));
    EXPECT_FALSE (scaled ({}, -9000'00, -500'00));
}

TEST (Before, TheSharesAlwaysComeToAllOfIt)
{
    std::mt19937 chance {20261226};
    for (int round {0}; round < 2000; ++round)
    {
        std::vector<Share> earlier;
        int64_t was {0};
        auto lines {1 + chance () % 4};
        for (unsigned i {0}; i < lines; ++i)
        {
            auto amount {static_cast<int64_t> (1 + chance () % 500000)};
            earlier.push_back ({"40" + std::to_string (i), amount, ""});
            was -= amount;
        }
        auto is {-static_cast<int64_t> (1 + chance () % 900000)};
        auto now {scaled (earlier, was, is)};
        if (!now)
            continue;
        EXPECT_EQ (sum_of (*now), -is) << "round " << round;
        for (const auto& line : *now)
            EXPECT_GT (line.amount, 0) << "round " << round;
    }
}

TEST (Before, TheWayIsTheAccountsAndWhichSide)
{
    std::vector<Share> one {{"5010", 8000'00, ""}, {"2640", 2000'00, ""}};
    std::vector<Share> other {{"2640", 10'00, "x"}, {"5010", 40'00, "y"}};
    EXPECT_EQ (way_of (one), way_of (other));
    EXPECT_NE (way_of (one), way_of ({{"5010", 8000'00, ""}}));
    EXPECT_NE (way_of (one),
               way_of ({{"5010", -8000'00, ""}, {"2640", 2000'00, ""}}));
}

/* --- The bank's balance and that of the books -------------------------- */

TEST (Balances, NothingIsSaidWithoutLines)
{
    auto result {reconcile ({}, {}, {{day (2026, 3, 1), 100, {}}},
                            day (2026, 3, 31))};
    EXPECT_FALSE (result.first);
    EXPECT_FALSE (result.bank_balance);
    EXPECT_TRUE (result.book_only.empty ());
}

TEST (Balances, WhatIsOnBothSidesExplainsNothing)
{
    /* The bank had 1 000 before; two lines, both in the books. */
    std::vector<ReconciledLine> lines {
        {day (2026, 3, 2), -150'00, 850'00, {{0, -150'00}}},
        {day (2026, 3, 5), 400'00, 1250'00, {{1, 400'00}}}};
    std::vector<ReconciledMatch> matches {
        {{day (2026, 3, 2)}, day (2026, 3, 2)},
        {{day (2026, 3, 5)}, day (2026, 3, 4)}};
    std::vector<ReconciledVoucher> vouchers {
        {day (2026, 3, 2), -150'00, 0}, {day (2026, 3, 4), 400'00, 1}};
    auto result {reconcile (lines, matches, vouchers, day (2026, 3, 31))};
    EXPECT_EQ (result.first, day (2026, 3, 2));
    EXPECT_EQ (result.bank_balance, 1250'00);
    EXPECT_EQ (result.bank_date, day (2026, 3, 5));
    EXPECT_EQ (result.bank_opening, 1000'00);
    EXPECT_EQ (result.unread, 0);
    EXPECT_TRUE (result.bank_only.empty ());
    EXPECT_TRUE (result.book_only.empty ());
}

TEST (Balances, AVoucherTheDayBeforeItsLineIsInTheBooksOnly)
{
    std::vector<ReconciledLine> lines {
        {day (2026, 3, 2), -150'00, 850'00, {{0, -150'00}}},
        {day (2026, 3, 5), 400'00, 1250'00, {{1, 400'00}}}};
    std::vector<ReconciledMatch> matches {
        {{day (2026, 3, 2)}, day (2026, 3, 2)},
        {{day (2026, 3, 5)}, day (2026, 3, 4)}};
    std::vector<ReconciledVoucher> vouchers {
        {day (2026, 3, 2), -150'00, 0}, {day (2026, 3, 4), 400'00, 1}};
    auto result {reconcile (lines, matches, vouchers, day (2026, 3, 4))};
    EXPECT_EQ (result.bank_balance, 850'00);
    EXPECT_EQ (result.bank_date, day (2026, 3, 2));
    EXPECT_TRUE (result.bank_only.empty ());
    EXPECT_EQ (result.book_only, std::vector<size_t> {1});
    EXPECT_EQ (result.book_only_sum, 400'00);
}

TEST (Balances, AVoucherFromBeforeTheFirstLineIsOnBothSides)
{
    /* The rent was entered two days before the first line that was read
     * in, which is the rent at the bank. */
    std::vector<ReconciledLine> lines {
        {day (2026, 3, 2), -150'00, 850'00, {{0, -150'00}}},
        {day (2026, 3, 5), 400'00, 1250'00, {}}};
    std::vector<ReconciledMatch> matches {
        {{day (2026, 3, 2)}, day (2026, 2, 28)}};
    std::vector<ReconciledVoucher> vouchers {{day (2026, 2, 28), -150'00, 0}};
    auto result {reconcile (lines, matches, vouchers, day (2026, 3, 31))};
    ASSERT_EQ (result.bank_only.size (), 1u);
    EXPECT_EQ (result.bank_only[0].line, 1u);
    EXPECT_EQ (result.bank_only_sum, 400'00);
    EXPECT_TRUE (result.book_only.empty ());
    EXPECT_EQ (result.early, -150'00);

    /* With a line that is not there yet the match is not, and the line is
     * at the bank only as before. */
    lines[1].taken.push_back ({0, 400'00});
    matches[0].lines.push_back (day (2026, 3, 5));
    vouchers[0].amount = 250'00;
    result = reconcile (lines, matches, vouchers, day (2026, 3, 4));
    ASSERT_EQ (result.bank_only.size (), 1u);
    EXPECT_EQ (result.bank_only[0].line, 0u);
    EXPECT_EQ (result.early, 0);
    result = reconcile (lines, matches, vouchers, day (2026, 3, 5));
    EXPECT_TRUE (result.bank_only.empty ());
    EXPECT_EQ (result.early, 250'00);
}

TEST (Balances, WhatNothingWasDoneWithIsAtTheBankOnly)
{
    std::vector<ReconciledLine> lines {
        {day (2026, 3, 2), -150'00, 850'00, {}},
        {day (2026, 3, 5), 400'00, 1250'00, {{0, 300'00}}},
        {day (2026, 3, 6), -10'00, 1240'00, {{1, -10'00}}}};
    /* A part of the second line is in the books; the third was struck. */
    std::vector<ReconciledMatch> matches {
        {{day (2026, 3, 5)}, day (2026, 3, 5)}, {{day (2026, 3, 6)}, {}}};
    std::vector<ReconciledVoucher> vouchers {
        {day (2026, 3, 5), 300'00, 0}, {day (2026, 3, 9), 75'00, {}},
        {day (2026, 3, 1), 999'00, {}}}; /* Before the first line. */
    auto result {reconcile (lines, matches, vouchers, day (2026, 3, 31))};
    ASSERT_EQ (result.bank_only.size (), 3u);
    EXPECT_EQ (result.bank_only[0].line, 0u);
    EXPECT_EQ (result.bank_only[0].amount, -150'00);
    EXPECT_EQ (result.bank_only[1].line, 1u);
    EXPECT_EQ (result.bank_only[1].amount, 100'00);
    EXPECT_EQ (result.bank_only[2].amount, -10'00);
    EXPECT_EQ (result.bank_only_sum, -60'00);
    EXPECT_EQ (result.book_only, std::vector<size_t> {1});
    EXPECT_EQ (result.book_only_sum, 75'00);
}

TEST (Balances, AStatementThatIsMissingIsWhatWasNotRead)
{
    /* Between the two lines the bank's balance went from 850 to 2 000. */
    std::vector<ReconciledLine> lines {
        {day (2026, 3, 2), -150'00, 850'00, {}},
        {day (2026, 5, 4), 100'00, 2100'00, {}}};
    auto before {reconcile (lines, {}, {}, day (2026, 3, 31))};
    EXPECT_EQ (before.bank_balance, 850'00);
    EXPECT_EQ (before.unread, 0);
    auto after {reconcile (lines, {}, {}, day (2026, 5, 31))};
    EXPECT_EQ (after.bank_balance, 2100'00);
    EXPECT_EQ (after.bank_opening, 1000'00);
    EXPECT_EQ (after.unread, 1150'00);
    EXPECT_EQ (after.bank_only_sum, -50'00);
}

TEST (Balances, ABankThatSaysNoBalanceHasNone)
{
    std::vector<ReconciledLine> lines {{day (2026, 3, 2), -150'00, {}, {}},
                                       {day (2026, 3, 5), 400'00, {}, {}}};
    auto result {reconcile (lines, {}, {}, day (2026, 3, 31))};
    EXPECT_FALSE (result.bank_balance);
    EXPECT_FALSE (result.bank_opening);
    EXPECT_EQ (result.bank_date, day (2026, 3, 5));
    EXPECT_EQ (result.bank_only_sum, 250'00);
    /* One line that says it is enough. */
    lines[0].balance = 850'00;
    result = reconcile (lines, {}, {}, day (2026, 3, 31));
    EXPECT_EQ (result.bank_balance, 1250'00);
    EXPECT_EQ (result.bank_opening, 1000'00);
}

/* Whatever is done with the lines, the difference between the books and the
 * bank is what was there before the first line and what is listed. */
TEST (Balances, TheDifferenceIsAlwaysWhatIsListed)
{
    std::mt19937 chance {18};
    auto pick {[&] (int from, int to)
               { return from + static_cast<int> (chance () % (to - from + 1)); }};
    for (int round {0}; round < 300; ++round)
    {
        const auto start {day (2026, 3, 10)};
        const int64_t bank_opening {1000'00};
        std::vector<ReconciledLine> lines;
        std::vector<ReconciledMatch> matches;
        std::vector<ReconciledVoucher> vouchers;
        std::vector<int64_t> said; /* The bank's balance after each line. */
        int64_t balance {bank_opening};
        int at {0};
        auto count {pick (1, 25)};
        auto gap {pick (0, count * 2)}; /* Often none. */
        for (int i {0}; i < count; ++i)
        {
            at += pick (0, 3);
            if (i == gap && i > 0)
                balance += pick (-500'00, 500'00); /* Not read in. */
            ReconciledLine line;
            line.date = later (start, at);
            line.amount = pick (-900'00, 900'00);
            if (line.amount == 0)
                line.amount = 1;
            balance += line.amount;
            line.balance = balance;
            said.push_back (balance);
            lines.push_back (line);
        }
        for (size_t i {0}; i < lines.size (); ++i)
        {
            auto& line {lines[i]};
            if (!line.taken.empty ())
                continue;
            switch (pick (0, 5))
            {
            case 0: /* Nothing is done with it. */
                break;
            case 1: /* It is struck out. */
                line.taken.push_back ({matches.size (), line.amount});
                matches.push_back ({{line.date}, {}});
                break;
            case 2: /* A voucher for all of it, some day near it. */
            {
                auto when {later (line.date, pick (-4, 4))};
                line.taken.push_back ({matches.size (), line.amount});
                vouchers.push_back ({when, line.amount, matches.size ()});
                matches.push_back ({{line.date}, when});
                break;
            }
            case 3: /* Two vouchers for a part each, and something left. */
                for (int part {0}; part < 2; ++part)
                {
                    auto amount {line.amount / 3};
                    if (amount == 0)
                        continue;
                    auto when {later (line.date, pick (-2, 6))};
                    line.taken.push_back ({matches.size (), amount});
                    vouchers.push_back ({when, amount, matches.size ()});
                    matches.push_back ({{line.date}, when});
                }
                break;
            default: /* One voucher for this line and the next. */
            {
                if (i + 1 == lines.size ())
                    break;
                auto& next {lines[i + 1]};
                auto when {later (line.date, pick (-1, 3))};
                line.taken.push_back ({matches.size (), line.amount});
                next.taken.push_back ({matches.size (), next.amount});
                vouchers.push_back (
                    {when, line.amount + next.amount, matches.size ()});
                matches.push_back ({{line.date, next.date}, when});
                break;
            }
            }
        }
        /* And vouchers that no line is held against. */
        for (int i {pick (0, 6)}; i > 0; --i)
            vouchers.push_back (
                {later (start, pick (-6, at + 6)), pick (-300'00, 300'00), {}});

        const auto first {lines.front ().date};
        const int64_t books_opening {777'00};
        for (int past {0}; past <= at + 8; ++past)
        {
            auto on {later (first, past)};
            if (on < first)
                continue;
            int64_t books {books_opening};
            for (const auto& voucher : vouchers)
                if (voucher.date >= first && voucher.date <= on)
                    books += voucher.amount;
            int64_t bank {bank_opening};
            for (size_t i {0}; i < lines.size (); ++i)
                if (lines[i].date <= on)
                    bank = said[i];
            auto result {reconcile (lines, matches, vouchers, on)};
            ASSERT_TRUE (result.bank_balance);
            EXPECT_EQ (*result.bank_balance, bank)
                << "round " << round << ", day " << past;
            EXPECT_EQ (result.bank_opening, bank_opening);
            EXPECT_EQ (books - bank,
                       books_opening - *result.bank_opening - result.early +
                           result.book_only_sum - result.bank_only_sum -
                           result.unread)
                << "round " << round << ", day " << past;
            int64_t listed {0};
            for (const auto& left : result.bank_only)
                listed += left.amount;
            EXPECT_EQ (listed, result.bank_only_sum);
            listed = 0;
            for (auto place : result.book_only)
                listed += vouchers[place].amount;
            EXPECT_EQ (listed, result.book_only_sum);
        }
    }
}
