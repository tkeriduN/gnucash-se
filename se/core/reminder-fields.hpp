// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file reminder-fields.hpp
 *  @brief How reminder-types.hpp is written as JSON.
 */

#ifndef GCSE_REMINDER_FIELDS_HPP
#define GCSE_REMINDER_FIELDS_HPP

#include "json-fields.hpp"
#include "reminder-types.hpp"

namespace gcse
{

template <> struct Fields<NewDelivery>
{
    using T = NewDelivery;
    static constexpr auto list = std::make_tuple (
        field ("way", &T::way, 10), field ("date", &T::date, 10),
        field ("to", &T::to, 50), field ("message_id", &T::message_id, 250),
        field ("reminder", &T::reminder, 64));
};

template <> struct Fields<Delivery>
{
    using T = Delivery;
    static constexpr auto list = std::tuple_cat (
        Fields<NewDelivery>::list,
        std::make_tuple (told ("id", &T::id), told ("made_at", &T::made_at),
                         told ("made_by", &T::made_by)));
};

template <> struct Fields<NewReminder>
{
    using T = NewReminder;
    static constexpr auto list = std::make_tuple (
        field ("date", &T::date, 10), field ("due", &T::due, 10),
        field ("fee", &T::fee, 24), field ("interest", &T::interest),
        field ("compensation", &T::compensation),
        field ("text", &T::text, 1000));
};

template <> struct Fields<InterestPeriod>
{
    using T = InterestPeriod;
    static constexpr auto list = std::make_tuple (
        told ("from", &T::from), told ("to", &T::to), told ("days", &T::days),
        told ("amount", &T::amount), told ("rate", &T::rate),
        told ("interest", &T::interest));
};

template <> struct Fields<ReminderWorkedOut>
{
    using T = ReminderWorkedOut;
    static constexpr auto list = std::make_tuple (
        told ("ordinal", &T::ordinal), told ("date", &T::date),
        told ("due", &T::due), told ("currency", &T::currency),
        told ("open", &T::open), told ("periods", &T::periods),
        told ("interest", &T::interest),
        told ("interest_paid", &T::interest_paid), told ("fee", &T::fee),
        told ("earlier_fees", &T::earlier_fees),
        told ("compensation", &T::compensation),
        told ("earlier_compensation", &T::earlier_compensation),
        told ("fees_paid", &T::fees_paid), told ("total", &T::total),
        told ("remarks", &T::remarks));
};

template <> struct Fields<Reminder>
{
    using T = Reminder;
    static constexpr auto list = std::tuple_cat (
        Fields<ReminderWorkedOut>::list,
        std::make_tuple (told ("id", &T::id), told ("invoice", &T::invoice),
                         told ("number", &T::number), told ("text", &T::text),
                         told ("language", &T::language), told ("sent", &T::sent),
                         told ("made_at", &T::made_at),
                         told ("made_by", &T::made_by), told ("etag", &T::etag)));
};

template <> struct Fields<Claimed>
{
    using T = Claimed;
    static constexpr auto list = std::make_tuple (
        told ("interest", &T::interest), told ("fee", &T::fee),
        told ("compensation", &T::compensation));
};

} // namespace gcse

#endif /* GCSE_REMINDER_FIELDS_HPP */
