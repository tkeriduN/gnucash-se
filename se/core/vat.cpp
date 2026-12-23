// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "vat.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace gcse::vat
{

namespace
{

/* The elements and their order are those of Skatteverket's page on the
 * file, the titles those of the form. */
constexpr std::array all_boxes {
    Box {"05", "ForsMomsEjAnnan", "sales", false,
         "Momspliktig försäljning som inte ingår i ruta 06, 07 eller 08",
         "Taxable sales not included in box 06, 07 or 08"},
    Box {"06", "UttagMoms", "sales", false, "Momspliktiga uttag",
         "Taxable withdrawals"},
    Box {"07", "UlagMargbesk", "sales", false,
         "Beskattningsunderlag vid vinstmarginalbeskattning",
         "Taxable amount under the margin scheme"},
    Box {"08", "HyrinkomstFriv", "sales", false,
         "Hyresinkomster vid frivillig beskattning",
         "Rental income with voluntary taxation"},
    Box {"10", "MomsUtgHog", "output", false, "Utgående moms 25 %",
         "Output VAT 25%"},
    Box {"11", "MomsUtgMedel", "output", false, "Utgående moms 12 %",
         "Output VAT 12%"},
    Box {"12", "MomsUtgLag", "output", false, "Utgående moms 6 %",
         "Output VAT 6%"},
    Box {"20", "InkopVaruAnnatEg", "purchases", true,
         "Inköp av varor från ett annat EU-land",
         "Purchases of goods from another EU country"},
    Box {"21", "InkopTjanstAnnatEg", "purchases", true,
         "Inköp av tjänster från ett annat EU-land enligt huvudregeln",
         "Purchases of services from another EU country under the main rule"},
    Box {"22", "InkopTjanstUtomEg", "purchases", true,
         "Inköp av tjänster från ett land utanför EU",
         "Purchases of services from a country outside the EU"},
    Box {"23", "InkopVaruSverige", "purchases", true,
         "Inköp av varor i Sverige som köparen är betalningsskyldig för",
         "Purchases of goods in Sweden for which the purchaser is liable"},
    Box {"24", "InkopTjanstSverige", "purchases", true,
         "Övriga inköp av tjänster som köparen är betalningsskyldig för",
         "Other purchases of services for which the purchaser is liable"},
    Box {"30", "MomsInkopUtgHog", "purchases-output", false,
         "Utgående moms 25 % på inköp", "Output VAT 25% on purchases"},
    Box {"31", "MomsInkopUtgMedel", "purchases-output", false,
         "Utgående moms 12 % på inköp", "Output VAT 12% on purchases"},
    Box {"32", "MomsInkopUtgLag", "purchases-output", false,
         "Utgående moms 6 % på inköp", "Output VAT 6% on purchases"},
    Box {"35", "ForsVaruAnnatEg", "exempt", false,
         "Försäljning av varor till ett annat EU-land",
         "Sales of goods to another EU country"},
    Box {"36", "ForsVaruUtomEg", "exempt", false,
         "Försäljning av varor utanför EU", "Sales of goods outside the EU"},
    Box {"37", "InkopVaruMellan3p", "exempt", true,
         "Mellanmans inköp av varor vid trepartshandel",
         "An intermediary's purchases of goods in triangular trade"},
    Box {"38", "ForsVaruMellan3p", "exempt", false,
         "Mellanmans försäljning av varor vid trepartshandel",
         "An intermediary's sales of goods in triangular trade"},
    Box {"39", "ForsTjSkskAnnatEg", "exempt", false,
         "Försäljning av tjänster till en beskattningsbar person i ett annat "
         "EU-land enligt huvudregeln",
         "Sales of services to a taxable person in another EU country under "
         "the main rule"},
    Box {"40", "ForsTjOvrUtomEg", "exempt", false,
         "Övrig försäljning av tjänster som tillhandahålls utanför Sverige",
         "Other sales of services supplied outside Sweden"},
    Box {"41", "ForsKopareSkskSverige", "exempt", false,
         "Försäljning när köparen är betalningsskyldig i Sverige",
         "Sales for which the purchaser is liable in Sweden"},
    Box {"42", "ForsOvrigt", "exempt", false, "Övrig försäljning med mera",
         "Other sales and so on"},
    Box {"50", "MomsUlagImport", "import", true,
         "Beskattningsunderlag vid import", "Taxable amount on import"},
    Box {"60", "MomsImportUtgHog", "import-output", false,
         "Utgående moms 25 % på import", "Output VAT 25% on import"},
    Box {"61", "MomsImportUtgMedel", "import-output", false,
         "Utgående moms 12 % på import", "Output VAT 12% on import"},
    Box {"62", "MomsImportUtgLag", "import-output", false,
         "Utgående moms 6 % på import", "Output VAT 6% on import"},
    Box {"48", "MomsIngAvdr", "input", true, "Ingående moms att dra av",
         "Input VAT to deduct"},
    Box {"49", "MomsBetala", "total", false,
         "Moms att betala eller få tillbaka", "VAT to pay or be refunded"},
};

} // namespace

std::span<const Box>
boxes ()
{
    return all_boxes;
}

const Box*
find_box (std::string_view number)
{
    auto found {std::find_if (all_boxes.begin (), all_boxes.end (),
                              [number] (const Box& box)
                              { return box.number == number; })};
    return found == all_boxes.end () ? nullptr : &*found;
}

bool
is_account_box (std::string_view number)
{
    return number != "49" && find_box (number);
}

bool
is_tax_box (std::string_view number)
{
    auto box {find_box (number)};
    return box && (box->section == "input" || box->section.ends_with ("output"));
}

/* --- Periods ---------------------------------------------------------- */

namespace chrono = std::chrono;

std::optional<Date>
parse_date (std::string_view text)
{
    if (text.size () != 10 || text[4] != '-' || text[7] != '-')
        return std::nullopt;
    auto number {[&text] (size_t from, size_t length) -> int
                 {
                     int value {0};
                     auto begin {text.data () + from};
                     auto read {std::from_chars (begin, begin + length, value)};
                     return read.ec == std::errc {} &&
                         read.ptr == begin + length ? value : -1;
                 }};
    auto year {number (0, 4)}, month {number (5, 2)}, day {number (8, 2)};
    if (year < 1 || month < 1 || day < 1)
        return std::nullopt;
    Date date {chrono::year {year}, chrono::month {static_cast<unsigned> (month)},
               chrono::day {static_cast<unsigned> (day)}};
    return date.ok () ? std::optional {date} : std::nullopt;
}

std::string
format_date (const Date& date)
{
    char buffer[24];
    std::snprintf (buffer, sizeof buffer, "%04d-%02u-%02u",
                   static_cast<int> (date.year ()),
                   static_cast<unsigned> (date.month ()),
                   static_cast<unsigned> (date.day ()));
    return buffer;
}

std::string
Period::key () const
{
    char buffer[24];
    std::snprintf (buffer, sizeof buffer, "%04d%02u",
                   static_cast<int> (end.year ()),
                   static_cast<unsigned> (end.month ()));
    return buffer;
}

static Period
months (chrono::year_month first, chrono::year_month last)
{
    return {first / chrono::day {1}, Date {last / chrono::last}};
}

Period
month_of (const Date& day)
{
    auto month {day.year () / day.month ()};
    return months (month, month);
}

Period
quarter_of (const Date& day)
{
    auto before {(static_cast<unsigned> (day.month ()) - 1) % 3};
    auto first {day.year () / day.month () - chrono::months {before}};
    return months (first, first + chrono::months {2});
}

Date
day_after (const Date& day)
{
    return chrono::sys_days {day} + chrono::days {1};
}

Date
day_before (const Date& day)
{
    return chrono::sys_days {day} - chrono::days {1};
}

std::optional<Date>
due_date (std::string_view kind, const Date& period_end, bool above_40_million)
{
    auto month {period_end.year () / period_end.month ()};
    if (kind == "month" && above_40_million)
    {
        auto due {month + chrono::months {1}};
        return Date {due / chrono::day {due.month () == chrono::December ? 27u
                                                                        : 26u}};
    }
    if (kind != "month" && kind != "quarter")
        return std::nullopt;
    /* The 12th of the second month after the period, but the 17th in the
     * months of holidays. */
    auto due {month + chrono::months {2}};
    bool later {due.month () == chrono::January || due.month () == chrono::August};
    return Date {due / chrono::day {later ? 17u : 12u}};
}

/* --- Amounts and checks ----------------------------------------------- */

int64_t
whole (int64_t units, int fraction)
{
    return units / fraction; /* Towards zero. */
}

static int64_t
sum (const Amounts& amounts, std::initializer_list<std::string_view> numbers)
{
    int64_t total {0};
    for (auto number : numbers)
        if (auto found {amounts.find (number)}; found != amounts.end ())
            total += found->second;
    return total;
}

static bool
any (const Amounts& amounts, std::initializer_list<std::string_view> numbers)
{
    return std::any_of (numbers.begin (), numbers.end (), [&] (auto number)
                        {
                            auto found {amounts.find (number)};
                            return found != amounts.end () && found->second != 0;
                        });
}

int64_t
to_pay (const Amounts& amounts)
{
    return sum (amounts, {"10", "11", "12", "30", "31", "32", "60", "61", "62"}) -
        sum (amounts, {"48"});
}

std::vector<Finding>
check (const Amounts& amounts)
{
    std::vector<Finding> found;
    auto stop {[&found] (const char* id) { found.push_back ({id, true}); }};
    auto warn {[&found] (const char* id) { found.push_back ({id, false}); }};

    /* Each part of the form with taxable amounts, and the one with the tax
     * on them: neither is there without the other, and the tax is neither
     * more than it is on, nor far from the rates there are. */
    struct Part
    {
        std::initializer_list<std::string_view> base;
        std::initializer_list<std::string_view> tax;
        const char* no_tax;
        const char* no_base;
        const char* tax_above_base;
        const char* tax_low;
        const char* tax_high;
    };
    const Part parts[] {
        {{"05", "06", "07", "08"}, {"10", "11", "12"},
         "FK001", "FK002", "RK002", nullptr, nullptr},
        {{"20", "21", "22", "23", "24"}, {"30", "31", "32"},
         "FK003", "FK004", "RK003", "RK004", "RK005"},
        {{"50"}, {"60", "61", "62"},
         "FK005", "FK006", "RK006", "RK007", "RK008"}};
    for (const auto& part : parts)
    {
        bool base_there {any (amounts, part.base)};
        bool tax_there {any (amounts, part.tax)};
        if (base_there && !tax_there)
            stop (part.no_tax);
        if (tax_there && !base_there)
            stop (part.no_base);
        if (!base_there || !tax_there)
            continue; /* Said already; the rest would say it again. */
        auto base {static_cast<double> (sum (amounts, part.base))};
        auto tax {static_cast<double> (sum (amounts, part.tax))};
        /* More was taken back than sold or bought: compare as if it were
         * the other way round. */
        if (base < 0)
        {
            base = -base;
            tax = -tax;
        }
        if (tax > base)
            warn (part.tax_above_base);
        if (part.tax_low && tax < 0.05 * base)
            warn (part.tax_low);
        if (part.tax_high && tax > 0.30 * base)
            warn (part.tax_high);
    }

    auto expected {
        static_cast<double> (sum (amounts, {"10", "30", "60"})) / 0.25 +
        static_cast<double> (sum (amounts, {"11", "31", "61"})) / 0.12 +
        static_cast<double> (sum (amounts, {"12", "32", "62"})) / 0.06};
    auto given {static_cast<double> (
        sum (amounts, {"05", "06", "07", "08", "20", "21", "22", "23", "24",
                       "50"}))};
    if (std::abs (expected - given) > 4000.0)
        warn ("RK009");
    constexpr int64_t milliard {1'000'000'000};
    auto large {[] (int64_t amount)
                { return amount > milliard || amount < -milliard; }};
    if (large (to_pay (amounts)) ||
        std::any_of (amounts.begin (), amounts.end (), [&large] (const auto& one)
                     { return large (one.second); }))
        warn ("RK011");
    return found;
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
        {"FK001",
         "Det finns försäljning i ruta 05–08 men ingen utgående moms i ruta "
         "10–12.",
         "There are sales in boxes 05-08 but no output VAT in boxes 10-12."},
        {"FK002",
         "Det finns utgående moms i ruta 10–12 men ingen försäljning i ruta "
         "05–08.",
         "There is output VAT in boxes 10-12 but no sales in boxes 05-08."},
        {"FK003",
         "Det finns inköp i ruta 20–24 men ingen utgående moms i ruta 30–32.",
         "There are purchases in boxes 20-24 but no output VAT in boxes 30-32."},
        {"FK004",
         "Det finns utgående moms i ruta 30–32 men inga inköp i ruta 20–24.",
         "There is output VAT in boxes 30-32 but no purchases in boxes 20-24."},
        {"FK005",
         "Det finns import i ruta 50 men ingen utgående moms i ruta 60–62.",
         "There is import in box 50 but no output VAT in boxes 60-62."},
        {"FK006",
         "Det finns utgående moms i ruta 60–62 men ingen import i ruta 50.",
         "There is output VAT in boxes 60-62 but no import in box 50."},
        {"RK002",
         "Momsen i ruta 10–12 är större än försäljningen i ruta 05–08.",
         "The VAT in boxes 10-12 is more than the sales in boxes 05-08."},
        {"RK003",
         "Momsen i ruta 30–32 är större än inköpen i ruta 20–24.",
         "The VAT in boxes 30-32 is more than the purchases in boxes 20-24."},
        {"RK004",
         "Momsen i ruta 30–32 är mindre än 5 % av inköpen i ruta 20–24.",
         "The VAT in boxes 30-32 is less than 5% of the purchases in boxes "
         "20-24."},
        {"RK005",
         "Momsen i ruta 30–32 är mer än 30 % av inköpen i ruta 20–24.",
         "The VAT in boxes 30-32 is more than 30% of the purchases in boxes "
         "20-24."},
        {"RK006", "Momsen i ruta 60–62 är större än importen i ruta 50.",
         "The VAT in boxes 60-62 is more than the import in box 50."},
        {"RK007", "Momsen i ruta 60–62 är mindre än 5 % av importen i ruta 50.",
         "The VAT in boxes 60-62 is less than 5% of the import in box 50."},
        {"RK008", "Momsen i ruta 60–62 är mer än 30 % av importen i ruta 50.",
         "The VAT in boxes 60-62 is more than 30% of the import in box 50."},
        {"RK009",
         "Den utgående momsen stämmer inte med underlagen och momssatserna.",
         "The output VAT does not agree with the taxable amounts and the "
         "rates."},
        {"RK011", "Ett belopp är större än en miljard kronor.",
         "An amount is more than a thousand million kronor."},
        {"tax-without-box",
         "Det finns belopp på momskonton som inte har någon momsruta.",
         "There are amounts on accounts for VAT that have no box."},
        {"sales-without-box",
         "Det finns försäljning på konton som inte har någon momsruta.",
         "There are sales on accounts that have no box."},
        {"preliminary",
         "Det finns verifikationer i perioden som inte är bokförda.",
         "There are vouchers in the period that are not posted."},
        {"earlier-not-reported",
         "Det finns tidigare perioder som inte är redovisade.",
         "There are earlier periods that have not been reported."},
        {"cash-closing-due",
         "Årets obetalda fakturor är inte bokförda.",
         "The invoices that were not paid at the end of the year have not been "
         "entered."}};
    for (const auto& text : texts)
        if (text.id == id)
            return language == "en" ? text.en : text.sv;
    return {};
}

/* --- The file --------------------------------------------------------- */

std::optional<std::string>
organisation_number (std::string_view text)
{
    std::string digits;
    for (auto c : text)
        if (c >= '0' && c <= '9')
            digits += c;
        else if (c != '-' && c != ' ' && c != '+')
            return std::nullopt;
    if (digits.size () == 12)
        digits.erase (0, 2);
    if (digits.size () != 10)
        return std::nullopt;
    return digits.substr (0, 6) + "-" + digits.substr (6);
}

std::string
file (const std::string& number, const std::string& period_key,
      const Amounts& amounts)
{
    std::string result {"<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?>\n"
                        "<eSKDUpload Version=\"6.0\">\n"};
    auto element {[&result] (std::string_view name, const std::string& value)
                  {
                      result += "<";
                      result += name;
                      result += ">" + value + "</";
                      result += name;
                      result += ">\n";
                  }};
    element ("OrgNr", number);
    result += "<Moms>\n";
    element ("Period", period_key);
    for (const auto& box : all_boxes)
    {
        if (box.number == "49")
            element (box.element, std::to_string (to_pay (amounts)));
        else if (auto found {amounts.find (box.number)};
                 found != amounts.end () && found->second != 0)
            element (box.element, std::to_string (found->second));
    }
    result += "</Moms>\n</eSKDUpload>\n";
    return result;
}

} // namespace gcse::vat
