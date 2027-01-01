// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file catalog.hpp
 *  @brief What comes with the program as data: the charts of accounts
 *  that a company can start from (se/data/charts.json), the layouts of the
 *  reports (se/data/report-layouts/) and the boxes of the VAT return for
 *  the accounts of a chart (se/data/vat/), the fields of the tax forms and
 *  the accounts that belong to them (se/data/sru/), and what invoices are posted on
 *  (se/data/invoicing/). Read once, when the book host
 *  starts. Design: docs/design/10-reports-and-closing.md and 13-vat.md.
 */

#ifndef GCSE_CATALOG_HPP
#define GCSE_CATALOG_HPP

#include <gcse-core.hpp>
#include <bank-match.hpp>
#include <bank-statement.hpp>
#include <invoice-types.hpp>

#include <boost/json.hpp>

#include <expected>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace gcse::http
{

/** A text in the languages it is written in, by "sv" and "en". */
using Texts = std::map<std::string, std::string>;

/** The text in @a language, or else in any language there is. */
std::string in_language (const Texts& texts, const std::string& language);

struct ChartTemplate
{
    gcse::ChartSource source;
    Texts title;
    Texts description;
    /** Which of its accounts have a part to play, and the rules of
     *  invoicing and the layout that go with it (design 19). */
    gcse::chart::Facts facts;
    /** Whether a company can begin with it. An older edition is there to
     *  be changed from, and to say what a company that has it has. */
    bool to_begin_with = true;
};

/** A layout of the balance report and the result report, as its file
 *  (se/data/report-layouts/ID.json) describes it. */
struct LayoutEntry
{
    gcse::ReportLayout layout;
    Texts title;
};

/** The boxes of the VAT return for the accounts of a chart, as their file
 *  (se/data/vat/ID.json) describes them. */
struct VatEntry
{
    /** Accounts that get no box by themselves, and why not. */
    struct LeftOut
    {
        std::vector<std::string> accounts; ///< Their numbers.
        Texts why;
    };

    gcse::VatSuggestions suggestions;
    Texts title;
    std::vector<LeftOut> left_out;
};

class Catalog
{
public:
    /** Read the files in @a directory (share/gnucash/se). A directory
     *  without them is a catalog with nothing in it; a file that cannot
     *  be understood is refused, with why. */
    static std::expected<std::shared_ptr<const Catalog>, std::string>
    load (const std::string& directory);

    const std::vector<ChartTemplate>& charts () const { return m_charts; }
    const ChartTemplate* chart (const std::string& id) const;

    const std::vector<LayoutEntry>& layouts () const { return m_layouts; }
    const LayoutEntry* layout (const std::string& id) const;
    /** The layout to make a report with: the one asked for, or else the
     *  one for any chart of accounts ("by-type"), or else any; nothing if
     *  there are no layouts at all. */
    const LayoutEntry* layout_or_default (const std::string& id) const;

    const std::vector<VatEntry>& vat () const { return m_vat; }
    /** The boxes to suggest for a company: those that go with the chart it
     *  was created from, or else the first there are, since a chart that
     *  has come from elsewhere most often follows BAS; nothing if there are
     *  none at all. */
    const VatEntry* vat_for_chart (const std::string& chart) const;

    /** What the invoicing posts on for a chart that names no rules of its
     *  own: the first rules that there are; nothing if there are none. */
    const gcse::InvoicingRules* invoicing () const;
    /** The rules by their ids, for the charts that name theirs. */
    std::map<std::string, gcse::InvoicingRules> invoicing_by_id () const;
    /** What a company is told of the charts (Company::set_charts). */
    std::vector<gcse::chart::Facts> chart_facts () const;

    /** The files of banks that are known by their headings; there may be
     *  none, and then the columns of a file are found in what it holds or
     *  pointed out. */
    const std::vector<gcse::bank::Format>& bank_formats () const
    { return m_bank_formats; }
    /** How the lines of statements are held against the books: what the
     *  same file says, or as the program has it. */
    const gcse::bank::Matching& bank_matching () const { return m_bank_matching; }

    /** The fields of the tax forms, each from a period on
     *  (se/data/sru/forms/). */
    const std::vector<gcse::sru::Form>& tax_forms () const { return m_tax_forms; }
    /** Which field of a tax form the accounts of a chart belong to
     *  (se/data/sru/). */
    const std::vector<gcse::sru::Table>& tax_form_tables () const
    { return m_tax_form_tables; }
    /** The table to suggest codes from for a company with the form: the one
     *  that goes with the chart it was created from, or else the first of
     *  the form, since a chart that has come from elsewhere most often
     *  follows BAS; nothing if there is none of the form. */
    const gcse::sru::Table* tax_form_table (const std::string& chart,
                                            std::string_view form) const;

    /** What is suggested for the accounts of the chart @a from that the
     *  chart @a to does not have (se/data/charts/replacements/FROM--TO.json);
     *  nothing if there is no such file. Design 19. */
    std::vector<gcse::chart::Replacement>
    replacements (const std::string& from, const std::string& to) const;

    /** The texts of the system documentation
     *  (se/data/system-documentation/texts.json) by language, as the file
     *  has them; nothing in it if there is no such file. Design 25. */
    const boost::json::object& documentation () const { return m_documentation; }
    /** The stamp of the rules of processing: the first twelve characters of
     *  the SHA-256 of their texts, in every language. */
    const std::string& documentation_stamp () const
    { return m_documentation_stamp; }

    /** The layout for any chart of accounts. */
    static constexpr const char* default_layout = "by-type";

private:
    std::vector<ChartTemplate> m_charts;
    std::vector<LayoutEntry> m_layouts;
    std::vector<VatEntry> m_vat;
    std::vector<gcse::InvoicingRules> m_invoicing;
    std::vector<gcse::bank::Format> m_bank_formats;
    gcse::bank::Matching m_bank_matching;
    std::vector<gcse::sru::Form> m_tax_forms;
    std::vector<gcse::sru::Table> m_tax_form_tables;
    std::map<std::pair<std::string, std::string>,
             std::vector<gcse::chart::Replacement>> m_replacements;
    boost::json::object m_documentation;
    std::string m_documentation_stamp;
};

} // namespace gcse::http

#endif /* GCSE_CATALOG_HPP */
