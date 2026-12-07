// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file catalog.hpp
 *  @brief What comes with the program as data: the charts of accounts
 *  that a company can start from (se/data/charts.json). Read once, when
 *  the book host starts. Design: docs/design/10-rapporter-och-bokslut.md.
 */

#ifndef GCSE_CATALOG_HPP
#define GCSE_CATALOG_HPP

#include <gcse-core.hpp>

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

private:
    std::vector<ChartTemplate> m_charts;
};

} // namespace gcse::http

#endif /* GCSE_CATALOG_HPP */
