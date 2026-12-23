// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file supplier-invoice-types.hpp
 *  @brief The invoices that the company gets. In the code one is a "bill",
 *  so that it is not mistaken for one that the company sends; how each is
 *  written as JSON is in supplier-invoice-fields.hpp.
 *
 *  Design: docs/design/16-invoices.md.
 */

#ifndef GCSE_SUPPLIER_INVOICE_TYPES_HPP
#define GCSE_SUPPLIER_INVOICE_TYPES_HPP

#include "payment-types.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gcse
{

/** What a part of it is posted on. */
struct BillLine
{
    std::string account;
    std::string text;
    /** Without VAT, in the currency of the invoice. Empty for one line at
     *  most: what is left of the total. */
    std::string amount;
    std::string vat;        ///< The code of a purchase in the rules.
    std::string vat_amount; ///< Empty: what the rate comes to.
    bool operator== (const BillLine&) const = default;
};

struct BillContent
{
    std::string supplier;  ///< An id.
    bool credit = false;   ///< A credit note; its amounts are positive.
    std::string credits;   ///< The id of the invoice that it credits.
    std::string number;    ///< The supplier's.
    std::string date;
    /** The date of the voucher. Empty: that of the invoice, or the first day
     *  that is not posted yet. */
    std::string booked;
    std::string due;       ///< Empty: by the terms of the supplier.
    std::string reference; ///< What to pay it with: an OCR number.
    std::string currency;  ///< Empty: the supplier's.
    std::string rate;
    std::string total;     ///< With VAT, as it is on the invoice.
    std::string note;
    std::vector<BillLine> lines;
    bool operator== (const BillContent&) const = default;
};

struct NewBill : BillContent
{
    std::vector<std::string> documents; ///< The ids of its documents.
};

struct BillLineAmount
{
    std::string net;
    std::string vat; ///< With reverse charge none of it is on the invoice.
};

struct BillAmounts
{
    std::vector<BillLineAmount> lines;
    std::string net;
    std::string vat;
    std::string rounding;
    std::string total;
    std::string total_value; ///< In the company's currency, if another one.
};

/** One as it would be if it was entered now. */
struct BillWorkedOut
{
    std::string date;
    std::string booked;
    std::string due;
    std::string currency;
    bool cash = false; ///< It is entered in the books when it is paid.
    BillAmounts amounts;
    std::vector<PaymentLine> posting;
    std::vector<Hindrance> hindrances;
    std::vector<std::string> remarks;
};

/** One in a list. */
struct BillRow
{
    std::string id;
    int64_t serial = 0;    ///< The company's own number of it.
    bool credit = false;
    bool existing = false; ///< Posted by another program.
    bool voided = false;   ///< Taken back after it was posted.
    std::string number;
    std::string supplier;
    std::string name;
    std::string date;
    std::string due;
    std::string currency;
    std::string total;
    std::string credits;
    std::string reference;
    PaymentMeans pay_to;   ///< Of the supplier, as it is now.
    bool pay_to_changed = false; ///< Since the invoice was entered.
    std::string open;
};

struct Bill : BillContent
{
    std::string id;
    int64_t serial = 0;
    bool existing = false;
    bool voided = false;
    std::string name;      ///< Of the supplier, as it was then.
    PaymentMeans pay_to;
    bool pay_to_changed = false; ///< As in the row.
    BillWorkedOut worked_out;
    /** Its papers, with the cash method; otherwise they are on its voucher. */
    std::vector<std::string> documents;
    std::string voucher; ///< As in Invoice.
    std::string voucher_label;
    Moment made_at;
    std::string made_by;
    std::vector<BillRow> credit_notes;
    std::string open;
    std::string open_value;
    std::vector<InvoiceSettled> settled;
    std::string etag;
};

/** One that another program has posted: to be paid here. */
struct ExistingBill
{
    std::string supplier;
    bool credit = false;
    std::string number;
    std::string date;
    std::string due;
    std::string reference;
    std::string currency;
    std::string total;
    std::string open;
    std::string value;
};

struct BillQuery
{
    std::string text;     ///< In the numbers, the name and the reference.
    std::string supplier;
    std::string from;
    std::string to;
    bool open = false;
    bool overdue = false;
    /** "date", the latest first; or "due", the first to pay first. */
    std::string order;
    int limit = 100;
    std::string after;
};

} // namespace gcse

#endif /* GCSE_SUPPLIER_INVOICE_TYPES_HPP */
