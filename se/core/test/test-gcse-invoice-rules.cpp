// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-invoice-rules.cpp
 *  @brief What the invoicing works out without the books: numbers and
 *  references.
 */

#include <json-fields.hpp>
#include <number-format.hpp>
#include <payment-reference.hpp>

#include <gtest/gtest.h>

using namespace std::chrono;
using gcse::numbering::About;
using gcse::numbering::Format;
using gcse::numbering::Use;
namespace reference = gcse::reference;

/* --- Numbers ---------------------------------------------------------- */

namespace
{

std::string
written (const char* format, int64_t number, const About& about = {})
{
    auto read {Format::read (format, Use::Invoice)};
    return read ? read->write (number, about) : read.error ();
}

std::string
wrong (const char* format, Use use = Use::Invoice)
{
    auto read {Format::read (format, use)};
    return read ? "" : read.error ();
}

} // namespace

TEST (NumberFormat, has_variables_in_two_languages)
{
    About about {2027y / March / 9d, "2027/2028", false, "1001"};
    EXPECT_EQ (written ("{nr}", 7), "7");
    EXPECT_EQ (written ("F-{nr:3}", 7), "F-007");
    EXPECT_EQ (written ("F-{nr:3}", 12345), "F-12345");
    EXPECT_EQ (written ("{år}{nr:4}", 12, about), "20270012");
    EXPECT_EQ (written ("{year}{nr:4}", 12, about), "20270012");
    EXPECT_EQ (written ("{år2}{månad}{dag}-{nr}", 1, about), "270309-1");
    EXPECT_EQ (written ("{yy}{month}{day}-{nr}", 1, about), "270309-1");
    EXPECT_EQ (written ("{vecka}/{kvartal}/{nr}", 1, about), "10/1/1");
    EXPECT_EQ (written ("{week}/{quarter}/{nr}", 1, about), "10/1/1");
    EXPECT_EQ (written ("{datum} {typ}{nr}", 1, about), "2027-03-09 F1");
    EXPECT_EQ (written ("{räkenskapsår}:{kund}:{nr}", 1, about),
               "2027/2028:1001:1");
    about.credit = true;
    EXPECT_EQ (written ("{type}{nr}", 1, about), "K1");
}

TEST (NumberFormat, counts_weeks_as_a_swedish_calendar)
{
    About about {};
    for (auto [date, week] : {std::pair {2027y / January / 1d, "53"},
                              std::pair {2027y / January / 4d, "01"},
                              std::pair {2024y / December / 30d, "01"},
                              std::pair {2026y / December / 31d, "53"},
                              std::pair {2026y / January / 1d, "01"}})
    {
        about.date = date;
        EXPECT_EQ (written ("{week}{nr}", 0, about), std::string {week} + "0");
    }
}

TEST (NumberFormat, says_what_is_wrong)
{
    EXPECT_EQ (wrong (""), "number-format.empty");
    EXPECT_EQ (wrong ("F-1"), "number-format.no-number");
    EXPECT_EQ (wrong ("{nr}{nr}"), "number-format.two-numbers");
    EXPECT_EQ (wrong ("{nr"), "number-format.brace");
    EXPECT_EQ (wrong ("nr}"), "number-format.brace");
    EXPECT_EQ (wrong ("{{nr}}"), "number-format.brace");
    EXPECT_EQ (wrong ("{number}"), "number-format.unknown-variable");
    EXPECT_EQ (wrong ("{nr:0}"), "number-format.unknown-variable");
    EXPECT_EQ (wrong ("{nr:10}"), "number-format.unknown-variable");
    EXPECT_EQ (wrong ("{nr:}"), "number-format.unknown-variable");
    EXPECT_EQ (wrong ("{nr:4x}"), "number-format.unknown-variable");
    EXPECT_EQ (wrong ("{year:2}{nr}"), "number-format.unknown-variable");
    EXPECT_EQ (wrong ("a\nb{nr}"), "number-format.character");
    EXPECT_EQ (wrong ((std::string (60, 'x') + "{nr}").c_str ()),
               "number-format.too-long");
    EXPECT_EQ (wrong ("{year}{nr}", Use::Register), "number-format.not-here");
    EXPECT_EQ (wrong ("K{nr:4}", Use::Register), "");
}

TEST (NumberFormat, finds_the_number_that_it_wrote)
{
    auto format {*Format::read ("K-{nr:3}x", Use::Register)};
    EXPECT_EQ (format.number_in ("K-007x"), 7);
    EXPECT_EQ (format.number_in ("K-1234x"), 1234);
    EXPECT_EQ (format.number_in ("K-7x"), std::nullopt);
    EXPECT_EQ (format.number_in ("K-0007x"), std::nullopt);
    EXPECT_EQ (format.number_in ("007x"), std::nullopt);
    EXPECT_EQ (format.number_in ("K-x"), std::nullopt);
    EXPECT_EQ (format.number_in ("K--07x"), std::nullopt);
    EXPECT_EQ (format.number_in ("K-1234567890x"), std::nullopt);
}

/* --- References ------------------------------------------------------- */

TEST (Reference, check_digits)
{
    EXPECT_TRUE (reference::has_check_digit ("5560000175"));
    EXPECT_FALSE (reference::has_check_digit ("5560000174"));
    EXPECT_FALSE (reference::has_check_digit ("7"));
    EXPECT_FALSE (reference::has_check_digit ("55600x0175"));
    EXPECT_EQ (reference::with_check_digit ("556000017"), "5560000175");
    EXPECT_EQ (reference::ocr (1), "0018");
    EXPECT_EQ (reference::ocr (1234), "12344");
    for (int64_t number : {1, 9, 10, 99, 100, 5005, 123456789})
        EXPECT_TRUE (reference::has_check_digit (reference::ocr (number)));
}

/* The first two are Bankgirot's own examples. */
TEST (Reference, bankgiro_and_plusgiro)
{
    EXPECT_EQ (reference::bankgiro ("9912346"), "991-2346");
    EXPECT_EQ (reference::bankgiro ("5555-5551"), "5555-5551");
    EXPECT_EQ (reference::bankgiro (" 5555 5551 "), "5555-5551");
    EXPECT_FALSE (reference::bankgiro ("5555-5552"));
    EXPECT_FALSE (reference::bankgiro ("55555"));
    EXPECT_FALSE (reference::bankgiro ("5555-555a"));
    EXPECT_FALSE (reference::bankgiro (""));

    auto giro {reference::plusgiro ("1234566")};
    ASSERT_TRUE (giro);
    EXPECT_EQ (giro->number, "12 34 56-6");
    EXPECT_TRUE (giro->checks);
    giro = reference::plusgiro ("12 34 56-7");
    ASSERT_TRUE (giro);
    EXPECT_FALSE (giro->checks);
    EXPECT_EQ (reference::plusgiro ("12345-5")->number, "1 23 45-5");
    EXPECT_EQ (reference::plusgiro ("18")->number, "1-8");
    EXPECT_FALSE (reference::plusgiro ("1"));
    EXPECT_FALSE (reference::plusgiro ("123456789"));
}

TEST (Reference, iban_and_bic)
{
    EXPECT_EQ (reference::iban ("SE45 5000 0000 0583 9825 7466"),
               "SE4550000000058398257466");
    EXPECT_EQ (reference::iban ("de89370400440532013000"),
               "DE89370400440532013000");
    EXPECT_FALSE (reference::iban ("SE46 5000 0000 0583 9825 7466"));
    EXPECT_FALSE (reference::iban ("SE45 5000 0000 0583 9825 746"));
    EXPECT_FALSE (reference::iban ("5000 0000 0583 9825 7466"));
    EXPECT_EQ (reference::iban_in_groups ("SE4550000000058398257466"),
               "SE45 5000 0000 0583 9825 7466");
    EXPECT_EQ (reference::bic ("essesess"), "ESSESESS");
    EXPECT_EQ (reference::bic ("DEUTDEFF500"), "DEUTDEFF500");
    EXPECT_FALSE (reference::bic ("ESSESES"));
    EXPECT_FALSE (reference::bic ("E1SESESS"));
}

TEST (Reference, numbers_of_companies_and_people)
{
    EXPECT_EQ (reference::swedish_number ("5560000175"), "556000-0175");
    EXPECT_EQ (reference::swedish_number ("16556000-0175"), "556000-0175");
    EXPECT_EQ (reference::swedish_number ("19121212-1212"), "19121212-1212");
    EXPECT_EQ (reference::swedish_number ("121212+1212"), "121212-1212");
    EXPECT_FALSE (reference::swedish_number ("556000-0174"));
    EXPECT_FALSE (reference::swedish_number ("HRB 1234"));
    EXPECT_FALSE (reference::is_personal ("556000-0175"));
    EXPECT_TRUE (reference::is_personal ("121212-1212"));
    EXPECT_TRUE (reference::is_personal ("19121212-1212"));
    EXPECT_EQ (reference::without_last_four ("19121212-1212"), "19121212-xxxx");
    EXPECT_EQ (reference::without_last_four ("12"), "");
}

TEST (Reference, vat_numbers_and_countries)
{
    EXPECT_EQ (reference::vat_number ("SE 556000-0175 01"), "SE556000017501");
    EXPECT_FALSE (reference::vat_number ("SE556000017401"));
    EXPECT_FALSE (reference::vat_number ("SE5560000175"));
    EXPECT_EQ (reference::vat_number ("de 123 456 789"), "DE123456789");
    EXPECT_FALSE (reference::vat_number ("123456789"));
    EXPECT_EQ (reference::country_of_vat_number ("EL123456789"), "GR");
    EXPECT_EQ (reference::country_of_vat_number ("FI12345678"), "FI");
    EXPECT_EQ (reference::country ("se"), "SE");
    EXPECT_FALSE (reference::country ("Sverige"));
    EXPECT_TRUE (reference::is_other_eu_country ("FI"));
    EXPECT_FALSE (reference::is_other_eu_country ("SE"));
    EXPECT_FALSE (reference::is_other_eu_country ("NO"));
}

/* --- One description, several ways to write it ------------------------ */

namespace
{

struct Inner
{
    std::string name;
    int64_t count = 0;
    bool operator== (const Inner&) const = default;
};

struct Outer
{
    std::string text;
    int days = 30;
    int64_t zero = 0;
    bool yes = false;
    std::optional<int> maybe;
    std::vector<Inner> list;
    std::map<std::string, std::string> map;
    Inner inner;
    std::string id;
    bool operator== (const Outer&) const = default;
};

} // namespace

template <> struct gcse::Fields<Inner>
{
    static constexpr auto list = std::make_tuple (
        gcse::field ("name", &Inner::name, 5),
        gcse::field ("count", &Inner::count));
};

template <> struct gcse::Fields<Outer>
{
    static constexpr auto list = std::make_tuple (
        gcse::field ("text", &Outer::text, 10),
        gcse::field ("days", &Outer::days),
        gcse::field ("zero", &Outer::zero), gcse::field ("yes", &Outer::yes),
        gcse::field ("maybe", &Outer::maybe),
        gcse::field ("list", &Outer::list, 2),
        gcse::field ("map", &Outer::map, 2),
        gcse::field ("inner", &Outer::inner), gcse::told ("id", &Outer::id));
};

TEST (JsonFields, what_is_kept_is_read_back)
{
    Outer empty;
    EXPECT_EQ (gcse::to_kept (empty), R"({"days":30,"inner":{}})");
    EXPECT_EQ (gcse::from_kept<Outer> (gcse::to_kept (empty)), empty);

    Outer full {"å\nb", 0, 7, true, 0, {{"a", 1}, {"b", 0}},
                {{"k", "v"}}, {"c", 3}, "id"};
    EXPECT_EQ (gcse::to_kept (full),
               "{\"text\":\"å\\nb\",\"days\":0,\"zero\":7,\"yes\":true,"
               "\"maybe\":0,\"list\":[{\"name\":\"a\",\"count\":1},"
               "{\"name\":\"b\"}],\"map\":{\"k\":\"v\"},"
               "\"inner\":{\"name\":\"c\",\"count\":3},\"id\":\"id\"}");
    EXPECT_EQ (gcse::from_kept<Outer> (gcse::to_kept (full)), full);
    /* Written by a later version, which had more to say. */
    EXPECT_EQ (gcse::from_kept<Outer> (R"({"days":30,"new":[1]})"), empty);
    EXPECT_FALSE (gcse::from_kept<Outer> ("{"));
    EXPECT_FALSE (gcse::from_kept<Outer> (R"({"days":"x"})"));
}

TEST (JsonFields, the_api_says_what_is_false_and_zero)
{
    EXPECT_EQ (boost::json::serialize (gcse::to_told (Outer {})),
               R"({"days":30,"zero":0,"yes":false,"list":[],"map":{},)"
               R"("inner":{"count":0}})");
}

TEST (JsonFields, a_request_is_read_strictly)
{
    auto at {[] (const char* body)
             {
                 auto read {gcse::from_request<Outer> (body)};
                 return read ? std::string {"-"}
                             : read.error ().code + "@" + read.error ().field;
             }};
    EXPECT_EQ (at (R"({"text":"a","list":[{"name":"b"}]})"), "-");
    EXPECT_EQ (at ("{"), "request.invalid@");
    EXPECT_EQ (at ("[]"), "request.invalid@");
    EXPECT_EQ (at (R"({"text":1})"), "request.invalid@text");
    EXPECT_EQ (at (R"({"text":null})"), "request.invalid@text");
    EXPECT_EQ (at (R"({"text":"01234567890"})"), "request.invalid@text");
    EXPECT_EQ (at (R"({"text":"a\u0000"})"), "request.invalid@text");
    EXPECT_EQ (at (R"({"days":1.5})"), "request.invalid@days");
    EXPECT_EQ (at (R"({"days":99999999999})"), "request.invalid@days");
    EXPECT_EQ (at (R"({"yes":1})"), "request.invalid@yes");
    EXPECT_EQ (at (R"({"other":1})"), "request.invalid@other");
    EXPECT_EQ (at (R"({"id":"x"})"), "request.invalid@id");
    EXPECT_EQ (at (R"({"list":[{},{},{}]})"), "request.invalid@list");
    EXPECT_EQ (at (R"({"list":[{},{"name":"123456"}]})"),
               "request.invalid@list[1].name");
    EXPECT_EQ (at (R"({"inner":{"x":1}})"), "request.invalid@inner.x");
    EXPECT_EQ (at (R"({"map":{"a":1}})"), "request.invalid@map.a");
}
