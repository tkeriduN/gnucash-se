// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-invoicing.cpp
 *  @brief The invoicing, through gcse::Company and its Invoicing alone.
 */

#include "core-fixture.hpp"

#include <invoice-fields.hpp>
#include <invoicing.hpp>
#include <payment-reference.hpp>

#include <gnc-se-records.hpp>

#include <fstream>
#include <sstream>

/* A company with the accounts that invoices are posted on. */
class InvoicingTest : public DocumentTest
{
protected:
    void SetUp () override
    {
        ASSERT_NO_FATAL_FAILURE (DocumentTest::SetUp ());
        add_account ("1510", "Kundfordringar", "receivable");
        add_account ("3740", "Öresutjämning", "income");
        add_account ("3002", "Försäljning 12 %", "income");
        add_account ("2611", "Utgående moms 25 %", "liability");
        add_account ("2621", "Utgående moms 12 %", "liability");
        open_again ();
    }

    void open_again ()
    {
        ASSERT_NO_FATAL_FAILURE (open_with_documents ());
        std::ifstream in {data_directory () + "/se/invoicing/bas-2026.json"};
        std::stringstream content;
        content << in.rdbuf ();
        auto rules {from_request<InvoicingRules> (content.str ())};
        ASSERT_TRUE (rules.has_value ()) << rules.error ().field;
        m_company->invoicing ().set_rules (*rules);
    }

    Invoicing& invoicing () { return m_company->invoicing (); }

    template <typename T> static std::string where (const Result<T>& result)
    {
        return result ? "" : result.error ().code + "@" + result.error ().field;
    }

    Result<Party> customer (const std::string& name)
    {
        PartyContent content;
        content.name = name;
        return invoicing ().create_party (PartyKind::Customer, content);
    }

    std::string wrong_settings (std::function<void (InvoiceSettingsContent&)> change)
    {
        auto now {*invoicing ().settings ()};
        InvoiceSettingsContent content {now};
        change (content);
        return where (invoicing ().update_settings (content, now.etag));
    }
};

TEST_P (InvoicingTest, settings_are_kept_in_one_way)
{
    auto now {*invoicing ().settings ()};
    EXPECT_EQ (now.language, test_language);
    EXPECT_EQ (now.payment_days, 30);
    EXPECT_EQ (now.invoice_numbers.format, "{nr}");
    EXPECT_FALSE (now.numbers_begun);

    InvoiceSettingsContent content;
    content.address = {" Storgatan 1 ", "111 22", "Stockholm", "se"};
    content.seat = "Stockholm";
    content.vat_number = "se 556000-0175 01";
    content.f_tax = true;
    content.pay_to = {"55555551", "1234567", "se45 5000 0000 0583 9825 7466",
                      "essesess"};
    content.payment_days = 0;
    content.invoice_numbers = {"{år}{nr:4}", 100};
    content.accounts["sales-25"] = m_accounts["3002"];
    auto kept {invoicing ().update_settings (content, now.etag)};
    ASSERT_TRUE (kept.has_value ()) << where (kept);
    for (int again {0}; again < 2; ++again)
    {
        EXPECT_EQ (kept->address, (Address {"Storgatan 1", "111 22", "Stockholm", ""}));
        EXPECT_EQ (kept->vat_number, "SE556000017501");
        EXPECT_EQ (kept->pay_to, (PaymentMeans {"5555-5551", "12 34 56-7",
                                                "SE4550000000058398257466",
                                                "ESSESESS"}));
        EXPECT_EQ (kept->remarks,
                   std::vector<std::string> {"plusgiro.check-digit"});
        EXPECT_EQ (kept->payment_days, 0);
        EXPECT_EQ (kept->invoice_numbers.first, 100);
        open_again ();
        auto read {invoicing ().settings ()};
        EXPECT_EQ (read->etag, kept->etag);
        kept = read;
    }
    EXPECT_EQ (where (invoicing ().update_settings (content, now.etag)),
               "conflict@");

    auto rules {*invoicing ().rules_told ("en")};
    for (const auto& account : rules.accounts)
    {
        if (account.key == "sales-25")
        {
            EXPECT_TRUE (account.chosen && account.account == m_accounts["3002"]);
        }
        if (account.key == "receivable")
        {
            EXPECT_TRUE (!account.chosen && account.account == m_accounts["1510"]);
        }
        if (account.key == "sales-6")
        {
            EXPECT_EQ (account.account, "");
        }
    }
    EXPECT_EQ (rules.sales.front ().title, "25%");
    EXPECT_TRUE (m_company->verify ()->empty ());
}

TEST_P (InvoicingTest, settings_that_are_wrong_are_refused)
{
    using S = InvoiceSettingsContent;
    EXPECT_EQ (wrong_settings ([] (S& s) { s.address.country = "Sverige"; }),
               "address.country-invalid@address.country");
    EXPECT_EQ (wrong_settings ([] (S& s) { s.pay_to.bankgiro = "5555-5552"; }),
               "payment.bankgiro-invalid@pay_to.bankgiro");
    EXPECT_EQ (wrong_settings ([] (S& s) { s.pay_to.plusgiro = "x"; }),
               "payment.plusgiro-invalid@pay_to.plusgiro");
    EXPECT_EQ (wrong_settings ([] (S& s) { s.pay_to.iban = "SE00"; }),
               "payment.iban-invalid@pay_to.iban");
    EXPECT_EQ (wrong_settings ([] (S& s) { s.pay_to.bic = "SE00"; }),
               "payment.bic-invalid@pay_to.bic");
    EXPECT_EQ (wrong_settings ([] (S& s) { s.vat_number = "SE1"; }),
               "vat-number.invalid@vat_number");
    EXPECT_EQ (wrong_settings ([] (S& s) { s.email = "anna@"; }),
               "email.invalid@email");
    EXPECT_EQ (wrong_settings ([] (S& s) { s.payment_days = 366; }),
               "payment-days.invalid@payment_days");
    EXPECT_EQ (wrong_settings ([] (S& s) { s.language = "de"; }),
               "language.invalid@language");
    EXPECT_EQ (wrong_settings ([] (S& s) { s.invoice_series = "Q"; }),
               "voucher.unknown-series@invoice_series");
    EXPECT_EQ (wrong_settings ([] (S& s) { s.invoice_numbers.format = "F"; }),
               "number-format.no-number@invoice_numbers.format");
    EXPECT_EQ (wrong_settings ([] (S& s) { s.customer_numbers.format = "{år}{nr}"; }),
               "number-format.not-here@customer_numbers.format");
    EXPECT_EQ (wrong_settings ([] (S& s) { s.article_numbers.first = 0; }),
               "number-format.first-invalid@article_numbers.first");
    EXPECT_EQ (wrong_settings ([this] (S& s)
                               { s.accounts["sales"] = m_accounts["3001"]; }),
               "request.invalid@accounts.sales");
    EXPECT_EQ (wrong_settings ([] (S& s) { s.accounts["sales-25"] = "x"; }),
               "account.not-found@accounts.sales-25");
    EXPECT_EQ (invoicing ().settings ()->payment_days, 30);
}

TEST_P (InvoicingTest, numbers_are_shown_before_they_are_chosen)
{
    auto example {invoicing ().number_example ("F-{nr:3}", 7, "invoice")};
    EXPECT_EQ (*example, "F-007");
    EXPECT_EQ (where (invoicing ().number_example ("{år}{nr}", 7, "register")),
               "number-format.not-here@format");
    EXPECT_EQ (where (invoicing ().number_example ("{nr}", 0, "register")),
               "number-format.first-invalid@number");
}

TEST_P (InvoicingTest, customers_are_numbered_changed_found_and_deleted)
{
    auto now {*invoicing ().settings ()};
    InvoiceSettingsContent content {now};
    content.customer_numbers = {"K{nr:3}", 10};
    ASSERT_TRUE (invoicing ().update_settings (content, now.etag));

    PartyContent wanted;
    wanted.name = " Åkeriet\nAB ";
    wanted.organisation_number = "5560000175";
    wanted.vat = "construction";
    auto first {invoicing ().create_party (PartyKind::Customer, wanted)};
    ASSERT_TRUE (first.has_value ()) << where (first);
    EXPECT_EQ (first->number, "K010");
    EXPECT_EQ (first->name, "Åkeriet AB");
    EXPECT_EQ (first->organisation_number, "556000-0175");
    EXPECT_EQ (first->remarks, std::vector<std::string> {"vat-number.missing"});
    EXPECT_FALSE (first->in_use);

    /* The series goes on from the highest number, whoever chose it. */
    wanted = {};
    wanted.name = "Bagaren";
    wanted.number = "K100";
    ASSERT_TRUE (invoicing ().create_party (PartyKind::Customer, wanted));
    EXPECT_EQ (where (invoicing ().create_party (PartyKind::Customer, wanted)),
               "customer.number-taken@number");
    wanted.number = "k100";
    EXPECT_EQ (where (invoicing ().create_party (PartyKind::Customer, wanted)),
               "customer.number-taken@number");
    EXPECT_EQ (customer ("Cykelhandlaren")->number, "K101");
    /* A supplier has numbers of its own. */
    wanted.number.clear ();
    EXPECT_EQ (invoicing ().create_party (PartyKind::Supplier, wanted)->number, "1");

    /* A change begins from what was seen, and keeps the number. */
    PartyContent changed {*first};
    changed.number.clear ();
    changed.hidden = true;
    EXPECT_EQ (where (invoicing ().update_party (PartyKind::Customer, first->id,
                                                 changed, "x")), "conflict@");
    auto after {invoicing ().update_party (PartyKind::Customer, first->id, changed,
                                           first->etag)};
    ASSERT_TRUE (after.has_value ()) << where (after);
    EXPECT_EQ (after->number, "K010");
    EXPECT_NE (after->etag, first->etag);

    auto names {[this] (RegisterQuery query)
                {
                    std::string all;
                    auto page {invoicing ().parties (PartyKind::Customer, query)};
                    EXPECT_TRUE (page.has_value ());
                    for (const auto& one : page->items)
                        all += one.name.substr (0, 1);
                    return all + (page->next.empty () ? "" : ">" + page->next);
                }};
    auto cursor {invoicing ().parties (PartyKind::Customer, {"", false, 1, ""})->next};
    EXPECT_EQ (names ({"", false, 1, ""}), "B>" + cursor);
    EXPECT_EQ (names ({"", false, 1, cursor}), "C");
    EXPECT_EQ (names ({"cykel", false, 9, ""}), "C");
    EXPECT_EQ (names ({"K10", false, 9, ""}), "BC");
    EXPECT_EQ (invoicing ().parties (PartyKind::Customer, {"", true, 9, ""})
                   ->items.size (), 3u);
    EXPECT_EQ (where (invoicing ().parties (PartyKind::Customer, {"", false, 9, "x"})),
               "cursor.invalid@after");

    open_again ();
    after = invoicing ().party (PartyKind::Customer, first->id);
    ASSERT_TRUE (after.has_value ());
    EXPECT_TRUE (after->hidden);
    EXPECT_EQ (where (invoicing ().party (PartyKind::Supplier, first->id)),
               "supplier.not-found@");
    EXPECT_EQ (where (invoicing ().delete_party (PartyKind::Customer, first->id,
                                                 first->etag)), "conflict@");
    EXPECT_TRUE (invoicing ().delete_party (PartyKind::Customer, first->id,
                                            after->etag));
    EXPECT_EQ (where (invoicing ().party (PartyKind::Customer, first->id)),
               "customer.not-found@");

    std::string said;
    for (const auto& event : m_company->history ()->items)
        if (event.type == "register")
            said += event.text + "\n";
    EXPECT_NE (said.find ("K010"), std::string::npos) << said;
    EXPECT_TRUE (m_company->verify ()->empty ());
}

TEST_P (InvoicingTest, what_is_wrong_with_a_customer_is_said)
{
    auto wrong {[this] (std::function<void (PartyContent&)> change,
                        PartyKind kind = PartyKind::Customer)
                {
                    PartyContent content;
                    content.name = "X";
                    change (content);
                    return where (invoicing ().create_party (kind, content));
                }};
    using P = PartyContent;
    EXPECT_EQ (wrong ([] (P& p) { p.name = " \n "; }), "customer.name-missing@name");
    EXPECT_EQ (wrong ([] (P& p) { p.name = ""; }, PartyKind::Supplier),
               "supplier.name-missing@name");
    EXPECT_EQ (wrong ([] (P& p) { p.vat = "import"; }), "request.invalid@vat");
    EXPECT_EQ (wrong ([] (P& p) { p.vat = "import"; }, PartyKind::Supplier), "");
    EXPECT_EQ (wrong ([] (P& p) { p.currency = "XXQ"; }), "currency.unknown@currency");
    EXPECT_EQ (wrong ([] (P& p) { p.currency = "JPY"; }), "currency.unknown@currency");
    EXPECT_EQ (wrong ([] (P& p) { p.currency = "EUR"; }), "");
    EXPECT_EQ (wrong ([] (P& p) { p.payment_days = -1; }),
               "payment-days.invalid@payment_days");
    EXPECT_EQ (wrong ([] (P& p) { p.account = "x"; }), "account.not-found@account");
    EXPECT_EQ (wrong ([] (P& p) { p.email = "a b@c"; }), "email.invalid@email");
}

TEST_P (InvoicingTest, articles)
{
    ArticleContent wanted;
    wanted.name = "Konsulttimme";
    wanted.unit = "tim";
    wanted.price = "1250";
    wanted.account = m_accounts["3002"];
    auto made {invoicing ().create_article (wanted)};
    ASSERT_TRUE (made.has_value ()) << where (made);
    EXPECT_EQ (made->number, "1");
    EXPECT_EQ (made->price, "1250.00");
    EXPECT_EQ (made->vat, "25");

    /* The account is used, and stays. */
    auto account {*m_company->account (m_accounts["3002"])};
    EXPECT_EQ (code (m_company->delete_account (account.id, account.etag)),
               "account.in-invoicing");

    ArticleContent changed {*made};
    changed.price = "0.125";
    changed.account.clear ();
    auto after {invoicing ().update_article (made->id, changed, made->etag)};
    ASSERT_TRUE (after.has_value ()) << where (after);
    EXPECT_EQ (after->price, "0.125");
    EXPECT_TRUE (m_company->delete_account (account.id, account.etag));

    auto wrong {[this] (std::function<void (ArticleContent&)> change)
                {
                    ArticleContent content;
                    content.name = "X";
                    change (content);
                    return where (invoicing ().create_article (content));
                }};
    using A = ArticleContent;
    EXPECT_EQ (wrong ([] (A& a) { a.name = ""; }), "article.name-missing@name");
    EXPECT_EQ (wrong ([] (A& a) { a.kind = "x"; }), "request.invalid@kind");
    EXPECT_EQ (wrong ([] (A& a) { a.price = "1.00001"; }), "amount.invalid@price");
    EXPECT_EQ (wrong ([] (A& a) { a.price = "1,5"; }), "amount.invalid@price");
    EXPECT_EQ (wrong ([] (A& a) { a.vat = "eu-goods"; }), "vat-code.unknown@vat");
    EXPECT_EQ (wrong ([] (A& a) { a.number = "1"; }), "article.number-taken@number");
    EXPECT_EQ (invoicing ().articles ({"kons", false, 10, ""})->items.size (), 1u);
    EXPECT_TRUE (invoicing ().delete_article (made->id, after->etag));
    EXPECT_EQ (where (invoicing ().article (made->id)), "article.not-found@");
}

/* A PNG of 2 times 3 pixels, as far as its size goes. */
static std::string
png (int width)
{
    std::string bytes {"\x89PNG\r\n\x1a\n\0\0\0\rIHDR\0\0\0\2\0\0\0\3\10\2\0\0\0\0\0\0\0",
                       33};
    bytes[18] = static_cast<char> (width >> 8);
    bytes[19] = static_cast<char> (width & 0xff);
    return bytes;
}

TEST_P (InvoicingTest, a_logotype_is_a_picture_and_stays_when_it_is_replaced)
{
    const auto& files {*m_company->document_files ()};
    EXPECT_EQ (where (invoicing ().remove_logo ()), "logo.not-found@");
    EXPECT_EQ (where (invoicing ().set_logo (*files.store ("text"))),
               "logo.not-an-image@");
    EXPECT_EQ (where (invoicing ().set_logo (*files.store (png (4001)))),
               "logo.not-an-image@");
    EXPECT_EQ (where (invoicing ().set_logo ({std::string (64, 'a'), 5, "", false})),
               "document.file-missing@");
    auto first {*files.store (png (2))};
    auto second {*files.store (png (9))};
    EXPECT_EQ (invoicing ().set_logo (first)->logo, first.sha256);
    EXPECT_EQ (invoicing ().set_logo (second)->logo, second.sha256);
    /* The one that is used is not a file that nothing knows of, and cannot
     * be dropped; the one that was replaced can. */
    m_company->drop_file (first.sha256);
    EXPECT_LE (files.size (first.sha256), 0);
    m_company->drop_file (second.sha256);
    EXPECT_GT (files.size (second.sha256), 0);
    EXPECT_EQ (m_company->document_list ()->size (), 1u);
    auto document {add ("logo.png", png (9))};
    ASSERT_TRUE (document.has_value ());
    EXPECT_TRUE (m_company->delete_document (document->id, document->etag));
    EXPECT_GT (files.size (second.sha256), 0);
    open_again ();
    EXPECT_EQ (invoicing ().settings ()->logo, second.sha256);
    EXPECT_EQ (invoicing ().remove_logo ()->logo, "");
    EXPECT_EQ (m_company->document_list ()->size (), 0u);
}

TEST (ImageSizeTest, is_read_from_the_first_bytes)
{
    auto size {image_size (png (300))};
    ASSERT_TRUE (size.has_value ());
    EXPECT_EQ (size->width, 300);
    EXPECT_EQ (size->height, 3);
    EXPECT_FALSE (image_size (png (300).substr (0, 20)));
    EXPECT_FALSE (image_size (""));
    std::string jpeg {"\xff\xd8\xff\xe0\0\4ab\xff\xc0\0\13\10\0\5\1\2\3\0\0\0", 21};
    size = image_size (jpeg);
    ASSERT_TRUE (size.has_value ());
    EXPECT_EQ (size->width, 258);
    EXPECT_EQ (size->height, 5);
    EXPECT_FALSE (image_size (jpeg.substr (0, 14)));
    EXPECT_FALSE (image_size (std::string {"\xff\xd8\xff\xe0\0\0\0\0\0\0\0\0\0\0", 14}));
}

INSTANTIATE_TEST_SUITE_P (Storage, InvoicingTest, ::testing::ValuesIn (storages ()));

/* --- Customer invoices ------------------------------------------------ */

class InvoiceTest : public InvoicingTest
{
protected:
    void SetUp () override
    {
        ASSERT_NO_FATAL_FAILURE (InvoicingTest::SetUp ());
        for (const auto& [number, name] :
             {std::pair {"3003", "Försäljning 6 %"}, {"3004", "Momsfritt"},
              {"3231", "Omvänd moms"}, {"3308", "Tjänster EU"}})
            add_account (number, name, "income");
        add_account ("2631", "Utgående moms 6 %", "liability");
        InvoiceSettingsContent settings;
        settings.address = {"Storgatan 1", "111 22", "Stockholm", ""};
        settings.seat = "Stockholm";
        settings.vat_number = "SE556000017501";
        settings.pay_to.bankgiro = "5555-5551";
        settings.invoice_numbers.format = "F-{nr:3}";
        settings.customer_numbers.first = 1001;
        ASSERT_TRUE (invoicing ().update_settings (
            settings, invoicing ().settings ()->etag));
        ASSERT_TRUE (m_company->update_company (
            {.organisation_number = "556000-0175"}, m_company->info ()->etag));
        PartyContent buyer;
        buyer.name = "Kund AB";
        buyer.contact = "Karin";
        buyer.address = {"Lilla gatan 2", "222 22", "Lund", ""};
        m_buyer = *invoicing ().create_party (PartyKind::Customer, buyer);
    }

    /* An invoice of 1 000.00 with 25 % and 99.99 with 6 %: VAT 250.00 and
     * 6.00, together 1 355.99. */
    InvoiceContent content () const
    {
        InvoiceContent made;
        made.customer = m_buyer.id;
        made.date = "2026-02-10";
        made.lines = {{.text = "Rådgivning", .quantity = "10", .unit = "tim",
                       .price = "100", .vat = "25"},
                      {.text = "En rad med bara text"},
                      {.text = "Bok", .quantity = "3", .price = "33.33",
                       .vat = "6"}};
        return made;
    }

    Result<Invoice> issued (const InvoiceContent& content)
    {
        auto draft {invoicing ().create_invoice (content)};
        if (!draft)
            return draft;
        return invoicing ().issue_invoice (draft->id, draft->etag);
    }

    /* What stops it, and where. */
    std::vector<std::string> hindrances (const InvoiceContent& content)
    {
        std::vector<std::string> all;
        auto worked {invoicing ().work_out (content)};
        if (!worked)
            return {where (worked)};
        for (const auto& one : worked->hindrances)
            all.push_back (one.code + "@" + one.field);
        return all;
    }

    /* The voucher as "1510 1355.99, 2611 -250.00, ...", by number. */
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

    void expect_sound ()
    {
        auto issues {m_company->verify ()};
        ASSERT_TRUE (issues.has_value ());
        for (const auto& issue : *issues)
            ADD_FAILURE () << issue.code;
    }

    Party m_buyer;
};

TEST_P (InvoiceTest, a_draft_is_changed_and_an_issued_one_is_not)
{
    auto draft {invoicing ().create_invoice (content ())};
    ASSERT_TRUE (draft.has_value ()) << where (draft);
    EXPECT_EQ (draft->state, "draft");
    EXPECT_EQ (draft->number, "");
    EXPECT_EQ (draft->worked_out.amounts.total, "1355.99");
    EXPECT_EQ (draft->worked_out.due, "2026-03-12");
    EXPECT_TRUE (draft->worked_out.hindrances.empty ());
    EXPECT_EQ (draft->lines[0].price, "100.00");
    /* A draft keeps its customer. */
    EXPECT_EQ (where (invoicing ().delete_party (PartyKind::Customer, m_buyer.id,
                                                 invoicing ().party (
                                                     PartyKind::Customer,
                                                     m_buyer.id)->etag)),
               "customer.in-use@");

    auto other {content ()};
    other.payment_days = 10;
    auto changed {invoicing ().update_invoice (draft->id, other, draft->etag)};
    ASSERT_TRUE (changed.has_value ()) << where (changed);
    EXPECT_EQ (changed->worked_out.due, "2026-02-20");
    EXPECT_EQ (where (invoicing ().issue_invoice (draft->id, draft->etag)),
               "conflict@");

    auto issued {invoicing ().issue_invoice (draft->id, changed->etag)};
    ASSERT_TRUE (issued.has_value ()) << where (issued);
    EXPECT_EQ (issued->state, "issued");
    EXPECT_EQ (issued->number, "F-001");
    EXPECT_EQ (issued->reference, reference::ocr (1));
    EXPECT_EQ (issued->due, "2026-02-20");
    EXPECT_EQ (issued->your_reference, "Karin");
    EXPECT_EQ (issued->issued_by, "anna");
    EXPECT_EQ (issued->buyer->name, "Kund AB");
    EXPECT_EQ (issued->seller->pay_to.bankgiro, "5555-5551");
    EXPECT_EQ (posting (issued->voucher),
               "1510 1355.99, 2611 -250.00, 2631 -6.00, 3001 -1000.00, 3003 -99.99");
    auto voucher {*m_company->voucher (issued->voucher)};
    EXPECT_EQ (voucher.of->kind, "invoice");
    EXPECT_EQ (voucher.of->id, issued->id);
    EXPECT_EQ (voucher.of->number, "F-001");
    EXPECT_NE (voucher.text.find ("F-001, Kund AB"), std::string::npos);

    /* The voucher stays as the invoice says, and so does the invoice. */
    EXPECT_EQ (where (m_company->delete_voucher (voucher.id, voucher.etag)),
               "voucher.of-invoice@");
    EXPECT_EQ (where (m_company->update_voucher (
                   voucher.id, {voucher.date, "Annat", "", voucher.lines},
                   voucher.etag)),
               "voucher.of-invoice@");
    EXPECT_EQ (where (invoicing ().update_invoice (issued->id, other, issued->etag)),
               "invoice.issued@");
    EXPECT_EQ (where (invoicing ().delete_invoice (issued->id, issued->etag)),
               "invoice.issued@");
    EXPECT_EQ (where (invoicing ().issue_invoice (issued->id, issued->etag)),
               "invoice.issued@");

    /* What is changed afterwards does not change it. */
    auto now {*invoicing ().party (PartyKind::Customer, m_buyer.id)};
    PartyContent renamed {now};
    renamed.name = "Köparen AB";
    ASSERT_TRUE (invoicing ().update_party (PartyKind::Customer, m_buyer.id,
                                            renamed, now.etag));
    ASSERT_TRUE (lock ("2026-02-28"));
    EXPECT_EQ (where (m_company->correct (voucher.id, {"2026-03-01", "fel", false})),
               "voucher.of-invoice@");
    open_again ();
    auto kept {invoicing ().invoice (issued->id)};
    EXPECT_EQ (kept->buyer->name, "Kund AB");
    EXPECT_EQ (kept->voucher_label, "A 1");
    EXPECT_EQ (kept->worked_out.amounts.total, "1355.99");
    expect_sound ();
}

TEST_P (InvoiceTest, what_it_lacks_is_said_and_stops_it)
{
    InvoiceContent empty;
    auto draft {invoicing ().create_invoice (empty)};
    ASSERT_TRUE (draft.has_value ());
    ASSERT_EQ (draft->worked_out.hindrances.size (), 2u);
    EXPECT_EQ (draft->worked_out.hindrances[0].code, "invoice.customer-missing");
    EXPECT_EQ (draft->worked_out.hindrances[1].code, "invoice.no-lines");
    EXPECT_EQ (where (invoicing ().issue_invoice (draft->id, draft->etag)),
               "invoice.customer-missing@customer");
    EXPECT_TRUE (invoicing ().delete_invoice (draft->id, draft->etag));
    EXPECT_EQ (where (invoicing ().invoice (draft->id)), "invoice.not-found@");

    using List = std::vector<std::string>;
    EXPECT_EQ (hindrances (content ()), List {});
    auto with {[&] (auto change)
               {
                   auto made {content ()};
                   change (made);
                   return hindrances (made);
               }};
    using C = InvoiceContent;
    EXPECT_EQ (with ([] (C& c) { c.lines[0].text = " "; }),
               List {"invoice.text-missing@lines[0].text"});
    EXPECT_EQ (with ([] (C& c) { c.lines[0].vat = ""; }),
               List {"invoice.vat-missing@lines[0].vat"});
    EXPECT_EQ (with ([] (C& c) { c.lines[0].price = ""; }),
               List {"invoice.price-missing@lines[0].price"});
    EXPECT_EQ (with ([] (C& c) { c.lines[1].price = "5"; }),
               List {"invoice.quantity-missing@lines[1].quantity"});
    EXPECT_EQ (with ([] (C& c) { c.lines[0].quantity = "-10"; }),
               List {"invoice.total-negative@lines"});
    EXPECT_EQ (with ([] (C& c) { c.due = "2026-02-01"; }),
               List {"invoice.due-before-date@due"});
    EXPECT_EQ (with ([] (C& c) { c.delivered_from = "2026-02-01"; }),
               List {"invoice.delivery-invalid@delivered"});
    EXPECT_EQ (with ([] (C& c) { c.prices_with_vat = true; }),
               List {"invoice.prices-with-vat@prices_with_vat"});
    EXPECT_EQ (with ([] (C& c) { c.currency = "EUR"; }),
               List {"invoice.rate-missing@rate"});
    EXPECT_EQ (with ([] (C& c) { c.credit = true; }),
               List {"invoice.credits-missing@credits"});
    EXPECT_EQ (with ([] (C& c) { c.lines[0].vat = "12"; }),
               List {}); /* 3002 and 2621 are there. */
    EXPECT_EQ (with ([] (C& c) { c.lines[0].vat = "export-services"; }),
               List {"invoice.account-missing@sales-export-services"});
    EXPECT_EQ (with ([] (C& c) { c.lines[0].vat = "construction"; }),
               List {"invoice.buyer-vat-missing@customer"});
    /* What cannot be read is refused at once. */
    EXPECT_EQ (with ([] (C& c) { c.lines[0].price = "1,5"; }),
               List {"amount.invalid@lines[0].price"});
    EXPECT_EQ (with ([] (C& c) { c.lines[0].discount = "101"; }),
               List {"invoice.discount-invalid@lines[0].discount"});
    EXPECT_EQ (with ([] (C& c) { c.lines[0].vat = "17"; }),
               List {"vat-code.unknown@lines[0].vat"});
    EXPECT_EQ (with ([] (C& c) { c.lines[0].amount = "17"; }),
               List {"request.invalid@lines[0].amount"});
    EXPECT_EQ (with ([] (C& c) { c.date = "2026-02-30"; }), List {"date.invalid@date"});
    EXPECT_EQ (with ([] (C& c) { c.customer = "none"; }),
               List {"customer.not-found@customer"});
    EXPECT_EQ (with ([] (C& c) { c.lines[0].quantity = "9999999999";
                                 c.lines[0].price = "9999999999"; }),
               List {"invoice.too-large@lines[0].price"});

    /* The law asks for more of what the company says of itself. */
    auto now {*invoicing ().settings ()};
    InvoiceSettingsContent bare {now};
    bare.seat = bare.vat_number = "";
    bare.address = {};
    ASSERT_TRUE (invoicing ().update_settings (bare, now.etag));
    EXPECT_EQ (hindrances (content ()),
               (List {"invoice.seller-address-missing@settings.address",
                      "invoice.seller-vat-missing@settings.vat_number",
                      "invoice.seat-missing@settings.seat"}));
    /* The period that is posted takes no more. */
    ASSERT_TRUE (enter ("2026-02-01", "Hyra", "1.00", "5010", "1930"));
    ASSERT_TRUE (lock ("2026-02-28"));
    EXPECT_EQ (hindrances (content ()).front (), "voucher.date-locked@date");
}

TEST_P (InvoiceTest, the_pdf_goes_with_it_for_good)
{
    /* Asked for each time: opening the company again makes a new one. */
    auto files {[&] () -> const auto& { return *m_company->document_files (); }};
    auto draft {invoicing ().create_invoice (content ())};
    auto shown {invoicing ().print_invoice (draft->id)};
    ASSERT_TRUE (shown.has_value ());
    EXPECT_EQ (shown->invoice.buyer->name, "Kund AB");
    EXPECT_EQ (shown->invoice.seller->vat_number, "SE556000017501");
    EXPECT_EQ (shown->invoice.your_reference, "Karin");
    EXPECT_EQ (shown->qr, ""); /* Nobody is to pay a draft. */
    auto file {*files ().store ("%PDF-1.7 the invoice")};
    EXPECT_EQ (where (invoicing ().keep_invoice_file (draft->id, file, "a.pdf")),
               "invoice.not-issued@");

    auto issued {invoicing ().issue_invoice (draft->id, draft->etag)};
    ASSERT_TRUE (issued.has_value ());
    auto print {invoicing ().print_invoice (draft->id)};
    EXPECT_TRUE (print->qr.starts_with ("<svg"));
    EXPECT_EQ (print->company_currency, "SEK");
    EXPECT_EQ (where (invoicing ().keep_invoice_file (
                   draft->id, {std::string (64, 'a'), 5, "", false}, "a.pdf")),
               "document.file-missing@");
    auto kept {invoicing ().keep_invoice_file (draft->id, file, "Faktura F-001.pdf")};
    ASSERT_TRUE (kept.has_value ()) << kept.error ().code;
    ASSERT_TRUE (kept->file.has_value ());
    EXPECT_EQ (kept->file->sha256, file.sha256);
    /* A second one made at the same time is not kept. */
    auto other {*files ().store ("%PDF-1.7 the invoice again")};
    EXPECT_EQ (invoicing ().keep_invoice_file (draft->id, other, "b.pdf")->file->sha256,
               file.sha256);
    m_company->drop_file (other.sha256);

    for (int again {0}; again < 2; ++again)
    {
        auto document {*m_company->document (kept->file->document)};
        EXPECT_EQ (document.name, "Faktura F-001.pdf");
        EXPECT_EQ (document.invoice, draft->id);
        ASSERT_EQ (document.vouchers.size (), 1u);
        EXPECT_EQ (document.vouchers[0].id, issued->voucher);
        EXPECT_EQ (where (m_company->delete_document (document.id, document.etag)),
                   "document.of-invoice@");
        EXPECT_EQ (where (m_company->unlink_document (document.id, issued->voucher)),
                   "document.of-invoice@");
        EXPECT_EQ (where (m_company->strike_document (document.id, issued->voucher,
                                                      "fel")),
                   "document.of-invoice@");
        EXPECT_EQ (m_company->document_list ()->size (), 1u);
        m_company->drop_file (file.sha256);
        EXPECT_GT (files ().size (file.sha256), 0);
        open_again ();
    }
    expect_sound ();

    /* The credit note says which one it credits, and is not paid. */
    auto note {invoicing ().credit_invoice (draft->id)};
    print = invoicing ().print_invoice (note->id);
    EXPECT_EQ (print->credits, "F-001");
    EXPECT_EQ (print->credits_date, "2026-02-10");
    EXPECT_EQ (print->invoice.lines.at (0).text, "Rådgivning");
    note = invoicing ().issue_invoice (note->id, note->etag);
    ASSERT_TRUE (note.has_value ()) << note.error ().code;
    EXPECT_EQ (invoicing ().print_invoice (note->id)->qr, "");
}

TEST_P (InvoiceTest, credited_in_parts)
{
    auto now {*invoicing ().settings ()};
    InvoiceSettingsContent rounding {now};
    rounding.round_total = true;
    ASSERT_TRUE (invoicing ().update_settings (rounding, now.etag));
    auto invoice {issued (content ())};
    ASSERT_TRUE (invoice.has_value ()) << where (invoice);
    EXPECT_EQ (invoice->worked_out.amounts.rounding, "0.01");
    EXPECT_EQ (posting (invoice->voucher),
               "1510 1356.00, 2611 -250.00, 2631 -6.00, 3001 -1000.00, "
               "3003 -99.99, 3740 -0.01");

    auto note {invoicing ().credit_invoice (invoice->id)};
    ASSERT_TRUE (note.has_value ()) << where (note);
    ASSERT_EQ (note->lines.size (), 2u);
    EXPECT_EQ (note->worked_out.amounts.total, "1356.00");
    EXPECT_EQ (note->worked_out.due, "");

    /* Two of the three books, and an amount of the hours. */
    InvoiceContent part {*note};
    part.date = "2026-02-11";
    part.lines[0].quantity = "";
    part.lines[0].amount = "100";
    part.lines[1].quantity = "2";
    part.lines[1].price = "1"; /* Which is that of the invoice. */
    auto first {invoicing ().update_invoice (note->id, part, note->etag)};
    ASSERT_TRUE (first.has_value ()) << where (first);
    EXPECT_EQ (first->lines[1].price, "33.33");
    first = invoicing ().issue_invoice (first->id, first->etag);
    ASSERT_TRUE (first.has_value ()) << where (first);
    EXPECT_EQ (first->number, "F-002");
    EXPECT_EQ (first->reference, "");
    EXPECT_EQ (posting (first->voucher),
               "1510 -195.66, 2611 25.00, 2631 4.00, 3001 100.00, 3003 66.66");
    EXPECT_EQ (invoicing ().invoice (invoice->id)->credit_notes.size (), 1u);

    /* The rest, which is exactly the rest. */
    auto rest {invoicing ().credit_invoice (invoice->id)};
    ASSERT_TRUE (rest.has_value ()) << where (rest);
    EXPECT_EQ (rest->lines[0].amount, "900.00");
    EXPECT_EQ (rest->lines[1].quantity, "1");
    EXPECT_EQ (rest->worked_out.amounts.total, "1160.34");
    InvoiceContent more {*rest};
    more.date = "2026-02-12";
    more.lines[1].quantity = "2";
    EXPECT_EQ (hindrances (more),
               std::vector<std::string> {"invoice.credited-too-much@lines[1].quantity"});
    more.lines[1].quantity = "1";
    rest = invoicing ().update_invoice (rest->id, more, rest->etag);
    ASSERT_TRUE (rest.has_value ()) << where (rest);
    rest = invoicing ().issue_invoice (rest->id, rest->etag);
    ASSERT_TRUE (rest.has_value ()) << where (rest);
    EXPECT_EQ (posting (rest->voucher),
               "1510 -1160.34, 2611 225.00, 2631 2.00, 3001 900.00, 3003 33.33, "
               "3740 0.01");
    EXPECT_EQ (where (invoicing ().credit_invoice (invoice->id)),
               "invoice.nothing-left@");
    EXPECT_EQ (where (invoicing ().credit_invoice (rest->id)), "invoice.is-credit@");
    auto balance {m_company->trial_balance ("2026-01-01", "2026-12-31")};
    for (const auto& row : balance->rows)
        EXPECT_EQ (row.closing, "0.00") << row.number;
    expect_sound ();
}

TEST_P (InvoiceTest, abroad_and_in_another_currency)
{
    PartyContent buyer;
    buyer.name = "Käufer GmbH";
    buyer.address = {"Hauptstrasse 1", "10115", "Berlin", "DE"};
    buyer.vat = "eu";
    buyer.currency = "EUR";
    buyer.language = "en";
    auto made {invoicing ().create_party (PartyKind::Customer, buyer)};
    auto wanted {content ()};
    wanted.customer = made->id;
    wanted.rate = "11.2345";
    wanted.lines = {{.text = "Consulting", .quantity = "1.5", .price = "99.99",
                     .vat = "eu-services"}};
    EXPECT_EQ (hindrances (wanted),
               std::vector<std::string> {"invoice.buyer-vat-missing@customer"});
    buyer.vat_number = "DE123456789";
    ASSERT_TRUE (invoicing ().update_party (PartyKind::Customer, made->id, buyer,
                                            made->etag));
    auto invoice {issued (wanted)};
    ASSERT_TRUE (invoice.has_value ()) << where (invoice);
    EXPECT_EQ (invoice->currency, "EUR");
    EXPECT_EQ (invoice->language, "en");
    /* 1.5 times 99.99 is 149.985, and 149.99 euro are 1 685.06 kronor. */
    EXPECT_EQ (invoice->worked_out.amounts.total, "149.99");
    EXPECT_EQ (invoice->worked_out.amounts.total_value, "1685.06");
    EXPECT_EQ (invoice->worked_out.amounts.vat[0].note, "Reverse charge");
    EXPECT_EQ (posting (invoice->voucher), "1510 1685.06, 3308 -1685.06");

    auto note {invoicing ().credit_invoice (invoice->id)};
    InvoiceContent half {*note};
    half.date = "2026-02-15";
    half.rate = "9"; /* The rate is that of the invoice. */
    half.lines[0].quantity = "0.5";
    note = invoicing ().update_invoice (note->id, half, note->etag);
    ASSERT_TRUE (note.has_value ()) << where (note);
    EXPECT_EQ (note->rate, "11.2345");
    EXPECT_EQ (note->worked_out.amounts.total, "50.00");
    EXPECT_EQ (note->worked_out.amounts.total_value, "561.73");
    /* Swedish VAT to a customer in Germany may be right, and is remarked on. */
    wanted.lines[0].vat = "25";
    EXPECT_EQ (invoicing ().work_out (wanted)->remarks,
               std::vector<std::string> {"invoice.vat-unusual"});
    expect_sound ();
}

TEST_P (InvoiceTest, one_from_another_program)
{
    ExistingInvoice what;
    what.customer = m_buyer.id;
    what.number = "4711";
    what.date = "2025-12-10";
    what.due = "2026-01-09";
    what.total = "1000";
    what.open = "400";
    auto entered {invoicing ().enter_existing (what)};
    ASSERT_TRUE (entered.has_value ()) << where (entered);
    EXPECT_TRUE (entered->existing);
    EXPECT_EQ (entered->voucher, "");
    EXPECT_EQ (entered->worked_out.amounts.total, "1000.00");
    EXPECT_EQ (where (invoicing ().enter_existing (what)),
               "invoice.number-taken@number");
    what.number = "4712";
    what.open = "1000.01";
    EXPECT_EQ (where (invoicing ().enter_existing (what)), "invoice.open-invalid@open");
    what.open = "";
    what.currency = "EUR";
    EXPECT_EQ (where (invoicing ().enter_existing (what)),
               "invoice.value-missing@value");
    what.currency = "";
    what.due = "";
    auto wrong {invoicing ().enter_existing (what)};
    ASSERT_TRUE (wrong.has_value ()) << where (wrong);
    EXPECT_EQ (wrong->due, "2026-01-09");
    EXPECT_TRUE (invoicing ().delete_invoice (wrong->id, wrong->etag));

    /* Its lines are not here, so a credit note has lines of its own. */
    auto note {invoicing ().credit_invoice (entered->id)};
    ASSERT_TRUE (note.has_value ()) << where (note);
    InvoiceContent back {*note};
    back.date = "2026-02-10";
    back.lines = {{.text = "Rabatt", .quantity = "1", .price = "80", .vat = "25"}};
    note = invoicing ().update_invoice (note->id, back, note->etag);
    ASSERT_TRUE (note.has_value ()) << where (note);
    note = invoicing ().issue_invoice (note->id, note->etag);
    ASSERT_TRUE (note.has_value ()) << where (note);
    EXPECT_EQ (posting (note->voucher), "1510 -100.00, 2611 20.00, 3001 80.00");
    EXPECT_EQ (where (invoicing ().delete_invoice (
                   entered->id, invoicing ().invoice (entered->id)->etag)),
               "invoice.issued@");
    expect_sound ();
}

TEST_P (InvoiceTest, the_list_is_newest_first_and_drafts_before)
{
    std::vector<std::string> ids;
    for (auto date : {"2026-02-10", "2026-02-12", "2026-02-10"})
    {
        auto one {content ()};
        one.date = date;
        ids.push_back (issued (one)->id);
    }
    auto draft {*invoicing ().create_invoice (content ())};
    auto listed {[&] (const InvoiceQuery& query)
                 {
                     std::string all;
                     auto page {invoicing ().invoices (query)};
                     if (!page)
                         return where (page);
                     for (const auto& row : page->items)
                         all += (all.empty () ? "" : " ") +
                             (row.number.empty () ? row.state : row.number);
                     return all + (page->next.empty () ? "" : " ...");
                 }};
    for (int again {0}; again < 2; ++again)
    {
        EXPECT_EQ (listed ({}), "draft F-002 F-003 F-001");
        open_again ();
    }
    EXPECT_EQ (listed ({.limit = 2}), "draft F-002 ...");
    EXPECT_EQ (listed ({.limit = 2, .after = ids[1]}), "F-003 F-001");
    EXPECT_EQ (listed ({.limit = 1, .after = ids[1]}), "F-003 ...");
    EXPECT_EQ (listed ({.after = "none"}), "cursor.invalid@after");
    EXPECT_EQ (listed ({.state = "issued"}), "F-002 F-003 F-001");
    EXPECT_EQ (listed ({.state = "lost"}), "request.invalid@state");
    EXPECT_EQ (listed ({.text = "f-00", .from = "2026-02-11"}), "F-002");
    EXPECT_EQ (listed ({.text = "KUND"}), "draft F-002 F-003 F-001");
    EXPECT_EQ (listed ({.customer = "another"}), "");
    EXPECT_EQ (invoicing ().invoices ({.state = "draft"})->items[0].total, "1355.99");
    /* The numbers go on where they were, whatever the format says. */
    auto now {*invoicing ().settings ()};
    InvoiceSettingsContent settings {now};
    settings.invoice_numbers.format = "{typ}{år2}{nr}/{kund}";
    ASSERT_TRUE (invoicing ().update_settings (settings, now.etag));
    EXPECT_EQ (invoicing ().issue_invoice (draft.id, draft.etag)->number,
               "F264/1001");
    expect_sound ();
}

INSTANTIATE_TEST_SUITE_P (Storage, InvoiceTest, ::testing::ValuesIn (storages ()));
