// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file bank-impl.hpp
 *  @brief What the parts of the bank import share. Inside the command layer
 *  only.
 */

#ifndef GCSE_BANK_IMPL_HPP
#define GCSE_BANK_IMPL_HPP

#include "bank-fields.hpp"
#include "bank-import.hpp"
#include "bank.hpp"
#include "invoicing-impl.hpp"

#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace gcse
{

/** The kinds of records. They are in the storage for good. */
namespace bank_kinds
{
inline constexpr const char* account {"bank-account"};
inline constexpr const char* statement {"bank-statement"};
inline constexpr const char* lines {"bank-lines"};
} // namespace bank_kinds

/** The body of a bank account: an open record. */
struct KeptBankAccount : BankAccountContent
{
    std::vector<std::string> known_as;
    std::optional<BankLayout> layout;
    bool operator== (const KeptBankAccount&) const = default;
};

template <> struct Fields<KeptBankAccount>
{
    using T = KeptBankAccount;
    static constexpr auto list = std::tuple_cat (
        Fields<BankAccountContent>::list,
        std::make_tuple (field ("known_as", &T::known_as),
                         field ("layout", &T::layout)));
};

/** The body of a statement that was read in: a sealed record that belongs
 *  to that of the account, with a number in the order they were read in.
 *  Its lines are in records of their own, which belong to it. */
struct KeptBankStatement
{
    std::string kind;
    std::string format;
    std::string bank_id;
    std::string account; ///< What the file called it.
    std::string from;
    std::string to;
    std::optional<int64_t> opening;
    std::optional<int64_t> closing;
    int lines = 0;       ///< That were read in.
    int known_lines = 0; ///< That the file had and were there already.
    std::string file_name;
    std::string sha256;
    std::string document;
    bool operator== (const KeptBankStatement&) const = default;
};

template <> struct Fields<KeptBankStatement>
{
    using T = KeptBankStatement;
    static constexpr auto list = std::make_tuple (
        field ("kind", &T::kind), field ("format", &T::format),
        field ("bank_id", &T::bank_id), field ("account", &T::account),
        field ("from", &T::from), field ("to", &T::to),
        field ("opening", &T::opening), field ("closing", &T::closing),
        field ("lines", &T::lines), field ("known_lines", &T::known_lines),
        field ("file_name", &T::file_name), field ("sha256", &T::sha256),
        field ("document", &T::document));
};

struct KeptBankPart
{
    int64_t amount = 0;
    std::string reference;
    std::string text;
    std::string counterparty;
    std::string counterparty_account;
    std::string bank_id;
    bool operator== (const KeptBankPart&) const = default;
};

template <> struct Fields<KeptBankPart>
{
    using T = KeptBankPart;
    static constexpr auto list = std::make_tuple (
        field ("amount", &T::amount), field ("reference", &T::reference),
        field ("text", &T::text), field ("counterparty", &T::counterparty),
        field ("counterparty_account", &T::counterparty_account),
        field ("bank_id", &T::bank_id));
};

/** A line as it is kept: amounts in hundredths. */
struct KeptBankLine
{
    std::string date;
    std::string value_date;
    int64_t amount = 0;
    std::string text;
    std::string reference;
    std::string counterparty;
    std::string counterparty_account;
    std::string bank_id;
    std::optional<int64_t> balance;
    std::vector<KeptBankPart> parts;
    int row = 0;
    bool operator== (const KeptBankLine&) const = default;
};

template <> struct Fields<KeptBankLine>
{
    using T = KeptBankLine;
    static constexpr auto list = std::make_tuple (
        field ("date", &T::date), field ("value_date", &T::value_date),
        field ("amount", &T::amount), field ("text", &T::text),
        field ("reference", &T::reference),
        field ("counterparty", &T::counterparty),
        field ("counterparty_account", &T::counterparty_account),
        field ("bank_id", &T::bank_id), field ("balance", &T::balance),
        field ("parts", &T::parts), field ("row", &T::row));
};

/** Some of the lines of a statement, one after the other: a sealed record
 *  that belongs to that of the statement. The first of them is line
 *  @a first of the statement, counted from 1. */
struct KeptBankLines
{
    int first = 0;
    std::vector<KeptBankLine> lines;
    bool operator== (const KeptBankLines&) const = default;
};

template <> struct Fields<KeptBankLines>
{
    using T = KeptBankLines;
    static constexpr auto list = std::make_tuple (
        field ("first", &T::first), field ("lines", &T::lines));
};

struct Bank::Impl
{
    Impl (Books& of, Invoicing& with);

    Books& books;
    Invoicing& invoicing;
    std::vector<bank::Format> formats;

    /* --- What is remembered of the records ---------------------------- */

    struct HeldAccount
    {
        KeptBankAccount kept;
        std::string etag;
        bool operator== (const HeldAccount&) const = default;
    };
    struct HeldStatement
    {
        KeptBankStatement kept;
        std::string account; ///< The record that it belongs to.
        int64_t number {0};
        int64_t made {0};
        std::string made_by;
        bool operator== (const HeldStatement&) const = default;
    };
    struct HeldLines
    {
        std::string statement;
        KeptBankLines kept;
        bool operator== (const HeldLines&) const = default;
    };
    struct Held
    {
        std::map<std::string, HeldAccount> accounts;
        std::map<std::string, HeldStatement> statements;
        std::map<std::string, HeldLines> lines;
        bool operator== (const Held&) const = default;
        /** Both say whether a statement or its lines changed. */
        bool take (const GncSeRecord& record);
        bool forget (const std::string& id);
    };
    mutable Held held;

    /* --- And what is worked out from that, when the lines change ------ */

    /** A line in its place: by day, then as the statements were read in,
     *  then as the bank had them. */
    struct Ref
    {
        bank::Date date;
        int64_t statement {0}; ///< Its number.
        int number {0};        ///< The line's place in the statement, from 1.
        const std::string* id {nullptr}; ///< Of the statement.
        const HeldStatement* of {nullptr};
        const KeptBankLine* line {nullptr};
        auto place () const { return std::tuple {date, statement, number}; }
    };
    struct OfAccount
    {
        std::vector<Ref> order;
        /** How many lines there are with a key (bank::line_key). */
        std::map<std::string, int> keys;
        std::vector<bank::Known::Period> read;
        int statements {0};
    };
    mutable bool lines_changed {true};
    mutable std::map<std::string, OfAccount> of_account;
    mutable std::vector<Ref> order; ///< Of all the accounts.
    /** The records with the lines of a statement, the first first. */
    mutable std::map<std::string, std::vector<const HeldLines*>> parts_of;
    /** The statement that a document is the file of. */
    mutable std::map<std::string, std::string> of_document;

    const GncSeRecordStore& records () const;
    void changed (bool all, const std::vector<std::string>& ids) const;
    void refresh () const;
    void put_in_order () const;

    BankAccount told (const std::string& id, const HeldAccount& account) const;
    BankStatement told (const std::string& id,
                        const HeldStatement& statement) const;
    BankLine told (const Ref& ref) const;
    /** A line by its id, or nothing. */
    std::optional<Ref> line_with_id (const std::string& id) const;

    Result<KeptBankAccount> check (const BankAccountContent& content,
                                   const std::string& id) const;

    /** What reading a file in would do. */
    struct Planned
    {
        bank::File file;
        bank::Plan plan;
        /** What the account is to remember when it has been done. */
        KeptBankAccount account;
        std::string etag;
    };
    Result<Planned> plan (const std::string& account, std::string_view bytes,
                          const BankChoices& choices) const;
    BankCheck to_check (const Planned& planned, const std::string& account) const;
};

} // namespace gcse

#endif /* GCSE_BANK_IMPL_HPP */
