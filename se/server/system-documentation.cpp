// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2027 Isak Adamssvärd

/** @file system-documentation.cpp
 *  @brief The system documentation of a company: the description of how its
 *  books are kept that the program writes itself, the versions of it that
 *  are kept, and their routes. Design:
 *  docs/design/25-system-documentation.md.
 *
 *  The document is made of sections, each of blocks: a text, a heading, a
 *  table of texts, or a note, which is the company's own words. Nothing in
 *  it needs the program to be read: a version that was kept is shown as it
 *  is.
 */

#include "routes.hpp"

#include "catalog.hpp"
#include "log.hpp"

#include <bank.hpp>
#include <invoicing.hpp>
#include <supplier-invoice-types.hpp>
#include <system-documentation-fields.hpp>
#include <vat.hpp>

#include <algorithm>
#include <charconv>
#include <initializer_list>
#include <map>
#include <optional>
#include <utility>

namespace json = boost::json;

namespace gcse::http
{

namespace
{

/* --- The texts -------------------------------------------------------- */

/* The texts of the documentation in one language. A text that is not
 * there is its key, so that what is missing is seen. */
class Words
{
public:
    Words (const json::object& all, const std::string& language)
    {
        auto found {all.if_contains (language)};
        if (!found || !found->is_object ())
            found = all.if_contains ("en");
        if (found && found->is_object ())
            m_language = &found->as_object ();
    }

    bool there () const { return m_language && part ("sections"); }

    std::string top (std::string_view key) const
    {
        return m_language ? text_in (*m_language, key) : std::string {key};
    }

    std::string of (std::string_view section, std::string_view key) const
    {
        auto sections {part ("sections")};
        auto found {sections ? sections->if_contains (section) : nullptr};
        return found && found->is_object () ? text_in (found->as_object (), key)
                                            : std::string {key};
    }

    /* The name of a kind of account. */
    std::string type (const std::string& type) const
    {
        auto types {part ("types")};
        return types ? text_in (*types, type) : type;
    }

    const json::array* rules () const
    {
        auto found {m_language ? m_language->if_contains ("rules") : nullptr};
        return found && found->is_array () ? &found->as_array () : nullptr;
    }

private:
    const json::object* part (std::string_view key) const
    {
        auto found {m_language ? m_language->if_contains (key) : nullptr};
        return found && found->is_object () ? &found->as_object () : nullptr;
    }

    static std::string text_in (const json::object& object, std::string_view key)
    {
        auto found {object.if_contains (key)};
        return found && found->is_string () ? std::string {found->as_string ()}
                                            : std::string {key};
    }

    const json::object* m_language = nullptr;
};

using Values = std::initializer_list<std::pair<std::string_view, std::string>>;

/* The text with its places filled in: "{name}" is the value by that name.
 * What is put in is not read again, so a value can say anything. */
std::string
fill (std::string_view text, Values values)
{
    std::string out;
    size_t at = 0;
    while (at < text.size ())
    {
        auto open {text.find ('{', at)};
        if (open == std::string_view::npos)
            break;
        out += text.substr (at, open - at);
        auto close {text.find ('}', open)};
        if (close == std::string_view::npos)
        {
            at = open;
            break;
        }
        auto name {text.substr (open + 1, close - open - 1)};
        auto found {std::find_if (values.begin (), values.end (),
                                  [&] (const auto& value)
                                  { return value.first == name; })};
        if (found != values.end ())
            out += found->second;
        else
            out += text.substr (open, close - open + 1);
        at = close + 1;
    }
    out += text.substr (std::min (at, text.size ()));
    return out;
}

std::string
joined (const std::vector<std::string>& parts, std::string_view between)
{
    std::string text;
    for (const auto& part : parts)
    {
        if (!text.empty ())
            text += between;
        text += part;
    }
    return text;
}

/* --- The blocks ------------------------------------------------------- */

json::object
text_block (std::string text)
{
    return {{"type", "text"}, {"text", std::move (text)}};
}

json::object
heading_block (std::string text)
{
    return {{"type", "heading"}, {"text", std::move (text)}};
}

json::array
row (std::initializer_list<std::string> cells)
{
    json::array made;
    for (const auto& cell : cells)
        made.emplace_back (cell);
    return made;
}

json::object
table_block (std::string title, std::initializer_list<std::string> columns,
             json::array rows)
{
    return {{"type", "table"},
            {"title", std::move (title)},
            {"columns", row (columns)},
            {"rows", std::move (rows)}};
}

/* The company's own words, by the name that they are written under, and
 * what is said when there are none. */
json::object
note_block (const char* name, std::string title, const std::string& text,
            std::string empty)
{
    return {{"type", "note"},
            {"name", name},
            {"title", std::move (title)},
            {"text", text},
            {"empty", std::move (empty)}};
}

json::object
section (const Words& words, const char* id, json::array blocks)
{
    return {{"id", id},
            {"title", words.of (id, "title")},
            {"basis", words.of (id, "basis")},
            {"blocks", std::move (blocks)}};
}

/* --- What the document is made of ------------------------------------- */

struct Source
{
    gcse::CompanyInfo info;
    std::vector<gcse::Account> accounts;
    std::map<std::string, const gcse::Account*> by_id;
    std::map<std::string, const gcse::Account*> by_number;
    std::vector<gcse::Series> series;
    std::vector<gcse::VoucherTemplate> templates;
    std::optional<gcse::InvoicingRulesTold> rules;
    std::optional<gcse::InvoiceSettings> settings;
    gcse::SystemDocumentationNotes notes;
    gcse::chart::Roles roles;
    std::string chart_title;   /* Of the one it began with; empty if none. */
    const LayoutEntry* layout = nullptr;
    bool invoices = false;
    bool bills = false;
    bool bank = false;
    bool imports = false;
    bool documents = false;
    bool directory = false;    /* There is a directory of documents. */
    std::string storage;
    std::string language;
    std::string stamp;
};

/* An account by its number, as "1930 Företagskonto"; or that it is not in
 * the chart. */
std::string
named (const Words& words, const Source& source, const std::string& number)
{
    if (number.empty ())
        return words.top ("none");
    auto found {source.by_number.find (number)};
    if (found == source.by_number.end ())
        return fill (words.of ("use", "missing"), {{"number", number}});
    return number + " " + found->second->name;
}

std::string
named_by_id (const Words& words, const Source& source, const std::string& id)
{
    auto found {source.by_id.find (id)};
    if (found == source.by_id.end ())
        return words.top ("none");
    return found->second->number.empty ()
        ? found->second->name
        : found->second->number + " " + found->second->name;
}

std::string
yes_no (const Words& words, bool yes)
{
    return words.top (yes ? "yes" : "no");
}

/* The id of a chart as its title, in the language. */
std::string
chart_title (const Config& config, const std::string& id)
{
    if (id.empty ())
        return {};
    auto entry {config.catalog ? config.catalog->chart (id) : nullptr};
    auto title {entry ? in_language (entry->title, config.language) : std::string {}};
    return title.empty () ? id : title;
}

gcse::Result<Source>
read_source (gcse::Company& company, const Config& config)
{
    Source source;
    auto info {company.info ()};
    if (!info)
        return std::unexpected (info.error ());
    source.info = std::move (*info);
    auto accounts {company.accounts ()};
    if (!accounts)
        return std::unexpected (accounts.error ());
    source.accounts = std::move (*accounts);
    for (const auto& account : source.accounts)
    {
        source.by_id.emplace (account.id, &account);
        if (!account.number.empty ())
            source.by_number.emplace (account.number, &account);
    }
    auto series {company.series ()};
    if (!series)
        return std::unexpected (series.error ());
    source.series = std::move (*series);
    auto templates {company.templates ()};
    if (!templates)
        return std::unexpected (templates.error ());
    source.templates = std::move (*templates);
    auto notes {company.system_documentation_notes ()};
    if (!notes)
        return std::unexpected (notes.error ());
    source.notes = std::move (*notes);

    /* The invoicing has rules only for the charts that the server knows;
     * without them there is nothing to say of it. */
    if (auto rules {company.invoicing ().rules_told (config.language)};
        rules && !rules->accounts.empty ())
        source.rules = std::move (*rules);
    if (auto settings {company.invoicing ().settings ()})
        source.settings = std::move (*settings);

    gcse::InvoiceQuery one_invoice;
    one_invoice.limit = 1;
    if (auto found {company.invoicing ().invoices (one_invoice)})
        source.invoices = !found->items.empty ();
    gcse::BillQuery one_bill;
    one_bill.limit = 1;
    if (auto found {company.invoicing ().bills (one_bill)})
        source.bills = !found->items.empty ();
    if (auto found {company.bank ().accounts ()})
        source.bank = !found->empty ();
    if (auto found {company.sie_imports ()})
        source.imports = !found->empty ();
    source.directory = config.documents != nullptr;
    if (source.directory)
    {
        gcse::DocumentQuery one_document;
        one_document.limit = 1;
        if (auto found {company.documents (one_document)})
            source.documents = !found->items.empty ();
    }

    auto now {chart_now (source.info)};
    if (auto entry {config.catalog ? config.catalog->chart (now) : nullptr})
        source.roles = entry->facts.roles;
    source.chart_title = chart_title (config, source.info.chart_template);
    if (config.catalog)
    {
        /* As the reports choose it: what the company has chosen today. */
        std::string id;
        if (auto chosen {company.report_layout_on ("")})
            id = *chosen;
        source.layout = config.catalog->layout_or_default (id);
        source.stamp = config.catalog->documentation_stamp ();
    }
    source.storage = config.storage;
    source.language = config.language;
    return source;
}

/* --- The sections ----------------------------------------------------- */

json::object
system_section (const Words& words, const Source& source)
{
    const auto& info {source.info};
    auto say {[&] (const char* key) { return words.of ("system", key); }};
    json::array facts;
    facts.push_back (row ({say ("company"), info.name}));
    facts.push_back (row ({say ("organisation-number"),
                           info.organisation_number.empty ()
                               ? say ("not-said") : info.organisation_number}));
    facts.push_back (row ({say ("legal-form"),
                           info.legal_form == "limited-company"
                               ? say ("limited-company")
                               : info.legal_form == "sole-trader"
                                   ? say ("sole-trader") : say ("not-said")}));
    facts.push_back (row ({say ("currency"), info.currency}));
    facts.push_back (row ({say ("fiscal-year"),
                           fill (say ("day-month"),
                                 {{"day", std::to_string (info.fiscal_year_start_day)},
                                  {"month",
                                   std::to_string (info.fiscal_year_start_month)}})}));
    const auto& period {info.vat.period};
    facts.push_back (row ({say ("vat-period"),
                           period == "month" ? say ("vat-month")
                           : period == "quarter" ? say ("vat-quarter")
                           : period == "year" ? say ("vat-year")
                           : period == "none" ? say ("vat-none")
                           : say ("vat-unset")}));
    facts.push_back (row ({say ("rules"), source.stamp}));
    facts.push_back (row ({say ("storage"),
                           source.storage == "sqlite" ? say ("storage-sqlite")
                           : source.storage == "postgres" ? say ("storage-postgres")
                           : source.storage == "xml" ? say ("storage-xml")
                           : say ("storage-other")}));

    json::array blocks;
    blocks.push_back (text_block (fill (say ("intro"), {{"company", info.name}})));
    blocks.push_back (table_block (say ("facts"), {say ("fact"), say ("value")},
                                   std::move (facts)));
    blocks.push_back (text_block (say ("not-simple")));
    return section (words, "system", std::move (blocks));
}

json::object
chart_section (const Words& words, const Source& source, const Config& config)
{
    auto say {[&] (const char* key) { return words.of ("chart", key); }};
    json::array blocks;
    blocks.push_back (text_block (
        source.chart_title.empty ()
            ? say ("no-template")
            : fill (say ("from-template"), {{"chart", source.chart_title}})));
    if (!source.info.chart_editions.empty ())
    {
        json::array rows;
        for (const auto& edition : source.info.chart_editions)
            rows.push_back (row ({edition.from, chart_title (config, edition.chart),
                                  edition.checksum}));
        blocks.push_back (text_block (say ("editions-intro")));
        blocks.push_back (table_block (
            say ("editions"),
            {say ("edition-from"), say ("edition-chart"), say ("edition-checksum")},
            std::move (rows)));
    }
    blocks.push_back (text_block (say ("changes")));

    json::array rows;
    json::array earlier;
    for (const auto& account : source.accounts)
    {
        std::vector<std::string> remarks;
        if (account.placeholder)
            remarks.push_back (say ("heading"));
        if (account.hidden)
            remarks.push_back (say ("hidden"));
        if (!account.left_chart.empty ())
        {
            auto left {fill (say ("left"), {{"day", account.left_chart}})};
            if (!account.replaced_by.empty ())
                left += ", " + fill (say ("replaced"),
                                     {{"account",
                                       named_by_id (words, source,
                                                    account.replaced_by)}});
            remarks.push_back (std::move (left));
        }
        rows.push_back (row ({account.number, account.name,
                              words.type (account.type), account.vat_box,
                              account.reporting_code, joined (remarks, "; ")}));
        for (const auto& name : account.earlier_names)
            earlier.push_back (row ({account.number, name.name, name.until}));
    }
    blocks.push_back (table_block (
        say ("accounts"),
        {say ("number"), say ("name"), say ("type"), say ("vat-box"),
         say ("reporting-code"), say ("remark")},
        std::move (rows)));
    if (!earlier.empty ())
        blocks.push_back (table_block (
            say ("earlier-names"),
            {say ("number"), say ("earlier-name"), say ("until")},
            std::move (earlier)));
    return section (words, "chart", std::move (blocks));
}

/* The headings of a report, numbered as they are nested, each with what it
 * sums. */
void
layout_rows (const Words& words, const std::vector<gcse::LayoutNode>& nodes,
             const std::string& language, const std::string& prefix,
             json::array& rows)
{
    int number = 0;
    for (const auto& node : nodes)
    {
        auto numbered {prefix + std::to_string (++number)};
        std::string what;
        if (node.kind == "accounts")
        {
            std::vector<std::string> parts;
            if (!node.ranges.empty ())
                parts.push_back (joined (node.ranges, ", "));
            if (!node.types.empty ())
            {
                std::vector<std::string> types;
                for (const auto& type : node.types)
                    types.push_back (words.type (type));
                parts.push_back (fill (words.of ("use", "types"),
                                       {{"types", joined (types, ", ")}}));
            }
            if (node.chart_headings)
                parts.push_back (words.of ("use", "chart-headings"));
            what = joined (parts, "; ");
        }
        else if (node.kind == "rest")
            what = words.of ("use", "rest");
        else if (node.kind == "result")
            what = words.of ("use", "computed-result");
        else if (node.kind == "total")
            what = words.of ("use", "total");
        rows.push_back (row ({numbered + " " + in_language (node.title, language),
                              what}));
        layout_rows (words, node.children, language, numbered + ".", rows);
    }
}

json::object
use_section (const Words& words, const Source& source)
{
    auto say {[&] (const char* key) { return words.of ("use", key); }};
    json::array blocks;
    blocks.push_back (text_block (say ("intro")));
    if (source.layout)
    {
        auto title {in_language (source.layout->title, source.language)};
        blocks.push_back (text_block (fill (
            say ("layout"),
            {{"layout", title.empty () ? source.layout->layout.id : title}})));
        json::array balance;
        layout_rows (words, source.layout->layout.balance, source.language, "",
                     balance);
        blocks.push_back (table_block (say ("balance"),
                                       {say ("heading"), say ("what")},
                                       std::move (balance)));
        json::array result;
        layout_rows (words, source.layout->layout.result, source.language, "",
                     result);
        blocks.push_back (table_block (say ("result"),
                                       {say ("heading"), say ("what")},
                                       std::move (result)));
    }
    else
        blocks.push_back (text_block (say ("no-layout")));

    /* The boxes of the VAT return, in the order of the form. */
    std::map<std::string, std::vector<std::string>> in_box;
    for (const auto& account : source.accounts)
        if (!account.vat_box.empty ())
            in_box[account.vat_box].push_back (account.number);
    if (in_box.empty ())
        blocks.push_back (text_block (say ("no-vat")));
    else
    {
        json::array rows;
        for (const auto& box : gcse::vat::boxes ())
        {
            auto found {in_box.find (std::string {box.number})};
            if (found == in_box.end ())
                continue;
            rows.push_back (row ({std::string {box.number},
                                  std::string {source.language == "sv"
                                                   ? box.title_sv : box.title_en},
                                  joined (found->second, ", ")}));
        }
        blocks.push_back (text_block (say ("vat")));
        blocks.push_back (table_block (
            say ("vat-boxes"), {say ("box"), say ("box-title"), say ("box-accounts")},
            std::move (rows)));
    }
    blocks.push_back (text_block (say ("sru")));

    /* The accounts that have a part to play: what the company has chosen,
     * or else the numbers that its chart gives them. */
    const auto& vat {source.info.vat};
    std::string equity;
    for (const auto& number : source.roles.equity_for_the_result)
        if (source.by_number.contains (number))
        {
            equity = named (words, source, number);
            break;
        }
    if (equity.empty ())
        equity = fill (say ("missing"),
                       {{"number", joined (source.roles.equity_for_the_result, ", ")}});
    json::array roles;
    roles.push_back (row ({say ("vat-settlement"),
                           vat.settlement_account.empty ()
                               ? named (words, source, source.roles.vat_settlement)
                               : named_by_id (words, source, vat.settlement_account)}));
    roles.push_back (row ({say ("vat-rounding"),
                           vat.rounding_account.empty ()
                               ? named (words, source, source.roles.vat_rounding)
                               : named_by_id (words, source, vat.rounding_account)}));
    roles.push_back (row ({say ("result-of-the-year"),
                           named (words, source, source.roles.result_of_the_year)}));
    roles.push_back (row ({say ("equity-for-the-result"), equity}));
    blocks.push_back (text_block (say ("roles-intro")));
    blocks.push_back (table_block (say ("roles"), {say ("role"), say ("account")},
                                   std::move (roles)));
    return section (words, "use", std::move (blocks));
}

json::object
parts_section (const Words& words, const Source& source)
{
    auto say {[&] (const std::string& key) { return words.of ("parts", key); }};
    const auto& info {source.info};
    const std::pair<const char*, bool> parts[] {
        {"vouchers", true},
        {"invoices", source.invoices},
        {"bills", source.bills},
        {"payments", source.invoices || source.bills},
        {"bank", source.bank},
        {"vat", !info.vat.period.empty () && info.vat.period != "none"},
        {"tax-forms", !info.legal_form.empty ()},
        {"sie", source.imports},
        {"documents", source.documents},
    };
    json::array rows;
    for (const auto& [part, used] : parts)
        rows.push_back (row ({say (part), yes_no (words, used),
                              say (std::string {part} + "-does")}));
    json::array blocks;
    blocks.push_back (text_block (say ("intro")));
    blocks.push_back (table_block (say ("parts"),
                                   {say ("part"), say ("used"), say ("does")},
                                   std::move (rows)));
    blocks.push_back (text_block (say ("flows-in")));
    blocks.push_back (text_block (say ("flows-out")));
    blocks.push_back (note_block ("bookkeeping", say ("own-title"),
                                  source.notes.bookkeeping, say ("own-empty")));
    return section (words, "parts", std::move (blocks));
}

json::object
vouchers_section (const Words& words, const Source& source)
{
    auto say {[&] (const char* key) { return words.of ("vouchers", key); }};
    /* The series that the invoicing posts in; the default one when the
     * settings name none. */
    std::string by_default;
    for (const auto& one : source.series)
        if (one.is_default)
            by_default = one.code;
    auto series_of {[&] (const std::string& chosen)
                    { return chosen.empty () ? by_default : chosen; }};
    json::array rows;
    for (const auto& one : source.series)
    {
        std::vector<std::string> used;
        used.push_back (say ("by-hand"));
        if (source.settings && source.rules)
        {
            if (series_of (source.settings->invoice_series) == one.code)
                used.push_back (say ("for-invoices"));
            if (series_of (source.settings->payment_series) == one.code)
                used.push_back (say ("for-payments"));
            if (series_of (source.settings->supplier_invoice_series) == one.code)
                used.push_back (say ("for-bills"));
        }
        rows.push_back (row ({one.code, one.description,
                              say (one.period_type == "continuous" ? "continuous"
                                                                   : "per-year"),
                              joined (used, ", ")}));
    }
    json::array blocks;
    blocks.push_back (text_block (say ("intro")));
    blocks.push_back (text_block (say ("preliminary")));
    blocks.push_back (table_block (
        say ("series"),
        {say ("code"), say ("description"), say ("numbering"), say ("used-for")},
        std::move (rows)));
    blocks.push_back (text_block (say ("period")));
    if (source.imports)
        blocks.push_back (text_block (say ("imported")));
    if (source.settings && source.rules)
        blocks.push_back (text_block (fill (
            say ("invoice-numbers"),
            {{"format", source.settings->invoice_numbers.format},
             {"first", std::to_string (source.settings->invoice_numbers.first)}})));
    return section (words, "vouchers", std::move (blocks));
}

json::object
trail_section (const Words& words)
{
    auto say {[&] (const std::string& key) { return words.of ("trail", key); }};
    json::array rows;
    for (const char* kind : {"voucher", "document", "invoice", "bill", "payment",
                             "bank-line", "correction", "vat-return", "imported",
                             "journal", "ledger", "reports"})
        rows.push_back (row ({say (kind), say (std::string {kind} + "-refs")}));
    json::array blocks;
    blocks.push_back (text_block (say ("intro")));
    blocks.push_back (table_block (say ("table"),
                                   {say ("information"), say ("references")},
                                   std::move (rows)));
    return section (words, "trail", std::move (blocks));
}

/* One line of a template: "1930 credit 100 %". */
std::string
template_line (const Words& words, const gcse::TemplateLine& line)
{
    auto say {[&] (const char* key) { return words.of ("rules", key); }};
    std::string text {line.account_number.empty () ? line.account_name
                                                   : line.account_number};
    if (line.share == "rest")
        return text + " " + say ("share-rest");
    text += " ";
    text += say (line.side == "debit" ? "debit"
                 : line.side == "credit" ? "credit" : "either");
    text += " " + line.value;
    if (line.share == "percent")
        text += " %";
    return text;
}

json::object
rules_section (const Words& words, const Source& source)
{
    auto say {[&] (const char* key) { return words.of ("rules", key); }};
    const auto& vat {source.info.vat};
    std::string equity;
    for (const auto& number : source.roles.equity_for_the_result)
        if (source.by_number.contains (number))
        {
            equity = named (words, source, number);
            break;
        }
    if (equity.empty ())
        equity = joined (source.roles.equity_for_the_result, ", ");
    Values values {
        {"settlement",
         vat.settlement_account.empty ()
             ? named (words, source, source.roles.vat_settlement)
             : named_by_id (words, source, vat.settlement_account)},
        {"vat_rounding",
         vat.rounding_account.empty ()
             ? named (words, source, source.roles.vat_rounding)
             : named_by_id (words, source, vat.rounding_account)},
        {"result", named (words, source, source.roles.result_of_the_year)},
        {"equity", equity},
    };

    json::array blocks;
    blocks.push_back (text_block (fill (say ("intro"), {{"rules", source.stamp}})));
    if (auto rules {words.rules ()})
        for (const auto& rule : *rules)
        {
            if (!rule.is_object ())
                continue;
            const auto& one {rule.as_object ()};
            if (auto title {one.if_contains ("title")}; title && title->is_string ())
                blocks.push_back (heading_block (std::string {title->as_string ()}));
            if (auto texts {one.if_contains ("text")}; texts && texts->is_array ())
                for (const auto& text : texts->as_array ())
                    if (text.is_string ())
                        blocks.push_back (text_block (
                            fill (std::string {text.as_string ()}, values)));
        }

    /* What the invoicing posts on in this company. */
    if (source.rules)
    {
        json::array accounts;
        for (const auto& account : source.rules->accounts)
            accounts.push_back (row (
                {account.title,
                 account.account.empty ()
                     ? fill (words.of ("use", "missing"), {{"number", account.number}})
                     : named_by_id (words, source, account.account)}));
        blocks.push_back (table_block (say ("accounts"),
                                       {say ("used-for"), say ("account")},
                                       std::move (accounts)));
        json::array sales;
        for (const auto& sale : source.rules->sales)
            sales.push_back (row ({sale.code, sale.title,
                                   fill (say ("percent"),
                                         {{"rate", std::to_string (sale.rate)}})}));
        blocks.push_back (table_block (say ("sales"),
                                       {say ("code"), say ("kind"), say ("rate")},
                                       std::move (sales)));
        json::array purchases;
        for (const auto& purchase : source.rules->purchases)
            purchases.push_back (row (
                {purchase.code, purchase.title,
                 fill (say ("percent"), {{"rate", std::to_string (purchase.rate)}}),
                 yes_no (words, purchase.reverse)}));
        blocks.push_back (table_block (
            say ("purchases"),
            {say ("code"), say ("kind"), say ("rate"), say ("reverse")},
            std::move (purchases)));
    }
    else
        blocks.push_back (text_block (say ("no-rules")));

    if (source.settings && source.rules)
    {
        const auto& settings {*source.settings};
        json::array methods;
        methods.push_back (row ({say ("method-start"), say ("method-invoice")}));
        for (const auto& change : settings.methods)
            methods.push_back (row ({change.from,
                                     say (change.method == "cash" ? "method-cash"
                                                                  : "method-invoice")}));
        blocks.push_back (table_block (say ("methods"),
                                       {say ("method-from"), say ("method")},
                                       std::move (methods)));
        json::array late;
        late.push_back (row (
            {say ("late-interest"),
             settings.late_interest == "agreed"
                 ? fill (say ("late-agreed"), {{"rate", settings.late_interest_rate}})
                 : settings.late_interest == "none" ? say ("late-none")
                                                    : say ("late-law")}));
        late.push_back (row (
            {say ("reminder-fee"),
             settings.reminder_fee.empty ()
                 ? say ("late-none")
                 : fill (say ("reminder-fee-amount"),
                         {{"amount", settings.reminder_fee}})}));
        late.push_back (row ({say ("compensation"),
                              yes_no (words, settings.late_compensation)}));
        late.push_back (row ({say ("round-total"),
                              yes_no (words, settings.round_total)}));
        blocks.push_back (table_block (say ("late"), {say ("setting"), say ("value")},
                                       std::move (late)));
    }

    if (source.templates.empty ())
        blocks.push_back (text_block (say ("no-templates")));
    else
    {
        json::array templates;
        for (const auto& one : source.templates)
        {
            std::vector<std::string> lines;
            for (const auto& line : one.lines)
                lines.push_back (template_line (words, line));
            templates.push_back (row ({one.name, one.text, one.series,
                                       joined (lines, "; ")}));
        }
        blocks.push_back (table_block (
            say ("templates"),
            {say ("template"), say ("template-text"), say ("template-series"),
             say ("template-lines")},
            std::move (templates)));
    }
    return section (words, "rules", std::move (blocks));
}

json::object
archive_section (const Words& words, const Source& source)
{
    auto say {[&] (const std::string& key) { return words.of ("archive", key); }};
    auto database {say ("database")};
    auto directory {say (source.directory ? "directory" : "no-directory")};
    const std::pair<const char*, const std::string*> kept[] {
        {"books", &database},     {"history", &database},
        {"documents", &directory}, {"invoices", &database},
        {"returns", &database},   {"imports", &directory},
        {"documentation", &database},
    };
    json::array rows;
    for (const auto& [what, where] : kept)
        rows.push_back (row ({say (what), say (std::string {what} + "-form"), *where}));
    json::array blocks;
    blocks.push_back (text_block (say ("intro")));
    blocks.push_back (table_block (say ("table"),
                                   {say ("what"), say ("form"), say ("where")},
                                   std::move (rows)));
    blocks.push_back (text_block (say ("time")));
    blocks.push_back (text_block (say ("carry")));
    blocks.push_back (note_block ("archive", say ("own-title"), source.notes.archive,
                                  say ("own-empty")));
    return section (words, "archive", std::move (blocks));
}

json::object
plain_section (const Words& words, const char* id,
               std::initializer_list<const char*> texts)
{
    json::array blocks;
    for (const char* text : texts)
        blocks.push_back (text_block (words.of (id, text)));
    return section (words, id, std::move (blocks));
}

json::object
other_section (const Words& words, const Source& source)
{
    auto say {[&] (const char* key) { return words.of ("other", key); }};
    json::array blocks;
    blocks.push_back (text_block (say ("intro")));
    blocks.push_back (note_block ("other-systems", say ("systems-title"),
                                  source.notes.other_systems, say ("systems-empty")));
    blocks.push_back (note_block ("other", say ("other-title"), source.notes.other,
                                  say ("other-empty")));
    return section (words, "other", std::move (blocks));
}

/* --- The document ----------------------------------------------------- */

const char* const program {"GnuCash SE " GCSE_VERSION};

/* What a document is of when it is sent or kept. */
struct Composed
{
    json::object document;
    std::string fingerprint;
    std::string rules;      /* The stamp of the rules of processing. */
    size_t lines = 0;       /* For the most that a PDF may have. */
};

/* The rows and the paragraphs of a document. */
size_t
lines_of (const json::object& document)
{
    size_t lines = 0;
    auto sections {document.if_contains ("sections")};
    if (!sections || !sections->is_array ())
        return 0;
    for (const auto& one : sections->as_array ())
    {
        auto blocks {one.is_object () ? one.as_object ().if_contains ("blocks")
                                      : nullptr};
        if (!blocks || !blocks->is_array ())
            continue;
        for (const auto& block : blocks->as_array ())
        {
            ++lines;
            auto rows {block.is_object () ? block.as_object ().if_contains ("rows")
                                          : nullptr};
            if (rows && rows->is_array ())
                lines += rows->as_array ().size ();
        }
    }
    return lines;
}

gcse::Result<Composed>
compose (gcse::Company& company, const Config& config)
{
    if (!config.catalog)
        return std::unexpected (gcse::Error {
            "system-documentation.unavailable",
            "The server has no texts for the system documentation.", ""});
    Words words {config.catalog->documentation (), config.language};
    if (!words.there ())
        return std::unexpected (gcse::Error {
            "system-documentation.unavailable",
            "The server has no texts for the system documentation.", ""});
    auto source {read_source (company, config)};
    if (!source)
        return std::unexpected (source.error ());

    json::array sections;
    sections.push_back (system_section (words, *source));
    sections.push_back (chart_section (words, *source, config));
    sections.push_back (use_section (words, *source));
    sections.push_back (parts_section (words, *source));
    sections.push_back (vouchers_section (words, *source));
    sections.push_back (trail_section (words));
    sections.push_back (rules_section (words, *source));
    sections.push_back (archive_section (words, *source));
    sections.push_back (plain_section (words, "paper",
                                       {"print", "access", "encryption"}));
    sections.push_back (plain_section (
        words, "history", {"where", "what", "entered", "chain", "read"}));
    sections.push_back (other_section (words, *source));

    json::object of_company {
        {"name", source->info.name},
        {"organisation_number", source->info.organisation_number}};
    /* The fingerprint is of what the document says: not of the version of
     * the program, which is not a change of how the books are kept unless
     * the rules have another stamp. */
    json::object said {{"company", of_company},
                       {"rules", source->stamp},
                       {"sections", sections}};
    Composed composed;
    composed.fingerprint = gcse::sha256_hex (json::serialize (said));
    composed.rules = source->stamp;
    json::array about;
    about.push_back (json::object {{"label", words.of ("system", "program")},
                                   {"value", program}});
    about.push_back (json::object {{"label", words.of ("system", "rules")},
                                   {"value", source->stamp}});
    composed.document = json::object {{"title", words.top ("title")},
                                      {"language", config.language},
                                      {"own", words.top ("own")},
                                      {"company", std::move (of_company)},
                                      {"about", std::move (about)},
                                      {"sections", std::move (sections)}};
    composed.lines = lines_of (composed.document);
    return composed;
}

gcse::Result<gcse::SystemDocumentationVersion>
keep (gcse::Company& company, const Composed& composed, const char* reason)
{
    gcse::NewSystemDocumentation kept;
    kept.content = json::serialize (composed.document);
    kept.fingerprint = composed.fingerprint;
    kept.rules = composed.rules;
    kept.program = program;
    kept.reason = reason;
    return company.keep_system_documentation (kept);
}

/* Keep the document by itself, for @a reason: "posting" when no version has
 * been kept, "year-closed" when it says something else than the last one.
 * Whether one was kept. What it is called for has been done already, and is
 * not undone by this. */
bool
keep_by_itself (gcse::Company& company, const Config& config, const char* reason)
{
    auto versions {company.system_documentation_versions ()};
    if (!versions)
        return false;
    bool posting {std::string_view {reason} == "posting"};
    if (posting && !versions->empty ())
        return false;
    auto composed {compose (company, config)};
    if (!composed)
    {
        /* A server without the texts keeps none, and says so once a
         * posting. */
        log_event ({{"event", "error"},
                    {"code", composed.error ().code},
                    {"what", "system-documentation"}});
        return false;
    }
    if (!versions->empty () && versions->back ().fingerprint == composed->fingerprint)
        return false;
    auto kept {keep (company, *composed, reason)};
    if (!kept)
        log_event ({{"event", "error"},
                    {"code", kept.error ().code},
                    {"what", "system-documentation"}});
    return kept.has_value ();
}

/* --- The routes ------------------------------------------------------- */

const gcse::Error no_version {
    "system-documentation.not-found",
    "There is no such version of the system documentation.", ""};

std::optional<int64_t>
version_number (const std::string& text)
{
    int64_t number = 0;
    auto [end, failed] {
        std::from_chars (text.data (), text.data () + text.size (), number)};
    if (failed != std::errc {} || end != text.data () + text.size () || number < 1)
        return std::nullopt;
    return number;
}

json::object
told_version (const gcse::SystemDocumentationVersion& version)
{
    return gcse::to_told (version);
}

Response
too_large ()
{
    return problem (gcse::Error {"report.too-large",
                                 "The system documentation has more lines than "
                                 "can be made in one piece.", ""});
}

/* The document as it is now, and whether it is what was last kept. */
Made
get_document (const Context& context)
{
    auto pdf {as_pdf (context)};
    if (!pdf)
        return std::unexpected (pdf.error ());
    return [pdf = *pdf, &config = context.config] (gcse::Company& company)
    {
        auto composed {compose (company, config)};
        if (!composed)
            return problem (composed.error ());
        auto versions {company.system_documentation_versions ()};
        if (!versions)
            return problem (versions.error ());
        if (pdf)
        {
            if (composed->lines > pdf->lines)
                return too_large ();
            return pdf_answer (company, *pdf,
                               {"system-documentation", "system-documentation",
                                "", "", ""},
                               std::move (composed->document), {});
        }
        auto notes {company.system_documentation_notes ()};
        if (!notes)
            return problem (notes.error ());
        json::object body {{"document", std::move (composed->document)},
                           {"fingerprint", composed->fingerprint},
                           {"rules", composed->rules},
                           {"program", program},
                           {"changed",
                            versions->empty () ||
                                versions->back ().fingerprint != composed->fingerprint},
                           {"notes", gcse::to_told (*notes)}};
        if (!versions->empty ())
            body["kept"] = told_version (versions->back ());
        return json_response (200, body);
    };
}

Made
put_notes (const Context& context)
{
    auto wanted {
        gcse::from_request<gcse::SystemDocumentationNotes> (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    return [wanted = *wanted, etag = context.etag] (gcse::Company& company)
    {
        auto response {
            answer_with_etag (company.set_system_documentation_notes (wanted, etag))};
        response.changed = {"system-documentation", "history"};
        return response;
    };
}

Made
list_versions (const Context&)
{
    return [] (gcse::Company& company)
    {
        auto versions {company.system_documentation_versions ()};
        if (!versions)
            return problem (versions.error ());
        /* The latest first. */
        json::array items;
        for (auto version {versions->rbegin ()}; version != versions->rend ();
             ++version)
            items.push_back (told_version (*version));
        return json_response (200, json::object {{"items", std::move (items)}});
    };
}

/* Keep the document as it was looked at. */
Made
create_version (const Context& context)
{
    auto wanted {
        gcse::from_request<gcse::SystemDocumentationAsked> (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    if (wanted->fingerprint.empty ())
        return refuse (gcse::Error {
            "request.invalid",
            "Say which system documentation it is that is to be kept: its "
            "fingerprint, as it was when it was looked at.", "fingerprint"});
    return [fingerprint = wanted->fingerprint, base = context.company,
            &config = context.config] (gcse::Company& company)
    {
        auto composed {compose (company, config)};
        if (!composed)
            return problem (composed.error ());
        if (composed->fingerprint != fingerprint)
            return problem (gcse::Error {
                "system-documentation.changed",
                "The system documentation is not what it was when it was "
                "looked at. Look at it again.", "fingerprint"});
        auto kept {keep (company, *composed, "request")};
        if (!kept)
            return problem (kept.error ());
        auto response {json_response (201, told_version (*kept))};
        response.headers.emplace_back (
            "Location",
            base + "/system-documentation/versions/" + std::to_string (kept->number));
        response.changed = {"system-documentation", "history"};
        return response;
    };
}

/* A version as it was kept. */
Made
get_version (const Context& context)
{
    auto number {version_number (context.params[1])};
    if (!number)
        return refuse (no_version);
    auto pdf {as_pdf (context)};
    if (!pdf)
        return std::unexpected (pdf.error ());
    return [number = *number, pdf = *pdf] (gcse::Company& company)
    {
        auto kept {company.system_documentation_version (number)};
        if (!kept)
            return problem (kept.error ());
        boost::system::error_code failed;
        auto parsed = json::parse (kept->content, failed);
        if (failed || !parsed.is_object ())
        {
            /* Cannot be: the record is sealed, and was made here. */
            log_event ({{"event", "error"},
                        {"code", "system-documentation.unreadable"},
                        {"number", number}});
            return problem (500, "system-documentation.unreadable",
                            "The version of the system documentation cannot be "
                            "read.");
        }
        auto document = std::move (parsed.as_object ());
        auto told = told_version (kept->version);
        if (pdf)
        {
            if (lines_of (document) > pdf->lines)
                return too_large ();
            /* When it was kept, by the clock of the company. */
            told["kept_local"] = local_minute (kept->version.kept_at.seconds);
            document["kept"] = std::move (told);
            return pdf_answer (company, *pdf,
                               {"system-documentation", "system-documentation",
                                "v" + std::to_string (number), "", ""},
                               std::move (document), {});
        }
        told["document"] = std::move (document);
        return json_response (200, told);
    };
}

const Route table[] {
    {"GET", "/companies/{company}/system-documentation", "getSystemDocumentation",
     Permission::ReportsRead, false, false, false, get_document},
    {"PUT", "/companies/{company}/system-documentation/notes",
     "putSystemDocumentationNotes", Permission::SystemDocumentationWrite, true,
     false, true, put_notes},
    {"GET", "/companies/{company}/system-documentation/versions",
     "listSystemDocumentationVersions", Permission::ReportsRead, false, false, false,
     list_versions},
    {"POST", "/companies/{company}/system-documentation/versions",
     "createSystemDocumentationVersion", Permission::SystemDocumentationWrite,
     false, true, true, create_version},
    {"GET", "/companies/{company}/system-documentation/versions/{version}",
     "getSystemDocumentationVersion", Permission::ReportsRead, false, false, false,
     get_version},
};

} // namespace

std::span<const Route>
system_documentation_routes ()
{
    return table;
}

bool
keep_documentation_when_posted (gcse::Company& company, const Config& config)
{
    return keep_by_itself (company, config, "posting");
}

bool
keep_documentation_of_closed_year (gcse::Company& company, const Config& config)
{
    /* The first that is kept is kept as that, whatever set it off. */
    auto versions {company.system_documentation_versions ()};
    return keep_by_itself (company, config,
                           versions && versions->empty () ? "posting"
                                                          : "year-closed");
}

} // namespace gcse::http
