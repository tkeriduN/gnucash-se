// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file tax-form-fields.hpp
 *  @brief How the rows of a tax form, and the files that were made of them,
 *  are written as JSON: as they are told, and as a filing is kept.
 *
 *  Design: docs/design/18-sru.md.
 */

#ifndef GCSE_TAX_FORM_FIELDS_HPP
#define GCSE_TAX_FORM_FIELDS_HPP

#include "json-fields.hpp"

namespace gcse
{

/** The body of a filing: a sealed record. The files are kept as they were
 *  made, in base64, so that what is fetched later is what was made. */
struct KeptTaxFormFiling
{
    std::string year;
    std::string start;
    std::string end;
    std::string form;
    std::string period;
    std::string fields_of;
    std::string result;
    std::vector<TaxFormFiledRow> rows;
    std::string info;         ///< INFO.SRU.
    std::string info_sha256;
    std::string forms;        ///< BLANKETTER.SRU.
    std::string forms_sha256;
};

template <> struct Fields<TaxFormFiledRow>
{
    using T = TaxFormFiledRow;
    static constexpr auto list = std::make_tuple (
        field ("code", &T::code, 8), field ("amount", &T::amount));
};

template <> struct Fields<KeptTaxFormFiling>
{
    using T = KeptTaxFormFiling;
    static constexpr auto list = std::make_tuple (
        field ("year", &T::year, 40), field ("start", &T::start, 10),
        field ("end", &T::end, 10), field ("form", &T::form, 16),
        field ("period", &T::period, 8), field ("fields_of", &T::fields_of, 8),
        field ("result", &T::result, 40), field ("rows", &T::rows, 1000),
        field ("info", &T::info, 100000),
        field ("info_sha256", &T::info_sha256, 64),
        field ("forms", &T::forms, 10000000),
        field ("forms_sha256", &T::forms_sha256, 64));
};

template <> struct Fields<TaxFormFile>
{
    using T = TaxFormFile;
    static constexpr auto list = std::make_tuple (
        told ("name", &T::name), told ("size", &T::size),
        told ("sha256", &T::sha256));
};

template <> struct Fields<TaxFormFiling>
{
    using T = TaxFormFiling;
    static constexpr auto list = std::make_tuple (
        told ("number", &T::number), told ("year", &T::year),
        told ("start", &T::start), told ("end", &T::end),
        told ("form", &T::form), told ("period", &T::period),
        told ("fields_of", &T::fields_of), told ("made_at", &T::made_at),
        told ("made_by", &T::made_by), told ("result", &T::result),
        told ("rows", &T::rows), told ("files", &T::files));
};

template <> struct Fields<TaxFormAccount>
{
    using T = TaxFormAccount;
    static constexpr auto list = std::make_tuple (
        told ("id", &T::id), told ("number", &T::number),
        told ("name", &T::name), told ("amount", &T::amount));
};

template <> struct Fields<TaxFormRow>
{
    using T = TaxFormRow;
    static constexpr auto list = std::make_tuple (
        told ("code", &T::code), told ("row", &T::row), told ("part", &T::part),
        told ("sign", &T::sign), told ("title", &T::title),
        told ("amount", &T::amount), told ("exact", &T::exact),
        told ("accounts", &T::accounts),
        told ("result_added", &T::result_added));
};

template <> struct Fields<TaxFormFinding>
{
    using T = TaxFormFinding;
    static constexpr auto list = std::make_tuple (
        told ("id", &T::id), told ("stops", &T::stops), told ("text", &T::text),
        told ("accounts", &T::accounts), told ("fields", &T::fields),
        told ("amount", &T::amount));
};

template <> struct Fields<TaxFormStatement>
{
    using T = TaxFormStatement;
    static constexpr auto list = std::make_tuple (
        told ("year", &T::year), told ("start", &T::start),
        told ("end", &T::end), told ("currency", &T::currency),
        told ("legal_form", &T::legal_form), told ("form", &T::form),
        told ("period", &T::period), told ("fields_of", &T::fields_of),
        told ("rows", &T::rows), told ("result", &T::result),
        told ("findings", &T::findings), told ("stopped", &T::stopped),
        told ("state", &T::state), told ("filings", &T::filings),
        told ("etag", &T::etag));
};

template <> struct Fields<TaxFormYear>
{
    using T = TaxFormYear;
    static constexpr auto list = std::make_tuple (
        told ("year", &T::year), told ("start", &T::start),
        told ("end", &T::end), told ("closed", &T::closed),
        told ("form", &T::form), told ("period", &T::period),
        told ("state", &T::state), told ("filings", &T::filings),
        told ("filed_at", &T::filed_at));
};

template <> struct Fields<TaxFormYears>
{
    using T = TaxFormYears;
    static constexpr auto list = std::make_tuple (
        told ("legal_form", &T::legal_form),
        told ("suggested_legal_form", &T::suggested_legal_form),
        told ("items", &T::items));
};

template <> struct Fields<TaxFormSuggestion>
{
    using T = TaxFormSuggestion;
    static constexpr auto list = std::make_tuple (
        told ("account", &T::account), told ("number", &T::number),
        told ("name", &T::name), told ("current", &T::current),
        told ("suggested", &T::suggested), told ("review", &T::review));
};

template <> struct Fields<TaxFormSuggestions>
{
    using T = TaxFormSuggestions;
    static constexpr auto list = std::make_tuple (
        told ("form", &T::form), told ("table", &T::table),
        told ("items", &T::items), told ("etag", &T::etag));
};

} // namespace gcse

#endif /* GCSE_TAX_FORM_FIELDS_HPP */
