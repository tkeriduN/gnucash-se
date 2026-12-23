// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file supplier-invoice-fields.hpp
 *  @brief What the structures of supplier-invoice-types.hpp have, for
 *  json-fields.hpp.
 */

#ifndef GCSE_SUPPLIER_INVOICE_FIELDS_HPP
#define GCSE_SUPPLIER_INVOICE_FIELDS_HPP

#include "payment-fields.hpp"
#include "supplier-invoice-types.hpp"

namespace gcse
{

template <> struct Fields<BillLine>
{
    using T = BillLine;
    static constexpr auto list = std::make_tuple (
        field ("account", &T::account, 64), field ("text", &T::text, 200),
        field ("amount", &T::amount, 24), field ("vat", &T::vat, 20),
        field ("vat_amount", &T::vat_amount, 24));
};

template <> struct Fields<BillContent>
{
    using T = BillContent;
    static constexpr auto list = std::make_tuple (
        field ("supplier", &T::supplier, 64), field ("credit", &T::credit),
        field ("credits", &T::credits, 64), field ("number", &T::number, 40),
        field ("date", &T::date, 10), field ("booked", &T::booked, 10),
        field ("due", &T::due, 10), field ("reference", &T::reference, 40),
        field ("currency", &T::currency, 3), field ("rate", &T::rate, 20),
        field ("total", &T::total, 24), field ("note", &T::note, 1000),
        field ("lines", &T::lines, 200));
};

template <> struct Fields<NewBill>
{
    static constexpr auto list = std::tuple_cat (
        Fields<BillContent>::list,
        std::make_tuple (field ("documents", &NewBill::documents, 20)));
};

template <> struct Fields<BillLineAmount>
{
    static constexpr auto list = std::make_tuple (
        told ("net", &BillLineAmount::net), told ("vat", &BillLineAmount::vat));
};

template <> struct Fields<BillAmounts>
{
    using T = BillAmounts;
    static constexpr auto list = std::make_tuple (
        told ("lines", &T::lines), told ("net", &T::net), told ("vat", &T::vat),
        told ("rounding", &T::rounding), told ("total", &T::total),
        told ("total_value", &T::total_value));
};

template <> struct Fields<BillWorkedOut>
{
    using T = BillWorkedOut;
    static constexpr auto list = std::make_tuple (
        told ("date", &T::date), told ("booked", &T::booked),
        told ("due", &T::due), told ("currency", &T::currency),
        told ("cash", &T::cash),
        told ("amounts", &T::amounts), told ("posting", &T::posting),
        told ("hindrances", &T::hindrances), told ("remarks", &T::remarks));
};

template <> struct Fields<BillRow>
{
    using T = BillRow;
    static constexpr auto list = std::make_tuple (
        told ("id", &T::id), told ("serial", &T::serial),
        told ("credit", &T::credit), told ("existing", &T::existing),
        told ("voided", &T::voided), told ("number", &T::number),
        told ("supplier", &T::supplier), told ("name", &T::name),
        told ("date", &T::date), told ("due", &T::due),
        told ("currency", &T::currency), told ("total", &T::total),
        told ("credits", &T::credits), told ("reference", &T::reference),
        told ("pay_to", &T::pay_to),
        told ("pay_to_changed", &T::pay_to_changed), told ("open", &T::open));
};

template <> struct Fields<Bill>
{
    using T = Bill;
    static constexpr auto list = std::tuple_cat (
        Fields<BillContent>::list,
        std::make_tuple (told ("id", &T::id), told ("serial", &T::serial),
                         told ("existing", &T::existing),
                         told ("voided", &T::voided), told ("name", &T::name),
                         told ("pay_to", &T::pay_to),
                         told ("pay_to_changed", &T::pay_to_changed),
                         told ("worked_out", &T::worked_out),
                         told ("documents", &T::documents),
                         told ("voucher", &T::voucher),
                         told ("voucher_label", &T::voucher_label),
                         told ("made_at", &T::made_at),
                         told ("made_by", &T::made_by),
                         told ("credit_notes", &T::credit_notes),
                         told ("open", &T::open),
                         told ("open_value", &T::open_value),
                         told ("settled", &T::settled),
                         told ("etag", &T::etag)));
};

template <> struct Fields<ExistingBill>
{
    using T = ExistingBill;
    static constexpr auto list = std::make_tuple (
        field ("supplier", &T::supplier, 64), field ("credit", &T::credit),
        field ("number", &T::number, 40), field ("date", &T::date, 10),
        field ("due", &T::due, 10), field ("reference", &T::reference, 40),
        field ("currency", &T::currency, 3), field ("total", &T::total, 24),
        field ("open", &T::open, 24), field ("value", &T::value, 24));
};

} // namespace gcse

#endif /* GCSE_SUPPLIER_INVOICE_FIELDS_HPP */
