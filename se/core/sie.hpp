// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file sie.hpp
 *  @brief Reads SIE files of type 1 to 4, according to "SIE filformat"
 *  edition 4C (2025-08-06), and what programs write that is not quite
 *  according to it; and writes them, as the edition says and no other way.
 *  Knows nothing of the engine or of a company; what is made of a file, and
 *  what a file is made of, is for gcse-core.cpp.
 *  Design: docs/design/14-sie-import.md and 20-sie-export.md.
 */

#ifndef GCSE_SIE_HPP
#define GCSE_SIE_HPP

#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace gcse::sie
{

using Date = std::chrono::year_month_day;

/** The character sets that SIE files are found in. The specification
 *  knows the first one only. */
enum class Encoding
{
    CP437,
    UTF_8,
    WINDOWS_1252,
};

/** "cp437", "utf-8" or "windows-1252". */
const char* encoding_name (Encoding encoding);
std::optional<Encoding> parse_encoding (std::string_view name);

/** What the bytes look to be written in: valid UTF-8 beyond ASCII is
 *  UTF-8, and otherwise the Swedish letters decide, by which of the other
 *  two has more of them. */
Encoding guess_encoding (std::string_view bytes);
/** The bytes as UTF-8, read in a character set. What cannot be a character
 *  becomes U+FFFD. */
std::string decode (std::string_view bytes, Encoding encoding);
/** Whether guess_encoding() is sure: there is nothing beyond ASCII, the text
 *  is UTF-8, or the Swedish letters are only those of one of the others. */
bool encoding_is_certain (std::string_view bytes);

/** How much something found in a file matters. */
enum class Weight
{
    STOPS,    ///< The file cannot be read in as it is.
    CONFIRM,  ///< Somebody has to say that it is right all the same.
    REMARK,   ///< Good to know.
};

/** Something found in a file: a code that a client has a text for, the line
 *  it was found on (0 for the file as a whole), and what it is about, such
 *  as a label or a field. */
struct Finding
{
    Weight weight;
    std::string code;
    int line;
    std::string detail;
    bool operator== (const Finding&) const = default;
};

/** How many findings there were of a code and weight, also of those that
 *  are not listed. */
using FindingCounts = std::map<std::pair<std::string, Weight>, int>;

/** What a file has that is not read in, and how much of it. */
enum class Unread
{
    BUDGET,          ///< #PBUDGET.
    OBJECT_BALANCES, ///< #OIB and #OUB.
    OBJECT_PERIODS,  ///< #PSALDO for an object.
    QUANTITIES,      ///< Quantities on the rows of vouchers.
    RECORD,          ///< Some other record, by its label.
};
struct NotRead
{
    Unread what;
    std::string record;           ///< For Unread::RECORD.
    int count;
};

/** One object on a line: cost centre, project and so on. */
struct ObjectRef
{
    std::string dimension;
    std::string code;
    bool operator== (const ObjectRef&) const = default;
};

struct Year
{
    Date start;
    Date end;
};

struct Account
{
    std::string number;
    std::string name;
    char type = 0;                ///< 'T', 'S', 'K' or 'I'; 0 if not said.
    std::vector<std::string> sru; ///< In the order of the file.
    int line = 0;
};

struct Dimension
{
    std::string number;
    std::string name;
    std::string parent;           ///< For #UNDERDIM; empty otherwise.
};

struct Object
{
    std::string dimension;
    std::string code;
    std::string name;
};

/** Amounts are in hundredths, debit above zero and credit below. */
struct Balance
{
    int year;                     ///< 0 is the year of the file, -1 the one before.
    std::string account;
    int64_t amount;
};

struct PeriodBalance
{
    int year;
    std::chrono::year_month period;
    std::string account;
    int64_t amount;               ///< The change in the period.
};

/** #OIB and #OUB: what of an account's balance belongs to an object. */
struct ObjectBalance
{
    int year;
    std::string account;
    ObjectRef object;
    int64_t amount;
    bool operator== (const ObjectBalance&) const = default;
};

/** #PSALDO with an object: what of the change in the period belongs to it. */
struct ObjectPeriod
{
    int year;
    std::chrono::year_month period;
    std::string account;
    ObjectRef object;
    int64_t amount;
    bool operator== (const ObjectPeriod&) const = default;
};

/** #ADRESS: who to ask, and where the company is. */
struct Address
{
    std::string contact;
    std::string street;
    std::string postal;           ///< Postcode and town.
    std::string phone;
    bool operator== (const Address&) const = default;
    bool empty () const
    {
        return contact.empty () && street.empty () && postal.empty () &&
            phone.empty ();
    }
};

struct Row
{
    std::string account;
    std::vector<ObjectRef> objects;
    int64_t amount;
    std::optional<Date> date;     ///< Only if it is not the voucher's.
    std::string text;
    int line;
};

struct Voucher
{
    std::string series;           ///< As in the file; may be empty.
    std::string number;           ///< As in the file; may be empty.
    Date date;
    std::string text;
    std::optional<Date> entered;
    std::string signature;
    std::vector<Row> rows;
    int line;

    /** What the rows come to: 0 in a voucher that is right. */
    int64_t sum () const;
};

/** What is said at the end of the file of what it holds. */
enum class Checksum
{
    NONE,
    RIGHT,
    WRONG,
};

struct File
{
    Encoding encoding = Encoding::CP437;
    bool encoding_certain = true; ///< That of guess_encoding().
    /** Some texts with letters beyond ASCII, for somebody to see whether
     *  they were read as they should. */
    std::vector<std::string> samples;

    bool read_before = false;     ///< #FLAGGA 1.
    std::string program;
    std::string program_version;
    std::optional<Date> written;
    std::string written_by;
    int type = 1;                 ///< 1, 2, 3 or 4; 1 if it is not said.
    std::string company;
    std::string organisation_number;
    std::string company_type;     ///< #FTYP, e.g. "AB" or "E".
    Address address;
    std::string chart_type;       ///< #KPTYP, e.g. "EUBAS97".
    std::string currency = "SEK";
    Checksum checksum = Checksum::NONE;

    std::map<int, Year> years;
    std::vector<Account> accounts;
    std::vector<Dimension> dimensions;
    std::vector<Object> objects;
    std::vector<Balance> opening; ///< #IB.
    std::vector<Balance> closing; ///< #UB.
    std::vector<Balance> results; ///< #RES.
    /** The years that there are such records for, also where all of them are
     *  zero: those are not in the lists. */
    std::set<int> opening_years, closing_years;
    std::optional<Date> covers;   ///< #OMFATTN: the day the balances are from.
    /** #PSALDO for the account as a whole; what is per object is left out,
     *  since it is a part of that. */
    std::vector<PeriodBalance> periods;
    /** What the file says per object. It is kept for the writer and for
     *  whoever wants to look; an import reads none of it in, and says so
     *  (not_read). */
    std::vector<ObjectBalance> object_opening; ///< #OIB.
    std::vector<ObjectBalance> object_closing; ///< #OUB.
    std::vector<ObjectPeriod> object_periods;
    std::vector<Voucher> vouchers;
    /** Rows that were added to (#RTRANS) and removed from (#BTRANS)
     *  vouchers in the other program. They are counted and no more: the
     *  first are there as #TRANS too. */
    int rows_added = 0;
    int rows_removed = 0;

    /** In the order of the file. */
    std::vector<NotRead> not_read;

    std::vector<Finding> findings;
    /** Findings beyond those that are listed. */
    int more_findings = 0;
    FindingCounts counts;         ///< Of all of them.

    bool stopped () const;
    /** Whether the file has balances, and so is of a company's books and
     *  not of vouchers alone from another system (type 4I). */
    bool has_balances () const;
};

/** Whether the bytes begin as a SIE file does. */
bool is_sie (std::string_view bytes);

/** Read a file. One that is not a SIE file has "sie.not-a-sie-file" as its
 *  only finding. */
File read (std::string_view bytes,
           std::optional<Encoding> encoding = std::nullopt);

/** A file as it is written. */
struct Written
{
    std::string bytes;            ///< In codepage 437, lines ended by CR LF.
    /** Characters that codepage 437 lacks and nothing plain stands in for:
     *  they are written as "?". */
    int replaced = 0;
};

/** Write a file of its type (1 to 4), with a checksum (chapter 10). What
 *  the type may not hold (chapter 6) is left out, so that one File can be
 *  written as each type; balances of zero are left out as well (5.17).
 *  Everything else is written as it is given: that the rows of a voucher
 *  come to zero, and that the vouchers of a series are in order, is for
 *  whoever fills in the File. Of the File these are used: type, program,
 *  program_version, written, written_by, company, organisation_number,
 *  company_type, address, chart_type, currency, years, accounts,
 *  dimensions, objects, the balances, covers, periods and vouchers. */
Written write (const File& file);

/** "2026-03-31" */
std::string format_date (const Date& date);
/** "-1234.50" */
std::string format_amount (int64_t hundredths);

} // namespace gcse::sie

#endif // GCSE_SIE_HPP
