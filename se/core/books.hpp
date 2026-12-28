// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file books.hpp
 *  @brief What the parts of the command layer that are not in
 *  gcse-core.cpp may do with the books. Inside the command layer only: the
 *  engine shows here. Implemented by Company::Impl.
 *
 *  Design: docs/design/16-invoices.md.
 */

#ifndef GCSE_BOOKS_HPP
#define GCSE_BOOKS_HPP

#include "gcse-core.hpp"

#include <Account.h>
#include <Transaction.h>
#include <qofbook.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace gcse
{

class Books
{
public:
    virtual ~Books () = default;

    virtual QofBook* engine_book () const = 0;
    /** An answer to everything once a command has failed halfway. */
    virtual Result<void> usable () const = 0;

    /** Do the work as one unit in the storage. Everything that can be
     *  refused is refused before: an error from the work means that it
     *  stopped halfway, that nothing of it is kept, and that the company
     *  has to be loaded again. */
    virtual Result<void> command (const std::function<Result<void> ()>& work) = 0;

    /** A voucher that has been checked, to be entered inside a command. */
    struct Ready
    {
        virtual ~Ready () = default;
    };
    virtual Result<std::unique_ptr<Ready>> ready (const NewVoucher& voucher) const = 0;
    virtual Transaction* enter (const Ready& voucher) = 0;
    /** "A 12" for a voucher that is posted, or empty. */
    virtual std::string voucher_label (const std::string& id) const = 0;

    /** One of the company's vouchers, or null. */
    virtual Transaction* transaction_with_id (const std::string& id) const = 0;

    /** One of the company's accounts, or null. */
    virtual ::Account* account_with_id (const std::string& id) const = 0;
    virtual ::Account* account_with_number (const std::string& number) const = 0;

    /** What an account comes to at the end of a day, in hundredths of the
     *  company's currency: preliminary vouchers are counted. */
    virtual int64_t balance_on (const std::string& account,
                                const std::string& date) const = 0;

    /** A voucher on an account: what it puts there in hundredths of the
     *  company's currency, and the day that it is dated. */
    struct OnAccount
    {
        Transaction* trans {nullptr};
        std::chrono::year_month_day date;
        int64_t amount {0};
    };
    /** The vouchers that have lines on an account, each once, in the order
     *  that the account has their first lines. Voided ones are left out. */
    virtual std::vector<OnAccount> vouchers_on (const std::string& account) const = 0;
    /** The day that a voucher is dated. */
    virtual std::chrono::year_month_day day_of (const Transaction* trans) const = 0;

    /** Where the files are, if the company has a directory for them. */
    virtual const DocumentFiles* document_directory () const = 0;

    /** The id of the rules of invoicing that go with the chart that the
     *  company has today; empty when nothing says. */
    virtual std::string invoicing_rules () const = 0;
};

} // namespace gcse

#endif /* GCSE_BOOKS_HPP */
