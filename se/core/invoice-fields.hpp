// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file invoice-fields.hpp
 *  @brief How the types of the invoicing are written as JSON: in the
 *  storage, in the API and in the files of rules. See json-fields.hpp.
 */

#ifndef GCSE_INVOICE_FIELDS_HPP
#define GCSE_INVOICE_FIELDS_HPP

#include "invoice-types.hpp"
#include "json-fields.hpp"

namespace gcse
{

template <> struct Fields<Address>
{
    static constexpr auto list = std::make_tuple (
        field ("street", &Address::street, 200),
        field ("postal_code", &Address::postal_code, 20),
        field ("city", &Address::city, 100),
        field ("country", &Address::country, 2));
};

template <> struct Fields<InvoicingRules::Account>
{
    using T = InvoicingRules::Account;
    static constexpr auto list = std::make_tuple (
        field ("key", &T::key), field ("number", &T::number),
        field ("title", &T::title));
};

template <> struct Fields<InvoicingRules::Sale>
{
    using T = InvoicingRules::Sale;
    static constexpr auto list = std::make_tuple (
        field ("code", &T::code), field ("title", &T::title),
        field ("rate", &T::rate), field ("sales", &T::sales),
        field ("vat", &T::vat), field ("taxed", &T::taxed),
        field ("kind", &T::kind), field ("note", &T::note),
        field ("buyer_vat", &T::buyer_vat));
};

template <> struct Fields<InvoicingRules>
{
    static constexpr auto list = std::make_tuple (
        field ("id", &InvoicingRules::id), field ("title", &InvoicingRules::title),
        field ("accounts", &InvoicingRules::accounts),
        field ("sales", &InvoicingRules::sales));
};

template <> struct Fields<InvoicingRulesTold::Account>
{
    using T = InvoicingRulesTold::Account;
    static constexpr auto list = std::make_tuple (
        told ("key", &T::key), told ("title", &T::title),
        told ("number", &T::number), told ("account", &T::account),
        told ("chosen", &T::chosen));
};

template <> struct Fields<InvoicingRulesTold::Sale>
{
    using T = InvoicingRulesTold::Sale;
    static constexpr auto list = std::make_tuple (
        told ("code", &T::code), told ("title", &T::title),
        told ("rate", &T::rate), told ("taxed", &T::taxed),
        told ("kind", &T::kind), told ("note", &T::note),
        told ("buyer_vat", &T::buyer_vat));
};

template <> struct Fields<InvoicingRulesTold>
{
    static constexpr auto list = std::make_tuple (
        told ("accounts", &InvoicingRulesTold::accounts),
        told ("sales", &InvoicingRulesTold::sales));
};

template <> struct Fields<NumberSeries>
{
    static constexpr auto list = std::make_tuple (
        field ("format", &NumberSeries::format, 60),
        field ("first", &NumberSeries::first));
};

template <> struct Fields<PaymentMeans>
{
    static constexpr auto list = std::make_tuple (
        field ("bankgiro", &PaymentMeans::bankgiro, 20),
        field ("plusgiro", &PaymentMeans::plusgiro, 20),
        field ("iban", &PaymentMeans::iban, 60),
        field ("bic", &PaymentMeans::bic, 20));
};

template <> struct Fields<InvoiceSettingsContent>
{
    using T = InvoiceSettingsContent;
    static constexpr auto list = std::make_tuple (
        field ("address", &T::address), field ("seat", &T::seat, 100),
        field ("vat_number", &T::vat_number, 30), field ("f_tax", &T::f_tax),
        field ("email", &T::email, 254), field ("phone", &T::phone, 50),
        field ("website", &T::website, 200), field ("pay_to", &T::pay_to),
        field ("payment_days", &T::payment_days),
        field ("language", &T::language, 2), field ("text", &T::text, 1000),
        field ("round_total", &T::round_total),
        field ("invoice_series", &T::invoice_series, 8),
        field ("payment_series", &T::payment_series, 8),
        field ("invoice_numbers", &T::invoice_numbers),
        field ("customer_numbers", &T::customer_numbers),
        field ("supplier_numbers", &T::supplier_numbers),
        field ("article_numbers", &T::article_numbers),
        field ("accounts", &T::accounts, 100));
};

template <> struct Fields<InvoiceSettings>
{
    using T = InvoiceSettings;
    static constexpr auto list = std::tuple_cat (
        Fields<InvoiceSettingsContent>::list,
        std::make_tuple (told ("logo", &T::logo),
                         told ("numbers_begun", &T::numbers_begun),
                         told ("remarks", &T::remarks), told ("etag", &T::etag)));
};

template <> struct Fields<PartyContent>
{
    using T = PartyContent;
    static constexpr auto list = std::make_tuple (
        field ("number", &T::number, 40), field ("name", &T::name, 200),
        field ("person", &T::person),
        field ("organisation_number", &T::organisation_number, 40),
        field ("vat_number", &T::vat_number, 30),
        field ("address", &T::address), field ("contact", &T::contact, 200),
        field ("email", &T::email, 254), field ("phone", &T::phone, 50),
        field ("language", &T::language, 2),
        field ("currency", &T::currency, 3), field ("vat", &T::vat, 20),
        field ("payment_days", &T::payment_days), field ("pay_to", &T::pay_to),
        field ("account", &T::account, 64), field ("note", &T::note, 1000),
        field ("hidden", &T::hidden));
};

template <> struct Fields<Party>
{
    using T = Party;
    static constexpr auto list = std::tuple_cat (
        Fields<PartyContent>::list,
        std::make_tuple (told ("id", &T::id), told ("in_use", &T::in_use),
                         told ("remarks", &T::remarks), told ("etag", &T::etag)));
};

template <> struct Fields<ArticleContent>
{
    using T = ArticleContent;
    static constexpr auto list = std::make_tuple (
        field ("number", &T::number, 40), field ("name", &T::name, 200),
        field ("text", &T::text, 1000), field ("kind", &T::kind, 10),
        field ("unit", &T::unit, 20), field ("price", &T::price, 24),
        field ("vat", &T::vat, 20), field ("account", &T::account, 64),
        field ("hidden", &T::hidden));
};

template <> struct Fields<Article>
{
    using T = Article;
    static constexpr auto list = std::tuple_cat (
        Fields<ArticleContent>::list,
        std::make_tuple (told ("id", &T::id), told ("etag", &T::etag)));
};

} // namespace gcse

#endif /* GCSE_INVOICE_FIELDS_HPP */
