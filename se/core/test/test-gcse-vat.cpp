// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/* The rules of the VAT return, which need neither engine nor company.
 * Design: docs/design/13-vat.md. */

#include <vat.hpp>

#include <gtest/gtest.h>

#include <set>
#include <utility>

using namespace gcse::vat;

static Date
date (const char* text)
{
    auto parsed {parse_date (text)};
    EXPECT_TRUE (parsed.has_value ()) << text;
    return parsed.value_or (Date {});
}

static std::set<std::string>
ids (const Amounts& amounts)
{
    std::set<std::string> result;
    for (const auto& finding : check (amounts))
    {
        EXPECT_EQ (finding.stops, finding.id.starts_with ("FK")) << finding.id;
        EXPECT_TRUE (result.insert (finding.id).second) << finding.id;
    }
    return result;
}

using Ids = std::set<std::string>;

TEST (VatTest, the_boxes_are_those_of_the_form)
{
    std::set<std::string_view> numbers, elements;
    for (const auto& box : boxes ())
    {
        EXPECT_TRUE (numbers.insert (box.number).second) << box.number;
        EXPECT_TRUE (elements.insert (box.element).second) << box.element;
        EXPECT_FALSE (box.title_sv.empty () || box.title_en.empty ());
        EXPECT_EQ (find_box (box.number), &box);
        EXPECT_EQ (is_account_box (box.number), box.number != "49");
    }
    EXPECT_EQ (numbers.size (), 29u);
    EXPECT_EQ (find_box ("09"), nullptr);
    EXPECT_EQ (find_box (""), nullptr);
}

TEST (VatTest, dates)
{
    EXPECT_EQ (format_date (date ("2024-02-29")), "2024-02-29");
    for (const char* wrong : {"2026-02-29", "2026-13-01", "2026-00-10", "",
                              "2026-1-1", "2026/01/01", "2026-01-0x"})
        EXPECT_FALSE (parse_date (wrong).has_value ()) << wrong;
    EXPECT_EQ (format_date (day_after (date ("2026-12-31"))), "2027-01-01");
}

TEST (VatTest, periods_are_calendar_months_and_quarters)
{
    auto february {month_of (date ("2024-02-10"))};
    EXPECT_EQ (format_date (february.start), "2024-02-01");
    EXPECT_EQ (format_date (february.end), "2024-02-29");
    EXPECT_EQ (february.key (), "202402");
    for (auto [day, start, end] :
         {std::tuple {"2026-01-01", "2026-01-01", "2026-03-31"},
          std::tuple {"2026-06-30", "2026-04-01", "2026-06-30"},
          std::tuple {"2026-08-15", "2026-07-01", "2026-09-30"},
          std::tuple {"2026-12-31", "2026-10-01", "2026-12-31"}})
    {
        auto quarter {quarter_of (date (day))};
        EXPECT_EQ (format_date (quarter.start), start) << day;
        EXPECT_EQ (format_date (quarter.end), end) << day;
    }
}

/* docs/swedish-requirements.md, section D3. */
TEST (VatTest, due_dates)
{
    auto due {[] (const char* kind, const char* end, bool large = false)
              {
                  auto found {due_date (kind, date (end), large)};
                  return found ? format_date (*found) : std::string {};
              }};
    EXPECT_EQ (due ("quarter", "2026-03-31"), "2026-05-12");
    EXPECT_EQ (due ("quarter", "2026-06-30"), "2026-08-17");
    EXPECT_EQ (due ("quarter", "2026-09-30"), "2026-11-12");
    EXPECT_EQ (due ("quarter", "2026-12-31"), "2027-02-12");
    EXPECT_EQ (due ("month", "2026-01-31"), "2026-03-12");
    EXPECT_EQ (due ("month", "2026-06-30"), "2026-08-17");
    EXPECT_EQ (due ("month", "2026-11-30"), "2027-01-17");
    EXPECT_EQ (due ("month", "2026-01-31", true), "2026-02-26");
    EXPECT_EQ (due ("month", "2026-11-30", true), "2026-12-27");
    EXPECT_EQ (due ("month", "2026-12-31", true), "2027-01-26");
    EXPECT_EQ (due ("year", "2026-12-31"), "");
}

TEST (VatTest, what_is_over_whole_kronor_is_dropped)
{
    EXPECT_EQ (whole (100'99, 100), 100);
    EXPECT_EQ (whole (-100'99, 100), -100);
    EXPECT_EQ (whole (99, 100), 0);
    EXPECT_EQ (whole (-99, 100), 0);
    EXPECT_EQ (whole (7, 1), 7);
}

TEST (VatTest, box_49_is_the_output_less_the_input)
{
    EXPECT_EQ (to_pay ({}), 0);
    EXPECT_EQ (to_pay ({{"05", 100'000}, {"10", 25'000}, {"48", 1'000}}), 24'000);
    EXPECT_EQ (to_pay ({{"10", 1}, {"11", 2}, {"12", 4}, {"30", 8}, {"31", 16},
                        {"32", 32}, {"60", 64}, {"61", 128}, {"62", 256},
                        {"48", -512}, {"20", 9'999}, {"42", 9'999}}), 1'023);
}

/* A section of the form with nothing in the one it goes with. */
TEST (VatTest, the_checks_that_stop_a_return)
{
    EXPECT_EQ (ids ({}), Ids {});
    for (const char* box : {"05", "06", "07", "08"})
        EXPECT_TRUE (ids ({{box, 100}}).count ("FK001")) << box;
    for (const char* box : {"10", "11", "12"})
        EXPECT_TRUE (ids ({{box, 100}}).count ("FK002")) << box;
    for (const char* box : {"20", "21", "22", "23", "24"})
        EXPECT_TRUE (ids ({{box, 100}}).count ("FK003")) << box;
    for (const char* box : {"30", "31", "32"})
        EXPECT_TRUE (ids ({{box, 100}}).count ("FK004")) << box;
    EXPECT_TRUE (ids ({{"50", 100}}).count ("FK005"));
    for (const char* box : {"60", "61", "62"})
        EXPECT_TRUE (ids ({{box, 100}}).count ("FK006")) << box;
    /* An amount of nothing is no amount, and the rest of the form needs
     * nothing beside it. */
    EXPECT_EQ (ids ({{"05", 0}, {"50", 0}}), Ids {});
    EXPECT_EQ (ids ({{"35", 100}, {"36", 100}, {"37", 100}, {"38", 100},
                     {"39", 100}, {"40", 100}, {"41", 100}, {"42", 100},
                     {"48", 100}}), Ids {});
}

/* Each with what is just inside the limit and just outside it. The amounts
 * are small, so that RK009 has nothing to say. */
TEST (VatTest, the_checks_that_warn)
{
    EXPECT_EQ (ids ({{"05", 100}, {"10", 100}}), Ids {});
    EXPECT_EQ (ids ({{"05", 100}, {"10", 101}}), Ids {"RK002"});

    EXPECT_EQ (ids ({{"21", 1'000}, {"30", 50}}), Ids {});
    EXPECT_EQ (ids ({{"21", 1'000}, {"30", 49}}), Ids {"RK004"});
    EXPECT_EQ (ids ({{"21", 1'000}, {"30", 300}}), Ids {});
    EXPECT_EQ (ids ({{"21", 1'000}, {"30", 301}}), Ids {"RK005"});
    EXPECT_EQ (ids ({{"21", 100}, {"30", 101}}), (Ids {"RK003", "RK005"}));

    EXPECT_EQ (ids ({{"50", 1'000}, {"60", 50}}), Ids {});
    EXPECT_EQ (ids ({{"50", 1'000}, {"60", 49}}), Ids {"RK007"});
    EXPECT_EQ (ids ({{"50", 1'000}, {"60", 300}}), Ids {});
    EXPECT_EQ (ids ({{"50", 1'000}, {"60", 301}}), Ids {"RK008"});
    EXPECT_EQ (ids ({{"50", 100}, {"60", 101}}), (Ids {"RK006", "RK008"}));

    /* 25, 12 and 6 per cent of what they are on, give or take 4 000. */
    EXPECT_EQ (ids ({{"05", 104'000}, {"10", 25'000}}), Ids {});
    EXPECT_EQ (ids ({{"05", 104'001}, {"10", 25'000}}), Ids {"RK009"});
    EXPECT_EQ (ids ({{"05", 96'000}, {"10", 25'000}}), Ids {});
    EXPECT_EQ (ids ({{"05", 95'999}, {"10", 25'000}}), Ids {"RK009"});
    EXPECT_EQ (ids ({{"05", 300'000}, {"10", 25'000}, {"11", 12'000},
                     {"12", 6'000}}), Ids {});

    EXPECT_EQ (ids ({{"42", 1'000'000'000}}), Ids {});
    EXPECT_EQ (ids ({{"42", 1'000'000'001}}), Ids {"RK011"});
}

/* A period in which more was taken back than sold or bought. */
TEST (VatTest, a_return_that_is_the_other_way_round)
{
    EXPECT_EQ (ids ({{"05", -1'000}, {"10", -250}, {"20", -1'000}, {"30", -250},
                     {"50", -1'000}, {"60", -250}}), Ids {});
    EXPECT_EQ (ids ({{"21", -1'000}, {"30", -10}}), Ids {"RK004"});
}

TEST (VatTest, organisation_numbers)
{
    for (const char* right : {"556000-0175", "5560000175", "165560000175",
                              "16556000-0175", "556000 0175"})
        EXPECT_EQ (organisation_number (right), "556000-0175") << right;
    for (const char* wrong : {"", "556000-017", "556000-01755", "SE556000017501",
                              "55600<0175"})
        EXPECT_FALSE (organisation_number (wrong).has_value ()) << wrong;
}

/* What a file says, whatever the order it is said in: the examples on
 * Skatteverket's page are not all in the order of its table. */
static std::map<std::string, std::string>
said (const std::string& file)
{
    std::map<std::string, std::string> result;
    for (size_t at = 0; (at = file.find ('<', at)) != std::string::npos; ++at)
    {
        auto end {file.find ('>', at)};
        auto name {file.substr (at + 1, end - at - 1)};
        auto close {file.find ("</" + name + ">", end)};
        if (close == std::string::npos || file.find ('<', end) != close)
            continue;
        EXPECT_TRUE (result.emplace (
            name, file.substr (end + 1, close - end - 1)).second) << name;
    }
    return result;
}

using Said = std::map<std::string, std::string>;

/* The examples on Skatteverket's page about the file. */
TEST (VatTest, the_examples_of_skatteverket)
{
    const std::string number {"556000-0175"};
    auto first {file (number, "202401", {{"05", 100'000}, {"10", 25'000},
                                         {"48", 1'000}})};
    EXPECT_EQ (first,
               "<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?>\n"
               "<eSKDUpload Version=\"6.0\">\n"
               "<OrgNr>556000-0175</OrgNr>\n"
               "<Moms>\n"
               "<Period>202401</Period>\n"
               "<ForsMomsEjAnnan>100000</ForsMomsEjAnnan>\n"
               "<MomsUtgHog>25000</MomsUtgHog>\n"
               "<MomsIngAvdr>1000</MomsIngAvdr>\n"
               "<MomsBetala>24000</MomsBetala>\n"
               "</Moms>\n"
               "</eSKDUpload>\n");
    /* VAT to be refunded, and a period with nothing in it. */
    EXPECT_EQ (said (file (number, "202401", {{"05", 100'000}, {"10", 25'000},
                                              {"48", 55'000}})).at ("MomsBetala"),
               "-30000");
    EXPECT_EQ (said (file (number, "202401", {})),
               (Said {{"OrgNr", number}, {"Period", "202401"},
                      {"MomsBetala", "0"}}));
    EXPECT_EQ (said (file (number, "202401", {{"35", 11'000}, {"20", 5'000},
                                              {"31", 600}, {"48", 600}})),
               (Said {{"OrgNr", number}, {"Period", "202401"},
                      {"ForsVaruAnnatEg", "11000"}, {"InkopVaruAnnatEg", "5000"},
                      {"MomsInkopUtgMedel", "600"}, {"MomsIngAvdr", "600"},
                      {"MomsBetala", "0"}}));
    EXPECT_EQ (said (file (number, "202401",
                           {{"05", 100'000}, {"06", 200'000}, {"07", 300'000},
                            {"08", 400'000}, {"20", 5'000}, {"21", 6'000},
                            {"22", 7'000}, {"23", 8'000}, {"24", 9'000},
                            {"50", 10'000}, {"35", 11'000}, {"36", 12'000},
                            {"37", 13'000}, {"38", 14'000}, {"39", 15'000},
                            {"40", 16'000}, {"41", 17'000}, {"42", 18'000},
                            {"10", 200'000}, {"11", 15'000}, {"12", 5'000},
                            {"30", 2'500}, {"31", 1'000}, {"32", 500},
                            {"60", 2'000}, {"61", 350}, {"62", 150},
                            {"48", 1'000}})),
               (Said {{"OrgNr", number}, {"Period", "202401"},
                      {"ForsMomsEjAnnan", "100000"}, {"UttagMoms", "200000"},
                      {"UlagMargbesk", "300000"}, {"HyrinkomstFriv", "400000"},
                      {"InkopVaruAnnatEg", "5000"},
                      {"InkopTjanstAnnatEg", "6000"},
                      {"InkopTjanstUtomEg", "7000"},
                      {"InkopVaruSverige", "8000"},
                      {"InkopTjanstSverige", "9000"}, {"MomsUlagImport", "10000"},
                      {"ForsVaruAnnatEg", "11000"}, {"ForsVaruUtomEg", "12000"},
                      {"InkopVaruMellan3p", "13000"},
                      {"ForsVaruMellan3p", "14000"},
                      {"ForsTjSkskAnnatEg", "15000"},
                      {"ForsTjOvrUtomEg", "16000"},
                      {"ForsKopareSkskSverige", "17000"}, {"ForsOvrigt", "18000"},
                      {"MomsUtgHog", "200000"}, {"MomsUtgMedel", "15000"},
                      {"MomsUtgLag", "5000"}, {"MomsInkopUtgHog", "2500"},
                      {"MomsInkopUtgMedel", "1000"}, {"MomsInkopUtgLag", "500"},
                      {"MomsImportUtgHog", "2000"}, {"MomsImportUtgMedel", "350"},
                      {"MomsImportUtgLag", "150"}, {"MomsIngAvdr", "1000"},
                      {"MomsBetala", "225500"}}));
}
