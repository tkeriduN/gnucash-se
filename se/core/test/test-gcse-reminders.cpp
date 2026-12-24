// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-reminders.cpp
 *  @brief That invoices were sent, and that they are asked for again, through
 *  gcse::Invoicing. How interest is reckoned is in test-gcse-invoice-rules.cpp.
 */

#include "invoicing-fixture.hpp"

#include <algorithm>

class ReminderTest : public InvoiceTest
{
protected:
    void SetUp () override
    {
        ASSERT_NO_FATAL_FAILURE (InvoiceTest::SetUp ());
        add_account ("8313", "Ränteintäkter", "income");
        add_account ("3990", "Övriga ersättningar", "income");
    }

    void change_settings (std::function<void (InvoiceSettingsContent&)> change)
    {
        EXPECT_EQ (wrong_settings (std::move (change)), "");
    }

    /* 1 000 without VAT, due on 2026-03-12. */
    Invoice invoice_of_a_thousand (const std::string& currency = "")
    {
        auto made {content ()};
        made.currency = currency;
        if (!currency.empty ())
            made.rate = "11";
        made.lines = {{.text = "Rådgivning", .quantity = "1", .price = "1000",
                       .vat = "exempt"}};
        auto done {issued (made)};
        EXPECT_TRUE (done.has_value ()) << where (done);
        return done ? *done : Invoice {};
    }

    static bool has (const std::vector<std::string>& remarks, const std::string& code)
    {
        return std::ranges::find (remarks, code) != remarks.end ();
    }

    /* The texts of the processing history, the latest first. */
    std::vector<std::string> told ()
    {
        std::vector<std::string> all;
        for (const auto& event : m_company->history (20, "", true)->items)
            all.push_back (event.text);
        return all;
    }
};

TEST_P (ReminderTest, sent_is_said_once_for_a_message)
{
    auto draft {*invoicing ().create_invoice (content ())};
    EXPECT_EQ (where (invoicing ().add_delivery (draft.id, {})), "invoice.not-issued@");
    EXPECT_EQ (where (invoicing ().add_delivery ("x", {})), "invoice.not-found@");
    auto invoice {invoice_of_a_thousand ()};
    EXPECT_TRUE (invoice.deliveries.empty ());
    NewDelivery mailed {.date = "2026-02-11", .to = {"karin@example.com"},
                        .message_id = "<1@example.com>"};
    auto first {invoicing ().add_delivery (invoice.id, mailed)};
    ASSERT_TRUE (first.has_value ()) << where (first);
    EXPECT_EQ (first->way, "mail");
    EXPECT_EQ (invoicing ().add_delivery (invoice.id, mailed)->id, first->id);
    EXPECT_EQ (where (invoicing ().add_delivery (invoice.id, {.way = "pigeon"})),
               "request.invalid@way");
    EXPECT_EQ (where (invoicing ().add_delivery (invoice.id, {.date = "2026-02-31"})),
               "date.invalid@date");
    EXPECT_EQ (where (invoicing ().add_delivery (invoice.id, {.reminder = "x"})),
               "reminder.not-found@reminder");
    ASSERT_TRUE (invoicing ().add_delivery (invoice.id, {.way = "post",
                                                         .date = "2026-02-13"}));
    /* Whom it was sent to is with the invoice, and not in the history. */
    for (const auto& text : told ())
        EXPECT_EQ (text.find ("karin@"), std::string::npos) << text;
    for (int again {0}; again < 2; ++again)
    {
        auto now {*invoicing ().invoice (invoice.id)};
        ASSERT_EQ (now.deliveries.size (), 2u);
        EXPECT_EQ (now.deliveries[0].to[0], "karin@example.com");
        EXPECT_EQ (now.deliveries[0].message_id, "<1@example.com>");
        EXPECT_FALSE (now.deliveries[0].made_by.empty ());
        for (const auto& row : invoicing ().invoices ({})->items)
            EXPECT_EQ (row.sent, row.id == invoice.id ? "2026-02-13" : "");
        open_again ();
    }
    expect_sound ();
}

TEST_P (ReminderTest, asks_for_interest_and_a_fee_that_were_agreed)
{
    change_settings ([] (auto& chosen) { chosen.reminder_fee = "60"; });
    auto invoice {invoice_of_a_thousand ()};
    EXPECT_EQ (invoice.seller->late_interest, "law");
    EXPECT_EQ (invoice.seller->reminder_fee, "60.00");
    /* What is chosen afterwards is not what this one was issued with. */
    change_settings ([] (auto& chosen) {
        chosen.reminder_fee = "";
        chosen.late_interest = "none";
        chosen.reminder_days = 14;
    });
    EXPECT_EQ (where (invoicing ().work_out (invoice.id, {.date = "2026-03-12"})),
               "reminder.not-overdue@date");
    auto worked {invoicing ().work_out (invoice.id, NewReminder {.date = "2026-04-11"})};
    ASSERT_TRUE (worked.has_value ()) << where (worked);
    EXPECT_EQ (worked->ordinal, 1);
    EXPECT_EQ (worked->due, "2026-04-25");
    ASSERT_EQ (worked->periods.size (), 1u);
    EXPECT_EQ (worked->periods[0].from, "2026-03-13");
    EXPECT_EQ (worked->periods[0].days, 30);
    EXPECT_EQ (worked->periods[0].rate, "10");
    EXPECT_EQ (worked->interest, "8.22");
    EXPECT_EQ (worked->fee, "60.00");
    EXPECT_EQ (worked->total, "1068.22");
    EXPECT_TRUE (has (worked->remarks, "reminder.invoice-not-sent"));
    EXPECT_FALSE (has (worked->remarks, "reminder.fee-not-agreed"));

    auto first {invoicing ().create_reminder (invoice.id, {.date = "2026-04-11",
                                                           .text = "Glömt oss?"})};
    ASSERT_TRUE (first.has_value ()) << where (first);
    EXPECT_EQ (first->number, "F-001");
    EXPECT_FALSE (first->sent);
    EXPECT_EQ (where (invoicing ().create_reminder (invoice.id, {.date = "2026-04-10"})),
               "reminder.before-last@date");

    /* The next one: no fee by itself, and what was asked for before. */
    auto next {*invoicing ().work_out (invoice.id, NewReminder {.date = "2026-05-11"})};
    EXPECT_EQ (next.ordinal, 2);
    EXPECT_EQ (next.fee, "");
    EXPECT_EQ (next.earlier_fees, "60.00");
    EXPECT_EQ (next.interest, "16.44");
    EXPECT_EQ (next.total, "1076.44");
    EXPECT_TRUE (has (invoicing ().work_out (
                          invoice.id, NewReminder {.date = "2026-05-11", .fee = "60"})
                          ->remarks, "reminder.fee-again"));

    /* Paid with all of it: the interest and the fee are posted now. */
    auto claimed {invoicing ().invoice (invoice.id)->claimed};
    ASSERT_TRUE (claimed.has_value ());
    EXPECT_EQ (claimed->interest, "8.22");
    EXPECT_EQ (claimed->fee, "60.00");
    auto paid {invoicing ().create_payment (
        {.date = "2026-04-20", .amount = "568.22", .interest = "8.22", .fee = "60",
         .parts = {{invoice.id, ""}}})};
    ASSERT_TRUE (paid.has_value ()) << where (paid);
    EXPECT_EQ (paid->fee, "60.00");
    EXPECT_EQ (posting (paid->voucher), "1510 -500.00, 1930 568.22, 3990 -60.00, 8313 -8.22");
    for (int again {0}; again < 2; ++again)
    {
        EXPECT_FALSE (invoicing ().invoice (invoice.id)->claimed.has_value ());
        /* 39 days of 1 000 and 21 of 500, less what was paid. */
        auto rest {*invoicing ().work_out (invoice.id,
                                           NewReminder {.date = "2026-05-11"})};
        ASSERT_EQ (rest.periods.size (), 2u);
        EXPECT_EQ (rest.periods[0].to, "2026-04-20");
        EXPECT_EQ (rest.periods[0].interest, "10.68");
        EXPECT_EQ (rest.periods[1].amount, "500.00");
        EXPECT_EQ (rest.periods[1].interest, "2.88");
        EXPECT_EQ (rest.interest_paid, "8.22");
        EXPECT_EQ (rest.interest, "5.34");
        EXPECT_EQ (rest.earlier_fees, "");
        EXPECT_EQ (rest.total, "505.34");
        open_again ();
    }
    ASSERT_TRUE (invoicing ().create_payment ({.date = "2026-05-02",
                                               .parts = {{invoice.id, ""}}}));
    EXPECT_EQ (where (invoicing ().create_reminder (invoice.id, {})),
               "reminder.nothing-open@");
    expect_sound ();
}

TEST_P (ReminderTest, goes_to_where_the_customer_is_now)
{
    auto invoice {invoice_of_a_thousand ()};
    auto moved {*invoicing ().party (PartyKind::Customer, m_buyer.id)};
    PartyContent content {moved};
    content.address.street = "Nya vägen 3";
    ASSERT_TRUE (invoicing ().update_party (PartyKind::Customer, moved.id, content,
                                            moved.etag));
    auto reminder {*invoicing ().create_reminder (invoice.id, {.date = "2026-04-11"})};
    content.address.street = "Ännu en väg 4";
    ASSERT_TRUE (invoicing ().update_party (
        PartyKind::Customer, moved.id, content,
        invoicing ().party (PartyKind::Customer, moved.id)->etag));
    auto print {invoicing ().print_reminder (reminder.id)};
    ASSERT_TRUE (print.has_value ()) << where (print);
    EXPECT_EQ (print->buyer.address.street, "Nya vägen 3");
    EXPECT_EQ (print->seller.name, invoice.seller->name);
    EXPECT_TRUE (print->earlier.empty ());
    EXPECT_EQ (print->invoice.number, "F-001");
    EXPECT_FALSE (print->qr.empty ());
    EXPECT_EQ (where (invoicing ().print_reminder (invoice.id)), "reminder.not-found@");
}

TEST_P (ReminderTest, the_last_one_is_taken_away_until_it_is_sent)
{
    auto invoice {invoice_of_a_thousand ()};
    auto first {*invoicing ().create_reminder (invoice.id, {.date = "2026-04-11"})};
    auto second {*invoicing ().create_reminder (invoice.id, {.date = "2026-04-30"})};
    EXPECT_EQ (invoicing ().invoices ({})->items[0].reminders, 2);
    EXPECT_EQ (invoicing ().invoices ({})->items[0].reminded, "2026-04-30");
    EXPECT_EQ (where (invoicing ().delete_reminder (first.id, first.etag)),
               "reminder.not-last@");
    EXPECT_EQ (where (invoicing ().delete_reminder (second.id, "x")), "conflict@");
    ASSERT_TRUE (invoicing ().delete_reminder (second.id, second.etag));
    EXPECT_EQ (where (invoicing ().reminder (second.id)), "reminder.not-found@");
    auto delivery {invoicing ().add_delivery (invoice.id, {.reminder = first.id})};
    ASSERT_TRUE (delivery.has_value ()) << where (delivery);
    auto now {*invoicing ().reminder (first.id)};
    EXPECT_TRUE (now.sent);
    EXPECT_EQ (where (invoicing ().delete_reminder (first.id, now.etag)),
               "reminder.sent@");
    /* That the reminder was sent does not say that the invoice was. */
    EXPECT_EQ (invoicing ().invoices ({})->items[0].sent, "");
    open_again ();
    EXPECT_TRUE (invoicing ().invoice (invoice.id)->reminders[0].sent);
    expect_sound ();
}

TEST_P (ReminderTest, terms_that_cannot_be_are_refused)
{
    EXPECT_EQ (wrong_settings ([] (auto& chosen) { chosen.reminder_fee = "61"; }),
               "reminder.fee-too-high@reminder_fee");
    EXPECT_EQ (wrong_settings ([] (auto& chosen) { chosen.late_interest = "agreed"; }),
               "late-interest.rate-invalid@late_interest_rate");
    EXPECT_EQ (wrong_settings ([] (auto& chosen) { chosen.late_interest = "much"; }),
               "request.invalid@late_interest");
    EXPECT_EQ (wrong_settings ([] (auto& chosen) {
                   chosen.reference_rates = {{"2027-02-01", "2"}};
               }), "reference-rate.day-invalid@reference_rates[0].from");
    EXPECT_EQ (wrong_settings ([] (auto& chosen) {
                   chosen.reference_rates = {{"2027-01-01", "2"}, {"2027-01-01", "3"}};
               }), "reference-rate.twice@reference_rates");
    auto invoice {invoice_of_a_thousand ()};
    EXPECT_EQ (where (invoicing ().work_out (
                   invoice.id, NewReminder {.date = "2026-04-11", .fee = "60.01"})),
               "reminder.fee-too-high@fee");
    EXPECT_TRUE (has (invoicing ().work_out (
                          invoice.id, NewReminder {.date = "2026-04-11", .fee = "50"})
                          ->remarks, "reminder.fee-not-agreed"));
    EXPECT_EQ (invoicing ().work_out (
                   invoice.id, NewReminder {.date = "2026-04-11", .interest = false})
                   ->total, "1000.00");
    EXPECT_EQ (where (invoicing ().work_out (
                   invoice.id, NewReminder {.date = "2026-04-11", .due = "2026-04-10"})),
               "invoice.due-before-date@due");

    /* A half year that nobody knows the rate of, and then somebody does: the
     * one after the last of the table, which grows by one twice a year. */
    auto known {invoicing ().rules ().reference_rates.back ().from};
    auto next {known.substr (5) == "01-01"
                   ? known.substr (0, 4) + "-07-01"
                   : std::to_string (std::stoi (known.substr (0, 4)) + 1) + "-01-01"};
    NewReminder late {.date = next.substr (0, 8) + "31"};
    EXPECT_TRUE (has (invoicing ().work_out (invoice.id, late)->remarks,
                      "reference-rate.unknown"));
    change_settings ([&] (auto& chosen) { chosen.reference_rates = {{next, "3"}}; });
    auto worked {*invoicing ().work_out (invoice.id, late)};
    EXPECT_FALSE (has (worked.remarks, "reference-rate.unknown"));
    EXPECT_EQ (worked.periods.back ().from, next);
    EXPECT_EQ (worked.periods.back ().rate, "11");
}

TEST_P (ReminderTest, in_another_currency_and_from_another_program)
{
    change_settings ([] (auto& chosen) {
        chosen.reminder_fee = "60";
        chosen.late_interest = "agreed";
        chosen.late_interest_rate = "12";
    });
    /* The fee is in kronor, and is not suggested. */
    auto abroad {invoice_of_a_thousand ("EUR")};
    auto worked {*invoicing ().work_out (abroad.id, NewReminder {.date = "2026-04-11"})};
    EXPECT_EQ (worked.currency, "EUR");
    EXPECT_EQ (worked.fee, "");
    EXPECT_EQ (worked.interest, "9.86");
    EXPECT_EQ (worked.total, "1009.86");

    ExistingInvoice old;
    old.customer = m_buyer.id;
    old.number = "4711";
    old.date = "2025-11-01";
    old.due = "2025-12-01";
    old.total = "500";
    auto existing {invoicing ().enter_existing (old)};
    ASSERT_TRUE (existing.has_value ()) << where (existing);
    EXPECT_EQ (where (invoicing ().add_delivery (existing->id, {})), "invoice.existing@");
    auto reminder {invoicing ().create_reminder (existing->id, {.date = "2026-02-01"})};
    ASSERT_TRUE (reminder.has_value ()) << where (reminder);
    EXPECT_FALSE (has (reminder->remarks, "reminder.invoice-not-sent"));
    EXPECT_TRUE (invoicing ().add_delivery (existing->id, {.reminder = reminder->id}));
    EXPECT_TRUE (invoicing ().print_reminder (reminder->id));

    auto note {*invoicing ().credit_invoice (abroad.id)};
    auto credit {invoicing ().issue_invoice (note.id, note.etag)};
    ASSERT_TRUE (credit.has_value ()) << where (credit);
    EXPECT_EQ (where (invoicing ().work_out (credit->id, NewReminder {})),
               "invoice.is-credit@");
}

TEST_P (ReminderTest, a_business_is_asked_for_the_compensation_of_the_law)
{
    change_settings ([] (auto& chosen) {
        chosen.reminder_fee = "60";
        chosen.late_compensation = true;
    });
    EXPECT_TRUE (invoicing ().settings ()->late_compensation);
    auto invoice {invoice_of_a_thousand ()};
    EXPECT_EQ (invoice.seller->late_compensation, "450.00");
    /* In the place of the fee, which is not owed besides it. */
    auto worked {invoicing ().work_out (invoice.id, NewReminder {.date = "2026-04-11"})};
    ASSERT_TRUE (worked.has_value ()) << where (worked);
    EXPECT_EQ (worked->compensation, "450.00");
    EXPECT_EQ (worked->fee, "");
    EXPECT_EQ (worked->interest, "8.22");
    EXPECT_EQ (worked->total, "1458.22");
    EXPECT_EQ (where (invoicing ().work_out (
                   invoice.id, NewReminder {.date = "2026-04-11", .fee = "60"})),
               "reminder.fee-with-compensation@fee");
    auto without {*invoicing ().work_out (
        invoice.id, NewReminder {.date = "2026-04-11", .compensation = false})};
    EXPECT_EQ (without.compensation, "");
    EXPECT_EQ (without.fee, "60.00");
    EXPECT_EQ (without.total, "1068.22");

    auto first {invoicing ().create_reminder (invoice.id, {.date = "2026-04-11"})};
    ASSERT_TRUE (first.has_value ()) << where (first);
    EXPECT_EQ (first->compensation, "450.00");
    auto claimed {invoicing ().invoice (invoice.id)->claimed};
    ASSERT_TRUE (claimed.has_value ());
    EXPECT_EQ (claimed->interest, "8.22");
    EXPECT_EQ (claimed->fee, "");
    EXPECT_EQ (claimed->compensation, "450.00");

    /* Once for a debt: the next reminder has what was asked for, and no more. */
    for (int again {0}; again < 2; ++again)
    {
        auto next {*invoicing ().work_out (invoice.id,
                                           NewReminder {.date = "2026-05-11"})};
        EXPECT_EQ (next.compensation, "");
        EXPECT_EQ (next.earlier_compensation, "450.00");
        EXPECT_EQ (next.fee, "");
        EXPECT_EQ (next.total, "1466.44");
        EXPECT_EQ (where (invoicing ().work_out (
                       invoice.id,
                       NewReminder {.date = "2026-05-11", .compensation = true})),
                   "reminder.compensation-twice@compensation");
        EXPECT_EQ (where (invoicing ().work_out (
                       invoice.id, NewReminder {.date = "2026-05-11", .fee = "60"})),
                   "reminder.fee-with-compensation@fee");
        open_again ();
    }

    /* It is in the books when it is paid, as a fee is, and without VAT. */
    auto paid {invoicing ().create_payment (
        {.date = "2026-04-20", .amount = "958.22", .interest = "8.22", .fee = "450",
         .parts = {{invoice.id, ""}}})};
    ASSERT_TRUE (paid.has_value ()) << where (paid);
    EXPECT_EQ (posting (paid->voucher),
               "1510 -500.00, 1930 958.22, 3990 -450.00, 8313 -8.22");
    for (int again {0}; again < 2; ++again)
    {
        EXPECT_FALSE (invoicing ().invoice (invoice.id)->claimed.has_value ());
        auto rest {*invoicing ().work_out (invoice.id,
                                           NewReminder {.date = "2026-05-11"})};
        EXPECT_EQ (rest.compensation, "");
        EXPECT_EQ (rest.earlier_compensation, "");
        EXPECT_EQ (rest.total, "505.34");
        open_again ();
    }
    expect_sound ();
}

TEST_P (ReminderTest, fees_that_were_paid_count_as_paid_of_the_compensation)
{
    change_settings ([] (auto& chosen) { chosen.reminder_fee = "60"; });
    auto paid_fee {invoice_of_a_thousand ()};
    auto unpaid_fee {invoice_of_a_thousand ()};
    for (const auto& invoice : {paid_fee, unpaid_fee})
    {
        auto first {invoicing ().create_reminder (invoice.id, {.date = "2026-04-11"})};
        ASSERT_TRUE (first.has_value ()) << where (first);
        EXPECT_EQ (first->fee, "60.00");
        EXPECT_EQ (first->compensation, "");
    }
    ASSERT_TRUE (invoicing ().create_payment (
        {.date = "2026-04-20", .amount = "560", .fee = "60",
         .parts = {{paid_fee.id, ""}}}));
    change_settings ([] (auto& chosen) { chosen.late_compensation = true; });

    /* 39 days of 1 000 and 21 of 500; 450 less the 60 that were paid. */
    auto second {invoicing ().create_reminder (paid_fee.id, {.date = "2026-05-11"})};
    ASSERT_TRUE (second.has_value ()) << where (second);
    EXPECT_EQ (second->compensation, "450.00");
    EXPECT_EQ (second->fees_paid, "60.00");
    EXPECT_EQ (second->earlier_fees, "");
    EXPECT_EQ (second->interest, "13.56");
    EXPECT_EQ (second->total, "903.56");
    /* A fee that was asked for and not paid is not owed besides it. */
    auto other {invoicing ().create_reminder (unpaid_fee.id, {.date = "2026-05-11"})};
    ASSERT_TRUE (other.has_value ()) << where (other);
    EXPECT_EQ (other->compensation, "450.00");
    EXPECT_EQ (other->fees_paid, "");
    EXPECT_EQ (other->earlier_fees, "");
    EXPECT_EQ (other->total, "1466.44");
    for (int again {0}; again < 2; ++again)
    {
        auto claimed {invoicing ().invoice (paid_fee.id)->claimed};
        ASSERT_TRUE (claimed.has_value ());
        EXPECT_EQ (claimed->compensation, "390.00");
        EXPECT_EQ (claimed->fee, "");
        claimed = invoicing ().invoice (unpaid_fee.id)->claimed;
        ASSERT_TRUE (claimed.has_value ());
        EXPECT_EQ (claimed->compensation, "450.00");
        EXPECT_EQ (claimed->fee, "");
        auto third {*invoicing ().work_out (paid_fee.id,
                                            NewReminder {.date = "2026-05-21"})};
        EXPECT_EQ (third.compensation, "");
        EXPECT_EQ (third.earlier_compensation, "390.00");
        EXPECT_EQ (third.fees_paid, "");
        open_again ();
    }
    expect_sound ();
}

TEST_P (ReminderTest, the_compensation_is_for_businesses_and_in_kronor)
{
    change_settings ([] (auto& chosen) { chosen.late_compensation = true; });
    /* A private person is not asked for it, whoever says so. */
    PartyContent somebody;
    somebody.name = "Per Persson";
    somebody.person = true;
    auto person {*invoicing ().create_party (PartyKind::Customer, somebody)};
    auto made {content ()};
    made.customer = person.id;
    made.lines = {{.text = "Rådgivning", .quantity = "1", .price = "1000",
                   .vat = "exempt"}};
    auto private_one {issued (made)};
    ASSERT_TRUE (private_one.has_value ()) << where (private_one);
    auto worked {*invoicing ().work_out (private_one->id,
                                         NewReminder {.date = "2026-04-11"})};
    EXPECT_EQ (worked.compensation, "");
    EXPECT_EQ (worked.total, "1008.22");
    EXPECT_EQ (where (invoicing ().work_out (
                   private_one->id,
                   NewReminder {.date = "2026-04-11", .compensation = true})),
               "reminder.compensation-consumer@compensation");
    /* It goes by what the customer is now. */
    PartyContent business {person};
    business.person = false;
    ASSERT_TRUE (invoicing ().update_party (PartyKind::Customer, person.id, business,
                                            person.etag));
    EXPECT_EQ (invoicing ().work_out (private_one->id,
                                      NewReminder {.date = "2026-04-11"})
                   ->compensation, "450.00");

    auto abroad {invoice_of_a_thousand ("EUR")};
    worked = *invoicing ().work_out (abroad.id, NewReminder {.date = "2026-04-11"});
    EXPECT_EQ (worked.compensation, "");
    EXPECT_EQ (where (invoicing ().work_out (
                   abroad.id, NewReminder {.date = "2026-04-11", .compensation = true})),
               "reminder.compensation-currency@compensation");

    /* Without the setting it is there for the asking. */
    change_settings ([] (auto& chosen) { chosen.late_compensation = false; });
    auto invoice {invoice_of_a_thousand ()};
    EXPECT_EQ (invoice.seller->late_compensation, "");
    EXPECT_EQ (invoicing ().work_out (invoice.id, NewReminder {.date = "2026-04-11"})
                   ->compensation, "");
    EXPECT_EQ (invoicing ().work_out (
                   invoice.id, NewReminder {.date = "2026-04-11", .compensation = true})
                   ->total, "1458.22");
}

INSTANTIATE_TEST_SUITE_P (Storage, ReminderTest, ::testing::ValuesIn (storages ()));
