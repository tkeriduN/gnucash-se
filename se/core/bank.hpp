// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file bank.hpp
 *  @brief The commands and queries of the bank import: the accounts that
 *  the company has at banks, and the statements that are read in for them.
 *  As for the rest of the command layer (gcse-core.hpp), nothing of the
 *  engine shows here.
 *
 *  Design: docs/design/17-bank-import.md.
 */

#ifndef GCSE_BANK_HPP
#define GCSE_BANK_HPP

#include "bank-statement.hpp"
#include "bank-types.hpp"
#include "gcse-core.hpp"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace gcse
{

class Books;
class Invoicing;

class Bank
{
public:
    Bank (Books& books, Invoicing& invoicing);
    ~Bank ();
    Bank (const Bank&) = delete;
    Bank& operator= (const Bank&) = delete;

    /** The tables that are known by their headings. Until they are given
     *  a table is read by usual headings, or by what its cells hold. */
    void set_formats (std::vector<bank::Format> formats);

    /** All of them, those that are hidden too, by name. */
    Result<std::vector<BankAccount>> accounts () const;
    Result<BankAccount> account (const std::string& id) const;
    Result<BankAccount> create_account (const BankAccountContent& content);
    Result<BankAccount> update_account (const std::string& id,
                                        const BankAccountContent& content,
                                        const std::string& etag);
    /** Refused for one that has statements ("bank.account-in-use"): it can
     *  be hidden. */
    Result<void> delete_account (const std::string& id, const std::string& etag);

    /** What reading the file in for the account would do. Nothing is
     *  changed. */
    Result<BankCheck> check_statement (const std::string& account,
                                       std::string_view bytes,
                                       const BankChoices& choices) const;
    /** Read it in. @a file is in place in the directory of the documents
     *  and is kept there as it is; @a etag is that of the check, and
     *  @a confirmed says that what has to be confirmed has been. Refused
     *  with "conflict" when the import would no longer do what the check
     *  said. */
    Result<BankStatement> import_statement (const std::string& account,
                                            const NewDocument& file,
                                            const BankChoices& choices,
                                            const std::string& etag,
                                            bool confirmed);

    /** The newest first. */
    Result<Page<BankStatement>> statements (const BankStatementQuery& query) const;
    Result<BankStatement> statement (const std::string& id) const;

    /** By day, and within a day as the bank had them. */
    Result<Page<BankLine>> lines (const BankLineQuery& query) const;
    Result<BankLine> line (const std::string& id) const;

    /** The statement that a document is the file of, or empty. Such a
     *  document is no supporting document waiting for its voucher, and it
     *  is not removed. */
    std::string statement_of_document (const std::string& document) const;
    /** Whether an account of the books is that of a bank account. */
    bool uses_account (const std::string& id) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

} // namespace gcse

#endif // GCSE_BANK_HPP
