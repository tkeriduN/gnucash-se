// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "catalog.hpp"

#include <boost/json.hpp>

#include <algorithm>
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

} // namespace

std::expected<std::shared_ptr<const Catalog>, std::string>
Catalog::load (const std::string& directory)
{
    auto catalog {std::make_shared<Catalog> ()};
    auto path {directory + "/charts.json"};
    std::ifstream in {path};
    if (!in)
        return catalog;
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
    return catalog;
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
