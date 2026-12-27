// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file bank-statement.cpp
 *  @brief See bank-statement.hpp.
 */

#include "bank-statement.hpp"

#include "sie.hpp"

#include <xml.hpp>
#include <zip.hpp>

#include <boost/json.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <map>
#include <set>

namespace gcse::bank
{

namespace
{

/* No statement of a real account comes near these. */
constexpr size_t MOST_BYTES {32u << 20};
constexpr size_t MOST_ROWS {100000};
constexpr size_t MOST_COLUMNS {64};
constexpr size_t MOST_CELL {2000};
constexpr size_t MOST_TEXT {500};
constexpr size_t MOST_FINDINGS {2000};
constexpr size_t MOST_STRINGS {500000}; /* Shared strings of a workbook. */
constexpr size_t PREVIEW_ROWS {30};
constexpr size_t PREVIEW_CELL {120};
constexpr size_t HEADING_WITHIN {40};   /* Rows before the heading, at most. */
constexpr size_t LOOKED_AT {500};       /* Rows that tell what a column is. */
constexpr int64_t MOST_AMOUNT {99'999'999'999'999}; /* Hundredths. */

/* --- Text -------------------------------------------------------------- */

unsigned char
byte (char c)
{
    return static_cast<unsigned char> (c);
}

bool
is_digit (char c)
{
    return c >= '0' && c <= '9';
}

/* How many bytes the blank that begins at @a at is: space, tab, line end,
 * and the spaces without break that numbers are grouped with (U+00A0,
 * U+2009, U+202F). 0 if there is none. */
size_t
blank_at (std::string_view text, size_t at)
{
    auto c {byte (text[at])};
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
        return 1;
    if (c == 0xc2 && at + 1 < text.size () && byte (text[at + 1]) == 0xa0)
        return 2;
    if (c == 0xe2 && at + 2 < text.size () && byte (text[at + 1]) == 0x80 &&
        (byte (text[at + 2]) == 0x89 || byte (text[at + 2]) == 0xaf))
        return 3;
    return 0;
}

/* Without blanks at the ends, runs of blanks as one space, and no control
 * characters. */
std::string
squeezed (std::string_view text)
{
    std::string out;
    out.reserve (text.size ());
    bool gap {false};
    for (size_t at = 0; at < text.size ();)
    {
        if (auto blank {blank_at (text, at)})
        {
            gap = !out.empty ();
            at += blank;
            continue;
        }
        if (byte (text[at]) < 0x20 || byte (text[at]) == 0x7f)
        {
            ++at;
            continue;
        }
        if (gap)
            out += ' ';
        gap = false;
        out += text[at++];
    }
    return out;
}

/* At most @a most bytes, cut where a character ends. */
std::string
cut (std::string text, size_t most)
{
    if (text.size () <= most)
        return text;
    while (most > 0 && (byte (text[most]) & 0xc0) == 0x80)
        --most;
    text.resize (most);
    return text;
}

/* Lower case of ASCII and of the letters of Latin-1, which is what the
 * headings of Swedish banks are written with. */
std::string
lower (std::string_view text)
{
    std::string out {text};
    for (size_t i = 0; i < out.size (); ++i)
    {
        auto c {byte (out[i])};
        if (c >= 'A' && c <= 'Z')
            out[i] = static_cast<char> (c + 0x20);
        else if (c == 0xc3 && i + 1 < out.size ())
        {
            auto next {byte (out[i + 1])};
            if (next >= 0x80 && next <= 0x9e && next != 0x97)
                out[i + 1] = static_cast<char> (next + 0x20);
            ++i;
        }
    }
    return out;
}

bool
is_utf8 (std::string_view text)
{
    for (size_t i = 0; i < text.size ();)
    {
        auto c {byte (text[i])};
        size_t length {c < 0x80 ? 1u : c >= 0xc2 && c < 0xe0 ? 2u
                       : c >= 0xe0 && c < 0xf0 ? 3u
                       : c >= 0xf0 && c < 0xf5 ? 4u : 0u};
        if (length == 0 || i + length > text.size ())
            return false;
        for (size_t k = 1; k < length; ++k)
            if ((byte (text[i + k]) & 0xc0) != 0x80)
                return false;
        i += length;
    }
    return true;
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

std::string
from_utf16 (std::string_view bytes, bool big)
{
    std::string out;
    out.reserve (bytes.size () / 2);
    auto unit {[&] (size_t at) -> char32_t {
        auto first {byte (bytes[at])}, second {byte (bytes[at + 1])};
        return big ? (first << 8) | second : (second << 8) | first;
    }};
    for (size_t at = 0; at + 1 < bytes.size (); at += 2)
    {
        auto c {unit (at)};
        if (c >= 0xd800 && c < 0xdc00 && at + 3 < bytes.size ())
        {
            auto low {unit (at + 2)};
            if (low >= 0xdc00 && low < 0xe000)
            {
                c = 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00);
                at += 2;
            }
        }
        if (c >= 0xd800 && c < 0xe000)
            c = 0xfffd;
        put_utf8 (out, c);
    }
    return out;
}

/* The text of a file as UTF-8, and what it was written in. Banks write
 * UTF-8 or Windows-1252, and Excel's "Unicode text" is UTF-16. */
std::string
as_utf8 (std::string_view bytes, std::string& encoding)
{
    using namespace std::string_view_literals;
    if (bytes.starts_with ("\xff\xfe"sv) || bytes.starts_with ("\xfe\xff"sv))
    {
        encoding = "utf-16";
        return from_utf16 (bytes.substr (2), byte (bytes[0]) == 0xfe);
    }
    if (bytes.starts_with ("\xef\xbb\xbf"sv))
        bytes.remove_prefix (3);
    if (is_utf8 (bytes))
    {
        encoding = "utf-8";
        /* Without what cannot be in XML or in JSON. */
        return sie::decode (bytes, sie::Encoding::UTF_8);
    }
    encoding = "windows-1252";
    return sie::decode (bytes, sie::Encoding::WINDOWS_1252);
}

/* --- Days and amounts -------------------------------------------------- */

std::optional<Date>
day (int year, int month, int day_of_month)
{
    if (year < 1990 || year > 2100 || month < 1 || month > 12 ||
        day_of_month < 1 || day_of_month > 31)
        return std::nullopt;
    Date date {std::chrono::year {year},
               std::chrono::month {static_cast<unsigned> (month)},
               std::chrono::day {static_cast<unsigned> (day_of_month)}};
    if (!date.ok ())
        return std::nullopt;
    return date;
}

/* The three numbers of a day that is written with them, as they stand. */
struct Groups
{
    int value[3];
    int digits[3];
};

/* A day and perhaps a time after it: what is before the first blank or
 * 'T' is the day. */
std::string_view
day_part (std::string_view text)
{
    auto end {text.find_first_of (" T")};
    return end == std::string_view::npos ? text : text.substr (0, end);
}

std::optional<Groups>
groups_of (std::string_view text)
{
    Groups groups {};
    int group {0};
    char separator {0};
    for (auto c : text)
    {
        if (is_digit (c))
        {
            if (++groups.digits[group] > 4)
                return std::nullopt;
            groups.value[group] = groups.value[group] * 10 + (c - '0');
        }
        else if ((c == '-' || c == '/' || c == '.') &&
                 (separator == 0 || separator == c) && group < 2 &&
                 groups.digits[group] > 0)
        {
            separator = c;
            ++group;
        }
        else
            return std::nullopt;
    }
    if (group != 2 || groups.digits[2] == 0)
        return std::nullopt;
    return groups;
}

/* A day out of a cell. @a order is "ymd", "dmy" or "mdy" and says what a
 * day means that could be read in more than one way. */
std::optional<Date>
parse_date (const Cell& cell, std::string_view order)
{
    auto whole {squeezed (cell.text)};
    auto text {day_part (whole)};
    if (text.empty ())
        return std::nullopt;
    if (cell.number)
    {
        /* The days since the end of 1899, as Excel counts them; what is
         * after the point is the time of day. */
        double serial {0};
        auto [end, error] {std::from_chars (text.data (),
                                            text.data () + text.size (),
                                            serial)};
        if (error != std::errc {} || end != text.data () + text.size () ||
            !(serial >= 20000 && serial <= 80000))
            return std::nullopt;
        std::chrono::sys_days when {
            std::chrono::sys_days {std::chrono::year {1899} / 12 / 30} +
            std::chrono::days {static_cast<int> (serial)}};
        return Date {when};
    }
    if (text.size () == 8 &&
        std::all_of (text.begin (), text.end (), is_digit))
    {
        auto number {[&] (size_t at, size_t length) {
            int value {0};
            for (size_t i = 0; i < length; ++i)
                value = value * 10 + (text[at + i] - '0');
            return value;
        }};
        return day (number (0, 4), number (4, 2), number (6, 2));
    }
    auto groups {groups_of (text)};
    if (!groups)
        return std::nullopt;
    auto& [value, digits] {*groups};
    if (digits[0] == 4)
        return day (value[0], value[1], value[2]);
    if (digits[0] > 2 || digits[1] > 2)
        return std::nullopt;
    if (digits[2] == 4)
        return order == "mdy" ? day (value[2], value[0], value[1])
                              : day (value[2], value[1], value[0]);
    if (digits[2] > 2)
        return std::nullopt;
    /* Two digits each: the year is one of them. */
    if (order == "dmy")
        return day (2000 + value[2], value[1], value[0]);
    if (order == "mdy")
        return day (2000 + value[2], value[0], value[1]);
    return day (2000 + value[0], value[1], value[2]);
}

/* What the days of a column say of the order that they are written in,
 * where they can be read in more than one way: "" if none of them can. */
std::string
date_order_of (const std::vector<const Cell*>& cells)
{
    bool day_first {false}, month_first {false};
    bool short_year {false}, any {false};
    for (auto cell : cells)
    {
        if (cell->number)
            continue;
        auto whole {squeezed (cell->text)};
        auto groups {groups_of (day_part (whole))};
        if (!groups || groups->digits[0] == 4)
            continue;
        any = true;
        auto& value {groups->value};
        if (groups->digits[2] == 4)
        {
            /* dd-mm-yyyy or mm-dd-yyyy. */
            day_first = day_first || value[0] > 12;
            month_first = month_first || value[1] > 12;
        }
        else
        {
            /* yy-mm-dd, dd-mm-yy or mm-dd-yy. */
            short_year = true;
            if (value[1] > 12)
                month_first = true;
            else if (value[2] > 31)
                day_first = true;
        }
    }
    if (!any)
        return {};
    if (month_first)
        return "mdy";
    if (short_year && !day_first)
        return "ymd";  /* As Swedish days are written. */
    return "dmy";
}

/* The amount of a cell without what is not a part of the number: blanks,
 * the name of a currency, and a minus sign in any of its shapes. */
struct Bare
{
    std::string digits;   ///< Digits, ',' and '.'.
    bool negative {false};
    bool right {true};
};

Bare
bare_amount (std::string_view text)
{
    Bare bare;
    auto low {lower (squeezed (text))};
    for (std::string_view word : {"kr", "sek", ":-"})
    {
        if (low.ends_with (word))
            low.resize (low.size () - word.size ());
        if (low.starts_with (word))
            low.erase (0, word.size ());
    }
    std::string_view rest {low};
    if (rest.starts_with ('(') && rest.ends_with (')'))
    {
        bare.negative = true;
        rest = rest.substr (1, rest.size () - 2);
    }
    for (size_t at = 0; at < rest.size ();)
    {
        if (auto blank {blank_at (rest, at)})
        {
            at += blank;
            continue;
        }
        auto c {rest[at]};
        if (is_digit (c) || c == ',' || c == '.')
            bare.digits += c;
        else if (c == '\'')
            ; /* Groups of three, as some write them. */
        else if (c == '+' && bare.digits.empty ())
            ;
        else if (c == '-')
            bare.negative = !bare.negative;
        else if (rest.substr (at).starts_with ("\xe2\x88\x92") || /* − */
                 rest.substr (at).starts_with ("\xe2\x80\x93"))   /* – */
        {
            bare.negative = !bare.negative;
            at += 2;
        }
        else
            bare.right = false;
        ++at;
    }
    if (bare.digits.empty () ||
        !std::any_of (bare.digits.begin (), bare.digits.end (), is_digit))
        bare.right = false;
    return bare;
}

/* Which of ',' and '.' the amounts of a column have before their
 * hundredths; ',' where they do not say, as Swedish amounts are written. */
char
decimal_of (const std::vector<const Cell*>& cells)
{
    int comma {0}, point {0};
    for (auto cell : cells)
    {
        if (cell->number)
            continue;
        auto bare {bare_amount (cell->text)};
        if (!bare.right)
            continue;
        auto last {bare.digits.find_last_of (",.")};
        if (last == std::string::npos)
            continue;
        auto after {bare.digits.size () - last - 1};
        if (after == 1 || after == 2)
            ++(bare.digits[last] == ',' ? comma : point);
    }
    return point > comma ? '.' : ',';
}

/* An amount in hundredths. @a rounded is set if the cell has more than
 * hundredths in it. */
std::optional<int64_t>
parse_amount (const Cell& cell, char decimal, bool& rounded)
{
    if (cell.number)
    {
        auto text {squeezed (cell.text)};
        double value {0};
        auto [end, error] {std::from_chars (text.data (),
                                            text.data () + text.size (),
                                            value)};
        if (error != std::errc {} || end != text.data () + text.size () ||
            !std::isfinite (value) ||
            std::fabs (value) * 100 > static_cast<double> (MOST_AMOUNT))
            return std::nullopt;
        auto hundredths {std::llround (value * 100)};
        /* A number that was typed with two decimals is not quite that as a
         * double: 0.1 + 0.2. Only what is far from a hundredth is not one. */
        if (std::fabs (value * 100 - static_cast<double> (hundredths)) > 1e-4)
            rounded = true;
        return hundredths;
    }
    auto bare {bare_amount (cell.text)};
    if (!bare.right)
        return std::nullopt;
    char group {decimal == ',' ? '.' : ','};
    std::string whole, fraction;
    bool after {false};
    for (auto c : bare.digits)
    {
        if (c == group)
        {
            if (after)
                return std::nullopt;
        }
        else if (c == decimal)
        {
            if (after)
                return std::nullopt;
            after = true;
        }
        else
            (after ? fraction : whole) += c;
    }
    if (whole.size () > 13 || (whole.empty () && fraction.empty ()))
        return std::nullopt;
    int64_t value {0};
    for (auto c : whole)
        value = value * 10 + (c - '0');
    value *= 100;
    for (size_t i = 0; i < 2; ++i)
        value += (i < fraction.size () ? fraction[i] - '0' : 0) *
            (i == 0 ? 10 : 1);
    if (fraction.size () > 2)
    {
        if (fraction.find_first_not_of ('0', 2) != std::string::npos)
            rounded = true;
        if (fraction[2] >= '5')
            ++value;
    }
    /* The same limit as for a number: what is read is added up, and the
     * sums must have room. */
    if (value > MOST_AMOUNT)
        return std::nullopt;
    return bare.negative ? -value : value;
}

/* --- Findings ---------------------------------------------------------- */

void
note (File& file, Weight weight, std::string code, int row = 0,
      std::string detail = {})
{
    /* What stops the file is always kept: it is what the answer to whether
     * the file can be read in is made of, and there is at most a handful. */
    if (weight != Weight::STOPS && file.findings.size () >= MOST_FINDINGS)
    {
        ++file.more_findings;
        return;
    }
    file.findings.push_back ({weight, std::move (code), row,
                              cut (std::move (detail), MOST_TEXT)});
}

/* --- Tables as text ---------------------------------------------------- */

/* The fields of the text with a separator, with quotation marks as CSV
 * has them: a field in them may hold the separator, line ends, and a
 * quotation mark written twice. */
Table
split (std::string_view text, char separator, size_t most_rows)
{
    Table table;
    std::vector<Cell> row;
    std::string field;
    bool quoted {false}, any {false};
    int line {1}, began {1};
    auto end_field {[&] {
        if (row.size () < MOST_COLUMNS)
            row.push_back ({cut (squeezed (field), MOST_CELL), false});
        field.clear ();
    }};
    auto end_row {[&] {
        end_field ();
        bool empty {std::all_of (row.begin (), row.end (), [] (const Cell& c)
                                 { return c.text.empty (); })};
        if (!empty && table.rows.size () < most_rows)
        {
            table.rows.push_back (std::move (row));
            table.numbers.push_back (began);
        }
        row.clear ();
        any = false;
    }};
    for (size_t at = 0; at < text.size (); ++at)
    {
        auto c {text[at]};
        if (quoted)
        {
            if (c == '"' && at + 1 < text.size () && text[at + 1] == '"')
            {
                field += '"';
                ++at;
            }
            else if (c == '"')
                quoted = false;
            else
            {
                if (c == '\n')
                    ++line;
                field += c;
            }
            continue;
        }
        if (!any)
        {
            began = line;
            any = true;
        }
        if (c == '"' && squeezed (field).empty ())
        {
            quoted = true;
            field.clear ();
        }
        else if (c == separator)
            end_field ();
        else if (c == '\n')
        {
            end_row ();
            ++line;
        }
        else if (c != '\r')
            field += c;
    }
    if (any)
        end_row ();
    return table;
}

/* The separator that gives the most rows with the same number of fields,
 * more than one. */
char
separator_of (std::string_view text)
{
    /* The beginning is enough to tell, and a file may be large. */
    size_t end {0};
    for (int lines = 0; lines < 60 && end != std::string_view::npos; ++lines)
        end = text.find ('\n', end + 1);
    auto head {text.substr (0, end)};
    char best {';'};
    size_t most {0};
    for (char candidate : {';', '\t', ',', '|'})
    {
        auto table {split (head, candidate, 60)};
        std::map<size_t, size_t> widths;
        for (const auto& row : table.rows)
            ++widths[row.size ()];
        size_t score {0};
        for (auto [width, count] : widths)
            if (width > 1)
                score = std::max (score, count * 1000 + width);
        if (score > most)
        {
            most = score;
            best = candidate;
        }
    }
    return best;
}

/* --- Workbooks --------------------------------------------------------- */

/* "A" is 0, "Z" 25, "AA" 26: the letters of a cell's reference. */
int
column_of (std::string_view reference)
{
    int column {0};
    size_t letters {0};
    for (auto c : reference)
    {
        if (c >= 'A' && c <= 'Z')
            column = column * 26 + (c - 'A' + 1);
        else if (c >= 'a' && c <= 'z')
            column = column * 26 + (c - 'a' + 1);
        else
            break;
        if (++letters > 3)
            return -1;
    }
    return letters == 0 ? -1 : column - 1;
}

/* What went wrong with a workbook, as the code of a finding; empty if
 * nothing did. */
std::string
fault_of (zip::Fault fault)
{
    switch (fault)
    {
    case zip::Fault::TOO_MANY:
    case zip::Fault::TOO_LARGE:
        return "bank.too-large";
    case zip::Fault::UNSUPPORTED:
        return "bank.unsupported";
    default:
        return "bank.damaged";
    }
}

std::string
fault_of (xml::Fault fault)
{
    return fault == xml::Fault::TOO_LARGE ? "bank.too-large" : "bank.damaged";
}

/* The strings that the cells of a workbook refer to by number. */
std::expected<std::vector<std::string>, std::string>
shared_strings (std::string_view part)
{
    std::vector<std::string> strings;
    xml::Reader reader {part};
    std::string current;
    int in_text {0}, in_phonetic {0};
    bool in_item {false};
    for (;;)
        switch (reader.next ())
        {
        case xml::Reader::Event::START:
            if (reader.name () == "si")
            {
                in_item = true;
                current.clear ();
            }
            else if (reader.name () == "rPh")
                ++in_phonetic;
            else if (reader.name () == "t")
                ++in_text;
            break;
        case xml::Reader::Event::TEXT:
            if (in_item && in_text > 0 && in_phonetic == 0 &&
                current.size () < MOST_CELL)
                current += reader.text ();
            break;
        case xml::Reader::Event::END:
            if (reader.name () == "si")
            {
                if (strings.size () >= MOST_STRINGS)
                    return std::unexpected ("bank.too-large");
                strings.push_back (cut (current, MOST_CELL));
                in_item = false;
            }
            else if (reader.name () == "rPh")
                --in_phonetic;
            else if (reader.name () == "t")
                --in_text;
            break;
        case xml::Reader::Event::DONE:
            return strings;
        case xml::Reader::Event::FAULT:
            return std::unexpected (fault_of (reader.fault ()));
        }
}

/* The cells of one sheet. */
std::expected<Table, std::string>
sheet_table (std::string_view part, const std::vector<std::string>& strings)
{
    Table table;
    xml::Reader reader {part};
    std::vector<Cell> row;
    int row_number {0};
    bool in_row {false}, in_cell {false}, in_value {false}, in_inline {false};
    int column {-1};
    std::string type, value;
    for (;;)
        switch (reader.next ())
        {
        case xml::Reader::Event::START:
            if (reader.name () == "row")
            {
                in_row = true;
                row.clear ();
                column = -1;
                auto said {reader.attribute ("r")};
                int number {0};
                if (said)
                    std::from_chars (said->data (),
                                     said->data () + said->size (), number);
                if (number > row_number)
                    row_number = number;
                else if (row_number < std::numeric_limits<int>::max ())
                    ++row_number;
            }
            else if (in_row && reader.name () == "c")
            {
                in_cell = true;
                value.clear ();
                type = reader.attribute ("t").value_or ("n");
                auto said {reader.attribute ("r")};
                int at {said ? column_of (*said) : -1};
                column = at > column ? at : column + 1;
            }
            else if (in_cell && reader.name () == "v")
                in_value = true;
            else if (in_cell && reader.name () == "is")
                in_inline = true;
            break;
        case xml::Reader::Event::TEXT:
            if ((in_value || in_inline) && value.size () < MOST_CELL)
                value += reader.text ();
            break;
        case xml::Reader::Event::END:
            if (reader.name () == "v")
                in_value = false;
            else if (reader.name () == "is")
                in_inline = false;
            else if (reader.name () == "c" && in_cell)
            {
                in_cell = false;
                Cell cell;
                if (type == "s")
                {
                    size_t index {strings.size ()};
                    auto text {squeezed (value)};
                    std::from_chars (text.data (), text.data () + text.size (),
                                     index);
                    if (index < strings.size ())
                        cell.text = squeezed (strings[index]);
                }
                else if (type == "n")
                    cell = {squeezed (value), true};
                else if (type != "e")
                    cell.text = squeezed (value);
                if (!cell.text.empty () && column >= 0 &&
                    static_cast<size_t> (column) < MOST_COLUMNS)
                {
                    if (row.size () <= static_cast<size_t> (column))
                        row.resize (column + 1);
                    row[column] = {cut (std::move (cell.text), MOST_CELL),
                                   cell.number};
                }
            }
            else if (reader.name () == "row" && in_row)
            {
                in_row = false;
                if (!row.empty ())
                {
                    if (table.rows.size () >= MOST_ROWS)
                        return std::unexpected ("bank.too-large");
                    table.rows.push_back (std::move (row));
                    table.numbers.push_back (row_number);
                    row.clear ();
                }
            }
            break;
        case xml::Reader::Event::DONE:
            return table;
        case xml::Reader::Event::FAULT:
            return std::unexpected (fault_of (reader.fault ()));
        }
}

/* The table of the first sheet of a workbook that has anything on it. */
std::expected<Table, std::string>
workbook_table (std::string_view bytes)
{
    auto entries {zip::entries (bytes)};
    if (!entries)
        return std::unexpected (fault_of (entries.error ()));
    const zip::Entry* strings_entry {nullptr};
    std::map<int, const zip::Entry*> sheets;
    bool workbook {false};
    for (const auto& entry : *entries)
    {
        constexpr std::string_view sheet {"xl/worksheets/sheet"};
        if (entry.name == "xl/workbook.xml")
            workbook = true;
        else if (entry.name == "xl/sharedStrings.xml")
            strings_entry = &entry;
        else if (entry.name.starts_with (sheet) &&
                 entry.name.ends_with (".xml"))
        {
            auto digits {std::string_view {entry.name}.substr (
                sheet.size (), entry.name.size () - sheet.size () - 4)};
            int number {0};
            auto [end, error] {std::from_chars (
                digits.data (), digits.data () + digits.size (), number)};
            if (error == std::errc {} && end == digits.data () + digits.size ())
                sheets[number] = &entry;
        }
    }
    if (!workbook || sheets.empty ())
        return std::unexpected ("bank.not-a-statement");

    std::vector<std::string> strings;
    if (strings_entry)
    {
        auto part {zip::unpack (bytes, *strings_entry)};
        if (!part)
            return std::unexpected (fault_of (part.error ()));
        auto read {shared_strings (*part)};
        if (!read)
            return std::unexpected (read.error ());
        strings = std::move (*read);
    }
    Table table;
    for (const auto& [number, entry] : sheets)
    {
        auto part {zip::unpack (bytes, *entry)};
        if (!part)
            return std::unexpected (fault_of (part.error ()));
        auto read {sheet_table (*part, strings)};
        if (!read)
            return std::unexpected (read.error ());
        table = std::move (*read);
        if (!table.rows.empty ())
            break;
    }
    return table;
}

/* --- Which column is which --------------------------------------------- */

const Cell&
cell_at (const std::vector<Cell>& row, int column)
{
    static const Cell none;
    return column >= 0 && static_cast<size_t> (column) < row.size ()
        ? row[column] : none;
}

/* Where a layout keeps the column of a role that has one column. */
int*
place_of (Layout& layout, std::string_view role)
{
    if (role == "date") return &layout.date;
    if (role == "value_date") return &layout.value_date;
    if (role == "counterparty") return &layout.counterparty;
    if (role == "reference") return &layout.reference;
    if (role == "bank_id") return &layout.bank_id;
    if (role == "amount") return &layout.amount;
    if (role == "paid_in") return &layout.paid_in;
    if (role == "paid_out") return &layout.paid_out;
    if (role == "balance") return &layout.balance;
    if (role == "currency") return &layout.currency;
    if (role == "account") return &layout.account;
    if (role == "clearing") return &layout.clearing;
    return nullptr;
}

bool
is_role (std::string_view role)
{
    Layout layout;
    return role == "text" || place_of (layout, role) != nullptr;
}

/* The first column of a role is the one that it gets; the text is all of
 * its columns. */
void
give (Layout& layout, std::string_view role, int column)
{
    if (role == "text")
    {
        if (std::find (layout.text.begin (), layout.text.end (), column) ==
            layout.text.end ())
            layout.text.push_back (column);
    }
    else if (auto place {place_of (layout, role)}; place && *place < 0)
        *place = column;
}

using Headings = std::vector<std::string_view>;

/* What banks and programs call their columns, for a file that is of no
 * known format: the role and its headings, the likeliest first. */
const std::vector<std::pair<std::string_view, Headings>>&
usual_headings ()
{
    static const std::vector<std::pair<std::string_view, Headings>> usual {
        {"date", {"bokföringsdag", "bokföringsdatum", "reskontradatum",
                  "bokf.dag", "bokf.datum", "bokfört", "datum", "dag",
                  "booking date", "date"}},
        {"value_date", {"valutadag", "valutadatum", "räntedag", "value date"}},
        {"amount", {"belopp", "belopp sek", "belopp (sek)", "belopp i sek",
                    "summa", "amount"}},
        {"paid_in", {"insättning", "insättningar", "inbetalning", "kredit",
                     "in", "credit"}},
        {"paid_out", {"uttag", "utbetalning", "debet", "ut", "debit"}},
        {"balance", {"saldo", "bokfört saldo", "behållning", "balance"}},
        {"reference", {"referens", "ocr", "ocr-nummer", "ocr/referens",
                       "betalningsreferens", "referensnummer", "reference"}},
        {"bank_id", {"verifikationsnummer", "transaktions-id",
                     "transaktionsid", "transaction id"}},
        {"counterparty", {"namn", "motpart", "betalare", "betalningsmottagare",
                          "mottagare", "avsändare", "name"}},
        {"currency", {"valuta", "currency"}},
        {"clearing", {"clearingnummer", "clearingnr", "clnr"}},
        {"account", {"kontonummer", "konto", "account"}},
        {"text", {"text", "beskrivning", "meddelande", "rubrik", "transaktion",
                  "transaktionstext", "transaktionstyp", "specifikation",
                  "händelse", "egna anteckningar", "description", "message"}},
    };
    return usual;
}

/* A day that is not the one of the booking, for a file that has no other. */
constexpr std::string_view OTHER_DAYS[] {
    "transaktionsdatum", "transaktionsdag", "köpdatum", "transaction date"};

int
column_named (const std::vector<std::string>& keys, std::string_view heading)
{
    auto at {std::find (keys.begin (), keys.end (), heading)};
    return at == keys.end () ? -1 : static_cast<int> (at - keys.begin ());
}

std::optional<Layout>
from_format (const Format& format, const std::vector<std::string>& keys)
{
    for (const auto& heading : format.headers)
        if (column_named (keys, heading) < 0)
            return std::nullopt;
    Layout layout;
    for (const auto& [role, headings] : format.columns)
        for (const auto& heading : headings)
            if (auto column {column_named (keys, heading)}; column >= 0)
                give (layout, role, column);
    layout.negate = format.negate;
    if (!layout.usable ())
        return std::nullopt;
    return layout;
}

Layout
from_headings (const std::vector<std::string>& keys)
{
    Layout layout;
    std::set<int> taken;
    auto take {[&] (std::string_view role, std::string_view heading) {
        auto column {column_named (keys, heading)};
        if (column < 0 || taken.contains (column))
            return;
        if (role != "text" && *place_of (layout, role) >= 0)
            return;
        give (layout, role, column);
        taken.insert (column);
    }};
    for (const auto& [role, headings] : usual_headings ())
        for (auto heading : headings)
            take (role, heading);
    for (auto heading : OTHER_DAYS)
        take ("date", heading);
    if (layout.date < 0 && layout.value_date >= 0)
        std::swap (layout.date, layout.value_date);
    std::sort (layout.text.begin (), layout.text.end ());
    return layout;
}

std::optional<int64_t>
either_amount (const Cell& cell)
{
    bool rounded {false};
    if (auto amount {parse_amount (cell, ',', rounded)})
        return amount;
    return parse_amount (cell, '.', rounded);
}

/* Whether a cell holds money as banks write it: a number of a workbook, or
 * digits with two of them after a comma or a point. */
bool
is_money (const Cell& cell)
{
    if (cell.number)
        return either_amount (cell).has_value ();
    auto bare {bare_amount (cell.text)};
    if (!bare.right)
        return false;
    auto last {bare.digits.find_last_of (",.")};
    return last != std::string::npos && bare.digits.size () - last == 3;
}

/* The columns of a table without a heading, from what its cells hold. */
Layout
from_content (const Table& table)
{
    Layout layout;
    auto rows {std::min (table.rows.size (), LOOKED_AT)};
    size_t width {0};
    for (size_t i = 0; i < rows; ++i)
        width = std::max (width, table.rows[i].size ());
    struct Seen
    {
        size_t filled {0}, days {0}, money {0}, length {0};
    };
    std::vector<Seen> seen (width);
    for (size_t i = 0; i < rows; ++i)
        for (size_t c = 0; c < table.rows[i].size (); ++c)
        {
            const auto& cell {table.rows[i][c]};
            if (cell.text.empty ())
                continue;
            ++seen[c].filled;
            seen[c].length += cell.text.size ();
            if (parse_date (cell, {}))
                ++seen[c].days;
            else if (is_money (cell))
                ++seen[c].money;
        }
    /* Nearly all that there is, in at least half of the rows: there may be
     * a title above and a sum below. */
    auto mostly {[&] (size_t count, const Seen& column) {
        return column.filled > 0 && column.filled * 2 >= rows &&
            count * 10 >= column.filled * 9;
    }};
    std::vector<int> days, money;
    for (size_t c = 0; c < width; ++c)
        if (mostly (seen[c].days, seen[c]))
            days.push_back (static_cast<int> (c));
        else if (mostly (seen[c].money, seen[c]))
            money.push_back (static_cast<int> (c));

    if (!days.empty ())
        layout.date = days[0];
    if (days.size () > 1)
    {
        /* Of two days, the one that is never the earlier is the day that
         * the bank booked it: a purchase is booked the day it was made or
         * later. */
        bool first_later {false}, second_later {false};
        for (size_t i = 0; i < rows; ++i)
        {
            auto first {parse_date (cell_at (table.rows[i], days[0]), {})};
            auto second {parse_date (cell_at (table.rows[i], days[1]), {})};
            if (first && second && *first != *second)
                (*first > *second ? first_later : second_later) = true;
        }
        layout.value_date = days[1];
        if (second_later && !first_later)
            std::swap (layout.date, layout.value_date);
    }

    /* Of two columns of money, the one that is the sum of the other so far
     * is the balance. */
    std::vector<const Cell*> cells;
    for (size_t i = 0; i < rows; ++i)
        for (auto column : money)
            cells.push_back (&cell_at (table.rows[i], column));
    auto decimal {decimal_of (cells)};
    auto amounts {[&] (int column) {
        std::vector<std::optional<int64_t>> out;
        bool rounded {false};
        for (size_t i = 0; i < rows; ++i)
            out.push_back (parse_amount (cell_at (table.rows[i], column),
                                         decimal, rounded));
        return out;
    }};
    for (auto amount : money)
        for (auto balance : money)
        {
            if (amount == balance || layout.amount >= 0)
                continue;
            auto a {amounts (amount)}, b {amounts (balance)};
            size_t pairs {0}, forward {0}, backward {0};
            for (size_t i = 1; i < rows; ++i)
                if (a[i] && a[i - 1] && b[i] && b[i - 1])
                {
                    ++pairs;
                    forward += *b[i] == *b[i - 1] + *a[i];
                    backward += *b[i - 1] == *b[i] + *a[i - 1];
                }
            if (pairs > 0 && std::max (forward, backward) * 5 >= pairs * 4)
            {
                layout.amount = amount;
                layout.balance = balance;
            }
        }
    if (layout.amount < 0 && !money.empty ())
        layout.amount = money[0];

    /* The text is the column with the most in it, of those that are left. */
    size_t longest {0};
    for (size_t c = 0; c < width; ++c)
    {
        auto column {static_cast<int> (c)};
        if (std::find (days.begin (), days.end (), column) != days.end () ||
            std::find (money.begin (), money.end (), column) != money.end ())
            continue;
        if (seen[c].length > longest)
        {
            longest = seen[c].length;
            layout.text = {column};
        }
    }
    return layout;
}

/* A layout that somebody sent, without what cannot be. */
Layout
checked (Layout layout, size_t rows)
{
    auto column {[] (int& value) {
        if (value < 0 || static_cast<size_t> (value) >= MOST_COLUMNS)
            value = -1;
    }};
    for (auto place : {&layout.date, &layout.value_date, &layout.counterparty,
                       &layout.reference, &layout.bank_id, &layout.amount,
                       &layout.paid_in, &layout.paid_out, &layout.balance,
                       &layout.currency, &layout.account, &layout.clearing})
        column (*place);
    std::erase_if (layout.text, [] (int value) {
        return value < 0 || static_cast<size_t> (value) >= MOST_COLUMNS;
    });
    if (layout.text.size () > MOST_COLUMNS)
        layout.text.resize (MOST_COLUMNS);
    auto last {static_cast<int> (rows)};
    if (layout.header_row < 0 || layout.header_row >= last)
        layout.header_row = -1;
    layout.first_row = std::clamp (layout.first_row, layout.header_row + 1,
                                   std::max (last, layout.header_row + 1));
    if (layout.decimal != ',' && layout.decimal != '.')
        layout.decimal = 0;
    if (layout.date_order != "ymd" && layout.date_order != "dmy" &&
        layout.date_order != "mdy")
        layout.date_order.clear ();
    return layout;
}

/* --- Lines -------------------------------------------------------------- */

bool
is_letter (char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

/* An account as accounts are compared: an IBAN without blanks and in upper
 * case, and of anything else the digits, after those of the clearing number
 * where that is apart. */
std::string
account_name (std::string_view clearing, std::string_view account)
{
    auto text {squeezed (account)};
    std::string out;
    if (text.size () > 2 && is_letter (text[0]) && is_letter (text[1]))
    {
        for (auto c : text)
            if (is_digit (c) || is_letter (c))
                out += c >= 'a' && c <= 'z' ? static_cast<char> (c - 0x20) : c;
        return cut (out, 34);
    }
    for (auto c : clearing)
        if (is_digit (c))
            out += c;
    for (auto c : text)
        if (is_digit (c))
            out += c;
    return cut (out, 34);
}

/* "SEK", or nothing if it is not three letters. */
std::string
currency_name (std::string_view text)
{
    auto name {squeezed (text)};
    if (name.size () != 3 ||
        !std::all_of (name.begin (), name.end (), is_letter))
        return {};
    for (auto& c : name)
        if (c >= 'a' && c <= 'z')
            c = static_cast<char> (c - 0x20);
    return name;
}

/* "-15.50" */
std::string
plain (int64_t hundredths)
{
    auto size {hundredths < 0 ? -static_cast<uint64_t> (hundredths)
                              : static_cast<uint64_t> (hundredths)};
    auto fraction {std::to_string (size % 100)};
    return (hundredths < 0 ? "-" : "") + std::to_string (size / 100) + "." +
        (fraction.size () < 2 ? "0" : "") + fraction;
}

void
append (std::string& to, std::string_view more)
{
    auto text {squeezed (more)};
    if (text.empty ())
        return;
    if (!to.empty ())
        to += ' ';
    to += text;
}

/* A line and what it belongs to, before the lines are put by account. */
struct Raw
{
    Line line;
    std::string account;
    std::string currency;
};

/* The lines of a table whose layout is known. */
std::vector<Raw>
lines_of (File& file, const Table& table)
{
    auto& layout {file.layout};
    auto first {static_cast<size_t> (std::max (layout.first_row, 0))};
    auto looked {std::min (table.rows.size (), first + LOOKED_AT)};
    std::vector<const Cell*> days, amounts;
    for (size_t i = first; i < looked; ++i)
    {
        days.push_back (&cell_at (table.rows[i], layout.date));
        for (auto column : {layout.amount, layout.paid_in, layout.paid_out,
                            layout.balance})
            if (column >= 0)
                amounts.push_back (&cell_at (table.rows[i], column));
    }
    if (layout.decimal == 0)
        layout.decimal = decimal_of (amounts);
    if (layout.date_order.empty ())
        layout.date_order = date_order_of (days);
    if (layout.date_order.empty ())
        layout.date_order = "ymd";

    std::vector<Raw> raws;
    int unread {0};
    file.skipped = static_cast<int> (std::min (first, table.rows.size ()));
    for (size_t i = first; i < table.rows.size (); ++i)
    {
        const auto& row {table.rows[i]};
        auto number {table.numbers[i]};
        auto date {parse_date (cell_at (row, layout.date), layout.date_order)};

        bool rounded {false}, wrong {false};
        std::optional<int64_t> amount;
        auto read {[&] (int column) -> std::optional<int64_t> {
            const auto& cell {cell_at (row, column)};
            if (cell.text.empty ())
                return std::nullopt;
            auto value {parse_amount (cell, layout.decimal, rounded)};
            wrong = wrong || !value;
            return value;
        }};
        if (layout.amount >= 0)
            amount = read (layout.amount);
        if (!amount && !wrong && (layout.paid_in >= 0 || layout.paid_out >= 0))
        {
            auto in {read (layout.paid_in)}, out {read (layout.paid_out)};
            if (!wrong && (in || out))
                amount = in.value_or (0) - std::abs (out.value_or (0));
        }
        if (wrong)
            amount.reset ();

        if (!date && !amount)
        {
            /* A title, a heading that comes again, a sum or nothing. */
            ++file.skipped;
            ++unread;
            continue;
        }
        if (!date || !amount)
        {
            const auto& cell {
                cell_at (row, !date ? layout.date
                              : layout.amount >= 0 ? layout.amount
                              : !cell_at (row, layout.paid_in).text.empty ()
                              ? layout.paid_in : layout.paid_out)};
            note (file, Weight::CONFIRM, "bank.row-unreadable", number,
                  cut (cell.text, 80));
            continue;
        }
        if (rounded)
            note (file, Weight::CONFIRM, "bank.amount-rounded", number);

        Raw raw;
        auto& line {raw.line};
        line.date = *date;
        line.value_date = parse_date (cell_at (row, layout.value_date),
                                      layout.date_order);
        line.amount = layout.negate ? -*amount : *amount;
        for (auto column : layout.text)
            append (line.text, cell_at (row, column).text);
        line.text = cut (std::move (line.text), MOST_TEXT);
        line.reference = cut (cell_at (row, layout.reference).text, 200);
        line.counterparty = cut (cell_at (row, layout.counterparty).text, 200);
        line.bank_id = cut (cell_at (row, layout.bank_id).text, 200);
        if (const auto& cell {cell_at (row, layout.balance)};
            !cell.text.empty ())
        {
            bool ignored {false};
            line.balance = parse_amount (cell, layout.decimal, ignored);
        }
        line.row = number;
        raw.account = account_name (cell_at (row, layout.clearing).text,
                                    cell_at (row, layout.account).text);
        raw.currency = currency_name (cell_at (row, layout.currency).text);
        raws.push_back (std::move (raw));
    }
    if (unread > 0)
        note (file, Weight::REMARK, "bank.rows-skipped", 0,
              std::to_string (unread));
    return raws;
}

/* The lines of an account as they are in the file, put with the oldest
 * first; what the balances say is looked at on the way. */
void
put_in_order (File& file, Statement& statement)
{
    auto& lines {statement.lines};
    if (lines.empty ())
        return;
    /* The balance after each line says which way the file goes, also within
     * a day; where there is none, the days do. */
    size_t pairs {0}, forward {0}, backward {0};
    bool rising {false}, falling {false};
    for (size_t i = 1; i < lines.size (); ++i)
    {
        const auto& before {lines[i - 1]};
        const auto& after {lines[i]};
        rising = rising || after.date > before.date;
        falling = falling || after.date < before.date;
        if (!before.balance || !after.balance)
            continue;
        ++pairs;
        forward += *after.balance == *before.balance + after.amount;
        backward += *before.balance == *after.balance + before.amount;
    }
    bool newest_first {pairs > 0 && forward != backward ? backward > forward
                                                         : falling && !rising};
    if (newest_first)
        std::reverse (lines.begin (), lines.end ());

    int said {0};
    for (size_t i = 1; i < lines.size (); ++i)
    {
        const auto& before {lines[i - 1]};
        const auto& after {lines[i]};
        if (!before.balance || !after.balance)
            continue;
        auto difference {*after.balance - *before.balance - after.amount};
        if (difference != 0 && said++ < 20)
            note (file, Weight::CONFIRM, "bank.balance-broken", after.row,
                  plain (difference));
    }
    if (lines.front ().balance)
        statement.opening = *lines.front ().balance - lines.front ().amount;
    if (lines.back ().balance)
        statement.closing = lines.back ().balance;

    auto by_day {[] (const Line& a, const Line& b) { return a.date < b.date; }};
    if (!std::is_sorted (lines.begin (), lines.end (), by_day))
    {
        note (file, Weight::REMARK, "bank.dates-out-of-order");
        std::stable_sort (lines.begin (), lines.end (), by_day);
    }
    statement.from = lines.front ().date;
    statement.to = lines.back ().date;
}

void
read_table (File& file, Table&& table, const Options& options)
{
    file.rows = static_cast<int> (table.rows.size ());
    size_t width {0};
    for (const auto& row : table.rows)
        width = std::max (width, row.size ());
    for (size_t i = 0; i < std::min (table.rows.size (), PREVIEW_ROWS); ++i)
    {
        std::vector<Cell> row;
        for (const auto& cell : table.rows[i])
            row.push_back ({cut (cell.text, PREVIEW_CELL), cell.number});
        file.preview.rows.push_back (std::move (row));
        file.preview.numbers.push_back (table.numbers[i]);
    }
    if (width < 2)
    {
        note (file, Weight::STOPS, "bank.not-a-statement");
        return;
    }

    if (options.layout)
    {
        file.layout = checked (*options.layout, table.rows.size ());
        file.format = "layout";
    }
    else
    {
        std::vector<std::vector<std::string>> keys;
        for (size_t i = 0; i < std::min (table.rows.size (), HEADING_WITHIN);
             ++i)
        {
            keys.emplace_back ();
            for (const auto& cell : table.rows[i])
                keys.back ().push_back (heading_key (cell.text));
        }
        auto found {[&] (const Layout& layout, size_t row) {
            file.layout = layout;
            file.layout.header_row = static_cast<int> (row);
            file.layout.first_row = static_cast<int> (row) + 1;
        }};
        if (options.formats)
            for (size_t row = 0; row < keys.size () && file.format.empty ();
                 ++row)
                for (const auto& format : *options.formats)
                    if (auto layout {from_format (format, keys[row])})
                    {
                        found (*layout, row);
                        file.format = format.id;
                        file.bank = format.bank;
                        if (!format.verified)
                            note (file, Weight::REMARK, "bank.format-untried",
                                  0, format.id);
                        break;
                    }
        for (size_t row = 0; row < keys.size () && file.format.empty (); ++row)
            if (auto layout {from_headings (keys[row])}; layout.usable ())
            {
                found (layout, row);
                file.format = "headings";
            }
        if (file.format.empty ())
        {
            file.layout = from_content (table);
            if (file.layout.usable ())
            {
                file.format = "content";
                note (file, Weight::CONFIRM, "bank.layout-guessed");
            }
        }
    }
    if (!file.layout.usable ())
    {
        note (file, Weight::STOPS, "bank.layout-unknown");
        return;
    }

    for (auto& raw : lines_of (file, table))
    {
        auto at {std::find_if (
            file.statements.begin (), file.statements.end (),
            [&] (const Statement& statement) {
                return statement.account == raw.account &&
                    statement.currency == raw.currency;
            })};
        if (at == file.statements.end ())
        {
            file.statements.emplace_back ();
            at = file.statements.end () - 1;
            at->account = raw.account;
            at->currency = raw.currency;
        }
        at->lines.push_back (std::move (raw.line));
    }
    if (file.statements.size () > 1)
        note (file, Weight::REMARK, "bank.several-accounts", 0,
              std::to_string (file.statements.size ()));
    for (auto& statement : file.statements)
        put_in_order (file, statement);
}

/* --- ISO 20022 --------------------------------------------------------- */

/* The day of "2026-03-31", "2026-03-31T12:00:00" and "2026-03-31+02:00". */
std::optional<Date>
iso_day (std::string_view text)
{
    Cell cell {std::string {text.substr (0, 10)}, false};
    return parse_date (cell, "ymd");
}

std::optional<Date>
day_in (const xml::Node& node, std::string_view name)
{
    auto holder {node.child (name)};
    if (!holder)
        return std::nullopt;
    auto day {iso_day (holder->text_at ({"Dt"}))};
    return day ? day : iso_day (holder->text_at ({"DtTm"}));
}

/* The IBAN, or else the other name, of what has an <Id> for an account. */
std::string
account_in (const xml::Node* holder)
{
    auto id {holder ? holder->child ("Id") : nullptr};
    if (!id)
        return {};
    auto iban {id->text_at ({"IBAN"})};
    return account_name ({}, !iban.empty () ? iban
                                            : id->text_at ({"Othr", "Id"}));
}

/* A part of an entry: one payment of those that the bank booked as a sum. */
Part
part_of (const xml::Node& details, bool entry_out, std::string_view currency)
{
    Part part;
    bool out {details.child ("CdtDbtInd")
              ? details.text_at ({"CdtDbtInd"}) == "DBIT" : entry_out};
    auto sum {details.child ("Amt")};
    if (!sum)
        sum = details.at ({"AmtDtls", "TxAmt", "Amt"});
    if (sum && (currency.empty () || sum->attribute ("Ccy").empty () ||
                sum->attribute ("Ccy") == currency))
    {
        bool rounded {false};
        if (auto amount {parse_amount (Cell {sum->text, false}, '.', rounded)})
            part.amount = out ? -*amount : *amount;
    }
    /* What the payment is for: a reference that follows a rule, the number
     * of a document, and what was written freely. */
    for (auto remittance : details.all ("RmtInf"))
    {
        for (auto structured : remittance->all ("Strd"))
        {
            auto reference {structured->text_at ({"CdtrRefInf", "Ref"})};
            if (reference.empty ())
                reference = structured->text_at ({"RfrdDocInf", "Nb"});
            append (part.reference, reference);
            for (auto more : structured->all ("AddtlRmtInf"))
                append (part.text, more->text);
        }
        for (auto free : remittance->all ("Ustrd"))
            append (part.text, free->text);
    }
    if (part.text.empty ())
        append (part.text, details.text_at ({"AddtlTxInf"}));
    if (part.reference.empty ())
        if (auto own {details.text_at ({"Refs", "EndToEndId"})};
            !own.empty () && own != "NOTPROVIDED")
            append (part.reference, own);
    if (auto parties {details.child ("RltdPties")})
    {
        /* Who paid what came in, and who was paid what went out. */
        auto party {parties->child (out ? "Cdtr" : "Dbtr")};
        if (party)
        {
            auto name {party->text_at ({"Nm"})};
            append (part.counterparty,
                    !name.empty () ? name : party->text_at ({"Pty", "Nm"}));
        }
        part.counterparty_account =
            account_in (parties->child (out ? "CdtrAcct" : "DbtrAcct"));
    }
    append (part.bank_id, details.text_at ({"Refs", "AcctSvcrRef"}));
    if (part.bank_id.empty ())
        append (part.bank_id, details.text_at ({"Refs", "TxId"}));
    part.reference = cut (std::move (part.reference), 200);
    part.text = cut (std::move (part.text), MOST_TEXT);
    part.counterparty = cut (std::move (part.counterparty), 200);
    part.bank_id = cut (std::move (part.bank_id), 200);
    return part;
}

constexpr size_t MOST_PARTS {2000};

/* One statement, report or notification of a message. @a number counts
 * the entries of the file. */
void
read_report (File& file, const xml::Node& report, int& number)
{
    Statement statement;
    statement.id = cut (squeezed (report.text_at ({"Id"})), 100);
    statement.account = account_in (report.child ("Acct"));
    statement.currency = currency_name (report.text_at ({"Acct", "Ccy"}));
    if (auto period {report.child ("FrToDt")})
    {
        statement.from = iso_day (period->text_at ({"FrDtTm"}));
        statement.to = iso_day (period->text_at ({"ToDtTm"}));
    }
    auto in_currency {[&] (const xml::Node& sum) {
        auto currency {currency_name (sum.attribute ("Ccy"))};
        if (statement.currency.empty ())
            statement.currency = currency;
        return currency.empty () || currency == statement.currency;
    }};
    for (auto balance : report.all ("Bal"))
    {
        auto sum {balance->child ("Amt")};
        if (!sum || !in_currency (*sum))
            continue;
        bool rounded {false};
        auto amount {parse_amount (Cell {sum->text, false}, '.', rounded)};
        if (!amount)
            continue;
        if (balance->text_at ({"CdtDbtInd"}) == "DBIT")
            amount = -*amount;
        auto code {balance->text_at ({"Tp", "CdOrPrtry", "Cd"})};
        /* The booked balance at the beginning and at the end; a statement
         * of several pages has the others between them. */
        if (code == "OPBD" || (code == "PRCD" && !statement.opening))
            statement.opening = amount;
        else if (code == "CLBD")
            statement.closing = amount;
    }

    bool all_read {true};
    for (auto entry : report.all ("Ntry"))
    {
        ++number;
        ++file.rows;
        /* <Sts>BOOK</Sts> in the older versions, <Sts><Cd>BOOK</Cd></Sts> in
         * the newer ones. Only what is booked is on the account. */
        if (auto status {entry->child ("Sts")})
        {
            auto state {!status->text.empty () ? std::string_view {status->text}
                                               : status->text_at ({"Cd"})};
            if (!state.empty () && state != "BOOK")
            {
                ++file.skipped;
                note (file, Weight::REMARK, "bank.entry-not-booked", number,
                      std::string {state});
                continue;
            }
        }
        auto sum {entry->child ("Amt")};
        bool rounded {false};
        auto amount {sum ? parse_amount (Cell {sum->text, false}, '.', rounded)
                         : std::nullopt};
        auto date {day_in (*entry, "BookgDt")};
        auto value_date {day_in (*entry, "ValDt")};
        if (!date)
            date = value_date;
        if (!amount || !date)
        {
            all_read = false;
            note (file, Weight::CONFIRM, "bank.row-unreadable", number,
                  cut (std::string {!amount && sum ? sum->text : ""}, 80));
            continue;
        }
        if (!in_currency (*sum))
        {
            all_read = false;
            note (file, Weight::CONFIRM, "bank.amount-in-other-currency",
                  number, std::string {sum->attribute ("Ccy")});
            continue;
        }
        if (rounded)
            note (file, Weight::CONFIRM, "bank.amount-rounded", number);

        /* A reversal is an entry like any other: the indicator says which
         * way the money went, also for what takes an earlier entry back. */
        bool out {entry->text_at ({"CdtDbtInd"}) == "DBIT"};
        Line line;
        line.date = *date;
        line.value_date = value_date;
        line.amount = out ? -*amount : *amount;
        line.row = number;
        append (line.text, entry->text_at ({"AddtlNtryInf"}));
        append (line.bank_id, entry->text_at ({"AcctSvcrRef"}));

        std::vector<Part> parts;
        for (auto batch : entry->all ("NtryDtls"))
            for (auto details : batch->all ("TxDtls"))
                if (parts.size () < MOST_PARTS)
                    parts.push_back (part_of (*details, out,
                                              statement.currency));
        if (parts.size () == 1)
        {
            auto& part {parts.front ()};
            line.reference = std::move (part.reference);
            line.counterparty = std::move (part.counterparty);
            line.counterparty_account = std::move (part.counterparty_account);
            if (part.text != line.text)
                append (line.text, part.text);
            if (line.bank_id.empty ())
                line.bank_id = std::move (part.bank_id);
        }
        else if (!parts.empty ())
        {
            int64_t together {0};
            for (const auto& part : parts)
                together = added (together, part.amount);
            if (together != line.amount)
                note (file, Weight::REMARK, "bank.parts-differ", number,
                      plain (together - line.amount));
            line.parts = std::move (parts);
        }
        if (line.bank_id.empty ())
            append (line.bank_id, entry->text_at ({"NtryRef"}));
        line.text = cut (std::move (line.text), MOST_TEXT);
        line.bank_id = cut (std::move (line.bank_id), 200);
        statement.lines.push_back (std::move (line));
    }

    auto& lines {statement.lines};
    std::stable_sort (lines.begin (), lines.end (),
                      [] (const Line& a, const Line& b)
                      { return a.date < b.date; });
    if (statement.opening && statement.closing && all_read)
    {
        auto difference {added (*statement.closing, -*statement.opening)};
        for (const auto& line : lines)
            difference = added (difference, -line.amount);
        if (difference != 0)
            note (file, Weight::CONFIRM, "bank.balance-broken", 0,
                  plain (difference));
    }
    if (!lines.empty ())
    {
        if (!statement.from)
            statement.from = lines.front ().date;
        if (!statement.to)
            statement.to = lines.back ().date;
    }
    if (!lines.empty () || statement.opening || statement.closing)
        file.statements.push_back (std::move (statement));
}

/* Whether the document is one of the three messages that a bank tells of
 * an account with; if so, what is in it. */
bool
read_camt (File& file, const xml::Node& root)
{
    static constexpr struct
    {
        std::string_view message, report, format;
    } MESSAGES[] {
        {"BkToCstmrStmt", "Stmt", "camt.053"},
        {"BkToCstmrAcctRpt", "Rpt", "camt.052"},
        {"BkToCstmrDbtCdtNtfctn", "Ntfctn", "camt.054"},
    };
    if (root.name != "Document")
        return false;
    for (const auto& kind : MESSAGES)
        if (auto message {root.child (kind.message)})
        {
            file.kind = Kind::CAMT;
            file.format = kind.format;
            int number {0};
            for (auto report : message->all (kind.report))
                read_report (file, *report, number);
            return true;
        }
    return false;
}

const boost::json::string*
string_in (const boost::json::object& object, const char* name)
{
    auto value = object.if_contains (name);
    return value ? value->if_string () : nullptr;
}

std::string
text_of (const boost::json::string& string)
{
    return {string.data (), string.size ()};
}

} // namespace

/* --- What the header declares ------------------------------------------ */

const char*
kind_name (Kind kind)
{
    switch (kind)
    {
    case Kind::TABLE: return "table";
    case Kind::WORKBOOK: return "workbook";
    case Kind::CAMT: return "camt";
    default: return "unknown";
    }
}

bool
Layout::usable () const
{
    return date >= 0 && (amount >= 0 || paid_in >= 0 || paid_out >= 0);
}

bool
File::stopped () const
{
    return std::any_of (findings.begin (), findings.end (),
                        [] (const Finding& finding)
                        { return finding.weight == Weight::STOPS; });
}

int
File::lines () const
{
    size_t count {0};
    for (const auto& statement : statements)
        count += statement.lines.size ();
    return static_cast<int> (count);
}

std::string
format_amount (int64_t hundredths)
{
    return plain (hundredths);
}

std::string
format_date (const Date& date)
{
    auto two {[] (unsigned value) {
        return (value < 10 ? "0" : "") + std::to_string (value);
    }};
    return std::to_string (static_cast<int> (date.year ())) + "-" +
        two (static_cast<unsigned> (date.month ())) + "-" +
        two (static_cast<unsigned> (date.day ()));
}

std::string
heading_key (std::string_view heading)
{
    auto key {lower (squeezed (heading))};
    std::erase (key, '"');
    while (!key.empty () && (key.back () == ':' || key.back () == ' '))
        key.pop_back ();
    return key;
}

std::expected<std::vector<Format>, std::string>
formats_from_json (std::string_view text)
{
    namespace json = boost::json;
    boost::system::error_code failure;
    auto document = json::parse (text, failure);
    if (failure)
        return std::unexpected ("it is not JSON: " + failure.message ());
    auto root = document.if_object ();
    auto version = root ? root->if_contains ("format") : nullptr;
    if (!version || !version->is_int64 () || version->as_int64 () != 1)
        return std::unexpected ("its \"format\" is not 1");
    auto list = root->if_contains ("formats");
    if (!list || !list->is_array ())
        return std::unexpected ("it has no \"formats\"");

    std::vector<Format> formats;
    for (const auto& item : list->as_array ())
    {
        auto object = item.if_object ();
        auto id = object ? string_in (*object, "id") : nullptr;
        if (!id || id->empty ())
            return std::unexpected ("a format has no \"id\"");
        Format format;
        format.id = text_of (*id);
        auto wrong {[&] (std::string_view what) {
            return std::unexpected ("the format " + format.id + " " +
                                    std::string {what});
        }};
        if (auto bank = string_in (*object, "bank"))
            format.bank = text_of (*bank);
        for (auto [name, place] : {std::pair {"verified", &format.verified},
                                   std::pair {"negate", &format.negate}})
            if (auto value = object->if_contains (name))
            {
                if (!value->is_bool ())
                    return wrong ("has a \"" + std::string {name} +
                                  "\" that is not true or false");
                *place = value->as_bool ();
            }
        auto headers = object->if_contains ("headers");
        if (!headers || !headers->is_array () || headers->as_array ().empty ())
            return wrong ("has no \"headers\"");
        for (const auto& heading : headers->as_array ())
        {
            if (!heading.is_string ())
                return wrong ("has a heading that is not a string");
            format.headers.push_back (
                heading_key (text_of (heading.as_string ())));
        }
        auto columns = object->if_contains ("columns");
        if (!columns || !columns->is_object ())
            return wrong ("has no \"columns\"");
        for (const auto& column : columns->as_object ())
        {
            std::string role (column.key ().data (), column.key ().size ());
            if (!is_role (role))
                return wrong ("has the unknown role " + role);
            std::vector<std::string> headings;
            if (auto one = column.value ().if_string ())
                headings.push_back (heading_key (text_of (*one)));
            else if (auto several = column.value ().if_array ())
                for (const auto& heading : *several)
                {
                    if (!heading.is_string ())
                        return wrong ("has a heading that is not a string");
                    headings.push_back (
                        heading_key (text_of (heading.as_string ())));
                }
            else
                return wrong ("has a role without headings");
            format.columns.emplace_back (std::move (role),
                                         std::move (headings));
        }
        formats.push_back (std::move (format));
    }
    return formats;
}

File
read (std::string_view bytes, const Options& options)
{
    using namespace std::string_view_literals;
    File file;
    auto stop {[&] (std::string code) {
        note (file, Weight::STOPS, std::move (code));
    }};
    if (bytes.size () > MOST_BYTES)
        stop ("bank.too-large");
    else if (zip::is_zip (bytes))
    {
        file.kind = Kind::WORKBOOK;
        if (auto table {workbook_table (bytes)})
            read_table (file, std::move (*table), options);
        else
            stop (table.error ());
    }
    else if (bytes.starts_with ("%PDF"sv))
        stop ("bank.is-pdf");
    else if (bytes.starts_with ("\xd0\xcf\x11\xe0"sv))
        stop ("bank.old-workbook");
    else if (xml::is_xml (bytes))
    {
        auto root {xml::parse (bytes)};
        if (!root)
            stop (root.error () == xml::Fault::DECLARATION
                  ? "bank.unsupported" : fault_of (root.error ()));
        else if (!read_camt (file, *root))
            stop ("bank.not-a-statement");
    }
    else
    {
        auto text {as_utf8 (bytes, file.encoding)};
        if (text.find ('\0') != std::string::npos || squeezed (text).empty ())
            stop ("bank.not-a-statement");
        else
        {
            file.kind = Kind::TABLE;
            auto table {split (text, separator_of (text), MOST_ROWS + 1)};
            if (table.rows.size () > MOST_ROWS)
                stop ("bank.too-large");
            else
                read_table (file, std::move (table), options);
        }
    }
    if (!file.stopped () && file.lines () == 0)
        stop ("bank.no-lines");
    return file;
}

} // namespace gcse::bank

