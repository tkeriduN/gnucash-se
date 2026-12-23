// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-invoice-rules.cpp
 *  @brief What the invoicing works out without the books: numbers,
 *  references and interest.
 */

#include <invoice-math.hpp>
#include <json-fields.hpp>
#include <late-interest.hpp>
#include <number-format.hpp>
#include <payment-qr.hpp>
#include <payment-reference.hpp>

#include <gtest/gtest.h>

#include <random>

using namespace std::chrono;
using gcse::numbering::About;
using gcse::numbering::Format;
using gcse::numbering::Use;
namespace reference = gcse::reference;
namespace payment_qr = gcse::payment_qr;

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

/* --- What an invoice comes to ----------------------------------------- */

namespace reckon = gcse::reckon;

TEST (Reckoning, halves_are_rounded_away_from_zero)
{
    EXPECT_EQ (reckon::part_of (5, 1, 10), 1);
    EXPECT_EQ (reckon::part_of (-5, 1, 10), -1);
    EXPECT_EQ (reckon::part_of (4, 1, 10), 0);
    /* 3 of 33.335 less 10 percent is 90.0045. */
    EXPECT_EQ (reckon::line_amount (30000, 333350, 1000), 9000);
    /* 1.5 hours of 950.50. */
    EXPECT_EQ (reckon::line_amount (15000, 9505000, 0), 142575);
    EXPECT_EQ (reckon::line_amount (-15000, 9505000, 0), -142575);
    EXPECT_FALSE (reckon::line_amount (1'000'000'000'000, 1'000'000'000'000, 0));
}

TEST (Reckoning, vat_is_worked_out_on_the_sum_of_a_code)
{
    /* Three lines of 0.10: VAT on 0.30 is 0.075, which is 0.08; line by
     * line it would be 0.09. */
    std::vector<reckon::Line> lines (3, {"25", 25, "a", 10});
    lines.push_back ({"6", 6, "b", 10000});
    lines.push_back ({"exempt", 0, "c", 500});
    auto sums {reckon::add_up (lines, {})};
    EXPECT_EQ (sums.vat["25"].vat, 8);
    EXPECT_EQ (sums.vat["6"].vat, 600);
    EXPECT_EQ (sums.vat["exempt"].vat, 0);
    EXPECT_EQ (sums.net (), 10530);
    EXPECT_EQ (sums.total, 30 + 8 + 10600 + 500);
    EXPECT_EQ (sums.total_value, sums.total);
}

TEST (Reckoning, prices_can_have_the_vat_in_them)
{
    /* Two accounts share what is left of 200.00 and 0.03 without VAT. */
    auto sums {reckon::add_up ({{"25", 25, "a", 20000}, {"25", 25, "b", 3}},
                               {.with_vat = true})};
    EXPECT_EQ (sums.vat["25"].vat, 4001);
    EXPECT_EQ (sums.vat["25"].net, 16002);
    EXPECT_EQ ((sums.sales[{"25", "a"}].net) + (sums.sales[{"25", "b"}].net), 16002);
    EXPECT_EQ (sums.total, 20003);
}

TEST (Reckoning, the_total_is_rounded_to_whole_kronor)
{
    auto sums {reckon::add_up ({{"25", 25, "a", 9999}}, {.round_total = true})};
    /* 99.99 and 25.00 are 124.99. */
    EXPECT_EQ (sums.total, 12500);
    EXPECT_EQ (sums.rounding, 1);
    EXPECT_EQ (sums.vat["25"].vat, 2500);
}

TEST (Reckoning, another_currency_is_translated_sum_by_sum)
{
    auto sums {reckon::add_up ({{"25", 25, "a", 10000}, {"25", 25, "b", 3333}},
                               {.rate = 11'234'567})};
    EXPECT_EQ ((sums.sales[{"25", "a"}].value), 112346);
    EXPECT_EQ ((sums.sales[{"25", "b"}].value), 37445);
    EXPECT_EQ (sums.vat["25"].vat, 3333);
    EXPECT_EQ (sums.vat["25"].vat_value, 37445);
    EXPECT_EQ (sums.total_value, 112346 + 37445 + 37445);
}

/* Whatever is credited in between, the credit notes together are exactly
 * the invoice. */
TEST (Reckoning, credited_in_parts_is_credited_whole)
{
    std::mt19937 chance {20261223};
    auto up_to {[&] (int most) { return static_cast<int64_t> (chance () % static_cast<unsigned> (most)); }};
    const std::vector<std::pair<const char*, int>> codes {
        {"25", 25}, {"12", 12}, {"6", 6}, {"exempt", 0}};
    for (int round {0}; round < 500; ++round)
    {
        reckon::Way way {up_to (2) == 1, up_to (2) == 1,
                         up_to (2) == 1 ? 1'000'000 + up_to (20'000'000) : 0};
        std::vector<reckon::Line> invoice;
        for (auto count {1 + up_to (6)}; count > 0; --count)
        {
            auto [code, rate] = codes[static_cast<size_t> (up_to (4))];
            invoice.push_back ({code, rate, up_to (2) ? "a" : "b",
                                up_to (1'000'000) - 100'000});
        }
        auto whole {reckon::add_up (invoice, way)};
        auto partly {way};
        partly.round_total = false;
        auto credited {invoice};
        for (auto& line : credited)
            line.amount = 0;
        auto before {reckon::add_up (credited, partly)};
        reckon::Sums all {};
        for (int part {0}; part < 4; ++part)
        {
            for (size_t i {0}; i < credited.size (); ++i)
                credited[i].amount = part == 3
                    ? invoice[i].amount
                    : credited[i].amount + reckon::part_of (
                          invoice[i].amount - credited[i].amount, up_to (100), 100);
            auto after {reckon::add_up (credited, part == 3 ? way : partly)};
            auto note {reckon::less (after, before)};
            /* What is posted for each of them balances. */
            int64_t posted {note.rounding_value + note.vat_total_value ()};
            for (const auto& [key, sale] : note.sales)
                posted += sale.value;
            EXPECT_EQ (posted, note.total_value);
            for (const auto& [key, sale] : note.sales)
                all.sales[key].value += sale.value;
            all.total += note.total;
            all.total_value += note.total_value;
            before = after;
        }
        EXPECT_EQ (all.total, whole.total);
        EXPECT_EQ (all.total_value, whole.total_value);
        for (const auto& [key, sale] : whole.sales)
            EXPECT_EQ (all.sales[key].value, sale.value);
    }
}

/* --- The QR code to pay with ------------------------------------------ */

static payment_qr::Payment
a_payment ()
{
    return {"Bolaget \"Å\" AB", "556000-0175", {"Gatan 1", "222 22", "Lund", ""},
            {"5555-5551", "12 34 56-7", "SE4550000000058398257466", "ESSESESS"},
            "0018", "2026-03-02", "2026-04-01", "1250.50", "250.00", "SEK", true};
}

TEST (PaymentQr, says_what_is_to_be_paid)
{
    auto payment {a_payment ()};
    EXPECT_EQ (payment_qr::text_of (payment),
               R"({"uqr":1,"tp":1,"nme":"Bolaget \"Å\" AB","cid":"556000-0175",)"
               R"("iref":"0018","idt":"20260302","ddt":"20260401","due":1250.5,)"
               R"("vat":250,"pt":"BG","acc":"5555-5551"})");
    payment.pay_to.bankgiro = "";
    payment.amount = "100";
    EXPECT_NE (payment_qr::text_of (payment).find (
                   R"("due":100,"vat":250,"pt":"PG","acc":"123456-7"})"),
               std::string::npos);
    payment.domestic = false;
    payment.currency = "EUR";
    EXPECT_NE (payment_qr::text_of (payment).find (
                   R"("cur":"EUR","pt":"IBAN","acc":"SE4550000000058398257466",)"
                   R"("bc":"ESSESESS","adr":"222 22 Lund"})"), std::string::npos);
    EXPECT_NE (payment_qr::text_of (payment).find (R"("cc":"SE")"), std::string::npos);
    /* Without the BIC there is no way for it to be paid from abroad. */
    payment.pay_to.bic = "";
    EXPECT_EQ (payment_qr::text_of (payment), "");
    payment = a_payment ();
    payment.reference = "";
    EXPECT_EQ (payment_qr::text_of (payment), "");
}

/* The modules of the picture, with its quiet zone. */
static std::vector<std::vector<bool>>
modules_of (const std::string& svg, size_t& side)
{
    side = static_cast<size_t> (std::stoi (svg.substr (svg.find ("0 0 ") + 4)));
    std::vector<std::vector<bool>> dark (side, std::vector<bool> (side));
    auto path {svg.substr (svg.rfind (" d=\"") + 4)};
    size_t x, y, length;
    for (auto at {path.find ('M')}; at != std::string::npos; at = path.find ('M', at + 1))
        if (std::sscanf (path.c_str () + at, "M%zu %zuh%zu", &x, &y, &length) == 3)
            for (size_t i {0}; i < length; ++i)
                dark.at (y).at (x + i) = true;
    return dark;
}

/* Read as a reader would, without mending anything: there is nothing to
 * mend. Only for codes with one block, that is up to version 3. */
static std::string
read_code (const std::vector<std::vector<bool>>& picture)
{
    size_t size {picture.size () - 8};
    auto dark {[&] (size_t x, size_t y) { return bool {picture[y + 4][x + 4]}; }};
    int format {0};
    for (auto [x, y] : {std::pair<size_t, size_t> {0, 8}, {1, 8}, {2, 8}, {3, 8}, {4, 8}})
        format = format << 1 | dark (x, y);
    int mask {(format ^ 0b10101) & 7};
    auto masked {[mask] (size_t x, size_t y)
                 {
                     switch (mask)
                     {
                     case 0: return (x + y) % 2 == 0;
                     case 1: return y % 2 == 0;
                     case 2: return x % 3 == 0;
                     case 3: return (x + y) % 3 == 0;
                     case 4: return (x / 3 + y / 2) % 2 == 0;
                     case 5: return x * y % 2 + x * y % 3 == 0;
                     case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
                     default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
                     }
                 }};
    auto fixed {[size] (size_t x, size_t y)
                {
                    if ((x < 9 && y < 9) || (x >= size - 8 && y < 9) ||
                        (x < 9 && y >= size - 8) || x == 6 || y == 6)
                        return true;
                    auto middle {size - 7};
                    return size > 21 && x + 2 >= middle && x <= middle + 2 &&
                        y + 2 >= middle && y <= middle + 2;
                }};
    std::vector<bool> bits;
    bool up {true};
    for (int right = static_cast<int> (size) - 1; right > 0; right -= 2, up = !up)
    {
        if (right == 6)
            --right;
        for (size_t step {0}; step < size; ++step)
            for (int side : {0, 1})
            {
                auto x {static_cast<size_t> (right - side)};
                auto y {up ? size - 1 - step : step};
                if (!fixed (x, y))
                    bits.push_back (dark (x, y) != masked (x, y));
            }
    }
    size_t at {0};
    auto take {[&] (int count)
               {
                   int value {0};
                   while (count--)
                       value = value << 1 | bits.at (at++);
                   return value;
               }};
    std::string text;
    if (take (4) != 7 || take (8) != 26 || take (4) != 4)
        return "not UTF-8 in bytes";
    for (int left {take (8)}; left > 0; --left)
        text += static_cast<char> (take (8));
    return text;
}

TEST (PaymentQr, can_be_read)
{
    size_t side;
    for (std::string text : {"a", "Å 1250.50", "{\"uqr\":1,\"tp\":1,\"iref\":\"0018\",\"due\":100}"})
        EXPECT_EQ (read_code (modules_of (payment_qr::svg_of (text), side)), text);

    auto svg {payment_qr::svg_of (payment_qr::text_of (a_payment ()))};
    auto dark {modules_of (svg, side)};
    ASSERT_GT (side, 29u);
    for (size_t i {0}; i < side; ++i)
        for (size_t edge {0}; edge < 4; ++edge)
            EXPECT_FALSE (dark[i][edge] || dark[edge][i] || dark[i][side - 1 - edge] ||
                          dark[side - 1 - edge][i]);
    EXPECT_TRUE (dark[4][4]);
    EXPECT_EQ (payment_qr::svg_of (""), "");
    EXPECT_EQ (payment_qr::svg_of (std::string (4000, 'x')), "");
}

/* --- Interest on what is paid too late -------------------------------- */

namespace
{

/* The periods as "2026-01-01..2026-01-31 31 100000 1000 849". */
std::vector<std::string>
periods_of (const std::string& due, const std::string& until,
          const std::vector<gcse::late::From>& open,
          const std::vector<gcse::late::From>& rates)
{
    std::vector<std::string> all;
    for (const auto& one : gcse::late::interest (due, until, open, rates))
        all.push_back (one.from + ".." + one.to + " " + std::to_string (one.days) +
                       " " + std::to_string (one.amount) + " " +
                       std::to_string (one.rate) + " " + std::to_string (one.interest));
    return all;
}

} // namespace

TEST (LateInterest, is_for_each_day_after_the_due_date)
{
    using Lines = std::vector<std::string>;
    EXPECT_EQ (periods_of ("2026-03-12", "2026-03-12", {{"", 1000'00}}, {{"", 10'00}}),
               Lines {});
    EXPECT_EQ (periods_of ("2026-03-12", "2026-03-13", {{"", 1000'00}}, {{"", 10'00}}),
               Lines {"2026-03-13..2026-03-13 1 100000 1000 27"});
    /* A whole year is the rate itself, and a leap year a day more. */
    EXPECT_EQ (periods_of ("2025-12-31", "2026-12-31", {{"", 1000'00}}, {{"", 10'00}}),
               Lines {"2026-01-01..2026-12-31 365 100000 1000 10000"});
    EXPECT_EQ (periods_of ("2027-12-31", "2028-12-31", {{"", 1000'00}}, {{"", 10'00}}),
               Lines {"2028-01-01..2028-12-31 366 100000 1000 10027"});
    EXPECT_EQ (periods_of ("2026-03-12", "2026-06-12", {{"", 1000'00}}, {{"", 0}}),
               Lines {});
    /* The same rate for another half year is no other period. */
    EXPECT_EQ (periods_of ("2026-06-03", "2026-07-03", {{"", 1250'00}},
                         {{"2026-01-01", 10'00}, {"2026-07-01", 10'00}}),
               Lines {"2026-06-04..2026-07-03 30 125000 1000 1027"});
}

TEST (LateInterest, changes_with_the_rate_and_with_what_is_paid)
{
    using Lines = std::vector<std::string>;
    std::vector<gcse::late::From> rates {
        {"2025-07-01", 10'00}, {"2026-01-01", 10'00}, {"2026-07-01", 10'50}};
    EXPECT_EQ (periods_of ("2026-06-20", "2026-07-10",
                         {{"", 1000'00}, {"2026-06-26", 400'00}}, rates),
               (Lines {"2026-06-21..2026-06-25 5 100000 1000 137",
                       "2026-06-26..2026-06-30 5 40000 1000 55",
                       "2026-07-01..2026-07-10 10 40000 1050 115"}));
    /* Paid before it was due, and paid in full before the last day. */
    EXPECT_EQ (periods_of ("2026-06-20", "2026-07-10",
                         {{"", 1000'00}, {"2026-06-01", 500'00}, {"2026-06-23", 0}},
                         rates),
               Lines {"2026-06-21..2026-06-22 2 50000 1000 27"});
}

TEST (LateInterest, knows_what_it_does_not_know)
{
    using gcse::late::is_known;
    std::vector<gcse::late::From> rates {{"2026-01-01", 200}, {"2026-07-01", 200}};
    EXPECT_TRUE (is_known ("2026-01-31", "2026-12-31", rates));
    EXPECT_TRUE (is_known ("2025-12-31", "2026-01-01", rates));
    EXPECT_FALSE (is_known ("2025-12-30", "2026-03-01", rates));
    EXPECT_FALSE (is_known ("2026-11-30", "2027-01-01", rates));
    EXPECT_FALSE (is_known ("2026-01-31", "2026-02-28", {}));
}
