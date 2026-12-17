// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "vat.hpp"

#include <algorithm>
#include <array>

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

} // namespace gcse::vat
