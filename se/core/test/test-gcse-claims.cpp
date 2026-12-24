// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-claims.cpp
 *  @brief ROT and RUT through gcse::Invoicing: what the customer does not pay,
 *  what is asked for of the tax agency, and what it decides. How the file is
 *  written is in test-gcse-house-work.cpp.
 */

#include "invoicing-fixture.hpp"

#include <algorithm>
#include <random>
#include <regex>

class HouseWorkTest : public InvoiceTest
{
protected:
    void SetUp () override
    {
        ASSERT_NO_FATAL_FAILURE (InvoiceTest::SetUp ());
        add_account ("1513", "Kundfordringar, delad faktura", "receivable");
        add_account ("6351", "Kundförluster", "expense");
        PartyContent anna;
        anna.name = "Anna Berg";
        anna.person = true;
        anna.organisation_number = "811218-9876";
        anna.address = {"Villagatan 3", "333 33", "Växjö", ""};
        m_anna = *invoicing ().create_party (PartyKind::Customer, anna);
    }

    /* Ten hours of building at 1 000 and material for 2 000, with VAT 15 000:
     * 30 % of 12 500 is 3 750, and the customer pays 11 250. */
    InvoiceContent rot () const
    {
        InvoiceContent made;
        made.customer = m_anna.id;
        made.date = "2026-02-10";
        made.house_work = HouseWork {.kind = "rot", .property = " NYBY 1:1 "};
        made.lines = {{.text = "Nytt golv", .quantity = "10", .unit = "tim",
                       .price = "1000", .vat = "25", .cost = "labour", .work = "BYGG"},
                      {.text = "Trall", .quantity = "1", .price = "2000", .vat = "25",
                       .cost = "material", .work = "BYGG"}};
        return made;
    }

    Result<Payment> pay (NewPayment payment)
    {
        if (payment.date.empty ())
            payment.date = "2026-03-01";
        return invoicing ().create_payment (payment);
    }

    Result<HouseWorkClaim> claim (const std::vector<std::string>& ids,
                                  const std::string& kind = "rot", int year = 2026)
    {
        NewHouseWorkClaim wanted {kind, year, "", {}};
        for (const auto& id : ids)
            wanted.invoices.push_back ({id, false, false});
        return invoicing ().create_claim (wanted);
    }

    std::string open (const std::string& id)
    {
        return invoicing ().invoice (id)->open;
    }

    /* "deduction credited claimed received refused open" */
    std::string status (const std::string& id)
    {
        auto now {*invoicing ().invoice (id)->house_work_status};
        return now.deduction + " " + now.credited + " " + now.claimed + " " +
            now.received + " " + now.refused + " " + now.open;
    }

    /* "F-001 rot 2026 3750.00, ..." */
    std::string claimable ()
    {
        std::string all;
        for (const auto& one : invoicing ().claimable ()->invoices)
            all += (all.empty () ? "" : ", ") + one.number + " " + one.kind + " " +
                std::to_string (one.year) + " " + one.amount;
        return all;
    }

    void expect_agreement (const std::string& date = "2027-12-31")
    {
        auto report {invoicing ().receivables (date, "")};
        ASSERT_TRUE (report.has_value ()) << where (report);
        EXPECT_EQ (report->difference, "0.00") << report->total << " " << report->ledger;
    }

    Party m_anna;
};

TEST_P (HouseWorkTest, the_customer_pays_a_part_and_the_agency_the_rest)
{
    auto invoice {issued (rot ())};
    ASSERT_TRUE (invoice.has_value ()) << where (invoice);
    EXPECT_EQ (invoice->worked_out.amounts.total, "15000.00");
    ASSERT_TRUE (invoice->worked_out.amounts.house_work.has_value ());
    const auto& amounts {*invoice->worked_out.amounts.house_work};
    EXPECT_EQ (amounts.percent, 30);
    EXPECT_EQ (amounts.labour, "12500.00");
    EXPECT_EQ (amounts.material, "2500.00");
    EXPECT_EQ (amounts.other, "0.00");
    EXPECT_EQ (amounts.deduction, "3750.00");
    EXPECT_EQ (amounts.to_pay, "11250.00");
    ASSERT_EQ (amounts.works.size (), 1u);
    EXPECT_EQ (amounts.works[0].title, "Bygg");
    EXPECT_EQ (amounts.works[0].hours, "10");
    ASSERT_EQ (invoice->house_work->buyers.size (), 1u);
    EXPECT_EQ (invoice->house_work->buyers[0].name, "Anna Berg");
    EXPECT_EQ (invoice->house_work->buyers[0].personal_number, "811218-9876");
    EXPECT_EQ (invoice->house_work->property, "NYBY 1:1");
    EXPECT_EQ (invoice->lines[0].hours, "10");
    EXPECT_EQ (invoice->open, "11250.00");
    EXPECT_EQ (posting (invoice->voucher),
               "1510 11250.00, 1513 3750.00, 2611 -3000.00, 3001 -12000.00");
    EXPECT_EQ (status (invoice->id), "3750.00 0.00 0.00 0.00 0.00 3750.00");
    auto row {invoicing ().invoices ({})->items[0]};
    EXPECT_EQ (row.to_pay, "11250.00");
    auto report {*invoicing ().receivables ("2026-02-28", "")};
    ASSERT_EQ (report.parties.size (), 2u);
    EXPECT_EQ (report.parties[1].name, "Skatteverket");
    EXPECT_EQ (report.parties[1].id, "");
    EXPECT_EQ (report.parties[1].value, "3750.00");
    EXPECT_EQ (report.difference, "0.00");

    /* Nothing is asked for before the customer has paid. */
    EXPECT_EQ (claimable (), "");
    EXPECT_EQ (where (claim ({invoice->id})),
               "house-work.not-claimable@invoices[0].invoice");
    auto paid {pay ({.parts = {{invoice->id, ""}}})};
    ASSERT_TRUE (paid.has_value ()) << where (paid);
    EXPECT_EQ (paid->amount, "11250.00");
    EXPECT_EQ (claimable (), "F-001 rot 2026 3750.00");
    EXPECT_EQ (where (claim ({invoice->id}, "rut")),
               "house-work.not-claimable@invoices[0].invoice");
    EXPECT_EQ (where (claim ({invoice->id}, "rot", 2027)),
               "house-work.not-claimable@invoices[0].invoice");
    EXPECT_EQ (where (claim ({invoice->id, invoice->id})),
               "house-work.not-claimable@invoices[1].invoice");
    EXPECT_EQ (where (claim ({})), "house-work.no-invoices@invoices");
    EXPECT_EQ (where (claim ({invoice->id}, "grön")), "request.invalid@kind");

    auto made {claim ({invoice->id})};
    ASSERT_TRUE (made.has_value ()) << where (made);
    EXPECT_EQ (made->name.substr (0, 4), "ROT ");
    EXPECT_EQ (made->seller, "556000-0175");
    EXPECT_EQ (made->state, "made");
    ASSERT_EQ (made->cases.size (), 1u);
    const auto& one {made->cases[0]};
    EXPECT_EQ (one.paid_on, "2026-03-01");
    EXPECT_EQ (one.labour, "12500.00");
    EXPECT_EQ (one.paid, "8750.00");
    EXPECT_EQ (one.amount, "3750.00");
    EXPECT_EQ (one.other, "0.00");
    ASSERT_EQ (one.works.size (), 1u);
    EXPECT_EQ (one.works[0].hours, 10);
    EXPECT_EQ (one.works[0].material, "2500.00");
    EXPECT_EQ (claimable (), "");

    /* Taken away, and made again. */
    EXPECT_EQ (where (invoicing ().delete_claim (made->id, "x")), "conflict@");
    ASSERT_TRUE (invoicing ().delete_claim (made->id, made->etag));
    EXPECT_EQ (claimable (), "F-001 rot 2026 3750.00");
    made = claim ({invoice->id});
    ASSERT_TRUE (made.has_value ()) << where (made);
    EXPECT_EQ (status (invoice->id), "3750.00 0.00 3750.00 0.00 0.00 3750.00");

    auto worked {invoicing ().work_out (NewPayment {
        .type = "claim", .date = "2026-04-01", .claim = made->id})};
    ASSERT_TRUE (worked.has_value ()) << where (worked);
    EXPECT_EQ (worked->amount, "3750.00");
    auto decided {pay ({.type = "claim", .date = "2026-04-01", .claim = made->id})};
    ASSERT_TRUE (decided.has_value ()) << where (decided);
    EXPECT_EQ (posting (decided->voucher), "1513 -3750.00, 1930 3750.00");
    EXPECT_EQ (where (pay ({.type = "claim", .claim = made->id})),
               "house-work.claim-decided@claim");
    for (int again {0}; again < 2; ++again)
    {
        auto now {*invoicing ().claim (made->id)};
        EXPECT_EQ (now.state, "decided");
        EXPECT_EQ (now.received, "3750.00");
        EXPECT_EQ (now.payment, decided->id);
        EXPECT_EQ (where (invoicing ().delete_claim (now.id, now.etag)),
                   "house-work.claim-decided@");
        EXPECT_EQ (invoicing ().claims ()->claims.size (), 1u);
        EXPECT_EQ (status (invoice->id), "3750.00 0.00 3750.00 3750.00 0.00 0.00");
        EXPECT_EQ (open (invoice->id), "0.00");
        open_again ();
    }
    expect_agreement ("2026-03-15");
    expect_agreement ();
    expect_sound ();
    /* Whose number it is stands with the invoice, and not in the history. A
     * checksum is left out of what is looked through: it is made of digits
     * too, and now and then has the same four in a row. */
    const std::regex checksum {"[0-9a-f]{64}"};
    for (const auto& event : m_company->history (50, "", true)->items)
    {
        auto said {std::regex_replace (event.text, checksum, "")};
        EXPECT_EQ (said.find ("9876"), std::string::npos) << event.text;
        EXPECT_EQ (said.find ("811218"), std::string::npos) << event.text;
    }
}

TEST_P (HouseWorkTest, what_is_refused_the_customer_owes)
{
    auto invoice {*issued (rot ())};
    ASSERT_TRUE (pay ({.parts = {{invoice.id, ""}}}));
    auto made {*claim ({invoice.id})};
    EXPECT_EQ (where (pay ({.type = "claim", .claim = made.id,
                            .parts = {{invoice.id, "3751"}}})),
               "payment.part-too-large@parts[0].amount");
    EXPECT_EQ (where (pay ({.type = "claim", .claim = made.id,
                            .parts = {{"x", "1"}}})), "invoice.not-found@parts[0].invoice");
    EXPECT_EQ (where (pay ({.type = "claim", .claim = "x"})),
               "house-work.claim-not-found@claim");
    EXPECT_EQ (where (pay ({.type = "claim", .charge = "1", .claim = made.id})),
               "request.invalid@charge");
    EXPECT_EQ (where (pay ({.type = "claim", .amount = "3000", .claim = made.id})),
               "payment.difference@amount");
    auto worked {invoicing ().work_out (NewPayment {
        .type = "claim", .date = "2026-04-01", .claim = made.id,
        .parts = {{invoice.id, "3000"}}})};
    EXPECT_EQ (worked->remarks, std::vector<std::string> {"house-work.refused"});
    auto decided {pay ({.type = "claim", .date = "2026-04-01", .claim = made.id,
                        .parts = {{invoice.id, "3000"}}})};
    ASSERT_TRUE (decided.has_value ()) << where (decided);
    EXPECT_EQ (posting (decided->voucher), "1510 750.00, 1513 -3750.00, 1930 3000.00");
    EXPECT_EQ (open (invoice.id), "750.00");
    EXPECT_EQ (status (invoice.id), "3750.00 0.00 3750.00 3000.00 750.00 0.00");
    expect_agreement ();

    /* Entered wrongly: nothing at all was paid. */
    auto undone {invoicing ().undo_payment (decided->id, {}, decided->etag)};
    ASSERT_TRUE (undone.has_value ()) << where (undone);
    EXPECT_EQ (open (invoice.id), "0.00");
    EXPECT_EQ (invoicing ().claim (made.id)->state, "made");
    decided = pay ({.type = "claim", .date = "2026-04-01", .claim = made.id,
                    .parts = {{invoice.id, "0"}}});
    ASSERT_TRUE (decided.has_value ()) << where (decided);
    EXPECT_EQ (posting (decided->voucher), "1510 3750.00, 1513 -3750.00");
    EXPECT_EQ (invoicing ().claim (made.id)->received, "0.00");
    EXPECT_EQ (open (invoice.id), "3750.00");
    ASSERT_TRUE (pay ({.date = "2026-05-01", .parts = {{invoice.id, ""}}}));
    EXPECT_EQ (claimable (), "");
    open_again ();
    EXPECT_EQ (open (invoice.id), "0.00");
    expect_agreement ();
    expect_sound ();
}

TEST_P (HouseWorkTest, paid_in_two_years_is_asked_for_twice)
{
    auto invoice {*issued (rot ())};
    ASSERT_TRUE (pay ({.date = "2026-12-30", .amount = "4000",
                       .parts = {{invoice.id, ""}}}));
    /* 4 000 of 11 250 is 1 333.33 of 3 750. */
    EXPECT_EQ (claimable (), "F-001 rot 2026 1333.00");
    auto first {*claim ({invoice.id})};
    EXPECT_EQ (first.cases[0].amount, "1333.00");
    EXPECT_EQ (first.cases[0].labour, "4443.00");
    EXPECT_EQ (first.cases[0].paid, "3110.00");
    EXPECT_EQ (first.cases[0].works[0].hours, 4);
    ASSERT_TRUE (pay ({.date = "2027-01-04", .parts = {{invoice.id, ""}}}));
    EXPECT_EQ (claimable (), "F-001 rot 2027 2417.00");
    auto second {claim ({invoice.id}, "rot", 2027)};
    ASSERT_TRUE (second.has_value ()) << where (second);
    EXPECT_EQ (second->cases[0].paid_on, "2027-01-04");
    ASSERT_TRUE (pay ({.type = "claim", .date = "2027-02-01", .claim = second->id}));
    ASSERT_TRUE (pay ({.type = "claim", .date = "2027-02-01", .claim = first.id}));
    EXPECT_EQ (status (invoice.id), "3750.00 0.00 3750.00 3750.00 0.00 0.00");
    expect_agreement ();
    expect_sound ();
}

TEST_P (HouseWorkTest, two_who_share_it)
{
    auto content {rot ()};
    content.house_work->property.clear ();
    content.house_work->association = "556000-0175";
    content.house_work->apartment = "1102";
    content.house_work->buyers = {{"Anna Berg", "19811218-9876", "1000"},
                                  {"Bo Berg", "640823-3234", ""}};
    auto invoice {issued (content)};
    ASSERT_TRUE (invoice.has_value ()) << where (invoice);
    EXPECT_EQ (invoice->worked_out.amounts.house_work->shares,
               (std::vector<std::string> {"1000.00", "2750.00"}));
    ASSERT_TRUE (pay ({.parts = {{invoice->id, ""}}}));
    EXPECT_EQ (invoicing ().claimable ()->invoices[0].buyers, 2);
    NewHouseWorkClaim wanted {"rot", 2026, "Februari", {{invoice->id, true, false}}};
    auto made {invoicing ().create_claim (wanted)};
    ASSERT_TRUE (made.has_value ()) << where (made);
    ASSERT_EQ (made->cases.size (), 2u);
    EXPECT_EQ (made->name, "Februari");
    EXPECT_EQ (made->cases[0].amount, "1000.00");
    EXPECT_EQ (made->cases[0].personal_number, "19811218-9876");
    EXPECT_EQ (made->cases[0].labour, "3333.00");
    EXPECT_EQ (made->cases[1].amount, "2750.00");
    EXPECT_EQ (made->cases[1].labour, "9166.00");
    EXPECT_EQ (made->cases[1].apartment, "1102");
    EXPECT_TRUE (made->cases[1].subcontractor);
    EXPECT_EQ (made->amount, "3750.00");
    wanted.name = "Februari och mars";
    EXPECT_EQ (where (invoicing ().create_claim (wanted)),
               "house-work.name-too-long@name");
    expect_sound ();
}

TEST_P (HouseWorkTest, a_credit_note_takes_it_back)
{
    auto invoice {*issued (rot ())};
    ASSERT_TRUE (pay ({.parts = {{invoice.id, ""}}}));
    auto made {*claim ({invoice.id})};
    ASSERT_TRUE (pay ({.type = "claim", .date = "2026-04-01", .claim = made.id}));
    auto half {[&]
               {
                   auto note {invoicing ().credit_invoice (invoice.id)};
                   InvoiceContent content {*note};
                   content.date = "2026-05-01";
                   content.lines[0].quantity = "5";
                   content.lines[1].quantity = "0.5";
                   note = invoicing ().update_invoice (note->id, content, note->etag);
                   EXPECT_TRUE (note.has_value ()) << where (note);
                   return *note;
               }};
    auto first {half ()};
    EXPECT_NE (std::ranges::find (first.worked_out.remarks, "house-work.credited-after-claim"),
               first.worked_out.remarks.end ());
    auto note {invoicing ().issue_invoice (first.id, first.etag)};
    ASSERT_TRUE (note.has_value ()) << where (note);
    EXPECT_EQ (note->worked_out.amounts.house_work->deduction, "1875.00");
    EXPECT_EQ (note->worked_out.amounts.house_work->to_pay, "5625.00");
    EXPECT_EQ (posting (note->voucher),
               "1510 -5625.00, 1513 -1875.00, 2611 1500.00, 3001 6000.00");
    EXPECT_EQ (status (invoice.id), "3750.00 1875.00 3750.00 3750.00 0.00 -1875.00");
    expect_agreement ();
    EXPECT_EQ (where (pay ({.type = "repaid", .parts = {{invoice.id, "3751"}}})),
               "payment.part-too-large@parts[0].amount");
    EXPECT_EQ (where (pay ({.type = "repaid"})), "payment.no-parts@parts");
    auto back {pay ({.type = "repaid", .date = "2026-06-01",
                     .parts = {{invoice.id, "1875"}}})};
    ASSERT_TRUE (back.has_value ()) << where (back);
    EXPECT_EQ (posting (back->voucher), "1513 1875.00, 1930 -1875.00");
    EXPECT_EQ (status (invoice.id), "3750.00 1875.00 3750.00 1875.00 0.00 0.00");
    expect_agreement ();

    /* And the other half: to the krona what there was. */
    auto rest {invoicing ().credit_invoice (invoice.id)};
    ASSERT_TRUE (rest.has_value ()) << where (rest);
    InvoiceContent content {*rest};
    content.date = "2026-06-10";
    rest = invoicing ().update_invoice (rest->id, content, rest->etag);
    rest = invoicing ().issue_invoice (rest->id, rest->etag);
    ASSERT_TRUE (rest.has_value ()) << where (rest);
    EXPECT_EQ (rest->worked_out.amounts.house_work->deduction, "1875.00");
    EXPECT_EQ (status (invoice.id), "3750.00 3750.00 3750.00 1875.00 0.00 -1875.00");
    /* What it got back after a mistake of the customer: more than too much. */
    back = pay ({.type = "repaid", .date = "2026-07-01",
                 .parts = {{invoice.id, "1875"}}});
    ASSERT_TRUE (back.has_value ()) << where (back);
    EXPECT_EQ (status (invoice.id), "3750.00 3750.00 3750.00 0.00 0.00 0.00");
    open_again ();
    expect_agreement ();
    expect_sound ();
}

TEST_P (HouseWorkTest, what_stops_it)
{
    using All = std::vector<std::string>;
    EXPECT_EQ (hindrances (rot ()), All {});
    auto with {[&] (std::function<void (InvoiceContent&)> change)
               {
                   auto made {rot ()};
                   change (made);
                   return hindrances (made);
               }};
    EXPECT_EQ (with ([] (auto& c) { c.house_work->kind = "x"; }),
               All {"request.invalid@house_work.kind"});
    EXPECT_EQ (with ([] (auto& c) { c.date = "2025-12-31"; }),
               All {"house-work.no-rate@date"});
    EXPECT_EQ (with ([&] (auto& c) { c.customer = m_buyer.id; }),
               (All {"house-work.not-person@customer",
                     "house-work.personal-number-missing"
                     "@house_work.buyers[0].personal_number"}));
    EXPECT_EQ (with ([] (auto& c) { c.house_work->property.clear (); }),
               All {"house-work.property-missing@house_work.property"});
    EXPECT_EQ (with ([] (auto& c) { c.house_work->apartment = "1"; }),
               All {"house-work.property-and-flat@house_work.property"});
    EXPECT_EQ (with ([] (auto& c) { c.house_work->property.clear ();
                                    c.house_work->apartment = "1"; }),
               All {"house-work.property-missing@house_work.association"});
    EXPECT_EQ (with ([] (auto& c) { c.house_work->association = "811218-9876"; }),
               All {"house-work.association-invalid@house_work.association"});
    EXPECT_EQ (with ([] (auto& c) { c.lines[0].unit = "st"; }),
               All {"house-work.hours-missing@lines[0].hours"});
    EXPECT_EQ (with ([] (auto& c) { c.lines[1].work.clear (); }),
               All {"house-work.work-missing@lines[1].work"});
    EXPECT_EQ (with ([] (auto& c) { c.lines[1].work = "STADNING"; }),
               All {"house-work.work-other-kind@lines[1].work"});
    EXPECT_EQ (with ([] (auto& c) { c.lines[1].work = "TRYLLA"; }),
               All {"house-work.work-unknown@lines[1].work"});
    EXPECT_EQ (with ([] (auto& c) { c.lines[1].cost = "gift"; }),
               All {"request.invalid@lines[1].cost"});
    EXPECT_EQ (with ([] (auto& c) { c.lines[0].cost = "other"; }),
               All {"house-work.no-labour@lines"});
    EXPECT_EQ (with ([] (auto& c) { c.house_work->buyers = {{"Bo", "640823-3235", ""}}; }),
               All {"house-work.personal-number-invalid"
                    "@house_work.buyers[0].personal_number"});
    EXPECT_EQ (with ([] (auto& c) { c.house_work->buyers = {{"Bo", "640823-3234", "1.50"}}; }),
               All {"house-work.amount-invalid@house_work.buyers[0].amount"});
    EXPECT_EQ (with ([] (auto& c) { c.house_work->buyers = {{"Bo", "640823-3234", "3751"}}; }),
               All {"house-work.too-much@house_work.buyers"});
    EXPECT_EQ (with ([] (auto& c)
                     { c.house_work->buyers = {{"Bo", "640823-3234", ""},
                                               {"", "19640823-3234", ""}}; }),
               (All {"house-work.buyer-name-missing@house_work.buyers[1].name",
                     "house-work.buyer-twice@house_work.buyers[1].personal_number"}));
    EXPECT_EQ (with ([] (auto& c) { c.currency = "EUR"; c.rate = "11"; }),
               All {"house-work.currency@currency"});
    /* One who takes less than there is. */
    auto less {rot ()};
    less.house_work->buyers = {{"Bo", "640823-3234", "1000"}};
    EXPECT_EQ (invoicing ().work_out (less)->amounts.house_work->to_pay, "14000.00");

    /* Without the account of the agency it cannot be posted. */
    auto account {m_company->accounts ()};
    ASSERT_TRUE (account.has_value ());
    for (const auto& one : *account)
        if (one.number == "1513")
        {
            ASSERT_TRUE (m_company->delete_account (one.id, one.etag));
        }
    EXPECT_EQ (hindrances (rot ()), All {"invoice.account-missing@house-work"});
}

TEST_P (HouseWorkTest, more_than_a_person_can_get_in_a_year)
{
    auto content {rot ()};
    auto with_labour {[&] (const std::string& price)
                      {
                          content.lines[0].price = price;
                          return content;
                      }};
    /* 30 % of 125 000 is 37 500 of the 50 000 for ROT. */
    ASSERT_TRUE (issued (with_labour ("10000")));
    EXPECT_EQ (invoicing ().work_out (with_labour ("3333"))->remarks,
               std::vector<std::string> {});
    EXPECT_EQ (invoicing ().work_out (with_labour ("3334"))->remarks,
               std::vector<std::string> {"house-work.over-limit"});
    /* RUT: what is left of the 75 000 for both. */
    content.house_work = HouseWork {.kind = "rut", .property = "NYBY 1:1"};
    content.lines = {{.text = "Städning", .quantity = "40", .unit = "h",
                      .price = "1500", .vat = "25", .cost = "labour",
                      .work = "STADNING"}};
    auto rut {*invoicing ().work_out (content)};
    EXPECT_EQ (rut.amounts.house_work->deduction, "37500.00");
    EXPECT_EQ (rut.remarks, std::vector<std::string> {});
    content.lines[0].price = "1500.10";
    EXPECT_EQ (invoicing ().work_out (content)->remarks,
               std::vector<std::string> {"house-work.over-limit"});
    /* Another year is another matter. */
    content.date = "2027-01-02";
    EXPECT_EQ (invoicing ().work_out (content)->remarks, std::vector<std::string> {});
}

TEST_P (HouseWorkTest, the_company_is_named_by_its_number)
{
    auto invoice {issued (rot ())};
    ASSERT_TRUE (invoice.has_value ()) << where (invoice);
    ASSERT_TRUE (pay ({.parts = {{invoice->id, ""}}}));
    ASSERT_TRUE (m_company->update_company ({.organisation_number = "556000-0176"},
                                            m_company->info ()->etag));
    EXPECT_EQ (where (claim ({invoice->id})),
               "house-work.seller-number-invalid@settings.organisation_number");
    ASSERT_TRUE (m_company->update_company ({.organisation_number = "556000-0175"},
                                            m_company->info ()->etag));
    EXPECT_TRUE (claim ({invoice->id}));
}

TEST_P (HouseWorkTest, washing_has_a_flat_rate)
{
    auto content {rot ()};
    content.house_work = HouseWork {.kind = "rut"};
    content.lines = {{.text = "Tvätt", .quantity = "3", .unit = "st", .price = "100",
                      .vat = "25", .cost = "labour",
                      .work = "TVATT_VID_TVATTINRATTNING"}};
    auto invoice {issued (content)};
    ASSERT_TRUE (invoice.has_value ()) << where (invoice);
    EXPECT_EQ (invoice->worked_out.amounts.house_work->deduction, "187.00");
    EXPECT_EQ (invoice->open, "188.00");
    ASSERT_TRUE (pay ({.parts = {{invoice->id, ""}}}));
    auto made {claim ({invoice->id}, "rut")};
    ASSERT_TRUE (made.has_value ()) << where (made);
    const auto& one {made->cases[0]};
    EXPECT_EQ (one.works, (std::vector<ClaimWork> {
                              {"TVATT_VID_TVATTINRATTNING", std::nullopt, ""}}));
    EXPECT_EQ (one.other, "");
    EXPECT_EQ (one.labour, "375.00");
    EXPECT_EQ (one.paid, "188.00");
}

TEST_P (HouseWorkTest, a_loss_is_of_what_the_customer_owes)
{
    auto invoice {*issued (rot ())};
    auto lost {pay ({.type = "loss", .parts = {{invoice.id, ""}}})};
    ASSERT_TRUE (lost.has_value ()) << where (lost);
    /* 11 250 of 15 000 is three quarters of the VAT. */
    EXPECT_EQ (posting (lost->voucher), "1510 -11250.00, 2611 2250.00, 6351 9000.00");
    expect_agreement ();
    expect_sound ();
}

/* Whatever is done, what the customers and the agency owe is what the books
 * say, and nothing is asked for twice. */
TEST_P (HouseWorkTest, agrees_with_the_books_after_anything)
{
    std::mt19937 random {1513};
    auto kronor {[&] (int most) { return std::to_string (1 + random () % most); }};
    std::vector<std::string> ids;
    for (int step {0}; step < 60; ++step)
    {
        auto year {step < 30 ? 2026 : 2027};
        auto date {std::to_string (year) + "-0" + std::to_string (3 + step % 30 / 5) +
                   "-1" + std::to_string (step % 5)};
        switch (ids.empty () ? 0 : random () % 6)
        {
        case 0:
        {
            auto content {rot ()};
            content.date = date;
            content.lines[0].price = kronor (900);
            content.lines[1].price = kronor (900);
            if (random () % 2)
                content.house_work->buyers = {{"Anna", "811218-9876", ""},
                                              {"Bo", "640823-3234", ""}};
            auto made {issued (content)};
            ASSERT_TRUE (made.has_value ()) << where (made);
            ids.push_back (made->id);
            break;
        }
        case 1:
        case 2:
        {
            const auto& id {ids[random () % ids.size ()]};
            auto part {kronor (3000)};
            /* It is refused now and then, which is as it should be. */
            std::ignore = pay ({.date = date, .amount = random () % 2 ? part : "",
                                .parts = {{id, ""}}});
            break;
        }
        case 3:
        {
            auto all {invoicing ().claimable ()->invoices};
            if (all.empty ())
                break;
            const auto& one {all[random () % all.size ()]};
            auto made {claim ({one.invoice}, one.kind, one.year)};
            ASSERT_TRUE (made.has_value ()) << where (made);
            EXPECT_EQ (made->amount, one.amount);
            for (const auto& each : made->cases)
                EXPECT_LE (std::stod (each.amount) * 100, std::stod (each.labour) * 30 + 100)
                    << each.labour;
            break;
        }
        case 4:
            for (const auto& one : invoicing ().claims ()->claims)
                if (one.state == "made" && random () % 2)
                {
                    auto cases {invoicing ().claim (one.id)->cases};
                    NewPayment decided {.type = "claim", .date = date,
                                        .claim = one.id};
                    if (random () % 2)
                        decided.parts = {{cases[0].invoice, "1"}};
                    auto done {pay (decided)};
                    ASSERT_TRUE (done.has_value ()) << where (done);
                }
            break;
        default:
            if (auto note {invoicing ().credit_invoice (ids[random () % ids.size ()])})
            {
                InvoiceContent content {*note};
                content.date = date;
                content.lines[0].quantity = std::to_string (1 + random () % 10);
                if (auto changed {invoicing ().update_invoice (note->id, content,
                                                               note->etag)})
                    std::ignore = invoicing ().issue_invoice (changed->id,
                                                              changed->etag);
            }
        }
        expect_agreement (date);
        expect_agreement ();
    }
    for (const auto& id : ids)
    {
        auto now {*invoicing ().invoice (id)->house_work_status};
        EXPECT_LE (std::stod (now.claimed), std::stod (now.deduction));
    }
    open_again ();
    expect_agreement ();
    expect_sound ();
}

INSTANTIATE_TEST_SUITE_P (Storage, HouseWorkTest,
                          ::testing::ValuesIn (storages ()));
