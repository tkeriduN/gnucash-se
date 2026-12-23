// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file invoicing-fixture.hpp
 *  @brief Companies that send invoices, for the tests of the invoicing.
 */

#ifndef GCSE_INVOICING_FIXTURE_HPP
#define GCSE_INVOICING_FIXTURE_HPP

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
        std::ifstream file {data_directory () + "/se/reference-rates.json"};
        std::stringstream rates;
        rates << file.rdbuf ();
        rules->reference_rates = from_kept<ReferenceRates> (rates.str ())->rates;
        std::ifstream works {data_directory () + "/se/house-work.json"};
        std::stringstream house_work;
        house_work << works.rdbuf ();
        rules->house_work = *from_request<HouseWorkRules> (house_work.str ());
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

/* And that can. */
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

#endif /* GCSE_INVOICING_FIXTURE_HPP */
