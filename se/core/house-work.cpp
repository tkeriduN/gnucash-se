// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file house-work.cpp
 *  @brief ROT and RUT, worked out and written. See house-work.hpp.
 */

#include "house-work.hpp"

#include "invoice-math.hpp"

#include <algorithm>
#include <cctype>
#include <numeric>
#include <tuple>

namespace gcse::house_work
{

namespace
{
constexpr int64_t krona {100};
constexpr const char* name_space {
    "http://xmls.skatteverket.se/se/skatteverket/skattered/begaran/1.1"};

std::string
escaped (const std::string& text)
{
    std::string result;
    for (char c : text)
        switch (c)
        {
        case '&': result += "&amp;"; break;
        case '<': result += "&lt;"; break;
        case '>': result += "&gt;"; break;
        default: result += static_cast<unsigned char> (c) < 0x20 ? ' ' : c;
        }
    return result;
}

/* The first characters of a text, and no half of one. */
std::string
first_of (const std::string& text, size_t most)
{
    size_t at {0};
    for (size_t n {0}; at < text.size () && n < most; ++n)
        do
            ++at;
        while (at < text.size () &&
               (static_cast<unsigned char> (text[at]) & 0xc0) == 0x80);
    return text.substr (0, at);
}

/* "3750.00" is 3750. */
std::string
kronor (const std::string& amount)
{
    auto whole {amount.substr (0, amount.find ('.'))};
    return whole.empty () || whole.starts_with ('-') ? "0" : whole;
}

std::string
digits_of (const std::string& number)
{
    std::string digits;
    std::copy_if (number.begin (), number.end (), std::back_inserter (digits),
                  [] (unsigned char c) { return std::isdigit (c); });
    return digits;
}

class Xml
{
public:
    void open (const char* name)
    {
        indent ();
        m_text += std::string {"<p:"} + name + ">\n";
        ++m_depth;
    }
    void close (const char* name)
    {
        --m_depth;
        indent ();
        m_text += std::string {"</p:"} + name + ">\n";
    }
    void put (const char* name, const std::string& value)
    {
        indent ();
        m_text += std::string {"<p:"} + name + ">" + escaped (value) + "</p:" + name +
            ">\n";
    }
    std::string m_text;

private:
    void indent () { m_text.append (2 * m_depth, ' '); }
    size_t m_depth {1};
};
} // namespace

Sums
add_up (const std::vector<Line>& lines, bool with_vat)
{
    /* The VAT is on the sum of what is alike, as on the invoice. */
    std::map<std::tuple<std::string, std::string, int>, int64_t> alike;
    Sums sums;
    for (const auto& line : lines)
    {
        bool work {line.cost == "labour" || line.cost == "material"};
        alike[{work ? line.cost : "", work ? line.work : "", line.rate}] += line.amount;
        if (line.cost == "labour")
            sums.works[line.work].hours += line.hours;
    }
    for (const auto& [what, net] : alike)
    {
        const auto& [cost, work, rate] {what};
        auto amount {with_vat ? net : net + reckon::part_of (net, rate, 100)};
        if (cost == "labour")
        {
            sums.labour += amount;
            sums.works[work].labour += amount;
        }
        else if (cost == "material")
        {
            sums.material += amount;
            sums.works[work].material += amount;
        }
        else
            sums.other += amount;
    }
    return sums;
}

int64_t
deduction (int64_t labour, int percent)
{
    return labour <= 0 ? 0 : labour * percent / 100 / krona * krona;
}

std::vector<int64_t>
share_out (int64_t amount, const std::vector<int64_t>& weights)
{
    std::vector<int64_t> shares (weights.size ());
    auto all {std::accumulate (weights.begin (), weights.end (), int64_t {0})};
    if (all <= 0)
        return shares;
    /* What has been given out is right at every step, so that nothing is
     * lost or given twice. */
    __int128 so_far {0};
    int64_t given {0};
    for (size_t i {0}; i < weights.size (); ++i)
    {
        so_far += weights[i];
        auto until {static_cast<int64_t> (so_far * (amount / krona) / all) * krona};
        shares[i] = until - given;
        given = until;
    }
    return shares;
}

int64_t
whole_hours (int64_t hundredths)
{
    return hundredths <= 0 ? 0 : (hundredths + 99) / 100;
}

std::string
file_of (const HouseWorkClaim& claim)
{
    Xml xml;
    xml.put ("NamnPaBegaran", first_of (claim.name, 16));
    xml.put ("TypAvBegaran", claim.kind == "rot" ? "ROT" : "RUT");
    xml.put ("Utforare", digits_of (claim.seller));
    for (const auto& one : claim.cases)
    {
        xml.open ("Arende");
        xml.put ("FakturaNr", first_of (one.number, 20));
        xml.put ("Kopare", digits_of (one.personal_number));
        if (claim.kind == "rot")
        {
            xml.open ("Fastighet");
            if (one.association.empty ())
                xml.put ("Fastighetsbeteckning", first_of (one.property, 40));
            else
            {
                xml.put ("LagenhetsNr", first_of (one.apartment, 25));
                xml.put ("BrfOrgNr", digits_of (one.association));
            }
            xml.close ("Fastighet");
        }
        for (const auto& work : one.works)
        {
            xml.open ("UtfortArbete");
            xml.put ("TypAvUtfortArbete", work.work);
            if (work.hours)
            {
                xml.put ("AntalTimmar", std::to_string (*work.hours));
                xml.put ("Kostnad", kronor (work.material));
            }
            xml.close ("UtfortArbete");
        }
        if (!one.other.empty ())
            xml.put ("OvrigKostnad", kronor (one.other));
        xml.put ("Betalningsdatum", one.paid_on);
        xml.put ("Arbetskostnad", kronor (one.labour));
        xml.put ("BetaltBelopp", kronor (one.paid));
        xml.put ("BegartBelopp", kronor (one.amount));
        xml.put ("Underentreprenor", one.subcontractor ? "true" : "false");
        xml.put ("Bemanningsforetag", one.staffing ? "true" : "false");
        xml.close ("Arende");
    }
    return std::string {"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<p:Begaran "
                        "xmlns:p=\""} +
        name_space + "\">\n" + xml.m_text + "</p:Begaran>\n";
}

} // namespace gcse::house_work
