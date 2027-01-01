// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file gcse-core.cpp
 *  @brief The command layer on top of the GnuCash engine and GnuCash
 *  SE's module in it. Design: docs/design/07-command-layer.md.
 */

#include <config.h>

#include "gcse-core.hpp"
#include "bank.hpp"
#include "books.hpp"
#include "invoicing.hpp"
#include "sie-import.hpp"
#include "system-documentation-fields.hpp"
#include "tax-form-fields.hpp"
#include "vat.hpp"

#include <glib.h>
#include <glib/gi18n.h>

#include <gnc-se.hpp>
#include <gnc-se-documents.hpp>
#include <gnc-se-records.hpp>

#include <Account.h>
#include <Account.hpp>
#include <Split.h>
#include <Transaction.h>
#include <TransLog.h>
#include <gnc-commodity.h>
#include <gnc-date.h>
#include <gnc-engine.h>
#include <io-example-account.h>
#include <gnc-path.h>
#include <gnc-session.h>
#include <qof.h>
#include <qofbook.h>
#include <qofsession.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace gcse
{

namespace
{

/* --- Small things ----------------------------------------------------- */

std::unexpected<Error>
refuse (std::string code, std::string message, std::string field = "")
{
    return std::unexpected (
        Error {std::move (code), std::move (message), std::move (field)});
}

/* The answer to the one who asked for a whole report that has more lines
 * than was allowed. */
std::unexpected<Error>
too_large ()
{
    return refuse ("report.too-large",
                   "The report has more lines than can be made in one piece. "
                   "Choose a shorter period.",
                   "to");
}

std::string
text (const char* value)
{
    return value ? value : "";
}

std::optional<GDate>
parse_date (const std::string& value)
{
    int year = 0, month = 0, day = 0;
    char extra = 0;
    if (value.size () != 10 ||
        std::sscanf (value.c_str (), "%4d-%2d-%2d%c", &year, &month, &day,
                     &extra) != 3 ||
        value[4] != '-' || value[7] != '-' ||
        !g_date_valid_dmy (static_cast<GDateDay> (day),
                           static_cast<GDateMonth> (month),
                           static_cast<GDateYear> (year)))
        return std::nullopt;
    GDate date;
    g_date_clear (&date, 1);
    g_date_set_dmy (&date, static_cast<GDateDay> (day),
                    static_cast<GDateMonth> (month),
                    static_cast<GDateYear> (year));
    return date;
}

std::string
format_date (const GDate& date)
{
    if (!g_date_valid (&date))
        return "";
    char buffer[16];
    std::snprintf (buffer, sizeof buffer, "%04d-%02d-%02d",
                   static_cast<int> (g_date_get_year (&date)),
                   static_cast<int> (g_date_get_month (&date)),
                   static_cast<int> (g_date_get_day (&date)));
    return buffer;
}

/* A decimal number as text, e.g. "-1234.50": an optional sign, digits,
 * and at most six decimals. No thousands separators, no exponent. */
std::optional<gnc_numeric>
parse_amount (const std::string& value)
{
    size_t pos = 0;
    bool negative = false;
    if (pos < value.size () && (value[pos] == '-' || value[pos] == '+'))
        negative = value[pos++] == '-';
    int64_t units = 0;
    int64_t denom = 1;
    int digits = 0;
    bool decimals = false;
    for (; pos < value.size (); ++pos)
    {
        auto c {value[pos]};
        if (c == '.' && !decimals)
        {
            decimals = true;
            continue;
        }
        if (c < '0' || c > '9' || ++digits > 17)
            return std::nullopt;
        units = units * 10 + (c - '0');
        if (decimals && (denom *= 10) > 1000000)
            return std::nullopt;
    }
    if (digits == 0)
        return std::nullopt;
    return gnc_numeric_create (negative ? -units : units, denom);
}

/* The number with as many decimals as the currency has. */
std::string
format_amount (gnc_numeric value, int fraction)
{
    auto fixed {gnc_numeric_convert (value, fraction,
                                     GNC_HOW_RND_ROUND_HALF_UP)};
    auto units {gnc_numeric_num (fixed)};
    bool negative {units < 0};
    auto magnitude {static_cast<uint64_t> (negative ? -units : units)};
    int decimals = 0;
    for (int f = fraction; f > 1; f /= 10)
        ++decimals;
    auto whole {std::to_string (magnitude / static_cast<uint64_t> (fraction))};
    auto part {std::to_string (magnitude % static_cast<uint64_t> (fraction))};
    std::string result {negative ? "-" : ""};
    result += whole;
    if (decimals > 0)
    {
        result += '.';
        if (part.size () < static_cast<size_t> (decimals))
            result.append (static_cast<size_t> (decimals) - part.size (), '0');
        result += part;
    }
    return result;
}

std::string
id_of (const GncGUID* guid)
{
    if (!guid || guid_equal (guid, guid_null ()))
        return "";
    char buffer[GUID_ENCODING_LENGTH + 1];
    guid_to_string_buff (guid, buffer);
    return buffer;
}

std::optional<GncGUID>
parse_id (const std::string& id)
{
    GncGUID guid;
    if (id.size () != GUID_ENCODING_LENGTH || !string_to_guid (id.c_str (), &guid))
        return std::nullopt;
    return guid;
}

/* A checksum of a resource's content: its etag. */
class Digest
{
public:
    Digest () : m_sum {g_checksum_new (G_CHECKSUM_SHA256)} {}
    ~Digest () { g_checksum_free (m_sum); }
    Digest (const Digest&) = delete;
    Digest& operator= (const Digest&) = delete;
    void add (const std::string& field)
    {
        auto length {std::to_string (field.size ()) + ":"};
        g_checksum_update (m_sum,
                           reinterpret_cast<const guchar*> (length.data ()),
                           static_cast<gssize> (length.size ()));
        g_checksum_update (m_sum,
                           reinterpret_cast<const guchar*> (field.data ()),
                           static_cast<gssize> (field.size ()));
    }
    std::string etag () const { return hex (20); }
    /** The first @a digits of 64. */
    std::string hex (size_t digits) const
    {
        return std::string {g_checksum_get_string (m_sum)}.substr (0, digits);
    }

private:
    GChecksum* m_sum;
};

/* --- How a voucher template is stored --------------------------------- */

/* The engine keeps a template's name and a text of the program's own.
 * The text is "1;" (the format), the voucher's text, ";", the series,
 * ";", and for each line account, side (D, C or -), share (a, p or r),
 * value and text with "|" between them and ";" after. In the texts "%",
 * ";", "|" and control characters are written as "%" and two hexadecimal
 * digits, so the whole holds no control character and ends with ";". */
const char* const template_format = "1";

std::string
escape_field (const std::string& field)
{
    static const char digits[] = "0123456789ABCDEF";
    std::string escaped;
    for (unsigned char c : field)
        if (c == '%' || c == ';' || c == '|' || c < 0x20 || c == 0x7f)
        {
            escaped += '%';
            escaped += digits[c >> 4];
            escaped += digits[c & 15];
        }
        else
            escaped += static_cast<char> (c);
    return escaped;
}

std::string
unescape_field (const std::string& field)
{
    auto digit {[] (char c) -> int
                {
                    if (c >= '0' && c <= '9') return c - '0';
                    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                    return -1;
                }};
    std::string plain;
    for (size_t i = 0; i < field.size (); ++i)
    {
        int high = -1, low = -1;
        if (field[i] == '%' && i + 2 < field.size () &&
            (high = digit (field[i + 1])) >= 0 &&
            (low = digit (field[i + 2])) >= 0)
        {
            plain += static_cast<char> (high * 16 + low);
            i += 2;
        }
        else
            plain += field[i];
    }
    return plain;
}

std::vector<std::string>
split_fields (const std::string& text, char separator)
{
    std::vector<std::string> fields;
    size_t start = 0;
    for (auto end = text.find (separator); end != std::string::npos;
         end = text.find (separator, start))
    {
        fields.push_back (text.substr (start, end - start));
        start = end + 1;
    }
    fields.push_back (text.substr (start));
    return fields;
}

std::string
encode_template (const NewVoucherTemplate& made)
{
    std::string body {template_format};
    body += ';' + escape_field (made.text) + ';' + escape_field (made.series) +
        ';';
    for (const auto& line : made.lines)
    {
        body += line.account;
        body += '|';
        body += line.share == "rest" ? '-' : line.side == "debit" ? 'D' : 'C';
        body += '|';
        body += line.share == "rest" ? 'r' : line.share == "percent" ? 'p' : 'a';
        body += '|' + line.value + '|' + escape_field (line.text) + ';';
    }
    return body;
}

/* What was stored; nothing of a text in a format that is not known. */
NewVoucherTemplate
decode_template (const std::string& name, const std::string& body)
{
    NewVoucherTemplate made {name, "", "", {}};
    auto parts {split_fields (body, ';')};
    if (parts.size () < 4 || parts[0] != template_format)
        return made;
    made.text = unescape_field (parts[1]);
    made.series = unescape_field (parts[2]);
    for (size_t i = 3; i + 1 < parts.size (); ++i)
    {
        auto fields {split_fields (parts[i], '|')};
        if (fields.size () != 5)
            continue;
        TemplateLine line {};
        line.account = fields[0];
        line.share = fields[2] == "r" ? "rest"
                   : fields[2] == "p" ? "percent" : "amount";
        line.side = line.share == "rest" ? ""
                  : fields[1] == "D" ? "debit" : "credit";
        line.value = fields[3];
        line.text = unescape_field (fields[4]);
        made.lines.push_back (std::move (line));
    }
    return made;
}

/* The same name to someone who types it: letter case does not tell two
 * templates apart. */
std::string
folded (const std::string& name)
{
    auto fold {g_utf8_casefold (name.c_str (), -1)};
    std::string result {fold};
    g_free (fold);
    return result;
}

/* A number as short as it gets: "12.50" is "12.5", and "3.000" is "3". */
std::string
shortest (std::string number)
{
    if (!number.empty () && number.front () == '+')
        number.erase (0, 1);
    if (number.find ('.') != std::string::npos)
    {
        number.erase (number.find_last_not_of ('0') + 1);
        if (number.back () == '.')
            number.pop_back ();
    }
    auto first {number.find_first_not_of ('0')};
    if (first == std::string::npos || number[first] == '.')
        first = first == 0 ? 0 : first == std::string::npos ? number.size () - 1
                                                            : first - 1;
    return number.substr (first);
}

struct TypeName
{
    GNCAccountType type;
    const char* name;
};

const std::array<TypeName, 9> account_types {{
    {ACCT_TYPE_ASSET, "asset"},
    {ACCT_TYPE_BANK, "bank"},
    {ACCT_TYPE_CASH, "cash"},
    {ACCT_TYPE_RECEIVABLE, "receivable"},
    {ACCT_TYPE_PAYABLE, "payable"},
    {ACCT_TYPE_LIABILITY, "liability"},
    {ACCT_TYPE_EQUITY, "equity"},
    {ACCT_TYPE_INCOME, "income"},
    {ACCT_TYPE_EXPENSE, "expense"},
}};

std::string
type_name (GNCAccountType type)
{
    for (const auto& entry : account_types)
        if (entry.type == type)
            return entry.name;
    return "other";
}

std::optional<GNCAccountType>
parse_type (const std::string& name)
{
    for (const auto& entry : account_types)
        if (name == entry.name)
            return entry.type;
    return std::nullopt;
}

bool
is_result_type (GNCAccountType type)
{
    return type == ACCT_TYPE_INCOME || type == ACCT_TYPE_EXPENSE;
}

/* What a company can be said to be; empty is that nobody has said. */
bool
is_legal_form (const std::string& name)
{
    return name.empty () || !sru::form_of_legal_form (name).empty ();
}

const char*
issue_code (GncSeIssueType type)
{
    switch (type)
    {
    case GncSeIssueType::GAP: return "gap";
    case GncSeIssueType::DUPLICATE_NUMBER: return "duplicate-number";
    case GncSeIssueType::CHANGED: return "changed";
    case GncSeIssueType::HEAD_MISMATCH: return "head-mismatch";
    case GncSeIssueType::COUNTER_MISMATCH: return "counter-mismatch";
    case GncSeIssueType::UNKNOWN_SERIES: return "unknown-series";
    case GncSeIssueType::MISSING_READ_ONLY: return "missing-read-only";
    case GncSeIssueType::LOCKED_AFTER_LOCK_DATE: return "posted-after-lock-date";
    case GncSeIssueType::UNLOCKED_BEFORE_LOCK_DATE: return "unposted-before-lock-date";
    case GncSeIssueType::CORRECTION_WITHOUT_ORIGINAL: return "correction-without-original";
    case GncSeIssueType::HISTORY_CHANGED: return "history-changed";
    case GncSeIssueType::PERIOD_MISMATCH: return "period-mismatch";
    case GncSeIssueType::DOCUMENT_CHANGED: return "document-changed";
    case GncSeIssueType::DOCUMENT_MISSING: return "document-missing";
    case GncSeIssueType::DOCUMENT_LINK_BROKEN: return "document-link-broken";
    case GncSeIssueType::DOCUMENT_FILE_MISSING: return "document-file-missing";
    case GncSeIssueType::DOCUMENT_FILE_CHANGED: return "document-file-changed";
    case GncSeIssueType::VAT_RETURN_CHANGED: return "vat-return-changed";
    case GncSeIssueType::IMPORT_CHANGED: return "import-changed";
    case GncSeIssueType::RECORD_CHANGED: return "record-changed";
    case GncSeIssueType::RECORD_GAP: return "record-gap";
    case GncSeIssueType::RECORD_VOUCHER_BROKEN: return "record-voucher-broken";
    }
    return "unknown";
}

/* The engine holds one book per process. */
bool company_is_open = false;

/* The language init_process() was given; empty if it was not called. */
std::string process_language;

/* The locale for a language of ours, or nothing for a language we lack. */
std::optional<std::string>
locale_for (const std::string& language)
{
    if (language == "sv")
        return "sv_SE.UTF-8";
    if (language == "en")
        return "C.UTF-8";
    return std::nullopt;
}

const char*
deferral_name (GncSeDeferral deferral)
{
    return deferral == GncSeDeferral::QUARTER ? "quarter" : "month";
}

const char*
period_type_name (GncSePeriodType type)
{
    return type == GncSePeriodType::CONTINUOUS ? "continuous" : "fiscal-year";
}

void
start_engine ()
{
    static bool started = false;
    if (!started)
    {
        qof_init ();
        gnc_engine_init (0, nullptr);
        started = true;
    }
    /* The engine's transaction log is a file beside the book; the
     * processing history is what GnuCash SE keeps. */
    xaccLogDisable ();
}

/* --- The layout of a report ------------------------------------------- */

/* "10-13" or "19": the first and the last of the beginnings of account
 * numbers that it covers, of the same length. */
std::optional<std::pair<std::string, std::string>>
parse_range (const std::string& range)
{
    auto dash {range.find ('-')};
    auto first {range.substr (0, dash)};
    auto last {dash == std::string::npos ? first : range.substr (dash + 1)};
    auto digits {[] (const std::string& part)
                 {
                     return !part.empty () && part.size () <= 8 &&
                         std::all_of (part.begin (), part.end (),
                                      [] (unsigned char c)
                                      { return g_ascii_isdigit (c); });
                 }};
    if (!digits (first) || !digits (last) || first.size () != last.size () ||
        last < first)
        return std::nullopt;
    return std::make_pair (first, last);
}

bool
in_ranges (const std::string& number, const std::vector<std::string>& ranges)
{
    for (const auto& range : ranges)
        if (auto bounds {parse_range (range)})
        {
            auto begins {number.substr (0, bounds->first.size ())};
            if (begins.size () == bounds->first.size () &&
                begins >= bounds->first && begins <= bounds->second)
                return true;
        }
    return false;
}

Result<void>
check_nodes (const std::vector<LayoutNode>& nodes, bool balance,
             std::set<std::string>& ids, int& rests, int depth)
{
    auto wrong {[] (const std::string& what)
                { return refuse ("report-layout.invalid", what); }};
    if (depth > 8)
        return wrong ("The layout is nested too deep.");
    for (const auto& node : nodes)
    {
        if (node.id.empty () || !ids.insert (node.id).second)
            return wrong ("A part of the layout has no id, or one that is "
                          "used twice (" + node.id + ").");
        if (node.title.empty ())
            return wrong (node.id + " has no title.");
        if (node.kind == "group")
        {
            if (node.children.empty ())
                return wrong (node.id + " is a group with nothing in it.");
            if (auto below {check_nodes (node.children, balance, ids, rests,
                                         depth + 1)}; !below)
                return below;
        }
        else if (node.kind == "accounts")
        {
            if (node.ranges.empty () == node.types.empty ())
                return wrong (node.id + " points out accounts by their "
                              "numbers or by their types, one of the two.");
            for (const auto& range : node.ranges)
                if (!parse_range (range))
                    return wrong (node.id + ": \"" + range + "\" is not a "
                                  "range of account numbers.");
            for (const auto& type : node.types)
                if (!parse_type (type))
                    return wrong (node.id + ": \"" + type + "\" is not an "
                                  "account type.");
        }
        else if (node.kind == "rest")
            ++rests;
        else if (node.kind == "result")
        {
            if (!balance)
                return wrong (node.id + ": the result that is not carried to "
                              "equity is a line of the balance report.");
        }
        else if (node.kind != "total")
            return wrong (node.id + " is of a kind that there is none of (" +
                          node.kind + ").");
    }
    return {};
}

/* --- A chart of accounts from a template ------------------------------ */

/* A template as the engine's own reader gives it: accounts in a book of
 * their own. */
struct TemplateFile
{
    /* What to read, parents before their children. */
    struct Planned
    {
        const ::Account* from;
        const ::Account* parent;
    };

    GncExampleAccount* example {};
    std::string checksum; /* SHA-256 of the file. */
    std::vector<Planned> plan;
    std::vector<std::string> skipped; /* Numbers that were there twice. */

    TemplateFile () = default;
    ~TemplateFile ()
    {
        if (example)
            gnc_destroy_example_account (example);
    }
    TemplateFile (const TemplateFile&) = delete;
    TemplateFile& operator= (const TemplateFile&) = delete;
};

Result<std::unique_ptr<TemplateFile>>
read_template (const ChartSource& source)
{
    /* A path below the directory of templates, and nowhere else. */
    if (source.file.empty () || source.file.front () == '/' ||
        source.file.find ("..") != std::string::npos)
        return refuse ("chart.template-unreadable",
                       "The template is not among the account templates.");
    auto directory {gnc_path_get_accountsdir ()};
    auto built {g_build_filename (directory, source.file.c_str (), nullptr)};
    std::string path {built};
    g_free (built);
    g_free (directory);

    auto file {std::make_unique<TemplateFile> ()};
    gchar* contents = nullptr;
    gsize length = 0;
    if (!g_file_get_contents (path.c_str (), &contents, &length, nullptr))
        return refuse ("chart.template-unreadable",
                       "The template " + source.file + " cannot be read.");
    auto sum {g_compute_checksum_for_data (
        G_CHECKSUM_SHA256, reinterpret_cast<const guchar*> (contents), length)};
    file->checksum = sum;
    g_free (sum);
    g_free (contents);

    file->example = gnc_read_example_account (path.c_str ());
    /* The reader turns the engine's transaction log on again. */
    xaccLogDisable ();
    if (!file->example || !file->example->root)
        return refuse ("chart.template-unreadable",
                       "The template " + source.file + " is not an account "
                       "template.");

    /* An account number is one account's here: of two accounts with the
     * same number the first is read. */
    std::set<std::string> numbers;
    std::optional<Error> wrong;
    std::function<void (const ::Account*)> walk {
        [&] (const ::Account* parent)
        {
            auto children {gnc_account_get_children_sorted (parent)};
            for (auto node = children; node && !wrong; node = node->next)
            {
                auto child {static_cast<const ::Account*> (node->data)};
                auto number {text (xaccAccountGetCode (child))};
                if (type_name (xaccAccountGetType (child)) == "other" ||
                    text (xaccAccountGetName (child)).empty ())
                {
                    wrong = Error {"chart.template-invalid",
                                   "The template has an account of a kind "
                                   "that is not kept here, or one without a "
                                   "name (" + number + ").", ""};
                    break;
                }
                if (!number.empty () && !numbers.insert (number).second)
                {
                    if (gnc_account_n_children (child) > 0)
                        wrong = Error {"chart.template-invalid",
                                       "The template has two headings "
                                       "numbered " + number + ".", ""};
                    file->skipped.push_back (number);
                    continue;
                }
                file->plan.push_back ({child, parent});
                walk (child);
            }
            g_list_free (children);
        }};
    walk (file->example->root);
    if (wrong)
        return std::unexpected (*wrong);
    if (file->plan.empty ())
        return refuse ("chart.template-invalid", "The template has no accounts.");
    return file;
}

} // namespace

std::string
sha256_hex (std::string_view bytes)
{
    auto sum {g_compute_checksum_for_data (
        G_CHECKSUM_SHA256, reinterpret_cast<const guchar*> (bytes.data ()),
        bytes.size ())};
    std::string text {sum ? sum : ""};
    g_free (sum);
    return text;
}

std::string
data_directory ()
{
    auto directory {gnc_path_get_pkgdatadir ()};
    std::string result {directory};
    g_free (directory);
    return result;
}

Result<void>
check_layout (const ReportLayout& layout)
{
    if (layout.id.empty ())
        return refuse ("report-layout.invalid", "The layout has no id.");
    for (bool balance : {true, false})
    {
        std::set<std::string> ids;
        int rests = 0;
        const auto& nodes {balance ? layout.balance : layout.result};
        if (nodes.empty ())
            return refuse ("report-layout.invalid",
                           "The layout " + layout.id + " lacks one of the two "
                           "reports.");
        if (auto checked {check_nodes (nodes, balance, ids, rests, 0)}; !checked)
            return std::unexpected (Error {
                checked.error ().code,
                layout.id + ": " + checked.error ().message, ""});
        if (rests > 1)
            return refuse ("report-layout.invalid",
                           layout.id + ": only one part can take the rest.");
    }
    return {};
}

/* --- The process ------------------------------------------------------ */

Result<void>
init_process (const ProcessOptions& options)
{
    if (company_is_open)
        return refuse ("process.busy",
                       "A company is already open in this process.");
    auto locale {locale_for (options.language)};
    if (!locale)
        return refuse ("process.language-unknown",
                       "The language is \"sv\" or \"en\".", "language");
    /* An IANA name such as Europe/Stockholm, and one the system knows. */
    const auto& zone {options.timezone};
    bool plain {!zone.empty () && zone.find ("..") == std::string::npos &&
                zone.front () != '/' &&
                std::all_of (zone.begin (), zone.end (), [] (unsigned char c)
                             { return g_ascii_isalnum (c) || c == '/' ||
                                      c == '_' || c == '-' || c == '+'; })};
    auto zone_file {"/usr/share/zoneinfo/" + zone};
    if (!plain || !g_file_test (zone_file.c_str (), G_FILE_TEST_IS_REGULAR))
        return refuse ("process.timezone-unknown",
                       "The system has no such time zone.", "timezone");

    /* Only the texts follow the language. Numbers and dates are written
     * by this layer, in one way whatever the language. */
    g_unsetenv ("LANGUAGE");
    if (!std::setlocale (LC_CTYPE, "C.UTF-8") ||
        !std::setlocale (LC_MESSAGES, locale->c_str ()))
        return refuse ("process.locale-missing",
                       "The system lacks the locale " + *locale + ".",
                       "language");
    auto localedir {gnc_path_get_localedir ()};
    bindtextdomain (GETTEXT_PACKAGE, localedir);
    g_free (localedir);
    bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");
    textdomain (GETTEXT_PACKAGE);

    g_setenv ("TZ", zone.c_str (), TRUE);
    tzset ();
    qof_date_format_set (QOF_DATE_FORMAT_ISO);
    process_language = options.language;
    return {};
}

/* --- What is kept beside the books ------------------------------------ */

/* Two things are asked for all the time, and worked out from the books
 * alone they take as long as the books are big: a page of the list of
 * vouchers, which is some fifty out of all of them in order, and what
 * the accounts come to. So two registers are kept in memory, of where
 * each voucher is in the list and of what each account has at each
 * moment. They are brought up to date from what the SE module says has
 * been saved (gnc_se_take_touched()), one transaction at a time.
 *
 * A register that is wrong gives answers that look right. So the ways
 * that work the answers out from the books alone are kept, and are what
 * is used whenever a register cannot be trusted: its count does not
 * agree with the books, a place in it does not agree with the voucher
 * that is there, or the books hold amounts that it cannot keep exactly.
 * With GCSE_CHECK_REGISTERS in the environment every answer is worked
 * out both ways and the process ends if the two differ; the tests run
 * so. */

namespace
{

struct GuidHash
{
    size_t operator() (const GncGUID& guid) const
    {
        size_t hash;
        std::memcpy (&hash, &guid, sizeof hash);
        return hash;
    }
};

struct GuidEqual
{
    bool operator() (const GncGUID& a, const GncGUID& b) const
    {
        return std::memcmp (&a, &b, sizeof (GncGUID)) == 0;
    }
};

/* A voucher's place in the list: when it is dated, its place in the
 * order of entry, and its identity to tell apart what is otherwise the
 * same. The bytes of an identity are in the order of its text. */
struct Place
{
    time64 posted;
    int64_t seq;
    GncGUID guid;
};

/* By date and then in the order of entry; or in the order of entry
 * alone. */
struct PlaceOrder
{
    bool by_entry;
    bool operator() (const Place& a, const Place& b) const
    {
        if (!by_entry && a.posted != b.posted)
            return a.posted < b.posted;
        if (a.seq != b.seq)
            return a.seq < b.seq;
        return std::memcmp (&a.guid, &b.guid, sizeof (GncGUID)) < 0;
    }
};

/* The kinds of transactions that a report may leave out. */
enum : uint8_t
{
    KIND_POSTED = 1,   /* Posted; else preliminary. */
    KIND_TRANSFER = 2, /* Carries a year's result to equity. */
    KIND_VAT_TRANSFER = 4, /* Moves VAT to the settlement account. */
    KIND_VAT_MOVED = 8, /* Belongs to another VAT period than its date. */
};

/* Those that the VAT report does not count by their date. */
constexpr uint8_t KINDS_OF_VAT {KIND_VAT_TRANSFER | KIND_VAT_MOVED};

/* What an account has at one moment from transactions of one kind, in
 * the smallest unit of the company's currency. */
struct Bucket
{
    time64 when;
    int64_t debit;
    int64_t credit; /* As a positive number. */
    int32_t lines;
    uint8_t kind;
};

struct AccountSlot
{
    std::vector<Bucket> buckets; /* By moment and then by kind. */
    size_t lines {0};            /* Every line that is filed, of voided
                                  * transactions too: as many as the
                                  * account has in the books. */
};

/* A line of a transaction, as it was filed. */
struct FiledLine
{
    uint32_t slot;
    bool exact; /* The value is in the currency's smallest unit. */
    int64_t value;
};

/* A transaction as it was when it was filed, so that what it put into
 * the registers can be taken out again when it has changed. */
struct Filed
{
    time64 posted {0};
    int64_t seq {0};
    uint8_t kind {0};
    bool voucher {false};    /* It is in the list of vouchers. */
    bool voided {false};     /* Its lines count for nothing. */
    bool plain_date {false}; /* Its moment is the one its date gives. */
    std::vector<FiledLine> lines;
};

struct Registers
{
    bool built {false};
    std::unordered_map<GncGUID, Filed, GuidHash, GuidEqual> filed;

    /* The list of vouchers, in its two orders. */
    std::vector<Place> by_date;
    std::vector<Place> by_entry;
    /* Those of KINDS_OF_VAT: there are few, and the VAT report looks at
     * each of them. */
    std::unordered_set<GncGUID, GuidHash, GuidEqual> vat_vouchers;
    /* Vouchers whose moment is not the one their date gives. While there
     * are none, the vouchers of a span of dates are next to each other
     * in the order by date. */
    size_t odd_dates {0};

    /* What the accounts have. */
    std::unordered_map<GncGUID, uint32_t, GuidHash, GuidEqual> slot_of;
    std::vector<AccountSlot> slots;
    /* Lines whose value is not in the currency's smallest unit: books
     * from elsewhere. While there are any, sums are worked out from the
     * books. */
    size_t inexact {0};
    bool overflowed {false};   /* A sum did not fit; as above. */
    bool lines_differ {false}; /* An account has other lines in the books
                                * than are filed, though nothing has been
                                * saved since the registers were built;
                                * as above. */
    bool untouched_since_built {false};

    void clear () { *this = Registers {}; }

    bool sums_usable () const
    {
        return built && inexact == 0 && !overflowed && !lines_differ;
    }

    void add_to_bucket (uint32_t slot, time64 when, uint8_t kind, int64_t value,
                        int direction)
    {
        auto& buckets {slots[slot].buckets};
        auto at {std::lower_bound (
            buckets.begin (), buckets.end (), std::make_pair (when, kind),
            [] (const Bucket& bucket, const std::pair<time64, uint8_t>& key)
            { return std::make_pair (bucket.when, bucket.kind) < key; })};
        if (at == buckets.end () || at->when != when || at->kind != kind)
        {
            if (direction < 0)
            {
                built = false; /* Taking out what was never put in. */
                return;
            }
            at = buckets.insert (at, Bucket {when, 0, 0, 0, kind});
        }
        /* The smallest number has no positive; no amount is that large. */
        if (value == std::numeric_limits<int64_t>::min ())
        {
            overflowed = true;
            return;
        }
        auto& sum {value < 0 ? at->credit : at->debit};
        auto amount {value < 0 ? -value : value};
        if (direction > 0 ? __builtin_add_overflow (sum, amount, &sum)
                          : __builtin_sub_overflow (sum, amount, &sum))
            overflowed = true;
        at->lines += direction;
        if (at->lines == 0)
            buckets.erase (at);
    }

    static void add_place (std::vector<Place>& places, const Place& place,
                           bool by_entry)
    {
        PlaceOrder order {by_entry};
        places.insert (
            std::lower_bound (places.begin (), places.end (), place, order),
            place);
    }

    void remove_place (std::vector<Place>& places, const Place& place,
                       bool by_entry)
    {
        PlaceOrder order {by_entry};
        auto at {std::lower_bound (places.begin (), places.end (), place, order)};
        if (at == places.end () || order (place, *at))
            built = false; /* It should have been there. */
        else
            places.erase (at);
    }

    /* Put what a transaction is into the registers, or take it out
     * again. @a with_place is false when the transaction stays where it
     * is in the list of vouchers. */
    void put (const GncGUID& guid, const Filed& what, int direction,
              bool with_place)
    {
        for (const auto& line : what.lines)
        {
            slots[line.slot].lines += static_cast<size_t> (direction);
            if (!line.exact)
                inexact += static_cast<size_t> (direction);
            else if (!what.voided)
                add_to_bucket (line.slot, what.posted, what.kind, line.value,
                               direction);
        }
        if (what.voucher && (what.kind & KINDS_OF_VAT))
        {
            if (direction > 0)
                vat_vouchers.insert (guid);
            else
                vat_vouchers.erase (guid);
        }
        if (!what.voucher || !with_place)
            return;
        Place place {what.posted, what.seq, guid};
        if (direction > 0)
        {
            add_place (by_date, place, false);
            add_place (by_entry, place, true);
        }
        else
        {
            remove_place (by_date, place, false);
            remove_place (by_entry, place, true);
        }
        if (!what.plain_date)
            odd_dates += static_cast<size_t> (direction);
    }
};

[[noreturn]] void
registers_differ (const char* what)
{
    g_printerr ("gcse-core: %s is not the same from the registers as from the "
                "books. This is an error in the program.\n", what);
    std::abort ();
}

} // namespace

/* --- The company ------------------------------------------------------ */

struct Company::Impl final : Books
{
    QofSession* session {};
    QofBook* book {};
    gnc_commodity* currency {};
    int fraction {100};
    bool whole_file {false}; /* XML: stored when the whole file is saved. */
    bool broken {false};
    std::string actor;
    std::unique_ptr<DocumentFiles> files; /* None: no directory for them. */
    /* What is kept beside the books; brought up to date when something
     * is asked, which changes nothing that a caller can see. */
    mutable Registers registers;
    mutable bool registers_given_up {false};
    /* Every answer is worked out from the books as well, and the two are
     * held against each other: GCSE_CHECK_REGISTERS is in the
     * environment. Looked up when the registers are brought up to date,
     * which every answer begins with. */
    mutable bool checking {false};
    std::unique_ptr<Invoicing> invoicing {std::make_unique<Invoicing> (*this)};
    std::unique_ptr<Bank> banking {std::make_unique<Bank> (*this, *invoicing)};
    /* What the server knows of the charts that companies have, by id: see
     * Company::set_charts(). */
    std::map<std::string, chart::Facts> charts;

    /* --- The editions of the chart of accounts (design 19) --- */

    std::vector<chart::Edition> editions () const
    {
        return chart::editions_from_text (
            gnc_se_book_get_setting (book, "chart-editions"));
    }
    /* What the server knows of the chart that the company has on a day, the
     * newest for an empty day; nothing for a chart that it does not know. */
    const chart::Facts* chart_on (const std::string& day) const
    {
        auto found {charts.find (chart::chart_on (
            editions (), gnc_se_book_get_setting (book, "chart-template"), day))};
        return found == charts.end () ? nullptr : &found->second;
    }
    /* The accounts that have a part to play on a day. */
    chart::Roles roles_on (const std::string& day) const
    {
        auto known {chart_on (day)};
        return known ? known->roles : chart::Roles {};
    }
    /* Those of every edition that the company has had, each once: for what
     * is asked of an account whatever the day. */
    std::vector<chart::Roles> roles_ever () const
    {
        std::vector<chart::Roles> all {roles_on ("")};
        auto add {[&] (const std::string& id)
                  {
                      auto found {charts.find (id)};
                      auto roles {found == charts.end () ? chart::Roles {}
                                                         : found->second.roles};
                      if (std::find (all.begin (), all.end (), roles) == all.end ())
                          all.push_back (std::move (roles));
                  }};
        auto changes {editions ()};
        if (!changes.empty ())
            add (gnc_se_book_get_setting (book, "chart-template"));
        for (const auto& one : changes)
            add (one.chart);
        return all;
    }
    /* The name that an account had on a day: a change of edition gives an
     * account another name from a day, and what is said of an earlier day
     * has the name of that day. */
    static std::string name_on (const ::Account* account, const std::string& day)
    {
        return gnc_se_account_name_at (account, day);
    }

    /* --- A change of the chart to another edition (design 19) --- */

    /* What a change is planned from: what the planner is given, and the
     * accounts of the engine behind its keys. */
    struct EditionSight
    {
        std::unique_ptr<TemplateFile> to_file; /* Lives as long as the keys. */
        chart::Given given;
        std::map<std::string, ::Account*> held;              /* By key. */
        std::map<std::string, const ::Account*> of_template; /* By key. */
        std::set<std::string> foreign; /* Keys: in another currency. */
        chart::Plan plan;
        bool posted {false};           /* The day is. */
        std::string etag;
    };

    /* The accounts of a template as the planner has them, with the VAT
     * boxes and the reporting codes that a new company would get. */
    std::vector<chart::Account>
    accounts_of (const TemplateFile& file, const ChartSource& source,
                 std::map<std::string, const ::Account*>* by_key) const
    {
        auto form {sru::form_of_legal_form (
            gnc_se_book_get_setting (book, "legal-form"))};
        auto codes {std::find_if (source.sru.begin (), source.sru.end (),
                                  [&form] (const sru::Table& table)
                                  { return table.form == form; })};
        std::unordered_map<const ::Account*, std::string> keys;
        std::vector<chart::Account> result;
        for (const auto& one : file.plan)
        {
            chart::Account account;
            account.number = text (xaccAccountGetCode (one.from));
            account.name = text (xaccAccountGetName (one.from));
            account.type = type_name (xaccAccountGetType (one.from));
            account.heading = xaccAccountGetPlaceholder (one.from) != 0;
            if (auto parent {keys.find (one.parent)}; parent != keys.end ())
                account.parent = parent->second;
            if (auto box {source.vat.boxes.find (account.number)};
                box != source.vat.boxes.end () &&
                vat::is_account_box (box->second))
                account.vat_box = box->second;
            if (codes != source.sru.end ())
                account.reporting_code =
                    std::string {codes->code_of (account.number)};
            auto its_key {chart::key (account)};
            keys.emplace (one.from, its_key);
            if (by_key)
                by_key->try_emplace (its_key, one.from);
            result.push_back (std::move (account));
        }
        return result;
    }

    Result<EditionSight> edition_sight (const ChartEditionSource& source,
                                        const std::string& day) const
    {
        auto first {parse_date (day)};
        if (!first)
            return refuse ("chart-edition.day-invalid", "The day is not a date.",
                           "from");
        auto year {gnc_se_book_get_fiscal_year (book, *first)};
        if (g_date_compare (&year.start, &*first) != 0)
            return refuse ("chart-edition.day-invalid",
                           "The chart of accounts is changed from the first "
                           "day of a fiscal year.", "from");
        if (year.closed)
            return refuse ("chart-edition.year-closed",
                           "The fiscal year is closed.", "from");
        if (auto earlier {editions ()};
            !earlier.empty () && earlier.back ().from >= day)
            return refuse ("chart-edition.day-before-edition",
                           "The chart was changed from " + earlier.back ().from +
                           "; the next change has to be later.", "from");

        EditionSight sight;
        auto lock_date {gnc_se_book_get_lock_date (book)};
        sight.posted = lock_date && g_date_compare (&*first, &*lock_date) <= 0;

        auto to {read_template (source.to)};
        if (!to)
            return std::unexpected (to.error ());
        sight.to_file = std::move (*to);
        sight.given.to = accounts_of (*sight.to_file, source.to,
                                      &sight.of_template);
        if (source.from)
        {
            auto from {read_template (*source.from)};
            if (!from)
                return std::unexpected (from.error ());
            sight.given.from = accounts_of (**from, *source.from, nullptr);
        }
        sight.given.replacements = source.replacements;

        /* What stands on each account at the end of the day before. */
        GDate before {*first};
        g_date_subtract_days (&before, 1);
        std::unordered_map<const ::Account*, gnc_numeric> balances;
        for (const auto& summed :
             sums_of_spans ({{INT64_MIN, gnc_time64_get_day_end_gdate (&before)}},
                            false, 0))
            balances.emplace (summed.account, summed.sums[0]);

        std::unordered_map<const ::Account*, std::string> keys;
        auto list {gnc_account_get_descendants_sorted (root ())};
        for (auto node = list; node; node = node->next)
        {
            auto account {static_cast<::Account*> (node->data)};
            chart::Held held;
            held.number = text (xaccAccountGetCode (account));
            held.name = text (xaccAccountGetName (account));
            auto type {xaccAccountGetType (account)};
            held.type = type_name (type);
            held.heading = xaccAccountGetPlaceholder (account) != 0;
            if (auto parent {keys.find (gnc_account_get_parent (account))};
                parent != keys.end ())
                held.parent = parent->second;
            held.vat_box = gnc_se_account_get_vat_box (account);
            held.reporting_code = gnc_se_account_get_reporting_code (account);
            held.id = id_of (xaccAccountGetGUID (account));
            held.hidden = xaccAccountGetHidden (account) != 0;
            held.used = xaccAccountGetSplitsSize (account) > 0;
            held.left = !gnc_se_account_get_left_chart (account).empty ();
            held.balance_sheet = !is_result_type (type);
            if (held.balance_sheet)
                if (auto found {balances.find (account)}; found != balances.end ())
                    held.balance = gnc_numeric_convert (
                        found->second, 100, GNC_HOW_RND_ROUND_HALF_UP).num;
            auto its_key {chart::key (held)};
            keys.emplace (account, its_key);
            sight.held.try_emplace (its_key, account);
            if (!gnc_commodity_equal (xaccAccountGetCommodity (account), currency))
                sight.foreign.insert (its_key);
            sight.given.company.push_back (std::move (held));
        }
        g_list_free (list);

        /* What names an account outside the vouchers. */
        std::set<std::tuple<std::string, std::string, std::string>> pointed;
        auto point {[&] (const char* kind, const std::string& id,
                         const std::string& name, const std::string& account_id)
                    {
                        auto account {account_id.empty ()
                                          ? nullptr : find_account (account_id)};
                        auto found {account ? keys.find (account) : keys.end ()};
                        if (found != keys.end () &&
                            pointed.emplace (kind, id, found->second).second)
                            sight.given.pointers.push_back (
                                {kind, id, name, found->second});
                    }};
        for (const auto& stored : gnc_se_book_get_templates (book))
        {
            auto one {to_template (stored)};
            for (const auto& line : one.lines)
                point ("voucher-template", one.id, one.name, line.account);
        }
        for (const char* setting : {"vat-settlement", "vat-rounding"})
            point ("setting", setting, "", gnc_se_book_get_setting (book, setting));
        if (auto settings {invoicing->settings ()})
            for (const auto& [use, account] : settings->accounts)
                point ("invoice-setting", use, "", account);
        RegisterQuery all;
        all.hidden = true;
        for (all.after.clear ();;)
        {
            auto page {invoicing->articles (all)};
            if (!page)
                break;
            for (const auto& one : page->items)
                point ("article", one.id, one.number + " " + one.name, one.account);
            if (page->next.empty ())
                break;
            all.after = page->next;
        }
        for (auto kind : {PartyKind::Customer, PartyKind::Supplier})
            for (all.after.clear ();;)
            {
                auto page {invoicing->parties (kind, all)};
                if (!page)
                    break;
                for (const auto& one : page->items)
                    point (kind == PartyKind::Customer ? "customer" : "supplier",
                           one.id, one.number + " " + one.name, one.account);
                if (page->next.empty ())
                    break;
                all.after = page->next;
            }
        if (auto accounts {banking->accounts ()})
            for (const auto& one : *accounts)
                point ("bank-account", one.id, one.name, one.account);

        sight.plan = chart::plan (sight.given);
        Digest digest;
        for (const auto& field : {std::string {"chart-edition"}, day, source.to.id,
                                  sight.to_file->checksum,
                                  std::string {sight.posted ? "1" : "0"},
                                  chart::as_text (sight.plan)})
            digest.add (field);
        sight.etag = digest.etag ();
        return sight;
    }

    /* --- For the parts that are in files of their own (books.hpp) --- */

    QofBook* engine_book () const override { return book; }

    Result<void> usable () const override
    {
        if (broken)
            return reload ();
        return {};
    }

    Result<void> command (const std::function<Result<void> ()>& work) override
    {
        return run ([&] () -> Result<void> {
            auto done {work ()};
            broken = broken || !done;
            return done;
        });
    }

    Result<std::unique_ptr<Ready>> ready (const NewVoucher& voucher) const override;
    Transaction* enter (const Ready& voucher) override;
    std::string voucher_label (const std::string& id) const override
    {
        auto trans {find_voucher (id)};
        return trans ? gnc_se_trans_get_voucher (trans) : "";
    }

    ::Account* account_with_id (const std::string& id) const override
    {
        return find_account (id);
    }

    ::Account* account_with_number (const std::string& number) const override
    {
        return number.empty ()
            ? nullptr : gnc_account_lookup_by_code (root (), number.c_str ());
    }

    Transaction* transaction_with_id (const std::string& id) const override
    {
        return find_voucher (id);
    }

    const DocumentFiles* document_directory () const override
    {
        return files.get ();
    }

    std::string invoicing_rules () const override
    {
        GDate today;
        gnc_gdate_set_today (&today);
        auto known {chart_on (format_date (today))};
        return known ? known->invoicing : "";
    }

    /* A file that the invoicing has, and that no document may take away. */
    bool is_of_invoicing (const std::string& sha256) const
    {
        auto files {invoicing->files ()};
        return std::any_of (files.begin (), files.end (),
                            [&] (const StoredFile& file)
                            { return file.sha256 == sha256; });
    }

    ~Impl () override
    {
        if (!session)
            return;
        if (whole_file && !broken)
        {
            qof_session_save (session, nullptr);
            /* Nobody is left to tell; the log at least says it. */
            auto error {qof_session_pop_error (session)};
            if (error != ERR_BACKEND_NO_ERR)
                g_warning ("The company could not be saved when it was closed "
                           "(error %d); what was changed since it was last "
                           "saved is lost.", static_cast<int> (error));
        }
        qof_session_end (session);
        /* Destroys the session, which is the current one. */
        gnc_clear_current_session ();
        xaccLogDisable ();
        company_is_open = false;
    }

    ::Account* root () const { return gnc_book_get_root_account (book); }

    static std::unexpected<Error> reload ()
    {
        return refuse ("reload-required",
                       "An earlier command failed halfway; the company has to "
                       "be loaded again.");
    }

    std::string amount (gnc_numeric value) const
    {
        return format_amount (value, fraction);
    }

    /* The engine keeps a running balance on every line of an account and
     * works them all out again, from the first line on, each time the
     * account gets a line: on an account with many lines that is most of
     * what a new voucher costs. Nothing here or in the SE module reads
     * them; what the accounts come to is worked out from the values of
     * the lines. So every account is told to put it off, for good. */
    static void without_running_balances (::Account* account)
    {
        gnc_account_set_defer_bal_computation (account, TRUE);
    }

    ::Account* find_account (const std::string& id) const
    {
        auto guid {parse_id (id)};
        auto found {guid ? xaccAccountLookup (&*guid, book) : nullptr};
        /* Not the root, and not an account of the engine's own trees. */
        if (!found || found == root () || gnc_account_get_root (found) != root ())
            return nullptr;
        return found;
    }

    /* A transaction that is one of the company's vouchers: it has lines,
     * on the company's accounts, and is not voided. */
    bool is_voucher (const Transaction* trans) const
    {
        auto first {xaccTransGetSplit (trans, 0)};
        auto account {first ? xaccSplitGetAccount (first) : nullptr};
        return account && gnc_account_get_root (account) == root () &&
            !xaccTransGetVoidStatus (trans);
    }

    Transaction* find_voucher (const std::string& id) const
    {
        auto guid {parse_id (id)};
        auto found {guid ? xaccTransLookup (&*guid, book) : nullptr};
        return found && is_voucher (found) ? found : nullptr;
    }

    gcse::Account to_account (const ::Account* account) const
    {
        auto parent {gnc_account_get_parent (account)};
        gcse::Account result {
            id_of (xaccAccountGetGUID (account)),
            text (xaccAccountGetCode (account)),
            text (xaccAccountGetName (account)),
            type_name (xaccAccountGetType (account)),
            text (gnc_commodity_get_mnemonic (xaccAccountGetCommodity (account))),
            parent && parent != root () ? id_of (xaccAccountGetGUID (parent)) : "",
            text (xaccAccountGetDescription (account)),
            xaccAccountGetPlaceholder (account) != 0,
            xaccAccountGetHidden (account) != 0,
            gnc_se_account_get_vat_box (account),
            gnc_se_account_get_reporting_code (account),
            ""};
        Digest digest;
        for (const auto& field :
             {result.id, result.number, result.name, result.type,
              result.currency, result.parent, result.description,
              result.vat_box, result.reporting_code})
            digest.add (field);
        digest.add (result.placeholder ? "1" : "0");
        digest.add (result.hidden ? "1" : "0");
        /* Only where there are any, so that an account without them is
         * what it was. */
        for (auto& earlier : gnc_se_account_get_earlier_names (account))
        {
            digest.add (earlier.until);
            digest.add (earlier.name);
            result.earlier_names.push_back (
                {std::move (earlier.until), std::move (earlier.name)});
        }
        result.left_chart = gnc_se_account_get_left_chart (account);
        if (!result.left_chart.empty ())
        {
            result.replaced_by = gnc_se_account_get_replaced_by (account);
            digest.add ("left");
            digest.add (result.left_chart);
            digest.add (result.replaced_by);
        }
        result.etag = digest.etag ();
        return result;
    }

    /* What the company calls a dimension; empty if it has no name for it. */
    std::string dimension_name (const std::string& number) const
    {
        for (const auto& one : gnc_se_book_get_dimensions (book))
            if (one.number == number)
                return one.name;
        return {};
    }

    std::string series_of (const Transaction* trans) const
    {
        auto series {gnc_se_trans_get_series (trans)};
        return series.empty () ? gnc_se_book_get_default_series (book) : series;
    }

    VoucherOrigin to_origin (const GncSeOrigin& origin) const
    {
        const auto& made {imports ()};
        auto found {made.find (origin.import)};
        return {origin.import, found == made.end () ? "" : found->second.program,
                origin.voucher,
                origin.entered ? format_date (*origin.entered) : "",
                origin.signature};
    }

    /* A voucher that was voided before it came here. It is no transaction,
     * and is made up from what the book has of it. */
    struct Voided
    {
        GDate date;
        time64 when;
        Voucher voucher;
    };

    mutable std::optional<std::vector<Voided>> voided_ones;
    const std::vector<Voided>& voided () const
    {
        if (voided_ones)
            return *voided_ones;
        voided_ones.emplace ();
        for (const auto& one : gnc_se_book_get_voided (book))
        {
            Voucher voucher {};
            voucher.date = format_date (one.date);
            voucher.text = one.text;
            voucher.series = one.series;
            voucher.posted = true;
            voucher.voided = true;
            voucher.period = one.period;
            voucher.number = one.number;
            voucher.voucher = one.series + " " + std::to_string (one.number);
            voucher.sequence = one.seq;
            voucher.origin = to_origin (one.origin);
            if (auto made {imports ().find (one.origin.import)};
                made != imports ().end ())
                voucher.entered = made->second.time;
            /* Its number in the series is what it is known by. */
            Digest identity;
            for (const auto& field : {std::string {"voided"}, one.series, one.period,
                                      std::to_string (one.number)})
                identity.add (field);
            voucher.id = identity.hex (GUID_ENCODING_LENGTH);
            Digest digest;
            for (const auto& field :
                 {voucher.id, voucher.date, voucher.text, voucher.origin->voucher,
                  voucher.origin->entered, voucher.origin->signature})
                digest.add (field);
            voucher.etag = digest.etag ();
            voided_ones->push_back ({one.date, gdate_to_time64 (one.date),
                                     std::move (voucher)});
        }
        return *voided_ones;
    }

    const Voucher* find_voided (const std::string& id) const
    {
        const auto& all {voided ()};
        auto found {std::find_if (all.begin (), all.end (), [&id] (const Voided& one)
                                  { return one.voucher.id == id; })};
        return found == all.end () ? nullptr : &found->voucher;
    }

    /* Why there is no transaction to do something with. */
    std::unexpected<Error> no_voucher (const std::string& id,
                                       const std::string& field = "") const
    {
        if (find_voided (id))
            return refuse ("voucher.voided",
                           "The voucher was voided before it came here. Nothing "
                           "can be done with it.", field);
        return refuse ("voucher.not-found", "There is no such voucher.", field);
    }

    Voucher to_voucher (const Transaction* trans) const
    {
        Voucher result {};
        result.id = id_of (xaccTransGetGUID (trans));
        result.date = format_date (xaccTransGetDatePostedGDate (trans));
        result.text = text (xaccTransGetDescription (trans));
        result.series = series_of (trans);
        result.posted = gnc_se_trans_is_locked (trans) != 0;
        result.period = gnc_se_trans_get_period (trans);
        result.number = gnc_se_trans_get_number (trans);
        result.voucher = gnc_se_trans_get_voucher (trans);
        result.entered = xaccTransGetDateEntered (trans);
        result.sequence = gnc_se_trans_get_seq (trans);
        /* In the order the lines were entered; lines without a place
         * (made by the engine, as in a correcting entry) after them, as
         * the engine has them. */
        std::vector<const Split*> splits;
        for (auto node = xaccTransGetSplitList (trans); node; node = node->next)
            splits.push_back (GNC_SPLIT (node->data));
        std::stable_sort (splits.begin (), splits.end (),
                          [] (const Split* a, const Split* b)
                          {
                              auto la {gnc_se_split_get_line (a)};
                              auto lb {gnc_se_split_get_line (b)};
                              return la > 0 && (lb <= 0 || la < lb);
                          });
        for (auto split : splits)
        {
            auto account {xaccSplitGetAccount (split)};
            bool foreign {account && !gnc_commodity_equal (
                    xaccAccountGetCommodity (account), currency)};
            result.lines.push_back (
                {account ? id_of (xaccAccountGetGUID (account)) : "",
                 amount (xaccSplitGetValue (split)),
                 foreign ? format_amount (
                               xaccSplitGetAmount (split),
                               gnc_commodity_get_fraction (
                                   xaccAccountGetCommodity (account)))
                         : "",
                 text (xaccSplitGetMemo (split)),
                 account ? text (xaccAccountGetCode (account)) : "",
                 account ? name_on (account, result.date) : ""});
            for (const auto& object : gnc_se_split_get_objects (split))
                result.lines.back ().objects.push_back (
                    {object.dimension, object.code, object.name,
                     dimension_name (object.dimension)});
        }
        if (auto origin {gnc_se_trans_get_origin (trans)})
            result.origin = to_origin (*origin);
        auto link {[] (const Transaction* other) {
            return other ? id_of (xaccTransGetGUID (other)) : std::string {};
        }};
        result.corrects = link (gnc_se_trans_get_corrected (trans));
        result.corrected_by = link (gnc_se_trans_get_correction (trans));
        result.replaces = link (gnc_se_trans_get_replaced (trans));
        result.signature = gnc_se_trans_get_signature (trans);
        result.reason = gnc_se_trans_get_reason (trans);
        result.vat_period = gnc_se_trans_get_vat_period (trans);
        result.vat_transfer = gnc_se_trans_get_vat_transfer (trans);
        if (auto record {gnc_se_trans_get_record (trans)}; !record.empty ())
            result.of = invoicing->voucher_of (record);
        else if (auto payment {invoicing->payment_of_voucher (result.id)};
                 !payment.empty ())
            result.of = VoucherOf {"payment", payment, ""};
        result.bank_lines = banking->lines_of_voucher (result.id);
        const auto& documents {gnc_se_book_get_documents (book)};
        for (auto link : documents.links_of_trans (result.id))
            if (auto document {documents.document (link->document)})
                result.documents.push_back (
                    {document->id, document->name, document->kind, document->size,
                     link->struck != 0, link->struck_by, link->struck, link->reason});

        Digest digest;
        for (const auto& field :
             {result.id, result.date, result.text, result.series,
              result.voucher, result.corrects, result.corrected_by,
              result.replaces, result.signature, result.reason,
              result.vat_period, result.vat_transfer})
            digest.add (field);
        for (const auto& line : result.lines)
        {
            for (const auto& field :
                 {line.account, line.amount, line.foreign_amount, line.text})
                digest.add (field);
            for (const auto& object : line.objects)
                for (const auto& field :
                     {object.dimension, object.code, object.name})
                    digest.add (field);
        }
        for (const auto& document : result.documents)
            for (const auto& field :
                 {document.id, document.name, document.struck_by, document.reason,
                  std::to_string (document.struck_at)})
                digest.add (field);
        result.etag = digest.etag ();
        return result;
    }

    Document to_document (const GncSeDocument& found) const
    {
        Document result {found.id, found.number, found.name, found.kind,
                         found.size, found.sha256, found.note, found.added,
                         found.added_by, {}, {}, 0,
                         invoicing->invoice_of_document (found.id), ""};
        if (auto import {files_of_imports ().find (found.id)};
            import != files_of_imports ().end ())
            result.import = import->second;
        result.bank_statement = banking->statement_of_document (found.id);
        const auto& store {gnc_se_book_get_documents (book)};
        for (auto link : store.links_of_document (found.id))
        {
            auto trans {find_voucher (link->trans)};
            if (!trans)
                continue;
            result.vouchers.push_back (
                {link->trans, gnc_se_trans_get_voucher (trans),
                 format_date (xaccTransGetDatePostedGDate (trans)),
                 text (xaccTransGetDescription (trans)),
                 gnc_se_trans_is_locked (trans) != 0, link->struck != 0,
                 link->struck_by, link->struck, link->reason});
        }
        for (const auto& [id, other] : store.documents ())
            if (other.sha256 == found.sha256 && id != found.id)
                result.same_file.push_back (id);
        /* What the caller can change, and where it is: not what happens
         * to the vouchers it is on. */
        Digest digest;
        for (const auto& field : {found.id, found.name, found.note})
            digest.add (field);
        for (const auto& voucher : result.vouchers)
            for (const auto& field :
                 {voucher.id, voucher.voucher, std::to_string (voucher.struck_at)})
                digest.add (field);
        result.etag = digest.etag ();
        return result;
    }

    /* Why a document could not be dealt with as was asked. */
    static std::unexpected<Error> document_refused (GncSeDocumentFault fault)
    {
        switch (fault)
        {
        case GncSeDocumentFault::NAME_MISSING:
            return refuse ("document.name-missing", "The document needs a name.",
                           "name");
        case GncSeDocumentFault::REASON_MISSING:
            return refuse ("document.reason-missing",
                           "Say why the document is struck out.", "reason");
        case GncSeDocumentFault::LINKED_ALREADY:
            return refuse ("document.linked", "The document is on the voucher "
                                              "already.");
        case GncSeDocumentFault::POSTED:
            return refuse ("document.posted",
                           "The document belongs to a posted voucher and is kept "
                           "with it. It can be struck out there.");
        case GncSeDocumentFault::NOT_POSTED:
            return refuse ("document.not-posted",
                           "The voucher is not posted: take the document off "
                           "it instead.");
        case GncSeDocumentFault::STRUCK_ALREADY:
            return refuse ("document.struck", "The document is struck out there "
                                              "already.");
        case GncSeDocumentFault::UNKNOWN:
        case GncSeDocumentFault::NONE: break;
        }
        return refuse ("document.not-linked", "The document is not on that "
                                              "voucher.");
    }

    static std::unexpected<Error> document_of_invoice ()
    {
        return refuse ("document.of-invoice",
                       "The document is the PDF of an invoice, and is kept with "
                       "it.");
    }

    /* Does something about a document on a voucher, and gives the voucher
     * as it is then. */
    template <typename Work>
    Result<Voucher> on_voucher (const std::string& id, const std::string& voucher,
                                Work&& work)
    {
        if (broken)
            return reload ();
        if (!gnc_se_book_get_documents (book).document (id))
            return refuse ("document.not-found", "There is no such document.");
        auto trans {find_voucher (voucher)};
        if (!trans)
            return no_voucher (voucher);
        return run ([&] () -> Result<Voucher> {
            if (auto fault {work (trans)}; fault != GncSeDocumentFault::NONE)
                return document_refused (fault);
            return to_voucher (trans);
        });
    }

    FiscalYear to_year (const GncSeFiscalYear& year) const
    {
        return {year.key, format_date (year.start), format_date (year.end),
                year.stored, year.closed, year.closed_by};
    }

    /* A voucher as it is to be written, checked. */
    struct Line
    {
        ::Account* account;
        gnc_numeric value;  /* In the company's currency. */
        gnc_numeric amount; /* In the account's currency. */
        std::string text;
        std::vector<GncSeObject> objects {};
    };
    struct Checked
    {
        GDate date;
        std::string text;
        std::string series; /* Empty: the default. */
        std::vector<Line> lines;
        std::string vat_period;
    };

    /* Why a voucher cannot belong to a VAT period, if it cannot: what is in
     * one that has not been reported goes by the date of the voucher. */
    std::optional<Error> wrong_vat_period (const std::string& key) const
    {
        if (key.empty ())
            return std::nullopt;
        auto reported {reported_periods ()};
        if (std::any_of (reported.begin (), reported.end (),
                         [&key] (const PeriodOfVat& one)
                         { return one.period.key () == key; }))
            return std::nullopt;
        return Error {"voucher.vat-period-not-reported",
                      "VAT has not been reported for such a period.",
                      "vat_period"};
    }

    /* The voucher that a VAT return made goes with the return. It may be
     * preliminary for a while, when the period was posted before it was
     * reported. */
    std::optional<Error> goes_with_vat_return (const Transaction* trans) const
    {
        if (gnc_se_trans_get_vat_transfer (trans).empty ())
            return std::nullopt;
        auto id {id_of (xaccTransGetGUID (trans))};
        for (const auto& period : reported_periods ())
            for (const auto& made : period.returns)
                if (made.voucher == id)
                    return Error {"voucher.of-vat-return",
                                  "The voucher moves the VAT of a period that "
                                  "has been reported. It is posted as it is; a "
                                  "posted one can be corrected.", ""};
        return std::nullopt;
    }

    /* Why a voucher is not to be changed, deleted or corrected by itself:
     * the invoicing made it, and would no longer agree with the books. */
    std::optional<Error> goes_with_invoicing (const Transaction* trans) const
    {
        auto record {gnc_se_trans_get_record (trans)};
        if (record.empty ())
        {
            if (invoicing->payment_of_voucher (id_of (xaccTransGetGUID (trans)))
                    .empty ())
                return std::nullopt;
            return Error {"voucher.linked",
                          "The voucher has been linked to an invoice. Take the "
                          "link away first.", ""};
        }
        if (auto of {invoicing->voucher_of (record)}; of && of->kind == "payment")
            return Error {"voucher.of-payment",
                          "The voucher goes with a payment. Take the payment "
                          "back instead.", ""};
        else if (of && of->kind == "cash-closing")
            return Error {"voucher.of-cash-closing",
                          "The voucher has the invoices that were not paid at the "
                          "end of the year. Take that back instead.", ""};
        else if (of && of->kind == "supplier-invoice")
            return Error {"voucher.of-supplier-invoice",
                          "The voucher goes with an invoice from a supplier. "
                          "Change the invoice, or take it back, instead.", ""};
        return Error {"voucher.of-invoice",
                      "The voucher goes with an invoice. An invoice is put "
                      "right with a credit note.", ""};
    }

    /* The objects of a line as they are kept; nothing if they cannot be. */
    static std::optional<std::vector<GncSeObject>>
    check_objects (const std::vector<LineObject>& objects)
    {
        std::vector<GncSeObject> result;
        size_t size {0};
        for (const auto& object : objects)
        {
            const auto& number {object.dimension};
            bool right {!number.empty () && number.size () <= 3 &&
                        number[0] != '0' && !object.code.empty () &&
                        std::all_of (number.begin (), number.end (),
                                     [] (unsigned char c)
                                     { return g_ascii_isdigit (c); })};
            size += number.size () + 3 * (object.code.size () +
                                          object.name.size ()) + 3;
            if (!right || size > 3500)
                return std::nullopt;
            result.push_back ({number, object.code, object.name});
        }
        return result;
    }

    Result<Checked> check (const NewVoucher& voucher) const
    {
        Checked checked {};
        auto date {parse_date (voucher.date)};
        if (!date)
            return refuse ("date.invalid", "The date is not a date.", "date");
        if (gnc_se_date_is_locked (book, *date))
            return refuse ("voucher.date-locked",
                           "The date is in a period that is posted.", "date");
        checked.date = *date;
        checked.text = voucher.text;
        if (auto wrong {wrong_vat_period (voucher.vat_period)})
            return std::unexpected (*wrong);
        checked.vat_period = voucher.vat_period;

        if (!voucher.series.empty () &&
            voucher.series != gnc_se_book_get_default_series (book))
        {
            auto all {gnc_se_book_get_series (book)};
            if (std::none_of (all.begin (), all.end (),
                              [&] (const GncSeSeries& series)
                              { return series.code == voucher.series; }))
                return refuse ("voucher.unknown-series",
                               "The company has no such voucher series.",
                               "series");
            checked.series = voucher.series;
        }

        if (voucher.lines.size () < 2)
            return refuse ("voucher.too-few-lines",
                           "A voucher has at least two lines.", "lines");
        auto sum {gnc_numeric_zero ()};
        for (size_t i = 0; i < voucher.lines.size (); ++i)
        {
            const auto& line {voucher.lines[i]};
            auto field {"lines[" + std::to_string (i) + "]"};
            auto account {find_account (line.account)};
            if (!account)
                return refuse ("account.not-found", "There is no such account.",
                               field + ".account");
            if (xaccAccountGetPlaceholder (account))
                return refuse ("voucher.heading-account",
                               "The account is a heading and takes no vouchers.",
                               field + ".account");
            auto value {parse_amount (line.amount)};
            if (!value)
                return refuse ("amount.invalid", "The amount is not a number.",
                               field + ".amount");
            if (gnc_numeric_zero_p (*value))
                return refuse ("voucher.zero-line", "A line has no amount.",
                               field + ".amount");
            auto amount {*value};
            auto commodity {xaccAccountGetCommodity (account)};
            if (!gnc_commodity_equal (commodity, currency))
            {
                auto foreign {parse_amount (line.foreign_amount)};
                if (!foreign || gnc_numeric_zero_p (*foreign))
                    return refuse ("voucher.foreign-amount-missing",
                                   "The account is in another currency; the "
                                   "amount in that currency is needed.",
                                   field + ".foreign_amount");
                if (gnc_numeric_negative_p (*foreign) !=
                    gnc_numeric_negative_p (*value))
                    return refuse ("voucher.foreign-amount-sign",
                                   "The two amounts of a line have the same "
                                   "sign.", field + ".foreign_amount");
                amount = gnc_numeric_convert (
                    *foreign, gnc_commodity_get_fraction (commodity),
                    GNC_HOW_RND_ROUND_HALF_UP);
            }
            else if (!line.foreign_amount.empty ())
                return refuse ("voucher.foreign-amount-unexpected",
                               "The account is in the company's currency.",
                               field + ".foreign_amount");
            auto fixed {gnc_numeric_convert (*value, fraction,
                                             GNC_HOW_RND_ROUND_HALF_UP)};
            if (!gnc_numeric_equal (fixed, *value))
                return refuse ("amount.too-many-decimals",
                               "The amount has more decimals than the currency.",
                               field + ".amount");
            if (gnc_commodity_equal (commodity, currency))
                amount = fixed;
            sum = gnc_numeric_add_fixed (sum, fixed);
            auto objects {check_objects (line.objects)};
            if (!objects)
                return refuse ("voucher.objects-invalid",
                               "An object has a dimension, 1 to 999, and a code.",
                               field + ".objects");
            checked.lines.push_back ({account, fixed, amount, line.text,
                                      std::move (*objects)});
        }
        if (!gnc_numeric_zero_p (sum))
            return refuse ("voucher.unbalanced",
                           "Debit and credit differ by " + amount (sum) + ".",
                           "lines");
        return checked;
    }

    void write_lines (Transaction* trans, const Checked& checked) const
    {
        xaccTransSetCurrency (trans, currency);
        xaccTransSetDatePostedGDate (trans, checked.date);
        xaccTransSetDescription (trans, checked.text.c_str ());
        int64_t place = 0;
        for (const auto& line : checked.lines)
        {
            auto split {xaccMallocSplit (book)};
            xaccSplitSetParent (split, trans);
            gnc_se_split_set_line (split, ++place);
            xaccSplitSetAccount (split, line.account);
            xaccSplitSetAmount (split, line.amount);
            xaccSplitSetValue (split, line.value);
            xaccSplitSetMemo (split, line.text.c_str ());
            if (!line.objects.empty ())
                gnc_se_split_set_objects (split, line.objects);
        }
        gnc_se_trans_set_vat_period (trans, checked.vat_period);
    }

    VoucherTemplate to_template (const GncSeTemplate& stored) const
    {
        auto made {decode_template (stored.name, stored.body)};
        VoucherTemplate result {stored.id, made.name, made.text, made.series,
                                std::move (made.lines), ""};
        Digest digest;
        for (const auto& field :
             {result.id, result.name, result.text, result.series})
            digest.add (field);
        for (auto& line : result.lines)
        {
            for (const auto& field :
                 {line.account, line.side, line.share, line.value, line.text})
                digest.add (field);
            if (auto account {find_account (line.account)})
            {
                line.account_number = text (xaccAccountGetCode (account));
                line.account_name = text (xaccAccountGetName (account));
            }
        }
        result.etag = digest.etag ();
        return result;
    }

    /* A template as it is to be stored, checked; @a id is the template
     * that is changed, empty for a new one. */
    Result<NewVoucherTemplate> check (const NewVoucherTemplate& made,
                                      const std::string& id) const
    {
        NewVoucherTemplate checked {made.name, made.text, made.series, {}};
        if (made.name.empty ())
            return refuse ("template.name-missing", "The template has no name.",
                           "name");
        bool control {std::any_of (made.name.begin (), made.name.end (),
                                   [] (unsigned char c)
                                   { return c < 0x20 || c == 0x7f; })};
        if (control || !g_utf8_validate (made.name.c_str (), -1, nullptr) ||
            g_utf8_strlen (made.name.c_str (), -1) > 60 ||
            made.name.front () == ' ' || made.name.back () == ' ')
            return refuse ("template.name-invalid",
                           "The name of a template is at most 60 characters on "
                           "one line, without a space first or last.", "name");
        auto all {gnc_se_book_get_templates (book)};
        auto name {folded (made.name)};
        if (std::any_of (all.begin (), all.end (), [&] (const GncSeTemplate& one)
                         { return one.id != id && folded (one.name) == name; }))
            return refuse ("template.name-taken",
                           "Another template has that name.", "name");
        if (id.empty () && all.size () >= GNC_SE_MOST_TEMPLATES)
            return refuse ("template.too-many",
                           "The company has as many templates as it takes.");

        if (!made.series.empty () &&
            made.series != gnc_se_book_get_default_series (book))
        {
            auto series {gnc_se_book_get_series (book)};
            if (std::none_of (series.begin (), series.end (),
                              [&] (const GncSeSeries& one)
                              { return one.code == made.series; }))
                return refuse ("voucher.unknown-series",
                               "The company has no such voucher series.",
                               "series");
        }

        if (made.lines.size () < 2)
            return refuse ("template.too-few-lines",
                           "A template has at least two lines.", "lines");
        if (made.lines.size () > Company::most_template_lines)
            return refuse ("template.too-many-lines",
                           "A template has at most 40 lines.", "lines");
        int rests = 0;
        for (size_t i = 0; i < made.lines.size (); ++i)
        {
            auto line {made.lines[i]};
            auto field {"lines[" + std::to_string (i) + "]"};
            auto account {find_account (line.account)};
            if (!account)
                return refuse ("account.not-found", "There is no such account.",
                               field + ".account");
            if (xaccAccountGetPlaceholder (account))
                return refuse ("voucher.heading-account",
                               "The account is a heading and takes no vouchers.",
                               field + ".account");
            line.account = id_of (xaccAccountGetGUID (account));
            line.account_number.clear ();
            line.account_name.clear ();
            if (line.share == "rest")
            {
                ++rests;
                line.side.clear ();
                line.value.clear ();
            }
            else if (line.share != "amount" && line.share != "percent")
                return refuse ("template.share-invalid",
                               "A line takes an amount, a percentage or the "
                               "rest.", field + ".share");
            else
            {
                if (line.side != "debit" && line.side != "credit")
                    return refuse ("template.side-invalid",
                                   "A line is on the debit or the credit side.",
                                   field + ".side");
                auto value {parse_amount (line.value)};
                if (!value || !gnc_numeric_positive_p (*value))
                    return refuse ("template.value-invalid",
                                   "The value is a number above zero.",
                                   field + ".value");
                if (line.share == "amount")
                {
                    auto fixed {gnc_numeric_convert (*value, fraction,
                                                     GNC_HOW_RND_ROUND_HALF_UP)};
                    if (!gnc_numeric_equal (fixed, *value))
                        return refuse ("amount.too-many-decimals",
                                       "The amount has more decimals than the "
                                       "currency.", field + ".value");
                    line.value = amount (fixed);
                }
                else
                {
                    if (gnc_numeric_compare (*value,
                                             gnc_numeric_create (1000, 1)) > 0)
                        return refuse ("template.value-invalid",
                                       "A percentage is at most 1000.",
                                       field + ".value");
                    line.value = shortest (line.value);
                }
            }
            checked.lines.push_back (std::move (line));
        }
        if (rests != 1)
            return refuse ("template.rest-line",
                           "Exactly one line of a template takes the rest.",
                           "lines");
        if (checked.name.size () + encode_template (checked).size () >
            GNC_SE_TEMPLATE_MOST_BYTES)
            return refuse ("template.too-large",
                           "The template holds more text than is kept.");
        return checked;
    }

    /* What is wrong with the codes of an account, if anything is. */
    static std::optional<Error>
    wrong_codes (const std::optional<std::string>& vat_box,
                 const std::optional<std::string>& reporting_code)
    {
        if (vat_box && !vat_box->empty () && !vat::is_account_box (*vat_box))
            return Error {"account.vat-box-unknown",
                          "There is no such box of the VAT return for an "
                          "account.", "vat_box"};
        if (!reporting_code)
            return std::nullopt;
        /* Codes with one space between; a code may be a pair with "/". */
        bool right {reporting_code->size () <= GNC_SE_REPORTING_CODE_MOST_BYTES};
        std::string_view rest {*reporting_code};
        while (right && !rest.empty ())
        {
            auto space {rest.find (' ')};
            right = sie::reporting_code_is_valid (rest.substr (0, space));
            rest = space == std::string_view::npos ? std::string_view {}
                                                   : rest.substr (space + 1);
            right = right && (space == std::string_view::npos || !rest.empty ());
        }
        if (right)
            return std::nullopt;
        return Error {"account.reporting-code-invalid",
                      "A reporting code is letters a-z and digits, or two such "
                      "with \"/\" between, with one space between two codes.",
                      "reporting_code"};
    }

    /* Whether a voucher template has a line on the account. */
    bool in_template (const ::Account* account) const
    {
        auto id {id_of (xaccAccountGetGUID (account))};
        for (const auto& stored : gnc_se_book_get_templates (book))
            for (const auto& line :
                 decode_template (stored.name, stored.body).lines)
                if (line.account == id)
                    return true;
        return false;
    }

    /* The accounts of a template, into a chart that has none. */
    Result<ChartLoaded> load_template (const TemplateFile& file,
                                       const ChartSource& source)
    {
        if (gnc_account_n_descendants (root ()) > 0)
            return refuse ("chart.not-empty",
                           "The company already has accounts.");

        ChartLoaded loaded {source.id, static_cast<int> (file.plan.size ()),
                            file.skipped};

        return run ([&] () -> Result<ChartLoaded> {
            /* One entry in the processing history for all of them. */
            gnc_se_history_hold (book);
            std::unordered_map<const ::Account*, ::Account*> made;
            int with_box {0}, with_code {0};
            /* What the company is decides which tax form its accounts have
             * codes of. If nobody has said, the organisation number and the
             * chart may. */
            auto legal_form {gnc_se_book_get_setting (book, "legal-form")};
            bool taken {false};
            if (legal_form.empty ())
            {
                legal_form = sru::suggested_legal_form (
                    gnc_se_book_get_setting (book, "organisation-number"),
                    source.id);
                taken = !legal_form.empty ();
            }
            auto form {sru::form_of_legal_form (legal_form)};
            auto codes {std::find_if (source.sru.begin (), source.sru.end (),
                                      [&form] (const sru::Table& table)
                                      { return table.form == form; })};
            for (const auto& one : file.plan)
            {
                auto found {made.find (one.parent)};
                auto parent {found == made.end () ? root () : found->second};
                auto account {xaccCloneAccount (one.from, book)};
                xaccAccountBeginEdit (account);
                /* The template is written in one currency; the accounts
                 * are the company's. */
                xaccAccountSetCommodity (account, currency);
                gnc_account_append_child (parent, account);
                without_running_balances (account);
                auto box {source.vat.boxes.find (
                    text (xaccAccountGetCode (account)))};
                if (box != source.vat.boxes.end () &&
                    vat::is_account_box (box->second) &&
                    gnc_se_account_set_vat_box (account, box->second))
                    ++with_box;
                if (codes != source.sru.end ())
                    if (auto code {codes->code_of (
                            text (xaccAccountGetCode (account)))};
                        !code.empty () &&
                        gnc_se_account_set_reporting_code (account,
                                                           std::string {code}))
                        ++with_code;
                xaccAccountCommitEdit (account);
                made[one.from] = account;
            }
            forget_vat_roles (false);
            if (taken)
                gnc_se_book_set_setting (book, "legal-form", legal_form);
            gnc_se_book_set_setting (book, "chart-template", source.id);
            if (!source.report_layout.empty ())
                gnc_se_book_set_setting (book, "report-layout",
                                         source.report_layout);

            /* Translators: the first %s is the name of a template for a
             * chart of accounts, the second a checksum of its file. */
            auto told {g_strdup_printf (
                _("The chart of accounts was read from the template %s "
                  "(SHA-256 %s): %d accounts."),
                source.id.c_str (), file.checksum.c_str (), loaded.accounts)};
            std::string event {told};
            g_free (told);
            if (with_box > 0)
            {
                /* Translators: how many accounts, and the name of the list
                 * that says which boxes they belong to. */
                auto boxes {g_strdup_printf (
                    _("%d of them belong to boxes of the VAT return, as in "
                      "the list %s."), with_box, source.vat.id.c_str ())};
                event += std::string {" "} + boxes;
                g_free (boxes);
            }
            if (with_code > 0)
            {
                /* Translators: how many accounts, and the name of the list
                 * that says which fields of a tax form they belong to. */
                auto fields {g_strdup_printf (
                    _("%d of them have reporting codes, as in the list %s."),
                    with_code, codes->id.c_str ())};
                event += std::string {" "} + fields;
                g_free (fields);
            }
            if (taken)
                event += std::string {" "} +
                    (legal_form == "sole-trader"
                         /* Translators: what kind of company it is. */
                         ? _("The company is taken to be a sole trader.")
                         : _("The company is taken to be a limited company."));
            if (!loaded.skipped.empty ())
            {
                std::string list;
                for (const auto& number : loaded.skipped)
                    list += (list.empty () ? "" : ", ") + number;
                auto more {g_strdup_printf (
                    _("Not read, as their numbers were already used: %s."),
                    list.c_str ())};
                event += std::string {" "} + more;
                g_free (more);
            }
            gnc_se_history_release (book, event);
            return loaded;
        });
    }

    /* What stands on an account for a period: what it opens with, and
     * the entries of the period by date and, within a date, in the order
     * of entry. Balance sheet accounts open with everything before the
     * period; income and expense accounts with what the fiscal year has
     * come to so far. */
    struct AccountLedger
    {
        gnc_numeric opening = gnc_numeric_zero ();
        gnc_numeric debit = gnc_numeric_zero ();
        gnc_numeric credit = gnc_numeric_zero ();
        std::vector<const Split*> period;
        bool any = false;

        gnc_numeric closing () const
        {
            return gnc_numeric_sub_fixed (gnc_numeric_add_fixed (opening, debit),
                                          credit);
        }
    };

    AccountLedger account_ledger (const ::Account* account, time64 start,
                                  time64 end, time64 year_start,
                                  bool posted_only, bool with_lines) const
    {
        AccountLedger result;
        bool result_account {is_result_type (xaccAccountGetType (account))};
        for (auto split : xaccAccountGetSplits (account))
        {
            auto trans {xaccSplitGetParent (split)};
            if (!trans || xaccTransGetVoidStatus (trans) ||
                (posted_only && !gnc_se_trans_is_locked (trans)))
                continue;
            auto posted {xaccTransRetDatePosted (trans)};
            if (posted > end)
                continue;
            auto value {xaccSplitGetValue (split)};
            if (posted < start)
            {
                if (!result_account || posted >= year_start)
                {
                    result.opening = gnc_numeric_add_fixed (result.opening, value);
                    result.any = true;
                }
                continue;
            }
            result.any = true;
            if (gnc_numeric_negative_p (value))
                result.credit = gnc_numeric_add_fixed (result.credit,
                                                       gnc_numeric_neg (value));
            else
                result.debit = gnc_numeric_add_fixed (result.debit, value);
            if (with_lines)
                result.period.push_back (split);
        }
        std::stable_sort (result.period.begin (), result.period.end (),
                          [] (const Split* a, const Split* b)
                          {
                              auto ta {xaccSplitGetParent (a)};
                              auto tb {xaccSplitGetParent (b)};
                              return std::make_pair (xaccTransRetDatePosted (ta),
                                                     gnc_se_trans_get_seq (ta)) <
                                     std::make_pair (xaccTransRetDatePosted (tb),
                                                     gnc_se_trans_get_seq (tb));
                          });
        return result;
    }

    LedgerLine ledger_line (const ::Account* account, const Split* split,
                            gnc_numeric balance) const
    {
        auto trans {xaccSplitGetParent (split)};
        auto memo {text (xaccSplitGetMemo (split))};
        LedgerLine line {};
        line.voucher_id = id_of (xaccTransGetGUID (trans));
        line.voucher = gnc_se_trans_get_voucher (trans);
        line.date = format_date (xaccTransGetDatePostedGDate (trans));
        line.text = memo.empty () ? text (xaccTransGetDescription (trans)) : memo;
        line.amount = amount (xaccSplitGetValue (split));
        line.balance = amount (balance);
        line.series = series_of (trans);
        line.number = gnc_se_trans_get_number (trans);
        line.sequence = gnc_se_trans_get_seq (trans);
        line.entered = xaccTransGetDateEntered (trans);
        line.posted = gnc_se_trans_is_locked (trans) != 0;
        for (auto node = xaccTransGetSplitList (trans); node; node = node->next)
        {
            auto other {xaccSplitGetAccount (GNC_SPLIT (node->data))};
            if (!other || other == account)
                continue;
            auto number {text (xaccAccountGetCode (other))};
            if (number.empty ())
                number = name_on (other, line.date);
            if (std::find (line.counter_accounts.begin (),
                           line.counter_accounts.end (), number) ==
                line.counter_accounts.end ())
                line.counter_accounts.push_back (number);
        }
        std::sort (line.counter_accounts.begin (), line.counter_accounts.end ());
        auto commodity {xaccAccountGetCommodity (account)};
        if (!gnc_commodity_equal (commodity, currency))
            line.foreign_amount = format_amount (
                xaccSplitGetAmount (split), gnc_commodity_get_fraction (commodity));
        return line;
    }

    /* The period of a report, checked: the first and the last moment of
     * it, and the first of the fiscal year that it begins in. */
    struct Period
    {
        time64 start;
        time64 end;
        time64 year_start;
    };
    Result<Period> period (const std::string& from, const std::string& to) const
    {
        auto first {parse_date (from)};
        auto last {parse_date (to)};
        if (!first)
            return refuse ("date.invalid", "The date is not a date.", "from");
        if (!last || g_date_compare (&*last, &*first) < 0)
            return refuse ("date.invalid", "The period ends before it begins.",
                           "to");
        auto year {gnc_se_book_get_fiscal_year (book, *first)};
        return Period {gnc_time64_get_day_start_gdate (&*first),
                       gnc_time64_get_day_end_gdate (&*last),
                       gnc_time64_get_day_start_gdate (&year.start)};
    }

    /* --- What VAT there is in a transaction --------------------------- */

    /* What an account is to a voucher that moves VAT to the settlement
     * account. */
    enum class VatRole : uint8_t { NONE, TAX, SETTLEMENT, ROUNDING };
    using VatRoles = std::unordered_map<const ::Account*, VatRole>;
    /* Those that the registers were filed by. */
    mutable VatRoles vat_roles;

    /* The account for the VAT to pay, or for what the dropping of the öre
     * leaves: the one that was chosen, or the one with the number that the
     * chart has for it. None if it cannot be used for that: accounts change
     * after they were chosen. */
    ::Account* vat_account (const char* setting, const std::string& number) const
    {
        ::Account* account = nullptr;
        if (auto chosen {gnc_se_book_get_setting (book, setting)};
            !chosen.empty ())
            account = find_account (chosen);
        if (!account && !number.empty ())
            account = gnc_account_lookup_by_code (root (), number.c_str ());
        return account && takes_vat (account) ? account : nullptr;
    }
    bool takes_vat (const ::Account* account) const
    {
        return !xaccAccountGetPlaceholder (account) &&
            gnc_commodity_equal (xaccAccountGetCommodity (account), currency) &&
            gnc_se_account_get_vat_box (account).empty ();
    }
    /* For a period that ends on @a day; as the chart is now without one. */
    ::Account* settlement_account (const std::string& day = "") const
    {
        return vat_account ("vat-settlement", roles_on (day).vat_settlement);
    }
    ::Account* rounding_account (const std::string& day = "") const
    {
        return vat_account ("vat-rounding", roles_on (day).vat_rounding);
    }

    VatRole vat_role (const ::Account* account) const
    {
        auto box {gnc_se_account_get_vat_box (account)};
        if (vat::is_tax_box (box))
            return VatRole::TAX;
        /* By the number in any edition that the company has had: what an
         * account is for does not end with the year. */
        auto number {text (xaccAccountGetCode (account))};
        auto ever {roles_ever ()};
        if (account == settlement_account () ||
            (!number.empty () &&
             std::any_of (ever.begin (), ever.end (), [&] (const chart::Roles& roles)
                          {
                              return number == roles.vat_settlement ||
                                  number == roles.vat_claim;
                          })))
            return VatRole::SETTLEMENT;
        if (account == rounding_account () ||
            (!number.empty () &&
             std::any_of (ever.begin (), ever.end (), [&] (const chart::Roles& roles)
                          { return number == roles.vat_rounding; })))
            return VatRole::ROUNDING;
        return VatRole::NONE;
    }

    VatSettings vat_settings () const
    {
        return {gnc_se_book_get_setting (book, "vat-period"),
                gnc_se_book_get_setting (book, "vat-start"),
                gnc_se_book_get_setting (book, "vat-large") == "1",
                gnc_se_book_get_setting (book, "vat-settlement"),
                gnc_se_book_get_setting (book, "vat-rounding")};
    }

    /* The settings for VAT as they will be after a change, checked. */
    Result<VatSettings> check_vat (const CompanyChange& change) const
    {
        auto result {vat_settings ()};
        if (change.vat_period)
        {
            result.period = *change.vat_period;
            static const std::set<std::string> known {"none", "month", "quarter",
                                                      "year"};
            if (!known.contains (result.period))
                return refuse ("company.vat-period-unknown",
                               "VAT is reported by \"month\", \"quarter\" or "
                               "\"year\", or it is \"none\".", "vat_period");
        }
        if (change.vat_start)
        {
            auto start {vat::parse_date (*change.vat_start)};
            /* A period for every month since then is gone through. */
            if (!start || start->day () != std::chrono::day {1} ||
                start->year () < std::chrono::year {1970})
                return refuse ("company.vat-start-invalid",
                               "VAT is reported from the first day of a month, "
                               "in 1970 at the earliest.",
                               "vat_start");
            if (*change.vat_start != result.start && !reported_periods ().empty ())
                return refuse ("company.vat-start-fixed",
                               "A VAT return has been made, so the day that VAT "
                               "is reported from is settled.", "vat_start");
            result.start = *change.vat_start;
        }
        else if (result.start.empty () && change.vat_period &&
                 result.period != "none")
        {
            GDate today;
            gnc_gdate_set_today (&today);
            auto year {gnc_se_book_get_fiscal_year (book, today)};
            result.start = vat::format_date (
                vat::month_of (vat_date (year.start)).start);
        }
        if (change.vat_above_40_million)
            result.above_40_million = *change.vat_above_40_million;
        auto account {[&] (const std::optional<std::string>& wanted,
                           std::string& into, bool of_balance,
                           const char* field) -> Result<void>
                      {
                          if (!wanted)
                              return {};
                          into = *wanted;
                          if (into.empty ())
                              return {};
                          auto found {find_account (into)};
                          if (!found)
                              return refuse ("account.not-found",
                                             "There is no such account.", field);
                          if (!takes_vat (found) ||
                              (of_balance &&
                               is_result_type (xaccAccountGetType (found))))
                              return refuse (
                                  "company.vat-account-invalid",
                                  "The account is a heading, in another currency, "
                                  "belongs to a box of the VAT return itself, or "
                                  "is not on the balance sheet.", field);
                          into = id_of (xaccAccountGetGUID (found));
                          return {};
                      }};
        if (auto right {account (change.vat_settlement_account,
                                 result.settlement_account, true,
                                 "vat_settlement_account")}; !right)
            return std::unexpected (right.error ());
        if (auto right {account (change.vat_rounding_account,
                                 result.rounding_account, false,
                                 "vat_rounding_account")}; !right)
            return std::unexpected (right.error ());
        if (!result.rounding_account.empty () &&
            result.rounding_account == result.settlement_account)
            return refuse ("company.vat-account-invalid",
                           "The VAT and the rounding go to different accounts.",
                           "vat_rounding_account");
        return result;
    }

    void set_vat (const VatSettings& settings)
    {
        auto was {vat_settings ()};
        auto set {[this] (const char* name, const std::string& before,
                          const std::string& now)
                  {
                      if (before != now)
                          gnc_se_book_set_setting (book, name, now);
                  }};
        set ("vat-period", was.period, settings.period);
        set ("vat-start", was.start, settings.start);
        set ("vat-large", was.above_40_million ? "1" : "",
             settings.above_40_million ? "1" : "");
        set ("vat-settlement", was.settlement_account,
             settings.settlement_account);
        set ("vat-rounding", was.rounding_account, settings.rounding_account);
        if (was.settlement_account != settings.settlement_account ||
            was.rounding_account != settings.rounding_account)
            forget_vat_roles (true);
    }

    /* An account came or went, or is something else to the VAT than it
     * was. @a refile: which transactions move VAT may have changed. */
    void forget_vat_roles (bool refile)
    {
        vat_roles.clear ();
        if (refile)
            registers.built = false;
    }

    /* Whether a transaction does nothing but move VAT to the settlement
     * account, by its lines: one made by hand, or in another program.
     * @a roles holds what has been worked out of the accounts so far. */
    bool moves_vat (const Transaction* trans, VatRoles& roles) const
    {
        bool tax = false, settlement = false;
        for (auto node = xaccTransGetSplitList (trans); node; node = node->next)
        {
            auto account {xaccSplitGetAccount (GNC_SPLIT (node->data))};
            if (!account)
                return false;
            auto found {roles.find (account)};
            if (found == roles.end ())
                found = roles.emplace (account, vat_role (account)).first;
            switch (found->second)
            {
            case VatRole::NONE: return false;
            case VatRole::TAX: tax = true; break;
            case VatRole::SETTLEMENT: settlement = true; break;
            case VatRole::ROUNDING: break;
            }
        }
        return tax && settlement;
    }

    /* The kinds that a transaction is of. */
    uint8_t kind_of (const Transaction* trans, VatRoles& roles) const
    {
        uint8_t kind = 0;
        if (gnc_se_trans_is_locked (trans))
            kind |= KIND_POSTED;
        if (gnc_se_trans_is_result_transfer (trans))
            kind |= KIND_TRANSFER;
        if (!gnc_se_trans_get_vat_transfer (trans).empty () ||
            moves_vat (trans, roles))
            kind |= KIND_VAT_TRANSFER;
        else if (!gnc_se_trans_get_vat_period (trans).empty ())
            kind |= KIND_VAT_MOVED;
        return kind;
    }

    /* What each account comes to over each of some spans of time, debit
     * positive: one pass over the books for a whole report. Transactions of
     * the kinds in @a skipped are left out. */
    struct Span
    {
        time64 start; /* The first moment; INT64_MIN for all time before. */
        time64 end;
    };
    struct Summed
    {
        ::Account* account;
        std::vector<gnc_numeric> sums; /* One for each span. */
    };
    std::vector<Summed> sum_splits (const std::vector<Span>& spans,
                                    bool posted_only, uint8_t skipped) const
    {
        std::vector<Summed> result;
        VatRoles roles; /* Not those of the registers. */
        auto list {gnc_account_get_descendants_sorted (root ())};
        for (auto node = list; node; node = node->next)
        {
            auto account {static_cast<::Account*> (node->data)};
            Summed summed {account, std::vector<gnc_numeric> (
                               spans.size (), gnc_numeric_zero ())};
            for (auto split : xaccAccountGetSplits (account))
            {
                auto trans {xaccSplitGetParent (split)};
                if (!trans || xaccTransGetVoidStatus (trans) ||
                    (posted_only && !gnc_se_trans_is_locked (trans)) ||
                    (skipped && (kind_of (trans, roles) & skipped)))
                    continue;
                auto posted {xaccTransRetDatePosted (trans)};
                auto value {xaccSplitGetValue (split)};
                for (size_t i = 0; i < spans.size (); ++i)
                    if (posted >= spans[i].start && posted <= spans[i].end)
                        summed.sums[i] = gnc_numeric_add_fixed (summed.sums[i],
                                                                value);
            }
            result.push_back (std::move (summed));
        }
        g_list_free (list);
        return result;
    }

    /* The balance report or the result report, laid out. */
    Result<Report> report (bool balance, const ReportLayout& layout,
                           const ReportQuery& query) const
    {
        if (auto valid {check_layout (layout)}; !valid)
            return std::unexpected (valid.error ());
        auto first {parse_date (query.from)};
        auto last {parse_date (query.to)};
        if (!first)
            return refuse ("date.invalid", "The date is not a date.", "from");
        if (!last || g_date_compare (&*last, &*first) < 0)
            return refuse ("date.invalid", "The period ends before it begins.",
                           "to");

        /* The columns, and the span of time that each one sums. */
        const time64 ever {std::numeric_limits<time64>::min ()};
        auto year_before {[] (GDate date)
                          {
                              g_date_subtract_years (&date, 1);
                              return date;
                          }};
        auto day_before {[] (GDate date)
                         {
                             g_date_subtract_days (&date, 1);
                             return date;
                         }};
        auto begins {[] (const GDate& date)
                     { return gnc_time64_get_day_start_gdate (&date); }};
        auto ends {[] (const GDate& date)
                   { return gnc_time64_get_day_end_gdate (&date); }};
        Report result {balance ? "balance" : "result", layout.id, query.from,
                       query.to, text (gnc_commodity_get_mnemonic (currency)),
                       query.posted_only, {}, {}, {}};
        std::vector<Span> spans;
        auto column {[&] (const char* id, const GDate* from, const GDate& to)
                     {
                         result.columns.push_back (
                             {id, from ? format_date (*from) : "",
                              format_date (to)});
                         spans.push_back ({from ? begins (*from) : ever,
                                           ends (to)});
                     }};
        if (balance)
        {
            auto eve {day_before (*first)};
            column ("opening", nullptr, eve);
            column ("period", &*first, *last);
            column ("closing", nullptr, *last);
            if (query.compare_previous_year)
                column ("previous-closing", nullptr, year_before (*last));
        }
        else
        {
            auto year {gnc_se_book_get_fiscal_year (book, *first)};
            column ("period", &*first, *last);
            column ("year", &year.start, *last);
            if (query.compare_previous_year)
            {
                auto then_first {year_before (*first)};
                auto then_last {year_before (*last)};
                auto then_year {gnc_se_book_get_fiscal_year (book, then_first)};
                column ("previous-period", &then_first, then_last);
                column ("previous-year", &then_year.start, then_last);
            }
        }
        auto width {spans.size ()};
        using Sums = std::vector<gnc_numeric>;
        const Sums nothing (width, gnc_numeric_zero ());
        auto add {[width] (Sums& to, const Sums& what)
                  {
                      for (size_t i = 0; i < width; ++i)
                          to[i] = gnc_numeric_add_fixed (to[i], what[i]);
                  }};
        auto any {[] (const Sums& sums)
                  {
                      return std::any_of (sums.begin (), sums.end (),
                                          [] (gnc_numeric value)
                                          { return !gnc_numeric_zero_p (value); });
                  }};
        auto shown {[this] (const Sums& sums, bool credit)
                    {
                        std::vector<std::string> amounts;
                        for (auto value : sums)
                            amounts.push_back (
                                amount (credit ? gnc_numeric_neg (value) : value));
                        return amounts;
                    }};

        /* The accounts of the report, those that have anything in a
         * column; the other report's accounts make up the result that
         * the balance report shows. */
        auto all {sums_of_spans (spans, query.posted_only,
                                 balance ? 0 : KIND_TRANSFER)};
        std::vector<const Summed*> accounts;
        Sums carried {nothing}; /* Income and expenses, in the balance report. */
        Sums everything {nothing};
        for (const auto& summed : all)
        {
            add (everything, summed.sums);
            bool of_result {is_result_type (xaccAccountGetType (summed.account))};
            if (of_result == balance)
            {
                add (carried, summed.sums);
                continue;
            }
            if (any (summed.sums))
                accounts.push_back (&summed);
        }

        /* Which part of the layout each account stands under: the first
         * one that points it out; the rest for what none does. */
        std::vector<const LayoutNode*> leaves;
        const LayoutNode* rest = nullptr;
        std::function<void (const std::vector<LayoutNode>&)> collect {
            [&] (const std::vector<LayoutNode>& nodes)
            {
                for (const auto& node : nodes)
                    if (node.kind == "accounts")
                        leaves.push_back (&node);
                    else if (node.kind == "rest")
                        rest = &node;
                    else if (node.kind == "group")
                        collect (node.children);
            }};
        const auto& top {balance ? layout.balance : layout.result};
        collect (top);
        std::map<const LayoutNode*, std::vector<const Summed*>> members;
        std::vector<const Summed*> unplaced;
        for (auto summed : accounts)
        {
            auto number {text (xaccAccountGetCode (summed->account))};
            auto type {type_name (xaccAccountGetType (summed->account))};
            const LayoutNode* place = nullptr;
            for (auto leaf : leaves)
                if (leaf->ranges.empty ()
                    ? std::find (leaf->types.begin (), leaf->types.end (), type) !=
                          leaf->types.end ()
                    : in_ranges (number, leaf->ranges))
                {
                    place = leaf;
                    break;
                }
            if (place)
                members[place].push_back (summed);
            else if (rest)
                members[rest].push_back (summed);
            else
                unplaced.push_back (summed);
        }

        auto language {gnc_se_book_get_setting (book, "language")};
        auto label {[&language] (const LayoutNode& node)
                    {
                        auto found {node.title.find (language)};
                        if (found != node.title.end ())
                            return found->second;
                        return node.title.empty () ? node.id
                                                   : node.title.begin ()->second;
                    }};
        auto heading_of {[&query] (const ::Account* account)
                         {
                             auto number {text (xaccAccountGetCode (account))};
                             auto name {name_on (account, query.to)};
                             return number.empty () ? name : number + " " + name;
                         }};

        /* The rows of a set of accounts under one heading of the layout. */
        Sums running {nothing}; /* Every account so far: what a total sums. */
        auto emit_accounts {
            [&] (const std::string& id, const std::string& title, bool credit,
                 bool chart_headings, int level,
                 const std::vector<const Summed*>& of) -> Sums
            {
                Sums sum {nothing};
                if (of.empty ())
                    return sum;
                for (auto summed : of)
                    add (sum, summed->sums);
                result.rows.push_back (
                    {"heading", level, id, title, "", "", shown (sum, credit)});
                /* Under the chart's own headings, unless they all stand
                 * under one: that would say the same thing twice. */
                std::vector<::Account*> parents;
                for (auto summed : of)
                {
                    auto parent {gnc_account_get_parent (summed->account)};
                    if (std::find (parents.begin (), parents.end (), parent) ==
                        parents.end ())
                        parents.push_back (parent);
                }
                bool nested {chart_headings && parents.size () > 1};
                for (auto parent : parents)
                {
                    bool under {nested && parent != root ()};
                    if (under)
                    {
                        Sums below {nothing};
                        for (auto summed : of)
                            if (gnc_account_get_parent (summed->account) == parent)
                                add (below, summed->sums);
                        result.rows.push_back (
                            {"heading", level + 1, "", heading_of (parent), "",
                             text (xaccAccountGetCode (parent)),
                             shown (below, credit)});
                    }
                    for (auto summed : of)
                    {
                        if (nested &&
                            gnc_account_get_parent (summed->account) != parent)
                            continue;
                        result.rows.push_back (
                            {"account", level + (under ? 2 : 1), "",
                             name_on (summed->account, query.to),
                             id_of (xaccAccountGetGUID (summed->account)),
                             text (xaccAccountGetCode (summed->account)),
                             shown (summed->sums, credit)});
                    }
                    if (!nested)
                        break;
                }
                add (running, sum);
                return sum;
            }};

        std::function<Sums (const std::vector<LayoutNode>&, bool, int)> emit {
            [&] (const std::vector<LayoutNode>& nodes, bool inherited,
                 int level) -> Sums
            {
                Sums sum {nothing};
                for (const auto& node : nodes)
                {
                    bool credit {inherited || node.credit};
                    if (node.kind == "group")
                    {
                        auto at {result.rows.size ()};
                        result.rows.push_back (
                            {"heading", level, node.id, label (node), "", "", {}});
                        auto below {emit (node.children, credit, level + 1)};
                        if (result.rows.size () == at + 1)
                            result.rows.pop_back (); /* Nothing under it. */
                        else
                            result.rows[at].amounts = shown (below, credit);
                        add (sum, below);
                    }
                    else if (node.kind == "accounts" || node.kind == "rest")
                        add (sum, emit_accounts (node.id, label (node), credit,
                                                 node.chart_headings, level,
                                                 members[&node]));
                    else if (node.kind == "result")
                    {
                        if (any (carried))
                            result.rows.push_back (
                                {"computed", level, node.id, label (node), "", "",
                                 shown (carried, credit)});
                        add (sum, carried);
                    }
                    else if (node.kind == "total")
                        result.rows.push_back (
                            {"total", level, node.id, label (node), "", "",
                             shown (running, credit)});
                }
                return sum;
            }};
        emit (top, false, 0);
        /* A layout without a part for the rest gets one: no account that
         * has anything on it is ever left out of a report. */
        if (!unplaced.empty ())
            emit_accounts ("rest", _("Other accounts"), !balance, false, 0,
                           unplaced);

        if (balance)
            result.difference = shown (everything, false);
        return result;
    }

    /* --- The rows of a tax form (design 18) --------------------------- */

    TaxFormStatement tax_form_statement (std::span<const sru::Form> forms,
                                         const GncSeFiscalYear& year) const
    {
        auto language {gnc_se_book_get_setting (book, "language")};
        if (language.empty ())
            language = "sv";
        TaxFormStatement result;
        auto told {to_year (year)};
        result.year = told.key;
        result.start = told.start;
        result.end = told.end;
        result.currency = text (gnc_commodity_get_mnemonic (currency));
        result.legal_form = gnc_se_book_get_setting (book, "legal-form");
        result.form = std::string {sru::form_of_legal_form (result.legal_form)};
        result.period = sru::period_of (vat_date (year.end));
        result.stopped = false;

        auto in_units {[this] (int64_t value)
                       { return amount (gnc_numeric_create (value, fraction)); }};
        std::vector<sru::Finding> findings;
        auto form {result.form.empty ()
                       ? nullptr
                       : sru::form_for (forms, result.form, result.period)};
        if (!form)
            findings.push_back ({"sru.form-unknown", true});
        else
        {
            result.fields_of = form->period;
            /* What the accounts of the balance sheet stand at on the last
             * day, and what the year moved on the others, without the
             * voucher that moves its result. With the vouchers that are not
             * posted, so that the rows can be looked at before the year is. */
            auto first {year.start}, last {year.end};
            auto end {gnc_time64_get_day_end_gdate (&last)};
            std::unordered_map<const ::Account*, gnc_numeric> balances, moved;
            for (const auto& summed :
                 sums_of_spans ({{INT64_MIN, end}}, false, 0))
                balances.emplace (summed.account, summed.sums[0]);
            for (const auto& summed :
                 sums_of_spans ({{gnc_time64_get_day_start_gdate (&first), end}},
                                false, KIND_TRANSFER))
                moved.emplace (summed.account, summed.sums[0]);
            std::vector<sru::AccountAmount> accounts;
            auto list {gnc_account_get_descendants_sorted (root ())};
            for (auto node = list; node; node = node->next)
            {
                auto account {static_cast<::Account*> (node->data)};
                bool of_result {is_result_type (xaccAccountGetType (account))};
                const auto& from {of_result ? moved : balances};
                auto found {from.find (account)};
                auto value {found == from.end () ? gnc_numeric_zero ()
                                                 : found->second};
                accounts.push_back (
                    {id_of (xaccAccountGetGUID (account)),
                     text (xaccAccountGetCode (account)),
                     name_on (account, told.end),
                     gnc_se_account_get_reporting_code (account), !of_result,
                     gnc_numeric_convert (value, fraction,
                                          GNC_HOW_RND_ROUND_HALF_UP).num});
            }
            g_list_free (list);

            auto rows {sru::work_out (*form, accounts, fraction)};
            result.result = in_units (rows.result);
            for (const auto& row : rows.rows)
            {
                const auto& field {*form->find (row.code)};
                TaxFormRow shown {
                    row.code, field.row, field.part,
                    field.sign == '*' ? std::string {}
                                      : std::string (1, field.sign),
                    language == "en" ? field.title_en : field.title_sv,
                    row.amount, in_units (row.exact), {},
                    row.result_added == 0 ? std::string {}
                                          : in_units (row.result_added)};
                for (const auto& account : row.accounts)
                    shown.accounts.push_back ({account.id, account.number,
                                               account.name,
                                               in_units (account.amount)});
                result.rows.push_back (std::move (shown));
            }
            findings = std::move (rows.findings);
            if (form->period != result.period)
                findings.push_back ({"sru.fields-of-other-period", false});
        }

        /* What the files need of the year and of the company. */
        auto last_day {year.end};
        if (gnc_time64_get_day_end_gdate (&last_day) >= gnc_time (nullptr))
            findings.push_back ({"sru.year-not-ended", true});
        else if (auto lock {gnc_se_book_get_lock_date (book)};
                 !lock || g_date_compare (&*lock, &year.end) < 0)
            findings.push_back ({"sru.year-not-posted", true});
        if (result.currency != "SEK")
            findings.push_back ({"sru.not-in-kronor", true});
        if (form)
        {
            if (!sru::identity (
                    gnc_se_book_get_setting (book, "organisation-number"),
                    result.legal_form == "sole-trader"))
                findings.push_back ({"sru.identity-missing", true});
            if (!sru::missing_of (tax_form_sender ()).empty ())
                findings.push_back ({"sru.sender-incomplete", true});
        }

        /* What has been made of the year before, and whether the books
         * still say it. */
        for (auto& filing : tax_form_filings ())
            if (filing.year == result.year)
                result.filings.push_back (std::move (filing));
        if (!form)
            result.state = "none";
        else if (result.filings.empty ())
            result.state = "open";
        else
        {
            const auto& last {result.filings.back ()};
            result.state = last.form == result.form &&
                               last.period == result.period &&
                               last.start == result.start &&
                               last.end == result.end &&
                               last.rows == filed_rows (result)
                               ? "filed" : "changed";
        }
        if (result.state == "changed")
            findings.push_back ({"sru.changed", false});

        Digest digest;
        digest.add (result.state);
        digest.add (std::to_string (result.filings.size ()));
        for (const auto& field : {result.year, result.start, result.end,
                                  result.form, result.period,
                                  result.fields_of})
            digest.add (field);
        for (const auto& row : result.rows)
        {
            digest.add (row.code);
            digest.add (row.exact);
            for (const auto& account : row.accounts)
            {
                digest.add (account.id);
                digest.add (account.amount);
            }
        }
        /* Those that stop are first, each kind in the order it was found. */
        std::stable_sort (findings.begin (), findings.end (),
                          [] (const sru::Finding& a, const sru::Finding& b)
                          { return a.stops && !b.stops; });
        for (auto& finding : findings)
        {
            digest.add (finding.id);
            result.stopped = result.stopped || finding.stops;
            result.findings.push_back (
                {finding.id, finding.stops,
                 std::string {sru::remark_text (finding.id, language)},
                 std::move (finding.accounts), std::move (finding.fields),
                 finding.amount == 0 ? std::string {}
                                     : in_units (finding.amount)});
        }
        result.etag = digest.etag ();
        return result;
    }

    /* --- What was made of the rows -------------------------------------- */

    static constexpr const char* tax_form_filing_kind {"tax-form-filing"};

    /* The rows as a file has them: those that are not zero. */
    static std::vector<TaxFormFiledRow> filed_rows (const TaxFormStatement& rows)
    {
        std::vector<TaxFormFiledRow> filed;
        for (const auto& row : rows.rows)
            if (row.amount != 0)
                filed.push_back ({row.code, row.amount});
        return filed;
    }

    static std::string to_base64 (std::string_view bytes)
    {
        auto coded {g_base64_encode (
            reinterpret_cast<const guchar*> (bytes.data ()), bytes.size ())};
        std::string result {coded};
        g_free (coded);
        return result;
    }

    static std::string from_base64 (const std::string& coded)
    {
        gsize length {0};
        auto bytes {g_base64_decode (coded.c_str (), &length)};
        std::string result {reinterpret_cast<const char*> (bytes), length};
        g_free (bytes);
        return result;
    }

    static TaxFormFiling told_filing (const GncSeRecord& record,
                                      const KeptTaxFormFiling& kept)
    {
        TaxFormFiling told;
        told.number = record.number;
        told.year = kept.year;
        told.start = kept.start;
        told.end = kept.end;
        told.form = kept.form;
        told.period = kept.period;
        told.fields_of = kept.fields_of;
        told.made_at = {record.made};
        told.made_by = record.made_by;
        told.result = kept.result;
        told.rows = kept.rows;
        told.files = {
            {"INFO.SRU", static_cast<int64_t> (from_base64 (kept.info).size ()),
             kept.info_sha256},
            {"BLANKETTER.SRU",
             static_cast<int64_t> (from_base64 (kept.forms).size ()),
             kept.forms_sha256}};
        return told;
    }

    /* The record of a filing and what it holds, by its number; nothing if
     * there is none, or if it is not as we wrote it. */
    std::optional<std::pair<const GncSeRecord*, KeptTaxFormFiling>>
    kept_tax_form_filing (int64_t number) const
    {
        for (auto record :
             gnc_se_book_get_records (book).of_kind (tax_form_filing_kind))
            if (record->sealed && record->number == number)
                if (auto kept {from_kept<KeptTaxFormFiling> (record->body)})
                    return std::pair {record, std::move (*kept)};
        return std::nullopt;
    }

    /* Every filing, in the order of the numbers. */
    std::vector<TaxFormFiling> tax_form_filings () const
    {
        std::vector<TaxFormFiling> all;
        for (auto record :
             gnc_se_book_get_records (book).of_kind (tax_form_filing_kind))
            if (record->sealed)
                if (auto kept {from_kept<KeptTaxFormFiling> (record->body)})
                    all.push_back (told_filing (*record, *kept));
        std::sort (all.begin (), all.end (),
                   [] (const TaxFormFiling& a, const TaxFormFiling& b)
                   { return a.number < b.number; });
        return all;
    }

    /* A point in time as the company reads its clock, for the files. */
    static sru::Moment tax_form_moment (time64 when)
    {
        struct tm parts {};
        gnc_localtime_r (&when, &parts);
        return {std::chrono::year {parts.tm_year + 1900} /
                    static_cast<unsigned> (parts.tm_mon + 1) /
                    static_cast<unsigned> (parts.tm_mday),
                parts.tm_hour, parts.tm_min, parts.tm_sec};
    }

    /* Who sends the files: the company, with the address that its invoices
     * have. The number is as the files write it, or empty. */
    sru::Sender tax_form_sender () const
    {
        sru::Sender sender;
        auto legal_form {gnc_se_book_get_setting (book, "legal-form")};
        if (auto number {sru::identity (
                gnc_se_book_get_setting (book, "organisation-number"),
                legal_form == "sole-trader")})
            sender.identity = *number;
        sender.name = gnc_se_book_get_setting (book, "company-name");
        if (auto settings {invoicing->settings ()})
        {
            sender.address = settings->address.street;
            sender.postal_code = settings->address.postal_code;
            sender.city = settings->address.city;
            sender.email = settings->email;
            sender.phone = settings->phone;
        }
        return sender;
    }

    /* --- The VAT report ----------------------------------------------- */

    static vat::Date vat_date (const GDate& date)
    {
        return std::chrono::year {g_date_get_year (&date)} /
            static_cast<unsigned> (g_date_get_month (&date)) /
            static_cast<unsigned> (g_date_get_day (&date));
    }
    static GDate g_date (const vat::Date& date)
    {
        GDate result;
        g_date_set_dmy (&result,
                        static_cast<GDateDay> (static_cast<unsigned> (date.day ())),
                        static_cast<GDateMonth> (
                            static_cast<unsigned> (date.month ())),
                        static_cast<GDateYear> (static_cast<int> (date.year ())));
        return result;
    }

    /* A VAT period of the company's, with the returns that were made. */
    struct PeriodOfVat
    {
        vat::Period period;
        std::string kind; /* "month", "quarter" or "year". */
        std::vector<VatReturn> returns;
    };

    /* A return as the engine keeps it: "1" (the format), the kind of the
     * period, its first and last day, when it was made and by whom, the
     * organisation number, the voucher that moved the VAT, and the boxes as
     * "05=900,10=225", with ";" between. */
    static std::string encode_return (const PeriodOfVat& of, const VatReturn& made)
    {
        std::string boxes;
        for (const auto& [box, amount] : made.declared)
            if (box != "49")
                boxes += (boxes.empty () ? "" : ",") + box + "=" +
                    std::to_string (amount);
        return "1;" + of.kind + ";" + vat::format_date (of.period.start) + ";" +
            vat::format_date (of.period.end) + ";" + std::to_string (made.made) +
            ";" + escape_field (made.made_by) + ";" + made.organisation_number +
            ";" + made.voucher + ";" + boxes;
    }

    static std::optional<int64_t> whole_number (const std::string& text)
    {
        char* end = nullptr;
        auto value {g_ascii_strtoll (text.c_str (), &end, 10)};
        return text.empty () || *end != '\0' ? std::nullopt
                                             : std::optional<int64_t> {value};
    }

    /* Nothing if it is not one, which the check finds. */
    static std::optional<PeriodOfVat> decode_return (const GncSeVatReturn& kept)
    {
        auto parts {split_fields (kept.body, ';')};
        if (parts.size () != 9 || parts[0] != "1")
            return std::nullopt;
        auto start {vat::parse_date (parts[2])}, end {vat::parse_date (parts[3])};
        auto made {whole_number (parts[4])};
        if (!start || !end || !made)
            return std::nullopt;
        VatReturn result {kept.number, *made, unescape_field (parts[5]), parts[6],
                          kept.sha256, parts[7], {}};
        for (const auto& box : split_fields (parts[8], ','))
            if (box.size () > 3 && box[2] == '=' &&
                vat::is_account_box (box.substr (0, 2)))
                if (auto amount {whole_number (box.substr (3))})
                    result.declared[box.substr (0, 2)] = *amount;
        result.declared["49"] = vat::to_pay (amounts_of (result));
        return PeriodOfVat {{*start, *end}, parts[1], {std::move (result)}};
    }

    static vat::Amounts amounts_of (const VatReturn& made)
    {
        vat::Amounts amounts {made.declared.begin (), made.declared.end ()};
        amounts.erase ("49");
        return amounts;
    }

    /* The periods that returns have been made for, the first one first. */
    std::vector<PeriodOfVat> reported_periods () const
    {
        std::vector<PeriodOfVat> result;
        for (const auto& kept : gnc_se_book_get_vat_returns (book))
        {
            auto one {decode_return (kept)};
            if (!one)
                continue;
            if (!result.empty () && result.back ().period.key () == kept.period)
                result.back ().returns.push_back (std::move (one->returns[0]));
            else
                result.push_back (std::move (*one));
        }
        return result;
    }

    /* The periods that there are, the first one first. Those that have been
     * reported are what they were then, whatever the company has chosen
     * since; the others are laid out around them. */
    std::vector<PeriodOfVat> periods_of_vat () const
    {
        auto reported {reported_periods ()};
        auto settings {vat_settings ()};
        auto day {vat::parse_date (settings.start)};
        if (!day || settings.period.empty () || settings.period == "none")
            return reported;
        GDate now;
        gnc_gdate_set_today (&now);
        auto today {vat_date (now)};
        std::vector<PeriodOfVat> result;
        auto next {reported.begin ()};
        while (*day <= today || next != reported.end ())
        {
            vat::Period period;
            if (settings.period == "month")
                period = vat::month_of (*day);
            else if (settings.period == "quarter")
                period = vat::quarter_of (*day);
            else
                period.end = vat_date (
                    gnc_se_book_get_fiscal_year (book, g_date (*day)).end);
            /* VAT may be reported from here from the middle of one. */
            period.start = *day;
            if (next != reported.end () && next->period.start <= *day)
            {
                day = std::max (*day, vat::day_after (next->period.end));
                result.push_back (std::move (*next++));
                continue;
            }
            if (next != reported.end () && next->period.start <= period.end)
                period.end = vat::day_before (next->period.start);
            day = vat::day_after (period.end);
            result.push_back ({period, settings.period, {}});
        }
        return result;
    }

    Result<PeriodOfVat> period_of_vat (const std::string& key) const
    {
        for (auto& one : periods_of_vat ())
            if (one.period.key () == key)
                return std::move (one);
        return refuse ("vat.period-not-found",
                       "VAT is not reported for such a period here.", "period");
    }

    /* @a declared: what would be declared now. */
    VatPeriod to_vat_period (const PeriodOfVat& of,
                             const vat::Amounts& declared) const
    {
        auto due {vat::due_date (of.kind, of.period.end,
                                 vat_settings ().above_40_million)};
        GDate today;
        gnc_gdate_set_today (&today);
        return {of.period.key (), vat::format_date (of.period.start),
                vat::format_date (of.period.end),
                due ? vat::format_date (*due) : "",
                of.period.end < vat_date (today),
                of.returns.empty () ? "open"
                : amounts_of (of.returns.back ()) == declared ? "reported"
                                                              : "changed",
                vat::to_pay (declared), of.returns};
    }

    /* The vouchers that the VAT report does not count by their date, in the
     * order of the list of vouchers. */
    std::vector<Transaction*> vat_vouchers () const
    {
        std::vector<Transaction*> found;
        bool ready {registers_ready ()};
        if (ready)
            for (const auto& guid : registers.vat_vouchers)
                if (auto trans {xaccTransLookup (&guid, book)})
                    found.push_back (trans);
        auto order {[this] (std::vector<Transaction*>& list)
                    {
                        std::sort (list.begin (), list.end (),
                                   [this] (const Transaction* a,
                                           const Transaction* b)
                                   {
                                       return key_of (a, false) < key_of (b, false);
                                   });
                    }};
        order (found);
        if (ready && !checking)
            return found;
        VatRoles roles;
        std::vector<Transaction*> worked_out;
        for (auto trans : all_vouchers ())
            if (kind_of (trans, roles) & KINDS_OF_VAT)
                worked_out.push_back (trans);
        order (worked_out);
        if (ready && found != worked_out)
            registers_differ ("The vouchers that the VAT report leaves out");
        return worked_out;
    }

    /* What each account comes to in the return for a period, debit
     * positive, in the order of the chart; and the vouchers that are
     * counted, or left out, whatever their date. */
    struct VatSums
    {
        std::vector<std::pair<::Account*, gnc_numeric>> accounts;
        std::vector<Transaction*> transfers;
        std::vector<Transaction*> moved;
    };
    std::vector<VatSums> vat_sums (const std::vector<PeriodOfVat>& periods,
                                   bool posted_only) const
    {
        std::vector<VatSums> result (periods.size ());
        std::vector<Span> spans;
        std::map<std::string, size_t> place_of;
        for (const auto& one : periods)
        {
            auto first {g_date (one.period.start)}, last {g_date (one.period.end)};
            place_of[one.period.key ()] = spans.size ();
            spans.push_back ({gnc_time64_get_day_start_gdate (&first),
                              gnc_time64_get_day_end_gdate (&last)});
        }
        auto by_key {[&] (const std::string& key) -> std::optional<size_t>
                     {
                         auto found {place_of.find (key)};
                         return found == place_of.end ()
                             ? std::nullopt : std::optional {found->second};
                     }};
        auto by_date {[&] (time64 posted) -> std::optional<size_t>
                      {
                          for (size_t i = 0; i < spans.size (); ++i)
                              if (posted >= spans[i].start &&
                                  posted <= spans[i].end)
                                  return i;
                          return std::nullopt;
                      }};
        std::vector<std::unordered_map<const ::Account*, gnc_numeric>> more (
            periods.size ());
        VatRoles roles;
        for (auto trans : vat_vouchers ())
        {
            if (posted_only && !gnc_se_trans_is_locked (trans))
                continue;
            auto marked {gnc_se_trans_get_vat_transfer (trans)};
            if (!marked.empty () || moves_vat (trans, roles))
            {
                auto place {marked.empty ()
                            ? by_date (xaccTransRetDatePosted (trans))
                            : by_key (marked)};
                if (place)
                    result[*place].transfers.push_back (trans);
                continue;
            }
            auto place {by_key (gnc_se_trans_get_vat_period (trans))};
            if (!place)
                continue;
            result[*place].moved.push_back (trans);
            add_lines (trans, more[*place]);
        }
        for (const auto& summed : sums_of_spans (spans, posted_only, KINDS_OF_VAT))
            for (size_t i = 0; i < spans.size (); ++i)
            {
                auto sum {summed.sums[i]};
                if (auto found {more[i].find (summed.account)};
                    found != more[i].end ())
                    sum = gnc_numeric_add_fixed (sum, found->second);
                if (!gnc_numeric_zero_p (sum))
                    result[i].accounts.emplace_back (summed.account, sum);
            }
        return result;
    }

    static void add_lines (const Transaction* trans,
                           std::unordered_map<const ::Account*, gnc_numeric>& sums)
    {
        for (auto node = xaccTransGetSplitList (trans); node; node = node->next)
        {
            auto split {GNC_SPLIT (node->data)};
            auto& sum {sums.try_emplace (xaccSplitGetAccount (split),
                                         gnc_numeric_zero ()).first->second};
            sum = gnc_numeric_add_fixed (sum, xaccSplitGetValue (split));
        }
    }

    /* Whole kronor by box, without those that come to nothing. */
    vat::Amounts declared_from (const VatSums& sums) const
    {
        std::map<std::string, gnc_numeric> exact;
        for (const auto& [account, sum] : sums.accounts)
            if (auto box {vat::find_box (gnc_se_account_get_vat_box (account))})
            {
                auto& into {exact.try_emplace (std::string {box->number},
                                               gnc_numeric_zero ()).first->second};
                into = box->debit ? gnc_numeric_add_fixed (into, sum)
                                  : gnc_numeric_sub_fixed (into, sum);
            }
        vat::Amounts declared;
        for (const auto& [box, sum] : exact)
            if (auto kronor {vat::whole (units (sum), fraction)}; kronor != 0)
                declared[box] = kronor;
        return declared;
    }

    /* @a day is the last day of the period that it is said of. */
    VatAccount to_vat_account (const ::Account* account, gnc_numeric sum,
                               const std::string& day) const
    {
        return {id_of (xaccAccountGetGUID (account)),
                text (xaccAccountGetCode (account)), name_on (account, day),
                amount (sum)};
    }

    VatVoucher to_vat_voucher (const Transaction* trans) const
    {
        return {id_of (xaccTransGetGUID (trans)), gnc_se_trans_get_voucher (trans),
                format_date (xaccTransGetDatePostedGDate (trans)),
                text (xaccTransGetDescription (trans)),
                gnc_se_trans_is_locked (trans) != 0};
    }

    /* An amount in the currency's smallest unit. */
    int64_t units (gnc_numeric value) const
    {
        return gnc_numeric_num (gnc_numeric_convert (value, fraction,
                                                     GNC_HOW_RND_ROUND_HALF_UP));
    }

    VatReport vat_report (const PeriodOfVat& of, bool posted_only) const
    {
        const auto& period {of.period};
        auto last_day {vat::format_date (period.end)};
        auto all {std::move (vat_sums ({of}, false)[0])};
        auto declared_now {declared_from (all)};
        VatReport result {to_vat_period (of, declared_now),
                          text (gnc_commodity_get_mnemonic (currency)),
                          posted_only, {}, {}, {}, {}, std::nullopt};
        auto language {gnc_se_book_get_setting (book, "language")};
        auto sums {posted_only ? std::move (vat_sums ({of}, true)[0]) : all};
        for (auto trans : sums.transfers)
            result.transfers.push_back (to_vat_voucher (trans));
        for (auto trans : sums.moved)
            result.moved.push_back (to_vat_voucher (trans));

        std::map<std::string, std::vector<std::pair<::Account*, gnc_numeric>>,
                 std::less<>> in_box;
        VatRemark tax {"tax-without-box", false, "", {}, 0};
        VatRemark sales {"sales-without-box", false, "", {}, 0};
        for (const auto& [account, sum] : sums.accounts)
        {
            if (auto box {gnc_se_account_get_vat_box (account)}; !box.empty ())
            {
                in_box[box].emplace_back (account, sum);
                continue;
            }
            auto number {text (xaccAccountGetCode (account))};
            auto under {[&number] (std::initializer_list<const char*> groups)
                        {
                            return std::any_of (
                                groups.begin (), groups.end (),
                                [&number] (const char* group)
                                { return number.starts_with (group); });
                        }};
            /* Deferred VAT (2618, 2628, 2638, 2648) is not due yet. */
            bool deferred {number.size () >= 4 && number[3] == '8'};
            if (under ({"261", "262", "263", "264"}) && !deferred)
                tax.accounts.push_back (to_vat_account (account, sum, last_day));
            else if (xaccAccountGetType (account) == ACCT_TYPE_INCOME &&
                     under ({"3"}) && !under ({"37", "38", "396", "397"}))
                sales.accounts.push_back (
                    to_vat_account (account, sum, last_day));
        }

        auto declared {posted_only ? declared_from (sums) : declared_now};
        auto tax_to_pay {gnc_numeric_zero ()};
        for (const auto& box : vat::boxes ())
        {
            VatBox shown {std::string {box.number}, std::string {box.section},
                          std::string {language == "en" ? box.title_en
                                                        : box.title_sv},
                          "", 0, {}};
            auto sum {gnc_numeric_zero ()};
            if (auto found {in_box.find (box.number)}; found != in_box.end ())
                for (const auto& [account, debit] : found->second)
                {
                    auto value {box.debit ? debit : gnc_numeric_neg (debit)};
                    sum = gnc_numeric_add_fixed (sum, value);
                    shown.accounts.push_back (
                        to_vat_account (account, value, last_day));
                }
            if (vat::is_tax_box (box.number))
                tax_to_pay = box.debit ? gnc_numeric_sub_fixed (tax_to_pay, sum)
                                       : gnc_numeric_add_fixed (tax_to_pay, sum);
            if (box.number == "49")
            {
                shown.amount = amount (tax_to_pay);
                shown.declared = vat::to_pay (declared);
            }
            else
            {
                shown.amount = amount (sum);
                if (auto found {declared.find (box.number)};
                    found != declared.end ())
                    shown.declared = found->second;
            }
            result.boxes.push_back (std::move (shown));
        }

        auto remark {[&] (VatRemark what)
                     {
                         what.text = vat::remark_text (what.code, language);
                         result.remarks.push_back (std::move (what));
                     }};
        for (const auto& finding : vat::check (declared))
            remark ({finding.id, finding.stops, "", {}, 0});
        if (!tax.accounts.empty ())
            remark (std::move (tax));
        if (!sales.accounts.empty ())
            remark (std::move (sales));
        Selection unposted;
        unposted.from = g_date (period.start);
        unposted.to = g_date (period.end);
        unposted.posted = false;
        unposted.limit = std::numeric_limits<size_t>::max ();
        if (auto count {select (unposted).items.size ()}; count > 0)
            remark ({"preliminary", false, "", {}, static_cast<int> (count)});
        int earlier = 0;
        for (const auto& one : periods_of_vat ())
            earlier += one.returns.empty () && one.period.end < period.start;
        if (earlier > 0)
            remark ({"earlier-not-reported", false, "", {}, earlier});
        /* What is still owed at the end of the year has its VAT then, also with
         * the cash method. */
        if (auto due {invoicing->cash_closings_due (vat::format_date (period.end))};
            !due.empty ())
            remark ({"cash-closing-due", true, "", {}, static_cast<int> (due.size ())});
        if (!posted_only)
            result.filing = vat_filing (of, all, declared);
        return result;
    }

    /* The lines that move the VAT of a period to the settlement account,
     * debit positive: whatever is left on the accounts for it, after what
     * was moved before, so that the settlement account has what is declared
     * and the öre go to the account for rounding. */
    std::vector<std::pair<::Account*, gnc_numeric>>
    vat_to_move (const VatSums& sums, const vat::Amounts& declared,
                 const std::string& day) const
    {
        std::unordered_map<const ::Account*, gnc_numeric> moved;
        for (auto trans : sums.transfers)
            add_lines (trans, moved);
        std::vector<std::pair<::Account*, gnc_numeric>> lines;
        auto left {gnc_numeric_zero ()};
        auto add {[&] (::Account* account, gnc_numeric value)
                  {
                      if (gnc_numeric_zero_p (value))
                          return;
                      lines.emplace_back (account, value);
                      left = gnc_numeric_sub_fixed (left, value);
                  }};
        auto settled {gnc_numeric_zero ()};
        auto list {gnc_account_get_descendants_sorted (root ())};
        auto next {sums.accounts.begin ()};
        for (auto node = list; node; node = node->next)
        {
            auto account {static_cast<::Account*> (node->data)};
            auto sum {gnc_numeric_zero ()};
            if (next != sums.accounts.end () && next->first == account)
                sum = (next++)->second;
            auto before {moved.find (account)};
            auto role {vat_role (account)};
            if (role == VatRole::SETTLEMENT && before != moved.end ())
                settled = gnc_numeric_add_fixed (settled, before->second);
            if (role != VatRole::TAX)
                continue;
            if (before != moved.end ())
                sum = gnc_numeric_add_fixed (sum, before->second);
            add (account, gnc_numeric_neg (sum));
        }
        g_list_free (list);
        auto owed {gnc_numeric_create (vat::to_pay (declared) * fraction, fraction)};
        /* Without the accounts the lines are not complete; that they are
         * missing is said where this is used. */
        add (settlement_account (day),
             gnc_numeric_neg (gnc_numeric_add_fixed (owed, settled)));
        add (rounding_account (day), left);
        return lines;
    }

    /* What reporting the period would do. @a sums and @a declared are with
     * the vouchers that are not posted. */
    VatFiling vat_filing (const PeriodOfVat& of, const VatSums& sums,
                          const vat::Amounts& declared) const
    {
        VatFiling result {{}, 0, "", {}, ""};
        auto hinder {[&result] (const char* code, const std::string& message)
                     { result.hindrances.push_back ({code, message, ""}); }};
        GDate today;
        gnc_gdate_set_today (&today);
        if (of.period.end >= vat_date (today))
            hinder ("vat.period-not-ended", "The period has not ended.");
        if (!of.returns.empty () && amounts_of (of.returns.back ()) == declared)
            hinder ("vat.unchanged", "The period has been reported, and the "
                                     "books say the same as they did then.");
        if (std::any_of (sums.moved.begin (), sums.moved.end (),
                         [] (const Transaction* trans)
                         { return !gnc_se_trans_is_locked (trans); }))
            hinder ("vat.moved-not-posted",
                    "A voucher that belongs to the period without being dated "
                    "in it is not posted.");
        if (auto wrong {no_vat_file ()})
            result.hindrances.push_back (*wrong);

        auto end {g_date (of.period.end)};
        auto lock_date {gnc_se_book_get_lock_date (book)};
        auto date {end};
        bool locked {lock_date && g_date_compare (&end, &*lock_date) <= 0};
        if (locked)
        {
            date = *lock_date;
            g_date_add_days (&date, 1);
        }
        else
        {
            auto plan {gnc_se_plan_lock (book, end)};
            if (!plan.ok)
                hinder ("vat.posting-refused", plan.error);
            result.to_post = plan.total;
        }
        auto last_day {vat::format_date (of.period.end)};
        auto lines {vat_to_move (sums, declared, last_day)};
        if (!lines.empty ())
            result.transfer_date = format_date (date);
        for (const auto& [account, value] : lines)
        {
            if (!account)
            {
                if (!settlement_account (last_day))
                    hinder ("vat.settlement-account-missing",
                            "There is no account to move the VAT to.");
                else
                    hinder ("vat.rounding-account-missing",
                            "There is no account for the rounding.");
                continue;
            }
            result.transfer.push_back (to_vat_account (account, value, last_day));
        }

        Digest digest;
        digest.add (of.period.key ());
        digest.add (std::to_string (of.returns.size ()));
        digest.add (gnc_se_book_get_setting (book, "organisation-number"));
        for (const auto& [box, amount] : declared)
        {
            digest.add (box);
            digest.add (std::to_string (amount));
        }
        for (const auto& line : result.transfer)
        {
            digest.add (line.account);
            digest.add (line.amount);
        }
        digest.add (result.transfer_date);
        digest.add (std::to_string (result.to_post));
        /* Which they are: one may have come instead of another. */
        if (result.to_post > 0)
        {
            Selection drafts;
            drafts.to = end;
            drafts.posted = false;
            drafts.limit = std::numeric_limits<size_t>::max ();
            for (auto trans : select (drafts).items)
                digest.add (id_of (xaccTransGetGUID (trans)));
        }
        for (const auto& hindrance : result.hindrances)
            digest.add (hindrance.code);
        result.etag = digest.etag ();
        return result;
    }

    /* Why there can be no file for Skatteverket, if there cannot. */
    std::optional<Error> no_vat_file () const
    {
        if (text (gnc_commodity_get_mnemonic (currency)) != "SEK")
            return Error {"vat.currency-not-sek",
                          "The books are not kept in Swedish kronor.", ""};
        if (!vat::organisation_number (
                gnc_se_book_get_setting (book, "organisation-number")))
            return Error {"vat.organisation-number-missing",
                          "The company has no organisation number, or not one "
                          "of ten digits.", ""};
        return std::nullopt;
    }

    static std::string checksum (std::string_view content)
    {
        auto sum {g_compute_checksum_for_data (
            G_CHECKSUM_SHA256, reinterpret_cast<const guchar*> (content.data ()),
            content.size ())};
        std::string result {sum};
        g_free (sum);
        return result;
    }

    /* The returns whose file would not be what it was. */
    void check_returns (std::vector<GncSeIssue>& found) const
    {
        for (const auto& kept : gnc_se_book_get_vat_returns (book))
        {
            auto one {decode_return (kept)};
            if (!one || one->period.key () != kept.period ||
                checksum (vat::file (one->returns[0].organisation_number,
                                     kept.period,
                                     amounts_of (one->returns[0]))) != kept.sha256)
                found.push_back ({GncSeIssueType::VAT_RETURN_CHANGED, "",
                                  kept.period, kept.number, 0, *guid_null ()});
        }
    }

    /* --- The registers ------------------------------------------------ */

    uint32_t slot_for (const ::Account* account) const
    {
        auto guid {*xaccAccountGetGUID (account)};
        auto found {registers.slot_of.find (guid)};
        if (found != registers.slot_of.end ())
            return found->second;
        auto slot {static_cast<uint32_t> (registers.slots.size ())};
        registers.slots.emplace_back ();
        registers.slot_of.emplace (guid, slot);
        return slot;
    }

    /* What a transaction is now, as the registers keep it. */
    Filed read_for_filing (const Transaction* trans) const
    {
        Filed result;
        result.posted = xaccTransRetDatePosted (trans);
        result.seq = gnc_se_trans_get_seq (trans);
        result.kind = kind_of (trans, vat_roles);
        result.voucher = is_voucher (trans);
        result.voided = xaccTransGetVoidStatus (trans) != 0;
        result.plain_date =
            gdate_to_time64 (xaccTransGetDatePostedGDate (trans)) == result.posted;
        for (auto node = xaccTransGetSplitList (trans); node; node = node->next)
        {
            auto split {GNC_SPLIT (node->data)};
            auto account {xaccSplitGetAccount (split)};
            if (!account)
                continue;
            auto value {xaccSplitGetValue (split)};
            bool exact {gnc_numeric_denom (value) == fraction};
            result.lines.push_back (
                {slot_for (account), exact, exact ? gnc_numeric_num (value) : 0});
        }
        return result;
    }

    /* A transaction has been saved: file it as it is now. */
    void file_again (const GncGUID& guid) const
    {
        registers.untouched_since_built = false;
        auto trans {xaccTransLookup (&guid, book)};
        auto found {registers.filed.find (guid)};
        if (!trans)
        {
            if (found != registers.filed.end ())
            {
                registers.put (guid, found->second, -1, true);
                registers.filed.erase (found);
            }
            return;
        }
        auto now {read_for_filing (trans)};
        if (found == registers.filed.end ())
        {
            registers.put (guid, now, +1, true);
            registers.filed.emplace (guid, std::move (now));
            return;
        }
        /* Posting a period changes every voucher in it and moves none of
         * them in the list. */
        auto& was {found->second};
        bool moved {was.voucher != now.voucher || was.posted != now.posted ||
                    was.seq != now.seq || was.plain_date != now.plain_date};
        registers.put (guid, was, -1, moved);
        registers.put (guid, now, +1, moved);
        was = std::move (now);
    }

    void build_registers () const
    {
        registers.clear ();
        on_accounts.clear ();
        qof_collection_foreach (
            qof_book_get_collection (book, GNC_ID_TRANS),
            [] (QofInstance* instance, gpointer data)
            {
                auto impl {static_cast<const Impl*> (data)};
                auto& registers {impl->registers};
                auto trans {GNC_TRANSACTION (instance)};
                auto guid {*xaccTransGetGUID (trans)};
                auto what {impl->read_for_filing (trans)};
                registers.put (guid, what, +1, false);
                if (what.voucher)
                {
                    registers.by_date.push_back ({what.posted, what.seq, guid});
                    if (!what.plain_date)
                        ++registers.odd_dates;
                }
                registers.filed.emplace (guid, std::move (what));
            },
            const_cast<Impl*> (this));
        registers.by_entry = registers.by_date;
        std::sort (registers.by_date.begin (), registers.by_date.end (),
                   PlaceOrder {false});
        std::sort (registers.by_entry.begin (), registers.by_entry.end (),
                   PlaceOrder {true});
        registers.built = true;
        registers.untouched_since_built = true;
    }

    /* Bring the registers up to date with the books. False if they are
     * not to be used: they do not hold as many transactions as the books
     * do, though they were built anew. */
    bool registers_ready () const
    {
        checking = g_getenv ("GCSE_CHECK_REGISTERS") != nullptr;
        if (registers_given_up)
            return false;
        auto touched {gnc_se_take_touched (book)};
        if (!registers.built || touched.all || !touched.transactions.empty ())
            on_accounts.clear ();
        if (!registers.built || touched.all)
            build_registers ();
        else
            for (const auto& guid : touched.transactions)
                file_again (guid);
        auto in_books {static_cast<size_t> (qof_collection_count (
            qof_book_get_collection (book, GNC_ID_TRANS)))};
        if (registers.built && registers.filed.size () == in_books)
            return true;
        if (checking)
            registers_differ ("The number of transactions");
        g_warning ("The registers held %zu transactions and the books %zu; "
                   "they are built anew.", registers.filed.size (), in_books);
        build_registers ();
        if (registers.filed.size () == in_books)
            return true;
        g_warning ("The registers are not used: they cannot be made to agree "
                   "with the books.");
        registers_given_up = true;
        registers.clear ();
        return false;
    }

    /* The lines that the registers have for an account, if they are as
     * many as the account has in the books. */
    const AccountSlot* slot_if_whole (const ::Account* account) const
    {
        static const AccountSlot nothing {};
        auto found {registers.slot_of.find (*xaccAccountGetGUID (account))};
        auto slot {found == registers.slot_of.end ()
                   ? &nothing : &registers.slots[found->second]};
        if (slot->lines == xaccAccountGetSplitsSize (account))
            return slot;
        if (checking)
            registers_differ ("The number of lines of an account");
        /* Lines that belong to no transaction are not filed, and never
         * will be: if that is what the books have, sums are worked out
         * from the books from now on. Otherwise something was missed. */
        if (registers.untouched_since_built)
            registers.lines_differ = true;
        else
            registers.built = false;
        g_warning ("Account %s has %zu lines in the books and %zu in the "
                   "registers; its sums are worked out from the books.",
                   xaccAccountGetCode (account),
                   xaccAccountGetSplitsSize (account), slot->lines);
        return nullptr;
    }

    /* What stands on an account for a period, from the registers; nothing
     * if they are not to be used for it. As account_ledger() without the
     * lines. */
    std::optional<AccountLedger> filed_sums (const ::Account* account,
                                             time64 start, time64 end,
                                             time64 year_start,
                                             bool posted_only) const
    {
        if (!registers.sums_usable ())
            return std::nullopt;
        auto slot {slot_if_whole (account)};
        if (!slot)
            return std::nullopt;
        bool result_account {is_result_type (xaccAccountGetType (account))};
        int64_t opening = 0, debit = 0, credit = 0;
        bool any = false, overflow = false;
        for (const auto& bucket : slot->buckets)
        {
            if (bucket.when > end)
                break;
            if (posted_only && !(bucket.kind & KIND_POSTED))
                continue;
            if (bucket.when < start)
            {
                if (result_account && bucket.when < year_start)
                    continue;
                overflow |= __builtin_add_overflow (opening, bucket.debit,
                                                    &opening);
                overflow |= __builtin_sub_overflow (opening, bucket.credit,
                                                    &opening);
            }
            else
            {
                overflow |= __builtin_add_overflow (debit, bucket.debit, &debit);
                overflow |= __builtin_add_overflow (credit, bucket.credit,
                                                    &credit);
            }
            any = true;
        }
        if (overflow)
            return std::nullopt;
        AccountLedger result;
        result.opening = gnc_numeric_create (opening, fraction);
        result.debit = gnc_numeric_create (debit, fraction);
        result.credit = gnc_numeric_create (credit, fraction);
        result.any = any;
        return result;
    }

    /* The sums of an account for a period. @a filed says that the
     * registers are up to date. */
    AccountLedger account_sums (const ::Account* account, time64 start,
                                time64 end, time64 year_start, bool posted_only,
                                bool filed) const
    {
        std::optional<AccountLedger> kept;
        if (filed)
            kept = filed_sums (account, start, end, year_start, posted_only);
        if (kept && !checking)
            return *kept;
        auto worked_out {account_ledger (account, start, end, year_start,
                                         posted_only, false)};
        if (kept && (!gnc_numeric_equal (kept->opening, worked_out.opening) ||
                     !gnc_numeric_equal (kept->debit, worked_out.debit) ||
                     !gnc_numeric_equal (kept->credit, worked_out.credit) ||
                     kept->any != worked_out.any))
            registers_differ ("What an account comes to");
        return worked_out;
    }

    std::optional<std::vector<Summed>>
    filed_sums_of_spans (const std::vector<Span>& spans, bool posted_only,
                         uint8_t skipped) const
    {
        if (!registers.sums_usable ())
            return std::nullopt;
        std::optional<std::vector<Summed>> result {std::in_place};
        auto list {gnc_account_get_descendants_sorted (root ())};
        for (auto node = list; node && result; node = node->next)
        {
            auto account {static_cast<::Account*> (node->data)};
            auto slot {slot_if_whole (account)};
            if (!slot)
            {
                result.reset ();
                break;
            }
            std::vector<int64_t> sums (spans.size (), 0);
            bool overflow = false;
            for (const auto& bucket : slot->buckets)
            {
                if ((posted_only && !(bucket.kind & KIND_POSTED)) ||
                    (bucket.kind & skipped))
                    continue;
                int64_t net = 0;
                overflow |= __builtin_sub_overflow (bucket.debit, bucket.credit,
                                                    &net);
                for (size_t i = 0; i < spans.size (); ++i)
                    if (bucket.when >= spans[i].start &&
                        bucket.when <= spans[i].end)
                        overflow |= __builtin_add_overflow (sums[i], net,
                                                            &sums[i]);
            }
            if (overflow)
            {
                result.reset ();
                break;
            }
            Summed summed {account, {}};
            for (auto sum : sums)
                summed.sums.push_back (gnc_numeric_create (sum, fraction));
            result->push_back (std::move (summed));
        }
        g_list_free (list);
        return result;
    }

    /* What each account comes to over each of some spans of time. */
    std::vector<Summed> sums_of_spans (const std::vector<Span>& spans,
                                       bool posted_only,
                                       uint8_t skipped) const
    {
        std::optional<std::vector<Summed>> kept;
        if (registers_ready ())
            kept = filed_sums_of_spans (spans, posted_only, skipped);
        if (kept && !checking)
            return std::move (*kept);
        auto worked_out {sum_splits (spans, posted_only, skipped)};
        if (kept)
        {
            bool same {kept->size () == worked_out.size ()};
            for (size_t i = 0; same && i < worked_out.size (); ++i)
            {
                same = (*kept)[i].account == worked_out[i].account;
                for (size_t span = 0; same && span < spans.size (); ++span)
                    same = gnc_numeric_equal ((*kept)[i].sums[span],
                                              worked_out[i].sums[span]);
            }
            if (!same)
                registers_differ ("What the accounts come to in a report");
        }
        return worked_out;
    }

    int64_t balance_on (const std::string& account,
                        const std::string& date) const override
    {
        auto day {parse_date (date)};
        if (!day)
            return 0;
        for (const auto& summed :
             sums_of_spans ({{INT64_MIN, gnc_time64_get_day_end_gdate (&*day)}},
                            false, 0))
            if (id_of (xaccAccountGetGUID (summed.account)) == account)
                return gnc_numeric_convert (summed.sums[0], 100,
                                            GNC_HOW_RND_ROUND_HALF_UP).num;
        return 0;
    }

    /* --- The vouchers on an account, for those who look at them all --- */

    static std::chrono::year_month_day day_in_books (const Transaction* trans)
    {
        auto date {xaccTransGetDatePostedGDate (trans)};
        return std::chrono::year {g_date_get_year (&date)} /
               std::chrono::month {static_cast<unsigned> (g_date_get_month (&date))} /
               std::chrono::day {static_cast<unsigned> (g_date_get_day (&date))};
    }

    /* The day of a moment that is the one its date gives: the engine dates
     * a voucher shortly before noon, UTC. */
    static std::chrono::year_month_day day_of_moment (time64 posted)
    {
        using namespace std::chrono;
        return year_month_day {sys_days {floor<days> (seconds {posted})}};
    }

    /* What a line puts on its account, in hundredths. */
    static int64_t hundredths (const Split* split)
    {
        auto value {xaccSplitGetValue (split)};
        if (gnc_numeric_denom (value) == 100)
            return gnc_numeric_num (value);
        return gnc_numeric_convert (value, 100, GNC_HOW_RND_ROUND_HALF_UP).num;
    }

    /* Asking the engine whether a voucher is voided and which day it has
     * means looking through what is kept with it, twice for each voucher;
     * the registers were told when the voucher was saved. Nothing if they
     * do not know a voucher that the account has. */
    std::optional<std::vector<OnAccount>>
    vouchers_on_account (const ::Account* account, bool from_registers) const
    {
        const auto& splits {xaccAccountGetSplits (account)};
        std::vector<OnAccount> result;
        result.reserve (splits.size ());
        constexpr auto left_out {std::numeric_limits<size_t>::max ()};
        std::unordered_map<const Transaction*, size_t> place;
        place.reserve (splits.size ());
        const Transaction* last {nullptr};
        size_t last_at {left_out};
        for (auto split : splits)
        {
            auto trans {xaccSplitGetParent (split)};
            if (!trans)
                continue;
            if (trans != last)
            {
                auto [at, fresh] = place.try_emplace (trans, left_out);
                if (fresh && from_registers)
                {
                    auto filed {registers.filed.find (*xaccTransGetGUID (trans))};
                    if (filed == registers.filed.end ())
                        return std::nullopt;
                    if (!filed->second.voided)
                    {
                        at->second = result.size ();
                        result.push_back (
                            {trans,
                             filed->second.plain_date
                                 ? day_of_moment (filed->second.posted)
                                 : day_in_books (trans),
                             0});
                    }
                }
                else if (fresh && !xaccTransGetVoidStatus (trans))
                {
                    at->second = result.size ();
                    result.push_back ({trans, day_in_books (trans), 0});
                }
                last = trans;
                last_at = at->second;
            }
            if (last_at != left_out)
                result[last_at].amount += hundredths (split);
        }
        return result;
    }

    /* What was worked out for an account is kept until a transaction is
     * saved: the one who looks at a statement asks again and again. */
    mutable std::map<std::string, std::vector<OnAccount>> on_accounts;

    std::vector<OnAccount> vouchers_on (const std::string& account) const override
    {
        auto found {account_with_id (account)};
        if (!found)
            return {};
        const std::vector<OnAccount>* kept {nullptr};
        /* Bringing the registers up to date forgets what was kept, if
         * anything has been saved since. */
        if (registers_ready ())
        {
            if (auto had {on_accounts.find (account)}; had != on_accounts.end ())
                kept = &had->second;
            else if (auto fresh {vouchers_on_account (found, true)})
                kept = &on_accounts.emplace (account, std::move (*fresh)).first->second;
        }
        if (kept && !checking)
            return *kept;
        auto worked_out {*vouchers_on_account (found, false)};
        if (kept &&
            !std::ranges::equal (*kept, worked_out,
                                 [] (const OnAccount& a, const OnAccount& b)
                                 {
                                     return a.trans == b.trans && a.date == b.date &&
                                            a.amount == b.amount;
                                 }))
            registers_differ ("The vouchers on an account");
        return worked_out;
    }

    std::chrono::year_month_day day_of (const Transaction* trans) const override
    {
        if (registers_ready ())
            if (auto filed {registers.filed.find (*xaccTransGetGUID (trans))};
                filed != registers.filed.end () && filed->second.plain_date)
            {
                auto day {day_of_moment (filed->second.posted)};
                if (checking && day != day_in_books (trans))
                    registers_differ ("The day of a voucher");
                return day;
            }
        return day_in_books (trans);
    }

    /* --- The list of vouchers ----------------------------------------- */

    /* A voucher's place in the list: its date, its place in the order of
     * entry and its identity. In the order of entry the date is no part
     * of the place. */
    using VoucherKey = std::tuple<time64, int64_t, std::string>;

    /* What is asked of the list of vouchers, checked. */
    struct Selection
    {
        std::optional<GDate> from, to;
        std::optional<bool> posted;
        std::string series;
        ::Account* account {nullptr};
        /* What is searched for; empty for nothing. */
        std::function<bool (const Transaction*)> matches;
        std::optional<bool> documents; /* Whether it has any. */
        std::optional<VoucherKey> after; /* The cursor. */
        bool descending {false};
        bool by_entry {false};
        size_t limit {100};
    };

    struct Selected
    {
        std::vector<Transaction*> items;
        std::string next; /* The cursor for the page after; empty if none. */
    };

    VoucherKey key_of (const Transaction* trans, bool by_entry) const
    {
        return VoucherKey {by_entry ? 0 : xaccTransRetDatePosted (trans),
                           gnc_se_trans_get_seq (trans),
                           id_of (xaccTransGetGUID (trans))};
    }

    static std::string cursor_of (const VoucherKey& key)
    {
        return std::to_string (std::get<0> (key)) + "." +
            std::to_string (std::get<1> (key)) + "." + std::get<2> (key);
    }

    /* Whether a voucher is one of those asked for, wherever it is in the
     * list. */
    bool passes (Transaction* trans, const Selection& wanted) const
    {
        if (wanted.from || wanted.to)
        {
            auto posted {xaccTransGetDatePostedGDate (trans)};
            if ((wanted.from && g_date_compare (&posted, &*wanted.from) < 0) ||
                (wanted.to && g_date_compare (&posted, &*wanted.to) > 0))
                return false;
        }
        if (wanted.posted &&
            *wanted.posted != (gnc_se_trans_is_locked (trans) != 0))
            return false;
        if (!wanted.series.empty () && series_of (trans) != wanted.series)
            return false;
        if (wanted.account && !xaccTransFindSplitByAccount (trans, wanted.account))
            return false;
        if (wanted.documents)
        {
            auto links {gnc_se_book_get_documents (book).links_of_trans (
                id_of (xaccTransGetGUID (trans)))};
            if (*wanted.documents !=
                std::any_of (links.begin (), links.end (),
                             [] (const GncSeDocumentLink* link)
                             { return link->struck == 0; }))
                return false;
        }
        return !wanted.matches || wanted.matches (trans);
    }

    /* A page of the list worked out from the vouchers themselves: every
     * one of @a candidates is looked at, and those asked for are put in
     * order. */
    Selected select_among (const std::vector<Transaction*>& candidates,
                           const Selection& wanted) const
    {
        std::vector<std::pair<VoucherKey, Transaction*>> selected;
        for (auto trans : candidates)
        {
            if (!passes (trans, wanted))
                continue;
            auto key {key_of (trans, wanted.by_entry)};
            /* The page before ended at the cursor; this one goes on from
             * there, in the direction that was asked for. */
            if (wanted.after &&
                (wanted.descending ? key >= *wanted.after : key <= *wanted.after))
                continue;
            selected.emplace_back (std::move (key), trans);
        }
        std::sort (selected.begin (), selected.end ());
        if (wanted.descending)
            std::reverse (selected.begin (), selected.end ());

        Selected page;
        for (size_t i = 0; i < selected.size () && i < wanted.limit; ++i)
            page.items.push_back (selected[i].second);
        if (selected.size () > wanted.limit)
            page.next = cursor_of (selected[wanted.limit - 1].first);
        return page;
    }

    /* From the books alone: every voucher there is. */
    Selected select_from_books (const Selection& wanted) const
    {
        return select_among (all_vouchers (), wanted);
    }

    /* The vouchers with a line on the account that is asked for, if the
     * account has so few lines that looking at them all is less work
     * than going through the register to find them. */
    std::optional<std::vector<Transaction*>>
    vouchers_of_small_account (const Selection& wanted) const
    {
        static const size_t FEW = 2000;
        if (!wanted.account || xaccAccountGetSplitsSize (wanted.account) > FEW)
            return std::nullopt;
        std::vector<Transaction*> found;
        for (auto split : xaccAccountGetSplits (wanted.account))
            if (auto trans {xaccSplitGetParent (split)}; trans && is_voucher (trans))
                found.push_back (trans);
        std::sort (found.begin (), found.end ());
        found.erase (std::unique (found.begin (), found.end ()), found.end ());
        return found;
    }

    /* The same page from the register: the place is looked up, and the
     * vouchers are gone through in order from there until the page is
     * full. Nothing if the register turns out not to agree with the
     * books. */
    std::optional<Selected> select_from_register (const Selection& wanted) const
    {
        const auto& places {wanted.by_entry ? registers.by_entry
                                            : registers.by_date};
        PlaceOrder order {wanted.by_entry};
        const GncGUID none {};
        auto index_of {[&] (const Place& probe)
                       {
                           return static_cast<size_t> (
                               std::lower_bound (places.begin (), places.end (),
                                                 probe, order) -
                               places.begin ());
                       }};
        /* The vouchers that may be on the page are places[first, last). */
        size_t first = 0, last = places.size ();

        if (wanted.after)
        {
            const auto& [posted, seq, id] {*wanted.after};
            if (wanted.by_entry && posted != 0)
            {
                /* In the order of entry no voucher has a date in its
                 * place; a cursor that has one is before them all or
                 * after them all. */
                if (wanted.descending ? posted < 0 : posted > 0)
                    return Selected {};
            }
            else
            {
                /* The identity in a cursor is text, and is held against
                 * the identities as text. */
                auto at {index_of ({posted, seq, none})};
                auto beside {[&] (size_t i)
                             {
                                 return i < places.size () &&
                                     places[i].seq == seq &&
                                     (wanted.by_entry ||
                                      places[i].posted == posted);
                             }};
                if (wanted.descending)
                {
                    while (beside (at) && id_of (&places[at].guid) < id)
                        ++at;
                    last = at;
                }
                else
                {
                    while (beside (at) && id_of (&places[at].guid) <= id)
                        ++at;
                    first = at;
                }
            }
        }
        /* While every voucher's moment is the one its date gives, the
         * vouchers of a span of dates are together in the order by
         * date. */
        if (!wanted.by_entry && registers.odd_dates == 0)
        {
            auto least {std::numeric_limits<int64_t>::min ()};
            if (wanted.from)
                first = std::max (
                    first, index_of ({gdate_to_time64 (*wanted.from), least, none}));
            if (wanted.to)
                last = std::min (
                    last,
                    index_of ({gdate_to_time64 (*wanted.to) + 1, least, none}));
        }

        Selected page;
        for (size_t n = first; n < last; ++n)
        {
            const auto& place {places[wanted.descending ? last - 1 - (n - first)
                                                        : n]};
            auto trans {xaccTransLookup (&place.guid, book)};
            if (!trans || !is_voucher (trans) ||
                xaccTransRetDatePosted (trans) != place.posted ||
                gnc_se_trans_get_seq (trans) != place.seq)
            {
                if (checking)
                    registers_differ ("A voucher's place in the list");
                g_warning ("The register of vouchers does not agree with the "
                           "books; it is built anew.");
                registers.built = false;
                return std::nullopt;
            }
            if (!passes (trans, wanted))
                continue;
            if (page.items.size () == wanted.limit)
            {
                page.next = cursor_of (
                    key_of (page.items.back (), wanted.by_entry));
                break;
            }
            page.items.push_back (trans);
        }
        return page;
    }

    Selected select (const Selection& wanted) const
    {
        std::optional<Selected> kept;
        bool ready {registers_ready ()};
        if (auto few {vouchers_of_small_account (wanted)})
            kept = select_among (*few, wanted);
        else if (ready)
            kept = select_from_register (wanted);
        if (kept && !checking)
            return std::move (*kept);
        auto worked_out {select_from_books (wanted)};
        if (kept && (kept->items != worked_out.items ||
                     kept->next != worked_out.next))
            registers_differ ("A page of the list of vouchers");
        return worked_out;
    }

    /* --- SIE import --------------------------------------------------- */

    static GDate sie_date (const sie::Date& date)
    {
        GDate result;
        g_date_clear (&result, 1);
        g_date_set_dmy (&result,
                        static_cast<GDateDay> (static_cast<unsigned> (date.day ())),
                        static_cast<GDateMonth> (
                            static_cast<unsigned> (date.month ())),
                        static_cast<GDateYear> (static_cast<int> (date.year ())));
        return result;
    }
    static sie::Date sie_date (const GDate& date)
    {
        return {std::chrono::year {g_date_get_year (&date)},
                std::chrono::month {static_cast<unsigned> (g_date_get_month (&date))},
                std::chrono::day {g_date_get_day (&date)}};
    }

    /* How an import is kept: "1;" (the format) and the fields of SieImport,
     * escaped, with ";" between. */
    static std::string encode_import (const SieImport& made)
    {
        std::string body {"1"};
        for (const auto& field :
             {std::to_string (made.time), made.imported_by, made.kind,
              made.file_name, made.document, made.program, made.start, made.end,
              std::to_string (made.vouchers),
              std::to_string (made.balance_vouchers),
              std::to_string (made.accounts), made.series})
            body += ';' + escape_field (field);
        return body;
    }
    static SieImport decode_import (const GncSeImport& stored)
    {
        SieImport made {};
        made.number = stored.number;
        made.sha256 = stored.sha256;
        auto parts {split_fields (stored.body, ';')};
        if (parts.size () < 13 || parts[0] != "1")
            return made;
        for (auto& part : parts)
            part = unescape_field (part);
        auto number {[] (const std::string& part)
                     { return g_ascii_strtoll (part.c_str (), nullptr, 10); }};
        made.time = number (parts[1]);
        made.imported_by = parts[2];
        made.kind = parts[3];
        made.file_name = parts[4];
        made.document = parts[5];
        made.program = parts[6];
        made.start = parts[7];
        made.end = parts[8];
        made.vouchers = static_cast<int> (number (parts[9]));
        made.balance_vouchers = static_cast<int> (number (parts[10]));
        made.accounts = static_cast<int> (number (parts[11]));
        made.series = parts[12];
        return made;
    }

    /* The imports that were made, by their numbers. */
    mutable std::optional<std::map<int, SieImport>> made_imports;
    const std::map<int, SieImport>& imports () const
    {
        if (!made_imports)
        {
            made_imports.emplace ();
            for (const auto& stored : gnc_se_book_get_imports (book))
                made_imports->emplace (stored.number, decode_import (stored));
        }
        return *made_imports;
    }
    void forget_imports ()
    {
        made_imports.reset ();
        import_files.reset ();
        voided_ones.reset ();
    }

    /* The files that the books were moved here with, and their imports. */
    mutable std::optional<std::map<std::string, int>> import_files;
    const std::map<std::string, int>& files_of_imports () const
    {
        if (!import_files)
        {
            import_files.emplace ();
            for (const auto& [number, made] : imports ())
                if (made.kind == "books")
                    import_files->emplace (made.document, number);
        }
        return *import_files;
    }

    /* The chart that gives headings and types, read once. */
    mutable std::map<std::string, sie::KnownAccounts> known_charts;
    Result<const sie::KnownAccounts*> known_chart (const ChartSource& source) const
    {
        auto [known, fresh] = known_charts.try_emplace (source.file);
        if (!fresh)
            return &known->second;
        auto file {read_template (source)};
        if (!file)
        {
            known_charts.erase (known);
            return std::unexpected (file.error ());
        }
        for (const auto& one : (*file)->plan)
            known->second.try_emplace (
                text (xaccAccountGetCode (one.from)),
                sie::KnownAccount {text (xaccAccountGetName (one.from)),
                                   type_name (xaccAccountGetType (one.from)),
                                   xaccAccountGetPlaceholder (one.from) != 0,
                                   false, ""});
        return &known->second;
    }

    /* What the company has that a file meets. The functions are used while
     * the plan is made, and no longer. */
    sie::Books books_for_sie (const std::string& sha256) const
    {
        sie::Books books;
        books.organisation_number =
            gnc_se_book_get_setting (book, "organisation-number");
        /* A file has hundredths. */
        books.currency = fraction == 100
            ? text (gnc_commodity_get_mnemonic (currency)) : "";
        GDate today;
        gnc_gdate_set_today (&today);
        books.today = sie_date (today);
        /* A file can hold many years; the accounts that it meets are those
         * of the chart as it is now. */
        books.roles = roles_on ("");
        auto accounts {gnc_account_get_descendants (root ())};
        for (auto node = accounts; node; node = node->next)
        {
            auto account {static_cast<const ::Account*> (node->data)};
            books.accounts.try_emplace (
                text (xaccAccountGetCode (account)),
                sie::KnownAccount {
                    text (xaccAccountGetName (account)),
                    type_name (xaccAccountGetType (account)),
                    xaccAccountGetPlaceholder (account) != 0,
                    !gnc_commodity_equal (xaccAccountGetCommodity (account),
                                          currency),
                    gnc_se_account_get_reporting_code (account),
                    xaccAccountGetHidden (account) != 0});
        }
        g_list_free (accounts);
        for (const auto& one : gnc_se_book_get_series (book))
            books.series.push_back (
                {one.code, one.period_type == GncSePeriodType::CONTINUOUS});
        books.default_series = gnc_se_book_get_default_series (book);
        for (const auto& one : gnc_se_book_get_fiscal_years (book))
        {
            books.years.push_back ({sie_date (one.start), sie_date (one.end)});
            if (one.closed)
                books.closed.push_back (books.years.back ());
        }
        if (auto lock_date {gnc_se_book_get_lock_date (book)})
            books.lock_date = sie_date (*lock_date);
        for (const auto& stored : gnc_se_book_get_imports (book))
            if (stored.sha256 == sha256)
            {
                auto day {time64_to_gdate (decode_import (stored).time)};
                books.read_before = sie_date (day);
            }

        books.any_vouchers = [this] (const sie::Date& from, const sie::Date& to)
        {
            auto all {all_vouchers ()};
            return std::any_of (all.begin (), all.end (), [&] (Transaction* trans)
                                {
                                    auto date {sie_date (
                                        xaccTransGetDatePostedGDate (trans))};
                                    return from <= date && date <= to;
                                });
        };
        books.any_preliminary = [this] (const sie::Date& to)
        {
            auto all {all_vouchers ()};
            return std::any_of (all.begin (), all.end (), [&] (Transaction* trans)
                                {
                                    return !gnc_se_trans_is_locked (trans) &&
                                        sie_date (xaccTransGetDatePostedGDate (
                                            trans)) <= to;
                                });
        };
        books.standing = [this] (const sie::Date& before)
        {
            auto date {sie_date (before)};
            auto start {gnc_time64_get_day_start_gdate (&date)};
            std::map<std::string, int64_t> result;
            auto all {gnc_account_get_descendants (root ())};
            for (auto node = all; node; node = node->next)
            {
                auto account {static_cast<const ::Account*> (node->data)};
                auto sum {gnc_numeric_zero ()};
                for (auto split : xaccAccountGetSplits (account))
                    if (auto trans {xaccSplitGetParent (split)};
                        trans && !xaccTransGetVoidStatus (trans) &&
                        xaccTransRetDatePosted (trans) < start)
                        sum = gnc_numeric_add_fixed (sum, xaccSplitGetValue (split));
                auto fixed {gnc_numeric_convert (sum, 100,
                                                 GNC_HOW_RND_ROUND_HALF_UP)};
                if (!gnc_numeric_zero_p (fixed))
                    result[text (xaccAccountGetCode (account))] +=
                        gnc_numeric_num (fixed);
            }
            g_list_free (all);
            return result;
        };
        auto importer {std::make_shared<GncSeImporter> (book, 0)};
        books.next_number = [importer] (const std::string& series,
                                        const sie::Date& date)
        { return importer->next_number (series, sie_date (date)); };
        return books;
    }

    struct PlannedImport
    {
        sie::File file;
        sie::Plan plan;
        std::string sha256;
    };

    Result<PlannedImport> plan_sie (std::string_view bytes,
                                    const SieChoices& choices,
                                    const ChartSource& source) const
    {
        sie::Choices chosen;
        std::optional<sie::Encoding> encoding;
        if (!choices.encoding.empty () &&
            !(encoding = sie::parse_encoding (choices.encoding)))
            return refuse ("sie.encoding-unknown",
                           "There is no such character set.", "encoding");
        if (choices.kind == "books")
            chosen.kind = sie::Kind::BOOKS;
        else if (choices.kind == "vouchers")
            chosen.kind = sie::Kind::VOUCHERS;
        else if (!choices.kind.empty ())
            return refuse ("sie.kind-unknown",
                           "An import is of \"books\" or of \"vouchers\".",
                           "kind");
        chosen.series = choices.series;
        chosen.difference_account = choices.difference_account;
        chosen.redate = choices.redate;
        if (!choices.lock_date.empty ())
        {
            auto date {parse_date (choices.lock_date)};
            if (!date)
                return refuse ("date.invalid", "The date is not a date.",
                               "lock_date");
            chosen.lock_date = sie_date (*date);
        }
        auto chart {known_chart (source)};
        if (!chart)
            return std::unexpected (chart.error ());
        PlannedImport result {sie::read (bytes, encoding), {}, checksum (bytes)};
        result.plan = sie::make_plan (result.file, books_for_sie (result.sha256),
                                      chosen, **chart);
        return result;
    }

    static const char* sie_kind (sie::Kind kind)
    {
        return kind == sie::Kind::BOOKS ? "books" : "vouchers";
    }

    SieCheck to_check (const PlannedImport& planned) const
    {
        const auto& file {planned.file};
        const auto& plan {planned.plan};
        auto date {[] (const std::optional<sie::Date>& one)
                   { return one ? sie::format_date (*one) : std::string {}; }};
        SieCheck result {};
        result.sha256 = planned.sha256;
        result.encoding = sie::encoding_name (file.encoding);
        result.encoding_certain = file.encoding_certain;
        result.samples = file.samples;
        result.type = file.type;
        result.program = file.program;
        result.program_version = file.program_version;
        result.written = date (file.written);
        result.company = file.company;
        result.organisation_number = file.organisation_number;
        result.kind = sie_kind (plan.kind);
        result.kind_reason = plan.kind_reason == sie::KindReason::BALANCES
            ? "balances" : plan.kind_reason == sie::KindReason::NO_BALANCES
            ? "no-balances" : "chosen";
        result.has_vouchers = plan.has_vouchers;
        for (const auto& one : plan.years)
            result.years.push_back ({sie::format_date (one.start),
                                     sie::format_date (one.end)});
        result.accounts = static_cast<int> (file.accounts.size ());
        for (const auto& one : plan.accounts)
            if (!one.heading)
            {
                ++result.new_accounts;
                result.hidden_accounts += one.hidden ? 1 : 0;
            }
        result.shown_accounts = static_cast<int> (plan.to_show.size ());
        for (const auto& one : plan.other_names)
            result.other_names.push_back ({one.number, one.here, one.in_file});
        for (const auto& one : plan.series)
            result.series.push_back ({one.in_file, one.code, one.make,
                                      one.vouchers, one.first, one.last,
                                      one.gaps, one.voided, one.renumbered});
        result.vouchers = plan.posts;
        if (plan.kind == sie::Kind::BOOKS)
            for (const auto& one : plan.vouchers)
                if (!plan.balance_series.empty () &&
                    one.series == plan.balance_series)
                {
                    ++result.balance_vouchers;
                    int64_t debit {0};
                    for (const auto& row : one.rows)
                        debit += row.amount > 0 ? row.amount : 0;
                    result.balance_entries.push_back (
                        {one.series, one.number, sie::format_date (one.date),
                         one.origin == "#IB" ? "opening"
                         : one.origin == "#RES" ? "result"
                         : one.origin == "#PSALDO" ? "month" : "year",
                         static_cast<int> (one.rows.size ()),
                         sie::format_amount (debit)});
                }
        if (plan.difference != 0)
            result.difference = sie::format_amount (plan.difference);
        result.difference_account = plan.difference_account;
        result.lock_date = date (plan.lock_date);
        result.in_posted_period = plan.in_posted_period;
        result.open_day = date (plan.open_day);
        auto agreement {[] (sie::Agreement one)
                        {
                            using enum sie::Agreement;
                            switch (one)
                            {
                            case AGREES: return "agrees";
                            case DIFFERS: return "differs";
                            case NOT_IN_FILE: return "not-in-file";
                            case FROM_BALANCES: return "from-balances";
                            case FROM_FILE: return "from-file";
                            case NOT_CHECKED: break;
                            }
                            return "not-checked";
                        }};
        const auto& done {plan.reconciliation};
        result.reconciliation = {agreement (done.closing), done.compared,
                                 done.differing, {}, agreement (done.opening),
                                 done.opening_differing};
        for (const auto& one : done.differences)
            result.reconciliation.differences.push_back (
                {one.account, sie::format_amount (one.in_file),
                 sie::format_amount (one.here)});
        result.rows_added = file.rows_added;
        result.rows_removed = file.rows_removed;
        for (const auto& one : file.not_read)
        {
            using enum sie::Unread;
            result.not_read.push_back (
                {one.what == BUDGET ? "budget"
                 : one.what == OBJECT_BALANCES ? "object-balances"
                 : one.what == OBJECT_PERIODS ? "object-periods"
                 : one.what == QUANTITIES ? "quantities" : "record",
                 one.record, one.count});
        }
        auto weight {[] (sie::Weight one)
                     {
                         return one == sie::Weight::STOPS ? "stops"
                             : one == sie::Weight::CONFIRM ? "confirm" : "remark";
                     }};
        for (const auto& one : plan.findings)
            result.findings.push_back ({weight (one.weight), one.code, one.line,
                                        one.detail});
        result.more_findings = plan.more_findings;
        for (const auto& [key, count] : plan.counts)
        {
            auto effect {sie::effect_of (key.first).value_or (sie::Effect::NONE)};
            result.finding_counts.push_back (
                {key.first, weight (key.second),
                 effect == sie::Effect::BALANCES ? "balances"
                 : effect == sie::Effect::NUMBERING ? "numbering" : "none",
                 count});
        }
        result.stopped = plan.stopped ();
        result.to_confirm = plan.to_confirm ();

        /* Everything that would be done, so that nothing else is. */
        Digest digest;
        for (const auto& field : {result.sha256, result.encoding, result.kind,
                                  result.difference, result.difference_account,
                                  result.lock_date, plan.balance_series})
            digest.add (field);
        for (const auto& one : result.years)
            digest.add (one.start + one.end);
        for (const auto& one : plan.accounts)
        {
            for (const auto& field : {one.number, one.name, one.type, one.parent,
                                      one.reporting_code})
                digest.add (field);
            digest.add (one.hidden ? "hidden" : "shown");
        }
        for (const auto& number : plan.to_show)
            digest.add ("show " + number);
        for (const auto& [number, code] : plan.reporting_codes)
            digest.add (number + " " + code);
        for (const auto& one : plan.vouchers)
        {
            digest.add (one.series);
            digest.add (std::to_string (one.number) + " " +
                        std::to_string (one.place) + " " +
                        std::to_string (one.rows.size ()));
            digest.add (sie::format_date (one.date));
            digest.add (one.text);
        }
        for (const auto& one : result.findings)
            for (const auto& field : {one.weight, one.code, one.detail})
                digest.add (field);
        result.etag = digest.etag ();
        return result;
    }

    /* The text of a voucher that is made from balances. */
    static std::string balance_text (const sie::PlannedVoucher& voucher)
    {
        if (voucher.origin == "#IB")
            return _("Opening balances");
        if (voucher.origin == "#RES")
            return _("Result of the year");
        return _("Changes according to the balances of the file");
    }

    /* Makes one transaction of the plan, which is still being edited.
     * @return null if where it was cannot be kept with it. */
    static GncSeOrigin origin_of (const sie::PlannedVoucher& voucher, int import)
    {
        GncSeOrigin origin {import, voucher.origin, std::nullopt,
                            voucher.signature};
        if (voucher.entered)
            origin.entered = sie_date (*voucher.entered);
        return origin;
    }

    Transaction* fill_in (const sie::PlannedVoucher& voucher, int import,
                          const std::unordered_map<std::string, ::Account*>& accounts)
    {
        auto trans {xaccMallocTransaction (book)};
        xaccTransBeginEdit (trans);
        xaccTransSetDateEnteredSecs (trans, gnc_time (nullptr));
        Checked checked {};
        checked.date = sie_date (voucher.date);
        checked.text = voucher.origin.starts_with ('#') ? balance_text (voucher)
                                                        : voucher.text;
        for (const auto& row : voucher.rows)
        {
            auto value {gnc_numeric_create (row.amount, 100)};
            checked.lines.push_back ({accounts.at (row.account), value, value,
                                      row.text, {}});
            for (const auto& one : row.objects)
                checked.lines.back ().objects.push_back (
                    {one.dimension, one.code, one.name});
        }
        write_lines (trans, checked);
        if (!gnc_se_trans_set_origin (trans, origin_of (voucher, import)))
            return nullptr;
        if (voucher.moves_result)
            gnc_se_trans_mark_result_transfer (trans);
        return trans;
    }

    /* The accounts of the plan, made or there, by their numbers. */
    std::unordered_map<std::string, ::Account*> accounts_for (const sie::Plan& plan)
    {
        std::unordered_map<std::string, ::Account*> result;
        auto all {gnc_account_get_descendants (root ())};
        for (auto node = all; node; node = node->next)
        {
            auto account {static_cast<::Account*> (node->data)};
            result.try_emplace (text (xaccAccountGetCode (account)), account);
        }
        g_list_free (all);
        for (const auto& one : plan.accounts)
        {
            auto parent {result.find (one.parent)};
            auto account {xaccMallocAccount (book)};
            xaccAccountBeginEdit (account);
            xaccAccountSetCode (account, one.number.c_str ());
            xaccAccountSetName (account, one.name.c_str ());
            xaccAccountSetType (account, parse_type (one.type).value_or (
                                             ACCT_TYPE_ASSET));
            xaccAccountSetCommodity (account, currency);
            xaccAccountSetPlaceholder (account, one.heading);
            xaccAccountSetHidden (account, one.hidden);
            gnc_account_append_child (one.parent.empty () || parent == result.end ()
                                          ? root () : parent->second, account);
            without_running_balances (account);
            gnc_se_account_set_reporting_code (account, one.reporting_code);
            xaccAccountCommitEdit (account);
            result[one.number] = account;
        }
        for (const auto& [number, code] : plan.reporting_codes)
            gnc_se_account_set_reporting_code (result.at (number), code);
        for (const auto& number : plan.to_show)
            if (auto account {result.find (number)}; account != result.end ())
            {
                xaccAccountBeginEdit (account->second);
                xaccAccountSetHidden (account->second, false);
                xaccAccountCommitEdit (account->second);
            }
        return result;
    }

    /* What the processing history says of an import, but for the checksum
     * that follows. */
    static std::string told_of (const SieImport& made, const sie::File& file,
                                const sie::Plan& plan)
    {
        auto add {[] (std::string& to, char* text)
                  {
                      to += (to.empty () ? "" : " ") + std::string {text};
                      g_free (text);
                  }};
        std::string result;
        if (plan.kind == sie::Kind::BOOKS)
            /* Translators: the name of a file, the program that wrote it, and
             * the first and the last day of a fiscal year. */
            add (result, g_strdup_printf (
                _("The books were read from the SIE file \"%s\", written by "
                  "%s, for the fiscal year %s to %s."), made.file_name.c_str (),
                made.program.c_str (), made.start.c_str (), made.end.c_str ()));
        else
            /* Translators: the name of a file, and the program that wrote it. */
            add (result, g_strdup_printf (
                _("Vouchers were read from the SIE file \"%s\", written by %s."),
                made.file_name.c_str (), made.program.c_str ()));
        /* Translators: how many vouchers, then how many accounts. */
        add (result, g_strdup_printf (_("%d vouchers and %d new accounts."),
                                      made.vouchers, made.accounts));
        for (const auto& one : plan.series)
        {
            if (plan.kind != sie::Kind::BOOKS)
                continue;
            if (one.vouchers == 0)
                /* Translators: the code of a voucher series. */
                add (result, g_strdup_printf (_("Series %s: no vouchers."),
                                              one.code.c_str ()));
            else
                /* Translators: a voucher series with its first and last
                 * number. */
                add (result, g_strdup_printf (_("Series %s: %s to %s."),
                                              one.code.c_str (),
                                              std::to_string (one.first).c_str (),
                                              std::to_string (one.last).c_str ()));
            if (one.code != one.in_file)
                /* Translators: the code of a voucher series in the file. */
                add (result, g_strdup_printf (_("It was \"%s\" in the file."),
                                              one.in_file.c_str ()));
            if (one.renumbered)
                add (result, g_strdup (_("Its vouchers were given new numbers.")));
            if (!one.gaps.empty ())
                /* Translators: the numbers that a series lacks: "5-7, 12". */
                add (result, g_strdup_printf (
                    _("These numbers are not in the file: %s."),
                    one.gaps.c_str ()));
            if (!one.voided.empty ())
                /* Translators: the numbers of vouchers that had been voided:
                 * "5-7, 12". */
                add (result, g_strdup_printf (
                    _("These numbers are of voided vouchers: %s."),
                    one.voided.c_str ()));
        }
        if (made.balance_vouchers > 0)
            /* Translators: how many vouchers, and the series they are in. */
            add (result, g_strdup_printf (
                _("%d vouchers in the series %s were made from balances."),
                made.balance_vouchers, plan.balance_series.c_str ()));
        if (plan.kind == sie::Kind::BOOKS && plan.lock_date)
            add (result, g_strdup_printf (
                _("The books are posted through %s."),
                sie::format_date (*plan.lock_date).c_str ()));
        for (const auto& one : plan.findings)
            if (one.weight == sie::Weight::CONFIRM)
                /* Translators: a code for something in a file that had to be
                 * confirmed, and what it is about. */
                add (result, g_strdup_printf (_("Confirmed: %s (%s)."),
                                              one.code.c_str (),
                                              one.detail.c_str ()));
        add (result, g_strdup (_("SHA-256 of the file:")));
        return result;
    }

    /* Runs a command as one unit in the storage. */
    template <typename Work> auto run (Work&& work) -> decltype (work ())
    {
        if (broken)
            return reload ();
        qof_session_pop_error (session);
        bool in_use {registers.built};
        gnc_se_set_actor (actor);
        if (!gnc_se_command_begin (book))
        {
            gnc_se_set_actor ("");
            return refuse ("storage.failed", "The storage does not answer.");
        }
        auto result {[&] {
            try
            {
                return work ();
            }
            catch (...)
            {
                /* Something that should not happen: as below, and whoever asked
                 * for it answers for it. */
                gnc_se_set_actor ("");
                broken = true;
                gnc_se_command_rollback (book);
                throw;
            }
        } ()};
        gnc_se_set_actor ("");
        if (broken)
        {
            /* It stopped halfway. Nothing of it is kept in the storage, and
             * what is in memory is read again from there. */
            gnc_se_command_rollback (book);
            return result;
        }
        auto error {qof_session_pop_error (session)};
        if (error != ERR_BACKEND_NO_ERR)
        {
            /* What is in memory is no longer what is stored. */
            gnc_se_command_rollback (book);
            broken = true;
            return refuse ("storage.failed",
                           "The change could not be stored (error " +
                           std::to_string (static_cast<int> (error)) + ").");
        }
        if (!gnc_se_command_commit (book))
        {
            broken = true;
            return refuse ("storage.failed", "The change could not be stored.");
        }
        /* What the command saved is filed now, by the one who waited for
         * the command anyway. */
        if (in_use)
            registers_ready ();
        return result;
    }

    /* Before the book gets a series of its own choosing, the default
     * series that it has had without listing it is listed. Otherwise the
     * vouchers that are in it would be in a series the book lacks. */
    void list_implied_series ()
    {
        if (gnc_se_book_get_series (book).empty ())
            gnc_se_book_add_series (book, gnc_se_book_get_default_series (book),
                                    _("Vouchers"), GncSePeriodType::FISCAL_YEAR);
    }

    /* --- SIE export --------------------------------------------------- */

    static int64_t hundredths (gnc_numeric value)
    {
        return gnc_numeric_num (
            gnc_numeric_convert (value, 100, GNC_HOW_RND_ROUND_HALF_UP));
    }

    /* What a file says a company is (#FTYP), of those that it knows. */
    static std::string sie_company_type (const std::string& legal_form)
    {
        return legal_form == "limited-company" ? "AB"
               : legal_form == "sole-trader" ? "E" : "";
    }

    /* "556000-0100": with the hyphen that a file is to have. A number of
     * twelve digits loses its century. */
    static std::string sie_organisation_number (const std::string& number)
    {
        std::string digits;
        for (unsigned char c : number)
            if (c >= '0' && c <= '9')
                digits += static_cast<char> (c);
        if (digits.size () == 12)
            digits.erase (0, 2);
        if (digits.size () != 10)
            return number;
        return digits.substr (0, 6) + "-" + digits.substr (6);
    }

    /* The books of a year as a SIE file (design 20). One pass over the
     * vouchers through the last day of the year gives the balances, the
     * changes of the periods, what of them belongs to objects and the
     * vouchers themselves, so that the file agrees with itself. */
    Result<SieExport> sie_export (const SieExportQuery& query) const
    {
        if (query.type < 1 || query.type > 4)
            return refuse ("sie-export.type-unknown",
                           "A SIE file is of type 1, 2, 3 or 4.", "type");
        if (100 % fraction != 0)
            return refuse ("sie-export.currency",
                           "A SIE file has amounts in hundredths, and the "
                           "currency of the company has smaller parts.");
        std::optional<GncSeFiscalYear> year;
        for (const auto& one : gnc_se_book_get_fiscal_years (book))
            if (one.key == query.year)
                year = one;
        if (!year)
            if (auto day {parse_date (query.year)})
                year = gnc_se_book_get_fiscal_year (book, *day);
        if (!year)
            return refuse ("fiscal-year.not-found",
                           "The company has no such fiscal year.", "year");
        GDate before {year->start};
        g_date_subtract_days (&before, 1);
        auto previous {gnc_se_book_get_fiscal_year (book, before)};

        using Month = std::chrono::year_month;
        struct Sums
        {
            int64_t before {0};   /* Through the day before the year before. */
            int64_t previous {0}; /* In the year before. */
            int64_t current {0};
            std::map<Month, int64_t> months[2]; /* Of the two years. */
            bool of_result {false};
        };
        std::unordered_map<const ::Account*, Sums> sums;
        /* By the number of the account, the dimension and the object. */
        std::map<std::tuple<std::string, std::string, std::string>, Sums>
            object_sums;
        std::map<std::pair<std::string, std::string>, std::string> object_names;

        sie::File file;
        SieExport result {};
        result.type = query.type;
        result.posted_only = query.posted_only;

        Selection wanted;
        wanted.to = year->end;
        if (query.posted_only)
            wanted.posted = true;
        wanted.limit = std::numeric_limits<size_t>::max ();
        bool earlier {false};
        std::optional<GDate> last_day;
        for (auto trans : select (wanted).items)
        {
            auto day {xaccTransGetDatePostedGDate (trans)};
            int slot {g_date_compare (&day, &year->start) >= 0 ? 2
                      : g_date_compare (&day, &previous.start) >= 0 ? 1 : 0};
            /* What a file that was read in said that its first year opened
             * with stands the day before that year: it is what the year
             * opens with here too, and no year before to compare with. */
            if (slot < 2 && !earlier)
            {
                auto origin {gnc_se_trans_get_origin (trans)};
                earlier = !origin || origin->voucher != "#IB";
            }
            if (slot == 2)
                last_day = day;
            Month month {std::chrono::year {g_date_get_year (&day)},
                         std::chrono::month {
                             static_cast<unsigned> (g_date_get_month (&day))}};
            auto add {[slot, month] (Sums& to, int64_t amount)
            {
                if (slot == 0)
                {
                    to.before += amount;
                    return;
                }
                (slot == 1 ? to.previous : to.current) += amount;
                to.months[slot - 1][month] += amount;
            }};
            bool in_file {slot == 2 && query.type == 4};
            std::vector<std::pair<int64_t, sie::Row>> rows;
            for (auto node = xaccTransGetSplitList (trans); node; node = node->next)
            {
                auto split {GNC_SPLIT (node->data)};
                auto account {xaccSplitGetAccount (split)};
                if (!account)
                    continue;
                auto amount {hundredths (xaccSplitGetValue (split))};
                auto& of_account {sums[account]};
                of_account.of_result =
                    is_result_type (xaccAccountGetType (account));
                add (of_account, amount);
                if (query.type < 3)
                    continue;
                auto number {text (xaccAccountGetCode (account))};
                auto objects {gnc_se_split_get_objects (split)};
                for (const auto& object : objects)
                {
                    auto& of_object {
                        object_sums[{number, object.dimension, object.code}]};
                    of_object.of_result = of_account.of_result;
                    add (of_object, amount);
                    auto& name {object_names[{object.dimension, object.code}]};
                    if (!object.name.empty ())
                        name = object.name;
                }
                if (!in_file)
                    continue;
                sie::Row row {number, {}, amount, std::nullopt,
                              text (xaccSplitGetMemo (split)), 0};
                for (const auto& object : objects)
                    row.objects.push_back ({object.dimension, object.code});
                rows.emplace_back (gnc_se_split_get_line (split), std::move (row));
            }
            if (slot == 2 && !gnc_se_trans_is_locked (trans))
                ++result.preliminary;
            if (!in_file)
                continue;
            std::stable_sort (rows.begin (), rows.end (),
                              [] (const auto& a, const auto& b)
                              { return a.first < b.first; });
            sie::Voucher voucher {};
            voucher.series = series_of (trans);
            if (auto number {gnc_se_trans_get_number (trans)}; number > 0)
                voucher.number = std::to_string (number);
            voucher.date = sie_date (day);
            voucher.text = text (xaccTransGetDescription (trans));
            auto origin {gnc_se_trans_get_origin (trans)};
            if (origin && origin->entered)
                voucher.entered = sie_date (*origin->entered);
            else if (auto entered {
                         time64_to_gdate (xaccTransGetDateEntered (trans))};
                     g_date_valid (&entered))
                voucher.entered = sie_date (entered);
            if (origin)
                voucher.signature = origin->signature;
            for (auto& row : rows)
                voucher.rows.push_back (std::move (row.second));
            file.vouchers.push_back (std::move (voucher));
        }
        if (query.posted_only)
        {
            Selection others;
            others.from = year->start;
            others.to = year->end;
            others.posted = false;
            others.limit = std::numeric_limits<size_t>::max ();
            result.preliminary = static_cast<int> (select (others).items.size ());
        }
        /* Those that were voided before they came here have their numbers
         * and no rows, so that the series are whole in the file as well. */
        if (query.type == 4)
            for (const auto& one : voided ())
            {
                if (g_date_compare (&one.date, &year->start) < 0 ||
                    g_date_compare (&one.date, &year->end) > 0)
                    continue;
                sie::Voucher voucher {};
                voucher.series = one.voucher.series;
                voucher.number = std::to_string (one.voucher.number);
                voucher.date = sie_date (one.date);
                voucher.text = one.voucher.text;
                if (one.voucher.origin)
                {
                    if (auto entered {parse_date (one.voucher.origin->entered)})
                        voucher.entered = sie_date (*entered);
                    voucher.signature = one.voucher.origin->signature;
                }
                file.vouchers.push_back (std::move (voucher));
                ++result.voided;
            }
        /* A series at a time, in the order of its numbers; what has no
         * number yet comes last, in the order that it was entered. */
        std::stable_sort (
            file.vouchers.begin (), file.vouchers.end (),
            [] (const sie::Voucher& a, const sie::Voucher& b)
            {
                auto key {[] (const sie::Voucher& one)
                {
                    return std::tuple {
                        std::string_view {one.series}, one.number.empty (),
                        one.number.empty () ? 0LL : std::atoll (one.number.c_str ())};
                }};
                return key (a) < key (b);
            });
        result.vouchers = static_cast<int> (file.vouchers.size ());

        /* The year before is there to compare with if the company has it,
         * or has anything from before the year. */
        bool with_previous {previous.stored || earlier};
        file.years[0] = {sie_date (year->start), sie_date (year->end)};
        if (with_previous)
            file.years[-1] = {sie_date (previous.start), sie_date (previous.end)};

        auto year_end {format_date (year->end)};
        int64_t opening_sum {0};
        std::optional<std::string> without_number;
        auto list {gnc_account_get_descendants_sorted (root ())};
        for (auto node = list; node; node = node->next)
        {
            auto account {static_cast<::Account*> (node->data)};
            auto found {sums.find (account)};
            bool used {found != sums.end ()};
            auto number {text (xaccAccountGetCode (account))};
            bool digits {!number.empty () &&
                         std::all_of (number.begin (), number.end (),
                                      [] (unsigned char c)
                                      { return c >= '0' && c <= '9'; })};
            /* Headings and hidden accounts are in the file only if
             * something is on them. */
            if (!used && (!digits || xaccAccountGetPlaceholder (account) ||
                          xaccAccountGetHidden (account)))
                continue;
            if (!digits)
            {
                if (!without_number)
                    without_number = number.empty ()
                        ? name_on (account, year_end) : number;
                continue;
            }
            auto type {xaccAccountGetType (account)};
            sie::Account told {};
            told.number = number;
            told.name = name_on (account, year_end);
            told.type = type == ACCT_TYPE_INCOME ? 'I'
                        : type == ACCT_TYPE_EXPENSE ? 'K'
                        : type == ACCT_TYPE_LIABILITY || type == ACCT_TYPE_EQUITY ||
                              type == ACCT_TYPE_PAYABLE || type == ACCT_TYPE_CREDIT
                            ? 'S' : 'T';
            /* Codes with one space between; a pair is one code. */
            auto kept {gnc_se_account_get_reporting_code (account)};
            for (std::string_view rest {kept}; !rest.empty ();)
            {
                auto space {rest.find (' ')};
                if (space != 0)
                    told.sru.emplace_back (rest.substr (0, space));
                rest = space == std::string_view::npos ? std::string_view {}
                                                       : rest.substr (space + 1);
            }
            file.accounts.push_back (std::move (told));
            if (!used)
                continue;
            const auto& of_account {found->second};
            if (of_account.of_result)
            {
                if (with_previous)
                    file.results.push_back ({-1, number, of_account.previous});
                file.results.push_back ({0, number, of_account.current});
            }
            else
            {
                auto opening {of_account.before + of_account.previous};
                if (with_previous)
                {
                    file.opening.push_back ({-1, number, of_account.before});
                    file.closing.push_back ({-1, number, opening});
                }
                file.opening.push_back ({0, number, opening});
                file.closing.push_back ({0, number, opening + of_account.current});
                opening_sum += opening;
            }
            for (int which = with_previous ? 0 : 1; which < 2; ++which)
                for (const auto& [month, amount] : of_account.months[which])
                    file.periods.push_back ({which - 1, month, number, amount});
        }
        g_list_free (list);
        if (without_number)
            return refuse ("sie-export.account-number",
                           "An account that the file would have has no number "
                           "of digits only, which a SIE file must have: " +
                               *without_number + ".");
        std::sort (file.accounts.begin (), file.accounts.end (),
                   [] (const sie::Account& a, const sie::Account& b)
                   { return a.number < b.number; });
        auto by_account {[] (const auto& a, const auto& b)
                         { return std::tie (a.year, a.account) <
                               std::tie (b.year, b.account); }};
        /* The year of the file first, as files have them. */
        auto year_first {[&by_account] (const auto& a, const auto& b)
                         { return a.year != b.year ? a.year > b.year
                                                   : by_account (a, b); }};
        std::stable_sort (file.opening.begin (), file.opening.end (), year_first);
        std::stable_sort (file.closing.begin (), file.closing.end (), year_first);
        std::stable_sort (file.results.begin (), file.results.end (), year_first);
        std::stable_sort (file.periods.begin (), file.periods.end (),
                          [] (const sie::PeriodBalance& a,
                              const sie::PeriodBalance& b)
                          { return std::tie (b.year, a.period, a.account) <
                                std::tie (a.year, b.period, b.account); });
        result.accounts = static_cast<int> (file.accounts.size ());

        for (const auto& [key, of_object] : object_sums)
        {
            const auto& [number, dimension, code] = key;
            sie::ObjectRef object {dimension, code};
            if (!of_object.of_result)
            {
                auto opening {of_object.before + of_object.previous};
                if (with_previous)
                {
                    file.object_opening.push_back (
                        {-1, number, object, of_object.before});
                    file.object_closing.push_back ({-1, number, object, opening});
                }
                file.object_opening.push_back ({0, number, object, opening});
                file.object_closing.push_back (
                    {0, number, object, opening + of_object.current});
            }
            for (int which = with_previous ? 0 : 1; which < 2; ++which)
                for (const auto& [month, amount] : of_object.months[which])
                    file.object_periods.push_back (
                        {which - 1, month, number, object, amount});
        }
        std::stable_sort (file.object_opening.begin (), file.object_opening.end (),
                          [] (const auto& a, const auto& b) { return a.year > b.year; });
        std::stable_sort (file.object_closing.begin (), file.object_closing.end (),
                          [] (const auto& a, const auto& b) { return a.year > b.year; });
        std::stable_sort (file.object_periods.begin (), file.object_periods.end (),
                          [] (const auto& a, const auto& b)
                          { return std::tie (b.year, a.period) <
                                std::tie (a.year, b.period); });

        /* The dimensions that the company has named, and those that are
         * used without a name, unless the specification names them (1 to
         * 19). An object is called by its code if it has no name. */
        std::set<std::string> named;
        for (const auto& one : gnc_se_book_get_dimensions (book))
        {
            file.dimensions.push_back ({one.number, one.name, one.parent});
            named.insert (one.number);
        }
        for (const auto& [key, name] : object_names)
        {
            const auto& [dimension, code] = key;
            file.objects.push_back ({dimension, code, name.empty () ? code : name});
            auto reserved {dimension.size () <= 2 &&
                           std::atoi (dimension.c_str ()) >= 1 &&
                           std::atoi (dimension.c_str ()) <= 19};
            if (!reserved && named.insert (dimension).second)
                file.dimensions.push_back ({dimension, dimension, ""});
        }
        result.objects = static_cast<int> (file.objects.size ());

        file.type = query.type;
        file.program = query.program;
        file.program_version = query.program_version;
        GDate today;
        gnc_gdate_set_today (&today);
        file.written = sie_date (today);
        file.written_by = query.written_by;
        file.company = gnc_se_book_get_setting (book, "company-name");
        file.organisation_number = sie_organisation_number (
            gnc_se_book_get_setting (book, "organisation-number"));
        file.company_type =
            sie_company_type (gnc_se_book_get_setting (book, "legal-form"));
        if (auto settings {invoicing->settings ()})
        {
            file.address.street = settings->address.street;
            file.address.postal = settings->address.postal_code;
            if (!settings->address.city.empty ())
                file.address.postal +=
                    (file.address.postal.empty () ? "" : " ") +
                    settings->address.city;
            file.address.phone = settings->phone;
        }
        if (gnc_se_book_get_setting (book, "chart-template").starts_with ("bas-"))
            file.chart_type = "EUBAS97";
        file.currency = text (gnc_commodity_get_mnemonic (currency));
        /* What the balances of the periods cover: through the day that the
         * books are posted through if that is in the year and only what is
         * posted is in the file, and otherwise through the month of the
         * last voucher. */
        GDate covers {year->end};
        auto lock {gnc_se_book_get_lock_date (book)};
        if (query.posted_only && lock && g_date_compare (&*lock, &year->end) < 0 &&
            g_date_compare (&*lock, &year->start) >= 0)
            covers = *lock;
        else if (last_day && (!lock || g_date_compare (&*lock, &year->end) < 0))
        {
            covers = *last_day;
            g_date_set_day (&covers,
                            g_date_get_days_in_month (g_date_get_month (&covers),
                                                      g_date_get_year (&covers)));
            if (g_date_compare (&covers, &year->end) > 0)
                covers = year->end;
        }
        file.covers = sie_date (covers);

        /* What whoever takes the file should know. */
        if (opening_sum != 0)
            result.remarks.push_back ({"sie-export.opening-not-zero",
                                       sie::format_amount (opening_sum)});
        if (!year->closed)
            result.remarks.push_back ({"sie-export.year-open", year->key});

        auto written {sie::write (file)};
        result.bytes = std::move (written.bytes);
        result.replaced = written.replaced;
        result.year = to_year (*year);
        if (with_previous)
            result.previous = to_year (previous);
        auto name {file.company};
        std::replace_if (name.begin (), name.end (),
                         [] (char c) { return c == '/' || c == '\\'; }, '-');
        name = clean_file_name (name);
        result.file_name = (name.empty () ? std::string {"SIE"} : name) + " " +
            year->key + " SIE" + std::to_string (query.type) + ".se";
        return result;
    }

    std::vector<Transaction*> all_vouchers () const
    {
        struct Collect
        {
            const Impl* impl;
            std::vector<Transaction*> found;
        } collect {this, {}};
        qof_collection_foreach (
            qof_book_get_collection (book, GNC_ID_TRANS),
            [] (QofInstance* instance, gpointer data)
            {
                auto into {static_cast<Collect*> (data)};
                auto trans {GNC_TRANSACTION (instance)};
                if (into->impl->is_voucher (trans))
                    into->found.push_back (trans);
            },
            &collect);
        return collect.found;
    }
};

Company::Company (std::unique_ptr<Impl> impl) : m {std::move (impl)} {}
Company::~Company () = default;

Result<std::unique_ptr<Company>>
Company::create (const std::string& uri, const NewCompany& company)
{
    if (company_is_open)
        return refuse ("process.busy",
                       "A company is already open in this process.");
    if (company.name.empty ())
        return refuse ("company.name-missing", "The company has no name.",
                       "name");
    if (!locale_for (company.language))
        return refuse ("company.language-unknown",
                       "The language is \"sv\" or \"en\".", "language");
    if (!process_language.empty () && company.language != process_language)
        return refuse ("company.language-mismatch",
                       "The process runs in another language than the "
                       "company's.", "language");
    if (!is_legal_form (company.legal_form))
        return refuse ("company.legal-form-unknown",
                       "A company is a \"limited-company\" or a "
                       "\"sole-trader\".", "legal_form");
    start_engine ();
    /* A template that cannot be read creates no company. */
    std::unique_ptr<TemplateFile> chart;
    if (company.chart)
    {
        auto read {read_template (*company.chart)};
        if (!read)
            return std::unexpected (read.error ());
        chart = std::move (*read);
    }

    auto impl {std::make_unique<Impl> ()};
    impl->session = qof_session_new (qof_book_new ());
    impl->book = qof_session_get_book (impl->session);
    /* From here on the session is the engine's current one, so that the
     * Impl's destructor can let go of it. */
    gnc_set_current_session (impl->session);
    company_is_open = true;

    impl->currency = gnc_commodity_table_lookup (
        gnc_commodity_table_get_table (impl->book), GNC_COMMODITY_NS_CURRENCY,
        company.currency.c_str ());
    if (!impl->currency)
        return refuse ("currency.unknown", "There is no such currency.",
                       "currency");
    impl->fraction = gnc_commodity_get_fraction (impl->currency);
    if (!gnc_se_book_set_fiscal_year_start (impl->book,
                                            company.fiscal_year_start_month,
                                            company.fiscal_year_start_day))
        return refuse ("fiscal-year.start-invalid",
                       "A fiscal year starts on the first day of a month.",
                       "fiscal_year_start_month");
    (void)impl->root ();
    gnc_se_book_set_setting (impl->book, "company-name", company.name);
    gnc_se_book_set_setting (impl->book, "organisation-number",
                             company.organisation_number);
    gnc_se_book_set_setting (impl->book, "currency", company.currency);
    gnc_se_book_set_setting (impl->book, "language", company.language);
    /* What the company is: as it was said, or as its organisation number
     * and its chart of accounts say. */
    gnc_se_book_set_setting (
        impl->book, "legal-form",
        !company.legal_form.empty ()
            ? company.legal_form
            : sru::suggested_legal_form (company.organisation_number,
                                         company.chart ? company.chart->id
                                                       : std::string {}));

    qof_session_begin (impl->session, uri.c_str (), SESSION_NEW_STORE);
    auto error {qof_session_pop_error (impl->session)};
    if (error == ERR_BACKEND_STORE_EXISTS)
        return refuse ("storage.exists", "There is already a book there.");
    if (error != ERR_BACKEND_NO_ERR)
        return refuse ("storage.failed",
                       "The storage could not be created (error " +
                       std::to_string (static_cast<int> (error)) + ").");
    qof_session_save (impl->session, nullptr);
    error = qof_session_pop_error (impl->session);
    if (error != ERR_BACKEND_NO_ERR)
        return refuse ("storage.failed",
                       "The company could not be stored (error " +
                       std::to_string (static_cast<int> (error)) + ").");
    /* The company is closed and opened again. The SQL backend goes on
     * treating what it has just written for the first time as new, and
     * would insert it once more at the next change; what has been loaded
     * it updates. A loaded book is also what the server always runs on. */
    impl.reset ();
    auto opened {open (uri, {})};
    if (opened && chart)
    {
        auto loaded {(*opened)->m->load_template (*chart, *company.chart)};
        if (!loaded)
            return std::unexpected (loaded.error ());
    }
    return opened;
}

Result<std::unique_ptr<Company>>
Company::open (const std::string& uri, const OpenOptions& options)
{
    if (company_is_open)
        return refuse ("process.busy",
                       "A company is already open in this process.");
    start_engine ();

    auto impl {std::make_unique<Impl> ()};
    impl->session = qof_session_new (qof_book_new ());
    gnc_set_current_session (impl->session);
    company_is_open = true;

    qof_session_begin (impl->session, uri.c_str (),
                       options.break_lock ? SESSION_BREAK_LOCK
                                          : SESSION_NORMAL_OPEN);
    auto error {qof_session_pop_error (impl->session)};
    if (error == ERR_BACKEND_LOCKED)
        return refuse ("storage.locked",
                       "The company is open somewhere else.");
    if (error == ERR_BACKEND_NO_SUCH_DB || error == ERR_FILEIO_FILE_NOT_FOUND)
        return refuse ("storage.not-found", "There is no company there.");
    if (error != ERR_BACKEND_NO_ERR)
        return refuse ("storage.failed",
                       "The storage could not be opened (error " +
                       std::to_string (static_cast<int> (error)) + ").");
    qof_session_load (impl->session, nullptr);
    /* Reading the books turns the engine's transaction log on again, and
     * it would be written beside the books from the first change on. */
    xaccLogDisable ();
    error = qof_session_pop_error (impl->session);
    if (error != ERR_BACKEND_NO_ERR)
        return refuse ("storage.failed",
                       "The company could not be loaded (error " +
                       std::to_string (static_cast<int> (error)) + ").");
    impl->book = qof_session_get_book (impl->session);
    if (!gnc_se_book_is_se (impl->book))
        return refuse ("company.not-gnucash-se",
                       "The book is not kept in GnuCash SE.");
    impl->currency = gnc_commodity_table_lookup (
        gnc_commodity_table_get_table (impl->book), GNC_COMMODITY_NS_CURRENCY,
        gnc_se_book_get_setting (impl->book, "currency").c_str ());
    if (!impl->currency)
        return refuse ("company.currency-missing",
                       "The company has no currency.");
    impl->fraction = gnc_commodity_get_fraction (impl->currency);
    impl->whole_file = gnc_se_book_get_history_store (impl->book) == nullptr;
    /* Before anything is written: the history is in the company's
     * language, and stays that way. */
    auto language {gnc_se_book_get_setting (impl->book, "language")};
    if (!process_language.empty () && !language.empty () &&
        language != process_language)
        return refuse ("company.language-mismatch",
                       "The process runs in another language than the "
                       "company's (" + language + ").");
    if (!options.documents.empty ())
    {
        impl->files = std::make_unique<DocumentFiles> (options.documents);
        impl->files->remove_drafts ();
    }
    auto accounts {gnc_account_get_descendants (impl->root ())};
    for (auto node = accounts; node; node = node->next)
        Impl::without_running_balances (static_cast<::Account*> (node->data));
    g_list_free (accounts);
    /* A new version of the program, and what has changed elsewhere, go
     * into the processing history. */
    gnc_se_command_begin (impl->book);
    gnc_se_history_sync (impl->book);
    gnc_se_command_commit (impl->book);
    return std::unique_ptr<Company> {new Company {std::move (impl)}};
}

void
Company::set_actor (const std::string& actor)
{
    m->actor = actor;
}

bool
Company::needs_reload () const
{
    return m->broken;
}

void
Company::warm ()
{
    if (!m->broken)
        m->registers_ready ();
}

Result<CompanyInfo>
Company::info () const
{
    if (m->broken)
        return Impl::reload ();
    auto lock_date {gnc_se_book_get_lock_date (m->book)};
    auto [month, day] = gnc_se_book_get_fiscal_year_start (m->book);
    auto language {gnc_se_book_get_setting (m->book, "language")};
    CompanyInfo result {
        id_of (qof_book_get_guid (m->book)),
        gnc_se_book_get_setting (m->book, "company-name"),
        gnc_se_book_get_setting (m->book, "organisation-number"),
        text (gnc_commodity_get_mnemonic (m->currency)),
        language.empty () ? "sv" : language,
        lock_date ? format_date (*lock_date) : "",
        month,
        day,
        gnc_se_book_get_default_series (m->book),
        deferral_name (gnc_se_book_get_deferral (m->book)),
        "",
        gnc_se_book_get_setting (m->book, "report-layout"),
        gnc_se_book_get_setting (m->book, "chart-template"),
        m->vat_settings (),
        gnc_se_book_get_setting (m->book, "legal-form")};
    Digest digest;
    for (const auto& field : {result.id, result.name, result.organisation_number,
                              result.default_series, result.deferral,
                              result.report_layout, result.vat.period,
                              result.vat.start, result.vat.settlement_account,
                              result.vat.rounding_account, result.legal_form})
        digest.add (field);
    digest.add (result.vat.above_40_million ? "1" : "0");
    /* Only where there are any, so that a company without them is what it
     * was. */
    result.chart_editions = m->editions ();
    if (!result.chart_editions.empty ())
        digest.add (chart::editions_as_text (result.chart_editions));
    result.etag = digest.etag ();
    return result;
}

Result<CompanyInfo>
Company::update_company (const CompanyChange& change, const std::string& etag)
{
    if (m->broken)
        return Impl::reload ();
    auto current {info ()};
    if (!current)
        return current;
    if (current->etag != etag)
        return refuse ("conflict", "The company's details have been changed "
                                   "by someone else.");
    if (change.name && change.name->empty ())
        return refuse ("company.name-missing", "The company has no name.",
                       "name");
    if (change.deferral && *change.deferral != "month" &&
        *change.deferral != "quarter")
        return refuse ("company.deferral-unknown",
                       "Posting is put off by \"month\" or by \"quarter\".",
                       "deferral");
    if (change.default_series)
    {
        auto all {series ()};
        if (!all || std::none_of (all->begin (), all->end (),
                                  [&] (const Series& one)
                                  { return one.code == *change.default_series; }))
            return refuse ("series.not-found",
                           "The company has no such voucher series.",
                           "default_series");
    }
    if (change.legal_form && !is_legal_form (*change.legal_form))
        return refuse ("company.legal-form-unknown",
                       "A company is a \"limited-company\" or a "
                       "\"sole-trader\".", "legal_form");
    auto vat {m->check_vat (change)};
    if (!vat)
        return std::unexpected (vat.error ());

    return m->run ([&] () -> Result<CompanyInfo> {
        if (change.name)
            gnc_se_book_set_setting (m->book, "company-name", *change.name);
        if (change.organisation_number)
            gnc_se_book_set_setting (m->book, "organisation-number",
                                     *change.organisation_number);
        if (change.deferral)
            gnc_se_book_set_deferral (m->book, *change.deferral == "quarter"
                                                   ? GncSeDeferral::QUARTER
                                                   : GncSeDeferral::MONTH);
        if (change.report_layout)
            gnc_se_book_set_setting (m->book, "report-layout",
                                     *change.report_layout);
        if (change.legal_form)
            gnc_se_book_set_setting (m->book, "legal-form",
                                     *change.legal_form);
        m->set_vat (*vat);
        if (change.default_series &&
            *change.default_series != gnc_se_book_get_default_series (m->book))
        {
            /* The series that has been the default without being listed
             * becomes one of the book's own first. */
            m->list_implied_series ();
            if (!gnc_se_book_set_default_series (m->book, *change.default_series))
                return refuse ("series.not-found",
                               "The company has no such voucher series.",
                               "default_series");
        }
        return info ();
    });
}

Result<std::vector<Series>>
Company::series () const
{
    if (m->broken)
        return Impl::reload ();
    auto standard {gnc_se_book_get_default_series (m->book)};
    std::vector<Series> result;
    for (const auto& one : gnc_se_book_get_series (m->book))
        result.push_back ({one.code, one.description,
                           period_type_name (one.period_type),
                           one.code == standard});
    /* A book that has not posted anything yet has its default series
     * without having it listed. */
    if (result.empty ())
        result.push_back ({standard, _("Vouchers"), "fiscal-year", true});
    return result;
}

Result<Series>
Company::add_series (const NewSeries& series)
{
    if (m->broken)
        return Impl::reload ();
    GncSePeriodType type;
    if (series.period_type == "fiscal-year")
        type = GncSePeriodType::FISCAL_YEAR;
    else if (series.period_type == "continuous")
        type = GncSePeriodType::CONTINUOUS;
    else
        return refuse ("series.period-type-unknown",
                       "A series is numbered by \"fiscal-year\" or is "
                       "\"continuous\".", "period_type");
    bool valid {!series.code.empty () && series.code.size () <= 8 &&
                std::all_of (series.code.begin (), series.code.end (),
                             [] (unsigned char c) { return g_ascii_isalnum (c); })};
    if (!valid)
        return refuse ("series.code-invalid",
                       "The code of a series is at most eight letters and "
                       "digits.", "code");
    auto existing {this->series ()};
    if (existing && std::any_of (existing->begin (), existing->end (),
                                 [&] (const Series& one)
                                 { return one.code == series.code; }))
        return refuse ("series.exists", "The company already has that series.",
                       "code");

    return m->run ([&] () -> Result<Series> {
        m->list_implied_series ();
        if (!gnc_se_book_add_series (m->book, series.code, series.description,
                                     type))
            return refuse ("series.code-invalid",
                           "The series could not be added.", "code");
        return Series {series.code, series.description, series.period_type,
                       series.code == gnc_se_book_get_default_series (m->book)};
    });
}

/* --- Accounts --------------------------------------------------------- */

void
Company::set_charts (std::vector<chart::Facts> charts)
{
    m->charts.clear ();
    for (auto& one : charts)
    {
        auto id {one.id};
        m->charts.insert_or_assign (std::move (id), std::move (one));
    }
    /* What an account is for can be another thing now. */
    m->forget_vat_roles (true);
}

Result<std::string>
Company::report_layout_on (const std::string& day) const
{
    if (m->broken)
        return Impl::reload ();
    return chart::layout_on (m->editions (),
                             gnc_se_book_get_setting (m->book, "report-layout"),
                             day);
}

Result<ChartLoaded>
Company::load_chart (const ChartSource& source)
{
    if (m->broken)
        return Impl::reload ();
    if (gnc_account_n_descendants (m->root ()) > 0)
        return refuse ("chart.not-empty", "The company already has accounts.");
    auto file {read_template (source)};
    if (!file)
        return std::unexpected (file.error ());
    return m->load_template (**file, source);
}

Result<ChartEditionPlan>
Company::chart_edition_plan (const ChartEditionSource& source,
                             const std::string& day) const
{
    if (m->broken)
        return Impl::reload ();
    auto sight {m->edition_sight (source, day)};
    if (!sight)
        return std::unexpected (sight.error ());
    return ChartEditionPlan {source.to.id, day, sight->to_file->checksum,
                             source.to.report_layout, std::move (sight->plan),
                             !sight->posted,
                             text (gnc_commodity_get_mnemonic (m->currency)),
                             sight->etag};
}

Result<ChartEditionDone>
Company::change_chart_edition (const ChartEditionSource& source,
                               const std::string& day,
                               const chart::Choices& choices,
                               const std::string& etag)
{
    if (m->broken)
        return Impl::reload ();
    auto sight {m->edition_sight (source, day)};
    if (!sight)
        return std::unexpected (sight.error ());
    if (sight->etag != etag)
        return refuse ("conflict", "What the change would do is no longer what "
                       "was looked at.");
    auto work {chart::settle (sight->plan, choices, sight->given)};
    if (!work)
        return refuse (work.error ().code,
                       "What was chosen for " + work.error ().account +
                       " is not something that the plan has.",
                       work.error ().code == "chart-edition.name-not-in-plan"
                           ? "names" : "replacements");
    for (const auto& [account, by] : choices.replacements)
        if (sight->foreign.contains (account) || sight->foreign.contains (by))
            return refuse ("chart-edition.replacement-currency",
                           "An account in another currency than the company's "
                           "is not replaced here (" + account + ").",
                           "replacements");
    /* An account remembers the names it had, but not without end. */
    for (const auto& one : work->names)
        if (one.new_name != one.old_name)
        {
            auto bytes {day.size () + one.old_name.size () + 2};
            if (auto account {m->find_account (one.id)})
                for (const auto& earlier :
                     gnc_se_account_get_earlier_names (account))
                    bytes += earlier.until.size () + earlier.name.size () + 2;
            if (bytes > GNC_SE_EARLIER_NAMES_MOST_BYTES)
                return refuse ("chart-edition.names-too-long",
                               "The names that " + one.key + " has had are too "
                               "long to be remembered; it has to keep its name.",
                               "names");
        }
    if (!work->moved_balances.empty () && sight->posted)
        return refuse ("chart-edition.balances-posted",
                       "The day is posted already, so what stands on an "
                       "account cannot be moved on it.", "replacements");

    return m->run ([&] () -> Result<ChartEditionDone> {
        /* One event in the processing history for all of it. */
        gnc_se_history_hold (m->book);
        /* Something that the plan should have kept from happening: nothing
         * of the change is kept. */
        auto fail {[&] (std::string what) -> Result<ChartEditionDone>
                   {
                       m->broken = true;
                       /* The name of a heading can be in it, and a line of
                        * the log is one line. */
                       for (auto& c : what)
                           if (static_cast<unsigned char> (c) < 0x20)
                               c = ' ';
                       g_warning ("gcse: the chart could not be changed: %s",
                                  what.c_str ());
                       return refuse ("chart-edition.failed",
                                      "The chart of accounts could not be "
                                      "changed (" + what + ").");
                   }};
        auto& held {sight->held};
        ChartEditionDone done {source.to.id, day, 0, 0, 0, 0, 0, 0, 0, ""};

        for (const auto& one : work->added)
        {
            auto its_key {chart::key (one.account)};
            auto from {sight->of_template.find (its_key)};
            auto parent {m->root ()};
            if (!one.account.parent.empty ())
            {
                auto found {held.find (one.account.parent)};
                parent = found == held.end () ? nullptr : found->second;
            }
            if (from == sight->of_template.end () || !parent)
                return fail ("no place for " + its_key);
            auto account {xaccCloneAccount (from->second, m->book)};
            xaccAccountBeginEdit (account);
            /* The template is written in one currency; the accounts are
             * the company's. */
            xaccAccountSetCommodity (account, m->currency);
            gnc_account_append_child (parent, account);
            Impl::without_running_balances (account);
            if (!one.account.vat_box.empty ())
                gnc_se_account_set_vat_box (account, one.account.vat_box);
            if (!one.account.reporting_code.empty ())
                gnc_se_account_set_reporting_code (account,
                                                   one.account.reporting_code);
            xaccAccountCommitEdit (account);
            held.try_emplace (its_key, account);
            ++done.added;
        }

        for (const auto& one : work->names)
        {
            auto account {m->find_account (one.id)};
            if (!account)
                return fail ("no account " + one.key);
            if (!one.number.empty ())
            {
                xaccAccountBeginEdit (account);
                xaccAccountSetCode (account, one.number.c_str ());
                xaccAccountCommitEdit (account);
            }
            if (one.new_name != one.old_name &&
                !gnc_se_account_rename_from (account, day, one.new_name))
                return fail ("the name of " + one.key);
            ++done.renamed;
        }

        for (const auto& one : work->places)
        {
            auto account {m->find_account (one.id)};
            auto parent {m->root ()};
            if (!one.to.empty ())
            {
                auto found {held.find (one.to)};
                parent = found == held.end () ? nullptr : found->second;
            }
            /* Never under itself, or under something that is under it. */
            for (auto above = parent; account && above;
                 above = gnc_account_get_parent (above))
                if (above == account)
                    parent = nullptr;
            if (!account || !parent)
                return fail ("no place for " + one.key);
            xaccAccountBeginEdit (account);
            gnc_account_append_child (parent, account);
            xaccAccountCommitEdit (account);
            ++done.moved;
        }

        for (const auto& one : work->types)
        {
            auto account {m->find_account (one.id)};
            auto type {parse_type (one.new_type)};
            if (!account || !type || xaccAccountGetSplitsSize (account) > 0)
                return fail ("the type of " + one.key);
            xaccAccountBeginEdit (account);
            xaccAccountSetType (account, *type);
            xaccAccountCommitEdit (account);
            ++done.retyped;
        }

        for (const auto& id : work->hidden)
        {
            auto account {m->find_account (id)};
            if (!account)
                return fail ("no account to hide");
            xaccAccountBeginEdit (account);
            xaccAccountSetHidden (account, TRUE);
            xaccAccountCommitEdit (account);
            ++done.hidden;
        }

        for (const auto& [id, by] : work->left)
        {
            auto account {m->find_account (id)};
            ::Account* instead = nullptr;
            if (!by.empty ())
            {
                auto found {held.find (by)};
                if (found == held.end ())
                    return fail ("no account " + by);
                instead = found->second;
            }
            if (!account || !gnc_se_account_set_left_chart (account, day, instead))
                return fail ("an account that is no longer in the chart");
            ++done.left;
        }

        for (const auto& one : work->back)
        {
            auto account {m->find_account (one.id)};
            if (!account || !gnc_se_account_set_left_chart (account, "", nullptr))
                return fail ("an account that is in the chart again");
            ++done.back;
        }

        if (!work->moved_balances.empty ())
        {
            /* Translators: the text of a voucher that moves what stood on
             * accounts that a newer chart of accounts does not have. */
            NewVoucher voucher {day, _("Balances moved to the accounts of the "
                                       "new chart of accounts"), "", {}};
            for (const auto& line : work->moved_balances)
            {
                auto found {held.find (line.account)};
                if (found == held.end ())
                    return fail ("no account " + line.account);
                voucher.lines.push_back (
                    {id_of (xaccAccountGetGUID (found->second)),
                     m->amount (gnc_numeric_create (line.amount, 100)), "", "",
                     "", ""});
            }
            auto ready {m->ready (voucher)};
            if (!ready)
                return fail ("the voucher that moves balances: " +
                             ready.error ().code);
            done.voucher = id_of (xaccTransGetGUID (m->enter (**ready)));
        }

        auto all {m->editions ()};
        all.push_back ({day, source.to.id, sight->to_file->checksum,
                        gnc_se_book_get_setting (m->book, "report-layout")});
        auto kept {chart::editions_as_text (all)};
        /* What cannot be read back is not written. */
        if (chart::editions_from_text (kept) != all)
            return fail ("the list of editions");
        gnc_se_book_set_setting (m->book, "chart-editions", kept);
        if (!source.to.report_layout.empty ())
            gnc_se_book_set_setting (m->book, "report-layout",
                                     source.to.report_layout);
        /* What an account is for can be another thing now. */
        m->forget_vat_roles (true);

        /* Translators: the name of a template for a chart of accounts, a
         * checksum of its file, a date, and how many accounts. */
        auto told {g_strdup_printf (
            _("The chart of accounts was changed to the template %s (SHA-256 "
              "%s) from %s: %d accounts added, %d given other names, %d moved, "
              "%d given another type, %d hidden, %d marked as no longer in the "
              "chart and %d in it again."),
            source.to.id.c_str (), sight->to_file->checksum.c_str (),
            day.c_str (), done.added, done.renamed, done.moved, done.retyped,
            done.hidden, done.left, done.back)};
        gnc_se_history_release (m->book, told);
        g_free (told);
        return done;
    });
}

Result<std::vector<Account>>
Company::accounts () const
{
    if (m->broken)
        return Impl::reload ();
    std::vector<Account> result;
    auto list {gnc_account_get_descendants_sorted (m->root ())};
    for (auto node = list; node; node = node->next)
        result.push_back (m->to_account (static_cast<::Account*> (node->data)));
    g_list_free (list);
    return result;
}

Result<Account>
Company::account (const std::string& id) const
{
    if (m->broken)
        return Impl::reload ();
    auto found {m->find_account (id)};
    if (!found)
        return refuse ("account.not-found", "There is no such account.");
    return m->to_account (found);
}

Result<Account>
Company::create_account (const NewAccount& account)
{
    if (m->broken)
        return Impl::reload ();
    if (account.name.empty ())
        return refuse ("account.name-missing", "The account has no name.",
                       "name");
    auto type {parse_type (account.type)};
    if (!type)
        return refuse ("account.type-unknown", "There is no such account type.",
                       "type");
    if (!account.number.empty () &&
        gnc_account_lookup_by_code (m->root (), account.number.c_str ()))
        return refuse ("account.number-taken",
                       "Another account has that number.", "number");
    auto parent {m->root ()};
    if (!account.parent.empty () && !(parent = m->find_account (account.parent)))
        return refuse ("account.parent-not-found",
                       "There is no such account to put it under.", "parent");
    auto commodity {m->currency};
    if (!account.currency.empty () &&
        !(commodity = gnc_commodity_table_lookup (
              gnc_commodity_table_get_table (m->book),
              GNC_COMMODITY_NS_CURRENCY, account.currency.c_str ())))
        return refuse ("currency.unknown", "There is no such currency.",
                       "currency");
    if (auto wrong {Impl::wrong_codes (account.vat_box, account.reporting_code)})
        return std::unexpected (*wrong);

    return m->run ([&] () -> Result<Account> {
        auto created {xaccMallocAccount (m->book)};
        xaccAccountBeginEdit (created);
        xaccAccountSetCode (created, account.number.c_str ());
        xaccAccountSetName (created, account.name.c_str ());
        xaccAccountSetType (created, *type);
        xaccAccountSetCommodity (created, commodity);
        xaccAccountSetDescription (created, account.description.c_str ());
        xaccAccountSetPlaceholder (created, account.placeholder);
        gnc_account_append_child (parent, created);
        Impl::without_running_balances (created);
        gnc_se_account_set_vat_box (created, account.vat_box);
        gnc_se_account_set_reporting_code (created, account.reporting_code);
        xaccAccountCommitEdit (created);
        m->forget_vat_roles (false); /* It has no vouchers. */
        return m->to_account (created);
    });
}

Result<Account>
Company::update_account (const std::string& id, const AccountChange& change,
                         const std::string& etag)
{
    if (m->broken)
        return Impl::reload ();
    auto found {m->find_account (id)};
    if (!found)
        return refuse ("account.not-found", "There is no such account.");
    if (m->to_account (found).etag != etag)
        return refuse ("conflict", "The account has been changed by someone "
                                   "else.");
    if (change.name && change.name->empty ())
        return refuse ("account.name-missing", "The account has no name.",
                       "name");
    std::optional<GNCAccountType> type;
    if (change.type)
    {
        type = parse_type (*change.type);
        if (!type)
            return refuse ("account.type-unknown",
                           "There is no such account type.", "type");
        if (*type != xaccAccountGetType (found) &&
            xaccAccountGetSplitsSize (found) > 0)
            return refuse ("account.in-use",
                           "The type of an account with vouchers cannot be "
                           "changed.", "type");
    }
    if (change.number && !change.number->empty ())
    {
        auto other {gnc_account_lookup_by_code (m->root (),
                                                change.number->c_str ())};
        if (other && other != found)
            return refuse ("account.number-taken",
                           "Another account has that number.", "number");
    }
    ::Account* parent = nullptr;
    if (change.parent)
    {
        parent = change.parent->empty () ? m->root ()
                                         : m->find_account (*change.parent);
        if (!parent)
            return refuse ("account.parent-not-found",
                           "There is no such account to put it under.",
                           "parent");
        for (auto above = parent; above; above = gnc_account_get_parent (above))
            if (above == found)
                return refuse ("account.parent-invalid",
                               "An account cannot be put under itself.",
                               "parent");
    }
    if (change.placeholder && *change.placeholder &&
        xaccAccountGetSplitsSize (found) > 0)
        return refuse ("account.in-use",
                       "An account with vouchers cannot become a heading.",
                       "placeholder");
    if (change.placeholder && *change.placeholder && m->in_template (found))
        return refuse ("account.in-template",
                       "An account that a voucher template uses cannot become "
                       "a heading.", "placeholder");
    if (auto wrong {Impl::wrong_codes (change.vat_box, change.reporting_code)})
        return std::unexpected (*wrong);

    return m->run ([&] () -> Result<Account> {
        auto role {m->vat_role (found)};
        xaccAccountBeginEdit (found);
        if (change.number)
            xaccAccountSetCode (found, change.number->c_str ());
        if (change.name)
            xaccAccountSetName (found, change.name->c_str ());
        if (type)
            xaccAccountSetType (found, *type);
        if (change.description)
            xaccAccountSetDescription (found, change.description->c_str ());
        if (change.placeholder)
            xaccAccountSetPlaceholder (found, *change.placeholder);
        if (change.hidden)
            xaccAccountSetHidden (found, *change.hidden);
        if (change.vat_box)
            gnc_se_account_set_vat_box (found, *change.vat_box);
        if (change.reporting_code)
            gnc_se_account_set_reporting_code (found, *change.reporting_code);
        if (parent && parent != gnc_account_get_parent (found))
            gnc_account_append_child (parent, found);
        xaccAccountCommitEdit (found);
        m->forget_vat_roles (m->vat_role (found) != role);
        return m->to_account (found);
    });
}

Result<void>
Company::delete_account (const std::string& id, const std::string& etag)
{
    if (m->broken)
        return Impl::reload ();
    auto found {m->find_account (id)};
    if (!found)
        return refuse ("account.not-found", "There is no such account.");
    if (m->to_account (found).etag != etag)
        return refuse ("conflict", "The account has been changed by someone "
                                   "else.");
    if (gnc_account_n_children (found) > 0)
        return refuse ("account.has-children",
                       "The account has accounts under it.");
    if (xaccAccountGetSplitsSize (found) > 0)
        return refuse ("account.in-use", "The account has vouchers.");
    if (m->in_template (found))
        return refuse ("account.in-template",
                       "A voucher template uses the account.");
    if (m->invoicing->uses_account (id))
        return refuse ("account.in-invoicing",
                       "The settings of the invoices or one of their registers "
                       "uses the account.");
    if (m->banking->uses_account (id))
        return refuse ("account.in-bank", "A bank account uses the account.");

    return m->run ([&] () -> Result<void> {
        xaccAccountBeginEdit (found);
        xaccAccountDestroy (found);
        m->forget_vat_roles (false); /* It had no vouchers. */
        return {};
    });
}

Result<VatBoxSuggestions>
Company::vat_box_suggestions (const VatSuggestions& from) const
{
    if (m->broken)
        return Impl::reload ();
    VatBoxSuggestions result;
    Digest digest;
    auto list {gnc_account_get_descendants_sorted (m->root ())};
    for (auto node = list; node; node = node->next)
    {
        auto account {static_cast<::Account*> (node->data)};
        auto number {text (xaccAccountGetCode (account))};
        auto found {from.boxes.find (number)};
        if (found == from.boxes.end () || !vat::is_account_box (found->second))
            continue;
        auto current {gnc_se_account_get_vat_box (account)};
        if (current == found->second)
            continue;
        result.items.push_back ({id_of (xaccAccountGetGUID (account)), number,
                                 text (xaccAccountGetName (account)), current,
                                 found->second});
        const auto& item {result.items.back ()};
        for (const auto& field : {item.account, item.number, item.name,
                                  item.current, item.suggested})
            digest.add (field);
    }
    g_list_free (list);
    result.etag = digest.etag ();
    return result;
}

Result<int>
Company::accept_vat_boxes (const VatSuggestions& from,
                           const std::vector<std::string>& accounts,
                           const std::string& etag)
{
    auto suggested {vat_box_suggestions (from)};
    if (!suggested)
        return std::unexpected (suggested.error ());
    if (suggested->etag != etag)
        return refuse ("conflict", "The accounts have been changed since the "
                                   "suggestions were made.");
    if (accounts.empty ())
        return refuse ("vat.nothing-chosen", "No account was chosen.",
                       "accounts");
    std::vector<VatBoxSuggestion> chosen;
    for (const auto& item : suggested->items)
        if (std::find (accounts.begin (), accounts.end (), item.account) !=
            accounts.end ())
            chosen.push_back (item);
    /* Every account that was named is among them, and once. */
    std::set<std::string> named (accounts.begin (), accounts.end ());
    if (named.size () != chosen.size ())
        return refuse ("account.not-found",
                       "There is no suggestion for one of the accounts.",
                       "accounts");

    return m->run ([&] () -> Result<int> {
        gnc_se_history_hold (m->book);
        std::string list;
        for (const auto& item : chosen)
        {
            gnc_se_account_set_vat_box (m->find_account (item.account),
                                        item.suggested);
            list += (list.empty () ? "" : ", ") + item.number + " " +
                (item.current.empty () ? "" : item.current + "\u2192") +
                item.suggested;
        }
        m->forget_vat_roles (true);
        auto count {static_cast<int> (chosen.size ())};
        /* Translators: how many accounts, the name of the list that the
         * boxes are from, and each account with its box: "2611 10". */
        auto told {g_strdup_printf (
            _("%d accounts were given boxes of the VAT return from the list "
              "%s: %s."), count, from.id.c_str (), list.c_str ())};
        gnc_se_history_release (m->book, told);
        g_free (told);
        return count;
    });
}

/* --- Vouchers --------------------------------------------------------- */

namespace
{

/* What Books::ready() hands out, for Books::enter() to take back. */
template <typename Checked> struct ReadyVoucher final : Books::Ready
{
    explicit ReadyVoucher (Checked from) : checked {std::move (from)} {}
    Checked checked;
};

} // namespace

Result<std::unique_ptr<Books::Ready>>
Company::Impl::ready (const NewVoucher& voucher) const
{
    auto checked {check (voucher)};
    if (!checked)
        return std::unexpected (checked.error ());
    return std::make_unique<ReadyVoucher<Checked>> (std::move (*checked));
}

Transaction*
Company::Impl::enter (const Ready& voucher)
{
    const auto& checked {
        static_cast<const ReadyVoucher<Checked>&> (voucher).checked};
    auto trans {xaccMallocTransaction (book)};
    xaccTransBeginEdit (trans);
    xaccTransSetDateEnteredSecs (trans, gnc_time (nullptr));
    write_lines (trans, checked);
    xaccTransCommitEdit (trans);
    if (!checked.series.empty ())
        gnc_se_trans_set_series (trans, checked.series);
    return trans;
}

Result<Voucher>
Company::create_voucher (const NewVoucher& voucher)
{
    if (m->broken)
        return Impl::reload ();
    auto ready {m->ready (voucher)};
    if (!ready)
        return std::unexpected (ready.error ());
    return m->run ([&] () -> Result<Voucher>
                   { return m->to_voucher (m->enter (**ready)); });
}

Result<Voucher>
Company::voucher (const std::string& id) const
{
    if (m->broken)
        return Impl::reload ();
    auto found {m->find_voucher (id)};
    if (found)
        return m->to_voucher (found);
    if (auto voided {m->find_voided (id)})
        return *voided;
    return m->no_voucher (id);
}

Result<Page<Voucher>>
Company::vouchers (const VoucherQuery& query) const
{
    if (m->broken)
        return Impl::reload ();
    std::optional<GDate> from, to;
    if (!query.from.empty () && !(from = parse_date (query.from)))
        return refuse ("date.invalid", "The date is not a date.", "from");
    if (!query.to.empty () && !(to = parse_date (query.to)))
        return refuse ("date.invalid", "The date is not a date.", "to");
    ::Account* account = nullptr;
    if (!query.account.empty () && !(account = m->find_account (query.account)))
        return refuse ("account.not-found", "There is no such account.",
                       "account");
    /* What is searched for. */
    std::string wanted_text;
    if (!query.text.empty ())
    {
        auto fold {g_utf8_casefold (query.text.c_str (), -1)};
        wanted_text = fold;
        g_free (fold);
    }
    std::string wanted_series;
    int64_t wanted_number = 0;
    if (!query.voucher.empty ())
    {
        /* Letters and digits of a series, then the number; or the number
         * alone. "A 12", "A12", "2024B 7". */
        auto last_digits {query.voucher.find_last_not_of ("0123456789")};
        auto digits {query.voucher.substr (
            last_digits == std::string::npos ? 0 : last_digits + 1)};
        auto series {query.voucher.substr (0, query.voucher.size () -
                                              digits.size ())};
        while (!series.empty () && series.back () == ' ')
            series.pop_back ();
        bool plain {std::all_of (series.begin (), series.end (),
                                 [] (unsigned char c)
                                 { return g_ascii_isalnum (c); })};
        if (digits.empty () || digits.size () > 12 || series.size () > 8 || !plain)
            return refuse ("voucher.number-invalid",
                           "A voucher number is a series and a number, or a "
                           "number.", "voucher");
        wanted_series = series;
        wanted_number = std::stoll (digits);
    }
    std::optional<gnc_numeric> wanted_amount;
    if (!query.amount.empty ())
    {
        wanted_amount = parse_amount (query.amount);
        if (!wanted_amount)
            return refuse ("amount.invalid", "The amount is not a number.",
                           "amount");
        wanted_amount = gnc_numeric_abs (*wanted_amount);
    }
    auto has_text {[&wanted_text] (const char* value)
                   {
                       if (!value || !*value)
                           return false;
                       auto fold {g_utf8_casefold (value, -1)};
                       bool found {std::strstr (fold, wanted_text.c_str ()) !=
                                   nullptr};
                       g_free (fold);
                       return found;
                   }};
    /* Whether that is the number that is searched for. */
    auto is_wanted {[&] (const std::string& series, int64_t number)
                    {
                        return number == wanted_number &&
                            (wanted_series.empty () ||
                             g_ascii_strcasecmp (series.c_str (),
                                                 wanted_series.c_str ()) == 0);
                    }};
    auto matches {[&] (const Transaction* trans)
                  {
                      if (wanted_number > 0 &&
                          !is_wanted (m->series_of (trans),
                                      gnc_se_trans_get_number (trans)))
                          return false;
                      if (wanted_text.empty () && !wanted_amount)
                          return true;
                      bool text_found {wanted_text.empty () ||
                                       has_text (xaccTransGetDescription (trans))};
                      bool amount_found {!wanted_amount};
                      for (auto node = xaccTransGetSplitList (trans); node;
                           node = node->next)
                      {
                          auto split {GNC_SPLIT (node->data)};
                          if (!text_found && has_text (xaccSplitGetMemo (split)))
                              text_found = true;
                          if (!amount_found &&
                              gnc_numeric_equal (
                                  gnc_numeric_abs (xaccSplitGetValue (split)),
                                  *wanted_amount))
                              amount_found = true;
                      }
                      return text_found && amount_found;
                  }};

    Impl::Selection wanted;
    wanted.from = from;
    wanted.to = to;
    wanted.posted = query.posted;
    wanted.series = query.series;
    wanted.account = account;
    wanted.documents = query.documents;
    if (wanted_number > 0 || !wanted_text.empty () || wanted_amount)
        wanted.matches = matches;
    wanted.descending = query.descending;
    wanted.by_entry = query.by_entry;
    wanted.limit = query.whole > 0
                       ? std::numeric_limits<size_t>::max ()
                       : static_cast<size_t> (std::clamp (query.limit, 1, 1000));
    /* The cursor is the place of the last voucher of the page before:
     * its date, its place in the order of entry and its identity. */
    if (!query.after.empty () && query.whole == 0)
    {
        long long posted = 0, sequence = 0;
        char id[GUID_ENCODING_LENGTH + 1] = "";
        if (std::sscanf (query.after.c_str (), "%lld.%lld.%32s", &posted,
                         &sequence, id) != 3)
            return refuse ("cursor.invalid", "The cursor is not one of ours.",
                           "after");
        wanted.after = Impl::VoucherKey {posted, sequence, id};
    }

    auto selected {m->select (wanted)};
    /* The voided ones have no accounts, amounts or documents, and none of
     * them is preliminary. */
    std::vector<std::pair<Impl::VoucherKey, const Voucher*>> voided;
    if (!account && !wanted_amount && !query.documents && query.posted != false)
        for (const auto& one : m->voided ())
        {
            const auto& voucher {one.voucher};
            Impl::VoucherKey key {wanted.by_entry ? 0 : one.when, voucher.sequence,
                                  voucher.id};
            if ((from && g_date_compare (&one.date, &*from) < 0) ||
                (to && g_date_compare (&one.date, &*to) > 0) ||
                (!query.series.empty () && voucher.series != query.series) ||
                (wanted_number > 0 && !is_wanted (voucher.series, voucher.number)) ||
                (!wanted_text.empty () && !has_text (voucher.text.c_str ())) ||
                (wanted.after && (wanted.descending ? key >= *wanted.after
                                                    : key <= *wanted.after)))
                continue;
            voided.emplace_back (std::move (key), &voucher);
        }
    std::sort (voided.begin (), voided.end ());
    if (wanted.descending)
        std::reverse (voided.begin (), voided.end ());

    if (query.whole > 0)
    {
        /* Counted before anything is made of them. */
        size_t lines = voided.size ();
        for (auto trans : selected.items)
        {
            lines += 1 + static_cast<size_t> (xaccTransCountSplits (trans));
            if (lines > query.whole)
                break;
        }
        if (lines > query.whole)
            return too_large ();
    }

    /* The page is what comes first of the two together. */
    Page<Voucher> page;
    page.items.reserve (std::min (wanted.limit,
                                  selected.items.size () + voided.size ()));
    auto trans {selected.items.begin ()};
    auto other {voided.begin ()};
    Impl::VoucherKey last;
    while (page.items.size () < wanted.limit &&
           (trans != selected.items.end () || other != voided.end ()))
    {
        std::optional<Impl::VoucherKey> key;
        if (trans != selected.items.end () && !voided.empty ())
            key = m->key_of (*trans, wanted.by_entry);
        if (trans == selected.items.end () ||
            (other != voided.end () &&
             (wanted.descending ? other->first > *key : other->first < *key)))
        {
            last = other->first;
            page.items.push_back (*other++->second);
            continue;
        }
        if (key)
            last = std::move (*key);
        page.items.push_back (m->to_voucher (*trans++));
    }
    if (voided.empty ())
        page.next = std::move (selected.next);
    else if (trans != selected.items.end () || other != voided.end () ||
             !selected.next.empty ())
        page.next = Impl::cursor_of (last);
    return page;
}

Result<Voucher>
Company::update_voucher (const std::string& id, const NewVoucher& voucher,
                         const std::string& etag)
{
    if (m->broken)
        return Impl::reload ();
    auto found {m->find_voucher (id)};
    if (!found)
        return m->no_voucher (id);
    if (gnc_se_trans_is_locked (found))
        return refuse ("voucher.posted",
                       "A posted voucher cannot be changed. Correct it with a "
                       "correcting entry.");
    if (m->to_voucher (found).etag != etag)
        return refuse ("conflict", "The voucher has been changed by someone "
                                   "else.");
    if (auto kept {m->goes_with_vat_return (found)})
        return std::unexpected (*kept);
    if (auto kept {m->goes_with_invoicing (found)})
        return std::unexpected (*kept);
    auto checked {m->check (voucher)};
    if (!checked)
        return std::unexpected (checked.error ());
    /* A line of a bank statement that is held against it is still what it
     * puts on the bank account. */
    if (auto kept {m->banking->keeps_voucher (id, &voucher)})
        return std::unexpected (*kept);

    return m->run ([&] () -> Result<Voucher> {
        xaccTransBeginEdit (found);
        /* What is written now is what it is. If it still moves VAT, its
         * lines say so; otherwise it is not to be kept out of the report. */
        gnc_se_trans_mark_vat_transfer (found, "");
        std::vector<Split*> old;
        for (auto node = xaccTransGetSplitList (found); node; node = node->next)
            old.push_back (GNC_SPLIT (node->data));
        for (auto split : old)
            xaccSplitDestroy (split);
        m->write_lines (found, *checked);
        xaccTransCommitEdit (found);
        if (!gnc_se_last_rejection ().empty ())
            return refuse ("voucher.refused", gnc_se_last_rejection ());
        auto series {checked->series.empty ()
                         ? gnc_se_book_get_default_series (m->book)
                         : checked->series};
        if (series != m->series_of (found))
            gnc_se_trans_set_series (found, series);
        return m->to_voucher (found);
    });
}

Result<void>
Company::delete_voucher (const std::string& id, const std::string& etag)
{
    if (m->broken)
        return Impl::reload ();
    auto found {m->find_voucher (id)};
    if (!found)
        return m->no_voucher (id);
    if (gnc_se_trans_is_locked (found))
        return refuse ("voucher.posted",
                       "A posted voucher cannot be deleted. Correct it with a "
                       "correcting entry.");
    if (m->to_voucher (found).etag != etag)
        return refuse ("conflict", "The voucher has been changed by someone "
                                   "else.");
    if (auto kept {m->goes_with_vat_return (found)})
        return std::unexpected (*kept);
    if (auto kept {m->goes_with_invoicing (found)})
        return std::unexpected (*kept);
    if (auto kept {m->banking->keeps_voucher (id, nullptr)})
        return std::unexpected (*kept);

    return m->run ([&] () -> Result<void> {
        /* Its documents are in the inbox again. */
        gnc_se_trans_drop_documents (found);
        xaccTransBeginEdit (found);
        xaccTransDestroy (found);
        xaccTransCommitEdit (found);
        return {};
    });
}

/* --- Supporting documents --------------------------------------------- */

const DocumentFiles*
Company::document_files () const
{
    return m->files.get ();
}

Result<Page<Document>>
Company::documents (const DocumentQuery& query) const
{
    if (m->broken)
        return Impl::reload ();
    int64_t after = 0;
    if (!query.after.empty ())
    {
        gchar* end = nullptr;
        after = g_ascii_strtoll (query.after.c_str (), &end, 10);
        if (!end || *end != '\0' || after < 1)
            return refuse ("cursor.invalid", "The cursor is not one of ours.",
                           "after");
    }
    auto folded {[] (const std::string& value)
                 {
                     auto fold {g_utf8_casefold (value.c_str (), -1)};
                     std::string result {fold};
                     g_free (fold);
                     return result;
                 }};
    auto wanted {folded (query.text)};
    const auto& store {gnc_se_book_get_documents (m->book)};
    std::vector<const GncSeDocument*> found;
    for (const auto& [id, document] : store.documents ())
    {
        if (after && (query.descending ? document.number >= after
                                       : document.number <= after))
            continue;
        if (query.inbox && *query.inbox !=
                (store.links_of_document (id).empty () &&
                 !m->invoicing->is_of_bill (id) &&
                 !m->files_of_imports ().contains (id) &&
                 m->banking->statement_of_document (id).empty ()))
            continue;
        if (!wanted.empty () &&
            folded (document.name).find (wanted) == std::string::npos &&
            folded (document.note).find (wanted) == std::string::npos)
            continue;
        found.push_back (&document);
    }
    std::sort (found.begin (), found.end (),
               [&query] (const GncSeDocument* a, const GncSeDocument* b)
               {
                   return query.descending ? a->number > b->number
                                           : a->number < b->number;
               });
    auto limit {static_cast<size_t> (std::clamp (query.limit, 1, 1000))};
    Page<Document> page;
    for (size_t i = 0; i < found.size () && i < limit; ++i)
        page.items.push_back (m->to_document (*found[i]));
    if (found.size () > limit)
        page.next = std::to_string (page.items.back ().number);
    return page;
}

Result<Document>
Company::document (const std::string& id) const
{
    if (m->broken)
        return Impl::reload ();
    auto found {gnc_se_book_get_documents (m->book).document (id)};
    if (!found)
        return refuse ("document.not-found", "There is no such document.");
    return m->to_document (*found);
}

Result<Document>
Company::add_document (const NewDocument& document)
{
    if (m->broken)
        return Impl::reload ();
    if (!m->files)
        return refuse ("documents.unavailable",
                       "The company has no directory for documents.");
    auto name {clean_file_name (document.name)};
    if (name.empty ())
        return refuse ("document.name-missing", "The document needs a name.",
                       "name");
    /* The file was put in place by someone else, and a document with the
     * same file may have been deleted since. Never a row without it. */
    if (m->files->size (document.file.sha256) != document.file.size)
        return refuse ("document.file-missing",
                       "The file of the document is not in place.");
    auto trans {document.voucher.empty () ? nullptr
                                          : m->find_voucher (document.voucher)};
    if (!trans && !document.voucher.empty ())
        return m->no_voucher (document.voucher, "voucher");
    return m->run ([&] () -> Result<Document> {
        GncSeDocument made;
        made.name = name;
        made.kind = document.file.kind;
        made.size = document.file.size;
        made.sha256 = document.file.sha256;
        made.note = clean_note (document.note);
        auto added {gnc_se_document_add (m->book, made)};
        if (!added)
            return Impl::document_refused (GncSeDocumentFault::NAME_MISSING);
        if (trans)
            if (auto fault {gnc_se_document_link (added->id, trans)};
                fault != GncSeDocumentFault::NONE)
                return Impl::document_refused (fault);
        return m->to_document (*added);
    });
}

void
Company::drop_file (const std::string& sha256)
{
    if (m->broken || !m->files)
        return;
    for (const auto& [id, document] : gnc_se_book_get_documents (m->book).documents ())
        if (document.sha256 == sha256)
            return;
    if (!m->is_of_invoicing (sha256))
        m->files->remove (sha256);
}

Result<Document>
Company::update_document (const std::string& id, const DocumentChange& change,
                          const std::string& etag)
{
    auto was {document (id)};
    if (!was)
        return was;
    if (was->etag != etag)
        return refuse ("conflict", "The document has been changed by someone "
                                   "else.");
    auto name {change.name ? clean_file_name (*change.name) : was->name};
    if (name.empty ())
        return refuse ("document.name-missing", "The document needs a name.",
                       "name");
    return m->run ([&] () -> Result<Document> {
        if (auto fault {gnc_se_document_change (
                m->book, id, name, change.note ? clean_note (*change.note) : was->note)};
            fault != GncSeDocumentFault::NONE)
            return Impl::document_refused (fault);
        return document (id);
    });
}

Result<void>
Company::delete_document (const std::string& id, const std::string& etag)
{
    auto was {document (id)};
    if (!was)
        return std::unexpected (was.error ());
    if (was->etag != etag)
        return refuse ("conflict", "The document has been changed by someone "
                                   "else.");
    if (!m->files)
        return refuse ("documents.unavailable",
                       "The company has no directory for documents.");
    if (was->import != 0)
        return refuse ("document.of-import",
                       "The books were moved here with this file, and it is "
                       "kept with them.");
    if (!was->invoice.empty ())
        return Impl::document_of_invoice ();
    if (m->invoicing->is_of_bill (id))
        return refuse ("document.of-supplier-invoice",
                       "The document goes with an invoice from a supplier that has "
                       "not been paid.");
    if (!was->bank_statement.empty ())
        return refuse ("document.of-bank-statement",
                       "The document is the file of a bank statement, and it is "
                       "kept with it.");
    auto done {m->run ([&] () -> Result<void> {
        if (auto fault {gnc_se_document_remove (m->book, id)};
            fault != GncSeDocumentFault::NONE)
            return Impl::document_refused (fault);
        return {};
    })};
    /* The row is gone for certain; now the file, if nothing else has it.
     * One that cannot be removed is told of by the check of the files. */
    if (done && was->same_file.empty () &&
        !m->is_of_invoicing (was->sha256) &&
        !m->files->remove (was->sha256))
        g_warning ("The file of a deleted document could not be removed.");
    return done;
}

Result<Voucher>
Company::link_document (const std::string& id, const std::string& voucher)
{
    return m->on_voucher (id, voucher, [&id] (Transaction* trans)
                          { return gnc_se_document_link (id, trans); });
}

Result<Voucher>
Company::unlink_document (const std::string& id, const std::string& voucher)
{
    if (!m->broken && !m->invoicing->invoice_of_document (id).empty ())
        return Impl::document_of_invoice ();
    return m->on_voucher (id, voucher, [&id] (Transaction* trans)
                          { return gnc_se_document_unlink (id, trans); });
}

Result<Voucher>
Company::strike_document (const std::string& id, const std::string& voucher,
                          const std::string& reason)
{
    if (!m->broken && !m->invoicing->invoice_of_document (id).empty ())
        return Impl::document_of_invoice ();
    return m->on_voucher (id, voucher, [&] (Transaction* trans)
                          { return gnc_se_document_strike (id, trans, reason); });
}

Result<std::vector<DocumentFile>>
Company::document_list () const
{
    if (m->broken)
        return Impl::reload ();
    std::map<std::string, DocumentFile> files;
    for (const auto& [id, document] : gnc_se_book_get_documents (m->book).documents ())
    {
        auto& file {files[document.sha256]};
        file.file = {document.sha256, document.size, document.kind};
        file.documents.push_back (id);
    }
    /* The logotypes of the invoices are there too, on no document. */
    for (const auto& file : m->invoicing->files ())
        files[file.sha256].file = file;
    std::vector<DocumentFile> result;
    for (auto& [sha256, file] : files)
        result.push_back (std::move (file));
    return result;
}

/* --- Invoicing -------------------------------------------------------- */

Invoicing&
Company::invoicing ()
{
    return *m->invoicing;
}

Bank&
Company::bank ()
{
    return *m->banking;
}

/* --- Voucher templates ------------------------------------------------ */

Result<std::vector<VoucherTemplate>>
Company::templates () const
{
    if (m->broken)
        return Impl::reload ();
    std::vector<VoucherTemplate> result;
    for (const auto& stored : gnc_se_book_get_templates (m->book))
        result.push_back (m->to_template (stored));
    std::sort (result.begin (), result.end (),
               [] (const VoucherTemplate& a, const VoucherTemplate& b)
               {
                   auto fa {folded (a.name)};
                   auto fb {folded (b.name)};
                   return std::tie (fa, a.id) < std::tie (fb, b.id);
               });
    return result;
}

Result<VoucherTemplate>
Company::voucher_template (const std::string& id) const
{
    if (m->broken)
        return Impl::reload ();
    auto stored {gnc_se_book_get_template (m->book, id)};
    if (!stored)
        return refuse ("template.not-found", "There is no such template.");
    return m->to_template (*stored);
}

Result<VoucherTemplate>
Company::create_template (const NewVoucherTemplate& made)
{
    if (m->broken)
        return Impl::reload ();
    auto checked {m->check (made, "")};
    if (!checked)
        return std::unexpected (checked.error ());

    return m->run ([&] () -> Result<VoucherTemplate> {
        auto id {gnc_se_book_set_template (m->book, "", checked->name,
                                           encode_template (*checked))};
        auto stored {gnc_se_book_get_template (m->book, id)};
        if (!stored)
            return refuse ("template.refused",
                           "The template could not be kept.");
        return m->to_template (*stored);
    });
}

Result<VoucherTemplate>
Company::update_template (const std::string& id, const NewVoucherTemplate& made,
                          const std::string& etag)
{
    if (m->broken)
        return Impl::reload ();
    auto old {gnc_se_book_get_template (m->book, id)};
    if (!old)
        return refuse ("template.not-found", "There is no such template.");
    if (m->to_template (*old).etag != etag)
        return refuse ("conflict", "The template has been changed by someone "
                                   "else.");
    auto checked {m->check (made, id)};
    if (!checked)
        return std::unexpected (checked.error ());

    return m->run ([&] () -> Result<VoucherTemplate> {
        auto kept {gnc_se_book_set_template (m->book, id, checked->name,
                                             encode_template (*checked))};
        auto stored {gnc_se_book_get_template (m->book, kept)};
        if (!stored)
            return refuse ("template.refused",
                           "The template could not be kept.");
        return m->to_template (*stored);
    });
}

Result<void>
Company::delete_template (const std::string& id, const std::string& etag)
{
    if (m->broken)
        return Impl::reload ();
    auto old {gnc_se_book_get_template (m->book, id)};
    if (!old)
        return refuse ("template.not-found", "There is no such template.");
    if (m->to_template (*old).etag != etag)
        return refuse ("conflict", "The template has been changed by someone "
                                   "else.");

    return m->run ([&] () -> Result<void> {
        if (!gnc_se_book_remove_template (m->book, id))
            return refuse ("template.not-found", "There is no such template.");
        return {};
    });
}

/* --- Posting, correcting, fiscal years -------------------------------- */

Result<LockPlan>
Company::plan_lock (const std::string& date) const
{
    if (m->broken)
        return Impl::reload ();
    auto through {parse_date (date)};
    if (!through)
        return refuse ("date.invalid", "The date is not a date.", "date");
    auto plan {gnc_se_plan_lock (m->book, *through)};
    if (!plan.ok)
        return refuse ("lock.refused", plan.error);
    LockPlan result {date, plan.total, {}, m->invoicing->cash_closings_due (date), ""};
    Digest digest;
    digest.add (date);
    auto lock_date {gnc_se_book_get_lock_date (m->book)};
    digest.add (lock_date ? format_date (*lock_date) : "");
    for (const auto& group : plan.groups)
    {
        result.groups.push_back (
            {group.series, group.period, group.count, group.first_number});
        digest.add (group.series);
        digest.add (group.period);
        digest.add (std::to_string (group.count));
        digest.add (std::to_string (group.first_number));
    }
    result.etag = digest.etag ();
    return result;
}

Result<LockOutcome>
Company::lock_through (const std::string& date, const std::string& plan_etag)
{
    if (m->broken)
        return Impl::reload ();
    /* Whatever would stop the lock is found before anything is changed,
     * and so is a plan that is no longer the one that was looked at. */
    auto plan {plan_lock (date)};
    if (!plan)
        return std::unexpected (plan.error ());
    if (plan->etag != plan_etag)
        return refuse ("conflict", "What the lock would post has changed "
                                   "since the plan was made.");
    auto through {parse_date (date)};

    return m->run ([&] () -> Result<LockOutcome> {
        auto result {gnc_se_lock_through (m->book, *through, m->actor)};
        if (!result.ok)
            return refuse ("lock.refused", result.error);
        return LockOutcome {date, result.locked};
    });
}

Result<Overdue>
Company::overdue () const
{
    if (m->broken)
        return Impl::reload ();
    GDate today;
    gnc_gdate_set_today (&today);
    auto found {gnc_se_overdue (m->book, today)};
    return Overdue {found.cash, found.other,
                    found.oldest ? format_date (*found.oldest) : ""};
}

Result<Correction>
Company::correct (const std::string& id, const CorrectionRequest& request)
{
    if (m->broken)
        return Impl::reload ();
    auto found {m->find_voucher (id)};
    if (!found)
        return m->no_voucher (id);
    auto date {parse_date (request.date)};
    if (!date)
        return refuse ("date.invalid", "The date is not a date.", "date");
    if (!gnc_se_trans_is_locked (found))
        return refuse ("voucher.not-posted",
                       "Only a posted voucher is corrected with a correcting "
                       "entry.");
    if (gnc_se_trans_get_correction (found))
        return refuse ("voucher.already-corrected",
                       "The voucher already has a correcting entry.");
    if (auto kept {m->goes_with_invoicing (found)})
        return std::unexpected (*kept);
    if (gnc_se_date_is_locked (m->book, *date))
        return refuse ("voucher.date-locked",
                       "The date is in a period that is posted.", "date");
    auto vat_period {request.vat_period
                         ? *request.vat_period
                         : gnc_se_trans_get_vat_period (found)};
    if (auto wrong {m->wrong_vat_period (vat_period)})
        return std::unexpected (*wrong);

    return m->run ([&] () -> Result<Correction> {
        auto made {gnc_se_correct (found, *date, m->actor, request.reason,
                                   request.with_replacement)};
        if (!made.ok)
            return refuse ("correction.refused", made.error);
        /* What is to be put right rests on the same documents. */
        if (made.replacement)
            gnc_se_trans_share_documents (found, made.replacement);
        for (auto trans : {made.correction, made.replacement})
            if (trans && !vat_period.empty ())
                gnc_se_trans_set_vat_period (trans, vat_period);
        Correction result {m->to_voucher (made.correction), std::nullopt};
        if (made.replacement)
            result.replacement = m->to_voucher (made.replacement);
        return result;
    });
}

Result<std::vector<FiscalYear>>
Company::fiscal_years () const
{
    if (m->broken)
        return Impl::reload ();
    std::vector<FiscalYear> result;
    for (const auto& year : gnc_se_book_get_fiscal_years (m->book))
        result.push_back (m->to_year (year));
    return result;
}

Result<FiscalYear>
Company::define_fiscal_year (const std::string& start, const std::string& end)
{
    if (m->broken)
        return Impl::reload ();
    auto first {parse_date (start)};
    auto last {parse_date (end)};
    if (!first)
        return refuse ("date.invalid", "The date is not a date.", "start");
    if (!last)
        return refuse ("date.invalid", "The date is not a date.", "end");

    return m->run ([&] () -> Result<FiscalYear> {
        auto defined {gnc_se_book_define_fiscal_year (m->book, *first, *last)};
        if (!defined.ok)
            return refuse ("fiscal-year.refused", defined.error);
        return m->to_year (gnc_se_book_get_fiscal_year (m->book, *first));
    });
}

Result<LockOutcome>
Company::close_fiscal_year (const std::string& date)
{
    if (m->broken)
        return Impl::reload ();
    auto within {parse_date (date)};
    if (!within)
        return refuse ("date.invalid", "The date is not a date.", "date");

    return m->run ([&] () -> Result<LockOutcome> {
        auto result {gnc_se_close_fiscal_year (m->book, *within, m->actor)};
        if (!result.ok)
            return refuse ("fiscal-year.refused", result.error);
        auto year {gnc_se_book_get_fiscal_year (m->book, *within)};
        return LockOutcome {format_date (year.end), result.locked};
    });
}

Result<Voucher>
Company::result_voucher (const std::string& date,
                         const std::string& result_account,
                         const std::string& equity_account,
                         const std::string& text)
{
    if (m->broken)
        return Impl::reload ();
    auto within {parse_date (date)};
    if (!within)
        return refuse ("date.invalid", "The date is not a date.", "date");
    auto result {m->find_account (result_account)};
    auto equity {m->find_account (equity_account)};
    if (!result || !is_result_type (xaccAccountGetType (result)))
        return refuse ("result.account-invalid",
                       "The result is entered on an income or expense account.",
                       "result_account");
    if (!equity || xaccAccountGetType (equity) != ACCT_TYPE_EQUITY)
        return refuse ("result.account-invalid",
                       "The result is carried to an equity account.",
                       "equity_account");

    auto year {gnc_se_book_get_fiscal_year (m->book, *within)};
    auto from {gnc_time64_get_day_start_gdate (&year.start)};
    auto to {gnc_time64_get_day_end_gdate (&year.end)};
    /* Income is credit and expenses debit, so the sum of all income and
     * expense accounts is the loss; its negation is the profit. */
    auto sum {gnc_numeric_zero ()};
    for (auto trans : m->all_vouchers ())
    {
        auto posted {xaccTransRetDatePosted (trans)};
        if (posted < from || posted > to)
            continue;
        for (auto node = xaccTransGetSplitList (trans); node; node = node->next)
        {
            auto split {GNC_SPLIT (node->data)};
            if (is_result_type (xaccAccountGetType (xaccSplitGetAccount (split))))
                sum = gnc_numeric_add_fixed (sum, xaccSplitGetValue (split));
        }
    }
    if (gnc_numeric_zero_p (sum))
        return refuse ("result.nothing-to-enter",
                       "The year's income and expenses already sum to zero.");

    NewVoucher voucher {format_date (year.end), text, "",
                        {{result_account, m->amount (gnc_numeric_neg (sum)), "",
                          "", "", ""},
                         {equity_account, m->amount (sum), "", "", "", ""}}};
    auto checked {m->check (voucher)};
    if (!checked)
        return std::unexpected (checked.error ());
    return m->run ([&] () -> Result<Voucher> {
        auto trans {xaccMallocTransaction (m->book)};
        xaccTransBeginEdit (trans);
        xaccTransSetDateEnteredSecs (trans, gnc_time (nullptr));
        m->write_lines (trans, *checked);
        /* The result report leaves this voucher out: with it, the income
         * and the expenses of a year would always come to nothing. */
        gnc_se_trans_mark_result_transfer (trans);
        xaccTransCommitEdit (trans);
        return m->to_voucher (trans);
    });
}

/* --- History and checks ----------------------------------------------- */

Result<Page<Event>>
Company::history (int limit, const std::string& after, bool descending) const
{
    if (m->broken)
        return Impl::reload ();
    gint64 from = 0;
    if (!after.empty ())
    {
        gchar* end = nullptr;
        from = g_ascii_strtoll (after.c_str (), &end, 10);
        if (!end || *end != '\0' || from < 0)
            return refuse ("cursor.invalid", "The cursor is not one of ours.",
                           "after");
    }
    auto count {static_cast<size_t> (std::clamp (limit, 1, 1000))};
    Page<Event> page;
    /* False when the page is full and there is more. */
    auto take = [&] (const GncSeEvent& event)
    {
        if (page.items.size () == count)
        {
            page.next = std::to_string (page.items.back ().number);
            return false;
        }
        page.items.push_back ({event.number, event.time, event.type,
                               event.signature, event.text});
        return true;
    };
    auto events {gnc_se_book_get_history (m->book)};
    if (descending)
    {
        for (auto event = events.rbegin (); event != events.rend (); ++event)
            if ((after.empty () || event->number < from) && !take (*event))
                break;
    }
    else
    {
        for (const auto& event : events)
            if (event.number > from && !take (event))
                break;
    }
    return page;
}

Result<std::vector<Issue>>
Company::verify ()
{
    /* What is found goes into the history, so this is a command. */
    return m->run ([&] () -> Result<std::vector<Issue>> {
        auto found {gnc_se_verify (m->book)};
        const auto& documents {gnc_se_book_get_documents (m->book)};
        std::map<int64_t, std::string> by_number;
        for (const auto& [id, document] : documents.documents ())
            by_number[document.number] = id;
        /* That the files are there and as long as they were. What is in
         * them is read through by others (document_list()). */
        if (m->files)
            for (const auto& [number, id] : by_number)
            {
                auto document {documents.document (id)};
                auto size {m->files->size (document->sha256)};
                if (size != document->size)
                    found.push_back ({size < 0
                                          ? GncSeIssueType::DOCUMENT_FILE_MISSING
                                          : GncSeIssueType::DOCUMENT_FILE_CHANGED,
                                      "", "", number, 0, *guid_null ()});
            }
        m->check_returns (found);
        gnc_se_history_record_issues (m->book, found);
        std::vector<Issue> result;
        for (const auto& issue : found)
        {
            bool about_document {
                issue.type == GncSeIssueType::DOCUMENT_CHANGED ||
                issue.type == GncSeIssueType::DOCUMENT_FILE_MISSING ||
                issue.type == GncSeIssueType::DOCUMENT_FILE_CHANGED};
            result.push_back ({issue_code (issue.type), issue.series,
                               issue.period, issue.number, id_of (&issue.guid),
                               about_document ? by_number[issue.number] : ""});
        }
        return result;
    });
}

/* --- Reports ---------------------------------------------------------- */

Result<TrialBalance>
Company::trial_balance (const std::string& from, const std::string& to,
                        bool posted_only) const
{
    if (m->broken)
        return Impl::reload ();
    auto period {m->period (from, to)};
    if (!period)
        return std::unexpected (period.error ());

    TrialBalance result {from, to, text (gnc_commodity_get_mnemonic (m->currency)),
                         {}, "", ""};
    auto total_debit {gnc_numeric_zero ()};
    auto total_credit {gnc_numeric_zero ()};
    bool filed {m->registers_ready ()};
    auto list {gnc_account_get_descendants_sorted (m->root ())};
    for (auto node = list; node; node = node->next)
    {
        auto account {static_cast<::Account*> (node->data)};
        auto sums {m->account_sums (account, period->start, period->end,
                                    period->year_start, posted_only, filed)};
        if (!sums.any)
            continue;
        total_debit = gnc_numeric_add_fixed (total_debit, sums.debit);
        total_credit = gnc_numeric_add_fixed (total_credit, sums.credit);
        result.rows.push_back (
            {id_of (xaccAccountGetGUID (account)),
             text (xaccAccountGetCode (account)), Impl::name_on (account, to),
             type_name (xaccAccountGetType (account)), m->amount (sums.opening),
             m->amount (sums.debit), m->amount (sums.credit),
             m->amount (sums.closing ())});
    }
    g_list_free (list);
    result.debit = m->amount (total_debit);
    result.credit = m->amount (total_credit);
    return result;
}

namespace
{

/* A cursor that is a number of lines: how many have been given. */
std::optional<size_t>
parse_count (const std::string& cursor)
{
    if (cursor.empty ())
        return 0;
    gchar* end = nullptr;
    auto given {g_ascii_strtoll (cursor.c_str (), &end, 10)};
    if (!end || *end != '\0' || given < 0)
        return std::nullopt;
    return static_cast<size_t> (given);
}

} // namespace

Result<Ledger>
Company::ledger (const LedgerQuery& query) const
{
    if (m->broken)
        return Impl::reload ();
    /* The cursor is how many lines of the period have been given. */
    auto skip {query.whole > 0 ? std::optional<size_t> {0}
                               : parse_count (query.after)};
    if (!skip)
        return refuse ("cursor.invalid", "The cursor is not one of ours.",
                       "after");
    auto limit {query.whole > 0
                    ? query.whole
                    : static_cast<size_t> (std::clamp (query.limit, 1, 5000))};
    auto found {m->find_account (query.account)};
    if (!found)
        return refuse ("account.not-found", "There is no such account.",
                       "account");
    auto period {m->period (query.from, query.to)};
    if (!period)
        return std::unexpected (period.error ());
    auto sums {m->account_ledger (found, period->start, period->end,
                                  period->year_start, query.posted_only, true)};

    if (query.whole > 0 && sums.period.size () > query.whole)
        return too_large ();

    Ledger result {m->to_account (found), query.from, query.to,
                   m->amount (sums.opening), m->amount (sums.closing ()), {}, "",
                   m->amount (sums.debit), m->amount (sums.credit)};
    result.account.name = Impl::name_on (found, query.to);
    auto balance {sums.opening};
    for (size_t place = 0; place < sums.period.size (); ++place)
    {
        auto split {sums.period[place]};
        balance = gnc_numeric_add_fixed (balance, xaccSplitGetValue (split));
        if (place >= *skip && place < *skip + limit)
            result.lines.push_back (m->ledger_line (found, split, balance));
    }
    if (*skip + limit < sums.period.size ())
        result.next = std::to_string (*skip + limit);
    return result;
}

Result<GeneralLedger>
Company::general_ledger (const GeneralLedgerQuery& query) const
{
    if (m->broken)
        return Impl::reload ();
    /* The cursor is the place of the account in the chart and how many of
     * its lines have been given: "12.500". */
    size_t first_account = 0, skip = 0;
    if (!query.after.empty () && query.whole == 0)
    {
        auto dot {query.after.find ('.')};
        auto account {parse_count (query.after.substr (0, dot))};
        auto lines {dot == std::string::npos
                    ? std::nullopt
                    : parse_count (query.after.substr (dot + 1))};
        if (dot == 0 || !account || !lines)
            return refuse ("cursor.invalid", "The cursor is not one of ours.",
                           "after");
        first_account = *account;
        skip = *lines;
    }
    auto limit {query.whole > 0
                    ? std::numeric_limits<size_t>::max ()
                    : static_cast<size_t> (std::clamp (query.limit, 1, 5000))};
    auto period {m->period (query.from, query.to)};
    if (!period)
        return std::unexpected (period.error ());

    GeneralLedger result {query.from, query.to,
                          text (gnc_commodity_get_mnemonic (m->currency)), {}, ""};
    std::vector<::Account*> chart;
    auto list {gnc_account_get_descendants_sorted (m->root ())};
    for (auto node = list; node; node = node->next)
        chart.push_back (static_cast<::Account*> (node->data));
    g_list_free (list);

    size_t room {limit};
    size_t counted = 0;
    for (size_t index = first_account; index < chart.size (); ++index)
    {
        auto account {chart[index]};
        auto sums {m->account_ledger (account, period->start, period->end,
                                      period->year_start, query.posted_only,
                                      true)};
        auto from_line {index == first_account ? skip : 0};
        if (!sums.any || (from_line > 0 && from_line >= sums.period.size ()))
            continue;
        /* The whole of it is given or nothing: counted before the lines
         * of the account are made. */
        counted += sums.period.size () + 1;
        if (query.whole > 0 && counted > query.whole)
            return too_large ();
        if (room == 0)
        {
            result.next = std::to_string (index) + ".0";
            break;
        }
        LedgerSection section {m->to_account (account), m->amount (sums.opening),
                               m->amount (sums.debit), m->amount (sums.credit),
                               m->amount (sums.closing ()), {}, from_line > 0,
                               false};
        section.account.name = Impl::name_on (account, query.to);
        auto balance {sums.opening};
        size_t given = 0;
        for (size_t place = 0; place < sums.period.size (); ++place)
        {
            auto split {sums.period[place]};
            balance = gnc_numeric_add_fixed (balance, xaccSplitGetValue (split));
            if (place < from_line)
                continue;
            if (given == room)
            {
                section.more = true;
                result.next = std::to_string (index) + "." + std::to_string (place);
                break;
            }
            section.lines.push_back (m->ledger_line (account, split, balance));
            ++given;
        }
        /* An account without entries in the period takes the room of one
         * line: its balance is a line in the book too. */
        room -= std::min (room, std::max<size_t> (given, 1));
        result.accounts.push_back (std::move (section));
        if (!result.next.empty ())
            break;
    }
    return result;
}

Result<Report>
Company::balance_report (const ReportLayout& layout, const ReportQuery& query) const
{
    if (m->broken)
        return Impl::reload ();
    return m->report (true, layout, query);
}

Result<Report>
Company::result_report (const ReportLayout& layout, const ReportQuery& query) const
{
    if (m->broken)
        return Impl::reload ();
    return m->report (false, layout, query);
}

/* --- The rows of a tax form ------------------------------------------- */

Result<TaxFormStatement>
Company::tax_form_statement (std::span<const sru::Form> forms,
                             const std::string& year) const
{
    if (m->broken)
        return Impl::reload ();
    for (const auto& one : gnc_se_book_get_fiscal_years (m->book))
        if (one.key == year)
            return m->tax_form_statement (forms, one);
    return refuse ("fiscal-year.not-found",
                   "The company has no such fiscal year.");
}

Result<TaxFormYears>
Company::tax_form_years (std::span<const sru::Form> forms) const
{
    if (m->broken)
        return Impl::reload ();
    TaxFormYears result;
    result.legal_form = gnc_se_book_get_setting (m->book, "legal-form");
    result.suggested_legal_form = sru::suggested_legal_form (
        gnc_se_book_get_setting (m->book, "organisation-number"),
        gnc_se_book_get_setting (m->book, "chart-template"));
    auto form {std::string {sru::form_of_legal_form (result.legal_form)}};
    auto filings {m->tax_form_filings ()};
    for (const auto& one : gnc_se_book_get_fiscal_years (m->book))
    {
        auto year {m->to_year (one)};
        TaxFormYear told {year.key, year.start, year.end, year.closed, form,
                          sru::period_of (Impl::vat_date (one.end)), "none", 0,
                          {}};
        bool filed {false};
        for (const auto& filing : filings)
            if (filing.year == year.key)
            {
                ++told.filings;
                told.filed_at = filing.made_at;
                filed = true;
            }
        if (!form.empty ())
            /* Whether the books still say what was filed takes the rows. */
            told.state = filed ? m->tax_form_statement (forms, one).state
                               : "open";
        result.items.push_back (std::move (told));
    }
    std::reverse (result.items.begin (), result.items.end ());
    return result;
}

Result<TaxFormSuggestions>
Company::tax_form_suggestions (const sru::Table& table) const
{
    if (m->broken)
        return Impl::reload ();
    auto language {gnc_se_book_get_setting (m->book, "language")};
    TaxFormSuggestions result;
    result.form = table.form;
    result.table = table.id;
    Digest digest;
    digest.add (table.id);
    auto list {gnc_account_get_descendants_sorted (m->root ())};
    for (auto node = list; node; node = node->next)
    {
        auto account {static_cast<::Account*> (node->data)};
        auto number {text (xaccAccountGetCode (account))};
        auto suggested {table.code_of (number)};
        if (suggested.empty ())
            continue;
        auto current {gnc_se_account_get_reporting_code (account)};
        if (current == suggested)
            continue;
        auto review {table.to_review (number)};
        result.items.push_back (
            {id_of (xaccAccountGetGUID (account)), number,
             text (xaccAccountGetName (account)), current,
             std::string {suggested},
             !review ? std::string {}
                     : language == "en" ? review->why_en : review->why_sv});
        const auto& item {result.items.back ()};
        for (const auto& field : {item.account, item.number, item.name,
                                  item.current, item.suggested})
            digest.add (field);
    }
    g_list_free (list);
    result.etag = digest.etag ();
    return result;
}

Result<int>
Company::accept_tax_form_codes (const sru::Table& table,
                                const std::vector<std::string>& accounts,
                                const std::string& etag)
{
    auto suggested {tax_form_suggestions (table)};
    if (!suggested)
        return std::unexpected (suggested.error ());
    if (suggested->etag != etag)
        return refuse ("conflict", "The accounts have been changed since the "
                                   "suggestions were made.");
    if (accounts.empty ())
        return refuse ("sru.nothing-chosen", "No account was chosen.",
                       "accounts");
    std::vector<TaxFormSuggestion> chosen;
    for (const auto& item : suggested->items)
        if (std::find (accounts.begin (), accounts.end (), item.account) !=
            accounts.end ())
            chosen.push_back (item);
    /* Every account that was named is among them, and once. */
    std::set<std::string> named (accounts.begin (), accounts.end ());
    if (named.size () != chosen.size () || named.size () != accounts.size ())
        return refuse ("account.not-found",
                       "There is no suggestion for one of the accounts.",
                       "accounts");

    return m->run ([&] () -> Result<int> {
        gnc_se_history_hold (m->book);
        std::string list;
        for (const auto& item : chosen)
        {
            gnc_se_account_set_reporting_code (m->find_account (item.account),
                                               item.suggested);
            list += (list.empty () ? "" : ", ") + item.number + " " +
                (item.current.empty () ? "" : item.current + "\u2192") +
                item.suggested;
        }
        auto count {static_cast<int> (chosen.size ())};
        /* Translators: how many accounts, the name of the list that the
         * codes are from, and each account with its code: "1930 7281". */
        auto told {g_strdup_printf (
            _("%d accounts were given reporting codes from the list %s: %s."),
            count, table.id.c_str (), list.c_str ())};
        gnc_se_history_release (m->book, told);
        g_free (told);
        return count;
    });
}

Result<TaxFormFiling>
Company::file_tax_form (std::span<const sru::Form> forms,
                        const std::string& year, const std::string& etag,
                        const std::string& program)
{
    if (m->broken)
        return Impl::reload ();
    std::optional<GncSeFiscalYear> found;
    for (const auto& one : gnc_se_book_get_fiscal_years (m->book))
        if (one.key == year)
            found = one;
    if (!found)
        return refuse ("fiscal-year.not-found",
                       "The company has no such fiscal year.");
    auto rows {m->tax_form_statement (forms, *found)};
    if (rows.etag != etag)
        return refuse ("conflict", "The rows have changed since they were "
                                   "looked at.");
    for (const auto& finding : rows.findings)
        if (finding.stops)
            return refuse ("sru.stopped", finding.id + ": " + finding.text);
    if (rows.state == "filed")
        return refuse ("sru.unchanged", "The files that were last made of the "
                                        "year say what the books say.");
    /* Nothing stopped, so the form and the number are there. */
    auto form {sru::form_for (forms, rows.form, rows.period)};
    auto sender {m->tax_form_sender ()};
    auto moment {Impl::tax_form_moment (gnc_time (nullptr))};
    std::vector<std::pair<std::string, int64_t>> amounts;
    KeptTaxFormFiling kept;
    kept.rows = Impl::filed_rows (rows);
    for (const auto& row : kept.rows)
        amounts.emplace_back (row.code, row.amount);
    auto info {sru::info_file (sender, moment, program)};
    auto blocks {sru::forms_file (*form, rows.period, sender.identity,
                                  sender.name, Impl::vat_date (found->start),
                                  Impl::vat_date (found->end), amounts,
                                  moment)};
    kept.year = rows.year;
    kept.start = rows.start;
    kept.end = rows.end;
    kept.form = rows.form;
    kept.period = rows.period;
    kept.fields_of = rows.fields_of;
    kept.result = rows.result;
    kept.info = Impl::to_base64 (info);
    kept.info_sha256 = Impl::checksum (info);
    kept.forms = Impl::to_base64 (blocks);
    kept.forms_sha256 = Impl::checksum (blocks);

    return m->run ([&] () -> Result<TaxFormFiling> {
        GncSeRecord record;
        record.kind = Impl::tax_form_filing_kind;
        record.number = gnc_se_record_next_number (m->book,
                                                   Impl::tax_form_filing_kind);
        record.body = to_kept (kept);
        /* Translators: the number of the filing, the name of a tax form
         * with its period ("INK2R 2026P4"), the first and the last day of
         * a fiscal year, and the checksum of a file. The checksum of what
         * is kept follows. */
        auto event {g_strdup_printf (
            _("Files for the tax return, number %s: the rows of %s %s for the "
              "fiscal year %s to %s. SHA-256 of BLANKETTER.SRU: %s."),
            std::to_string (record.number).c_str (), kept.form.c_str (),
            kept.period.c_str (), kept.start.c_str (), kept.end.c_str (),
            kept.forms_sha256.c_str ())};
        auto id {gnc_se_record_seal (m->book, record, nullptr, event)};
        g_free (event);
        auto made {id.empty () ? nullptr
                               : gnc_se_book_get_records (m->book).record (id)};
        if (!made)
        {
            /* Cannot be: nothing in it is the caller's. */
            m->broken = true;
            return refuse ("storage.failed", "The files could not be kept.");
        }
        return Impl::told_filing (*made, kept);
    });
}

Result<TaxFormFiling>
Company::tax_form_filing (int64_t number) const
{
    if (m->broken)
        return Impl::reload ();
    auto found {m->kept_tax_form_filing (number)};
    if (!found)
        return refuse ("sru-filing.not-found", "There is no such filing.");
    return Impl::told_filing (*found->first, found->second);
}

Result<TaxFormFileContent>
Company::tax_form_file (int64_t number, const std::string& name) const
{
    if (m->broken)
        return Impl::reload ();
    auto found {m->kept_tax_form_filing (number)};
    if (!found)
        return refuse ("sru-filing.not-found", "There is no such filing.");
    if (name == "INFO.SRU")
        return TaxFormFileContent {name, Impl::from_base64 (found->second.info)};
    if (name == "BLANKETTER.SRU")
        return TaxFormFileContent {name, Impl::from_base64 (found->second.forms)};
    return refuse ("sru-file.not-found",
                   "The files are INFO.SRU and BLANKETTER.SRU.");
}

/* --- System documentation (design 25) --------------------------------- */

namespace
{

const char* const system_documentation_kind {"system-documentation"};
const char* const system_documentation_notes_kind {"system-documentation-notes"};

SystemDocumentationVersion
told_version (const GncSeRecord& record, const KeptSystemDocumentation& kept)
{
    SystemDocumentationVersion told;
    told.number = record.number;
    told.kept_at = {record.made};
    told.kept_by = record.made_by;
    told.reason = kept.reason;
    told.fingerprint = kept.fingerprint;
    told.rules = kept.rules;
    told.program = kept.program;
    told.size = static_cast<int64_t> (kept.content.size ());
    return told;
}

/* The versions with what they hold, in the order of their numbers; one
 * that is not as we wrote it is left out, and the check of the books says
 * that it has been changed. */
std::vector<std::pair<const GncSeRecord*, KeptSystemDocumentation>>
kept_system_documentation (const QofBook* book)
{
    std::vector<std::pair<const GncSeRecord*, KeptSystemDocumentation>> all;
    for (auto record :
         gnc_se_book_get_records (book).of_kind (system_documentation_kind))
        if (record->sealed)
            if (auto kept {from_kept<KeptSystemDocumentation> (record->body)})
                all.emplace_back (record, std::move (*kept));
    std::sort (all.begin (), all.end (), [] (const auto& a, const auto& b)
               { return a.first->number < b.first->number; });
    return all;
}

/* The record of the company's own words, if there is one. */
const GncSeRecord*
notes_record (const QofBook* book)
{
    for (auto record :
         gnc_se_book_get_records (book).of_kind (system_documentation_notes_kind))
        if (!record->sealed)
            return record;
    return nullptr;
}

SystemDocumentationNotes
notes_of (const QofBook* book)
{
    SystemDocumentationNotes notes;
    if (auto record {notes_record (book)})
        if (auto kept {from_kept<SystemDocumentationNotes> (record->body)})
            notes = std::move (*kept);
    Digest digest;
    digest.add (notes.bookkeeping);
    digest.add (notes.archive);
    digest.add (notes.other_systems);
    digest.add (notes.other);
    notes.etag = digest.etag ();
    return notes;
}

bool
is_fingerprint (const std::string& text)
{
    return text.size () == 64 &&
        std::all_of (text.begin (), text.end (), [] (unsigned char c)
                     { return g_ascii_isdigit (c) || (c >= 'a' && c <= 'f'); });
}

} // namespace

Result<std::vector<SystemDocumentationVersion>>
Company::system_documentation_versions () const
{
    if (m->broken)
        return Impl::reload ();
    std::vector<SystemDocumentationVersion> told;
    for (const auto& [record, kept] : kept_system_documentation (m->book))
        told.push_back (told_version (*record, kept));
    return told;
}

Result<SystemDocumentationKept>
Company::system_documentation_version (int64_t number) const
{
    if (m->broken)
        return Impl::reload ();
    for (auto& [record, kept] : kept_system_documentation (m->book))
        if (record->number == number)
            return SystemDocumentationKept {told_version (*record, kept),
                                            std::move (kept.content)};
    return refuse ("system-documentation.not-found",
                   "There is no such version of the system documentation.");
}

Result<SystemDocumentationVersion>
Company::keep_system_documentation (const NewSystemDocumentation& document)
{
    if (m->broken)
        return Impl::reload ();
    if (document.content.empty () || !is_fingerprint (document.fingerprint) ||
        document.rules.empty () || document.rules.size () > 40 ||
        document.program.empty () || document.program.size () > 80)
        return refuse ("request.invalid", "That is no system documentation.");
    if (document.reason != "request" && document.reason != "posting" &&
        document.reason != "year-closed")
        return refuse ("request.invalid", "A version is kept on request, when "
                                          "vouchers are posted or when a fiscal "
                                          "year is closed.", "reason");
    if (document.content.size () > largest_system_documentation)
        return refuse ("system-documentation.too-large",
                       "The system documentation is too large to be kept.");
    auto before {kept_system_documentation (m->book)};
    if (!before.empty () && before.back ().second.fingerprint == document.fingerprint)
        return refuse ("system-documentation.unchanged",
                       "The system documentation says what the last version "
                       "that was kept says.");

    KeptSystemDocumentation kept {document.fingerprint, document.rules,
                                  document.program, document.reason,
                                  document.content};
    return m->run ([&] () -> Result<SystemDocumentationVersion> {
        GncSeRecord record;
        record.kind = system_documentation_kind;
        record.number = gnc_se_record_next_number (m->book, system_documentation_kind);
        record.body = to_kept (kept);
        /* Translators: the number of a version, the name and version of the
         * program ("GnuCash SE 5.90"), the stamp of its rules of processing
         * (twelve characters), and a checksum. The checksum of what is kept
         * follows. */
        auto wording {
            kept.reason == "posting"
                ? _("System documentation, version %s, kept when vouchers "
                    "were posted: %s, rules of processing %s. SHA-256 of what "
                    "it says: %s.")
                : kept.reason == "year-closed"
                    ? _("System documentation, version %s, kept when a fiscal "
                        "year was closed: %s, rules of processing %s. SHA-256 "
                        "of what it says: %s.")
                    : _("System documentation, version %s, kept on request: %s, "
                        "rules of processing %s. SHA-256 of what it says: %s.")};
        auto event {g_strdup_printf (wording,
                                     std::to_string (record.number).c_str (),
                                     kept.program.c_str (), kept.rules.c_str (),
                                     kept.fingerprint.c_str ())};
        auto id {gnc_se_record_seal (m->book, record, nullptr, event)};
        g_free (event);
        auto made {id.empty () ? nullptr
                               : gnc_se_book_get_records (m->book).record (id)};
        if (!made)
        {
            /* Cannot be: nothing in it is the caller's. */
            m->broken = true;
            return refuse ("storage.failed",
                           "The system documentation could not be kept.");
        }
        return told_version (*made, kept);
    });
}

Result<SystemDocumentationNotes>
Company::system_documentation_notes () const
{
    if (m->broken)
        return Impl::reload ();
    return notes_of (m->book);
}

Result<SystemDocumentationNotes>
Company::set_system_documentation_notes (const SystemDocumentationNotes& notes,
                                         const std::string& etag)
{
    if (m->broken)
        return Impl::reload ();
    auto before {notes_of (m->book)};
    if (before.etag != etag)
        return refuse ("conflict", "The company's own words in the system "
                                   "documentation have been changed by someone "
                                   "else.");
    std::string changed;
    for (auto [name, member] :
         {std::pair {"bookkeeping", &SystemDocumentationNotes::bookkeeping},
          std::pair {"archive", &SystemDocumentationNotes::archive},
          std::pair {"other_systems", &SystemDocumentationNotes::other_systems},
          std::pair {"other", &SystemDocumentationNotes::other}})
    {
        const auto& text {notes.*member};
        /* Text, and then its length in characters: what is not UTF-8 has
         * none. */
        bool is_text = g_utf8_validate (text.data (),
                                        static_cast<gssize> (text.size ()),
                                        nullptr) != 0;
        if (is_text &&
            g_utf8_strlen (text.data (), static_cast<gssize> (text.size ())) > 4000)
            return refuse ("system-documentation.note-too-long",
                           "A note is at most 4000 characters.", name);
        if (!is_text ||
            std::any_of (text.begin (), text.end (), [] (unsigned char c)
                         { return c == 0x7f || (c < 0x20 && c != '\n'); }))
            return refuse ("system-documentation.note-invalid",
                           "A note is plain text: lines, and nothing else that "
                           "is not shown.", name);
        if (text != before.*member)
            changed += (changed.empty () ? "" : ", ") + std::string {name};
    }
    if (changed.empty ())
        return before;

    SystemDocumentationNotes kept {notes};
    kept.etag.clear ();
    auto body {to_kept (kept)};
    return m->run ([&] () -> Result<SystemDocumentationNotes> {
        /* Translators: the names of the notes that were changed, as the API
         * has them: "archive, other". */
        auto event {g_strdup_printf (
            _("The company's own words in the system documentation were "
              "changed: %s."), changed.c_str ())};
        bool done;
        if (auto record {notes_record (m->book)})
            done = gnc_se_record_change (m->book, record->id, "", body, event);
        else
        {
            GncSeRecord made;
            made.kind = system_documentation_notes_kind;
            made.body = body;
            done = !gnc_se_record_add (m->book, made, event).empty ();
        }
        g_free (event);
        if (!done)
        {
            m->broken = true;
            return refuse ("storage.failed", "The notes could not be kept.");
        }
        return notes_of (m->book);
    });
}

/* --- VAT -------------------------------------------------------------- */

Result<std::vector<VatPeriod>>
Company::vat_periods () const
{
    if (m->broken)
        return Impl::reload ();
    auto periods {m->periods_of_vat ()};
    auto sums {m->vat_sums (periods, false)};
    std::vector<VatPeriod> result;
    for (size_t i = 0; i < periods.size (); ++i)
        result.push_back (m->to_vat_period (periods[i],
                                            m->declared_from (sums[i])));
    return result;
}

Result<VatReport>
Company::vat_report (const std::string& period, bool posted_only) const
{
    if (m->broken)
        return Impl::reload ();
    auto found {m->period_of_vat (period)};
    if (!found)
        return std::unexpected (found.error ());
    return m->vat_report (*found, posted_only);
}

Result<VatFiled>
Company::file_vat_return (const std::string& period, const std::string& etag,
                          bool without_transfer)
{
    if (m->broken)
        return Impl::reload ();
    auto found {m->period_of_vat (period)};
    if (!found)
        return std::unexpected (found.error ());
    auto report {m->vat_report (*found, false)};
    if (report.filing->etag != etag)
        return refuse ("conflict", "What would be reported has changed since "
                                   "it was looked at.");
    for (const auto& hindrance : report.filing->hindrances)
        if (!without_transfer ||
            (hindrance.code != "vat.settlement-account-missing" &&
             hindrance.code != "vat.rounding-account-missing"))
            return std::unexpected (hindrance);
    for (const auto& remark : report.remarks)
        if (remark.stops)
            return refuse ("vat.check-failed", remark.code + ": " + remark.text);

    VatReturn made {static_cast<int> (found->returns.size ()) + 1,
                    gnc_time (nullptr), m->actor,
                    *vat::organisation_number (
                        gnc_se_book_get_setting (m->book, "organisation-number")),
                    "", "", {}};
    std::string told;
    for (const auto& box : report.boxes)
    {
        if (box.declared != 0 || box.number == "49")
        {
            made.declared[box.number] = box.declared;
            told += (told.empty () ? "" : ", ") + box.number + " " +
                std::to_string (box.declared);
        }
    }
    made.sha256 = Impl::checksum (vat::file (made.organisation_number, period,
                                             Impl::amounts_of (made)));

    bool again {made.number > 1};
    auto name {[&] (const char* format)
               {
                   auto made_text {g_strdup_printf (
                       format, report.period.start.c_str (),
                       report.period.end.c_str ())};
                   std::string result {made_text};
                   g_free (made_text);
                   return result;
               }};
    std::optional<Impl::Checked> transfer;
    if (!without_transfer && !report.filing->transfer.empty ())
    {
        /* Translators: the text of the voucher that moves the VAT of a
         * period, from its first day to its last, to the account for VAT to
         * pay. */
        NewVoucher voucher {report.filing->transfer_date,
                            name (again ? _("Correction of VAT %s to %s")
                                        : _("VAT %s to %s")), "", {}};
        for (const auto& line : report.filing->transfer)
            voucher.lines.push_back ({line.account, line.amount, "", "", "", ""});
        auto checked {m->check (voucher)};
        if (!checked)
            return std::unexpected (checked.error ());
        transfer = std::move (*checked);
    }

    return m->run ([&] () -> Result<VatFiled> {
        VatFiled result {made, 0, std::nullopt};
        Transaction* trans = nullptr;
        if (transfer)
        {
            trans = xaccMallocTransaction (m->book);
            xaccTransBeginEdit (trans);
            xaccTransSetDateEnteredSecs (trans, gnc_time (nullptr));
            m->write_lines (trans, *transfer);
            gnc_se_trans_mark_vat_transfer (trans, period);
            xaccTransCommitEdit (trans);
            result.made.voucher = id_of (xaccTransGetGUID (trans));
        }
        auto end {Impl::g_date (found->period.end)};
        if (!gnc_se_date_is_locked (m->book, end))
        {
            auto locked {gnc_se_lock_through (m->book, end, m->actor)};
            if (!locked.ok)
            {
                /* The plan was sound, so it stopped on the way. */
                m->broken = true;
                return refuse ("vat.posting-refused", locked.error);
            }
            result.posted = locked.locked;
        }
        /* Translators: the first and the last day of a VAT period, then
         * the boxes of the return with their amounts: "05 900, 10 225".
         * The checksum of the file follows. */
        auto event {g_strdup_printf (
            again ? _("A correcting VAT return for %s to %s was made: %s. "
                      "SHA-256 of the file:")
                  : _("The VAT return for %s to %s was made: %s. SHA-256 of "
                      "the file:"),
            report.period.start.c_str (), report.period.end.c_str (),
            told.c_str ())};
        auto number {gnc_se_book_add_vat_return (
            m->book, period, made.sha256,
            Impl::encode_return (*found, result.made), event)};
        g_free (event);
        if (number != made.number)
        {
            /* Cannot be: nothing in it is the caller's but the name of who
             * made it. */
            m->broken = true;
            return refuse ("storage.failed", "The return could not be kept.");
        }
        if (trans)
            result.transfer = m->to_voucher (trans);
        return result;
    });
}

Result<VatFile>
Company::vat_file (const std::string& period, int number) const
{
    if (m->broken)
        return Impl::reload ();
    auto found {m->period_of_vat (period)};
    if (!found)
        return std::unexpected (found.error ());
    if (number == 0)
    {
        if (auto wrong {m->no_vat_file ()})
            return std::unexpected (*wrong);
        return VatFile {"moms-" + period + "-draft.xml",
                        vat::file (*vat::organisation_number (
                                       gnc_se_book_get_setting (
                                           m->book, "organisation-number")),
                                   period,
                                   m->declared_from (
                                       m->vat_sums ({*found}, false)[0]))};
    }
    for (const auto& made : found->returns)
        if (made.number == number)
            return VatFile {"moms-" + period +
                                (number > 1 ? "-" + std::to_string (number)
                                            : "") + ".xml",
                            vat::file (made.organisation_number, period,
                                       Impl::amounts_of (made))};
    return refuse ("vat.return-not-found", "There is no such return.");
}

/* --- SIE import ------------------------------------------------------- */

Result<SieCheck>
Company::check_sie (std::string_view bytes, const SieChoices& choices,
                    const ChartSource& chart) const
{
    if (m->broken)
        return Impl::reload ();
    auto planned {m->plan_sie (bytes, choices, chart)};
    if (!planned)
        return std::unexpected (planned.error ());
    return m->to_check (*planned);
}

Result<SieImport>
Company::import_sie (const NewDocument& file, const SieChoices& choices,
                     const ChartSource& chart, const std::string& etag,
                     bool confirmed)
{
    if (m->broken)
        return Impl::reload ();
    if (!m->files)
        return refuse ("documents.unavailable",
                       "The company has no directory for documents.");
    auto name {clean_file_name (file.name)};
    if (name.empty ())
        return refuse ("document.name-missing", "The document needs a name.",
                       "name");
    auto bytes {m->files->read (file.file.sha256)};
    if (!bytes)
        return refuse ("document.file-missing",
                       "The file of the document is not in place.");
    auto planned {m->plan_sie (*bytes, choices, chart)};
    if (!planned)
        return std::unexpected (planned.error ());
    bytes->clear ();
    bytes->shrink_to_fit ();
    auto check {m->to_check (*planned)};
    if (check.etag != etag)
        return refuse ("conflict", "What the import would do has changed since "
                                   "it was looked at.");
    if (check.stopped)
        return refuse ("sie.stopped", "The file cannot be imported as it is.");
    if (check.to_confirm && !confirmed)
        return refuse ("sie.not-confirmed",
                       "There is something in the file that has to be confirmed.",
                       "confirmed");

    auto& plan {planned->plan};
    bool books {plan.kind == sie::Kind::BOOKS};
    SieImport made {};
    made.number = static_cast<int> (gnc_se_book_get_imports (m->book).size ()) + 1;
    made.time = gnc_time (nullptr);
    made.imported_by = m->actor;
    made.kind = check.kind;
    made.file_name = name;
    made.sha256 = check.sha256;
    auto cut {[] (std::string text, size_t most)
              {
                  if (text.size () > most)
                  {
                      while (most > 0 && (text[most] & 0xc0) == 0x80)
                          --most;
                      text.resize (most);
                  }
                  return text;
              }};
    made.program = cut (check.program + (check.program_version.empty () ? "" : " ") +
                        check.program_version, 200);
    if (books)
    {
        made.start = check.years.back ().start;
        made.end = check.years.back ().end;
    }
    made.vouchers = check.vouchers;
    made.balance_vouchers = check.balance_vouchers;
    made.accounts = check.new_accounts;
    for (const auto& one : check.series)
        if (one.vouchers > 0 && made.series.size () < 900)
            made.series += (made.series.empty () ? "" : ", ") + one.code +
                (books ? " " + std::to_string (one.first) + "-" +
                             std::to_string (one.last) : "");

    return m->run ([&] () -> Result<SieImport> {
        /* Whatever is refused from here on was looked into before, so it
         * has stopped halfway. */
        auto halfway {[&] (const std::string& what)
                      {
                          m->broken = true;
                          return refuse ("sie.import-failed", what);
                      }};
        /* One entry in the processing history for the accounts, which has
         * the rest of the import too. */
        gnc_se_history_hold (m->book);
        if (books)
            for (const auto& year : plan.years)
            {
                auto start {Impl::sie_date (year.start)};
                auto end {Impl::sie_date (year.end)};
                auto there {gnc_se_book_get_fiscal_years (m->book)};
                if (std::any_of (there.begin (), there.end (),
                                 [&] (const GncSeFiscalYear& one)
                                 { return one.stored &&
                                       g_date_compare (&one.start, &start) == 0; }))
                    continue;
                if (auto defined {gnc_se_book_define_fiscal_year (m->book, start,
                                                                  end)};
                    !defined.ok)
                    return halfway (defined.error);
            }
        auto accounts {m->accounts_for (plan)};
        m->forget_vat_roles (false);
        auto known {gnc_se_book_get_dimensions (m->book)};
        for (const auto& one : plan.dimensions)
            if (std::none_of (known.begin (), known.end (),
                              [&] (const GncSeDimension& other)
                              { return other.number == one.number; }))
                gnc_se_book_set_dimension (m->book,
                                           {one.number, cut (one.name, 200),
                                            one.parent});
        if (books)
        {
            m->list_implied_series ();
            /* One that has only voided vouchers as well. */
            for (const auto& one : plan.series)
                gnc_se_book_add_series (m->book, one.code, "",
                                        GncSePeriodType::FISCAL_YEAR);
            if (plan.make_balance_series)
                gnc_se_book_add_series (m->book, plan.balance_series,
                                        _("Opening balances"),
                                        GncSePeriodType::CONTINUOUS);
            if (!chart.report_layout.empty () &&
                gnc_se_book_get_setting (m->book, "report-layout").empty ())
                gnc_se_book_set_setting (m->book, "report-layout",
                                         chart.report_layout);
        }

        GncSeDocument kept;
        kept.name = name;
        kept.kind = file.file.kind;
        kept.size = file.file.size;
        kept.sha256 = file.file.sha256;
        auto document {gnc_se_document_add (m->book, kept)};
        if (!document)
            return halfway ("The file could not be kept.");
        made.document = document->id;

        /* The lines of an account are put in order when the last one has
         * come, and not for each of them. */
        std::set<::Account*> used;
        for (const auto& voucher : plan.vouchers)
            for (const auto& row : voucher.rows)
                if (auto account {accounts.at (row.account)};
                    used.insert (account).second)
                    xaccAccountBeginEdit (account);
        if (books)
        {
            GncSeImporter importer {m->book,
                                    static_cast<int> (plan.vouchers.size ())};
            for (const auto& voucher : plan.vouchers)
            {
                bool done {false};
                if (voucher.rows.empty ())
                    done = importer.post_voided (
                        {voucher.series, "", voucher.number,
                         Impl::sie_date (voucher.date), voucher.text, 0,
                         Impl::origin_of (voucher, made.number)}, voucher.place);
                else if (auto trans {m->fill_in (voucher, made.number, accounts)})
                    done = importer.post (trans, voucher.series, voucher.number,
                                          voucher.place);
                if (!done)
                    return halfway ("The voucher " + voucher.series + " " +
                                    std::to_string (voucher.number) +
                                    " could not be posted.");
            }
            std::optional<GDate> lock_date;
            if (plan.lock_date)
                lock_date = Impl::sie_date (*plan.lock_date);
            importer.finish (lock_date);
        }
        else
        {
            std::vector<const sie::PlannedVoucher*> order;
            for (const auto& voucher : plan.vouchers)
                order.push_back (&voucher);
            std::sort (order.begin (), order.end (),
                       [] (const auto* a, const auto* b)
                       { return a->place < b->place; });
            for (const auto* voucher : order)
            {
                auto trans {m->fill_in (*voucher, made.number, accounts)};
                if (!trans)
                    return halfway ("A voucher could not be entered.");
                xaccTransCommitEdit (trans);
                if (voucher->series != gnc_se_book_get_default_series (m->book))
                    gnc_se_trans_set_series (trans, voucher->series);
                if (gnc_se_document_link (document->id, trans) !=
                    GncSeDocumentFault::NONE)
                    return halfway ("The file could not be put on a voucher.");
            }
        }
        for (auto account : used)
            xaccAccountCommitEdit (account);

        if (gnc_se_book_add_import (m->book, made.sha256,
                                    Impl::encode_import (made)) != made.number)
            return halfway ("The import could not be kept.");
        m->forget_imports ();
        gnc_se_history_release_import (
            m->book, made.sha256, Impl::told_of (made, planned->file, plan));
        return made;
    });
}

Result<std::vector<SieImport>>
Company::sie_imports () const
{
    if (m->broken)
        return Impl::reload ();
    std::vector<SieImport> result;
    for (const auto& stored : gnc_se_book_get_imports (m->book))
        result.push_back (Impl::decode_import (stored));
    return result;
}

/* --- SIE export ------------------------------------------------------- */

Result<SieExport>
Company::sie_export (const SieExportQuery& query) const
{
    if (m->broken)
        return Impl::reload ();
    return m->sie_export (query);
}

} // namespace gcse
