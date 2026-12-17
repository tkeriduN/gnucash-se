// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file vat.hpp
 *  @brief The Swedish VAT return: its boxes. Knows nothing of the engine or
 *  of a company; gcse-core.cpp brings the amounts.
 *  Design: docs/design/13-vat.md.
 */

#ifndef GCSE_VAT_HPP
#define GCSE_VAT_HPP

#include <span>
#include <string_view>

namespace gcse::vat
{

/** A box of the VAT return (momsruta). */
struct Box
{
    std::string_view number;  ///< Two digits: "05", "10", "48".
    /** The element that holds it in the file for Skatteverket. */
    std::string_view element;
    /** The part of the form that it is in: "sales", "output",
     *  "purchases", "purchases-output", "exempt", "import",
     *  "import-output", "input" or "total". */
    std::string_view section;
    /** Debit makes the amount larger, as for input VAT and purchases;
     *  otherwise credit does. */
    bool debit;
    std::string_view title_sv;
    std::string_view title_en;
};

/** Every box, in the order that Skatteverket lists their elements. Box 49
 *  is worked out from the others, and no account belongs to it. */
std::span<const Box> boxes ();

/** Nothing if there is no such box. */
const Box* find_box (std::string_view number);

/** Whether an account can belong to the box: it exists and is not 49. */
bool is_account_box (std::string_view number);

} // namespace gcse::vat

#endif /* GCSE_VAT_HPP */
