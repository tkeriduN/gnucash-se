// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/* What reads the files of other programs: zip archives and XML. The files
 * are made here. Design: docs/design/17-bank-import.md. */

#include <gtest/gtest.h>

#include <xml.hpp>
#include <zip.hpp>

#include "zip-maker.hpp"

#include <string>

using namespace gcse;
using namespace std::string_literals;
using gcse::test::make_zip;

TEST (Zip, gives_back_what_was_put_in)
{
    std::string long_text;
    for (int i = 0; i < 5000; ++i)
        long_text += "rad " + std::to_string (i) + "\n";
    auto archive {make_zip ({{"a.txt", "hej", false},
                             {"dir/b.xml", long_text, true},
                             {"empty", "", true}})};
    ASSERT_TRUE (zip::is_zip (archive));
    auto entries {zip::entries (archive)};
    ASSERT_TRUE (entries.has_value ());
    ASSERT_EQ (entries->size (), 3u);
    EXPECT_EQ ((*entries)[0].name, "a.txt");
    EXPECT_EQ ((*entries)[1].name, "dir/b.xml");
    EXPECT_EQ ((*entries)[1].size, long_text.size ());
    EXPECT_LT ((*entries)[1].packed, long_text.size ());
    EXPECT_EQ (zip::unpack (archive, (*entries)[0]).value (), "hej");
    EXPECT_EQ (zip::unpack (archive, (*entries)[1]).value (), long_text);
    EXPECT_EQ (zip::unpack (archive, (*entries)[2]).value (), "");
}

TEST (Zip, what_is_not_an_archive_is_said_to_be_none)
{
    EXPECT_FALSE (zip::is_zip (""));
    EXPECT_FALSE (zip::is_zip ("Datum;Text;Belopp\n"));
    EXPECT_EQ (zip::entries ("").error (), zip::Fault::NOT_A_ZIP);
    EXPECT_EQ (zip::entries (std::string (100, 'x')).error (),
               zip::Fault::NOT_A_ZIP);
    /* Cut short: the directory is gone. */
    auto archive {make_zip ({{"a.txt", "hej hej hej", true}})};
    EXPECT_EQ (zip::entries (archive.substr (0, archive.size () - 5)).error (),
               zip::Fault::NOT_A_ZIP);
}

TEST (Zip, sizes_are_not_believed)
{
    std::string content (100000, 'a');
    auto archive {make_zip ({{"big", content, true}})};
    auto entries {zip::entries (archive).value ()};

    /* More than the caller lets through. */
    EXPECT_EQ (zip::unpack (archive, entries[0], {.most_unpacked = 1000})
                   .error (),
               zip::Fault::TOO_LARGE);
    EXPECT_EQ (zip::entries (archive, {.most_entries = 0}).error (),
               zip::Fault::TOO_MANY);

    /* An archive that says an entry is smaller than what is in it: the
     * stream has more, and nothing is given. */
    auto less {entries[0]};
    less.size = 10;
    EXPECT_EQ (zip::unpack (archive, less).error (), zip::Fault::DAMAGED);
    /* And one that says it is larger. */
    auto more {entries[0]};
    more.size = 200000;
    EXPECT_EQ (zip::unpack (archive, more).error (), zip::Fault::DAMAGED);
    /* A header that is outside the archive. */
    auto outside {entries[0]};
    outside.header = archive.size ();
    EXPECT_EQ (zip::unpack (archive, outside).error (), zip::Fault::DAMAGED);
    auto beyond {entries[0]};
    beyond.packed = archive.size ();
    EXPECT_EQ (zip::unpack (archive, beyond).error (), zip::Fault::DAMAGED);

    /* A byte of the content changed: the checksum says so. */
    auto stored {make_zip ({{"plain", "ett två tre", false}})};
    auto at {stored.find ("ett")};
    ASSERT_NE (at, std::string::npos);
    stored[at] = 'E';
    auto changed {zip::entries (stored).value ()};
    EXPECT_EQ (zip::unpack (stored, changed[0]).error (), zip::Fault::DAMAGED);
}

TEST (Zip, what_is_not_read_is_refused)
{
    auto archive {make_zip ({{"a", "hemligt", true}})};
    auto entries {zip::entries (archive).value ()};
    auto encrypted {entries[0]};
    encrypted.encrypted = true;
    EXPECT_EQ (zip::unpack (archive, encrypted).error (),
               zip::Fault::UNSUPPORTED);
    auto other {entries[0]};
    other.method = 12; /* bzip2 */
    EXPECT_EQ (zip::unpack (archive, other).error (), zip::Fault::UNSUPPORTED);

    /* A directory that says there are 0xffff entries is zip64. */
    auto many {archive};
    auto end {many.rfind ("PK\x05\x06")};
    ASSERT_NE (end, std::string::npos);
    many[end + 8] = many[end + 9] = many[end + 10] = many[end + 11] = '\xff';
    EXPECT_EQ (zip::entries (many).error (), zip::Fault::UNSUPPORTED);

    /* A directory that points outside the archive. */
    auto wrong {archive};
    wrong[end + 16] = wrong[end + 17] = wrong[end + 18] = '\x7f';
    EXPECT_EQ (zip::entries (wrong).error (), zip::Fault::DAMAGED);
}

TEST (Xml, a_document_is_a_tree_of_elements)
{
    auto root {xml::parse (
        "\xef\xbb\xbf<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<Document xmlns=\"urn:iso:std:iso:20022:tech:xsd:camt.053.001.02\""
        " xmlns:x=\"urn:x\">\n"
        "  <Stmt>\n    <Id> 1 </Id>\n"
        "    <Bal><Amt Ccy=\"SEK\">10.50</Amt></Bal>\n"
        "    <Bal><Amt Ccy=\"SEK\">20.00</Amt><x:Note x:kind=\"k\"/></Bal>\n"
        "    <Txt>R\xc3\xa4nta &amp; avgift<![CDATA[ <1> ]]></Txt>\n"
        "  </Stmt>\n</Document>\n")};
    ASSERT_TRUE (root.has_value ());
    EXPECT_EQ (root->name, "Document");
    EXPECT_EQ (root->text_at ({"Stmt", "Id"}), "1");
    auto statement {root->child ("Stmt")};
    ASSERT_NE (statement, nullptr);
    auto balances {statement->all ("Bal")};
    ASSERT_EQ (balances.size (), 2u);
    EXPECT_EQ (balances[1]->text_at ({"Amt"}), "20.00");
    EXPECT_EQ (balances[1]->child ("Amt")->attribute ("Ccy"), "SEK");
    /* Names are without prefix, of elements and of attributes. */
    ASSERT_NE (balances[1]->child ("Note"), nullptr);
    EXPECT_EQ (balances[1]->child ("Note")->attribute ("kind"), "k");
    EXPECT_EQ (statement->text_at ({"Txt"}), "R\xc3\xa4nta & avgift <1>");
    EXPECT_EQ (root->text_at ({"Stmt", "Missing", "Id"}), "");
    EXPECT_EQ (root->at ({"Stmt", "Missing"}), nullptr);
    /* The declarations of namespaces are no attributes. */
    EXPECT_TRUE (root->attributes.empty ());
}

TEST (Xml, what_is_not_well_formed_is_refused)
{
    EXPECT_EQ (xml::parse ("").error (), xml::Fault::NOT_XML);
    EXPECT_EQ (xml::parse ("Datum;Text;Belopp").error (), xml::Fault::NOT_XML);
    /* "<?xml" in EBCDIC. */
    EXPECT_EQ (xml::parse ("\x4c\x6f\xa7\x94\x93").error (), xml::Fault::NOT_XML);
    EXPECT_EQ (xml::parse ("<a><b></a>").error (), xml::Fault::NOT_XML);
    EXPECT_EQ (xml::parse ("<a>text").error (), xml::Fault::NOT_XML);
    EXPECT_EQ (xml::parse ("<a/><b/>").error (), xml::Fault::NOT_XML);
    /* UTF-16 is not read. */
    EXPECT_EQ (xml::parse ("\xff\xfe<\0a\0/\0>\0"s).error (),
               xml::Fault::NOT_XML);
    EXPECT_TRUE (xml::is_xml ("  <?xml version=\"1.0\"?><a/>"));
    EXPECT_TRUE (xml::is_xml ("\xef\xbb\xbf<Document/>"));
    EXPECT_FALSE (xml::is_xml ("Datum;Text"));
    EXPECT_FALSE (xml::is_xml ("< 3"));
    EXPECT_FALSE (xml::is_xml (""));
}

TEST (Xml, a_declaration_is_refused_before_anything_is_fetched_or_unfolded)
{
    /* A file of the machine, and a text that grows. */
    EXPECT_EQ (xml::parse ("<?xml version=\"1.0\"?>\n"
                           "<!DOCTYPE a [<!ENTITY x SYSTEM \"file:///etc/passwd\">]>"
                           "<a>&x;</a>")
                   .error (),
               xml::Fault::DECLARATION);
    EXPECT_EQ (xml::parse ("<!DOCTYPE a [<!ENTITY a \"aaaaaaaaaa\">"
                           "<!ENTITY b \"&a;&a;&a;&a;&a;&a;&a;&a;&a;&a;\">]>"
                           "<a>&b;</a>")
                   .error (),
               xml::Fault::DECLARATION);
    EXPECT_EQ (xml::parse ("<!DOCTYPE a SYSTEM \"http://127.0.0.1/a.dtd\"><a/>")
                   .error (),
               xml::Fault::DECLARATION);
    /* An entity that nobody declared is not well-formed. */
    EXPECT_EQ (xml::parse ("<a>&x;</a>").error (), xml::Fault::NOT_XML);
}

TEST (Xml, a_character_set_where_a_declaration_would_not_be_found_is_refused)
{
    for (auto named : {"UTF-8", "utf-8", "ISO-8859-1", "windows-1252"})
        EXPECT_TRUE (xml::parse ("<?xml version=\"1.0\" encoding=\"" +
                                 std::string {named} + "\"?><a/>")
                         .has_value ()) << named;
    EXPECT_TRUE (xml::parse ("\xef\xbb\xbf<?xml version='1.0'?><a/>").has_value ());
    EXPECT_EQ (xml::parse ("<?xml version=\"1.0\" encoding=\"UTF-7\"?>"
                           "+ADwAIQ-DOCTYPE a+AD4-<a/>")
                   .error (),
               xml::Fault::NOT_XML);
    EXPECT_EQ (xml::parse ("<?xml version='1.0' encoding='IBM037'?><a/>").error (),
               xml::Fault::NOT_XML);
}

TEST (Xml, there_are_limits_to_how_much_is_read)
{
    std::string wide {"<a>"};
    for (int i = 0; i < 1000; ++i)
        wide += "<b/>";
    wide += "</a>";
    EXPECT_TRUE (xml::parse (wide).has_value ());
    EXPECT_EQ (xml::parse (wide, {.most_nodes = 500}).error (),
               xml::Fault::TOO_LARGE);

    std::string deep;
    for (int i = 0; i < 100; ++i)
        deep += "<a>";
    for (int i = 0; i < 100; ++i)
        deep += "</a>";
    EXPECT_EQ (xml::parse (deep).error (), xml::Fault::TOO_LARGE);
    EXPECT_TRUE (xml::parse (deep, {.most_depth = 200}).has_value ());
}

TEST (Xml, a_large_document_is_read_piece_by_piece)
{
    std::string sheet {"<sheetData>"};
    for (int i = 1; i <= 3; ++i)
        sheet += "<row r=\"" + std::to_string (i) + "\"><c r=\"A" +
            std::to_string (i) + "\" t=\"s\"><v>" + std::to_string (i) +
            "</v></c><c r=\"B" + std::to_string (i) + "\"/></row>";
    sheet += "</sheetData>";
    xml::Reader reader {sheet};
    std::string seen;
    for (;;)
    {
        auto event {reader.next ()};
        if (event == xml::Reader::Event::DONE)
            break;
        ASSERT_NE (event, xml::Reader::Event::FAULT);
        if (event == xml::Reader::Event::START)
        {
            seen += "<" + std::string {reader.name ()};
            if (auto r {reader.attribute ("r")})
                seen += " " + *r;
            if (auto t {reader.attribute ("t")})
                seen += " " + *t;
            seen += ">";
        }
        else if (event == xml::Reader::Event::END)
            seen += "</" + std::string {reader.name ()} + ">";
        else
            seen += std::string {reader.text ()};
    }
    EXPECT_EQ (seen,
               "<sheetData><row 1><c A1 s><v>1</v></c><c B1></c></row>"
               "<row 2><c A2 s><v>2</v></c><c B2></c></row>"
               "<row 3><c A3 s><v>3</v></c><c B3></c></row></sheetData>");
}
