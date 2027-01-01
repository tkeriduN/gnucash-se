// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-http.cpp
 *  @brief The book host without its sockets: requests handed to
 *  gcse::http::App and the answers it gives, against a real company in
 *  SQLite.
 */

#include <glib.h>
#include <glib/gstdio.h>

#include <catalog.hpp>
#include <gcse-http.hpp>
#include <invoicing.hpp>
#include <pdf.hpp>
#include <static.hpp>

#include <boost/json.hpp>
#include <gtest/gtest.h>

#include <chrono>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <string>
#include <vector>

#include <sys/stat.h>

using namespace gcse::http;
namespace json = boost::json;

static std::string test_language {"sv"};

/* As in test-gcse-core: Swedish where the system has it. */
class ProcessEnvironment : public ::testing::Environment
{
public:
    void SetUp () override
    {
        /* The command layer checks its registers against the books at
         * every answer, and ends the process if they differ. */
        g_setenv ("GCSE_CHECK_REGISTERS", "1", FALSE);
        bool english {g_strcmp0 (g_getenv ("GCSE_TEST_LANGUAGE"), "en") == 0};
        auto swedish {english
                          ? gcse::init_process ({"en", "Europe/Stockholm"})
                          : gcse::init_process ({"sv", "Europe/Stockholm"})};
        if (english || (!swedish && !g_getenv ("GCSE_REQUIRE_SV")))
        {
            test_language = "en";
            ASSERT_TRUE (gcse::init_process ({"en", "Europe/Stockholm"}));
        }
        else
            ASSERT_TRUE (swedish.has_value ()) << swedish.error ().message;
    }
};

static const auto process_environment [[maybe_unused]] {
    ::testing::AddGlobalTestEnvironment (new ProcessEnvironment)};

namespace
{

const std::string token {"0123456789abcdef0123456789abcdef"};
const std::string authority {"127.0.0.1:8123"};

struct Answer
{
    Response response;
    json::value body;

    int status () const { return response.status; }
    std::string header (const std::string& name) const
    {
        for (const auto& [key, value] : response.headers)
            if (key == name)
                return value;
        return "";
    }
    /* A text at the top of the body, or "". */
    std::string text (const char* name) const
    {
        if (!body.is_object ())
            return "";
        auto found {body.as_object ().if_contains (name)};
        return found && found->is_string () ? std::string {found->as_string ()}
                                            : "";
    }
    std::string code () const { return text ("code"); }
    std::string etag () const { return text ("etag"); }
    const json::array& items () const
    {
        return body.as_object ().at ("items").as_array ();
    }
};

using Headers = std::map<std::string, std::string>;

class HttpTest : public ::testing::Test
{
protected:
    void SetUp () override
    {
        m_dir = g_dir_make_tmp ("gcse-http-XXXXXX", nullptr);
        ASSERT_NE (m_dir, nullptr);
        m_uri = std::string {"sqlite3://"} + m_dir + "/book.gnucash";
        auto created {gcse::Company::create (
            m_uri, {"Testbolaget AB", "556000-0000", "SEK", 1, 1, test_language})};
        ASSERT_TRUE (created.has_value ()) << created.error ().code;
        m_company = std::move (*created);

        Config config;
        config.trust_headers = true;
        config.token = token;
        config.authority = authority;
        config.openapi_file = GCSE_OPENAPI_FILE;
        auto catalog {Catalog::load (gcse::data_directory () + "/se")};
        ASSERT_TRUE (catalog.has_value ()) << catalog.error ();
        config.catalog = *catalog;
        config.language = test_language;
        m_app = std::make_unique<App> (config);
        m_id = m_company->info ()->id;
        m_app->set_company (m_id);
        m_base = "/api/v1/companies/" + m_id;

        for (auto [number, name, type] :
             {std::array {"1930", "Företagskonto", "bank"},
              std::array {"2099", "Årets resultat", "equity"},
              std::array {"3001", "Försäljning", "income"},
              std::array {"5010", "Lokalhyra", "expense"},
              std::array {"8999", "Årets resultat", "expense"}})
        {
            auto made {post ("/accounts",
                             json::object {{"number", number},
                                           {"name", name},
                                           {"type", type}})};
            ASSERT_EQ (made.status (), 201) << made.response.body;
            m_accounts[number] = made.text ("id");
        }
    }

    void TearDown () override
    {
        m_app.reset ();
        m_company.reset ();
        if (!m_dir)
            return;
        auto dir {g_dir_open (m_dir, 0, nullptr)};
        while (auto name = dir ? g_dir_read_name (dir) : nullptr)
        {
            auto file {g_build_filename (m_dir, name, nullptr)};
            g_unlink (file);
            g_free (file);
        }
        if (dir)
            g_dir_close (dir);
        g_rmdir (m_dir);
        g_free (m_dir);
    }

    /* A request as the transport would hand it over. @a target is the
     * path below the company, or a whole path if it starts with /api. */
    Request request (const std::string& method, const std::string& target,
                     const std::string& body, const Headers& headers) const
    {
        Request made;
        made.method = method;
        auto whole {target.rfind ("/api", 0) == 0 ? target : m_base + target};
        auto mark {whole.find ('?')};
        made.path = whole.substr (0, mark);
        if (mark != std::string::npos)
            made.query = *parse_query (whole.substr (mark + 1));
        made.body = body;
        made.headers = headers;
        if (!body.empty () && !made.headers.count ("content-type"))
            made.headers["content-type"] = "application/json";
        return made;
    }

    Answer send (const Request& made)
    {
        Answer answer;
        answer.response = m_app->handle (made, *m_company);
        std::error_code failure;
        if (!answer.response.body.empty ())
            answer.body = json::parse (answer.response.body, failure);
        return answer;
    }

    /* Over the Unix socket, as the gateway: the role in a header. */
    Answer call (const std::string& method, const std::string& target,
                 const std::string& body = "", Headers headers = {},
                 const std::string& role = "administrator")
    {
        headers["x-gcse-user"] = "anna";
        headers["x-gcse-role"] = role;
        auto made {request (method, target, body, headers)};
        made.local_socket = true;
        return send (made);
    }

    /* Over TCP, with what the caller chose to send. */
    Answer tcp (const std::string& method, const std::string& target,
                Headers headers = {}, const std::string& body = "")
    {
        if (!headers.count ("host"))
            headers["host"] = authority;
        return send (request (method, target, body, headers));
    }

    Answer get (const std::string& target, const Headers& headers = {})
    {
        return call ("GET", target, "", headers);
    }

    Answer post (const std::string& target, const json::value& body,
                 const Headers& headers = {})
    {
        return call ("POST", target, json::serialize (body), headers);
    }

    json::object voucher (const std::string& date, const std::string& amount,
                          const std::string& debit = "5010",
                          const std::string& credit = "1930")
    {
        return {{"date", date},
                {"text", "Hyra"},
                {"lines",
                 json::array {
                     json::object {{"account", m_accounts[debit]},
                                   {"amount", amount}},
                     json::object {{"account", m_accounts[credit]},
                                   {"amount", "-" + amount}}}}};
    }

    Answer lock (const std::string& date)
    {
        auto plan {get ("/lock/plan?date=" + date)};
        return post ("/lock", json::object {{"date", date},
                                            {"plan_etag", plan.etag ()}});
    }

    /* A text of the server's, in the language that the tests run in. */
    static std::string said (const char* swedish, const char* english)
    {
        return test_language == "sv" ? swedish : english;
    }

    char* m_dir {};
    std::string m_uri;
    std::string m_id;
    std::string m_base;
    std::unique_ptr<gcse::Company> m_company;
    std::unique_ptr<App> m_app;
    std::map<std::string, std::string> m_accounts;
};

} // namespace

/* --- Without a company ------------------------------------------------ */

TEST (Http, Addresses)
{
    EXPECT_EQ (*url_decode ("a%20b+c%C3%A5"), "a b c\xc3\xa5");
    EXPECT_FALSE (url_decode ("%"));
    EXPECT_FALSE (url_decode ("%4"));
    EXPECT_FALSE (url_decode ("%zz"));
    EXPECT_FALSE (url_decode ("a%00b"));

    auto query {parse_query ("from=2026-01-01&text=a%26b&flag")};
    ASSERT_TRUE (query.has_value ());
    EXPECT_EQ (query->at ("from"), "2026-01-01");
    EXPECT_EQ (query->at ("text"), "a&b");
    EXPECT_EQ (query->at ("flag"), "");
    EXPECT_FALSE (parse_query ("=1"));
    EXPECT_FALSE (parse_query ("a=%"));
    EXPECT_TRUE (parse_query ("")->empty ());
}

TEST (Http, StatusForEachCode)
{
    auto status {[] (const char* code, const char* field = "")
                 { return status_for ({code, "", field}); }};
    EXPECT_EQ (status ("request.invalid"), 400);
    EXPECT_EQ (status ("cursor.invalid"), 400);
    EXPECT_EQ (status ("voucher.not-found"), 404);
    EXPECT_EQ (status ("account.not-found", "lines[0].account"), 422);
    for (auto code :
         {"account.number-taken", "account.in-use", "account.has-children",
          "chart.not-empty",
          "account.in-template", "template.name-taken", "template.too-many",
          "series.exists", "voucher.posted", "voucher.voided",
          "voucher.not-posted",
          "voucher.already-corrected", "voucher.date-locked", "voucher.refused",
          "lock.refused", "correction.refused", "fiscal-year.refused",
          "result.nothing-to-enter"})
        EXPECT_EQ (status (code), 409) << code;
    EXPECT_EQ (status ("conflict"), 412);
    for (auto code : {"date.invalid", "amount.invalid", "voucher.unbalanced",
                      "account.name-missing", "currency.unknown",
                      "template.rest-line", "template.too-large",
                      "report-layout.unknown", "something.new"})
        EXPECT_EQ (status (code), 422) << code;
    EXPECT_EQ (status ("precondition.required"), 428);
    for (auto code : {"company.loading", "server.busy", "reload-required",
                      "storage.failed"})
        EXPECT_EQ (status (code), 503) << code;

    auto answer {problem ({"voucher.unbalanced", "Obalans.", "lines"}, "r1")};
    EXPECT_EQ (answer.status, 422);
    auto body = json::parse (answer.body).as_object ();
    EXPECT_EQ (body.at ("type").as_string (), "about:blank");
    EXPECT_EQ (body.at ("status").as_int64 (), 422);
    EXPECT_EQ (body.at ("code").as_string (), "voucher.unbalanced");
    EXPECT_EQ (body.at ("detail").as_string (), "Obalans.");
    EXPECT_EQ (body.at ("field").as_string (), "lines");
    EXPECT_EQ (body.at ("request_id").as_string (), "r1");
    EXPECT_FALSE (json::parse (problem (404, "not-found", "").body)
                      .as_object ()
                      .contains ("field"));
}

TEST (Http, Roles)
{
    for (auto role : {Role::Administrator, Role::Accountant, Role::Clerk,
                      Role::Reader})
        EXPECT_EQ (parse_role (role_name (role)), role);
    EXPECT_FALSE (parse_role ("root"));
    EXPECT_FALSE (parse_role (""));
    EXPECT_TRUE (role_has (Role::Reader, Permission::None));
    EXPECT_TRUE (role_has (Role::Reader, Permission::HistoryRead));
    EXPECT_FALSE (role_has (Role::Clerk, Permission::HistoryRead));
    EXPECT_FALSE (role_has (Role::Accountant, Permission::CompanyWrite));
    EXPECT_TRUE (role_has (Role::Accountant, Permission::TemplatesWrite));
    EXPECT_FALSE (role_has (Role::Clerk, Permission::TemplatesWrite));
}

TEST (Http, Journal)
{
    ChangeJournal journal;
    int called = 0;
    journal.on_append ([&called] { ++called; });
    EXPECT_EQ (journal.latest (), 0U);
    EXPECT_TRUE (journal.since ("")->empty ());

    journal.append ({"vouchers"});
    journal.append ({"lock", "history"});
    EXPECT_EQ (called, 2);
    EXPECT_EQ (journal.latest (), 2U);
    EXPECT_EQ (journal.id_of (2), journal.epoch () + "-2");

    auto all {journal.since (journal.id_of (0))};
    ASSERT_TRUE (all.has_value ());
    ASSERT_EQ (all->size (), 2U);
    EXPECT_EQ ((*all)[1].resources, (std::vector<std::string> {"lock", "history"}));
    EXPECT_EQ (journal.since (journal.id_of (1))->size (), 1U);
    EXPECT_TRUE (journal.since (journal.id_of (2))->empty ());

    /* An id from another start of the book host, one from the future and
     * one that is no id: the client starts over. */
    EXPECT_FALSE (journal.since ("0000000000000000-1"));
    EXPECT_FALSE (journal.since (journal.id_of (3)));
    EXPECT_FALSE (journal.since (journal.epoch () + "-x"));
    EXPECT_FALSE (journal.since ("nonsense"));

    /* Only so much is kept. */
    for (int i = 0; i < 1100; ++i)
        journal.append ({"vouchers"});
    EXPECT_FALSE (journal.since (journal.id_of (2)));
    EXPECT_EQ (journal.since (journal.id_of (1100))->size (), 2U);
}

/* The routes are those of the description; the comparison with
 * openapi.yaml itself is made by the contract test. */
TEST (Http, RouteTable)
{
    auto routes {App::routes ()};
    EXPECT_EQ (routes.size (), 160U);
    std::set<std::string> operations;
    for (const auto& route : routes)
    {
        EXPECT_TRUE (operations.insert (route.operation).second)
            << route.operation;
        /* What creates takes a key, what changes a resource names the
         * version it started from; never both. */
        EXPECT_FALSE (route.if_match && route.idempotency_key) << route.operation;
        /* (In a company's books; a session is not a resource there.) */
        if (route.path.rfind ("/companies/", 0) == 0 &&
            (route.method == "PATCH" || route.method == "PUT" ||
             route.method == "DELETE"))
        {
            /* A link is made or it is not: there is nothing to write over. */
            bool link {route.operation == "linkDocument" ||
                       route.operation == "unlinkDocument" ||
                       route.operation == "setInvoiceLogo" ||
                       route.operation == "deleteInvoiceLogo" ||
                       /* Where somebody is, is not kept: the last word
                        * is what holds. */
                       route.operation == "setPresence"};
            EXPECT_EQ (route.if_match, !link) << route.operation;
        }
        if (route.method == "GET")
        {
            EXPECT_FALSE (route.if_match || route.idempotency_key);
        }
    }
}

/* --- Routing ---------------------------------------------------------- */

TEST_F (HttpTest, Routing)
{
    EXPECT_EQ (get ("/nothing").status (), 404);
    EXPECT_EQ (get ("/nothing").code (), "not-found");
    EXPECT_EQ (get ("/elsewhere/api/v1/health").status (), 404);
    EXPECT_EQ (get ("/api/v2/health").status (), 404);
    EXPECT_EQ (get ("/api/v1/companies/another/accounts").code (),
               "company.not-found");
    EXPECT_EQ (get ("/api/v1/companies/another/accounts").status (), 404);
    EXPECT_EQ (get ("/accounts/").status (), 404);

    auto wrong {call ("PUT", "/accounts", "{}")};
    EXPECT_EQ (wrong.status (), 405);
    EXPECT_EQ (wrong.code (), "method.not-allowed");
    EXPECT_EQ (wrong.header ("Allow"), "GET, POST, HEAD, OPTIONS");

    auto options {call ("OPTIONS", "/accounts/" + m_accounts["1930"])};
    EXPECT_EQ (options.status (), 204);
    EXPECT_EQ (options.header ("Allow"), "GET, PATCH, DELETE, HEAD, OPTIONS");
    EXPECT_TRUE (options.response.body.empty ());

    auto head {call ("HEAD", "/accounts/" + m_accounts["1930"])};
    EXPECT_EQ (head.status (), 200);
    EXPECT_TRUE (head.response.body.empty ());
    EXPECT_FALSE (head.header ("ETag").empty ());
    EXPECT_EQ (call ("HEAD", "/vouchers", "[1]").status (), 400);

    /* Every answer says that it is not to be kept, and which request it
     * answers. */
    for (const auto& answer : {get ("/accounts"), get ("/nothing"), wrong})
    {
        EXPECT_EQ (answer.header ("Cache-Control"), "no-store");
        EXPECT_EQ (answer.header ("X-Content-Type-Options"), "nosniff");
        EXPECT_FALSE (answer.header ("X-Request-Id").empty ());
    }
    EXPECT_EQ (get ("/accounts").header ("Content-Type"), "application/json");
    EXPECT_EQ (wrong.header ("Content-Type"), "application/problem+json");
    EXPECT_EQ (wrong.text ("request_id"), wrong.header ("X-Request-Id"));

    /* The gateway's id for the request is kept; anything that is not an
     * id is not. */
    EXPECT_EQ (get ("/accounts", {{"x-gcse-request-id", "req-42"}})
                   .header ("X-Request-Id"), "req-42");
    EXPECT_NE (get ("/accounts", {{"x-gcse-request-id", "a b\r\nc"}})
                   .header ("X-Request-Id"), "a b\r\nc");
    auto missing {get ("/vouchers/nope", {{"x-gcse-request-id", "req-43"}})};
    EXPECT_EQ (missing.status (), 404);
    EXPECT_EQ (missing.code (), "voucher.not-found");
    EXPECT_EQ (missing.text ("request_id"), "req-43");
}

TEST_F (HttpTest, ServerInformation)
{
    /* For anyone who can reach the server, logged in or not. */
    auto health {tcp ("GET", "/api/v1/health")};
    EXPECT_EQ (health.status (), 200);
    EXPECT_EQ (health.text ("status"), "ok");

    auto server {tcp ("GET", "/api/v1/server")};
    EXPECT_EQ (server.status (), 200);
    EXPECT_EQ (server.text ("name"), "GnuCash SE");
    EXPECT_EQ (server.text ("license"), "AGPL-3.0-or-later");
    EXPECT_FALSE (server.text ("version").empty ());
    EXPECT_NE (server.text ("source").find ("https://"), std::string::npos);
    /* No web client is served here, so there is no way for a browser in. */
    EXPECT_TRUE (server.body.as_object ().at ("sign_in").as_array ().empty ());

    auto description {m_app->handle (
        request ("GET", "/api/v1/openapi.yaml", "", {{"host", authority}}),
        *m_company)};
    EXPECT_EQ (description.status, 200);
    EXPECT_NE (description.body.find ("\nopenapi: 3.1"), std::string::npos);
    EXPECT_EQ (description.headers[0].second, "application/yaml");

    auto companies {get ("/api/v1/companies")};
    ASSERT_EQ (companies.status (), 200);
    ASSERT_EQ (companies.items ().size (), 1U);
    auto company = companies.items ()[0].as_object ();
    EXPECT_EQ (company.at ("id").as_string (), m_id);
    EXPECT_FALSE (company.at ("name").as_string ().empty ());
    EXPECT_EQ (company.at ("state").as_string (), "ready");
    /* The caller's role here and what it lets them do: no more is said
     * of the company in the list. */
    EXPECT_EQ (company.at ("role").as_string (), "administrator");
    EXPECT_EQ (company.at ("permissions").as_array ().size (), 23U);
    EXPECT_FALSE (company.contains ("etag"));
    EXPECT_FALSE (company.contains ("lock_date"));
    for (const auto& [role, count] : std::map<std::string, size_t> {
             {"accountant", 22}, {"clerk", 11}, {"reader", 9}})
    {
        auto seen = call ("GET", "/api/v1/companies", "", {}, role)
                        .items ()[0].as_object ();
        EXPECT_EQ (seen.at ("role").as_string (), role);
        EXPECT_EQ (seen.at ("permissions").as_array ().size (), count) << role;
    }
}

TEST_F (HttpTest, LoadingAndBroken)
{
    Config config;
    config.trust_headers = true;
    App app {config};
    Headers who {{"x-gcse-user", "anna"}, {"x-gcse-role", "reader"}};
    auto ask {[&] (const std::string& path)
              {
                  auto made {request ("GET", path, "", who)};
                  made.local_socket = true;
                  Answer answer;
                  answer.response = app.handle (made, *m_company);
                  answer.body = json::parse (answer.response.body);
                  return answer;
              }};
    EXPECT_EQ (ask ("/api/v1/health").text ("status"), "loading");
    EXPECT_EQ (ask ("/accounts").status (), 503);
    EXPECT_EQ (ask ("/accounts").code (), "company.loading");
    EXPECT_EQ (ask ("/accounts").header ("Retry-After"), "1");

    app.set_company (m_id);
    EXPECT_EQ (ask ("/accounts").status (), 200);

    app.set_broken ();
    EXPECT_TRUE (app.broken ());
    EXPECT_EQ (ask ("/api/v1/health").text ("status"), "reload-required");
    EXPECT_EQ (ask ("/accounts").status (), 503);
    EXPECT_EQ (ask ("/accounts").code (), "reload-required");
}

/* --- Who the caller is ------------------------------------------------ */

TEST_F (HttpTest, Token)
{
    Headers good {{"authorization", "Bearer " + token}};
    EXPECT_EQ (tcp ("GET", "/accounts", good).status (), 200);

    auto none {tcp ("GET", "/accounts")};
    EXPECT_EQ (none.status (), 401);
    EXPECT_EQ (none.code (), "auth.required");
    EXPECT_EQ (none.header ("WWW-Authenticate"), "Bearer");
    for (auto wrong : {"Bearer ", "Bearer 0123456789abcdef0123456789abcdeX",
                       "Bearer 0123456789abcdef", "Basic YTpi",
                       "bearer 0123456789abcdef0123456789abcdef",
                       "Bearer 0123456789abcdef0123456789abcdef0"})
        EXPECT_EQ (tcp ("GET", "/accounts", {{"authorization", wrong}}).status (),
                   401) << wrong;

    /* The one who holds the token is the user the book host was started
     * for: here an administrator. */
    auto series {tcp ("POST", "/series",
                      {{"authorization", "Bearer " + token},
                       {"content-type", "application/json"}},
                      R"({"code": "B", "description": "Bank"})")};
    EXPECT_EQ (series.status (), 201) << series.response.body;

    /* A book host that was started without a token takes none. */
    Config config;
    config.authority = authority;
    App open {config};
    open.set_company (m_id);
    auto made {request ("GET", "/accounts", "",
                        {{"host", authority}, {"authorization", "Bearer "}})};
    EXPECT_EQ (open.handle (made, *m_company).status, 401);
}

TEST_F (HttpTest, HostAndOrigin)
{
    Headers good {{"authorization", "Bearer " + token}};
    auto with {[&] (const char* name, const std::string& value)
               {
                   auto headers {good};
                   headers[name] = value;
                   return tcp ("GET", "/accounts", headers);
               }};
    EXPECT_EQ (with ("host", "localhost:8123").status (), 200);
    for (auto host : {"evil.example", "127.0.0.1", "127.0.0.1:9999",
                      "localhost", "evil.example:8123", ""})
    {
        auto answer {with ("host", host)};
        EXPECT_EQ (answer.status (), 400) << host;
        EXPECT_EQ (answer.code (), "request.host") << host;
    }
    /* Even the server's own information is kept from a page that found
     * the port through another name. */
    EXPECT_EQ (tcp ("GET", "/api/v1/health", {{"host", "evil.example"}}).status (),
               400);

    EXPECT_EQ (with ("origin", "http://127.0.0.1:8123").status (), 200);
    EXPECT_EQ (with ("origin", "http://localhost:8123").status (), 200);
    for (auto origin : {"https://evil.example", "null", "http://127.0.0.1:9999",
                        "http://localhost"})
    {
        auto answer {with ("origin", origin)};
        EXPECT_EQ (answer.status (), 403) << origin;
        EXPECT_EQ (answer.code (), "request.origin") << origin;
    }
}

TEST_F (HttpTest, TrustedHeaders)
{
    /* Over TCP the headers that name the caller are refused, not
     * quietly dropped: someone has set the server up wrongly. */
    for (auto name : {"x-gcse-user", "x-gcse-role", "x-gcse-request-id"})
    {
        auto answer {tcp ("GET", "/accounts",
                          {{"authorization", "Bearer " + token},
                           {name, "administrator"}})};
        EXPECT_EQ (answer.status (), 400) << name;
        EXPECT_EQ (answer.code (), "request.invalid") << name;
    }

    /* Over the Unix socket they are who the caller is. */
    auto local {[&] (Headers headers)
                {
                    auto made {request ("GET", "/accounts", "", headers)};
                    made.local_socket = true;
                    return send (made);
                }};
    EXPECT_EQ (local ({{"x-gcse-user", "anna"}, {"x-gcse-role", "reader"}})
                   .status (), 200);
    EXPECT_EQ (local ({{"x-gcse-role", "reader"}}).status (), 401);
    EXPECT_EQ (local ({{"x-gcse-user", "anna"}}).status (), 401);
    EXPECT_EQ (local ({{"x-gcse-user", ""}, {"x-gcse-role", "reader"}}).status (),
               401);
    EXPECT_EQ (local ({{"x-gcse-user", "anna"}, {"x-gcse-role", "root"}})
                   .status (), 401);
    /* The token is not what counts there. */
    EXPECT_EQ (local ({{"authorization", "Bearer " + token}}).status (), 401);

    /* A Unix socket whose callers are not the gateway: the token, and
     * the headers are refused as over TCP. */
    Config config;
    config.token = token;
    App plain {config};
    plain.set_company (m_id);
    auto made {request ("GET", "/accounts", "",
                        {{"authorization", "Bearer " + token}})};
    made.local_socket = true;
    EXPECT_EQ (plain.handle (made, *m_company).status, 200);
    made.headers["x-gcse-role"] = "administrator";
    EXPECT_EQ (plain.handle (made, *m_company).status, 400);

    /* The one who made a change is the one the gateway named. */
    auto added {call ("POST", "/series", R"({"code": "K"})")};
    ASSERT_EQ (added.status (), 201) << added.response.body;
    auto history {get ("/history")};
    ASSERT_EQ (history.status (), 200);
    ASSERT_FALSE (history.items ().empty ());
    bool signed_by_anna = false;
    for (const auto& event : history.items ())
        if (auto signature {event.as_object ().if_contains ("signature")})
            signed_by_anna |= signature->as_string () == "anna";
    EXPECT_TRUE (signed_by_anna);
}

/* Every route with every role, against the table of
 * docs/design/08-book-host-and-api.md, section 4.5. */
TEST_F (HttpTest, RoleMatrix)
{
    /* a: administrator, r: accountant, c: clerk, l: reader. */
    const std::map<std::string, std::string> allowed {
        {"listCompanies", "arcl"},   {"getCompany", "arcl"},
        {"updateCompany", "a"},      {"listSeries", "arcl"},
        {"createSeries", "a"},       {"listAccounts", "arcl"},
        {"listChartTemplates", "arcl"}, {"loadChart", "ar"},
        {"createAccount", "ar"},     {"getAccount", "arcl"},
        {"updateAccount", "ar"},     {"deleteAccount", "ar"},
        {"listVouchers", "arcl"},    {"createVoucher", "arc"},
        {"getVoucher", "arcl"},      {"replaceVoucher", "arc"},
        {"deleteVoucher", "arc"},    {"createCorrection", "ar"},
        {"listDocuments", "arcl"},   {"uploadDocument", "arc"},
        {"getDocument", "arcl"},     {"updateDocument", "arc"},
        {"deleteDocument", "arc"},   {"getDocumentContent", "arcl"},
        {"linkDocument", "arc"},     {"unlinkDocument", "arc"},
        {"strikeDocument", "ar"},    {"checkDocuments", "ar"},
        {"listVoucherTemplates", "arcl"}, {"createVoucherTemplate", "ar"},
        {"getVoucherTemplate", "arcl"},   {"replaceVoucherTemplate", "ar"},
        {"deleteVoucherTemplate", "ar"},
        {"getLock", "arcl"},         {"lock", "ar"},
        {"getLockPlan", "ar"},       {"listFiscalYears", "arcl"},
        {"createFiscalYear", "ar"},  {"closeFiscalYear", "ar"},
        {"createResultVoucher", "ar"}, {"listHistory", "arl"},
        {"verify", "ar"},            {"getTrialBalance", "arcl"},
        {"getLedger", "arcl"},       {"streamEvents", "arcl"},
        {"setPresence", "arcl"},
        {"getGeneralLedger", "arcl"}, {"getBalanceReport", "arcl"},
        {"getResultReport", "arcl"},  {"listReportLayouts", "arcl"},
        {"listVatBoxes", "arcl"},     {"listVatSuggestions", "arcl"},
        {"acceptVatSuggestions", "ar"}, {"listVatPeriods", "arcl"},
        {"getVatReport", "arcl"},     {"createVatReturn", "ar"},
        {"getVatFile", "arcl"},
        {"checkSieFile", "ar"},       {"importSieFile", "ar"},
        {"listSieImports", "arcl"},
        {"getSieExport", "arcl"},     {"getSieExportFile", "arcl"},
        {"getInvoiceSettings", "arcl"}, {"replaceInvoiceSettings", "a"},
        {"getInvoiceLogo", "arcl"},   {"setInvoiceLogo", "a"},
        {"deleteInvoiceLogo", "a"},   {"getInvoiceRules", "arcl"},
        {"getNumberExample", "arcl"},
        {"listCustomers", "arcl"},    {"createCustomer", "arc"},
        {"getCustomer", "arcl"},      {"replaceCustomer", "arc"},
        {"deleteCustomer", "arc"},
        {"listSuppliers", "arcl"},    {"createSupplier", "arc"},
        {"getSupplier", "arcl"},      {"replaceSupplier", "arc"},
        {"deleteSupplier", "arc"},
        {"listArticles", "arcl"},     {"createArticle", "arc"},
        {"getArticle", "arcl"},       {"replaceArticle", "arc"},
        {"deleteArticle", "arc"},
        {"listInvoices", "arcl"},     {"createInvoice", "arc"},
        {"getInvoice", "arcl"},       {"replaceInvoice", "arc"},
        {"deleteInvoice", "arc"},     {"calculateInvoice", "arcl"},
        {"getInvoicePdf", "arcl"},
        {"addInvoiceDelivery", "ar"}, {"calculateReminder", "arcl"},
        {"createReminder", "ar"},     {"getReminder", "arcl"},
        {"deleteReminder", "ar"},     {"getReminderPdf", "arcl"},
        {"getHouseWork", "arcl"},     {"listHouseWorkClaims", "arcl"},
        {"getCashClosing", "arcl"},   {"createCashClosing", "ar"},
        {"deleteCashClosing", "ar"},
        {"getHouseWorkClaim", "arcl"}, {"createHouseWorkClaim", "ar"},
        {"deleteHouseWorkClaim", "ar"}, {"getHouseWorkFile", "ar"},
        {"issueInvoice", "ar"},       {"createCreditNote", "arc"},
        {"createExistingInvoice", "ar"},
        {"listPayments", "arcl"},     {"createPayment", "ar"},
        {"getPayment", "arcl"},       {"undoPayment", "ar"},
        {"calculatePayment", "arcl"}, {"getReceivables", "arcl"},
        {"getEuSales", "arcl"},      {"getPayables", "arcl"},
        {"listSupplierInvoices", "arcl"}, {"createSupplierInvoice", "arc"},
        {"getSupplierInvoice", "arcl"}, {"replaceSupplierInvoice", "ar"},
        {"withdrawSupplierInvoice", "ar"}, {"calculateSupplierInvoice", "arcl"},
        {"createExistingSupplierInvoice", "ar"},
        {"listBankAccounts", "arcl"}, {"createBankAccount", "arc"},
        {"getBankAccount", "arcl"},   {"replaceBankAccount", "arc"},
        {"deleteBankAccount", "arc"}, {"checkBankStatement", "arc"},
        {"importBankStatement", "arc"}, {"listBankStatements", "arcl"},
        {"getBankStatement", "arcl"}, {"listBankLines", "arcl"},
        {"getBankLine", "arcl"},      {"createBankMatch", "arc"},
        {"getBankMatch", "arcl"},     {"deleteBankMatch", "arc"},
        {"getBankReconciliation", "arcl"},
        {"listSruSuggestions", "arcl"}, {"acceptSruSuggestions", "ar"},
        {"listSruYears", "arcl"},     {"getSruStatement", "arcl"},
        {"createSruFiling", "ar"},    {"getSruFiling", "arcl"},
        {"getSruFile", "arcl"},
        {"getChartEditionPlan", "arcl"}, {"changeChartEdition", "ar"},
        {"getSystemDocumentation", "arcl"},
        {"putSystemDocumentationNotes", "ar"},
        {"listSystemDocumentationVersions", "arcl"},
        {"createSystemDocumentationVersion", "ar"},
        {"getSystemDocumentationVersion", "arcl"},
        {"getHealth", "arcl"},       {"getServer", "arcl"},
        {"getOpenApi", "arcl"},      {"createSession", "arcl"},
        {"createSessionCode", "arcl"}, {"getSession", "arcl"},
        {"deleteSession", "arcl"},
    };
    const std::map<char, std::string> roles {{'a', "administrator"},
                                             {'r', "accountant"},
                                             {'c', "clerk"},
                                             {'l', "reader"}};
    for (const auto& route : App::routes ())
    {
        ASSERT_TRUE (allowed.count (route.operation)) << route.operation;
        /* An address of the route's shape; nothing in it exists. */
        std::string path;
        for (size_t i = 0; i < route.path.size (); ++i)
        {
            if (route.path[i] != '{')
            {
                path += route.path[i];
                continue;
            }
            auto end {route.path.find ('}', i)};
            path += route.path.substr (i, end - i + 1) == "{company}" ? m_id : "x";
            i = end;
        }
        for (const auto& [letter, role] : roles)
        {
            /* An empty body: a request that gets as far as its content
             * is refused there and changes nothing. */
            auto answer {call (route.method, "/api/v1" + path, "", {}, role)};
            bool may {allowed.at (route.operation).find (letter) !=
                      std::string::npos};
            if (may)
            {
                EXPECT_NE (answer.status (), 403) << route.operation << " " << role;
                EXPECT_NE (answer.status (), 401) << route.operation << " " << role;
            }
            else
            {
                EXPECT_EQ (answer.status (), 403) << route.operation << " " << role;
                EXPECT_EQ (answer.code (), "auth.forbidden");
            }
        }
    }
}

/* --- The resources ---------------------------------------------------- */

TEST_F (HttpTest, Company)
{
    auto company {get ("")};
    ASSERT_EQ (company.status (), 200) << company.response.body;
    EXPECT_EQ (company.text ("name"), "Testbolaget AB");
    EXPECT_EQ (company.text ("organisation_number"), "556000-0000");
    EXPECT_EQ (company.text ("currency"), "SEK");
    EXPECT_EQ (company.text ("language"), test_language);
    EXPECT_EQ (company.text ("fiscal_year_start"), "01-01");
    EXPECT_EQ (company.header ("ETag"), "\"" + company.etag () + "\"");
    /* Nothing is posted: the date is left out, not empty. */
    EXPECT_FALSE (company.body.as_object ().contains ("lock_date"));

    auto change {R"({"name": "Nya Testbolaget AB"})"};
    auto without {call ("PATCH", "", change)};
    EXPECT_EQ (without.status (), 428);
    EXPECT_EQ (without.code (), "precondition.required");
    EXPECT_EQ (call ("PATCH", "", change, {{"if-match", "*"}}).status (), 428);
    EXPECT_EQ (call ("PATCH", "", change, {{"if-match", "\"stale\""}}).status (),
               412);
    auto changed {call ("PATCH", "", change, {{"if-match", company.header ("ETag")}})};
    ASSERT_EQ (changed.status (), 200) << changed.response.body;
    EXPECT_EQ (changed.text ("name"), "Nya Testbolaget AB");
    EXPECT_NE (changed.etag (), company.etag ());
    /* The version that was changed is no longer the one to change. */
    EXPECT_EQ (call ("PATCH", "", change, {{"if-match", company.header ("ETag")}})
                   .status (), 412);

    Headers current {{"if-match", changed.etag ()}};
    EXPECT_EQ (call ("PATCH", "", "{}", current).code (), "request.invalid");
    auto unknown {call ("PATCH", "", R"({"currency": "EUR"})", current)};
    EXPECT_EQ (unknown.status (), 400);
    EXPECT_EQ (unknown.text ("field"), "currency");
    EXPECT_EQ (call ("PATCH", "", R"({"name": 5})", current).text ("field"), "name");
    EXPECT_EQ (call ("PATCH", "", R"({"deferral": "year"})", current).status (),
               422);

    /* What the company is: as its number says, until somebody says else. */
    EXPECT_EQ (company.text ("legal_form"), "limited-company");
    auto no_form {call ("PATCH", "", R"({"legal_form": "partnership"})", current)};
    EXPECT_EQ (no_form.status (), 422);
    EXPECT_EQ (no_form.code (), "company.legal-form-unknown");
    EXPECT_EQ (no_form.text ("field"), "legal_form");
    auto trader {call ("PATCH", "", R"({"legal_form": "sole-trader"})", current)};
    ASSERT_EQ (trader.status (), 200) << trader.response.body;
    EXPECT_EQ (trader.text ("legal_form"), "sole-trader");
    auto nobody {call ("PATCH", "", R"({"legal_form": ""})",
                       {{"if-match", trader.etag ()}})};
    ASSERT_EQ (nobody.status (), 200) << nobody.response.body;
    EXPECT_FALSE (nobody.body.as_object ().contains ("legal_form"));

    /* Series. */
    auto series {get ("/series")};
    ASSERT_EQ (series.status (), 200);
    ASSERT_EQ (series.items ().size (), 1U);
    EXPECT_EQ (series.items ()[0].as_object ().at ("is_default").as_bool (), true);
    auto added {post ("/series", json::object {{"code", "B"},
                                               {"description", "Bank"}})};
    ASSERT_EQ (added.status (), 201) << added.response.body;
    EXPECT_EQ (added.text ("period_type"), "fiscal-year");
    auto again {post ("/series", json::object {{"code", "B"}})};
    EXPECT_EQ (again.status (), 409);
    EXPECT_EQ (again.code (), "series.exists");
    EXPECT_EQ (post ("/series", json::object {{"code", "för lång kod"}}).status (),
               400);
    EXPECT_EQ (get ("/series").items ().size (), 2U);
}

TEST_F (HttpTest, Accounts)
{
    auto all {get ("/accounts")};
    ASSERT_EQ (all.status (), 200);
    EXPECT_EQ (all.items ().size (), 5U);
    EXPECT_FALSE (all.body.as_object ().contains ("next"));

    auto made {post ("/accounts", json::object {{"number", "1510"},
                                                {"name", "Kundfordringar"},
                                                {"type", "receivable"}})};
    ASSERT_EQ (made.status (), 201) << made.response.body;
    auto id {made.text ("id")};
    EXPECT_EQ (made.header ("Location"), m_base + "/accounts/" + id);
    EXPECT_EQ (made.header ("ETag"), "\"" + made.etag () + "\"");
    EXPECT_EQ (made.text ("currency"), "SEK");
    EXPECT_FALSE (made.body.as_object ().contains ("parent"));
    EXPECT_FALSE (made.body.as_object ().contains ("description"));

    /* What the request must hold, field by field. */
    auto refused {[&] (const char* body)
                  { return call ("POST", "/accounts", body); }};
    EXPECT_EQ (refused ("").status (), 415);
    EXPECT_EQ (refused ("not json").status (), 400);
    EXPECT_EQ (refused ("[]").status (), 400);
    EXPECT_EQ (refused (R"({"number": "1511", "type": "asset"})").text ("field"),
               "name");
    EXPECT_EQ (refused (R"({"name": "X", "type": "asset", "colour": "red"})")
                   .text ("field"), "colour");
    EXPECT_EQ (refused (R"({"name": "X", "type": "asset", "placeholder": "no"})")
                   .text ("field"), "placeholder");
    auto unknown_type {refused (R"({"name": "X", "type": "castle"})")};
    EXPECT_EQ (unknown_type.status (), 422);
    EXPECT_EQ (unknown_type.code (), "account.type-unknown");
    auto taken {refused (R"({"number": "1510", "name": "X", "type": "asset"})")};
    EXPECT_EQ (taken.status (), 409);
    EXPECT_EQ (taken.code (), "account.number-taken");
    /* A parent that is not there is a fault in the request, not a
     * missing resource. */
    auto orphan {refused (R"({"name": "X", "type": "asset", "parent": "nope"})")};
    EXPECT_EQ (orphan.status (), 422) << orphan.response.body;
    EXPECT_EQ (orphan.text ("field"), "parent");
    EXPECT_EQ (call ("POST", "/accounts",
                     R"({"name": "X", "type": "asset"})",
                     {{"content-type", "text/plain"}}).status (), 415);
    EXPECT_EQ (call ("POST", "/accounts",
                     R"({"name": "Y", "type": "asset"})",
                     {{"content-type", "application/json; charset=utf-8"}})
                   .status (), 201);

    /* Reading one, and reading it again. */
    auto one {get ("/accounts/" + id)};
    ASSERT_EQ (one.status (), 200);
    EXPECT_EQ (one.text ("name"), "Kundfordringar");
    auto same {get ("/accounts/" + id, {{"if-none-match", one.header ("ETag")}})};
    EXPECT_EQ (same.status (), 304);
    EXPECT_TRUE (same.response.body.empty ());
    EXPECT_EQ (same.header ("ETag"), one.header ("ETag"));
    EXPECT_EQ (get ("/accounts/" + id, {{"if-none-match", "W/" + one.header ("ETag")}})
                   .status (), 304);
    EXPECT_EQ (get ("/accounts/" + id, {{"if-none-match", "\"other\""}}).status (),
               200);
    EXPECT_EQ (get ("/accounts/nope").status (), 404);
    EXPECT_EQ (get ("/accounts/nope").code (), "account.not-found");

    /* Changing. */
    auto change {R"({"name": "Kundfordringar, inrikes", "hidden": true})"};
    EXPECT_EQ (call ("PATCH", "/accounts/" + id, change).status (), 428);
    EXPECT_EQ (call ("PATCH", "/accounts/" + id, change, {{"if-match", "\"x\""}})
                   .status (), 412);
    auto changed {call ("PATCH", "/accounts/" + id, change,
                        {{"if-match", one.header ("ETag")}})};
    ASSERT_EQ (changed.status (), 200) << changed.response.body;
    EXPECT_EQ (changed.text ("name"), "Kundfordringar, inrikes");
    EXPECT_TRUE (changed.body.as_object ().at ("hidden").as_bool ());
    EXPECT_EQ (get ("/accounts/" + id, {{"if-none-match", one.header ("ETag")}})
                   .status (), 200);

    /* Removing. */
    EXPECT_EQ (call ("DELETE", "/accounts/" + id).status (), 428);
    EXPECT_EQ (call ("DELETE", "/accounts/" + id, "", {{"if-match", "\"x\""}})
                   .status (), 412);
    EXPECT_EQ (call ("DELETE", "/accounts/" + id, "{\"a\": 1}",
                     {{"if-match", changed.etag ()}}).status (), 400);
    auto removed {call ("DELETE", "/accounts/" + id, "",
                        {{"if-match", changed.etag ()}})};
    EXPECT_EQ (removed.status (), 204);
    EXPECT_TRUE (removed.response.body.empty ());
    EXPECT_EQ (get ("/accounts/" + id).status (), 404);

    /* One with vouchers on it stays. */
    ASSERT_EQ (post ("/vouchers", voucher ("2026-01-15", "100.00")).status (), 201);
    auto used {get ("/accounts/" + m_accounts["5010"])};
    auto kept {call ("DELETE", "/accounts/" + m_accounts["5010"], "",
                     {{"if-match", used.etag ()}})};
    EXPECT_EQ (kept.status (), 409);
    EXPECT_EQ (kept.code (), "account.in-use");
}

TEST_F (HttpTest, ChartTemplates)
{
    /* The charts that come with the program, named in the server's
     * language. */
    auto all {get ("/api/v1/chart-templates")};
    ASSERT_EQ (all.status (), 200) << all.response.body;
    std::vector<std::string> ids;
    std::string to_begin_with;
    for (const auto& item : all.items ())
    {
        ids.emplace_back (item.as_object ().at ("id").as_string ());
        EXPECT_FALSE (item.as_object ().at ("title").as_string ().empty ());
        to_begin_with += item.as_object ().at ("begin_with").as_bool () ? 'y' : 'n';
    }
    /* The older editions are for companies that have them. */
    EXPECT_EQ (ids, (std::vector<std::string> {"bas-2026-ab-k2", "bas-2026-ef",
                                               "bas-2026", "bas-2019-k2",
                                               "bas-2019-k1"}));
    EXPECT_EQ (to_begin_with, "yyynn");
    EXPECT_EQ (all.items ()[0].as_object ().at ("title").as_string (),
               said ("BAS 2026 för aktiebolag (K2)",
                     "BAS 2026 for limited companies (K2)"));
    EXPECT_TRUE (all.items ()[0].as_object ().contains ("description"));

    /* A chart is read into a company that has no accounts; this one has. */
    auto refused {[&] (const char* body)
                  { return call ("POST", "/chart", body); }};
    auto full {refused (R"({"template": "bas-2026-ef"})")};
    EXPECT_EQ (full.status (), 409) << full.response.body;
    EXPECT_EQ (full.code (), "chart.not-empty");
    auto unknown {refused (R"({"template": "bas-1976"})")};
    EXPECT_EQ (unknown.status (), 422);
    EXPECT_EQ (unknown.code (), "chart.template-unknown");
    EXPECT_EQ (unknown.text ("field"), "template");
    EXPECT_EQ (refused ("{}").text ("field"), "template");
    EXPECT_EQ (refused (R"({"template": "bas-2026-ef", "file": "x"})")
                   .text ("field"), "file");
    EXPECT_EQ (get ("/accounts").items ().size (), 5U);

    /* A book host without the data files has no charts to offer. */
    Config config;
    config.trust_headers = true;
    App bare {config};
    bare.set_company (m_id);
    auto made {request ("GET", "/api/v1/chart-templates", "",
                        {{"x-gcse-user", "anna"}, {"x-gcse-role", "reader"}})};
    made.local_socket = true;
    auto none {bare.handle (made, *m_company)};
    EXPECT_EQ (none.status, 200);
    EXPECT_EQ (json::parse (none.body).as_object ().at ("items").as_array ().size (),
               0U);
}

TEST_F (HttpTest, Vouchers)
{
    auto made {post ("/vouchers", voucher ("2026-01-15", "12000.00"))};
    ASSERT_EQ (made.status (), 201) << made.response.body;
    auto id {made.text ("id")};
    EXPECT_EQ (made.header ("Location"), m_base + "/vouchers/" + id);
    EXPECT_EQ (made.header ("ETag"), "\"" + made.etag () + "\"");
    EXPECT_FALSE (made.body.as_object ().at ("posted").as_bool ());
    /* Not posted: no number, and the fields are left out. */
    EXPECT_FALSE (made.body.as_object ().contains ("number"));
    EXPECT_FALSE (made.body.as_object ().contains ("voucher"));
    EXPECT_FALSE (made.body.as_object ().contains ("corrects"));
    auto lines = made.body.as_object ().at ("lines").as_array ();
    ASSERT_EQ (lines.size (), 2U);
    EXPECT_EQ (lines[0].as_object ().at ("amount").as_string (), "12000.00");
    EXPECT_EQ (lines[0].as_object ().at ("account_number").as_string (), "5010");
    EXPECT_EQ (lines[1].as_object ().at ("amount").as_string (), "-12000.00");
    /* A point in time, in UTC. */
    auto entered {made.text ("entered_at")};
    ASSERT_EQ (entered.size (), 20U) << entered;
    EXPECT_EQ (entered.back (), 'Z');
    EXPECT_EQ (entered[10], 'T');

    /* What a voucher must hold. */
    auto refused {[&] (json::object body, const char* path, json::value value)
                  {
                      if (std::string {path} == "amount")
                          body["lines"].as_array ()[0].as_object ()["amount"] =
                              value;
                      else
                          body[path] = value;
                      return post ("/vouchers", body);
                  }};
    auto good {voucher ("2026-01-16", "50.00")};
    /* An amount is text; a number has already lost its decimals. */
    auto number {refused (good, "amount", 50.0)};
    EXPECT_EQ (number.status (), 400);
    EXPECT_EQ (number.code (), "request.invalid");
    EXPECT_EQ (number.text ("field"), "lines[0].amount");
    auto unbalanced {refused (good, "amount", "51.00")};
    EXPECT_EQ (unbalanced.status (), 422);
    EXPECT_EQ (unbalanced.code (), "voucher.unbalanced");
    EXPECT_EQ (refused (good, "date", "2026-02-30").code (), "date.invalid");
    EXPECT_EQ (refused (good, "date", "16/1 2026").status (), 422);
    EXPECT_EQ (refused (good, "posted", true).text ("field"), "posted");
    EXPECT_EQ (refused (good, "lines", json::array {}).status (), 422);
    EXPECT_EQ (refused (good, "lines", "none").text ("field"), "lines");
    EXPECT_EQ (refused (good, "series", "Z").code (), "voucher.unknown-series");
    auto elsewhere {good};
    elsewhere["lines"].as_array ()[1].as_object ()["account"] = "nope";
    auto no_account {post ("/vouchers", elsewhere)};
    EXPECT_EQ (no_account.status (), 422) << no_account.response.body;
    EXPECT_EQ (no_account.code (), "account.not-found");
    EXPECT_EQ (no_account.text ("field"), "lines[1].account");
    auto extra {good};
    extra["lines"].as_array ()[0].as_object ()["account_name"] = "Hyra";
    EXPECT_EQ (post ("/vouchers", extra).text ("field"), "lines[0].account_name");
    /* Deeper than anything the API takes. */
    std::string deep (40, '[');
    EXPECT_EQ (call ("POST", "/vouchers", deep).status (), 400);

    /* Reading. */
    auto one {get ("/vouchers/" + id)};
    ASSERT_EQ (one.status (), 200);
    EXPECT_EQ (one.etag (), made.etag ());
    EXPECT_EQ (get ("/vouchers/" + id, {{"if-none-match", one.header ("ETag")}})
                   .status (), 304);

    /* Replacing: the whole voucher, from the version that was read. */
    auto other {voucher ("2026-01-17", "11000.00")};
    auto replace {[&] (const Headers& headers)
                  {
                      return call ("PUT", "/vouchers/" + id,
                                   json::serialize (other), headers);
                  }};
    EXPECT_EQ (replace ({}).status (), 428);
    EXPECT_EQ (replace ({{"if-match", "\"stale\""}}).status (), 412);
    auto replaced {replace ({{"if-match", one.header ("ETag")}})};
    ASSERT_EQ (replaced.status (), 200) << replaced.response.body;
    EXPECT_EQ (replaced.text ("date"), "2026-01-17");
    EXPECT_EQ (replaced.text ("id"), id);
    EXPECT_NE (replaced.etag (), one.etag ());
    EXPECT_EQ (replace ({{"if-match", one.header ("ETag")}}).status (), 412);
    EXPECT_EQ (call ("PUT", "/vouchers/nope", json::serialize (other),
                     {{"if-match", "\"x\""}}).status (), 404);

    /* Lists, in pages. */
    for (auto day : {"03", "04", "05", "06"})
        ASSERT_EQ (post ("/vouchers",
                         voucher (std::string {"2026-02-"} + day, "10.00"))
                       .status (), 201);
    auto all {get ("/vouchers")};
    ASSERT_EQ (all.status (), 200);
    EXPECT_EQ (all.items ().size (), 5U);
    EXPECT_FALSE (all.body.as_object ().contains ("next"));
    auto first {get ("/vouchers?limit=2")};
    ASSERT_EQ (first.items ().size (), 2U);
    auto next {first.text ("next")};
    ASSERT_FALSE (next.empty ());
    std::set<std::string> seen;
    for (const auto& item : first.items ())
        seen.insert (std::string {item.as_object ().at ("id").as_string ()});
    while (!next.empty ())
    {
        auto page {get ("/vouchers?limit=2&after=" + next)};
        ASSERT_EQ (page.status (), 200) << page.response.body;
        for (const auto& item : page.items ())
            EXPECT_TRUE (seen.insert (std::string {
                item.as_object ().at ("id").as_string ()}).second);
        next = page.text ("next");
    }
    EXPECT_EQ (seen.size (), 5U);
    /* The latest first, and on from the cursor in that direction. */
    auto texts {[] (const Answer& page)
                {
                    std::vector<std::string> dates;
                    for (const auto& item : page.items ())
                        dates.emplace_back (item.as_object ().at ("date").as_string ());
                    return dates;
                }};
    auto latest {get ("/vouchers?order=desc&limit=2")};
    EXPECT_EQ (texts (latest),
               (std::vector<std::string> {"2026-02-06", "2026-02-05"}));
    auto before {get ("/vouchers?order=desc&limit=2&after=" + latest.text ("next"))};
    EXPECT_EQ (texts (before),
               (std::vector<std::string> {"2026-02-04", "2026-02-03"}));
    EXPECT_EQ (texts (get ("/vouchers?order=asc&limit=1")),
               (std::vector<std::string> {"2026-01-17"}));
    EXPECT_EQ (get ("/vouchers?order=newest").text ("field"), "order");
    EXPECT_EQ (get ("/vouchers?from=2026-02-04&to=2026-02-05").items ().size (), 2U);
    EXPECT_EQ (get ("/vouchers?posted=true").items ().size (), 0U);
    EXPECT_EQ (get ("/vouchers?posted=false").items ().size (), 5U);
    EXPECT_EQ (get ("/vouchers?account=" + m_accounts["3001"]).items ().size (), 0U);
    for (auto query : {"limit=0", "limit=1001", "limit=two", "limit=-1",
                       "limit=99999999999", "posted=yes"})
    {
        auto answer {get (std::string {"/vouchers?"} + query)};
        EXPECT_EQ (answer.status (), 400) << query;
        EXPECT_EQ (answer.code (), "request.invalid") << query;
    }
    auto cursor {get ("/vouchers?after=nonsense")};
    EXPECT_EQ (cursor.status (), 400);
    EXPECT_EQ (cursor.code (), "cursor.invalid");

    /* Removing. */
    EXPECT_EQ (call ("DELETE", "/vouchers/" + id).status (), 428);
    EXPECT_EQ (call ("DELETE", "/vouchers/" + id, "",
                     {{"if-match", one.header ("ETag")}}).status (), 412);
    EXPECT_EQ (call ("DELETE", "/vouchers/" + id, "",
                     {{"if-match", replaced.header ("ETag")}}).status (), 204);
    EXPECT_EQ (get ("/vouchers/" + id).status (), 404);
    EXPECT_EQ (get ("/vouchers").items ().size (), 4U);
}

TEST_F (HttpTest, VoucherTemplates)
{
    auto all {get ("/voucher-templates")};
    ASSERT_EQ (all.status (), 200);
    EXPECT_TRUE (all.items ().empty ());

    json::object rent {
        {"name", "Hyra"},
        {"text", "Lokalhyra"},
        {"lines",
         json::array {
             json::object {{"account", m_accounts["5010"]},
                           {"share", "percent"},
                           {"side", "debit"},
                           {"value", "100"},
                           {"text", "Lokal"}},
             json::object {{"account", m_accounts["1930"]}, {"share", "rest"}}}}};
    auto made {post ("/voucher-templates", rent)};
    ASSERT_EQ (made.status (), 201) << made.response.body;
    auto id {made.text ("id")};
    EXPECT_EQ (made.header ("Location"), m_base + "/voucher-templates/" + id);
    EXPECT_EQ (made.header ("ETag"), "\"" + made.etag () + "\"");
    EXPECT_EQ (made.text ("name"), "Hyra");
    EXPECT_EQ (made.text ("text"), "Lokalhyra");
    /* What a template lacks is left out. */
    EXPECT_FALSE (made.body.as_object ().contains ("series"));
    const auto& lines = made.body.as_object ().at ("lines").as_array ();
    ASSERT_EQ (lines.size (), 2U);
    EXPECT_EQ (lines[0].as_object ().at ("account_number").as_string (), "5010");
    EXPECT_EQ (lines[0].as_object ().at ("side").as_string (), "debit");
    EXPECT_EQ (lines[0].as_object ().at ("value").as_string (), "100");
    EXPECT_EQ (lines[1].as_object ().at ("share").as_string (), "rest");
    EXPECT_FALSE (lines[1].as_object ().contains ("side"));
    EXPECT_FALSE (lines[1].as_object ().contains ("value"));
    EXPECT_FALSE (lines[1].as_object ().contains ("text"));

    /* What the request must hold. */
    auto refused {[&] (json::object body, auto change)
                  {
                      change (body);
                      return post ("/voucher-templates", body);
                  }};
    using O = json::object;
    auto no_name {refused (rent, [] (O& o) { o.erase ("name"); })};
    EXPECT_EQ (no_name.status (), 400);
    EXPECT_EQ (no_name.text ("field"), "name");
    EXPECT_EQ (refused (rent, [] (O& o) { o["colour"] = "red"; }).text ("field"),
               "colour");
    auto no_share {refused (rent, [] (O& o)
                            { o["lines"].as_array ()[1].as_object ().erase (
                                  "share"); })};
    EXPECT_EQ (no_share.status (), 400);
    EXPECT_EQ (no_share.text ("field"), "lines[1].share");
    auto taken {refused (rent, [] (O& o) { o["name"] = "HYRA"; })};
    EXPECT_EQ (taken.status (), 409);
    EXPECT_EQ (taken.code (), "template.name-taken");
    EXPECT_EQ (taken.text ("field"), "name");
    auto no_rest {refused (rent, [] (O& o)
                           {
                               o["name"] = "Utan rest";
                               o["lines"].as_array ().pop_back ();
                               o["lines"].as_array ().push_back (
                                   o["lines"].as_array ()[0]);
                           })};
    EXPECT_EQ (no_rest.status (), 422);
    EXPECT_EQ (no_rest.code (), "template.rest-line");
    auto nowhere {refused (rent, [] (O& o)
                           {
                               o["name"] = "Okänt konto";
                               o["lines"].as_array ()[0].as_object ()["account"] =
                                   "nope";
                           })};
    EXPECT_EQ (nowhere.status (), 422);
    EXPECT_EQ (nowhere.code (), "account.not-found");
    EXPECT_EQ (nowhere.text ("field"), "lines[0].account");

    /* Reading one, and reading it again. */
    auto one {get ("/voucher-templates/" + id)};
    ASSERT_EQ (one.status (), 200);
    EXPECT_EQ (one.etag (), made.etag ());
    EXPECT_EQ (get ("/voucher-templates/" + id,
                    {{"if-none-match", one.header ("ETag")}}).status (), 304);
    EXPECT_EQ (get ("/voucher-templates/nope").status (), 404);
    EXPECT_EQ (get ("/voucher-templates/nope").code (), "template.not-found");
    EXPECT_EQ (get ("/voucher-templates").items ().size (), 1U);

    /* Changing: the whole template, from the version that was read. */
    rent["name"] = "Hyra och el";
    rent["series"] = "A";
    auto body {json::serialize (rent)};
    EXPECT_EQ (call ("PUT", "/voucher-templates/" + id, body).status (), 428);
    EXPECT_EQ (call ("PUT", "/voucher-templates/" + id, body,
                     {{"if-match", "\"x\""}}).status (), 412);
    auto changed {call ("PUT", "/voucher-templates/" + id, body,
                        {{"if-match", one.header ("ETag")}})};
    ASSERT_EQ (changed.status (), 200) << changed.response.body;
    EXPECT_EQ (changed.text ("name"), "Hyra och el");
    EXPECT_EQ (changed.text ("series"), "A");
    EXPECT_NE (changed.etag (), one.etag ());

    /* The account that the template uses stays. */
    ASSERT_EQ (post ("/accounts", json::object {{"number", "2640"},
                                                {"name", "Ingående moms"},
                                                {"type", "asset"}}).status (),
               201);
    auto rent_account {get ("/accounts/" + m_accounts["5010"])};
    auto kept {call ("DELETE", "/accounts/" + m_accounts["5010"], "",
                     {{"if-match", rent_account.etag ()}})};
    EXPECT_EQ (kept.status (), 409);
    EXPECT_EQ (kept.code (), "account.in-template");

    /* A clerk uses the templates and leaves them as they are. */
    EXPECT_EQ (call ("GET", "/voucher-templates", "", {}, "clerk").status (), 200);
    EXPECT_EQ (call ("POST", "/voucher-templates", body, {}, "clerk").status (),
               403);
    EXPECT_EQ (call ("DELETE", "/voucher-templates/" + id, "",
                     {{"if-match", changed.etag ()}}, "clerk").status (), 403);

    /* Removing. */
    EXPECT_EQ (call ("DELETE", "/voucher-templates/" + id).status (), 428);
    EXPECT_EQ (call ("DELETE", "/voucher-templates/" + id, "",
                     {{"if-match", one.header ("ETag")}}).status (), 412);
    auto removed {call ("DELETE", "/voucher-templates/" + id, "",
                        {{"if-match", changed.etag ()}})};
    EXPECT_EQ (removed.status (), 204);
    EXPECT_EQ (get ("/voucher-templates/" + id).status (), 404);
    EXPECT_TRUE (get ("/voucher-templates").items ().empty ());
    EXPECT_EQ (call ("DELETE", "/accounts/" + m_accounts["5010"], "",
                     {{"if-match", rent_account.etag ()}}).status (), 204);
}

TEST_F (HttpTest, PostingAndCorrecting)
{
    auto january {post ("/vouchers", voucher ("2026-01-15", "12000.00"))};
    auto february {post ("/vouchers", voucher ("2026-02-15", "12000.00"))};
    ASSERT_EQ (january.status (), 201);
    ASSERT_EQ (february.status (), 201);
    auto id {january.text ("id")};

    auto status {get ("/lock")};
    ASSERT_EQ (status.status (), 200) << status.response.body;
    EXPECT_FALSE (status.body.as_object ().contains ("lock_date"));
    EXPECT_TRUE (status.body.as_object ().at ("overdue").is_object ());

    EXPECT_EQ (get ("/lock/plan").status (), 400);
    EXPECT_EQ (get ("/lock/plan").text ("field"), "date");
    EXPECT_EQ (get ("/lock/plan?date=31%2F1").status (), 422);
    auto plan {get ("/lock/plan?date=2026-01-31")};
    ASSERT_EQ (plan.status (), 200) << plan.response.body;
    EXPECT_EQ (plan.body.as_object ().at ("total").as_int64 (), 1);
    ASSERT_EQ (plan.body.as_object ().at ("groups").as_array ().size (), 1U);

    /* A lock names the plan that was looked at. */
    EXPECT_EQ (post ("/lock", json::object {{"date", "2026-01-31"}}).status (), 400);
    ASSERT_EQ (post ("/vouchers", voucher ("2026-01-20", "500.00")).status (), 201);
    auto stale {post ("/lock", json::object {{"date", "2026-01-31"},
                                             {"plan_etag", plan.etag ()}})};
    EXPECT_EQ (stale.status (), 412) << stale.response.body;
    EXPECT_EQ (stale.code (), "conflict");
    EXPECT_FALSE (get ("/vouchers/" + id).body.as_object ().at ("posted").as_bool ());

    auto locked {lock ("2026-01-31")};
    ASSERT_EQ (locked.status (), 200) << locked.response.body;
    EXPECT_EQ (locked.body.as_object ().at ("posted").as_int64 (), 2);
    EXPECT_EQ (get ("/lock").text ("lock_date"), "2026-01-31");
    EXPECT_EQ (get ("").text ("lock_date"), "2026-01-31");

    auto posted {get ("/vouchers/" + id)};
    EXPECT_TRUE (posted.body.as_object ().at ("posted").as_bool ());
    EXPECT_EQ (posted.body.as_object ().at ("number").as_int64 (), 1);
    EXPECT_EQ (posted.text ("voucher"), "A 1");
    EXPECT_EQ (get ("/vouchers?posted=true").items ().size (), 2U);

    /* What is posted stays as it is. */
    Headers current {{"if-match", posted.etag ()}};
    auto change {call ("PUT", "/vouchers/" + id,
                       json::serialize (voucher ("2026-01-15", "1.00")), current)};
    EXPECT_EQ (change.status (), 409);
    EXPECT_EQ (change.code (), "voucher.posted");
    EXPECT_EQ (call ("DELETE", "/vouchers/" + id, "", current).status (), 409);
    auto early {post ("/vouchers", voucher ("2026-01-10", "1.00"))};
    EXPECT_EQ (early.status (), 409);
    EXPECT_EQ (early.code (), "voucher.date-locked");

    /* It is corrected instead. */
    auto path {"/vouchers/" + id + "/correction"};
    EXPECT_EQ (post (path, json::object {{"date", "2026-02-01"}}).text ("field"),
               "reason");
    EXPECT_EQ (post ("/vouchers/" + february.text ("id") + "/correction",
                     json::object {{"date", "2026-02-20"}, {"reason", "Fel"}})
                   .code (), "voucher.not-posted");
    EXPECT_EQ (post ("/vouchers/nope/correction",
                     json::object {{"date", "2026-02-20"}, {"reason", "Fel"}})
                   .status (), 404);
    auto corrected {post (path, json::object {{"date", "2026-02-01"},
                                              {"reason", "Fel belopp"},
                                              {"with_replacement", true}})};
    ASSERT_EQ (corrected.status (), 201) << corrected.response.body;
    auto correction = corrected.body.as_object ().at ("correction").as_object ();
    auto replacement = corrected.body.as_object ().at ("replacement").as_object ();
    EXPECT_EQ (correction.at ("corrects").as_string (), id);
    EXPECT_EQ (correction.at ("signature").as_string (), "anna");
    EXPECT_EQ (correction.at ("reason").as_string (), "Fel belopp");
    EXPECT_EQ (replacement.at ("replaces").as_string (), id);
    EXPECT_EQ (corrected.header ("Location"),
               m_base + "/vouchers/" + std::string {correction.at ("id").as_string ()});
    EXPECT_EQ (get ("/vouchers/" + id).text ("corrected_by"),
               correction.at ("id").as_string ());
    auto twice {post (path, json::object {{"date", "2026-02-01"},
                                          {"reason", "Igen"}})};
    EXPECT_EQ (twice.status (), 409);
    EXPECT_EQ (twice.code (), "voucher.already-corrected");
}

/* In a year that has ended, so that it can be closed. */
TEST_F (HttpTest, FiscalYearsHistoryAndReports)
{
    ASSERT_EQ (post ("/vouchers", voucher ("2025-03-01", "1000.00", "1930", "3001"))
                   .status (), 201);
    ASSERT_EQ (post ("/vouchers", voucher ("2025-03-02", "400.00")).status (), 201);

    auto years {get ("/fiscal-years")};
    ASSERT_EQ (years.status (), 200) << years.response.body;
    auto added {post ("/fiscal-years", json::object {{"start", "2025-01-01"},
                                                     {"end", "2025-12-31"}})};
    ASSERT_EQ (added.status (), 201) << added.response.body;
    EXPECT_EQ (added.text ("key"), "2025");
    EXPECT_TRUE (added.body.as_object ().at ("stored").as_bool ());
    EXPECT_EQ (post ("/fiscal-years", json::object {{"start", "2025-01-01"}})
                   .text ("field"), "end");
    EXPECT_EQ (post ("/fiscal-years", json::object {{"start", "2025-06-01"},
                                                    {"end", "2026-05-31"}})
                   .status (), 409);

    /* The voucher for the year's result. */
    json::object result {{"result_account", m_accounts["8999"]},
                         {"equity_account", m_accounts["2099"]},
                         {"text", "Årets resultat"}};
    EXPECT_EQ (post ("/fiscal-years/1999/result-voucher", result).status (), 404);
    EXPECT_EQ (post ("/fiscal-years/1999/result-voucher", result).code (),
               "fiscal-year.not-found");
    auto entered {post ("/fiscal-years/2025/result-voucher", result)};
    ASSERT_EQ (entered.status (), 201) << entered.response.body;
    EXPECT_EQ (entered.text ("date"), "2025-12-31");
    EXPECT_EQ (entered.header ("Location"),
               m_base + "/vouchers/" + entered.text ("id"));
    EXPECT_EQ (post ("/fiscal-years/2025/result-voucher", result).code (),
               "result.nothing-to-enter");

    /* Closing takes no body. */
    EXPECT_EQ (call ("POST", "/fiscal-years/1999/close", "{}").status (), 404);
    EXPECT_EQ (call ("POST", "/fiscal-years/2025/close", R"({"force": true})")
                   .status (), 400);
    EXPECT_EQ (call ("POST", "/fiscal-years/2025/close", "{}",
                     {{"content-type", "text/plain"}}).status (), 415);
    auto closed {call ("POST", "/fiscal-years/2025/close")};
    ASSERT_EQ (closed.status (), 200) << closed.response.body;
    EXPECT_EQ (closed.body.as_object ().at ("posted").as_int64 (), 3);
    bool is_closed = false;
    for (const auto& year : get ("/fiscal-years").items ())
        if (year.as_object ().at ("key").as_string () == "2025")
            is_closed = year.as_object ().at ("closed").as_bool ();
    EXPECT_TRUE (is_closed);

    /* The processing history, in pages. */
    auto history {get ("/history?limit=2")};
    ASSERT_EQ (history.status (), 200) << history.response.body;
    EXPECT_EQ (history.items ().size (), 2U);
    EXPECT_FALSE (history.text ("next").empty ());
    auto event = history.items ()[0].as_object ();
    EXPECT_TRUE (event.at ("number").is_int64 ());
    EXPECT_EQ (std::string {event.at ("at").as_string ()}.back (), 'Z');
    EXPECT_EQ (get ("/history?limit=0").status (), 400);
    EXPECT_EQ (get ("/history?after=nonsense").status (), 400);
    /* The latest first, and on from there. */
    auto latest {get ("/history?limit=2&order=desc")};
    ASSERT_EQ (latest.status (), 200) << latest.response.body;
    ASSERT_EQ (latest.items ().size (), 2U);
    auto newest {latest.items ()[0].as_object ().at ("number").as_int64 ()};
    EXPECT_GT (newest, event.at ("number").as_int64 ());
    EXPECT_EQ (latest.items ()[1].as_object ().at ("number").as_int64 (),
               newest - 1);
    auto before {get ("/history?limit=2&order=desc&after=" +
                      latest.text ("next"))};
    ASSERT_EQ (before.status (), 200) << before.response.body;
    EXPECT_EQ (before.items ()[0].as_object ().at ("number").as_int64 (),
               newest - 2);
    EXPECT_EQ (get ("/history?order=sideways").status (), 400);

    /* The check of the books: nothing to find. */
    auto verified {call ("POST", "/verify", "{}")};
    ASSERT_EQ (verified.status (), 200) << verified.response.body;
    EXPECT_TRUE (verified.body.as_object ().at ("issues").as_array ().empty ());

    /* Reports. */
    EXPECT_EQ (get ("/reports/trial-balance").text ("field"), "from");
    EXPECT_EQ (get ("/reports/trial-balance?from=2025-01-01").text ("field"), "to");
    auto balance {get ("/reports/trial-balance?from=2025-01-01&to=2025-12-31")};
    ASSERT_EQ (balance.status (), 200) << balance.response.body;
    EXPECT_EQ (balance.text ("currency"), "SEK");
    EXPECT_EQ (balance.text ("debit"), balance.text ("credit"));
    EXPECT_FALSE (balance.body.as_object ().at ("rows").as_array ().empty ());

    EXPECT_EQ (get ("/reports/ledger?from=2025-01-01&to=2025-12-31").text ("field"),
               "account");
    auto ledger_path {"/reports/ledger?from=2025-01-01&to=2025-12-31&account=" +
                      m_accounts["1930"]};
    auto ledger {get (ledger_path)};
    ASSERT_EQ (ledger.status (), 200) << ledger.response.body;
    EXPECT_EQ (ledger.text ("opening"), "0.00");
    EXPECT_EQ (ledger.text ("closing"), "600.00");
    EXPECT_EQ (ledger.body.as_object ().at ("lines").as_array ().size (), 2U);
    auto page {get (ledger_path + "&limit=1")};
    EXPECT_EQ (page.body.as_object ().at ("lines").as_array ().size (), 1U);
    EXPECT_FALSE (page.text ("next").empty ());
    EXPECT_EQ (get ("/reports/ledger?from=2025-01-01&to=2025-12-31&account=nope")
                   .status (), 422);
}

/* --- Repeated requests ------------------------------------------------ */

TEST_F (HttpTest, TheLedgerInWhole)
{
    ASSERT_EQ (post ("/vouchers", voucher ("2026-01-15", "100.00")).status (), 201);
    ASSERT_EQ (lock ("2026-01-31").status (), 200);
    ASSERT_EQ (post ("/vouchers", voucher ("2026-02-15", "50.00")).status (), 201);

    EXPECT_EQ (get ("/reports/general-ledger").status (), 400);
    EXPECT_EQ (get ("/reports/general-ledger?from=2026-01-01").text ("field"), "to");
    EXPECT_EQ (get ("/reports/general-ledger?from=2026-01-01&to=2026-12-31"
                    "&posted=perhaps").text ("field"), "posted");
    EXPECT_EQ (get ("/reports/general-ledger?from=2026-01-01&to=2026-12-31"
                    "&after=x").code (), "cursor.invalid");
    auto whole {get ("/reports/general-ledger?from=2026-01-01&to=2026-12-31")};
    ASSERT_EQ (whole.status (), 200) << whole.response.body;
    const auto& accounts = whole.body.as_object ().at ("accounts").as_array ();
    ASSERT_EQ (accounts.size (), 2U);
    const auto& bank = accounts[0].as_object ();
    EXPECT_EQ (bank.at ("account").as_object ().at ("number").as_string (), "1930");
    EXPECT_EQ (bank.at ("closing").as_string (), "-150.00");
    EXPECT_FALSE (bank.contains ("more"));
    const auto& lines = bank.at ("lines").as_array ();
    ASSERT_EQ (lines.size (), 2U);
    /* The posted one has its number; the other one is said not to be. */
    EXPECT_EQ (lines[0].as_object ().at ("voucher").as_string (), "A 1");
    EXPECT_EQ (lines[0].as_object ().at ("number").as_int64 (), 1);
    EXPECT_TRUE (lines[0].as_object ().at ("posted").as_bool ());
    EXPECT_EQ (lines[0].as_object ().at ("counter_accounts").as_array ()[0].as_string (),
               "5010");
    EXPECT_FALSE (lines[1].as_object ().at ("posted").as_bool ());
    EXPECT_FALSE (lines[1].as_object ().contains ("voucher"));
    EXPECT_FALSE (lines[1].as_object ().contains ("number"));
    EXPECT_FALSE (lines[1].as_object ().contains ("foreign_amount"));

    /* What is posted only, in each of the reports. */
    auto posted {get ("/reports/general-ledger?from=2026-01-01&to=2026-12-31"
                      "&posted=true")};
    EXPECT_EQ (posted.body.as_object ().at ("accounts").as_array ()[0].as_object ()
                   .at ("closing").as_string (), "-100.00");
    EXPECT_EQ (get ("/reports/trial-balance?from=2026-01-01&to=2026-12-31"
                    "&posted=true").text ("debit"), "100.00");
    EXPECT_EQ (get ("/reports/trial-balance?from=2026-01-01&to=2026-12-31")
                   .text ("debit"), "150.00");
    EXPECT_EQ (get ("/reports/ledger?account=" + m_accounts["1930"] +
                    "&from=2026-01-01&to=2026-12-31&posted=true").text ("closing"),
               "-100.00");
    EXPECT_EQ (get ("/vouchers?sort=sideways").text ("field"), "sort");
    EXPECT_EQ (get ("/vouchers?sort=entered&order=desc").items ().size (), 2U);
}

TEST_F (HttpTest, BalanceAndResultReports)
{
    /* The layouts that come with the program. */
    auto layouts {get ("/api/v1/report-layouts")};
    ASSERT_EQ (layouts.status (), 200) << layouts.response.body;
    ASSERT_EQ (layouts.items ().size (), 2U);
    EXPECT_EQ (layouts.items ()[0].as_object ().at ("id").as_string (), "bas-2026");
    EXPECT_EQ (layouts.items ()[1].as_object ().at ("id").as_string (), "by-type");
    EXPECT_EQ (layouts.items ()[1].as_object ().at ("title").as_string (),
               said ("Efter kontotyp", "By account type"));

    ASSERT_EQ (post ("/vouchers", voucher ("2026-01-15", "100.00")).status (), 201);
    ASSERT_EQ (lock ("2026-01-31").status (), 200);
    ASSERT_EQ (post ("/vouchers", voucher ("2026-02-15", "50.00")).status (), 201);
    const std::string period {"from=2026-01-01&to=2026-12-31"};
    auto labels {[] (const Answer& report)
                 {
                     std::vector<std::string> all;
                     for (const auto& row :
                          report.body.as_object ().at ("rows").as_array ())
                         all.emplace_back (row.as_object ().at ("label").as_string ());
                     return all;
                 }};
    auto has {[&] (const Answer& report, const char* swedish, const char* english)
              {
                  auto all {labels (report)};
                  return std::find (all.begin (), all.end (),
                                    said (swedish, english)) != all.end ();
              }};

    /* A company that has chosen no layout gets the one for any chart. */
    auto balance {get ("/reports/balance?" + period)};
    ASSERT_EQ (balance.status (), 200) << balance.response.body;
    EXPECT_EQ (balance.text ("report"), "balance");
    EXPECT_EQ (balance.text ("layout"), "by-type");
    EXPECT_FALSE (balance.body.as_object ().at ("posted_only").as_bool ());
    EXPECT_TRUE (has (balance, "Tillgångar", "Assets"));
    EXPECT_TRUE (has (balance, "Beräknat resultat", "Calculated result"));
    EXPECT_FALSE (has (balance, "Kassa och bank", "Cash and bank"));
    const auto& difference = balance.body.as_object ().at ("difference").as_array ();
    ASSERT_EQ (difference.size (), 3U);
    for (const auto& amount : difference)
        EXPECT_EQ (amount.as_string (), "0.00");
    const auto& columns = balance.body.as_object ().at ("columns").as_array ();
    EXPECT_EQ (columns[0].as_object ().at ("id").as_string (), "opening");
    EXPECT_FALSE (columns[0].as_object ().contains ("from"));
    EXPECT_EQ (columns[1].as_object ().at ("from").as_string (), "2026-01-01");

    /* The layout asked for; what is posted only; the year before beside. */
    auto bas {get ("/reports/balance?" + period +
                   "&layout=bas-2026&posted=true&compare=previous-year")};
    ASSERT_EQ (bas.status (), 200) << bas.response.body;
    EXPECT_EQ (bas.text ("layout"), "bas-2026");
    EXPECT_TRUE (bas.body.as_object ().at ("posted_only").as_bool ());
    EXPECT_TRUE (has (bas, "Kassa och bank", "Cash and bank"));
    EXPECT_EQ (bas.body.as_object ().at ("columns").as_array ().size (), 4U);
    auto result {get ("/reports/result?" + period + "&layout=bas-2026")};
    ASSERT_EQ (result.status (), 200) << result.response.body;
    EXPECT_EQ (result.text ("report"), "result");
    EXPECT_FALSE (result.body.as_object ().contains ("difference"));
    EXPECT_TRUE (has (result, "Övriga externa kostnader", "Other external expenses"));
    EXPECT_TRUE (has (result, "Rörelseresultat", "Operating result"));
    const auto& last = result.body.as_object ().at ("rows").as_array ().back ();
    EXPECT_EQ (last.as_object ().at ("kind").as_string (), "total");
    EXPECT_EQ (last.as_object ().at ("label").as_string (),
               said ("Beräknat resultat", "Calculated result"));
    EXPECT_EQ (last.as_object ().at ("amounts").as_array ()[0].as_string (),
               "-150.00");

    /* What the request must say. */
    EXPECT_EQ (get ("/reports/balance?to=2026-12-31").text ("field"), "from");
    EXPECT_EQ (get ("/reports/result?from=2026-01-01").text ("field"), "to");
    EXPECT_EQ (get ("/reports/result?" + period + "&compare=last-year")
                   .text ("field"), "compare");
    EXPECT_EQ (get ("/reports/result?" + period + "&posted=some").text ("field"),
               "posted");
    auto unknown {get ("/reports/balance?" + period + "&layout=nope")};
    EXPECT_EQ (unknown.status (), 422);
    EXPECT_EQ (unknown.code (), "report-layout.unknown");
    EXPECT_EQ (unknown.text ("field"), "layout");

    /* The company chooses its layout among those that there are. */
    auto company {get ("")};
    EXPECT_FALSE (company.body.as_object ().contains ("report_layout"));
    auto refused {call ("PATCH", "", R"({"report_layout": "nope"})",
                        {{"if-match", company.header ("ETag")}})};
    EXPECT_EQ (refused.status (), 422);
    EXPECT_EQ (refused.code (), "report-layout.unknown");
    EXPECT_EQ (refused.text ("field"), "report_layout");
    auto chosen {call ("PATCH", "", R"({"report_layout": "bas-2026"})",
                       {{"if-match", company.header ("ETag")}})};
    ASSERT_EQ (chosen.status (), 200) << chosen.response.body;
    EXPECT_EQ (chosen.text ("report_layout"), "bas-2026");
    EXPECT_NE (chosen.etag (), company.etag ());
    EXPECT_EQ (get ("/reports/balance?" + period).text ("layout"), "bas-2026");

    /* A book host without the data files has no reports to give. */
    Config config;
    config.trust_headers = true;
    App bare {config};
    bare.set_company (m_id);
    auto made {request ("GET", "/reports/balance?" + period, "",
                        {{"x-gcse-user", "anna"}, {"x-gcse-role", "reader"}})};
    made.local_socket = true;
    auto none {bare.handle (made, *m_company)};
    EXPECT_EQ (none.status, 503);
    EXPECT_EQ (json::parse (none.body).as_object ().at ("code").as_string (),
               "report-layout.missing");
}

TEST_F (HttpTest, IdempotencyKey)
{
    auto body {voucher ("2026-01-15", "100.00")};
    Headers key {{"idempotency-key", "key-0001"}};
    auto first {post ("/vouchers", body, key)};
    ASSERT_EQ (first.status (), 201);
    EXPECT_EQ (first.header ("Idempotent-Replay"), "");

    /* The answer was lost and the client asks again: the same voucher,
     * not another. */
    auto again {post ("/vouchers", body, key)};
    EXPECT_EQ (again.status (), 201);
    EXPECT_EQ (again.text ("id"), first.text ("id"));
    EXPECT_EQ (again.header ("Idempotent-Replay"), "true");
    EXPECT_EQ (again.header ("Location"), first.header ("Location"));
    EXPECT_EQ (get ("/vouchers").items ().size (), 1U);

    /* The same key for something else is a fault in the client. */
    auto other {post ("/vouchers", voucher ("2026-01-16", "100.00"), key)};
    EXPECT_EQ (other.status (), 422);
    EXPECT_EQ (other.code (), "idempotency.key-reused");
    auto elsewhere {post ("/series", json::object {{"code", "B"}}, key)};
    EXPECT_EQ (elsewhere.code (), "idempotency.key-reused");

    /* Another user's keys are their own. */
    Headers bertil {{"idempotency-key", "key-0001"}, {"x-gcse-user", "bertil"},
                    {"x-gcse-role", "clerk"}, {"content-type", "application/json"}};
    auto made {request ("POST", "/vouchers", json::serialize (body), bertil)};
    made.local_socket = true;
    auto theirs {send (made)};
    EXPECT_EQ (theirs.status (), 201);
    EXPECT_NE (theirs.text ("id"), first.text ("id"));

    /* Without a key every request is a new one. */
    EXPECT_NE (post ("/vouchers", body).text ("id"),
               post ("/vouchers", body).text ("id"));

    /* A request that was refused did nothing; once it is right it may
     * carry the same key. */
    Headers second {{"idempotency-key", "key-0002"}};
    auto wrong {voucher ("2026-01-15", "100.00")};
    wrong["date"] = "2026-13-01";
    EXPECT_EQ (post ("/vouchers", wrong, second).status (), 422);
    EXPECT_EQ (post ("/vouchers", body, second).status (), 201);

    for (auto bad : {"short", "with space", "nyckel-åäö",
                     "0123456789012345678901234567890123456789012345678901234567890"
                     "1234567890123456789012345678901234567890123456789012345678901"
                     "23456789"})
    {
        auto answer {post ("/vouchers", body, {{"idempotency-key", bad}})};
        EXPECT_EQ (answer.status (), 400) << bad;
        EXPECT_EQ (answer.text ("field"), "Idempotency-Key") << bad;
    }
    /* On what does not create, the key means nothing. */
    EXPECT_EQ (get ("/vouchers", {{"idempotency-key", "x"}}).status (), 200);
}

/* --- What the stream of events is told -------------------------------- */

TEST_F (HttpTest, ChangesAreRecorded)
{
    auto& journal {m_app->journal ()};
    auto start {journal.latest ()};
    auto changes_since {[&] (uint64_t number)
                        {
                            std::vector<std::string> all;
                            for (const auto& entry :
                                 *journal.since (journal.id_of (number)))
                                all.insert (all.end (), entry.resources.begin (),
                                            entry.resources.end ());
                            return all;
                        }};

    /* Reading changes nothing. */
    get ("/vouchers");
    get ("/accounts");
    EXPECT_EQ (journal.latest (), start);

    auto made {post ("/vouchers", voucher ("2026-01-15", "100.00"),
                     {{"idempotency-key", "key-0001"}})};
    ASSERT_EQ (made.status (), 201);
    EXPECT_EQ (changes_since (start), (std::vector<std::string> {"vouchers"}));
    /* The answer again is not a change again. */
    post ("/vouchers", voucher ("2026-01-15", "100.00"),
          {{"idempotency-key", "key-0001"}});
    EXPECT_EQ (journal.latest (), start + 1);

    /* Nor is a request that was refused. */
    post ("/vouchers", voucher ("2026-02-30", "100.00"));
    call ("PUT", "/vouchers/" + made.text ("id"),
          json::serialize (voucher ("2026-01-16", "100.00")),
          {{"if-match", "\"stale\""}});
    EXPECT_EQ (journal.latest (), start + 1);

    auto id {made.text ("id")};
    call ("PUT", "/vouchers/" + id,
          json::serialize (voucher ("2026-01-16", "100.00")),
          {{"if-match", made.etag ()}});
    EXPECT_EQ (changes_since (start + 1),
               (std::vector<std::string> {"vouchers", "vouchers/" + id}));

    auto before {journal.latest ()};
    ASSERT_EQ (lock ("2026-01-31").status (), 200);
    auto locked {changes_since (before)};
    EXPECT_NE (std::find (locked.begin (), locked.end (), "lock"), locked.end ());
    EXPECT_NE (std::find (locked.begin (), locked.end (), "history"), locked.end ());

    /* The events themselves are the transport's to send. */
    auto events {request ("GET", "/events", "",
                          {{"x-gcse-user", "anna"}, {"x-gcse-role", "reader"}})};
    events.local_socket = true;
    auto prepared {m_app->prepare (events)};
    ASSERT_TRUE (prepared.response.has_value ());
    EXPECT_TRUE (prepared.response->event_stream);
    EXPECT_FALSE (static_cast<bool> (prepared.work));
}

/* Whose command a change was, and which of their windows it came from. */
TEST_F (HttpTest, AChangeSaysWhoseItWas)
{
    auto& journal {m_app->journal ()};
    auto start {journal.latest ()};
    ASSERT_EQ (post ("/vouchers", voucher ("2026-01-15", "100.00"),
                     {{"x-gcse-client", "window-one"}}).status (), 201);
    ASSERT_EQ (post ("/vouchers", voucher ("2026-01-16", "100.00")).status (), 201);
    auto entries {*journal.since (journal.id_of (start))};
    ASSERT_EQ (entries.size (), 2U);
    EXPECT_EQ (entries[0].by, "anna");
    EXPECT_EQ (entries[0].client, "window-one");
    EXPECT_EQ (entries[1].by, "anna");
    EXPECT_EQ (entries[1].client, "");

    /* What is no name for a window is refused, and nothing is done. */
    for (const std::string& bad : {std::string {"short"}, std::string {"with space"},
                                  std::string {"semi;colon"}, std::string (65, 'x')})
    {
        auto answer {post ("/vouchers", voucher ("2026-01-17", "100.00"),
                           {{"x-gcse-client", bad}})};
        EXPECT_EQ (answer.status (), 400) << bad;
        EXPECT_EQ (answer.text ("field"), "X-GCSE-Client") << bad;
    }
    EXPECT_EQ (journal.latest (), start + 2);

    /* What the user is called is the gateway's to say, in a form that a
     * header can carry; what cannot be read is no name. */
    auto named {[&] (const std::string& name)
                {
                    auto asked {request ("GET", "/accounts", "",
                                         {{"x-gcse-user", "bob"},
                                          {"x-gcse-role", "reader"},
                                          {"x-gcse-user-name", name}})};
                    asked.local_socket = true;
                    return m_app->prepare (asked).identity.name;
                }};
    EXPECT_EQ (named ("Bj%C3%B6rn%20Ek%2C%20100%20%25"), "Björn Ek, 100 %");
    EXPECT_EQ (named ("Anna"), "Anna");
    EXPECT_EQ (named ("%ZZ"), "");
    EXPECT_EQ (named ("a%0Ab"), "");
    EXPECT_EQ (named (std::string (201, 'x')), "");
    /* And nobody else's. */
    EXPECT_EQ (tcp ("GET", "/api/v1/server",
                    {{"authorization", "Bearer " + token},
                     {"x-gcse-user-name", "Eve"}}).status (), 400);
}

/* Who has the company open, and where they are. */
TEST_F (HttpTest, WhoIsHere)
{
    auto& presence {m_app->presence ()};
    auto& journal {m_app->journal ()};
    auto start {journal.latest ()};
    int told = 0;
    presence.on_change ([&] { ++told; });
    auto put {[&] (const std::string& client, const std::string& body,
                   const std::string& role = "reader")
              { return call ("PUT", "/presence/" + client, body, {}, role); }};

    /* A window that does not listen is not here. */
    auto absent {put ("window-one", R"({"resource": "vouchers"})")};
    EXPECT_EQ (absent.status (), 404);
    EXPECT_EQ (absent.text ("code"), "presence.not-found");
    EXPECT_TRUE (presence.all ().empty ());

    /* It is, once it has a stream; a second stream is the same window. */
    EXPECT_TRUE (presence.arrive ("anna", "Anna Berg", "window-one"));
    EXPECT_EQ (told, 1);
    EXPECT_FALSE (presence.arrive ("anna", "Anna Berg", "window-one"));
    EXPECT_EQ (told, 1);

    auto said {put ("window-one", R"({"resource": "vouchers/abc", "editing": true})")};
    EXPECT_EQ (said.status (), 204) << said.response.body;
    EXPECT_TRUE (said.response.body.empty ());
    EXPECT_EQ (told, 2);
    /* The same again is nothing to tell. */
    EXPECT_EQ (put ("window-one",
                    R"({"resource": "vouchers/abc", "editing": true})").status (), 204);
    EXPECT_EQ (told, 2);
    ASSERT_EQ (presence.all ().size (), 1U);
    EXPECT_EQ (presence.all ()[0],
               (Presence::One {"window-one", "anna", "Anna Berg", "vouchers/abc", true}));

    /* Another user's window of the same name is another window, and is
     * not moved by this one. */
    EXPECT_TRUE (presence.arrive ("bob", "", "window-one"));
    EXPECT_EQ (put ("window-one", R"({})").status (), 204);
    ASSERT_EQ (presence.all ().size (), 2U);
    EXPECT_EQ (presence.all ()[0],
               (Presence::One {"window-one", "anna", "Anna Berg", "", false}));
    EXPECT_EQ (presence.all ()[1], (Presence::One {"window-one", "bob", "", "", false}));

    /* What cannot be a place, or a window. */
    for (auto bad : {R"({"resource": "with space"})", R"({"resource": "tab\there"})",
                     R"({"editing": "yes"})", R"({"resource": 1})",
                     R"({"resource": "vouchers", "more": 1})", "[]"})
        EXPECT_GE (put ("window-one", bad).status (), 400) << bad;
    EXPECT_GE (put ("window-one",
                    R"({"resource": ")" + std::string (201, 'x') + R"("})").status (),
               400);
    EXPECT_EQ (put ("short", R"({})").status (), 404);
    EXPECT_EQ (put ("with%20space", R"({})").status (), 404);
    ASSERT_EQ (presence.all ().size (), 2U);
    EXPECT_EQ (presence.all ()[0].resource, "");

    /* It is here until the last of its streams is closed. */
    auto before {told};
    presence.leave ("anna", "window-one");
    EXPECT_EQ (told, before);
    EXPECT_EQ (presence.all ().size (), 2U);
    presence.leave ("anna", "window-one");
    EXPECT_EQ (told, before + 1);
    ASSERT_EQ (presence.all ().size (), 1U);
    EXPECT_EQ (presence.all ()[0].user, "bob");
    EXPECT_EQ (put ("window-one", R"({"resource": "vouchers"})").status (), 404);
    presence.leave ("nobody", "window-none");
    EXPECT_EQ (told, before + 1);

    /* None of it is a change to the books. */
    EXPECT_EQ (journal.latest (), start);
    presence.on_change (nullptr);
}

/* What is prepared away from the engine is ready or refused before the
 * engine is asked. */
TEST_F (HttpTest, PreparedAwayFromTheEngine)
{
    Headers who {{"x-gcse-user", "anna"}, {"x-gcse-role", "clerk"}};
    auto ask {[&] (const std::string& method, const std::string& target,
                   const std::string& body = "")
              {
                  auto made {request (method, target, body, who)};
                  made.local_socket = true;
                  return m_app->prepare (made);
              }};
    /* Refused without the engine: no login, no right, a body that is
     * wrong. */
    EXPECT_TRUE (ask ("GET", "/nothing").response.has_value ());
    EXPECT_TRUE (ask ("POST", "/accounts", "{}").response.has_value ());
    EXPECT_EQ (ask ("POST", "/accounts", "{}").response->status, 403);
    EXPECT_EQ (ask ("POST", "/vouchers", "{}").response->status, 400);
    /* Work for the engine. */
    auto work {ask ("GET", "/vouchers")};
    EXPECT_FALSE (work.response.has_value ());
    ASSERT_TRUE (static_cast<bool> (work.work));
    EXPECT_EQ (work.identity.user, "anna");
    EXPECT_EQ (work.identity.role, Role::Clerk);
    EXPECT_EQ (m_app->run (work, *m_company).status, 200);
}

/* A fault in the program is answered for, and the company is loaded again. */
TEST_F (HttpTest, SomethingThatShouldNotHappen)
{
    auto made {request ("GET", "/vouchers", "",
                        {{"x-gcse-user", "anna"}, {"x-gcse-role", "reader"}})};
    made.local_socket = true;
    auto work {m_app->prepare (made)};
    ASSERT_TRUE (static_cast<bool> (work.work));
    work.work = [] (gcse::Company&) -> Response
    {
        throw std::runtime_error {"a secret of the program"};
    };
    auto answer {m_app->run (work, *m_company)};
    EXPECT_EQ (answer.status, 500);
    EXPECT_NE (answer.body.find ("server.failed"), std::string::npos);
    EXPECT_EQ (answer.body.find ("secret"), std::string::npos);
    EXPECT_TRUE (m_app->broken ());
}

/* --- The web client's files ------------------------------------------- */

namespace
{

/* A directory of files that is gone when the test is. */
class WebRoot
{
public:
    explicit WebRoot (const std::map<std::string, std::string>& files)
    {
        m_dir = g_dir_make_tmp ("gcse-web-XXXXXX", nullptr);
        for (const auto& [name, content] : files)
        {
            auto path {std::string {m_dir} + "/" + name};
            auto parent {g_path_get_dirname (path.c_str ())};
            g_mkdir_with_parents (parent, 0700);
            g_free (parent);
            g_file_set_contents (path.c_str (), content.data (),
                                 static_cast<gssize> (content.size ()), nullptr);
        }
    }
    ~WebRoot ()
    {
        std::string command {"rm -rf '" + std::string {m_dir} + "'"};
        if (std::system (command.c_str ()) != 0)
            ADD_FAILURE () << "could not remove " << m_dir;
        g_free (m_dir);
    }
    std::string path () const { return m_dir; }

private:
    char* m_dir;
};

const std::map<std::string, std::string> client_files {
    {"index.html", "<!doctype html><title>GnuCash SE</title>"},
    {"theme.js", "document.documentElement.dataset.theme = 'dark';"},
    {"_app/immutable/entry/start.abc123.js", "export const start = 1;"},
    {"_app/immutable/assets/app.def456.css", "body { margin: 0 }"},
    {"_app/version.json", "{\"version\":\"1\"}"},
    {"fonts/inter.woff2", std::string ("wOF2\0\1\2", 7)},
};

std::string
header_of (const Response& response, const std::string& name)
{
    for (const auto& [key, value] : response.headers)
        if (key == name)
            return value;
    return "";
}

} // namespace

TEST (Http, StaticFiles)
{
    WebRoot root {client_files};
    auto loaded {StaticFiles::load (root.path ())};
    ASSERT_TRUE (loaded.has_value ()) << loaded.error ();
    const auto& files {**loaded};
    EXPECT_EQ (files.files (), client_files.size ());

    auto index {files.get ("/", "")};
    EXPECT_EQ (index.status, 200);
    EXPECT_EQ (index.body, client_files.at ("index.html"));
    EXPECT_EQ (header_of (index, "Content-Type"), "text/html; charset=utf-8");
    EXPECT_EQ (header_of (index, "Cache-Control"), "no-cache");
    EXPECT_EQ (header_of (index, "Referrer-Policy"), "no-referrer");
    EXPECT_EQ (header_of (index, "Cross-Origin-Opener-Policy"), "same-origin");
    EXPECT_EQ (header_of (index, "X-Frame-Options"), "DENY");
    EXPECT_NE (header_of (index, "Permissions-Policy").find ("camera=()"),
               std::string::npos);
    auto policy {header_of (index, "Content-Security-Policy")};
    EXPECT_EQ (policy,
               "default-src 'self'; script-src 'self'; style-src 'self'; "
               "img-src 'self' data:; font-src 'self'; connect-src 'self'; "
               "object-src 'none'; base-uri 'none'; form-action 'self'; "
               "frame-ancestors 'none'");
    EXPECT_EQ (files.get ("/index.html", "").body, index.body);

    /* The client's own addresses give the client; a file that is asked
     * for by name and is not there, is not there. */
    EXPECT_EQ (files.get ("/c/abc/vouchers", "").body, index.body);
    EXPECT_EQ (files.get ("/c/abc/vouchers/", "").body, index.body);
    EXPECT_EQ (files.get ("/missing.js", "").status, 404);
    EXPECT_EQ (files.get ("/_app/immutable/entry/other.js", "").status, 404);
    EXPECT_EQ (header_of (files.get ("/missing.js", ""), "Cache-Control"),
               "no-store");

    auto script {files.get ("/_app/immutable/entry/start.abc123.js", "")};
    EXPECT_EQ (script.status, 200);
    EXPECT_EQ (header_of (script, "Content-Type"), "text/javascript; charset=utf-8");
    EXPECT_EQ (header_of (script, "Cache-Control"),
               "public, max-age=31536000, immutable");
    EXPECT_EQ (header_of (files.get ("/_app/immutable/assets/app.def456.css", ""),
                          "Content-Type"), "text/css; charset=utf-8");
    EXPECT_EQ (header_of (files.get ("/_app/version.json", ""), "Cache-Control"),
               "no-cache");
    auto font {files.get ("/fonts/inter.woff2", "")};
    EXPECT_EQ (header_of (font, "Content-Type"), "font/woff2");
    EXPECT_EQ (font.body.size (), 7U);
    EXPECT_EQ (files.get ("/theme%2Ejs", "").body, client_files.at ("theme.js"));

    /* What the caller already has is not sent again. */
    auto etag {header_of (script, "ETag")};
    ASSERT_GT (etag.size (), 2U);
    auto same {files.get ("/_app/immutable/entry/start.abc123.js",
                          etag.substr (1, etag.size () - 2))};
    EXPECT_EQ (same.status, 304);
    EXPECT_TRUE (same.body.empty ());
    EXPECT_EQ (header_of (same, "ETag"), etag);
    EXPECT_EQ (files.get ("/theme.js", "other").status, 200);

    /* Nothing outside the directory can be named. */
    for (auto path : {"/../etc/passwd", "/%2e%2e/%2e%2e/etc/passwd",
                      "/..%2f..%2fetc/passwd", "//etc/passwd", "/%00",
                      "/fonts/../../etc/passwd.x", "/gcse-web.json"})
        EXPECT_NE (files.get (path, "").status, 200) << path;
    EXPECT_NE (files.get ("/%zz", "").status, 200);
}

TEST (Http, StaticFilesAreChecked)
{
    EXPECT_FALSE (StaticFiles::load ("/nonexistent/web"));
    {
        WebRoot empty {{{"app.js", "1"}}};
        auto loaded {StaticFiles::load (empty.path ())};
        ASSERT_FALSE (loaded.has_value ());
        EXPECT_NE (loaded.error ().find ("index.html"), std::string::npos);
    }
    /* What the build wrote into the page is let in by its checksum. */
    {
        auto files {client_files};
        files["gcse-web.json"] =
            R"({"script-src": ["'sha256-AbCd+/0123456789AbCd+/0123456789AbCd+/01234='"],
                "style-src-attr": ["'unsafe-inline'"]})";
        WebRoot root {files};
        auto loaded {StaticFiles::load (root.path ())};
        ASSERT_TRUE (loaded.has_value ()) << loaded.error ();
        const auto& policy {(*loaded)->content_security_policy ()};
        EXPECT_NE (policy.find ("script-src 'self' 'sha256-AbCd+/0123456789AbCd+/"
                                "0123456789AbCd+/01234=';"), std::string::npos);
        EXPECT_NE (policy.find ("style-src 'self'; style-src-attr 'unsafe-inline';"),
                   std::string::npos);
        /* The settings are read, not served. */
        EXPECT_EQ ((*loaded)->files (), client_files.size ());
        EXPECT_EQ ((*loaded)->get ("/gcse-web.json", "").status, 404);
    }
    /* Nothing else is: a file that asks for more stops the server from
     * starting. */
    for (auto settings :
         {R"({"script-src": ["'unsafe-inline'"]})",
          R"({"script-src": ["'unsafe-eval'"]})",
          R"({"script-src": ["https://evil.example"]})",
          R"({"script-src": ["'sha256-abc'; img-src *"]})",
          R"({"style-src": ["'unsafe-inline'"]})",
          R"({"script-src": "'sha256-abc='"})",
          R"({"connect-src": ["https://evil.example"]})",
          R"(["'sha256-abc='"])", "not json"})
    {
        auto files {client_files};
        files["gcse-web.json"] = settings;
        WebRoot root {files};
        EXPECT_FALSE (StaticFiles::load (root.path ())) << settings;
    }
    /* A link out of the directory is not followed. */
    {
        WebRoot root {client_files};
        ASSERT_EQ (symlink ("/etc/hostname",
                            (root.path () + "/hostname.txt").c_str ()), 0);
        auto loaded {StaticFiles::load (root.path ())};
        ASSERT_TRUE (loaded.has_value ());
        EXPECT_EQ ((*loaded)->get ("/hostname.txt", "").status, 404);
    }
}

/* --- Sessions --------------------------------------------------------- */

TEST (Http, Sessions)
{
    using namespace std::chrono_literals;
    auto now {std::chrono::steady_clock::now ()};
    Sessions sessions {[&now] { return now; }};

    EXPECT_EQ (secret_hex (32).size (), 64U);
    EXPECT_NE (secret_hex (32), secret_hex (32));
    EXPECT_TRUE (same_secret ("abc", "abc"));
    EXPECT_FALSE (same_secret ("abc", "abd"));
    EXPECT_FALSE (same_secret ("ab", "abc"));
    EXPECT_FALSE (same_secret ("abcd", "abc"));
    EXPECT_FALSE (same_secret ("", ""));

    /* A code is good once. */
    auto code {sessions.new_code ()};
    ASSERT_TRUE (code.has_value ());
    EXPECT_EQ (code->size (), 64U);
    EXPECT_FALSE (sessions.redeem ("nonsense"));
    EXPECT_FALSE (sessions.redeem (""));
    auto session {sessions.redeem (*code)};
    ASSERT_TRUE (session.has_value ());
    EXPECT_EQ (session->id.size (), 64U);
    EXPECT_NE (session->id, session->csrf);
    EXPECT_NE (session->id, *code);
    EXPECT_FALSE (sessions.redeem (*code));

    /* And for a minute; ten at the most. */
    auto late {sessions.new_code ()};
    now += 59s;
    auto in_time {sessions.new_code ()};
    now += 2s;
    EXPECT_FALSE (sessions.redeem (*late));
    EXPECT_TRUE (sessions.redeem (*in_time));
    auto longer {sessions.new_code (std::chrono::hours {5})};
    now += 599s;
    EXPECT_TRUE (sessions.redeem (*longer));
    auto longest {sessions.new_code (std::chrono::hours {5})};
    now += 601s;
    EXPECT_FALSE (sessions.redeem (*longest));

    /* Only so many wait to be used; when one has gone, another fits. */
    std::vector<std::string> codes;
    for (size_t i = 0; i < Sessions::most_codes; ++i)
        codes.push_back (*sessions.new_code ());
    EXPECT_FALSE (sessions.new_code ());
    EXPECT_TRUE (sessions.redeem (codes[3]));
    EXPECT_TRUE (sessions.new_code ());
    now += 61s;
    EXPECT_TRUE (sessions.new_code ());

    /* A session lives while it is used, and ends when it is ended. */
    EXPECT_EQ (sessions.find (session->id)->csrf, session->csrf);
    EXPECT_FALSE (sessions.find (session->csrf));
    EXPECT_FALSE (sessions.find (""));
    now += 11h;
    EXPECT_TRUE (sessions.find (session->id));
    now += 11h;
    EXPECT_TRUE (sessions.find (session->id));
    now += 12h + 1s;
    EXPECT_FALSE (sessions.find (session->id));

    auto another {sessions.redeem (*sessions.new_code ())};
    ASSERT_TRUE (another.has_value ());
    sessions.end (another->id);
    EXPECT_FALSE (sessions.find (another->id));

    /* More sessions than there is room for end the one idle longest. */
    auto first {sessions.redeem (*sessions.new_code ())};
    now += 1s;
    std::string last;
    for (size_t i = 0; i < Sessions::most_sessions; ++i)
        last = sessions.redeem (*sessions.new_code ())->id;
    EXPECT_FALSE (sessions.find (first->id));
    EXPECT_TRUE (sessions.find (last));
}

namespace
{

/* A book host that serves the web client on its own, and a browser. */
class BrowserTest : public HttpTest
{
protected:
    void SetUp () override
    {
        HttpTest::SetUp ();
        m_root = std::make_unique<WebRoot> (client_files);
        Config config;
        config.token = token;
        config.authority = authority;
        config.user = "anna";
        config.role = Role::Accountant;
        config.web = *StaticFiles::load (m_root->path ());
        config.web_sessions = true;
        m_now = std::chrono::steady_clock::now ();
        m_app = std::make_unique<App> (config, [this] { return m_now; });
        m_app->set_company (m_id);
    }

    void TearDown () override
    {
        HttpTest::TearDown ();
        m_root.reset ();
    }

    /* What a browser on the book host's own page sends. */
    Answer browser (const std::string& method, const std::string& target,
                    const std::string& body = "", Headers headers = {})
    {
        if (!headers.count ("host"))
            headers["host"] = authority;
        if (!m_cookie.empty () && !headers.count ("cookie"))
            headers["cookie"] = m_cookie;
        if (method != "GET" && method != "HEAD")
        {
            if (!headers.count ("origin"))
                headers["origin"] = "http://" + authority;
            if (!m_csrf.empty () && !headers.count ("x-gcse-csrf"))
                headers["x-gcse-csrf"] = m_csrf;
        }
        /* A header with an empty value stands for one that is left out. */
        std::erase_if (headers, [] (const auto& header)
                       { return header.second.empty (); });
        return send (request (method, target, body, headers));
    }

    std::string new_code ()
    {
        auto made {tcp ("POST", "/api/v1/session/codes",
                        {{"authorization", "Bearer " + token}})};
        EXPECT_EQ (made.status (), 201) << made.response.body;
        return made.text ("code");
    }

    /* Log the browser in: a code from the holder of the token. */
    void log_in ()
    {
        m_cookie.clear ();
        m_csrf.clear ();
        auto made {browser ("POST", "/api/v1/session",
                            json::serialize (json::object {{"code", new_code ()}}))};
        ASSERT_EQ (made.status (), 201) << made.response.body;
        auto cookie {made.header ("Set-Cookie")};
        m_cookie = cookie.substr (0, cookie.find (';'));
        m_csrf = made.text ("csrf_token");
    }

    std::unique_ptr<WebRoot> m_root;
    std::chrono::steady_clock::time_point m_now;
    std::string m_cookie;
    std::string m_csrf;
};

} // namespace

TEST_F (BrowserTest, TheWebClientIsServed)
{
    /* Without a login: the client holds no secrets. */
    auto made {request ("GET", "/api/v1/health", "", {{"host", authority}})};
    for (auto path : {"/", "/index.html", "/c/x/vouchers"})
    {
        made.path = path;
        auto answer {m_app->handle (made, *m_company)};
        EXPECT_EQ (answer.status, 200) << path;
        EXPECT_EQ (answer.body, client_files.at ("index.html")) << path;
        EXPECT_EQ (header_of (answer, "Cache-Control"), "no-cache");
        EXPECT_EQ (header_of (answer, "X-Content-Type-Options"), "nosniff");
        EXPECT_EQ (header_of (answer, "Cross-Origin-Resource-Policy"),
                   "same-origin");
        EXPECT_FALSE (header_of (answer, "Content-Security-Policy").empty ());
    }
    made.path = "/theme.js";
    made.method = "HEAD";
    auto head {m_app->prepare (made)};
    ASSERT_TRUE (head.response.has_value ());
    EXPECT_TRUE (head.head);
    EXPECT_EQ (head.response->status, 200);

    /* Only read. */
    made.method = "POST";
    auto posted {m_app->handle (made, *m_company)};
    EXPECT_EQ (posted.status, 405);
    EXPECT_EQ (header_of (posted, "Allow"), "GET, HEAD");

    /* What is under /api is the API, never the client. */
    for (auto path : {"/api", "/api/", "/api/v1", "/api/v1/nothing", "/api/v2/x",
                      "/api/index.html"})
    {
        made.method = "GET";
        made.path = path;
        auto answer {m_app->handle (made, *m_company)};
        EXPECT_EQ (answer.status, 404) << path;
        EXPECT_EQ (header_of (answer, "Content-Type"), "application/problem+json")
            << path;
        EXPECT_EQ (header_of (answer, "Cache-Control"), "no-store") << path;
    }

    /* And only to a request that is addressed to the book host: a page
     * that found the port through a name of its own gets nothing. */
    made.path = "/";
    made.headers["host"] = "evil.example:8123";
    EXPECT_EQ (m_app->handle (made, *m_company).status, 400);

    /* Not over the Unix socket, where the gateway serves the client. */
    made.headers["host"] = authority;
    made.local_socket = true;
    EXPECT_EQ (m_app->handle (made, *m_company).status, 404);
}

TEST_F (BrowserTest, ACodeBecomesASession)
{
    /* Not logged in. */
    auto nobody {browser ("GET", "/api/v1/session")};
    EXPECT_EQ (nobody.status (), 401);
    EXPECT_EQ (nobody.code (), "auth.required");

    /* The holder of the token asks for a code. */
    auto asked {tcp ("POST", "/api/v1/session/codes",
                     {{"authorization", "Bearer " + token},
                      {"content-type", "application/json"}},
                     R"({"expires_in": 300})")};
    ASSERT_EQ (asked.status (), 201) << asked.response.body;
    auto code {asked.text ("code")};
    EXPECT_EQ (code.size (), 64U);
    EXPECT_EQ (asked.text ("url"), "http://" + authority + "/#code=" + code);
    EXPECT_EQ (asked.body.as_object ().at ("expires_in").as_int64 (), 300);
    for (auto body : {R"({"expires_in": 0})", R"({"expires_in": 601})",
                      R"({"expires_in": "long"})", R"({"minutes": 5})"})
        EXPECT_EQ (tcp ("POST", "/api/v1/session/codes",
                        {{"authorization", "Bearer " + token},
                         {"content-type", "application/json"}}, body).status (),
                   400) << body;
    EXPECT_EQ (tcp ("POST", "/api/v1/session/codes").status (), 401);

    /* A wrong code is no code; the right one is good once. */
    auto wrong {browser ("POST", "/api/v1/session", R"({"code": "nonsense"})")};
    EXPECT_EQ (wrong.status (), 401);
    EXPECT_EQ (wrong.code (), "session.code-invalid");
    EXPECT_TRUE (wrong.header ("Set-Cookie").empty ());
    EXPECT_EQ (browser ("POST", "/api/v1/session", "{}").status (), 400);
    EXPECT_EQ (browser ("POST", "/api/v1/session", R"({"code": 5})").text ("field"),
               "code");
    /* A user name and a password are what the gateway signs in with; a
     * book host has no users. Half of it, or both ways at once, is no
     * way to sign in anywhere. */
    auto by_password {browser ("POST", "/api/v1/session",
                               R"({"username": "anna", "password": "ett-langt-losenord"})")};
    EXPECT_EQ (by_password.status (), 404);
    EXPECT_EQ (by_password.code (), "session.unavailable");
    EXPECT_TRUE (by_password.header ("Set-Cookie").empty ());
    auto half {browser ("POST", "/api/v1/session", R"({"username": "anna"})")};
    EXPECT_EQ (half.status (), 400);
    EXPECT_EQ (half.text ("field"), "password");
    EXPECT_EQ (browser ("POST", "/api/v1/session",
                        R"({"code": "c", "username": "anna", "password": "p"})")
                   .status (), 400);
    EXPECT_EQ (browser ("POST", "/api/v1/session", R"({"code": "c", "extra": 1})")
                   .status (), 400);
    auto body {json::serialize (json::object {{"code", code}})};
    /* A browser says where its request comes from; nothing else logs in. */
    EXPECT_EQ (browser ("POST", "/api/v1/session", body, {{"origin", ""}}).status (),
               403);
    EXPECT_EQ (browser ("POST", "/api/v1/session", body,
                        {{"origin", "http://127.0.0.1:9999"}}).status (), 403);
    EXPECT_EQ (browser ("POST", "/api/v1/session", body,
                        {{"content-type", "text/plain"}}).status (), 415);

    auto made {browser ("POST", "/api/v1/session", body)};
    ASSERT_EQ (made.status (), 201) << made.response.body;
    EXPECT_EQ (made.text ("user"), "anna");
    EXPECT_EQ (made.text ("display_name"), "anna");
    EXPECT_FALSE (made.body.as_object ().contains ("role"));
    EXPECT_EQ (made.text ("login"), "browser");
    EXPECT_EQ (made.text ("csrf_token").size (), 64U);
    auto cookie {made.header ("Set-Cookie")};
    EXPECT_EQ (cookie.rfind ("gcse_session_8123=", 0), 0U) << cookie;
    EXPECT_NE (cookie.find ("; Path=/api; HttpOnly; SameSite=Strict"),
               std::string::npos) << cookie;
    EXPECT_EQ (cookie.find ("Max-Age"), std::string::npos);
    /* The secrets are in the cookie and the answer, nowhere else. */
    EXPECT_EQ (made.response.body.find (cookie.substr (18, 64)), std::string::npos);
    EXPECT_EQ (made.header ("Cache-Control"), "no-store");
    EXPECT_EQ (browser ("POST", "/api/v1/session", body).status (), 401);

    /* With the cookie, the browser is the user the book host was
     * started for. */
    m_cookie = cookie.substr (0, cookie.find (';'));
    m_csrf = made.text ("csrf_token");
    auto who {browser ("GET", "/api/v1/session")};
    ASSERT_EQ (who.status (), 200) << who.response.body;
    EXPECT_EQ (who.text ("login"), "browser");
    EXPECT_EQ (who.text ("csrf_token"), m_csrf);
    /* Nothing that belongs to no company is for a book host to allow;
     * what the session may do in the company is said with the company. */
    EXPECT_TRUE (who.body.as_object ().at ("permissions").as_array ().empty ());
    auto companies {browser ("GET", "/api/v1/companies")};
    ASSERT_EQ (companies.status (), 200) << companies.response.body;
    auto reached = companies.items ()[0].as_object ();
    EXPECT_EQ (reached.at ("role").as_string (), "accountant");
    auto permissions = reached.at ("permissions").as_array ();
    auto may {[&] (const char* permission)
              {
                  return std::find (permissions.begin (), permissions.end (),
                                    json::value {permission}) != permissions.end ();
              }};
    EXPECT_TRUE (may ("vouchers.write"));
    EXPECT_TRUE (may ("posting.lock"));
    EXPECT_FALSE (may ("company.write"));
    EXPECT_FALSE (may ("session"));
    EXPECT_EQ (browser ("GET", "/accounts").status (), 200);
    auto account {browser ("POST", "/accounts",
                           R"({"number": "1910", "name": "Kassa", "type": "cash"})")};
    EXPECT_EQ (account.status (), 201) << account.response.body;
    /* What the role does not allow, the session does not either. */
    EXPECT_EQ (browser ("POST", "/series", R"({"code": "B"})").status (), 403);
    /* The stream of events is a GET: the cookie is enough. */
    EXPECT_EQ (browser ("GET", "/events").status (), 200);

    /* The token says who one is in its own way. */
    auto holder {tcp ("GET", "/api/v1/session",
                      {{"authorization", "Bearer " + token}})};
    EXPECT_EQ (holder.status (), 200);
    EXPECT_EQ (holder.text ("login"), "token");
    EXPECT_FALSE (holder.body.as_object ().contains ("csrf_token"));

    /* Ended, the session is gone and the cookie taken back. */
    auto ended {browser ("DELETE", "/api/v1/session")};
    EXPECT_EQ (ended.status (), 204);
    EXPECT_NE (ended.header ("Set-Cookie").find ("gcse_session_8123=; "),
               std::string::npos);
    EXPECT_NE (ended.header ("Set-Cookie").find ("Max-Age=0"), std::string::npos);
    auto after {browser ("GET", "/accounts")};
    EXPECT_EQ (after.status (), 401);
    EXPECT_EQ (after.code (), "session.ended");
    /* For the holder of the token there is nothing to end. */
    EXPECT_EQ (tcp ("DELETE", "/api/v1/session",
                    {{"authorization", "Bearer " + token}}).status (), 204);
}

TEST_F (BrowserTest, OtherPagesCannotUseTheSession)
{
    log_in ();
    auto account {R"({"number": "1910", "name": "Kassa", "type": "cash"})"};
    ASSERT_EQ (browser ("POST", "/accounts", account).status (), 201);
    auto other {R"({"number": "1920", "name": "Plusgiro", "type": "bank"})"};

    /* The browser sends the cookie with whatever any page asks of this
     * address. A change needs more than the cookie. */
    auto no_csrf {browser ("POST", "/accounts", other, {{"x-gcse-csrf", ""}})};
    EXPECT_EQ (no_csrf.status (), 403);
    EXPECT_EQ (no_csrf.code (), "session.csrf");
    EXPECT_EQ (browser ("POST", "/accounts", other,
                        {{"x-gcse-csrf", std::string (64, '0')}}).code (),
               "session.csrf");
    auto no_origin {browser ("POST", "/accounts", other, {{"origin", ""}})};
    EXPECT_EQ (no_origin.status (), 403);
    EXPECT_EQ (no_origin.code (), "request.origin");
    /* A page of another program on this machine: another port. */
    EXPECT_EQ (browser ("POST", "/accounts", other,
                        {{"origin", "http://127.0.0.1:3000"}}).status (), 403);
    EXPECT_EQ (browser ("POST", "/accounts", other,
                        {{"sec-fetch-site", "same-site"}}).status (), 403);
    EXPECT_EQ (browser ("POST", "/accounts", other,
                        {{"sec-fetch-site", "cross-site"}}).status (), 403);
    EXPECT_EQ (browser ("DELETE", "/api/v1/session", "", {{"x-gcse-csrf", ""}})
                   .status (), 403);
    for (auto method : {"PATCH", "DELETE"})
        EXPECT_EQ (browser (method, "/accounts/x", "{}", {{"x-gcse-csrf", ""}})
                       .status (), 403) << method;
    EXPECT_EQ (browser ("PUT", "/vouchers/x", "{}", {{"x-gcse-csrf", ""}}).status (),
               403);
    EXPECT_EQ (browser ("GET", "/accounts").items ().size (), 6U);

    /* A page of another site is refused whatever it asks, reading too,
     * and before anything is said about a login. A request that a person
     * typed, or that no browser made, says "none" or nothing. */
    for (auto site : {"cross-site", "same-site"})
    {
        auto reading {browser ("GET", "/accounts", "", {{"sec-fetch-site", site}})};
        EXPECT_EQ (reading.status (), 403) << site;
        EXPECT_EQ (reading.code (), "request.origin") << site;
        EXPECT_EQ (browser ("GET", "/api/v1/session", "",
                            {{"sec-fetch-site", site}, {"cookie", "x=y"}})
                       .status (), 403) << site;
    }
    EXPECT_EQ (browser ("GET", "/accounts", "", {{"sec-fetch-site", "none"}})
                   .status (), 200);
    EXPECT_EQ (tcp ("GET", "/accounts", {{"authorization", "Bearer " + token},
                                         {"sec-fetch-site", "cross-site"}})
                   .status (), 403);
    /* The client itself may be opened from anywhere: by a link, say. */
    auto opened {request ("GET", "/api/v1/health", "",
                          {{"host", authority}, {"sec-fetch-site", "cross-site"}})};
    opened.path = "/";
    EXPECT_EQ (m_app->handle (opened, *m_company).status, 200);

    /* The same request from the book host's own page goes through. */
    EXPECT_EQ (browser ("POST", "/accounts", other,
                        {{"sec-fetch-site", "same-origin"}}).status (), 201);

    /* Two ways of saying who one is in one request are refused, as the
     * gateway's headers are over TCP. */
    auto both {browser ("GET", "/accounts", "",
                        {{"authorization", "Bearer " + token}})};
    EXPECT_EQ (both.status (), 400);
    EXPECT_EQ (both.code (), "request.invalid");
    /* A browser session cannot make itself more sessions. */
    EXPECT_EQ (browser ("POST", "/api/v1/session/codes").status (), 403);

    /* Cookies of other programs on the machine come along too; ours is
     * found among them, and theirs are not ours. */
    EXPECT_EQ (browser ("GET", "/accounts", "",
                        {{"cookie", "theme=dark; " + m_cookie + "; other=1"}})
                   .status (), 200);
    EXPECT_EQ (browser ("GET", "/accounts", "",
                        {{"cookie", "gcse_session_9999" + m_cookie.substr (17)}})
                   .status (), 401);
    EXPECT_EQ (browser ("GET", "/accounts", "", {{"cookie", "theme=dark"}}).status (),
               401);

    /* Left alone for half a day, the session is over. */
    m_now += std::chrono::hours {11};
    EXPECT_EQ (browser ("GET", "/accounts").status (), 200);
    m_now += std::chrono::hours {13};
    EXPECT_EQ (browser ("GET", "/accounts").code (), "session.ended");
}

TEST_F (BrowserTest, OnlyWhereTheBookHostServesTheClient)
{
    log_in ();
    /* While the company is loaded, the session answers. */
    Config config;
    config.token = token;
    config.authority = authority;
    config.web_sessions = true;
    App loading {config};
    auto ask {[&] (App& app, Request made)
              {
                  Answer answer;
                  answer.response = app.handle (made, *m_company);
                  if (!answer.response.body.empty ())
                      answer.body = json::parse (answer.response.body);
                  return answer;
              }};
    Headers holder {{"host", authority}, {"authorization", "Bearer " + token}};
    EXPECT_EQ (ask (loading, request ("GET", "/api/v1/session", "", holder)).status (),
               200);
    EXPECT_EQ (ask (loading, request ("POST", "/api/v1/session/codes", "", holder))
                   .status (), 201);
    EXPECT_EQ (ask (loading, request ("GET", "/accounts", "", holder)).code (),
               "company.loading");

    /* A book host without the web client takes no browser sessions, and
     * a cookie means nothing to it. */
    config.web_sessions = false;
    App plain {config};
    plain.set_company (m_id);
    EXPECT_EQ (ask (plain, request ("POST", "/api/v1/session/codes", "", holder))
                   .code (), "session.unavailable");
    EXPECT_EQ (ask (plain, request ("POST", "/api/v1/session", R"({"code": "x"})",
                                    {{"host", authority},
                                     {"origin", "http://" + authority}}))
                   .status (), 404);
    EXPECT_EQ (ask (plain, request ("GET", "/accounts", "",
                                    {{"host", authority}, {"cookie", m_cookie}}))
                   .status (), 401);
    EXPECT_EQ (ask (plain, request ("GET", "/api/v1/session", "", holder))
                   .text ("login"), "token");
    EXPECT_EQ (ask (plain, request ("GET", "/", "", {{"host", authority}})).status (),
               404);

    /* Nor is the cookie taken over the Unix socket: there the gateway
     * says who the caller is. */
    auto local {request ("GET", "/accounts", "", {{"cookie", m_cookie}})};
    local.local_socket = true;
    EXPECT_EQ (ask (*m_app, local).status (), 401);
    Config gateway;
    gateway.trust_headers = true;
    gateway.web_sessions = true; /* Set by mistake: it still does not count. */
    gateway.authority = authority;
    App behind {gateway};
    behind.set_company (m_id);
    local.headers = {{"x-gcse-user", "greta"}, {"x-gcse-role", "reader"}};
    auto who {ask (behind, request ("GET", "/api/v1/session", "", local.headers))};
    local.path = "/api/v1/session";
    who = ask (behind, local);
    EXPECT_EQ (who.status (), 200);
    EXPECT_EQ (who.text ("user"), "greta");
    EXPECT_EQ (who.text ("login"), "gateway");
    local.method = "POST";
    local.path = "/api/v1/session/codes";
    EXPECT_EQ (ask (behind, local).code (), "session.unavailable");
}

/* --- The reports as PDF ----------------------------------------------- */

namespace
{

/* Stands in for Typst: it writes what it was given to read where the PDF
 * is to be, so that the test sees what a template would have read. */
const char* const copying {
    "for word in \"$@\"; do\n"
    "  out=$word\n"
    "  case $word in data=*) data=${word#data=} ;; esac\n"
    "done\n"
    "{ printf '%%PDF-1.7\\n'; cat \"$data\"; } > \"$out\""};

class PdfTest : public HttpTest
{
protected:
    void SetUp () override
    {
        HttpTest::SetUp ();
        use (copying);
        m_january = post ("/vouchers", voucher ("2026-01-15", "100.00"));
        ASSERT_EQ (m_january.status (), 201) << m_january.response.body;
        ASSERT_EQ (lock ("2026-01-31").status (), 200);
        ASSERT_EQ (post ("/vouchers", voucher ("2026-02-15", "50.00")).status (), 201);
    }

    /* The book host with this script for Typst, or with none. */
    void use (const char* script, size_t lines = 10'000,
              std::chrono::milliseconds longest = std::chrono::seconds {30})
    {
        Config config;
        config.trust_headers = true;
        config.token = token;
        config.authority = authority;
        config.openapi_file = GCSE_OPENAPI_FILE;
        config.catalog = *Catalog::load (gcse::data_directory () + "/se");
        config.language = test_language;
        config.pdf_lines = lines;
        /* The one before goes first, and its directory with it. */
        m_app.reset ();
        if (script)
        {
            gcse::pdf::Settings settings;
            settings.program = std::string {m_dir} + "/typst";
            std::ofstream {settings.program, std::ios::trunc} << "#!/bin/sh\n"
                                                              << script << "\n";
            ::chmod (settings.program.c_str (), 0755);
            settings.templates = GCSE_PDF_TEMPLATES;
            settings.fonts = std::string {GCSE_PDF_TEMPLATES} + "/fonts";
            settings.work = std::string {m_dir} + "/pdf-work";
            settings.longest = longest;
            auto renderer {gcse::pdf::Renderer::make (settings)};
            ASSERT_TRUE (renderer.has_value ()) << renderer.error ();
            config.pdf = std::move (*renderer);
        }
        m_app = std::make_unique<App> (config);
        m_app->set_company (m_id);
    }

    /* What the template was given to read. */
    static json::object given (const Answer& answer)
    {
        const auto& body {answer.response.body};
        if (body.rfind ("%PDF-1.7\n", 0) != 0)
        {
            ADD_FAILURE () << "not what the script writes: " << body.substr (0, 200);
            return {};
        }
        std::error_code failure;
        auto read {json::parse (body.substr (9), failure)};
        if (failure || !read.is_object ())
        {
            ADD_FAILURE () << "not JSON: " << body.substr (0, 200);
            return {};
        }
        return read.as_object ();
    }

    /* The name that the file is given. */
    static std::string name_of (const Answer& answer, bool shown = true)
    {
        auto said {answer.header ("Content-Disposition")};
        const std::string start {std::string {shown ? "inline" : "attachment"} +
                                 "; filename*=UTF-8''"};
        if (said.rfind (start, 0) != 0)
            return "(" + said + ")";
        return url_decode (said.substr (start.size ())).value_or ("(not decoded)");
    }

    Answer m_january;
};

const std::string year {"from=2026-01-01&to=2026-12-31"};

} // namespace

TEST_F (PdfTest, EveryReportIsToBeHadAsAPdf)
{
    struct Report
    {
        std::string target;
        std::string swedish;
        std::string english;
        const char* holds; /* What the template finds in "report". */
    };
    const std::string period {"2026-01-01_2026-12-31.pdf"};
    const std::vector<Report> reports {
        {"/reports/balance?" + year, "Balansrapport Testbolaget AB " + period,
         "Balance report Testbolaget AB " + period, "rows"},
        {"/reports/result?" + year, "Resultatrapport Testbolaget AB " + period,
         "Result report Testbolaget AB " + period, "rows"},
        {"/reports/trial-balance?" + year, "Saldobalans Testbolaget AB " + period,
         "Trial balance Testbolaget AB " + period, "rows"},
        {"/reports/ledger?account=" + m_accounts["1930"] + "&" + year,
         "Huvudbok 1930 Testbolaget AB " + period,
         "General ledger 1930 Testbolaget AB " + period, "lines"},
        {"/reports/general-ledger?" + year, "Huvudbok Testbolaget AB " + period,
         "General ledger Testbolaget AB " + period, "accounts"},
        {"/vouchers?sort=entered&" + year, "Grundbok Testbolaget AB " + period,
         "Journal Testbolaget AB " + period, "items"},
        {"/vouchers?" + year, "Verifikationslista Testbolaget AB " + period,
         "Vouchers Testbolaget AB " + period, "items"},
        /* A list that has no period says none in its name. */
        {"/vouchers?series=A", "Verifikationslista Testbolaget AB.pdf",
         "Vouchers Testbolaget AB.pdf", "items"},
    };
    for (const auto& report : reports)
    {
        SCOPED_TRACE (report.target);
        auto answer {get (report.target + "&format=pdf")};
        ASSERT_EQ (answer.status (), 200) << answer.response.body;
        EXPECT_EQ (answer.header ("Content-Type"), "application/pdf");
        EXPECT_EQ (name_of (answer), said (report.swedish.c_str (),
                                           report.english.c_str ()));
        /* Nothing in it gets to load or run anything, and nobody keeps
         * it: it is made anew of the books as they are. */
        EXPECT_NE (answer.header ("Content-Security-Policy").find ("default-src 'none'"),
                   std::string::npos);
        EXPECT_EQ (answer.header ("Cache-Control"), "private, no-store");
        EXPECT_FALSE (answer.header ("X-Request-Id").empty ());

        auto data {given (answer)};
        ASSERT_FALSE (data.empty ());
        EXPECT_EQ (data.at ("language").as_string (), test_language);
        EXPECT_TRUE (std::regex_match (
            std::string {data.at ("made").as_string ()},
            std::regex {"[0-9]{4}-[0-9]{2}-[0-9]{2} [0-9]{2}:[0-9]{2}"}));
        EXPECT_EQ (std::string {data.at ("program").as_string ()}.rfind ("GnuCash SE ", 0),
                   0U);
        EXPECT_EQ (data.at ("company").as_object ().at ("name").as_string (),
                   "Testbolaget AB");
        EXPECT_EQ (data.at ("company").as_object ().at ("organisation_number").as_string (),
                   "556000-0000");
        EXPECT_TRUE (data.at ("report").as_object ().contains (report.holds));
        EXPECT_TRUE (data.at ("options").is_object ());

        /* Without the format it is what it was. */
        auto plain {get (report.target)};
        EXPECT_EQ (plain.status (), 200);
        EXPECT_TRUE (plain.header ("Content-Disposition").empty ());
        EXPECT_TRUE (plain.body.is_object ());
        EXPECT_EQ (get (report.target + "&format=json").response.body.size (),
                   plain.response.body.size ());
    }

    /* The report is the same as the one that is answered as JSON. */
    auto pdf {given (get ("/reports/trial-balance?" + year + "&format=pdf"))};
    auto plain {get ("/reports/trial-balance?" + year)};
    EXPECT_EQ (pdf.at ("report"), plain.body);
    EXPECT_FALSE (pdf.at ("options").as_object ().at ("posted_only").as_bool ());
    pdf = given (get ("/reports/trial-balance?" + year + "&posted=true&format=pdf"));
    EXPECT_TRUE (pdf.at ("options").as_object ().at ("posted_only").as_bool ());

    /* Asked for with HEAD, it is made and not sent. */
    auto head {call ("HEAD", "/reports/trial-balance?" + year + "&format=pdf")};
    EXPECT_EQ (head.status (), 200);
    EXPECT_TRUE (head.response.body.empty ());
    EXPECT_EQ (head.header ("Content-Type"), "application/pdf");
    ASSERT_TRUE (head.response.content_length.has_value ());
    EXPECT_GT (*head.response.content_length, 100U);
}

TEST_F (PdfTest, TheLanguageAndWhetherItIsSaved)
{
    const std::string report {"/reports/result?" + year + "&format=pdf"};
    auto english {get (report + "&language=en&download=true")};
    ASSERT_EQ (english.status (), 200) << english.response.body;
    EXPECT_EQ (name_of (english, false),
               "Result report Testbolaget AB 2026-01-01_2026-12-31.pdf");
    EXPECT_EQ (given (english).at ("language").as_string (), "en");

    auto swedish {get (report + "&language=sv&download=false")};
    ASSERT_EQ (swedish.status (), 200) << swedish.response.body;
    EXPECT_EQ (name_of (swedish),
               "Resultatrapport Testbolaget AB 2026-01-01_2026-12-31.pdf");
    EXPECT_EQ (given (swedish).at ("language").as_string (), "sv");

    for (const auto& [wrong, field] :
         {std::pair {"&language=de", "language"}, std::pair {"&language=", ""},
          std::pair {"&download=perhaps", "download"},
          std::pair {"&accounts=some", "accounts"}})
    {
        SCOPED_TRACE (wrong);
        auto refused {get (report + wrong)};
        if (*field)
        {
            EXPECT_EQ (refused.status (), 400);
            EXPECT_EQ (refused.text ("field"), field);
        }
        else
            /* Said without a value, it is not said. */
            EXPECT_EQ (refused.status (), 200);
    }
}

TEST_F (PdfTest, OnlyWhatGoesWithAPdf)
{
    const std::string trial {"/reports/trial-balance?" + year};
    const std::string balance {"/reports/balance?" + year};
    auto refused {[this] (const std::string& target)
                  {
                      auto answer {get (target)};
                      EXPECT_EQ (answer.status (), 400) << target;
                      EXPECT_EQ (answer.code (), "request.invalid") << target;
                      return answer.text ("field");
                  }};
    EXPECT_EQ (refused (trial + "&format=xml"), "format");
    EXPECT_EQ (refused (trial + "&format=PDF"), "format");
    /* What says how a PDF is to be, is not said of anything else. */
    EXPECT_EQ (refused (trial + "&language=en"), "language");
    EXPECT_EQ (refused (trial + "&format=json&download=true"), "download");
    EXPECT_EQ (refused (balance + "&accounts=false"), "accounts");
    /* A PDF is the whole report. */
    EXPECT_EQ (refused ("/vouchers?format=pdf&limit=10"), "limit");
    EXPECT_EQ (refused ("/vouchers?format=pdf&after=abc"), "after");
    EXPECT_EQ (refused ("/reports/general-ledger?" + year + "&format=pdf&limit=10"),
               "limit");
    EXPECT_EQ (refused ("/reports/ledger?account=" + m_accounts["1930"] + "&" + year +
                        "&format=pdf&after=abc"), "after");
    /* Only the reports with headings or boxes are shown without their
     * accounts. */
    EXPECT_EQ (refused (trial + "&format=pdf&accounts=false"), "accounts");
    auto with {given (get (balance + "&format=pdf"))};
    EXPECT_TRUE (with.at ("options").as_object ().at ("accounts").as_bool ());
    auto without {given (get (balance + "&format=pdf&accounts=false"))};
    EXPECT_FALSE (without.at ("options").as_object ().at ("accounts").as_bool ());
    /* What the report itself refuses, it refuses as before. */
    EXPECT_EQ (refused ("/reports/trial-balance?format=pdf"), "from");
    EXPECT_EQ (get (balance + "&layout=nothing&format=pdf").code (),
               "report-layout.unknown");
    /* An address that is no report takes no notice. */
    EXPECT_EQ (get ("/accounts?format=pdf").header ("Content-Type").rfind (
                   "application/json", 0), 0U);
}

TEST_F (PdfTest, TheJournalAndTheListOfVouchers)
{
    auto corrected {post ("/vouchers/" + m_january.text ("id") + "/correction",
                          json::object {{"date", "2026-02-20"},
                                        {"reason", "Fel konto"}})};
    ASSERT_EQ (corrected.status (), 201) << corrected.response.body;

    auto journal {given (get ("/vouchers?sort=entered&format=pdf"))};
    ASSERT_FALSE (journal.empty ());
    const auto& options {journal.at ("options").as_object ()};
    EXPECT_EQ (options.at ("order").as_string (), "entered");
    EXPECT_FALSE (options.at ("posted_only").as_bool ());
    EXPECT_TRUE (options.at ("filters").as_object ().empty ());
    const auto& items {journal.at ("report").as_object ().at ("items").as_array ()};
    /* January's, February's, and what the correction made. */
    ASSERT_GE (items.size (), 3U);
    const auto& first {items[0].as_object ()};
    EXPECT_EQ (first.at ("voucher").as_string (), "A 1");
    EXPECT_TRUE (std::regex_match (
        std::string {first.at ("entered_local").as_string ()},
        std::regex {"[0-9]{4}-[0-9]{2}-[0-9]{2} [0-9]{2}:[0-9]{2}"}));
    /* A voucher that has to do with another says which, by the number
     * that a reader knows it by; one without a number is not named. */
    EXPECT_FALSE (first.contains ("corrected_by_voucher"));
    EXPECT_FALSE (first.at ("corrected_by").as_string ().empty ());
    bool found {false};
    for (const auto& item : items)
    {
        const auto& voucher {item.as_object ()};
        auto corrects {voucher.if_contains ("corrects")};
        if (!corrects || corrects->as_string () != m_january.text ("id"))
            continue;
        found = true;
        EXPECT_EQ (voucher.at ("corrects_voucher").as_string (), "A 1");
    }
    EXPECT_TRUE (found);

    /* The list says what it was narrowed to; an account by its number. */
    auto list {given (get ("/vouchers?series=A&text=Hyra&documents=false&amount=100&"
                           "voucher=A1&posted=true&account=" + m_accounts["1930"] +
                           "&" + year + "&format=pdf"))};
    ASSERT_FALSE (list.empty ());
    const auto& narrowed {list.at ("options").as_object ()};
    EXPECT_EQ (narrowed.at ("order").as_string (), "date");
    EXPECT_EQ (narrowed.at ("from").as_string (), "2026-01-01");
    EXPECT_EQ (narrowed.at ("to").as_string (), "2026-12-31");
    EXPECT_TRUE (narrowed.at ("posted_only").as_bool ());
    const auto& filters {narrowed.at ("filters").as_object ()};
    EXPECT_EQ (filters.at ("series").as_string (), "A");
    EXPECT_EQ (filters.at ("account").as_string (), "1930");
    EXPECT_EQ (filters.at ("text").as_string (), "Hyra");
    EXPECT_EQ (filters.at ("voucher").as_string (), "A1");
    EXPECT_EQ (filters.at ("amount").as_string (), "100");
    EXPECT_FALSE (filters.at ("documents").as_bool ());
    EXPECT_EQ (list.at ("report").as_object ().at ("items").as_array ().size (), 1U);
}

TEST_F (PdfTest, AReportThatIsTooLargeIsRefusedWhole)
{
    /* Two vouchers of two lines are six lines of the journal, and four of
     * the ledger and its two accounts likewise. */
    use (copying, 5);
    for (const std::string& target :
         {std::string {"/vouchers?sort=entered&format=pdf"},
          "/reports/general-ledger?" + year + "&format=pdf"})
    {
        auto refused {get (target)};
        EXPECT_EQ (refused.status (), 422) << target;
        EXPECT_EQ (refused.code (), "report.too-large") << target;
        EXPECT_TRUE (refused.header ("Content-Disposition").empty ());
    }
    const std::string bank {"/reports/ledger?account=" + m_accounts["1930"] + "&" + year};
    EXPECT_EQ (get (bank + "&format=pdf").status (), 200);
    use (copying, 1);
    EXPECT_EQ (get (bank + "&format=pdf").code (), "report.too-large");
    /* As JSON they come a page at a time, as before. */
    EXPECT_EQ (get ("/vouchers?sort=entered").status (), 200);
    EXPECT_EQ (get ("/reports/general-ledger?" + year).status (), 200);
    EXPECT_EQ (get (bank).status (), 200);
    use (copying, 6);
    EXPECT_EQ (get ("/vouchers?sort=entered&format=pdf").status (), 200);
    EXPECT_EQ (get ("/reports/general-ledger?" + year + "&format=pdf").status (), 200);
}

TEST_F (PdfTest, WithoutTypstThereAreNoPdfs)
{
    EXPECT_TRUE (get ("/api/v1/server").body.as_object ().at ("pdf").as_bool ());
    use (nullptr);
    EXPECT_FALSE (get ("/api/v1/server").body.as_object ().at ("pdf").as_bool ());
    auto refused {get ("/reports/trial-balance?" + year + "&format=pdf")};
    /* Not for now, but for as long as the server is as it is. */
    EXPECT_EQ (refused.status (), 501);
    EXPECT_EQ (refused.code (), "pdf.unavailable");
    EXPECT_EQ (get ("/vouchers?format=pdf").code (), "pdf.unavailable");
    /* Everything else is as it was. */
    EXPECT_EQ (get ("/reports/trial-balance?" + year).status (), 200);
    EXPECT_EQ (get ("/reports/trial-balance?" + year + "&format=json").status (), 200);
}

TEST_F (PdfTest, WhatTypstSaysStaysOnTheServer)
{
    use ("echo 'error: Hyra 1930 is not to be seen' >&2; exit 1");
    auto failed {get ("/reports/trial-balance?" + year + "&format=pdf")};
    EXPECT_EQ (failed.status (), 500);
    EXPECT_EQ (failed.code (), "pdf.failed");
    EXPECT_EQ (failed.header ("Content-Type").rfind ("application/problem+json", 0), 0U);
    EXPECT_TRUE (failed.header ("Content-Disposition").empty ());
    EXPECT_EQ (failed.response.body.find ("not to be seen"), std::string::npos);
    EXPECT_FALSE (failed.header ("X-Request-Id").empty ());

    /* One that says it went well and made nothing. */
    use ("exit 0");
    EXPECT_EQ (get ("/reports/trial-balance?" + year + "&format=pdf").code (),
               "pdf.failed");

    use ("sleep 30", 10'000, std::chrono::milliseconds {300});
    auto started {std::chrono::steady_clock::now ()};
    auto slow {get ("/reports/trial-balance?" + year + "&format=pdf")};
    EXPECT_EQ (slow.status (), 503);
    EXPECT_EQ (slow.code (), "pdf.too-slow");
    EXPECT_LT (std::chrono::steady_clock::now () - started, std::chrono::seconds {10});
    /* The books are answered about as before. */
    EXPECT_EQ (get ("/reports/trial-balance?" + year).status (), 200);
}

TEST_F (PdfTest, APdfIsKnownForWhatItIsBeforeTheEngine)
{
    auto prepared {[this] (const std::string& target)
                   {
                       auto made {request ("GET", target, "",
                                           {{"x-gcse-user", "anna"},
                                            {"x-gcse-role", "reader"}})};
                       made.local_socket = true;
                       return m_app->prepare (made);
                   }};
    for (const auto& target :
         {"/reports/balance?" + year, "/reports/result?" + year,
          "/reports/trial-balance?" + year,
          "/reports/ledger?account=" + m_accounts["1930"] + "&" + year,
          "/reports/general-ledger?" + year, std::string {"/vouchers?sort=entered"}})
    {
        EXPECT_TRUE (prepared (target + "&format=pdf").heavy) << target;
        EXPECT_FALSE (prepared (target).heavy) << target;
        EXPECT_FALSE (prepared (target + "&format=json").heavy) << target;
    }
    /* Not what is refused before it gets to the engine, and nothing that
     * is not a report. */
    EXPECT_FALSE (prepared ("/reports/trial-balance?format=pdf").heavy);
    EXPECT_FALSE (prepared ("/accounts?format=pdf").heavy);
    /* What the engine hands on is marked, for the thread that makes it. */
    auto work {prepared ("/reports/trial-balance?" + year + "&format=pdf")};
    auto response {m_app->run (work, *m_company)};
    EXPECT_TRUE (response.heavy);
    EXPECT_TRUE (static_cast<bool> (response.later));
    EXPECT_TRUE (response.body.empty ());
}

/* The registers of the invoicing: the rules of the parts are tested in
 * test-gcse-invoicing.cpp; here is what the routes make of them. */
TEST_F (HttpTest, CustomersAndSettings)
{
    auto made {post ("/customers", json::object {
        {"name", "Kund & Co"}, {"organisation_number", "556036-0793"},
        {"address", json::object {{"street", "Storgatan 1"}, {"city", "Lund"}}}},
                     {{"idempotency-key", "customer-0001"}})};
    ASSERT_EQ (made.status (), 201) << made.response.body;
    EXPECT_EQ (made.text ("number"), "1");
    EXPECT_FALSE (made.text ("etag").empty ());
    auto again {post ("/customers", json::object {
        {"name", "Kund & Co"}, {"organisation_number", "556036-0793"},
        {"address", json::object {{"street", "Storgatan 1"}, {"city", "Lund"}}}},
                      {{"idempotency-key", "customer-0001"}})};
    EXPECT_EQ (again.text ("id"), made.text ("id"));

    const std::string path {"/customers/" + made.text ("id")};
    /* What the server says of it is not taken back from the client. */
    auto told {call ("PUT", path,
                     json::serialize (made.body), {{"if-match", made.text ("etag")}})};
    EXPECT_EQ (told.status (), 400);
    EXPECT_EQ (told.code (), "request.invalid");
    auto unnamed {call ("PUT", path, R"({"name": "Kund"})")};
    EXPECT_EQ (unnamed.status (), 428);
    auto changed {call ("PUT", path,
                        R"({"number": "1", "name": "Kund AB", "address": {"city": 7}})",
                        {{"if-match", made.text ("etag")}})};
    EXPECT_EQ (changed.status (), 400);
    EXPECT_EQ (changed.text ("field"), "address.city");
    changed = call ("PUT", path, R"({"number": "1", "name": "Kund AB"})",
                    {{"if-match", made.text ("etag")}});
    ASSERT_EQ (changed.status (), 200) << changed.response.body;
    EXPECT_EQ (changed.text ("name"), "Kund AB");
    auto stale {call ("DELETE", path, "",
                      {{"if-match", made.text ("etag")}})};
    EXPECT_EQ (stale.status (), 412);
    EXPECT_EQ (get ("/customers?text=kund").items ().size (), 1U);
    EXPECT_EQ (get ("/suppliers").items ().size (), 0U);
    EXPECT_EQ (get ("/customers?hidden=maybe").status (), 400);
    EXPECT_EQ (get ("/suppliers/" + made.text ("id")).status (), 404);

    /* Who may do what: a clerk enters customers, and only administrators
     * say where the company is paid. */
    for (const auto& [role, customer, settings] :
         {std::tuple {"accountant", 201, 200}, std::tuple {"clerk", 201, 403},
          std::tuple {"reader", 403, 403}})
    {
        EXPECT_EQ (call ("POST", "/customers", R"({"name": "Ny"})", {},
                         role).status (), customer) << role;
        auto now {call ("GET", "/invoice-settings", "", {}, role)};
        EXPECT_EQ (now.status (), 200) << role;
        EXPECT_EQ (call ("PUT", "/invoice-settings",
                         R"({"seat": "Lund"})", {{"if-match", now.text ("etag")}},
                         role).status (), role == std::string {"accountant"}
                                              ? 403 : settings) << role;
    }
}

/* A clerk writes drafts and removes them. An invoice from another program is
 * what a customer owes, and is not a clerk's to remove. */
TEST_F (HttpTest, WhatAClerkRemoves)
{
    /* As the book host does when it opens a company. */
    Config config;
    config.catalog = *Catalog::load (gcse::data_directory () + "/se");
    m_company->invoicing ().set_rules (*config.catalog->invoicing ());
    ASSERT_EQ (post ("/accounts", json::object {{"number", "1510"},
                                                {"name", "Kundfordringar"},
                                                {"type", "receivable"}}).status (), 201);
    auto customer {post ("/customers", json::object {{"name", "Kund AB"}},
                         {{"idempotency-key", "customer-0002"}})};
    ASSERT_EQ (customer.status (), 201) << customer.response.body;
    auto old {post ("/existing-invoices", json::object {
        {"customer", customer.text ("id")}, {"number", "4711"},
        {"date", "2025-12-10"}, {"total", "1000"}},
                    {{"idempotency-key", "existing-0002"}})};
    ASSERT_EQ (old.status (), 201) << old.response.body;
    const std::string path {"/invoices/" + old.text ("id")};
    Headers match {{"if-match", old.text ("etag")}};
    auto refused {call ("DELETE", path, "", match, "clerk")};
    EXPECT_EQ (refused.status (), 403);
    EXPECT_EQ (refused.code (), "auth.forbidden");
    EXPECT_EQ (call ("DELETE", path, "", match, "accountant").status (), 204);
    auto draft {call ("POST", "/invoices", "{}", {}, "clerk")};
    ASSERT_EQ (draft.status (), 201) << draft.response.body;
    EXPECT_EQ (call ("DELETE", "/invoices/" + draft.text ("id"), "",
                     {{"if-match", draft.text ("etag")}}, "clerk").status (), 204);
}

/* A clerk says what the lines of a statement are, and enters vouchers for
 * them. A payment of invoices is entered by one who may enter payments,
 * whichever way it comes. */
/* The rows of a year in the tax form: the codes are suggested and accepted,
 * the rows are looked at, and the files are made of them and fetched. */
TEST_F (HttpTest, TheRowsOfATaxFormAndTheirFiles)
{
    /* The number of the fixture is none; one that is, and an address. */
    auto company {get ("")};
    ASSERT_EQ (call ("PATCH", "", R"({"organisation_number": "556000-0175"})",
                     {{"if-match", company.etag ()}}).status (), 200);
    auto settings {m_company->invoicing ().settings ()};
    ASSERT_TRUE (settings.has_value ());
    gcse::InvoiceSettingsContent content {*settings};
    content.address = {"Storgatan 1", "111 22", "Stockholm", ""};
    ASSERT_TRUE (m_company->invoicing ().update_settings (content, settings->etag));

    ASSERT_EQ (post ("/fiscal-years", json::object {{"start", "2025-01-01"},
                                                    {"end", "2025-12-31"}}).status (), 201);
    ASSERT_EQ (post ("/vouchers", voucher ("2025-03-01", "1000.50", "1930", "3001"))
                   .status (), 201);
    ASSERT_EQ (post ("/vouchers", voucher ("2025-04-01", "400.25")).status (), 201);

    /* No account has a code: the rows cannot be filed. */
    auto years {get ("/sru/years")};
    ASSERT_EQ (years.status (), 200) << years.response.body;
    EXPECT_EQ (years.text ("legal_form"), "limited-company");
    ASSERT_EQ (years.items ().size (), 1U);
    EXPECT_EQ (years.items ()[0].at ("year").as_string (), "2025");
    EXPECT_EQ (years.items ()[0].at ("form").as_string (), "INK2R");
    EXPECT_EQ (years.items ()[0].at ("period").as_string (), "2025P4");
    EXPECT_EQ (years.items ()[0].at ("state").as_string (), "open");
    EXPECT_FALSE (years.items ()[0].as_object ().contains ("filed_at"));
    auto rows {get ("/sru/years/2025")};
    ASSERT_EQ (rows.status (), 200) << rows.response.body;
    EXPECT_TRUE (rows.body.at ("stopped").as_bool ());
    EXPECT_EQ (rows.header ("ETag"), "\"" + rows.etag () + "\"");
    auto looked_at {[] (const Answer& rows)
    {
        return json::serialize (
            json::object {{"statement_etag", rows.text ("etag")}});
    }};
    auto too_early {call ("POST", "/sru/years/2025/filings", looked_at (rows))};
    EXPECT_EQ (too_early.status (), 409) << too_early.response.body;
    EXPECT_EQ (too_early.code (), "sru.stopped");

    /* The codes that the numbers of the accounts suggest. */
    auto suggested {get ("/sru/suggestions")};
    ASSERT_EQ (suggested.status (), 200) << suggested.response.body;
    EXPECT_EQ (suggested.text ("form"), "INK2R");
    EXPECT_FALSE (suggested.text ("table").empty ());
    ASSERT_EQ (suggested.items ().size (), 5U) << suggested.response.body;
    json::array all;
    for (const auto& item : suggested.items ())
    {
        if (item.at ("number").as_string () == "1930")
        {
            EXPECT_EQ (item.at ("suggested").as_string (), "7281");
            EXPECT_FALSE (item.as_object ().contains ("current"));
        }
        if (item.at ("number").as_string () == "8999")
        {
            EXPECT_EQ (item.at ("suggested").as_string (), "7450/7550");
        }
        all.push_back (item.at ("account"));
    }
    auto stale {post ("/sru/suggestions", json::object {{"accounts", all},
                                                        {"etag", "other"}})};
    EXPECT_EQ (stale.status (), 412) << stale.response.body;
    EXPECT_EQ (post ("/sru/suggestions", json::object {{"accounts", json::array {}},
                                                       {"etag", suggested.etag ()}})
                   .text ("field"), "accounts");
    auto nobody {post ("/sru/suggestions",
                       json::object {{"accounts", json::array {"no-such-account"}},
                                     {"etag", suggested.etag ()}})};
    EXPECT_EQ (nobody.status (), 422) << nobody.response.body;
    EXPECT_EQ (nobody.code (), "account.not-found");
    auto accepted {post ("/sru/suggestions", json::object {{"accounts", all},
                                                           {"etag", suggested.etag ()}})};
    ASSERT_EQ (accepted.status (), 200) << accepted.response.body;
    EXPECT_EQ (accepted.body.at ("changed").as_int64 (), 5);
    EXPECT_TRUE (get ("/sru/suggestions").items ().empty ());
    EXPECT_EQ (get ("/accounts/" + m_accounts["1930"]).text ("reporting_code"), "7281");

    /* The year has to be posted. */
    rows = get ("/sru/years/2025");
    EXPECT_TRUE (rows.body.at ("stopped").as_bool ());
    ASSERT_EQ (lock ("2025-12-31").status (), 200);
    rows = get ("/sru/years/2025");
    ASSERT_EQ (rows.status (), 200) << rows.response.body;
    EXPECT_FALSE (rows.body.at ("stopped").as_bool ()) << rows.response.body;
    EXPECT_EQ (rows.text ("state"), "open");
    EXPECT_EQ (rows.text ("form"), "INK2R");
    EXPECT_EQ (rows.text ("result"), "600.25");
    int with_amounts {0};
    for (const auto& row : rows.body.at ("rows").as_array ())
    {
        with_amounts += row.at ("amount").as_int64 () != 0;
        if (row.at ("code").as_string () == "7281")
        {
            EXPECT_EQ (row.at ("amount").as_int64 (), 600);
            EXPECT_EQ (row.at ("exact").as_string (), "600.25");
            EXPECT_EQ (row.at ("part").as_string (), "assets");
            EXPECT_FALSE (row.as_object ().contains ("sign"));
            EXPECT_EQ (row.at ("accounts").as_array ().size (), 1U);
        }
        if (row.at ("code").as_string () == "7513")
        {
            EXPECT_EQ (row.at ("sign").as_string (), "-");
        }
    }
    EXPECT_EQ (with_amounts, 5);
    EXPECT_EQ (get ("/sru/years/2031").status (), 404);
    EXPECT_EQ (get ("/sru/years/2031").code (), "fiscal-year.not-found");

    /* The files are made of the rows that were looked at, and of no others. */
    EXPECT_EQ (call ("POST", "/sru/years/2025/filings", "{}").status (), 400);
    auto other_rows {call ("POST", "/sru/years/2025/filings",
                           R"({"statement_etag": "other"})")};
    EXPECT_EQ (other_rows.status (), 412) << other_rows.response.body;
    EXPECT_EQ (call ("POST", "/sru/years/2025/filings",
                     R"({"statement_etag": "other", "force": true})").status (),
               400);
    Headers once {{"idempotency-key", "files-0001"}};
    auto made {call ("POST", "/sru/years/2025/filings", looked_at (rows), once)};
    ASSERT_EQ (made.status (), 201) << made.response.body;
    EXPECT_EQ (made.body.at ("number").as_int64 (), 1);
    EXPECT_EQ (made.header ("Location"), m_base + "/sru/filings/1");
    EXPECT_EQ (made.text ("form"), "INK2R");
    EXPECT_EQ (made.text ("period"), "2025P4");
    EXPECT_EQ (made.text ("made_by"), "anna");
    EXPECT_EQ (std::string {made.text ("made_at")}.back (), 'Z');
    EXPECT_EQ (made.body.at ("rows").as_array ().size (), 5U);
    ASSERT_EQ (made.body.at ("files").as_array ().size (), 2U);
    /* The same request again is answered with what was made. */
    auto repeated {call ("POST", "/sru/years/2025/filings", looked_at (rows),
                         once)};
    EXPECT_EQ (repeated.status (), 201) << repeated.response.body;
    EXPECT_EQ (repeated.body.at ("number").as_int64 (), 1);

    rows = get ("/sru/years/2025");
    EXPECT_EQ (rows.text ("state"), "filed");
    ASSERT_EQ (rows.body.at ("filings").as_array ().size (), 1U);
    auto again {call ("POST", "/sru/years/2025/filings", looked_at (rows))};
    EXPECT_EQ (again.status (), 409) << again.response.body;
    EXPECT_EQ (again.code (), "sru.unchanged");
    years = get ("/sru/years");
    EXPECT_EQ (years.items ()[0].at ("state").as_string (), "filed");
    EXPECT_EQ (years.items ()[0].at ("filings").as_int64 (), 1);
    EXPECT_TRUE (years.items ()[0].as_object ().contains ("filed_at"));

    /* What was made, and its two files. */
    auto filing {get ("/sru/filings/1")};
    ASSERT_EQ (filing.status (), 200) << filing.response.body;
    EXPECT_EQ (filing.body.at ("rows"), made.body.at ("rows"));
    for (const char* none : {"/sru/filings/2", "/sru/filings/0", "/sru/filings/x",
                             "/sru/filings/2/files/INFO.SRU"})
    {
        auto answer {get (none)};
        EXPECT_EQ (answer.status (), 404) << none;
        EXPECT_EQ (answer.code (), "sru-filing.not-found") << none;
    }
    auto no_file {get ("/sru/filings/1/files/ANNAN.SRU")};
    EXPECT_EQ (no_file.status (), 404);
    EXPECT_EQ (no_file.code (), "sru-file.not-found");
    for (const char* name : {"INFO.SRU", "BLANKETTER.SRU"})
    {
        auto file {get (std::string {"/sru/filings/1/files/"} + name)};
        ASSERT_EQ (file.status (), 200) << name;
        EXPECT_EQ (file.header ("Content-Type"), "text/plain; charset=iso-8859-1");
        EXPECT_NE (file.header ("Content-Disposition").find ("attachment"),
                   std::string::npos);
        EXPECT_NE (file.header ("Content-Disposition").find (name), std::string::npos);
        EXPECT_FALSE (file.header ("Content-Security-Policy").empty ());
    }
    auto blocks {get ("/sru/filings/1/files/BLANKETTER.SRU").response.body};
    EXPECT_NE (blocks.find ("#BLANKETT INK2R-2025P4\r\n"), std::string::npos) << blocks;
    EXPECT_NE (blocks.find ("\r\n#UPPGIFT 7281 600\r\n"), std::string::npos) << blocks;
    auto info {get ("/sru/filings/1/files/INFO.SRU").response.body};
    EXPECT_NE (info.find ("\r\n#PROGRAM GnuCash SE "), std::string::npos) << info;
    EXPECT_NE (info.find ("\r\n#ORGNR 165560000175\r\n"), std::string::npos) << info;

    /* A reader looks, and makes nothing. */
    EXPECT_EQ (call ("GET", "/sru/years/2025", "", {}, "reader").status (), 200);
    EXPECT_EQ (call ("GET", "/sru/filings/1/files/INFO.SRU", "", {}, "reader")
                   .status (), 200);
    EXPECT_EQ (call ("POST", "/sru/years/2025/filings", looked_at (rows), {},
                     "clerk").status (), 403);
    EXPECT_EQ (call ("POST", "/sru/suggestions", "{}", {}, "clerk").status (), 403);

    /* A company that nobody has said what it is has no codes to suggest. */
    ASSERT_EQ (call ("PATCH", "", R"({"legal_form": ""})",
                     {{"if-match", get ("").etag ()}}).status (), 200);
    auto no_form {get ("/sru/suggestions")};
    EXPECT_EQ (no_form.status (), 409) << no_form.response.body;
    EXPECT_EQ (no_form.code (), "sru.no-form");
    years = get ("/sru/years");
    EXPECT_FALSE (years.body.as_object ().contains ("legal_form"));
    EXPECT_EQ (years.text ("suggested_legal_form"), "limited-company");
    EXPECT_EQ (years.items ()[0].at ("state").as_string (), "none");
}

/* The books of a year as a SIE file (design 20). What the file holds is
 * tested in the command layer. */
TEST_F (HttpTest, TheBooksAsASieFile)
{
    ASSERT_EQ (post ("/vouchers", voucher ("2026-01-15", "1200.00")).status (), 201);
    ASSERT_EQ (post ("/vouchers", voucher ("2026-02-15", "300.00")).status (), 201);
    ASSERT_EQ (lock ("2026-01-31").status (), 200);
    auto events {get ("/history").items ().size ()};

    /* What a file would hold: what is posted, unless more is asked for. */
    auto told {get ("/sie/export?year=2026")};
    ASSERT_EQ (told.status (), 200) << told.response.body;
    EXPECT_EQ (told.body.at ("type").as_int64 (), 4);
    EXPECT_EQ (told.text ("file_name"), "Testbolaget AB 2026 SIE4.se");
    EXPECT_EQ (told.body.at ("year").at ("start").as_string (), "2026-01-01");
    EXPECT_FALSE (told.body.as_object ().contains ("previous"));
    EXPECT_TRUE (told.body.at ("posted_only").as_bool ());
    EXPECT_EQ (told.body.at ("vouchers").as_int64 (), 1);
    EXPECT_EQ (told.body.at ("preliminary").as_int64 (), 1);
    EXPECT_EQ (told.body.at ("voided").as_int64 (), 0);
    EXPECT_EQ (told.body.at ("replaced").as_int64 (), 0);
    ASSERT_EQ (told.body.at ("remarks").as_array ().size (), 1U);
    EXPECT_EQ (told.body.at ("remarks").as_array ()[0].at ("code").as_string (),
               "sie-export.year-open");

    auto file {get ("/sie/export/file?year=2026")};
    ASSERT_EQ (file.status (), 200) << file.response.body;
    EXPECT_EQ (file.header ("Content-Type"), "application/octet-stream");
    EXPECT_NE (file.header ("Content-Disposition").find ("attachment"),
               std::string::npos);
    EXPECT_NE (file.header ("Content-Disposition")
                   .find ("Testbolaget%20AB%202026%20SIE4.se"), std::string::npos)
        << file.header ("Content-Disposition");
    EXPECT_FALSE (file.header ("Content-Security-Policy").empty ());
    const auto& bytes {file.response.body};
    EXPECT_EQ (static_cast<int64_t> (bytes.size ()), told.body.at ("size").as_int64 ());
    EXPECT_EQ (bytes.find ("#FLAGGA 0\r\n#KSUMMA\r\n#PROGRAM \"GnuCash SE\" "), 0U)
        << bytes.substr (0, 80);
    for (const char* line : {"\r\n#FORMAT PC8\r\n", "\r\n#SIETYP 4\r\n",
                             "\r\n#FNAMN \"Testbolaget AB\"\r\n",
                             "\r\n#RAR 0 20260101 20261231\r\n",
                             "\r\n#OMFATTN 20260131\r\n",
                             "\r\n#UB 0 1930 -1200.00\r\n",
                             "\r\n#RES 0 5010 1200.00\r\n",
                             "\r\n#PSALDO 0 202601 5010 {} 1200.00\r\n",
                             "\r\n#VER A 1 20260115 \"Hyra\" ",
                             "\r\n#TRANS 5010 {} 1200.00\r\n"})
        EXPECT_NE (bytes.find (line), std::string::npos) << line << "\n" << bytes;
    EXPECT_EQ (bytes.find ("20260215"), std::string::npos);
    EXPECT_NE (bytes.find ("\r\n#KSUMMA "), std::string::npos);

    /* The other types, and what is preliminary. */
    auto balances {get ("/sie/export/file?year=2026-06-30&type=1")};
    ASSERT_EQ (balances.status (), 200);
    EXPECT_NE (balances.response.body.find ("\r\n#SIETYP 1\r\n"), std::string::npos);
    EXPECT_EQ (balances.response.body.find ("#VER"), std::string::npos);
    EXPECT_EQ (balances.response.body.find ("#PSALDO"), std::string::npos);
    EXPECT_NE (balances.header ("Content-Disposition").find ("SIE1.se"),
               std::string::npos);
    auto whole {get ("/sie/export?year=2026&type=4&preliminary=true")};
    ASSERT_EQ (whole.status (), 200);
    EXPECT_EQ (whole.body.at ("vouchers").as_int64 (), 2);
    EXPECT_FALSE (whole.body.at ("posted_only").as_bool ());
    auto with_all {get ("/sie/export/file?year=2026&preliminary=true")};
    EXPECT_NE (with_all.response.body.find ("\r\n#VER A \"\" 20260215 \"Hyra\" "),
               std::string::npos) << with_all.response.body;

    /* What is asked for wrongly. */
    for (const char* path : {"/sie/export", "/sie/export/file",
                             "/sie/export?year=2026&type=5",
                             "/sie/export?year=2026&type=4I",
                             "/sie/export/file?year=2026&preliminary=perhaps"})
    {
        auto wrong {get (path)};
        EXPECT_EQ (wrong.status (), 400) << path;
        EXPECT_EQ (wrong.code (), "request.invalid") << path;
    }
    auto no_year {get ("/sie/export?year=1899")};
    EXPECT_EQ (no_year.status (), 404) << no_year.response.body;
    EXPECT_EQ (no_year.code (), "fiscal-year.not-found");
    EXPECT_EQ (get ("/sie/export/file?year=nonsense").status (), 404);

    /* Whoever reads the reports may take the file, and it changes nothing. */
    EXPECT_EQ (call ("GET", "/sie/export/file?year=2026", "", {}, "reader").status (),
               200);
    EXPECT_EQ (get ("/history").items ().size (), events);
}

/* The chart of accounts is changed to another edition as it was looked at
 * (design 19). What the change does to books is tested in the command
 * layer. */
TEST_F (HttpTest, TheChartIsChangedToAnotherEdition)
{
    const std::string plan_of {"/chart-edition?template=bas-2026-ab-k2&from="};
    /* What is asked for has to be said. */
    for (const char* query : {"", "?template=bas-2026-ab-k2", "?from=2027-01-01",
                              "?template=bas-2026-ab-k2&from=soon",
                              "?template=bas-2026-ab-k2&from=2027-1-1"})
    {
        auto wrong {get (std::string {"/chart-edition"} + query)};
        EXPECT_EQ (wrong.status (), 400) << query;
        EXPECT_EQ (wrong.code (), "request.invalid") << query;
    }
    /* A chart that is not there, and an older edition, which is there to be
     * changed from. */
    for (const char* chart : {"bas-1976", "bas-2019-k2"})
    {
        auto unknown {get (std::string {"/chart-edition?template="} + chart +
                           "&from=2027-01-01")};
        EXPECT_EQ (unknown.status (), 422) << chart;
        EXPECT_EQ (unknown.code (), "chart.template-unknown") << chart;
        EXPECT_EQ (unknown.text ("field"), "template");
    }
    auto midyear {get (plan_of + "2027-02-01")};
    EXPECT_EQ (midyear.status (), 422);
    EXPECT_EQ (midyear.code (), "chart-edition.day-invalid");
    EXPECT_EQ (midyear.text ("field"), "from");

    /* The company began with no chart: the server says of no account that
     * it is gone. */
    auto plan {get (plan_of + "2027-01-01")};
    ASSERT_EQ (plan.status (), 200) << plan.response.body;
    const auto& planned {plan.body.as_object ()};
    EXPECT_EQ (plan.text ("template"), "bas-2026-ab-k2");
    EXPECT_EQ (plan.text ("from"), "2027-01-01");
    EXPECT_EQ (plan.text ("checksum").size (), 64U);
    EXPECT_EQ (plan.text ("report_layout"), "bas-2026");
    EXPECT_EQ (plan.text ("currency"), "SEK");
    EXPECT_FALSE (planned.at ("from_known").as_bool ());
    EXPECT_TRUE (planned.at ("balances_movable").as_bool ());
    EXPECT_EQ (planned.at ("added").as_array ().size (), 1275U);
    EXPECT_EQ (planned.at ("places").as_array ().size (), 5U);
    EXPECT_TRUE (planned.at ("gone").as_array ().empty ());
    EXPECT_TRUE (planned.at ("own").as_array ().empty ());
    EXPECT_TRUE (planned.at ("look").as_array ().empty ());
    const auto& first {planned.at ("added").as_array ().at (0).as_object ()};
    EXPECT_EQ (first.at ("key").as_string (), first.at ("number").as_string ());
    EXPECT_TRUE (first.at ("heading").as_bool ());
    auto etag {plan.text ("etag")};
    EXPECT_EQ (get (plan_of + "2027-01-01").text ("etag"), etag);
    EXPECT_EQ (get ("/accounts").items ().size (), 5U);

    json::object wanted {{"template", "bas-2026-ab-k2"},
                         {"from", "2027-01-01"},
                         {"plan_etag", etag},
                         {"all_names", true}};
    auto change {[&] (json::object body, const std::string& role = "administrator")
                 {
                     return call ("POST", "/chart-edition", json::serialize (body),
                                  {}, role);
                 }};
    /* Not everybody may. */
    for (const char* role : {"clerk", "reader"})
    {
        auto refused {change (wanted, role)};
        EXPECT_EQ (refused.status (), 403) << role;
        EXPECT_EQ (refused.code (), "auth.forbidden") << role;
    }
    /* What the request has to say, and what it cannot. */
    for (const char* field : {"template", "from", "plan_etag"})
    {
        auto without {wanted};
        without.erase (field);
        auto refused {change (without)};
        EXPECT_EQ (refused.status (), 400) << field;
        EXPECT_EQ (refused.text ("field"), field);
    }
    auto more {wanted};
    more["file"] = "x";
    EXPECT_EQ (change (more).text ("field"), "file");
    more = wanted;
    more["replacements"] = json::array {json::object {{"account", "1930"}}};
    EXPECT_EQ (change (more).text ("field"), "replacements[0].by");
    more = wanted;
    more["names"] = json::array {7};
    EXPECT_EQ (change (more).text ("field"), "names");
    /* A choice that the plan does not have. */
    more = wanted;
    more["names"] = json::array {"1234"};
    auto no_such {change (more)};
    EXPECT_EQ (no_such.status (), 422);
    EXPECT_EQ (no_such.code (), "chart-edition.name-not-in-plan");
    EXPECT_EQ (no_such.text ("field"), "names");
    /* Another plan than the one that was looked at. */
    more = wanted;
    more["plan_etag"] = std::string (64, 'e');
    auto stale {change (more)};
    EXPECT_EQ (stale.status (), 412) << stale.response.body;
    more = wanted;
    more["template"] = "bas-2026-ef";
    EXPECT_EQ (change (more).status (), 412);
    more["template"] = "bas-2019-k1";
    EXPECT_EQ (change (more).code (), "chart.template-unknown");
    EXPECT_EQ (get ("/accounts").items ().size (), 5U);

    auto done {change (wanted, "accountant")};
    ASSERT_EQ (done.status (), 200) << done.response.body;
    const auto& did {done.body.as_object ()};
    EXPECT_EQ (done.text ("template"), "bas-2026-ab-k2");
    EXPECT_EQ (done.text ("from"), "2027-01-01");
    EXPECT_EQ (did.at ("added").as_int64 (), 1275);
    EXPECT_EQ (did.at ("moved").as_int64 (), 5);
    EXPECT_EQ (did.at ("left").as_int64 (), 0);
    EXPECT_FALSE (did.contains ("voucher"));
    EXPECT_EQ (done.response.changed,
               (std::vector<std::string> {"accounts", "company", "vouchers",
                                          "voucher-templates", "vat", "sru",
                                          "history"}));
    EXPECT_EQ (get ("/accounts").items ().size (), 1280U);

    /* The company says which chart it has from then on, and the server
     * suggests from that one. */
    auto company {get ("")};
    const auto& editions {company.body.as_object ().at ("chart_editions").as_array ()};
    ASSERT_EQ (editions.size (), 1U);
    EXPECT_EQ (editions[0].as_object ().at ("from").as_string (), "2027-01-01");
    EXPECT_EQ (editions[0].as_object ().at ("chart_template").as_string (),
               "bas-2026-ab-k2");
    EXPECT_EQ (company.text ("report_layout"), "bas-2026");
    EXPECT_EQ (get ("/vat/suggestions").status (), 200);

    /* It is done once: the plan is another one now, and the next change is
     * from a later day. */
    EXPECT_EQ (change (wanted).code (), "chart-edition.day-before-edition");
    EXPECT_EQ (get (plan_of + "2027-01-01").status (), 409);
    auto next {get (plan_of + "2028-01-01")};
    ASSERT_EQ (next.status (), 200) << next.response.body;
    EXPECT_TRUE (next.body.as_object ().at ("from_known").as_bool ());
    EXPECT_TRUE (next.body.as_object ().at ("added").as_array ().empty ());
}

TEST_F (HttpTest, AClerkEntersNoPaymentFromTheBank)
{
    const std::string payment {R"({"how": "payment", "lines": [{"line": "none-1"}],
        "settles": {"parts": [{"invoice": "none"}]}})"};
    auto refused {call ("POST", "/bank-matches", payment, {}, "clerk")};
    EXPECT_EQ (refused.status (), 403) << refused.response.body;
    EXPECT_EQ (refused.code (), "auth.forbidden");
    /* The accountant is let in, and told that there is no such line. */
    auto asked {call ("POST", "/bank-matches", payment, {}, "accountant")};
    EXPECT_EQ (asked.status (), 422) << asked.response.body;
    EXPECT_EQ (asked.code (), "bank-line.not-found");
    /* And so is the clerk with anything else. */
    const std::string struck {R"({"how": "struck", "lines": [{"line": "none-1"}],
        "reason": "Not ours"})"};
    auto other {call ("POST", "/bank-matches", struck, {}, "clerk")};
    EXPECT_EQ (other.status (), 422) << other.response.body;
    EXPECT_EQ (other.code (), "bank-line.not-found");
    EXPECT_EQ (call ("POST", "/bank-matches", struck, {}, "reader").status (), 403);
}

/* --- The system documentation ----------------------------------------- */

namespace
{

/* The ids of the sections of a document, in order. */
std::vector<std::string>
sections_of (const json::value& document)
{
    std::vector<std::string> ids;
    for (const auto& section : document.as_object ().at ("sections").as_array ())
        ids.emplace_back (section.as_object ().at ("id").as_string ());
    return ids;
}

/* The block of a section that is a table with the title; nothing if there
 * is none. */
const json::object*
table_of (const json::value& document, const std::string& id,
          const std::string& title)
{
    for (const auto& section : document.as_object ().at ("sections").as_array ())
    {
        if (section.as_object ().at ("id").as_string () != id)
            continue;
        for (const auto& block : section.as_object ().at ("blocks").as_array ())
        {
            const auto& one {block.as_object ()};
            if (one.at ("type").as_string () == "table" &&
                one.at ("title").as_string () == title)
                return &one;
        }
    }
    return nullptr;
}

/* The row of a table whose first cell is this; nothing if there is none. */
const json::array*
row_of (const json::object& table, const std::string& first)
{
    for (const auto& row : table.at ("rows").as_array ())
        if (row.as_array ().at (0).as_string () == first)
            return &row.as_array ();
    return nullptr;
}

} // namespace

TEST_F (HttpTest, TheSystemDocumentationIsWrittenAndKept)
{
    auto now {get ("/system-documentation")};
    ASSERT_EQ (now.status (), 200) << now.response.body;
    const auto& first {now.body.as_object ()};
    EXPECT_TRUE (first.at ("changed").as_bool ());
    EXPECT_FALSE (first.contains ("kept"));
    EXPECT_EQ (now.text ("fingerprint").size (), 64U);
    EXPECT_EQ (now.text ("rules").size (), 12U);
    EXPECT_EQ (now.text ("program").rfind ("GnuCash SE ", 0), 0U);
    const auto& document {first.at ("document")};
    EXPECT_EQ (document.as_object ().at ("title").as_string (),
               said ("Systemdokumentation", "System documentation"));
    EXPECT_EQ (document.as_object ().at ("company").as_object ().at ("name").as_string (),
               "Testbolaget AB");
    EXPECT_EQ (sections_of (document),
               (std::vector<std::string> {"system", "chart", "use", "parts",
                                          "vouchers", "trail", "rules", "archive",
                                          "paper", "history", "other"}));
    /* The accounts of the company are its chart, and the series are there. */
    auto accounts {table_of (document, "chart", said ("Konton", "Accounts"))};
    ASSERT_NE (accounts, nullptr);
    EXPECT_EQ (accounts->at ("rows").as_array ().size (), 5U);
    auto bank {row_of (*accounts, "1930")};
    ASSERT_NE (bank, nullptr);
    EXPECT_EQ (bank->at (1).as_string (), "Företagskonto");
    EXPECT_EQ (bank->at (2).as_string (), "Bank");
    auto series {table_of (document, "vouchers",
                           said ("Verifikationsnummerserier",
                                 "The series of voucher numbers"))};
    ASSERT_NE (series, nullptr) << json::serialize (document).substr (0, 400);
    EXPECT_NE (row_of (*series, "A"), nullptr);
    /* The accounts that have a part to play are named as the company has
     * them, and one that it lacks is said to be missing. */
    auto roles {table_of (document, "use",
                          said ("Konton med särskild uppgift",
                                "Accounts with a part to play"))};
    ASSERT_NE (roles, nullptr);
    const auto whole {json::serialize (document)};
    EXPECT_NE (whole.find ("8999 Årets resultat"), std::string::npos);
    EXPECT_NE (whole.find ("2099 Årets resultat"), std::string::npos);
    EXPECT_NE (whole.find (said ("2650 (finns inte i kontoplanen)",
                                 "2650 (not in the chart)")),
               std::string::npos);
    /* Nothing is kept yet. */
    EXPECT_TRUE (get ("/system-documentation/versions").items ().empty ());
    EXPECT_EQ (get ("/system-documentation/versions/1").status (), 404);
    EXPECT_EQ (get ("/system-documentation/versions/x").code (),
               "system-documentation.not-found");

    /* The company's own words: plain text, and the one that was looked at. */
    const std::string words {R"({"bookkeeping": "Anna bokför varje vecka.",
        "archive": "Säkerhetskopior i kassaskåpet.\nPapper i pärm 3."})"};
    EXPECT_EQ (call ("PUT", "/system-documentation/notes", words).status (), 428);
    EXPECT_EQ (call ("PUT", "/system-documentation/notes", words,
                     {{"if-match", "\"none\""}}).status (), 412);
    auto etag {first.at ("notes").as_object ().at ("etag").as_string ()};
    Headers looked_at {{"if-match", "\"" + std::string {etag} + "\""}};
    EXPECT_EQ (call ("PUT", "/system-documentation/notes",
                     R"({"other": "a\u0007b"})", looked_at).code (),
               "request.invalid");
    EXPECT_EQ (call ("PUT", "/system-documentation/notes",
                     json::serialize (json::object {
                         {"other", std::string (4001, 'a')}}), looked_at).code (),
               "system-documentation.note-too-long");
    auto noted {call ("PUT", "/system-documentation/notes", words, looked_at)};
    ASSERT_EQ (noted.status (), 200) << noted.response.body;
    EXPECT_EQ (noted.text ("bookkeeping"), "Anna bokför varje vecka.");
    EXPECT_NE (noted.etag (), std::string {etag});
    EXPECT_EQ (noted.header ("ETag"), "\"" + noted.etag () + "\"");
    EXPECT_EQ (noted.response.changed,
               (std::vector<std::string> {"system-documentation", "history"}));
    auto with_words {get ("/system-documentation")};
    EXPECT_NE (with_words.text ("fingerprint"), now.text ("fingerprint"));
    EXPECT_NE (json::serialize (with_words.body).find ("Anna bokför varje vecka."),
               std::string::npos);

    /* What is kept is what was looked at. */
    auto keep {[this] (const Answer& seen)
               {
                   return post ("/system-documentation/versions",
                                json::object {{"fingerprint", seen.text ("fingerprint")}});
               }};
    EXPECT_EQ (post ("/system-documentation/versions", json::object {}).status (), 400);
    auto stale {keep (now)};
    EXPECT_EQ (stale.status (), 409) << stale.response.body;
    EXPECT_EQ (stale.code (), "system-documentation.changed");
    auto kept {keep (with_words)};
    ASSERT_EQ (kept.status (), 201) << kept.response.body;
    EXPECT_EQ (kept.body.as_object ().at ("number").as_int64 (), 1);
    EXPECT_EQ (kept.text ("reason"), "request");
    EXPECT_EQ (kept.text ("kept_by"), "anna");
    EXPECT_EQ (kept.text ("fingerprint"), with_words.text ("fingerprint"));
    EXPECT_EQ (kept.header ("Location"),
               m_base + "/system-documentation/versions/1");
    auto again {keep (with_words)};
    EXPECT_EQ (again.status (), 409);
    EXPECT_EQ (again.code (), "system-documentation.unchanged");
    auto same {get ("/system-documentation")};
    EXPECT_FALSE (same.body.as_object ().at ("changed").as_bool ());
    EXPECT_EQ (same.body.as_object ().at ("kept").as_object ().at ("number").as_int64 (),
               1);

    /* The books change; the version says what it said. */
    ASSERT_EQ (post ("/accounts", json::object {{"number", "6570"},
                                                {"name", "Bankkostnader"},
                                                {"type", "expense"}}).status (), 201);
    auto later {get ("/system-documentation")};
    EXPECT_TRUE (later.body.as_object ().at ("changed").as_bool ());
    EXPECT_NE (json::serialize (later.body).find ("Bankkostnader"), std::string::npos);
    auto version {get ("/system-documentation/versions/1")};
    ASSERT_EQ (version.status (), 200) << version.response.body;
    EXPECT_EQ (version.text ("fingerprint"), with_words.text ("fingerprint"));
    EXPECT_EQ (json::serialize (version.body.as_object ().at ("document")),
               json::serialize (with_words.body.as_object ().at ("document")));
    EXPECT_EQ (json::serialize (version.body).find ("Bankkostnader"),
               std::string::npos);

    /* Posting keeps none, as there is one; closing a year keeps what has
     * changed since, and nothing when nothing has. */
    ASSERT_EQ (post ("/fiscal-years", json::object {{"start", "2025-01-01"},
                                                    {"end", "2025-12-31"}}).status (), 201);
    ASSERT_EQ (post ("/fiscal-years", json::object {{"start", "2026-01-01"},
                                                    {"end", "2026-12-31"}}).status (), 201);
    ASSERT_EQ (post ("/vouchers", voucher ("2025-03-01", "100.00")).status (), 201);
    auto locked {lock ("2025-03-31")};
    ASSERT_EQ (locked.status (), 200) << locked.response.body;
    EXPECT_EQ (get ("/system-documentation/versions").items ().size (), 1U);
    auto closed {call ("POST", "/fiscal-years/2025/close")};
    ASSERT_EQ (closed.status (), 200) << closed.response.body;
    EXPECT_NE (std::find (closed.response.changed.begin (),
                          closed.response.changed.end (), "system-documentation"),
               closed.response.changed.end ());
    auto versions {get ("/system-documentation/versions")};
    ASSERT_EQ (versions.items ().size (), 2U);
    /* The latest first. */
    EXPECT_EQ (versions.items ()[0].as_object ().at ("number").as_int64 (), 2);
    EXPECT_EQ (versions.items ()[0].as_object ().at ("reason").as_string (),
               "year-closed");
    EXPECT_EQ (versions.items ()[0].as_object ().at ("fingerprint").as_string (),
               later.text ("fingerprint"));
    ASSERT_EQ (post ("/vouchers", voucher ("2026-03-01", "100.00")).status (), 201);
    auto next {call ("POST", "/fiscal-years/2026/close")};
    ASSERT_EQ (next.status (), 200) << next.response.body;
    EXPECT_EQ (std::find (next.response.changed.begin (), next.response.changed.end (),
                          "system-documentation"),
               next.response.changed.end ());
    EXPECT_EQ (get ("/system-documentation/versions").items ().size (), 2U);

    /* Every version is in the processing history, and the check of the
     * books holds them against it. */
    auto history {json::serialize (get ("/history?limit=200").body)};
    EXPECT_NE (history.find (said ("Systemdokumentation, version 1, sparad på begäran",
                                   "System documentation, version 1, kept on request")),
               std::string::npos);
    EXPECT_NE (history.find (said ("Systemdokumentation, version 2, sparad när ett "
                                   "räkenskapsår avslutades",
                                   "System documentation, version 2, kept when a "
                                   "fiscal year was closed")),
               std::string::npos);
    auto checked {call ("POST", "/verify", "{}")};
    ASSERT_EQ (checked.status (), 200) << checked.response.body;
    EXPECT_TRUE (checked.body.as_object ().at ("issues").as_array ().empty ())
        << checked.response.body;
}

TEST_F (HttpTest, AVersionOfTheSystemDocumentationIsKeptWhenVouchersArePosted)
{
    ASSERT_EQ (post ("/fiscal-years", json::object {{"start", "2026-01-01"},
                                                    {"end", "2026-12-31"}}).status (), 201);
    ASSERT_EQ (post ("/vouchers", voucher ("2026-01-15", "100.00")).status (), 201);
    ASSERT_EQ (post ("/vouchers", voucher ("2026-02-15", "100.00")).status (), 201);
    EXPECT_TRUE (get ("/system-documentation/versions").items ().empty ());

    /* A posting that is refused keeps nothing. */
    EXPECT_EQ (post ("/lock", json::object {{"date", "2026-01-31"},
                                            {"plan_etag", "none"}}).status (), 412);
    EXPECT_TRUE (get ("/system-documentation/versions").items ().empty ());

    auto locked {lock ("2026-01-31")};
    ASSERT_EQ (locked.status (), 200) << locked.response.body;
    EXPECT_NE (std::find (locked.response.changed.begin (),
                          locked.response.changed.end (), "system-documentation"),
               locked.response.changed.end ());
    auto versions {get ("/system-documentation/versions")};
    ASSERT_EQ (versions.items ().size (), 1U);
    EXPECT_EQ (versions.items ()[0].as_object ().at ("reason").as_string (), "posting");
    EXPECT_EQ (versions.items ()[0].as_object ().at ("number").as_int64 (), 1);
    EXPECT_FALSE (get ("/system-documentation").body.as_object ()
                      .at ("changed").as_bool ());

    /* Once. */
    auto more {lock ("2026-02-28")};
    ASSERT_EQ (more.status (), 200) << more.response.body;
    EXPECT_EQ (std::find (more.response.changed.begin (), more.response.changed.end (),
                          "system-documentation"),
               more.response.changed.end ());
    EXPECT_EQ (get ("/system-documentation/versions").items ().size (), 1U);
}
