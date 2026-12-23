// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-cash-method.cpp
 *  @brief Invoices that are in the books when they are paid, or when the year
 *  ends, through gcse::Invoicing.
 */

#include "invoicing-fixture.hpp"

#include <cash-fields.hpp>
#include <payment-fields.hpp>
#include <supplier-invoice-fields.hpp>

#include <algorithm>
#include <random>

class CashTest : public InvoiceTest
{
protected:
    void SetUp () override
    {
        ASSERT_NO_FATAL_FAILURE (InvoiceTest::SetUp ());
        for (const auto& [number, name] :
             {std::pair {"6570", "Bankavgifter"}, {"6351", "Kundförluster"},
              {"7960", "Kursförluster"}, {"4535", "Tjänster EU"},
              {"4515", "Varor EU"}})
            add_account (number, name, "expense");
        add_account ("8313", "Ränteintäkter", "income");
        add_account ("3960", "Kursvinster", "income");
        add_account ("3108", "Varor EU", "income");
        add_account ("1513", "Kundfordringar, delad faktura", "receivable");
        add_account ("2440", "Leverantörsskulder", "payable");
        add_account ("2641", "Ingående moms", "asset");
        add_account ("2645", "Ingående moms utland", "asset");
        add_account ("2614", "Utgående moms omvänd 25 %", "liability");
        for (const auto& [number, box] : {std::pair {"4535", "21"}, {"4515", "20"}})
        {
            AccountChange change;
            change.vat_box = box;
            auto account {*m_company->account (m_accounts[number])};
            ASSERT_TRUE (m_company->update_account (account.id, change, account.etag));
        }
        PartyContent content;
        content.name = "Leverantören AB";
        m_supplier = *invoicing ().create_party (PartyKind::Supplier, content);
        ASSERT_EQ (use ({{"2025-01-01", "cash"}}), "");
    }

    std::string use (const std::vector<MethodChange>& methods)
    {
        return wrong_settings ([&] (InvoiceSettingsContent& settings)
                               { settings.methods = methods; });
    }

    /* One line of 1 000 with 25 %: 1 250. */
    Invoice invoice_on (const std::string& date, const std::string& price = "1000",
                        const std::string& vat = "25")
    {
        auto made {content ()};
        made.date = date;
        made.lines = {{.text = "Rådgivning", .quantity = "1", .price = price,
                       .vat = vat}};
        auto done {issued (made)};
        EXPECT_TRUE (done.has_value ()) << where (done);
        return done ? *done : Invoice {};
    }

    NewBill bill_on (const std::string& date, const std::string& total = "1250",
                     const std::string& number = "A-17")
    {
        NewBill made;
        made.supplier = m_supplier.id;
        made.number = number;
        made.date = date;
        made.total = total;
        made.lines = {{.account = m_accounts["5010"], .text = "Hyra", .vat = "25"}};
        return made;
    }

    Bill entered (const NewBill& wanted)
    {
        auto made {invoicing ().create_bill (wanted)};
        EXPECT_TRUE (made.has_value ()) << where (made);
        return made ? *made : Bill {};
    }

    Result<Payment> pay (NewPayment payment)
    {
        if (payment.date.empty () && payment.type != "linked")
            payment.date = "2026-03-01";
        return invoicing ().create_payment (payment);
    }

    /* The voucher of a payment of so much of one, or why there is none. */
    std::string paid_as (const std::string& id, const std::string& amount = "",
                         const std::string& date = "2026-03-01")
    {
        auto paid {pay ({.date = date, .amount = amount, .parts = {{id, ""}}})};
        return paid ? posting (paid->voucher) : where (paid);
    }

    Result<CashClosings> close (const std::string& date = "2025-12-31")
    {
        return invoicing ().create_cash_closing (
            {date, invoicing ().cash_closing (date)->etag});
    }

    std::string open (const std::string& id)
    {
        return invoicing ().invoice (id)->open;
    }

    int vouchers () { return static_cast<int> (m_company->vouchers ({})->items.size ()); }

    std::string balance (const std::string& number, const std::string& date)
    {
        for (const auto& row : m_company->trial_balance (date.substr (0, 4) + "-01-01",
                                                         date)->rows)
            if (row.number == number)
                return row.closing;
        return "0.00";
    }

    /* The reports agree with the books, whatever has been done. */
    void expect_agreement (const std::string& date = "2026-12-31")
    {
        for (const auto& report : {invoicing ().receivables (date, ""),
                                   invoicing ().payables (date, "")})
        {
            ASSERT_TRUE (report.has_value ()) << where (report);
            EXPECT_EQ (report->difference, "0.00")
                << report->total << " " << report->not_in_books << " "
                << report->ledger << " " << date;
        }
    }

    Party m_supplier;
};

TEST_P (CashTest, in_the_books_as_it_is_paid)
{
    auto invoice {*issued (content ())}; /* 1 355.99 with 25 % and 6 %. */
    EXPECT_TRUE (invoice.worked_out.cash);
    EXPECT_EQ (invoice.number, "F-001");
    EXPECT_EQ (invoice.voucher, "");
    EXPECT_EQ (vouchers (), 0);
    auto report {*invoicing ().receivables ("2026-02-28", "")};
    EXPECT_EQ (report.total, "1355.99");
    EXPECT_EQ (report.not_in_books, "1355.99");
    EXPECT_EQ (report.ledger, "0.00");
    EXPECT_EQ (report.difference, "0.00");

    /* The VAT follows the money, and the last payment takes what is left. */
    auto part {pay ({.amount = "355.99", .parts = {{invoice.id, ""}}})};
    ASSERT_TRUE (part.has_value ()) << where (part);
    EXPECT_EQ (posting (part->voucher),
               "1930 355.99, 2611 -65.63, 2631 -1.58, 3001 -262.53, 3003 -26.25");
    auto rest {pay ({.amount = "1000.45", .parts = {{invoice.id, ""}}})};
    ASSERT_TRUE (rest.has_value ()) << where (rest);
    EXPECT_EQ (posting (rest->voucher),
               "1930 1000.45, 2611 -184.37, 2631 -4.42, 3001 -737.47, 3003 -73.74, "
               "3740 -0.45");
    EXPECT_EQ (open (invoice.id), "0.00");
    EXPECT_EQ (m_company->voucher (rest->voucher)->of->kind, "payment");
    expect_agreement ();
    open_again ();
    expect_agreement ();

    /* What is taken back is not in the books again, and is paid as it was. */
    auto gone {invoicing ().undo_payment (part->id, {}, part->etag)};
    ASSERT_TRUE (gone.has_value ()) << where (gone);
    EXPECT_EQ (invoicing ().receivables ("2026-12-31", "")->not_in_books, "355.99");
    EXPECT_EQ (paid_as (invoice.id),
               "1930 355.99, 2611 -65.63, 2631 -1.58, 3001 -262.53, 3003 -26.25");
    expect_agreement ();
    expect_sound ();
}

TEST_P (CashTest, from_when_it_is_used)
{
    EXPECT_EQ (use ({{"2026-03-01", "cash"}}),
               "invoice-settings.method-within-year@methods[0].from");
    EXPECT_EQ (use ({{"2026-01-01", "both"}}), "request.invalid@methods[0].method");
    EXPECT_EQ (use ({{"2026-01-01", "cash"}, {"2025-01-01", "invoice"}}),
               "request.invalid@methods[1].from");
    auto cash {invoice_on ("2025-06-01")};
    EXPECT_EQ (use ({}), "invoice-settings.method-used@methods");
    EXPECT_EQ (use ({{"2025-01-01", "cash"}, {"2026-01-01", "invoice"}}), "");
    auto other {invoice_on ("2026-02-01")};
    EXPECT_FALSE (other.worked_out.cash);
    EXPECT_EQ (posting (other.voucher), "1510 1250.00, 2611 -250.00, 3001 -1000.00");
    EXPECT_EQ (use ({{"2025-01-01", "cash"}}), "invoice-settings.method-used@methods");
    /* One of the time before is still as it was. */
    ASSERT_TRUE (close ());
    EXPECT_EQ (paid_as (cash.id), "1510 -1250.00, 1930 1250.00");
    expect_agreement ();
    expect_sound ();
}

TEST_P (CashTest, credited_before_and_after_it_is_paid)
{
    auto credit {[&] (const std::string& id, const std::string& quantity)
                 {
                     auto note {invoicing ().credit_invoice (id)};
                     InvoiceContent changed {*note};
                     changed.date = "2026-02-20";
                     changed.lines[0].quantity = quantity;
                     note = invoicing ().update_invoice (note->id, changed, note->etag);
                     return *invoicing ().issue_invoice (note->id, note->etag);
                 }};
    auto invoice {invoice_on ("2026-02-10")};
    auto note {credit (invoice.id, "0.4")};
    EXPECT_EQ (note.voucher, "");
    EXPECT_EQ (open (invoice.id), "750.00");
    EXPECT_EQ (note.open, "0.00");
    EXPECT_EQ (vouchers (), 0);
    expect_agreement ();
    EXPECT_EQ (paid_as (invoice.id), "1930 750.00, 2611 -150.00, 3001 -600.00");
    /* The rest of it is given back. */
    auto last {credit (invoice.id, "0.6")};
    EXPECT_EQ (last.open, "750.00");
    EXPECT_EQ (paid_as (last.id), "1930 -750.00, 2611 150.00, 3001 600.00");
    EXPECT_EQ (balance ("3001", "2026-12-31"), "0.00");

    /* Or offset against another one, which is then paid with it. */
    auto one {invoice_on ("2026-02-10")};
    ASSERT_EQ (paid_as (one.id), "1930 1250.00, 2611 -250.00, 3001 -1000.00");
    auto free {credit (one.id, "1")};
    auto other {invoice_on ("2026-02-12", "500", "6")};
    auto offset {pay ({.type = "offset", .parts = {{free.id, ""}, {other.id, ""}}})};
    ASSERT_TRUE (offset.has_value ()) << where (offset);
    EXPECT_EQ (posting (offset->voucher),
               "2611 106.00, 2631 -30.00, 3001 424.00, 3003 -500.00");
    EXPECT_EQ (open (free.id), "720.00");
    expect_agreement ();
    open_again ();
    expect_agreement ();
    expect_sound ();
}

TEST_P (CashTest, the_end_of_the_year)
{
    auto paid {invoice_on ("2025-10-01")}, part {invoice_on ("2025-11-01")},
        whole {invoice_on ("2025-12-20", "100", "6")};
    ASSERT_EQ (paid_as (paid.id, "", "2025-11-10"),
               "1930 1250.00, 2611 -250.00, 3001 -1000.00");
    ASSERT_EQ (paid_as (part.id, "250", "2025-12-30"),
               "1930 250.00, 2611 -50.00, 3001 -200.00");
    auto bill {entered (bill_on ("2025-12-15"))};
    EXPECT_EQ (m_company->plan_lock ("2025-11-30")->cash_closings.size (), 0u);
    EXPECT_EQ (m_company->plan_lock ("2025-12-31")->cash_closings,
               std::vector<std::string> {"2025-12-31"});

    /* The money of the new year has to wait for it. */
    EXPECT_EQ (paid_as (whole.id, "", "2026-01-10"), "payment.year-not-closed@date");
    auto plan {*invoicing ().cash_closing ("")};
    EXPECT_EQ (plan.date, "2025-12-31");
    EXPECT_TRUE (plan.cash);
    EXPECT_FALSE (plan.posted);
    ASSERT_EQ (plan.customers.invoices.size (), 2u);
    EXPECT_EQ (plan.customers.total, "1106.00");
    EXPECT_EQ (plan.suppliers.total, "1250.00");
    EXPECT_EQ (where (invoicing ().create_cash_closing ({"2025-12-31", "x"})),
               "conflict@");
    auto made {close ()};
    ASSERT_TRUE (made.has_value ()) << where (made);
    ASSERT_EQ (made->closings.size (), 2u);
    const auto& customers {made->closings[0]};
    EXPECT_EQ (customers.of, "customers");
    EXPECT_EQ (customers.invoices, 2);
    EXPECT_EQ (posting (customers.voucher),
               "1510 1106.00, 2611 -200.00, 2631 -6.00, 3001 -800.00, 3003 -100.00");
    EXPECT_EQ (posting (made->closings[1].voucher),
               "2440 -1250.00, 2641 250.00, 5010 1000.00");
    EXPECT_EQ (m_company->voucher (customers.voucher)->of->kind, "cash-closing");
    EXPECT_EQ (invoicing ().invoice (part.id)->voucher, customers.voucher);
    EXPECT_EQ (invoicing ().invoice (paid.id)->voucher, "");
    EXPECT_EQ (where (close ()), "cash-closing.nothing@date");
    EXPECT_EQ (invoicing ().cash_closing ("")->due.size (), 0u);
    EXPECT_EQ (m_company->plan_lock ("2025-12-31")->cash_closings.size (), 0u);
    auto voucher {*m_company->voucher (customers.voucher)};
    EXPECT_EQ (code (m_company->delete_voucher (voucher.id, voucher.etag)),
               "voucher.of-cash-closing");
    expect_agreement ("2025-12-31");
    expect_agreement ("2025-12-30");

    /* What comes later goes in as well, and by itself. */
    auto late {invoice_on ("2025-12-30", "200")};
    auto again {close ()};
    ASSERT_TRUE (again.has_value ()) << where (again);
    ASSERT_EQ (again->closings.size (), 1u);
    EXPECT_EQ (again->closings[0].total, "250.00");
    EXPECT_EQ (invoicing ().cash_closing ("2025-05-05")->made.size (), 3u);

    /* From then on it is as with the invoice method. */
    EXPECT_EQ (paid_as (whole.id, "", "2026-01-10"), "1510 -106.00, 1930 106.00");
    auto now {*invoicing ().cash_closing ("2025-12-31")};
    /* They may all be of the same second. */
    auto of {[&now] (const std::string& id)
             { return *std::ranges::find (now.made, id, &CashClosing::id); }};
    auto first {of (customers.id)}, last {of (again->closings[0].id)};
    EXPECT_EQ (where (invoicing ().delete_cash_closing (first.id, "x")), "conflict@");
    EXPECT_EQ (where (invoicing ().delete_cash_closing (first.id, first.etag)),
               "cash-closing.used@");
    EXPECT_TRUE (invoicing ().delete_cash_closing (last.id, last.etag));
    EXPECT_EQ (invoicing ().invoice (late.id)->voucher, "");
    ASSERT_TRUE (close ());
    open_again ();
    expect_agreement ("2025-12-31");
    expect_agreement ();
    ASSERT_TRUE (lock ("2025-12-31"));
    now = *invoicing ().cash_closing ("2025-12-31");
    EXPECT_TRUE (now.posted);
    EXPECT_NE (now.made[1].voucher_label, "");
    EXPECT_EQ (where (invoicing ().delete_cash_closing (now.made[1].id,
                                                        now.made[1].etag)),
               "cash-closing.posted@");
    EXPECT_EQ (where (close ()), "voucher.date-locked@date");
    EXPECT_EQ (paid_as (bill.id, "", "2026-01-12"), "1930 -1250.00, 2440 1250.00");
    expect_agreement ();
    expect_sound ();
}

TEST_P (CashTest, a_year_that_was_locked_without_it)
{
    auto invoice {invoice_on ("2025-12-20")};
    ASSERT_TRUE (enter ("2025-02-01", "Hyra", "1.00", "5010", "1930"));
    ASSERT_TRUE (lock ("2025-12-31"));
    EXPECT_EQ (invoicing ().cash_closing ("2025-12-31")->customers.invoices.size (), 1u);
    /* That year is not waited for any more. (The one after it is, on the day
     * that it has ended: the test is run in later years too.) */
    auto due {invoicing ().cash_closing ("")->due};
    EXPECT_EQ (std::ranges::count (due, "2025-12-31"), 0);
    /* It is too late: it is entered as it is paid. An invoice of that time can
     * still be made, since nothing is entered then. */
    EXPECT_EQ (paid_as (invoice.id), "1930 1250.00, 2611 -250.00, 3001 -1000.00");
    EXPECT_EQ (invoice_on ("2025-12-21").voucher, "");
    EXPECT_EQ (where (invoicing ().cash_closing ("x")), "date.invalid@date");
    expect_agreement ();
    expect_sound ();
}

TEST_P (CashTest, the_vat_of_the_last_period_waits_for_it)
{
    CompanyChange change;
    change.vat_period = "quarter";
    change.vat_start = "2025-01-01";
    ASSERT_TRUE (m_company->update_company (change, m_company->info ()->etag));
    invoice_on ("2025-12-20");
    auto has {[&] (const std::string& period)
              {
                  auto report {m_company->vat_report (period, false)};
                  EXPECT_TRUE (report.has_value ()) << where (report);
                  for (const auto& remark : report->remarks)
                      if (remark.code == "cash-closing-due")
                          return remark.stops && !remark.text.empty ();
                  return false;
              }};
    EXPECT_FALSE (has ("202509"));
    EXPECT_TRUE (has ("202512"));
    ASSERT_TRUE (close ());
    EXPECT_FALSE (has ("202512"));
}

TEST_P (CashTest, what_is_owed_and_its_papers)
{
    auto paper {*add ("faktura.pdf", "%PDF-1.7 A-17")};
    auto wanted {bill_on ("2026-02-10")};
    wanted.documents = {paper.id};
    auto bill {entered (wanted)};
    EXPECT_TRUE (bill.worked_out.cash);
    EXPECT_EQ (bill.voucher, "");
    EXPECT_EQ (bill.documents, std::vector<std::string> {paper.id});
    EXPECT_EQ (invoicing ().payables ("2026-12-31", "")->not_in_books, "1250.00");
    EXPECT_EQ (inbox ().size (), 0u);
    auto there {*m_company->document (paper.id)};
    EXPECT_EQ (code (m_company->delete_document (paper.id, there.etag)),
               "document.of-supplier-invoice");
    open_again ();

    auto paid {pay ({.amount = "-500", .parts = {{bill.id, ""}}})};
    if (!paid)
        paid = pay ({.amount = "500", .parts = {{bill.id, ""}}});
    ASSERT_TRUE (paid.has_value ()) << where (paid);
    EXPECT_EQ (posting (paid->voucher), "1930 -500.00, 2641 100.00, 5010 400.00");
    auto papers {m_company->voucher (paid->voucher)->documents};
    ASSERT_EQ (papers.size (), 1u);
    EXPECT_EQ (papers[0].id, paper.id);
    EXPECT_EQ (paid_as (bill.id), "1930 -750.00, 2641 150.00, 5010 600.00");
    expect_agreement ();

    /* The document is the invoice's again when nothing is paid of it. */
    for (const auto& payment : invoicing ().payments ({.of = "suppliers"})->items)
        ASSERT_TRUE (invoicing ().undo_payment (payment.id, {}, payment.etag));
    EXPECT_EQ (inbox ().size (), 0u);
    auto now {*invoicing ().bill (bill.id)};
    EXPECT_EQ (now.open, "1250.00");
    EXPECT_EQ (now.documents.size (), 1u);
    ASSERT_TRUE (invoicing ().withdraw_bill (bill.id, {}, now.etag));
    EXPECT_EQ (inbox ().size (), 1u);
    expect_agreement ();
    expect_sound ();
}

TEST_P (CashTest, the_pdf_is_on_the_voucher_of_the_payment)
{
    auto invoice {invoice_on ("2026-02-10")};
    auto stored {m_company->document_files ()->store ("%PDF-1.7 F-001")};
    ASSERT_TRUE (stored.has_value ());
    auto kept {invoicing ().keep_invoice_file (invoice.id, *stored, "Faktura F-001.pdf")};
    ASSERT_TRUE (kept.has_value ()) << where (kept);
    EXPECT_EQ (inbox ().size (), 0u);
    auto paid {*pay ({.parts = {{invoice.id, ""}}})};
    EXPECT_EQ (m_company->voucher (paid.voucher)->documents.size (), 1u);
    ASSERT_TRUE (invoicing ().undo_payment (paid.id, {}, paid.etag));
    EXPECT_EQ (inbox ().size (), 0u);
    EXPECT_EQ (names ({}).size (), 0u);
    paid = *pay ({.parts = {{invoice.id, ""}}});
    EXPECT_EQ (m_company->voucher (paid.voucher)->documents.size (), 1u);
    expect_sound ();
}

TEST_P (CashTest, in_another_currency)
{
    auto wanted {content ()};
    wanted.currency = "EUR";
    wanted.rate = "11";
    wanted.lines = {{.text = "Rådgivning", .quantity = "1", .price = "100",
                     .vat = "25"}};
    auto invoice {*issued (wanted)};
    /* 1 375 kronor by the rate of the invoice, and 1 400 came. */
    EXPECT_EQ (paid_as (invoice.id, "1400"),
               "1930 1400.00, 2611 -275.00, 3001 -1100.00, 3960 -25.00");
    expect_agreement ();
    expect_sound ();
}

TEST_P (CashTest, what_is_lost_was_never_in_the_books)
{
    auto invoice {invoice_on ("2026-02-10")};
    auto lost {pay ({.type = "loss", .parts = {{invoice.id, ""}}})};
    ASSERT_TRUE (lost.has_value ()) << where (lost);
    EXPECT_EQ (lost->voucher, "");
    EXPECT_EQ (open (invoice.id), "0.00");
    /* But at the end of the year it was. */
    auto old {invoice_on ("2025-12-10")};
    ASSERT_TRUE (close ());
    lost = pay ({.type = "loss", .parts = {{old.id, ""}}});
    ASSERT_TRUE (lost.has_value ()) << where (lost);
    EXPECT_EQ (posting (lost->voucher), "1510 -1250.00, 2611 250.00, 6351 1000.00");
    expect_agreement ();
    expect_sound ();
}

TEST_P (CashTest, a_voucher_that_is_there_is_linked)
{
    auto invoice {invoice_on ("2026-02-10")};
    auto wrong {*enter ("2026-03-05", "Inbetalning", "1250.00", "1930", "1510")};
    EXPECT_EQ (where (pay ({.type = "linked", .voucher = wrong.id,
                            .parts = {{invoice.id, ""}}})),
               "payment.voucher-differs@voucher");
    auto right {*m_company->create_voucher (
        {"2026-03-05", "Inbetalning", "",
         {{m_accounts["1930"], "1250.00", "", "", "", ""},
          {m_accounts["3001"], "-1000.00", "", "", "", ""},
          {m_accounts["2611"], "-250.00", "", "", "", ""}}})};
    auto linked {pay ({.type = "linked", .voucher = right.id,
                       .parts = {{invoice.id, ""}}})};
    ASSERT_TRUE (linked.has_value ()) << where (linked);
    EXPECT_EQ (open (invoice.id), "0.00");
    ASSERT_TRUE (m_company->delete_voucher (wrong.id, wrong.etag));
    expect_agreement ();
    expect_sound ();
}

TEST_P (CashTest, goods_to_and_from_the_eu_are_entered_at_once)
{
    PartyContent buyer;
    buyer.name = "Käufer GmbH";
    buyer.vat = "eu";
    buyer.vat_number = "DE123456788";
    buyer.address = {"Hauptstr. 1", "10115", "Berlin", "DE"};
    auto to {invoicing ().create_party (PartyKind::Customer, buyer)};
    ASSERT_TRUE (to.has_value ()) << where (to);
    auto wanted {content ()};
    wanted.customer = to->id;
    wanted.lines = {{.text = "Bord", .quantity = "1", .price = "1000",
                     .vat = "eu-goods"}};
    auto invoice {issued (wanted)};
    ASSERT_TRUE (invoice.has_value ()) << where (invoice);
    EXPECT_FALSE (invoice->worked_out.cash);
    EXPECT_EQ (posting (invoice->voucher), "1510 1000.00, 3108 -1000.00");
    /* That is remarked on before it is issued. */
    auto remarks {invoicing ().work_out (wanted)->remarks};
    EXPECT_NE (std::ranges::find (remarks, "invoice.entered-at-once"), remarks.end ());
    auto bill {bill_on ("2026-02-10", "800")};
    bill.lines = {{.account = m_accounts["4515"], .vat = "eu-goods"}};
    auto made {entered (bill)};
    EXPECT_FALSE (made.worked_out.cash);
    EXPECT_EQ (posting (made.voucher),
               "2440 -800.00, 2614 -200.00, 2645 200.00, 4515 800.00");
    /* A service is owed for when it is paid. */
    bill = bill_on ("2026-02-10", "800", "A-18");
    bill.lines = {{.account = m_accounts["4535"], .vat = "eu-services"}};
    made = entered (bill);
    EXPECT_EQ (made.voucher, "");
    EXPECT_EQ (paid_as (made.id), "1930 -800.00, 2614 -200.00, 2645 200.00, 4535 800.00");
    expect_agreement ();
    expect_sound ();
}

TEST_P (CashTest, house_work_is_paid_by_two)
{
    PartyContent anna;
    anna.name = "Anna Berg";
    anna.person = true;
    anna.organisation_number = "811218-9876";
    anna.address = {"Villagatan 3", "333 33", "Växjö", ""};
    auto made {content ()};
    made.customer = invoicing ().create_party (PartyKind::Customer, anna)->id;
    made.house_work = HouseWork {.kind = "rot", .property = "NYBY 1:1"};
    /* 1 250 with 375 off. */
    made.lines = {{.text = "Golv", .quantity = "1", .unit = "tim", .price = "1000",
                   .vat = "25", .cost = "labour", .work = "BYGG"}};
    auto invoice {issued (made)};
    ASSERT_TRUE (invoice.has_value ()) << where (invoice);
    EXPECT_EQ (invoice->voucher, "");
    EXPECT_EQ (invoicing ().receivables ("2026-12-31", "")->not_in_books, "1250.00");
    EXPECT_EQ (paid_as (invoice->id), "1930 875.00, 2611 -175.00, 3001 -700.00");
    auto claim {invoicing ().create_claim ({"rot", 2026, "", {{invoice->id, false, false}}})};
    ASSERT_TRUE (claim.has_value ()) << where (claim);
    expect_agreement ();
    /* 300 of the 375: the rest is then owed by the customer. */
    auto decided {pay ({.type = "claim", .date = "2026-04-01", .claim = claim->id,
                        .parts = {{invoice->id, "300"}}})};
    ASSERT_TRUE (decided.has_value ()) << where (decided);
    EXPECT_EQ (posting (decided->voucher), "1930 300.00, 2611 -60.00, 3001 -240.00");
    EXPECT_EQ (open (invoice->id), "75.00");
    expect_agreement ();
    EXPECT_EQ (paid_as (invoice->id, "", "2026-04-02"),
               "1930 75.00, 2611 -15.00, 3001 -60.00");
    EXPECT_EQ (balance ("3001", "2026-12-31"), "-1000.00");
    expect_agreement ();
    open_again ();
    expect_agreement ();
    expect_sound ();
}

/* Whatever is done in whatever order, the reports agree with the books, and
 * when all has been paid the books have all of what was invoiced. */
TEST_P (CashTest, anything_in_any_order)
{
    std::mt19937 random {20261223};
    auto up_to {[&] (int most) { return static_cast<int> (random () % most); }};
    std::vector<std::string> invoices, bills;
    int bill_number {0};
    for (int step {0}; step < 70; ++step)
    {
        bool late {step >= 35};
        auto day {std::to_string (10 + up_to (19))};
        auto date {(late ? "2026-0" + std::to_string (1 + up_to (4))
                         : "2025-1" + std::to_string (up_to (3))) + "-" + day};
        bool supplier {up_to (3) == 0};
        auto& ids {supplier ? bills : invoices};
        auto any {[&] () { return ids[up_to (static_cast<int> (ids.size ()))]; }};
        switch (ids.empty () ? 0 : up_to (7))
        {
        case 0:
        case 1:
            if (supplier)
                bills.push_back (entered (bill_on (date, std::to_string (1 + up_to (9999)),
                                                   std::to_string (++bill_number))).id);
            else
            {
                auto made {content ()};
                made.date = date;
                made.lines[0].price = std::to_string (1 + up_to (999)) + ".37";
                invoices.push_back (issued (made)->id);
            }
            break;
        case 2:
            if (!supplier)
                if (auto note {invoicing ().credit_invoice (any ())})
                {
                    InvoiceContent content {*note};
                    content.date = date;
                    content.lines[0].quantity = std::to_string (1 + up_to (4));
                    if (auto changed {invoicing ().update_invoice (note->id, content,
                                                                   note->etag)})
                        if (auto done {invoicing ().issue_invoice (changed->id,
                                                                   changed->etag)})
                            invoices.push_back (done->id);
                }
            break;
        case 3:
        {
            auto all {invoicing ().payments ({.limit = 4})->items};
            if (!all.empty ())
                std::ignore = invoicing ().undo_payment (
                    all.back ().id, {date, "Fel"}, all.back ().etag);
            break;
        }
        case 4:
            /* Some of it is refused, which is as it should be. */
            std::ignore = pay ({.type = "offset", .date = date,
                                .parts = {{any (), ""}, {any (), ""}}});
            break;
        default:
            std::ignore = pay ({.date = date,
                                .amount = std::to_string (1 + up_to (3000)),
                                .parts = {{any (), ""}}});
        }
        if (step == 34 || step == 50)
            std::ignore = close ();
        if (step == 52)
        {
            ASSERT_TRUE (lock ("2025-12-31"));
        }
        expect_agreement (date);
        expect_agreement ();
    }
    EXPECT_GT (invoicing ().payments ({})->items.size (), 10u);
    for (const auto* ids : {&invoices, &bills})
        for (const auto& id : *ids)
        {
            auto left {ids == &bills ? invoicing ().bill (id)->open : open (id)};
            if (left == "0.00")
                continue;
            auto paid {pay ({.date = "2026-06-01", .parts = {{id, ""}}})};
            EXPECT_TRUE (paid.has_value ()) << where (paid) << " " << left;
        }
    open_again ();
    auto last {*invoicing ().receivables ("2026-12-31", "")};
    EXPECT_EQ (last.total, "0.00");
    EXPECT_EQ (last.ledger, "0.00");
    expect_agreement ("2025-12-31");
    /* The sales of both years are the lines of all invoices. */
    double sold {0}, taxed {0}, bought {0};
    for (const auto& id : invoices)
    {
        auto invoice {*invoicing ().invoice (id)};
        int way {invoice.credit ? -1 : 1};
        for (const auto& group : invoice.worked_out.amounts.vat)
        {
            sold += way * std::stod (group.net);
            taxed += way * std::stod (group.vat);
        }
    }
    for (const auto& id : bills)
        bought += std::stod (invoicing ().bill (id)->worked_out.amounts.total);
    double sales {0}, vat {0}, costs {0};
    for (const auto& voucher : m_company->vouchers ({.limit = 1000})->items)
        for (const auto& line : m_company->voucher (voucher.id)->lines)
        {
            if (line.account_number == "3001" || line.account_number == "3003")
                sales -= std::stod (line.amount);
            if (line.account_number == "2611" || line.account_number == "2631")
                vat -= std::stod (line.amount);
            if (line.account_number == "5010" || line.account_number == "2641")
                costs += std::stod (line.amount);
        }
    EXPECT_NEAR (sales, sold, 0.001);
    EXPECT_NEAR (vat, taxed, 0.001);
    EXPECT_NEAR (costs, bought, 0.001);
    expect_sound ();
}

INSTANTIATE_TEST_SUITE_P (Storage, CashTest, ::testing::ValuesIn (storages ()));
