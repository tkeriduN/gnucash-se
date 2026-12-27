// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file sru.hpp
 *  @brief The accounts in the income tax return: the rows of INK2R and of
 *  NE with their field codes (SRU codes), how the accounts of a year
 *  become rows, what is checked, and the two files for Skatteverket's
 *  file transfer. Knows nothing of the engine or of a company;
 *  gcse-core.cpp brings the amounts. The forms and the tables from account
 *  to field are data (se/data/sru). Design: docs/design/18-sru.md.
 */

#ifndef GCSE_SRU_HPP
#define GCSE_SRU_HPP

#include "vat.hpp"

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gcse::sru
{

using Date = vat::Date;

/* --- Forms ------------------------------------------------------------ */

/** A field of a form: a row with an amount. */
struct Field
{
    std::string code;        ///< "7201".
    std::string row;         ///< "2.1", "B1": what the form calls it.
    /** "assets", "equity-liabilities", "result", or "year" for the result
     *  of the year, which is worked out. */
    std::string part;
    bool negative;           ///< It takes a negative amount.
    /** What the form prints before it: '+' for income, '-' for a cost,
     *  '*' for nothing. */
    char sign;
    std::string title_sv;
    std::string title_en;
};

/** The fields of a form from a period on. */
struct Form
{
    std::string form;        ///< "INK2R", "NE".
    std::string period;      ///< "2026P4": the first that the fields are for.
    std::string first_day;   ///< The field for the first day of the year.
    std::string last_day;
    /** The result of the year: the field of a profit; that of a loss, or
     *  empty when a loss is a negative profit; and the field of the
     *  balance sheet that holds it until it has been moved. */
    std::string profit;
    std::string loss;
    std::string equity;
    std::vector<Field> fields;   ///< In the order of the form.
    /** Two fields that are one row of the form: income, cost. */
    std::vector<std::pair<std::string, std::string>> pairs;

    const Field* find (std::string_view code) const;
    bool one_row (std::string_view income, std::string_view cost) const;
};

/** A form of a data file. The error is a sentence for a log. */
std::expected<Form, std::string> form_from_json (std::string_view text);

/** "2026P4": the period that a fiscal year ending on the day is of. */
std::string period_of (const Date& last_day);

/** The fields for a year of the period: those of the latest period that
 *  is not later, or else the first that there are of the form. Nothing if
 *  there are none of the form. */
const Form* form_for (std::span<const Form> forms, std::string_view form,
                      std::string_view period);

/* --- From account to field -------------------------------------------- */

/** Which field the accounts of a chart belong to by their numbers. */
struct Table
{
    struct Span
    {
        int first;
        int last;            ///< Inclusive.
        std::string code;    ///< "7201", or "7411/7510".
    };
    /** Accounts that somebody should look at, since the number does not
     *  settle where they belong. */
    struct Review
    {
        std::vector<std::pair<int, int>> accounts;
        std::string why_sv;
        std::string why_en;
    };

    std::string id;          ///< "bas-2026-ink2r".
    std::string form;        ///< "INK2R".
    std::vector<Span> spans;
    std::vector<Review> review;

    /** Empty if the number has none, or is not a number. */
    std::string_view code_of (std::string_view number) const;
    const Review* to_review (std::string_view number) const;
};

/** A table of a data file. The error is a sentence for a log. */
std::expected<Table, std::string> table_from_json (std::string_view text);

/** The part of the codes of an account that the form knows: a field, or a
 *  pair of an income field and a cost field. The codes of an account are
 *  separated by a space, and the first that the form knows is the one.
 *  Empty if none is. */
std::string_view code_for (const Form& form, std::string_view codes);

/* --- The rows of a year ------------------------------------------------ */

/** What an account brings to the rows. */
struct AccountAmount
{
    std::string id;
    std::string number;
    std::string name;
    std::string codes;       ///< As they are on the account.
    /** An account of the balance sheet; otherwise of the income
     *  statement. */
    bool balance;
    /** Debit is positive; in the smallest unit of the currency. The
     *  balance on the last day of the year for an account of the balance
     *  sheet; what the year moved for the others, without the voucher that
     *  moves the result of the year. */
    int64_t amount;
};

struct RowAccount
{
    std::string id;
    std::string number;
    std::string name;
    int64_t amount;          ///< In the sign of the row.
};

struct Row
{
    std::string code;
    /** Positive as the form expects it: an asset that is a debit, a
     *  liability that is a credit, income that is a credit and a cost that
     *  is a debit. In the smallest unit. */
    int64_t exact {0};
    int64_t amount {0};      ///< In whole units, what is over dropped.
    std::vector<RowAccount> accounts;
    /** The result of the year is in the row though it has not been moved
     *  to an account of it. */
    int64_t result_added {0};
};

/** What a check found: "sru.account-without-code". */
struct Finding
{
    std::string id;
    bool stops;              ///< The files cannot be made as it is.
    std::vector<std::string> accounts {};  ///< Their numbers.
    std::vector<std::string> fields {};    ///< Their codes.
    int64_t amount {0};      ///< In the smallest unit, where there is one.
};

struct Statement
{
    std::vector<Row> rows;   ///< Every field of the form, in its order.
    int64_t result {0};      ///< A profit is positive. In the smallest unit.
    int64_t assets {0};
    int64_t equity_liabilities {0};
    std::vector<Finding> findings;

    const Row* find (std::string_view code) const;
    bool stopped () const;
};

/** The rows of a year. @a fraction is how many of the smallest unit a
 *  whole one is. */
Statement work_out (const Form& form, std::span<const AccountAmount> accounts,
                    int fraction);

/** What a finding says, in "sv" or "en". Empty for an id that there is
 *  none of. */
std::string_view remark_text (std::string_view id, std::string_view language);

/* --- The company ------------------------------------------------------ */

/** "limited-company" or "sole-trader" from an organisation number and
 *  the chart of accounts that the company started from; empty when they
 *  say nothing, or not the same. */
std::string suggested_legal_form (std::string_view organisation_number,
                            std::string_view chart_template);

/** The form that a company of the legal form has rows of; empty if none. */
std::string_view form_of_legal_form (std::string_view legal_form);

/** The number as the files have it, twelve digits: an organisation number
 *  with 16 before it, a personal identity number with its century. Nothing
 *  if it is not such a number, if its check digit is wrong, or if a
 *  person's is written without the century. */
std::optional<std::string> identity (std::string_view number, bool person);

/* --- The files -------------------------------------------------------- */

/** Who sends the files. */
struct Sender
{
    std::string identity;    ///< As identity() gives it.
    std::string name;
    std::string address;
    std::string postal_code;
    std::string city;
    std::string contact;
    std::string email;
    std::string phone;
};

/** When the files were made, to the second. */
struct Moment
{
    Date day;
    int hour;
    int minute;
    int second;
};

/** What of the sender that the file needs is missing: "name",
 *  "postal_code", "city". */
std::vector<std::string> missing_of (const Sender& sender);

/** INFO.SRU, in ISO 8859-1. @a program is the name and the version of the
 *  program that made it. */
std::string info_file (const Sender& sender, const Moment& made,
                       std::string_view program);

/** One block of BLANKETTER.SRU and the end of the file, in ISO 8859-1:
 *  the days of the year and every amount that is not zero, in the order of
 *  the form. @a amounts are whole units by field code. The same for the
 *  same arguments. */
std::string forms_file (const Form& form, std::string_view period,
                        const std::string& identity, const std::string& name,
                        const Date& first_day, const Date& last_day,
                        std::span<const std::pair<std::string, int64_t>> amounts,
                        const Moment& made);

/** The amounts of the rows that are not zero, for forms_file(). */
std::vector<std::pair<std::string, int64_t>> amounts_of (const Statement& rows);

} // namespace gcse::sru

#endif /* GCSE_SRU_HPP */
