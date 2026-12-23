// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file cash-fields.hpp
 *  @brief How what is in cash-types.hpp is written as JSON.
 */

#ifndef GCSE_CASH_FIELDS_HPP
#define GCSE_CASH_FIELDS_HPP

#include "cash-types.hpp"
#include "payment-fields.hpp"

namespace gcse
{

template <> struct Fields<CashClosingItem>
{
    using T = CashClosingItem;
    static constexpr auto list = std::make_tuple (
        told ("invoice", &T::invoice), told ("number", &T::number),
        told ("name", &T::name), told ("credit", &T::credit),
        told ("date", &T::date), told ("currency", &T::currency),
        told ("open", &T::open), told ("value", &T::value));
};

template <> struct Fields<CashClosingSide>
{
    using T = CashClosingSide;
    static constexpr auto list = std::make_tuple (
        told ("invoices", &T::invoices), told ("total", &T::total),
        told ("lines", &T::lines));
};

template <> struct Fields<CashClosing>
{
    using T = CashClosing;
    static constexpr auto list = std::make_tuple (
        told ("id", &T::id), told ("of", &T::of), told ("date", &T::date),
        told ("invoices", &T::invoices), told ("total", &T::total),
        told ("voucher", &T::voucher), told ("voucher_label", &T::voucher_label),
        told ("made_at", &T::made_at), told ("made_by", &T::made_by),
        told ("etag", &T::etag));
};

template <> struct Fields<CashClosingPlan>
{
    using T = CashClosingPlan;
    static constexpr auto list = std::make_tuple (
        told ("date", &T::date), told ("cash", &T::cash),
        told ("posted", &T::posted), told ("customers", &T::customers),
        told ("suppliers", &T::suppliers), told ("made", &T::made),
        told ("due", &T::due), told ("etag", &T::etag));
};

template <> struct Fields<NewCashClosing>
{
    using T = NewCashClosing;
    static constexpr auto list = std::make_tuple (
        field ("date", &T::date, 10), field ("etag", &T::etag, 64));
};

template <> struct Fields<CashClosings>
{
    static constexpr auto list = std::make_tuple (
        told ("closings", &CashClosings::closings));
};

} // namespace gcse

#endif /* GCSE_CASH_FIELDS_HPP */
