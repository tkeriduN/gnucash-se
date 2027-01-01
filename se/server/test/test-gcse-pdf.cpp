// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file test-gcse-pdf.cpp
 *  @brief Making a PDF: finding Typst, running it within its limits, and
 *  what the templates set. The tests that run Typst itself are skipped
 *  where it is not installed, unless GCSE_REQUIRE_PDF is set; what a PDF
 *  says is read back with pdftotext, on the same terms.
 */

#include <gtest/gtest.h>

#include <pdf.hpp>
#include <process.hpp>

#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace gcse::pdf;

namespace
{

bool
required ()
{
    auto value {std::getenv ("GCSE_REQUIRE_PDF")};
    return value && *value;
}

/* A directory for one test, removed after it. */
struct Scratch
{
    fs::path path;
    Scratch ()
    {
        std::string pattern {(fs::temp_directory_path () / "gcse-pdf-XXXXXX").string ()};
        path = ::mkdtemp (pattern.data ());
    }
    ~Scratch ()
    {
        std::error_code ignored;
        fs::remove_all (path, ignored);
    }
    std::string operator/ (const std::string& name) const
    {
        return (path / name).string ();
    }
};

/* A program that stands in for Typst: a shell script. */
std::string
script (const Scratch& scratch, const std::string& name, const std::string& body)
{
    auto path {scratch / name};
    std::ofstream {path} << "#!/bin/sh\n" << body << "\n";
    ::chmod (path.c_str (), 0755);
    return path;
}

Settings
settings_for (const Scratch& scratch, const std::string& program)
{
    Settings settings;
    settings.program = program;
    settings.templates = GCSE_PDF_TEMPLATES;
    settings.fonts = std::string {GCSE_PDF_TEMPLATES} + "/fonts";
    settings.work = scratch / "work";
    return settings;
}

std::set<std::string>
names_in (const std::string& directory)
{
    std::set<std::string> names;
    for (const auto& entry : fs::directory_iterator {directory})
        names.insert (entry.path ().filename ().string ());
    return names;
}

/* The text of a PDF, with the lines as they are laid out. Empty if
 * pdftotext is not there. */
std::string
text_of (const Scratch& scratch, const std::string& pdf)
{
    auto reader {gcse::find_program ("pdftotext")};
    if (reader.find ('/') == std::string::npos)
        return {};
    auto path {scratch / "read.pdf"};
    std::ofstream {path, std::ios::binary} << pdf;
    gcse::Spawn spawn;
    spawn.program = reader;
    spawn.arguments = {"-layout", "-enc", "UTF-8", path, "-"};
    auto said {gcse::run (spawn, std::chrono::seconds {30})};
    return said ? said->out : std::string {};
}

/* As it is compared: pdftotext writes a space that does not break as an
 * ordinary one, and a long text goes over several lines. */
std::string
flat (const std::string& text)
{
    std::string result;
    bool space = false;
    for (size_t index = 0; index < text.size (); ++index)
    {
        char character {text[index]};
        if (character == '\xc2' && index + 1 < text.size () && text[index + 1] == '\xa0')
        {
            character = ' ';
            ++index;
        }
        if (character == ' ' || character == '\n' || character == '\f' || character == '\t')
        {
            space = !result.empty ();
            continue;
        }
        if (space)
            result += ' ';
        space = false;
        result += character;
    }
    return result;
}

bool
says (const std::string& text, const std::string& expected)
{
    return flat (text).find (flat (expected)) != std::string::npos;
}

/* A balance report as the server gives it to the template. One name of
 * an account is written as if it were Typst. */
std::string
balance (const std::string& language)
{
    return R"({"language":")" + language + R"json(","made":"2026-12-18 17:40",
"program":"GnuCash SE test",
"company":{"name":"Provbolaget AB","organisation_number":"556677-8899"},
"report":{"report":"balance","layout":"bas-2026","from":"2026-01-01","to":"2026-11-30",
"currency":"SEK","posted_only":true,
"columns":[{"id":"opening","to":"2025-12-31"},
           {"id":"period","from":"2026-01-01","to":"2026-11-30"},
           {"id":"closing","to":"2026-11-30"}],
"rows":[
{"kind":"heading","level":0,"label":"Tillgångar","id":"assets","amounts":["125000.00","-31250.50","93749.50"]},
{"kind":"account","level":1,"label":"#import \"x.typ\" $1+1$ *bold* <b> \\ #panic()","account":"a1","number":"1510","amounts":["25000.00","12500.00","37500.00"]},
{"kind":"account","level":1,"label":"Företagskonto","account":"a2","number":"1930","amounts":["100000.00","-43750.50","56249.50"]},
{"kind":"total","level":0,"label":"Summa tillgångar","id":"sum","amounts":["125000.00","-31250.50","1234567893749.50"]}
],"difference":["0.00","0.00","0.00"]}})json";
}

/* What a template reads: what every report has, around @a report as the
 * API answers it and @a options. */
std::string
framed (const std::string& language, const std::string& report,
        const std::string& options = "{}")
{
    return R"({"language":")" + language + R"json(","made":"2026-12-18 17:40",
"program":"GnuCash SE test",
"company":{"name":"Provbolaget AB","organisation_number":"556677-8899"},
"report":)json" + report + R"(,"options":)" + options + "}";
}

/* A trial balance of one account with that name. */
std::string
trial_balance (const std::string& name)
{
    return R"json({"from":"2026-01-01","to":"2026-11-30","currency":"SEK","rows":[
{"account":"a1","number":"1930","name":")json" + name + R"json(","type":"asset",
 "opening":"100000.00","debit":"25000.00","credit":"43750.50","closing":"81249.50"},
{"account":"a2","number":"2440","name":"Leverantörsskulder","type":"liability",
 "opening":"-100000.00","debit":"43750.50","credit":"25000.00","closing":"-81249.50"}],
"debit":"68750.50","credit":"68750.50"})json";
}

/* A general ledger of two accounts. One entry is not posted, and its text
 * is written as if it were Typst. */
const char* const general_ledger = R"json({"from":"2026-01-01","to":"2026-03-31","currency":"SEK","accounts":[
{"account":{"id":"a1","number":"1930","name":"Företagskonto","currency":"SEK"},
 "opening":"10000.00","debit":"1250.00","credit":"800.50","closing":"10449.50","continued":false,"more":false,
 "lines":[
  {"voucher_id":"v1","voucher":"A 1","date":"2026-01-15","text":"Betalning från kund","amount":"1250.00",
   "balance":"11250.00","posted":true,"counter_accounts":["2611","3001"]},
  {"voucher_id":"v2","date":"2026-02-01","text":"Hyra #strong[februari] $x$","amount":"-800.50",
   "balance":"10449.50","posted":false,"counter_accounts":["5010"]}]},
{"account":{"id":"a2","number":"2611","name":"Utgående moms, 25 %","currency":"SEK"},
 "opening":"0.00","debit":"0.00","credit":"250.00","closing":"-250.00","continued":false,"more":false,
 "lines":[
  {"voucher_id":"v1","voucher":"A 1","date":"2026-01-15","text":"Betalning från kund","amount":"-250.00",
   "balance":"-250.00","posted":true,"counter_accounts":["1930","3001"]}]}]})json";

/* The ledger of one account, as the API answers for it. */
const char* const one_account = R"json({"account":{"id":"a1","number":"1930","name":"Företagskonto","currency":"SEK"},
"from":"2026-01-01","to":"2026-03-31","opening":"10000.00","closing":"11250.00","debit":"1250.00","credit":"0.00",
"lines":[
 {"voucher_id":"v1","voucher":"A 1","date":"2026-01-15","text":"Betalning från kund","amount":"1250.00",
  "balance":"11250.00","posted":true,"counter_accounts":["2611","3001"]}]})json";

/* Two vouchers: one that is posted, with a line that has a text and an
 * object, which corrects a voucher whose number the server gave and is
 * corrected by one whose number it did not; and one that is not posted,
 * with the time of the company beside the time it was entered. */
const char* const vouchers = R"json({"items":[
{"id":"v1","date":"2026-03-02","text":"Kontorsmaterial","series":"A","posted":true,"voucher":"A 7","number":7,
 "corrects":"v0","corrects_voucher":"A 3","corrected_by":"v9","reason":"Fel konto","signature":"anna",
 "entered_at":"2026-03-02T10:11:12Z","sequence":7,
 "lines":[
  {"account":"a","account_number":"6110","account_name":"Kontorsmateriel","amount":"400.00","text":"Pennor",
   "objects":[{"dimension":"1","code":"100","name":"Kontoret"}]},
  {"account":"b","account_number":"2641","account_name":"Debiterad ingående moms","amount":"100.00"},
  {"account":"c","account_number":"1930","account_name":"Företagskonto","amount":"-500.00"}]},
{"id":"v2","date":"2026-03-05","text":"#panic(\"no\") <label> @ref _x_","series":"A","posted":false,
 "entered_at":"2026-03-05T08:00:00Z","entered_local":"2026-03-05 09:00","sequence":8,
 "lines":[
  {"account":"d","account_number":"5010","account_name":"Lokalhyra","amount":"12000.00"},
  {"account":"c","account_number":"1930","account_name":"Företagskonto","amount":"-12000.00"}]}]})json";

/* One that was voided in the program that the books were moved from. */
const char* const voided_voucher = R"json({"items":[
{"id":"v3","date":"2025-04-26","text":"Dubblett","series":"A","posted":true,"voided":true,"voucher":"A 143",
 "number":143,"entered_at":"2026-03-05T08:00:00Z","sequence":9,"lines":[],
 "origin":{"import":1,"program":"iOrdning 8.0.22","voucher":"A 143"}}]})json";

/* A VAT report of a quarter that has been reported once. */
const char* const vat_report = R"json({"period":{"key":"2026-Q3","start":"2026-07-01","end":"2026-09-30","ended":true,
 "state":"reported","to_pay":"12345","due":"2026-11-12",
 "returns":[{"number":1,"made_at":"2026-11-02T09:30:00Z","organisation_number":"556677-8899","sha256":"ab",
             "boxes":[],"made_by":"anna","voucher":"A 31"}]},
"currency":"SEK","posted_only":true,
"boxes":[
 {"number":"05","section":"sales","title":"Momspliktig försäljning som inte ingår i ruta 06, 07 eller 08",
  "amount":"200000.40","declared":"200000",
  "accounts":[{"account":"x","number":"3001","name":"Försäljning inom Sverige, 25 % moms","amount":"200000.40"}]},
 {"number":"10","section":"output","title":"Utgående moms 25 %","amount":"50000.10","declared":"50000",
  "accounts":[{"account":"y","number":"2611","name":"Utgående moms, 25 %","amount":"50000.10"}]},
 {"number":"48","section":"input","title":"Ingående moms att dra av","amount":"37655.00","declared":"37655",
  "accounts":[{"account":"z","number":"2641","name":"Debiterad ingående moms","amount":"37655.00"}]},
 {"number":"49","section":"total","title":"Moms att betala eller få tillbaka","amount":"12345.10",
  "declared":"12345","accounts":[]}],
"remarks":[
 {"code":"preliminary","stops":false,"text":"Det finns preliminära verifikationer i perioden.","accounts":[],"count":3},
 {"code":"tax-without-box","stops":true,"text":"Moms är bokförd på konton utan momsruta.",
  "accounts":[{"account":"w","number":"2650","name":"Redovisningskonto för moms","amount":"12.00"}]}],
"transfers":[],"moved":[]})json";

/* With one text put in the place of another. */
std::string
with (std::string text, const std::string& from, const std::string& to)
{
    auto at {text.find (from)};
    if (at == std::string::npos)
        ADD_FAILURE () << from << " is not in the data.";
    else
        text.replace (at, from.size (), to);
    return text;
}

/* Typst as the tests find it, or nothing. */
std::string
typst ()
{
    auto found {find_program ("")};
    return found ? found->path : std::string {};
}

#define NEEDS_TYPST(program)                                                  \
    auto program {typst ()};                                                  \
    if (program.empty ())                                                     \
    {                                                                         \
        if (required ())                                                      \
            FAIL () << "GCSE_REQUIRE_PDF is set and Typst was not found.";    \
        GTEST_SKIP () << "Typst is not installed.";                           \
    }

/* The PDF of a job, and its text; the test is passed over where the text
 * cannot be read. */
#define SET_AND_READ(text, renderer, scratch, ...)                            \
    std::string text;                                                         \
    {                                                                         \
        auto made {(renderer)->render (__VA_ARGS__)};                         \
        ASSERT_TRUE (made) << made.error ().detail;                           \
        EXPECT_NE (made->find ("pdfaid:part"), std::string::npos);            \
        EXPECT_NE (made->find ("pdfuaid:part"), std::string::npos);           \
        text = text_of (scratch, *made);                                      \
    }                                                                         \
    if (text.empty ())                                                        \
    {                                                                         \
        if (required ())                                                      \
            FAIL () << "GCSE_REQUIRE_PDF is set and pdftotext was not found."; \
        GTEST_SKIP () << "pdftotext is not installed.";                       \
    }

/* Every one of them is in the text. */
#define EXPECT_SAID(text, ...)                                                \
    for (const char* expected : {__VA_ARGS__})                                \
        EXPECT_TRUE (says (text, expected)) << expected << "\n" << text

#define EXPECT_NOT_SAID(text, ...)                                            \
    for (const char* absent : {__VA_ARGS__})                                  \
        EXPECT_FALSE (says (text, absent)) << absent << "\n" << text

} // namespace

TEST (Version, is_compared_number_by_number)
{
    EXPECT_TRUE (version_at_least ("0.15.0", "0.15.0"));
    EXPECT_TRUE (version_at_least ("0.15.1", "0.15.0"));
    EXPECT_TRUE (version_at_least ("0.16", "0.15.0"));
    EXPECT_TRUE (version_at_least ("1.0.0", "0.15.0"));
    EXPECT_TRUE (version_at_least ("0.100.0", "0.15.0"));
    EXPECT_TRUE (version_at_least ("0.15.1-rc.1", "0.15.0"));
    EXPECT_FALSE (version_at_least ("0.14.2", "0.15.0"));
    EXPECT_FALSE (version_at_least ("0.9.99", "0.15.0"));
    EXPECT_FALSE (version_at_least ("0.15", "0.15.1"));
    EXPECT_FALSE (version_at_least ("", "0.15.0"));
    EXPECT_FALSE (version_at_least ("typst", "0.15.0"));
}

TEST (Program, is_not_found_where_there_is_none)
{
    auto found {find_program ("gcse-no-such-typst")};
    ASSERT_FALSE (found);
    EXPECT_NE (found.error ().find ("not found"), std::string::npos);

    Scratch scratch;
    found = find_program (scratch / "missing");
    ASSERT_FALSE (found);
}

TEST (Program, has_to_be_typst_and_new_enough)
{
    Scratch scratch;
    auto old {find_program (script (scratch, "old", "echo 'typst 0.14.2 (abc)'"))};
    ASSERT_FALSE (old);
    EXPECT_NE (old.error ().find ("older"), std::string::npos);

    EXPECT_FALSE (find_program (script (scratch, "other", "echo 'cat 9.1'")));
    EXPECT_FALSE (find_program (script (scratch, "failing", "echo 'typst 0.15.1'; exit 3")));
    EXPECT_FALSE (find_program (script (scratch, "silent", "exit 0")));

    auto fine {find_program (script (scratch, "fine", "echo 'typst 0.15.1 (9dfd3a08)'"))};
    ASSERT_TRUE (fine) << fine.error ();
    EXPECT_EQ (fine->version, "0.15.1");
    EXPECT_EQ (fine->path, scratch / "fine");
}

TEST (Renderer, keeps_its_directory_to_itself_and_takes_it_away)
{
    Scratch scratch;
    auto settings {settings_for (scratch, "/bin/true")};
    /* Something left by a host that did not end in order. */
    fs::create_directory (settings.work);
    std::ofstream {settings.work + "/job-7.json"} << "{}";
    {
        auto renderer {Renderer::make (settings)};
        ASSERT_TRUE (renderer) << renderer.error ();
        struct stat status {};
        ASSERT_EQ (::stat (settings.work.c_str (), &status), 0);
        EXPECT_EQ (status.st_mode & 0777, 0700u);
        auto names {names_in (settings.work)};
        EXPECT_TRUE (names.count ("statement.typ"));
        EXPECT_TRUE (names.count ("texts.json"));
        EXPECT_FALSE (names.count ("job-7.json"));
        EXPECT_FALSE (names.count ("fonts"));
        EXPECT_TRUE ((*renderer)->has_template ("statement"));
        EXPECT_FALSE ((*renderer)->has_template ("texts"));
        EXPECT_FALSE ((*renderer)->has_template ("../statement"));
        EXPECT_FALSE ((*renderer)->has_template (""));
    }
    EXPECT_FALSE (fs::exists (settings.work));
}

TEST (Renderer, is_not_made_without_templates)
{
    Scratch scratch;
    auto settings {settings_for (scratch, "/bin/true")};
    settings.templates = scratch / "none";
    EXPECT_FALSE (Renderer::make (settings));
    fs::create_directory (scratch / "empty");
    settings.templates = scratch / "empty";
    EXPECT_FALSE (Renderer::make (settings));
    EXPECT_FALSE (fs::exists (settings.work));
    /* Nowhere to make the directory. */
    settings = settings_for (scratch, "/bin/true");
    settings.work = scratch / "no/such/place";
    EXPECT_FALSE (Renderer::make (settings));
}

TEST (Renderer, runs_no_template_that_is_not_its_own)
{
    Scratch scratch;
    auto marker {scratch / "ran"};
    auto renderer {Renderer::make (
        settings_for (scratch, script (scratch, "typst", "touch " + marker)))};
    ASSERT_TRUE (renderer) << renderer.error ();
    for (const char* name : {"../statement", "/etc/passwd", "statement.typ",
                             "nothing", "", "Statement", "job-1"})
    {
        auto made {(*renderer)->render ({name, "{}", 0})};
        ASSERT_FALSE (made) << name;
        EXPECT_EQ (made.error ().trouble, Trouble::Failed);
    }
    EXPECT_FALSE (fs::exists (marker));
}

TEST (Renderer, stops_a_typst_that_takes_too_long)
{
    Scratch scratch;
    auto settings {settings_for (scratch, script (scratch, "typst", "sleep 30"))};
    settings.longest = std::chrono::milliseconds {300};
    auto renderer {Renderer::make (settings)};
    ASSERT_TRUE (renderer) << renderer.error ();
    auto before {names_in (settings.work)};
    auto started {std::chrono::steady_clock::now ()};
    auto made {(*renderer)->render ({"statement", "{}", 0})};
    ASSERT_FALSE (made);
    EXPECT_EQ (made.error ().trouble, Trouble::TooLong);
    EXPECT_LT (std::chrono::steady_clock::now () - started, std::chrono::seconds {10});
    EXPECT_EQ (names_in (settings.work), before);
}

TEST (Renderer, says_what_a_typst_that_fails_said_and_leaves_nothing)
{
    Scratch scratch;
    auto settings {settings_for (
        scratch, script (scratch, "typst", "echo 'error: it went wrong' >&2; exit 1"))};
    auto renderer {Renderer::make (settings)};
    ASSERT_TRUE (renderer) << renderer.error ();
    auto before {names_in (settings.work)};
    auto made {(*renderer)->render ({"statement", "{}", 0})};
    ASSERT_FALSE (made);
    EXPECT_EQ (made.error ().trouble, Trouble::Failed);
    EXPECT_NE (made.error ().detail.find ("it went wrong"), std::string::npos);
    EXPECT_EQ (names_in (settings.work), before);

    /* One that says it went well and wrote no PDF. */
    settings = settings_for (scratch, script (scratch, "liar", "exit 0"));
    settings.work = scratch / "work2";
    renderer = Renderer::make (settings);
    ASSERT_TRUE (renderer) << renderer.error ();
    made = (*renderer)->render ({"statement", "{}", 0});
    ASSERT_FALSE (made);
    EXPECT_EQ (made.error ().trouble, Trouble::Failed);

    /* One that is not there. */
    settings = settings_for (scratch, scratch / "gone");
    settings.work = scratch / "work3";
    renderer = Renderer::make (settings);
    ASSERT_TRUE (renderer) << renderer.error ();
    made = (*renderer)->render ({"statement", "{}", 0});
    ASSERT_FALSE (made);
    EXPECT_EQ (made.error ().trouble, Trouble::Failed);
}

TEST (Renderer, gives_typst_nothing_of_the_environment)
{
    Scratch scratch;
    ::setenv ("GCSE_STORAGE_URI", "postgres://secret", 1);
    auto seen {scratch / "seen"};
    auto settings {settings_for (
        scratch, script (scratch, "typst", "/usr/bin/env > " + seen + "; pwd >> " + seen))};
    auto renderer {Renderer::make (settings)};
    ASSERT_TRUE (renderer) << renderer.error ();
    EXPECT_FALSE ((*renderer)->render ({"statement", "{}", 0}));
    ::unsetenv ("GCSE_STORAGE_URI");
    std::ifstream file {seen};
    std::string all {std::istreambuf_iterator<char> {file}, {}};
    EXPECT_EQ (all.find ("GCSE_STORAGE_URI"), std::string::npos) << all;
    EXPECT_EQ (all.find ("HOME="), std::string::npos) << all;
    EXPECT_NE (all.find (settings.work), std::string::npos) << all;
}

TEST (Typst, sets_the_balance_report_in_swedish)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto settings {settings_for (scratch, program)};
    auto renderer {Renderer::make (settings)};
    ASSERT_TRUE (renderer) << renderer.error ();
    auto before {names_in (settings.work)};
    auto made {(*renderer)->render ({"statement", balance ("sv"), 1797615600})};
    ASSERT_TRUE (made) << made.error ().detail;
    EXPECT_EQ (made->rfind ("%PDF-", 0), 0u);
    EXPECT_EQ (names_in (settings.work), before);

    /* Both standards are said in the file's own description of itself. */
    EXPECT_NE (made->find ("pdfaid:part"), std::string::npos);
    EXPECT_NE (made->find ("pdfuaid:part"), std::string::npos);

    auto text {text_of (scratch, *made)};
    if (text.empty ())
    {
        if (required ())
            FAIL () << "GCSE_REQUIRE_PDF is set and pdftotext was not found.";
        GTEST_SKIP () << "pdftotext is not installed.";
    }
    for (const char* expected :
         {"Balansrapport", "Provbolaget AB", "556677-8899", "2026-01-01 – 2026-11-30",
          "Endast bokförda verifikationer", "Belopp i SEK", "Rubrik och konto",
          "Ingående balans", "Utgående balans", "Tillgångar", "1930", "Företagskonto",
          "Summa tillgångar", "Utskriven 2026-12-18 17:40", "Sida 1 av 1",
          "125 000,00", "−" "31 250,50", "1 234 567 893 749,50",
          /* What looked like Typst is there as it was written. */
          "#import \"x.typ\" $1+1$ *bold* <b> \\ #panic()"})
        EXPECT_TRUE (says (text, expected)) << expected << "\n" << text;
}

TEST (Typst, sets_the_result_report_in_english_without_accounts)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto renderer {Renderer::make (settings_for (scratch, program))};
    ASSERT_TRUE (renderer) << renderer.error ();
    auto data {balance ("en")};
    data.replace (data.find (R"("report":"balance")"), 18, R"("report":"result")");
    data.replace (data.find (R"("posted_only":true)"), 18, R"("posted_only":false)");
    data.insert (data.rfind ('}'), R"(,"options":{"accounts":false})");
    auto made {(*renderer)->render ({"statement", data, 1797615600})};
    ASSERT_TRUE (made) << made.error ().detail;
    auto text {text_of (scratch, *made)};
    if (text.empty ())
        GTEST_SKIP () << "pdftotext is not installed.";
    for (const char* expected :
         {"Result report", "With vouchers that are not posted", "Amounts in SEK",
          "Opening balance", "Page 1 of 1", "125,000.00", "−" "31,250.50"})
        EXPECT_TRUE (says (text, expected)) << expected << "\n" << text;
    for (const char* absent : {"Balance report", "1930", "Företagskonto", "x.typ"})
        EXPECT_FALSE (says (text, absent)) << absent;
}

TEST (Typst, says_when_the_balance_report_does_not_balance)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto renderer {Renderer::make (settings_for (scratch, program))};
    ASSERT_TRUE (renderer) << renderer.error ();
    auto data {balance ("sv")};
    data.replace (data.find (R"(["0.00","0.00","0.00"])"), 22, R"(["0.00","0.00","-12.50"])");
    auto made {(*renderer)->render ({"statement", data, 1797615600})};
    ASSERT_TRUE (made) << made.error ().detail;
    auto text {text_of (scratch, *made)};
    if (text.empty ())
        GTEST_SKIP () << "pdftotext is not installed.";
    EXPECT_TRUE (says (text, "går inte jämnt upp")) << text;
    EXPECT_NE (text.find ("−" "12,50"), std::string::npos) << text;
}

TEST (Settable, replaces_what_no_pdf_for_the_archive_may_hold)
{
    /* Control characters, as they are in JSON: escaped. */
    EXPECT_EQ (settable (R"({"a":"x\u0007y\u001Fz\u0000"})"),
               R"({"a":"x\ufffdy\ufffdz\ufffd"})");
    EXPECT_EQ (settable (R"({"a":"x\by\fz"})"), R"({"a":"x\ufffdy\ufffdz"})");
    EXPECT_EQ (settable (R"({"a":"\u007f\u0085\ufeff\ufffe\ue000\uF8FF"})"),
               R"({"a":"\ufffd\ufffd\ufffd\ufffd\ufffd\ufffd"})");
    /* And as they are: U+0085, U+FEFF, U+E000, U+F0000 and U+10FFFD. */
    EXPECT_EQ (settable ("\"a\xc2\x85" "b\xef\xbb\xbf" "c\xee\x80\x80" "d\xf3\xb0\x80\x80"
                         "e\xf4\x8f\xbf\xbd" "f\""),
               "\"a\xef\xbf\xbd" "b\xef\xbf\xbd" "c\xef\xbf\xbd" "d\xef\xbf\xbd"
               "e\xef\xbf\xbd" "f\"");
    /* A pair of escapes is one character; half a pair is none, wherever
     * it is. */
    EXPECT_EQ (settable (R"("\udb80\udc00 \ud83d \ude00 \ud83dx \ud83d\u00")"),
               R"("\ufffd \ufffd \ufffd \ufffdx \ufffd\u00")");
}

TEST (Settable, leaves_everything_else_as_it_was)
{
    for (const char* kept :
         {R"({"a":"Räksmörgås – 25 %, “citat” and \"this\"","b":[1,2.50,true,null]})",
          R"("a\tb\nc\rd \/ \\ \\u0007 \\\\b")",
          /* A face as a pair of escapes, and other escapes that are letters. */
          R"("\ud83d\ude00 \u00e5 \u20ac \uffff")",
          "\"Fika \xf0\x9f\x98\x80 \xe6\xbc\xa2\xe5\xad\x97 \xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d\"",
          "", "\\", "\"\\", "\"\\u00",
          /* What is not UTF-8 is for Typst to refuse. */
          "\"\xe6\xbc\"", "\"\xff\xfe\"", "\"\xc3"})
        EXPECT_EQ (settable (kept), kept) << kept;
}

TEST (Typst, sets_the_trial_balance)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto renderer {Renderer::make (settings_for (scratch, program))};
    ASSERT_TRUE (renderer) << renderer.error ();
    SET_AND_READ (text, *renderer, scratch,
                  {"trial-balance",
                   framed ("sv", trial_balance (R"(#import \"x.typ\" *Företagskonto*)"),
                           R"({"posted_only":true})"),
                   1797615600});
    EXPECT_SAID (text, "Saldobalans", "Provbolaget AB · 556677-8899",
                 "Period 2026-01-01 – 2026-11-30", "Endast bokförda verifikationer",
                 "Belopp i SEK", "Konto", "Namn", "Ingående saldo", "Debet", "Kredit",
                 "Utgående saldo", "1930", "#import \"x.typ\" *Företagskonto*", "100 000,00",
                 "25 000,00", "43 750,50", "81 249,50", "2440", "−" "81 249,50",
                 "Summa · 2 konton", "68 750,50", "Sida 1 av 1");

    SET_AND_READ (english, *renderer, scratch,
                  {"trial-balance",
                   framed ("en", trial_balance ("Bank"), R"({"posted_only":false})"),
                   1797615600});
    EXPECT_SAID (english, "Trial balance", "With vouchers that are not posted",
                 "Amounts in SEK", "Opening balance", "Closing balance", "Total · 2 accounts",
                 "100,000.00", "−" "81,249.50", "Page 1 of 1");
}

TEST (Typst, sets_the_general_ledger)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto renderer {Renderer::make (settings_for (scratch, program))};
    ASSERT_TRUE (renderer) << renderer.error ();
    SET_AND_READ (text, *renderer, scratch,
                  {"ledger", framed ("sv", general_ledger, R"({"posted_only":false})"),
                   1797615600});
    EXPECT_SAID (text, "Huvudbok", "Period 2026-01-01 – 2026-03-31",
                 "Med preliminära verifikationer", "Belopp i SEK", "1930 Företagskonto",
                 "Datum", "Ver.nr", "Text", "Motkonto", "Saldo", "Ingående saldo 10 000,00",
                 "2026-01-15 A 1 Betalning från kund 2611, 3001 1 250,00 11 250,00",
                 "2026-02-01 Preliminär Hyra #strong[februari] $x$ 5010 800,50 10 449,50",
                 "Periodens omslutning 1 250,00 800,50", "Utgående saldo 10 449,50",
                 "2611 Utgående moms, 25 %", "Utgående saldo −" "250,00");
    /* A credit is in its column without a sign. */
    EXPECT_NOT_SAID (text, "−" "800,50");

    SET_AND_READ (nothing, *renderer, scratch,
                  {"ledger",
                   framed ("sv", R"({"from":"2026-01-01","to":"2026-03-31","currency":"SEK","accounts":[]})"),
                   1797615600});
    EXPECT_SAID (nothing, "Huvudbok", "Inga rörelser i perioden.");
}

TEST (Typst, sets_the_ledger_of_one_account_in_english)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto renderer {Renderer::make (settings_for (scratch, program))};
    ASSERT_TRUE (renderer) << renderer.error ();
    SET_AND_READ (text, *renderer, scratch,
                  {"ledger", framed ("en", one_account, R"({"posted_only":true})"), 1797615600});
    EXPECT_SAID (text, "General ledger", "Period 2026-01-01 – 2026-03-31",
                 "Posted vouchers only", "1930 Företagskonto",
                 "Date Voucher Text Against Debit Credit Balance", "Opening balance 10,000.00",
                 "2026-01-15 A 1 Betalning från kund 2611, 3001 1,250.00 11,250.00",
                 "Debits and credits of the period 1,250.00 0.00",
                 "Closing balance 11,250.00", "Page 1 of 1");
    EXPECT_NOT_SAID (text, "Not posted", "Amounts in");
}

TEST (Typst, sets_a_long_ledger_over_pages_with_the_headings_on_each)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto renderer {Renderer::make (settings_for (scratch, program))};
    ASSERT_TRUE (renderer) << renderer.error ();
    std::string lines;
    for (int index = 1; index <= 150; ++index)
        lines += std::string {index > 1 ? "," : ""} + R"({"voucher_id":"v","voucher":"A )" +
                 std::to_string (index) +
                 R"(","date":"2026-01-15","text":"Betalning","amount":"1.00","balance":")" +
                 std::to_string (10000 + index) + R"(.00","posted":true,"counter_accounts":["3001"]})";
    auto report {std::string {R"({"account":{"id":"a1","number":"1930","name":"Företagskonto"},)"} +
                 R"("from":"2026-01-01","to":"2026-03-31","opening":"10000.00","closing":"10150.00",)" +
                 R"("debit":"150.00","credit":"0.00","lines":[)" + lines + "]}"};
    auto made {(*renderer)->render ({"ledger", framed ("sv", report), 1797615600})};
    ASSERT_TRUE (made) << made.error ().detail;
    auto text {text_of (scratch, *made)};
    if (text.empty ())
        GTEST_SKIP () << "pdftotext is not installed.";

    std::vector<std::string> pages;
    for (size_t from = 0; from < text.size ();)
    {
        auto to {text.find ('\f', from)};
        if (to == std::string::npos)
            to = text.size ();
        if (to > from)
            pages.push_back (text.substr (from, to - from));
        from = to + 1;
    }
    ASSERT_GE (pages.size (), 3u) << text;
    auto last {std::to_string (pages.size ())};
    for (size_t index = 0; index < pages.size (); ++index)
    {
        auto place {"Sida " + std::to_string (index + 1) + " av " + last};
        EXPECT_SAID (pages[index], "Provbolaget AB · 556677-8899",
                     "Huvudbok · 2026-01-01 – 2026-03-31", "Motkonto", "Utskriven 2026-12-18 17:40",
                     place.c_str ());
    }
    EXPECT_SAID (pages.front (), "Ingående saldo 10 000,00", "A 1 Betalning");
    EXPECT_SAID (pages.back (), "A 150 Betalning 3001 1,00 10 150,00", "Utgående saldo 10 150,00");
}

TEST (Typst, sets_the_journal_in_the_order_of_entry)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto renderer {Renderer::make (settings_for (scratch, program))};
    ASSERT_TRUE (renderer) << renderer.error ();
    auto options {R"({"order":"entered","from":"2026-03-01","to":"2026-03-31","posted_only":false})"};
    SET_AND_READ (text, *renderer, scratch,
                  {"journal", framed ("sv", vouchers, options), 1797615600});
    EXPECT_SAID (text, "Grundbok", "Period 2026-03-01 – 2026-03-31",
                 "Med preliminära verifikationer", "2 verifikationer", "Konto", "Namn", "Text",
                 "Debet", "Kredit", "A 7 2026-03-02 Kontorsmaterial",
                 "Registrerad 2026-03-02 10:11",
                 "Rättar A 3 · Rättad av en annan verifikation: Fel konto (anna)",
                 "6110 Kontorsmateriel Pennor · 1:100 400,00",
                 "2641 Debiterad ingående moms 100,00", "1930 Företagskonto 500,00",
                 /* The one that is not posted has no number, and the time
                  * that the server worked out for the company. */
                 "Preliminär 2026-03-05 #panic(\"no\") <label> @ref _x_",
                 "Registrerad 2026-03-05 09:00", "5010 Lokalhyra 12 000,00");
    EXPECT_NOT_SAID (text, "Verifikationslista", "−", "08:00", "Urval", "10:11 av");

    SET_AND_READ (english, *renderer, scratch,
                  {"journal", framed ("en", vouchers, options), 1797615600});
    EXPECT_SAID (english, "Journal", "With vouchers that are not posted", "2 vouchers",
                 "Account", "Debit", "Credit", "Entered 2026-03-02 10:11",
                 "Corrects A 3 · Corrected by another voucher: Fel konto (anna)",
                 "Not posted 2026-03-05", "12,000.00");
}

TEST (Typst, says_that_a_voucher_was_voided)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto renderer {Renderer::make (settings_for (scratch, program))};
    ASSERT_TRUE (renderer) << renderer.error ();
    SET_AND_READ (text, *renderer, scratch,
                  {"journal", framed ("sv", voided_voucher), 1797615600});
    EXPECT_SAID (text, "A 143 2025-04-26 Dubblett", "Makulerad i iOrdning 8.0.22");
    SET_AND_READ (english, *renderer, scratch,
                  {"journal", framed ("en", voided_voucher), 1797615600});
    EXPECT_SAID (english, "Voided in iOrdning 8.0.22");
}

TEST (Typst, sets_the_list_of_vouchers_by_date)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto renderer {Renderer::make (settings_for (scratch, program))};
    ASSERT_TRUE (renderer) << renderer.error ();
    SET_AND_READ (text, *renderer, scratch,
                  {"journal",
                   framed ("sv", vouchers,
                           R"({"order":"date","to":"2026-03-31","posted_only":true,
                               "filters":{"series":"A","account":"1930","text":"#hyra","documents":false}})"),
                   1797615600});
    /* What the list was narrowed to is said, so that it is not taken for
     * every voucher of the period. */
    EXPECT_SAID (text, "Verifikationslista", "Period 2026-03-31",
                 "Endast bokförda verifikationer", "A 7 2026-03-02 Kontorsmaterial",
                 "Urval: serie A, konto 1930, text “#hyra”, utan underlag");

    SET_AND_READ (english, *renderer, scratch,
                  {"journal",
                   framed ("en", vouchers,
                           R"({"filters":{"voucher":"A 7","amount":"500.00","documents":true}})"),
                   1797615600});
    EXPECT_SAID (english, "Vouchers", "Selection: voucher A 7, amount 500.00, with documents");
    EXPECT_NOT_SAID (text, "Grundbok");

    SET_AND_READ (nothing, *renderer, scratch,
                  {"journal", framed ("sv", R"({"items":[]})"), 1797615600});
    /* Without a period, the line under the heading begins with what there
     * is. */
    EXPECT_SAID (nothing, "Verifikationslista Med preliminära verifikationer · 0 verifikationer",
                 "Inga verifikationer.");
}

TEST (Typst, sets_the_vat_report)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto renderer {Renderer::make (settings_for (scratch, program))};
    ASSERT_TRUE (renderer) << renderer.error ();
    SET_AND_READ (text, *renderer, scratch,
                  {"vat", framed ("sv", vat_report), 1797615600});
    EXPECT_SAID (text, "Momsrapport 2026-Q3", "Period 2026-07-01 – 2026-09-30",
                 "Endast bokförda verifikationer", "Belopp i SEK",
                 "Redovisad 2026-11-02 09:30 av anna · A 31 (redovisning 1)", "Ruta", "Bokfört",
                 "Deklareras", "hela kronor",
                 "Momspliktig försäljning eller uttag exklusive moms",
                 "05 Momspliktig försäljning som inte ingår i ruta 06, 07 eller 08 200 000,40 200 000",
                 "3001 Försäljning inom Sverige, 25 % moms 200 000,40",
                 "Utgående moms på försäljning eller uttag", "10 Utgående moms 25 % 50 000,10 50 000",
                 "Ingående moms", "48 Ingående moms att dra av 37 655,00 37 655",
                 "Moms att betala eller få tillbaka", "12 345,10 12 345", "Att se över",
                 "Det finns preliminära verifikationer i perioden. Antal: 3.",
                 "Hindrar redovisningen: Moms är bokförd på konton utan momsruta.",
                 "2650 Redovisningskonto för moms");
    EXPECT_NOT_SAID (text, "Perioden är inte redovisad");

    SET_AND_READ (short_one, *renderer, scratch,
                  {"vat", framed ("sv", vat_report, R"({"accounts":false})"), 1797615600});
    EXPECT_SAID (short_one, "05 Momspliktig försäljning", "200 000,40 200 000");
    EXPECT_NOT_SAID (short_one, "3001 Försäljning inom Sverige", "2611 Utgående moms, 25 %");
}

TEST (Typst, sets_the_vat_report_of_a_period_that_is_not_reported_in_english)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto renderer {Renderer::make (settings_for (scratch, program))};
    ASSERT_TRUE (renderer) << renderer.error ();
    auto report {with (vat_report, R"("returns":[{"number":1,"made_at":"2026-11-02T09:30:00Z","organisation_number":"556677-8899","sha256":"ab",
             "boxes":[],"made_by":"anna","voucher":"A 31"}])", R"("returns":[])")};
    report = with (report, R"("posted_only":true)", R"("posted_only":false)");
    SET_AND_READ (text, *renderer, scratch, {"vat", framed ("en", report), 1797615600});
    EXPECT_SAID (text, "VAT report 2026-Q3", "With vouchers that are not posted",
                 "Amounts in SEK", "The period has not been reported. Due 2026-11-12.", "Box",
                 "In the books", "Declared", "whole kronor",
                 "Taxable sales or withdrawals, VAT excluded", "Output VAT on sales or withdrawals",
                 "Input VAT", "VAT to pay or be refunded", "200,000.40 200,000", "To look over",
                 "Keeps the period from being reported:", "Number: 3.");
    EXPECT_NOT_SAID (text, "Reported 2026");
}

/* The rows of a year in INK2R: two fields with accounts, one that is empty,
 * the result of the year, a finding of each kind and files that were made. */
const std::string tax_form_rows {R"json({"year":"2026","start":"2026-01-01","end":"2026-12-31",
"currency":"SEK","legal_form":"limited-company","form":"INK2R","period":"2026P4","fields_of":"2026P4",
"rows":[
{"code":"7281","row":"2.26","part":"assets","title":"Kassa, bank och redovisningsmedel","amount":150000,
 "exact":"150000.40","accounts":[{"id":"a1","number":"1930","name":"Företagskonto","amount":"150000.40"}]},
{"code":"7301","row":"2.27","part":"equity-liabilities","title":"Bundet eget kapital","amount":25000,
 "exact":"25000.00","accounts":[{"id":"a2","number":"2081","name":"Aktiekapital","amount":"25000.00"}]},
{"code":"7302","row":"2.28","part":"equity-liabilities","title":"Fritt eget kapital","amount":125000,
 "exact":"125000.40","accounts":[],"result_added":"125000.40"},
{"code":"7410","row":"3.1","part":"result","sign":"+","title":"Nettoomsättning","amount":200000,
 "exact":"200000.40","accounts":[{"id":"a3","number":"3001","name":"Försäljning inom Sverige, 25 % moms","amount":"200000.40"}]},
{"code":"7513","row":"3.7","part":"result","sign":"-","title":"Övriga externa kostnader","amount":75000,
 "exact":"75000.00","accounts":[{"id":"a4","number":"5010","name":"Lokalhyra","amount":"75000.00"}]},
{"code":"7514","row":"3.8","part":"result","sign":"-","title":"Personalkostnader","amount":0,
 "exact":"0.00","accounts":[]},
{"code":"7450","row":"3.26","part":"year","sign":"+","title":"Årets resultat, vinst","amount":125000,
 "exact":"125000.40","accounts":[]}],
"result":"125000.40",
"findings":[
{"id":"sru.account-without-code","stops":true,"text":"Konton med belopp saknar redovisningskod.",
 "accounts":["1790"],"fields":[]},
{"id":"sru.changed","stops":false,"text":"Bokföringen säger något annat än de senaste filerna.",
 "accounts":[],"fields":["7281"]}],
"stopped":true,"state":"changed",
"filings":[{"number":3,"year":"2026","start":"2026-01-01","end":"2026-12-31","form":"INK2R",
 "period":"2026P4","fields_of":"2026P4","made_at":"2027-03-01T09:30:00Z","made_local":"2027-03-01 10:30",
 "made_by":"anna","result":"125000.40","rows":[{"code":"7281","amount":150000}],
 "files":[{"name":"INFO.SRU","size":120,"sha256":"ab"},{"name":"BLANKETTER.SRU","size":300,"sha256":"cd"}]}],
"etag":"e"})json"};

TEST (Typst, sets_the_rows_of_a_tax_form)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto renderer {Renderer::make (settings_for (scratch, program))};
    ASSERT_TRUE (renderer) << renderer.error ();
    SET_AND_READ (text, *renderer, scratch,
                  {"sru", framed ("sv", tax_form_rows), 1797615600});
    EXPECT_SAID (text, "Räkenskapsschema INK2R", "Period 2026-01-01 – 2026-12-31",
                 "Beskattningsperiod 2026P4", "Belopp i SEK",
                 "Filer gjorda 2027-03-01 10:30 av anna (nummer 3)", "Fält", "Punkt",
                 "Bokfört", "Lämnas", "hela kronor", "Tillgångar",
                 "7281 2.26 Kassa, bank och redovisningsmedel 150 000,40 150 000",
                 "1930 Företagskonto 150 000,40", "Eget kapital och skulder",
                 "7302 2.28 Fritt eget kapital 125 000,40 125 000",
                 "Årets resultat, inte omfört 125 000,40", "Resultaträkning",
                 "7410 3.1 (+) Nettoomsättning 200 000,40 200 000",
                 "7513 3.7 (−) Övriga externa kostnader 75 000,00 75 000",
                 "7450 3.26 (+) Årets resultat, vinst 125 000,40 125 000", "Att se över",
                 "Hindrar filerna: Konton med belopp saknar redovisningskod.", "1790",
                 "Bokföringen säger något annat än de senaste filerna.");
    /* A field that nothing is in is not in the file, and not here. */
    EXPECT_NOT_SAID (text, "Personalkostnader", "Fält enligt blanketten för",
                     "Inga filer är gjorda");

    SET_AND_READ (short_one, *renderer, scratch,
                  {"sru", framed ("sv", tax_form_rows, R"({"accounts":false})"), 1797615600});
    EXPECT_SAID (short_one, "7281 2.26 Kassa, bank och redovisningsmedel 150 000,40 150 000");
    EXPECT_NOT_SAID (short_one, "1930 Företagskonto", "Årets resultat, inte omfört");
}

TEST (Typst, sets_the_rows_of_a_tax_form_without_files_in_english)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto renderer {Renderer::make (settings_for (scratch, program))};
    ASSERT_TRUE (renderer) << renderer.error ();
    auto rows {with (tax_form_rows, R"("fields_of":"2026P4")", R"("fields_of":"2025P4")")};
    auto from {rows.find (R"("filings":[)")};
    auto to {rows.find (R"("etag")")};
    ASSERT_NE (from, std::string::npos);
    ASSERT_NE (to, std::string::npos);
    rows.replace (from, to - from, R"("filings":[],)");
    SET_AND_READ (text, *renderer, scratch, {"sru", framed ("en", rows), 1797615600});
    EXPECT_SAID (text, "Tax form rows INK2R", "Period of taxation 2026P4",
                 "Fields as in the form for 2025P4", "Amounts in SEK",
                 "No files have been made of the year.", "Field", "Item", "In the books",
                 "Filed", "whole kronor", "Assets", "Equity and liabilities",
                 "Income statement", "Result of the year", "150,000.40 150,000",
                 "The result of the year, not carried 125,000.40", "To look over",
                 "Keeps the files from being made:");
    EXPECT_NOT_SAID (text, "Files made 2027");
}

/* A system documentation of two sections: a text, a heading, a table with
 * a row that is shorter than the others, and the company's own words, one
 * written and one not. */
const std::string system_documentation {R"json({"title":"Systemdokumentation","language":"sv",
"own":"Företagets egna uppgifter",
"company":{"name":"Provbolaget AB","organisation_number":"556677-8899"},
"about":[{"label":"Program","value":"GnuCash SE 5.90"},{"label":"Behandlingsregler","value":"0123456789ab"}],
"sections":[
{"id":"chart","title":"Kontoplan","basis":"BFNAR 2013:2 punkt 9.2 a och 9.3","blocks":[
 {"type":"text","text":"Företagets kontoplan är läst ur kontoplanen BAS 2026."},
 {"type":"heading","text":"Ändringar"},
 {"type":"table","title":"Konton","columns":["Konto","Namn","Kontotyp","Momsruta","SRU-kod","Anmärkning"],
  "rows":[["1930","Företagskonto","Bank","","7281",""],
          ["3001","Försäljning inom Sverige, 25 % moms","Intäkt","05","7410","Hette Försäljning före 2026-01-01"],
          ["5010","Lokalhyra"]]}]},
{"id":"archive","title":"Arkivplan","basis":"","blocks":[
 {"type":"table","title":"","columns":["Räkenskapsinformation","Var"],"rows":[["Underlag","Katalogen för underlag"]]},
 {"type":"note","name":"archive","title":"Var säkerhetskopior och handlingar förvaras",
  "text":"Kopior i kassaskåpet.\nPapper i pärm 3, #1 *inte* Typst.","empty":"Inget är skrivet."},
 {"type":"note","name":"other","title":"Övrigt","text":"","empty":"Företaget har inte lagt till några övriga uppgifter."}]}]})json"};

TEST (Typst, sets_the_system_documentation_as_it_is_now)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto renderer {Renderer::make (settings_for (scratch, program))};
    ASSERT_TRUE (renderer) << renderer.error ();
    SET_AND_READ (text, *renderer, scratch,
                  {"system-documentation", framed ("sv", system_documentation), 1797615600});
    EXPECT_SAID (text, "Systemdokumentation", "Provbolaget AB", "Program GnuCash SE 5.90",
                 "Behandlingsregler 0123456789ab", "Som den är nu", "Kontoplan",
                 "BFNAR 2013:2 punkt 9.2 a och 9.3",
                 "Företagets kontoplan är läst ur kontoplanen BAS 2026.", "Ändringar",
                 "Konto Namn Kontotyp Momsruta SRU-",
                 "1930 Företagskonto Bank 7281", "Hette Försäljning före 2026-01-01",
                 "5010 Lokalhyra", "Arkivplan", "Underlag Katalogen för underlag",
                 "Var säkerhetskopior och handlingar förvaras", "Företagets egna uppgifter",
                 "Kopior i kassaskåpet.", "Papper i pärm 3, #1 *inte* Typst.", "Övrigt",
                 "Företaget har inte lagt till några övriga uppgifter.");
    /* What is said when nothing is written is not said where something is. */
    EXPECT_NOT_SAID (text, "Inget är skrivet.", "Version 1");
}

TEST (Typst, sets_a_version_of_the_system_documentation_that_was_kept)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto renderer {Renderer::make (settings_for (scratch, program))};
    ASSERT_TRUE (renderer) << renderer.error ();
    /* Kept when the company had another name; read in English, which the
     * frame is in and the document is not. */
    auto kept {with (system_documentation, R"("name":"Provbolaget AB")",
                     R"("name":"Gamla Namnet AB")")};
    kept = with (kept, R"("sections":[)",
                 R"("kept":{"number":3,"kept_at":"2026-03-01T09:30:00Z","kept_local":"2026-03-01 10:30",
"kept_by":"anna","reason":"posting","fingerprint":"ab","rules":"0123456789ab","program":"GnuCash SE 5.90","size":1},
"sections":[)");
    SET_AND_READ (text, *renderer, scratch,
                  {"system-documentation", framed ("en", kept), 1797615600});
    EXPECT_SAID (text, "Systemdokumentation", "Gamla Namnet AB",
                 "Version 3, kept 2026-03-01 10:30 by anna", "Kontoplan",
                 "1930 Företagskonto Bank 7281", "Kopior i kassaskåpet.");
    EXPECT_NOT_SAID (text, "As it is now", "Provbolaget AB");
}

TEST (Typst, sets_a_text_in_any_script_and_with_any_character)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto settings {settings_for (scratch, program)};
    auto renderer {Renderer::make (settings)};
    ASSERT_TRUE (renderer) << renderer.error ();
    auto before {names_in (settings.work)};
    /* A face, Chinese, Hebrew and Greek, a bell, a mark of byte order, a
     * character of private use and half a pair: with any one of the last
     * four, or with the first two and no typeface that has them, Typst
     * makes no PDF for the archive at all. */
    auto name {std::string {"Fika \xf0\x9f\x98\x80 \xe6\xbc\xa2\xe5\xad\x97 "
                            "\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d \xce\x95\xce\xbb "} +
               R"(a\u0007b)" + "\xef\xbb\xbf" + "c\xee\x80\x80" + R"(d\ud83de)"};
    SET_AND_READ (text, *renderer, scratch,
                  {"trial-balance", framed ("sv", trial_balance (name)), 1797615600});
    EXPECT_EQ (names_in (settings.work), before);
    /* The characters are in the file as they were written, whatever sign
     * they were drawn with. */
    EXPECT_SAID (text, "Saldobalans", "Fika \xf0\x9f\x98\x80 \xe6\xbc\xa2\xe5\xad\x97",
                 "\xce\x95\xce\xbb", "a\xef\xbf\xbd" "b\xef\xbf\xbd" "c\xef\xbf\xbd" "d\xef\xbf\xbd" "e",
                 "81 249,50");
}

TEST (Typst, makes_the_same_file_of_the_same_request)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto renderer {Renderer::make (settings_for (scratch, program))};
    ASSERT_TRUE (renderer) << renderer.error ();
    auto first {(*renderer)->render ({"statement", balance ("sv"), 1797615600})};
    auto second {(*renderer)->render ({"statement", balance ("sv"), 1797615600})};
    ASSERT_TRUE (first && second);
    EXPECT_EQ (*first, *second);
    auto later {(*renderer)->render ({"statement", balance ("sv"), 1797615601})};
    ASSERT_TRUE (later);
    EXPECT_NE (*first, *later);
}

TEST (Typst, refuses_data_that_is_not_what_the_template_reads)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto settings {settings_for (scratch, program)};
    auto renderer {Renderer::make (settings)};
    ASSERT_TRUE (renderer) << renderer.error ();
    auto before {names_in (settings.work)};
    for (const char* data : {"", "{", "[]", R"({"language":"sv"})"})
    {
        auto made {(*renderer)->render ({"statement", data, 0})};
        ASSERT_FALSE (made) << data;
        EXPECT_EQ (made.error ().trouble, Trouble::Failed);
        EXPECT_FALSE (made.error ().detail.empty ());
    }
    EXPECT_EQ (names_in (settings.work), before);
}

TEST (Typst, makes_several_at_once)
{
    NEEDS_TYPST (program);
    Scratch scratch;
    auto settings {settings_for (scratch, program)};
    auto renderer {Renderer::make (settings)};
    ASSERT_TRUE (renderer) << renderer.error ();
    auto before {names_in (settings.work)};
    std::vector<std::thread> threads;
    std::vector<int> fine (4, 0);
    for (int index = 0; index < 4; ++index)
        threads.emplace_back (
            [&, index]
            {
                auto made {(*renderer)->render (
                    {"statement", balance (index % 2 ? "sv" : "en"), 1797615600})};
                fine[index] = made && made->rfind ("%PDF-", 0) == 0;
            });
    for (auto& thread : threads)
        thread.join ();
    EXPECT_EQ (fine, std::vector<int> (4, 1));
    EXPECT_EQ (names_in (settings.work), before);
}
