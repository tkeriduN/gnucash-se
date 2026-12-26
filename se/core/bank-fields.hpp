// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file bank-fields.hpp
 *  @brief What the structures of bank-types.hpp have, for json-fields.hpp.
 */

#ifndef GCSE_BANK_FIELDS_HPP
#define GCSE_BANK_FIELDS_HPP

#include "bank-types.hpp"
#include "json-fields.hpp"
#include "payment-fields.hpp"

namespace gcse
{

template <> struct Fields<BankLayout>
{
    using T = BankLayout;
    static constexpr auto list = std::make_tuple (
        field ("header_row", &T::header_row), field ("first_row", &T::first_row),
        field ("date", &T::date), field ("value_date", &T::value_date),
        field ("text", &T::text, 64), field ("counterparty", &T::counterparty),
        field ("reference", &T::reference), field ("bank_id", &T::bank_id),
        field ("amount", &T::amount), field ("paid_in", &T::paid_in),
        field ("paid_out", &T::paid_out), field ("balance", &T::balance),
        field ("currency", &T::currency), field ("account", &T::account),
        field ("clearing", &T::clearing), field ("decimal", &T::decimal, 1),
        field ("date_order", &T::date_order, 3), field ("negate", &T::negate));
};

template <> struct Fields<BankAccountContent>
{
    using T = BankAccountContent;
    static constexpr auto list = std::make_tuple (
        field ("name", &T::name, 100), field ("account", &T::account, 64),
        field ("bank", &T::bank, 60), field ("number", &T::number, 40),
        field ("hidden", &T::hidden));
};

template <> struct Fields<BankAccount>
{
    using T = BankAccount;
    static constexpr auto list = std::tuple_cat (
        Fields<BankAccountContent>::list,
        std::make_tuple (
            told ("id", &T::id), told ("account_number", &T::account_number),
            told ("account_name", &T::account_name),
            told ("known_as", &T::known_as), told ("layout", &T::layout),
            told ("statements", &T::statements), told ("lines", &T::lines),
            told ("todo", &T::todo),
            told ("last_date", &T::last_date),
            told ("last_balance", &T::last_balance), told ("etag", &T::etag)));
};

template <> struct Fields<BankFinding>
{
    using T = BankFinding;
    static constexpr auto list = std::make_tuple (
        told ("weight", &T::weight), told ("code", &T::code),
        told ("row", &T::row), told ("detail", &T::detail));
};

template <> struct Fields<BankPart>
{
    using T = BankPart;
    static constexpr auto list = std::make_tuple (
        told ("amount", &T::amount), told ("reference", &T::reference),
        told ("text", &T::text), told ("counterparty", &T::counterparty),
        told ("counterparty_account", &T::counterparty_account),
        told ("bank_id", &T::bank_id));
};

/* A voucher as it is asked for (NewVoucher of the API), for the one that a
 * line is entered as. */
template <> struct Fields<LineObject>
{
    using T = LineObject;
    static constexpr auto list = std::make_tuple (
        field ("dimension", &T::dimension, 20), field ("code", &T::code, 100),
        field ("name", &T::name, 200));
};

template <> struct Fields<VoucherLine>
{
    using T = VoucherLine;
    static constexpr auto list = std::make_tuple (
        field ("account", &T::account, 64), field ("amount", &T::amount, 24),
        field ("foreign_amount", &T::foreign_amount, 24),
        field ("text", &T::text, 1000), field ("objects", &T::objects, 100));
};

template <> struct Fields<NewVoucher>
{
    using T = NewVoucher;
    static constexpr auto list = std::make_tuple (
        field ("date", &T::date, 10), field ("text", &T::text, 1000),
        field ("series", &T::series, 20),
        field ("vat_period", &T::vat_period, 20),
        field ("lines", &T::lines, 1000));
};

template <> struct Fields<MatchedLine>
{
    using T = MatchedLine;
    static constexpr auto list = std::make_tuple (
        field ("line", &T::line, 80), field ("amount", &T::amount, 24));
};

template <> struct Fields<BankPayment>
{
    using T = BankPayment;
    static constexpr auto list = std::make_tuple (
        field ("parts", &T::parts, 200), field ("charge", &T::charge, 24),
        field ("interest", &T::interest, 24), field ("fee", &T::fee, 24),
        field ("note", &T::note, 500));
};

template <> struct Fields<NewBankMatch>
{
    using T = NewBankMatch;
    static constexpr auto list = std::make_tuple (
        field ("how", &T::how, 10), field ("lines", &T::lines, 100),
        field ("voucher", &T::voucher, 64), field ("entry", &T::entry),
        field ("settles", &T::settles), field ("reason", &T::reason, 500));
};

template <> struct Fields<BankMatch>
{
    using T = BankMatch;
    static constexpr auto list = std::make_tuple (
        told ("id", &T::id), told ("how", &T::how), told ("lines", &T::lines),
        told ("voucher", &T::voucher),
        told ("voucher_label", &T::voucher_label),
        told ("voucher_date", &T::voucher_date),
        told ("voucher_text", &T::voucher_text), told ("payment", &T::payment),
        told ("reason", &T::reason), told ("made_at", &T::made_at),
        told ("made_by", &T::made_by), told ("etag", &T::etag));
};

template <> struct Fields<BankLineMatch>
{
    using T = BankLineMatch;
    static constexpr auto list = std::make_tuple (
        told ("id", &T::id), told ("how", &T::how), told ("amount", &T::amount),
        told ("voucher", &T::voucher),
        told ("voucher_label", &T::voucher_label),
        told ("voucher_date", &T::voucher_date), told ("payment", &T::payment),
        told ("reason", &T::reason));
};

template <> struct Fields<SuggestedInvoice>
{
    using T = SuggestedInvoice;
    static constexpr auto list = std::make_tuple (
        told ("id", &T::id), told ("supplier", &T::supplier),
        told ("number", &T::number), told ("name", &T::name),
        told ("currency", &T::currency), told ("open", &T::open),
        told ("due", &T::due));
};

template <> struct Fields<BankSuggestion>
{
    using T = BankSuggestion;
    static constexpr auto list = std::make_tuple (
        told ("kind", &T::kind), told ("certain", &T::certain),
        told ("match", &T::match), told ("voucher_label", &T::voucher_label),
        told ("voucher_date", &T::voucher_date),
        told ("voucher_text", &T::voucher_text),
        told ("invoices", &T::invoices), told ("by", &T::by),
        told ("rounding", &T::rounding), told ("exchange", &T::exchange),
        told ("other_line", &T::other_line),
        told ("other_bank_account", &T::other_bank_account),
        told ("times", &T::times), told ("of", &T::of));
};

template <> struct Fields<BankLine>
{
    using T = BankLine;
    static constexpr auto list = std::make_tuple (
        told ("id", &T::id), told ("statement", &T::statement),
        told ("number", &T::number), told ("bank_account", &T::bank_account),
        told ("date", &T::date), told ("value_date", &T::value_date),
        told ("amount", &T::amount), told ("text", &T::text),
        told ("reference", &T::reference),
        told ("counterparty", &T::counterparty),
        told ("counterparty_account", &T::counterparty_account),
        told ("bank_id", &T::bank_id), told ("balance", &T::balance),
        told ("parts", &T::parts), told ("row", &T::row),
        told ("state", &T::state), told ("left", &T::left),
        told ("matches", &T::matches),
        told ("suggestions", &T::suggestions));
};

template <> struct Fields<ReconciliationItem>
{
    using T = ReconciliationItem;
    static constexpr auto list = std::make_tuple (
        told ("date", &T::date), told ("amount", &T::amount),
        told ("text", &T::text), told ("line", &T::line),
        told ("state", &T::state), told ("voucher", &T::voucher),
        told ("voucher_label", &T::voucher_label), told ("later", &T::later));
};

template <> struct Fields<BankReconciliation>
{
    using T = BankReconciliation;
    static constexpr auto list = std::make_tuple (
        told ("bank_account", &T::bank_account), told ("name", &T::name),
        told ("account_number", &T::account_number),
        told ("account_name", &T::account_name), told ("date", &T::date),
        told ("currency", &T::currency),
        told ("book_balance", &T::book_balance),
        told ("bank_balance", &T::bank_balance),
        told ("bank_date", &T::bank_date), told ("difference", &T::difference),
        told ("first_date", &T::first_date),
        told ("opening_difference", &T::opening_difference),
        told ("unread", &T::unread), told ("bank_only", &T::bank_only),
        told ("bank_only_count", &T::bank_only_count),
        told ("bank_only_sum", &T::bank_only_sum),
        told ("book_only", &T::book_only),
        told ("book_only_count", &T::book_only_count),
        told ("book_only_sum", &T::book_only_sum),
        told ("unexplained", &T::unexplained));
};

template <> struct Fields<BankCheck>
{
    using T = BankCheck;
    static constexpr auto list = std::make_tuple (
        told ("kind", &T::kind), told ("format", &T::format),
        told ("bank", &T::bank), told ("encoding", &T::encoding),
        told ("account", &T::account), told ("currency", &T::currency),
        told ("from", &T::from), told ("to", &T::to),
        told ("opening", &T::opening), told ("closing", &T::closing),
        told ("rows", &T::rows), told ("skipped", &T::skipped),
        told ("lines", &T::lines), told ("new_lines", &T::new_lines),
        told ("known_lines", &T::known_lines),
        told ("money_in", &T::money_in), told ("money_out", &T::money_out),
        told ("first_lines", &T::first_lines), told ("preview", &T::preview),
        told ("preview_rows", &T::preview_rows), told ("layout", &T::layout),
        told ("findings", &T::findings),
        told ("more_findings", &T::more_findings),
        told ("stopped", &T::stopped), told ("to_confirm", &T::to_confirm),
        told ("etag", &T::etag));
};

template <> struct Fields<BankStatement>
{
    using T = BankStatement;
    static constexpr auto list = std::make_tuple (
        told ("id", &T::id), told ("number", &T::number),
        told ("bank_account", &T::bank_account), told ("kind", &T::kind),
        told ("format", &T::format), told ("bank_id", &T::bank_id),
        told ("from", &T::from), told ("to", &T::to),
        told ("opening", &T::opening), told ("closing", &T::closing),
        told ("lines", &T::lines), told ("known_lines", &T::known_lines),
        told ("file_name", &T::file_name), told ("sha256", &T::sha256),
        told ("document", &T::document), told ("made_at", &T::made_at),
        told ("made_by", &T::made_by));
};

} // namespace gcse

#endif // GCSE_BANK_FIELDS_HPP
