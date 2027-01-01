// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file roles.hpp
 *  @brief The four roles in a company and what each may do.
 *
 *  The book host checks the role against every command; the gateway
 *  says which role a user has in which company. Both read the same
 *  table. Design: docs/design/05-server-architecture.md, section 5.
 */

#ifndef GCSE_ROLES_HPP
#define GCSE_ROLES_HPP

#include <optional>
#include <string>
#include <vector>

namespace gcse::http
{

enum class Role
{
    Administrator,
    Accountant, ///< "Redovisare".
    Clerk,      ///< "Registrerare".
    Reader,     ///< "Läsare".
};

enum class Permission
{
    None, ///< Needs no login: the server's own information.
    CompanyRead,
    CompanyWrite,
    AccountsRead,
    AccountsWrite,
    VouchersRead,
    VouchersWrite,
    TemplatesWrite, ///< Voucher templates; they are read with VouchersRead.
    PostingLock,
    PostingCorrect,
    FiscalYearsRead,
    FiscalYearsWrite,
    HistoryRead,
    BooksVerify,
    ReportsRead,
    EventsRead,
    InvoicesRead,  ///< Invoices, their registers and what is owed.
    InvoicesWrite, ///< Registers and drafts; suppliers' invoices.
    InvoicesIssue, ///< Issuing, crediting, payments and reminders.
    BankRead,  ///< The accounts at banks, their statements and lines.
    BankWrite, ///< Reading statements in, and what is done with their lines.
    SruFile,   ///< Making the files of a tax form.
    ChartChange, ///< Changing the chart of accounts to another edition.
    /** Keeping a version of the system documentation, and the company's own
     *  words in it. */
    SystemDocumentationWrite,
    Session, ///< Asking who one is; every role, once logged in.
};

std::optional<Role> parse_role (const std::string& name);
const char* role_name (Role role);
const char* permission_name (Permission permission);
bool role_has (Role role, Permission permission);

/** The permissions of @a role in a company, by name, in the order of
 *  the table: what a client is told that the caller may do. */
std::vector<std::string> permission_names (Role role);

/** The lower of two roles: the one that may do less. An API key with a
 *  cap never gives more than the membership does. */
Role lower_role (Role a, Role b);

} // namespace gcse::http

#endif /* GCSE_ROLES_HPP */
