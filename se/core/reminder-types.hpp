// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file reminder-types.hpp
 *  @brief That an invoice was sent, and that it was asked for again when it
 *  was not paid. How each is written as JSON is in reminder-fields.hpp.
 *
 *  Design: docs/design/16-invoices.md.
 */

#ifndef GCSE_REMINDER_TYPES_HPP
#define GCSE_REMINDER_TYPES_HPP

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gcse
{

/** A moment: kept as seconds since 1970, and told as RFC 3339 in UTC. */
struct Moment
{
    int64_t seconds = 0;
    bool operator== (const Moment&) const = default;
};

struct NewDelivery
{
    std::string way = "mail"; ///< "mail", "post" or "other".
    std::string date;         ///< Empty: today.
    std::vector<std::string> to; ///< The addresses that it was mailed to.
    /** Of the message. The same one is one delivery, however many times it
     *  is said. */
    std::string message_id;
    std::string reminder; ///< It was this reminder that was sent.
};

struct Delivery : NewDelivery
{
    std::string id;
    Moment made_at;
    std::string made_by;
};

struct NewReminder
{
    std::string date; ///< Empty: today.
    std::string due;  ///< Empty: by the days in the settings.
    /** Not said: what was agreed on the invoice, on the first reminder.
     *  Empty: none. */
    std::optional<std::string> fee;
    std::optional<bool> interest; ///< Not said: as on the invoice.
    /** The compensation for late payment that the law gives between
     *  businesses. Not said: as the settings say, once for an invoice. */
    std::optional<bool> compensation;
    std::string text;
};

/** Days with the same rate and the same amount that is not paid. */
struct InterestPeriod
{
    std::string from;
    std::string to;
    int days = 0;
    std::string amount;
    std::string rate; ///< Percent a year.
    std::string interest;
};

/** What a reminder asks for, in the currency of the invoice. */
struct ReminderWorkedOut
{
    int ordinal = 1; ///< The how many-th of the invoice.
    std::string date;
    std::string due;
    std::string currency;
    std::string open; ///< Of the invoice.
    std::vector<InterestPeriod> periods;
    std::string interest;
    std::string interest_paid; ///< That has been taken away from it.
    std::string fee;
    std::string earlier_fees; ///< Of the reminders before, not paid.
    std::string compensation; ///< For late payment, asked for with this one.
    /** Asked for with a reminder before, and not paid. */
    std::string earlier_compensation;
    /** Paid of fees for reminders before the compensation was asked for:
     *  it is taken off the compensation. */
    std::string fees_paid;
    std::string total;
    std::vector<std::string> remarks;
};

struct Reminder : ReminderWorkedOut
{
    std::string id;
    std::string invoice;
    std::string number; ///< Of the invoice.
    std::string text;
    std::string language;
    bool sent = false;
    Moment made_at;
    std::string made_by;
    std::string etag;
};

/** What has been asked for besides the invoice itself and is not paid. */
struct Claimed
{
    std::string interest;
    std::string fee;
    std::string compensation; ///< For late payment.
};

} // namespace gcse

#endif /* GCSE_REMINDER_TYPES_HPP */
