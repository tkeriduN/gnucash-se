// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file payment-qr.hpp
 *  @brief The QR code that an invoice is paid with, as UsingQR describes it
 *  (format specification, revision 2, 2013-06-05). Swedish bank apps fill in
 *  a payment from it. Knows nothing of the engine.
 *
 *  Design: docs/design/16-invoices.md.
 */

#ifndef GCSE_PAYMENT_QR_HPP
#define GCSE_PAYMENT_QR_HPP

#include "invoice-types.hpp"

#include <string>

namespace gcse::payment_qr
{

struct Payment
{
    std::string name;      ///< Who is to be paid,
    std::string company;   ///< and the organisation number.
    Address address;
    PaymentMeans pay_to;
    std::string reference; ///< The OCR number, or the number of the invoice.
    std::string date;      ///< "2026-03-02".
    std::string due;
    std::string amount;    ///< "1250.00"; more than nothing.
    std::string vat;
    std::string currency;
    bool domestic = true;  ///< In the currency of the company, within Sweden.
};

/** The content of the code: JSON. Within Sweden the payment is to the
 *  bankgiro number, or else the plusgiro number, or else the IBAN; otherwise
 *  to the IBAN. Empty if there is nothing to pay to in that way, or if
 *  something else that the format needs is missing. */
std::string text_of (const Payment& payment);

/** The code as an SVG picture, black on white, with the quiet zone of four
 *  modules around it. Empty for an empty text. */
std::string svg_of (const std::string& text);

} // namespace gcse::payment_qr

#endif /* GCSE_PAYMENT_QR_HPP */
