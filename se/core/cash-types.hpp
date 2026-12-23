// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file cash-types.hpp
 *  @brief The cash method: what is not in the books until it is paid, and is
 *  entered at the end of the year if it has not been. How each is written as
 *  JSON is in cash-fields.hpp.
 *
 *  Design: docs/design/16-invoices.md, section 16.
 */

#ifndef GCSE_CASH_TYPES_HPP
#define GCSE_CASH_TYPES_HPP

#include "payment-types.hpp"

#include <string>
#include <vector>

namespace gcse
{

/** An invoice that was not paid at the end of the year. */
struct CashClosingItem
{
    std::string invoice; ///< An id.
    std::string number;
    std::string name;
    bool credit = false;
    std::string date;
    std::string currency;
    std::string open;
    /** What would be owed in the books: less than nothing for a credit note.
     *  With what the tax agency owes of it. */
    std::string value;
};

/** Those of the customers, or of the suppliers. */
struct CashClosingSide
{
    std::vector<CashClosingItem> invoices;
    std::string total;
    std::vector<PaymentLine> lines; ///< Of the voucher.
};

/** One that has been made: a voucher for the customers or for the suppliers. */
struct CashClosing
{
    std::string id;
    std::string of; ///< "customers" or "suppliers".
    std::string date;
    int invoices = 0;
    std::string total;
    std::string voucher;
    std::string voucher_label;
    Moment made_at;
    std::string made_by;
    std::string etag;
};

/** What is left to enter at the end of a fiscal year. */
struct CashClosingPlan
{
    std::string date; ///< The last day of the year.
    bool cash = false; ///< That year has the cash method.
    bool posted = false; ///< The day is posted: nothing can be entered on it.
    CashClosingSide customers;
    CashClosingSide suppliers;
    std::vector<CashClosing> made; ///< On that day, the first one first.
    /** The last days of the years that have ended, have something left and
     *  can still be entered on. */
    std::vector<std::string> due;
    std::string etag;
};

struct NewCashClosing
{
    std::string date;
    std::string etag; ///< Of the plan that was looked at.
};

struct CashClosings
{
    std::vector<CashClosing> closings;
};

} // namespace gcse

#endif /* GCSE_CASH_TYPES_HPP */
