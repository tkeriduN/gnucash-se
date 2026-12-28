// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file bank-types.hpp
 *  @brief The accounts that the company has at banks, the statements that
 *  have been read in for them and their lines. How each is written as JSON
 *  is in bank-fields.hpp. Amounts are texts with two decimals, money in
 *  above zero and money out below.
 *
 *  Design: docs/design/17-bank-import.md.
 */

#ifndef GCSE_BANK_TYPES_HPP
#define GCSE_BANK_TYPES_HPP

#include "gcse-core.hpp"
#include "reminder-types.hpp"

#include <optional>
#include <string>
#include <vector>

namespace gcse
{

/** Which column of a table holds what, counted from 1; 0 where there is
 *  none. Rows are those of the table as it is shown, counted from 1. */
struct BankLayout
{
    int header_row = 0;  ///< 0: the table has no heading.
    int first_row = 0;   ///< The first row with a transaction. 0: the first there is.
    int date = 0;
    int value_date = 0;
    std::vector<int> text; ///< Joined, in this order.
    int counterparty = 0;
    int reference = 0;
    int bank_id = 0;
    int amount = 0;   ///< With sign.
    int paid_in = 0;  ///< Where in and out have a column each.
    int paid_out = 0;
    int balance = 0;
    int currency = 0;
    int account = 0;
    int clearing = 0;
    std::string decimal;    ///< "," or "."; empty to tell from the amounts.
    std::string date_order; ///< "ymd", "dmy" or "mdy"; empty to tell from the days.
    bool negate = false;    ///< The table has payments out above zero.
    bool operator== (const BankLayout&) const = default;
};

struct BankAccountContent
{
    std::string name;    ///< "Företagskonto".
    std::string account; ///< The id of the account of the books.
    std::string bank;    ///< "Nordea".
    /** The account's number at the bank: an IBAN, or the clearing number
     *  and the number. Statements are held against it. */
    std::string number;
    bool hidden = false;
    bool operator== (const BankAccountContent&) const = default;
};

struct BankAccount : BankAccountContent
{
    std::string id;
    std::string account_number; ///< "1930",
    std::string account_name;   ///< and what it is called.
    /** What files that were read in have called the account. */
    std::vector<std::string> known_as;
    /** The columns that were pointed out at the last import, if any were. */
    std::optional<BankLayout> layout;
    int statements = 0;
    int lines = 0;
    std::string last_date;    ///< The day of the last line.
    std::string last_balance; ///< The balance after it, if it is known.
    std::string etag;
};

/** What somebody chooses when a statement is read in. */
struct BankChoices
{
    /** The columns of a table. None: those of a known format, of the
     *  headings, of the last import to the account, or of what the cells
     *  hold. */
    std::optional<BankLayout> layout;
};

struct BankFinding
{
    std::string weight; ///< "stops", "confirm" or "remark".
    std::string code;
    int row = 0; ///< 0: the file as a whole.
    std::string detail;
};

struct BankPart
{
    std::string amount;
    std::string reference;
    std::string text;
    std::string counterparty;
    std::string counterparty_account;
    std::string bank_id;
};

/** A line of a statement. */
struct BankLine
{
    std::string id;           ///< That of the statement, "-" and the number.
    std::string statement;    ///< An id,
    int number = 0;           ///< and its place there, from 1.
    std::string bank_account; ///< An id.
    std::string date;
    std::string value_date;
    std::string amount;
    std::string text;
    std::string reference;
    std::string counterparty;
    std::string counterparty_account;
    std::string bank_id;      ///< The bank's own name for the line.
    std::string balance;      ///< After the line, if the bank said or it could be worked out.
    std::vector<BankPart> parts;
    int row = 0;              ///< Where it was in the file.
    /** "todo": nothing has been done with it yet. */
    std::string state = "todo";
};

/** What reading a file in would do. */
struct BankCheck
{
    std::string kind;     ///< "table", "workbook", "camt" or "unknown".
    std::string format;   ///< bank::File::format.
    std::string bank;     ///< Of a known format.
    std::string encoding; ///< Of a table as text.
    std::string account;  ///< What the file calls the account.
    std::string currency;
    std::string from;
    std::string to;
    std::string opening;  ///< Empty: the file does not say.
    std::string closing;
    int rows = 0;         ///< Rows of the table, or entries.
    int skipped = 0;      ///< Of them, without a transaction.
    int lines = 0;        ///< Lines of the account in the file,
    int new_lines = 0;    ///< of which these would be read in
    int known_lines = 0;  ///< and these are there already.
    std::string money_in; ///< What the new lines come to, in
    std::string money_out; ///< and out.
    /** The first of the new lines, at most fifty. */
    std::vector<BankLine> first_lines;
    /** The first rows of a table, and which column is which. */
    std::vector<std::vector<std::string>> preview;
    std::vector<int> preview_rows; ///< The row of the file that each is.
    std::optional<BankLayout> layout;
    std::vector<BankFinding> findings;
    int more_findings = 0;
    bool stopped = false;
    bool to_confirm = false;
    std::string etag; ///< Of the plan: import_statement() is given it.
};

struct BankStatement
{
    std::string id;
    int64_t number = 0;       ///< In the order they were read in.
    std::string bank_account; ///< An id.
    std::string kind;
    std::string format;
    std::string bank_id;      ///< The bank's name for the statement, if any.
    std::string from;
    std::string to;
    std::string opening;
    std::string closing;
    int lines = 0;            ///< That were read in.
    int known_lines = 0;      ///< That were there already.
    std::string file_name;
    std::string sha256;
    std::string document;     ///< The id of the file among the documents.
    Moment made_at;
    std::string made_by;
};

struct BankStatementQuery
{
    std::string bank_account; ///< Empty: of all.
    int limit = 100;
    std::string after;
};

struct BankLineQuery
{
    std::string bank_account; ///< Empty: of all.
    std::string statement;
    std::string from;
    std::string to;
    std::string state;        ///< Empty: all.
    std::string text;         ///< In the text, the counterparty or the reference.
    bool newest_first = false;
    int limit = 100;
    std::string after;
};

} // namespace gcse

#endif // GCSE_BANK_TYPES_HPP
