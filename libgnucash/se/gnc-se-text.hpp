/********************************************************************\
 * gnc-se-text.hpp -- GnuCash SE: texts and their parts            *
 * Copyright 2026 Isak Adamssvärd                                   *
 *                                                                  *
 * This program is free software; you can redistribute it and/or    *
 * modify it under the terms of the GNU General Public License as   *
 * published by the Free Software Foundation; either version 2 of   *
 * the License, or (at your option) any later version.              *
 *                                                                  *
 * This program is distributed in the hope that it will be useful,  *
 * but WITHOUT ANY WARRANTY; without even the implied warranty of   *
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the    *
 * GNU General Public License for more details.                     *
 *                                                                  *
 * You should have received a copy of the GNU General Public License*
 * along with this program; if not, see                             *
 * <https://www.gnu.org/licenses/>                                  *
\********************************************************************/

/** @file gnc-se-text.hpp
 *  @brief Small functions that the sources of GnuCash SE in the engine
 *  share. Not for anyone else.
 */

#ifndef GNC_SE_TEXT_HPP
#define GNC_SE_TEXT_HPP

#include <glib.h>

#include <cstdarg>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <guid.h>
#include <Transaction.h>

namespace gnc_se_text
{

inline std::string
text_printf (const char* format, ...) G_GNUC_PRINTF (1, 2);

inline std::string
text_printf (const char* format, ...)
{
    va_list args;
    va_start (args, format);
    auto text {g_strdup_vprintf (format, args)};
    va_end (args);
    std::string result {text};
    g_free (text);
    return result;
}

inline std::string
trimmed (const std::string& text)
{
    auto copy {g_strdup (text.c_str ())};
    std::string result {g_strstrip (copy)};
    g_free (copy);
    return result;
}

inline std::string
id_of (const GncGUID* guid)
{
    char buffer[GUID_ENCODING_LENGTH + 1];
    guid_to_string_buff (guid, buffer);
    return buffer;
}

inline std::string
id_of (const Transaction* trans)
{
    return id_of (xaccTransGetGUID (trans));
}

/* A field, as its length and itself, so that nothing in it is taken for
 * the end of it. */
inline void
put_field (std::string& out, const std::string& field)
{
    out += std::to_string (field.size ()) + ":" + field;
}

/* The fields again; fewer than were asked for if the text is not one of
 * ours. */
inline std::vector<std::string>
fields_of (std::string_view text)
{
    std::vector<std::string> fields;
    while (!text.empty ())
    {
        auto mark {text.find (':')};
        if (mark == std::string_view::npos || mark == 0 || mark > 10 ||
            text.substr (0, mark).find_first_not_of ("0123456789") !=
                std::string_view::npos)
            return {};
        auto length {static_cast<size_t> (
            std::stoull (std::string {text.substr (0, mark)}))};
        text.remove_prefix (mark + 1);
        if (length > text.size ())
            return {};
        fields.emplace_back (text.substr (0, length));
        text.remove_prefix (length);
    }
    return fields;
}

inline int64_t
number_of (const std::string& text)
{
    return g_ascii_strtoll (text.c_str (), nullptr, 10);
}

} // namespace gnc_se_text

#endif /* GNC_SE_TEXT_HPP */
