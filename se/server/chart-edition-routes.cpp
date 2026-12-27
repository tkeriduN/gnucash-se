// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file chart-edition-routes.cpp
 *  @brief The routes of the change of the chart of accounts to another
 *  edition: what it would do, and doing it. Design:
 *  docs/design/19-chart-editions.md.
 */

#include "routes.hpp"

#include "catalog.hpp"

namespace gcse::http
{

namespace
{

/* What the change is made from: the chart that is asked for, the one that
 * the company has now if the server knows it, and what the server suggests
 * for the accounts that are in the one and not in the other. */
gcse::Result<gcse::ChartEditionSource>
source_for (gcse::Company& company, const Config& config,
            const std::string& wanted)
{
    const auto* to {config.catalog ? config.catalog->chart (wanted) : nullptr};
    /* An older edition is there to be changed from, not to. */
    if (!to || !to->to_begin_with)
        return std::unexpected (gcse::Error {
            "chart.template-unknown",
            "There is no such chart of accounts to change to.", "template"});
    auto info {company.info ()};
    if (!info)
        return std::unexpected (info.error ());
    gcse::ChartEditionSource source {to->source, std::nullopt, {}};
    if (const auto* from {config.catalog->chart (chart_now (*info))})
    {
        source.from = from->source;
        source.replacements =
            config.catalog->replacements (from->source.id, to->source.id);
    }
    return source;
}

/* Whether a text has the form of a day: 2027-01-01. */
bool
written_as_a_day (const std::string& text)
{
    if (text.size () != 10)
        return false;
    for (size_t at = 0; at < text.size (); ++at)
        if (at == 4 || at == 7 ? text[at] != '-' : text[at] < '0' || text[at] > '9')
            return false;
    return true;
}

/* What the change would do. */
Made
get_plan (const Context& context)
{
    auto wanted {query (context, "template")};
    if (wanted.empty ())
        return bad_query ("template", "The chart of accounts to change to is needed.");
    auto day {query (context, "from")};
    if (!written_as_a_day (day))
        return bad_query ("from", "The first day of the new edition is needed, "
                                  "as 2027-01-01.");
    return [wanted, day, &config = context.config] (gcse::Company& company)
    {
        auto source {source_for (company, config, wanted)};
        if (!source)
            return problem (source.error ());
        return answer (company.chart_edition_plan (*source, day));
    };
}

/* Do it, as it was looked at. */
Made
change (const Context& context)
{
    auto wanted {read_chart_edition_request (context.request.body)};
    if (!wanted)
        return refuse (wanted.error ());
    return [wanted = *wanted, &config = context.config] (gcse::Company& company)
    {
        auto source {source_for (company, config, wanted.chart_template)};
        if (!source)
            return problem (source.error ());
        auto done {company.change_chart_edition (*source, wanted.from,
                                                 wanted.choices,
                                                 wanted.plan_etag)};
        auto response {answer (done)};
        if (done)
            response.changed = {"accounts", "company", "vouchers",
                                "voucher-templates", "vat", "sru", "history"};
        return response;
    };
}

const Route table[] {
    {"GET", "/companies/{company}/chart-edition", "getChartEditionPlan",
     Permission::AccountsRead, false, false, false, get_plan},
    {"POST", "/companies/{company}/chart-edition", "changeChartEdition",
     Permission::ChartChange, false, true, true, change},
};

} // namespace

std::span<const Route>
chart_edition_routes ()
{
    return table;
}

} // namespace gcse::http
