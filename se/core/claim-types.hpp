// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file claim-types.hpp
 *  @brief The requests to the Swedish Tax Agency for what was taken off the
 *  invoices for ROT and RUT. How each is written as JSON is in
 *  claim-fields.hpp.
 *
 *  Design: docs/design/16-invoices.md, section 15.
 */

#ifndef GCSE_CLAIM_TYPES_HPP
#define GCSE_CLAIM_TYPES_HPP

#include "invoice-types.hpp"

#include <optional>
#include <string>
#include <vector>

namespace gcse
{

/** What can be asked for of an invoice: the part that the customer has paid
 *  for in a year, and that has not been asked for. */
struct Claimable
{
    std::string invoice; ///< An id.
    std::string number;
    std::string customer;
    std::string name;
    std::string date;
    std::string kind; ///< "rot" or "rut".
    int year = 0;     ///< That it was paid.
    std::string paid_on;
    std::string amount;
    int buyers = 0;
};

struct ClaimableList
{
    std::vector<Claimable> invoices;
    std::string total;
};

struct NewClaimCase
{
    std::string invoice;
    /** Others have done some of the work, or people hired from others. */
    bool subcontractor = false;
    bool staffing = false;
};

struct NewHouseWorkClaim
{
    std::string kind;
    int year = 0;
    std::string name; ///< At most 16 characters. Empty: one is made up.
    std::vector<NewClaimCase> invoices;
};

struct ClaimWork
{
    std::string work; ///< Its code.
    std::optional<int> hours; ///< Whole ones; none at a flat rate.
    std::string material;     ///< Likewise.
    bool operator== (const ClaimWork&) const = default;
};

/** What is asked for on behalf of one buyer. Whole kronor with VAT. */
struct ClaimCase
{
    std::string invoice;
    std::string number;
    std::string name;
    std::string personal_number;
    std::string property;
    std::string association;
    std::string apartment;
    std::vector<ClaimWork> works;
    std::string other; ///< Empty when all of it is at a flat rate.
    std::string paid_on;
    std::string labour;
    std::string paid; ///< Of the labour, by the buyer.
    std::string amount;
    bool subcontractor = false;
    bool staffing = false;
    bool operator== (const ClaimCase&) const = default;
};

/** A request in a list. */
struct ClaimRow
{
    std::string id;
    std::string kind;
    int year = 0;
    std::string name;
    int buyers = 0;
    std::string amount;
    std::string state; ///< "made", or "decided" once it has been paid or not.
    std::string payment; ///< The id of the payment that settles it.
    std::string received;
    Moment made_at;
    std::string made_by;
};

struct ClaimList
{
    std::vector<ClaimRow> claims;
};

struct HouseWorkClaim : ClaimRow
{
    std::string seller; ///< The number of who did the work.
    std::vector<ClaimCase> cases;
    std::string etag;
};

} // namespace gcse

#endif /* GCSE_CLAIM_TYPES_HPP */
