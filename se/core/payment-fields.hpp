// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file payment-fields.hpp
 *  @brief What the structures of payment-types.hpp have, for json-fields.hpp.
 */

#ifndef GCSE_PAYMENT_FIELDS_HPP
#define GCSE_PAYMENT_FIELDS_HPP

#include "invoice-fields.hpp"
#include "payment-types.hpp"

namespace gcse
{

template <> struct Fields<PaymentPart>
{
    using T = PaymentPart;
    static constexpr auto list = std::make_tuple (
        field ("invoice", &T::invoice, 64), field ("amount", &T::amount, 24));
};

template <> struct Fields<NewPayment>
{
    using T = NewPayment;
    static constexpr auto list = std::make_tuple (
        field ("type", &T::type, 10), field ("date", &T::date, 10),
        field ("account", &T::account, 64), field ("amount", &T::amount, 24),
        field ("account_amount", &T::account_amount, 24),
        field ("charge", &T::charge, 24), field ("interest", &T::interest, 24),
        field ("fee", &T::fee, 24),
        field ("voucher", &T::voucher, 64), field ("claim", &T::claim, 64),
        field ("note", &T::note, 500),
        field ("parts", &T::parts, 200));
};

template <> struct Fields<PaymentLine>
{
    using T = PaymentLine;
    static constexpr auto list = std::make_tuple (
        told ("account", &T::account), told ("number", &T::number),
        told ("name", &T::name), told ("amount", &T::amount));
};

template <> struct Fields<SettledPart>
{
    using T = SettledPart;
    static constexpr auto list = std::make_tuple (
        told ("invoice", &T::invoice), told ("number", &T::number),
        told ("credit", &T::credit), told ("currency", &T::currency),
        told ("amount", &T::amount), told ("value", &T::value),
        told ("open", &T::open), told ("state", &T::state));
};

template <> struct Fields<PaymentWorkedOut>
{
    using T = PaymentWorkedOut;
    static constexpr auto list = std::make_tuple (
        told ("date", &T::date), told ("amount", &T::amount),
        told ("rounding", &T::rounding), told ("exchange", &T::exchange),
        told ("parts", &T::parts), told ("lines", &T::lines),
        told ("remarks", &T::remarks));
};

template <> struct Fields<Payment>
{
    using T = Payment;
    static constexpr auto list = std::make_tuple (
        told ("id", &T::id), told ("type", &T::type), told ("date", &T::date),
        told ("supplier", &T::supplier), told ("party", &T::party),
        told ("name", &T::name), told ("account", &T::account), told ("amount", &T::amount),
        told ("charge", &T::charge), told ("interest", &T::interest),
        told ("fee", &T::fee),
        told ("rounding", &T::rounding), told ("exchange", &T::exchange),
        told ("note", &T::note), told ("claim", &T::claim),
        told ("parts", &T::parts), told ("voucher", &T::voucher),
        told ("voucher_label", &T::voucher_label), told ("undoes", &T::undoes),
        told ("undone_by", &T::undone_by), told ("made_at", &T::made_at),
        told ("made_by", &T::made_by), told ("etag", &T::etag));
};

template <> struct Fields<UndoPayment>
{
    using T = UndoPayment;
    static constexpr auto list = std::make_tuple (
        field ("date", &T::date, 10), field ("reason", &T::reason, 500));
};

template <> struct Fields<OpenItem>
{
    using T = OpenItem;
    static constexpr auto list = std::make_tuple (
        told ("id", &T::id), told ("number", &T::number),
        told ("credit", &T::credit), told ("date", &T::date),
        told ("due", &T::due), told ("overdue", &T::overdue),
        told ("currency", &T::currency), told ("total", &T::total),
        told ("open", &T::open), told ("value", &T::value));
};

template <> struct Fields<OpenParty>
{
    using T = OpenParty;
    static constexpr auto list = std::make_tuple (
        told ("id", &T::id), told ("number", &T::number),
        told ("name", &T::name), told ("value", &T::value),
        told ("ages", &T::ages), told ("items", &T::items));
};

template <> struct Fields<LedgerAccount>
{
    using T = LedgerAccount;
    static constexpr auto list = std::make_tuple (
        told ("id", &T::id), told ("number", &T::number),
        told ("name", &T::name), told ("balance", &T::balance));
};

template <> struct Fields<OpenItemsReport>
{
    using T = OpenItemsReport;
    static constexpr auto list = std::make_tuple (
        told ("date", &T::date), told ("currency", &T::currency),
        told ("parties", &T::parties), told ("ages", &T::ages),
        told ("total", &T::total), told ("not_in_books", &T::not_in_books),
        told ("accounts", &T::accounts), told ("ledger", &T::ledger), told ("difference", &T::difference));
};

template <> struct Fields<EuSale>
{
    using T = EuSale;
    static constexpr auto list = std::make_tuple (
        told ("vat_number", &T::vat_number), told ("name", &T::name),
        told ("goods", &T::goods), told ("services", &T::services));
};

template <> struct Fields<EuSalesReport>
{
    using T = EuSalesReport;
    static constexpr auto list = std::make_tuple (
        told ("from", &T::from), told ("to", &T::to),
        told ("currency", &T::currency), told ("buyers", &T::buyers),
        told ("goods", &T::goods), told ("services", &T::services));
};

} // namespace gcse

#endif /* GCSE_PAYMENT_FIELDS_HPP */
