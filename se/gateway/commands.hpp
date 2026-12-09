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
};

/** "init": make the data directory and the control database. @a argv
 *  begins with the command itself, as main's does with the program. */
int command_init (int argc, char** argv);

/** "user add|link|set|list". */
int command_user (int argc, char** argv);

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_COMMANDS_HPP */
