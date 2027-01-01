// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "payment-qr.hpp"

#include "qr.hpp"

#include <boost/json.hpp>

#include <cstdint>
#include <vector>

namespace gcse::payment_qr
{

namespace
{

/* "2026-03-02" as "20260302". */
std::string
day (const std::string& date)
{
    std::string digits;
    for (char c : date)
        if (c != '-')
            digits += c;
    return digits;
}

/* "500.00" as "500" and "500.10" as "500.1". It is a number in the JSON,
 * and is written there as it is: no amount becomes a floating-point one. */
std::string
number (const std::string& amount)
{
    if (amount.find ('.') == std::string::npos)
        return amount;
    auto end {amount.find_last_not_of ('0')};
    if (amount[end] == '.')
        --end;
    return amount.substr (0, end + 1);
}

} // namespace

std::string
text_of (const Payment& payment)
{
    const auto& to {payment.pay_to};
    std::string type, account;
    if (payment.domestic && !to.bankgiro.empty ())
        type = "BG", account = to.bankgiro;
    else if (payment.domestic && !to.plusgiro.empty ())
        type = "PG", account = to.plusgiro;
    else if (!to.iban.empty () && !to.bic.empty () && !payment.address.city.empty ())
        type = "IBAN", account = to.iban;
    if (type.empty () || payment.name.empty () || payment.company.empty () ||
        payment.reference.empty () || payment.due.empty () || payment.amount.empty ())
        return "";
    if (type == "PG")
        std::erase (account, ' ');

    /* The version is the one that the examples of the specification have:
     * revision 2 changed none of the fields used here. */
    std::string text {"{\"uqr\":1,\"tp\":1"};
    auto add {[&] (const char* key, const std::string& value)
              {
                  text += std::string {",\""} + key + "\":" +
                      boost::json::serialize (boost::json::value (value));
              }};
    add ("nme", payment.name);
    if (type == "IBAN")
        add ("cc", payment.address.country.empty () ? "SE" : payment.address.country);
    add ("cid", payment.company);
    add ("iref", payment.reference);
    if (!payment.date.empty ())
        add ("idt", day (payment.date));
    add ("ddt", day (payment.due));
    text += ",\"due\":" + number (payment.amount);
    if (!payment.vat.empty ())
        text += ",\"vat\":" + number (payment.vat);
    if (!payment.domestic || payment.currency != "SEK")
        add ("cur", payment.currency);
    add ("pt", type);
    add ("acc", account);
    if (type == "IBAN")
    {
        add ("bc", to.bic);
        add ("adr", payment.address.postal_code.empty ()
                        ? payment.address.city
                        : payment.address.postal_code + " " + payment.address.city);
    }
    return text + "}";
}

std::string
svg_of (const std::string& text)
{
    return qr_svg (text);
}

} // namespace gcse::payment_qr
