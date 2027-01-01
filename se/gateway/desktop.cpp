// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file desktop.cpp
 *  @brief gcse-desktop: GnuCash SE on a person's own machine. It sets the
 *  gateway up the first time, starts it if it does not run, and opens a
 *  browser that is let in with a one-time code.
 *  Design: docs/design/23-local-mode-and-packages.md, section 3.
 *
 *  The program holds no books and no secrets of its own: it reads where
 *  the gateway is from the file that the gateway writes for its user
 *  alone (DATA/run/local.json), and is given a code for what it finds
 *  there.
 */

#include <boost/json.hpp>

#include <arpa/inet.h>
#include <fcntl.h>
#include <sys/file.h>
#include <netinet/in.h>
#include <pwd.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace json = boost::json;
namespace fs = std::filesystem;

namespace
{

enum : int
{
    exit_ok = 0,
    exit_failed = 1,
    exit_usage = 2,
};

const char* usage_text {
    R"(Usage: gcse-desktop [OPTIONS]

GnuCash SE on this machine: starts the program if it does not run, and
opens it in a browser.

  --print-url         Write the address to open instead of opening a browser.
  --browser PROGRAM   Open the address with PROGRAM (otherwise xdg-open, or
                      what GCSE_BROWSER names).
  --quit              End the program if it runs.
  --where             Say where the settings and the data are, and do nothing.
  --config-dir DIR    The settings (otherwise $XDG_CONFIG_HOME/gnucash-se,
                      ~/.config/gnucash-se).
  --data-dir DIR      The data, when the settings are written the first time
                      (otherwise $XDG_DATA_HOME/gnucash-se,
                      ~/.local/share/gnucash-se).
  --version, --help
)"};

struct Failed
{
    std::string what;
};

[[noreturn]] void
fail (const std::string& what)
{
    throw Failed {what};
}

std::string
environment (const char* name)
{
    auto value {std::getenv (name)};
    return value ? value : "";
}

/* Who has the account on this machine: the name that they log in with
 * and, when the machine knows it, what they are called. That is who the
 * history of the books says made an entry; "local" would say nothing. */
struct Person
{
    std::string login;
    std::string called;
};

Person
person ()
{
    Person found;
    auto entry {::getpwuid (::geteuid ())};
    if (!entry)
        return found;
    if (entry->pw_name)
        found.login = entry->pw_name;
    if (entry->pw_gecos)
    {
        /* The first of the fields that commas divide is the name. */
        std::string field {entry->pw_gecos};
        field = field.substr (0, field.find (','));
        bool plain {field.size () <= 100};
        for (unsigned char c : field)
            plain = plain && c >= 0x20 && c != 0x7f;
        while (plain && !field.empty () && field.back () == ' ')
            field.pop_back ();
        if (plain)
            found.called = field;
    }
    /* What the gateway takes for the name of a user. */
    auto letter {[] (char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }};
    bool usable {found.login.size () >= 3 && found.login.size () <= 64 &&
                 letter (found.login.front ())};
    for (char c : found.login)
        usable = usable && (letter (c) || c == '.' || c == '_' || c == '-');
    if (!usable)
        found.login.clear ();
    return found;
}

/* A directory of the user's own below what the environment names, or
 * below the home directory. */
std::string
user_directory (const char* variable, const char* below_home)
{
    auto base {environment (variable)};
    /* The specification: a path that is not whole is not to be used. */
    if (base.empty () || base.front () != '/')
    {
        auto home {environment ("HOME")};
        if (home.empty () || home.front () != '/')
            fail ("HOME does not say where the home directory is.");
        base = home + "/" + below_home;
    }
    return base + "/gnucash-se";
}

/* Where this program is, to find the ones that come with it. */
std::string
own_directory (const char* argv0)
{
    std::error_code unknown;
    auto self {fs::read_symlink ("/proc/self/exe", unknown)};
    if (unknown)
        self = fs::absolute (argv0, unknown);
    return self.parent_path ().string ();
}

/* The program of this name that came with this one, or the one in PATH. */
std::string
beside (const std::string& directory, const char* name)
{
    auto here {directory + "/" + name};
    return ::access (here.c_str (), X_OK) == 0 ? here : std::string {name};
}

void
make_private (const std::string& directory)
{
    std::error_code fault;
    fs::create_directories (directory, fault);
    if (fault)
        fail (directory + " cannot be made: " + fault.message ());
    /* Books are nobody else's to read. Only what this program made is
     * closed: the directory above it is the user's to arrange. */
    ::chmod (directory.c_str (), 0700);
}

/* The value of a setting at the top of the file, as the gateway reads it. */
std::string
setting (const std::string& file, const std::string& name)
{
    std::ifstream in {file};
    std::string line;
    while (std::getline (in, line))
    {
        if (!line.empty () && line.front () == '[')
            break;
        auto equals {line.find ('=')};
        if (equals == std::string::npos)
            continue;
        auto trimmed {[] (std::string text)
                      {
                          auto first {text.find_first_not_of (" \t")};
                          auto last {text.find_last_not_of (" \t\r")};
                          return first == std::string::npos
                              ? std::string {}
                              : text.substr (first, last - first + 1);
                      }};
        if (trimmed (line.substr (0, equals)) == name)
            return trimmed (line.substr (equals + 1));
    }
    return "";
}

/* Run a program and wait for it; its exit code, or -1. What it writes to
 * standard output is nobody's to read: this program's own output is the
 * address, and nothing else. */
int
run (const std::vector<std::string>& command)
{
    std::vector<char*> arguments;
    for (const auto& word : command)
        arguments.push_back (const_cast<char*> (word.c_str ()));
    arguments.push_back (nullptr);
    auto child {::fork ()};
    if (child < 0)
        return -1;
    if (child == 0)
    {
        if (auto nothing {::open ("/dev/null", O_WRONLY)}; nothing >= 0)
            ::dup2 (nothing, 1);
        ::execvp (arguments[0], arguments.data ());
        ::_exit (127);
    }
    int status {0};
    while (::waitpid (child, &status, 0) < 0 && errno == EINTR)
        ;
    return WIFEXITED (status) ? WEXITSTATUS (status) : -1;
}

/* Start a program that lives on after this one: in a session of its
 * own, with nothing of this program's terminal, and what it writes
 * added to @a log (nowhere, if that is empty). */
bool
start_apart (const std::vector<std::string>& command, const std::string& log)
{
    std::vector<char*> arguments;
    for (const auto& word : command)
        arguments.push_back (const_cast<char*> (word.c_str ()));
    arguments.push_back (nullptr);
    auto child {::fork ()};
    if (child < 0)
        return false;
    if (child == 0)
    {
        ::setsid ();
        /* Once more, so that it is nobody's child to wait for. */
        if (::fork () != 0)
            ::_exit (0);
        auto nothing {::open ("/dev/null", O_RDWR)};
        auto out {log.empty () ? nothing
                               : ::open (log.c_str (),
                                         O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW, 0600)};
        if (out < 0)
            out = nothing;
        ::dup2 (nothing, 0);
        ::dup2 (out, 1);
        ::dup2 (out, 2);
        for (int descriptor = 3; descriptor < 256; ++descriptor)
            ::close (descriptor);
        ::execvp (arguments[0], arguments.data ());
        ::_exit (127);
    }
    int status {0};
    while (::waitpid (child, &status, 0) < 0 && errno == EINTR)
        ;
    return true;
}

/* What the gateway wrote for its user: where it is, and what to show to
 * be given a code. */
struct Running
{
    std::string url;
    int port = 0;
    long pid = 0;
    std::string secret;
};

std::optional<Running>
read_running (const std::string& file)
{
    /* The user's own, and nobody else's to read or to have written. */
    struct stat status {};
    if (::lstat (file.c_str (), &status) != 0 || !S_ISREG (status.st_mode) ||
        status.st_uid != ::geteuid () || (status.st_mode & 0077) != 0)
        return std::nullopt;
    std::ifstream in {file};
    std::ostringstream text;
    text << in.rdbuf ();
    boost::system::error_code unreadable;
    auto parsed = json::parse (text.str (), unreadable);
    if (unreadable || !parsed.is_object ())
        return std::nullopt;
    const auto& said {parsed.as_object ()};
    auto url {said.if_contains ("url")};
    auto pid {said.if_contains ("pid")};
    auto secret {said.if_contains ("secret")};
    if (!url || !url->is_string () || !pid || !pid->is_int64 () || !secret ||
        !secret->is_string ())
        return std::nullopt;
    Running running;
    running.url.assign (url->as_string ().data (), url->as_string ().size ());
    running.pid = pid->as_int64 ();
    running.secret.assign (secret->as_string ().data (), secret->as_string ().size ());
    /* Only this machine: the address is never one that leads elsewhere. */
    const std::string here {"http://127.0.0.1:"};
    if (running.url.rfind (here, 0) != 0 || running.pid <= 1 ||
        running.secret.size () < 32 ||
        running.secret.find_first_not_of ("0123456789abcdef") != std::string::npos)
        return std::nullopt;
    auto digits {running.url.substr (here.size ())};
    if (digits.empty () || digits.size () > 5 ||
        digits.find_first_not_of ("0123456789") != std::string::npos)
        return std::nullopt;
    running.port = std::stoi (digits);
    if (running.port < 1 || running.port > 65535)
        return std::nullopt;
    return running;
}

/* Whether a gateway of this user's runs on the data directory: it holds
 * the lock of the directory for as long as it does. The directory is the
 * user's own, so nobody else holds it. A file that says where a gateway is
 * (run/local.json) is only believed while one runs: what a gateway that did
 * not end in good order left behind names a port that may be another
 * program's by now, and a process that may be too. */
bool
gateway_runs (const std::string& data_dir)
{
    auto lock {::open ((data_dir + "/gateway.lock").c_str (),
                       O_RDONLY | O_CLOEXEC | O_NOFOLLOW)};
    if (lock < 0)
        return false;
    bool held {::flock (lock, LOCK_SH | LOCK_NB) != 0 && errno == EWOULDBLOCK};
    ::close (lock); /* Which lets go of what was taken, if it was. */
    return held;
}

/* Ask the gateway for a code. Nothing if it does not answer, or does not
 * know the secret: then it is not the one that wrote the file. */
std::optional<std::string>
ask_code (const Running& running)
{
    auto connection {::socket (AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0)};
    if (connection < 0)
        return std::nullopt;
    struct Closer
    {
        int descriptor;
        ~Closer () { ::close (descriptor); }
    } closer {connection};
    timeval patience {5, 0};
    ::setsockopt (connection, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof patience);
    ::setsockopt (connection, SOL_SOCKET, SO_SNDTIMEO, &patience, sizeof patience);
    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_port = htons (static_cast<uint16_t> (running.port));
    address.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
    if (::connect (connection, reinterpret_cast<sockaddr*> (&address), sizeof address) != 0)
        return std::nullopt;
    auto request {"POST /api/v1/local/codes HTTP/1.1\r\n"
                  "Host: 127.0.0.1:" + std::to_string (running.port) + "\r\n"
                  "Authorization: Bearer " + running.secret + "\r\n"
                  "Content-Length: 0\r\n"
                  "Connection: close\r\n\r\n"};
    for (size_t sent = 0; sent < request.size ();)
    {
        auto more {::send (connection, request.data () + sent, request.size () - sent,
                           MSG_NOSIGNAL)};
        if (more <= 0)
            return std::nullopt;
        sent += static_cast<size_t> (more);
    }
    std::string answer;
    char buffer[4096];
    while (answer.size () < 65536)
    {
        auto more {::recv (connection, buffer, sizeof buffer, 0)};
        if (more <= 0)
            break;
        answer.append (buffer, static_cast<size_t> (more));
    }
    if (answer.rfind ("HTTP/1.1 201", 0) != 0)
        return std::nullopt;
    auto body {answer.find ("\r\n\r\n")};
    if (body == std::string::npos)
        return std::nullopt;
    boost::system::error_code unreadable;
    auto parsed = json::parse (answer.substr (body + 4), unreadable);
    if (unreadable || !parsed.is_object ())
        return std::nullopt;
    auto code {parsed.as_object ().if_contains ("code")};
    if (!code || !code->is_string ())
        return std::nullopt;
    std::string text (code->as_string ().data (), code->as_string ().size ());
    if (text.size () < 16 || text.size () > 128 ||
        text.find_first_not_of ("0123456789abcdef") != std::string::npos)
        return std::nullopt;
    return text;
}

/* The last lines of the gateway's log, for whoever is told that it did
 * not start. */
std::string
last_lines (const std::string& file, size_t count)
{
    std::ifstream in {file};
    std::vector<std::string> lines;
    std::string line;
    while (std::getline (in, line))
    {
        lines.push_back (line);
        if (lines.size () > count)
            lines.erase (lines.begin ());
    }
    std::string text;
    for (const auto& one : lines)
        text += "  " + one + "\n";
    return text;
}

int
desktop (int argc, char** argv)
{
    bool print_url {false}, quit {false}, where {false};
    std::string browser {environment ("GCSE_BROWSER")};
    std::string config_dir, data_dir;
    for (int at = 1; at < argc; ++at)
    {
        std::string word {argv[at]};
        auto value {[&] () -> std::string
                    {
                        if (at + 1 >= argc)
                            fail (word + " needs a value.");
                        return argv[++at];
                    }};
        if (word == "--help" || word == "-h")
        {
            std::cout << usage_text;
            return exit_ok;
        }
        if (word == "--version")
        {
            std::cout << "gcse-desktop (GnuCash SE) " << GCSE_VERSION << "\n";
            return exit_ok;
        }
        if (word == "--print-url")
            print_url = true;
        else if (word == "--quit")
            quit = true;
        else if (word == "--where")
            where = true;
        else if (word == "--browser")
            browser = value ();
        else if (word == "--config-dir")
            config_dir = value ();
        else if (word == "--data-dir")
            data_dir = value ();
        else
        {
            std::cerr << "gcse-desktop: there is no option " << word << "\n"
                      << "Try: gcse-desktop --help\n";
            return exit_usage;
        }
    }
    for (const auto* directory : {&config_dir, &data_dir})
        if (!directory->empty () && directory->front () != '/')
            fail ("A directory is given as a whole path: " + *directory);

    if (config_dir.empty ())
        config_dir = user_directory ("XDG_CONFIG_HOME", ".config");
    auto config_file {config_dir + "/gateway.conf"};
    std::error_code unknown;
    bool first {!fs::exists (config_file, unknown)};
    if (first)
    {
        if (data_dir.empty ())
            data_dir = user_directory ("XDG_DATA_HOME", ".local/share");
    }
    else
    {
        /* The settings say where the data are, from the first time on. */
        auto said {setting (config_file, "data-dir")};
        if (said.empty ())
            fail (config_file + " does not say where the data are (data-dir).");
        if (!data_dir.empty () && data_dir != said)
            fail ("The data are in " + said + ", as " + config_file +
                  " says. To move them, move the directory and change data-dir "
                  "there.");
        data_dir = said;
        if (setting (config_file, "profile") != "local")
            fail (config_file + " is not for this machine alone (profile = local).");
    }
    if (where)
    {
        std::cout << "Settings: " << config_file << "\n"
                  << "Data:     " << data_dir << "\n";
        return exit_ok;
    }

    auto programs {own_directory (argv[0])};
    auto gateway {beside (programs, "gcse-gateway")};
    auto local_file {data_dir + "/run/local.json"};
    auto log {data_dir + "/gateway.log"};

    if (quit)
    {
        auto running {first || !gateway_runs (data_dir) ? std::nullopt
                                                        : read_running (local_file)};
        /* Only one that answers to the secret in the file is told to end:
         * the number in the file may be another program's by now. */
        if (!running || !ask_code (*running))
        {
            std::cout << "GnuCash SE does not run.\n";
            return exit_ok;
        }
        if (::kill (static_cast<pid_t> (running->pid), SIGTERM) != 0)
            fail (std::string {"It could not be told to end: "} + std::strerror (errno));
        for (int tries = 0; tries < 300 && fs::exists (local_file, unknown); ++tries)
            std::this_thread::sleep_for (std::chrono::milliseconds {100});
        std::cout << "GnuCash SE has ended.\n";
        return exit_ok;
    }

    auto who {person ()};
    if (first)
    {
        make_private (config_dir);
        make_private (data_dir);
        auto partial {config_file + ".new"};
        ::unlink (partial.c_str ());
        auto file {::open (partial.c_str (),
                           O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600)};
        std::string text {"# GnuCash SE on this machine. Written by gcse-desktop the first "
                          "time it was started;\n# what the settings are is in the "
                          "documentation (docs/operations.md).\n"
                          "profile = local\n"
                          "data-dir = " + data_dir + "\n"
                          "listen = 127.0.0.1:8743\n"};
        /* For a program that is run where it was built: the web client
         * is not where an installed one has it. */
        if (auto web {environment ("GCSE_WEB_ROOT")}; !web.empty () && web.front () == '/')
            text += "web-root = " + web + "\n";
        if (!who.login.empty ())
            text += "\n[local]\nuser = " + who.login + "\n";
        bool written {file >= 0 &&
                      ::write (file, text.data (), text.size ()) ==
                          static_cast<ssize_t> (text.size ())};
        if (file >= 0)
            ::close (file);
        if (!written || ::rename (partial.c_str (), config_file.c_str ()) != 0)
            fail (config_file + " cannot be written.");
    }
    if (!fs::exists (data_dir + "/control.sqlite", unknown))
    {
        make_private (data_dir);
        std::vector<std::string> init {gateway, "init", "--config", config_file, "--json"};
        if (!who.called.empty ())
        {
            init.push_back ("--display-name");
            init.push_back (who.called);
        }
        auto code {run (init)};
        if (code != 0 && code != 127 && !who.called.empty ())
        {
            /* A name that the gateway does not take is not worth failing
             * for: the user is then called what they log in as. */
            fs::remove (data_dir + "/control.sqlite", unknown);
            init.resize (init.size () - 2);
            code = run (init);
        }
        if (code != 0)
            fail (code == 127 ? "The program gcse-gateway is not found beside this one "
                                "or in PATH."
                              : "The program could not be set up in " + data_dir + ".");
    }

    /* The one that runs, if one does; otherwise one is started. */
    auto running {gateway_runs (data_dir) ? read_running (local_file) : std::nullopt};
    std::optional<std::string> code;
    if (running)
        code = ask_code (*running);
    if (!code)
    {
        /* What the last runs wrote is of no use for ever. */
        if (fs::file_size (log, unknown) > 1024 * 1024 && !unknown)
            fs::remove (log, unknown);
        /* Nor is the place that a gateway which is gone said it was at. */
        if (!gateway_runs (data_dir))
            ::unlink (local_file.c_str ());
        if (!start_apart ({gateway, "serve", "--config", config_file, "--quiet"}, log))
            fail ("The program could not be started.");
        /* It has read the register and listens when it has written where
         * it is. A minute, for a slow machine. */
        for (int tries = 0; tries < 600 && !code; ++tries)
        {
            std::this_thread::sleep_for (std::chrono::milliseconds {100});
            running = gateway_runs (data_dir) ? read_running (local_file) : std::nullopt;
            if (running)
                code = ask_code (*running);
        }
        if (!code)
            fail ("The program did not start. The last that it wrote (" + log + "):\n" +
                  last_lines (log, 8));
    }

    auto address {running->url + "/#code=" + *code};
    if (print_url)
    {
        std::cout << address << std::endl;
        return exit_ok;
    }
    if (browser.empty ())
        browser = "xdg-open";
    if (!start_apart ({browser, address}, ""))
        fail ("A browser could not be opened. The address is " + running->url +
              ", and \"gcse-desktop --print-url\" gives one that lets a browser in.");
    return exit_ok;
}

} // namespace

int
main (int argc, char** argv)
{
    try
    {
        return desktop (argc, argv);
    }
    catch (const Failed& failed)
    {
        std::cerr << "gcse-desktop: " << failed.what << "\n";
        return exit_failed;
    }
    catch (const std::exception& error)
    {
        std::cerr << "gcse-desktop: " << error.what () << "\n";
        return exit_failed;
    }
}
