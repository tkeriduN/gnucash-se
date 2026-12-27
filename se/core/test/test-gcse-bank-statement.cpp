// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/* The reader of what a bank gives of an account, which needs neither engine
 * nor company. The files are written here, after what is said of the banks'
 * own: no file of a bank is in the tree.
 * Design: docs/design/17-bank-import.md. */

#include <bank-statement.hpp>

#include <zip-maker.hpp>

#include <gtest/gtest.h>

#include <fstream>
#include <limits>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <string_view>

using namespace gcse::bank;
using namespace std::string_literals;

static bool
found (const File& file, const std::string& code, Weight weight, int row = -1,
       const std::string& detail = {})
{
    for (const auto& finding : file.findings)
        if (finding.code == code && finding.weight == weight &&
            (row < 0 || finding.row == row) &&
            (detail.empty () || finding.detail == detail))
            return true;
    return false;
}

static std::string
codes (const File& file)
{
    std::string out;
    for (const auto& finding : file.findings)
        out += finding.code + "@" + std::to_string (finding.row) + "[" +
            finding.detail + "] ";
    return out;
}

static Date
day (int year, unsigned month, unsigned day_of_month)
{
    return Date {std::chrono::year {year}, std::chrono::month {month},
                 std::chrono::day {day_of_month}};
}

/* The one account of a file that has one. */
static const Statement&
only (const File& file)
{
    EXPECT_EQ (file.statements.size (), 1u) << codes (file);
    static const Statement none;
    return file.statements.empty () ? none : file.statements.front ();
}

static const char* const two_formats {R"({"format": 1, "formats": [
  {"id": "nordea-csv", "bank": "Nordea",
   "headers": ["Bokföringsdag", "Belopp", "Namn", "Rubrik", "Saldo"],
   "columns": {"date": "Bokföringsdag", "amount": "Belopp",
               "counterparty": "Namn", "text": "Rubrik", "balance": "Saldo",
               "currency": "Valuta"}},
  {"id": "the-other-way", "bank": "Banken", "verified": true, "negate": true,
   "headers": ["Dag", "Dragning"],
   "columns": {"date": "Dag", "amount": "Dragning", "text": ["Vad", "Vem"]}}
]})"};

static std::vector<Format>
known ()
{
    auto formats {formats_from_json (two_formats)};
    EXPECT_TRUE (formats.has_value ()) << (formats ? "" : formats.error ());
    return formats ? *formats : std::vector<Format> {};
}

/* --- Tables as text ---------------------------------------------------- */

TEST (BankTable, AFileOfAKnownFormatIsReadWithIt)
{
    /* The newest line first, as the bank has them. */
    auto formats {known ()};
    auto file {read (
        "Bokföringsdag;Belopp;Avsändare;Mottagare;Namn;Rubrik;Saldo;Valuta\n"
        "2026-01-15;-1 250,00;1234567;;Hyresvärden AB;Hyra januari;8 715,50;SEK\n"
        "2026-01-15;-34,50;1234567;;;Kortköp ICA;9 965,50;SEK\n"
        "2026-01-02;10 000,00;;1234567;Kunden AB;Faktura 1001;10 000,00;SEK\n",
        {.formats = &formats})};
    EXPECT_FALSE (file.stopped ()) << codes (file);
    EXPECT_EQ (file.kind, Kind::TABLE);
    EXPECT_EQ (file.format, "nordea-csv");
    EXPECT_EQ (file.bank, "Nordea");
    EXPECT_EQ (file.encoding, "utf-8");
    EXPECT_EQ (file.rows, 4);
    EXPECT_EQ (file.skipped, 1);
    EXPECT_TRUE (found (file, "bank.format-untried", Weight::REMARK, 0,
                        "nordea-csv"));
    EXPECT_EQ (file.findings.size (), 1u) << codes (file);
    EXPECT_EQ (file.layout.header_row, 0);
    EXPECT_EQ (file.layout.decimal, ',');

    const auto& statement {only (file)};
    EXPECT_EQ (statement.currency, "SEK");
    EXPECT_EQ (statement.account, "");
    ASSERT_EQ (statement.lines.size (), 3u);
    EXPECT_EQ (statement.opening, 0);
    EXPECT_EQ (statement.closing, 871550);
    EXPECT_EQ (statement.from, day (2026, 1, 2));
    EXPECT_EQ (statement.to, day (2026, 1, 15));

    const auto& first {statement.lines[0]};
    EXPECT_EQ (first.date, day (2026, 1, 2));
    EXPECT_EQ (first.amount, 1000000);
    EXPECT_EQ (first.text, "Faktura 1001");
    EXPECT_EQ (first.counterparty, "Kunden AB");
    EXPECT_EQ (first.balance, 1000000);
    EXPECT_EQ (first.row, 4);
    /* Within a day the order is the bank's: the purchase before the rent. */
    EXPECT_EQ (statement.lines[1].text, "Kortköp ICA");
    EXPECT_EQ (statement.lines[1].amount, -3450);
    EXPECT_EQ (statement.lines[2].text, "Hyra januari");
    EXPECT_EQ (statement.lines[2].row, 2);
}

TEST (BankTable, AVerifiedFormatSaysNothingAndMayTurnTheSigns)
{
    auto formats {known ()};
    auto file {read ("Utdrag för kontot\n\nDag,Vad,Vem,Dragning\n"
                     "2026-02-01,Avgift,Banken,45.00\n"
                     "2026-02-03,Insatt,,-500.00\n",
                     {.formats = &formats})};
    EXPECT_TRUE (file.findings.empty ()) << codes (file);
    EXPECT_EQ (file.format, "the-other-way");
    EXPECT_EQ (file.layout.header_row, 1);
    EXPECT_EQ (file.layout.decimal, '.');
    const auto& lines {only (file).lines};
    ASSERT_EQ (lines.size (), 2u);
    EXPECT_EQ (lines[0].amount, -4500);
    EXPECT_EQ (lines[0].text, "Avgift Banken");
    EXPECT_EQ (lines[1].amount, 50000);
    EXPECT_EQ (lines[1].text, "Insatt");
}

TEST (BankTable, HeadingsThatAreUsualAreEnough)
{
    auto file {read ("Datum\tBeskrivning\tInsättning\tUttag\tSaldo\n"
                     "2026-03-01\tLön\t\t25 000,00\t5 000,00\n"
                     "2026-03-02\tKund betalar\t1 200,00\t\t6 200,00\n"
                     "2026-03-02\tRänta\t\t-3,25\t6 196,75\n")};
    EXPECT_TRUE (file.findings.empty ()) << codes (file);
    EXPECT_EQ (file.format, "headings");
    EXPECT_EQ (file.layout.paid_in, 2);
    EXPECT_EQ (file.layout.paid_out, 3);
    const auto& statement {only (file)};
    ASSERT_EQ (statement.lines.size (), 3u);
    EXPECT_EQ (statement.lines[0].amount, -2500000);
    EXPECT_EQ (statement.lines[1].amount, 120000);
    EXPECT_EQ (statement.lines[2].amount, -325);
    EXPECT_EQ (statement.opening, 3000000);
    EXPECT_EQ (statement.closing, 619675);
}

TEST (BankTable, ATableWithoutHeadingIsToldFromWhatItHolds)
{
    /* Rows copied out of the internet bank: what it was, the day of the
     * purchase, the day it was booked, the amount and the balance. */
    auto file {read ("Swish VÄSTTRAFIK AB;2019-07-14;2019-07-15;-28,00;24 207,40\n"
                     "Kortköp COOP;2019-07-12;2019-07-12;-312,90;24 235,40\n"
                     "Lön;2019-07-11;2019-07-11;24 000,00;24 548,30\n")};
    EXPECT_FALSE (file.stopped ()) << codes (file);
    EXPECT_EQ (file.format, "content");
    EXPECT_TRUE (found (file, "bank.layout-guessed", Weight::CONFIRM, 0));
    EXPECT_EQ (file.layout.header_row, -1);
    EXPECT_EQ (file.layout.date, 2);
    EXPECT_EQ (file.layout.value_date, 1);
    EXPECT_EQ (file.layout.amount, 3);
    EXPECT_EQ (file.layout.balance, 4);
    EXPECT_EQ (file.layout.text, std::vector<int> {0});
    const auto& statement {only (file)};
    ASSERT_EQ (statement.lines.size (), 3u);
    EXPECT_EQ (statement.lines[0].text, "Lön");
    EXPECT_EQ (statement.lines[2].text, "Swish VÄSTTRAFIK AB");
    EXPECT_EQ (statement.lines[2].date, day (2019, 7, 15));
    EXPECT_EQ (statement.lines[2].value_date, day (2019, 7, 14));
    EXPECT_EQ (statement.closing, 2420740);
    ASSERT_EQ (file.preview.rows.size (), 3u);
    EXPECT_EQ (file.preview.rows[0][0].text, "Swish VÄSTTRAFIK AB");
}

TEST (BankTable, ATableThatNothingIsToldFromStopsWithItsFirstRows)
{
    auto file {read ("a;b;c\nd;e;f\n")};
    EXPECT_TRUE (file.stopped ());
    EXPECT_TRUE (found (file, "bank.layout-unknown", Weight::STOPS, 0));
    EXPECT_EQ (file.kind, Kind::TABLE);
    ASSERT_EQ (file.preview.rows.size (), 2u);
    EXPECT_EQ (file.preview.rows[1][2].text, "f");
    EXPECT_EQ (file.preview.numbers, (std::vector<int> {1, 2}));
    EXPECT_TRUE (file.statements.empty ());
}

TEST (BankTable, SomebodyCanSayWhichColumnIsWhich)
{
    Layout layout;
    layout.first_row = 1;
    layout.date = 2;
    layout.amount = 0;
    layout.text = {3, 1};
    layout.negate = true;
    layout.date_order = "dmy";
    auto file {read ("a;b;c;d\n12,50;till;03-02-26;Avgift\n"
                     "-99,00;från;04-02-26;Insatt\n",
                     {.layout = layout})};
    EXPECT_TRUE (file.findings.empty ()) << codes (file);
    EXPECT_EQ (file.format, "layout");
    const auto& lines {only (file).lines};
    ASSERT_EQ (lines.size (), 2u);
    EXPECT_EQ (lines[0].date, day (2026, 2, 3));
    EXPECT_EQ (lines[0].amount, -1250);
    EXPECT_EQ (lines[0].text, "Avgift till");
    EXPECT_EQ (lines[1].amount, 9900);

    /* What cannot be is taken out of a layout, not followed. */
    layout.date = 9999;
    layout.text = {-5, 70, 1};
    layout.first_row = -3;
    layout.header_row = 44;
    auto other {read ("a;b\nc;d\n", {.layout = layout})};
    EXPECT_TRUE (found (other, "bank.layout-unknown", Weight::STOPS));
    EXPECT_EQ (other.layout.date, -1);
    EXPECT_EQ (other.layout.text, std::vector<int> {1});
    EXPECT_EQ (other.layout.first_row, 0);
    EXPECT_EQ (other.layout.header_row, -1);
}

TEST (BankTable, AmountsAreReadAsBanksWriteThem)
{
    struct
    {
        const char* written;
        int64_t amount;
    } cases[] {
        {"1 234,50", 123450},
        {"-28,00", -2800},
        {"28,00-", -2800},
        {"1.234,50", 123450},
        {"(500,00)", -50000},
        {"\xe2\x88\x92" "12,50", -1250},       /* A minus sign of its own. */
        {"1\xc2\xa0" "234,50 kr", 123450},     /* A space that does not break. */
        {"SEK 99,90", 9990},
        {"+100", 10000},
        {"7", 700},
        {"0,5", 50},
        {"-0,05", -5},
        {"12 345 678 901,23", 1234567890123},
    };
    for (const auto& one : cases)
    {
        auto file {read ("Datum;Text;Belopp\n2026-01-01;x;\""s + one.written +
                         "\"\n")};
        ASSERT_EQ (file.lines (), 1) << one.written << ": " << codes (file);
        EXPECT_EQ (only (file).lines[0].amount, one.amount) << one.written;
        EXPECT_TRUE (file.findings.empty ()) << one.written << codes (file);
    }
    /* A point before the hundredths, where the amounts of the file say so. */
    auto file {read ("Date;Description;Amount\n2026-01-01;x;1,234.50\n"
                     "2026-01-02;y;-0.75\n")};
    ASSERT_EQ (file.lines (), 2) << codes (file);
    EXPECT_EQ (only (file).lines[0].amount, 123450);
    EXPECT_EQ (only (file).lines[1].amount, -75);
    EXPECT_EQ (file.layout.decimal, '.');
}

TEST (BankTable, WhatIsNoAmountIsNotMadeIntoOne)
{
    for (auto written : {"12,5x", "1,2,3", "abc", "--", "1e5", "12.34.56,7,8",
                         "123456789012345678"})
    {
        auto file {read ("Datum;Text;Belopp\n2026-01-01;x;\""s + written +
                         "\"\n2026-01-02;y;1,00\n")};
        EXPECT_EQ (file.lines (), 1) << written;
        EXPECT_TRUE (found (file, "bank.row-unreadable", Weight::CONFIRM, 2,
                            written)) << written << ": " << codes (file);
    }
    /* More than hundredths: somebody has to look. */
    auto file {read ("Datum;Text;Belopp\n2026-01-01;x;10,005\n")};
    ASSERT_EQ (file.lines (), 1);
    EXPECT_EQ (only (file).lines[0].amount, 1001);
    EXPECT_TRUE (found (file, "bank.amount-rounded", Weight::CONFIRM, 2));
}

TEST (BankTable, AnAmountHasALimitHoweverItIsWritten)
{
    auto file {read ("Datum;Text;Belopp\n2026-01-01;x;999999999999,99\n"
                     "2026-01-02;y;1000000000000,00\n")};
    ASSERT_EQ (file.lines (), 1) << codes (file);
    EXPECT_EQ (only (file).lines[0].amount, 99'999'999'999'999);
    EXPECT_TRUE (found (file, "bank.row-unreadable", Weight::CONFIRM, 3,
                        "1000000000000,00")) << codes (file);
}

TEST (BankTable, WhatStopsAFileIsSaidHoweverMuchElseIs)
{
    /* More rows that cannot be read than there is room to tell of. */
    std::string text {"Datum;Text;Belopp\n"};
    for (int i {0}; i < 2500; ++i)
        text += "2026-01-01;x;12,5x\n";
    auto file {read (text)};
    EXPECT_EQ (file.lines (), 0);
    EXPECT_GT (file.more_findings, 0);
    EXPECT_TRUE (file.stopped ());
    EXPECT_TRUE (found (file, "bank.no-lines", Weight::STOPS));
}

TEST (BankAmounts, ASumThatThereIsNoRoomForStaysAtTheLargest)
{
    constexpr auto most {std::numeric_limits<int64_t>::max ()};
    EXPECT_EQ (added (150, -200), -50);
    EXPECT_EQ (added (most - 1, 1), most);
    EXPECT_EQ (added (most, 1), most);
    EXPECT_EQ (added (-most, -1), -most);
    EXPECT_EQ (added (-most, -most), -most);
    EXPECT_EQ (added (most, -most), 0);
}

TEST (BankTable, DaysAreReadAsBanksWriteThem)
{
    struct
    {
        const char* written;
        Date date;
    } cases[] {
        {"2026-03-31", day (2026, 3, 31)},
        {"20260331", day (2026, 3, 31)},
        {"31.03.2026", day (2026, 3, 31)},
        {"31/03/2026", day (2026, 3, 31)},
        {"2026-03-31 12:30:00", day (2026, 3, 31)},
        {"2026-03-31T12:30:00", day (2026, 3, 31)},
        {"26-03-31", day (2026, 3, 31)},
        {"2026/3/1", day (2026, 3, 1)},
        {"2024-02-29", day (2024, 2, 29)},
    };
    for (const auto& one : cases)
    {
        auto file {read ("Datum;Text;Belopp\n"s + one.written + ";x;1,00\n")};
        ASSERT_EQ (file.lines (), 1) << one.written << ": " << codes (file);
        EXPECT_EQ (only (file).lines[0].date, one.date) << one.written;
    }
    for (auto written : {"2026-02-30", "2026-13-01", "31.31.2026", "igår",
                         "1889-01-01", "2026-01", "2026-01-01-01"})
    {
        auto file {read ("Datum;Text;Belopp\n"s + written + ";x;1,00\n")};
        EXPECT_EQ (file.lines (), 0) << written;
        EXPECT_TRUE (found (file, "bank.row-unreadable", Weight::CONFIRM, 2,
                            written)) << written << ": " << codes (file);
    }
    /* The month first, where a day of the file cannot be read otherwise. */
    auto file {read ("Date;Description;Amount\n01/02/2026;x;1.00\n"
                     "01/15/2026;y;2.00\n")};
    ASSERT_EQ (file.lines (), 2) << codes (file);
    EXPECT_EQ (file.layout.date_order, "mdy");
    EXPECT_EQ (only (file).lines[0].date, day (2026, 1, 2));
    EXPECT_EQ (only (file).lines[1].date, day (2026, 1, 15));
}

TEST (BankTable, OtherCharacterSetsAreRead)
{
    /* Windows-1252, as an older export has it. */
    auto file {read ("Bokf\xf6ringsdag;Belopp;Rubrik\r\n"
                     "2026-01-02;-10,00;K\xf6p hos \xc5ke \x96 \x80\r\n")};
    EXPECT_EQ (file.encoding, "windows-1252");
    ASSERT_EQ (file.lines (), 1) << codes (file);
    EXPECT_EQ (only (file).lines[0].text, "Köp hos Åke – €");

    /* UTF-8 with a mark first. */
    file = read ("\xef\xbb\xbf" "Datum;Text;Belopp\n2026-01-02;Kött;-10,00\n");
    EXPECT_EQ (file.encoding, "utf-8");
    ASSERT_EQ (file.lines (), 1) << codes (file);
    EXPECT_EQ (only (file).lines[0].text, "Kött");

    /* UTF-16, which Excel calls Unicode text. */
    std::u16string wide {u"\uFEFFDatum\tText\tBelopp\r\n"
                         u"2026-01-02\tSmörgås 😀\t-10,00\r\n"};
    std::string little, big;
    for (auto unit : wide)
    {
        little += static_cast<char> (unit & 0xff);
        little += static_cast<char> (unit >> 8);
        big += static_cast<char> (unit >> 8);
        big += static_cast<char> (unit & 0xff);
    }
    for (const auto& bytes : {little, big})
    {
        file = read (bytes);
        EXPECT_EQ (file.encoding, "utf-16");
        ASSERT_EQ (file.lines (), 1) << codes (file);
        EXPECT_EQ (only (file).lines[0].text, "Smörgås 😀");
        EXPECT_EQ (only (file).lines[0].amount, -1000);
    }
}

TEST (BankTable, QuotationMarksAreThoseOfCsv)
{
    auto file {read ("\"Datum\",\"Text\",\"Belopp\"\r\n"
                     "\"2026-01-02\",\"Köp, \"\"stort\"\"\nrad två\",\"-1 000,50\"\r\n"
                     "2026-01-03, 5\" rör ,\"2,00\"\r\n")};
    ASSERT_EQ (file.lines (), 2) << codes (file);
    const auto& lines {only (file).lines};
    EXPECT_EQ (lines[0].text, "Köp, \"stort\" rad två");
    EXPECT_EQ (lines[0].amount, -100050);
    EXPECT_EQ (lines[0].row, 2);
    EXPECT_EQ (lines[1].text, "5\" rör");
    /* The second line of the file's second row is the third of the file. */
    EXPECT_EQ (lines[1].row, 4);
}

TEST (BankTable, TwoPaymentsThatAreAlikeAreTwoLines)
{
    auto file {read ("Datum;Text;Belopp\n2026-01-02;Swish;-50,00\n"
                     "2026-01-02;Swish;-50,00\n")};
    const auto& lines {only (file).lines};
    ASSERT_EQ (lines.size (), 2u);
    EXPECT_EQ (lines[0].row, 2);
    EXPECT_EQ (lines[1].row, 3);
}

TEST (BankTable, ABalanceThatDoesNotFollowHasToBeConfirmed)
{
    auto file {read ("Datum;Text;Belopp;Saldo\n"
                     "2026-01-02;a;100,00;100,00\n"
                     "2026-01-03;b;50,00;150,00\n"
                     "2026-01-04;c;-20,00;140,00\n"
                     "2026-01-05;d;10,00;150,00\n")};
    EXPECT_FALSE (file.stopped ());
    EXPECT_TRUE (found (file, "bank.balance-broken", Weight::CONFIRM, 4,
                        "10.00")) << codes (file);
    EXPECT_EQ (file.findings.size (), 1u) << codes (file);
    EXPECT_EQ (only (file).closing, 15000);
}

TEST (BankTable, RowsThatHoldNoTransactionAreLeftOutAndCounted)
{
    auto file {read ("Kontoutdrag;;\n"
                     "Datum;Text;Belopp\n"
                     "2026-01-02;a;100,00\n"
                     ";Summa;\n"
                     "inte en dag;b;5,00\n"
                     "2026-01-03;c;\n"
                     "Datum;Text;Belopp\n"
                     "2026-01-04;d;-1,00\n")};
    EXPECT_EQ (file.rows, 8);
    EXPECT_EQ (file.lines (), 2);
    /* The title, the heading, the sum and the heading that came again. */
    EXPECT_EQ (file.skipped, 4);
    EXPECT_TRUE (found (file, "bank.rows-skipped", Weight::REMARK, 0, "2"));
    EXPECT_TRUE (found (file, "bank.row-unreadable", Weight::CONFIRM, 5,
                        "inte en dag"));
    EXPECT_TRUE (found (file, "bank.row-unreadable", Weight::CONFIRM, 6));
    EXPECT_EQ (file.findings.size (), 3u) << codes (file);
}

TEST (BankTable, AFileWithSeveralAccountsHasAStatementOfEach)
{
    auto file {read (
        "* Transaktioner Period 2026-01-01 till 2026-01-31\n"
        "Radnummer,Clearingnummer,Kontonummer,Produkt,Valuta,Bokföringsdag,"
        "Transaktionsdag,Valutadag,Referens,Beskrivning,Belopp,Bokfört saldo\n"
        "1,8327-9,123 456 789-0,Företagskonto,SEK,2026-01-20,2026-01-20,"
        "2026-01-20,1234567897,Bankgiro inbet,\"1 500,00\",\"2 500,00\"\n"
        "2,8327-9,987 654 321-0,Sparkonto,SEK,2026-01-10,2026-01-10,"
        "2026-01-10,,Överföring,\"-200,00\",\"800,00\"\n"
        "3,8327-9,123 456 789-0,Företagskonto,SEK,2026-01-05,2026-01-05,"
        "2026-01-05,,Avgift,\"-50,00\",\"1 000,00\"\n")};
    EXPECT_EQ (file.format, "headings");
    EXPECT_TRUE (found (file, "bank.several-accounts", Weight::REMARK, 0, "2"));
    ASSERT_EQ (file.statements.size (), 2u) << codes (file);
    EXPECT_EQ (file.statements[0].account, "832791234567890");
    EXPECT_EQ (file.statements[0].currency, "SEK");
    ASSERT_EQ (file.statements[0].lines.size (), 2u);
    EXPECT_EQ (file.statements[0].lines[0].text, "Avgift");
    EXPECT_EQ (file.statements[0].lines[1].reference, "1234567897");
    EXPECT_EQ (file.statements[0].opening, 105000);
    EXPECT_EQ (file.statements[0].closing, 250000);
    EXPECT_EQ (file.statements[1].account, "832799876543210");
    EXPECT_EQ (file.statements[1].lines.size (), 1u);
}

TEST (BankTable, DaysThatAreOutOfOrderArePutInOrder)
{
    auto file {read ("Datum;Text;Belopp\n2026-01-05;a;1,00\n"
                     "2026-01-03;b;2,00\n2026-01-04;c;3,00\n")};
    EXPECT_TRUE (found (file, "bank.dates-out-of-order", Weight::REMARK, 0));
    const auto& lines {only (file).lines};
    ASSERT_EQ (lines.size (), 3u);
    EXPECT_EQ (lines[0].text, "b");
    EXPECT_EQ (lines[1].text, "c");
    EXPECT_EQ (lines[2].text, "a");
}

TEST (BankTable, WhatIsNoStatementIsSaidToBeNone)
{
    for (const auto& bytes : {""s, "   \n\n"s, "just a line of text"s,
                              "one\ntwo\nthree\n"s, "a;b\0c;d\n"s,
                              "\x01\x02\x03\x04\x05\x06"s})
    {
        auto file {read (bytes)};
        EXPECT_TRUE (file.stopped ());
        EXPECT_TRUE (found (file, "bank.not-a-statement", Weight::STOPS, 0))
            << codes (file);
        EXPECT_EQ (file.findings.size (), 1u);
    }
    EXPECT_TRUE (found (read ("%PDF-1.7\n..."), "bank.is-pdf", Weight::STOPS));
    EXPECT_TRUE (found (read ("\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1..."),
                        "bank.old-workbook", Weight::STOPS));
    /* A heading and nothing under it. */
    auto file {read ("Datum;Text;Belopp\n")};
    EXPECT_TRUE (found (file, "bank.no-lines", Weight::STOPS, 0)) << codes (file);
}

TEST (BankTable, AFileHasALimit)
{
    std::string many {"Datum;Text;Belopp\n"};
    for (int i = 0; i < 100000; ++i)
        many += "2026-01-02;x;1,00\n";
    EXPECT_TRUE (found (read (many), "bank.too-large", Weight::STOPS));
    many.resize (many.size () - 18);
    auto file {read (many)};
    EXPECT_FALSE (file.stopped ()) << codes (file);
    EXPECT_EQ (file.lines (), 99999);

    /* A cell is not longer than a text can be, and a row not wider than a
     * table. */
    std::string wide {"Datum;Text;Belopp"};
    for (int i = 0; i < 300; ++i)
        wide += ";x";
    wide += "\n2026-01-02;" + std::string (100000, 'a') + ";1,00\n";
    file = read (wide);
    ASSERT_EQ (file.lines (), 1) << codes (file);
    EXPECT_EQ (only (file).lines[0].text.size (), 500u);
    EXPECT_LE (file.preview.rows[0].size (), 64u);
    EXPECT_LE (file.preview.rows[1][1].text.size (), 120u);

    /* Findings too, but what stops the file is always among them: here, that
     * no row could be read. */
    std::string wrong {"Datum;Text;Belopp\n"};
    for (int i = 0; i < 3000; ++i)
        wrong += "2026-01-02;x;fel\n";
    file = read (wrong);
    EXPECT_EQ (file.findings.size (), 2001u);
    EXPECT_GE (file.more_findings, 1000);
    EXPECT_TRUE (file.stopped ());
    EXPECT_TRUE (found (file, "bank.no-lines", Weight::STOPS, 0));
}

/* --- Workbooks --------------------------------------------------------- */

static std::string
workbook (const std::string& sheet, const std::string& strings = {})
{
    std::vector<gcse::test::ZipFile> files {
        {"[Content_Types].xml", "<Types/>"},
        {"xl/workbook.xml", "<workbook/>"},
        {"xl/worksheets/sheet1.xml",
         "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
         "<worksheet xmlns=\"http://schemas.openxmlformats.org/"
         "spreadsheetml/2006/main\"><sheetData>" + sheet +
         "</sheetData></worksheet>"},
    };
    if (!strings.empty ())
        files.push_back ({"xl/sharedStrings.xml",
                          "<sst xmlns=\"http://schemas.openxmlformats.org/"
                          "spreadsheetml/2006/main\">" + strings + "</sst>",
                          false});
    return gcse::test::make_zip (files);
}

TEST (BankWorkbook, AWorkbookIsReadWithItsNumbersAndDays)
{
    /* Strings are in a list of their own, numbers are written with a point,
     * and a day is the number of days since the end of 1899. */
    auto strings {"<si><t>Bokföringsdatum</t></si><si><t>Valutadatum</t></si>"
                  "<si><t>Verifikationsnummer</t></si><si><t>Text</t></si>"
                  "<si><t>Belopp</t></si><si><t>Saldo</t></si>"
                  "<si><r><t>Bg 123-4567 </t></r><r><t>Kunden AB</t></r>"
                  "<rPh><t>hörs inte</t></rPh></si>"
                  "<si><t xml:space=\"preserve\">  Hyra  </t></si>"s};
    auto sheet {
        "<row r=\"1\"><c r=\"A1\" t=\"s\"><v>0</v></c><c r=\"B1\" t=\"s\"><v>1</v></c>"
        "<c r=\"C1\" t=\"s\"><v>2</v></c><c r=\"D1\" t=\"s\"><v>3</v></c>"
        "<c r=\"E1\" t=\"s\"><v>4</v></c><c r=\"F1\" t=\"s\"><v>5</v></c></row>"
        "<row r=\"2\"><c r=\"A2\" s=\"1\"><v>46024</v></c><c r=\"B2\"><v>46024.5</v></c>"
        "<c r=\"C2\" t=\"str\"><v>5490990012</v></c><c r=\"D2\" t=\"s\"><v>6</v></c>"
        "<c r=\"E2\"><v>1234.5</v></c><c r=\"F2\"><v>11234.5</v></c></row>"
        "<row r=\"4\"><c r=\"A4\" t=\"d\"><v>2026-01-05T00:00:00</v></c>"
        "<c r=\"D4\" t=\"s\"><v>7</v></c><c r=\"E4\"><v>-8000</v></c>"
        "<c r=\"F4\"><v>3234.5000000000005</v></c></row>"
        "<row r=\"5\"><c r=\"A5\" t=\"inlineStr\"><is><t>2026-01-07</t></is></c>"
        "<c r=\"D5\" t=\"inlineStr\"><is><t>Ränta</t></is></c>"
        "<c r=\"E5\"><f>1+1</f><v>1.1E1</v></c><c r=\"F5\"><v>3245.5</v></c></row>"s};
    auto formats {formats_from_json (R"({"format": 1, "formats": [
        {"id": "seb-xlsx", "bank": "SEB", "verified": true,
         "headers": ["Bokföringsdatum", "Verifikationsnummer", "Belopp"],
         "columns": {"date": "Bokföringsdatum", "value_date": "Valutadatum",
                     "bank_id": "Verifikationsnummer", "text": "Text",
                     "amount": "Belopp", "balance": "Saldo"}}]})")};
    ASSERT_TRUE (formats.has_value ()) << formats.error ();
    auto file {read (workbook (sheet, strings), {.formats = &*formats})};
    EXPECT_TRUE (file.findings.empty ()) << codes (file);
    EXPECT_EQ (file.kind, Kind::WORKBOOK);
    EXPECT_EQ (file.format, "seb-xlsx");
    EXPECT_EQ (file.rows, 4);
    const auto& statement {only (file)};
    ASSERT_EQ (statement.lines.size (), 3u);
    const auto& first {statement.lines[0]};
    EXPECT_EQ (first.date, day (2026, 1, 2));
    EXPECT_EQ (first.value_date, day (2026, 1, 2));
    EXPECT_EQ (first.bank_id, "5490990012");
    EXPECT_EQ (first.text, "Bg 123-4567 Kunden AB");
    EXPECT_EQ (first.amount, 123450);
    EXPECT_EQ (first.row, 2);
    EXPECT_EQ (statement.lines[1].date, day (2026, 1, 5));
    EXPECT_EQ (statement.lines[1].text, "Hyra");
    EXPECT_EQ (statement.lines[1].amount, -800000);
    EXPECT_EQ (statement.lines[1].balance, 323450);
    EXPECT_EQ (statement.lines[1].row, 4);
    EXPECT_EQ (statement.lines[2].text, "Ränta");
    EXPECT_EQ (statement.lines[2].amount, 1100);
    EXPECT_EQ (statement.opening, 1000000);
    EXPECT_EQ (statement.closing, 324550);
    EXPECT_TRUE (file.preview.rows[1][0].number);
    EXPECT_FALSE (file.preview.rows[0][0].number);
}

TEST (BankWorkbook, WhatIsNoWorkbookOrIsBrokenIsSaidSo)
{
    using gcse::test::make_zip;
    EXPECT_TRUE (found (read (make_zip ({{"word/document.xml", "<w/>"}})),
                        "bank.not-a-statement", Weight::STOPS));
    EXPECT_TRUE (found (read (workbook ("<row><c><v>1</v></c>")),
                        "bank.damaged", Weight::STOPS));
    EXPECT_TRUE (found (read (workbook ("<!DOCTYPE x><row/>")),
                        "bank.damaged", Weight::STOPS));
    auto whole {workbook ("<row r=\"1\"><c r=\"A1\"><v>1</v></c></row>")};
    EXPECT_TRUE (found (read (whole.substr (0, whole.size () - 30)),
                        "bank.damaged", Weight::STOPS));
    /* A sheet without anything on it. */
    EXPECT_TRUE (found (read (workbook ("")), "bank.not-a-statement",
                        Weight::STOPS));
    /* A sheet that unfolds to more than a statement can be. */
    std::string row {"<row>"};
    for (int i = 0; i < 100; ++i)
        row += "<c t=\"inlineStr\"><is><t>" + std::string (2000, 'x') +
            "</t></is></c>";
    row += "</row>";
    std::string sheet;
    for (int i = 0; i < 200; ++i)
        sheet += row;
    auto file {read (workbook (sheet))};
    EXPECT_TRUE (found (file, "bank.too-large", Weight::STOPS)) << codes (file);
}

/* --- ISO 20022 --------------------------------------------------------- */

static std::string
camt (const std::string& statements, const std::string& message = "BkToCstmrStmt",
      const std::string& version = "camt.053.001.02")
{
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<Document xmlns=\"urn:iso:std:iso:20022:tech:xsd:" + version + "\">"
        "<" + message + "><GrpHdr><MsgId>1</MsgId></GrpHdr>" + statements +
        "</" + message + "></Document>";
}

static std::string
balance (const char* code, const char* amount, const char* way = "CRDT")
{
    return "<Bal><Tp><CdOrPrtry><Cd>"s + code + "</Cd></CdOrPrtry></Tp>"
        "<Amt Ccy=\"SEK\">" + amount + "</Amt><CdtDbtInd>" + way +
        "</CdtDbtInd><Dt><Dt>2026-01-31</Dt></Dt></Bal>";
}

static const std::string three_entries {
    /* A payment in with a reference that follows a rule. */
    "<Ntry><NtryRef>1</NtryRef><Amt Ccy=\"SEK\">1250.00</Amt>"
    "<CdtDbtInd>CRDT</CdtDbtInd><Sts>BOOK</Sts>"
    "<BookgDt><Dt>2026-01-12</Dt></BookgDt><ValDt><Dt>2026-01-13</Dt></ValDt>"
    "<AcctSvcrRef>BANK-0001</AcctSvcrRef>"
    "<NtryDtls><TxDtls><Refs><EndToEndId>NOTPROVIDED</EndToEndId></Refs>"
    "<RltdPties><Dbtr><Nm>Kunden AB</Nm></Dbtr>"
    "<DbtrAcct><Id><IBAN>se35 5000 0000 0549 1000 0003</IBAN></Id></DbtrAcct>"
    "<Cdtr><Nm>Vi själva</Nm></Cdtr></RltdPties>"
    "<RmtInf><Strd><CdtrRefInf><Ref>10014</Ref></CdtrRefInf></Strd></RmtInf>"
    "</TxDtls></NtryDtls><AddtlNtryInf>Bankgiro inbetalning</AddtlNtryInf></Ntry>"
    /* A payment out, written freely. */
    "<Ntry><Amt Ccy=\"SEK\">400.50</Amt><CdtDbtInd>DBIT</CdtDbtInd>"
    "<Sts>BOOK</Sts><BookgDt><DtTm>2026-01-10T08:00:00+01:00</DtTm></BookgDt>"
    "<NtryDtls><TxDtls><Refs><AcctSvcrRef>TX-77</AcctSvcrRef>"
    "<EndToEndId>F-2231</EndToEndId></Refs>"
    "<RltdPties><Dbtr><Nm>Vi själva</Nm></Dbtr><Cdtr><Nm>Leverantören AB</Nm></Cdtr>"
    "<CdtrAcct><Id><Othr><Id>5123-4567</Id></Othr></Id></CdtrAcct></RltdPties>"
    "<RmtInf><Ustrd>Faktura 2231</Ustrd><Ustrd>tack</Ustrd></RmtInf>"
    "</TxDtls></NtryDtls></Ntry>"
    /* Two payments that the bank booked as one sum. */
    "<Ntry><NtryRef>5050-1055</NtryRef><Amt Ccy=\"SEK\">300.00</Amt>"
    "<CdtDbtInd>CRDT</CdtDbtInd><Sts>BOOK</Sts>"
    "<BookgDt><Dt>2026-01-20</Dt></BookgDt>"
    "<NtryDtls><Btch><NbOfTxs>2</NbOfTxs></Btch>"
    "<TxDtls><AmtDtls><TxAmt><Amt Ccy=\"SEK\">100.00</Amt></TxAmt></AmtDtls>"
    "<RltdPties><Dbtr><Pty><Nm>Ett AB</Nm></Pty></Dbtr></RltdPties>"
    "<RmtInf><Strd><RfrdDocInf><Nb>1002</Nb></RfrdDocInf>"
    "<AddtlRmtInf>avser januari</AddtlRmtInf></Strd></RmtInf></TxDtls>"
    "<TxDtls><Amt Ccy=\"SEK\">200.00</Amt>"
    "<RmtInf><Strd><CdtrRefInf><Ref>10030</Ref></CdtrRefInf></Strd>"
    "<Strd><CdtrRefInf><Ref>10048</Ref></CdtrRefInf></Strd></RmtInf></TxDtls>"
    "</NtryDtls><AddtlNtryInf>Insättning</AddtlNtryInf></Ntry>"
    /* Not booked yet: not on the account. */
    "<Ntry><Amt Ccy=\"SEK\">999.00</Amt><CdtDbtInd>DBIT</CdtDbtInd>"
    "<Sts>PDNG</Sts><BookgDt><Dt>2026-01-31</Dt></BookgDt></Ntry>"};

TEST (BankCamt, AStatementIsReadWithItsEntriesAndTheirParts)
{
    auto file {read (camt (
        "<Stmt><Id>2026-01</Id><FrToDt><FrDtTm>2026-01-01T00:00:00</FrDtTm>"
        "<ToDtTm>2026-01-31T23:59:59</ToDtTm></FrToDt>"
        "<Acct><Id><IBAN>SE45 5000 0000 0583 9825 7466</IBAN></Id><Ccy>SEK</Ccy></Acct>" +
        balance ("OPBD", "1000.00") + balance ("CLBD", "2149.50") +
        three_entries + "</Stmt>"))};
    EXPECT_EQ (file.kind, Kind::CAMT);
    EXPECT_EQ (file.format, "camt.053");
    EXPECT_EQ (file.rows, 4);
    EXPECT_EQ (file.skipped, 1);
    EXPECT_TRUE (found (file, "bank.entry-not-booked", Weight::REMARK, 4, "PDNG"));
    EXPECT_EQ (file.findings.size (), 1u) << codes (file);

    const auto& statement {only (file)};
    EXPECT_EQ (statement.id, "2026-01");
    EXPECT_EQ (statement.account, "SE4550000000058398257466");
    EXPECT_EQ (statement.currency, "SEK");
    EXPECT_EQ (statement.from, day (2026, 1, 1));
    EXPECT_EQ (statement.to, day (2026, 1, 31));
    EXPECT_EQ (statement.opening, 100000);
    EXPECT_EQ (statement.closing, 214950);
    ASSERT_EQ (statement.lines.size (), 3u);

    const auto& out {statement.lines[0]};
    EXPECT_EQ (out.date, day (2026, 1, 10));
    EXPECT_EQ (out.amount, -40050);
    EXPECT_EQ (out.text, "Faktura 2231 tack");
    EXPECT_EQ (out.reference, "F-2231");
    EXPECT_EQ (out.counterparty, "Leverantören AB");
    EXPECT_EQ (out.counterparty_account, "51234567");
    EXPECT_EQ (out.bank_id, "TX-77");
    EXPECT_EQ (out.row, 2);
    EXPECT_FALSE (out.value_date.has_value ());

    const auto& in {statement.lines[1]};
    EXPECT_EQ (in.date, day (2026, 1, 12));
    EXPECT_EQ (in.value_date, day (2026, 1, 13));
    EXPECT_EQ (in.amount, 125000);
    EXPECT_EQ (in.text, "Bankgiro inbetalning");
    EXPECT_EQ (in.reference, "10014");
    EXPECT_EQ (in.counterparty, "Kunden AB");
    EXPECT_EQ (in.counterparty_account, "SE3550000000054910000003");
    EXPECT_EQ (in.bank_id, "BANK-0001");
    EXPECT_TRUE (in.parts.empty ());

    const auto& sum {statement.lines[2]};
    EXPECT_EQ (sum.amount, 30000);
    EXPECT_EQ (sum.text, "Insättning");
    EXPECT_EQ (sum.bank_id, "5050-1055");
    EXPECT_EQ (sum.reference, "");
    ASSERT_EQ (sum.parts.size (), 2u);
    EXPECT_EQ (sum.parts[0].amount, 10000);
    EXPECT_EQ (sum.parts[0].reference, "1002");
    EXPECT_EQ (sum.parts[0].text, "avser januari");
    EXPECT_EQ (sum.parts[0].counterparty, "Ett AB");
    EXPECT_EQ (sum.parts[1].amount, 20000);
    EXPECT_EQ (sum.parts[1].reference, "10030 10048");
}

TEST (BankCamt, NewerVersionsAndPrefixesAreReadTheSame)
{
    auto file {read (
        "<?xml version=\"1.0\"?><ns2:Document xmlns:ns2=\"urn:iso:std:iso:"
        "20022:tech:xsd:camt.053.001.08\"><ns2:BkToCstmrStmt><ns2:Stmt>"
        "<ns2:Acct><ns2:Id><ns2:Othr><ns2:Id>5491-0000003</ns2:Id></ns2:Othr>"
        "</ns2:Id></ns2:Acct>"
        "<ns2:Bal><ns2:Tp><ns2:CdOrPrtry><ns2:Cd>PRCD</ns2:Cd></ns2:CdOrPrtry>"
        "</ns2:Tp><ns2:Amt Ccy=\"SEK\">50.00</ns2:Amt>"
        "<ns2:CdtDbtInd>DBIT</ns2:CdtDbtInd></ns2:Bal>"
        "<ns2:Bal><ns2:Tp><ns2:CdOrPrtry><ns2:Cd>CLBD</ns2:Cd></ns2:CdOrPrtry>"
        "</ns2:Tp><ns2:Amt Ccy=\"SEK\">25.00</ns2:Amt>"
        "<ns2:CdtDbtInd>CRDT</ns2:CdtDbtInd></ns2:Bal>"
        "<ns2:Ntry><ns2:Amt Ccy=\"SEK\">75</ns2:Amt>"
        "<ns2:CdtDbtInd>CRDT</ns2:CdtDbtInd><ns2:RvslInd>true</ns2:RvslInd>"
        "<ns2:Sts><ns2:Cd>BOOK</ns2:Cd></ns2:Sts>"
        "<ns2:ValDt><ns2:Dt>2026-02-02</ns2:Dt></ns2:ValDt></ns2:Ntry>"
        "<ns2:Ntry><ns2:Amt Ccy=\"SEK\">1</ns2:Amt>"
        "<ns2:CdtDbtInd>CRDT</ns2:CdtDbtInd>"
        "<ns2:Sts><ns2:Cd>INFO</ns2:Cd></ns2:Sts></ns2:Ntry>"
        "</ns2:Stmt></ns2:BkToCstmrStmt></ns2:Document>")};
    EXPECT_FALSE (file.stopped ()) << codes (file);
    const auto& statement {only (file)};
    EXPECT_EQ (statement.account, "54910000003");
    EXPECT_EQ (statement.currency, "SEK");
    EXPECT_EQ (statement.opening, -5000);
    ASSERT_EQ (statement.lines.size (), 1u);
    /* What takes an earlier entry back came in, as its indicator says; the
     * day of value is the day when there is no other. */
    EXPECT_EQ (statement.lines[0].amount, 7500);
    EXPECT_EQ (statement.lines[0].date, day (2026, 2, 2));
    EXPECT_FALSE (found (file, "bank.balance-broken", Weight::CONFIRM));
    EXPECT_TRUE (found (file, "bank.entry-not-booked", Weight::REMARK, 2, "INFO"));
}

TEST (BankCamt, ReportsAndNotificationsAreReadToo)
{
    auto entry {"<Ntry><Amt Ccy=\"EUR\">10.00</Amt><CdtDbtInd>DBIT</CdtDbtInd>"
                "<BookgDt><Dt>2026-03-03</Dt></BookgDt></Ntry>"s};
    auto file {read (camt ("<Ntfctn><Id>n1</Id>" + entry + "</Ntfctn>"
                           "<Ntfctn><Id>n2</Id><Acct><Id><IBAN>FI2112345600000785"
                           "</IBAN></Id></Acct>" + entry + entry + "</Ntfctn>",
                           "BkToCstmrDbtCdtNtfctn", "camt.054.001.02"))};
    EXPECT_EQ (file.format, "camt.054");
    EXPECT_TRUE (file.findings.empty ()) << codes (file);
    ASSERT_EQ (file.statements.size (), 2u);
    EXPECT_EQ (file.statements[0].currency, "EUR");
    EXPECT_EQ (file.statements[0].lines[0].amount, -1000);
    EXPECT_EQ (file.statements[1].account, "FI2112345600000785");
    EXPECT_EQ (file.statements[1].lines[1].row, 3);

    file = read (camt ("<Rpt><Id>r</Id>" + entry + "</Rpt>", "BkToCstmrAcctRpt",
                       "camt.052.001.06"));
    EXPECT_EQ (file.format, "camt.052");
    EXPECT_EQ (file.lines (), 1);
}

TEST (BankCamt, WhatDoesNotAddUpOrCannotBeReadHasToBeConfirmed)
{
    auto file {read (camt ("<Stmt><Id>1</Id>" + balance ("OPBD", "1000.00") +
                           balance ("CLBD", "2000.00") + three_entries +
                           "</Stmt>"))};
    EXPECT_TRUE (found (file, "bank.balance-broken", Weight::CONFIRM, 0,
                        "-149.50")) << codes (file);

    file = read (camt (
        "<Stmt><Id>1</Id><Acct><Id><IBAN>SE4550000000058398257466</IBAN></Id>"
        "<Ccy>SEK</Ccy></Acct>" + balance ("OPBD", "0.00") +
        balance ("CLBD", "5.00") +
        "<Ntry><Amt Ccy=\"SEK\">fem</Amt><CdtDbtInd>CRDT</CdtDbtInd>"
        "<BookgDt><Dt>2026-01-02</Dt></BookgDt></Ntry>"
        "<Ntry><Amt Ccy=\"SEK\">5.00</Amt><CdtDbtInd>CRDT</CdtDbtInd></Ntry>"
        "<Ntry><Amt Ccy=\"EUR\">5.00</Amt><CdtDbtInd>CRDT</CdtDbtInd>"
        "<BookgDt><Dt>2026-01-02</Dt></BookgDt></Ntry>"
        "<Ntry><Amt Ccy=\"SEK\">5.001</Amt><CdtDbtInd>CRDT</CdtDbtInd>"
        "<BookgDt><Dt>2026-01-02</Dt></BookgDt>"
        "<NtryDtls><TxDtls><Amt Ccy=\"SEK\">2.00</Amt></TxDtls>"
        "<TxDtls><Amt Ccy=\"EUR\">3.00</Amt></TxDtls></NtryDtls></Ntry>"
        "</Stmt>"));
    EXPECT_FALSE (file.stopped ());
    EXPECT_TRUE (found (file, "bank.row-unreadable", Weight::CONFIRM, 1, "fem"));
    EXPECT_TRUE (found (file, "bank.row-unreadable", Weight::CONFIRM, 2));
    EXPECT_TRUE (found (file, "bank.amount-in-other-currency", Weight::CONFIRM,
                        3, "EUR"));
    EXPECT_TRUE (found (file, "bank.amount-rounded", Weight::CONFIRM, 4));
    EXPECT_TRUE (found (file, "bank.parts-differ", Weight::REMARK, 4, "-3.00"));
    /* The balances are not held against lines that are not all there. */
    EXPECT_FALSE (found (file, "bank.balance-broken", Weight::CONFIRM));
    EXPECT_EQ (file.findings.size (), 5u) << codes (file);
    ASSERT_EQ (file.lines (), 1);
    EXPECT_EQ (only (file).lines[0].parts.size (), 2u);
    EXPECT_EQ (only (file).lines[0].parts[1].amount, 0);
}

TEST (BankCamt, OtherXmlIsNoStatement)
{
    EXPECT_TRUE (found (read ("<?xml version=\"1.0\"?><Document><CstmrCdtTrfInitn/>"
                              "</Document>"),
                        "bank.not-a-statement", Weight::STOPS));
    EXPECT_TRUE (found (read ("<html><body>Kontoutdrag</body></html>"),
                        "bank.not-a-statement", Weight::STOPS));
    EXPECT_TRUE (found (read ("<Document><BkToCstmrStmt><Stmt>"),
                        "bank.damaged", Weight::STOPS));
    /* Nothing is fetched and nothing unfolded. */
    auto file {read ("<?xml version=\"1.0\"?><!DOCTYPE Document [<!ENTITY a "
                     "SYSTEM \"file:///etc/passwd\">]><Document><BkToCstmrStmt>"
                     "<Stmt><Id>&a;</Id></Stmt></BkToCstmrStmt></Document>")};
    EXPECT_TRUE (found (file, "bank.unsupported", Weight::STOPS));
    EXPECT_TRUE (file.statements.empty ());
    /* A statement without entries has no lines. */
    EXPECT_TRUE (found (read (camt ("<Stmt><Id>1</Id>" +
                                    balance ("OPBD", "1.00") + "</Stmt>")),
                        "bank.no-lines", Weight::STOPS));
}

/* --- Formats ----------------------------------------------------------- */

TEST (BankFormats, AHeadingIsComparedWithoutWhatDoesNotMatter)
{
    EXPECT_EQ (heading_key ("  Bokfört   SALDO: "), "bokfört saldo");
    EXPECT_EQ (heading_key ("\"ÅÄÖ Éü\""), "åäö éü");
    EXPECT_EQ (heading_key ("Belopp\xc2\xa0(SEK)"), "belopp (sek)");
    EXPECT_EQ (heading_key (""), "");
}

TEST (BankFormats, ADataFileThatIsWrongSaysWhy)
{
    auto error {[] (const char* text) {
        auto formats {formats_from_json (text)};
        return formats ? "" : formats.error ();
    }};
    EXPECT_NE (error ("{"), "");
    EXPECT_NE (error ("[]"), "");
    EXPECT_NE (error (R"({"format": 2, "formats": []})"), "");
    EXPECT_NE (error (R"({"format": 1})"), "");
    EXPECT_NE (error (R"({"format": 1, "formats": [{}]})"), "");
    EXPECT_NE (error (R"({"format": 1, "formats": [{"id": "x"}]})"), "");
    EXPECT_NE (error (R"({"format": 1, "formats": [{"id": "x", "headers": ["a"],
                          "columns": {"day": "a"}}]})").find ("day"),
               std::string::npos);
    EXPECT_NE (error (R"({"format": 1, "formats": [{"id": "x", "headers": ["a"],
                          "columns": {"date": 7}}]})"), "");
    EXPECT_NE (error (R"({"format": 1, "formats": [{"id": "x", "headers": ["a"],
                          "columns": {"date": "a"}, "verified": "yes"}]})"), "");
    EXPECT_EQ (error (R"({"format": 1, "formats": []})"), "");
    EXPECT_EQ (known ().size (), 2u);
    EXPECT_EQ (known ()[1].columns.back ().second,
               (std::vector<std::string> {"vad", "vem"}));
}

TEST (BankFormats, TheFormatsOfTheDataFileCanBeUsed)
{
    std::ifstream stream {GCSE_DATA_SOURCE_DIR "/bank/formats.json"};
    ASSERT_TRUE (stream.good ());
    std::stringstream content;
    content << stream.rdbuf ();
    auto formats {formats_from_json (content.str ())};
    ASSERT_TRUE (formats.has_value ()) << formats.error ();
    ASSERT_GE (formats->size (), 5u);
    std::set<std::string> ids;
    for (const auto& format : *formats)
    {
        EXPECT_TRUE (ids.insert (format.id).second) << format.id;
        EXPECT_FALSE (format.bank.empty ()) << format.id;
        /* A table with just the headings that the format asks for, and one
         * line under them, is read with it. */
        std::string head, row;
        for (const auto& heading : format.headers)
        {
            head += heading + ";";
            row += "2026-01-02;";
        }
        auto file {read (head + "\n" + row + "\n", {.formats = &*formats})};
        EXPECT_EQ (file.format, format.id) << codes (file);
        EXPECT_TRUE (file.layout.usable ()) << format.id;
        EXPECT_EQ (found (file, "bank.format-untried", Weight::REMARK),
                   !format.verified) << format.id;
    }
}

/* --- Files that are not as they should be ------------------------------ */

/* Whatever is in a file, the reader gives an answer, and what it gives is
 * within its limits. ASAN and UBSAN look at the rest. */
static void
holds (const File& file)
{
    EXPECT_LE (file.findings.size (), 2000u);
    for (const auto& statement : file.statements)
        for (const auto& line : statement.lines)
        {
            EXPECT_TRUE (line.date.ok ());
            EXPECT_LE (line.text.size (), 500u);
            EXPECT_LE (line.reference.size (), 200u);
            EXPECT_LE (std::abs (line.amount), 99'999'999'999'999);
        }
    if (file.stopped ())
        return;
    EXPECT_GT (file.lines (), 0);
}

TEST (BankDamage, FilesThatWereChangedAtRandomAreAnswered)
{
    std::mt19937 random {20261226};
    auto sheet {
        "<row r=\"1\"><c r=\"A1\" t=\"inlineStr\"><is><t>Datum</t></is></c>"
        "<c r=\"B1\" t=\"inlineStr\"><is><t>Belopp</t></is></c></row>"
        "<row r=\"2\"><c r=\"A2\"><v>46024</v></c><c r=\"B2\"><v>12.5</v></c></row>"s};
    const std::string originals[] {
        "Bokföringsdag;Belopp;Namn;Rubrik;Saldo;Valuta\n"
        "2026-01-15;-1 250,00;Hyresvärden AB;\"Hyra; januari\";8 715,50;SEK\n"
        "2026-01-02;10 000,00;Kunden AB;Faktura 1001;9 965,50;SEK\n",
        "Swish X;2019-07-14;2019-07-15;-28,00;24 207,40\n"
        "Lön;2019-07-11;2019-07-11;24 000,00;24 235,40\n",
        camt ("<Stmt><Id>1</Id>" + balance ("OPBD", "1000.00") + three_entries +
              "</Stmt>"),
        workbook (sheet),
    };
    for (const auto& original : originals)
    {
        holds (read (original));
        for (int round = 0; round < 400; ++round)
        {
            auto bytes {original};
            auto changes {1 + random () % 4};
            for (unsigned i = 0; i < changes && !bytes.empty (); ++i)
            {
                auto at {random () % bytes.size ()};
                switch (random () % 4)
                {
                case 0:
                    bytes[at] = static_cast<char> (random ());
                    break;
                case 1:
                    bytes.erase (at, 1 + random () % 8);
                    break;
                case 2:
                    bytes.insert (at, bytes.substr (random () % bytes.size (),
                                                    random () % 16));
                    break;
                default:
                    bytes.resize (at);
                }
            }
            holds (read (bytes));
        }
    }
}
