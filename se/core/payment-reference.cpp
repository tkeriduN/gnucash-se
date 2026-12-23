// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file payment-reference.cpp
 *  @brief See payment-reference.hpp.
 */

#include "payment-reference.hpp"

#include <algorithm>
#include <array>

namespace gcse::reference
{

namespace
{

bool
is_digit (char c)
{
    return c >= '0' && c <= '9';
}

bool
is_letter (char c)
{
    return c >= 'A' && c <= 'Z';
}

bool
all_digits (std::string_view text)
{
    return !text.empty () && std::all_of (text.begin (), text.end (), is_digit);
}

/* Without what people put between the digits, and in capitals. Nothing if
 * there is anything else than letters and digits left. */
std::optional<std::string>
bare (std::string_view text)
{
    std::string result;
    for (size_t i {0}; i < text.size (); ++i)
    {
        char c {text[i]};
        if (c == ' ' || c == '-' || c == '.')
            continue;
        /* A no-break space, U+00A0. */
        if (c == '\xc2' && i + 1 < text.size () && text[i + 1] == '\xa0')
        {
            ++i;
            continue;
        }
        if (c >= 'a' && c <= 'z')
            c = static_cast<char> (c - 'a' + 'A');
        if (!is_digit (c) && !is_letter (c))
            return std::nullopt;
        result += c;
    }
    return result;
}

std::optional<std::string>
digits_of (std::string_view text)
{
    auto plain {bare (text)};
    if (!plain || !all_digits (*plain))
        return std::nullopt;
    return plain;
}

/* The sum of modulus 10, with the weight 2 on the last digit if there is a
 * check digit to come, and otherwise 1. */
int
luhn_sum (std::string_view digits, bool to_come)
{
    int sum {0};
    bool twice {to_come};
    for (auto at {digits.rbegin ()}; at != digits.rend (); ++at)
    {
        int value {*at - '0'};
        if (twice)
            value = value * 2 > 9 ? value * 2 - 9 : value * 2;
        sum += value;
        twice = !twice;
    }
    return sum;
}

} // namespace

bool
has_check_digit (std::string_view digits)
{
    return digits.size () >= 2 && all_digits (digits) &&
        luhn_sum (digits, false) % 10 == 0;
}

std::string
with_check_digit (std::string_view digits)
{
    std::string result {digits};
    result += static_cast<char> ('0' + (10 - luhn_sum (digits, true) % 10) % 10);
    return result;
}

std::string
ocr (int64_t number)
{
    auto digits {std::to_string (number)};
    if (digits.size () < 3)
        digits.insert (0, 3 - digits.size (), '0');
    return with_check_digit (digits);
}

std::optional<std::string>
bankgiro (std::string_view text)
{
    auto digits {digits_of (text)};
    if (!digits || (digits->size () != 7 && digits->size () != 8) ||
        !has_check_digit (*digits))
        return std::nullopt;
    digits->insert (digits->size () - 4, 1, '-');
    return digits;
}

std::optional<Plusgiro>
plusgiro (std::string_view text)
{
    auto digits {digits_of (text)};
    if (!digits || digits->size () < 2 || digits->size () > 8)
        return std::nullopt;
    Plusgiro result {"", has_check_digit (*digits)};
    /* In twos from the right: "1 23 45-6". */
    auto length {digits->size () - 1};
    for (size_t i {0}; i < length; ++i)
    {
        if (i > 0 && (length - i) % 2 == 0)
            result.number += ' ';
        result.number += (*digits)[i];
    }
    result.number += '-';
    result.number += digits->back ();
    return result;
}

std::optional<std::string>
iban (std::string_view text)
{
    auto plain {bare (text)};
    if (!plain || plain->size () < 15 || plain->size () > 34 ||
        !is_letter ((*plain)[0]) || !is_letter ((*plain)[1]) ||
        !is_digit ((*plain)[2]) || !is_digit ((*plain)[3]) ||
        (plain->starts_with ("SE") && plain->size () != 24))
        return std::nullopt;
    /* ISO 7064, modulus 97-10: the country and the check digits last, and
     * letters as the numbers from 10. */
    int rest {0};
    for (char c : plain->substr (4) + plain->substr (0, 4))
        rest = is_digit (c) ? (rest * 10 + (c - '0')) % 97
                            : (rest * 100 + (c - 'A' + 10)) % 97;
    if (rest != 1)
        return std::nullopt;
    return plain;
}

std::string
iban_in_groups (std::string_view iban)
{
    std::string result;
    for (size_t i {0}; i < iban.size (); ++i)
    {
        if (i > 0 && i % 4 == 0)
            result += ' ';
        result += iban[i];
    }
    return result;
}

std::optional<std::string>
bic (std::string_view text)
{
    auto plain {bare (text)};
    if (!plain || (plain->size () != 8 && plain->size () != 11) ||
        !std::all_of (plain->begin (), plain->begin () + 6, is_letter))
        return std::nullopt;
    return plain;
}

std::optional<std::string>
swedish_number (std::string_view text)
{
    /* A plus sign instead of the hyphen: older than a hundred years. */
    std::string without_plus {text};
    std::replace (without_plus.begin (), without_plus.end (), '+', '-');
    auto digits {digits_of (without_plus)};
    if (!digits || (digits->size () != 10 && digits->size () != 12))
        return std::nullopt;
    /* Companies are sometimes written with 16 in the place of the century. */
    if (digits->size () == 12 && digits->starts_with ("16"))
        digits->erase (0, 2);
    if (!has_check_digit (std::string_view {*digits}.substr (digits->size () - 10)))
        return std::nullopt;
    digits->insert (digits->size () - 4, 1, '-');
    return digits;
}

bool
is_personal (std::string_view number)
{
    auto digits {digits_of (number)};
    if (!digits || digits->size () < 10)
        return false;
    if (digits->size () == 12)
        return true;
    /* The number of a company has at least 20 where the month would be. */
    return ((*digits)[2] - '0') * 10 + ((*digits)[3] - '0') < 20;
}

std::string
without_last_four (std::string_view number)
{
    return number.size () <= 4
        ? std::string {}
        : std::string {number.substr (0, number.size () - 4)} + "xxxx";
}

std::optional<std::string>
vat_number (std::string_view text)
{
    auto plain {bare (text)};
    if (!plain || plain->size () < 4 || plain->size () > 14 ||
        !is_letter ((*plain)[0]) || !is_letter ((*plain)[1]))
        return std::nullopt;
    if (plain->starts_with ("SE"))
    {
        auto digits {plain->substr (2)};
        if (digits.size () != 12 || !all_digits (digits) ||
            !has_check_digit (std::string_view {digits}.substr (0, 10)))
            return std::nullopt;
    }
    return plain;
}

std::optional<std::string>
country (std::string_view text)
{
    auto plain {bare (text)};
    if (!plain || plain->size () != 2 || !is_letter ((*plain)[0]) ||
        !is_letter ((*plain)[1]))
        return std::nullopt;
    return plain;
}

bool
is_other_eu_country (std::string_view country)
{
    static constexpr std::array<std::string_view, 26> others {
        "AT", "BE", "BG", "CY", "CZ", "DE", "DK", "EE", "ES", "FI", "FR",
        "GR", "HR", "HU", "IE", "IT", "LT", "LU", "LV", "MT", "NL", "PL",
        "PT", "RO", "SI", "SK"};
    return std::find (others.begin (), others.end (), country) != others.end ();
}

std::string
country_of_vat_number (std::string_view number)
{
    auto code {std::string {number.substr (0, 2)}};
    return code == "EL" ? "GR" : code == "XI" ? "GB" : code;
}

} // namespace gcse::reference
