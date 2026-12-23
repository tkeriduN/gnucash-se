// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-payments.cpp
 *  @brief What settles invoices, and what is left of them, through
 *  gcse::Invoicing.
 */

#include "invoicing-fixture.hpp"

#include <random>

class PaymentTest : public InvoiceTest
{
protected:
    void SetUp () override
    {
        ASSERT_NO_FATAL_FAILURE (InvoiceTest::SetUp ());
        for (const auto& [number, name] :
             {std::pair {"6570", "Bankavgifter"}, {"6351", "Kundförluster"},
              {"7960", "Kursförluster"}})
            add_account (number, name, "expense");
        add_account ("8313", "Ränteintäkter", "income");
        add_account ("3960", "Kursvinster", "income");
    }

    /* One line without VAT: of as much as is said. */
    Invoice invoice_of (const std::string& amount, const std::string& date = "2026-02-10",
                        const std::string& currency = "", const std::string& rate = "")
    {
        auto made {content ()};
        made.date = date;
        made.currency = currency;
        made.rate = rate;
        made.lines = {{.text = "Rådgivning", .quantity = "1", .price = amount,
                       .vat = "exempt"}};
        auto done {issued (made)};
        EXPECT_TRUE (done.has_value ()) << where (done);
        return done ? *done : Invoice {};
    }

    Result<Payment> pay (NewPayment payment)
    {
        if (payment.date.empty () && payment.type != "linked")
            payment.date = "2026-03-01";
        return invoicing ().create_payment (payment);
    }

    std::string open (const std::string& id)
    {
        return invoicing ().invoice (id)->open;
    }

    /* The report agrees with the books, whatever has been done. */
    void expect_agreement (const std::string& date = "2026-12-31")
    {
        auto report {invoicing ().receivables (date, "")};
        ASSERT_TRUE (report.has_value ()) << where (report);
        EXPECT_EQ (report->difference, "0.00") << report->total << " " << report->ledger;
    }
};

TEST_P (PaymentTest, paid_in_parts_and_then_all_but_some_ore)
{
    auto invoice {*issued (content ())}; /* 1 355.99 */
    EXPECT_EQ (invoice.open, "1355.99");
    EXPECT_EQ (invoice.open_value, "");

    auto worked {invoicing ().work_out (NewPayment {
        .date = "2026-03-01", .amount = "355.99", .parts = {{invoice.id, ""}}})};
    ASSERT_TRUE (worked.has_value ()) << where (worked);
    EXPECT_EQ (worked->parts[0].amount, "355.99");
    EXPECT_EQ (worked->parts[0].open, "1000.00");
    EXPECT_EQ (worked->lines[0].number, "1930");
    EXPECT_EQ (open (invoice.id), "1355.99"); /* Nothing has been done. */

    auto first {pay ({.amount = "355.99", .parts = {{invoice.id, ""}}})};
    ASSERT_TRUE (first.has_value ()) << where (first);
    EXPECT_EQ (first->name, "Kund AB");
    EXPECT_EQ (first->parts[0].number, "F-001");
    EXPECT_EQ (posting (first->voucher), "1510 -355.99, 1930 355.99");
    auto rest {pay ({.date = "2026-03-02", .amount = "1000.45",
                     .parts = {{invoice.id, ""}}})};
    ASSERT_TRUE (rest.has_value ()) << where (rest);
    EXPECT_EQ (rest->rounding, "0.45");
    EXPECT_EQ (posting (rest->voucher), "1510 -1000.00, 1930 1000.45, 3740 -0.45");
    for (int again {0}; again < 2; ++again)
    {
        auto now {*invoicing ().invoice (invoice.id)};
        EXPECT_EQ (now.open, "0.00");
        ASSERT_EQ (now.settled.size (), 2u);
        EXPECT_EQ (now.settled[0].amount, "355.99");
        EXPECT_EQ (now.settled[1].id, rest->id);
        auto voucher {*m_company->voucher (rest->voucher)};
        ASSERT_TRUE (voucher.of.has_value ());
        EXPECT_EQ (voucher.of->kind, "payment");
        EXPECT_EQ (voucher.of->id, rest->id);
        EXPECT_EQ (code (m_company->delete_voucher (voucher.id, voucher.etag)),
                   "voucher.of-payment");
        open_again ();
    }
    EXPECT_EQ (where (pay ({.parts = {{invoice.id, ""}}})),
               "payment.nothing-open@parts[0].amount");
    /* The report of the day between them. */
    auto between {*invoicing ().receivables ("2026-03-01", "")};
    ASSERT_EQ (between.parties.size (), 1u);
    EXPECT_EQ (between.parties[0].items[0].open, "1000.00");
    EXPECT_EQ (between.difference, "0.00");
    expect_agreement ();
    expect_sound ();
}

TEST_P (PaymentTest, several_with_a_charge_and_interest)
{
    auto one {invoice_of ("1000")}, other {invoice_of ("500")};
    NewPayment wanted {.amount = "1510", .charge = "15", .interest = "25",
                       .note = "Autogiro",
                       .parts = {{one.id, ""}, {other.id, "500.00"}}};
    auto paid {pay (wanted)};
    ASSERT_TRUE (paid.has_value ()) << where (paid);
    EXPECT_EQ (posting (paid->voucher),
               "1510 -1500.00, 1930 1510.00, 6570 15.00, 8313 -25.00");
    EXPECT_EQ (paid->rounding, "");
    EXPECT_EQ (paid->note, "Autogiro");

    /* What has been paid of an invoice is not all of it any more. */
    EXPECT_EQ (invoicing ().payments ({.invoice = one.id})->items.size (), 1u);
    EXPECT_EQ (invoicing ().payments ({.party = m_buyer.id})->items.size (), 1u);
    EXPECT_EQ (invoicing ().payments ({.party = "x"})->items.size (), 0u);
    EXPECT_EQ (invoicing ().payments ({.from = "2026-03-02"})->items.size (), 0u);
    EXPECT_EQ (where (invoicing ().payments ({.after = "x"})), "cursor.invalid@after");
    expect_agreement ();
    expect_sound ();
}

TEST_P (PaymentTest, what_is_wrong_is_refused)
{
    auto invoice {invoice_of ("1000")};
    auto draft {*invoicing ().create_invoice (content ())};
    PartyContent buyer;
    buyer.name = "En annan";
    buyer.address = {"Gatan 1", "111 11", "Umeå", ""};
    auto another {content ()};
    another.customer = invoicing ().create_party (PartyKind::Customer, buyer)->id;
    auto of_another {*issued (another)};
    using N = NewPayment;
    auto wrong {[&] (N payment)
                {
                    if (payment.parts.empty ())
                        payment.parts = {{invoice.id, ""}};
                    return where (pay (payment));
                }};
    EXPECT_EQ (where (pay ({})), "payment.no-parts@parts");
    EXPECT_EQ (wrong ({.type = "gift"}), "request.invalid@type");
    EXPECT_EQ (wrong ({.date = "2026-02-30"}), "date.invalid@date");
    EXPECT_EQ (wrong ({.account = "x"}), "account.not-found@account");
    EXPECT_EQ (wrong ({.amount = "1,5"}), "amount.invalid@amount");
    EXPECT_EQ (wrong ({.charge = "-1"}), "amount.invalid@charge");
    EXPECT_EQ (wrong ({.interest = "-1"}), "amount.invalid@interest");
    EXPECT_EQ (wrong ({.type = "loss", .amount = "1"}), "request.invalid@amount");
    EXPECT_EQ (wrong ({.parts = {{"x", ""}}}), "invoice.not-found@parts[0].invoice");
    EXPECT_EQ (wrong ({.parts = {{draft.id, ""}}}),
               "invoice.not-issued@parts[0].invoice");
    EXPECT_EQ (wrong ({.parts = {{invoice.id, "1"}, {invoice.id, "2"}}}),
               "payment.invoice-twice@parts[1].invoice");
    EXPECT_EQ (wrong ({.parts = {{invoice.id, ""}, {of_another.id, ""}}}),
               "payment.several-customers@parts[1].invoice");
    EXPECT_EQ (wrong ({.parts = {{invoice.id, "-1"}}}),
               "payment.part-invalid@parts[0].amount");
    EXPECT_EQ (wrong ({.amount = "900", .parts = {{invoice.id, "1000"}}}),
               "payment.difference@amount");
    EXPECT_EQ (wrong ({.type = "loss", .parts = {{invoice.id, "1000.01"}}}),
               "payment.part-too-large@parts[0].amount");
    EXPECT_EQ (wrong ({.type = "offset"}), "payment.offset-unbalanced@parts");
    EXPECT_EQ (wrong ({.type = "linked", .voucher = "x"}), "voucher.not-found@voucher");
    EXPECT_EQ (wrong ({.type = "linked", .voucher = invoice.voucher}),
               "payment.voucher-of-invoice@voucher");
    ASSERT_TRUE (enter ("2026-02-01", "Hyra", "1.00", "5010", "1930"));
    ASSERT_TRUE (lock ("2026-03-31"));
    EXPECT_EQ (wrong ({}), "voucher.date-locked@date");
    EXPECT_EQ (open (invoice.id), "1000.00");
    EXPECT_EQ (invoicing ().payments ({})->items.size (), 0u);
    expect_sound ();
}

TEST_P (PaymentTest, too_much_is_given_back_or_moved)
{
    auto one {invoice_of ("1000")}, other {invoice_of ("300")};
    auto paid {pay ({.amount = "1200", .parts = {{one.id, ""}}})};
    ASSERT_TRUE (paid.has_value ()) << where (paid);
    EXPECT_EQ (open (one.id), "-200.00");
    EXPECT_EQ (posting (paid->voucher), "1510 -1200.00, 1930 1200.00");
    /* 150 of it for the other invoice, and the rest to the customer. */
    auto moved {pay ({.type = "offset",
                      .parts = {{one.id, "-150"}, {other.id, "150"}}})};
    ASSERT_TRUE (moved.has_value ()) << where (moved);
    EXPECT_EQ (moved->voucher, "");
    EXPECT_EQ (open (one.id), "-50.00");
    EXPECT_EQ (open (other.id), "150.00");
    EXPECT_EQ (where (pay ({.parts = {{one.id, "-50.01"}}})),
               "payment.part-invalid@parts[0].amount");
    auto back {pay ({.parts = {{one.id, ""}}})};
    ASSERT_TRUE (back.has_value ()) << where (back);
    EXPECT_EQ (back->amount, "-50.00");
    EXPECT_EQ (posting (back->voucher), "1510 50.00, 1930 -50.00");
    EXPECT_EQ (open (one.id), "0.00");
    expect_agreement ();
    expect_sound ();
}

TEST_P (PaymentTest, a_credit_note_settles_what_it_credits)
{
    auto invoice {invoice_of ("1000")};
    ASSERT_TRUE (pay ({.amount = "700", .parts = {{invoice.id, ""}}}));
    auto note {invoicing ().credit_invoice (invoice.id)};
    InvoiceContent content {*note};
    content.date = "2026-02-20";
    content.lines[0].quantity = "0.5";
    note = invoicing ().update_invoice (note->id, content, note->etag);
    note = invoicing ().issue_invoice (note->id, note->etag);
    ASSERT_TRUE (note.has_value ()) << where (note);
    /* 300 was open of the invoice; 200 is to be paid back. */
    EXPECT_EQ (open (invoice.id), "0.00");
    EXPECT_EQ (note->open, "200.00");
    ASSERT_EQ (note->settled.size (), 1u);
    EXPECT_EQ (note->settled[0].type, "offset");
    EXPECT_EQ (note->settled[0].amount, "300.00");
    auto report {*invoicing ().receivables ("2026-12-31", "")};
    EXPECT_EQ (report.total, "-200.00");
    EXPECT_TRUE (report.parties[0].items[0].credit);
    auto back {pay ({.parts = {{note->id, ""}}})};
    ASSERT_TRUE (back.has_value ()) << where (back);
    EXPECT_EQ (back->amount, "-200.00");
    EXPECT_EQ (posting (back->voucher), "1510 200.00, 1930 -200.00");

    /* One can be offset against another invoice, once it is free. */
    auto undone {invoicing ().undo_payment (back->id, {}, back->etag)};
    ASSERT_TRUE (undone.has_value ()) << where (undone);
    EXPECT_FALSE (undone->has_value ());
    auto other {invoice_of ("120")};
    auto offset {pay ({.type = "offset", .parts = {{note->id, ""}, {other.id, ""}}})};
    ASSERT_TRUE (offset.has_value ()) << where (offset);
    EXPECT_EQ (offset->parts[0].amount, "120.00");
    EXPECT_EQ (open (note->id), "80.00");
    EXPECT_EQ (open (other.id), "0.00");
    expect_agreement ();
    expect_sound ();
}

TEST_P (PaymentTest, in_another_currency)
{
    auto invoice {invoice_of ("100", "2026-02-10", "EUR", "11")};
    EXPECT_EQ (invoice.open, "100.00");
    EXPECT_EQ (invoice.open_value, "1100.00");
    EXPECT_EQ (where (pay ({.parts = {{invoice.id, ""}}})),
               "payment.amount-missing@amount");
    auto part {pay ({.amount = "345", .parts = {{invoice.id, "30"}}})};
    ASSERT_TRUE (part.has_value ()) << where (part);
    EXPECT_EQ (part->exchange, "15.00");
    EXPECT_EQ (posting (part->voucher), "1510 -330.00, 1930 345.00, 3960 -15.00");
    auto rest {pay ({.amount = "750", .charge = "10", .parts = {{invoice.id, ""}}})};
    ASSERT_TRUE (rest.has_value ()) << where (rest);
    EXPECT_EQ (rest->exchange, "-10.00");
    EXPECT_EQ (posting (rest->voucher),
               "1510 -770.00, 1930 750.00, 6570 10.00, 7960 10.00");
    EXPECT_EQ (invoicing ().invoice (invoice.id)->open_value, "0.00");

    /* A credit note with the same rate needs no voucher of its own; two that
     * are not worth the same in the books do. */
    auto at_11 {invoice_of ("100", "2026-02-11", "EUR", "11")};
    ExistingInvoice what;
    what.customer = m_buyer.id;
    what.number = "K1";
    what.credit = true;
    what.date = "2026-01-10";
    what.total = "100";
    what.currency = "EUR";
    what.value = "1080";
    auto note {invoicing ().enter_existing (what)};
    ASSERT_TRUE (note.has_value ()) << where (note);
    auto offset {pay ({.type = "offset", .parts = {{at_11.id, ""}, {note->id, ""}}})};
    ASSERT_TRUE (offset.has_value ()) << where (offset);
    EXPECT_EQ (offset->exchange, "-20.00");
    EXPECT_EQ (posting (offset->voucher), "1510 -20.00, 7960 20.00");
    expect_sound ();
}

TEST_P (PaymentTest, a_loss_takes_the_vat_back)
{
    auto invoice {*issued (content ())}; /* VAT 250.00 and 6.00 of 1 355.99. */
    auto lost {pay ({.type = "loss", .note = "Konkurs", .parts = {{invoice.id, ""}}})};
    ASSERT_TRUE (lost.has_value ()) << where (lost);
    EXPECT_EQ (posting (lost->voucher),
               "1510 -1355.99, 2611 250.00, 2631 6.00, 6351 1099.99");
    EXPECT_EQ (open (invoice.id), "0.00");
    /* Half of one that was paid to the other half. */
    auto second {*issued (content ())};
    ASSERT_TRUE (pay ({.amount = "1000", .parts = {{second.id, ""}}}));
    lost = pay ({.type = "loss", .parts = {{second.id, ""}}});
    ASSERT_TRUE (lost.has_value ()) << where (lost);
    EXPECT_EQ (posting (lost->voucher),
               "1510 -355.99, 2611 65.63, 2631 1.58, 6351 288.78");

    ExistingInvoice what;
    what.customer = m_buyer.id;
    what.number = "4711";
    what.date = "2025-12-10";
    what.total = "125";
    auto old {*invoicing ().enter_existing (what)};
    auto worked {invoicing ().work_out (NewPayment {.type = "loss",
                                                    .parts = {{old.id, ""}}})};
    EXPECT_EQ (worked->remarks,
               std::vector<std::string> {"payment.loss-without-vat"});
    expect_sound ();
}

TEST_P (PaymentTest, a_voucher_that_is_there_is_linked)
{
    auto one {invoice_of ("1000")}, other {invoice_of ("500")};
    auto voucher {*enter ("2026-03-05", "Inbetalning", "1400.00", "1930", "1510")};
    NewPayment wanted {.type = "linked", .voucher = voucher.id,
                       .parts = {{one.id, ""}}};
    auto link {pay (wanted)};
    ASSERT_TRUE (link.has_value ()) << where (link);
    EXPECT_EQ (link->date, "2026-03-05");
    EXPECT_EQ (link->voucher, voucher.id);
    EXPECT_EQ (open (one.id), "0.00");
    wanted.parts = {{other.id, ""}};
    EXPECT_EQ (where (pay (wanted)), "payment.voucher-differs@voucher");
    wanted.parts = {{other.id, "400"}};
    ASSERT_TRUE (pay (wanted));
    EXPECT_EQ (open (other.id), "100.00");
    open_again ();
    voucher = *m_company->voucher (voucher.id);
    EXPECT_EQ (voucher.of->kind, "payment");
    EXPECT_EQ (code (m_company->delete_voucher (voucher.id, voucher.etag)),
               "voucher.linked");
    expect_agreement ();
    expect_sound ();

    /* The link is taken away, posted or not, and the voucher stays. */
    ASSERT_TRUE (lock ("2026-03-31"));
    for (const auto& payment : invoicing ().payments ({})->items)
    {
        auto gone {invoicing ().undo_payment (payment.id, {}, payment.etag)};
        ASSERT_TRUE (gone.has_value ()) << where (gone);
        EXPECT_FALSE (gone->has_value ());
    }
    EXPECT_EQ (open (one.id), "1000.00");
    voucher = *m_company->voucher (voucher.id);
    EXPECT_FALSE (voucher.of.has_value ());
    expect_sound ();
}

TEST_P (PaymentTest, taken_back)
{
    auto invoice {invoice_of ("1000")};
    auto paid {*pay ({.amount = "1015", .interest = "15", .parts = {{invoice.id, ""}}})};
    EXPECT_EQ (where (invoicing ().undo_payment (paid.id, {}, "x")), "conflict@");
    /* As long as it is preliminary it goes, with its voucher. */
    auto undone {invoicing ().undo_payment (paid.id, {}, paid.etag)};
    ASSERT_TRUE (undone.has_value ()) << where (undone);
    EXPECT_FALSE (undone->has_value ());
    EXPECT_EQ (open (invoice.id), "1000.00");
    EXPECT_EQ (code (m_company->voucher (paid.voucher)), "voucher.not-found");
    EXPECT_EQ (where (invoicing ().payment (paid.id)), "payment.not-found@");

    paid = *pay ({.amount = "1015", .interest = "15", .parts = {{invoice.id, ""}}});
    ASSERT_TRUE (lock ("2026-03-31"));
    auto posted {*invoicing ().payment (paid.id)};
    EXPECT_NE (posted.voucher_label, "");
    EXPECT_EQ (where (invoicing ().undo_payment (paid.id, {"2026-03-31", ""},
                                                 posted.etag)),
               "voucher.date-locked@date");
    undone = invoicing ().undo_payment (paid.id, {"2026-04-02", "Fel kund"},
                                        posted.etag);
    ASSERT_TRUE (undone.has_value ()) << where (undone);
    ASSERT_TRUE (undone->has_value ());
    const auto& back {**undone};
    EXPECT_EQ (back.type, "undone");
    EXPECT_EQ (back.undoes, paid.id);
    EXPECT_EQ (back.amount, "-1015.00");
    EXPECT_EQ (posting (back.voucher), "1510 1000.00, 1930 -1015.00, 8313 15.00");
    open_again ();
    EXPECT_EQ (open (invoice.id), "1000.00");
    posted = *invoicing ().payment (paid.id);
    EXPECT_EQ (posted.undone_by, back.id);
    EXPECT_EQ (where (invoicing ().undo_payment (paid.id, {}, posted.etag)),
               "payment.undone@");
    EXPECT_EQ (m_company->voucher (paid.voucher)->corrected_by, back.voucher);
    EXPECT_EQ (invoicing ().receivables ("2026-04-01", "")->total, "0.00");
    EXPECT_EQ (invoicing ().receivables ("2026-04-02", "")->total, "1000.00");
    expect_agreement ();
    expect_sound ();
    ASSERT_TRUE (lock ("2026-04-30"));
    auto now {*invoicing ().payment (back.id)};
    EXPECT_EQ (where (invoicing ().undo_payment (now.id, {}, now.etag)),
               "payment.is-undone@");
    expect_sound ();
}

TEST_P (PaymentTest, open_items_by_age_and_the_list_of_them)
{
    auto early {invoice_of ("100", "2026-01-01")}; /* Due 2026-01-31. */
    auto late {invoice_of ("200", "2026-03-10")};  /* Due 2026-04-09. */
    auto paid {invoice_of ("300", "2026-03-11")};
    ASSERT_TRUE (pay ({.date = "2026-03-20", .parts = {{paid.id, ""}}}));
    using Texts = std::vector<std::string>;
    EXPECT_EQ (invoicing ().receivables ("2026-01-31", "")->ages,
               (Texts {"100.00", "0.00", "0.00", "0.00", "0.00"}));
    auto ages {[&] (const char* date)
               { return invoicing ().receivables (date, m_buyer.id)->ages; }};
    EXPECT_EQ (ages ("2026-02-01"), (Texts {"0.00", "100.00", "0.00", "0.00", "0.00"}));
    EXPECT_EQ (ages ("2026-03-02"), (Texts {"0.00", "100.00", "0.00", "0.00", "0.00"}));
    EXPECT_EQ (ages ("2026-03-15"), (Texts {"500.00", "0.00", "100.00", "0.00", "0.00"}));
    EXPECT_EQ (ages ("2026-05-02"), (Texts {"0.00", "200.00", "0.00", "0.00", "100.00"}));
    EXPECT_EQ (invoicing ().receivables ("2026-05-02", m_buyer.id)->accounts.size (), 0u);
    EXPECT_EQ (where (invoicing ().receivables ("", "x")),
               "customer.not-found@customer");
    auto numbers {[&] (const InvoiceQuery& query)
                  {
                      std::string all;
                      for (const auto& row : invoicing ().invoices (query)->items)
                          all += row.number + ":" + row.open + " ";
                      return all;
                  }};
    EXPECT_EQ (numbers ({.open = true}), "F-002:200.00 F-001:100.00 ");
    EXPECT_EQ (numbers ({}), "F-003:0.00 F-002:200.00 F-001:100.00 ");
    EXPECT_EQ (numbers ({.to = "2026-01-31", .overdue = true}), "F-001:100.00 ");
}

TEST_P (PaymentTest, what_was_sold_to_the_eu)
{
    PartyContent buyer;
    buyer.name = "Käufer GmbH";
    buyer.address = {"Hauptstrasse 1", "10115", "Berlin", "DE"};
    buyer.vat = "eu";
    buyer.vat_number = "DE123456789";
    buyer.currency = "EUR";
    auto made {content ()};
    made.customer = invoicing ().create_party (PartyKind::Customer, buyer)->id;
    made.rate = "10";
    made.lines = {{.text = "Consulting", .quantity = "2", .price = "100",
                   .vat = "eu-services"}};
    auto sold {issued (made)};
    ASSERT_TRUE (sold.has_value ()) << where (sold);
    auto note {invoicing ().credit_invoice (sold->id)};
    InvoiceContent half {*note};
    half.date = "2026-03-02";
    half.lines[0].quantity = "0.5";
    note = invoicing ().update_invoice (note->id, half, note->etag);
    ASSERT_TRUE (invoicing ().issue_invoice (note->id, note->etag));
    ASSERT_TRUE (issued (content ())); /* Within Sweden. */
    auto report {*invoicing ().eu_sales ("2026-01-01", "2026-03-31")};
    ASSERT_EQ (report.buyers.size (), 1u);
    EXPECT_EQ (report.buyers[0].vat_number, "DE123456789");
    EXPECT_EQ (report.buyers[0].services, "1500.00");
    EXPECT_EQ (report.goods, "0.00");
    EXPECT_EQ (invoicing ().eu_sales ("2026-03-01", "2026-03-31")->services, "-500.00");
    EXPECT_EQ (where (invoicing ().eu_sales ("", "2026-03-31")), "date.invalid@from");
    EXPECT_EQ (where (invoicing ().eu_sales ("2026-04-01", "2026-03-31")),
               "date.invalid@to");
}

/* Whatever is done, what is open comes to what the books have. */
TEST_P (PaymentTest, agrees_with_the_books_after_anything)
{
    std::mt19937 random {20261223};
    auto up_to {[&] (int most)
                { return std::uniform_int_distribution {1, most} (random); }};
    std::vector<std::string> ids;
    int done {0};
    for (int step {0}; step < 60; ++step)
    {
        auto date {"2026-" + std::string (step < 30 ? "04-" : "05-") +
                   std::to_string (10 + step % 20)};
        auto any {[&] { return ids[static_cast<size_t> (
                            up_to (static_cast<int> (ids.size ()))) - 1]; }};
        auto action {ids.size () < 4 ? 1 : up_to (8)};
        if (action <= 2)
        {
            bool euro {up_to (3) == 1};
            ids.push_back (invoice_of (std::to_string (up_to (5000)) + "." +
                                           std::to_string (10 + up_to (89)),
                                       date, euro ? "EUR" : "",
                                       euro ? "11." + std::to_string (up_to (999)) : "")
                               .id);
            continue;
        }
        auto id {any ()};
        auto invoice {*invoicing ().invoice (id)};
        if (action == 3 && !invoice.credit)
        {
            if (auto note {invoicing ().credit_invoice (id)})
            {
                InvoiceContent content {*note};
                content.date = date;
                if (content.lines[0].quantity == "1")
                    content.lines[0].quantity = "0.3333";
                note = invoicing ().update_invoice (note->id, content, note->etag);
                ASSERT_TRUE (note.has_value ()) << where (note);
                note = invoicing ().issue_invoice (note->id, note->etag);
                ASSERT_TRUE (note.has_value ()) << where (note);
                ids.push_back (note->id);
                ++done;
            }
            continue;
        }
        if (action == 4)
        {
            auto all {invoicing ().payments ({.limit = 3})->items};
            if (!all.empty ())
                done += invoicing ().undo_payment (all.back ().id, {date, "Fel"},
                                                   all.back ().etag).has_value ();
            continue;
        }
        NewPayment payment {.date = date, .parts = {{id, ""}}};
        if (action == 5)
            payment.type = "loss";
        else if (action == 6)
        {
            payment.type = "offset";
            payment.parts.push_back ({any (), ""});
        }
        else
            payment.amount = std::string (invoice.credit ? "-" : "") +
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

INSTANTIATE_TEST_SUITE_P (Storage, PaymentTest, ::testing::ValuesIn (storages ()));
