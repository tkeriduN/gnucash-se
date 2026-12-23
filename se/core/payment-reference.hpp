// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file payment-reference.hpp
 *  @brief The numbers that money finds its way with: bankgiro, plusgiro,
 *  IBAN and BIC, OCR references, and the numbers of companies, people and
 *  VAT registrations. Nothing here knows of the engine.
 *
 *  A number comes back written in one way only, or not at all when it is
 *  not one. Design: docs/design/16-invoices.md.
 */

#ifndef GCSE_PAYMENT_REFERENCE_HPP
#define GCSE_PAYMENT_REFERENCE_HPP

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace gcse::reference
{

/** Whether the last digit is the check digit of the others (modulus 10, or
 *  Luhn). Digits only. */
bool has_check_digit (std::string_view digits);

/** The digits with their check digit after them. */
std::string with_check_digit (std::string_view digits);

/** The OCR reference of an invoice: its running number, with at least three
 *  digits, and a check digit. */
std::string ocr (int64_t number);

/** "5555-5551" or "991-2346". The check digit is a part of what makes it a
 *  number of Bankgirot. */
std::optional<std::string> bankgiro (std::string_view text);

/** "12 34 56-7". Two to eight digits. */
struct Plusgiro
{
    std::string number;
    /** Whether the check digit is what it is on most numbers. We have no
     *  source that says that it has to be. */
    bool checks;
};
std::optional<Plusgiro> plusgiro (std::string_view text);

/** Without spaces: "SE4550000000058398257466". */
std::optional<std::string> iban (std::string_view text);
/** In groups of four, as it is written for people. */
std::string iban_in_groups (std::string_view iban);

/** Eight or eleven characters: "ESSESESS". */
std::optional<std::string> bic (std::string_view text);

/** "556000-0175": ten digits with a check digit, for a company or, as a
 *  personal identity number, for a person; twelve digits are written with
 *  the century: "19121212-1212". Nothing for anything else. */
std::optional<std::string> swedish_number (std::string_view text);
/** Whether it is the number of a person: the third and fourth digits of ten
 *  are a month, where a company has 20 or more. */
bool is_personal (std::string_view swedish_number);
/** A personal identity number with its last four digits left out, for texts
 *  that others read. */
std::string without_last_four (std::string_view number);

/** "SE556000017501", "DE123456789": the country, as in VIES (EL for Greece,
 *  XI for Northern Ireland), and what follows, without spaces. A Swedish one
 *  is held against its check digit; others against their form only. */
std::optional<std::string> vat_number (std::string_view text);

/** The code of a country with two letters, in capitals. */
std::optional<std::string> country (std::string_view text);
/** Whether goods and services to the country are to another EU country. */
bool is_other_eu_country (std::string_view country);
/** The country whose VAT number it is, as an ISO code: GR for EL. */
std::string country_of_vat_number (std::string_view number);

} // namespace gcse::reference

#endif /* GCSE_PAYMENT_REFERENCE_HPP */
