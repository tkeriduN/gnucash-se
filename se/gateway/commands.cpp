// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "commands.hpp"

#include "backup.hpp"

#include "admin.hpp"

#include "companies.hpp"
#include "config.hpp"
#include "database.hpp"
#include "mailing.hpp"
#include "secrets.hpp"
#include "store.hpp"

#include <http-message.hpp>

#include <boost/json.hpp>
#include <boost/program_options.hpp>

#include <fcntl.h>
#include <pwd.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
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

json::object
company_json (const CompanyRecord& company)
{
    json::object out {{"id", company.id},
                      {"name", company.name},
                      {"language", company.language},
                      {"timezone", company.timezone},
                      {"storage", company.storage_kind},
                      {"directory", company.slug},
                      {"state", company.state},
                      {"created_at", gcse::http::rfc3339 (company.created_at)}};
    if (!company.organisation_number.empty ())
        out["organisation_number"] = company.organisation_number;
    return out;
}

std::string
text_option (const po::variables_map& given, const char* name)
{
    return given.count (name) ? given[name].as<std::string> () : std::string {};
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

/* The control database, asked in the organisation that the command is
 * about: the one that --organisation names by its short name or its id,
 * the one that the company belongs to, or the only one of the server. A
 * company that is not found leaves no organisation, and the command says
 * that there is no such company. */
Result<std::unique_ptr<Store>>
open_in (const Config& config, const po::variables_map& given,
         const std::string& company = {})
{
    auto opened {Store::open (config.control_database ())};
    if (!opened)
        return opened;
    auto& store {**opened};
    if (given.count ("organisation"))
    {
        auto named {store.organisation_by (given["organisation"].as<std::string> ())};
        if (!named)
            return std::unexpected (Failure {
                "organisation.not-found",
                "There is no organisation " + given["organisation"].as<std::string> () +
                    ": gcse-gateway organisation list shows the ones there are.",
                "organisation"});
        store.enter (!company.empty () &&
                             store.organisation_of_company (company) != named->id
                         ? std::string {}
                         : named->id);
        return opened;
    }
    if (!store.organisation ().empty ())
        return opened;
    if (!company.empty ())
    {
        store.enter (store.organisation_of_company (company));
        return opened;
    }
    return std::unexpected (Failure {
        "organisation.unsaid",
        "The server has several organisations: say which with --organisation "
        "SHORT-NAME.",
        "organisation"});
}

json::value
limit_json (const std::optional<int64_t>& limit)
{
    return limit ? json::value (*limit) : json::value (nullptr);
}

/* An organisation with what it may have and what it has, as the API
 * gives it to the server's owner. */
json::object
organisation_json (const Store& store, const Organisation& organisation)
{
    auto usage {store.usage_of (organisation.id)};
    json::object quotas;
    quotas["companies"] = limit_json (organisation.quotas.companies);
    quotas["users"] = limit_json (organisation.quotas.users);
    quotas["storage"] = limit_json (organisation.quotas.storage);
    quotas["mail_per_hour"] = limit_json (organisation.quotas.mail);
    json::object used;
    used["companies"] = usage.companies;
    used["users"] = usage.users;
    used["storage"] = usage.stored;
    if (usage.measured_at)
        used["storage_measured_at"] = gcse::http::rfc3339 (usage.measured_at);
    used["mail_last_hour"] = usage.mail;
    json::object out;
    out["id"] = organisation.id;
    out["short_name"] = organisation.slug;
    out["name"] = organisation.name;
    out["suspended"] = organisation.state != "active";
    out["created_at"] = gcse::http::rfc3339 (organisation.created_at);
    out["companies"] = organisation.companies;
    out["users"] = organisation.users;
    out["quotas"] = std::move (quotas);
    out["usage"] = std::move (used);
    return out;
}

/* A quota as it is said on the command line: a whole number, or "none"
 * for no limit. Nothing, with @a problem left empty, if it is not said. */
std::optional<std::optional<int64_t>>
quota_option (const po::variables_map& given, const char* name, std::string& problem)
{
    if (!given.count (name))
        return std::nullopt;
    auto value {given[name].as<std::string> ()};
    if (value == "none")
        return std::optional<int64_t> {};
    if (value.empty () || value.size () > 12 ||
        value.find_first_not_of ("0123456789") != std::string::npos)
    {
        problem = std::string {"--"} + name + " is a whole number, or none for no limit.";
        return std::nullopt;
    }
    return std::optional<int64_t> {std::stoll (value)};
}

/* "12/20", or "12" where there is no limit. */
std::string
used_of (int64_t used, const std::optional<int64_t>& limit)
{
    return std::to_string (used) + (limit ? "/" + std::to_string (*limit) : "");
}

} // namespace

int
command_init (int argc, char** argv)
{
    po::options_description options;
    options.add_options () ("organisation", po::value<std::string> (), "")
        ("short-name", po::value<std::string> (), "")
        ("display-name", po::value<std::string> (), "");
    std::string problem;
    auto given {parse (argc, argv, options, {}, problem)};
    if (!given)
        return wrong_use (problem);
    auto config {settings (*given)};
    if (!config)
        return failed (config.error ());
    if (!config->local && given->count ("display-name"))
        return wrong_use ("--display-name is for profile = local, where the one user "
                          "is made with the server.");
    /* On a person's own machine there is nothing to name: one
     * organisation, and one user who is never asked who they are. */
    if (!config->local && !given->count ("organisation"))
        return wrong_use ("The organisation needs a name: --organisation NAME.");

    for (const auto& directory :
         {config->data_dir, config->data_dir + "/companies", config->data_dir + "/run"})
        if (auto made {private_directory (directory, true)}; !made)
            return failed (made.error ());
    if (auto there {ensure_control_database (*config)}; !there)
        return failed (there.error ());
    auto store {Store::create (config->control_database (),
                               given->count ("organisation")
                                   ? (*given)["organisation"].as<std::string> ()
                                   : std::string {"GnuCash SE"},
                               nullptr, text_option (*given, "short-name"))};
    if (!store)
        return failed (store.error ());
    (*store)->audit (operator_of_the_server (), "gateway.initialised");
    if (config->local)
    {
        /* Without a password, and without a link to choose one with:
         * nobody signs in as this user but through the code that the
         * gateway hands to the program that started it. */
        auto user {(*store)->create_user (
            config->local_mode.user,
            given->count ("display-name") ? (*given)["display-name"].as<std::string> ()
                                          : std::string {},
            true, operator_of_the_server (), "")};
        if (!user)
            return failed (user.error ());
    }
    if (given->count ("json"))
        std::cout << json::serialize (json::object {
                         {"organisation", (*store)->organisation ()},
                         {"short_name", (*store)->this_organisation ()->slug},
                         {"name", (*store)->organisation_name ()},
                         {"data_dir", config->data_dir}})
                  << std::endl;
    else
        std::cout << "The gateway is set up in " << config->data_dir << ".\n"
                  << (config->local ? "Start it with gcse-desktop.\n"
                                    : "Next: gcse-gateway user add NAME --admin\n");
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
        ("email", po::value<std::string> (), "")
        ("admin", "")
        ("administrator", po::value<std::string> (), "")
        ("disabled", po::value<std::string> (), "")
        ("server-owner", po::value<std::string> (), "")
        ("organisation", po::value<std::string> (), "");
    std::string problem;
    auto given {parse (argc, argv, options, {"action", "username"}, problem)};
    if (!given)
        return wrong_use (problem);
    if (!given->count ("action"))
        return wrong_use ("user add, user link, user set, user reset-two-factor or "
                          "user list.");
    auto action {(*given)["action"].as<std::string> ()};
    bool as_json {given->count ("json") != 0};
    auto config {settings (*given)};
    if (!config)
        return failed (config.error ());
    if (given->count ("server-owner") && action != "set")
        return wrong_use ("--server-owner is for user set.");
    /* Who looks after the organisations of the server is a matter of no
     * organisation: it is said of the user alone, without naming one. */
    bool owner_alone {given->count ("server-owner") && !given->count ("display-name") &&
                      !given->count ("email") && !given->count ("administrator") &&
                      !given->count ("disabled")};
    if (owner_alone && given->count ("organisation"))
        return wrong_use ("--server-owner is about the server, not about an "
                          "organisation.");
    auto opened {owner_alone ? Store::open (config->control_database ())
                             : open_in (*config, *given)};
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
            given->count ("admin") != 0, by,
            given->count ("email") ? (*given)["email"].as<std::string> () : "")};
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
    if (action == "reset-two-factor")
    {
        /* For the administrator who is locked out: the factor is off and
         * every session of the user's has ended. The password stays. */
        auto ended {store.disable_second_factor (username, true, by)};
        if (!ended)
            return failed (ended.error ());
        if (as_json)
            std::cout << json::serialize (user_json (*store.user (username)))
                      << std::endl;
        else
            std::cout << username << " signs in without a second factor now.\n";
        return exit_ok;
    }
    if (action == "set")
    {
        UserChange change;
        if (given->count ("display-name"))
            change.display_name = (*given)["display-name"].as<std::string> ();
        if (given->count ("email"))
            change.email = (*given)["email"].as<std::string> ();
        change.administrator = yes_or_no (*given, "administrator", problem);
        change.disabled = yes_or_no (*given, "disabled", problem);
        auto owner {yes_or_no (*given, "server-owner", problem)};
        if (!problem.empty ())
            return wrong_use (problem);
        if (!change.display_name && !change.administrator && !change.disabled &&
            !change.email && !owner)
            return wrong_use ("user set changes --display-name, --administrator "
                              "yes|no, --disabled yes|no, --email ADDRESS or "
                              "--server-owner yes|no.");
        if (owner)
        {
            /* Set here and nowhere else: nothing that comes over the
             * network makes anybody the owner of the server. */
            auto set {store.set_server_owner (username, *owner, by)};
            if (!set)
                return failed (set.error ());
            if (owner_alone)
            {
                if (as_json)
                    std::cout << json::serialize (json::object {
                                     {"username", username}, {"server_owner", *owner}})
                              << std::endl;
                else
                    std::cout << username
                              << (*owner ? " looks after the organisations of the "
                                           "server.\n"
                                         : " looks after the organisations of the "
                                           "server no more.\n");
                return exit_ok;
            }
        }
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

int
command_company (int argc, char** argv)
{
    po::options_description options;
    options.add_options ()
        ("action", po::value<std::string> (), "")
        ("name", po::value<std::string> (), "")
        ("organisation-number", po::value<std::string> (), "")
        ("currency", po::value<std::string> ()->default_value ("SEK"), "")
        ("fiscal-year-start", po::value<std::string> ()->default_value ("01-01"), "")
        ("chart", po::value<std::string> (), "")
        ("language", po::value<std::string> ()->default_value ("sv"), "")
        ("timezone", po::value<std::string> ()->default_value ("Europe/Stockholm"), "")
        ("administrator", po::value<std::string> (), "")
        ("file", po::value<std::string> (), "")
        ("database", po::value<std::string> (), "")
        ("documents", po::value<std::string> (), "")
        ("company", po::value<std::string> (), "")
        ("to", po::value<std::string> (), "")
        ("confirm", po::value<std::string> (), "")
        ("organisation", po::value<std::string> (), "");
    std::string problem;
    auto given {parse (argc, argv, options, {"action", "company"}, problem)};
    if (!given)
        return wrong_use (problem);
    if (!given->count ("action"))
        return wrong_use ("company add, company adopt, company list, company remove, "
                          "company backup or company restore.");
    auto action {(*given)["action"].as<std::string> ()};
    if (action != "add" && action != "adopt" && action != "list" && action != "remove" &&
        action != "backup" && action != "restore")
        return wrong_use ("There is no company " + action + ".");
    /* What comes after the action: the id of a company, or the file of a
     * backup. */
    bool takes_one {action == "remove" || action == "backup" || action == "restore"};
    if (takes_one != (given->count ("company") != 0))
        return wrong_use (action == "restore"
                              ? "company restore takes the file of a backup."
                              : takes_one
                                    ? "company " + action + " takes the id of the company."
                                    : "company " + action + " takes no company.");
    if (action != "backup" && given->count ("to"))
        return wrong_use ("--to is for company backup.");
    if ((action == "remove") != (given->count ("confirm") != 0))
        return wrong_use ("company remove, and nothing else, is confirmed with the "
                          "company's name: --confirm NAME.");
    bool as_json {given->count ("json") != 0};
    if (action == "add" && !given->count ("name"))
        return wrong_use ("The company needs a name: --name NAME.");
    if (action == "adopt" && given->count ("file") == given->count ("database"))
        return wrong_use ("company adopt takes the books from --file FILE or "
                          "--database NAME.");
    if (action != "adopt" && given->count ("documents"))
        return wrong_use ("--documents is for company adopt.");
    auto config {settings (*given)};
    if (!config)
        return failed (config.error ());
    auto opened {open_in (*config, *given,
                          action == "remove" || action == "backup"
                              ? (*given)["company"].as<std::string> ()
                              : std::string {})};
    if (!opened)
        return failed (opened.error ());
    auto& store {**opened};

    if (action == "list")
    {
        auto all {store.companies ()};
        if (as_json)
        {
            json::array items;
            for (const auto& company : all)
                items.push_back (company_json (company));
            std::cout << json::serialize (json::object {{"items", items}}) << std::endl;
            return exit_ok;
        }
        for (const auto& company : all)
            std::printf ("%s  %-8s %-9s %s\n", company.id.c_str (),
                         company.storage_kind.c_str (), company.state.c_str (),
                         company.name.c_str ());
        return exit_ok;
    }

    if (action == "remove")
    {
        std::optional<Failure> not_moved;
        auto removed {remove_company (*config, store, text_option (*given, "company"),
                                      text_option (*given, "confirm"),
                                      operator_of_the_server (), &not_moved)};
        if (!removed)
        {
            auto failure {removed.error ()};
            if (failure.code == "company.lock-held")
                failure.detail += " Remove it in the web client, or stop the gateway first.";
            return failed (failure);
        }
        auto where {trash_directory (*config, *removed)};
        if (as_json)
        {
            json::object out {{"id", removed->id}, {"name", removed->name}};
            if (!not_moved)
                out["trash"] = where;
            std::cout << json::serialize (out) << std::endl;
        }
        else
            std::cout << "Removed the company " << removed->name << " (" << removed->id
                      << ").\n";
        if (not_moved)
            std::cerr << "gcse-gateway: its books are still where they were: "
                      << not_moved->detail
                      << "\nThey are moved when the gateway starts the next time.\n";
        else if (!as_json)
            std::cout << "Its books are in " << where << ".\n";
        return exit_ok;
    }

    if (action == "backup")
    {
        /* Where the settings say, if nothing else is said; that directory
         * is the gateway's own and is made if it is not there. */
        auto directory {text_option (*given, "to")};
        if (directory.empty ())
        {
            directory = config->backup_directory ();
            if (::mkdir (directory.c_str (), 0700) != 0 && errno != EEXIST)
                return failed ({"backup.directory",
                                directory + " cannot be made: " + std::strerror (errno),
                                ""});
        }
        auto backup {back_up_company (*config, store, text_option (*given, "company"),
                                      directory, std::time (nullptr))};
        if (!backup)
            return failed (backup.error ());
        store.audit (operator_of_the_server (), "company.backed-up", "company",
                     backup->manifest.id, backup->manifest.id);
        if (as_json)
            std::cout << json::serialize (json::object {
                             {"id", backup->manifest.id},
                             {"name", backup->manifest.name},
                             {"file", backup->path},
                             {"size", backup->size},
                             {"documents", backup->manifest.files.size () - 1}})
                      << std::endl;
        else
            std::cout << "The company " << backup->manifest.name << " is in "
                      << backup->path << ", with "
                      << backup->manifest.files.size () - 1
                      << " files of supporting documents.\n";
        return exit_ok;
    }

    Result<CompanyRecord> made {std::unexpected (Failure {})};
    std::optional<AdoptedCompany> adopted;
    if (action == "restore")
    {
        auto taken {restore_company (*config, store, text_option (*given, "company"),
                                     text_option (*given, "administrator"),
                                     operator_of_the_server ())};
        if (!taken)
            return failed (taken.error ());
        adopted = *taken;
        made = taken->company;
    }
    else if (action == "add")
    {
        NewCompany wanted;
        wanted.name = text_option (*given, "name");
        wanted.organisation_number = text_option (*given, "organisation-number");
        wanted.currency = text_option (*given, "currency");
        wanted.fiscal_year_start = text_option (*given, "fiscal-year-start");
        wanted.chart = text_option (*given, "chart");
        wanted.language = text_option (*given, "language");
        wanted.timezone = text_option (*given, "timezone");
        wanted.administrator = text_option (*given, "administrator");
        made = create_company (*config, store, wanted, operator_of_the_server ());
    }
    else
    {
        ExistingCompany existing;
        existing.file = text_option (*given, "file");
        existing.database = text_option (*given, "database");
        existing.documents = text_option (*given, "documents");
        existing.language = text_option (*given, "language");
        existing.timezone = text_option (*given, "timezone");
        existing.administrator = text_option (*given, "administrator");
        auto taken {adopt_company (*config, store, existing, operator_of_the_server ())};
        if (!taken)
            return failed (taken.error ());
        adopted = *taken;
        made = taken->company;
    }
    if (!made)
        return failed (made.error ());
    if (as_json)
    {
        auto out {company_json (*made)};
        if (adopted)
            out["documents"] = json::object {{"files", adopted->files},
                                             {"missing", adopted->missing},
                                             {"changed", adopted->changed}};
        std::cout << json::serialize (out) << std::endl;
    }
    else
        std::cout << (action == "add" ? "Made the company "
                      : action == "restore" ? "Read in the company "
                                            : "Took in the company ")
                  << made->name << " (" << made->id << ").\n"
                  << "A gateway that is running starts its book host the next "
                     "time it is started.\n";
    /* Supporting documents are accounting records: that some did not come
     * along is said also to one who reads only what went wrong. */
    if (adopted && (adopted->missing || adopted->changed))
        std::cerr << "gcse-gateway: of " << adopted->files
                  << " files of supporting documents, " << adopted->missing
                  << " are not there and " << adopted->changed
                  << " are not what they were. Put the right ones in "
                  << config->data_dir << "/companies/" << made->slug
                  << "/documents, each on the shelf of the first two characters "
                     "of its name.\n";
    return exit_ok;
}

int
command_member (int argc, char** argv)
{
    po::options_description options;
    options.add_options ()
        ("action", po::value<std::string> (), "")
        ("company", po::value<std::string> (), "")
        ("username", po::value<std::string> (), "")
        ("role", po::value<std::string> (), "")
        ("organisation", po::value<std::string> (), "");
    std::string problem;
    auto given {parse (argc, argv, options, {"action", "company", "username", "role"},
                       problem)};
    if (!given)
        return wrong_use (problem);
    auto action {text_option (*given, "action")};
    auto company {text_option (*given, "company")};
    auto username {text_option (*given, "username")};
    auto role {text_option (*given, "role")};
    bool complete {(action == "list" && !company.empty () && username.empty ()) ||
                   (action == "set" && !role.empty ()) ||
                   (action == "remove" && !username.empty () && role.empty ())};
    if (!complete)
        return wrong_use ("member set COMPANY USER ROLE, member remove COMPANY USER "
                          "or member list COMPANY.");
    auto config {settings (*given)};
    if (!config)
        return failed (config.error ());
    auto opened {open_in (*config, *given, company)};
    if (!opened)
        return failed (opened.error ());
    auto& store {**opened};
    bool as_json {given->count ("json") != 0};
    auto member_json {[] (const Membership& member)
                      {
                          return json::object {
                              {"username", member.username},
                              {"display_name", member.display_name},
                              {"role", member.role}};
                      }};

    if (action == "set")
    {
        auto member {store.set_member (company, username, role,
                                       operator_of_the_server ())};
        if (!member)
            return failed (member.error ());
        if (as_json)
            std::cout << json::serialize (member_json (*member)) << std::endl;
        else
            std::cout << member->username << " is " << member->role << " there.\n";
        return exit_ok;
    }
    if (action == "remove")
    {
        auto removed {store.remove_member (company, username,
                                           operator_of_the_server ())};
        if (!removed)
            return failed (removed.error ());
        if (as_json)
            std::cout << json::serialize (json::object {{"username", username},
                                                        {"removed", true}})
                      << std::endl;
        else
            std::cout << username << " has no role there any more.\n";
        return exit_ok;
    }
    if (!store.company (company))
        return failed ({"company.not-found", "There is no such company.", ""});
    auto all {store.members (company)};
    if (as_json)
    {
        json::array items;
        for (const auto& member : all)
            items.push_back (member_json (member));
        std::cout << json::serialize (json::object {{"items", items}}) << std::endl;
        return exit_ok;
    }
    for (const auto& member : all)
        std::printf ("%-24s %-14s %s\n", member.username.c_str (),
                     member.role.c_str (), member.display_name.c_str ());
    return exit_ok;
}

int
command_key (int argc, char** argv)
{
    po::options_description options;
    options.add_options ()
        ("action", po::value<std::string> (), "")
        ("username", po::value<std::string> (), "")
        ("key", po::value<std::string> (), "")
        ("name", po::value<std::string> (), "")
        ("company", po::value<std::string> (), "")
        ("role", po::value<std::string> (), "")
        ("organisation", po::value<std::string> (), "");
    std::string problem;
    auto given {parse (argc, argv, options, {"action", "username", "key"}, problem)};
    if (!given)
        return wrong_use (problem);
    auto action {text_option (*given, "action")};
    auto username {text_option (*given, "username")};
    auto key_id {text_option (*given, "key")};
    bool complete {!username.empty () &&
                   ((action == "add" && key_id.empty ()) ||
                    (action == "list" && key_id.empty ()) ||
                    (action == "revoke" && !key_id.empty ()))};
    if (!complete)
        return wrong_use ("key add USER [--name TEXT] [--company ID] [--role ROLE], "
                          "key list USER or key revoke USER KEY.");
    auto config {settings (*given)};
    if (!config)
        return failed (config.error ());
    /* A key is for one organisation: the one of the company that it is
     * bound to, the one that is named, or the only one. */
    auto opened {open_in (*config, *given, text_option (*given, "company"))};
    if (!opened)
        return failed (opened.error ());
    auto& store {**opened};
    bool as_json {given->count ("json") != 0};
    auto key_json {[] (const ApiKey& key)
                   {
                       json::object out {{"id", key.id},
                                         {"name", key.name},
                                         {"created_at", gcse::http::rfc3339 (key.created_at)},
                                         {"revoked", key.revoked_at != 0}};
                       if (!key.company.empty ())
                           out["company"] = key.company;
                       if (!key.role_cap.empty ())
                           out["role"] = key.role_cap;
                       if (key.last_used_at)
                           out["last_used_at"] = gcse::http::rfc3339 (key.last_used_at);
                       return out;
                   }};

    if (action == "add")
    {
        auto name {text_option (*given, "name")};
        auto made {store.create_api_key (username, name.empty () ? "key" : name,
                                         text_option (*given, "company"),
                                         text_option (*given, "role"), 0,
                                         operator_of_the_server ())};
        if (!made)
            return failed (made.error ());
        if (as_json)
        {
            auto out {key_json (made->key)};
            out["token"] = made->token;
            std::cout << json::serialize (out) << std::endl;
        }
        else
            std::cout << "A key for " << username
                      << ". It is shown this once and cannot be shown again:\n\n  "
                      << made->token << "\n";
        return exit_ok;
    }
    if (action == "revoke")
    {
        auto revoked {store.revoke_api_key (username, key_id,
                                            operator_of_the_server ())};
        if (!revoked)
            return failed (revoked.error ());
        if (as_json)
            std::cout << json::serialize (json::object {{"id", key_id}, {"revoked", true}})
                      << std::endl;
        else
            std::cout << "The key " << key_id << " is good no more.\n";
        return exit_ok;
    }
    if (!store.user (username))
        return failed ({"user.not-found", "There is no such user.", ""});
    auto all {store.api_keys (username)};
    if (as_json)
    {
        json::array items;
        for (const auto& key : all)
            items.push_back (key_json (key));
        std::cout << json::serialize (json::object {{"items", items}}) << std::endl;
        return exit_ok;
    }
    for (const auto& key : all)
        std::printf ("%s  %-8s %s\n", key.id.c_str (),
                     key.revoked_at ? "revoked" : "", key.name.c_str ());
    return exit_ok;
}

int
command_organisation (int argc, char** argv)
{
    po::options_description options;
    options.add_options ()
        ("action", po::value<std::string> (), "")
        ("organisation", po::value<std::string> (), "")
        ("name", po::value<std::string> (), "")
        ("short-name", po::value<std::string> (), "")
        ("suspended", po::value<std::string> (), "")
        ("companies", po::value<std::string> (), "")
        ("users", po::value<std::string> (), "")
        ("storage-mb", po::value<std::string> (), "")
        ("mail-per-hour", po::value<std::string> (), "");
    std::string problem;
    auto given {parse (argc, argv, options, {"action", "organisation"}, problem)};
    if (!given)
        return wrong_use (problem);
    auto action {text_option (*given, "action")};
    auto which {text_option (*given, "organisation")};
    bool complete {(action == "list" && which.empty ()) ||
                   (action == "add" && which.empty () && given->count ("name")) ||
                   (action == "set" && !which.empty ())};
    if (!complete)
        return wrong_use ("organisation add --name NAME [--short-name TEXT] [QUOTAS], "
                          "organisation set ORGANISATION [--name NAME] [--short-name "
                          "TEXT] [--suspended yes|no] [QUOTAS] or organisation list. "
                          "QUOTAS are --companies, --users, --storage-mb and "
                          "--mail-per-hour, each a number or none.");
    if (action != "set" && given->count ("suspended"))
        return wrong_use ("--suspended is for organisation set.");
    /* What the organisation may have (design 24, section 3.1): a number
     * for each that is said, or none for no limit. */
    OrganisationChange change;
    change.companies = quota_option (*given, "companies", problem);
    change.users = quota_option (*given, "users", problem);
    change.storage = quota_option (*given, "storage-mb", problem);
    change.mail = quota_option (*given, "mail-per-hour", problem);
    if (!problem.empty ())
        return wrong_use (problem);
    if (change.storage && *change.storage)
    {
        if (**change.storage > (int64_t {1} << 30))
            return wrong_use ("--storage-mb is too large.");
        change.storage = std::optional<int64_t> {**change.storage * 1024 * 1024};
    }
    bool quotas_said {change.companies || change.users || change.storage || change.mail};
    if (action == "list" &&
        (given->count ("name") || given->count ("short-name") || quotas_said))
        return wrong_use ("organisation list takes nothing.");
    auto config {settings (*given)};
    if (!config)
        return failed (config.error ());
    if (config->local)
        return failed ({"organisation.local",
                        "With profile = local there is one organisation, and no more "
                        "are made.",
                        ""});
    auto opened {Store::open (config->control_database ())};
    if (!opened)
        return failed (opened.error ());
    auto& store {**opened};
    bool as_json {given->count ("json") != 0};
    auto by {operator_of_the_server ()};

    if (action == "list")
    {
        auto all {store.organisations ()};
        if (as_json)
        {
            json::array items;
            for (const auto& organisation : all)
                items.push_back (organisation_json (store, organisation));
            std::cout << json::serialize (json::object {{"items", items}}) << std::endl;
            return exit_ok;
        }
        /* What each has of what it may have; the storage in MB. */
        for (const auto& organisation : all)
        {
            auto usage {store.usage_of (organisation.id)};
            const auto& quotas {organisation.quotas};
            constexpr int64_t mb {1024 * 1024};
            std::printf ("%-24s %-10s %9s companies %9s users %11s MB %9s mail/h  %s\n",
                         organisation.slug.c_str (),
                         organisation.state == "active" ? "" : "suspended",
                         used_of (usage.companies, quotas.companies).c_str (),
                         used_of (usage.users, quotas.users).c_str (),
                         used_of ((usage.stored + mb - 1) / mb,
                                  quotas.storage
                                      ? std::optional<int64_t> {*quotas.storage / mb}
                                      : std::nullopt).c_str (),
                         used_of (usage.mail, quotas.mail).c_str (),
                         organisation.name.c_str ());
        }
        return exit_ok;
    }
    if (action == "add")
    {
        /* The defaults of the settings, and what is said here in their
         * place. */
        auto quotas {config->default_quotas ()};
        if (change.companies)
            quotas.companies = *change.companies;
        if (change.users)
            quotas.users = *change.users;
        if (change.storage)
            quotas.storage = *change.storage;
        if (change.mail)
            quotas.mail = *change.mail;
        auto made {store.add_organisation ((*given)["name"].as<std::string> (),
                                           text_option (*given, "short-name"), by,
                                           quotas)};
        if (!made)
            return failed (made.error ());
        if (as_json)
            std::cout << json::serialize (organisation_json (store, *made)) << std::endl;
        else
            std::cout << "Added the organisation " << made->name << " ("
                      << made->slug << ").\n"
                      << "Next: gcse-gateway user add NAME --admin --organisation "
                      << made->slug << "\n";
        return exit_ok;
    }
    auto found {store.organisation_by (which)};
    if (!found)
        return failed ({"organisation.not-found",
                        "There is no organisation " + which + ".", ""});
    if (given->count ("name"))
        change.name = (*given)["name"].as<std::string> ();
    if (given->count ("short-name"))
        change.slug = (*given)["short-name"].as<std::string> ();
    change.suspended = yes_or_no (*given, "suspended", problem);
    if (!problem.empty ())
        return wrong_use (problem);
    if (!change.name && !change.slug && !change.suspended && !quotas_said)
        return wrong_use ("organisation set changes --name, --short-name, "
                          "--suspended yes|no, --companies, --users, --storage-mb or "
                          "--mail-per-hour.");
    auto changed {store.change_organisation (found->id, change, by)};
    if (!changed)
        return failed (changed.error ());
    if (as_json)
        std::cout << json::serialize (organisation_json (store, *changed)) << std::endl;
    else
    {
        std::cout << changed->name << " (" << changed->slug << ") is "
                  << (changed->state == "active" ? "open" : "suspended") << ".\n";
        /* What it may store is looked at by a gateway that runs when it
         * next measures: within ten minutes. */
        if (quotas_said)
            std::cout << "Its quotas are set. A gateway that is running goes by what "
                         "it may store from when it next measures, within ten "
                         "minutes.\n";
        /* A gateway that runs looks at what an organisation is for every
         * request, but starts and stops book hosts for what it is told
         * through its own API. */
        if (change.suspended)
            std::cout << "A gateway that is running lets "
                      << (*change.suspended ? "nobody" : "its users") << " in from now; "
                      << "the book hosts of its companies are "
                      << (*change.suspended ? "stopped" : "started")
                      << " when the gateway is started again.\n";
    }
    return exit_ok;
}

int
command_registration (int argc, char** argv)
{
    po::options_description options;
    options.add_options ()
        ("action", po::value<std::string> (), "")
        ("registration", po::value<std::string> (), "")
        ("all", "");
    std::string problem;
    auto given {parse (argc, argv, options, {"action", "registration"}, problem)};
    if (!given)
        return wrong_use (problem);
    auto action {text_option (*given, "action")};
    auto which {text_option (*given, "registration")};
    bool decides {action == "approve" || action == "refuse"};
    if (!((action == "list" && which.empty ()) ||
          (decides && !which.empty () && !given->count ("all"))))
        return wrong_use ("registration list [--all], registration approve ID or "
                          "registration refuse ID.");
    auto config {settings (*given)};
    if (!config)
        return failed (config.error ());
    auto opened {Store::open (config->control_database ())};
    if (!opened)
        return failed (opened.error ());
    auto& store {**opened};
    store.enter ("");
    bool as_json {given->count ("json") != 0};

    if (action == "list")
    {
        auto all {store.registrations (given->count ("all") != 0)};
        if (as_json)
        {
            json::array items;
            for (const auto& registration : all)
                items.push_back (registration_json (registration));
            std::cout << json::serialize (json::object {{"items", items}}) << std::endl;
            return exit_ok;
        }
        for (const auto& registration : all)
            std::printf ("%s  %-9s %-24s %-32s %s\n", registration.id.c_str (),
                         registration.state.c_str (), registration.username.c_str (),
                         registration.email.c_str (), registration.organisation.c_str ());
        return exit_ok;
    }
    auto decided {store.decide_registration (which, action == "approve",
                                             config->default_quotas (),
                                             operator_of_the_server ())};
    if (!decided)
        return failed (decided.error ());
    /* The person is told by mail, as when the owner decides in the web
     * client; where that cannot be done, the link is written out to be
     * handed over in another way. */
    bool told {false};
    if (config->server_mail.any ())
    {
        auto message {registration_decided (
            *config, decided->registration,
            decided->link ? link_address (*config, *decided->link) : std::string {},
            decided->link ? decided->link->expires_at : 0)};
        told = deliver_from_server (*config, message).outcome.sent;
    }
    if (as_json)
    {
        json::object out;
        out["registration"] = registration_json (decided->registration);
        out["told"] = told;
        if (!told && decided->link)
            out["link"] = link_json (*config, *decided->link);
        std::cout << json::serialize (out) << std::endl;
        return exit_ok;
    }
    std::cout << (action == "approve" ? "Approved " : "Refused ")
              << decided->registration.username << " ("
              << decided->registration.organisation << "). "
              << (told ? "They have been told by mail.\n"
                       : "They could not be told by mail.\n");
    if (!told && decided->link)
        std::cout << "They choose a password at this address, which is good once and "
                     "until "
                  << gcse::http::rfc3339 (decided->link->expires_at) << ":\n\n  "
                  << link_address (*config, *decided->link) << "\n";
    return exit_ok;
}

int
command_database (int argc, char** argv)
{
    po::options_description options;
    options.add_options () ("action", po::value<std::string> (), "")
        ("from-postgres", po::value<std::string> (), "");
    std::string problem;
    auto given {parse (argc, argv, options, {"action"}, problem)};
    if (!given)
        return wrong_use (problem);
    if (!given->count ("action"))
        return wrong_use ("What to do with the database: show, move or roles.");
    auto action {(*given)["action"].as<std::string> ()};
    if (action != "show" && action != "move" && action != "roles")
        return wrong_use ("\"" + action +
                          "\" is not known for the database: show, move or roles.");
    if (action != "move" && given->count ("from-postgres"))
        return wrong_use ("--from-postgres is for move.");
    auto config {settings (*given)};
    if (!config)
        return failed (config.error ());
    bool as_json {given->count ("json") != 0};
    auto where {config->control_database ()};
    auto kind {is_postgres (where) ? "postgres" : "sqlite"};

    if (action == "show")
    {
        /* Where the settings say that it is, and whether it is there. */
        auto set_up {control_database_set_up (*config)};
        if (!set_up)
            return failed (set_up.error ());
        bool there {*set_up};
        if (as_json)
        {
            json::object out {{"kind", kind}, {"set_up", there}};
            if (is_postgres (where))
            {
                out["database"] = config->postgres->control_database;
                out["host"] = config->postgres->host;
                out["port"] = config->postgres->port;
            }
            else
                out["file"] = where;
            std::cout << json::serialize (out) << std::endl;
            return exit_ok;
        }
        std::cout << "The control database is " << shown (where) << ".\n";
        if (!there)
            std::cout << "There is none there yet: gcse-gateway init makes one, and\n"
                         "gcse-gateway database move brings one from the other place.\n";
        return exit_ok;
    }

    if (action == "roles")
    {
        /* Every company's own role on the database server gets the
         * password that this server makes for it: after the key of the
         * server was replaced. */
        auto opened {Store::open (where)};
        if (!opened)
            return failed (opened.error ());
        std::vector<CompanyRecord> companies;
        for (auto& hosted : (*opened)->all_companies ())
            companies.push_back (std::move (hosted.company));
        auto set {set_company_roles (*config, companies)};
        if (!set)
            return failed (set.error ());
        if (as_json)
            std::cout << json::serialize (json::object {{"roles", *set}}) << std::endl;
        else
            std::cout << *set << " roles of companies have the password of this server.\n";
        return exit_ok;
    }

    /* From the other place than the one that the settings name. */
    std::string from;
    if (is_postgres (where))
    {
        if (given->count ("from-postgres"))
            return wrong_use ("The settings say that the control database is " +
                              shown (where) +
                              ": it is moved there, from the file in the data "
                              "directory. To move it to the file, take "
                              "control-database out of the settings first.");
        from = config->control_file ();
    }
    else
    {
        if (!given->count ("from-postgres"))
            return wrong_use ("The settings say that the control database is the file " +
                              where +
                              ". To move it there, say which database it is in: "
                              "--from-postgres NAME. To move it to a database, name "
                              "it as control-database in [postgres] first.");
        auto name {(*given)["from-postgres"].as<std::string> ()};
        if (!config->postgres)
            return failed ({"storage.not-configured",
                            "The settings have no [postgres]: where the server is "
                            "that the database is on is not known.",
                            ""});
        if (!own_database_name (name))
            return wrong_use ("\"" + name + "\" is not the name of a database of the "
                              "gateway's own.");
        from = postgres_location (config->postgres->host, config->postgres->port,
                                  config->postgres->user, config->postgres->password,
                                  name);
    }

    /* Nothing is moved under a gateway that runs: it would go on writing
     * to what has been left. */
    if (auto checked {private_directory (config->data_dir, false)}; !checked)
        return failed (checked.error ());
    auto lock {::open ((config->data_dir + "/gateway.lock").c_str (),
                       O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600)};
    if (lock < 0 || ::flock (lock, LOCK_EX | LOCK_NB) != 0)
    {
        if (lock >= 0)
            ::close (lock);
        std::cerr << "gcse-gateway: gateway.running: A gateway runs on "
                  << config->data_dir << ". Stop it first.\n";
        return exit_locked;
    }
    auto done_with {[lock] (int code)
                    {
                        ::close (lock);
                        return code;
                    }};

    /* The file that is left is kept under another name, so that a
     * gateway with the old settings does not start on what is no longer
     * the truth. There must be room for that name. */
    auto left_as {config->control_file () + ".moved"};
    struct stat status {};
    if (is_postgres (where) && ::lstat (left_as.c_str (), &status) == 0)
        return done_with (failed ({"store.exists",
                                   "There is a " + left_as +
                                       " from an earlier move. Take it away first.",
                                   ""}));
    if (auto there {ensure_control_database (*config)}; !there)
        return done_with (failed (there.error ()));
    auto rows {Store::copy (from, where)};
    if (!rows)
        return done_with (failed (rows.error ()));
    {
        auto moved {Store::open (where)};
        if (!moved)
            return done_with (failed (moved.error ()));
        json::object detail {{"to", kind}, {"rows", *rows}};
        (*moved)->audit (operator_of_the_server (), "gateway.database-moved", "", "", "",
                         json::serialize (detail));
    }
    bool kept {false};
    if (is_postgres (where))
    {
        kept = ::rename (from.c_str (), left_as.c_str ()) == 0;
        /* What SQLite keeps beside the file is of no use without it. */
        for (const char* suffix : {"-wal", "-shm"})
            ::unlink ((from + suffix).c_str ());
        if (!kept)
            std::cerr << "gcse-gateway: " << from << " could not be given the name "
                      << left_as << " (" << std::strerror (errno)
                      << "). Take it away by hand: it is no longer used.\n";
    }
    if (as_json)
    {
        json::object out {{"kind", kind}, {"rows", *rows}};
        if (kept)
            out["left"] = left_as;
        std::cout << json::serialize (out) << std::endl;
        return done_with (exit_ok);
    }
    std::cout << "The control database is now " << shown (where) << " (" << *rows
              << " rows).\n";
    if (is_postgres (where))
    {
        if (kept)
            std::cout << "The file it was in is kept as " << left_as
                      << ". Take it away when the gateway has run on the database.\n";
    }
    else
        std::cout << "The database it was in is left on the server, with what it "
                     "held. Drop it when\nthe gateway has run on the file.\n";
    return done_with (exit_ok);
}

namespace
{

/* The lock that a gateway that runs holds; -1 if one does. */
int
lock_of_the_gateway (const Config& config)
{
    auto lock {::open ((config.data_dir + "/gateway.lock").c_str (),
                       O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600)};
    if (lock >= 0 && ::flock (lock, LOCK_EX | LOCK_NB) == 0)
        return lock;
    if (lock >= 0)
        ::close (lock);
    return -1;
}

std::string
moment (int64_t seconds)
{
    char text[40] {};
    std::time_t when {static_cast<std::time_t> (seconds)};
    struct tm parts {};
    ::gmtime_r (&when, &parts);
    std::strftime (text, sizeof text, "%Y-%m-%dT%H:%M:%SZ", &parts);
    return text;
}

} // namespace

int
command_backup (int argc, char** argv)
{
    po::options_description options;
    options.add_options () ("to", po::value<std::string> (), "") ("with-key", "");
    std::string problem;
    auto given {parse (argc, argv, options, {}, problem)};
    if (!given)
        return wrong_use (problem);
    if (!given->count ("to"))
        return wrong_use ("Where the backup is written: --to DIRECTORY.");
    auto config {settings (*given)};
    if (!config)
        return failed (config.error ());
    auto made {back_up_server (*config, (*given)["to"].as<std::string> (),
                               std::time (nullptr), given->count ("with-key") != 0)};
    if (!made)
        return failed (made.error ());
    /* That it was done is in the log of the server; a log that cannot be
     * written to takes nothing from the backup. */
    if (auto store {Store::open (config->control_database ())})
        (*store)->audit (operator_of_the_server (), "gateway.backed-up", "", "", "",
                         json::serialize (json::object {
                             {"companies", made->companies.size ()},
                             {"key", made->key}}));
    if (given->count ("json"))
    {
        json::array companies;
        for (const auto& [id, name] : made->companies)
            companies.push_back (json::object {{"id", id}, {"name", name}});
        std::cout << json::serialize (json::object {
                         {"directory", made->path},
                         {"made_at", moment (made->made_at)},
                         {"size", made->size},
                         {"rows", made->rows},
                         {"key", made->key},
                         {"companies", std::move (companies)}})
                  << std::endl;
        return exit_ok;
    }
    std::cout << "The server is in " << made->path << ": the control database and "
              << made->companies.size () << " companies.\n"
              << (made->key ? "The key of the server is in it: whoever has the backup "
                              "reads what is sealed in it.\n"
                            : "The key of the server (mail.key in the data directory) "
                              "is not in it: keep that file\nwith the settings, "
                              "somewhere else than the backups.\n");
    return exit_ok;
}

int
command_restore (int argc, char** argv)
{
    po::options_description options;
    options.add_options () ("directory", po::value<std::string> (), "");
    std::string problem;
    auto given {parse (argc, argv, options, {"directory"}, problem)};
    if (!given)
        return wrong_use (problem);
    if (!given->count ("directory"))
        return wrong_use ("Which backup to read in: the directory that \"backup\" made.");
    auto config {settings (*given)};
    if (!config)
        return failed (config.error ());
    if (auto made {private_directory (config->data_dir, true)}; !made)
        return failed (made.error ());
    auto lock {lock_of_the_gateway (*config)};
    if (lock < 0)
    {
        std::cerr << "gcse-gateway: gateway.running: A gateway runs on "
                  << config->data_dir << ". Stop it first.\n";
        return exit_locked;
    }
    auto restored {restore_server (*config, (*given)["directory"].as<std::string> ())};
    if (!restored)
    {
        ::close (lock);
        return failed (restored.error ());
    }
    if (auto store {Store::open (config->control_database ())})
        (*store)->audit (operator_of_the_server (), "gateway.restored", "", "", "",
                         json::serialize (json::object {
                             {"companies", restored->companies.size ()},
                             {"made_at", moment (restored->made_at)}}));
    ::close (lock);
    if (given->count ("json"))
    {
        json::array companies;
        for (const auto& [id, name] : restored->companies)
            companies.push_back (json::object {{"id", id}, {"name", name}});
        std::cout << json::serialize (json::object {
                         {"made_at", moment (restored->made_at)},
                         {"rows", restored->rows},
                         {"roles", restored->roles},
                         {"key", restored->key},
                         {"key_missing", restored->key_missing},
                         {"companies", std::move (companies)}})
                  << std::endl;
        return exit_ok;
    }
    std::cout << "The backup of " << moment (restored->made_at) << " is read in: the "
              << "control database and " << restored->companies.size ()
              << " companies.\n";
    if (restored->key)
        std::cout << "The key of the server came with it.\n";
    if (restored->key_missing)
        std::cout << "There is no key of the server (mail.key), neither in the backup "
                     "nor in the data directory.\nWhat was sealed with it cannot be "
                     "read: the passwords of mail accounts, the secrets of sign-in\n"
                     "services and second factors. Put the file in the data directory "
                     "before the gateway is\nstarted, or enter them again.\n";
    std::cout << "Start the gateway: gcse-gateway serve.\n";
    return exit_ok;
}

} // namespace gcse::gateway
