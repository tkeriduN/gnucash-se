// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/* The reader of SIE files, which needs neither engine nor company. The files
 * are written here: the SIE group's own examples have no terms that let them
 * be passed on. Design: docs/design/14-sie-import.md. */

#include <sie.hpp>

#include <gtest/gtest.h>

#include <random>
#include <string>
#include <string_view>

using namespace gcse::sie;
using namespace std::string_literals;

static const std::string head {
    "#FLAGGA 0\r\n#PROGRAM \"Testprogrammet\" 1.0\r\n#FORMAT PC8\r\n"
    "#GEN 20260401 anna\r\n#SIETYP 4\r\n"};

/* One line of a file after the head, in codepage 437 unless told otherwise. */
static File
read_after (const std::string& rest, std::optional<Encoding> encoding = {})
{
    return read (head + rest, encoding);
}

static bool
found (const File& file, const std::string& code, Weight weight,
       const std::string& detail = {})
{
    for (const auto& finding : file.findings)
        if (finding.code == code && finding.weight == weight &&
            (detail.empty () || finding.detail == detail))
            return true;
    return false;
}

/* A small file of type 4 with one of everything that is used, in UTF-8. */
static const std::string whole {
    "#FLAGGA 0\n#PROGRAM \"Testprogrammet\" 1.0\n#FORMAT PC8\n"
    "#GEN 20260401 anna\n#SIETYP 4\n#FNAMN \"Åkes Bygg AB\"\n"
    "#ORGNR 556000-0001\n#RAR 0 20260101 20261231\n#RAR -1 20250101 20251231\n"
    "#KPTYP BAS2026\n#VALUTA SEK\n"
    "#KONTO 1930 \"Företagskonto\"\n#KTYP 1930 T\n#SRU 1930 7281\n"
    "#KONTO 3001 Försäljning\n#KTYP 3001 I\n#SRU 3001 7410\n#SRU 3001 7510\n"
    "#DIM 1 Resultatenhet\n#UNDERDIM 21 Underprojekt 6\n"
    "#OBJEKT 1 100 \"Norra kontoret\"\n"
    "#IB 0 1930 100.50\n#UB 0 1930 1100.50\n#RES 0 3001 -1000\n"
    "#PSALDO 0 202601 3001 {} -1000.00\n#PSALDO 0 202601 3001 {1 100} -400\n"
    "#VER A 1 20260115 \"Försäljning januari\" 20260116 anna\n{\n"
    "#TRANS 1930 {} 1000.00\n"
    "#TRANS 3001 {1 100 6 \"P 1\"} -1000.00 20260114 \"Rad två\" 2 bo\n}\n"};

TEST (SieTest, a_whole_file)
{
    auto file {read (whole)};
    EXPECT_FALSE (file.stopped ());
    EXPECT_TRUE (file.findings.empty ());
    EXPECT_EQ (file.encoding, Encoding::UTF_8);
    EXPECT_EQ (file.program, "Testprogrammet");
    EXPECT_EQ (file.program_version, "1.0");
    EXPECT_EQ (format_date (file.written.value ()), "2026-04-01");
    EXPECT_EQ (file.written_by, "anna");
    EXPECT_EQ (file.type, 4);
    EXPECT_EQ (file.company, "Åkes Bygg AB");
    EXPECT_EQ (file.organisation_number, "556000-0001");
    EXPECT_EQ (file.chart_type, "BAS2026");
    EXPECT_EQ (file.currency, "SEK");
    ASSERT_EQ (file.years.size (), 2u);
    EXPECT_EQ (format_date (file.years[0].start), "2026-01-01");
    EXPECT_EQ (format_date (file.years[-1].end), "2025-12-31");

    ASSERT_EQ (file.accounts.size (), 2u);
    EXPECT_EQ (file.accounts[0].name, "Företagskonto");
    EXPECT_EQ (file.accounts[0].type, 'T');
    EXPECT_EQ (file.accounts[1].type, 'I');
    EXPECT_EQ (file.accounts[1].sru,
               (std::vector<std::string> {"7410", "7510"}));
    ASSERT_EQ (file.dimensions.size (), 2u);
    EXPECT_EQ (file.dimensions[0].parent, "");
    EXPECT_EQ (file.dimensions[1].parent, "6");
    ASSERT_EQ (file.objects.size (), 1u);
    EXPECT_EQ (file.objects[0].name, "Norra kontoret");

    EXPECT_TRUE (file.has_balances ());
    ASSERT_EQ (file.opening.size (), 1u);
    EXPECT_EQ (file.opening[0].amount, 10050);
    EXPECT_EQ (file.closing.at (0).amount, 110050);
    EXPECT_EQ (file.results.at (0).amount, -100000);
    /* What is per object is a part of what is for the account. */
    ASSERT_EQ (file.periods.size (), 1u);
    EXPECT_EQ (file.periods[0].amount, -100000);
    EXPECT_EQ (file.periods[0].period,
               std::chrono::year {2026} / std::chrono::January);

    ASSERT_EQ (file.vouchers.size (), 1u);
    const auto& voucher {file.vouchers[0]};
    EXPECT_EQ (voucher.series, "A");
    EXPECT_EQ (voucher.number, "1");
    EXPECT_EQ (format_date (voucher.date), "2026-01-15");
    EXPECT_EQ (voucher.text, "Försäljning januari");
    EXPECT_EQ (format_date (voucher.entered.value ()), "2026-01-16");
    EXPECT_EQ (voucher.signature, "anna");
    EXPECT_EQ (voucher.sum (), 0);
    ASSERT_EQ (voucher.rows.size (), 2u);
    EXPECT_TRUE (voucher.rows[0].objects.empty ());
    EXPECT_FALSE (voucher.rows[0].date.has_value ());
    EXPECT_EQ (voucher.rows[1].objects,
               (std::vector<ObjectRef> {{"1", "100"}, {"6", "P 1"}}));
    EXPECT_EQ (format_date (voucher.rows[1].date.value ()), "2026-01-14");
    EXPECT_EQ (voucher.rows[1].text, "Rad två");
}

TEST (SieTest, character_sets)
{
    /* "Åäö" in each of them. */
    auto cp437 {read_after ("#FNAMN \"\x8f\x84\x94\"\r\n")};
    EXPECT_EQ (cp437.encoding, Encoding::CP437);
    EXPECT_EQ (cp437.company, "Åäö");
    auto windows {read_after ("#FNAMN \"\xc5\xe4\xf6\"\r\n")};
    EXPECT_EQ (windows.encoding, Encoding::WINDOWS_1252);
    EXPECT_EQ (windows.company, "Åäö");
    auto utf8 {read_after ("#FNAMN \"Åäö\"\r\n")};
    EXPECT_EQ (utf8.encoding, Encoding::UTF_8);
    EXPECT_EQ (utf8.company, "Åäö");
    auto marked {read ("\xef\xbb\xbf" + head + "#FNAMN Bolaget\n")};
    EXPECT_EQ (marked.encoding, Encoding::UTF_8);
    EXPECT_EQ (marked.company, "Bolaget");
    EXPECT_EQ (read_after ("#FNAMN Bolaget\n").encoding, Encoding::CP437);

    /* One letter of the other kind does not decide (the SIE group's own
     * example has one), and whoever looks at it may. */
    auto mixed {"#FNAMN \"\x8f\x84\x94\"\n#PROSA \"\xf6\"\n"s};
    EXPECT_EQ (read_after (mixed).encoding, Encoding::CP437);
    auto chosen {read_after (mixed, Encoding::WINDOWS_1252)};
    EXPECT_EQ (chosen.encoding, Encoding::WINDOWS_1252);
    EXPECT_NE (chosen.company, "Åäö");
    EXPECT_EQ (cp437.samples, (std::vector<std::string> {"Åäö"}));
    /* What is not UTF-8 does not become something that is not either. */
    EXPECT_EQ (read_after ("#FNAMN a\x84" "b\n", Encoding::UTF_8).company,
               "a\xef\xbf\xbd" "b");
    EXPECT_EQ (read_after ("#FNAMN \xed\xa0\x80\n", Encoding::UTF_8).company,
               "\xef\xbf\xbd\xef\xbf\xbd\xef\xbf\xbd");

    for (auto encoding : {Encoding::CP437, Encoding::UTF_8,
                          Encoding::WINDOWS_1252})
        EXPECT_EQ (parse_encoding (encoding_name (encoding)), encoding);
    EXPECT_FALSE (parse_encoding ("latin1").has_value ());
}

TEST (SieTest, fields)
{
    auto company {[] (const std::string& field)
                  { return read_after ("#FNAMN " + field + "\r\n").company; }};
    EXPECT_EQ (company ("Bolaget"), "Bolaget");
    EXPECT_EQ (company ("\"Bolaget AB\""), "Bolaget AB");
    EXPECT_EQ (company ("\t \"Bolaget AB\" mer"), "Bolaget AB");
    EXPECT_EQ (company ("\"Bolaget \\\"Nord\\\" AB\""), "Bolaget \"Nord\" AB");
    EXPECT_EQ (company ("\"\""), "");
    EXPECT_EQ (company ("\"  Bolaget  \""), "Bolaget");
    EXPECT_EQ (company ("\"A{B}\""), "A{B}");
    /* Marks that were left as they are, and a backslash before the last. */
    EXPECT_EQ (company ("\"Bolaget \"Nord\"-delen\""), "Bolaget \"Nord\"-delen");
    EXPECT_EQ (company ("\"C:\\Bolag\\\""), "C:\\Bolag\\");
    auto open {read_after ("#FNAMN \"Bolaget AB\r\n")};
    EXPECT_EQ (open.company, "Bolaget AB");
    EXPECT_TRUE (found (open, "sie.quote-unclosed", Weight::REMARK));
    auto control {read_after ("#FNAMN \"Bolaget\x01" "AB\"\n")};
    EXPECT_EQ (control.company, "Bolaget AB");
    EXPECT_TRUE (found (control, "sie.control-characters", Weight::REMARK));
    /* Empty lines, indented ones and labels in small letters. */
    EXPECT_EQ (read_after ("\n\r\n   #fnamn Bolaget\n\x1a").company, "Bolaget");

    auto long_text {read_after ("#FNAMN " + std::string (5000, 'x') + "\n")};
    EXPECT_TRUE (found (long_text, "sie.text-too-long", Weight::STOPS));
    EXPECT_FALSE (read_after ("#FNAMN " + std::string (2000, 'x') + "\n").stopped ());
    EXPECT_TRUE (read_after ("#FNAMN " + std::string (2001, 'x') + "\n").stopped ());
    /* Control characters beyond ASCII, and what is no character. */
    EXPECT_EQ (read_after ("#FNAMN \"A\xc2\x9b" "B\xef\xbf\xbe" "C\"\n",
                           Encoding::UTF_8).company, "A B\xef\xbf\xbd" "C");
    auto long_line {read_after ("#FNAMN " + std::string (70000, 'x') + "\n")};
    EXPECT_TRUE (found (long_line, "sie.line-too-long", Weight::STOPS));
}

static std::string
one_row (const std::string& row)
{
    return "#VER A 1 20260115\n{\n" + row + "\n}\n";
}

TEST (SieTest, amounts)
{
    auto amount {[] (const std::string& text) -> std::optional<int64_t>
                 {
                     auto file {read_after (one_row ("#TRANS 1930 {} " + text))};
                     if (file.stopped ())
                         return std::nullopt;
                     return file.vouchers.at (0).rows.at (0).amount;
                 }};
    EXPECT_EQ (amount ("1234.50"), 123450);
    EXPECT_EQ (amount ("-1234.5"), -123450);
    EXPECT_EQ (amount ("1234"), 123400);
    EXPECT_EQ (amount ("0.01"), 1);
    EXPECT_EQ (amount ("\"-0.01\""), -1);
    EXPECT_EQ (amount ("999999999999999.99"), 99999999999999999);
    /* Not according to 5.9, and clear enough. */
    EXPECT_EQ (amount ("+12,50"), 1250);
    EXPECT_EQ (amount ("12.5000"), 1250);
    EXPECT_EQ (amount (".5"), 50);
    for (auto wrong : {"", "\"\"", "-", ".", "12.345", "1 000", "1.2.3", "1e5",
                       "12-", "1000000000000000", "0x10"})
    {
        if (std::string {wrong} == "1 000")
            continue; /* Two fields: 1, and a date that is none. */
        EXPECT_FALSE (amount (wrong).has_value ()) << wrong;
    }
    EXPECT_EQ (format_amount (-123450), "-1234.50");
    EXPECT_EQ (format_amount (-5), "-0.05");
    EXPECT_EQ (format_amount (0), "0.00");
    EXPECT_EQ (format_amount (INT64_MIN), "-92233720368547758.08");
}

TEST (SieTest, dates)
{
    auto date {[] (const std::string& text) -> std::string
               {
                   auto file {read_after ("#VER A 1 " + text + "\n{\n}\n")};
                   if (found (file, "sie.date-invalid", Weight::STOPS))
                       return "";
                   return format_date (file.vouchers.at (0).date);
               }};
    EXPECT_EQ (date ("20240229"), "2024-02-29");
    EXPECT_EQ (date ("2026-03-31"), "2026-03-31");
    for (auto wrong : {"", "\"\"", "20260229", "20261301", "20260100", "260331",
                       "2026/03/31", "2026-3-31", "19691231", "00000000"})
        EXPECT_EQ (date (wrong), "") << wrong;
}

TEST (SieTest, objects)
{
    auto objects {[] (const std::string& list)
                  {
                      auto file {read_after (
                          one_row ("#TRANS 1930 " + list + " 5"))};
                      EXPECT_FALSE (file.stopped ()) << list;
                      EXPECT_EQ (file.vouchers.at (0).rows.at (0).amount, 500);
                      return file.vouchers.at (0).rows.at (0).objects;
                  }};
    using Refs = std::vector<ObjectRef>;
    EXPECT_EQ (objects ("{}"), Refs {});
    EXPECT_EQ (objects ("{ }"), Refs {});
    EXPECT_EQ (objects (""), Refs {}); /* Left out, though it may not be. */
    EXPECT_EQ (objects ("{1 100}"), (Refs {{"1", "100"}}));
    EXPECT_EQ (objects ("{\"1\" \"456\" \"7\" \"47\"}"),
               (Refs {{"1", "456"}, {"7", "47"}}));
    EXPECT_EQ (objects ("{ 2 \"9}5\" }"), (Refs {{"2", "9}5"}}));
    EXPECT_EQ (objects ("{1 \"\"}"), Refs {});
    auto odd {read_after (one_row ("#TRANS 1930 {1 100 6} 5"))};
    EXPECT_TRUE (found (odd, "sie.object-list-odd", Weight::REMARK));
    EXPECT_EQ (odd.vouchers.at (0).rows.at (0).objects, (Refs {{"1", "100"}}));
}

TEST (SieTest, vouchers)
{
    /* Without series and number, as in a file of vouchers alone. */
    auto bare {read_after ("#VER \"\" \"\" 20260115\n{\n#TRANS 1930 {} 5\n"
                           "#TRANS 3001 {} -5\n}\n")};
    EXPECT_FALSE (bare.stopped ());
    EXPECT_FALSE (bare.has_balances ());
    EXPECT_EQ (bare.vouchers.at (0).series, "");
    EXPECT_EQ (bare.vouchers.at (0).number, "");
    EXPECT_FALSE (bare.vouchers.at (0).entered.has_value ());

    /* Rows that were added and removed are counted; the added ones are there
     * as #TRANS too. */
    auto changed {read_after (one_row (
        "#RTRANS 1930 {} 5 20260116 \"\" \"\" anna\n#TRANS 1930 {} 5\n"
        "#TRANS 3001 {} -5\n#BTRANS 1910 {} 5"))};
    EXPECT_FALSE (changed.stopped ());
    EXPECT_EQ (changed.vouchers.at (0).rows.size (), 2u);
    EXPECT_EQ (changed.rows_added, 1);
    EXPECT_EQ (changed.rows_removed, 1);
    EXPECT_TRUE (found (changed, "sie.changed-rows", Weight::REMARK, "1 / 1"));

    auto uneven {read_after (one_row ("#TRANS 1930 {} 5.01\n#TRANS 3001 {} -5"))};
    EXPECT_FALSE (uneven.stopped ()); /* For whoever uses it to judge. */
    EXPECT_EQ (uneven.vouchers.at (0).sum (), 1);
    Voucher large {};
    for (int i = 0; i < 200; ++i)
        large.rows.push_back ({"1", {}, 99999999999999999, {}, "", 0});
    EXPECT_EQ (large.sum (), INT64_MAX);

    /* The brace on the same line as #VER. */
    auto same {read_after ("#VER A 1 20260115 Text {\n#TRANS 1930 {} 0\n}\n")};
    EXPECT_FALSE (same.stopped ());
    EXPECT_EQ (same.vouchers.at (0).text, "Text");
    EXPECT_EQ (same.vouchers.at (0).rows.size (), 1u);

    for (const auto& wrong :
         {"#TRANS 1930 {} 5\n"s, "{\n}\n"s, "}\n"s,
          "#VER A 1 20260115\n#TRANS 1930 {} 5\n"s})
        EXPECT_TRUE (found (read_after (wrong), "sie.row-outside-voucher",
                            Weight::STOPS)) << wrong;
    EXPECT_TRUE (found (read_after ("#VER A 1 20260115\n{\n#TRANS 1930 {} 5\n"),
                        "sie.cut-short", Weight::STOPS));
    EXPECT_TRUE (found (read_after (one_row ("#TRANS \"\" {} 5")),
                        "sie.record-malformed", Weight::STOPS, "#TRANS"));
    /* The "}" of the first one is missing: they are not made into one. */
    auto merged {read_after ("#VER A 1 20260115\n{\n#TRANS 1930 {} 0\n"
                             "#VER A 2 20260115 {\n#TRANS 1930 {} 0\n}\n")};
    EXPECT_TRUE (found (merged, "sie.voucher-not-ended", Weight::STOPS, "A 2"));
    ASSERT_EQ (merged.vouchers.size (), 2u);
    EXPECT_EQ (merged.vouchers[0].rows.size (), 1u);
}

TEST (SieTest, what_is_not_known_is_let_be)
{
    /* 7.1 and 7.3. */
    auto file {read_after ("#MOMSKOD 3001 10\n#MOMSKOD 3002 10\n"
                           "#KONTO 1930 Bank 1 2 3\n#PBUDGET 0 202601 3001 {} 5\n"
                           "#VER A 1 20260115\n{\n#NOT x\n#TRANS 1930 {} 0\n}\n")};
    EXPECT_FALSE (file.stopped ());
    EXPECT_EQ (file.accounts.at (0).name, "Bank");
    EXPECT_TRUE (found (file, "sie.unknown-record", Weight::REMARK, "#MOMSKOD"));
    EXPECT_TRUE (found (file, "sie.unknown-record", Weight::REMARK, "#NOT"));
    EXPECT_TRUE (found (file, "sie.budget-not-read", Weight::REMARK));
    EXPECT_EQ (file.findings.size (), 3u); /* Each once. */
    /* A label may be anything, and is shown to people. */
    EXPECT_TRUE (found (read_after ("#\x94\x1b[2J" + std::string (500, 'X') + "\n",
                                    Encoding::CP437),
                        "sie.unknown-record", Weight::REMARK,
                        "#ö [2J" + std::string (34, 'X')));
    EXPECT_TRUE (found (read ("#FLAGGA 1\n"), "sie.read-before", Weight::REMARK));
    EXPECT_EQ (read ("#FLAGGA 0\n").type, 1);
    EXPECT_TRUE (found (read ("#FLAGGA 0\n#SIETYP 5\n"), "sie.type-unknown",
                        Weight::STOPS, "5"));
    EXPECT_TRUE (found (read_after ("#RAR 0 \"\" \"\"\n"), "sie.year-unreadable",
                        Weight::REMARK, "0"));
    EXPECT_TRUE (found (read_after ("#RAR 0 20261231 20260101\n"),
                        "sie.year-unreadable", Weight::REMARK));
    auto twice {read_after ("#KONTO 1930 Bank\n#KONTO 1930 Kassa\n"
                            "#KTYP 1930 X\n")};
    EXPECT_EQ (twice.accounts.size (), 1u);
    EXPECT_EQ (twice.accounts[0].name, "Bank");
    EXPECT_TRUE (found (twice, "sie.account-twice", Weight::REMARK, "1930"));
    EXPECT_TRUE (found (twice, "sie.account-type-unknown", Weight::REMARK));
}

TEST (SieTest, what_is_no_sie_file)
{
    for (const auto& wrong :
         {""s, "\n\n"s, "<!DOCTYPE html>"s, "%PDF-1.7"s, "#FLAGGAN 0\n"s,
          "#FLAGGA"s, "<?xml version=\"1.0\"?><Sie/>"s,
          head + "#FNAMN \0\n"s})
    {
        auto file {read (wrong)};
        EXPECT_TRUE (file.stopped ());
        ASSERT_EQ (file.findings.size (), 1u);
        EXPECT_EQ (file.findings[0].code, "sie.not-a-sie-file");
        EXPECT_EQ (file.counts.size (), 1u);
    }
    EXPECT_TRUE (is_sie (" \r\n#FLAGGA 0"));
}

TEST (SieTest, the_checksum)
{
    /* The sum was worked out apart from the program (chapter 10). */
    const auto body {"#PROGRAM Testprogrammet 1.0\r\n#FORMAT PC8\r\n"
                     "#GEN 20260401\r\n#SIETYP 4\r\n"
                     "#FNAMN \"\x8fkes \\\"Bygg\\\" AB\"\r\n"
                     "#KONTO\t1930  \"F\x94retagskonto\"\r\n"s};
    const auto start {"#FLAGGA 0\r\n#KSUMMA\r\n"s};
    auto right {read (start + body + "#KSUMMA 1526091700\r\n")};
    EXPECT_EQ (right.checksum, Checksum::RIGHT);
    EXPECT_FALSE (right.stopped ());
    auto wrong {read (start + body + "#KSUMMA 1526091701\r\n")};
    EXPECT_EQ (wrong.checksum, Checksum::WRONG);
    EXPECT_FALSE (wrong.stopped ());
    EXPECT_TRUE (found (wrong, "sie.checksum-wrong", Weight::CONFIRM));
    /* 10.6: the beginning of one without the end is a file cut short. */
    EXPECT_TRUE (found (read (start + body), "sie.cut-short", Weight::STOPS));
    EXPECT_EQ (read ("#FLAGGA 0\r\n" + body).checksum, Checksum::NONE);
    /* Made into UTF-8 on the way, the file still has the sum it had. */
    const auto utf8 {"#PROGRAM Testprogrammet 1.0\n#FORMAT PC8\n"
                     "#GEN 20260401\n#SIETYP 4\n#FNAMN \"Åkes \\\"Bygg\\\" AB\"\n"
                     "#KONTO 1930 \"Företagskonto\"\n"s};
    EXPECT_EQ (read (start + utf8 + "#KSUMMA 1526091700\n").checksum,
               Checksum::RIGHT);
}

TEST (SieTest, many_mistakes_are_not_all_listed)
{
    std::string rest;
    for (int i = 0; i < 1800; ++i)
        rest += "#UNKNOWN" + std::to_string (i) + " x\n";
    auto remarks {read_after (rest)};
    EXPECT_FALSE (remarks.stopped ());
    EXPECT_EQ (remarks.findings.size (), 1000u);
    EXPECT_EQ (remarks.more_findings, 800);
    /* All of them are counted, though. */
    EXPECT_EQ ((remarks.counts.at ({"sie.unknown-record", Weight::REMARK})), 1800);
    EXPECT_EQ (remarks.not_read.size (), 50u);
    /* What is known of is not lost among what is not. */
    auto budget {read_after (rest + "#PBUDGET 0 202601 3001 {} -5\n")};
    ASSERT_EQ (budget.not_read.size (), 51u);
    EXPECT_EQ (budget.not_read.back ().what, Unread::BUDGET);
    std::string accounts;
    for (int i = 0; i < 300; ++i)
        accounts += "#KTYP " + std::to_string (i) + " X\n";
    EXPECT_TRUE (read_after (accounts + "#IB 0 1930 x\n").stopped ());
    /* Nor is what has to be confirmed lost among the remarks. */
    auto summed {read ("#FLAGGA 0\n#KSUMMA\n" + accounts + "#KSUMMA 1\n")};
    EXPECT_TRUE (found (summed, "sie.checksum-wrong", Weight::CONFIRM));
}

TEST (SieTest, what_is_not_read_in_is_told)
{
    EXPECT_TRUE (read_after ("#KONTO 1930 Bank\n#IB 0 1930 0\n").not_read.empty ());
    auto file {read_after (
        "#ADRESS a b c d\n#OIB 0 1930 {1 10} 5\n#OUB 0 1930 {1 10} 5\n"
        "#PBUDGET 0 202601 3001 {} -5\n#PSALDO 0 202601 3001 {1 10} -5\n"
        "#PSALDO 0 202601 3001 {} -5\n"
        "#VER A 1 20260110 x\n{\n#TRANS 1930 {} 1 20260110 t 3\n"
        "#TRANS 3001 {} -1 20260110 t 0\n}\n#NYTT x\n#NYTT y\n")};
    std::map<std::pair<Unread, std::string>, int> found;
    for (const auto& one : file.not_read)
        found[{one.what, one.record}] = one.count;
    const decltype (found) expected {
        {{Unread::RECORD, "#ADRESS"}, 1}, {{Unread::OBJECT_BALANCES, ""}, 2},
        {{Unread::BUDGET, ""}, 1}, {{Unread::OBJECT_PERIODS, ""}, 1},
        {{Unread::QUANTITIES, ""}, 1}, {{Unread::RECORD, "#NYTT"}, 2}};
    EXPECT_EQ (found, expected);
    EXPECT_EQ (file.periods.size (), 1u);
}

TEST (SieTest, whether_the_character_set_is_certain)
{
    EXPECT_TRUE (encoding_is_certain ("#FNAMN Bolaget"));
    EXPECT_TRUE (encoding_is_certain ("#FNAMN \"F\x94rs\x84ljning\""));
    EXPECT_TRUE (encoding_is_certain ("#FNAMN \"F\xf6rs\xe4ljning\""));
    EXPECT_TRUE (encoding_is_certain ("#FNAMN Försäljning"));
    EXPECT_FALSE (encoding_is_certain ("#FNAMN \"F\x94rs\xe4ljning\""));
    EXPECT_FALSE (encoding_is_certain ("#FNAMN \"5 \xa7\""));
}

/* A file that has been changed at random is read or refused, and nothing
 * else; what the sanitizers would say of it is in the runs with them. */
TEST (SieTest, damaged_files)
{
    std::mt19937 random {20260401};
    auto pick {[&] (size_t below)
               { return static_cast<size_t> (random () % below); }};
    const std::string_view likely {"#{}\"\\ \t\r\n-.0\x1a\xff\xc3\x84"};
    for (int round = 0; round < 4000; ++round)
    {
        auto damaged {whole};
        for (size_t i = 1 + pick (8); i > 0 && !damaged.empty (); --i)
        {
            auto at {pick (damaged.size ())};
            switch (pick (4))
            {
            case 0:
                damaged[at] = likely[pick (likely.size ())];
                break;
            case 1:
                damaged.erase (at, 1 + pick (20));
                break;
            case 2:
                damaged.insert (at, 1 + pick (3), likely[pick (likely.size ())]);
                break;
            default:
                damaged.resize (at + 1);
            }
        }
        auto file {read (damaged)};
        for (const auto& voucher : file.vouchers)
            (void)voucher.sum ();
        EXPECT_LE (file.findings.size (), 200u);
    }
}

/* --- The writer (design 20) ------------------------------------------- */

using std::chrono::year;
using std::chrono::month;
using std::chrono::day;

static Date
on (int y, unsigned m, unsigned d)
{
    return Date {year {y}, month {m}, day {d}};
}

/* A file with one of everything that is written. */
static File
everything ()
{
    File file;
    file.type = 4;
    file.program = "GnuCash SE";
    file.program_version = "0.1";
    file.written = on (2027, 1, 15);
    file.written_by = "Anna Ek";
    file.company = "Åkes \"Bygg\" & Söner AB";
    file.organisation_number = "556000-0001";
    file.company_type = "AB";
    file.address = {"Åke Ö", "Storgatan 1", "211 20 MALMÖ", "040-123 45"};
    file.chart_type = "EUBAS97";
    file.currency = "SEK";
    file.years[0] = {on (2026, 1, 1), on (2026, 12, 31)};
    file.years[-1] = {on (2025, 1, 1), on (2025, 12, 31)};
    file.covers = on (2026, 12, 31);
    file.accounts = {{"1930", "Företagskonto", 'T', {"7281"}, 0},
                     {"3001", "Försäljning inom Sverige, 25 % moms", 'I',
                      {"7410", "7510"}, 0},
                     {"5010", "Lokalhyra", 'K', {}, 0},
                     {"2081", "Aktiekapital", 'S', {"7301"}, 0}};
    file.dimensions = {{"1", "Kostnadsställe", ""}, {"6", "Projekt", ""},
                       {"21", "Underprojekt", "6"}};
    file.objects = {{"1", "100", "Norra kontoret"}, {"6", "P 1", "Bygget"}};
    file.opening = {{0, "1930", 10050}, {0, "2081", -10050},
                    {-1, "1930", 5000}, {-1, "2081", -5000}};
    file.closing = {{0, "1930", 110050}, {0, "2081", -10050},
                    {-1, "1930", 10050}, {-1, "2081", -10050}};
    file.results = {{0, "3001", -120000}, {0, "5010", 20000},
                    {-1, "3001", -5050}};
    file.periods = {{0, {year {2026}, month {1}}, "3001", -120000},
                    {0, {year {2026}, month {2}}, "5010", 20000}};
    file.object_opening = {{0, "1930", {"1", "100"}, 4000}};
    file.object_closing = {{0, "1930", {"1", "100"}, 9000}};
    file.object_periods = {
        {0, {year {2026}, month {1}}, "3001", {"6", "P 1"}, -40000}};
    Voucher first {"A", "1", on (2026, 1, 15), "Försäljning januari",
                   on (2026, 1, 16), "anna", {}, 0};
    first.rows = {{"1930", {}, 120000, {}, "", 0},
                  {"3001", {{"1", "100"}, {"6", "P 1"}}, -120000,
                   on (2026, 1, 14), "Rad två", 0}};
    Voucher second {"A", "2", on (2026, 2, 1), "", {}, "", {}, 0};
    second.rows = {{"5010", {}, 20000, {}, "Hyra \"kontor\"", 0},
                   {"1930", {}, -20000, {}, "", 0}};
    file.vouchers = {first, second};
    return file;
}

static size_t
count (const std::string& bytes, const std::string& label)
{
    size_t found {0};
    for (auto at {bytes.find (label + " ")}; at != std::string::npos;
         at = bytes.find (label + " ", at + 1))
        if (at == 0 || bytes[at - 1] == '\n')
            ++found;
    return found;
}

TEST (SieWriter, what_is_written_is_read_back)
{
    auto given {everything ()};
    auto written {write (given)};
    EXPECT_EQ (written.replaced, 0);
    auto file {read (written.bytes)};
    EXPECT_EQ (file.encoding, Encoding::CP437);
    EXPECT_FALSE (file.stopped ());
    EXPECT_EQ (file.checksum, Checksum::RIGHT);
    for (const auto& finding : file.findings)
        ADD_FAILURE () << finding.code << " " << finding.detail << " on line "
                       << finding.line;
    EXPECT_FALSE (file.read_before);
    EXPECT_EQ (file.type, 4);
    EXPECT_EQ (file.program, given.program);
    EXPECT_EQ (file.program_version, given.program_version);
    EXPECT_EQ (file.written, given.written);
    EXPECT_EQ (file.written_by, given.written_by);
    EXPECT_EQ (file.company, given.company);
    EXPECT_EQ (file.organisation_number, given.organisation_number);
    EXPECT_EQ (file.company_type, given.company_type);
    EXPECT_EQ (file.address, given.address);
    EXPECT_EQ (file.chart_type, given.chart_type);
    EXPECT_EQ (file.currency, given.currency);
    EXPECT_EQ (file.covers, given.covers);
    ASSERT_EQ (file.years.size (), 2u);
    EXPECT_EQ (file.years[0].start, on (2026, 1, 1));
    EXPECT_EQ (file.years[-1].end, on (2025, 12, 31));
    ASSERT_EQ (file.accounts.size (), given.accounts.size ());
    for (size_t i = 0; i < given.accounts.size (); ++i)
    {
        EXPECT_EQ (file.accounts[i].number, given.accounts[i].number);
        EXPECT_EQ (file.accounts[i].name, given.accounts[i].name);
        EXPECT_EQ (file.accounts[i].type, given.accounts[i].type);
        EXPECT_EQ (file.accounts[i].sru, given.accounts[i].sru);
    }
    ASSERT_EQ (file.dimensions.size (), 3u);
    EXPECT_EQ (file.dimensions[2].name, "Underprojekt");
    EXPECT_EQ (file.dimensions[2].parent, "6");
    ASSERT_EQ (file.objects.size (), 2u);
    EXPECT_EQ (file.objects[1].code, "P 1");
    EXPECT_EQ (file.objects[1].name, "Bygget");
    auto same {[] (const std::vector<Balance>& got,
                   const std::vector<Balance>& given)
               {
                   ASSERT_EQ (got.size (), given.size ());
                   for (size_t i = 0; i < given.size (); ++i)
                   {
                       EXPECT_EQ (got[i].year, given[i].year);
                       EXPECT_EQ (got[i].account, given[i].account);
                       EXPECT_EQ (got[i].amount, given[i].amount);
                   }
               }};
    same (file.opening, given.opening);
    same (file.closing, given.closing);
    same (file.results, given.results);
    ASSERT_EQ (file.periods.size (), 2u);
    EXPECT_EQ (file.periods[1].period,
               (std::chrono::year_month {year {2026}, month {2}}));
    EXPECT_EQ (file.periods[1].account, "5010");
    EXPECT_EQ (file.periods[1].amount, 20000);
    EXPECT_EQ (file.object_opening, given.object_opening);
    EXPECT_EQ (file.object_closing, given.object_closing);
    EXPECT_EQ (file.object_periods, given.object_periods);
    ASSERT_EQ (file.vouchers.size (), 2u);
    for (size_t i = 0; i < 2; ++i)
    {
        const auto& got {file.vouchers[i]};
        const auto& was {given.vouchers[i]};
        EXPECT_EQ (got.series, was.series);
        EXPECT_EQ (got.number, was.number);
        EXPECT_EQ (got.date, was.date);
        EXPECT_EQ (got.text, was.text);
        EXPECT_EQ (got.entered, was.entered);
        EXPECT_EQ (got.signature, was.signature);
        EXPECT_EQ (got.sum (), 0);
        ASSERT_EQ (got.rows.size (), was.rows.size ());
        for (size_t row = 0; row < was.rows.size (); ++row)
        {
            EXPECT_EQ (got.rows[row].account, was.rows[row].account);
            EXPECT_EQ (got.rows[row].objects, was.rows[row].objects);
            EXPECT_EQ (got.rows[row].amount, was.rows[row].amount);
            EXPECT_EQ (got.rows[row].date, was.rows[row].date);
            EXPECT_EQ (got.rows[row].text, was.rows[row].text);
        }
    }
    /* Written once more from what was read, the file is the same. */
    file.written_by = given.written_by;
    EXPECT_EQ (write (file).bytes, written.bytes);
}

TEST (SieWriter, a_type_holds_what_it_may_and_no_more)
{
    /* Chapter 6. Of what is optional, what there is something to say of is
     * written too. */
    struct Held
    {
        int type;
        std::vector<std::string> there, not_there;
    };
    const std::vector<std::string> always {
        "#FLAGGA", "#PROGRAM", "#FORMAT", "#GEN", "#SIETYP", "#FNAMN", "#RAR",
        "#KONTO", "#KTYP", "#SRU", "#IB", "#UB", "#RES", "#ORGNR", "#FTYP",
        "#ADRESS", "#KPTYP", "#VALUTA"};
    const std::vector<Held> types {
        {1, {}, {"#OMFATTN", "#PSALDO", "#DIM", "#UNDERDIM", "#OBJEKT", "#OIB",
                 "#OUB", "#VER", "#TRANS"}},
        {2, {"#OMFATTN", "#PSALDO"},
         {"#DIM", "#UNDERDIM", "#OBJEKT", "#OIB", "#OUB", "#VER", "#TRANS"}},
        {3, {"#OMFATTN", "#PSALDO", "#DIM", "#UNDERDIM", "#OBJEKT", "#OIB",
             "#OUB"}, {"#VER", "#TRANS"}},
        {4, {"#OMFATTN", "#PSALDO", "#DIM", "#UNDERDIM", "#OBJEKT", "#OIB",
             "#OUB", "#VER", "#TRANS"}, {}}};
    for (const auto& held : types)
    {
        SCOPED_TRACE (held.type);
        auto file {everything ()};
        file.type = held.type;
        auto bytes {write (file).bytes};
        for (const auto& label : always)
            EXPECT_GT (count (bytes, label), 0u) << label;
        for (const auto& label : held.there)
            EXPECT_GT (count (bytes, label), 0u) << label;
        for (const auto& label : held.not_there)
            EXPECT_EQ (count (bytes, label), 0u) << label;
        /* 7.2: no labels but those of the standard. */
        EXPECT_EQ (count (bytes, "#RTRANS") + count (bytes, "#BTRANS") +
                   count (bytes, "#PBUDGET") + count (bytes, "#PROSA"), 0u);
        auto back {read (bytes)};
        EXPECT_EQ (back.type, held.type);
        EXPECT_EQ (back.checksum, Checksum::RIGHT);
        EXPECT_FALSE (back.stopped ());
        /* † of chapter 6: the year before as well. */
        EXPECT_EQ (count (bytes, "#RAR"), 2u);
        EXPECT_EQ (back.closing_years, (std::set<int> {-1, 0}));
        /* Per period, the account as a whole and, from type 3, its part
         * per object. */
        EXPECT_EQ (count (bytes, "#PSALDO"),
                   held.type == 1 ? 0u : held.type == 2 ? 2u : 3u);
    }
}

TEST (SieWriter, the_order_of_the_records)
{
    /* 5.12, and 10.4 for the two of the checksum. */
    auto bytes {write (everything ()).bytes};
    EXPECT_TRUE (bytes.starts_with ("#FLAGGA 0\r\n#KSUMMA\r\n#PROGRAM "));
    std::vector<size_t> at;
    for (auto label : {"\r\n#FNAMN ", "\r\n#KONTO ", "\r\n#IB ", "\r\n#VER ",
                       "\r\n#KSUMMA "})
    {
        at.push_back (bytes.find (label));
        ASSERT_NE (at.back (), std::string::npos) << label;
    }
    EXPECT_TRUE (std::is_sorted (at.begin (), at.end ()));
    /* The last record is the sum, and nothing is after it. */
    auto last {bytes.rfind ("\r\n#KSUMMA ")};
    EXPECT_EQ (bytes.find ("\r\n", last + 2), bytes.size () - 2);
    /* Every line is ended in the way of DOS, and none is empty. */
    for (size_t i = 0; i < bytes.size (); ++i)
        if (bytes[i] == '\n')
        {
            ASSERT_GT (i, 1u);
            EXPECT_EQ (bytes[i - 1], '\r');
            EXPECT_NE (bytes[i - 2], '\n');
        }
    /* The year of the file is said before the one it is held against. */
    EXPECT_LT (bytes.find ("#RAR 0 20260101 20261231"),
               bytes.find ("#RAR -1 20250101 20251231"));
}

TEST (SieWriter, the_checksum_is_that_of_the_fields)
{
    /* Worked out apart from the program (zlib's CRC-32 of the labels and
     * the fields as they are read, one after the other): chapter 10. */
    File file;
    file.type = 1;
    file.program = "P";
    file.program_version = "1";
    file.written = on (2026, 1, 2);
    file.company = "Å \"B\"";
    file.currency.clear ();
    EXPECT_EQ (write (file).bytes,
               "#FLAGGA 0\r\n#KSUMMA\r\n#PROGRAM \"P\" 1\r\n#FORMAT PC8\r\n"
               "#GEN 20260102\r\n#SIETYP 1\r\n#FNAMN \"\x8f \\\"B\\\"\"\r\n"
               "#KSUMMA 2593548855\r\n");
}

TEST (SieWriter, texts)
{
    auto name_of {[] (const std::string& name)
                  {
                      File file;
                      file.company = name;
                      auto written {write (file)};
                      auto from {written.bytes.find ("#FNAMN ") + 7};
                      return std::pair {
                          written.bytes.substr (
                              from, written.bytes.find ("\r\n", from) - from),
                          written.replaced};
                  }};
    using Said = std::pair<std::string, int>;
    /* Codepage 437 has the Swedish letters, and some more. */
    EXPECT_EQ (name_of ("åäöÅÄÖéü"),
               (Said {"\"\x86\x84\x94\x8f\x8e\x99\x82\x81\"", 0}));
    /* 5.7: a mark inside a text has a backslash before it. */
    EXPECT_EQ (name_of ("Kassa \"special\""),
               (Said {"\"Kassa \\\"special\\\"\"", 0}));
    /* No control characters. */
    EXPECT_EQ (name_of ("En\trad\nmed\x7f mera"),
               (Said {"\"En rad med  mera\"", 0}));
    /* What the code page lacks: something plain where there is such a
     * thing, and otherwise a question mark that is counted. */
    EXPECT_EQ (name_of ("Bo’s “Bygg” – 1…2 €"),
               (Said {"\"Bo's \\\"Bygg\\\" - 1...2 EUR\"", 0}));
    EXPECT_EQ (name_of ("Łódź 東京"), (Said {"\"?\xa2" "d? ??\"", 4}));
    /* What is not UTF-8 at all is one question mark a byte. */
    EXPECT_EQ (name_of ("A\xff" "B"), (Said {"\"A?B\"", 1}));
    /* A backslash last would take the mark that ends the text with it. */
    EXPECT_EQ (name_of ("C:\\"), (Said {"\"C:\\ \"", 0}));
    for (const std::string name : {"C:\\", "a \\\" b", "{x}", "\"", "a\\\"",
                                   "\\", "#VER A 1", "}"})
    {
        File file;
        file.type = 4;
        file.company = name;
        file.accounts = {{name == "\"" ? "19 30" : "1930", name, 'T', {}, 0}};
        Voucher voucher {name, name, on (2026, 1, 1), name, {}, name, {}, 0};
        voucher.rows = {{"1930", {{"1", name}}, 100, {}, name, 0},
                        {"1930", {}, -100, {}, "", 0}};
        file.vouchers = {voucher};
        auto back {read (write (file).bytes)};
        SCOPED_TRACE (name);
        EXPECT_TRUE (back.findings.empty ());
        EXPECT_EQ (back.checksum, Checksum::RIGHT);
        EXPECT_EQ (back.company, name);
        ASSERT_EQ (back.accounts.size (), 1u);
        EXPECT_EQ (back.accounts[0].name, name);
        ASSERT_EQ (back.vouchers.size (), 1u);
        EXPECT_EQ (back.vouchers[0].series, name);
        EXPECT_EQ (back.vouchers[0].number, name);
        EXPECT_EQ (back.vouchers[0].text, name);
        EXPECT_EQ (back.vouchers[0].signature, name);
        ASSERT_EQ (back.vouchers[0].rows.size (), 2u);
        EXPECT_EQ (back.vouchers[0].rows[0].text, name);
        ASSERT_EQ (back.vouchers[0].rows[0].objects.size (), 1u);
        EXPECT_EQ (back.vouchers[0].rows[0].objects[0].code, name);
    }
}

TEST (SieWriter, fields_have_their_places)
{
    /* Chapter 12: an empty field before one that is filled in is written,
     * and those that are last are left out. */
    File file;
    file.type = 4;
    Voucher voucher {"", "", on (2026, 3, 1), "", {}, "bo", {}, 0};
    voucher.rows = {{"1930", {}, 12345, {}, "Text", 0},
                    {"3001", {{"6", "7"}}, -12345, on (2026, 2, 28), "", 0},
                    {"3001", {}, 0, {}, "", 0}};
    file.vouchers = {voucher};
    auto bytes {write (file).bytes};
    EXPECT_NE (bytes.find ("#VER \"\" \"\" 20260301 \"\" \"\" \"bo\"\r\n{\r\n"
                           "#TRANS 1930 {} 123.45 \"\" \"Text\"\r\n"
                           "#TRANS 3001 {6 \"7\"} -123.45 20260228\r\n"
                           "#TRANS 3001 {} 0.00\r\n}\r\n"),
               std::string::npos) << bytes;
    auto back {read (bytes)};
    EXPECT_TRUE (back.findings.empty ());
    ASSERT_EQ (back.vouchers.size (), 1u);
    EXPECT_EQ (back.vouchers[0].signature, "bo");
    EXPECT_FALSE (back.vouchers[0].entered);
    /* A voucher without rows, which is how one that was voided is told. */
    file.vouchers = {{"A", "7", on (2026, 3, 2), "Makulerad", {}, "", {}, 0}};
    bytes = write (file).bytes;
    EXPECT_NE (bytes.find ("#VER A 7 20260302 \"Makulerad\"\r\n{\r\n}\r\n"),
               std::string::npos) << bytes;
    back = read (bytes);
    ASSERT_EQ (back.vouchers.size (), 1u);
    EXPECT_TRUE (back.vouchers[0].rows.empty ());
    EXPECT_FALSE (back.stopped ());
}

TEST (SieWriter, amounts_and_what_is_zero)
{
    File file;
    file.type = 3;
    file.years[0] = {on (2026, 1, 1), on (2026, 12, 31)};
    file.opening = {{0, "1930", 0}, {0, "1940", 5}, {0, "2081", -100000000099}};
    file.closing = {{0, "1930", 0}};
    file.results = {{0, "3001", -1}};
    file.periods = {{0, {year {2026}, month {1}}, "3001", 0},
                    {0, {year {2026}, month {12}}, "3001", -1}};
    file.object_opening = {{0, "1930", {"1", "A"}, 0}};
    auto bytes {write (file).bytes};
    /* 5.9: a point, two decimals, a minus sign before, and no plus sign;
     * 5.17: what is zero is left out. */
    EXPECT_EQ (count (bytes, "#IB"), 2u);
    EXPECT_NE (bytes.find ("#IB 0 1940 0.05\r\n"), std::string::npos);
    EXPECT_NE (bytes.find ("#IB 0 2081 -1000000000.99\r\n"), std::string::npos);
    EXPECT_EQ (count (bytes, "#UB"), 0u);
    EXPECT_EQ (count (bytes, "#OIB"), 0u);
    EXPECT_NE (bytes.find ("#RES 0 3001 -0.01\r\n"), std::string::npos);
    EXPECT_EQ (count (bytes, "#PSALDO"), 1u);
    EXPECT_NE (bytes.find ("#PSALDO 0 202612 3001 {} -0.01\r\n"),
               std::string::npos);
    EXPECT_EQ (bytes.find ('+'), std::string::npos);
    EXPECT_EQ (bytes.find (','), std::string::npos);
}

/* Files of others, which are not passed on, are read and written and read
 * again when there is a directory of them (design 20, section 6). */
#include <filesystem>
#include <fstream>
#include <sstream>

TEST (SieWriter, files_of_others_are_the_same_written_again)
{
    const char* where {std::getenv ("GCSE_SIE_FILES")};
    if (!where || !*where)
        GTEST_SKIP () << "GCSE_SIE_FILES is not set";
    int tried {0}, lossy {0};
    for (const auto& entry : std::filesystem::directory_iterator (where))
    {
        if (!entry.is_regular_file ())
            continue;
        std::ifstream in {entry.path (), std::ios::binary};
        std::stringstream all;
        all << in.rdbuf ();
        auto first {read (all.str ())};
        if (first.stopped () || first.type < 1)
            continue;
        SCOPED_TRACE (entry.path ().filename ().string ());
        ++tried;
        auto written {write (first)};
        lossy += written.replaced > 0;
        auto second {read (written.bytes)};
        EXPECT_FALSE (second.stopped ());
        EXPECT_EQ (second.checksum, Checksum::RIGHT);
        EXPECT_EQ (second.type, first.type);
        if (written.replaced == 0 && first.encoding_certain)
        {
            EXPECT_EQ (second.company, first.company);
            ASSERT_EQ (second.accounts.size (), first.accounts.size ());
            for (size_t i = 0; i < first.accounts.size (); ++i)
                EXPECT_EQ (second.accounts[i].name, first.accounts[i].name);
        }
        EXPECT_EQ (second.years.size (), first.years.size ());
        auto sum {[] (const std::vector<Balance>& balances)
                  {
                      int64_t total {0};
                      for (const auto& one : balances)
                          total += one.amount * (one.year + 3);
                      return total;
                  }};
        EXPECT_EQ (second.opening.size (), first.opening.size ());
        EXPECT_EQ (sum (second.opening), sum (first.opening));
        EXPECT_EQ (second.closing.size (), first.closing.size ());
        EXPECT_EQ (sum (second.closing), sum (first.closing));
        EXPECT_EQ (second.results.size (), first.results.size ());
        EXPECT_EQ (sum (second.results), sum (first.results));
        if (first.type >= 2)
        {
            EXPECT_EQ (second.periods.size (), first.periods.size ());
        }
        if (first.type >= 3)
        {
            EXPECT_EQ (second.object_opening, first.object_opening);
            EXPECT_EQ (second.object_closing, first.object_closing);
            EXPECT_EQ (second.object_periods.size (),
                       first.object_periods.size ());
        }
        if (first.type == 4)
        {
            ASSERT_EQ (second.vouchers.size (), first.vouchers.size ());
            for (size_t i = 0; i < first.vouchers.size (); ++i)
            {
                const auto& was {first.vouchers[i]};
                const auto& got {second.vouchers[i]};
                EXPECT_EQ (got.date, was.date);
                EXPECT_EQ (got.entered, was.entered);
                ASSERT_EQ (got.rows.size (), was.rows.size ());
                for (size_t row = 0; row < was.rows.size (); ++row)
                {
                    EXPECT_EQ (got.rows[row].account, was.rows[row].account);
                    EXPECT_EQ (got.rows[row].amount, was.rows[row].amount);
                    EXPECT_EQ (got.rows[row].date, was.rows[row].date);
                    EXPECT_EQ (got.rows[row].objects, was.rows[row].objects);
                }
                if (written.replaced == 0 && first.encoding_certain)
                {
                    EXPECT_EQ (got.series, was.series);
                    EXPECT_EQ (got.number, was.number);
                    EXPECT_EQ (got.text, was.text);
                }
            }
        }
    }
    std::cout << tried << " files written again, " << lossy
              << " with characters that codepage 437 lacks\n";
    EXPECT_GT (tried, 0);
}
