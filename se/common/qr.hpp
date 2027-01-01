// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file qr.hpp
 *  @brief A text as a QR code, drawn as SVG. */

#ifndef GCSE_QR_HPP
#define GCSE_QR_HPP

#include <string>

namespace gcse
{

/** The code as an SVG picture, black on white, with the quiet zone of four
 *  modules around it. The text is said to be UTF-8. Empty for an empty
 *  text, and for one that is too long for a code. */
std::string qr_svg (const std::string& text);

} // namespace gcse

#endif /* GCSE_QR_HPP */
