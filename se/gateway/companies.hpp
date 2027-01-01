// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file companies.hpp
 *  @brief Making a company, taking one in that exists and removing one:
 *  where its books are put, the program that makes them, and the entry in
 *  the register. Design: docs/design/11-gateway.md, sections 2.3 and 6.5.
 *
 *  The gateway never opens a company's books. It runs gcse-server to make
 *  them, and is told what was made.
 *
 *  These block for as long as the task takes (a second or a few): never
 *  on the network thread.
 */

#ifndef GCSE_GATEWAY_COMPANIES_HPP
#define GCSE_GATEWAY_COMPANIES_HPP

#include "config.hpp"
#include "store.hpp"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace gcse::gateway
{

struct NewCompany
{
    std::string name;
    std::string organisation_number;
    std::string currency = "SEK";
    std::string fiscal_year_start = "01-01"; ///< MM-DD.
    std::string chart;                       ///< The id of a template; empty for none.
    std::string language = "sv";
    std::string timezone = "Europe/Stockholm";
    /** A user who becomes the company's administrator; empty for none. */
    std::string administrator;
    /** If a company was made with this key before, it is that company
     *  that is given, and nothing is made. */
    std::string key;
};

/** Books that exist, to be taken into the register. */
struct ExistingCompany
{
    /** A book in SQLite to copy into the gateway's own directory; or */
    std::string file;
    /** the name of a database on the server of the settings, which is
     *  used where it is. One of the two. */
    std::string database;
    /** The directory of the files of the supporting documents, which are
     *  copied. If it is empty and the book is a file, the directory that
     *  a book host on its own keeps beside it (FILE.documents) is taken
     *  if it is there. */
    std::string documents;
    std::string language = "sv";
    std::string timezone = "Europe/Stockholm";
    std::string administrator;
};

/** A company that was taken in, and how its supporting documents came
 *  along: how many files its books know of, how many of them are not
 *  there, and how many are not what they were. */
struct AdoptedCompany
{
    CompanyRecord company;
    int64_t files = 0;
    int64_t missing = 0;
    int64_t changed = 0;
};

/** The directory of the gateway's that holds what is the company's: its
 *  books if they are a file, the files of its supporting documents, its
 *  lock. */
std::string company_directory (const Config& config, const CompanyRecord& company);

/** Whether what a control database says of a company is what this program
 *  writes of one: where it is kept is a single step below the directory of
 *  the companies (no way up or out), and its language and time zone are
 *  ones that a book host is started with. A control database that came
 *  from elsewhere, as one in a backup, is held to this before anything is
 *  put where it says. */
bool plausible_company (const CompanyRecord& company);

/** How many bytes each of the companies takes: the files of its directory
 *  (its supporting documents, and its books if they are a file) and, for
 *  books in PostgreSQL, the database. A company that could not be
 *  measured is left out. Reads the disk and asks the database server: not
 *  for the thread that answers requests. */
std::map<std::string, int64_t>
measure_storage (const Config& config, const std::vector<CompanyRecord>& companies);

/** Where the company's books are, as the book host is told it: with the
 *  password, if the books are in PostgreSQL. Never logged, never stored,
 *  never on a command line. */
std::string storage_uri (const Config& config, const CompanyRecord& company);

/** Who signs in to the database of a company's books, and with what: the
 *  company's own role, with the password that is made for it from the key
 *  of the server, or the gateway's role for a company that has none.
 *  Nothing for books in a file, and when the key cannot be read. Never
 *  logged, never stored, never on a command line. */
struct DatabaseLogin
{
    std::string host;
    int port = 5432;
    std::string user;
    std::string password;
    std::string database;
};
std::optional<DatabaseLogin> database_login (const Config& config,
                                             const CompanyRecord& company);

/** The role that a company made now gets for the database named; empty
 *  when the settings say that companies have none ([postgres]
 *  company-roles = no). */
std::string new_company_role (const Config& config, const std::string& database);

/** Make an empty database for a company's books, owned by @a role if one
 *  is named (which is made, or given the password of this server if it is
 *  there), and closed to everybody else. For books that are read in from a
 *  backup. */
Result<void> make_company_database (const Config& config, const std::string& name,
                                    const std::string& role);

/** Take away a database that make_company_database() made, and its role. */
void forget_company_database (const Config& config, const std::string& name,
                              const std::string& role);

/** The mark of who has the books open belongs to the books that are
 *  open: in books that were read into a database a moment ago it names
 *  nobody, and is taken away. */
void forget_database_lock (const Config& config, const CompanyRecord& company);

/** Give every role of the companies named the password that this server
 *  makes for it: after the key of the server was lost or replaced, and
 *  after a backup was read in on a database server that has the roles
 *  already. Gives how many roles there were. */
Result<int> set_company_roles (const Config& config,
                               const std::vector<CompanyRecord>& companies);

/** Make a company: a place for its books, the books themselves (by
 *  gcse-server), and its entry in the register. If the books cannot be
 *  made, what was put in place for them is taken away again. */
Result<CompanyRecord> create_company (const Config& config, Store& store,
                                      const NewCompany& wanted, const Actor& actor);

/** With [postgres] control-database in the settings: make that database
 *  on the server if it has none of the name. It is empty then; the store
 *  fills it. */
Result<void> ensure_control_database (const Config& config);

/** Whether the gateway is set up where the settings say that it keeps
 *  what is its own: there is a control database there. One that is not
 *  there at all (no file, no database of that name on the server) is not
 *  set up; a server that cannot be asked is a failure. */
Result<bool> control_database_set_up (const Config& config);

/** Take a company in whose books exist. One that lacks files of its
 *  supporting documents is taken in all the same: the books are what they
 *  are, and whoever asked is told. */
Result<AdoptedCompany> adopt_company (const Config& config, Store& store,
                                      const ExistingCompany& existing,
                                      const Actor& actor);

/** Remove a company: nobody reaches it any more, and what there is of it on
 *  the disk is moved to the trash, DATA/trash/ID-TIME. Nothing is deleted.
 *  @a name is the company's own, typed by whoever removes it. Its book
 *  host must not be running: the company's lock is taken first, and if
 *  something else has it, nothing is done ("company.lock-held").
 *
 *  The company is out of the register before its books are moved. Should
 *  that fail, it is still removed; the move is made by finish_removals().
 *  Then @a problem, if it is given, says why. */
Result<CompanyRecord> remove_company (const Config& config, Store& store,
                                      const std::string& id, const std::string& name,
                                      const Actor& actor,
                                      std::optional<Failure>* problem = nullptr);

/** Put what is left of removed companies in the trash: of those that could
 *  not be moved when they were removed. What fails is returned. */
std::vector<Failure> finish_removals (const Config& config, const Store& store);

/** Where the books of a removed company are. */
std::string trash_directory (const Config& config, const CompanyRecord& company);

/** What comes with gcse-server as data, as it tells it ("catalog
 *  --json"): the charts of accounts and the report layouts, and whether
 *  it finds the Typst that makes the reports into PDFs. */
Result<std::string> read_catalog (const Config& config);

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_COMPANIES_HPP */
