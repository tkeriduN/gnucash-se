// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-http.cpp
 *  @brief The book host without its sockets: requests handed to
 *  gcse::http::App and the answers it gives, against a real company in
 *  SQLite.
 */

#include <glib.h>
#include <glib/gstdio.h>

#include <gcse-http.hpp>

#include <boost/json.hpp>
#include <gtest/gtest.h>

#include <map>
#include <set>
#include <string>
#include <vector>

using namespace gcse::http;
namespace json = boost::json;

static std::string test_language {"sv"};

/* As in test-gcse-core: Swedish where the system has it. */
class ProcessEnvironment : public ::testing::Environment
{
public:
    void SetUp () override
    {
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
          "series.exists", "voucher.posted", "voucher.not-posted",
          "voucher.already-corrected", "voucher.date-locked", "voucher.refused",
          "lock.refused", "correction.refused", "fiscal-year.refused",
          "result.nothing-to-enter"})
        EXPECT_EQ (status (code), 409) << code;
    EXPECT_EQ (status ("conflict"), 412);
    for (auto code : {"date.invalid", "amount.invalid", "voucher.unbalanced",
                      "account.name-missing", "currency.unknown",
                      "something.new"})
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
    EXPECT_EQ (routes.size (), 31U);
    std::set<std::string> operations;
    for (const auto& route : routes)
    {
        EXPECT_TRUE (operations.insert (route.operation).second)
            << route.operation;
        /* What creates takes a key, what changes a resource names the
         * version it started from; never both. */
        EXPECT_FALSE (route.if_match && route.idempotency_key) << route.operation;
        if (route.method == "PATCH" || route.method == "PUT" ||
            route.method == "DELETE")
        {
            EXPECT_TRUE (route.if_match) << route.operation;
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

    auto description {m_app->handle (
        request ("GET", "/api/v1/openapi.yaml", "", {{"host", authority}}),
        *m_company)};
    EXPECT_EQ (description.status, 200);
    EXPECT_NE (description.body.find ("\nopenapi: 3.1"), std::string::npos);
    EXPECT_EQ (description.headers[0].second, "application/yaml");

    auto companies {get ("/api/v1/companies")};
    ASSERT_EQ (companies.status (), 200);
    ASSERT_EQ (companies.items ().size (), 1U);
    EXPECT_EQ (companies.items ()[0].as_object ().at ("id").as_string (), m_id);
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
 * docs/design/08-bokvard-och-api.md, section 4.5. */
TEST_F (HttpTest, RoleMatrix)
{
    /* a: administrator, r: accountant, c: clerk, l: reader. */
    const std::map<std::string, std::string> allowed {
        {"listCompanies", "arcl"},   {"getCompany", "arcl"},
        {"updateCompany", "a"},      {"listSeries", "arcl"},
        {"createSeries", "a"},       {"listAccounts", "arcl"},
        {"createAccount", "ar"},     {"getAccount", "arcl"},
        {"updateAccount", "ar"},     {"deleteAccount", "ar"},
        {"listVouchers", "arcl"},    {"createVoucher", "arc"},
        {"getVoucher", "arcl"},      {"replaceVoucher", "arc"},
        {"deleteVoucher", "arc"},    {"createCorrection", "ar"},
        {"getLock", "arcl"},         {"lock", "ar"},
        {"getLockPlan", "ar"},       {"listFiscalYears", "arcl"},
        {"createFiscalYear", "ar"},  {"closeFiscalYear", "ar"},
        {"createResultVoucher", "ar"}, {"listHistory", "arl"},
        {"verify", "ar"},            {"getTrialBalance", "arcl"},
        {"getLedger", "arcl"},       {"streamEvents", "arcl"},
        {"getHealth", "arcl"},       {"getServer", "arcl"},
        {"getOpenApi", "arcl"},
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
