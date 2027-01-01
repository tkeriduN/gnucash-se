// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-common.cpp
 *  @brief What the book host and the gateway share: the roles, a request
 *  and an answer, secrets and where to listen.
 */

#include <gtest/gtest.h>

#include <http-message.hpp>
#include <process.hpp>
#include <roles.hpp>
#include <secret.hpp>
#include <transport.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <boost/json.hpp>

#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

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
    EXPECT_EQ (administrator.size (), 23u);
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
    /* What is not UTF-8 is no text: a byte that begins nothing, one that is
     * left hanging, "/" written with two bytes, half of a pair of UTF-16,
     * and what is beyond the last character there is. */
    for (const char* wrong : {"%FF", "a%C3", "%E2%82", "%C0%AF", "%E0%80%AF",
                              "%ED%A0%80", "%F4%90%80%80", "%80"})
        EXPECT_FALSE (url_decode (wrong)) << wrong;
    EXPECT_EQ (url_decode ("%E2%82%AC%F0%9F%A7%BE"), "\xe2\x82\xac\xf0\x9f\xa7\xbe");
    EXPECT_FALSE (parse_query ("note=%FF"));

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

TEST (Messages, only_a_few_addresses_take_files)
{
    auto upload {[] (const char* method, const char* path)
                 {
                     Request request;
                     request.method = method;
                     request.path = path;
                     return is_upload (request);
                 }};
    EXPECT_TRUE (upload ("POST", "/api/v1/companies/abc/documents"));
    EXPECT_TRUE (upload ("POST", "/api/v1/companies/abc/sie/check"));
    EXPECT_TRUE (upload ("POST", "/api/v1/companies/abc/sie/imports"));
    for (const char* path :
         {"/api/v1/companies/abc/documents/", "/api/v1/companies/abc/documents/check",
          "/api/v1/companies/abc/x/documents", "/api/v1/companies//documents",
          "/api/v1/companies/documents", "/api/v1/documents", "/documents",
          "/api/v1/companies/abc/vouchers", "/API/v1/companies/abc/documents",
          "/api/v1/companies/abc/sie", "/api/v1/companies/abc/sie/imports/1",
          "/api/v1/companies/sie/check", "/api/v1/companies//sie/check", ""})
        EXPECT_FALSE (upload ("POST", path)) << path;
    EXPECT_TRUE (upload ("POST", "/api/v1/companies/abc/bank-accounts/7/statement-check"));
    EXPECT_TRUE (upload ("POST", "/api/v1/companies/abc/bank-accounts/7/statements"));
    for (const char* path :
         {"/api/v1/companies/abc/bank-accounts", "/api/v1/companies/abc/bank-accounts/7",
          "/api/v1/companies/abc/bank-accounts//statements",
          "/api/v1/companies/abc/bank-accounts/statements",
          "/api/v1/companies/abc/bank-accounts/7/statements/",
          "/api/v1/companies/abc/bank-accounts/7/statements/1",
          "/api/v1/companies/abc/bank-accounts/7/8/statements",
          "/api/v1/companies/abc/bank-statements",
          "/api/v1/companies/bank-accounts/7/statements"})
        EXPECT_FALSE (upload ("POST", path)) << path;
    EXPECT_FALSE (upload ("PUT", "/api/v1/companies/abc/bank-accounts/7/statements"));
    EXPECT_TRUE (upload ("PUT", "/api/v1/companies/abc/invoice-settings/logo"));
    EXPECT_FALSE (upload ("PUT", "/api/v1/companies/abc/invoice-settings"));
    EXPECT_FALSE (upload ("POST", "/api/v1/companies/abc/invoice-settings/logo"));
    EXPECT_FALSE (upload ("PUT", "/api/v1/companies/abc/documents"));
    EXPECT_FALSE (upload ("GET", "/api/v1/companies/abc/documents"));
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
    /* Every address of the machine only when that is asked for, as it is
     * for a gateway in a container. */
    auto network {parse_listen ("0.0.0.0:8743", true)};
    ASSERT_TRUE (network);
    EXPECT_TRUE (network->every_address);
    EXPECT_EQ (network->port, 8743);
    EXPECT_FALSE (parse_listen ("127.0.0.1:8743", true)->every_address);
    for (const char* refused : {"192.168.1.1:80", "[::]:80", "example.org:80", "0.0.0.0"})
        EXPECT_FALSE (parse_listen (refused, true)) << refused;
    /* A path has to fit in the address of a socket. */
    EXPECT_TRUE (parse_listen ("unix:" + std::string (100, 'a')));
    EXPECT_FALSE (parse_listen ("unix:" + std::string (101, 'a')));
}

/* --- Bodies that are left for the handler to ask for ------------------- */

namespace
{

/* A listener on the loopback, with a network thread of its own. */
class Served
{
public:
    Served (TransportLimits limits, Listener::Handler handler)
        : m_listener {m_net, [&limits] { limits.log = false; return limits; } ()}
    {
        Listen where;
        auto listening {m_listener.listen (where)};
        EXPECT_TRUE (listening.has_value ());
        m_port = std::stoi (listening->substr (listening->rfind (':') + 1));
        m_listener.leave_body ([] (const Request& request)
                               {
                                   EXPECT_TRUE (request.body.empty ());
                                   return request.path == "/large";
                               });
        m_listener.start (std::move (handler));
        m_thread = std::thread {[this] { m_net.run (); }};
    }
    ~Served ()
    {
        boost::asio::post (m_net, [this] { m_listener.stop ([] {}); });
        m_thread.join ();
    }
    int port () const { return m_port; }

private:
    boost::asio::io_context m_net;
    Listener m_listener;
    std::thread m_thread;
    int m_port = 0;
};

/* A client that says exactly what it is told to, at its own pace. */
class Client
{
public:
    explicit Client (int port) : m_socket {::socket (AF_INET, SOCK_STREAM, 0)}
    {
        sockaddr_in where {};
        where.sin_family = AF_INET;
        where.sin_port = htons (static_cast<uint16_t> (port));
        where.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
        EXPECT_EQ (::connect (m_socket, reinterpret_cast<sockaddr*> (&where),
                              sizeof where), 0);
        timeval patience {10, 0};
        ::setsockopt (m_socket, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof patience);
    }
    ~Client () { ::close (m_socket); }
    Client (const Client&) = delete;
    Client& operator= (const Client&) = delete;

    /* False if the server has closed the connection. */
    bool say (const std::string& text)
    {
        size_t said = 0;
        while (said < text.size ())
        {
            auto count {::send (m_socket, text.data () + said, text.size () - said,
                                MSG_NOSIGNAL)};
            if (count <= 0)
                return false;
            said += static_cast<size_t> (count);
        }
        return true;
    }

    /* What comes until @a mark has come, or until the connection closes. */
    std::string hear (const std::string& mark = "", size_t at_a_time = 65536)
    {
        std::string heard;
        std::vector<char> piece (at_a_time);
        while (mark.empty () || heard.find (mark) == std::string::npos)
        {
            auto count {::recv (m_socket, piece.data (), piece.size (), 0)};
            if (count <= 0)
                break;
            heard.append (piece.data (), static_cast<size_t> (count));
        }
        return heard;
    }

private:
    int m_socket;
};

std::string
post (const std::string& path, size_t length, const std::string& more = "")
{
    return "POST " + path + " HTTP/1.1\r\nHost: x\r\nContent-Length: " +
        std::to_string (length) + "\r\n" + more + "\r\n";
}

Response
saying (int status, std::string body)
{
    Response response;
    response.status = status;
    response.body = std::move (body);
    return response;
}

/* Asks for the body, and says how long it was and what it ends with. */
void
read_and_say (std::shared_ptr<Exchange> exchange)
{
    if (!exchange->body_pending ())
        return exchange->respond (saying (
            200, "whole " + std::to_string (exchange->take_body ().size ()) + "!"));
    switch (exchange->read_body ([exchange]
                                 {
                                     auto body {exchange->take_body ()};
                                     exchange->respond (saying (
                                         200, "left " + std::to_string (body.size ()) +
                                             body.substr (body.size () - 1) + "!"));
                                 }))
    {
    case BodyRead::Reading: return;
    case BodyRead::NoLength: return exchange->respond (saying (411, "no length!"));
    case BodyRead::TooLarge: return exchange->respond (saying (413, "too large!"));
    case BodyRead::Busy: return exchange->respond (saying (503, "busy!"));
    }
}

TransportLimits
for_files ()
{
    TransportLimits limits;
    limits.large_body = 5 * 1024 * 1024;
    limits.large_bodies = 8 * 1024 * 1024;
    return limits;
}

} // namespace

TEST (LargeBodies, are_read_when_the_handler_asks)
{
    Served served {for_files (), read_and_say};
    Client client {served.port ()};
    std::string body (4 * 1024 * 1024, 'a');
    body.back () = 'z';
    ASSERT_TRUE (client.say (post ("/large", body.size ()) + body));
    auto heard {client.hear ("!")};
    EXPECT_NE (heard.find ("200 OK"), std::string::npos) << heard;
    EXPECT_NE (heard.find ("left 4194304z!"), std::string::npos) << heard;

    /* The connection goes on: with a request of the usual kind, and with
     * one that was to be left but has no body. */
    ASSERT_TRUE (client.say (post ("/other", 5) + "hello"));
    EXPECT_NE (client.hear ("!").find ("whole 5!"), std::string::npos);
    ASSERT_TRUE (client.say (post ("/large", 0)));
    EXPECT_NE (client.hear ("!").find ("whole 0!"), std::string::npos);
}

TEST (LargeBodies, the_handler_can_answer_before_anything_is_sent)
{
    Served served {for_files (), [] (std::shared_ptr<Exchange> exchange)
                                 {
                                     EXPECT_TRUE (exchange->body_pending ());
                                     exchange->respond (saying (401, "who are you!"));
                                 }};
    Client client {served.port ()};
    /* Only the headers: the answer does not wait for the body, and is the
     * last thing on the connection. */
    ASSERT_TRUE (client.say (post ("/large", 4 * 1024 * 1024)));
    auto heard {client.hear ()};
    EXPECT_NE (heard.find ("401"), std::string::npos) << heard;
    EXPECT_NE (heard.find ("Connection: close"), std::string::npos) << heard;

    /* A client that sends without looking gets the answer too. */
    Client eager {served.port ()};
    eager.say (post ("/large", 2 * 1024 * 1024) + std::string (2 * 1024 * 1024, 'a'));
    EXPECT_NE (eager.hear ().find ("401"), std::string::npos);
}

TEST (LargeBodies, have_limits_of_their_own)
{
    Served served {for_files (), read_and_say};
    {
        Client client {served.port ()};
        ASSERT_TRUE (client.say (post ("/large", 5 * 1024 * 1024 + 1)));
        EXPECT_NE (client.hear ().find ("413"), std::string::npos);
    }
    {
        Client client {served.port ()};
        ASSERT_TRUE (client.say ("POST /large HTTP/1.1\r\nHost: x\r\n"
                                 "Transfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n"));
        EXPECT_NE (client.hear ().find ("411"), std::string::npos);
    }
    /* Other requests take no more than they did, however it is sent. */
    {
        Client client {served.port ()};
        client.say (post ("/other", 1024 * 1024 + 1));
        EXPECT_NE (client.hear ().find ("413"), std::string::npos);
    }
    {
        Client client {served.port ()};
        ASSERT_TRUE (client.say ("POST /other HTTP/1.1\r\nHost: x\r\n"
                                 "Transfer-Encoding: chunked\r\n\r\n180000\r\n"));
        client.say (std::string (0x180000, 'a') + "\r\n0\r\n\r\n");
        EXPECT_NE (client.hear ().find ("413"), std::string::npos);
    }
}

TEST (LargeBodies, are_held_up_to_a_sum)
{
    Served served {for_files (), read_and_say};
    const size_t half {4 * 1024 * 1024};
    Client first {served.port ()};
    Client second {served.port ()};
    ASSERT_TRUE (first.say (post ("/large", half) + "a"));
    ASSERT_TRUE (second.say (post ("/large", half) + "a"));
    /* Both are on their way in, and there is no room for a third. The two
     * are counted when their headers are read, which may take a moment. */
    std::string heard;
    for (int i = 0; i < 100 && heard.find ("503") == std::string::npos; ++i)
    {
        Client third {served.port ()};
        ASSERT_TRUE (third.say (post ("/large", 100) + std::string (100, 'a')));
        heard = third.hear ("!");
    }
    EXPECT_NE (heard.find ("busy!"), std::string::npos) << heard;
    /* One that is finished, and one that goes away, leave their room. */
    ASSERT_TRUE (first.say (std::string (half - 1, 'b')));
    EXPECT_NE (first.hear ("!").find ("left 4194304b!"), std::string::npos);
    Client fourth {served.port ()};
    ASSERT_TRUE (fourth.say (post ("/large", half) + std::string (half, 'c')));
    EXPECT_NE (fourth.hear ("!").find ("left 4194304c!"), std::string::npos);
}

TEST (LargeBodies, a_client_may_ask_before_it_sends)
{
    Served served {for_files (), read_and_say};
    Client client {served.port ()};
    ASSERT_TRUE (client.say (post ("/large", 3, "Expect: 100-continue\r\n")));
    EXPECT_NE (client.hear ("\r\n\r\n").find ("100 Continue"), std::string::npos);
    ASSERT_TRUE (client.say ("abc"));
    EXPECT_NE (client.hear ("!").find ("left 3c!"), std::string::npos);
}

TEST (LargeBodies, take_as_long_as_they_get_further)
{
    auto limits {for_files ()};
    limits.read = std::chrono::milliseconds {300};
    limits.stall = std::chrono::milliseconds {400};
    Served served {limits, read_and_say};
    {
        /* Slower in all than a request may be, but never at a stop. */
        Client client {served.port ()};
        ASSERT_TRUE (client.say (post ("/large", 10)));
        for (int i = 0; i < 10; ++i)
        {
            std::this_thread::sleep_for (std::chrono::milliseconds {100});
            ASSERT_TRUE (client.say (std::string (1, static_cast<char> ('a' + i))));
        }
        EXPECT_NE (client.hear ("!").find ("left 10j!"), std::string::npos);
    }
    {
        /* One that stops is not waited for. */
        Client client {served.port ()};
        ASSERT_TRUE (client.say (post ("/large", 10) + "abc"));
        auto begun {std::chrono::steady_clock::now ()};
        EXPECT_EQ (client.hear (), "");
        EXPECT_LT (std::chrono::steady_clock::now () - begun,
                   std::chrono::seconds {5});
    }
}

TEST (LargeAnswers, are_sent_as_fast_as_they_are_read)
{
    auto limits {for_files ()};
    limits.write = std::chrono::milliseconds {300};
    limits.stall = std::chrono::milliseconds {2000};
    const size_t size {24 * 1024 * 1024};
    Served served {limits, [size] (std::shared_ptr<Exchange> exchange)
                           {
                               exchange->respond (saying (
                                   200, std::string (size, 'a') + "!"));
                           }};
    Client client {served.port ()};
    ASSERT_TRUE (client.say ("GET /file HTTP/1.1\r\nHost: x\r\n\r\n"));
    /* Longer than an answer may otherwise take, before anything is read. */
    std::this_thread::sleep_for (std::chrono::milliseconds {700});
    auto heard {client.hear ("!", 256 * 1024)};
    auto head {heard.find ("\r\n\r\n")};
    ASSERT_NE (head, std::string::npos);
    EXPECT_EQ (heard.size () - head - 4, size + 1);
    /* And the connection goes on. */
    ASSERT_TRUE (client.say ("GET /file HTTP/1.1\r\nHost: x\r\n\r\n"));
    EXPECT_GT (client.hear ("!", 256 * 1024).size (), size);
}

/* Starting another program (process.hpp). */

namespace
{

gcse::Spawn
shell (const std::string& command)
{
    gcse::Spawn spawn;
    spawn.program = "/bin/sh";
    spawn.arguments = {"-c", command};
    spawn.environment = {{"PATH", "/usr/local/bin:/usr/bin:/bin"}};
    return spawn;
}

struct Directory
{
    std::filesystem::path path;
    Directory ()
    {
        std::string pattern {
            (std::filesystem::temp_directory_path () / "gcse-common-XXXXXX").string ()};
        path = ::mkdtemp (pattern.data ());
    }
    ~Directory ()
    {
        std::error_code ignored;
        std::filesystem::remove_all (path, ignored);
    }
};

} // namespace

TEST (Process, is_found_in_the_path_or_left_as_it_was)
{
    auto found {gcse::find_program ("sh")};
    EXPECT_EQ (found.front (), '/');
    EXPECT_EQ (::access (found.c_str (), X_OK), 0);
    EXPECT_EQ (gcse::find_program ("/bin/sh"), "/bin/sh");
    EXPECT_EQ (gcse::find_program ("gcse-no-such-program"), "gcse-no-such-program");
    gcse::Spawn missing;
    missing.program = "gcse-no-such-program";
    EXPECT_FALSE (gcse::run (missing, std::chrono::seconds {5}));
}

TEST (Process, finds_what_was_installed_with_it_from_where_it_is)
{
    /* This program is in a directory below the one that the build made its
     * tree in, as an installed one is in PREFIX/bin: what is beside that
     * directory is found, and what is not there is not made up. */
    std::error_code unknown;
    auto self {std::filesystem::read_symlink ("/proc/self/exe", unknown)};
    ASSERT_FALSE (unknown);
    auto own_directory {self.parent_path ().filename ().string ()};
    auto found {gcse::installed (own_directory)};
    EXPECT_EQ (found, self.parent_path ().string ());
    EXPECT_EQ (gcse::installed (own_directory + "/" + self.filename ().string ()), self.string ());
    EXPECT_EQ (gcse::installed ("share/gcse-nothing-is-here"), "");
}

TEST (Process, gets_the_environment_that_is_written_out_and_no_other)
{
    ::setenv ("GCSE_TEST_NOT_FOR_A_CHILD", "secret", 1);
    auto spawn {shell ("echo \"$ONE-$GCSE_TEST_NOT_FOR_A_CHILD-\"; echo wrong >&2; exit 7")};
    spawn.environment.emplace_back ("ONE", "1");
    auto finished {gcse::run (spawn, std::chrono::seconds {10})};
    ::unsetenv ("GCSE_TEST_NOT_FOR_A_CHILD");
    ASSERT_TRUE (finished) << finished.error ();
    EXPECT_EQ (finished->out, "1--\n");
    EXPECT_EQ (finished->err, "wrong\n");
    EXPECT_EQ (finished->ended.code, 7);
    EXPECT_EQ (finished->ended.signal, 0);
    EXPECT_FALSE (finished->stopped);
}

TEST (Process, works_in_the_directory_it_is_given)
{
    Directory directory;
    auto spawn {shell ("pwd; echo here > made")};
    spawn.directory = directory.path.string ();
    auto finished {gcse::run (spawn, std::chrono::seconds {10})};
    ASSERT_TRUE (finished) << finished.error ();
    EXPECT_EQ (finished->out, directory.path.string () + "\n");
    EXPECT_TRUE (std::filesystem::exists (directory.path / "made"));

    /* A directory that is not there: the program is not run at all. */
    spawn.directory = (directory.path / "none").string ();
    EXPECT_FALSE (gcse::run (spawn, std::chrono::seconds {10}));
}

TEST (Process, is_stopped_at_the_time_limit)
{
    auto started {std::chrono::steady_clock::now ()};
    auto stopped {gcse::run_to_end (shell ("sleep 30"), std::chrono::milliseconds {200})};
    ASSERT_TRUE (stopped) << stopped.error ();
    EXPECT_TRUE (stopped->stopped);
    EXPECT_EQ (stopped->ended.signal, SIGKILL);
    EXPECT_LT (std::chrono::steady_clock::now () - started, std::chrono::seconds {10});

    /* run() says the same as an error. */
    auto refused {gcse::run (shell ("sleep 30"), std::chrono::milliseconds {200})};
    ASSERT_FALSE (refused);
    EXPECT_NE (refused.error ().find ("too long"), std::string::npos);
}

TEST (Process, is_held_to_its_limits)
{
    Directory directory;

    /* A file larger than it may write. */
    auto writer {shell ("head -c 200000 /dev/zero > large")};
    writer.directory = directory.path.string ();
    writer.limits.file_size = 4096;
    auto wrote {gcse::run (writer, std::chrono::seconds {10})};
    ASSERT_TRUE (wrote) << wrote.error ();
    EXPECT_TRUE (wrote->ended.signal == SIGXFSZ || wrote->ended.code != 0);
    EXPECT_LE (std::filesystem::file_size (directory.path / "large"), 4096u);

    /* More processor time than it may use. */
    auto spinner {shell ("while :; do :; done")};
    spinner.limits.cpu_seconds = 1;
    auto started {std::chrono::steady_clock::now ()};
    auto spun {gcse::run_to_end (spinner, std::chrono::seconds {20})};
    ASSERT_TRUE (spun) << spun.error ();
    EXPECT_FALSE (spun->stopped);
    EXPECT_NE (spun->ended.signal, 0);
    EXPECT_LT (std::chrono::steady_clock::now () - started, std::chrono::seconds {15});

    /* More memory than it may have: dd asks for its block at once. */
    auto large {shell ("dd if=/dev/zero of=/dev/null bs=512M count=1 2>/dev/null")};
    auto without {gcse::run (large, std::chrono::seconds {20})};
    ASSERT_TRUE (without) << without.error ();
    EXPECT_EQ (without->ended.code, 0);
    large.limits.memory = std::uint64_t {128} << 20;
    auto within {gcse::run (large, std::chrono::seconds {20})};
    ASSERT_TRUE (within) << within.error ();
    EXPECT_NE (within->ended.code, 0);

    /* The lowest priority. */
    auto polite {shell ("nice")};
    polite.limits.low_priority = true;
    auto said {gcse::run (polite, std::chrono::seconds {10})};
    ASSERT_TRUE (said) << said.error ();
    EXPECT_EQ (said->out, "19\n");
}
