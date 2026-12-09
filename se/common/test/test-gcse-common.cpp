// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-common.cpp
 *  @brief What the book host and the gateway share: the roles, a request
 *  and an answer, secrets and where to listen.
 */

#include <gtest/gtest.h>

#include <http-message.hpp>
#include <roles.hpp>
#include <secret.hpp>
#include <transport.hpp>

#include <boost/json.hpp>

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <set>

using namespace gcse::http;

namespace
{

const std::vector<Role> roles {Role::Administrator, Role::Accountant, Role::Clerk,
                               Role::Reader};

bool
has (const std::vector<std::string>& names, const std::string& name)
{
    return std::find (names.begin (), names.end (), name) != names.end ();
}

} // namespace

TEST (Roles, have_names_that_are_read_back)
{
    for (auto role : roles)
        EXPECT_EQ (parse_role (role_name (role)), role);
    EXPECT_FALSE (parse_role ("owner"));
    EXPECT_FALSE (parse_role (""));
    EXPECT_FALSE (parse_role ("Administrator"));
}

TEST (Roles, each_may_do_what_the_one_below_may_and_more)
{
    /* The table as people are told it: a reader reads, a clerk also
     * enters vouchers, an accountant also posts and corrects, and only
     * the administrator changes the company itself. */
    auto reader {permission_names (Role::Reader)};
    auto clerk {permission_names (Role::Clerk)};
    auto accountant {permission_names (Role::Accountant)};
    auto administrator {permission_names (Role::Administrator)};

    EXPECT_TRUE (has (reader, "vouchers.read"));
    EXPECT_TRUE (has (reader, "history.read"));
    EXPECT_FALSE (has (reader, "vouchers.write"));
    EXPECT_TRUE (has (clerk, "vouchers.write"));
    EXPECT_FALSE (has (clerk, "posting.lock"));
    EXPECT_FALSE (has (clerk, "history.read"));
    EXPECT_TRUE (has (accountant, "posting.lock"));
    EXPECT_TRUE (has (accountant, "posting.correct"));
    EXPECT_TRUE (has (accountant, "accounts.write"));
    EXPECT_FALSE (has (accountant, "company.write"));
    EXPECT_TRUE (has (administrator, "company.write"));

    /* The names are the ones of the table, each once, and never the two
     * that are no permission in a company. */
    for (auto role : roles)
    {
        auto names {permission_names (role)};
        EXPECT_EQ (std::set<std::string> (names.begin (), names.end ()).size (),
                   names.size ());
        EXPECT_FALSE (has (names, ""));
        EXPECT_FALSE (has (names, "session"));
        for (const auto& name : names)
            EXPECT_TRUE (has (administrator, name) || name == "history.read")
                << name;
    }
    EXPECT_EQ (administrator.size (), 15u);
}

TEST (Roles, the_lower_of_two_is_the_one_that_may_do_less)
{
    EXPECT_EQ (lower_role (Role::Administrator, Role::Reader), Role::Reader);
    EXPECT_EQ (lower_role (Role::Reader, Role::Administrator), Role::Reader);
    EXPECT_EQ (lower_role (Role::Accountant, Role::Clerk), Role::Clerk);
    EXPECT_EQ (lower_role (Role::Administrator, Role::Accountant), Role::Accountant);
    for (auto role : roles)
        EXPECT_EQ (lower_role (role, role), role);
}

TEST (Secrets, are_long_random_and_compared_whole)
{
    auto one {secret_hex (32)};
    auto other {secret_hex (32)};
    EXPECT_EQ (one.size (), 64u);
    EXPECT_NE (one, other);
    EXPECT_EQ (one.find_first_not_of ("0123456789abcdef"), std::string::npos);

    EXPECT_TRUE (same_secret (one, one));
    EXPECT_FALSE (same_secret (one, other));
    EXPECT_FALSE (same_secret (one.substr (0, 63), one));
    EXPECT_FALSE (same_secret (one + "0", one));
    EXPECT_FALSE (same_secret ("", one));
    /* Nothing is the same as no secret at all. */
    EXPECT_FALSE (same_secret ("", ""));
    EXPECT_FALSE (same_secret (one, ""));
}

TEST (Secrets, are_written_for_this_user_alone)
{
    char directory[] {"/tmp/gcse-common-XXXXXX"};
    ASSERT_NE (::mkdtemp (directory), nullptr);
    auto path {std::string {directory} + "/secret"};

    ASSERT_TRUE (write_private (path, "one\n"));
    struct stat status {};
    ASSERT_EQ (::stat (path.c_str (), &status), 0);
    EXPECT_EQ (status.st_mode & 0777, 0600u);

    /* A file that is there is replaced, also one that others could read. */
    ASSERT_EQ (::chmod (path.c_str (), 0644), 0);
    ASSERT_TRUE (write_private (path, "two\n"));
    ASSERT_EQ (::stat (path.c_str (), &status), 0);
    EXPECT_EQ (status.st_mode & 0777, 0600u);
    std::string content;
    std::getline (std::ifstream {path}, content);
    EXPECT_EQ (content, "two");

    /* A link is not followed to what it points at: the link is replaced. */
    auto target {std::string {directory} + "/target"};
    ASSERT_TRUE (write_private (target, "kept\n"));
    ::unlink (path.c_str ());
    ASSERT_EQ (::symlink (target.c_str (), path.c_str ()), 0);
    ASSERT_TRUE (write_private (path, "three\n"));
    std::getline (std::ifstream {target}, content);
    EXPECT_EQ (content, "kept");
    ASSERT_EQ (::lstat (path.c_str (), &status), 0);
    EXPECT_TRUE (S_ISREG (status.st_mode));

    /* Where nothing can be written, that is said. */
    EXPECT_FALSE (write_private (std::string {directory} + "/none/secret", "x"));

    ::unlink (path.c_str ());
    ::unlink (target.c_str ());
    ::rmdir (directory);
}

TEST (Messages, a_problem_says_what_and_where)
{
    auto response {problem (422, "voucher.unbalanced", "It does not balance.",
                            "lines", "abc")};
    EXPECT_EQ (response.status, 422);
    auto body {boost::json::parse (response.body).as_object ()};
    EXPECT_EQ (body.at ("code").as_string (), "voucher.unbalanced");
    EXPECT_EQ (body.at ("status").as_int64 (), 422);
    EXPECT_EQ (body.at ("field").as_string (), "lines");
    EXPECT_EQ (body.at ("request_id").as_string (), "abc");
    EXPECT_EQ (body.at ("title").as_string (), "Unprocessable Content");

    /* What is not known is left out, and some answers say more. */
    auto busy {problem (503, "server.busy", "")};
    auto without {boost::json::parse (busy.body).as_object ()};
    EXPECT_FALSE (without.contains ("detail"));
    EXPECT_FALSE (without.contains ("field"));
    EXPECT_FALSE (without.contains ("request_id"));
    auto header {[] (const Response& answer, const std::string& name)
                 {
                     for (const auto& [key, value] : answer.headers)
                         if (key == name)
                             return value;
                     return std::string {};
                 }};
    EXPECT_EQ (header (busy, "Retry-After"), "1");
    EXPECT_EQ (header (problem (401, "auth.required", ""), "WWW-Authenticate"),
               "Bearer");
    EXPECT_EQ (header (busy, "Content-Type"), "application/problem+json");

    /* Every answer is kept from caches and from other sites. */
    finish_response (busy, "r1");
    EXPECT_EQ (header (busy, "Cache-Control"), "no-store");
    EXPECT_EQ (header (busy, "X-Content-Type-Options"), "nosniff");
    EXPECT_EQ (header (busy, "Cross-Origin-Resource-Policy"), "same-origin");
    EXPECT_EQ (header (busy, "X-Request-Id"), "r1");
}

TEST (Messages, an_address_is_decoded_or_refused)
{
    EXPECT_EQ (url_decode ("a%20b+c"), "a b c");
    EXPECT_EQ (url_decode ("%C3%A5"), "\xc3\xa5");
    EXPECT_FALSE (url_decode ("%"));
    EXPECT_FALSE (url_decode ("%2"));
    EXPECT_FALSE (url_decode ("%zz"));
    /* A NUL would end the text for some of those who read it. */
    EXPECT_FALSE (url_decode ("a%00b"));

    auto query {parse_query ("from=2026-01-01&text=hyra+jan&empty=&flag")};
    ASSERT_TRUE (query);
    EXPECT_EQ (query->at ("from"), "2026-01-01");
    EXPECT_EQ (query->at ("text"), "hyra jan");
    EXPECT_EQ (query->at ("empty"), "");
    EXPECT_EQ (query->at ("flag"), "");
    EXPECT_FALSE (parse_query ("=value"));
    EXPECT_FALSE (parse_query ("a=%00"));
    EXPECT_TRUE (parse_query ("")->empty ());
}

TEST (Messages, keys_and_ids_are_short_and_plain)
{
    EXPECT_TRUE (valid_key ("12345678"));
    EXPECT_TRUE (valid_key ("a.b_c~d-E9"));
    EXPECT_FALSE (valid_key ("1234567"));
    EXPECT_FALSE (valid_key (std::string (129, 'a')));
    EXPECT_FALSE (valid_key ("with space"));
    EXPECT_FALSE (valid_key ("new\nline1"));

    EXPECT_TRUE (valid_request_id ("a"));
    EXPECT_TRUE (valid_request_id ("req-1.2_3"));
    EXPECT_FALSE (valid_request_id (""));
    EXPECT_FALSE (valid_request_id (std::string (65, 'a')));
    EXPECT_FALSE (valid_request_id ("a b"));
    EXPECT_FALSE (valid_request_id ("a\r\nX-Injected: 1"));
    EXPECT_FALSE (valid_request_id ("a~b"));

    EXPECT_EQ (rfc3339 (0), "1970-01-01T00:00:00Z");
    EXPECT_EQ (rfc3339 (1796601600), "2026-12-07T00:00:00Z");
}

TEST (Listening, is_on_this_machine_only)
{
    auto socket {parse_listen ("unix:/run/gcse/a.sock")};
    ASSERT_TRUE (socket);
    EXPECT_TRUE (socket->unix_socket);
    EXPECT_EQ (socket->path, "/run/gcse/a.sock");
    auto loopback {parse_listen ("127.0.0.1:8743")};
    ASSERT_TRUE (loopback);
    EXPECT_FALSE (loopback->unix_socket);
    EXPECT_EQ (loopback->port, 8743);
    EXPECT_EQ (parse_listen ("localhost:0")->port, 0);

    for (const char* refused :
         {"0.0.0.0:80", "192.168.1.1:80", "[::]:80", "example.org:80", ":80",
          "127.0.0.1", "127.0.0.1:", "127.0.0.1:65536", "127.0.0.1:8o", "unix:",
          "127.0.0.1:123456", ""})
        EXPECT_FALSE (parse_listen (refused)) << refused;
    /* A path has to fit in the address of a socket. */
    EXPECT_TRUE (parse_listen ("unix:" + std::string (100, 'a')));
    EXPECT_FALSE (parse_listen ("unix:" + std::string (101, 'a')));
}
