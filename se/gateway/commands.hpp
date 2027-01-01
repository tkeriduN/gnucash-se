// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file commands.hpp
 *  @brief The commands of gcse-gateway that whoever runs the server uses
 *  to set a gateway up and to get into it: the first administrator
 *  cannot be made in the web client, and one who is locked out is let
 *  in again from here. They write the control database directly, also
 *  while the gateway runs.
 */

#ifndef GCSE_GATEWAY_COMMANDS_HPP
#define GCSE_GATEWAY_COMMANDS_HPP

namespace gcse::gateway
{

/* How the process ends. */
enum Exit
{
    exit_ok = 0,
    exit_failed = 1,
    exit_usage = 2,
    exit_locked = 4, /* Another gateway runs on the same data directory. */
    exit_listen = 6, /* The address to listen on cannot be had. */
};

/** "init": make the data directory and the control database. @a argv
 *  begins with the command itself, as main's does with the program. */
int command_init (int argc, char** argv);

/** "user add|link|set|list". */
int command_user (int argc, char** argv);

/** "company add|adopt|list": make a company, or take one in whose books
 *  exist. */
int command_company (int argc, char** argv);

/** "organisation add|set|list": the organisations of the server, and
 *  what each may have. */
int command_organisation (int argc, char** argv);
/** "registration list|approve|refuse": those who ask for an organisation
 *  of their own (design 24, section 3.2). */
int command_registration (int argc, char** argv);

/** "database show|move|roles": where the gateway keeps what is its own,
 *  moving it between a file of SQLite and a database in PostgreSQL
 *  (design 24, section 4), and giving the companies' roles on the database
 *  server the passwords of this server (section 5.2). */
int command_database (int argc, char** argv);

/** "backup --to DIRECTORY [--with-key]": the whole server to a directory,
 *  while the gateway runs or not (design 24, section 5.1). */
int command_backup (int argc, char** argv);
/** "restore DIRECTORY": such a backup into a server that has nothing. */
int command_restore (int argc, char** argv);

/** "member set|remove|list": who has which role in a company. */
int command_member (int argc, char** argv);

/** "key add|list|revoke": keys to the API. */
int command_key (int argc, char** argv);

/** "serve": run the gateway until it is told to stop (serve.cpp). */
int command_serve (int argc, char** argv);

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_COMMANDS_HPP */
