// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "json-io.hpp"

#include <http-message.hpp>

#include <cstdio>
#include <ctime>
#include <set>
#include <utility>

namespace json = boost::json;

namespace gcse::http
{

namespace
{

void
put (json::object& object, const char* key, const std::string& value)
{
    if (!value.empty ())
        object[key] = value;
}

json::object
line_json (const gcse::VoucherLine& line)
{
    json::object object {{"account", line.account},
                         {"account_number", line.account_number},
                         {"account_name", line.account_name},
                         {"amount", line.amount}};
    put (object, "foreign_amount", line.foreign_amount);
    put (object, "text", line.text);
    if (!line.objects.empty ())
    {
        json::array objects;
        for (const auto& one : line.objects)
        {
            json::object made {{"dimension", one.dimension}, {"code", one.code}};
            put (made, "name", one.name);
            put (made, "dimension_name", one.dimension_name);
            objects.push_back (std::move (made));
        }
        object["objects"] = std::move (objects);
    }
    return object;
}

/* Reads the fields of one object, and remembers the first thing that is
 * wrong with it. */
class ObjectReader
{
public:
    ObjectReader (const json::value& value, std::string prefix = "")
        : m_prefix {std::move (prefix)}
    {
        if (value.is_object ())
            m_object = &value.as_object ();
        else
            fail ("", "A JSON object is expected.");
    }

    /** A text; empty if the field is absent and not required. */
    std::string string (const char* key, bool required, size_t longest = 1000)
    {
        auto found {find (key, required)};
        if (!found)
            return "";
        if (!found->is_string ())
        {
            fail (key, "A text is expected.");
            return "";
        }
        std::string text {found->as_string ()};
        if (text.size () > longest)
            fail (key, "The text is too long.");
        return text;
    }

    std::optional<std::string> optional_string (const char* key,
                                                size_t longest = 1000)
    {
        m_seen.insert (key);
        if (!m_object || !m_object->contains (key))
            return std::nullopt;
        return string (key, true, longest);
    }

    std::optional<bool> optional_bool (const char* key)
    {
        auto found {find (key, false)};
        if (!found)
            return std::nullopt;
        if (!found->is_bool ())
        {
            fail (key, "true or false is expected.");
            return std::nullopt;
        }
        return found->as_bool ();
    }

    /** A whole number from @a lowest to @a highest. */
    std::optional<int64_t> optional_int (const char* key, int64_t lowest,
                                         int64_t highest)
    {
        auto found {find (key, false)};
        if (!found)
            return std::nullopt;
        if (!found->is_int64 () || found->as_int64 () < lowest ||
            found->as_int64 () > highest)
        {
            fail (key, "A whole number from " + std::to_string (lowest) + " to " +
                           std::to_string (highest) + " is expected.");
            return std::nullopt;
        }
        return found->as_int64 ();
    }

    const json::array* array (const char* key, bool required)
    {
        auto found {find (key, required)};
        if (!found)
            return nullptr;
        if (!found->is_array ())
        {
            fail (key, "A list is expected.");
            return nullptr;
        }
        return &found->as_array ();
    }

    /** Refuse a field that was not asked for. */
    void no_others ()
    {
        if (m_object && !m_error)
            for (const auto& member : *m_object)
                if (!m_seen.contains (std::string {member.key ()}))
                {
                    fail (std::string {member.key ()}.c_str (),
                          "There is no such field.");
                    break;
                }
    }

    /** Whether all is well, and no field is one that was not asked for. */
    bool finish ()
    {
        no_others ();
        return !m_error;
    }

    std::string field (const std::string& key) const
    {
        return m_prefix.empty () || key.empty ()
                   ? m_prefix + key
                   : m_prefix + "." + key;
    }

    void fail (const char* key, const std::string& message)
    {
        if (!m_error)
            m_error = gcse::Error {"request.invalid", message, field (key)};
    }

    void take (const std::optional<gcse::Error>& error)
    {
        if (!m_error && error)
            m_error = error;
    }

    const std::optional<gcse::Error>& error () const { return m_error; }

private:
    const json::value* find (const char* key, bool required)
    {
        m_seen.insert (key);
        if (!m_object)
            return nullptr;
        auto found {m_object->if_contains (key)};
        if (!found && required)
            fail (key, "The field is needed.");
        return found;
    }

    const json::object* m_object {};
    std::string m_prefix;
    std::set<std::string> m_seen;
    std::optional<gcse::Error> m_error;
};

/* The body as JSON. Nesting is limited: the deepest thing the API takes
 * is an object with a list of objects. */
std::expected<json::value, gcse::Error>
parse (const std::string& body)
{
    json::parse_options options;
    options.max_depth = 16;
    boost::system::error_code failure;
    auto value = json::parse (body, failure, {}, options);
    if (failure)
        return std::unexpected (gcse::Error {
            "request.invalid", "The body is not JSON: " + failure.message (), ""});
    return value;
}

template <typename T, typename Fill>
Read<T>
read (const std::string& body, Fill&& fill)
{
    auto value {parse (body)};
    if (!value)
        return std::unexpected (value.error ());
    ObjectReader reader {*value};
    T result {};
    fill (reader, result);
    if (!reader.finish ())
        return std::unexpected (*reader.error ());
    return result;
}

} // namespace

/* --- Out -------------------------------------------------------------- */

json::object
to_json (const gcse::CompanyInfo& company)
{
    char start[8];
    std::snprintf (start, sizeof start, "%02d-%02d",
                   company.fiscal_year_start_month % 100,
                   company.fiscal_year_start_day % 100);
    json::object object {{"id", company.id},
                         {"name", company.name},
                         {"currency", company.currency},
                         {"language", company.language},
                         {"fiscal_year_start", start},
                         {"default_series", company.default_series},
                         {"deferral", company.deferral},
                         {"etag", company.etag}};
    put (object, "organisation_number", company.organisation_number);
    put (object, "lock_date", company.lock_date);
    put (object, "report_layout", company.report_layout);
    put (object, "chart_template", company.chart_template);
    if (!company.chart_editions.empty ())
    {
        json::array editions;
        for (const auto& one : company.chart_editions)
            editions.push_back (
                json::object {{"from", one.from}, {"chart_template", one.chart}});
        object["chart_editions"] = std::move (editions);
    }
    put (object, "legal_form", company.legal_form);
    put (object, "vat_period", company.vat.period);
    put (object, "vat_start", company.vat.start);
    if (company.vat.above_40_million)
        object["vat_above_40_million"] = true;
    put (object, "vat_settlement_account", company.vat.settlement_account);
    put (object, "vat_rounding_account", company.vat.rounding_account);
    return object;
}

json::object
to_json (const gcse::Series& series)
{
    return {{"code", series.code},
            {"description", series.description},
            {"period_type", series.period_type},
            {"is_default", series.is_default}};
}

json::object
to_json (const gcse::Account& account)
{
    json::object object {{"id", account.id},
                         {"number", account.number},
                         {"name", account.name},
                         {"type", account.type},
                         {"currency", account.currency},
                         {"placeholder", account.placeholder},
                         {"hidden", account.hidden},
                         {"etag", account.etag}};
    put (object, "parent", account.parent);
    put (object, "description", account.description);
    put (object, "vat_box", account.vat_box);
    put (object, "reporting_code", account.reporting_code);
    if (!account.earlier_names.empty ())
    {
        json::array names;
        for (const auto& one : account.earlier_names)
            names.push_back (json::object {{"until", one.until}, {"name", one.name}});
        object["earlier_names"] = std::move (names);
    }
    put (object, "left_chart", account.left_chart);
    put (object, "replaced_by", account.replaced_by);
    return object;
}

/* Who struck a document out, when and why. */
static void
put_strike (json::object& object, const std::string& by, int64_t at,
            const std::string& reason)
{
    put (object, "struck_by", by);
    object["struck_at"] = rfc3339 (at);
    put (object, "reason", reason);
}

json::object
to_json (const gcse::Voucher& voucher)
{
    json::array lines;
    for (const auto& line : voucher.lines)
        lines.push_back (line_json (line));
    json::object object {{"id", voucher.id},
                         {"date", voucher.date},
                         {"text", voucher.text},
                         {"series", voucher.series},
                         {"posted", voucher.posted},
                         {"voided", voucher.voided},
                         {"entered_at", rfc3339 (voucher.entered)},
                         {"sequence", voucher.sequence},
                         {"lines", std::move (lines)},
                         {"etag", voucher.etag}};
    if (voucher.posted)
    {
        put (object, "period", voucher.period);
        if (voucher.number > 0)
            object["number"] = voucher.number;
        put (object, "voucher", voucher.voucher);
    }
    put (object, "corrects", voucher.corrects);
    put (object, "corrected_by", voucher.corrected_by);
    put (object, "replaces", voucher.replaces);
    put (object, "signature", voucher.signature);
    put (object, "reason", voucher.reason);
    put (object, "vat_period", voucher.vat_period);
    put (object, "vat_transfer", voucher.vat_transfer);
    if (!voucher.bank_lines.empty ())
    {
        json::array lines;
        for (const auto& line : voucher.bank_lines)
            lines.emplace_back (line);
        object["bank_lines"] = std::move (lines);
    }
    if (voucher.origin)
    {
        json::object origin;
        origin["import"] = voucher.origin->import;
        put (origin, "program", voucher.origin->program);
        put (origin, "voucher", voucher.origin->voucher);
        put (origin, "entered", voucher.origin->entered);
        put (origin, "signature", voucher.origin->signature);
        object["origin"] = std::move (origin);
    }
    if (voucher.of)
    {
        json::object of {{"kind", voucher.of->kind}, {"id", voucher.of->id}};
        put (of, "number", voucher.of->number);
        object["of"] = std::move (of);
    }
    if (!voucher.documents.empty ())
    {
        json::array documents;
        for (const auto& document : voucher.documents)
        {
            json::object one {{"id", document.id},
                              {"name", document.name},
                              {"kind", document.kind},
                              {"size", document.size},
                              {"struck", document.struck}};
            if (document.struck)
                put_strike (one, document.struck_by, document.struck_at,
                            document.reason);
            documents.push_back (std::move (one));
        }
        object["documents"] = std::move (documents);
    }
    return object;
}

json::object
to_json (const gcse::Document& document)
{
    json::object object {{"id", document.id},
                         {"number", document.number},
                         {"name", document.name},
                         {"kind", document.kind},
                         {"shown", gcse::is_shown_by_browsers (document.kind)},
                         {"size", document.size},
                         {"sha256", document.sha256},
                         {"added_at", rfc3339 (document.added)},
                         {"etag", document.etag}};
    put (object, "note", document.note);
    put (object, "added_by", document.added_by);
    if (document.import > 0)
        object["import"] = document.import;
    put (object, "invoice", document.invoice);
    put (object, "bank_statement", document.bank_statement);
    json::array vouchers;
    for (const auto& voucher : document.vouchers)
    {
        json::object one {{"id", voucher.id},
                          {"date", voucher.date},
                          {"text", voucher.text},
                          {"posted", voucher.posted},
                          {"struck", voucher.struck}};
        put (one, "voucher", voucher.voucher);
        if (voucher.struck)
            put_strike (one, voucher.struck_by, voucher.struck_at, voucher.reason);
        vouchers.push_back (std::move (one));
    }
    object["vouchers"] = std::move (vouchers);
    if (!document.same_file.empty ())
        object["same_file"] = json::array (document.same_file.begin (),
                                           document.same_file.end ());
    return object;
}

json::object
to_json (const gcse::VoucherTemplate& made)
{
    json::array lines;
    for (const auto& line : made.lines)
    {
        json::object object {{"account", line.account}, {"share", line.share}};
        put (object, "account_number", line.account_number);
        put (object, "account_name", line.account_name);
        put (object, "side", line.side);
        put (object, "value", line.value);
        put (object, "text", line.text);
        lines.push_back (std::move (object));
    }
    json::object object {{"id", made.id},
                         {"name", made.name},
                         {"text", made.text},
                         {"lines", std::move (lines)},
                         {"etag", made.etag}};
    put (object, "series", made.series);
    return object;
}

json::object
to_json (const gcse::LockPlan& plan)
{
    json::array groups;
    for (const auto& group : plan.groups)
        groups.push_back (json::object {{"series", group.series},
                                        {"period", group.period},
                                        {"count", group.count},
                                        {"first_number", group.first_number}});
    json::array closings;
    for (const auto& end : plan.cash_closings)
        closings.emplace_back (end);
    return {{"date", plan.date},
            {"total", plan.total},
            {"groups", std::move (groups)},
            {"cash_closings", std::move (closings)},
            {"etag", plan.etag}};
}

json::object
to_json (const gcse::ChartLoaded& loaded)
{
    json::array skipped;
    for (const auto& number : loaded.skipped)
        skipped.emplace_back (number);
    return {{"template", loaded.template_id},
            {"accounts", loaded.accounts},
            {"skipped", std::move (skipped)}};
}

/* Hundredths as an amount: "-1234.50". */
static std::string
hundredths (int64_t value)
{
    auto whole {value < 0 ? -(value / 100) : value / 100};
    auto rest {value < 0 ? -(value % 100) : value % 100};
    char text[32];
    std::snprintf (text, sizeof text, "%s%lld.%02d", value < 0 ? "-" : "",
                   static_cast<long long> (whole), static_cast<int> (rest));
    return text;
}

json::object
to_json (const gcse::ChartEditionPlan& plan)
{
    json::object object {{"template", plan.chart},
                         {"from", plan.from},
                         {"checksum", plan.checksum},
                         {"from_known", plan.plan.from_known},
                         {"balances_movable", plan.balances_movable},
                         {"currency", plan.currency},
                         {"etag", plan.etag}};
    put (object, "report_layout", plan.report_layout);

    json::array added;
    for (const auto& one : plan.plan.added)
    {
        const auto& account {one.account};
        json::object item {{"key", gcse::chart::key (account)},
                           {"name", account.name},
                           {"type", account.type},
                           {"heading", account.heading}};
        put (item, "number", account.number);
        put (item, "parent", account.parent);
        put (item, "vat_box", account.vat_box);
        put (item, "reporting_code", account.reporting_code);
        added.push_back (std::move (item));
    }
    object["added"] = std::move (added);

    json::array names;
    for (const auto& one : plan.plan.names)
    {
        json::object item {{"account", one.id},
                           {"key", one.key},
                           {"old_name", one.old_name},
                           {"new_name", one.new_name},
                           {"only_number", one.only_number}};
        put (item, "number", one.number);
        names.push_back (std::move (item));
    }
    object["names"] = std::move (names);

    json::array places;
    for (const auto& one : plan.plan.places)
    {
        json::object item {{"account", one.id}, {"key", one.key}};
        put (item, "from", one.from);
        put (item, "to", one.to);
        places.push_back (std::move (item));
    }
    object["places"] = std::move (places);

    json::array types;
    for (const auto& one : plan.plan.types)
        types.push_back (json::object {{"account", one.id},
                                       {"key", one.key},
                                       {"old_type", one.old_type},
                                       {"new_type", one.new_type},
                                       {"changed", one.changed}});
    object["types"] = std::move (types);

    json::array gone;
    for (const auto& one : plan.plan.gone)
    {
        json::object item {{"account", one.id},
                           {"key", one.key},
                           {"name", one.name},
                           {"heading", one.heading},
                           {"used", one.used},
                           {"hidden", one.hidden}};
        if (one.balance_sheet && !one.heading)
            item["balance"] = hundredths (one.balance);
        if (one.suggested)
            item["suggested"] = json::object {{"by", one.suggested->by},
                                              {"because", one.suggested->because},
                                              {"look", one.suggested->look}};
        gone.push_back (std::move (item));
    }
    object["gone"] = std::move (gone);

    json::array back;
    for (const auto& one : plan.plan.back)
        back.push_back (json::object {{"account", one.id},
                                      {"key", one.key},
                                      {"name", one.name}});
    object["back"] = std::move (back);

    json::array own;
    for (const auto& one : plan.plan.own)
        own.push_back (json::object {{"account", one.id},
                                     {"key", one.key},
                                     {"name", one.name},
                                     {"heading", one.heading},
                                     {"used", one.used},
                                     {"hidden", one.hidden}});
    object["own"] = std::move (own);

    json::array look;
    for (const auto& one : plan.plan.look)
    {
        json::object item {{"kind", one.kind}, {"id", one.id},
                           {"account", one.account}};
        put (item, "name", one.name);
        look.push_back (std::move (item));
    }
    object["look"] = std::move (look);
    return object;
}

json::object
to_json (const gcse::ChartEditionDone& done)
{
    json::object object {{"template", done.chart},
                         {"from", done.from},
                         {"added", done.added},
                         {"renamed", done.renamed},
                         {"moved", done.moved},
                         {"retyped", done.retyped},
                         {"hidden", done.hidden},
                         {"left", done.left},
                         {"back", done.back}};
    put (object, "voucher", done.voucher);
    return object;
}

json::object
to_json (const gcse::SieCheck& check)
{
    auto texts {[] (const std::vector<std::string>& from)
                {
                    json::array array;
                    for (const auto& text : from)
                        array.emplace_back (text);
                    return array;
                }};
    json::array years;
    for (const auto& year : check.years)
        years.push_back (json::object {{"start", year.start}, {"end", year.end}});
    json::array names;
    for (const auto& name : check.other_names)
        names.push_back (json::object {{"number", name.number},
                                       {"here", name.here},
                                       {"in_file", name.in_file}});
    json::array series;
    for (const auto& one : check.series)
    {
        json::object object {{"in_file", one.in_file},
                             {"code", one.code},
                             {"is_new", one.is_new},
                             {"vouchers", one.vouchers},
                             {"renumbered", one.renumbered}};
        if (one.first > 0)
        {
            object["first"] = one.first;
            object["last"] = one.last;
        }
        put (object, "gaps", one.gaps);
        put (object, "voided", one.voided);
        series.push_back (std::move (object));
    }
    json::array entries;
    for (const auto& one : check.balance_entries)
        entries.push_back (json::object {{"series", one.series},
                                         {"number", one.number},
                                         {"date", one.date},
                                         {"origin", one.origin},
                                         {"rows", one.rows},
                                         {"debit", one.debit}});
    const auto& done {check.reconciliation};
    json::array differences;
    for (const auto& one : done.differences)
        differences.push_back (json::object {{"account", one.account},
                                             {"in_file", one.in_file},
                                             {"here", one.here}});
    json::object reconciliation {{"closing", done.closing},
                                 {"compared", done.compared},
                                 {"differing", done.differing},
                                 {"differences", std::move (differences)},
                                 {"opening", done.opening},
                                 {"opening_differing", done.opening_differing}};
    json::array not_read;
    for (const auto& one : check.not_read)
    {
        json::object object {{"what", one.what}, {"count", one.count}};
        put (object, "record", one.record);
        not_read.push_back (std::move (object));
    }
    json::array counts;
    for (const auto& one : check.finding_counts)
        counts.push_back (json::object {{"code", one.code},
                                        {"weight", one.weight},
                                        {"effect", one.effect},
                                        {"count", one.count}});
    json::array findings;
    for (const auto& finding : check.findings)
    {
        json::object object {{"weight", finding.weight}, {"code", finding.code}};
        if (finding.line > 0)
            object["line"] = finding.line;
        put (object, "detail", finding.detail);
        findings.push_back (std::move (object));
    }
    json::object object {{"sha256", check.sha256},
                         {"encoding", check.encoding},
                         {"encoding_certain", check.encoding_certain},
                         {"samples", texts (check.samples)},
                         {"kind", check.kind},
                         {"kind_reason", check.kind_reason},
                         {"has_vouchers", check.has_vouchers},
                         {"years", std::move (years)},
                         {"accounts", check.accounts},
                         {"new_accounts", check.new_accounts},
                         {"hidden_accounts", check.hidden_accounts},
                         {"shown_accounts", check.shown_accounts},
                         {"other_names", std::move (names)},
                         {"series", std::move (series)},
                         {"vouchers", check.vouchers},
                         {"balance_vouchers", check.balance_vouchers},
                         {"balance_entries", std::move (entries)},
                         {"in_posted_period", check.in_posted_period},
                         {"reconciliation", std::move (reconciliation)},
                         {"changed_rows", json::object {
                              {"added", check.rows_added},
                              {"removed", check.rows_removed}}},
                         {"not_read", std::move (not_read)},
                         {"findings", std::move (findings)},
                         {"more_findings", check.more_findings},
                         {"finding_counts", std::move (counts)},
                         {"stopped", check.stopped},
                         {"to_confirm", check.to_confirm},
                         {"etag", check.etag}};
    if (check.type > 0)
        object["type"] = check.type;
    put (object, "program", check.program);
    put (object, "program_version", check.program_version);
    put (object, "written", check.written);
    put (object, "company", check.company);
    put (object, "organisation_number", check.organisation_number);
    put (object, "difference", check.difference);
    put (object, "difference_account", check.difference_account);
    put (object, "lock_date", check.lock_date);
    put (object, "open_day", check.open_day);
    return object;
}

json::object
to_json (const gcse::SieImport& made)
{
    json::object object {{"number", made.number},
                         {"imported_at", rfc3339 (made.time)},
                         {"kind", made.kind},
                         {"file_name", made.file_name},
                         {"sha256", made.sha256},
                         {"vouchers", made.vouchers},
                         {"balance_vouchers", made.balance_vouchers},
                         {"accounts", made.accounts}};
    put (object, "imported_by", made.imported_by);
    put (object, "document", made.document);
    put (object, "program", made.program);
    put (object, "start", made.start);
    put (object, "end", made.end);
    put (object, "series", made.series);
    return object;
}

json::object
to_json (const gcse::SieExport& made)
{
    json::object object {{"type", made.type},
                         {"file_name", made.file_name},
                         {"year", to_json (made.year)},
                         {"posted_only", made.posted_only},
                         {"accounts", made.accounts},
                         {"vouchers", made.vouchers},
                         {"voided", made.voided},
                         {"preliminary", made.preliminary},
                         {"objects", made.objects},
                         {"replaced", made.replaced},
                         {"size", made.bytes.size ()}};
    if (made.previous)
        object["previous"] = to_json (*made.previous);
    json::array remarks;
    for (const auto& remark : made.remarks)
        remarks.push_back (json::object {{"code", remark.code},
                                         {"detail", remark.detail}});
    object["remarks"] = std::move (remarks);
    return object;
}

json::object
to_json (const gcse::LockOutcome& outcome)
{
    return {{"date", outcome.date}, {"posted", outcome.posted}};
}

json::object
to_json (const gcse::Overdue& overdue)
{
    json::object object {{"cash", overdue.cash}, {"other", overdue.other}};
    put (object, "oldest", overdue.oldest);
    return object;
}

json::object
to_json (const gcse::Correction& correction)
{
    json::object object {{"correction", to_json (correction.correction)}};
    if (correction.replacement)
        object["replacement"] = to_json (*correction.replacement);
    return object;
}

json::object
to_json (const gcse::FiscalYear& year)
{
    json::object object {{"key", year.key},
                         {"start", year.start},
                         {"end", year.end},
                         {"stored", year.stored},
                         {"closed", year.closed}};
    put (object, "closed_by", year.closed_by);
    return object;
}

json::object
to_json (const gcse::Event& event)
{
    json::object object {{"number", event.number},
                         {"at", rfc3339 (event.time)},
                         {"type", event.type},
                         {"text", event.text}};
    put (object, "signature", event.signature);
    return object;
}

json::object
to_json (const gcse::Issue& issue)
{
    json::object object {{"code", issue.code}};
    put (object, "series", issue.series);
    put (object, "period", issue.period);
    if (issue.number != 0)
        object["number"] = issue.number;
    put (object, "voucher", issue.voucher);
    put (object, "document", issue.document);
    return object;
}

json::object
to_json (const gcse::TrialBalance& balance)
{
    json::array rows;
    for (const auto& row : balance.rows)
        rows.push_back (json::object {{"account", row.account},
                                      {"number", row.number},
                                      {"name", row.name},
                                      {"type", row.type},
                                      {"opening", row.opening},
                                      {"debit", row.debit},
                                      {"credit", row.credit},
                                      {"closing", row.closing}});
    return {{"from", balance.from},
            {"to", balance.to},
            {"currency", balance.currency},
            {"rows", std::move (rows)},
            {"debit", balance.debit},
            {"credit", balance.credit}};
}

namespace
{

json::array
ledger_lines (const std::vector<gcse::LedgerLine>& lines)
{
    json::array array;
    for (const auto& line : lines)
    {
        json::array counter;
        for (const auto& number : line.counter_accounts)
            counter.emplace_back (number);
        json::object object {{"voucher_id", line.voucher_id},
                             {"date", line.date},
                             {"text", line.text},
                             {"amount", line.amount},
                             {"balance", line.balance},
                             {"series", line.series},
                             {"sequence", line.sequence},
                             {"entered_at", rfc3339 (line.entered)},
                             {"posted", line.posted},
                             {"counter_accounts", std::move (counter)}};
        put (object, "voucher", line.voucher);
        if (line.number > 0)
            object["number"] = line.number;
        put (object, "foreign_amount", line.foreign_amount);
        array.push_back (std::move (object));
    }
    return array;
}

} // namespace

json::object
to_json (const gcse::Ledger& ledger)
{
    json::object object {{"account", to_json (ledger.account)},
                         {"from", ledger.from},
                         {"to", ledger.to},
                         {"opening", ledger.opening},
                         {"debit", ledger.debit},
                         {"credit", ledger.credit},
                         {"closing", ledger.closing},
                         {"lines", ledger_lines (ledger.lines)}};
    put (object, "next", ledger.next);
    return object;
}

json::object
to_json (const gcse::GeneralLedger& ledger)
{
    json::array accounts;
    for (const auto& section : ledger.accounts)
    {
        json::object object {{"account", to_json (section.account)},
                             {"opening", section.opening},
                             {"debit", section.debit},
                             {"credit", section.credit},
                             {"closing", section.closing},
                             {"lines", ledger_lines (section.lines)}};
        if (section.continued)
            object["continued"] = true;
        if (section.more)
            object["more"] = true;
        accounts.push_back (std::move (object));
    }
    json::object object {{"from", ledger.from},
                         {"to", ledger.to},
                         {"currency", ledger.currency},
                         {"accounts", std::move (accounts)}};
    put (object, "next", ledger.next);
    return object;
}

json::object
to_json (const gcse::Report& report)
{
    json::array columns;
    for (const auto& column : report.columns)
    {
        json::object object {{"id", column.id}, {"to", column.to}};
        put (object, "from", column.from);
        columns.push_back (std::move (object));
    }
    auto amounts {[] (const std::vector<std::string>& values)
                  {
                      json::array array;
                      for (const auto& value : values)
                          array.emplace_back (value);
                      return array;
                  }};
    json::array rows;
    for (const auto& row : report.rows)
    {
        json::object object {{"kind", row.kind},
                             {"level", row.level},
                             {"label", row.label},
                             {"amounts", amounts (row.amounts)}};
        put (object, "id", row.id);
        put (object, "account", row.account);
        put (object, "number", row.number);
        rows.push_back (std::move (object));
    }
    json::object object {{"report", report.kind},
                         {"layout", report.layout},
                         {"from", report.from},
                         {"to", report.to},
                         {"currency", report.currency},
                         {"posted_only", report.posted_only},
                         {"columns", std::move (columns)},
                         {"rows", std::move (rows)}};
    if (!report.difference.empty ())
        object["difference"] = amounts (report.difference);
    return object;
}

json::object
to_json (const gcse::VatBoxSuggestion& suggestion)
{
    json::object object {{"account", suggestion.account},
                         {"number", suggestion.number},
                         {"name", suggestion.name},
                         {"suggested", suggestion.suggested}};
    put (object, "current", suggestion.current);
    return object;
}

/* Whole kronor; an amount is text here too. */
json::object
to_json (const gcse::VatReturn& made)
{
    json::array boxes;
    for (const auto& [number, declared] : made.declared)
        boxes.push_back (json::object {{"number", number},
                                       {"declared", std::to_string (declared)}});
    json::object object {{"number", made.number},
                         {"made_at", rfc3339 (made.made)},
                         {"organisation_number", made.organisation_number},
                         {"sha256", made.sha256},
                         {"boxes", std::move (boxes)}};
    put (object, "made_by", made.made_by);
    put (object, "voucher", made.voucher);
    return object;
}

json::object
to_json (const gcse::VatPeriod& period)
{
    json::array returns;
    for (const auto& made : period.returns)
        returns.push_back (to_json (made));
    json::object object {{"key", period.key},
                         {"start", period.start},
                         {"end", period.end},
                         {"ended", period.ended},
                         {"state", period.state},
                         {"to_pay", std::to_string (period.to_pay)},
                         {"returns", std::move (returns)}};
    put (object, "due", period.due);
    return object;
}

namespace
{

json::array
vat_accounts (const std::vector<gcse::VatAccount>& accounts)
{
    json::array array;
    for (const auto& account : accounts)
        array.push_back (json::object {{"account", account.account},
                                       {"number", account.number},
                                       {"name", account.name},
                                       {"amount", account.amount}});
    return array;
}

json::array
vat_vouchers (const std::vector<gcse::VatVoucher>& vouchers)
{
    json::array array;
    for (const auto& voucher : vouchers)
    {
        json::object object {{"id", voucher.id},
                             {"date", voucher.date},
                             {"text", voucher.text},
                             {"posted", voucher.posted}};
        put (object, "voucher", voucher.voucher);
        array.push_back (std::move (object));
    }
    return array;
}

json::object
filing_json (const gcse::VatFiling& filing)
{
    json::array hindrances;
    for (const auto& hindrance : filing.hindrances)
        hindrances.push_back (json::object {{"code", hindrance.code},
                                            {"detail", hindrance.message}});
    json::object object {{"hindrances", std::move (hindrances)},
                         {"to_post", filing.to_post},
                         {"transfer", vat_accounts (filing.transfer)},
                         {"etag", filing.etag}};
    put (object, "transfer_date", filing.transfer_date);
    return object;
}

} // namespace

json::object
to_json (const gcse::VatReport& report)
{
    json::array boxes;
    for (const auto& box : report.boxes)
        boxes.push_back (json::object {{"number", box.number},
                                       {"section", box.section},
                                       {"title", box.title},
                                       {"amount", box.amount},
                                       {"declared", std::to_string (box.declared)},
                                       {"accounts", vat_accounts (box.accounts)}});
    json::array remarks;
    for (const auto& remark : report.remarks)
    {
        json::object object {{"code", remark.code},
                             {"stops", remark.stops},
                             {"text", remark.text},
                             {"accounts", vat_accounts (remark.accounts)}};
        if (remark.count > 0)
            object["count"] = remark.count;
        remarks.push_back (std::move (object));
    }
    json::object object {{"period", to_json (report.period)},
                         {"currency", report.currency},
                         {"posted_only", report.posted_only},
                         {"boxes", std::move (boxes)},
                         {"remarks", std::move (remarks)},
                         {"transfers", vat_vouchers (report.transfers)},
                         {"moved", vat_vouchers (report.moved)}};
    if (report.filing)
        object["filing"] = filing_json (*report.filing);
    return object;
}

json::object
to_json (const gcse::VatFiled& filed)
{
    json::object object {{"return", to_json (filed.made)},
                         {"posted", filed.posted}};
    if (filed.transfer)
        object["transfer"] = to_json (*filed.transfer);
    return object;
}

/* --- In --------------------------------------------------------------- */

Read<gcse::CompanyChange>
read_company_change (const std::string& body)
{
    return read<gcse::CompanyChange> (
        body, [] (ObjectReader& in, gcse::CompanyChange& out)
        {
            out.name = in.optional_string ("name", 200);
            out.organisation_number = in.optional_string ("organisation_number", 40);
            out.default_series = in.optional_string ("default_series", 8);
            out.deferral = in.optional_string ("deferral", 16);
            out.report_layout = in.optional_string ("report_layout", 40);
            out.legal_form = in.optional_string ("legal_form", 20);
            out.vat_period = in.optional_string ("vat_period", 16);
            out.vat_start = in.optional_string ("vat_start", 10);
            out.vat_above_40_million = in.optional_bool ("vat_above_40_million");
            out.vat_settlement_account =
                in.optional_string ("vat_settlement_account", 64);
            out.vat_rounding_account =
                in.optional_string ("vat_rounding_account", 64);
            in.no_others ();
            if (!out.name && !out.organisation_number && !out.default_series &&
                !out.deferral && !out.report_layout && !out.legal_form &&
                !out.vat_period &&
                !out.vat_start && !out.vat_above_40_million &&
                !out.vat_settlement_account && !out.vat_rounding_account)
                in.fail ("", "There is nothing to change.");
        });
}

Read<gcse::NewSeries>
read_new_series (const std::string& body)
{
    return read<gcse::NewSeries> (
        body, [] (ObjectReader& in, gcse::NewSeries& out)
        {
            out.code = in.string ("code", true, 8);
            out.description = in.string ("description", false, 200);
            if (auto type {in.optional_string ("period_type", 16)})
                out.period_type = *type;
        });
}

Read<gcse::NewAccount>
read_new_account (const std::string& body)
{
    return read<gcse::NewAccount> (
        body, [] (ObjectReader& in, gcse::NewAccount& out)
        {
            out.number = in.string ("number", false, 20);
            out.name = in.string ("name", true, 200);
            out.type = in.string ("type", true, 16);
            out.currency = in.string ("currency", false, 16);
            out.parent = in.string ("parent", false, 64);
            out.description = in.string ("description", false, 1000);
            out.placeholder = in.optional_bool ("placeholder").value_or (false);
            out.vat_box = in.string ("vat_box", false, 2);
            out.reporting_code = in.string ("reporting_code", false, 100);
        });
}

Read<gcse::AccountChange>
read_account_change (const std::string& body)
{
    return read<gcse::AccountChange> (
        body, [] (ObjectReader& in, gcse::AccountChange& out)
        {
            out.number = in.optional_string ("number", 20);
            out.name = in.optional_string ("name", 200);
            out.type = in.optional_string ("type", 16);
            out.parent = in.optional_string ("parent", 64);
            out.description = in.optional_string ("description", 1000);
            out.placeholder = in.optional_bool ("placeholder");
            out.hidden = in.optional_bool ("hidden");
            out.vat_box = in.optional_string ("vat_box", 2);
            out.reporting_code = in.optional_string ("reporting_code", 100);
            in.no_others ();
            if (!out.number && !out.name && !out.type && !out.parent &&
                !out.description && !out.placeholder && !out.hidden &&
                !out.vat_box && !out.reporting_code)
                in.fail ("", "There is nothing to change.");
        });
}

Read<gcse::NewVoucher>
read_new_voucher (const std::string& body)
{
    return read<gcse::NewVoucher> (
        body, [] (ObjectReader& in, gcse::NewVoucher& out)
        {
            out.date = in.string ("date", true, 10);
            out.text = in.string ("text", false, 1000);
            out.series = in.string ("series", false, 8);
            out.vat_period = in.string ("vat_period", false, 6);
            auto lines {in.array ("lines", true)};
            if (!lines)
                return;
            if (lines->size () > 1000)
            {
                in.fail ("lines", "A voucher has at most a thousand lines.");
                return;
            }
            for (size_t i = 0; i < lines->size (); ++i)
            {
                ObjectReader line {(*lines)[i],
                                   in.field ("lines[" + std::to_string (i) + "]")};
                gcse::VoucherLine made {};
                made.account = line.string ("account", true, 64);
                /* An amount is text, so that no digit is lost on the way. */
                made.amount = line.string ("amount", true, 32);
                made.foreign_amount = line.string ("foreign_amount", false, 32);
                made.text = line.string ("text", false, 1000);
                if (auto objects {line.array ("objects", false)})
                {
                    if (objects->size () > 100)
                        line.fail ("objects", "A line has at most 100 objects.");
                    for (size_t j = 0; j < objects->size () && j < 100; ++j)
                    {
                        ObjectReader object {
                            (*objects)[j],
                            line.field ("objects[" + std::to_string (j) + "]")};
                        gcse::LineObject one {};
                        one.dimension = object.string ("dimension", true, 3);
                        one.code = object.string ("code", true, 1000);
                        one.name = object.string ("name", false, 1000);
                        /* As it was read: it is the company's. */
                        object.string ("dimension_name", false, 1000);
                        object.finish ();
                        line.take (object.error ());
                        made.objects.push_back (std::move (one));
                    }
                }
                line.finish ();
                in.take (line.error ());
                out.lines.push_back (std::move (made));
            }
        });
}

Read<std::map<std::string, std::string>>
read_sie_series (const std::string& text)
{
    boost::system::error_code failed;
    auto value {json::parse (text, failed)};
    std::map<std::string, std::string> series;
    auto wrong {[] { return std::unexpected (gcse::Error {
        "request.invalid",
        "A JSON object with the series here for each in the file is expected.",
        "series"}); }};
    if (failed || !value.is_object () || value.as_object ().size () > 1000)
        return wrong ();
    for (const auto& one : value.as_object ())
    {
        if (!one.value ().is_string () || one.key ().size () > 1000 ||
            one.value ().as_string ().size () > 64)
            return wrong ();
        series.emplace (std::string {one.key ()},
                        std::string {one.value ().as_string ()});
    }
    return series;
}

Read<gcse::NewVoucherTemplate>
read_new_voucher_template (const std::string& body)
{
    return read<gcse::NewVoucherTemplate> (
        body, [] (ObjectReader& in, gcse::NewVoucherTemplate& out)
        {
            out.name = in.string ("name", true, 400);
            out.text = in.string ("text", false, 1000);
            out.series = in.string ("series", false, 8);
            auto lines {in.array ("lines", true)};
            if (!lines)
                return;
            if (lines->size () > 1000)
            {
                in.fail ("lines", "A template has at most 40 lines.");
                return;
            }
            for (size_t i = 0; i < lines->size (); ++i)
            {
                ObjectReader line {(*lines)[i],
                                   in.field ("lines[" + std::to_string (i) + "]")};
                gcse::TemplateLine made {};
                made.account = line.string ("account", true, 64);
                made.share = line.string ("share", true, 16);
                made.side = line.string ("side", false, 16);
                made.value = line.string ("value", false, 32);
                made.text = line.string ("text", false, 1000);
                line.finish ();
                in.take (line.error ());
                out.lines.push_back (std::move (made));
            }
        });
}

Read<gcse::CorrectionRequest>
read_correction_request (const std::string& body)
{
    return read<gcse::CorrectionRequest> (
        body, [] (ObjectReader& in, gcse::CorrectionRequest& out)
        {
            out.date = in.string ("date", true, 10);
            out.reason = in.string ("reason", true, 1000);
            if (out.reason.empty () && !in.error ())
                in.fail ("reason", "A correction says why it is made.");
            out.with_replacement =
                in.optional_bool ("with_replacement").value_or (false);
            out.vat_period = in.optional_string ("vat_period", 6);
        });
}

Read<gcse::DocumentChange>
read_document_change (const std::string& body)
{
    return read<gcse::DocumentChange> (
        body, [] (ObjectReader& in, gcse::DocumentChange& out)
        {
            out.name = in.optional_string ("name", 200);
            out.note = in.optional_string ("note", 1000);
            in.no_others ();
            if (!out.name && !out.note)
                in.fail ("", "There is nothing to change.");
        });
}

Read<std::string>
read_strike_request (const std::string& body)
{
    return read<std::string> (body, [] (ObjectReader& in, std::string& out)
                              { out = in.string ("reason", true, 1000); });
}

Read<ChartRequest>
read_chart_request (const std::string& body)
{
    return read<ChartRequest> (body, [] (ObjectReader& in, ChartRequest& out)
                               {
                                   out.chart_template =
                                       in.string ("template", true, 40);
                               });
}

Read<ChartEditionRequest>
read_chart_edition_request (const std::string& body)
{
    return read<ChartEditionRequest> (
        body, [] (ObjectReader& in, ChartEditionRequest& out)
        {
            out.chart_template = in.string ("template", true, 40);
            out.from = in.string ("from", true, 10);
            out.plan_etag = in.string ("plan_etag", true, 64);
            out.choices.all_names = in.optional_bool ("all_names").value_or (false);
            out.choices.hide_own_unused =
                in.optional_bool ("hide_own_unused").value_or (false);
            if (auto names {in.array ("names", false)})
            {
                if (names->size () > 10000)
                {
                    in.fail ("names", "At most 10000 accounts are expected.");
                    return;
                }
                for (const auto& name : *names)
                    if (name.is_string () && !name.as_string ().empty () &&
                        name.as_string ().size () <= 1000)
                        out.choices.names.emplace (name.as_string ());
                    else
                    {
                        in.fail ("names", "The keys of accounts are expected.");
                        return;
                    }
            }
            if (auto replacements {in.array ("replacements", false)})
            {
                if (replacements->size () > 10000)
                {
                    in.fail ("replacements",
                             "At most 10000 replacements are expected.");
                    return;
                }
                for (size_t i = 0; i < replacements->size (); ++i)
                {
                    ObjectReader one {
                        (*replacements)[i],
                        in.field ("replacements[" + std::to_string (i) + "]")};
                    auto account {one.string ("account", true, 1000)};
                    auto by {one.string ("by", true, 1000)};
                    one.finish ();
                    in.take (one.error ());
                    if (one.error ())
                        return;
                    if (!out.choices.replacements.emplace (account, by).second)
                    {
                        in.fail ("replacements",
                                 "An account is replaced by one account.");
                        return;
                    }
                }
            }
        });
}

Read<LockRequest>
read_lock_request (const std::string& body)
{
    return read<LockRequest> (body, [] (ObjectReader& in, LockRequest& out)
                              {
                                  out.date = in.string ("date", true, 10);
                                  out.plan_etag = in.string ("plan_etag", true, 64);
                              });
}

Read<VatBoxesRequest>
read_vat_boxes_request (const std::string& body)
{
    return read<VatBoxesRequest> (
        body, [] (ObjectReader& in, VatBoxesRequest& out)
        {
            out.etag = in.string ("etag", true, 64);
            auto accounts {in.array ("accounts", true)};
            if (!accounts)
                return;
            if (accounts->empty () || accounts->size () > 5000)
            {
                in.fail ("accounts", "From 1 to 5000 accounts are expected.");
                return;
            }
            for (const auto& account : *accounts)
                if (account.is_string () && account.as_string ().size () <= 64)
                    out.accounts.emplace_back (account.as_string ());
                else
                {
                    in.fail ("accounts", "The ids of accounts are expected.");
                    return;
                }
        });
}

Read<VatReturnRequest>
read_vat_return_request (const std::string& body)
{
    return read<VatReturnRequest> (
        body, [] (ObjectReader& in, VatReturnRequest& out)
        {
            out.plan_etag = in.string ("plan_etag", true, 64);
            out.without_transfer =
                in.optional_bool ("without_transfer").value_or (false);
        });
}

Read<TaxFormFilingRequest>
read_tax_form_filing_request (const std::string& body)
{
    return read<TaxFormFilingRequest> (
        body, [] (ObjectReader& in, TaxFormFilingRequest& out)
        { out.statement_etag = in.string ("statement_etag", true, 64); });
}

Read<NewFiscalYear>
read_new_fiscal_year (const std::string& body)
{
    return read<NewFiscalYear> (body, [] (ObjectReader& in, NewFiscalYear& out)
                                {
                                    out.start = in.string ("start", true, 10);
                                    out.end = in.string ("end", true, 10);
                                });
}

Read<ResultVoucherRequest>
read_result_voucher_request (const std::string& body)
{
    return read<ResultVoucherRequest> (
        body, [] (ObjectReader& in, ResultVoucherRequest& out)
        {
            out.result_account = in.string ("result_account", true, 64);
            out.equity_account = in.string ("equity_account", true, 64);
            out.text = in.string ("text", true, 1000);
            if (out.text.empty () && !in.error ())
                in.fail ("text", "The voucher needs a text.");
        });
}

Read<SessionRequest>
read_session_request (const std::string& body)
{
    auto request {read<SessionRequest> (
        body, [] (ObjectReader& in, SessionRequest& out)
        {
            out.code = in.optional_string ("code", 128).value_or ("");
            out.username = in.optional_string ("username", 64).value_or ("");
            out.password = in.optional_string ("password", 1024).value_or ("");
        })};
    if (!request)
        return request;
    /* One way to sign in or the other, whole, and not both. */
    bool by_code {!request->code.empty ()};
    bool by_password {!request->username.empty () && !request->password.empty ()};
    if (by_code == by_password || (by_code && (!request->username.empty () ||
                                               !request->password.empty ())))
        return std::unexpected (gcse::Error {
            "request.invalid",
            "A code, or a user name and a password, is needed.",
            by_code || request->username.empty () ? "code" : "password"});
    return request;
}

Read<SessionCodeRequest>
read_session_code_request (const std::string& body)
{
    return read<SessionCodeRequest> (
        body, [] (ObjectReader& in, SessionCodeRequest& out)
        { out.expires_in = in.optional_int ("expires_in", 1, 600); });
}

Read<PresencePlace>
read_presence_place (const std::string& body)
{
    auto place {read<PresencePlace> (
        body, [] (ObjectReader& in, PresencePlace& out)
        {
            out.resource = in.string ("resource", false, 200);
            out.editing = in.optional_bool ("editing").value_or (false);
        })};
    if (!place)
        return place;
    /* A name that those who listen hold against what they show
     * themselves: nothing that needs escaping anywhere. */
    for (unsigned char c : place->resource)
        if (c <= ' ' || c >= 127)
            return std::unexpected (gcse::Error {
                "request.invalid",
                "A resource is named in letters, digits and marks, without "
                "spaces.", "resource"});
    return place;
}

} // namespace gcse::http
