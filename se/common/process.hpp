// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file process.hpp
 *  @brief Starting another program: a book host, gcse-server for a
 *  single task, or Typst for a PDF. The child gets an environment that
 *  is written out, the descriptors it is meant to have and no others,
 *  and it does not outlive the program that started it. Design:
 *  docs/design/11-gateway.md, section 6.4, and
 *  docs/design/15-pdf-and-mail.md, section 3.
 */

#ifndef GCSE_PROCESS_HPP
#define GCSE_PROCESS_HPP

#include <sys/types.h>

#include <chrono>
#include <cstdint>
#include <expected>
#include <string>
#include <utility>
#include <vector>

namespace gcse
{

using Environment = std::vector<std::pair<std::string, std::string>>;

struct Spawn
{
    std::string program;                ///< A path, or a name to find in PATH.
    std::vector<std::string> arguments; ///< Without the program itself.
    /** The whole environment of the child: nothing is inherited that is
     *  not here. */
    Environment environment;
    /** A descriptor that the child is to have, as number 3: the lock of
     *  the company. -1 for none. */
    int keep = -1;
    /** The child gets SIGTERM when the thread that started it ends,
     *  which for the gateway is when the gateway does. */
    bool die_with_parent = true;
    /** The directory that the child works in; empty for the one that
     *  this process is in. */
    std::string directory;
    /** What the child may use at most; 0 for no limit of that kind. A
     *  child that goes over is ended by the system (memory: it is
     *  refused more and gives up; time: SIGXCPU and then SIGKILL; a
     *  file: SIGXFSZ). */
    struct Limits
    {
        std::uint64_t memory = 0;      ///< Bytes of address space.
        std::uint64_t cpu_seconds = 0; ///< Processor time, all threads.
        std::uint64_t file_size = 0;   ///< Bytes of any one file written.
        bool low_priority = false;     ///< Run at the lowest priority.
    } limits;
};

/** A child that runs. The descriptors are the reading ends of its
 *  standard output and standard error, and a descriptor of the process
 *  itself that becomes readable when it has ended. All three are closed
 *  on exec and do not block; whoever gets a Child closes them. */
struct Child
{
    pid_t pid = -1;
    int pidfd = -1;
    int out = -1;
    int err = -1;
};

/** The program as a path: as given if it has a slash in it, otherwise
 *  the first one of that name in PATH that can be run; as given if there
 *  is none. */
std::string find_program (const std::string& program);

/** What came with the program that runs, when it is installed: the file or
 *  directory @a below the directory above the one that the program is in
 *  ("share/gnucash-se/web" for a program in PREFIX/bin). Empty when there
 *  is nothing there, as for a program that is run where it was built. */
std::string installed (const std::string& below);

/** Start the program. An error text if it could not be started, which
 *  includes that the program could not be found or run. */
std::expected<Child, std::string> spawn (const Spawn& what);

/** How a child ended: the code it exited with, or the signal that ended
 *  it. */
struct Ended
{
    int code = -1;   ///< -1 if it was a signal.
    int signal = 0;  ///< 0 if it exited by itself.
};

/** Collect the child that @a pidfd is of, which has ended. */
Ended collect (int pidfd);

/** Send @a signal to the process that @a pidfd is of; never to another
 *  process that has got its number since. */
void signal_child (int pidfd, int signal);

/** What a program that was run to its end said. */
struct Finished
{
    Ended ended;
    std::string out;
    std::string err;
    /** It took too long and was stopped; only run_to_end() gives an
     *  answer with this set. */
    bool stopped = false;
};

/** Run the program to its end and take what it writes: for tasks that
 *  take a moment (make a company, read the catalog). It is stopped if it
 *  takes longer than @a longest. Blocks; not for the network thread
 *  where others wait. */
std::expected<Finished, std::string> run (const Spawn& what,
                                          std::chrono::milliseconds longest);

/** As run(), but a program that took too long is an answer, with
 *  Finished::stopped set, and not an error: for a caller that tells its
 *  user which of the two it was. */
std::expected<Finished, std::string> run_to_end (const Spawn& what,
                                                 std::chrono::milliseconds longest);

/** What a child gets of this process's environment, and @a more on top:
 *  what a program needs to find its libraries, its data and its language
 *  files. Everything else stays here: a child has no use for it, and
 *  some of it is not for a child to know. */
Environment child_environment (const Environment& more = {});

/** Nothing of this process is to be read by another one, also not by one
 *  of the same user: not its memory, not its environment, not what it has
 *  open; and it leaves no core file. A book host holds the books of one
 *  company and the gateway the secrets of all of them, and they run as
 *  one user. Called first in main. (A program built to be watched by a
 *  sanitizer stays as it is: the sanitizer reads it that way.) */
void keep_to_itself ();

} // namespace gcse

#endif /* GCSE_PROCESS_HPP */
