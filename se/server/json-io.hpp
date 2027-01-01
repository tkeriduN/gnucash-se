// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file json-io.hpp
 *  @brief The command layer's types as the JSON of the API, both ways.
 *
 *  Out: a value that is missing is left out, never "" or null, so that
 *  what se/api/openapi.yaml says is required can be relied on. In: a
 *  field that the description does not have, or one of the wrong type,
 *  is refused with the error "request.invalid" and the field's name.
 */

#ifndef GCSE_JSON_IO_HPP
#define GCSE_JSON_IO_HPP

#include <gcse-core.hpp>
#include <invoice-fields.hpp>

#include <boost/json.hpp>

#include <expected>
#include <optional>
#include <string>

namespace gcse::http
{

/* --- Out -------------------------------------------------------------- */

boost::json::object to_json (const gcse::CompanyInfo& company);
boost::json::object to_json (const gcse::Series& series);
boost::json::object to_json (const gcse::Account& account);
boost::json::object to_json (const gcse::ChartLoaded& loaded);
boost::json::object to_json (const gcse::ChartEditionPlan& plan);
boost::json::object to_json (const gcse::ChartEditionDone& done);
boost::json::object to_json (const gcse::SieCheck& check);
boost::json::object to_json (const gcse::SieImport& made);
boost::json::object to_json (const gcse::SieExport& made);
boost::json::object to_json (const gcse::Voucher& voucher);
boost::json::object to_json (const gcse::VoucherTemplate& made);
boost::json::object to_json (const gcse::Document& document);
boost::json::object to_json (const gcse::LockPlan& plan);
boost::json::object to_json (const gcse::LockOutcome& outcome);
boost::json::object to_json (const gcse::Overdue& overdue);
boost::json::object to_json (const gcse::Correction& correction);
boost::json::object to_json (const gcse::FiscalYear& year);
boost::json::object to_json (const gcse::Event& event);
boost::json::object to_json (const gcse::Issue& issue);
boost::json::object to_json (const gcse::TrialBalance& balance);
boost::json::object to_json (const gcse::Ledger& ledger);
boost::json::object to_json (const gcse::GeneralLedger& ledger);
boost::json::object to_json (const gcse::Report& report);
boost::json::object to_json (const gcse::VatBoxSuggestion& suggestion);
boost::json::object to_json (const gcse::VatReturn& made);
boost::json::object to_json (const gcse::VatPeriod& period);
boost::json::object to_json (const gcse::VatReport& report);
boost::json::object to_json (const gcse::VatFiled& filed);

/** What is described by its fields (json-fields.hpp). */
template <gcse::Described T>
boost::json::object
to_json (const T& what)
{
    return gcse::to_told (what);
}

/** {"items": [...]}, and "next" when there is another page. */
template <typename T>
boost::json::object
list_json (const std::vector<T>& items, const std::string& next = "")
{
    boost::json::array array;
    for (const auto& item : items)
        array.push_back (to_json (item));
    boost::json::object object {{"items", std::move (array)}};
    if (!next.empty ())
        object["next"] = next;
    return object;
}

/* --- In --------------------------------------------------------------- */

template <typename T> using Read = std::expected<T, gcse::Error>;

Read<gcse::CompanyChange> read_company_change (const std::string& body);
Read<gcse::NewSeries> read_new_series (const std::string& body);
Read<gcse::NewAccount> read_new_account (const std::string& body);

/** Which chart of accounts to read: the id of a template. */
struct ChartRequest
{
    std::string chart_template;
};
Read<ChartRequest> read_chart_request (const std::string& body);

/** A change of the chart of accounts to another edition: the chart, the
 *  day it is in force from, the plan that was looked at and what was chosen
 *  in it. */
struct ChartEditionRequest
{
    std::string chart_template;
    std::string from;
    std::string plan_etag;
    gcse::chart::Choices choices;
};
Read<ChartEditionRequest> read_chart_edition_request (const std::string& body);

Read<gcse::AccountChange> read_account_change (const std::string& body);
Read<gcse::NewVoucher> read_new_voucher (const std::string& body);
/** The series here for each series in a SIE file: {"A": "V"}. */
Read<std::map<std::string, std::string>> read_sie_series (const std::string& text);
Read<gcse::NewVoucherTemplate> read_new_voucher_template (
    const std::string& body);
Read<gcse::CorrectionRequest> read_correction_request (const std::string& body);
Read<gcse::DocumentChange> read_document_change (const std::string& body);
/** Why a document is struck out. */
Read<std::string> read_strike_request (const std::string& body);

struct LockRequest
{
    std::string date;
    std::string plan_etag;
};
Read<LockRequest> read_lock_request (const std::string& body);

/** Which of the suggested boxes of the VAT return to accept. */
struct VatBoxesRequest
{
    std::vector<std::string> accounts; ///< Their ids.
    std::string etag;                  ///< Of the suggestions looked at.
};
Read<VatBoxesRequest> read_vat_boxes_request (const std::string& body);

struct VatReturnRequest
{
    std::string plan_etag; ///< Of the filing in the report looked at.
    bool without_transfer;
};
Read<VatReturnRequest> read_vat_return_request (const std::string& body);

struct TaxFormFilingRequest
{
    std::string statement_etag; ///< Of the rows that were looked at.
};
Read<TaxFormFilingRequest> read_tax_form_filing_request (const std::string& body);

struct NewFiscalYear
{
    std::string start;
    std::string end;
};
Read<NewFiscalYear> read_new_fiscal_year (const std::string& body);

struct ResultVoucherRequest
{
    std::string result_account;
    std::string equity_account;
    std::string text;
};
Read<ResultVoucherRequest> read_result_voucher_request (const std::string& body);

/** What a browser signs in with: a one-time code, or a user name and a
 *  password. One of the two; @a code is empty for the second. */
struct SessionRequest
{
    std::string code;
    std::string username;
    std::string password;
};
Read<SessionRequest> read_session_request (const std::string& body);

struct SessionCodeRequest
{
    std::optional<int64_t> expires_in; ///< Seconds, 1 to 600.
};
Read<SessionCodeRequest> read_session_code_request (const std::string& body);

/** Where a window says that it is. */
struct PresencePlace
{
    std::string resource; ///< "vouchers/ID"; nothing in particular if empty.
    bool editing = false;
};
Read<PresencePlace> read_presence_place (const std::string& body);

} // namespace gcse::http

#endif /* GCSE_JSON_IO_HPP */
