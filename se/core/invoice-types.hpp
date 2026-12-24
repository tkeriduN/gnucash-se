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

#include "reminder-types.hpp"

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

/** The reference rate of the central bank, in percent, from a day on. */
struct ReferenceRate
{
    std::string from; ///< The first of January or July.
    std::string rate;
    bool operator== (const ReferenceRate&) const = default;
};

/** The file with those that the program knows. */
struct ReferenceRates
{
    std::vector<ReferenceRate> rates;
};

/** What the tax agency pays of work at home: ROT and RUT
 *  (se/data/house-work.json). */
struct HouseWorkRules
{
    /** From a day on. Amounts are in kronor. */
    struct Rate
    {
        std::string from;
        int rot = 0;           ///< Percent of the labour, with VAT.
        int rut = 0;
        std::string limit;     ///< What a person can get in a year, of both,
        std::string rot_limit; ///< and of ROT.
    };
    struct Work
    {
        std::string code; ///< Of the tax agency: "BYGG".
        std::string kind; ///< "rot" or "rut".
        TextIn title;
        bool flat = false; ///< At a flat rate: no hours are told.
    };
    std::vector<std::string> about; ///< What the file says of itself.
    std::vector<Rate> rates; ///< In order.
    std::vector<Work> works;

    const Work* work (const std::string& code) const;
    /** The one that holds on a day; null before the first. */
    const Rate* rate (const std::string& date) const;
};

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
        /** Nothing is wrong when there is none. */
        bool optional = false;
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
        /** The VAT return has it by the date of the invoice with the cash
         *  method too: such an invoice is entered at once. */
        bool by_invoice = false;
    };

    /** How a line of a supplier's invoice is taxed. */
    struct Purchase
    {
        std::string code; ///< "25", "eu-services".
        TextIn title;
        int rate = 0;       ///< Percent.
        std::string vat;    ///< The key of the account of the input VAT.
        /** With reverse charge the VAT is not on the invoice, and is owed to
         *  the state as well: the key of that account, */
        std::string owed;
        /** and of one whose sum goes in the right box of the VAT return. */
        std::string bought;
        std::string taxed;  ///< The suppliers that it is for.
        bool by_invoice = false; ///< As of a sale.
    };

    std::string id;
    TextIn title;
    std::vector<Account> accounts;
    std::vector<Sale> sales;
    std::vector<Purchase> purchases;
    /** Not of the chart, and in a file of their own; in order. */
    std::vector<ReferenceRate> reference_rates;
    HouseWorkRules house_work; ///< Likewise.

    const Account* account (const std::string& key) const;
    const Sale* sale (const std::string& code) const;
    const Purchase* purchase (const std::string& code) const;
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
        bool optional = false;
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
    struct Purchase
    {
        std::string code;
        std::string title;
        int rate = 0;
        bool reverse = false;
        std::string taxed;
        std::string bought; ///< The number of the account that goes with it.
    };
    struct Work
    {
        std::string code;
        std::string kind;
        std::string title;
        bool flat = false;
    };
    std::vector<Account> accounts;
    std::vector<Sale> sales;
    std::vector<Purchase> purchases;
    std::vector<ReferenceRate> reference_rates; ///< With those of the settings.
    std::vector<HouseWorkRules::Rate> house_work_rates;
    std::vector<Work> house_works;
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

/** From when the company enters invoices in its books in another way:
 *  "invoice", when they are issued or come, or "cash", when they are paid. */
struct MethodChange
{
    std::string from; ///< The first day of a fiscal year.
    std::string method;
    bool operator== (const MethodChange&) const = default;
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
    /** What is asked for when an invoice is paid too late: "law", "agreed"
     *  at the rate below, or "none". */
    std::string late_interest = "law";
    std::string late_interest_rate; ///< Percent a year.
    std::string reminder_fee; ///< Empty: none. It takes an agreement.
    /** Whether a reminder to a business or a public body asks for the
     *  compensation for late payment that the law gives. */
    bool late_compensation = false;
    int reminder_days = 10;   ///< To pay when one has been reminded.
    /** Those that the program does not know, or other ones. */
    std::vector<ReferenceRate> reference_rates;
    std::string invoice_series; ///< Of vouchers. Empty: the default one.
    std::string payment_series;
    std::string supplier_invoice_series;
    NumberSeries invoice_numbers {"{nr}", 1};
    NumberSeries customer_numbers {"{nr}", 1};
    NumberSeries supplier_numbers {"{nr}", 1};
    NumberSeries article_numbers {"{nr}", 1};
    /** Other accounts than those of the rules, by key: their ids. */
    std::map<std::string, std::string> accounts;
    std::vector<MethodChange> methods; ///< Before the first: "invoice".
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

/* --- Customer invoices ------------------------------------------------ */

/** A line of an invoice. */
struct InvoiceLine
{
    std::string article;  ///< The id of the one it was filled in from.
    std::string text;     ///< What is sold. May have several lines.
    /** At most four decimals. Without one the line is a text and nothing
     *  else. */
    std::string quantity;
    std::string unit;
    std::string price;    ///< Of one, in the currency of the invoice.
    std::string discount; ///< Percent, at most two decimals.
    std::string vat;      ///< The code of a sale in the rules.
    std::string account;  ///< Empty: the one that goes with the VAT.
    /** On a credit note: which line of the invoice it credits, from 1. The
     *  price, the discount, the VAT and the account are those of that line. */
    std::optional<int> credits;
    /** On a credit note: an amount of the line, and no quantity. */
    std::string amount;
    /** With house work: "labour", "material", or "other", which is empty; and
     *  for the first two the kind of work, in the rules. */
    std::string cost;
    std::string work;
    std::string hours; ///< Of labour. Empty: the quantity, if that is hours.
    bool operator== (const InvoiceLine&) const = default;
};

/** Someone who gets a tax reduction for the work. */
struct HouseWorkBuyer
{
    std::string name;
    std::string personal_number;
    /** In whole kronor, for one who has not all of the year's left. Empty: a
     *  share as large as that of the others who say nothing. */
    std::string amount;
    bool operator== (const HouseWorkBuyer&) const = default;
};

/** ROT or RUT: a part of the price is paid by the tax agency. */
struct HouseWork
{
    std::string kind; ///< "rot" or "rut".
    std::vector<HouseWorkBuyer> buyers; ///< Empty: the customer.
    /** Of ROT: the property ("NYBY 1:1"); or for a flat, the number of the
     *  housing association and that of the flat. */
    std::string property;
    std::string association;
    std::string apartment;
    bool operator== (const HouseWork&) const = default;
};

struct InvoiceContent
{
    std::string customer;     ///< An id.
    bool credit = false;      ///< A credit note.
    std::string credits;      ///< The id of the invoice that it credits, or
    std::string credits_text; ///< which one it is, if it is not here.
    std::string date;         ///< Empty: the day that it is issued.
    std::string delivered_from; ///< When delivery was over several days.
    std::string delivered;    ///< The day of delivery, if it is another one.
    std::string due;          ///< Empty: by the terms.
    std::optional<int> payment_days; ///< None: the customer's.
    std::string language;     ///< Empty: the customer's.
    std::string currency;     ///< Empty: the customer's.
    std::string rate;         ///< What one of the currency is worth here.
    bool prices_with_vat = false; ///< Only for private persons.
    std::string your_reference;   ///< Empty: the customer's contact.
    std::string our_reference;
    std::string order;        ///< The customer's order number or mark.
    std::string text;         ///< Above the lines.
    std::string exempt_note;  ///< Why there is no VAT, if not as in the rules.
    std::optional<HouseWork> house_work;
    std::vector<InvoiceLine> lines;
    bool operator== (const InvoiceContent&) const = default;
};

/** What is said of the VAT with one code. Amounts are in the currency of
 *  the invoice; the values in that of the company, if it is another one. */
struct InvoiceVat
{
    std::string code;
    std::string title;
    int rate = 0;
    std::string net;
    std::string vat;
    std::string net_value;
    std::string vat_value;
    std::string note; ///< What the invoice has to say about it.
};

/** What the work came to, with VAT. On a credit note: what is taken back. */
struct HouseWorkAmounts
{
    struct Work
    {
        std::string work; ///< The code,
        std::string title;
        std::string hours;
        std::string labour;
        std::string material;
    };
    int percent = 0;
    std::vector<Work> works;
    std::string labour;
    std::string material;
    std::string other;
    std::string deduction;
    std::string to_pay; ///< What is left of the total for the customer.
    std::vector<std::string> shares; ///< Of the deduction, by buyer.
};

struct InvoiceAmounts
{
    std::vector<std::string> lines; ///< Of each line; empty for a text.
    std::vector<InvoiceVat> vat;
    std::string net;
    std::string vat_total;
    std::string rounding;
    std::string total;
    std::string vat_value;   ///< In the company's currency, if another one.
    std::string total_value;
    std::optional<HouseWorkAmounts> house_work;

    /** What the customer is to pay, or gets back. */
    const std::string& to_pay () const
    { return house_work ? house_work->to_pay : total; }
};

/** What is wrong with something that is not refused for it yet. */
struct Hindrance
{
    std::string code;
    std::string detail;
    std::string field;
};

/** An invoice as it would be if it was issued now. */
struct InvoiceWorkedOut
{
    std::string date;
    std::string due;
    std::string language;
    std::string currency;
    bool cash = false; ///< It is entered in the books when it is paid.
    InvoiceAmounts amounts;
    std::vector<Hindrance> hindrances; ///< It cannot be issued for these.
    std::vector<std::string> remarks;  ///< Codes; may still be right.
};

/** Who an invoice is to, as it was when the invoice was issued. */
struct InvoiceBuyer
{
    std::string number;
    std::string name;
    bool person = false;
    std::string organisation_number;
    std::string vat_number;
    Address address;
    std::string email;
};

/** Who an invoice is from, as it was then. Kept once for all the invoices
 *  that say the same. */
struct InvoiceSeller
{
    std::string name;
    std::string organisation_number;
    Address address;
    std::string seat;
    std::string vat_number;
    bool f_tax = false;
    std::string email;
    std::string phone;
    std::string website;
    PaymentMeans pay_to;
    std::string text;
    std::string late_interest; ///< As in the settings; empty: nothing is said.
    std::string late_interest_rate;
    std::string reminder_fee;
    /** What is asked for of a business that pays late, when the settings
     *  said so: the amount of the law that day. Empty: nothing is said. */
    std::string late_compensation;
    std::string logo;      ///< The SHA-256 of its file,
    int64_t logo_size = 0;
    std::string logo_kind; ///< and what it is.
    bool operator== (const InvoiceSeller&) const = default;
};

/** An invoice in a list. */
struct InvoiceRow
{
    std::string id;
    std::string state;    ///< "draft" or "issued".
    bool credit = false;
    bool existing = false; ///< Issued by another program.
    std::string number;
    std::string customer; ///< The id,
    std::string name;     ///< and what it is called on the invoice.
    std::string date;
    std::string due;
    std::string currency;
    std::string total;
    std::string to_pay;   ///< With house work: what the customer pays of it.
    std::string credits;  ///< The invoice that it credits, if it is here.
    /** What is left to pay; of a credit note what is left to give back. Less
     *  than nothing when too much has been paid. Empty for a draft. */
    std::string open;
    std::string sent;     ///< The day that it was sent, at last.
    int reminders = 0;
    std::string reminded; ///< The day of the last reminder.
    bool operator== (const InvoiceRow&) const = default;
};

/** The PDF of an invoice that has been issued: it is made once, and is what
 *  the customer gets. */
struct InvoiceFile
{
    std::string document; ///< Its id among the documents; empty if it is on
                          ///< no voucher.
    std::string sha256;
    int64_t size = 0;
    Moment made_at;
};

/** What has been paid of an invoice, or settled in another way. */
struct InvoiceSettled
{
    std::string id;   ///< Of the payment.
    std::string type;
    std::string date;
    std::string amount;
};

/** What has become of what the tax agency pays of an invoice. */
struct HouseWorkStatus
{
    std::string deduction; ///< On the invoice.
    std::string credited;
    std::string claimed;
    std::string received; ///< Less than nothing: more has been paid back.
    std::string refused;  ///< The customer owes it instead.
    std::string open;     ///< Less than nothing: it is to be paid back.
};

struct Invoice : InvoiceContent
{
    std::string id;
    std::string state;
    bool existing = false;
    std::string number;    ///< As it is written: "F-0007".
    std::string reference; ///< The OCR number to pay with.
    InvoiceWorkedOut worked_out;
    std::optional<InvoiceBuyer> buyer;   ///< Once it is issued.
    std::optional<InvoiceSeller> seller; ///< Likewise.
    /** The id of its voucher, if it has one: with the cash method that of the
     *  end of the year, if it was not paid then. */
    std::string voucher;
    std::string voucher_label; ///< "A 12" once that is posted.
    Moment issued_at;
    std::string issued_by;
    std::vector<InvoiceRow> credit_notes; ///< Those that credit it.
    std::optional<InvoiceFile> file;
    std::string open;       ///< As in InvoiceRow.
    std::string open_value; ///< In the books, if it is in another currency.
    std::vector<InvoiceSettled> settled;
    std::vector<Delivery> deliveries; ///< Of it and of its reminders.
    std::vector<Reminder> reminders;
    std::optional<Claimed> claimed;   ///< By the reminders.
    std::optional<HouseWorkStatus> house_work_status;
    std::string etag;
};

/** What goes on the paper. A draft is as if it was issued now, but for its
 *  number. */
struct InvoicePrint
{
    Invoice invoice; ///< With the buyer and the seller, and all filled in.
    std::string credits;      ///< The number of the invoice that it credits,
    std::string credits_date; ///< and its date, if that is here.
    std::string company_currency;
    std::string qr; ///< The code to pay with, as SVG; empty if there is none.
};

/** What goes on the paper of a reminder. */
struct ReminderPrint
{
    Reminder reminder;
    Invoice invoice;
    InvoiceBuyer buyer; ///< As they were when it was made.
    InvoiceSeller seller;
    std::vector<Reminder> earlier;
    std::string company_currency;
    std::string qr;
};

/** An invoice that another program issued: to be paid here, and nothing
 *  else. It is in the opening balances and is not posted again. */
struct ExistingInvoice
{
    std::string customer;
    bool credit = false;
    std::string number;
    std::string date;
    std::string due;
    std::string reference;
    std::string currency;  ///< Empty: that of the company.
    std::string total;
    std::string open;      ///< What is left to pay of it.
    std::string value;     ///< What that is in the books, if in another currency.
};

struct InvoiceQuery
{
    std::string text;      ///< In the number, the name and the reference.
    std::string state;     ///< "draft" or "issued"; empty for both.
    std::string customer;
    std::string from;      ///< The first and the last date.
    std::string to;
    bool open = false;     ///< Only what is not settled,
    bool overdue = false;  ///< or not, and should have been.
    int limit = 100;
    std::string after;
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
