// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "catalog.hpp"

#include <invoice-fields.hpp>
#include <vat.hpp>

#include <boost/json.hpp>

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <set>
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

/* The accounts of a chart that have a part to play: those of @a roles,
 * with the ones that @a value names instead. */
std::expected<gcse::chart::Roles, std::string>
read_roles (const json::value& value, gcse::chart::Roles roles)
{
    if (!value.is_object ())
        return std::unexpected ("the roles are not an object");
    auto number {[] (const json::value& one) -> std::optional<std::string>
                 {
                     if (!one.is_string ())
                         return std::nullopt;
                     std::string text {one.as_string ()};
                     bool plain {!text.empty () && text.size () <= 20 &&
                                 std::all_of (text.begin (), text.end (),
                                              [] (unsigned char c)
                                              { return c > ' ' && c != 0x7f; })};
                     return plain ? std::optional {text} : std::nullopt;
                 }};
    for (const auto& [key, named] : value.as_object ())
    {
        std::string* one = nullptr;
        if (key == "vat-settlement")
            one = &roles.vat_settlement;
        else if (key == "vat-claim")
            one = &roles.vat_claim;
        else if (key == "vat-rounding")
            one = &roles.vat_rounding;
        else if (key == "result-of-the-year")
            one = &roles.result_of_the_year;
        else if (key == "equity-for-the-result")
        {
            if (!named.is_array () || named.as_array ().empty ())
                return std::unexpected ("\"equity-for-the-result\" is a list "
                                        "of account numbers");
            roles.equity_for_the_result.clear ();
            for (const auto& entry : named.as_array ())
            {
                auto read {number (entry)};
                if (!read)
                    return std::unexpected ("\"equity-for-the-result\" is a "
                                            "list of account numbers");
                roles.equity_for_the_result.push_back (std::move (*read));
            }
            continue;
        }
        else
            return std::unexpected ("\"" + std::string {key} +
                                    "\" is no role of an account");
        auto read {number (named)};
        if (!read)
            return std::unexpected ("\"" + std::string {key} +
                                    "\" is an account number");
        *one = std::move (*read);
    }
    return roles;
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

/* The account numbers of a list of "3001" and "3001-3003". */
std::expected<std::vector<std::string>, std::string>
read_numbers (const json::value& value)
{
    if (!value.is_array ())
        return std::unexpected ("account numbers are a list");
    std::vector<std::string> numbers;
    for (const auto& one : value.as_array ())
    {
        auto range {one.is_string () ? std::string {one.as_string ()} : ""};
        auto number {[] (std::string_view text)
                     {
                         int result {0};
                         auto end {text.data () + text.size ()};
                         auto read {std::from_chars (text.data (), end, result)};
                         return text.size () == 4 && read.ptr == end &&
                             result >= 1000 ? result : 0;
                     }};
        auto first {number (std::string_view {range}.substr (0, 4))};
        auto last {first};
        if (range.size () != 4)
            last = range.size () == 9 && range[4] == '-'
                ? number (std::string_view {range}.substr (5)) : 0;
        if (first == 0 || last < first)
            return std::unexpected ("\"" + range + "\" is not an account "
                                    "number of four digits, or a range of them");
        for (auto i {first}; i <= last; ++i)
            numbers.push_back (std::to_string (i));
    }
    return numbers;
}

std::expected<VatEntry, std::string>
read_vat (const std::string& path)
{
    std::ifstream in {path};
    std::stringstream content;
    content << in.rdbuf ();
    std::error_code failure;
    auto document = json::parse (content.str (), failure);
    if (!in || failure || !document.is_object ())
        return std::unexpected ("not a JSON object");
    const auto& object {document.as_object ()};
    VatEntry entry;
    entry.suggestions.id = text_of (object, "id");
    auto title {texts_of (object, "title", true)};
    if (!title)
        return std::unexpected (title.error ());
    entry.title = std::move (*title);
    auto boxes {object.if_contains ("boxes")};
    if (!boxes || !boxes->is_object ())
        return std::unexpected ("\"boxes\" is missing");
    auto& by_number {entry.suggestions.boxes};
    for (const auto& [box, accounts] : boxes->as_object ())
    {
        std::string name {box};
        if (!gcse::vat::is_account_box (name))
            return std::unexpected ("\"" + name + "\" is not a box of the VAT "
                                    "return for an account");
        auto numbers {read_numbers (accounts)};
        if (!numbers)
            return std::unexpected (name + ": " + numbers.error ());
        for (const auto& number : *numbers)
            if (!by_number.emplace (number, name).second)
                return std::unexpected (number + " is there twice");
    }
    if (auto list {object.if_contains ("left_out")})
    {
        if (!list->is_array ())
            return std::unexpected ("\"left_out\" is a list");
        for (const auto& one : list->as_array ())
        {
            if (!one.is_object () || !one.as_object ().contains ("accounts"))
                return std::unexpected ("a part of \"left_out\" has no accounts");
            auto numbers {read_numbers (one.as_object ().at ("accounts"))};
            if (!numbers)
                return std::unexpected (numbers.error ());
            auto why {texts_of (one.as_object (), "why", true)};
            if (!why)
                return std::unexpected (why.error ());
            for (const auto& number : *numbers)
                if (by_number.count (number))
                    return std::unexpected (number + " has a box and is left "
                                            "out");
            entry.left_out.push_back ({std::move (*numbers), std::move (*why)});
        }
    }
    return entry;
}

/* The reference rates, one for each half year without a gap. */
std::expected<std::vector<gcse::ReferenceRate>, std::string>
read_rates (const std::string& path)
{
    std::ifstream in {path};
    /* As for the rest of the catalog, the file does not have to be there. */
    if (!in)
        return {};
    std::stringstream content;
    content << in.rdbuf ();
    auto read {gcse::from_kept<gcse::ReferenceRates> (content.str ())};
    if (!in || !read || read->rates.empty ())
        return std::unexpected ("it cannot be read");
    const auto& rates {read->rates};
    for (size_t i {1}; i < rates.size (); ++i)
    {
        const auto& before {rates[i - 1].from};
        auto next {before.substr (5) == "01-01"
                       ? before.substr (0, 5) + "07-01"
                       : std::to_string (std::stoi (before.substr (0, 4)) + 1) +
                             "-01-01"};
        if (rates[i].from != next || rates[i].rate.empty ())
            return std::unexpected ("after " + before + " comes " + next);
    }
    return std::move (read->rates);
}

/* What the invoicing posts on, and that what it names is there. */
std::expected<gcse::InvoicingRules, std::string>
read_invoicing (const std::string& path)
{
    std::ifstream in {path};
    std::stringstream content;
    content << in.rdbuf ();
    auto rules {gcse::from_request<gcse::InvoicingRules> (content.str ())};
    if (!in || !rules)
        return std::unexpected (in ? rules.error ().field + ": " +
                                         rules.error ().message
                                   : std::string {"it cannot be read"});
    std::set<std::string> keys;
    for (const auto& one : rules->accounts)
        if (one.number.empty () || one.title.empty () ||
            !keys.insert (one.key).second)
            return std::unexpected ("the account " + one.key + " is there twice, "
                                    "or lacks its number or title");
    std::set<std::string> codes;
    for (const auto& one : rules->sales)
        if (one.title.empty () || !codes.insert (one.code).second ||
            !keys.contains (one.sales) || (one.rate != 0) != keys.contains (one.vat))
            return std::unexpected ("the VAT code " + one.code + " is there twice, "
                                    "or names an account that is not there");
    std::set<std::string> ways;
    for (const auto& one : rules->purchases)
        if (one.title.empty () || !ways.insert (one.code).second ||
            (one.rate != 0) != keys.contains (one.vat) ||
            one.owed.empty () != one.bought.empty () ||
            (!one.owed.empty () &&
             (!keys.contains (one.owed) || !keys.contains (one.bought))))
            return std::unexpected ("the VAT code " + one.code + " of purchases is "
                                    "there twice, or names an account that is not "
                                    "there");
    return std::move (*rules);
}

/* ROT and RUT. A rate is of whole percents and at most half, and the days are
 * in order. */
std::expected<gcse::HouseWorkRules, std::string>
read_house_work (const std::string& path)
{
    std::ifstream in {path};
    if (!in)
        return {};
    std::stringstream content;
    content << in.rdbuf ();
    auto rules {gcse::from_request<gcse::HouseWorkRules> (content.str ())};
    if (!in || !rules)
        return std::unexpected (in ? rules.error ().field + ": " +
                                         rules.error ().message
                                   : std::string {"it cannot be read"});
    std::string last;
    for (const auto& one : rules->rates)
    {
        if (one.from <= last || one.rot <= 0 || one.rot > 50 || one.rut <= 0 ||
            one.rut > 50 || one.limit.empty () || one.rot_limit.empty ())
            return std::unexpected ("the rate from " + one.from + " is not in order, "
                                    "or lacks something");
        last = one.from;
    }
    std::set<std::string> codes;
    for (const auto& one : rules->works)
        if ((one.kind != "rot" && one.kind != "rut") || one.title.empty () ||
            !codes.insert (one.code).second)
            return std::unexpected ("the work " + one.code + " is there twice, or "
                                    "lacks its kind or title");
    return std::move (*rules);
}

/* What one chart's accounts are replaced by in another, as its file says:
 * the two charts, and what was read. */
struct ReplacementFile
{
    std::string from;
    std::string to;
    std::vector<gcse::chart::Replacement> replacements;
};

std::expected<ReplacementFile, std::string>
read_replacements (const std::string& path)
{
    std::ifstream in {path};
    std::stringstream content;
    content << in.rdbuf ();
    std::error_code failure;
    auto document = json::parse (content.str (), failure);
    if (!in || failure || !document.is_object ())
        return std::unexpected ("not a JSON object");
    const auto& object {document.as_object ()};
    auto format {object.if_contains ("format")};
    if (!format || !format->is_int64 () || format->as_int64 () != 1)
        return std::unexpected ("\"format\" is not 1");
    auto word {[] (const json::object& in_this, const char* name)
               -> std::optional<std::string>
               {
                   auto value {in_this.if_contains (name)};
                   if (!value || !value->is_string () ||
                       value->as_string ().empty () ||
                       value->as_string ().size () > 60)
                       return std::nullopt;
                   return std::string {value->as_string ()};
               }};
    ReplacementFile file;
    auto from {word (object, "from")}, to {word (object, "to")};
    if (!from || !to)
        return std::unexpected ("\"from\" or \"to\" is missing");
    file.from = *from;
    file.to = *to;
    auto list {object.if_contains ("replacements")};
    if (!list || !list->is_array ())
        return std::unexpected ("\"replacements\" is missing");
    std::set<std::string> seen;
    for (const auto& entry : list->as_array ())
    {
        if (!entry.is_object ())
            return std::unexpected ("a replacement is not an object");
        const auto& one {entry.as_object ()};
        auto account {word (one, "account")}, by {word (one, "by")},
            because {word (one, "because")};
        if (!account || !by || !because || *account == *by)
            return std::unexpected ("a replacement lacks \"account\", \"by\" or "
                                    "\"because\"");
        if (!seen.insert (*account).second)
            return std::unexpected (*account + " is there twice");
        bool look {false};
        if (auto said {one.if_contains ("look")})
        {
            if (!said->is_bool ())
                return std::unexpected (*account + ": \"look\" is true or false");
            look = said->as_bool ();
        }
        file.replacements.push_back ({*account, *by, *because, look});
    }
    return file;
}

/* Every JSON file in a directory, by name; it may not be there. */
std::vector<std::filesystem::path>
json_files (const std::string& directory)
{
    std::error_code none;
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator (directory, none))
        if (entry.path ().extension () == ".json")
            files.push_back (entry.path ());
    std::sort (files.begin (), files.end ());
    return files;
}

} // namespace

std::expected<std::shared_ptr<const Catalog>, std::string>
Catalog::load (const std::string& directory)
{
    auto catalog {std::make_shared<Catalog> ()};
    /* The boxes of the VAT return, which the charts name. */
    for (const auto& file : json_files (directory + "/vat"))
    {
        auto entry {read_vat (file.string ())};
        if (!entry)
            return std::unexpected (file.string () + ": " + entry.error ());
        if (entry->suggestions.id != file.stem ().string ())
            return std::unexpected (file.string () + ": the id is not the "
                                    "name of the file");
        catalog->m_vat.push_back (std::move (*entry));
    }
    for (const auto& file : json_files (directory + "/invoicing"))
    {
        auto rules {read_invoicing (file.string ())};
        if (!rules)
            return std::unexpected (file.string () + ": " + rules.error ());
        if (rules->id != file.stem ().string ())
            return std::unexpected (file.string () + ": the id is not the "
                                    "name of the file");
        catalog->m_invoicing.push_back (std::move (*rules));
    }
    auto rates {read_rates (directory + "/reference-rates.json")};
    if (!rates)
        return std::unexpected (directory + "/reference-rates.json: " + rates.error ());
    auto house_work {read_house_work (directory + "/house-work.json")};
    if (!house_work)
        return std::unexpected (directory + "/house-work.json: " +
                                house_work.error ());
    for (auto& rules : catalog->m_invoicing)
    {
        rules.reference_rates = *rates;
        rules.house_work = *house_work;
    }
    /* The files of banks. As for the rest, the file does not have to be
     * there. */
    if (std::ifstream in {directory + "/bank/formats.json"})
    {
        std::stringstream content;
        content << in.rdbuf ();
        auto formats {gcse::bank::formats_from_json (content.str ())};
        if (!formats)
            return std::unexpected (directory + "/bank/formats.json: " +
                                    formats.error ());
        catalog->m_bank_formats = std::move (*formats);
        auto matching {gcse::bank::matching_from_json (content.str ())};
        if (!matching)
            return std::unexpected (directory + "/bank/formats.json: " +
                                    matching.error ());
        catalog->m_bank_matching = *matching;
    }
    /* The fields of the tax forms, and which of them the accounts of a
     * chart belong to; the charts name the tables. */
    auto text_in {[] (const std::filesystem::path& file)
                  {
                      std::ifstream in {file};
                      std::stringstream content;
                      content << in.rdbuf ();
                      return content.str ();
                  }};
    for (const auto& file : json_files (directory + "/sru/forms"))
    {
        auto form {gcse::sru::form_from_json (text_in (file))};
        if (!form)
            return std::unexpected (file.string () + ": " + form.error ());
        catalog->m_tax_forms.push_back (std::move (*form));
    }
    for (const auto& file : json_files (directory + "/sru"))
    {
        auto table {gcse::sru::table_from_json (text_in (file))};
        if (!table)
            return std::unexpected (file.string () + ": " + table.error ());
        if (table->id != file.stem ().string ())
            return std::unexpected (file.string () + ": the id is not the "
                                    "name of the file");
        /* Every code is a field of the form, in some period of it. */
        for (const auto& span : table->spans)
        {
            std::string_view code {span.code};
            auto slash {code.find ('/')};
            for (auto half : {code.substr (0, slash),
                              slash == std::string_view::npos
                                  ? code : code.substr (slash + 1)})
                if (std::none_of (catalog->m_tax_forms.begin (),
                                  catalog->m_tax_forms.end (),
                                  [&] (const gcse::sru::Form& form)
                                  {
                                      return form.form == table->form &&
                                          form.find (half);
                                  }))
                    return std::unexpected (
                        file.string () + ": " + std::string {half} +
                        " is not a field of " + table->form);
        }
        catalog->m_tax_form_tables.push_back (std::move (*table));
    }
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
        /* The roles of a chart that says nothing of its own. */
        gcse::chart::Roles default_roles;
        if (auto given {document.as_object ().if_contains ("default_roles")})
        {
            auto read {read_roles (*given, default_roles)};
            if (!read)
                return wrong ("\"default_roles\": " + read.error ());
            default_roles = std::move (*read);
        }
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
            if (auto vat {text_of (object, "vat")}; !vat.empty ())
            {
                auto entry {std::find_if (
                    catalog->m_vat.begin (), catalog->m_vat.end (),
                    [&vat] (const VatEntry& one)
                    { return one.suggestions.id == vat; })};
                if (entry == catalog->m_vat.end ())
                    return wrong (chart.source.id + ": there is no vat/" + vat +
                                  ".json");
                chart.source.vat = entry->suggestions;
            }
            if (auto tables {object.if_contains ("sru")})
            {
                if (!tables->is_array ())
                    return wrong (chart.source.id + ": \"sru\" is a list");
                for (const auto& name : tables->as_array ())
                {
                    auto table {std::find_if (
                        catalog->m_tax_form_tables.begin (),
                        catalog->m_tax_form_tables.end (),
                        [&name] (const gcse::sru::Table& one)
                        {
                            return name.is_string () &&
                                one.id == std::string_view {
                                    name.as_string ().data (),
                                    name.as_string ().size ()};
                        })};
                    if (table == catalog->m_tax_form_tables.end ())
                        return wrong (chart.source.id + ": \"sru\" names a "
                                      "table that there is no file of");
                    chart.source.sru.push_back (*table);
                }
            }
            chart.facts.id = chart.source.id;
            chart.facts.report_layout = chart.source.report_layout;
            chart.facts.roles = default_roles;
            if (auto given {object.if_contains ("roles")})
            {
                auto read {read_roles (*given, default_roles)};
                if (!read)
                    return wrong (chart.source.id + ": " + read.error ());
                chart.facts.roles = std::move (*read);
            }
            chart.facts.invoicing = text_of (object, "invoicing");
            if (!chart.facts.invoicing.empty () &&
                std::none_of (catalog->m_invoicing.begin (),
                              catalog->m_invoicing.end (),
                              [&chart] (const gcse::InvoicingRules& one)
                              { return one.id == chart.facts.invoicing; }))
                return wrong (chart.source.id + ": there is no invoicing/" +
                              chart.facts.invoicing + ".json");
            if (auto begin {object.if_contains ("begin_with")})
            {
                if (!begin->is_bool ())
                    return wrong (chart.source.id +
                                  ": \"begin_with\" is true or false");
                chart.to_begin_with = begin->as_bool ();
            }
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

    /* What replaces what from one chart to another. */
    for (const auto& file : json_files (directory + "/charts/replacements"))
    {
        auto read {read_replacements (file.string ())};
        if (!read)
            return std::unexpected (file.string () + ": " + read.error ());
        if (file.stem ().string () != read->from + "--" + read->to)
            return std::unexpected (file.string () + ": the name of the file is "
                                    "not that of the two charts");
        if (!catalog->chart (read->from) || !catalog->chart (read->to))
            return std::unexpected (file.string () + ": one of the charts is "
                                    "not in charts.json");
        catalog->m_replacements[{read->from, read->to}] =
            std::move (read->replacements);
    }

    /* The layouts of the reports: every file in report-layouts. */
    for (const auto& file : json_files (directory + "/report-layouts"))
    {
        auto entry {read_layout (file.string ())};
        if (!entry)
            return std::unexpected (file.string () + ": " + entry.error ());
        if (entry->layout.id != file.stem ().string ())
            return std::unexpected (file.string () + ": the id is not the "
                                    "name of the file");
        catalog->m_layouts.push_back (std::move (*entry));
    }
    /* The texts of the system documentation. A language is an object with
     * its sections and its rules; the stamp is of the rules in every
     * language, in the order of the names of the languages. */
    if (std::ifstream in {directory + "/system-documentation/texts.json"})
    {
        std::stringstream content;
        content << in.rdbuf ();
        boost::system::error_code failed;
        auto read = json::parse (content.str (), failed);
        if (failed || !read.is_object ())
            return std::unexpected (directory + "/system-documentation/texts.json: "
                                    "not an object of texts by language");
        std::map<std::string, std::string> rules;
        for (const auto& [language, texts] : read.as_object ())
        {
            if (language == "//")
                continue;
            auto sections {texts.is_object ()
                               ? texts.as_object ().if_contains ("sections")
                               : nullptr};
            auto said {texts.is_object () ? texts.as_object ().if_contains ("rules")
                                          : nullptr};
            if (!sections || !sections->is_object () || !said || !said->is_array ())
                return std::unexpected (
                    directory + "/system-documentation/texts.json: the language " +
                    std::string {language} + " lacks its sections or its rules");
            rules[std::string {language}] = json::serialize (*said);
            catalog->m_documentation[language] = texts;
        }
        std::string all;
        for (const auto& [language, text] : rules)
            all += language + "\n" + text + "\n";
        catalog->m_documentation_stamp = gcse::sha256_hex (all).substr (0, 12);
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

const gcse::InvoicingRules*
Catalog::invoicing () const
{
    return m_invoicing.empty () ? nullptr : &m_invoicing.front ();
}

std::map<std::string, gcse::InvoicingRules>
Catalog::invoicing_by_id () const
{
    std::map<std::string, gcse::InvoicingRules> rules;
    for (const auto& one : m_invoicing)
        rules.emplace (one.id, one);
    return rules;
}

std::vector<gcse::chart::Replacement>
Catalog::replacements (const std::string& from, const std::string& to) const
{
    auto found {m_replacements.find ({from, to})};
    return found == m_replacements.end ()
        ? std::vector<gcse::chart::Replacement> {} : found->second;
}

std::vector<gcse::chart::Facts>
Catalog::chart_facts () const
{
    std::vector<gcse::chart::Facts> facts;
    for (const auto& one : m_charts)
        facts.push_back (one.facts);
    return facts;
}

const VatEntry*
Catalog::vat_for_chart (const std::string& id) const
{
    if (auto from {chart (id)})
        for (const auto& entry : m_vat)
            if (entry.suggestions.id == from->source.vat.id)
                return &entry;
    return m_vat.empty () ? nullptr : &m_vat.front ();
}

const gcse::sru::Table*
Catalog::tax_form_table (const std::string& id, std::string_view form) const
{
    if (auto from {chart (id)})
        for (const auto& table : from->source.sru)
            if (table.form == form)
                for (const auto& kept : m_tax_form_tables)
                    if (kept.id == table.id)
                        return &kept;
    for (const auto& table : m_tax_form_tables)
        if (table.form == form)
            return &table;
    return nullptr;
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
