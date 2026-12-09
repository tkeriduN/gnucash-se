// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "commands.hpp"

#include "config.hpp"
#include "secrets.hpp"
#include "store.hpp"

#include <http-message.hpp>

#include <boost/json.hpp>
#include <boost/program_options.hpp>

#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <optional>
#include <vector>

namespace json = boost::json;
namespace po = boost::program_options;

namespace gcse::gateway
{

namespace
{

int
wrong_use (const std::string& what)
{
    std::cerr << "gcse-gateway: " << what << "\n"
              << "Try: gcse-gateway --help\n";
    return exit_usage;
}

int
failed (const Failure& failure)
{
    std::cerr << "gcse-gateway: " << failure.code << ": " << failure.detail << "\n";
    return exit_failed;
}

/* The options that every command takes, and the ones of its own. */
std::optional<po::variables_map>
parse (int argc, char** argv, po::options_description options,
       const std::vector<std::string>& positional, std::string& problem)
{
    options.add_options ()
        ("config", po::value<std::string> (), "")
        ("json", "");
    po::positional_options_description places;
    for (const auto& name : positional)
        places.add (name.c_str (), 1);
    po::variables_map given;
    try
    {
        po::store (po::command_line_parser (argc, argv)
                       .options (options)
                       .positional (places)
                       .run (),
                   given);
        po::notify (given);
    }
    catch (const po::error& error)
    {
        problem = error.what ();
        return std::nullopt;
    }
    return given;
}

/* The settings: from --config, or from where GCSE_GATEWAY_CONFIG says. */
Result<Config>
settings (const po::variables_map& given)
{
    std::string path;
    if (given.count ("config"))
        path = given["config"].as<std::string> ();
    else if (auto named {std::getenv ("GCSE_GATEWAY_CONFIG")}; named && *named)
        path = named;
    else
        return std::unexpected (Failure {
            "config.missing",
            "Where the settings are is not said: --config FILE, or "
            "GCSE_GATEWAY_CONFIG.",
            ""});
    return load_config (path);
}

/* Who runs the command, for the log: the user of the system. */
Actor
operator_of_the_server ()
{
    std::string name {std::to_string (::geteuid ())};
    if (auto entry {::getpwuid (::geteuid ())}; entry && entry->pw_name)
        name = entry->pw_name;
    return {"cli:" + name, "cli", "", ""};
}

/* A directory that is this user's and nobody else's, made if it is not
 * there. One that others can get into is not taken: the sockets of the
 * book hosts and the companies' books are below it. */
Result<void>
private_directory (const std::string& path)
{
    if (::mkdir (path.c_str (), 0700) != 0 && errno != EEXIST)
        return std::unexpected (Failure {
            "data-dir.failed", path + " cannot be made: " + std::strerror (errno),
            ""});
    struct stat status {};
    if (::lstat (path.c_str (), &status) != 0 || !S_ISDIR (status.st_mode))
        return std::unexpected (
            Failure {"data-dir.failed", path + " is not a directory.", ""});
    if (status.st_uid != ::geteuid () || (status.st_mode & 0077) != 0)
        return std::unexpected (Failure {
            "data-dir.open",
            path + " must belong to the user that the gateway runs as and be "
                   "closed to everybody else (chmod 700).",
            ""});
    return {};
}

json::object
user_json (const User& user)
{
    json::object out {{"username", user.username},
                      {"display_name", user.display_name},
                      {"state", user.state},
                      {"administrator", user.administrator},
                      {"created_at", gcse::http::rfc3339 (user.created_at)}};
    if (user.last_login_at)
        out["last_login_at"] = gcse::http::rfc3339 (user.last_login_at);
    return out;
}

/* The address that the user opens to choose a password. The token is in
 * the fragment, which a browser sends to no server and no server logs. */
std::string
link_address (const Config& config, const PasswordLink& link)
{
    return config.public_url + "/#set-password=" + link.token;
}

int
say_link (const Config& config, const User& user, const PasswordLink& link,
          bool as_json, const char* what)
{
    auto address {link_address (config, link)};
    if (as_json)
    {
        auto out {user_json (user)};
        out["link"] = address;
        out["link_expires_at"] = gcse::http::rfc3339 (link.expires_at);
        std::cout << json::serialize (out) << std::endl;
        return exit_ok;
    }
    std::cout << what << " " << user.username << ".\n"
              << "They choose a password at this address, which is good once and "
                 "until "
              << gcse::http::rfc3339 (link.expires_at) << ":\n\n  " << address
              << "\n\nWhoever has the address can choose the password: hand it "
                 "over in a way\nthat only the user sees.\n";
    return exit_ok;
}

std::optional<bool>
yes_or_no (const po::variables_map& given, const char* name, std::string& problem)
{
    if (!given.count (name))
        return std::nullopt;
    auto value {given[name].as<std::string> ()};
    if (value == "yes")
        return true;
    if (value == "no")
        return false;
    problem = std::string {"--"} + name + " is yes or no.";
    return std::nullopt;
}

} // namespace

int
command_init (int argc, char** argv)
{
    po::options_description options;
    options.add_options () ("organisation", po::value<std::string> (), "");
    std::string problem;
    auto given {parse (argc, argv, options, {}, problem)};
    if (!given)
        return wrong_use (problem);
    if (!given->count ("organisation"))
        return wrong_use ("The organisation needs a name: --organisation NAME.");
    auto config {settings (*given)};
    if (!config)
        return failed (config.error ());

    for (const auto& directory :
         {config->data_dir, config->data_dir + "/companies", config->data_dir + "/run"})
        if (auto made {private_directory (directory)}; !made)
            return failed (made.error ());
    auto store {Store::create (config->control_database (),
                               (*given)["organisation"].as<std::string> ())};
    if (!store)
        return failed (store.error ());
    (*store)->audit (operator_of_the_server (), "gateway.initialised");
    if (given->count ("json"))
        std::cout << json::serialize (json::object {
                         {"organisation", (*store)->organisation ()},
                         {"name", (*store)->organisation_name ()},
                         {"data_dir", config->data_dir}})
                  << std::endl;
    else
        std::cout << "The gateway is set up in " << config->data_dir << ".\n"
                  << "Next: gcse-gateway user add NAME --admin\n";
    return exit_ok;
}

int
command_user (int argc, char** argv)
{
    po::options_description options;
    options.add_options ()
        ("action", po::value<std::string> (), "")
        ("username", po::value<std::string> (), "")
        ("display-name", po::value<std::string> (), "")
        ("admin", "")
        ("administrator", po::value<std::string> (), "")
        ("disabled", po::value<std::string> (), "");
    std::string problem;
    auto given {parse (argc, argv, options, {"action", "username"}, problem)};
    if (!given)
        return wrong_use (problem);
    if (!given->count ("action"))
        return wrong_use ("user add, user link, user set or user list.");
    auto action {(*given)["action"].as<std::string> ()};
    bool as_json {given->count ("json") != 0};
    auto config {settings (*given)};
    if (!config)
        return failed (config.error ());
    auto opened {Store::open (config->control_database ())};
    if (!opened)
        return failed (opened.error ());
    auto& store {**opened};
    auto by {operator_of_the_server ()};

    if (action == "list")
    {
        if (given->count ("username"))
            return wrong_use ("user list takes no name.");
        auto all {store.users ()};
        if (as_json)
        {
            json::array items;
            for (const auto& user : all)
                items.push_back (user_json (user));
            std::cout << json::serialize (json::object {{"items", items}}) << std::endl;
            return exit_ok;
        }
        for (const auto& user : all)
            std::printf ("%-24s %-9s %-14s %s\n", user.username.c_str (),
                         user.state.c_str (),
                         user.administrator ? "administrator" : "",
                         user.display_name.c_str ());
        return exit_ok;
    }

    if (!given->count ("username"))
        return wrong_use ("user " + action + " needs the name of the user.");
    auto username {(*given)["username"].as<std::string> ()};

    if (action == "add")
    {
        auto user {store.create_user (
            username,
            given->count ("display-name") ? (*given)["display-name"].as<std::string> ()
                                          : "",
            given->count ("admin") != 0, by)};
        if (!user)
            return failed (user.error ());
        auto link {store.create_password_link (username, by)};
        if (!link)
            return failed (link.error ());
        return say_link (*config, *user, *link, as_json, "Added the user");
    }
    if (action == "link")
    {
        /* For a user who has lost their password, or a link that was
         * never used: the old link, if there was one, is good no more. */
        auto link {store.create_password_link (username, by)};
        if (!link)
            return failed (link.error ());
        return say_link (*config, *store.user (username), *link, as_json,
                         "A new link for");
    }
    if (action == "set")
    {
        UserChange change;
        if (given->count ("display-name"))
            change.display_name = (*given)["display-name"].as<std::string> ();
        change.administrator = yes_or_no (*given, "administrator", problem);
        change.disabled = yes_or_no (*given, "disabled", problem);
        if (!problem.empty ())
            return wrong_use (problem);
        if (!change.display_name && !change.administrator && !change.disabled)
            return wrong_use ("user set changes --display-name, --administrator "
                              "yes|no or --disabled yes|no.");
        auto user {store.update_user (username, change, by)};
        if (!user)
            return failed (user.error ());
        if (as_json)
            std::cout << json::serialize (user_json (*user)) << std::endl;
        else
            std::cout << user->username << " is " << user->state
                      << (user->administrator ? ", administrator" : "") << ".\n";
        return exit_ok;
    }
    return wrong_use ("There is no user " + action + ".");
}

} // namespace gcse::gateway
