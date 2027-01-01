// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "roles.hpp"

#include <algorithm>

namespace gcse::http
{

namespace
{

const std::vector<Permission> read_everything {
    Permission::CompanyRead,     Permission::AccountsRead,
    Permission::VouchersRead,    Permission::FiscalYearsRead,
    Permission::ReportsRead,     Permission::EventsRead,
    Permission::InvoicesRead,    Permission::BankRead};

/* Every permission that belongs to a company, in the order they are
 * told to a client. */
const std::vector<Permission> in_a_company {
    Permission::CompanyRead,     Permission::CompanyWrite,
    Permission::AccountsRead,    Permission::AccountsWrite,
    Permission::VouchersRead,    Permission::VouchersWrite,
    Permission::TemplatesWrite,  Permission::PostingLock,
    Permission::PostingCorrect,  Permission::FiscalYearsRead,
    Permission::FiscalYearsWrite, Permission::HistoryRead,
    Permission::BooksVerify,     Permission::ReportsRead,
    Permission::EventsRead,      Permission::InvoicesRead,
    Permission::InvoicesWrite,   Permission::InvoicesIssue,
    Permission::BankRead,        Permission::BankWrite,
    Permission::SruFile,         Permission::ChartChange,
    Permission::SystemDocumentationWrite};

int
rank (Role role)
{
    switch (role)
    {
    case Role::Administrator: return 3;
    case Role::Accountant: return 2;
    case Role::Clerk: return 1;
    case Role::Reader: return 0;
    }
    return 0;
}

} // namespace

std::optional<Role>
parse_role (const std::string& name)
{
    for (auto role : {Role::Administrator, Role::Accountant, Role::Clerk,
                      Role::Reader})
        if (name == role_name (role))
            return role;
    return std::nullopt;
}

const char*
role_name (Role role)
{
    switch (role)
    {
    case Role::Administrator: return "administrator";
    case Role::Accountant: return "accountant";
    case Role::Clerk: return "clerk";
    case Role::Reader: return "reader";
    }
    return "reader";
}

const char*
permission_name (Permission permission)
{
    switch (permission)
    {
    case Permission::None: return "";
    case Permission::CompanyRead: return "company.read";
    case Permission::CompanyWrite: return "company.write";
    case Permission::AccountsRead: return "accounts.read";
    case Permission::AccountsWrite: return "accounts.write";
    case Permission::VouchersRead: return "vouchers.read";
    case Permission::VouchersWrite: return "vouchers.write";
    case Permission::TemplatesWrite: return "templates.write";
    case Permission::PostingLock: return "posting.lock";
    case Permission::PostingCorrect: return "posting.correct";
    case Permission::FiscalYearsRead: return "fiscal-years.read";
    case Permission::FiscalYearsWrite: return "fiscal-years.write";
    case Permission::HistoryRead: return "history.read";
    case Permission::BooksVerify: return "books.verify";
    case Permission::ReportsRead: return "reports.read";
    case Permission::EventsRead: return "events.read";
    case Permission::InvoicesRead: return "invoices.read";
    case Permission::InvoicesWrite: return "invoices.write";
    case Permission::InvoicesIssue: return "invoices.issue";
    case Permission::BankRead: return "bank.read";
    case Permission::BankWrite: return "bank.write";
    case Permission::SruFile: return "sru.file";
    case Permission::ChartChange: return "chart.change";
    case Permission::SystemDocumentationWrite: return "system-documentation.write";
    case Permission::Session: return "session";
    }
    return "";
}

bool
role_has (Role role, Permission permission)
{
    if (permission == Permission::None || permission == Permission::Session)
        return true;
    if (std::find (read_everything.begin (), read_everything.end (),
                   permission) != read_everything.end ())
        return true;
    switch (permission)
    {
    case Permission::VouchersWrite:
    case Permission::InvoicesWrite:
    case Permission::BankWrite:
        return role != Role::Reader;
    case Permission::AccountsWrite:
    case Permission::TemplatesWrite:
    case Permission::PostingLock:
    case Permission::PostingCorrect:
    case Permission::FiscalYearsWrite:
    case Permission::BooksVerify:
    case Permission::InvoicesIssue:
    case Permission::SruFile:
    case Permission::ChartChange:
    case Permission::SystemDocumentationWrite:
        return role == Role::Administrator || role == Role::Accountant;
    case Permission::HistoryRead:
        return role != Role::Clerk;
    case Permission::CompanyWrite:
        return role == Role::Administrator;
    default:
        return false;
    }
}

std::vector<std::string>
permission_names (Role role)
{
    std::vector<std::string> names;
    for (auto permission : in_a_company)
        if (role_has (role, permission))
            names.emplace_back (permission_name (permission));
    return names;
}

Role
lower_role (Role a, Role b)
{
    return rank (a) <= rank (b) ? a : b;
}

} // namespace gcse::http
