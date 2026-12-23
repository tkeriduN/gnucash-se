// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-house-work.cpp
 *  @brief What ROT and RUT come to, and the file for the Swedish Tax Agency,
 *  without the books.
 *
 *  The schema of the agency is not kept here. With GCSE_HOUSE_WORK_FILES set
 *  to a directory the files are written there, to be checked with a copy of it:
 *  xmllint --noout --schema Begaran.xsd *.xml
 */

#include <house-work.hpp>

#include <gtest/gtest.h>

#include <cstdlib>
#include <fstream>
#include <numeric>
#include <random>

using namespace gcse;
using house_work::Line;

namespace
{

HouseWorkClaim
example (const std::string& kind)
{
    HouseWorkClaim claim;
    claim.kind = kind;
    claim.year = 2027;
    claim.name = kind == "rot" ? "ROT 2027-01-20" : "RUT 2027-01-20";
    claim.seller = "556000-0175";
    ClaimCase one;
    one.number = "F-001";
    one.personal_number = "811218-9876";
    one.paid_on = "2027-01-02";
    one.other = "250.00";
    one.labour = "10000.00";
    one.paid = "7000.00";
    one.amount = "3000.00";
    if (kind == "rot")
    {
        one.property = "NYBY 1:1 <A&B>";
        one.works = {{"BYGG", 12, "1000.00"}, {"EL", 3, "0.00"}};
    }
    else
        one.works = {{"STADNING", 12, "0.00"}};
    claim.cases.push_back (one);
    one.personal_number = "640823-3234";
    one.subcontractor = true;
    if (kind == "rot")
    {
        one.property.clear ();
        one.association = "556000-0175";
        one.apartment = "1102";
    }
    else
    {
        one.works = {{"TVATT_VID_TVATTINRATTNING", std::nullopt, ""}};
        one.other.clear ();
        one.staffing = true;
    }
    claim.cases.push_back (one);
    return claim;
}

void
keep (const std::string& name, const std::string& file)
{
    if (auto directory {std::getenv ("GCSE_HOUSE_WORK_FILES")})
        std::ofstream {std::string {directory} + "/" + name + ".xml"} << file;
}

} // namespace

TEST (HouseWork, adds_up_with_vat)
{
    std::vector<Line> lines {
        {"labour", "BYGG", 800, 25, 400'000}, {"labour", "BYGG", 150, 25, 75'033},
        {"labour", "EL", 200, 25, 120'000}, {"material", "BYGG", 0, 25, 100'000},
        {"", "", 0, 6, 10'000}, {"other", "", 0, 25, 20'000}};
    auto without {house_work::add_up (lines, false)};
    EXPECT_EQ (without.works.at ("BYGG").hours, 950);
    EXPECT_EQ (without.works.at ("BYGG").labour, 593'791); /* 4 750.33 and 25 % */
    EXPECT_EQ (without.works.at ("BYGG").material, 125'000);
    EXPECT_EQ (without.works.at ("EL").labour, 150'000);
    EXPECT_EQ (without.labour, 743'791);
    EXPECT_EQ (without.material, 125'000);
    EXPECT_EQ (without.other, 10'600 + 25'000);
    auto with {house_work::add_up (lines, true)};
    EXPECT_EQ (with.labour, 595'033);
    EXPECT_EQ (with.other, 30'000);
}

TEST (HouseWork, is_taken_off_in_whole_kronor)
{
    EXPECT_EQ (house_work::deduction (743'791, 30), 223'100);
    EXPECT_EQ (house_work::deduction (1'000'000, 50), 500'000);
    EXPECT_EQ (house_work::deduction (333, 30), 0);
    EXPECT_EQ (house_work::deduction (-1'000'000, 30), 0);
    EXPECT_EQ (house_work::whole_hours (0), 0);
    EXPECT_EQ (house_work::whole_hours (1), 1);
    EXPECT_EQ (house_work::whole_hours (1200), 12);
    EXPECT_EQ (house_work::whole_hours (1225), 13);
}

TEST (HouseWork, is_shared_out_to_the_krona)
{
    using Shares = std::vector<int64_t>;
    EXPECT_EQ (house_work::share_out (100'100, {1, 1}), (Shares {50'000, 50'100}));
    EXPECT_EQ (house_work::share_out (100'100, {1, 0, 1}), (Shares {50'000, 0, 50'100}));
    EXPECT_EQ (house_work::share_out (100'100, {0, 0}), (Shares {0, 0}));
    EXPECT_EQ (house_work::share_out (100'100, {}), Shares {});
    std::mt19937 random {20261223};
    for (int round {0}; round < 2'000; ++round)
    {
        Shares weights (1 + random () % 5);
        for (auto& one : weights)
            one = static_cast<int64_t> (random () % 40'000) * 100;
        auto all {std::accumulate (weights.begin (), weights.end (), int64_t {0})};
        auto amount {all ? static_cast<int64_t> (random () % (all / 100 + 1)) * 100 : 0};
        auto shares {house_work::share_out (amount, weights)};
        EXPECT_EQ (std::accumulate (shares.begin (), shares.end (), int64_t {0}),
                   amount);
        for (size_t i {0}; i < shares.size (); ++i)
        {
            EXPECT_EQ (shares[i] % 100, 0);
            EXPECT_GE (shares[i], 0);
            EXPECT_LE (shares[i], weights[i] + 100);
        }
    }
}

TEST (HouseWork, file_for_rot)
{
    auto file {house_work::file_of (example ("rot"))};
    EXPECT_EQ (file, R"(<?xml version="1.0" encoding="UTF-8"?>
<p:Begaran xmlns:p="http://xmls.skatteverket.se/se/skatteverket/skattered/begaran/1.1">
  <p:NamnPaBegaran>ROT 2027-01-20</p:NamnPaBegaran>
  <p:TypAvBegaran>ROT</p:TypAvBegaran>
  <p:Utforare>5560000175</p:Utforare>
  <p:Arende>
    <p:FakturaNr>F-001</p:FakturaNr>
    <p:Kopare>8112189876</p:Kopare>
    <p:Fastighet>
      <p:Fastighetsbeteckning>NYBY 1:1 &lt;A&amp;B&gt;</p:Fastighetsbeteckning>
    </p:Fastighet>
    <p:UtfortArbete>
      <p:TypAvUtfortArbete>BYGG</p:TypAvUtfortArbete>
      <p:AntalTimmar>12</p:AntalTimmar>
      <p:Kostnad>1000</p:Kostnad>
    </p:UtfortArbete>
    <p:UtfortArbete>
      <p:TypAvUtfortArbete>EL</p:TypAvUtfortArbete>
      <p:AntalTimmar>3</p:AntalTimmar>
      <p:Kostnad>0</p:Kostnad>
    </p:UtfortArbete>
    <p:OvrigKostnad>250</p:OvrigKostnad>
    <p:Betalningsdatum>2027-01-02</p:Betalningsdatum>
    <p:Arbetskostnad>10000</p:Arbetskostnad>
    <p:BetaltBelopp>7000</p:BetaltBelopp>
    <p:BegartBelopp>3000</p:BegartBelopp>
    <p:Underentreprenor>false</p:Underentreprenor>
    <p:Bemanningsforetag>false</p:Bemanningsforetag>
  </p:Arende>
  <p:Arende>
    <p:FakturaNr>F-001</p:FakturaNr>
    <p:Kopare>6408233234</p:Kopare>
    <p:Fastighet>
      <p:LagenhetsNr>1102</p:LagenhetsNr>
      <p:BrfOrgNr>5560000175</p:BrfOrgNr>
    </p:Fastighet>
    <p:UtfortArbete>
      <p:TypAvUtfortArbete>BYGG</p:TypAvUtfortArbete>
      <p:AntalTimmar>12</p:AntalTimmar>
      <p:Kostnad>1000</p:Kostnad>
    </p:UtfortArbete>
    <p:UtfortArbete>
      <p:TypAvUtfortArbete>EL</p:TypAvUtfortArbete>
      <p:AntalTimmar>3</p:AntalTimmar>
      <p:Kostnad>0</p:Kostnad>
    </p:UtfortArbete>
    <p:OvrigKostnad>250</p:OvrigKostnad>
    <p:Betalningsdatum>2027-01-02</p:Betalningsdatum>
    <p:Arbetskostnad>10000</p:Arbetskostnad>
    <p:BetaltBelopp>7000</p:BetaltBelopp>
    <p:BegartBelopp>3000</p:BegartBelopp>
    <p:Underentreprenor>true</p:Underentreprenor>
    <p:Bemanningsforetag>false</p:Bemanningsforetag>
  </p:Arende>
</p:Begaran>
)");
    keep ("rot", file);
}

TEST (HouseWork, file_for_rut)
{
    auto claim {example ("rut")};
    auto file {house_work::file_of (claim)};
    EXPECT_EQ (file.find ("Fastighet>"), std::string::npos);
    /* At a flat rate there are no hours, no material and nothing else. */
    auto flat {file.substr (file.find ("TVATT_VID_TVATTINRATTNING"))};
    EXPECT_EQ (flat.find ("AntalTimmar"), std::string::npos);
    EXPECT_EQ (flat.find ("Kostnad>"), std::string::npos);
    EXPECT_EQ (flat.find ("OvrigKostnad"), std::string::npos);
    EXPECT_NE (flat.find ("<p:Bemanningsforetag>true</p:Bemanningsforetag>"),
               std::string::npos);
    keep ("rut", file);
}

TEST (HouseWork, file_with_long_texts)
{
    auto claim {example ("rot")};
    claim.name = "Åtta och åtta är sexton";
    claim.cases[0].number = std::string (30, '7');
    claim.cases[0].property = "ÖSTERMALMS STORA GÅRDSBEBYGGELSE NORRA DELEN 11:1105";
    claim.cases[1].apartment = std::string (30, '1');
    auto file {house_work::file_of (claim)};
    EXPECT_NE (file.find ("<p:NamnPaBegaran>Åtta och åtta är</p:NamnPaBegaran>"),
               std::string::npos);
    EXPECT_NE (file.find ("ÖSTERMALMS STORA GÅRDSBEBYGGELSE NORRA D<"),
               std::string::npos);
    keep ("long", file);
}
