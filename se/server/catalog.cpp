// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "catalog.hpp"

#include <boost/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace json = boost::json;

namespace gcse::http
{

std::string
in_language (const Texts& texts, const std::string& language)
{
    if (auto found {texts.find (language)}; found != texts.end ())
        return found->second;
    return texts.empty () ? "" : texts.begin ()->second;
}

namespace
{

/* The texts of a field: {"sv": "...", "en": "..."}. */
std::expected<Texts, std::string>
texts_of (const json::object& object, const char* key, bool required)
{
    Texts texts;
    auto found {object.if_contains (key)};
    if (!found)
    {
        if (required)
            return std::unexpected (std::string {"\""} + key + "\" is missing");
        return texts;
    }
    if (!found->is_object ())
        return std::unexpected (std::string {"\""} + key +
                                "\" is not texts by language");
    for (const auto& [language, text] : found->as_object ())
    {
        if (!text.is_string ())
            return std::unexpected (std::string {"\""} + key + "\" has a text "
                                    "that is not a text");
        texts[std::string {language}] = std::string {text.as_string ()};
    }
    if (required && texts.empty ())
        return std::unexpected (std::string {"\""} + key + "\" is empty");
    return texts;
}

std::string
text_of (const json::object& object, const char* key)
{
    auto found {object.if_contains (key)};
    return found && found->is_string () ? std::string {found->as_string ()}
                                        : std::string {};
}

/* One part of a layout, and what is under it. */
std::expected<gcse::LayoutNode, std::string>
read_node (const json::value& value)
{
    if (!value.is_object ())
        return std::unexpected ("a part of the layout is not an object");
    const auto& object {value.as_object ()};
    gcse::LayoutNode node;
    for (const auto& [key, unused] : object)
        if (key != "id" && key != "title" && key != "sign" && key != "children" &&
            key != "accounts" && key != "types" && key != "headings" &&
            key != "total" && key != "computed" && key != "rest")
            return std::unexpected ("\"" + std::string {key} + "\" is not "
                                    "something a layout has");
    node.id = text_of (object, "id");
    if (object.contains ("total"))
    {
        node.kind = "total";
        node.id = text_of (object, "total");
    }
    else if (object.contains ("rest"))
        node.kind = "rest";
    else if (object.contains ("computed"))
    {
        if (text_of (object, "computed") != "result")
            return std::unexpected (node.id + ": only \"result\" is computed");
        node.kind = "result";
    }
    else if (object.contains ("children"))
        node.kind = "group";
    else
        node.kind = "accounts";
    auto title {texts_of (object, "title", true)};
    if (!title)
        return std::unexpected (node.id + ": " + title.error ());
    node.title = std::move (*title);
    auto sign {text_of (object, "sign")};
    if (!sign.empty () && sign != "debit" && sign != "credit")
        return std::unexpected (node.id + ": \"sign\" is debit or credit");
    node.credit = sign == "credit";
    auto headings {text_of (object, "headings")};
    if (!headings.empty () && headings != "chart")
        return std::unexpected (node.id + ": \"headings\" is \"chart\" or "
                                "not there");
    node.chart_headings = headings == "chart";
    for (auto [key, into] : {std::pair {"accounts", &node.ranges},
                             std::pair {"types", &node.types}})
        if (auto list {object.if_contains (key)})
        {
            if (!list->is_array ())
                return std::unexpected (node.id + ": \"" + key + "\" is a list");
            for (const auto& one : list->as_array ())
            {
                if (!one.is_string ())
                    return std::unexpected (node.id + ": \"" + key + "\" is a "
                                            "list of texts");
                into->emplace_back (one.as_string ());
            }
        }
    if (auto children {object.if_contains ("children")})
    {
        if (!children->is_array ())
            return std::unexpected (node.id + ": \"children\" is a list");
        for (const auto& child : children->as_array ())
        {
            auto read {read_node (child)};
            if (!read)
                return read;
            node.children.push_back (std::move (*read));
        }
    }
    return node;
}

std::expected<LayoutEntry, std::string>
read_layout (const std::string& path)
{
    std::ifstream in {path};
    std::stringstream content;
    content << in.rdbuf ();
    std::error_code failure;
    auto document = json::parse (content.str (), failure);
    if (!in || failure || !document.is_object ())
        return std::unexpected ("not a JSON object");
    const auto& object {document.as_object ()};
    LayoutEntry entry;
    entry.layout.id = text_of (object, "id");
    auto title {texts_of (object, "title", true)};
    if (!title)
        return std::unexpected (title.error ());
    entry.title = std::move (*title);
    for (auto [key, into] : {std::pair {"balance", &entry.layout.balance},
                             std::pair {"result", &entry.layout.result}})
    {
        auto list {object.if_contains (key)};
        if (!list || !list->is_array ())
            return std::unexpected (std::string {"\""} + key + "\" is missing");
        for (const auto& value : list->as_array ())
        {
            auto node {read_node (value)};
            if (!node)
                return std::unexpected (node.error ());
            into->push_back (std::move (*node));
        }
    }
    if (auto checked {gcse::check_layout (entry.layout)}; !checked)
        return std::unexpected (checked.error ().message);
    return entry;
}

} // namespace

std::expected<std::shared_ptr<const Catalog>, std::string>
Catalog::load (const std::string& directory)
{
    auto catalog {std::make_shared<Catalog> ()};
    /* The charts of accounts to start from; there may be none. */
    auto read_charts {[&] () -> std::expected<void, std::string> {
        auto path {directory + "/charts.json"};
        std::ifstream in {path};
        if (!in)
            return {};
        std::stringstream content;
        content << in.rdbuf ();
        std::error_code failure;
        auto document = json::parse (content.str (), failure);
        auto wrong {[&path] (const std::string& what)
                    { return std::unexpected (path + ": " + what); }};
        if (failure || !document.is_object ())
            return wrong ("not a JSON object");
        auto charts {document.as_object ().if_contains ("charts")};
        if (!charts || !charts->is_array ())
            return wrong ("\"charts\" is missing");
        for (const auto& entry : charts->as_array ())
        {
            if (!entry.is_object ())
                return wrong ("a chart is not an object");
            const auto& object {entry.as_object ()};
            ChartTemplate chart;
            chart.source.id = text_of (object, "id");
            chart.source.file = text_of (object, "file");
            chart.source.report_layout = text_of (object, "report_layout");
            bool plain {!chart.source.id.empty () && chart.source.id.size () <= 40 &&
                        std::all_of (chart.source.id.begin (), chart.source.id.end (),
                                     [] (unsigned char c)
                                     {
                                         return (c >= 'a' && c <= 'z') ||
                                             (c >= '0' && c <= '9') || c == '-';
                                     })};
            if (!plain)
                return wrong ("the id of a chart is small letters, digits and "
                              "hyphens");
            if (chart.source.file.empty ())
                return wrong (chart.source.id + ": \"file\" is missing");
            if (catalog->chart (chart.source.id))
                return wrong (chart.source.id + ": there twice");
            auto title {texts_of (object, "title", true)};
            if (!title)
                return wrong (chart.source.id + ": " + title.error ());
            chart.title = std::move (*title);
            auto description {texts_of (object, "description", false)};
            if (!description)
                return wrong (chart.source.id + ": " + description.error ());
            chart.description = std::move (*description);
            catalog->m_charts.push_back (std::move (chart));
        }
        return {};
    }};
    if (auto charts {read_charts ()}; !charts)
        return std::unexpected (charts.error ());

    /* The layouts of the reports: every file in report-layouts. */
    std::error_code none;
    std::vector<std::filesystem::path> files;
    for (const auto& entry :
         std::filesystem::directory_iterator (directory + "/report-layouts", none))
        if (entry.path ().extension () == ".json")
            files.push_back (entry.path ());
    std::sort (files.begin (), files.end ());
    for (const auto& file : files)
    {
        auto entry {read_layout (file.string ())};
        if (!entry)
            return std::unexpected (file.string () + ": " + entry.error ());
        if (entry->layout.id != file.stem ().string ())
            return std::unexpected (file.string () + ": the id is not the "
                                    "name of the file");
        catalog->m_layouts.push_back (std::move (*entry));
    }
    return catalog;
}

const LayoutEntry*
Catalog::layout (const std::string& id) const
{
    for (const auto& entry : m_layouts)
        if (entry.layout.id == id)
            return &entry;
    return nullptr;
}

const LayoutEntry*
Catalog::layout_or_default (const std::string& id) const
{
    if (auto asked {layout (id)})
        return asked;
    if (auto usual {layout (default_layout)})
        return usual;
    return m_layouts.empty () ? nullptr : &m_layouts.front ();
}

const ChartTemplate*
Catalog::chart (const std::string& id) const
{
    for (const auto& chart : m_charts)
        if (chart.source.id == id)
            return &chart;
    return nullptr;
}

} // namespace gcse::http
