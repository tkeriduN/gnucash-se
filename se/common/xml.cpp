// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file xml.cpp
 *  @brief See xml.hpp. The reading itself is libxml2's.
 */

#include "xml.hpp"

#include <libxml/parser.h>
#include <libxml/xmlreader.h>

#include <climits>
#include <mutex>

namespace gcse::xml
{

namespace
{

std::string_view
without_mark (std::string_view bytes)
{
    if (bytes.starts_with ("\xef\xbb\xbf"))
        bytes.remove_prefix (3);
    return bytes;
}

/* UTF-16 and UTF-32 begin with one of these, with or without a byte order
 * mark. Nothing that is read here is written so. */
bool
is_wide (std::string_view bytes)
{
    using namespace std::string_view_literals;
    return bytes.starts_with ("\xff\xfe"sv) || bytes.starts_with ("\xfe\xff"sv) ||
        bytes.starts_with ("\0<"sv) || bytes.starts_with ("<\0"sv) ||
        bytes.starts_with ("\0\0"sv);
}

/* Whether the character set that the declaration names is one that is read.
 * The search for a document type below is over the bytes, and says nothing
 * of a document in a character set where the same text is other bytes. */
bool
in_a_read_character_set (std::string_view bytes)
{
    using namespace std::string_view_literals;
    if (bytes.starts_with ("\xef\xbb\xbf"sv))
        bytes.remove_prefix (3);
    if (!bytes.starts_with ("<?xml"sv))
        return true;
    auto head {bytes.substr (0, bytes.find ("?>"sv))};
    auto at {head.find ("encoding"sv)};
    if (at == std::string_view::npos)
        return true;
    auto from {head.find_first_of ("\"'"sv, at)};
    if (from == std::string_view::npos)
        return false;
    auto to {head.find (head[from], from + 1)};
    if (to == std::string_view::npos)
        return false;
    std::string named {head.substr (from + 1, to - from - 1)};
    for (auto& c : named)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char> (c - 'A' + 'a');
    for (auto known : {"utf-8"sv, "iso-8859-1"sv, "iso-8859-15"sv,
                       "windows-1252"sv, "us-ascii"sv})
        if (named == known)
            return true;
    return false;
}

std::string
of (const xmlChar* text)
{
    return text ? std::string {reinterpret_cast<const char*> (text)}
                : std::string {};
}

std::string_view
trimmed (std::string_view text)
{
    constexpr std::string_view blanks {" \t\r\n"};
    auto first {text.find_first_not_of (blanks)};
    if (first == std::string_view::npos)
        return {};
    auto last {text.find_last_not_of (blanks)};
    return text.substr (first, last - first + 1);
}

} // namespace

struct Reader::Impl
{
    xmlTextReaderPtr reader {nullptr};
    Fault fault {Fault::NOT_XML};
    bool failed {false};
    bool ends_at_once {false};
    std::string name;
    std::string text;
    int depth {0};
};

Reader::Reader (std::string_view bytes) : m {std::make_unique<Impl> ()}
{
    static std::once_flag once;
    std::call_once (once, [] { xmlInitParser (); });

    /* A document begins with "<". One in EBCDIC does not, and the parser
     * would read it. */
    if (is_wide (bytes) || bytes.size () > INT_MAX ||
        !trimmed (without_mark (bytes)).starts_with ('<') ||
        !in_a_read_character_set (bytes))
    {
        m->failed = true;
        return;
    }
    /* A declaration is where external files and entities come from. No
     * document that is read here has a reason to have one, and the search
     * is over the bytes so that nothing of it reaches the parser. */
    if (bytes.find ("<!DOCTYPE") != std::string_view::npos ||
        bytes.find ("<!ENTITY") != std::string_view::npos)
    {
        m->failed = true;
        m->fault = Fault::DECLARATION;
        return;
    }
    m->reader = xmlReaderForMemory (bytes.data (),
                                    static_cast<int> (bytes.size ()), nullptr,
                                    nullptr,
                                    XML_PARSE_NONET | XML_PARSE_NO_XXE |
                                    XML_PARSE_NOERROR | XML_PARSE_NOWARNING);
    if (!m->reader)
        m->failed = true;
}

Reader::~Reader ()
{
    if (m->reader)
        xmlFreeTextReader (m->reader);
}

Reader::Event
Reader::next ()
{
    if (m->failed)
        return Event::FAULT;
    if (m->ends_at_once)
    {
        m->ends_at_once = false;
        return Event::END;
    }
    for (;;)
    {
        int more {xmlTextReaderRead (m->reader)};
        if (more == 0)
            return Event::DONE;
        if (more < 0)
        {
            m->failed = true;
            return Event::FAULT;
        }
        switch (xmlTextReaderNodeType (m->reader))
        {
        case XML_READER_TYPE_ELEMENT:
            m->name = of (xmlTextReaderConstLocalName (m->reader));
            m->depth = xmlTextReaderDepth (m->reader);
            m->ends_at_once = xmlTextReaderIsEmptyElement (m->reader) == 1;
            return Event::START;
        case XML_READER_TYPE_END_ELEMENT:
            m->name = of (xmlTextReaderConstLocalName (m->reader));
            m->depth = xmlTextReaderDepth (m->reader);
            return Event::END;
        case XML_READER_TYPE_TEXT:
        case XML_READER_TYPE_CDATA:
        case XML_READER_TYPE_SIGNIFICANT_WHITESPACE:
        case XML_READER_TYPE_WHITESPACE:
            m->text = of (xmlTextReaderConstValue (m->reader));
            return Event::TEXT;
        case XML_READER_TYPE_DOCUMENT_TYPE:
        case XML_READER_TYPE_ENTITY_REFERENCE:
        case XML_READER_TYPE_ENTITY:
            m->failed = true;
            m->fault = Fault::DECLARATION;
            return Event::FAULT;
        default:
            break;
        }
    }
}

std::string_view
Reader::name () const
{
    return m->name;
}

std::string_view
Reader::text () const
{
    return m->text;
}

std::optional<std::string>
Reader::attribute (const char* name) const
{
    if (m->failed || !m->reader)
        return std::nullopt;
    for (const auto& [key, value] : attributes ())
        if (key == name)
            return value;
    return std::nullopt;
}

std::vector<std::pair<std::string, std::string>>
Reader::attributes () const
{
    std::vector<std::pair<std::string, std::string>> found;
    if (m->failed || !m->reader ||
        xmlTextReaderNodeType (m->reader) != XML_READER_TYPE_ELEMENT)
        return found;
    if (xmlTextReaderMoveToFirstAttribute (m->reader) == 1)
    {
        do
        {
            /* Declarations of namespaces are attributes to the reader. */
            if (xmlTextReaderIsNamespaceDecl (m->reader) != 1)
                found.emplace_back (
                    of (xmlTextReaderConstLocalName (m->reader)),
                    of (xmlTextReaderConstValue (m->reader)));
        }
        while (xmlTextReaderMoveToNextAttribute (m->reader) == 1);
        xmlTextReaderMoveToElement (m->reader);
    }
    return found;
}

int
Reader::depth () const
{
    return m->depth;
}

Fault
Reader::fault () const
{
    return m->fault;
}

const Node*
Node::child (std::string_view wanted) const
{
    for (const auto& node : children)
        if (node.name == wanted)
            return &node;
    return nullptr;
}

const Node*
Node::at (std::initializer_list<std::string_view> path) const
{
    const Node* node {this};
    for (auto step : path)
    {
        node = node->child (step);
        if (!node)
            return nullptr;
    }
    return node;
}

std::string_view
Node::text_at (std::initializer_list<std::string_view> path) const
{
    auto node {at (path)};
    return node ? std::string_view {node->text} : std::string_view {};
}

std::vector<const Node*>
Node::all (std::string_view wanted) const
{
    std::vector<const Node*> found;
    for (const auto& node : children)
        if (node.name == wanted)
            found.push_back (&node);
    return found;
}

std::string_view
Node::attribute (std::string_view wanted) const
{
    for (const auto& [key, value] : attributes)
        if (key == wanted)
            return value;
    return {};
}

namespace
{

/* Fills @a node, whose start has been read, to its end. */
std::optional<Fault>
fill (Reader& reader, Node& node, const Limits& limits, size_t& count,
      int depth)
{
    for (;;)
        switch (reader.next ())
        {
        case Reader::Event::START:
        {
            if (++count > limits.most_nodes || depth + 1 > limits.most_depth)
                return Fault::TOO_LARGE;
            Node child;
            child.name = std::string {reader.name ()};
            child.attributes = reader.attributes ();
            if (auto fault {fill (reader, child, limits, count, depth + 1)})
                return fault;
            node.children.push_back (std::move (child));
            break;
        }
        case Reader::Event::TEXT:
            node.text += reader.text ();
            break;
        case Reader::Event::END:
            node.text = std::string {trimmed (node.text)};
            return std::nullopt;
        case Reader::Event::DONE:
            return Fault::NOT_XML;
        case Reader::Event::FAULT:
            return reader.fault ();
        }
}

} // namespace

std::expected<Node, Fault>
parse (std::string_view bytes, const Limits& limits)
{
    Reader reader {bytes};
    for (;;)
        switch (reader.next ())
        {
        case Reader::Event::START:
        {
            Node root;
            root.name = std::string {reader.name ()};
            root.attributes = reader.attributes ();
            size_t count {1};
            if (auto fault {fill (reader, root, limits, count, 1)})
                return std::unexpected (*fault);
            /* What follows the root has to be well-formed too. */
            for (;;)
            {
                auto event {reader.next ()};
                if (event == Reader::Event::DONE)
                    return root;
                if (event == Reader::Event::FAULT)
                    return std::unexpected (reader.fault ());
            }
        }
        case Reader::Event::FAULT:
            return std::unexpected (reader.fault ());
        case Reader::Event::DONE:
            return std::unexpected (Fault::NOT_XML);
        default:
            break;
        }
}

bool
is_xml (std::string_view bytes)
{
    bytes = without_mark (bytes);
    auto first {bytes.find_first_not_of (" \t\r\n")};
    if (first == std::string_view::npos || bytes[first] != '<' ||
        first + 1 >= bytes.size ())
        return false;
    auto next {bytes[first + 1]};
    return next == '?' || next == '!' ||
        (next >= 'a' && next <= 'z') || (next >= 'A' && next <= 'Z') ||
        next == '_';
}

} // namespace gcse::xml
