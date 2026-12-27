// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file chart-roles.cpp
 *  @brief The editions of a company's chart, as text and by day.
 */

#include "chart-roles.hpp"

#include <array>
#include <cctype>

namespace gcse::chart
{

namespace
{

/* A part of an edition is a word: nothing that the text is divided by. */
bool
is_word (const std::string& part)
{
    return !part.empty () &&
        std::none_of (part.begin (), part.end (), [] (unsigned char c)
                      { return c <= ' ' || c == ';' || c == 0x7f; });
}

bool
is_day (const std::string& text)
{
    if (text.size () != 10 || text[4] != '-' || text[7] != '-')
        return false;
    for (size_t i = 0; i < text.size (); ++i)
        if (i != 4 && i != 7 && !std::isdigit (static_cast<unsigned char> (text[i])))
            return false;
    return true;
}

std::string
or_hyphen (const std::string& part)
{
    return part.empty () ? "-" : part;
}

std::string
or_empty (const std::string& part)
{
    return part == "-" ? "" : part;
}

} // namespace

std::string
editions_as_text (const std::vector<Edition>& editions)
{
    std::string text;
    for (const auto& one : editions)
    {
        if (!text.empty ())
            text += ';';
        text += one.from + ' ' + one.chart + ' ' + or_hyphen (one.checksum) +
            ' ' + or_hyphen (one.layout_before);
    }
    return text;
}

std::vector<Edition>
editions_from_text (const std::string& text)
{
    std::vector<Edition> editions;
    size_t begin = 0;
    while (begin < text.size ())
    {
        auto end {text.find (';', begin)};
        if (end == std::string::npos)
            end = text.size ();
        auto one {text.substr (begin, end - begin)};
        begin = end + 1;

        std::array<std::string, 4> parts;
        size_t count = 0, at = 0;
        bool whole {true};
        while (at <= one.size ())
        {
            auto space {one.find (' ', at)};
            if (space == std::string::npos)
                space = one.size ();
            if (count == parts.size ())
            {
                whole = false;
                break;
            }
            parts[count++] = one.substr (at, space - at);
            at = space + 1;
        }
        if (!whole || count != parts.size () || !is_day (parts[0]) ||
            !std::all_of (parts.begin (), parts.end (), is_word))
            continue;
        if (!editions.empty () && parts[0] <= editions.back ().from)
            continue;
        editions.push_back ({parts[0], parts[1], or_empty (parts[2]),
                             or_empty (parts[3])});
    }
    return editions;
}

std::string
chart_on (const std::vector<Edition>& editions, const std::string& first,
          const std::string& day)
{
    auto chart {first};
    for (const auto& one : editions)
    {
        if (!day.empty () && one.from > day)
            break;
        chart = one.chart;
    }
    return chart;
}

std::string
layout_on (const std::vector<Edition>& editions, const std::string& now,
           const std::string& day)
{
    if (!day.empty ())
        for (const auto& one : editions)
            if (one.from > day)
                return one.layout_before;
    return now;
}

} // namespace gcse::chart
