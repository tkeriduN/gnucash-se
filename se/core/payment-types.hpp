// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file payment-types.hpp
 *  @brief What settles invoices, and what is left of them. How each is
 *  written as JSON is in payment-fields.hpp.
 *
 *  Design: docs/design/16-invoices.md.
 */

#ifndef GCSE_PAYMENT_TYPES_HPP
#define GCSE_PAYMENT_TYPES_HPP

#include "invoice-types.hpp"

#include <optional>
#include <string>
#include <vector>

namespace gcse
{

/** What is settled of one invoice or credit note. */
struct PaymentPart
{
    std::string invoice; ///< An id.
    /** In the currency of the invoice, and more than nothing for a credit
     *  note as well. Less than nothing gives back what was paid too much.
     *  Empty: all that is open. */
    std::string amount;
};

struct NewPayment
{
    /** "payment"; "linked", when the voucher is there already; "offset", a
     *  credit note against an invoice; "loss", when it will not be paid;
     *  "claim", what the tax agency paid of a request for house work; or
     *  "repaid", what it got back. */
    std::string type = "payment";
    std::string date;    ///< Empty: today. Of a linked one that of its voucher.
    std::string account; ///< Where the money is. Empty: the one in the settings.
    /** What came in from a customer, or was paid to a supplier, in the
     *  currency of the company; less than nothing when it went the other
     *  way. Empty: what the parts come to, with the others. */
    std::string amount;
    std::string account_amount; ///< In the currency of the account, if another.
    std::string charge;   ///< What the bank took of it.
    std::string interest; ///< What was paid of interest besides the invoices,
    std::string fee;      ///< and for having been reminded.
    std::string voucher;  ///< Of a linked one: the id.
    /** The id of the request that the tax agency has decided on. A part is
     *  then what it paid of an invoice: what is not named was paid in full,
     *  and what is refused is owed by the customer instead. */
    std::string claim;
    std::string note;
    std::vector<PaymentPart> parts;
};

/** A line of the voucher that it is posted with. */
struct PaymentLine
{
    std::string account;
    std::string number;
    std::string name;
    std::string amount;
};

struct SettledPart
{
    std::string invoice;
    std::string number;
    bool credit = false;
    std::string currency;
    std::string amount;
    std::string value; ///< What that was in the books.
    std::string open;  ///< What is open of the invoice after this.
    /** Of house work: what the tax agency owes less of it. The amount is then
     *  what the customer owes less, and is less than nothing when more. */
    std::string state;
};

/** What a payment would be. */
struct PaymentWorkedOut
{
    std::string date;
    std::string amount;
    std::string rounding; ///< Less than nothing: too little was paid.
    std::string exchange; ///< More than nothing: a gain.
    std::vector<SettledPart> parts;
    std::vector<PaymentLine> lines;
    std::vector<std::string> remarks;
};

struct Payment
{
    std::string id;
    std::string type; ///< As in NewPayment, or "undone": it takes one back.
    std::string date;
    bool supplier = false; ///< Paid to a supplier.
    std::string party; ///< The id of the customer or the supplier,
    std::string name;  ///< and what it is called now.
    std::string account;
    std::string amount;
    std::string charge;
    std::string interest;
    std::string fee;
    std::string rounding;
    std::string exchange;
    std::string note;
    std::string claim;
    std::vector<SettledPart> parts; ///< Without what is open.
    std::string voucher;
    std::string voucher_label;
    std::string undoes;    ///< The one that this takes back.
    std::string undone_by; ///< The one that takes this back.
    Moment made_at;
    std::string made_by;
    std::string etag;
};

struct UndoPayment
{
    std::string date; ///< Of the correcting voucher. Empty: today.
    std::string reason;
};

struct PaymentQuery
{
    std::string of; ///< "customers" or "suppliers"; empty for both.
    std::string party;
    std::string invoice;
    std::string from;
    std::string to;
    int limit = 100;
    std::string after;
};

/** An invoice that something is left to pay of, for what holds payments
 *  against the invoices (the bank import). Credit notes are not among them. */
struct UnpaidInvoice
{
    std::string id;
    bool supplier = false;
    std::string number;    ///< Of one from a supplier: the supplier's.
    std::string reference; ///< What is said when it is paid.
    std::string party;     ///< The id of the customer or the supplier,
    std::string name;      ///< and its name.
    std::string currency;
    int64_t open = 0;      ///< In hundredths of its currency.
    bool foreign = false;  ///< In another currency than the company's.
    std::string date;
    std::string due;
    /** Where a supplier is paid: bankgiro, plusgiro and IBAN, as written. */
    std::vector<std::string> accounts;
};

/* --- What is open ------------------------------------------------------ */

struct OpenItem
{
    std::string id;
    std::string number;
    bool credit = false;
    std::string date;
    std::string due;
    int overdue = 0; ///< Days after the due date; 0 if it is not.
    std::string currency;
    std::string total;
    std::string open;
    std::string value; ///< What is open in the books; a credit note is less
                       ///< than nothing.
};

/** By how long they are overdue: not at all, up to 30, 60 and 90 days, and
 *  more than that. */
using Ages = std::vector<std::string>;

struct OpenParty
{
    std::string id;
    std::string number;
    std::string name;
    std::string value;
    Ages ages;
    std::vector<OpenItem> items;
};

struct LedgerAccount
{
    std::string id;
    std::string number;
    std::string name;
    std::string balance;
};

/** The open invoices on a day, held against the accounts that they are on. */
struct OpenItemsReport
{
    std::string date;
    std::string currency;
    std::vector<OpenParty> parties;
    Ages ages;
    std::string total;
    /** With the cash method: what of it is not in the books. */
    std::string not_in_books;
    std::vector<LedgerAccount> accounts;
    std::string ledger;     ///< What the accounts come to.
    /** Between them, but for what is not in the books; nothing is as it should
     *  be. */
    std::string difference;
};

/** What has been sold to other EU countries without VAT, by buyer. */
struct EuSale
{
    std::string vat_number;
    std::string name;
    std::string goods;
    std::string services;
};

struct EuSalesReport
{
    std::string from;
    std::string to;
    std::string currency;
    std::vector<EuSale> buyers;
    std::string goods;
    std::string services;
};

} // namespace gcse

#endif /* GCSE_PAYMENT_TYPES_HPP */
