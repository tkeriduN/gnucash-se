// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file sie.cpp
 *  @brief See sie.hpp. The numbers in the comments are the points of the
 *  specification, "SIE filformat", edition 4C.
 */

#include "sie.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <set>

namespace gcse::sie
{

namespace
{

/* No record of a real file comes near these. */
constexpr size_t MOST_LINE {65536};
constexpr size_t MOST_TEXT {2000}; /* A column in the storage has 2,048. */
constexpr size_t MOST_LABEL {40};
constexpr size_t MOST_FINDINGS {5000};
constexpr int MOST_OF_A_KIND {1000}; /* Findings with the same code. */
constexpr size_t MOST_SAMPLES {8};
constexpr int MOST_UNREAD {50};     /* Kinds of records that are unknown. */
/* Balances per object are kept but not used: no more than this of each. */
constexpr size_t MOST_OBJECT_BALANCES {1000000};

/* --- Character sets --------------------------------------------------- */

/* Codepage 437 from 0x80 on. */
constexpr std::array<char16_t, 128> CP437_HIGH {
    0x00c7, 0x00fc, 0x00e9, 0x00e2, 0x00e4, 0x00e0, 0x00e5, 0x00e7,
    0x00ea, 0x00eb, 0x00e8, 0x00ef, 0x00ee, 0x00ec, 0x00c4, 0x00c5,
    0x00c9, 0x00e6, 0x00c6, 0x00f4, 0x00f6, 0x00f2, 0x00fb, 0x00f9,
    0x00ff, 0x00d6, 0x00dc, 0x00a2, 0x00a3, 0x00a5, 0x20a7, 0x0192,
    0x00e1, 0x00ed, 0x00f3, 0x00fa, 0x00f1, 0x00d1, 0x00aa, 0x00ba,
    0x00bf, 0x2310, 0x00ac, 0x00bd, 0x00bc, 0x00a1, 0x00ab, 0x00bb,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556,
    0x2555, 0x2563, 0x2551, 0x2557, 0x255d, 0x255c, 0x255b, 0x2510,
    0x2514, 0x2534, 0x252c, 0x251c, 0x2500, 0x253c, 0x255e, 0x255f,
    0x255a, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256c, 0x2567,
    0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256b,
    0x256a, 0x2518, 0x250c, 0x2588, 0x2584, 0x258c, 0x2590, 0x2580,
    0x03b1, 0x00df, 0x0393, 0x03c0, 0x03a3, 0x03c3, 0x00b5, 0x03c4,
    0x03a6, 0x0398, 0x03a9, 0x03b4, 0x221e, 0x03c6, 0x03b5, 0x2229,
    0x2261, 0x00b1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00f7, 0x2248,
    0x00b0, 0x2219, 0x00b7, 0x221a, 0x207f, 0x00b2, 0x25a0, 0x00a0};

/* Windows-1252 from 0x80 through 0x9f; from there on it is ISO 8859-1. */
constexpr std::array<char16_t, 32> WINDOWS_1252_HIGH {
    0x20ac, 0xfffd, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021,
    0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0xfffd, 0x017d, 0xfffd,
    0xfffd, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
    0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0xfffd, 0x017e, 0x0178};

unsigned char
byte (char c)
{
    return static_cast<unsigned char> (c);
}

void
put_utf8 (std::string& out, char32_t c)
{
    if (c < 0x80)
        out += static_cast<char> (c);
    else if (c < 0x800)
    {
        out += static_cast<char> (0xc0 | (c >> 6));
        out += static_cast<char> (0x80 | (c & 0x3f));
    }
    else if (c < 0x10000)
    {
        out += static_cast<char> (0xe0 | (c >> 12));
        out += static_cast<char> (0x80 | ((c >> 6) & 0x3f));
        out += static_cast<char> (0x80 | (c & 0x3f));
    }
    else
    {
        out += static_cast<char> (0xf0 | (c >> 18));
        out += static_cast<char> (0x80 | ((c >> 12) & 0x3f));
        out += static_cast<char> (0x80 | ((c >> 6) & 0x3f));
        out += static_cast<char> (0x80 | (c & 0x3f));
    }
}

/* Takes the next character of UTF-8 off @a text; nothing if what comes is
 * not UTF-8, and then one byte is taken. */
std::optional<char32_t>
take_utf8 (std::string_view& text)
{
    auto first {byte (text.front ())};
    size_t length {first < 0x80 ? 1u : first >= 0xc2 && first < 0xe0 ? 2u
                   : first >= 0xe0 && first < 0xf0 ? 3u
                   : first >= 0xf0 && first < 0xf5 ? 4u : 0u};
    if (length == 1)
    {
        text.remove_prefix (1);
        return first;
    }
    bool right {length > 0 && text.size () >= length};
    char32_t c {length == 2 ? first & 0x1fu : length == 3 ? first & 0x0fu
                : first & 0x07u};
    for (size_t i = 1; right && i < length; ++i)
    {
        right = (byte (text[i]) & 0xc0) == 0x80;
        c = (c << 6) | (byte (text[i]) & 0x3f);
    }
    if (right && ((length == 3 && (c < 0x800 || (c >= 0xd800 && c < 0xe000))) ||
                  (length == 4 && (c < 0x10000 || c > 0x10ffff))))
        right = false;
    text.remove_prefix (right ? length : 1);
    if (!right)
        return std::nullopt;
    return c;
}

std::string
decoded (std::string_view raw, Encoding encoding)
{
    std::string out;
    out.reserve (raw.size ());
    if (encoding == Encoding::UTF_8)
    {
        while (!raw.empty ())
        {
            auto c {take_utf8 (raw).value_or (0xfffd)};
            /* Control characters beyond ASCII, and what is no character and
             * cannot be in XML. */
            put_utf8 (out, c >= 0x80 && c < 0xa0 ? U' '
                           : (c & 0xfffe) == 0xfffe ? 0xfffd : c);
        }
        return out;
    }
    for (auto c : raw)
    {
        auto value {byte (c)};
        if (value < 0x80)
            out += c;
        else if (encoding == Encoding::CP437)
            put_utf8 (out, CP437_HIGH[value - 0x80]);
        else
            put_utf8 (out, value < 0xa0 ? WINDOWS_1252_HIGH[value - 0x80]
                                        : value);
    }
    return out;
}

/* UTF-8 as codepage 437, for a checksum; what that lacks becomes "?". */
std::string
as_cp437 (std::string_view text)
{
    std::string out;
    while (!text.empty ())
    {
        auto c {take_utf8 (text).value_or ('?')};
        if (c < 0x80)
        {
            out += static_cast<char> (c);
            continue;
        }
        auto found {std::find (CP437_HIGH.begin (), CP437_HIGH.end (), c)};
        out += found == CP437_HIGH.end ()
            ? '?' : static_cast<char> (0x80 + (found - CP437_HIGH.begin ()));
    }
    return out;
}

/* --- Checksum (chapter 10) -------------------------------------------- */

class Crc
{
public:
    void add (std::string_view text)
    {
        static const auto table {[]
                                 {
                                     std::array<uint32_t, 256> made {};
                                     for (uint32_t i = 0; i < 256; ++i)
                                     {
                                         auto crc {i};
                                         for (int bit = 0; bit < 8; ++bit)
                                             crc = (crc >> 1) ^
                                                 (crc & 1 ? 0xedb88320u : 0u);
                                         made[i] = crc;
                                     }
                                     return made;
                                 } ()};
        for (auto c : text)
            m_crc = (m_crc >> 8) ^ table[(m_crc ^ byte (c)) & 0xff];
    }
    uint32_t value () const { return ~m_crc; }

private:
    uint32_t m_crc = 0xffffffffu;
};

/* --- One record ------------------------------------------------------- */

bool
is_blank (char c)
{
    return c == ' ' || c == '\t';
}

/* A field as it stands in the file, without the quotation marks around it,
 * or a list of objects. */
struct Field
{
    std::string raw;
    std::vector<std::string> list;
    bool is_list = false;
};

struct Split
{
    std::vector<Field> fields;
    bool quote_unclosed = false;
    /* A list that was not ended: the "{" after #VER, on the same line. */
    bool list_unclosed = false;
};

/* Takes one field off the line. In a list a "}" ends it as well. */
std::string
take_text (std::string_view& line, bool in_list, bool& unclosed)
{
    std::string text;
    if (line.front () != '"')
    {
        while (!line.empty () && !is_blank (line.front ()) &&
               !(in_list && line.front () == '}'))
        {
            if (line.size () > 1 && line[0] == '\\' && line[1] == '"')
                line.remove_prefix (1);
            text += line.front ();
            line.remove_prefix (1);
        }
        return text;
    }
    line.remove_prefix (1);
    while (!line.empty ())
    {
        if (line.size () > 1 && line[0] == '\\' && line[1] == '"')
        {
            /* A field that ends in a backslash, not escaped by whoever wrote
             * it: "C:\". Then the mark is the one that ends it. */
            auto rest {line.substr (2)};
            auto more {rest.find ('"')};
            if (more == std::string_view::npos &&
                (rest.empty () || is_blank (rest.front ())))
            {
                text += '\\';
                line.remove_prefix (2);
                return text;
            }
            text += '"';
            line.remove_prefix (2);
            continue;
        }
        if (line.front () == '"')
        {
            /* Some programs leave the marks inside a text as they are. The
             * one that ends the field has a space or nothing after it. */
            if (line.size () == 1 || is_blank (line[1]) ||
                (in_list && line[1] == '}'))
            {
                line.remove_prefix (1);
                return text;
            }
        }
        text += line.front ();
        line.remove_prefix (1);
    }
    unclosed = true;
    return text;
}

Split
split_fields (std::string_view line)
{
    Split split;
    for (;;)
    {
        while (!line.empty () && is_blank (line.front ()))
            line.remove_prefix (1);
        if (line.empty ())
            return split;
        if (line.front () != '{')
        {
            split.fields.push_back (
                {take_text (line, false, split.quote_unclosed), {}, false});
            continue;
        }
        line.remove_prefix (1);
        Field list;
        list.is_list = true;
        for (;;)
        {
            while (!line.empty () && is_blank (line.front ()))
                line.remove_prefix (1);
            if (line.empty ())
            {
                split.list_unclosed = true;
                break;
            }
            if (line.front () == '}')
            {
                line.remove_prefix (1);
                break;
            }
            list.list.push_back (take_text (line, true, split.quote_unclosed));
        }
        split.fields.push_back (std::move (list));
    }
}

/* --- Values ----------------------------------------------------------- */

std::optional<int>
digits (std::string_view text)
{
    if (text.empty () || text.size () > 8)
        return std::nullopt;
    int value {0};
    for (auto c : text)
    {
        if (c < '0' || c > '9')
            return std::nullopt;
        value = value * 10 + (c - '0');
    }
    return value;
}

/* "20260331" (5.10), and "2026-03-31", which some programs write. */
std::optional<Date>
parse_date (std::string_view text)
{
    std::string plain {text};
    if (plain.size () == 10 && plain[4] == '-' && plain[7] == '-')
        plain = plain.substr (0, 4) + plain.substr (5, 2) + plain.substr (8);
    if (plain.size () != 8 || !digits (plain))
        return std::nullopt;
    Date date {std::chrono::year {*digits (plain.substr (0, 4))},
               std::chrono::month (
                   static_cast<unsigned> (*digits (plain.substr (4, 2)))),
               std::chrono::day (
                   static_cast<unsigned> (*digits (plain.substr (6))))};
    /* The engine keeps dates from 1400 on; a file from before 1970 is a
     * file with a mistake in it. */
    if (!date.ok () || date.year () < std::chrono::year {1970} ||
        date.year () > std::chrono::year {9998})
        return std::nullopt;
    return date;
}

std::optional<std::chrono::year_month>
parse_period (std::string_view text)
{
    auto date {text.size () == 6 ? parse_date (std::string {text} + "01")
                                 : std::nullopt};
    if (!date)
        return std::nullopt;
    return std::chrono::year_month {date->year (), date->month ()};
}

/* "-1234.50" in hundredths (5.9). A comma, a plus sign and zeros beyond
 * the second decimal are read too. */
std::optional<int64_t>
parse_amount (std::string_view text)
{
    bool negative {false};
    if (!text.empty () && (text.front () == '-' || text.front () == '+'))
    {
        negative = text.front () == '-';
        text.remove_prefix (1);
    }
    int64_t value {0};
    int whole {0}, decimals {0};
    bool after {false};
    for (auto c : text)
    {
        if (c == '.' || c == ',')
        {
            if (after)
                return std::nullopt;
            after = true;
            continue;
        }
        if (c < '0' || c > '9')
            return std::nullopt;
        if (after && ++decimals > 2)
        {
            if (c != '0')
                return std::nullopt;
            continue;
        }
        if (!after && ++whole > 15)
            return std::nullopt;
        value = value * 10 + (c - '0');
    }
    if (whole + decimals == 0)
        return std::nullopt;
    for (; decimals < 2; ++decimals)
        value *= 10;
    return negative ? -value : value;
}

std::optional<int>
parse_year (std::string_view text)
{
    bool negative {!text.empty () && text.front () == '-'};
    if (negative)
        text.remove_prefix (1);
    auto value {digits (text)};
    if (!value || *value > 99)
        return std::nullopt;
    return negative ? -*value : *value;
}

/* --- The reader ------------------------------------------------------- */

/* Records of the standard that say nothing that is used here. */
const std::set<std::string_view> read_past {
    "#FORMAT", "#PROSA", "#FTYP", "#FNR", "#BKOD", "#ADRESS", "#TAXAR",
    "#ENHET"};
/* Of those, what says how the file is written, and not what is in it. */
const std::set<std::string_view> of_the_file {"#FORMAT", "#FNR"};

class Reader
{
public:
    Reader (File& file) : m_file {file} {}

    void line (std::string_view text)
    {
        ++m_number;
        while (!text.empty () && (is_blank (text.back ()) || text.back () == '\r'))
            text.remove_suffix (1);
        while (!text.empty () && is_blank (text.front ()))
            text.remove_prefix (1);
        if (text.empty () || text == "\x1a") /* The end of a file in DOS. */
            return;
        if (text.size () > MOST_LINE)
        {
            find (Weight::STOPS, "sie.line-too-long");
            return;
        }
        if (text == "{")
        {
            if (!m_voucher || m_inside)
                find (Weight::STOPS, "sie.row-outside-voucher", "{");
            m_inside = m_voucher;
            return;
        }
        if (text == "}")
        {
            if (!m_inside)
                find (Weight::STOPS, "sie.row-outside-voucher", "}");
            m_inside = m_voucher = false;
            return;
        }
        if (std::any_of (text.begin (), text.end (),
                         [] (char c) { return (byte (c) < 32 && c != '\t') ||
                                           byte (c) == 127; }))
            once (Weight::REMARK, "sie.control-characters");

        auto split {split_fields (text)};
        auto fields {std::move (split.fields)};
        if (split.quote_unclosed)
            once (Weight::REMARK, "sie.quote-unclosed");
        if (fields.front ().is_list)
        {
            find (Weight::STOPS, "sie.record-malformed", "{");
            return;
        }
        std::string label {fields.front ().raw};
        for (auto& c : label)
            if (c >= 'a' && c <= 'z')
                c = static_cast<char> (c - 'a' + 'A');
        if (label == "#KSUMMA")
        {
            checksum (fields);
            return;
        }
        add_to_checksum (fields);
        fields.erase (fields.begin ());
        record (label, fields, split.list_unclosed);
    }

    void end ()
    {
        if (m_voucher && m_inside)
            find (Weight::STOPS, "sie.cut-short");
        else if (m_summing && m_file.checksum == Checksum::NONE)
            find (Weight::STOPS, "sie.cut-short", "#KSUMMA");
        for (auto& [number, type] : m_types)
            if (auto account {m_accounts.find (number)};
                account != m_accounts.end ())
                m_file.accounts[account->second].type = type;
        for (auto& [number, sru] : m_sru)
            if (auto account {m_accounts.find (number)};
                account != m_accounts.end ())
                m_file.accounts[account->second].sru = std::move (sru);
        m_number = 0;
        if (m_file.checksum == Checksum::WRONG)
            find (Weight::CONFIRM, "sie.checksum-wrong");
        if (m_file.read_before)
            find (Weight::REMARK, "sie.read-before");
        if (m_budget)
            find (Weight::REMARK, "sie.budget-not-read");
        if (m_file.rows_added + m_file.rows_removed > 0)
            find (Weight::REMARK, "sie.changed-rows",
                  std::to_string (m_file.rows_added) + " / " +
                  std::to_string (m_file.rows_removed));
        for (const auto& [label, at] : m_unknown)
        {
            m_number = at;
            find (Weight::REMARK, "sie.unknown-record", shown (label));
        }
    }

    /* Something more of the file that is not read in. */
    void unread (Unread what, const std::string& record = {})
    {
        auto& list {m_file.not_read};
        auto one {std::find_if (list.begin (), list.end (), [&] (const NotRead& it)
                                { return it.what == what && it.record == record; })};
        if (one != list.end ())
            ++one->count;
        /* There is an end to the other kinds, and the file has its say about
         * its budget after any number of records that nobody knows. */
        else if (what != Unread::RECORD || m_kinds_unread++ < MOST_UNREAD)
            list.push_back ({what, record, 1});
    }

private:
    File& m_file;
    int m_number = 0;
    bool m_voucher = false;  /* After #VER, until its "}". */
    bool m_inside = false;   /* Between "{" and "}". */
    bool m_summing = false;  /* Between the two #KSUMMA. */
    bool m_budget = false;
    int m_kinds_unread = 0;
    Crc m_crc, m_crc_437;
    std::map<std::string, size_t> m_accounts;
    std::map<std::string, char> m_types;
    std::map<std::string, std::vector<std::string>> m_sru;
    std::map<std::string, int> m_unknown;
    std::set<std::string> m_said;

    void find (Weight weight, const char* code, std::string detail = {})
    {
        if (++m_file.counts[{code, weight}] > MOST_OF_A_KIND)
        {
            ++m_file.more_findings;
            return;
        }
        if (m_file.findings.size () >= MOST_FINDINGS)
        {
            /* One that stops, or that somebody has to confirm, is never
             * lost among the remarks. */
            auto remark {std::find_if (
                m_file.findings.rbegin (), m_file.findings.rend (),
                [] (const Finding& one) { return one.weight == Weight::REMARK; })};
            if (weight != Weight::REMARK && remark != m_file.findings.rend ())
                *remark = {weight, code, m_number, std::move (detail)};
            else if (weight == Weight::STOPS && !m_file.stopped ())
                m_file.findings.back () = {weight, code, m_number,
                                           std::move (detail)};
            ++m_file.more_findings;
            return;
        }
        m_file.findings.push_back ({weight, code, m_number, std::move (detail)});
    }

    void once (Weight weight, const char* code, const std::string& detail = {})
    {
        if (m_said.insert (code + detail).second)
            find (weight, code, detail);
    }

    void malformed (const std::string& label)
    {
        find (Weight::STOPS, "sie.record-malformed", label);
    }

    /* A field as text: in UTF-8, without control characters (5.7) and
     * without space around it. */
    std::string text (const std::vector<Field>& fields, size_t index)
    {
        if (index >= fields.size () || fields[index].is_list)
            return {};
        return clean (fields[index].raw);
    }

    std::string clean (std::string_view raw)
    {
        auto result {decoded (raw, m_file.encoding)};
        for (auto& c : result)
            if (byte (c) < 32 || byte (c) == 127)
                c = ' ';
        auto first {result.find_first_not_of (' ')};
        if (first == std::string::npos)
            return {};
        result = result.substr (first, result.find_last_not_of (' ') - first + 1);
        if (result.size () > MOST_TEXT)
        {
            find (Weight::STOPS, "sie.text-too-long");
            return {};
        }
        if (m_file.samples.size () < MOST_SAMPLES &&
            std::any_of (result.begin (), result.end (),
                         [] (char c) { return byte (c) >= 0x80; }) &&
            std::find (m_file.samples.begin (), m_file.samples.end (), result) ==
                m_file.samples.end ())
            m_file.samples.push_back (result);
        return result;
    }

    /* A label that is not known, which may be anything: for people to read. */
    std::string shown (std::string_view label) const
    {
        auto whole {decoded (label.substr (0, 4 * MOST_LABEL), m_file.encoding)};
        std::string result;
        std::string_view rest {whole};
        for (size_t i = 0; i < MOST_LABEL && !rest.empty (); ++i)
        {
            auto c {take_utf8 (rest).value_or (0xfffd)};
            put_utf8 (result, c < 32 || c == 127 ? U' ' : c);
        }
        return result;
    }

    void add_to_checksum (const std::vector<Field>& fields)
    {
        if (!m_summing)
            return;
        auto add {[&] (const std::string& raw)
                  {
                      m_crc.add (raw);
                      if (m_file.encoding == Encoding::UTF_8)
                          m_crc_437.add (as_cp437 (raw));
                  }};
        for (const auto& field : fields)
        {
            add (field.raw);
            for (const auto& one : field.list)
                add (one);
        }
    }

    void checksum (const std::vector<Field>& fields)
    {
        if (fields.size () < 2)
        {
            m_summing = true;
            return;
        }
        if (!m_summing)
            return;
        /* Written as the number it is, or by some as one with a sign. */
        auto said {fields[1].raw};
        auto same {[&] (const Crc& crc)
                   {
                       return said == std::to_string (crc.value ()) ||
                           said == std::to_string (
                               static_cast<int32_t> (crc.value ()));
                   }};
        bool right {same (m_crc) || (m_file.encoding == Encoding::UTF_8 &&
                                     same (m_crc_437))};
        m_file.checksum = right ? Checksum::RIGHT : Checksum::WRONG;
        m_summing = false;
    }

    void record (const std::string& label, const std::vector<Field>& fields,
                 bool list_unclosed)
    {
        if (label == "#TRANS" || label == "#RTRANS" || label == "#BTRANS")
            row (label, fields);
        else if (m_inside && label == "#VER")
        {
            /* The "}" of the one before is missing, and where it was to be is
             * not for us to say. */
            find (Weight::STOPS, "sie.voucher-not-ended",
                  text (fields, 0) + " " + text (fields, 1));
            voucher (fields, list_unclosed);
        }
        else if (m_inside)
        {
            /* 5.4: nothing else stands between the braces; 7.1: what is not
             * known is let be. */
            m_unknown.try_emplace (label, m_number);
            unread (Unread::RECORD, shown (label));
        }
        else if (label == "#VER")
            voucher (fields, list_unclosed);
        else if (label == "#KONTO")
            account (fields);
        else if (label == "#KTYP")
            account_type (fields);
        else if (label == "#SRU")
        {
            auto code {text (fields, 1)};
            auto& codes {m_sru[text (fields, 0)]};
            if (!code.empty () &&
                std::find (codes.begin (), codes.end (), code) == codes.end ())
                codes.push_back (code);
        }
        else if (label == "#IB")
            balance (label, fields, m_file.opening, &m_file.opening_years);
        else if (label == "#UB")
            balance (label, fields, m_file.closing, &m_file.closing_years);
        else if (label == "#RES")
            balance (label, fields, m_file.results, nullptr);
        else if (label == "#OMFATTN")
            m_file.covers = parse_date (text (fields, 0));
        else if (label == "#PSALDO")
            period_balance (label, fields);
        else if (label == "#PBUDGET")
        {
            m_budget = true;
            unread (Unread::BUDGET);
        }
        else if (label == "#DIM" || label == "#UNDERDIM")
            m_file.dimensions.push_back ({text (fields, 0), text (fields, 1),
                                          label == "#DIM" ? std::string {}
                                                          : text (fields, 2)});
        else if (label == "#OBJEKT")
            m_file.objects.push_back ({text (fields, 0), text (fields, 1),
                                       text (fields, 2)});
        else if (label == "#RAR")
            year (fields);
        else if (label == "#FLAGGA")
            m_file.read_before = text (fields, 0) == "1";
        else if (label == "#PROGRAM")
        {
            m_file.program = text (fields, 0);
            m_file.program_version = text (fields, 1);
        }
        else if (label == "#GEN")
        {
            m_file.written = parse_date (text (fields, 0));
            m_file.written_by = text (fields, 1);
        }
        else if (label == "#SIETYP")
        {
            auto type {digits (text (fields, 0))};
            if (!type || *type < 1 || *type > 4)
                find (Weight::STOPS, "sie.type-unknown", text (fields, 0));
            else
                m_file.type = *type;
        }
        else if (label == "#FNAMN")
            m_file.company = text (fields, 0);
        else if (label == "#ORGNR")
            m_file.organisation_number = text (fields, 0);
        else if (label == "#KPTYP")
            m_file.chart_type = text (fields, 0);
        else if (label == "#VALUTA")
            m_file.currency = text (fields, 0);
        else if (label == "#OIB" || label == "#OUB")
        {
            unread (Unread::OBJECT_BALANCES);
            object_balance (fields, label == "#OIB" ? m_file.object_opening
                                                    : m_file.object_closing);
        }
        else if (read_past.contains (label))
        {
            /* Kept for whoever wants to look; an import uses neither. */
            if (label == "#FTYP")
                m_file.company_type = text (fields, 0);
            else if (label == "#ADRESS")
                m_file.address = {text (fields, 0), text (fields, 1),
                                  text (fields, 2), text (fields, 3)};
            if (!of_the_file.contains (label))
                unread (Unread::RECORD, label);
        }
        else
        {
            m_unknown.try_emplace (label, m_number);
            unread (Unread::RECORD, shown (label));
        }
    }

    void year (const std::vector<Field>& fields)
    {
        auto index {parse_year (text (fields, 0))};
        auto start {parse_date (text (fields, 1))};
        auto end {parse_date (text (fields, 2))};
        if (!index || !start || !end || *end < *start)
            /* Vouchers alone can do without (chapter 6), and some programs
             * leave the dates empty there. What needs the year asks for it. */
            return once (Weight::REMARK, "sie.year-unreadable", text (fields, 0));
        m_file.years[*index] = {*start, *end};
    }

    void account (const std::vector<Field>& fields)
    {
        auto number {text (fields, 0)};
        if (number.empty ())
            return malformed ("#KONTO");
        if (!m_accounts.try_emplace (number, m_file.accounts.size ()).second)
            return once (Weight::REMARK, "sie.account-twice", number);
        m_file.accounts.push_back ({number, text (fields, 1), 0, {}, m_number});
    }

    void account_type (const std::vector<Field>& fields)
    {
        auto type {text (fields, 1)};
        if (type.size () == 1)
        {
            auto letter {static_cast<char> (type[0] & ~0x20)};
            if (letter == 'T' || letter == 'S' || letter == 'K' || letter == 'I')
            {
                m_types[text (fields, 0)] = letter;
                return;
            }
        }
        once (Weight::REMARK, "sie.account-type-unknown", text (fields, 0));
    }

    void balance (const std::string& label, const std::vector<Field>& fields,
                  std::vector<Balance>& into, std::set<int>* years)
    {
        auto year {parse_year (text (fields, 0))};
        auto account {text (fields, 1)};
        auto amount {parse_amount (text (fields, 2))};
        if (!year || account.empty () || !amount)
            return malformed (label);
        if (years)
            years->insert (*year);
        if (*amount != 0)
            into.push_back ({*year, account, *amount});
    }

    void period_balance (const std::string& label,
                         const std::vector<Field>& fields)
    {
        auto year {parse_year (text (fields, 0))};
        auto period {parse_period (text (fields, 1))};
        auto account {text (fields, 2)};
        /* The list is never left out (chapter 12), but is in some files. */
        bool listed {fields.size () > 3 && fields[3].is_list};
        auto amount {parse_amount (text (fields, listed ? 4 : 3))};
        if (!year || !period || account.empty () || !amount)
            return malformed (label);
        if (listed && !fields[3].list.empty ())
        {
            unread (Unread::OBJECT_PERIODS);
            const auto& list {fields[3].list};
            if (list.size () == 2 && *amount != 0 &&
                m_file.object_periods.size () < MOST_OBJECT_BALANCES)
                m_file.object_periods.push_back (
                    {*year, *period, account,
                     {clean (list[0]), clean (list[1])}, *amount});
        }
        else if (*amount != 0)
            m_file.periods.push_back ({*year, *period, account, *amount});
    }

    /* What is wrong in these is let be: nothing is made of them here. */
    void object_balance (const std::vector<Field>& fields,
                         std::vector<ObjectBalance>& into)
    {
        auto year {parse_year (text (fields, 0))};
        auto account {text (fields, 1)};
        if (fields.size () < 4 || !fields[2].is_list ||
            fields[2].list.size () != 2)
            return;
        auto amount {parse_amount (text (fields, 3))};
        if (!year || account.empty () || !amount || *amount == 0 ||
            into.size () >= MOST_OBJECT_BALANCES)
            return;
        into.push_back ({*year, account,
                         {clean (fields[2].list[0]), clean (fields[2].list[1])},
                         *amount});
    }

    void voucher (const std::vector<Field>& fields, bool list_unclosed)
    {
        m_voucher = true;
        /* "{" on the same line. */
        m_inside = list_unclosed;
        auto date {parse_date (text (fields, 2))};
        if (!date)
            find (Weight::STOPS, "sie.date-invalid", text (fields, 2));
        Voucher made {text (fields, 0), text (fields, 1),
                      date.value_or (Date {}), text (fields, 3),
                      parse_date (text (fields, 4)), text (fields, 5), {},
                      m_number};
        m_file.vouchers.push_back (std::move (made));
    }

    void row (const std::string& label, const std::vector<Field>& fields)
    {
        if (!m_inside)
            return find (Weight::STOPS, "sie.row-outside-voucher", label);
        if (label == "#RTRANS")
        {
            ++m_file.rows_added;
            return;
        }
        if (label == "#BTRANS")
        {
            ++m_file.rows_removed;
            return;
        }
        auto account {text (fields, 0)};
        bool listed {fields.size () > 1 && fields[1].is_list};
        size_t at {listed ? 2u : 1u};
        auto said {text (fields, at)};
        auto amount {parse_amount (said)};
        if (account.empty ())
            return malformed (label);
        if (!amount)
            return find (Weight::STOPS, "sie.amount-invalid", said);
        Row made {account, {}, *amount, {}, text (fields, at + 2), m_number};
        if (auto quantity {parse_amount (text (fields, at + 3))};
            quantity && *quantity != 0)
            unread (Unread::QUANTITIES);
        if (listed)
        {
            const auto& list {fields[1].list};
            for (size_t i = 0; i + 1 < list.size (); i += 2)
                if (auto code {clean (list[i + 1])}; !code.empty ())
                    made.objects.push_back ({clean (list[i]), code});
            if (list.size () % 2)
                once (Weight::REMARK, "sie.object-list-odd");
        }
        auto& voucher {m_file.vouchers.back ()};
        if (auto date {parse_date (text (fields, at + 1))};
            date && *date != voucher.date)
            made.date = date;
        voucher.rows.push_back (std::move (made));
    }
};

/* Without the mark that some programs put first in a file in UTF-8. */
std::string_view
without_mark (std::string_view bytes)
{
    if (bytes.starts_with ("\xef\xbb\xbf"))
        bytes.remove_prefix (3);
    return bytes;
}

} // namespace

const char*
encoding_name (Encoding encoding)
{
    switch (encoding)
    {
    case Encoding::CP437: return "cp437";
    case Encoding::UTF_8: return "utf-8";
    case Encoding::WINDOWS_1252: return "windows-1252";
    }
    return "cp437";
}

std::optional<Encoding>
parse_encoding (std::string_view name)
{
    for (auto encoding : {Encoding::CP437, Encoding::UTF_8,
                          Encoding::WINDOWS_1252})
        if (name == encoding_name (encoding))
            return encoding;
    return std::nullopt;
}

namespace
{

struct Guess
{
    Encoding encoding;
    bool certain;
};

Guess
guess (std::string_view bytes)
{
    if (bytes.starts_with ("\xef\xbb\xbf"))
        return {Encoding::UTF_8, true};
    size_t cp437 {0}, windows {0};
    for (auto c : bytes)
        switch (byte (c))
        {
        case 0x84: case 0x86: case 0x94: /* ä å ö */
        case 0x8e: case 0x8f: case 0x99: /* Ä Å Ö */
        case 0x81: case 0x82:            /* ü é */
            ++cp437;
            break;
        case 0xe4: case 0xe5: case 0xf6:
        case 0xc4: case 0xc5: case 0xd6:
        case 0xfc: case 0xe9:
            ++windows;
            break;
        default:
            break;
        }
    auto rest {bytes};
    bool beyond {false}, utf8 {true};
    while (utf8 && !rest.empty ())
    {
        auto c {take_utf8 (rest)};
        utf8 = c.has_value ();
        beyond = beyond || (c && *c >= 0x80);
    }
    if (utf8)
        return {beyond ? Encoding::UTF_8 : Encoding::CP437, true};
    return {windows > cp437 ? Encoding::WINDOWS_1252 : Encoding::CP437,
            (cp437 == 0) != (windows == 0)};
}

} // namespace

std::string
decode (std::string_view bytes, Encoding encoding)
{
    return decoded (bytes, encoding);
}

Encoding
guess_encoding (std::string_view bytes)
{
    return guess (bytes).encoding;
}

bool
encoding_is_certain (std::string_view bytes)
{
    return guess (bytes).certain;
}

int64_t
Voucher::sum () const
{
    /* Amounts have at most 17 digits and a file has a limit on its size, but
     * the sum of them may still be too much for the type. */
    int64_t sum {0};
    for (const auto& row : rows)
        if (__builtin_add_overflow (sum, row.amount, &sum))
            return INT64_MAX;
    return sum;
}

bool
File::stopped () const
{
    return std::any_of (findings.begin (), findings.end (),
                        [] (const Finding& finding)
                        { return finding.weight == Weight::STOPS; });
}

bool
File::has_balances () const
{
    return !opening_years.empty () || !closing_years.empty () ||
        !results.empty () || !periods.empty ();
}

bool
is_sie (std::string_view bytes)
{
    bytes = without_mark (bytes);
    auto first {bytes.find_first_not_of (" \t\r\n")};
    if (first == std::string_view::npos)
        return false;
    bytes.remove_prefix (first);
    /* #FLAGGA comes first (5.12), but is left out of some files. */
    for (std::string_view label : {"#FLAGGA", "#PROGRAM", "#FORMAT", "#GEN",
                                   "#SIETYP", "#KSUMMA"})
        if (bytes.size () > label.size () && bytes.starts_with (label) &&
            (is_blank (bytes[label.size ()]) || bytes[label.size ()] == '\r' ||
             bytes[label.size ()] == '\n'))
            return true;
    return false;
}

File
read (std::string_view bytes, std::optional<Encoding> encoding)
{
    File file;
    if (!is_sie (bytes) || bytes.find ('\0') != std::string_view::npos)
    {
        file.findings.push_back ({Weight::STOPS, "sie.not-a-sie-file", 0, ""});
        file.counts[{"sie.not-a-sie-file", Weight::STOPS}] = 1;
        return file;
    }
    file.encoding = encoding.value_or (guess_encoding (bytes));
    file.encoding_certain = encoding_is_certain (bytes);
    bytes = without_mark (bytes);
    Reader reader {file};
    while (!bytes.empty ())
    {
        auto end {bytes.find ('\n')};
        reader.line (bytes.substr (0, end));
        bytes.remove_prefix (end == std::string_view::npos ? bytes.size ()
                                                           : end + 1);
    }
    reader.end ();
    return file;
}

/* --- The writer ------------------------------------------------------- */

namespace
{

/* What stands in for a character that codepage 437 lacks, when something
 * plain does: the marks that programs put in place of those on the keyboard,
 * and spaces of other widths. */
const char*
plain_for (char32_t c)
{
    switch (c)
    {
    case 0x2018: case 0x2019: case 0x201a: case 0x2032: return "'";
    case 0x201c: case 0x201d: case 0x201e: case 0x2033: return "\"";
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014:
    case 0x2212: return "-";
    case 0x2026: return "...";
    case 0x2002: case 0x2003: case 0x2009: case 0x200a: case 0x202f:
        return " ";
    case 0x200b: case 0x200c: case 0x200d: case 0xfeff: return "";
    case 0x20ac: return "EUR";
    default: return nullptr;
    }
}

class Writer
{
public:
    explicit Writer (Written& out) : m_out {out} {}

    /* A record begins with its label, has its fields, and is ended. */
    Writer& label (std::string_view label)
    {
        m_out.bytes += label;
        if (m_summing)
            m_crc.add (label);
        return *this;
    }

    /* A field that is a number, a date or a code. It is written as it is
     * when that can be done, and within quotation marks when not. */
    Writer& field (std::string_view text) { return put (text, false); }
    /* A field that is a name or a text: always within quotation marks. */
    Writer& text (std::string_view text) { return put (text, true); }
    Writer& number (int64_t value) { return put (std::to_string (value), false); }
    Writer& amount (int64_t hundredths)
    {
        return put (format_amount (hundredths), false);
    }
    Writer& date (const Date& date)
    {
        char text[32];
        std::snprintf (text, sizeof text, "%04d%02u%02u",
                       static_cast<int> (date.year ()),
                       static_cast<unsigned> (date.month ()),
                       static_cast<unsigned> (date.day ()));
        return put (text, false);
    }
    Writer& period (const std::chrono::year_month& period)
    {
        char text[32];
        std::snprintf (text, sizeof text, "%04d%02u",
                       static_cast<int> (period.year ()),
                       static_cast<unsigned> (period.month ()));
        return put (text, false);
    }

    /* A list of objects: the braces are not of the checksum (10.14). */
    Writer& objects (const std::vector<ObjectRef>& objects)
    {
        m_out.bytes += " {";
        bool first {true};
        for (const auto& object : objects)
        {
            if (!first)
                m_out.bytes += ' ';
            first = false;
            m_out.bytes += written (object.dimension, false);
            m_out.bytes += ' ';
            m_out.bytes += written (object.code, true);
        }
        m_out.bytes += '}';
        return *this;
    }

    void end () { m_out.bytes += "\r\n"; }

    /* The braces around the rows of a voucher, on lines of their own (5.4). */
    void brace (char which)
    {
        m_out.bytes += which;
        m_out.bytes += "\r\n";
    }

    void sum_from_here ()
    {
        m_out.bytes += "#KSUMMA\r\n";
        m_summing = true;
    }

    void sum ()
    {
        m_summing = false;
        m_out.bytes += "#KSUMMA " + std::to_string (m_crc.value ()) + "\r\n";
    }

private:
    Written& m_out;
    Crc m_crc;
    bool m_summing = false;

    Writer& put (std::string_view text, bool quoted)
    {
        m_out.bytes += ' ';
        m_out.bytes += written (text, quoted);
        return *this;
    }

    /* A field as it stands in the file, and into the checksum as it is read
     * (10.14): in codepage 437, without the marks around it and without the
     * backslash before a mark inside it. */
    std::string written (std::string_view text, bool quoted)
    {
        std::string plain;
        while (!text.empty ())
        {
            auto c {take_utf8 (text).value_or (0xfffd)};
            if (c < 0x80)
            {
                /* 5.7: no control characters. */
                plain += c < 32 || c == 127 ? ' ' : static_cast<char> (c);
                continue;
            }
            auto found {std::find (CP437_HIGH.begin (), CP437_HIGH.end (), c)};
            if (found != CP437_HIGH.end ())
                plain += static_cast<char> (0x80 + (found - CP437_HIGH.begin ()));
            else if (auto instead {plain_for (c)})
                plain += instead;
            else
            {
                plain += '?';
                ++m_out.replaced;
            }
        }
        /* A backslash last in a field would be read as one before the mark
         * that ends it. A space after it is taken away by whoever reads. */
        if (!plain.empty () && plain.back () == '\\')
        {
            plain += ' ';
            quoted = true;
        }
        if (m_summing)
            m_crc.add (plain);
        quoted = quoted || plain.empty () ||
            plain.find_first_of (" \"{}") != std::string::npos;
        if (!quoted)
            return plain;
        std::string result {"\""};
        for (auto c : plain)
        {
            if (c == '"')
                result += '\\';
            result += c;
        }
        return result + '"';
    }
};

void
write_balances (Writer& writer, const char* label,
                const std::vector<Balance>& balances)
{
    for (const auto& balance : balances)
        if (balance.amount != 0)
            writer.label (label).number (balance.year).field (balance.account)
                .amount (balance.amount).end ();
}

void
write_object_balances (Writer& writer, const char* label,
                       const std::vector<ObjectBalance>& balances)
{
    for (const auto& balance : balances)
        if (balance.amount != 0)
            writer.label (label).number (balance.year).field (balance.account)
                .objects ({balance.object}).amount (balance.amount).end ();
}

void
write_voucher (Writer& writer, const Voucher& voucher)
{
    writer.label ("#VER").field (voucher.series).field (voucher.number)
        .date (voucher.date);
    /* Chapter 12: the fields have their places, so that an empty one before
     * one that is filled in is written; those last are left out. */
    bool signed_by {!voucher.signature.empty ()};
    bool entered {voucher.entered || signed_by};
    if (!voucher.text.empty () || entered)
        writer.text (voucher.text);
    if (voucher.entered)
        writer.date (*voucher.entered);
    else if (signed_by)
        writer.field ("");
    if (signed_by)
        writer.text (voucher.signature);
    writer.end ();
    writer.brace ('{');
    for (const auto& row : voucher.rows)
    {
        writer.label ("#TRANS").field (row.account).objects (row.objects)
            .amount (row.amount);
        if (row.date || !row.text.empty ())
        {
            if (row.date)
                writer.date (*row.date);
            else
                writer.field ("");
            if (!row.text.empty ())
                writer.text (row.text);
        }
        writer.end ();
    }
    writer.brace ('}');
}

} // namespace

Written
write (const File& file)
{
    Written out;
    Writer writer {out};
    int type {std::clamp (file.type, 1, 4)};

    /* 5.12: the flag, what the file is, the chart of accounts, and then the
     * balances and the vouchers. */
    writer.label ("#FLAGGA").field ("0").end ();
    writer.sum_from_here ();
    writer.label ("#PROGRAM").text (file.program).field (file.program_version)
        .end ();
    writer.label ("#FORMAT").field ("PC8").end ();
    writer.label ("#GEN").date (file.written.value_or (Date {}));
    if (!file.written_by.empty ())
        writer.text (file.written_by);
    writer.end ();
    writer.label ("#SIETYP").number (type).end ();
    if (!file.company_type.empty ())
        writer.label ("#FTYP").field (file.company_type).end ();
    if (!file.organisation_number.empty ())
        writer.label ("#ORGNR").field (file.organisation_number).end ();
    if (!file.address.empty ())
        writer.label ("#ADRESS").text (file.address.contact)
            .text (file.address.street).text (file.address.postal)
            .text (file.address.phone).end ();
    writer.label ("#FNAMN").text (file.company).end ();
    /* The year of the file first, and those before it after that. */
    for (auto year {file.years.rbegin ()}; year != file.years.rend (); ++year)
        writer.label ("#RAR").number (year->first).date (year->second.start)
            .date (year->second.end).end ();
    if (type != 1 && file.covers)
        writer.label ("#OMFATTN").date (*file.covers).end ();
    if (!file.chart_type.empty ())
        writer.label ("#KPTYP").field (file.chart_type).end ();
    if (!file.currency.empty ())
        writer.label ("#VALUTA").field (file.currency).end ();

    for (const auto& account : file.accounts)
    {
        writer.label ("#KONTO").field (account.number).text (account.name)
            .end ();
        if (account.type)
            writer.label ("#KTYP").field (account.number)
                .field (std::string (1, account.type)).end ();
        for (const auto& code : account.sru)
            writer.label ("#SRU").field (account.number).field (code).end ();
    }
    if (type >= 3)
    {
        for (const auto& dimension : file.dimensions)
        {
            if (dimension.parent.empty ())
                writer.label ("#DIM").field (dimension.number)
                    .text (dimension.name).end ();
            else
                writer.label ("#UNDERDIM").field (dimension.number)
                    .text (dimension.name).field (dimension.parent).end ();
        }
        for (const auto& object : file.objects)
            writer.label ("#OBJEKT").field (object.dimension)
                .text (object.code).text (object.name).end ();
    }

    write_balances (writer, "#IB", file.opening);
    write_balances (writer, "#UB", file.closing);
    if (type >= 3)
    {
        write_object_balances (writer, "#OIB", file.object_opening);
        write_object_balances (writer, "#OUB", file.object_closing);
    }
    write_balances (writer, "#RES", file.results);
    if (type >= 2)
        for (const auto& period : file.periods)
            if (period.amount != 0)
                writer.label ("#PSALDO").number (period.year)
                    .period (period.period).field (period.account)
                    .objects ({}).amount (period.amount).end ();
    if (type >= 3)
        for (const auto& period : file.object_periods)
            if (period.amount != 0)
                writer.label ("#PSALDO").number (period.year)
                    .period (period.period).field (period.account)
                    .objects ({period.object}).amount (period.amount).end ();
    if (type == 4)
        for (const auto& voucher : file.vouchers)
            write_voucher (writer, voucher);
    writer.sum ();
    return out;
}

std::string
format_date (const Date& date)
{
    char text[32];
    std::snprintf (text, sizeof text, "%04d-%02u-%02u",
                   static_cast<int> (date.year ()),
                   static_cast<unsigned> (date.month ()),
                   static_cast<unsigned> (date.day ()));
    return text;
}

std::string
format_amount (int64_t hundredths)
{
    auto size {hundredths < 0 ? 0 - static_cast<uint64_t> (hundredths)
                              : static_cast<uint64_t> (hundredths)};
    auto decimals {std::to_string (size % 100)};
    return (hundredths < 0 ? "-" : "") + std::to_string (size / 100) + "." +
        (decimals.size () < 2 ? "0" : "") + decimals;
}

} // namespace gcse::sie
