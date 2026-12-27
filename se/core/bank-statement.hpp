// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file bank-statement.hpp
 *  @brief Reads what a bank gives of an account: a table of transactions
 *  as text (CSV, or rows copied out of the internet bank), the same as an
 *  Excel workbook (xlsx), or a statement in ISO 20022 (camt.052, camt.053
 *  and camt.054). Knows nothing of the engine or of a company; what is
 *  made of the lines is for the command layer.
 *  Design: docs/design/17-bank-import.md.
 */

#ifndef GCSE_BANK_STATEMENT_HPP
#define GCSE_BANK_STATEMENT_HPP

#include <chrono>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gcse::bank
{

using Date = std::chrono::year_month_day;

/** The sum of two amounts. Amounts come from files, and a sum of them that
 *  no number has room for stays at the largest there is, with its sign, and
 *  is never something else. */
inline int64_t
added (int64_t sum, int64_t amount)
{
    int64_t result {0};
    if (__builtin_add_overflow (sum, amount, &result))
        return amount > 0 ? std::numeric_limits<int64_t>::max ()
                          : -std::numeric_limits<int64_t>::max ();
    return result == std::numeric_limits<int64_t>::min ()
        ? -std::numeric_limits<int64_t>::max () : result;
}

/** How much something found in a file matters. */
enum class Weight
{
    STOPS,    ///< The file cannot be read in as it is.
    CONFIRM,  ///< Somebody has to say that it is right all the same.
    REMARK,   ///< Good to know.
};

/** Something found in a file: a code that a client has a text for, the row
 *  it was found on (0 for the file as a whole; for a table the row of the
 *  file, counted from 1, and for a camt file the number of the entry), and
 *  what it is about. */
struct Finding
{
    Weight weight;
    std::string code;
    int row;
    std::string detail;
    bool operator== (const Finding&) const = default;
};

enum class Kind
{
    UNKNOWN,
    TABLE,     ///< Text in rows and columns: CSV, or rows that were pasted.
    WORKBOOK,  ///< xlsx.
    CAMT,      ///< ISO 20022 bank-to-customer cash management.
};

/** "table", "workbook", "camt" or "unknown". */
const char* kind_name (Kind kind);

/** One cell of a table. A workbook says which cells are numbers; those are
 *  written with a decimal point whatever the bank's language is. */
struct Cell
{
    std::string text;
    bool number {false};
    bool operator== (const Cell&) const = default;
};

struct Table
{
    std::vector<std::vector<Cell>> rows;
    /** The row of the file that each row here is, counted from 1. */
    std::vector<int> numbers;
};

/** Which column of a table holds what, counted from 0; -1 where there is
 *  none. This is what a known format gives, what is worked out from an
 *  unknown one, and what somebody can correct and send back. */
struct Layout
{
    int header_row {-1};  ///< Index in the table; -1 if there is no heading.
    int first_row {0};    ///< Index of the first row with a transaction.
    int date {-1};        ///< The day the bank booked it.
    int value_date {-1};
    std::vector<int> text;   ///< Joined, in this order.
    int counterparty {-1};   ///< Who paid or was paid.
    int reference {-1};      ///< OCR number or other reference.
    int bank_id {-1};        ///< The bank's own name for the line.
    int amount {-1};         ///< With sign: in above zero, out below.
    int paid_in {-1};        ///< Where in and out have a column each.
    int paid_out {-1};
    int balance {-1};        ///< The balance after the line.
    int currency {-1};
    int account {-1};        ///< The account, where a file has several.
    int clearing {-1};       ///< Its clearing number, where that is apart.
    char decimal {0};        ///< ',' or '.'; 0 to tell from the amounts.
    /** "ymd", "dmy" or "mdy"; empty to tell from the dates. */
    std::string date_order;
    bool negate {false};     ///< The file has payments out above zero.

    /** Whether there is a day and an amount to read. */
    bool usable () const;
    bool operator== (const Layout&) const = default;
};

/** A format that is known by the headings of its table: se/data/bank. */
struct Format
{
    std::string id;       ///< "nordea-csv".
    std::string bank;     ///< "Nordea".
    /** Whether a file from the bank itself has been read with it; false
     *  when it was written from descriptions by others. */
    bool verified {false};
    /** Headings that all have to be there, as heading_key() gives them. */
    std::vector<std::string> headers;
    /** Role ("date", "text", ...) and the headings that fill it. */
    std::vector<std::pair<std::string, std::vector<std::string>>> columns;
    bool negate {false};
};

/** The formats of a data file. The error is a sentence for a log. */
std::expected<std::vector<Format>, std::string>
formats_from_json (std::string_view text);

/** A heading as formats are matched on it: lower case, blanks collapsed,
 *  without quotation marks or a colon at the end. */
std::string heading_key (std::string_view heading);

/** A part of a line, where the bank says what a sum was made up of. */
struct Part
{
    int64_t amount {0};
    std::string reference;
    std::string text;
    std::string counterparty;
    std::string counterparty_account;
    std::string bank_id;
    bool operator== (const Part&) const = default;
};

/** One line of a statement. Amounts are in hundredths, money in above zero
 *  and money out below. */
struct Line
{
    Date date;
    std::optional<Date> value_date;
    int64_t amount {0};
    std::string text;
    std::string reference;
    std::string counterparty;
    std::string counterparty_account;
    std::string bank_id;
    std::optional<int64_t> balance;
    std::vector<Part> parts;
    int row {0};          ///< As for Finding.
};

/** The lines of one account, the oldest first and within a day in the
 *  order that the bank has them. */
struct Statement
{
    std::string account;   ///< IBAN, or digits only; empty if not said.
    std::string currency;  ///< Empty if not said.
    std::string id;        ///< The bank's name for the statement, if any.
    std::optional<Date> from, to;
    std::optional<int64_t> opening, closing;
    std::vector<Line> lines;
};

struct File
{
    Kind kind {Kind::UNKNOWN};
    /** The id of the Format, "camt.053" and the like, "headings" when the
     *  columns were told from headings that are not of a known format,
     *  "content" when from what the cells hold, and "layout" when somebody
     *  said which they are. */
    std::string format;
    std::string bank;       ///< Of a known format.
    std::string encoding;   ///< "utf-8", "windows-1252", "utf-16"; of a table.
    std::vector<Statement> statements;
    /** The first rows of a table, for somebody to say which column is
     *  which, and the layout that was used or would be. */
    Table preview;
    Layout layout;
    int rows {0};           ///< Rows of the table, or entries of a camt file.
    int skipped {0};        ///< Of them, those that hold no transaction.
    std::vector<Finding> findings;
    int more_findings {0};  ///< Findings beyond those that are listed.

    bool stopped () const;
    int lines () const;
};

struct Options
{
    /** The columns, when somebody has said which they are. */
    std::optional<Layout> layout;
    const std::vector<Format>* formats {nullptr};
};

/** Read a file. One that is none of the kinds has "bank.not-a-statement"
 *  as its only finding. */
File read (std::string_view bytes, const Options& options = {});

/** "2026-03-31" */
std::string format_date (const Date& date);
/** An amount in hundredths as a finding says it: "-15.50". */
std::string format_amount (int64_t hundredths);

} // namespace gcse::bank

#endif // GCSE_BANK_STATEMENT_HPP
