// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "qr.hpp"

#include <qrcodegen/qrcodegen.hpp>

#include <cstdint>
#include <vector>

namespace gcse
{

std::string
qr_svg (const std::string& text)
{
    if (text.empty ())
        return "";
    using qrcodegen::QrCode;
    using qrcodegen::QrSegment;
    /* What character set the bytes are in has to be said: 26 is UTF-8. */
    std::vector<QrSegment> segments {
        QrSegment::makeEci (26),
        QrSegment::makeBytes (std::vector<std::uint8_t> (text.begin (), text.end ()))};
    int size;
    std::string path;
    constexpr int quiet {4};
    try
    {
        auto code {QrCode::encodeSegments (segments, QrCode::Ecc::MEDIUM)};
        size = code.getSize ();
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
            {
                if (!code.getModule (x, y))
                    continue;
                int from {x};
                while (x < size && code.getModule (x, y))
                    ++x;
                path += "M" + std::to_string (from + quiet) + " " +
                    std::to_string (y + quiet) + "h" + std::to_string (x - from) +
                    "v1H" + std::to_string (from + quiet) + "z";
            }
    }
    catch (const qrcodegen::data_too_long&)
    {
        return "";
    }
    auto side {std::to_string (size + 2 * quiet)};
    return "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " + side + " " +
        side + "\"><path fill=\"#fff\" d=\"M0 0h" + side + "v" + side + "H0z\"/>"
        "<path fill=\"#000\" d=\"" + path + "\"/></svg>";
}

} // namespace gcse
