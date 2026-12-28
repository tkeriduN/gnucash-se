// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file xml.hpp
 *  @brief Reads XML that somebody else wrote: a bank's statement, the parts
 *  of an Excel workbook. Names are without their prefixes and namespaces
 *  are not compared, since the files of the banks do not agree on them. A
 *  document with a document type declaration is refused, so that nothing
 *  is fetched and no entity is unfolded, and there are limits on how much is
 *  read. Design: docs/design/17-bank-import.md.
 */

#ifndef GCSE_XML_HPP
#define GCSE_XML_HPP

#include <expected>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gcse::xml
{

enum class Fault
{
    NOT_XML,      ///< Not well-formed, or in a character set that is not read.
    DECLARATION,  ///< It has a document type declaration.
    TOO_LARGE,    ///< More elements, or deeper, than the limit.
};

/** Reads a document piece by piece, for one that is too large to hold as a
 *  whole. The bytes have to stay where they are while it is read. */
class Reader
{
public:
    enum class Event
    {
        START,  ///< An element begins; one without content ends at once too.
        END,    ///< An element ends.
        TEXT,   ///< Text, also what is in a CDATA section.
        DONE,   ///< The document is at its end.
        FAULT,  ///< See fault(); nothing more is read.
    };

    explicit Reader (std::string_view bytes);
    ~Reader ();
    Reader (const Reader&) = delete;
    Reader& operator= (const Reader&) = delete;

    Event next ();
    /** The name of the element that begins or ends, without prefix. */
    std::string_view name () const;
    /** For Event::TEXT. */
    std::string_view text () const;
    /** An attribute of the element that begins, by its name without
     *  prefix. */
    std::optional<std::string> attribute (const char* name) const;
    /** All attributes of the element that begins, names without prefix. */
    std::vector<std::pair<std::string, std::string>> attributes () const;
    /** How many elements the one that begins or ends is inside. */
    int depth () const;
    Fault fault () const;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

/** An element with what is in it. */
struct Node
{
    std::string name;
    /** The text directly in the element, without what surrounds it of
     *  blanks. */
    std::string text;
    std::vector<std::pair<std::string, std::string>> attributes;
    std::vector<Node> children;

    /** The first child of that name. */
    const Node* child (std::string_view name) const;
    /** The element at the end of a path of first children. */
    const Node* at (std::initializer_list<std::string_view> path) const;
    /** Its text; empty if there is no such element. */
    std::string_view text_at (std::initializer_list<std::string_view> path) const;
    /** All children of that name, in their order. */
    std::vector<const Node*> all (std::string_view name) const;
    std::string_view attribute (std::string_view name) const;
};

struct Limits
{
    size_t most_nodes {400000};
    int most_depth {64};
};

/** The root element of a document, with everything in it. */
std::expected<Node, Fault> parse (std::string_view bytes,
                                  const Limits& limits = {});

/** Whether the bytes begin as an XML document does. */
bool is_xml (std::string_view bytes);

} // namespace gcse::xml

#endif // GCSE_XML_HPP
