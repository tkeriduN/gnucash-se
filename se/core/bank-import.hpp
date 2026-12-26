// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file bank-import.hpp
 *  @brief What reading a statement in would do to a bank account that has
 *  lines already: which of the file's lines are new, and what there is to
 *  say about it. Knows nothing of the engine or of a company; the command
 *  layer says what the account has and does what is planned.
 *  Design: docs/design/17-bank-import.md.
 */

#ifndef GCSE_BANK_IMPORT_HPP
#define GCSE_BANK_IMPORT_HPP

#include "bank-statement.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gcse::bank
{

/** What a line is known again by: its day and amount, and the bank's own
 *  name for it or else its text. Lines that are alike have the same key;
 *  how many of them there are tells them apart. */
std::string line_key (const Line& line);
/** The same of a line as it is kept: its day as format_date() writes it. */
std::string line_key (std::string_view date, int64_t amount,
                      std::string_view bank_id, std::string_view text);

/** An account at a bank as two of them are compared: an IBAN in upper case
 *  without blanks, of anything else the digits. */
std::string account_key (std::string_view written);

/** Whether two identifications are of the same account: the same key, or a
 *  Swedish IBAN and the number that it was made from. */
bool same_account (std::string_view one, std::string_view other);

/** What the company has of a bank account. */
struct Known
{
    /** The account's number at the bank as it is registered, and what
     *  files that were read in for it have called it. */
    std::string number;
    std::vector<std::string> known_as;
    /** What the company's other bank accounts are called. */
    std::vector<std::string> others;
    std::string currency;  ///< The company's.
    /** How many lines the account has with a key. */
    std::function<int (const std::string& key)> lines_with;
    /** The periods of the statements that have been read in. */
    struct Period
    {
        Date from, to;
    };
    std::vector<Period> read;
    /** The day of the last line, and the balance after it if a bank has
     *  said one. */
    std::optional<Date> last_date;
    std::optional<int64_t> last_balance;
};

struct Plan
{
    /** The statement of the account, of those in the file: several of the
     *  same account are put together. */
    Statement statement;
    /** Which of its lines are new, counted from 0, and how many were there
     *  already. */
    std::vector<int> fresh;
    int known {0};
    /** What the file calls the account, when that is to be remembered. */
    std::string learn;
    /** Those of the file, and then those of the plan. */
    std::vector<Finding> findings;
    int more_findings {0};

    bool stopped () const;
    bool to_confirm () const;
};

Plan make_plan (const File& file, const Known& known);

} // namespace gcse::bank

#endif // GCSE_BANK_IMPORT_HPP
