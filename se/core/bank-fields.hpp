// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file bank-fields.hpp
 *  @brief What the structures of bank-types.hpp have, for json-fields.hpp.
 */

#ifndef GCSE_BANK_FIELDS_HPP
#define GCSE_BANK_FIELDS_HPP

#include "bank-types.hpp"
#include "json-fields.hpp"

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
        told ("state", &T::state));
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
