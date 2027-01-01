// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2027 Isak Adamssvärd

/** @file test-gcse-system-documentation.cpp
 *  @brief The versions of the system documentation that are kept, and the
 *  company's own words in it, in books.
 *
 *  What the document says is put together by the book host; here it is
 *  text that is kept as it was given.
 *
 *  Design: docs/design/25-system-documentation.md.
 */

#include "core-fixture.hpp"

using namespace std::string_literals;

namespace
{

class SystemDocumentationTest : public CoreTest
{
protected:
    /* A document of @a words, as the book host would give it. */
    static NewSystemDocumentation document (const std::string& words,
                                            const std::string& reason = "request")
    {
        auto content {"{\"title\":\"" + words + "\"}"};
        return {content, sha256_hex (content), "0123456789ab", "GnuCash SE 9.99 of the test",
                reason};
    }

    /* How many events of the history say @a words. */
    size_t said (const std::string& words)
    {
        size_t count {0};
        for (const auto& event : m_company->history (1000)->items)
            count += event.text.find (words) != std::string::npos;
        return count;
    }

    std::vector<std::string> issues ()
    {
        std::vector<std::string> codes;
        auto found {m_company->verify ()};
        EXPECT_TRUE (found.has_value ());
        if (found)
            for (const auto& issue : *found)
                codes.push_back (issue.code);
        return codes;
    }
};

TEST_P (SystemDocumentationTest, VersionsAreKeptAsTheyWereGiven)
{
    EXPECT_TRUE (m_company->system_documentation_versions ()->empty ());
    EXPECT_EQ (code (m_company->system_documentation_version (1)),
               "system-documentation.not-found");

    auto first {document ("Första")};
    auto kept {m_company->keep_system_documentation (first)};
    ASSERT_TRUE (kept.has_value ()) << kept.error ().code;
    EXPECT_EQ (kept->number, 1);
    EXPECT_EQ (kept->kept_by, "anna");
    EXPECT_EQ (kept->reason, "request");
    EXPECT_EQ (kept->fingerprint, first.fingerprint);
    EXPECT_EQ (kept->rules, "0123456789ab");
    EXPECT_EQ (kept->program, "GnuCash SE 9.99 of the test");
    EXPECT_EQ (kept->size, static_cast<int64_t> (first.content.size ()));
    EXPECT_GT (kept->kept_at.seconds, 0);
    /* The history says which version, by what program, and its checksum. */
    EXPECT_EQ (said (first.fingerprint), 1U);
    EXPECT_EQ (said ("GnuCash SE 9.99 of the test"), 1U);

    /* What says the same as the last one is not kept again. */
    EXPECT_EQ (code (m_company->keep_system_documentation (first)),
               "system-documentation.unchanged");
    EXPECT_EQ (code (m_company->keep_system_documentation (document ("Första", "posting"))),
               "system-documentation.unchanged");

    auto second {m_company->keep_system_documentation (document ("Andra", "year-closed"))};
    ASSERT_TRUE (second.has_value ()) << second.error ().code;
    EXPECT_EQ (second->number, 2);
    EXPECT_EQ (second->reason, "year-closed");
    /* What an earlier version said can be said again. */
    auto third {m_company->keep_system_documentation (document ("Första", "posting"))};
    ASSERT_TRUE (third.has_value ()) << third.error ().code;
    EXPECT_EQ (third->number, 3);
    EXPECT_EQ (third->reason, "posting");

    /* After the books have been closed and opened, they are as they were. */
    reopen ();
    auto versions {m_company->system_documentation_versions ()};
    ASSERT_TRUE (versions.has_value ());
    ASSERT_EQ (versions->size (), 3U);
    EXPECT_EQ ((*versions)[0].number, 1);
    EXPECT_EQ ((*versions)[0].fingerprint, first.fingerprint);
    EXPECT_EQ ((*versions)[0].kept_at.seconds, kept->kept_at.seconds);
    EXPECT_EQ ((*versions)[1].reason, "year-closed");
    EXPECT_EQ ((*versions)[2].number, 3);
    auto read {m_company->system_documentation_version (1)};
    ASSERT_TRUE (read.has_value ()) << read.error ().code;
    EXPECT_EQ (read->content, first.content);
    EXPECT_EQ (read->version.number, 1);
    EXPECT_EQ (read->version.kept_by, "anna");
    EXPECT_EQ (m_company->system_documentation_version (2)->content,
               "{\"title\":\"Andra\"}");
    for (int64_t none : {0, -1, 4})
        EXPECT_EQ (code (m_company->system_documentation_version (none)),
                   "system-documentation.not-found") << none;
    EXPECT_EQ (issues (), std::vector<std::string> {});
}

TEST_P (SystemDocumentationTest, WhatIsNoDocumentIsNotKept)
{
    auto good {document ("Prov")};
    for (auto wrong : {&NewSystemDocumentation::content,
                       &NewSystemDocumentation::fingerprint,
                       &NewSystemDocumentation::rules,
                       &NewSystemDocumentation::program})
    {
        auto one {good};
        one.*wrong = "";
        EXPECT_EQ (code (m_company->keep_system_documentation (one)), "request.invalid");
    }
    auto one {good};
    one.fingerprint = std::string (64, 'G');
    EXPECT_EQ (code (m_company->keep_system_documentation (one)), "request.invalid");
    one = good;
    one.fingerprint.pop_back ();
    EXPECT_EQ (code (m_company->keep_system_documentation (one)), "request.invalid");
    one = good;
    one.rules = std::string (41, 'a');
    EXPECT_EQ (code (m_company->keep_system_documentation (one)), "request.invalid");
    one = good;
    one.program = std::string (81, 'a');
    EXPECT_EQ (code (m_company->keep_system_documentation (one)), "request.invalid");
    one = good;
    one.reason = "first-posting";
    auto refused {m_company->keep_system_documentation (one)};
    EXPECT_EQ (code (refused), "request.invalid");
    EXPECT_EQ (refused.error ().field, "reason");
    one = good;
    one.content = std::string (Company::largest_system_documentation + 1, 'a');
    EXPECT_EQ (code (m_company->keep_system_documentation (one)),
               "system-documentation.too-large");
    EXPECT_TRUE (m_company->system_documentation_versions ()->empty ());
    EXPECT_EQ (said ("System documentation") + said ("Systemdokumentation"), 0U);

    /* As large as it can be. */
    one = good;
    one.content = std::string (Company::largest_system_documentation, 'a');
    one.fingerprint = sha256_hex (one.content);
    auto kept {m_company->keep_system_documentation (one)};
    ASSERT_TRUE (kept.has_value ()) << kept.error ().code;
    EXPECT_EQ (kept->size, static_cast<int64_t> (Company::largest_system_documentation));
    reopen ();
    EXPECT_EQ (m_company->system_documentation_version (1)->content.size (),
               Company::largest_system_documentation);
}

TEST_P (SystemDocumentationTest, TheCompanyWritesItsOwnWords)
{
    auto none {m_company->system_documentation_notes ()};
    ASSERT_TRUE (none.has_value ());
    EXPECT_EQ (none->bookkeeping + none->archive + none->other_systems + none->other, "");
    EXPECT_FALSE (none->etag.empty ());

    SystemDocumentationNotes words;
    words.bookkeeping = "Anna bokför varje vecka.";
    words.archive = "Kopior i kassaskåpet.\nPapper i pärm 3.";
    EXPECT_EQ (code (m_company->set_system_documentation_notes (words, "stale")),
               "conflict");
    auto written {m_company->set_system_documentation_notes (words, none->etag)};
    ASSERT_TRUE (written.has_value ()) << written.error ().code;
    EXPECT_EQ (written->bookkeeping, words.bookkeeping);
    EXPECT_EQ (written->archive, words.archive);
    EXPECT_EQ (written->other, "");
    EXPECT_NE (written->etag, none->etag);
    /* The history says which of them were changed, and not what they say. */
    EXPECT_EQ (said ("bookkeeping, archive"), 1U);
    EXPECT_EQ (said ("kassaskåpet"), 0U);
    /* What was looked at before is not what is there now. */
    EXPECT_EQ (code (m_company->set_system_documentation_notes (words, none->etag)),
               "conflict");

    /* Four thousand characters, counted as characters; and lines, but
     * nothing else that is not seen. */
    auto longest {words};
    longest.other = "";
    for (int i = 0; i < 4000; ++i)
        longest.other += "å";
    auto held {m_company->set_system_documentation_notes (longest, written->etag)};
    ASSERT_TRUE (held.has_value ()) << held.error ().code;
    auto too_long {longest};
    too_long.other += "a";
    auto refused {m_company->set_system_documentation_notes (too_long, held->etag)};
    EXPECT_EQ (code (refused), "system-documentation.note-too-long");
    EXPECT_EQ (refused.error ().field, "other");
    for (const char* unseen : {"a\tb", "a\rb", "a\x07" "b", "a\x1b[31mb", "a\x7f" "b",
                               "a\xff" "b"})
    {
        auto one {words};
        one.other_systems = unseen;
        auto no {m_company->set_system_documentation_notes (one, held->etag)};
        EXPECT_EQ (code (no), "system-documentation.note-invalid") << unseen;
        EXPECT_EQ (no.error ().field, "other_systems");
    }
    /* One that is empty is taken away; and they are there afterwards. */
    auto fewer {words};
    fewer.bookkeeping = "";
    auto changed {m_company->set_system_documentation_notes (fewer, held->etag)};
    ASSERT_TRUE (changed.has_value ()) << changed.error ().code;
    reopen ();
    auto read {m_company->system_documentation_notes ()};
    ASSERT_TRUE (read.has_value ());
    EXPECT_EQ (read->bookkeeping, "");
    EXPECT_EQ (read->archive, words.archive);
    EXPECT_EQ (read->other, "");
    EXPECT_EQ (read->etag, changed->etag);
    /* Nothing changed is nothing done. */
    auto events {m_company->history (1000)->items.size ()};
    auto same {m_company->set_system_documentation_notes (fewer, read->etag)};
    ASSERT_TRUE (same.has_value ()) << same.error ().code;
    EXPECT_EQ (same->etag, read->etag);
    EXPECT_EQ (m_company->history (1000)->items.size (), events);
    EXPECT_EQ (issues (), std::vector<std::string> {});
}

INSTANTIATE_TEST_SUITE_P (Storage, SystemDocumentationTest,
                          ::testing::ValuesIn (storages ()));

} // namespace
