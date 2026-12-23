// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-supplier-invoices.cpp
 *  @brief The invoices that a company gets, and what it owes for them,
 *  through gcse::Invoicing.
 */

#include "invoicing-fixture.hpp"

#include <supplier-invoice-fields.hpp>

#include <random>

class BillTest : public InvoicingTest
{
protected:
    void SetUp () override
    {
        ASSERT_NO_FATAL_FAILURE (InvoicingTest::SetUp ());
        add_account ("2440", "Leverantörsskulder", "payable");
        add_account ("2641", "Ingående moms", "asset");
        add_account ("2645", "Ingående moms utland", "asset");
        add_account ("2614", "Utgående moms omvänd 25 %", "liability");
        for (const auto& [number, name] :
             {std::pair {"4010", "Inköp"}, {"4535", "Tjänster EU"},
              {"6570", "Bankavgifter"}, {"7960", "Kursförluster"},
              {"8422", "Dröjsmålsränta"}})
            add_account (number, name, "expense");
        add_account ("3960", "Kursvinster", "income");
        box ("4535", "21");
        PartyContent content;
        content.name = "Leverantören AB";
        content.pay_to.bankgiro = "991-2346";
        content.payment_days = 20;
        m_supplier = *invoicing ().create_party (PartyKind::Supplier, content);
    }

    void box (const std::string& number, const std::string& box)
    {
        AccountChange change;
        change.vat_box = box;
        auto account {*m_company->account (m_accounts[number])};
        ASSERT_TRUE (m_company->update_account (account.id, change, account.etag));
    }

    /* 1 250.00 with 25 % on 5010: the line takes what there is. */
    NewBill content (const std::string& number = "A-17",
                     const std::string& total = "1250",
                     const std::string& date = "2026-02-10")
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

    BillWorkedOut worked (const BillContent& wanted)
    {
        auto made {invoicing ().work_out (wanted, "")};
        EXPECT_TRUE (made.has_value ()) << where (made);
        return made ? *made : BillWorkedOut {};
    }

    std::string stops (const BillContent& wanted)
    {
        std::string all;
        auto made {invoicing ().work_out (wanted, "")};
        if (!made)
            return where (made);
        for (const auto& one : made->hindrances)
            all += (all.empty () ? "" : " ") + one.code + "@" + one.field;
        return all;
    }

    static std::string posted_as (const BillWorkedOut& worked)
    {
        std::string all;
        for (const auto& line : worked.posting)
            all += (all.empty () ? "" : ", ") + line.number + " " + line.amount;
        return all;
    }

    std::string posting (const std::string& voucher)
    {
        std::map<std::string, std::string> lines;
        for (const auto& line : m_company->voucher (voucher)->lines)
            lines[line.account_number] = line.amount;
        std::string all;
        for (const auto& [number, amount] : lines)
            all += (all.empty () ? "" : ", ") + number + " " + amount;
        return all;
    }

    std::string listed (const BillQuery& query)
    {
        std::string all;
        auto page {invoicing ().bills (query)};
        if (!page)
            return where (page);
        for (const auto& row : page->items)
            all += (all.empty () ? "" : " ") + row.number + ":" + row.open;
        return all;
    }

    void expect_agreement (const std::string& date = "2026-12-31")
    {
        auto report {invoicing ().payables (date, "")};
        ASSERT_TRUE (report.has_value ()) << where (report);
        EXPECT_EQ (report->difference, "0.00") << report->total << " " << report->ledger;
    }

    void expect_sound ()
    {
        auto issues {m_company->verify ()};
        ASSERT_TRUE (issues.has_value ());
        for (const auto& issue : *issues)
            ADD_FAILURE () << issue.code;
    }

    Party m_supplier;
};

TEST_P (BillTest, entered_with_its_document_and_paid)
{
    auto document {add ("faktura.pdf", "%PDF-1.7 A-17")};
    ASSERT_TRUE (document.has_value ());
    auto wanted {content ()};
    wanted.documents = {document->id};
    wanted.reference = "12344";
    auto bill {entered (wanted)};
    EXPECT_EQ (bill.serial, 1);
    EXPECT_EQ (bill.name, "Leverantören AB");
    EXPECT_EQ (bill.due, "2026-03-02");
    EXPECT_EQ (bill.booked, "2026-02-10");
    EXPECT_EQ (bill.open, "1250.00");
    EXPECT_EQ (bill.pay_to.bankgiro, "991-2346");
    EXPECT_EQ (bill.worked_out.amounts.lines[0].net, "1000.00");
    EXPECT_EQ (bill.worked_out.amounts.vat, "250.00");
    EXPECT_EQ (posting (bill.voucher), "2440 -1250.00, 2641 250.00, 5010 1000.00");
    EXPECT_TRUE (inbox ().empty ());
    auto voucher {*m_company->voucher (bill.voucher)};
    ASSERT_TRUE (voucher.of.has_value ());
    EXPECT_EQ (voucher.of->kind, "supplier-invoice");
    EXPECT_EQ (voucher.of->number, "A-17");
    ASSERT_EQ (voucher.documents.size (), 1u);
    EXPECT_EQ (code (m_company->delete_voucher (voucher.id, voucher.etag)),
               "voucher.of-supplier-invoice");
    expect_agreement ();

    NewPayment payment {.date = "2026-03-02", .amount = "1000",
                        .parts = {{bill.id, ""}}};
    auto paid {invoicing ().create_payment (payment)};
    ASSERT_TRUE (paid.has_value ()) << where (paid);
    EXPECT_TRUE (paid->supplier);
    EXPECT_EQ (paid->name, "Leverantören AB");
    EXPECT_EQ (paid->amount, "1000.00");
    EXPECT_EQ (posting (paid->voucher), "1930 -1000.00, 2440 1000.00");
    payment = {.date = "2026-03-20", .amount = "257", .charge = "2", .interest = "5",
               .parts = {{bill.id, ""}}};
    auto rest {invoicing ().create_payment (payment)};
    ASSERT_TRUE (rest.has_value ()) << where (rest);
    EXPECT_EQ (rest->interest, "5.00");
    EXPECT_EQ (posting (rest->voucher),
               "1930 -257.00, 2440 250.00, 6570 2.00, 8422 5.00");
    open_again ();
    auto now {*invoicing ().bill (bill.id)};
    EXPECT_EQ (now.open, "0.00");
    ASSERT_EQ (now.settled.size (), 2u);
    EXPECT_EQ (now.settled[1].amount, "250.00");
    EXPECT_EQ (invoicing ().payments ({.of = "suppliers"})->items.size (), 2u);
    EXPECT_EQ (invoicing ().payments ({.of = "customers"})->items.size (), 0u);
    EXPECT_EQ (invoicing ().payables ("2026-03-10", "")->total, "250.00");
    EXPECT_EQ (where (invoicing ().create_payment (
                   {.type = "loss", .parts = {{bill.id, ""}}})),
               "payment.loss-of-supplier@type");
    EXPECT_EQ (where (invoicing ().withdraw_bill (bill.id, {}, now.etag)),
               "invoice.settled@");
    expect_agreement ();
    expect_agreement ("2026-03-10");
    expect_sound ();
}

TEST_P (BillTest, what_the_lines_come_to)
{
    auto wanted {content ()};
    /* Two with amounts, and one that takes the rest. */
    wanted.total = "2000";
    wanted.lines = {{.account = m_accounts["5010"], .amount = "800", .vat = "25"},
                    {.account = m_accounts["4010"], .amount = "100", .vat = "12",
                     .vat_amount = "11.50"},
                    {.account = m_accounts["4010"], .vat = "none"}};
    auto told {worked (wanted)};
    EXPECT_EQ (told.amounts.lines[2].net, "888.50");
    EXPECT_EQ (posted_as (told),
               "2440 -2000.00, 5010 800.00, 4010 100.00, 4010 888.50, 2641 211.50");
    EXPECT_TRUE (told.hindrances.empty ());
    /* Without one, less than a krona is rounding and more is wrong. */
    wanted.lines.pop_back ();
    wanted.total = "1112";
    told = worked (wanted);
    EXPECT_EQ (told.amounts.rounding, "0.50");
    EXPECT_EQ (posted_as (told),
               "2440 -1112.00, 5010 800.00, 4010 100.00, 2641 211.50, 3740 0.50");
    wanted.total = "1113";
    EXPECT_EQ (stops (wanted), "supplier-invoice.difference@total");
    /* The whole of it is on the invoice, the VAT that is deducted is not. */
    wanted = content ();
    wanted.lines[0].vat_amount = "100";
    EXPECT_EQ (posted_as (worked (wanted)), "2440 -1250.00, 5010 1150.00, 2641 100.00");

    wanted = {};
    EXPECT_EQ (stops (wanted),
               "supplier-invoice.supplier-missing@supplier "
               "supplier-invoice.number-missing@number "
               "supplier-invoice.date-missing@date "
               "supplier-invoice.total-missing@total "
               "supplier-invoice.no-lines@lines");
    wanted = content ();
    wanted.lines = {{}, {}};
    EXPECT_EQ (stops (wanted),
               "supplier-invoice.account-missing@lines[0].account "
               "supplier-invoice.vat-missing@lines[0].vat "
               "supplier-invoice.account-missing@lines[1].account "
               "supplier-invoice.vat-missing@lines[1].vat "
               "supplier-invoice.amount-missing@lines[1].amount");
    wanted = content ();
    wanted.lines[0].vat = "none";
    wanted.lines[0].vat_amount = "10";
    wanted.due = "2026-02-09";
    EXPECT_EQ (stops (wanted), "invoice.due-before-date@due "
                               "supplier-invoice.no-vat-there@lines[0].vat_amount");
    wanted = content ();
    wanted.lines[0].vat = "26";
    EXPECT_EQ (stops (wanted), "vat-code.unknown@lines[0].vat");
    wanted.lines[0] = {.account = "x", .vat = "25"};
    EXPECT_EQ (stops (wanted), "account.not-found@lines[0].account");
    wanted = content ();
    wanted.supplier = "x";
    EXPECT_EQ (stops (wanted), "supplier.not-found@supplier");
    wanted = content ();
    wanted.documents = {"x"};
    EXPECT_EQ (where (invoicing ().create_bill (wanted)),
               "document.not-found@documents[0]");
}

TEST_P (BillTest, reverse_charge_from_the_eu_in_another_currency)
{
    PartyContent seller;
    seller.name = "Verkäufer GmbH";
    seller.vat = "eu";
    seller.currency = "EUR";
    auto from {*invoicing ().create_party (PartyKind::Supplier, seller)};
    auto wanted {content ("R1", "100.01")};
    wanted.supplier = from.id;
    wanted.lines = {{.account = m_accounts["4535"], .vat = "eu-services"}};
    EXPECT_EQ (stops (wanted), "invoice.rate-missing@rate");
    wanted.rate = "11.2345";
    auto told {worked (wanted)};
    EXPECT_EQ (told.amounts.total_value, "1123.56");
    EXPECT_EQ (told.amounts.vat, "0.00");
    EXPECT_EQ (told.amounts.lines[0].vat, "25.00");
    EXPECT_EQ (posted_as (told),
               "2440 -1123.56, 4535 1123.56, 2645 280.89, 2614 -280.89");
    EXPECT_EQ (told.remarks,
               (std::vector<std::string> {"supplier-invoice.no-payment-means"}));
    /* On another account the VAT return does not see what was bought. */
    wanted.lines[0].account = m_accounts["5010"];
    EXPECT_EQ (worked (wanted).remarks,
               (std::vector<std::string> {"supplier-invoice.no-payment-means",
                                          "supplier-invoice.no-vat-box"}));
    /* With a contra account it does. */
    add_account ("4598", "Motkonto", "expense");
    told = worked (wanted);
    EXPECT_EQ (told.remarks.size (), 1u);
    EXPECT_EQ (posted_as (told),
               "2440 -1123.56, 5010 1123.56, 2645 280.89, 2614 -280.89, "
               "4535 1123.56, 4598 -1123.56");
    auto bill {entered (wanted)};
    EXPECT_EQ (bill.open_value, "1123.56");
    /* Paid when the euro was worth less. */
    auto paid {invoicing ().create_payment ({.date = "2026-03-01", .amount = "1100",
                                             .parts = {{bill.id, ""}}})};
    ASSERT_TRUE (paid.has_value ()) << where (paid);
    EXPECT_EQ (paid->exchange, "23.56");
    EXPECT_EQ (posting (paid->voucher), "1930 -1100.00, 2440 1123.56, 3960 -23.56");
    expect_agreement ();
    expect_sound ();
}

TEST_P (BillTest, entered_again_and_taken_away)
{
    auto document {add ("a.pdf", "%PDF-1.7 a")};
    auto wanted {content ()};
    wanted.documents = {document->id};
    auto first {entered (wanted)};
    auto second {entered (content ("A-18"))};
    EXPECT_EQ (second.serial, 2);

    auto right {content ("A-17", "2500")};
    EXPECT_EQ (invoicing ().work_out (right, first.id)->remarks.size (), 0u);
    EXPECT_EQ (worked (right).remarks,
               (std::vector<std::string> {"supplier-invoice.number-used"}));
    EXPECT_EQ (where (invoicing ().replace_bill (first.id, right, "old")),
               "conflict@");
    auto again {invoicing ().replace_bill (first.id, right, first.etag)};
    ASSERT_TRUE (again.has_value ()) << where (again);
    EXPECT_NE (again->id, first.id);
    EXPECT_EQ (again->serial, 1);
    EXPECT_EQ (again->total, "2500.00");
    EXPECT_EQ (m_company->voucher (again->voucher)->documents.size (), 1u);
    EXPECT_EQ (code (m_company->voucher (first.voucher)), "voucher.not-found");
    EXPECT_EQ (where (invoicing ().bill (first.id)), "invoice.not-found@");
    expect_agreement ();

    auto gone {invoicing ().withdraw_bill (again->id, {}, again->etag)};
    ASSERT_TRUE (gone.has_value ()) << where (gone);
    EXPECT_FALSE (gone->has_value ());
    EXPECT_EQ (inbox (), (std::vector<std::string> {"a.pdf"}));
    EXPECT_EQ (listed ({}), "A-18:1250.00");
    open_again ();
    EXPECT_EQ (listed ({}), "A-18:1250.00");
    expect_agreement ();
    expect_sound ();
}

/* Whoever sends money to a new number is told that it is new. */
TEST_P (BillTest, a_supplier_that_is_paid_in_another_way)
{
    auto bill {entered (content ())};
    EXPECT_FALSE (bill.pay_to_changed);
    PartyContent changed {m_supplier};
    changed.pay_to.bankgiro = "5555-5551";
    changed.pay_to.iban = "SE4550000000058398257466";
    auto supplier {invoicing ().update_party (PartyKind::Supplier, m_supplier.id,
                                              changed, m_supplier.etag)};
    ASSERT_TRUE (supplier.has_value ()) << where (supplier);
    for (int again {0}; again < 2; ++again)
    {
        EXPECT_TRUE (invoicing ().bill (bill.id)->pay_to_changed);
        auto page {invoicing ().bills ({.open = true})};
        ASSERT_TRUE (page.has_value () && page->items.size () == 1);
        EXPECT_TRUE (page->items[0].pay_to_changed);
        EXPECT_EQ (page->items[0].pay_to.bankgiro, "5555-5551");
        open_again ();
    }
    /* The history says from what to what, and of an IBAN only the end. */
    auto history {m_company->history (10, "", true)};
    ASSERT_TRUE (history.has_value ());
    std::string text;
    for (const auto& event : history->items)
        if (event.text.find ("5555-5551") != std::string::npos)
            text = event.text;
    EXPECT_NE (text.find ("bankgiro 991-2346"), std::string::npos) << text;
    EXPECT_NE (text.find ("bankgiro 5555-5551, IBAN …7466"), std::string::npos) << text;
    EXPECT_EQ (text.find ("SE45"), std::string::npos) << text;
    /* What is entered from now on goes there from the start. */
    EXPECT_FALSE (entered (content ("A-18")).pay_to_changed);
    changed.name = "Leverantören i Lund AB";
    supplier = invoicing ().update_party (PartyKind::Supplier, m_supplier.id, changed,
                                          supplier->etag);
    ASSERT_TRUE (supplier.has_value ()) << where (supplier);
    expect_sound ();
}

TEST_P (BillTest, taken_back_when_it_is_posted)
{
    auto bill {entered (content ())};
    ASSERT_TRUE (lock ("2026-02-28"));
    bill = *invoicing ().bill (bill.id);
    EXPECT_FALSE (bill.voucher_label.empty ());
    EXPECT_EQ (where (invoicing ().replace_bill (bill.id, content (), bill.etag)),
               "supplier-invoice.posted@");
    EXPECT_EQ (where (invoicing ().withdraw_bill (
                   bill.id, {"2026-02-20", "Fel företag"}, bill.etag)),
               "voucher.date-locked@date");
    auto left {invoicing ().withdraw_bill (bill.id, {"2026-03-05", "Fel företag"},
                                           bill.etag)};
    ASSERT_TRUE (left.has_value ()) << where (left);
    ASSERT_TRUE (left->has_value ());
    EXPECT_TRUE ((*left)->voided);
    EXPECT_EQ ((*left)->open, "0.00");
    EXPECT_TRUE ((*left)->settled.empty ());
    auto corrected {*m_company->voucher (
        m_company->voucher (bill.voucher)->corrected_by)};
    ASSERT_TRUE (corrected.of.has_value ());
    EXPECT_EQ (corrected.of->id, bill.id);
    for (int again {0}; again < 2; ++again)
    {
        EXPECT_EQ (listed ({}), "A-17:0.00");
        EXPECT_EQ (listed ({.open = true}), "");
        EXPECT_TRUE (invoicing ().payments ({})->items.empty ());
        auto now {*invoicing ().bill (bill.id)};
        EXPECT_EQ (where (invoicing ().withdraw_bill (bill.id, {}, now.etag)),
                   "supplier-invoice.voided@");
        EXPECT_EQ (invoicing ().payables ("2026-03-04", "")->total, "1250.00");
        EXPECT_EQ (invoicing ().payables ("2026-03-05", "")->total, "0.00");
        expect_agreement ("2026-03-04");
        expect_agreement ();
        open_again ();
    }
    /* Entered as it should have been: the period is posted. */
    auto later {worked (content ())};
    EXPECT_EQ (later.booked, "2026-03-01");
    EXPECT_EQ (later.due, "2026-03-02");
    EXPECT_EQ (later.remarks,
               (std::vector<std::string> {"supplier-invoice.booked-later"}));
    auto wanted {content ()};
    wanted.booked = "2026-02-28";
    EXPECT_EQ (stops (wanted), "voucher.date-locked@booked");
    EXPECT_EQ (entered (content ()).serial, 2);
    expect_agreement ("2026-02-28");
    expect_agreement ();
    expect_sound ();
}

TEST_P (BillTest, credit_notes_and_the_list)
{
    auto bill {entered (content ())};
    auto note {content ("K-1", "500", "2026-02-12")};
    note.credits = bill.id;
    EXPECT_EQ (stops (note), "request.invalid@credits");
    note.credit = true;
    note.supplier.clear ();
    auto credit {entered (note)};
    EXPECT_EQ (credit.due, "");
    EXPECT_EQ (posting (credit.voucher), "2440 500.00, 2641 -100.00, 5010 -400.00");
    EXPECT_EQ (credit.open, "0.00");
    auto now {*invoicing ().bill (bill.id)};
    EXPECT_EQ (now.open, "750.00");
    ASSERT_EQ (now.credit_notes.size (), 1u);
    EXPECT_EQ (now.credit_notes[0].number, "K-1");
    EXPECT_EQ (now.settled[0].type, "offset");
    EXPECT_EQ (where (invoicing ().withdraw_bill (bill.id, {}, now.etag)),
               "invoice.settled@");
    note.number = "K-2";
    note.credits = credit.id;
    EXPECT_EQ (stops (note), "invoice.is-credit@credits");

    /* One that credits nothing here, offset later. */
    note = content ("K-3", "100", "2026-02-13");
    note.credit = true;
    auto loose {entered (note)};
    EXPECT_EQ (loose.open, "100.00");
    auto offset {invoicing ().create_payment (
        {.type = "offset", .date = "2026-02-14",
         .parts = {{bill.id, ""}, {loose.id, ""}}})};
    ASSERT_TRUE (offset.has_value ()) << where (offset);
    EXPECT_EQ (invoicing ().bill (bill.id)->open, "650.00");

    entered (content ("B-1", "125", "2026-01-15")); /* Due 2026-02-04. */
    auto late {content ("B-2", "250", "2026-01-20")};
    late.due = "2026-01-25";
    entered (late);
    EXPECT_EQ (listed ({}), "K-3:0.00 K-1:0.00 A-17:650.00 B-2:250.00 B-1:125.00");
    EXPECT_EQ (listed ({.open = true, .order = "due"}),
               "B-2:250.00 B-1:125.00 A-17:650.00");
    EXPECT_EQ (listed ({.text = "b-", .supplier = m_supplier.id,
                        .from = "2026-01-16", .to = "2026-01-31"}), "B-2:250.00");
    EXPECT_EQ (listed ({.text = "leverant", .limit = 1}), "K-3:0.00");
    for (auto order : {"date", "due"})
    {
        std::string all, after;
        do
        {
            auto page {*invoicing ().bills ({.order = order, .limit = 2,
                                             .after = after})};
            for (const auto& row : page.items)
                all += row.number + " ";
            after = page.next;
        } while (!after.empty ());
        EXPECT_EQ (all, order == std::string {"date"} ? "K-3 K-1 A-17 B-2 B-1 "
                                                      : "B-2 B-1 K-1 K-3 A-17 ");
    }
    EXPECT_EQ (listed ({.after = "x"}), "cursor.invalid@after");
    EXPECT_EQ (listed ({.order = "x"}), "request.invalid@order");
    expect_agreement ();
    expect_sound ();
}

TEST_P (BillTest, posted_by_another_program)
{
    ASSERT_TRUE (enter ("2026-01-31", "Skulden", "800", "5010", "2440"));
    ExistingBill old;
    old.supplier = m_supplier.id;
    old.number = "88";
    old.date = "2025-12-20";
    old.total = "1000";
    old.open = "800";
    auto bill {invoicing ().enter_existing (old)};
    ASSERT_TRUE (bill.has_value ()) << where (bill);
    EXPECT_TRUE (bill->existing);
    EXPECT_EQ (bill->due, "2026-01-09");
    EXPECT_EQ (bill->open, "800.00");
    expect_agreement ();
    EXPECT_EQ (where (invoicing ().replace_bill (bill->id, content (), bill->etag)),
               "invoice.existing@");
    ASSERT_TRUE (invoicing ().create_payment ({.date = "2026-02-01",
                                               .parts = {{bill->id, ""}}}));
    expect_agreement ();
    old.number = "89";
    old.open = "1001";
    EXPECT_EQ (where (invoicing ().enter_existing (old)), "invoice.open-invalid@open");
    old.open.clear ();
    auto other {*invoicing ().enter_existing (old)};
    EXPECT_EQ (other.serial, 2);
    EXPECT_FALSE (invoicing ().withdraw_bill (other.id, {}, other.etag)->has_value ());
    expect_sound ();
}

/* Whatever is done, what is owed comes to what the books have. */
TEST_P (BillTest, agrees_with_the_books_after_anything)
{
    std::mt19937 random {20261224};
    auto up_to {[&] (int most)
                { return std::uniform_int_distribution {1, most} (random); }};
    std::vector<std::string> ids;
    int done {0};
    for (int step {0}; step < 60; ++step)
    {
        auto date {"2026-" + std::string (step < 30 ? "04-" : "05-") +
                   std::to_string (10 + step % 20)};
        auto nth {[&] { return static_cast<size_t> (
                            up_to (static_cast<int> (ids.size ()))) - 1; }};
        auto action {ids.size () < 4 ? 1 : up_to (8)};
        auto amount {std::to_string (up_to (5000)) + "." +
                     std::to_string (10 + up_to (89))};
        if (action <= 2)
        {
            bool euro {up_to (3) == 1};
            auto wanted {content (std::to_string (step), amount, date)};
            wanted.currency = euro ? "EUR" : "";
            wanted.rate = euro ? "11." + std::to_string (up_to (999)) : "";
            ids.push_back (entered (wanted).id);
            continue;
        }
        auto at {nth ()};
        auto bill {*invoicing ().bill (ids[at])};
        if (action == 3 && !bill.credit && !bill.voided)
        {
            auto note {content (std::to_string (step), amount, date)};
            note.credit = true;
            note.credits = bill.id;
            note.rate = bill.rate;
            ids.push_back (entered (note).id);
            ++done;
            continue;
        }
        if (action == 4)
        {
            if (auto all {invoicing ().payments ({.limit = 3})->items}; !all.empty ())
                done += invoicing ().undo_payment (all.back ().id, {date, "Fel"},
                                                   all.back ().etag).has_value ();
            continue;
        }
        if (action == 5)
        {
            auto left {invoicing ().withdraw_bill (bill.id, {date, "Fel"}, bill.etag)};
            if (left && !*left)
                ids.erase (ids.begin () + static_cast<std::ptrdiff_t> (at));
            done += left.has_value ();
            continue;
        }
        NewPayment payment {.date = date, .parts = {{bill.id, ""}}};
        if (action == 6)
        {
            payment.type = "offset";
            payment.parts.push_back ({ids[nth ()], ""});
        }
        else
            payment.amount = std::string (bill.credit ? "-" : "") +
                std::to_string (up_to (20000));
        done += invoicing ().create_payment (payment).has_value ();
        if (step == 35)
        {
            ASSERT_TRUE (lock ("2026-04-30"));
        }
    }
    EXPECT_GT (done, 15);
    expect_agreement ();
    expect_agreement ("2026-04-20");
    open_again ();
    expect_agreement ();
    expect_sound ();
}

INSTANTIATE_TEST_SUITE_P (Storage, BillTest, ::testing::ValuesIn (storages ()));
