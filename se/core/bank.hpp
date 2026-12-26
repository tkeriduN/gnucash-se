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

#include "bank-match.hpp"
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
    /** How lines are held against the books; until it is given, as
     *  bank::Matching is to begin with. */
    void set_matching (bank::Matching matching);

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
    /** With what could be done with it, if something is left to do. */
    Result<BankLine> line (const std::string& id) const;

    /* What is done with the lines, in bank-matching.cpp. */
    /** Hold lines against a voucher that is there, enter a voucher or a
     *  payment of invoices for them, or strike a line out. What is entered
     *  and that the lines are done are kept together or not at all. */
    Result<BankMatch> create_match (const NewBankMatch& wanted);
    Result<BankMatch> match (const std::string& id) const;
    /** Take it back: the lines are to do again. A voucher or a payment
     *  that was entered stays, and is taken away as any other. */
    Result<void> delete_match (const std::string& id, const std::string& etag);

    /** The bank and the books on a day; an empty one is the day of the
     *  last line. At most @a most lines and as many vouchers are listed;
     *  the sums are of all of them. */
    Result<BankReconciliation> reconciliation (const std::string& account,
                                               const std::string& date,
                                               size_t most = 1000) const;

    /** Why a voucher has to stay, or to stay as it is on the bank account:
     *  a line is held against it. @a wanted is what it would be changed
     *  into; none when it would be taken away. */
    std::optional<Error> keeps_voucher (const std::string& id,
                                        const NewVoucher* wanted) const;
    /** The lines that a voucher is held against: their ids. */
    std::vector<std::string> lines_of_voucher (const std::string& id) const;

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
