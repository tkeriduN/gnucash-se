// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file invoice-types.hpp
 *  @brief What the invoicing deals with: who one buys from and sells to,
 *  what one sells, and what the company says of itself.
 *
 *  A "...Content" is what is written by the one who uses the program, kept
 *  in the storage and sent in to the API; the structure without that word
 *  adds what the server says of it. How each is written as JSON is in
 *  invoice-fields.hpp. Design: docs/design/16-invoices.md.
 */

#ifndef GCSE_INVOICE_TYPES_HPP
#define GCSE_INVOICE_TYPES_HPP

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace gcse
{

/** A text by language: "sv" and "en". */
using TextIn = std::map<std::string, std::string>;

struct Address
{
    std::string street;  ///< May have several lines.
    std::string postal_code;
    std::string city;
    std::string country; ///< Two letters. Empty is Sweden.
    bool operator== (const Address&) const = default;
};

/* --- Rules ------------------------------------------------------------ */

/** What belongs to a chart of accounts and not to the program: which
 *  accounts invoices are posted on, and the ways that VAT is charged
 *  (se/data/invoicing/). */
struct InvoicingRules
{
    /** What an account is used for, with its number in the chart. */
    struct Account
    {
        std::string key; ///< "receivable", "sales-25".
        std::string number;
        TextIn title;
    };

    /** How a line of a customer invoice is taxed. */
    struct Sale
    {
        std::string code; ///< "25", "eu-services".
        TextIn title;
        int rate = 0;      ///< Percent.
        std::string sales; ///< The key of the account of what is sold,
        std::string vat;   ///< and of the VAT, if there is any.
        /** The customers that it is for: PartyContent::vat. */
        std::string taxed;
        /** "goods" or "service", if it is for one of them only. */
        std::string kind;
        /** What the invoice has to say about it. */
        TextIn note;
        /** The VAT number of the buyer has to be on the invoice. */
        bool buyer_vat = false;
    };

    std::string id;
    TextIn title;
    std::vector<Account> accounts;
    std::vector<Sale> sales;

    const Account* account (const std::string& key) const;
    const Sale* sale (const std::string& code) const;
};

/** The rules as they are for the company, in one language. */
struct InvoicingRulesTold
{
    struct Account
    {
        std::string key;
        std::string title;
        std::string number;  ///< In the chart that the rules are for.
        std::string account; ///< The id of the one that is used, if any is.
        bool chosen = false; ///< In the settings, and not by its number.
    };
    struct Sale
    {
        std::string code;
        std::string title;
        int rate = 0;
        std::string taxed;
        std::string kind;
        std::string note;
        bool buyer_vat = false;
    };
    std::vector<Account> accounts;
    std::vector<Sale> sales;
};

/* --- The settings ----------------------------------------------------- */

/** How a series of numbers is written, and where it begins. */
struct NumberSeries
{
    std::string format; ///< See number-format.hpp.
    int64_t first = 1;
    bool operator== (const NumberSeries&) const = default;
};

/** The ways to pay that are told on an invoice, or paid to. */
struct PaymentMeans
{
    std::string bankgiro;
    std::string plusgiro;
    std::string iban;
    std::string bic;
    bool operator== (const PaymentMeans&) const = default;
};

struct InvoiceSettingsContent
{
    Address address;
    std::string seat;       ///< Where the board has its seat (säte).
    std::string vat_number;
    bool f_tax = false;     ///< "Godkänd för F-skatt".
    std::string email;
    std::string phone;
    std::string website;
    PaymentMeans pay_to;
    int payment_days = 30;
    std::string language = "sv"; ///< Of the invoices, unless the customer has one.
    std::string text;       ///< On every invoice, below the lines.
    bool round_total = false; ///< To whole kronor.
    std::string invoice_series; ///< Of vouchers. Empty: the default one.
    std::string payment_series;
    NumberSeries invoice_numbers {"{nr}", 1};
    NumberSeries customer_numbers {"{nr}", 1};
    NumberSeries supplier_numbers {"{nr}", 1};
    NumberSeries article_numbers {"{nr}", 1};
    /** Other accounts than those of the rules, by key: their ids. */
    std::map<std::string, std::string> accounts;
    bool operator== (const InvoiceSettingsContent&) const = default;
};

struct InvoiceSettings : InvoiceSettingsContent
{
    /** The logotype, by the SHA-256 of its file, if there is one. */
    std::string logo;
    bool numbers_begun = false; ///< An invoice has a number already.
    /** Codes for what may be wrong but is not refused. */
    std::vector<std::string> remarks;
    std::string etag;
};

/* --- The registers ---------------------------------------------------- */

enum class PartyKind
{
    Customer,
    Supplier,
};

struct PartyContent
{
    std::string number; ///< Empty when it is made: the next one.
    std::string name;
    bool person = false; ///< A private person, and no business.
    std::string organisation_number; ///< Of a person: personnummer.
    std::string vat_number;
    Address address;
    std::string contact; ///< "Er referens".
    std::string email;
    std::string phone;
    std::string language; ///< Empty: that of the settings.
    std::string currency; ///< Empty: that of the company.
    /** "domestic", "construction" (reverse charge), "eu" or "export"; for a
     *  supplier "import" instead of the last. */
    std::string vat = "domestic";
    std::optional<int> payment_days; ///< None: those of the settings.
    PaymentMeans pay_to;
    std::string account; ///< What one mostly buys: the id of an account.
    std::string note;    ///< For the company itself.
    bool hidden = false;
    bool operator== (const PartyContent&) const = default;
};

struct Party : PartyContent
{
    std::string id;
    bool in_use = false; ///< It has invoices, and cannot be deleted.
    std::vector<std::string> remarks;
    std::string etag;
};

struct ArticleContent
{
    std::string number;
    std::string name;
    std::string text;  ///< More on the invoice, below the name.
    std::string kind = "service"; ///< Or "goods".
    std::string unit;  ///< "st", "tim".
    std::string price; ///< Without VAT. At most four decimals.
    std::string vat = "25"; ///< Sold within Sweden: a code of a domestic sale.
    std::string account; ///< Empty: the one that goes with the VAT.
    bool hidden = false;
    bool operator== (const ArticleContent&) const = default;
};

struct Article : ArticleContent
{
    std::string id;
    std::string etag;
};

struct RegisterQuery
{
    std::string text;    ///< In the number, the name and so on.
    bool hidden = false; ///< Those that are hidden too.
    int limit = 100;
    std::string after;
};

} // namespace gcse

#endif /* GCSE_INVOICE_TYPES_HPP */
