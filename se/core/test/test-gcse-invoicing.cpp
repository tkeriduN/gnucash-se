// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-invoicing.cpp
 *  @brief The invoicing, through gcse::Company and its Invoicing alone.
 */

#include "core-fixture.hpp"

#include <invoice-fields.hpp>
#include <invoicing.hpp>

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
