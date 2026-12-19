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
