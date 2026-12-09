// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file companies.hpp
 *  @brief Making a company and taking one in that exists: where its
 *  books are put, the program that makes them, and the entry in the
 *  register. Design: docs/design/11-gateway.md, sections 2.3 and 6.5.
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

#include <string>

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
    std::string language = "sv";
    std::string timezone = "Europe/Stockholm";
    std::string administrator;
};

/** Where the company's books are, as the book host is told it: with the
 *  password, if the books are in PostgreSQL. Never logged, never stored,
 *  never on a command line. */
std::string storage_uri (const Config& config, const CompanyRecord& company);

/** Make a company: a place for its books, the books themselves (by
 *  gcse-server), and its entry in the register. If the books cannot be
 *  made, what was put in place for them is taken away again. */
Result<CompanyRecord> create_company (const Config& config, Store& store,
                                      const NewCompany& wanted, const Actor& actor);

/** Take a company in whose books exist. */
Result<CompanyRecord> adopt_company (const Config& config, Store& store,
                                     const ExistingCompany& existing,
                                     const Actor& actor);

/** What comes with gcse-server as data, as it tells it ("catalog
 *  --json"): the charts of accounts and the report layouts. */
Result<std::string> read_catalog (const Config& config);

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_COMPANIES_HPP */
