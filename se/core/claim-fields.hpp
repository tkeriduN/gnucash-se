// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file claim-fields.hpp
 *  @brief How what is in claim-types.hpp is written as JSON.
 */

#ifndef GCSE_CLAIM_FIELDS_HPP
#define GCSE_CLAIM_FIELDS_HPP

#include "claim-types.hpp"
#include "json-fields.hpp"

namespace gcse
{

template <> struct Fields<Claimable>
{
    using T = Claimable;
    static constexpr auto list = std::make_tuple (
        told ("invoice", &T::invoice), told ("number", &T::number),
        told ("customer", &T::customer), told ("name", &T::name),
        told ("date", &T::date), told ("kind", &T::kind), told ("year", &T::year),
        told ("paid_on", &T::paid_on), told ("amount", &T::amount),
        told ("buyers", &T::buyers));
};

template <> struct Fields<ClaimableList>
{
    static constexpr auto list = std::make_tuple (
        told ("invoices", &ClaimableList::invoices),
        told ("total", &ClaimableList::total));
};

template <> struct Fields<NewClaimCase>
{
    using T = NewClaimCase;
    static constexpr auto list = std::make_tuple (
        field ("invoice", &T::invoice, 64),
        field ("subcontractor", &T::subcontractor),
        field ("staffing", &T::staffing));
};

template <> struct Fields<NewHouseWorkClaim>
{
    using T = NewHouseWorkClaim;
    static constexpr auto list = std::make_tuple (
        field ("kind", &T::kind, 3), field ("year", &T::year),
        field ("name", &T::name, 64), field ("invoices", &T::invoices, 100));
};

template <> struct Fields<ClaimWork>
{
    using T = ClaimWork;
    static constexpr auto list = std::make_tuple (
        field ("work", &T::work), field ("hours", &T::hours),
        field ("material", &T::material));
};

template <> struct Fields<ClaimCase>
{
    using T = ClaimCase;
    static constexpr auto list = std::make_tuple (
        field ("invoice", &T::invoice), field ("number", &T::number),
        field ("name", &T::name), field ("personal_number", &T::personal_number),
        field ("property", &T::property), field ("association", &T::association),
        field ("apartment", &T::apartment), field ("works", &T::works),
        field ("other", &T::other), field ("paid_on", &T::paid_on),
        field ("labour", &T::labour), field ("paid", &T::paid),
        field ("amount", &T::amount), field ("subcontractor", &T::subcontractor),
        field ("staffing", &T::staffing));
};

template <> struct Fields<ClaimRow>
{
    using T = ClaimRow;
    static constexpr auto list = std::make_tuple (
        told ("id", &T::id), told ("kind", &T::kind), told ("year", &T::year),
        told ("name", &T::name), told ("buyers", &T::buyers),
        told ("amount", &T::amount), told ("state", &T::state),
        told ("payment", &T::payment), told ("received", &T::received),
        told ("made_at", &T::made_at), told ("made_by", &T::made_by));
};

template <> struct Fields<ClaimList>
{
    static constexpr auto list = std::make_tuple (told ("claims", &ClaimList::claims));
};

template <> struct Fields<HouseWorkClaim>
{
    using T = HouseWorkClaim;
    static constexpr auto list = std::tuple_cat (
        Fields<ClaimRow>::list,
        std::make_tuple (told ("seller", &T::seller), told ("cases", &T::cases),
                         told ("etag", &T::etag)));
};

} // namespace gcse

#endif /* GCSE_CLAIM_FIELDS_HPP */
