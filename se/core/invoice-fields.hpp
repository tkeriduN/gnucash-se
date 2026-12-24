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
#include "reminder-fields.hpp"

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

template <> struct Fields<HouseWorkRules::Rate>
{
    using T = HouseWorkRules::Rate;
    static constexpr auto list = std::make_tuple (
        field ("from", &T::from), field ("rot", &T::rot), field ("rut", &T::rut),
        field ("limit", &T::limit), field ("rot_limit", &T::rot_limit));
};

template <> struct Fields<HouseWorkRules::Work>
{
    using T = HouseWorkRules::Work;
    static constexpr auto list = std::make_tuple (
        field ("code", &T::code), field ("kind", &T::kind),
        field ("title", &T::title), field ("flat", &T::flat));
};

template <> struct Fields<HouseWorkRules>
{
    static constexpr auto list = std::make_tuple (
        field ("//", &HouseWorkRules::about), field ("rates", &HouseWorkRules::rates),
        field ("works", &HouseWorkRules::works));
};

template <> struct Fields<InvoicingRules::Account>
{
    using T = InvoicingRules::Account;
    static constexpr auto list = std::make_tuple (
        field ("key", &T::key), field ("number", &T::number),
        field ("title", &T::title), field ("optional", &T::optional));
};

template <> struct Fields<InvoicingRules::Purchase>
{
    using T = InvoicingRules::Purchase;
    static constexpr auto list = std::make_tuple (
        field ("code", &T::code), field ("title", &T::title),
        field ("rate", &T::rate), field ("vat", &T::vat),
        field ("owed", &T::owed), field ("bought", &T::bought),
        field ("taxed", &T::taxed), field ("by_invoice", &T::by_invoice));
};

template <> struct Fields<InvoicingRules::Sale>
{
    using T = InvoicingRules::Sale;
    static constexpr auto list = std::make_tuple (
        field ("code", &T::code), field ("title", &T::title),
        field ("rate", &T::rate), field ("sales", &T::sales),
        field ("vat", &T::vat), field ("taxed", &T::taxed),
        field ("kind", &T::kind), field ("note", &T::note),
        field ("buyer_vat", &T::buyer_vat),
        field ("by_invoice", &T::by_invoice));
};

template <> struct Fields<InvoicingRules>
{
    static constexpr auto list = std::make_tuple (
        field ("id", &InvoicingRules::id), field ("title", &InvoicingRules::title),
        field ("accounts", &InvoicingRules::accounts),
        field ("sales", &InvoicingRules::sales),
        field ("purchases", &InvoicingRules::purchases));
};

template <> struct Fields<InvoicingRulesTold::Account>
{
    using T = InvoicingRulesTold::Account;
    static constexpr auto list = std::make_tuple (
        told ("key", &T::key), told ("title", &T::title),
        told ("number", &T::number), told ("account", &T::account),
        told ("chosen", &T::chosen), told ("optional", &T::optional));
};

template <> struct Fields<InvoicingRulesTold::Purchase>
{
    using T = InvoicingRulesTold::Purchase;
    static constexpr auto list = std::make_tuple (
        told ("code", &T::code), told ("title", &T::title),
        told ("rate", &T::rate), told ("reverse", &T::reverse),
        told ("taxed", &T::taxed), told ("bought", &T::bought));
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

template <> struct Fields<InvoicingRulesTold::Work>
{
    using T = InvoicingRulesTold::Work;
    static constexpr auto list = std::make_tuple (
        told ("code", &T::code), told ("kind", &T::kind),
        told ("title", &T::title), told ("flat", &T::flat));
};

template <> struct Fields<InvoicingRulesTold>
{
    static constexpr auto list = std::make_tuple (
        told ("accounts", &InvoicingRulesTold::accounts),
        told ("sales", &InvoicingRulesTold::sales),
        told ("purchases", &InvoicingRulesTold::purchases),
        told ("reference_rates", &InvoicingRulesTold::reference_rates),
        told ("house_work_rates", &InvoicingRulesTold::house_work_rates),
        told ("house_works", &InvoicingRulesTold::house_works));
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

template <> struct Fields<ReferenceRate>
{
    using T = ReferenceRate;
    static constexpr auto list = std::make_tuple (
        field ("from", &T::from, 10), field ("rate", &T::rate, 10));
};

template <> struct Fields<ReferenceRates>
{
    static constexpr auto list = std::make_tuple (
        field ("rates", &ReferenceRates::rates));
};

template <> struct Fields<MethodChange>
{
    using T = MethodChange;
    static constexpr auto list = std::make_tuple (
        field ("from", &T::from, 10), field ("method", &T::method, 10));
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
        field ("late_interest", &T::late_interest, 10),
        field ("late_interest_rate", &T::late_interest_rate, 10),
        field ("reminder_fee", &T::reminder_fee, 10),
        field ("late_compensation", &T::late_compensation),
        field ("reminder_days", &T::reminder_days),
        field ("reference_rates", &T::reference_rates, 100),
        field ("invoice_series", &T::invoice_series, 8),
        field ("payment_series", &T::payment_series, 8),
        field ("supplier_invoice_series", &T::supplier_invoice_series, 8),
        field ("invoice_numbers", &T::invoice_numbers),
        field ("customer_numbers", &T::customer_numbers),
        field ("supplier_numbers", &T::supplier_numbers),
        field ("article_numbers", &T::article_numbers),
        field ("accounts", &T::accounts, 100),
        field ("methods", &T::methods, 50));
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

template <> struct Fields<InvoiceLine>
{
    using T = InvoiceLine;
    static constexpr auto list = std::make_tuple (
        field ("article", &T::article, 64), field ("text", &T::text, 1000),
        field ("quantity", &T::quantity, 24), field ("unit", &T::unit, 20),
        field ("price", &T::price, 24), field ("discount", &T::discount, 10),
        field ("vat", &T::vat, 20), field ("account", &T::account, 64),
        field ("credits", &T::credits), field ("amount", &T::amount, 24),
        field ("cost", &T::cost, 10), field ("work", &T::work, 50),
        field ("hours", &T::hours, 10));
};

template <> struct Fields<HouseWorkBuyer>
{
    using T = HouseWorkBuyer;
    static constexpr auto list = std::make_tuple (
        field ("name", &T::name, 200),
        field ("personal_number", &T::personal_number, 20),
        field ("amount", &T::amount, 24));
};

template <> struct Fields<HouseWork>
{
    using T = HouseWork;
    static constexpr auto list = std::make_tuple (
        field ("kind", &T::kind, 3), field ("buyers", &T::buyers, 10),
        field ("property", &T::property, 80),
        field ("association", &T::association, 20),
        field ("apartment", &T::apartment, 25));
};

template <> struct Fields<InvoiceContent>
{
    using T = InvoiceContent;
    static constexpr auto list = std::make_tuple (
        field ("customer", &T::customer, 64), field ("credit", &T::credit),
        field ("credits", &T::credits, 64),
        field ("credits_text", &T::credits_text, 200),
        field ("date", &T::date, 10),
        field ("delivered_from", &T::delivered_from, 10),
        field ("delivered", &T::delivered, 10), field ("due", &T::due, 10),
        field ("payment_days", &T::payment_days),
        field ("language", &T::language, 2),
        field ("currency", &T::currency, 3), field ("rate", &T::rate, 20),
        field ("prices_with_vat", &T::prices_with_vat),
        field ("your_reference", &T::your_reference, 200),
        field ("our_reference", &T::our_reference, 200),
        field ("order", &T::order, 200), field ("text", &T::text, 2000),
        field ("exempt_note", &T::exempt_note, 500),
        field ("house_work", &T::house_work),
        field ("lines", &T::lines, 500));
};

template <> struct Fields<InvoiceVat>
{
    using T = InvoiceVat;
    static constexpr auto list = std::make_tuple (
        told ("code", &T::code), told ("title", &T::title),
        told ("rate", &T::rate), told ("net", &T::net), told ("vat", &T::vat),
        told ("net_value", &T::net_value), told ("vat_value", &T::vat_value),
        told ("note", &T::note));
};

template <> struct Fields<HouseWorkAmounts::Work>
{
    using T = HouseWorkAmounts::Work;
    static constexpr auto list = std::make_tuple (
        told ("work", &T::work), told ("title", &T::title),
        told ("hours", &T::hours), told ("labour", &T::labour),
        told ("material", &T::material));
};

template <> struct Fields<HouseWorkAmounts>
{
    using T = HouseWorkAmounts;
    static constexpr auto list = std::make_tuple (
        told ("percent", &T::percent), told ("works", &T::works),
        told ("labour", &T::labour), told ("material", &T::material),
        told ("other", &T::other), told ("deduction", &T::deduction),
        told ("to_pay", &T::to_pay), told ("shares", &T::shares));
};

template <> struct Fields<InvoiceAmounts>
{
    using T = InvoiceAmounts;
    static constexpr auto list = std::make_tuple (
        told ("lines", &T::lines), told ("vat", &T::vat), told ("net", &T::net),
        told ("vat_total", &T::vat_total), told ("rounding", &T::rounding),
        told ("total", &T::total), told ("vat_value", &T::vat_value),
        told ("total_value", &T::total_value),
        told ("house_work", &T::house_work));
};

template <> struct Fields<Hindrance>
{
    using T = Hindrance;
    static constexpr auto list = std::make_tuple (
        told ("code", &T::code), told ("detail", &T::detail),
        told ("field", &T::field));
};

template <> struct Fields<InvoiceWorkedOut>
{
    using T = InvoiceWorkedOut;
    static constexpr auto list = std::make_tuple (
        told ("date", &T::date), told ("due", &T::due),
        told ("language", &T::language), told ("currency", &T::currency),
        told ("cash", &T::cash),
        told ("amounts", &T::amounts), told ("hindrances", &T::hindrances),
        told ("remarks", &T::remarks));
};

template <> struct Fields<InvoiceBuyer>
{
    using T = InvoiceBuyer;
    static constexpr auto list = std::make_tuple (
        told ("number", &T::number), told ("name", &T::name),
        told ("person", &T::person),
        told ("organisation_number", &T::organisation_number),
        told ("vat_number", &T::vat_number), told ("address", &T::address),
        told ("email", &T::email));
};

template <> struct Fields<InvoiceSeller>
{
    using T = InvoiceSeller;
    static constexpr auto list = std::make_tuple (
        told ("name", &T::name),
        told ("organisation_number", &T::organisation_number),
        told ("address", &T::address), told ("seat", &T::seat),
        told ("vat_number", &T::vat_number), told ("f_tax", &T::f_tax),
        told ("email", &T::email), told ("phone", &T::phone),
        told ("website", &T::website), told ("pay_to", &T::pay_to),
        told ("text", &T::text),
        told ("late_interest", &T::late_interest),
        told ("late_interest_rate", &T::late_interest_rate),
        told ("reminder_fee", &T::reminder_fee),
        told ("late_compensation", &T::late_compensation),
        told ("logo", &T::logo),
        told ("logo_size", &T::logo_size), told ("logo_kind", &T::logo_kind));
};

template <> struct Fields<InvoiceRow>
{
    using T = InvoiceRow;
    static constexpr auto list = std::make_tuple (
        told ("id", &T::id), told ("state", &T::state),
        told ("credit", &T::credit), told ("existing", &T::existing),
        told ("number", &T::number), told ("customer", &T::customer),
        told ("name", &T::name), told ("date", &T::date), told ("due", &T::due),
        told ("currency", &T::currency), told ("total", &T::total),
        told ("to_pay", &T::to_pay),
        told ("credits", &T::credits), told ("open", &T::open),
        told ("sent", &T::sent), told ("reminders", &T::reminders),
        told ("reminded", &T::reminded));
};

template <> struct Fields<InvoiceSettled>
{
    using T = InvoiceSettled;
    static constexpr auto list = std::make_tuple (
        told ("id", &T::id), told ("type", &T::type), told ("date", &T::date),
        told ("amount", &T::amount));
};

template <> struct Fields<InvoiceFile>
{
    using T = InvoiceFile;
    static constexpr auto list = std::make_tuple (
        told ("document", &T::document), told ("sha256", &T::sha256),
        told ("size", &T::size), told ("made_at", &T::made_at));
};

template <> struct Fields<HouseWorkStatus>
{
    using T = HouseWorkStatus;
    static constexpr auto list = std::make_tuple (
        told ("deduction", &T::deduction), told ("credited", &T::credited),
        told ("claimed", &T::claimed), told ("received", &T::received),
        told ("refused", &T::refused), told ("open", &T::open));
};

template <> struct Fields<Invoice>
{
    using T = Invoice;
    static constexpr auto list = std::tuple_cat (
        Fields<InvoiceContent>::list,
        std::make_tuple (told ("id", &T::id), told ("state", &T::state),
                         told ("existing", &T::existing),
                         told ("number", &T::number),
                         told ("reference", &T::reference),
                         told ("worked_out", &T::worked_out),
                         told ("buyer", &T::buyer), told ("seller", &T::seller),
                         told ("voucher", &T::voucher),
                         told ("voucher_label", &T::voucher_label),
                         told ("issued_at", &T::issued_at),
                         told ("issued_by", &T::issued_by),
                         told ("credit_notes", &T::credit_notes),
                         told ("file", &T::file), told ("open", &T::open),
                         told ("open_value", &T::open_value),
                         told ("settled", &T::settled),
                         told ("deliveries", &T::deliveries),
                         told ("reminders", &T::reminders),
                         told ("claimed", &T::claimed),
                         told ("house_work_status", &T::house_work_status),
                         told ("etag", &T::etag)));
};

template <> struct Fields<ExistingInvoice>
{
    using T = ExistingInvoice;
    static constexpr auto list = std::make_tuple (
        field ("customer", &T::customer, 64), field ("credit", &T::credit),
        field ("number", &T::number, 40), field ("date", &T::date, 10),
        field ("due", &T::due, 10), field ("reference", &T::reference, 40),
        field ("currency", &T::currency, 3), field ("total", &T::total, 24),
        field ("open", &T::open, 24), field ("value", &T::value, 24));
};

} // namespace gcse

#endif /* GCSE_INVOICE_FIELDS_HPP */
