/********************************************************************\
 * gnc-se.cpp -- GnuCash SE: lock date and voucher numbering        *
 * Copyright 2026 Isak Adamssvärd                                   *
 *                                                                  *
 * This program is free software; you can redistribute it and/or    *
 * modify it under the terms of the GNU General Public License as   *
 * published by the Free Software Foundation; either version 2 of   *
 * the License, or (at your option) any later version.              *
 *                                                                  *
 * This program is distributed in the hope that it will be useful,  *
 * but WITHOUT ANY WARRANTY; without even the implied warranty of   *
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the    *
 * GNU General Public License for more details.                     *
 *                                                                  *
 * You should have received a copy of the GNU General Public License*
 * along with this program; if not, see                             *
 * <https://www.gnu.org/licenses/>                                  *
\********************************************************************/

#include <config.h>

#include <glib.h>
#include <glib/gi18n.h>

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <string_view>
#include <tuple>
#include <utility>

#include "gnc-se.hpp"
#include "gnc-se-documents.hpp"
#include "gnc-se-records.hpp"

#include <Account.h>
#include <Account.hpp>
#include <Split.h>
#include <SX-book.h>
#include <gnc-commodity.h>
#include <gnc-date.h>
#include <gnc-version.h>
#include <gncTaxTable.h>
#include <kvp-frame.hpp>
#include <qofbook.h>
#include <qofinstance-p.h>
#include <qofsession.h>

static QofLogModule log_module = "gnc.se";

/* Version of GnuCash SE's slots. Version 2 has flat keys (design 06). */
static const int64_t FORMAT_VERSION = 2;

/* The first element of every path that GnuCash SE stores under, on the
 * book and on each transaction. The paths are described in
 * docs/design/01-locks-and-numbering.md; how they are stored, in
 * docs/design/06-engine-for-server.md. */
static const char* SE = "se";

static const char* DEFAULT_SERIES = "A";
static const char* PERIOD_FISCAL_YEAR = "fiscal-year";
static const char* PERIOD_CONTINUOUS = "continuous";
static const char* PERIOD_ALL = "all";
static const char* DEFERRAL_MONTH = "month";
static const char* DEFERRAL_QUARTER = "quarter";
static const char* FISCAL_YEARS = "fiscal-years";
static const char* ORIGIN = "origin";
static const char* OBJECTS = "objects";
static const char* RECORD = "record"; /* Set in gnc-se-records.cpp. */

/* ------------------------------------------------------------------ */
/* Slot access                                                        */

static QofInstance*
inst (const QofBook* book)
{
    return QOF_INSTANCE (const_cast<QofBook*> (book));
}

static QofInstance*
inst (const Account* account)
{
    return QOF_INSTANCE (const_cast<Account*> (account));
}

static QofInstance*
inst (const Transaction* trans)
{
    return QOF_INSTANCE (const_cast<Transaction*> (trans));
}

/* The SQL backend stores every nested frame as a group of rows of its
 * own, read with one query per frame and deleted with two. GnuCash SE
 * therefore has no nested frames: a path {"se", "a", "b"} is the single
 * key "se-a:b" at the top level of the instance. The elements after the
 * first are series codes, period names, GUIDs and fixed words; none of
 * them contains a colon or a slash. */
static Path
flat (const Path& path)
{
    std::string key {path.empty () ? "" : path.front ()};
    for (size_t i = 1; i < path.size (); ++i)
    {
        key += i == 1 ? '-' : ':';
        key += path[i];
    }
    return {key};
}

template <typename T> static std::optional<T>
get_kvp (QofInstance* instance, const Path& path)
{
    return qof_instance_get_path_kvp<T> (instance, flat (path));
}

template <typename T> static void
set_kvp (QofInstance* instance, T value, const Path& path)
{
    qof_instance_set_path_kvp<T> (instance, value, flat (path));
}

static void
delete_kvp (QofInstance* instance, const Path& path)
{
    qof_instance_slot_path_delete (instance, flat (path));
}

static std::string
get_string (QofInstance* instance, const Path& path)
{
    auto value {get_kvp<const char*> (instance, path)};
    return value && *value ? *value : "";
}

static int64_t
get_int (QofInstance* instance, const Path& path)
{
    auto value {get_kvp<int64_t> (instance, path)};
    return value ? *value : 0;
}

static void
set_string (QofInstance* instance, const Path& path, const std::string& value)
{
    /* The slot takes ownership of the string. */
    set_kvp<const char*> (instance,
                                            g_strdup (value.c_str ()), path);
}

static void
set_int (QofInstance* instance, const Path& path, int64_t value)
{
    set_kvp<int64_t> (instance, value, path);
}

static const GncGUID*
get_guid (QofInstance* instance, const Path& path)
{
    auto value {get_kvp<GncGUID*> (instance, path)};
    return value ? *value : nullptr;
}

static void
set_guid (QofInstance* instance, const Path& path, const GncGUID* guid)
{
    /* The slot takes ownership of the copy. */
    set_kvp<GncGUID*> (instance, guid_copy (guid), path);
}

namespace
{
/* Makes everything that is saved while it lives one unit in the book's
 * storage (design 06). What has been done in memory cannot be undone,
 * so the unit is always kept, also when the work ends early. */
struct Command
{
    QofBook* m_book;
    explicit Command (QofBook* book) : m_book {book}
    {
        gnc_se_command_begin (m_book);
    }
    ~Command () { gnc_se_command_commit (m_book); }
    Command (const Command&) = delete;
    Command& operator= (const Command&) = delete;
};

/* Keeps the book open for editing for as long as it lives. */
struct BookEdit
{
    QofBook* m_book;
    explicit BookEdit (QofBook* book) : m_book {book}
    {
        qof_book_begin_edit (m_book);
    }
    ~BookEdit () { qof_book_commit_edit (m_book); }
    BookEdit (const BookEdit&) = delete;
    BookEdit& operator= (const BookEdit&) = delete;
};
}

/* Gives a book that was locked before it had fiscal years the years of
 * what is locked; defined further down. */
static void migrate_fiscal_years (QofBook* book);

/* Adds an entry to the processing history; defined further down. */
static void history_append (QofBook* book, const char* type,
                            const std::string& signature,
                            const std::string& text);

static std::string
text_printf (const char* format, ...) G_GNUC_PRINTF (1, 2);

static std::string
text_printf (const char* format, ...)
{
    va_list args;
    va_start (args, format);
    auto text {g_strdup_vprintf (format, args)};
    va_end (args);
    std::string result {text};
    g_free (text);
    return result;
}

/* ------------------------------------------------------------------ */
/* Book settings                                                      */

/* The names of the slots directly below a path; defined further down. */
static std::vector<std::string> child_keys (QofInstance* instance,
                                            const Path& path);

/* Records that the book is kept in GnuCash SE. */
static void
mark_book (QofBook* book)
{
    if (get_int (inst (book), {SE, "version"}) != FORMAT_VERSION)
        set_int (inst (book), {SE, "version"}, FORMAT_VERSION);
}

bool
gnc_se_book_is_se (const QofBook* book)
{
    g_return_val_if_fail (book, false);
    return get_int (inst (book), {SE, "version"}) > 0;
}

std::optional<GDate>
gnc_se_book_get_lock_date (const QofBook* book)
{
    g_return_val_if_fail (book, std::nullopt);
    auto date {get_kvp<GDate> (inst (book), {SE, "lock-date"})};
    if (date && g_date_valid (&*date))
        return date;
    return std::nullopt;
}

bool
gnc_se_date_is_locked (const QofBook* book, const GDate& date)
{
    auto lock_date {gnc_se_book_get_lock_date (book)};
    return lock_date && g_date_compare (&date, &*lock_date) <= 0;
}

gboolean
gnc_se_book_get_lock_gdate (const QofBook* book, GDate* date)
{
    g_return_val_if_fail (book && date, FALSE);
    auto lock_date {gnc_se_book_get_lock_date (book)};
    if (!lock_date)
        return FALSE;
    *date = *lock_date;
    return TRUE;
}

gboolean
gnc_se_book_date_is_locked (const QofBook* book, const GDate* date)
{
    g_return_val_if_fail (book && date, FALSE);
    return g_date_valid (date) && gnc_se_date_is_locked (book, *date);
}

/* 2001 is not a leap year: a fiscal year cannot start on 29 February. */
static bool
fiscal_year_start_is_valid (int month, int day)
{
    return month >= 1 && month <= 12 && day >= 1 && day <= 31 &&
        g_date_valid_dmy (static_cast<GDateDay> (day),
                          static_cast<GDateMonth> (month), 2001);
}

std::pair<int, int>
gnc_se_book_get_fiscal_year_start (const QofBook* book)
{
    g_return_val_if_fail (book, std::make_pair (1, 1));
    auto text {get_string (inst (book), {SE, "fiscal-year-start"})};
    int month, day;
    if (std::sscanf (text.c_str (), "%2d-%2d", &month, &day) == 2 &&
        fiscal_year_start_is_valid (month, day))
        return {month, day};
    return {1, 1};
}

bool
gnc_se_book_set_fiscal_year_start (QofBook* book, int month, int day)
{
    g_return_val_if_fail (book, false);
    if (!fiscal_year_start_is_valid (month, day))
        return false;

    char text[6];
    g_snprintf (text, sizeof text, "%02d-%02d", month, day);
    auto [old_month, old_day] = gnc_se_book_get_fiscal_year_start (book);
    if (old_month == month && old_day == day &&
        !get_string (inst (book), {SE, "fiscal-year-start"}).empty ())
        return true;
    /* Once the book has fiscal years they follow each other. */
    if (!child_keys (inst (book), {SE, FISCAL_YEARS}).empty ())
        return false;

    BookEdit edit {book};
    set_string (inst (book), {SE, "fiscal-year-start"}, text);
    mark_book (book);
    /* Translators: month and day as numbers, e.g. "07-01". */
    history_append (book, "settings", "",
                    text_printf (_("The first day of the fiscal year was set "
                                   "to %s (month-day); it was %02d-%02d."),
                                 text, old_month, old_day));
    return true;
}

static bool
series_code_is_valid (const std::string& code)
{
    return !code.empty () && code.size () <= 8 &&
        std::all_of (code.begin (), code.end (),
                     [] (unsigned char c) { return g_ascii_isalnum (c); });
}

static std::optional<GncSeSeries>
find_series (const QofBook* book, const std::string& code)
{
    if (!series_code_is_valid (code))
        return std::nullopt;
    auto period {get_string (inst (book), {SE, "series", code, "period"})};
    if (period.empty ())
        return std::nullopt;
    return GncSeSeries {code,
            get_string (inst (book), {SE, "series", code, "description"}),
            period == PERIOD_CONTINUOUS ? GncSePeriodType::CONTINUOUS
                                        : GncSePeriodType::FISCAL_YEAR};
}

/* The names directly below @a path: the distinct next elements of the
 * instance's keys that start with the path. In order. */
static std::vector<std::string>
child_keys (QofInstance* instance, const Path& path)
{
    std::vector<std::string> children;
    auto slots {qof_instance_get_slots (instance)};
    if (!slots)
        return children;
    auto prefix {flat (path).front () + ":"};
    slots->for_each_slot_prefix (
        prefix,
        [] (const char* rest, KvpValue*, std::vector<std::string>& found)
        {
            std::string_view name {rest};
            auto child {name.substr (0, name.find (':'))};
            /* The keys come in order, so the same child comes in a row. */
            if (found.empty () || found.back () != child)
                found.emplace_back (child);
        },
        children);
    std::sort (children.begin (), children.end ());
    return children;
}

std::vector<GncSeSeries>
gnc_se_book_get_series (const QofBook* book)
{
    std::vector<GncSeSeries> result;
    g_return_val_if_fail (book, result);
    for (const auto& code : child_keys (inst (book), {SE, "series"}))
        if (auto series {find_series (book, code)})
            result.push_back (*series);
    return result;
}

bool
gnc_se_book_add_series (QofBook* book, const std::string& code,
                        const std::string& description,
                        GncSePeriodType period_type)
{
    g_return_val_if_fail (book, false);
    if (!series_code_is_valid (code) || find_series (book, code))
        return false;

    BookEdit edit {book};
    set_string (inst (book), {SE, "series", code, "description"}, description);
    set_string (inst (book), {SE, "series", code, "period"},
                period_type == GncSePeriodType::CONTINUOUS ? PERIOD_CONTINUOUS
                                                           : PERIOD_FISCAL_YEAR);
    mark_book (book);
    history_append (book, "settings", "",
                    period_type == GncSePeriodType::CONTINUOUS
                    ? text_printf (_("Voucher series %s was added: %s, with "
                                     "continuous numbering."),
                                   code.c_str (), description.c_str ())
                    : text_printf (_("Voucher series %s was added: %s, with "
                                     "new numbers every fiscal year."),
                                   code.c_str (), description.c_str ()));
    return true;
}

std::string
gnc_se_book_get_default_series (const QofBook* book)
{
    g_return_val_if_fail (book, DEFAULT_SERIES);
    auto code {get_string (inst (book), {SE, "default-series"})};
    return code.empty () ? DEFAULT_SERIES : code;
}

bool
gnc_se_book_set_default_series (QofBook* book, const std::string& code)
{
    g_return_val_if_fail (book, false);
    if (!find_series (book, code))
        return false;
    auto old_code {gnc_se_book_get_default_series (book)};
    if (old_code == code)
        return true;
    BookEdit edit {book};
    set_string (inst (book), {SE, "default-series"}, code);
    mark_book (book);
    history_append (book, "settings", "",
                    text_printf (_("The voucher series of new transactions was "
                                   "set to %s; it was %s."),
                                 code.c_str (), old_code.c_str ()));
    return true;
}

GncSeDeferral
gnc_se_book_get_deferral (const QofBook* book)
{
    g_return_val_if_fail (book, GncSeDeferral::MONTH);
    return get_string (inst (book), {SE, "deferral"}) == DEFERRAL_QUARTER
        ? GncSeDeferral::QUARTER : GncSeDeferral::MONTH;
}

void
gnc_se_book_set_deferral (QofBook* book, GncSeDeferral deferral)
{
    g_return_if_fail (book);
    if (deferral == gnc_se_book_get_deferral (book) &&
        !get_string (inst (book), {SE, "deferral"}).empty ())
        return;
    BookEdit edit {book};
    set_string (inst (book), {SE, "deferral"},
                deferral == GncSeDeferral::QUARTER ? DEFERRAL_QUARTER
                                                   : DEFERRAL_MONTH);
    mark_book (book);
    history_append (book, "settings", "",
                    deferral == GncSeDeferral::QUARTER
                    ? _("Posting may be put off until 50 days after the end of "
                        "the quarter.")
                    : _("Posting may be put off until 50 days after the end of "
                        "the month."));
}

std::string
gnc_se_book_get_setting (const QofBook* book, const std::string& name)
{
    g_return_val_if_fail (book, "");
    return get_string (inst (book), {SE, "settings", name});
}

bool
gnc_se_book_set_setting (QofBook* book, const std::string& name,
                         const std::string& value)
{
    g_return_val_if_fail (book, false);
    if (name.empty () || name.size () > 40 ||
        !std::all_of (name.begin (), name.end (), [] (unsigned char c)
                      { return g_ascii_islower (c) || g_ascii_isdigit (c) ||
                               c == '-'; }))
        return false;
    if (value == gnc_se_book_get_setting (book, name))
        return true;
    BookEdit edit {book};
    if (value.empty ())
        delete_kvp (inst (book), {SE, "settings", name});
    else
        set_string (inst (book), {SE, "settings", name}, value);
    qof_instance_set_dirty (inst (book));
    mark_book (book);
    /* Translators: the first %s is the name of a setting, the second
     * its new value. */
    history_append (book, "settings", "",
                    text_printf (_("The setting %s is now \"%s\"."),
                                 name.c_str (), value.c_str ()));
    return true;
}

/* ------------------------------------------------------------------ */
/* Voucher templates                                                  */

static const char* VOUCHER_TEMPLATE = "template";

static bool
template_id_is_valid (const std::string& id)
{
    return id.size () == GUID_ENCODING_LENGTH &&
        std::all_of (id.begin (), id.end (), [] (unsigned char c)
                     { return g_ascii_isdigit (c) || (c >= 'a' && c <= 'f'); });
}

static bool
has_control_character (const std::string& text)
{
    return std::any_of (text.begin (), text.end (), [] (unsigned char c)
                        { return c < 0x20 || c == 0x7f; });
}

/* The slot holds the length of the name, a colon, the name and the
 * body: no separator has to be kept out of either. */
static std::optional<GncSeTemplate>
read_template (const QofBook* book, const std::string& id)
{
    if (!template_id_is_valid (id))
        return std::nullopt;
    auto stored {get_string (inst (book), {SE, VOUCHER_TEMPLATE, id})};
    auto colon {stored.find (':')};
    if (colon == std::string::npos || colon == 0 || colon > 4 ||
        !std::all_of (stored.begin (), stored.begin () + colon,
                      [] (unsigned char c) { return g_ascii_isdigit (c); }))
        return std::nullopt;
    auto length {static_cast<size_t> (std::stoul (stored.substr (0, colon)))};
    if (length == 0 || colon + 1 + length > stored.size ())
        return std::nullopt;
    return GncSeTemplate {id, stored.substr (colon + 1, length),
                          stored.substr (colon + 1 + length)};
}

std::vector<GncSeTemplate>
gnc_se_book_get_templates (const QofBook* book)
{
    std::vector<GncSeTemplate> result;
    g_return_val_if_fail (book, result);
    for (const auto& id : child_keys (inst (book), {SE, VOUCHER_TEMPLATE}))
        if (auto one {read_template (book, id)})
            result.push_back (std::move (*one));
    return result;
}

std::optional<GncSeTemplate>
gnc_se_book_get_template (const QofBook* book, const std::string& id)
{
    g_return_val_if_fail (book, std::nullopt);
    return read_template (book, id);
}

std::string
gnc_se_book_set_template (QofBook* book, const std::string& id,
                          const std::string& name, const std::string& body)
{
    g_return_val_if_fail (book, "");
    if (name.empty () || has_control_character (name) ||
        has_control_character (body) ||
        name.size () + body.size () > GNC_SE_TEMPLATE_MOST_BYTES)
        return "";
    auto all {gnc_se_book_get_templates (book)};
    if (std::any_of (all.begin (), all.end (), [&] (const GncSeTemplate& other)
                     { return other.name == name && other.id != id; }))
        return "";
    std::optional<GncSeTemplate> old;
    auto key {id};
    if (id.empty ())
    {
        if (all.size () >= GNC_SE_MOST_TEMPLATES)
            return "";
        char buffer[GUID_ENCODING_LENGTH + 1];
        auto guid {guid_new_return ()};
        guid_to_string_buff (&guid, buffer);
        key = buffer;
    }
    else if (!(old = read_template (book, id)))
        return "";
    else if (old->name == name && old->body == body)
        return key;

    BookEdit edit {book};
    set_string (inst (book), {SE, VOUCHER_TEMPLATE, key},
                std::to_string (name.size ()) + ":" + name + body);
    qof_instance_set_dirty (inst (book));
    mark_book (book);
    /* What a template holds is not history; that there is one is. */
    if (!old)
        history_append (book, "settings", "",
                        text_printf (_("The voucher template \"%s\" was added."),
                                     name.c_str ()));
    else if (old->name != name)
        /* Translators: the first %s is the new name of a voucher
         * template, the second the name it had. */
        history_append (book, "settings", "",
                        text_printf (_("The voucher template \"%s\" was "
                                       "changed; it was called \"%s\"."),
                                     name.c_str (), old->name.c_str ()));
    else
        history_append (book, "settings", "",
                        text_printf (_("The voucher template \"%s\" was "
                                       "changed."), name.c_str ()));
    return key;
}

bool
gnc_se_book_remove_template (QofBook* book, const std::string& id)
{
    g_return_val_if_fail (book, false);
    auto old {read_template (book, id)};
    if (!old)
        return false;
    BookEdit edit {book};
    delete_kvp (inst (book), {SE, VOUCHER_TEMPLATE, id});
    qof_instance_set_dirty (inst (book));
    mark_book (book);
    history_append (book, "settings", "",
                    text_printf (_("The voucher template \"%s\" was removed."),
                                 old->name.c_str ()));
    return true;
}

/* ------------------------------------------------------------------ */
/* Fiscal years                                                       */

static GDate
days_after (GDate date, int days)
{
    if (days >= 0)
        g_date_add_days (&date, static_cast<guint> (days));
    else
        g_date_subtract_days (&date, static_cast<guint> (-days));
    return date;
}

static GDate
months_after (GDate date, int months)
{
    if (months >= 0)
        g_date_add_months (&date, static_cast<guint> (months));
    else
        g_date_subtract_months (&date, static_cast<guint> (-months));
    return date;
}

static std::string
iso_date (const GDate& date)
{
    char text[16];
    g_snprintf (text, sizeof text, "%04d-%02d-%02d", g_date_get_year (&date),
                g_date_get_month (&date), g_date_get_day (&date));
    return text;
}

static std::string
shown_date (const GDate& date)
{
    char text[MAX_DATE_LENGTH + 1] = "";
    qof_print_gdate (text, sizeof text, &date);
    return text;
}

static bool
year_contains (const GncSeFiscalYear& year, const GDate& date)
{
    return g_date_compare (&year.start, &date) <= 0 &&
        g_date_compare (&date, &year.end) <= 0;
}

/* A year gets the calendar year it starts in as its key, which is what
 * the voucher series of the first version were numbered by. A second
 * year starting in the same calendar year gets its first day. */
static std::string
year_key (const GDate& start, const std::vector<std::string>& taken)
{
    auto key {std::to_string (g_date_get_year (&start))};
    if (std::find (taken.begin (), taken.end (), key) == taken.end ())
        return key;
    return iso_date (start);
}

std::vector<GncSeFiscalYear>
gnc_se_book_get_fiscal_years (const QofBook* book)
{
    std::vector<GncSeFiscalYear> years;
    g_return_val_if_fail (book, years);
    for (const auto& key : child_keys (inst (book), {SE, FISCAL_YEARS}))
    {
        auto start {get_kvp<GDate> (
                inst (book), {SE, FISCAL_YEARS, key, "start"})};
        auto end {get_kvp<GDate> (
                inst (book), {SE, FISCAL_YEARS, key, "end"})};
        if (!start || !end || !g_date_valid (&*start) || !g_date_valid (&*end))
            continue;
        auto closed_at {get_kvp<Time64> (
                inst (book), {SE, FISCAL_YEARS, key, "closed-at"})};
        years.push_back ({key, *start, *end, true,
                          closed_at && closed_at->t != 0,
                          closed_at ? closed_at->t : 0,
                          get_string (inst (book),
                                      {SE, FISCAL_YEARS, key, "closed-by"})});
    }
    std::sort (years.begin (), years.end (),
               [] (const GncSeFiscalYear& a, const GncSeFiscalYear& b)
               {
                   return g_date_compare (&a.start, &b.start) < 0;
               });
    return years;
}

static GncSeFiscalYear
new_year (const GDate& start, const GDate& end, std::vector<std::string>& taken)
{
    GncSeFiscalYear year {year_key (start, taken), start, end, false, false, 0,
                          ""};
    taken.push_back (year.key);
    return year;
}

/* The years the book lacks to have one that @a date lies in, in the
 * order to add them; the last one is the year of the date. Empty if
 * the book has that year. */
static std::vector<GncSeFiscalYear>
years_to_reach (const QofBook* book, const GDate& date)
{
    std::vector<GncSeFiscalYear> chain;
    auto years {gnc_se_book_get_fiscal_years (book)};
    std::vector<std::string> taken;
    for (const auto& year : years)
    {
        if (year_contains (year, date))
            return chain;
        taken.push_back (year.key);
    }

    if (years.empty ())
    {
        /* The twelve months from the book's first day of the year. */
        auto [month, day] = gnc_se_book_get_fiscal_year_start (book);
        GDate start;
        g_date_set_dmy (&start, static_cast<GDateDay> (day),
                        static_cast<GDateMonth> (month),
                        g_date_get_year (&date));
        if (g_date_compare (&date, &start) < 0)
            start = months_after (start, -12);
        chain.push_back (new_year (start, days_after (months_after (start, 12),
                                                      -1), taken));
        return chain;
    }

    /* Twelve-month years onwards from the latest year, or backwards
     * from the earliest. */
    const int limit = 2000;
    if (g_date_compare (&date, &years.back ().end) > 0)
    {
        auto start {days_after (years.back ().end, 1)};
        for (int i = 0; i < limit; ++i)
        {
            auto end {days_after (months_after (start, 12), -1)};
            chain.push_back (new_year (start, end, taken));
            if (g_date_compare (&date, &end) <= 0)
                break;
            start = days_after (end, 1);
        }
    }
    else
    {
        auto end {days_after (years.front ().start, -1)};
        for (int i = 0; i < limit; ++i)
        {
            auto start {months_after (days_after (end, 1), -12)};
            chain.push_back (new_year (start, end, taken));
            if (g_date_compare (&start, &date) <= 0)
                break;
            end = days_after (start, -1);
        }
    }
    return chain;
}

GncSeFiscalYear
gnc_se_book_get_fiscal_year (const QofBook* book, const GDate& date)
{
    GncSeFiscalYear none {"", date, date, false, false, 0, ""};
    g_return_val_if_fail (book && g_date_valid (&date), none);
    for (const auto& year : gnc_se_book_get_fiscal_years (book))
        if (year_contains (year, date))
            return year;
    auto chain {years_to_reach (book, date)};
    return chain.empty () ? none : chain.back ();
}

static void
store_year (QofBook* book, const GncSeFiscalYear& year)
{
    set_kvp<GDate> (inst (book), year.start,
                                      {SE, FISCAL_YEARS, year.key, "start"});
    set_kvp<GDate> (inst (book), year.end,
                                      {SE, FISCAL_YEARS, year.key, "end"});
}

/* Gives the book the fiscal year that @a date lies in, and those
 * between it and the years the book has. */
static void
ensure_fiscal_year (QofBook* book, const GDate& date)
{
    for (const auto& year : years_to_reach (book, date))
    {
        store_year (book, year);
        history_append (book, "fiscal-year", "",
                        text_printf (_("Fiscal year %s was set up: %s to %s."),
                                     year.key.c_str (),
                                     shown_date (year.start).c_str (),
                                     shown_date (year.end).c_str ()));
    }
}

/* Whether @a end is a last day that a year starting on @a start can
 * have: not before the first, and at most 18 months (3 kap. 3 § BFL). */
static bool
year_length_is_valid (const GDate& start, const GDate& end)
{
    auto limit {months_after (start, 18)};
    return g_date_compare (&start, &end) <= 0 &&
        g_date_compare (&end, &limit) < 0;
}

GncSeResult
gnc_se_book_define_fiscal_year (QofBook* book, const GDate& start,
                                const GDate& end)
{
    g_return_val_if_fail (book, (GncSeResult {false, "No book."}));
    if (!g_date_valid (&start) || !g_date_valid (&end))
        return {false, _("The date is not valid.")};
    if (!year_length_is_valid (start, end))
        return {false, _("A fiscal year is at most 18 months, and ends after "
                         "it starts.")};

    BookEdit edit {book};
    migrate_fiscal_years (book);
    auto years {gnc_se_book_get_fiscal_years (book)};
    if (years.empty ())
    {
        std::vector<std::string> taken;
        auto year {new_year (start, end, taken)};
        store_year (book, year);
        mark_book (book);
        history_append (book, "fiscal-year", "",
                        text_printf (_("Fiscal year %s was set up: %s to %s."),
                                     year.key.c_str (),
                                     shown_date (start).c_str (),
                                     shown_date (end).c_str ()));
        return {true, ""};
    }

    auto& last {years.back ()};
    if (g_date_compare (&start, &last.start) == 0)
    {
        if (g_date_compare (&end, &last.end) == 0)
            return {true, ""};
        if (last.closed)
            return {false, _("The fiscal year is closed and cannot be "
                             "changed.")};
        auto lock_date {gnc_se_book_get_lock_date (book)};
        if (lock_date && g_date_compare (&end, &*lock_date) < 0)
            return {false, _("The book is already posted past that day. The "
                             "fiscal year cannot end before the lock date.")};
        set_kvp<GDate> (inst (book), end,
                                          {SE, FISCAL_YEARS, last.key, "end"});
        history_append (book, "fiscal-year", "",
                        text_printf (_("The last day of fiscal year %s was "
                                       "moved from %s to %s."),
                                     last.key.c_str (),
                                     shown_date (last.end).c_str (),
                                     shown_date (end).c_str ()));
        return {true, ""};
    }

    auto next_start {days_after (last.end, 1)};
    if (g_date_compare (&start, &next_start) != 0)
        return {false, text_printf (_("Fiscal years follow each other. The "
                                      "next one starts on %s."),
                                    shown_date (next_start).c_str ())};
    std::vector<std::string> taken;
    for (const auto& year : years)
        taken.push_back (year.key);
    auto year {new_year (start, end, taken)};
    store_year (book, year);
    history_append (book, "fiscal-year", "",
                    text_printf (_("Fiscal year %s was set up: %s to %s."),
                                 year.key.c_str (), shown_date (start).c_str (),
                                 shown_date (end).c_str ()));
    return {true, ""};
}

std::string
gnc_se_book_get_period (const QofBook* book, const GncSeSeries& series,
                        const GDate& date)
{
    if (series.period_type == GncSePeriodType::CONTINUOUS)
        return PERIOD_ALL;
    return gnc_se_book_get_fiscal_year (book, date).key;
}

/* ------------------------------------------------------------------ */
/* Transactions                                                       */

int64_t
gnc_se_trans_get_number (const Transaction* trans)
{
    g_return_val_if_fail (trans, 0);
    return get_int (inst (trans), {SE, "number"});
}

void
gnc_se_trans_mark_result_transfer (Transaction* trans)
{
    g_return_if_fail (trans);
    if (gnc_se_trans_is_result_transfer (trans))
        return;
    xaccTransBeginEdit (trans);
    set_int (inst (trans), {SE, "result-transfer"}, 1);
    qof_instance_set_dirty (inst (trans));
    xaccTransCommitEdit (trans);
}

bool
gnc_se_trans_is_result_transfer (const Transaction* trans)
{
    g_return_val_if_fail (trans, false);
    return get_int (inst (trans), {SE, "result-transfer"}) != 0;
}

/* "202603": a year and a month. */
static bool
is_vat_period (const std::string& text)
{
    return text.size () == 6 &&
        std::all_of (text.begin (), text.end (),
                     [] (char c) { return c >= '0' && c <= '9'; }) &&
        text.substr (0, 4) != "0000" && text.substr (4) >= "01" &&
        text.substr (4) <= "12";
}

static bool
set_vat_slot (Transaction* trans, const char* key, const std::string& period)
{
    g_return_val_if_fail (trans, false);
    if (gnc_se_trans_is_locked (trans) ||
        (!period.empty () && !is_vat_period (period)))
        return false;
    if (get_string (inst (trans), {SE, key}) == period)
        return true;
    xaccTransBeginEdit (trans);
    if (period.empty ())
        delete_kvp (inst (trans), {SE, key});
    else
        set_string (inst (trans), {SE, key}, period);
    qof_instance_set_dirty (inst (trans));
    xaccTransCommitEdit (trans);
    return get_string (inst (trans), {SE, key}) == period;
}

/* --- Returns that have been made --- */

static const char* const VAT_RETURN {"vat-return"};
static const char* const EVENT_VAT {"vat"};
static constexpr size_t SHA256_LENGTH {64};

static bool
is_sha256 (const std::string& text)
{
    return text.size () == SHA256_LENGTH &&
        std::all_of (text.begin (), text.end (),
                     [] (unsigned char c)
                     { return g_ascii_isxdigit (c) && !g_ascii_isupper (c); });
}

std::vector<GncSeVatReturn>
gnc_se_book_get_vat_returns (const QofBook* book)
{
    std::vector<GncSeVatReturn> result;
    g_return_val_if_fail (book, result);
    /* The key is the period, a hyphen and the number; the slot holds the
     * checksum, a colon and the body. */
    for (const auto& key : child_keys (inst (book), {SE, VAT_RETURN}))
    {
        auto stored {get_string (inst (book), {SE, VAT_RETURN, key})};
        if (key.size () < 8 || key.size () > 12 || key[6] != '-' ||
            !is_vat_period (key.substr (0, 6)) ||
            !std::all_of (key.begin () + 7, key.end (),
                          [] (char c) { return c >= '0' && c <= '9'; }) ||
            stored.size () <= SHA256_LENGTH || stored[SHA256_LENGTH] != ':')
            continue;
        result.push_back ({key.substr (0, 6), std::stoi (key.substr (7)),
                           stored.substr (0, SHA256_LENGTH),
                           stored.substr (SHA256_LENGTH + 1)});
    }
    std::sort (result.begin (), result.end (),
               [] (const GncSeVatReturn& a, const GncSeVatReturn& b)
               {
                   return std::tie (a.period, a.number) <
                       std::tie (b.period, b.number);
               });
    return result;
}

int
gnc_se_book_add_vat_return (QofBook* book, const std::string& period,
                            const std::string& sha256, const std::string& body,
                            const std::string& text)
{
    g_return_val_if_fail (book, 0);
    if (!is_vat_period (period) || !is_sha256 (sha256) ||
        has_control_character (body) ||
        body.size () > GNC_SE_VAT_RETURN_MOST_BYTES)
        return 0;
    int number {1};
    for (const auto& made : gnc_se_book_get_vat_returns (book))
        if (made.period == period)
            number = made.number + 1;
    BookEdit edit {book};
    set_string (inst (book), {SE, VAT_RETURN,
                              period + "-" + std::to_string (number)},
                sha256 + ":" + body);
    qof_instance_set_dirty (inst (book));
    mark_book (book);
    history_append (book, EVENT_VAT, "", text + " " + sha256);
    return number;
}

/* The returns that there are against those that the history knows of. */
static void
verify_vat_returns (QofBook* book, std::vector<GncSeIssue>& issues)
{
    std::map<std::string, int> expected;
    for (const auto& event : gnc_se_book_get_history (book))
        if (event.type == EVENT_VAT && event.text.size () >= SHA256_LENGTH)
            ++expected[event.text.substr (event.text.size () - SHA256_LENGTH)];
    for (const auto& made : gnc_se_book_get_vat_returns (book))
        if (--expected[made.sha256] < 0)
            issues.push_back ({GncSeIssueType::VAT_RETURN_CHANGED, "",
                               made.period, made.number, 0, *guid_null ()});
    for (const auto& [sha256, missing] : expected)
        if (missing > 0)
            issues.push_back ({GncSeIssueType::VAT_RETURN_CHANGED, "", "", 0,
                               missing, *guid_null ()});
}

bool
gnc_se_trans_set_vat_period (Transaction* trans, const std::string& period)
{
    return set_vat_slot (trans, "vat-period", period);
}

std::string
gnc_se_trans_get_vat_period (const Transaction* trans)
{
    g_return_val_if_fail (trans, "");
    return get_string (inst (trans), {SE, "vat-period"});
}

bool
gnc_se_trans_mark_vat_transfer (Transaction* trans, const std::string& period)
{
    return set_vat_slot (trans, "vat-transfer", period);
}

std::string
gnc_se_trans_get_vat_transfer (const Transaction* trans)
{
    g_return_val_if_fail (trans, "");
    return get_string (inst (trans), {SE, "vat-transfer"});
}

int64_t
gnc_se_trans_get_seq (const Transaction* trans)
{
    g_return_val_if_fail (trans, 0);
    return get_int (inst (trans), {SE, "seq"});
}

static void
set_account_text (Account* account, const char* key, const std::string& value)
{
    if (get_string (inst (account), {SE, key}) == value)
        return;
    xaccAccountBeginEdit (account);
    if (value.empty ())
        delete_kvp (inst (account), {SE, key});
    else
        set_string (inst (account), {SE, key}, value);
    qof_instance_set_dirty (inst (account));
    xaccAccountCommitEdit (account);
}

std::string
gnc_se_account_get_vat_box (const Account* account)
{
    g_return_val_if_fail (account, "");
    return get_string (inst (account), {SE, "vat-box"});
}

bool
gnc_se_account_set_vat_box (Account* account, const std::string& box)
{
    g_return_val_if_fail (account, false);
    if (!box.empty () &&
        (box.size () != 2 || !g_ascii_isdigit (box[0]) ||
         !g_ascii_isdigit (box[1])))
        return false;
    set_account_text (account, "vat-box", box);
    return true;
}

std::string
gnc_se_account_get_reporting_code (const Account* account)
{
    g_return_val_if_fail (account, "");
    return get_string (inst (account), {SE, "reporting-code"});
}

bool
gnc_se_account_set_reporting_code (Account* account, const std::string& code)
{
    g_return_val_if_fail (account, false);
    if (code.size () > GNC_SE_REPORTING_CODE_MOST_BYTES)
        return false;
    /* Codes with one space between; a code may be two with "/" between,
     * for a balance above and below zero. */
    bool in_group = false, paired = false;
    char last = ' ';
    for (auto c : code)
    {
        if (g_ascii_isalnum (c))
            in_group = true;
        else if (c == '/' && in_group && last != '/' && !paired)
            paired = true;
        else if (c == ' ' && in_group && last != '/')
            in_group = paired = false;
        else
            return false;
        last = c;
    }
    if (!code.empty () && (!in_group || last == '/'))
        return false;
    set_account_text (account, "reporting-code", code);
    return true;
}

/* --- The names that an account had, and when it left the chart -------- */

static std::string_view view (const char* text);
static std::string guid_string (const GncGUID* guid);

/* A day as it is written in the list: 2027-01-01. */
static bool
is_day (const std::string& day)
{
    if (day.size () != 10 || day[4] != '-' || day[7] != '-')
        return false;
    for (size_t at = 0; at < day.size (); ++at)
        if (at != 4 && at != 7 && !g_ascii_isdigit (day[at]))
            return false;
    auto number {[&] (size_t from, size_t length)
                 { return std::stoi (day.substr (from, length)); }};
    return number (0, 4) > 0 &&
        g_date_valid_dmy (static_cast<GDateDay> (number (8, 2)),
                          static_cast<GDateMonth> (number (5, 2)),
                          static_cast<GDateYear> (number (0, 4)));
}

/* A name that can stand on a line of the list. */
static bool
is_plain_name (const std::string& name)
{
    return !name.empty () &&
        std::none_of (name.begin (), name.end (), [] (char c)
                      { return static_cast<unsigned char> (c) < 0x20; });
}

std::vector<GncSeEarlierName>
gnc_se_account_get_earlier_names (const Account* account)
{
    std::vector<GncSeEarlierName> names;
    g_return_val_if_fail (account, names);
    auto list {get_string (inst (account), {SE, "earlier-names"})};
    for (size_t from = 0; from < list.size ();)
    {
        auto end {list.find ('\n', from)};
        if (end == std::string::npos)
            end = list.size ();
        auto tab {list.find ('\t', from)};
        if (tab != std::string::npos && tab < end)
            names.push_back ({list.substr (from, tab - from),
                              list.substr (tab + 1, end - tab - 1)});
        from = end + 1;
    }
    return names;
}

std::string
gnc_se_account_name_at (const Account* account, const std::string& day)
{
    g_return_val_if_fail (account, "");
    if (!day.empty ())
        for (const auto& earlier : gnc_se_account_get_earlier_names (account))
            if (earlier.until > day)
                return earlier.name;
    return std::string {view (xaccAccountGetName (account))};
}

bool
gnc_se_account_rename_from (Account* account, const std::string& day,
                            const std::string& name)
{
    g_return_val_if_fail (account, false);
    std::string had {view (xaccAccountGetName (account))};
    if (!is_day (day) || !is_plain_name (name))
        return false;
    auto earlier {gnc_se_account_get_earlier_names (account)};
    if (!earlier.empty () && earlier.back ().until >= day)
        return false;
    if (name == had)
        return true;
    /* What cannot stand in the list is a space there: the account may have
     * got its name from somewhere that let it through. */
    for (auto& c : had)
        if (static_cast<unsigned char> (c) < 0x20)
            c = ' ';
    auto list {get_string (inst (account), {SE, "earlier-names"})};
    list += day + '\t' + had + '\n';
    if (list.size () > GNC_SE_EARLIER_NAMES_MOST_BYTES)
        return false;
    xaccAccountBeginEdit (account);
    set_string (inst (account), {SE, "earlier-names"}, list);
    xaccAccountSetName (account, name.c_str ());
    qof_instance_set_dirty (inst (account));
    xaccAccountCommitEdit (account);
    return true;
}

std::string
gnc_se_account_get_left_chart (const Account* account)
{
    g_return_val_if_fail (account, "");
    return get_string (inst (account), {SE, "left-chart"});
}

std::string
gnc_se_account_get_replaced_by (const Account* account)
{
    g_return_val_if_fail (account, "");
    return get_string (inst (account), {SE, "replaced-by"});
}

bool
gnc_se_account_set_left_chart (Account* account, const std::string& day,
                               const Account* replaced_by)
{
    g_return_val_if_fail (account, false);
    if (!day.empty () && !is_day (day))
        return false;
    if (replaced_by &&
        (day.empty () || replaced_by == account ||
         gnc_account_get_book (replaced_by) != gnc_account_get_book (account)))
        return false;
    set_account_text (account, "left-chart", day);
    set_account_text (account, "replaced-by",
                      replaced_by
                      ? guid_string (xaccAccountGetGUID (replaced_by)) : "");
    return true;
}

int64_t
gnc_se_split_get_line (const Split* split)
{
    g_return_val_if_fail (split, 0);
    return get_int (QOF_INSTANCE (const_cast<Split*> (split)), {SE, "line"});
}

void
gnc_se_split_set_line (Split* split, int64_t line)
{
    g_return_if_fail (split);
    set_int (QOF_INSTANCE (split), {SE, "line"}, line);
    qof_instance_set_dirty (QOF_INSTANCE (split));
}

gboolean
gnc_se_trans_is_locked (const Transaction* trans)
{
    return gnc_se_trans_get_number (trans) > 0;
}

gboolean
gnc_se_account_has_locked (const Account* account)
{
    g_return_val_if_fail (account, FALSE);
    auto has_locked = [] (const Account* acc)
    {
        const auto& splits {xaccAccountGetSplits (acc)};
        return std::any_of (splits.begin (), splits.end (),
                            [] (const Split* split)
                            {
                                auto trans {xaccSplitGetParent (split)};
                                return trans && gnc_se_trans_is_locked (trans);
                            });
    };
    if (has_locked (account))
        return TRUE;
    bool found = false;
    gnc_account_foreach_descendant (account, [&] (Account* child)
                                    {
                                        found = found || has_locked (child);
                                    });
    return found;
}

std::string
gnc_se_trans_get_series (const Transaction* trans)
{
    g_return_val_if_fail (trans, "");
    auto code {get_string (inst (trans), {SE, "series"})};
    return code.empty () ? gnc_se_book_get_default_series (xaccTransGetBook (trans))
                         : code;
}

bool
gnc_se_trans_set_series (Transaction* trans, const std::string& code)
{
    g_return_val_if_fail (trans, false);
    if (gnc_se_trans_is_locked (trans) ||
        !find_series (xaccTransGetBook (trans), code))
        return false;

    xaccTransBeginEdit (trans);
    set_string (inst (trans), {SE, "series"}, code);
    xaccTransCommitEdit (trans);
    return get_string (inst (trans), {SE, "series"}) == code;
}

std::string
gnc_se_trans_get_period (const Transaction* trans)
{
    g_return_val_if_fail (trans, "");
    return get_string (inst (trans), {SE, "period"});
}

static std::string
format_voucher (const std::string& series, int64_t number)
{
    return series + " " + std::to_string (number);
}

std::string
gnc_se_trans_get_voucher (const Transaction* trans)
{
    auto number {gnc_se_trans_get_number (trans)};
    return number > 0 ? format_voucher (gnc_se_trans_get_series (trans), number)
                      : "";
}

std::string
gnc_se_trans_get_former_num (const Transaction* trans)
{
    g_return_val_if_fail (trans, "");
    return get_string (inst (trans), {SE, "former-num"});
}

/* Scheduled-transaction templates live in their own account tree and
 * are not bookkeeping entries. */
static bool
is_template (const Transaction* trans)
{
    auto template_root {gnc_book_get_template_root (xaccTransGetBook (trans))};
    if (!template_root)
        return false;
    for (auto node = xaccTransGetSplitList (trans); node; node = node->next)
    {
        auto account {xaccSplitGetAccount (GNC_SPLIT (node->data))};
        if (account && gnc_account_get_root (account) == template_root)
            return true;
    }
    return false;
}

/* The splits of a transaction. For a transaction that is being edited
 * (@a live) splits that are about to be removed are left out. */
static std::vector<const Split*>
get_splits (const Transaction* trans, bool live)
{
    std::vector<const Split*> splits;
    for (auto node = xaccTransGetSplitList (trans); node; node = node->next)
    {
        auto split {GNC_SPLIT (node->data)};
        if (!live || xaccTransStillHasSplit (trans, split))
            splits.push_back (split);
    }
    return splits;
}

/* Whether the transaction is something to lock and number. */
static bool
is_entry (const Transaction* trans, bool live = true)
{
    return !is_template (trans) && !xaccTransGetVoidStatus (trans) &&
        !get_splits (trans, live).empty ();
}

/* Whether the transaction is an entry dated in the locked period. */
static bool
in_locked_period (const Transaction* trans, const GDate& lock_date, bool live)
{
    auto posted {xaccTransGetDatePostedGDate (trans)};
    return g_date_valid (&posted) &&
        g_date_compare (&posted, &lock_date) <= 0 && is_entry (trans, live);
}

/* ------------------------------------------------------------------ */
/* Canonical form and hash chain                                      */

/* Appends a field so that no two different sequences of fields give
 * the same text. */
static void
put (std::string& out, std::string_view field)
{
    out += std::to_string (field.size ());
    out += ':';
    out += field;
    out += '\n';
}

static std::string_view
view (const char* text)
{
    return text ? text : "";
}

static std::string
guid_string (const GncGUID* guid)
{
    char buffer[GUID_ENCODING_LENGTH + 1];
    guid_to_string_buff (guid, buffer);
    return buffer;
}

static std::string
numeric_string (gnc_numeric value)
{
    auto reduced {gnc_numeric_reduce (value)};
    if (!gnc_numeric_check (reduced))
        value = reduced;
    return std::to_string (value.num) + "/" + std::to_string (value.denom);
}

/* The protected content of a transaction: what must stay the same
 * once it is locked. Reconciliation, lots, notes and links are not
 * part of it. Changing the layout changes every hash, so a new layout
 * needs a new FORMAT_VERSION. */
static std::string
content (const Transaction* trans, bool live)
{
    std::string out;

    auto posted {xaccTransGetDatePostedGDate (trans)};
    char date[16] = "";
    if (g_date_valid (&posted))
        g_snprintf (date, sizeof date, "%04d-%02d-%02d",
                    g_date_get_year (&posted), g_date_get_month (&posted),
                    g_date_get_day (&posted));
    put (out, date);
    /* The date is stored twice, as a date and as a time. */
    put (out, std::to_string (xaccTransGetDate (trans)));
    put (out, std::to_string (xaccTransGetDateEntered (trans)));
    put (out, view (xaccTransGetNum (trans)));
    put (out, view (xaccTransGetDescription (trans)));
    auto currency {xaccTransGetCurrency (trans)};
    put (out, view (currency ? gnc_commodity_get_unique_name (currency) : ""));

    auto splits {get_splits (trans, live)};
    std::sort (splits.begin (), splits.end (),
               [] (const Split* a, const Split* b)
               {
                   return guid_compare (xaccSplitGetGUID (a),
                                        xaccSplitGetGUID (b)) < 0;
               });
    put (out, std::to_string (splits.size ()));
    for (auto split : splits)
    {
        auto account {xaccSplitGetAccount (split)};
        put (out, guid_string (xaccSplitGetGUID (split)));
        put (out, account ? guid_string (xaccAccountGetGUID (account)) : "");
        put (out, numeric_string (xaccSplitGetValue (split)));
        put (out, numeric_string (xaccSplitGetAmount (split)));
        put (out, view (xaccSplitGetMemo (split)));
        put (out, view (xaccSplitGetAction (split)));
    }
    return out;
}

/* A slot that refers to another transaction, as text; empty if unset. */
static std::string
guid_slot_string (const Transaction* trans, const char* key)
{
    auto guid {get_guid (inst (trans), {SE, key})};
    return guid ? guid_string (guid) : "";
}

/* The objects of the lines, in the order of the GUIDs of the splits; empty
 * if no line has any. */
static std::string
object_slots (const Transaction* trans, bool live)
{
    std::vector<std::pair<std::string, std::string>> found;
    for (auto split : get_splits (trans, live))
        if (auto objects {get_string (QOF_INSTANCE (const_cast<Split*> (split)),
                                      {SE, OBJECTS})}; !objects.empty ())
            found.emplace_back (guid_string (xaccSplitGetGUID (split)), objects);
    std::sort (found.begin (), found.end ());
    std::string out;
    for (const auto& [guid, objects] : found)
    {
        put (out, guid);
        put (out, objects);
    }
    return out;
}

/* The slots that must stay the same once a transaction is locked:
 * those GnuCash SE sets when it locks, and what a correcting entry
 * says about itself. */
static std::string
lock_slots (const Transaction* trans, bool live)
{
    std::string out;
    put (out, get_string (inst (trans), {SE, "series"}));
    put (out, get_string (inst (trans), {SE, "period"}));
    put (out, std::to_string (get_int (inst (trans), {SE, "number"})));
    auto locked_at {get_kvp<Time64> (inst (trans),
                                                       {SE, "locked-at"})};
    put (out, std::to_string (locked_at ? locked_at->t : 0));
    put (out, get_string (inst (trans), {SE, "hash"}));
    put (out, get_string (inst (trans), {SE, "former-num"}));
    put (out, std::to_string (get_int (inst (trans), {SE, "seq"})));
    put (out, guid_slot_string (trans, "corrects"));
    put (out, guid_slot_string (trans, "replaces"));
    put (out, get_string (inst (trans), {SE, "signature"}));
    put (out, get_string (inst (trans), {SE, "reason"}));
    put (out, get_string (inst (trans), {SE, "vat-period"}));
    put (out, get_string (inst (trans), {SE, "vat-transfer"}));
    put (out, get_string (inst (trans), {SE, ORIGIN}));
    put (out, object_slots (trans, live));
    put (out, get_string (inst (trans), {SE, RECORD}));
    return out;
}

static std::string
sha256 (const std::string& data)
{
    auto hex {g_compute_checksum_for_data (
            G_CHECKSUM_SHA256,
            reinterpret_cast<const guchar*> (data.data ()), data.size ())};
    std::string result {hex};
    g_free (hex);
    return result;
}

/* The hash before the first transaction of a series' period. */
static std::string
chain_start (const QofBook* book, const std::string& series,
             const std::string& period)
{
    std::string text;
    put (text, "gnc-se-chain-1");
    put (text, guid_string (qof_book_get_guid (book)));
    put (text, series);
    put (text, period);
    return sha256 (text);
}

/* The hash of a locked transaction given the hash of the one before it. */
static std::string
chain_next (const std::string& previous, const Transaction* trans)
{
    std::string text;
    put (text, "gnc-se-trans-1");
    put (text, previous);
    put (text, guid_string (xaccTransGetGUID (trans)));
    put (text, get_string (inst (trans), {SE, "series"}));
    put (text, get_string (inst (trans), {SE, "period"}));
    put (text, std::to_string (get_int (inst (trans), {SE, "number"})));
    put (text, content (trans, true));
    /* Added after the first format: hashed only when present, so that
     * transactions without them keep their hash. */
    if (auto corrects {guid_slot_string (trans, "corrects")}; !corrects.empty ())
    {
        put (text, "corrects");
        put (text, corrects);
        put (text, get_string (inst (trans), {SE, "signature"}));
        put (text, get_string (inst (trans), {SE, "reason"}));
    }
    if (auto replaces {guid_slot_string (trans, "replaces")}; !replaces.empty ())
    {
        put (text, "replaces");
        put (text, replaces);
    }
    for (auto key : {"vat-period", "vat-transfer"})
        if (auto period {get_string (inst (trans), {SE, key})}; !period.empty ())
        {
            put (text, key);
            put (text, period);
        }
    if (auto origin {get_string (inst (trans), {SE, ORIGIN})}; !origin.empty ())
    {
        put (text, ORIGIN);
        put (text, origin);
    }
    if (auto objects {object_slots (trans, true)}; !objects.empty ())
    {
        put (text, OBJECTS);
        put (text, objects);
    }
    if (auto record {get_string (inst (trans), {SE, RECORD})}; !record.empty ())
    {
        put (text, RECORD);
        put (text, record);
    }
    return sha256 (text);
}

/* ------------------------------------------------------------------ */
/* The commit guard                                                   */

/* True while gnc_se_lock_through() locks transactions. */
static bool lock_in_progress = false;

/* Who is acting; see gnc_se_set_actor(). */
static std::string current_actor;

/* --- The transactions that are not posted ------------------------------
 *
 * Locking, and the check of what is overdue, need the transactions that
 * have no voucher number. Asking every transaction in the book each time
 * made a lock take as long as the book is large (design 06). The book
 * therefore carries a register of them, in memory: built once by going
 * through the book, and then kept up by the guard, which sees every
 * transaction that is saved or deleted.
 *
 * The register may hold a transaction too many (one that was deleted
 * without the guard seeing it, say); whoever reads it looks each one up
 * and drops what is gone or posted. It must not miss one, so it is
 * built again whenever something may have passed the guard by: a book
 * being loaded, or the guard being set up or taken down. */

namespace
{
struct GuidLess
{
    bool operator() (const GncGUID& a, const GncGUID& b) const
    {
        return guid_compare (&a, &b) < 0;
    }
};

struct OpenRegister
{
    unsigned generation;
    std::set<GncGUID, GuidLess> open;
    int64_t next_seq; /* The next se-seq to hand out. */
};
}

static const char* REGISTER_KEY = "gnc-se-open-register";
static unsigned register_generation = 1;

static std::vector<Transaction*> all_transactions (QofBook* book);

/* The register if it is there and can be trusted. */
static OpenRegister*
register_if_built (const QofBook* book)
{
    auto found {static_cast<OpenRegister*> (
        qof_book_get_data (book, REGISTER_KEY))};
    return found && found->generation == register_generation ? found : nullptr;
}

static OpenRegister&
open_register (QofBook* book)
{
    if (auto built {register_if_built (book)})
        return *built;

    auto fresh {new OpenRegister {register_generation, {}, 1}};
    for (auto trans : all_transactions (book))
    {
        if (get_int (inst (trans), {SE, "number"}) <= 0)
            fresh->open.insert (*xaccTransGetGUID (trans));
        fresh->next_seq = std::max (fresh->next_seq,
                                    get_int (inst (trans), {SE, "seq"}) + 1);
    }
    delete static_cast<OpenRegister*> (qof_book_get_data (book, REGISTER_KEY));
    qof_book_set_data_fin (book, REGISTER_KEY, fresh,
                           [] (QofBook*, gpointer, gpointer data)
                           { delete static_cast<OpenRegister*> (data); });
    return *fresh;
}

/* The transactions without a voucher number. */
static std::vector<Transaction*>
unposted_transactions (QofBook* book)
{
    auto& found {open_register (book)};
    std::vector<Transaction*> result;
    for (auto iter = found.open.begin (); iter != found.open.end ();)
    {
        auto trans {xaccTransLookup (&*iter, book)};
        if (!trans || get_int (inst (trans), {SE, "number"}) > 0)
            iter = found.open.erase (iter);
        else
        {
            result.push_back (trans);
            ++iter;
        }
    }
    return result;
}

/* The guard has let a transaction without a voucher number through. */
static void
note_unposted (Transaction* trans, bool destroying, bool creating)
{
    auto book {xaccTransGetBook (trans)};
    /* A transaction gets its place in the order of entry when it is
     * first saved: a running number, so that the order does not depend
     * on what the clock said or on two users saving in the same second. */
    if (creating && !destroying && get_int (inst (trans), {SE, "seq"}) <= 0)
        set_int (inst (trans), {SE, "seq"}, open_register (book).next_seq++);

    if (auto built {register_if_built (book)})
    {
        if (destroying)
            built->open.erase (*xaccTransGetGUID (trans));
        else
            built->open.insert (*xaccTransGetGUID (trans));
    }
}

/* What the guard has let through since it was last asked for. Nothing is
 * kept until somebody has asked once, and what is kept is only to be
 * trusted for as long as the register of unposted transactions is: the
 * same things pass the guard by. */
namespace
{
struct TouchedList
{
    unsigned generation;
    std::vector<GncGUID> transactions;
};
}

static const char* TOUCHED_KEY = "gnc-se-touched";
/* More than this and the one who asks is told to start over instead. */
static const size_t TOUCHED_MOST = 1000000;

static void
note_touched (const Transaction* trans)
{
    auto list {static_cast<TouchedList*> (
        qof_book_get_data (xaccTransGetBook (trans), TOUCHED_KEY))};
    if (!list || list->generation != register_generation)
        return;
    if (list->transactions.size () >= TOUCHED_MOST)
    {
        list->generation = 0; /* No generation: the next one gets "all". */
        list->transactions.clear ();
        list->transactions.shrink_to_fit ();
        return;
    }
    list->transactions.push_back (*xaccTransGetGUID (trans));
}

GncSeTouched
gnc_se_take_touched (QofBook* book)
{
    g_return_val_if_fail (book, (GncSeTouched {true, {}}));
    auto list {static_cast<TouchedList*> (qof_book_get_data (book, TOUCHED_KEY))};
    if (!list)
    {
        list = new TouchedList {0, {}};
        qof_book_set_data_fin (book, TOUCHED_KEY, list,
                               [] (QofBook*, gpointer, gpointer data)
                               { delete static_cast<TouchedList*> (data); });
    }
    if (list->generation != register_generation)
    {
        list->generation = register_generation;
        list->transactions.clear ();
        return {true, {}};
    }
    GncSeTouched result {false, {}};
    result.transactions.swap (list->transactions);
    return result;
}

static std::string last_rejection;

const std::string&
gnc_se_last_rejection ()
{
    return last_rejection;
}

static gboolean
reject (const Transaction* trans, const char* reason)
{
    last_rejection = reason;
    PWARN ("Edit of transaction %s refused: %s",
           guid_string (xaccTransGetGUID (trans)).c_str (), reason);
    return FALSE;
}

/* Starts and stops recording changes of accounts and tax tables in the
 * processing history; defined further down. */
static void history_watch (bool on);

/* Called by xaccTransCommitEdit() with the transaction as edited and
 * as it was when the edit began. */
static gboolean
commit_guard (Transaction* trans, const Transaction* orig)
{
    /* A backend that reads a book creates the transactions as stored.
     * What it reads is not in any register of unposted transactions. */
    if (qof_session_load_in_progress ())
    {
        ++register_generation;
        return TRUE;
    }

    auto destroying {qof_instance_get_destroying (trans)};

    if (gnc_se_trans_is_locked (orig))
    {
        if (destroying)
            return reject (trans, _("A posted transaction cannot be deleted."));
        if (!xaccTransGetReadOnly (trans))
            return reject (trans, _("A posted transaction must stay read-only."));
        if (lock_slots (trans, true) != lock_slots (orig, false) ||
            content (trans, true) != content (orig, false))
            return reject (trans, _("A posted transaction cannot be changed. "
                                    "Correct it with a correcting entry."));
        note_touched (trans);
        last_rejection.clear ();
        return TRUE;
    }

    if (gnc_se_trans_is_locked (trans))
    {
        if (!lock_in_progress)
            return reject (trans, _("Transactions are posted by locking a "
                                    "period."));
        note_touched (trans);
        return TRUE;
    }

    /* A preliminary transaction may be changed and deleted freely, but
     * not moved into the locked period. A transaction that is being
     * created is let through wherever it is dated: an edit that has
     * never been committed cannot be rolled back to anything, and the
     * code that creates it goes on using it. What ends up in the locked
     * period that way is found by gnc_se_verify() and stops the next
     * lock. The user interface refuses such dates beforehand.
     *
     * A transaction is being created if it had no splits when the edit
     * began: one without splits does not survive a commit. (The
     * instance's "infant" flag is only cleared by the SQL backend.) */
    bool creating {get_splits (orig, false).empty ()};
    if (!destroying && !creating)
    {
        auto lock_date {gnc_se_book_get_lock_date (xaccTransGetBook (trans))};
        if (lock_date && in_locked_period (trans, *lock_date, true) &&
            !in_locked_period (orig, *lock_date, false))
            return reject (trans, _("The date is in a locked period."));
    }
    note_unposted (trans, destroying, creating);
    note_touched (trans);
    last_rejection.clear ();
    return TRUE;
}

void
gnc_se_init ()
{
    ++register_generation;
    gnc_trans_set_commit_guard (commit_guard);
    history_watch (true);
}

void
gnc_se_shutdown ()
{
    ++register_generation;
    gnc_trans_set_commit_guard (nullptr);
    history_watch (false);
    last_rejection.clear ();
}

/* ------------------------------------------------------------------ */
/* Corrections                                                        */

static Transaction*
linked_transaction (const Transaction* trans, const char* key)
{
    auto guid {get_guid (inst (trans), {SE, key})};
    return guid ? xaccTransLookup (guid, xaccTransGetBook (trans)) : nullptr;
}

Transaction*
gnc_se_trans_get_correction (const Transaction* original)
{
    g_return_val_if_fail (original, nullptr);
    auto correction {linked_transaction (original, "corrected-by")};
    /* The link back tells a correcting entry from whatever else might
     * have got the GUID, and one that has been deleted is not found. */
    if (correction && gnc_se_trans_get_corrected (correction) == original)
        return correction;
    return nullptr;
}

Transaction*
gnc_se_trans_get_corrected (const Transaction* correction)
{
    g_return_val_if_fail (correction, nullptr);
    return linked_transaction (correction, "corrects");
}

Transaction*
gnc_se_trans_get_replaced (const Transaction* replacement)
{
    g_return_val_if_fail (replacement, nullptr);
    return linked_transaction (replacement, "replaces");
}

std::string
gnc_se_trans_get_signature (const Transaction* trans)
{
    g_return_val_if_fail (trans, "");
    return get_string (inst (trans), {SE, "signature"});
}

std::string
gnc_se_trans_get_reason (const Transaction* trans)
{
    g_return_val_if_fail (trans, "");
    return get_string (inst (trans), {SE, "reason"});
}

static std::string
trimmed (const std::string& text)
{
    auto copy {g_strdup (text.c_str ())};
    std::string result {g_strstrip (copy)};
    g_free (copy);
    return result;
}

/* A preliminary copy of a posted transaction, dated @a date and linked
 * to it through the slot @a link. With @a negate the copy takes the
 * original back. */
static Transaction*
copy_for_correction (const Transaction* original, const GDate& date,
                     time64 entered, bool negate, const char* link,
                     const std::string& description)
{
    auto copy {xaccTransCloneNoKvp (original)};
    g_return_val_if_fail (copy, nullptr);

    xaccTransBeginEdit (copy);
    auto from {xaccTransGetSplitList (original)};
    for (auto node = xaccTransGetSplitList (copy); node; node = node->next)
    {
        auto split {GNC_SPLIT (node->data)};
        /* The copy has no slots. What a line is about goes with it. */
        if (from)
        {
            if (auto objects {get_string (QOF_INSTANCE (from->data),
                                          {SE, OBJECTS})}; !objects.empty ())
                set_string (QOF_INSTANCE (split), {SE, OBJECTS}, objects);
            from = from->next;
        }
        if (negate)
        {
            xaccSplitSetAmount (split, gnc_numeric_neg (xaccSplitGetAmount (split)));
            xaccSplitSetValue (split, gnc_numeric_neg (xaccSplitGetValue (split)));
        }
        xaccSplitSetReconcile (split, NREC);
    }
    xaccTransSetDatePostedGDate (copy, date);
    xaccTransSetDateEnteredSecs (copy, entered);
    xaccTransSetNum (copy, "");
    xaccTransSetDescription (copy, description.c_str ());
    set_string (inst (copy), {SE, "series"},
                get_string (inst (original), {SE, "series"}));
    set_guid (inst (copy), {SE, link}, xaccTransGetGUID (original));
    /* What takes back a transfer of VAT is one too, for the same period. */
    if (auto period {gnc_se_trans_get_vat_transfer (original)}; !period.empty ())
        set_string (inst (copy), {SE, "vat-transfer"}, period);
    xaccTransCommitEdit (copy);
    return copy;
}

GncSeCorrection
gnc_se_correct (Transaction* original, const GDate& date,
                const std::string& signature, const std::string& reason,
                bool with_replacement)
{
    auto fail = [] (const char* error)
    {
        return GncSeCorrection {false, error, nullptr, nullptr};
    };
    g_return_val_if_fail (original, fail ("No transaction."));
    Command command {xaccTransGetBook (original)};

    if (!gnc_se_trans_is_locked (original))
        return fail (_("Only a posted transaction is corrected with a "
                       "correcting entry. A preliminary transaction can be "
                       "changed as it is."));
    if (!g_date_valid (&date))
        return fail (_("The date is not valid."));
    if (gnc_se_date_is_locked (xaccTransGetBook (original), date))
        return fail (_("A correcting entry is dated in an open period."));
    auto who {trimmed (signature)};
    if (who.empty ())
        return fail (_("A correcting entry says who made it."));
    if (gnc_se_trans_get_correction (original))
        return fail (_("The transaction already has a correcting entry."));

    std::string old_description {view (xaccTransGetDescription (original))};
    /* Translators: a voucher number such as "A 12", then the
     * description of the transaction that is corrected. */
    auto text {g_strdup_printf (_("Correction of %s: %s"),
                                gnc_se_trans_get_voucher (original).c_str (),
                                old_description.c_str ())};
    std::string description {text};
    g_free (text);

    auto now {gnc_time (nullptr)};
    auto correction {copy_for_correction (original, date, now, true, "corrects",
                                          description)};
    if (!correction)
        return fail (_("The correcting entry could not be created."));
    xaccTransBeginEdit (correction);
    set_string (inst (correction), {SE, "signature"}, who);
    set_string (inst (correction), {SE, "reason"}, trimmed (reason));
    xaccTransCommitEdit (correction);

    /* The original points to its correcting entry. "reversed-by" is
     * the inherited slot, which the register uses to jump to it. */
    xaccTransBeginEdit (original);
    set_guid (inst (original), {SE, "corrected-by"},
              xaccTransGetGUID (correction));
    set_guid (inst (original), {"reversed-by"}, xaccTransGetGUID (correction));
    xaccTransCommitEdit (original);
    if (gnc_se_trans_get_correction (original) != correction)
    {
        xaccTransDestroy (correction);
        return fail (_("The correcting entry could not be created."));
    }

    {
        char date_text[MAX_DATE_LENGTH + 1] = "";
        qof_print_gdate (date_text, sizeof date_text, &date);
        auto event {text_printf (_("A correcting entry dated %s was created "
                                   "for %s (%s)."),
                                 date_text,
                                 gnc_se_trans_get_voucher (original).c_str (),
                                 old_description.c_str ())};
        if (auto why {trimmed (reason)}; !why.empty ())
            event += " " + text_printf (_("Reason: %s"), why.c_str ());
        history_append (xaccTransGetBook (original), "correction", who, event);
    }

    Transaction* replacement {nullptr};
    if (with_replacement)
        /* Entered a second later, so that the correcting entry gets the
         * lower number when the two are posted together. */
        replacement = copy_for_correction (original, date, now + 1, false,
                                           "replaces", old_description);
    return {true, "", correction, replacement};
}

/* When a correcting entry has been posted, says so in the notes of the
 * transaction it corrects, where the register and the reports show it. */
static void
note_correction (const Transaction* correction)
{
    auto original {gnc_se_trans_get_corrected (correction)};
    if (!original)
        return;

    char date[MAX_DATE_LENGTH + 1] = "";
    auto posted {xaccTransGetDatePostedGDate (correction)};
    qof_print_gdate (date, sizeof date, &posted);
    /* Translators: a voucher number such as "A 15", a date, and the
     * signature of who made the correction. */
    auto line {g_strdup_printf (_("Corrected by %s, dated %s, signed %s."),
                                gnc_se_trans_get_voucher (correction).c_str (),
                                date,
                                gnc_se_trans_get_signature (correction).c_str ())};
    std::string notes {view (xaccTransGetNotes (original))};
    if (!notes.empty ())
        notes += "\n";
    notes += line;
    g_free (line);
    xaccTransSetNotes (original, notes.c_str ());
}

/* ------------------------------------------------------------------ */
/* Locking                                                            */

static std::vector<Transaction*>
all_transactions (QofBook* book)
{
    std::vector<Transaction*> result;
    qof_collection_foreach (
        qof_book_get_collection (book, GNC_ID_TRANS),
        [] (QofInstance* instance, gpointer data)
        {
            static_cast<std::vector<Transaction*>*> (data)->push_back (
                GNC_TRANSACTION (instance));
        },
        &result);
    return result;
}

/* The order of entry. Transactions carry a running number from when
 * they were first saved in GnuCash SE. Those that have none (made in
 * another program) come first, by the time they say they were entered. */
static bool
entered_before (const Transaction* a, const Transaction* b)
{
    auto seq_a {get_int (inst (a), {SE, "seq"})};
    auto seq_b {get_int (inst (b), {SE, "seq"})};
    if ((seq_a > 0) != (seq_b > 0))
        return seq_a <= 0;
    if (seq_a != seq_b)
        return seq_a < seq_b;
    auto entered_a {xaccTransGetDateEntered (a)};
    auto entered_b {xaccTransGetDateEntered (b)};
    if (entered_a != entered_b)
        return entered_a < entered_b;
    return guid_compare (xaccTransGetGUID (a), xaccTransGetGUID (b)) < 0;
}

static std::string
describe (const Transaction* trans)
{
    char date[MAX_DATE_LENGTH + 1] = "";
    auto posted {xaccTransGetDatePostedGDate (trans)};
    qof_print_gdate (date, sizeof date, &posted);
    return std::string {date} + " " + std::string {view (xaccTransGetDescription (trans))};
}

static GncSeLockResult
lock_error (const char* format, ...) G_GNUC_PRINTF (1, 2);

static GncSeLockResult
lock_error (const char* format, ...)
{
    va_list args;
    va_start (args, format);
    auto text {g_strdup_vprintf (format, args)};
    va_end (args);
    GncSeLockResult result {false, 0, text};
    g_free (text);
    return result;
}

namespace
{
/* Where a series' period stands: the next number and the last hash. */
struct PeriodState
{
    int64_t next;
    std::string head;
};

using PeriodKey = std::pair<std::string, std::string>; /* series, period */
}

static PeriodState
read_period_state (const QofBook* book, const PeriodKey& key)
{
    Path base {SE, "series", key.first, "periods", key.second};
    auto next_path {base};
    next_path.push_back ("next");
    auto head_path {base};
    head_path.push_back ("head");

    PeriodState state {get_int (inst (book), next_path),
                       get_string (inst (book), head_path)};
    if (state.next < 1)
        state.next = 1;
    if (state.head.empty ())
        state.head = chain_start (book, key.first, key.second);
    return state;
}

static void
write_period_state (QofBook* book, const PeriodKey& key,
                    const PeriodState& state)
{
    Path base {SE, "series", key.first, "periods", key.second};
    auto next_path {base};
    next_path.push_back ("next");
    auto head_path {base};
    head_path.push_back ("head");
    set_int (inst (book), next_path, state.next);
    set_string (inst (book), head_path, state.head);
}

/* Locks one transaction as number state.next of its series' period. */
static bool
lock_transaction (Transaction* trans, const PeriodKey& key, PeriodState& state)
{
    auto number {state.next};
    auto voucher {format_voucher (key.first, number)};

    xaccTransBeginEdit (trans);
    std::string former_num {view (xaccTransGetNum (trans))};
    if (!former_num.empty ())
        set_string (inst (trans), {SE, "former-num"}, former_num);
    set_string (inst (trans), {SE, "series"}, key.first);
    set_string (inst (trans), {SE, "period"}, key.second);
    set_int (inst (trans), {SE, "number"}, number);
    set_kvp<Time64> (inst (trans), Time64 {gnc_time (nullptr)},
                                       {SE, "locked-at"});
    xaccTransSetNum (trans, voucher.c_str ());
    if (!xaccTransGetReadOnly (trans))
    {
        /* Translators: %s is a voucher number such as "A 12". */
        auto reason {g_strdup_printf (_("Posted in GnuCash SE as %s. Correct it "
                                        "with a correcting entry."),
                                      voucher.c_str ())};
        xaccTransSetReadOnly (trans, reason);
        g_free (reason);
    }
    auto hash {chain_next (state.head, trans)};
    set_string (inst (trans), {SE, "hash"}, hash);
    xaccTransCommitEdit (trans);

    if (gnc_se_trans_get_number (trans) != number)
        return false; /* The guard refused, which it should not. */
    state.next = number + 1;
    state.head = hash;
    if (auto built {register_if_built (xaccTransGetBook (trans))})
        built->open.erase (*xaccTransGetGUID (trans));
    note_correction (trans);
    return true;
}

/* The series as it will be when something is locked: a book without
 * series gets the default one. */
static std::optional<GncSeSeries>
effective_series (const QofBook* book, const std::string& code)
{
    if (auto series {find_series (book, code)})
        return series;
    if (code == DEFAULT_SERIES && gnc_se_book_get_series (book).empty ())
        return GncSeSeries {DEFAULT_SERIES, _("Vouchers"),
                            GncSePeriodType::FISCAL_YEAR};
    return std::nullopt;
}

static GncSeLockPlan
plan_error (const char* format, ...) G_GNUC_PRINTF (1, 2);

static GncSeLockPlan
plan_error (const char* format, ...)
{
    va_list args;
    va_start (args, format);
    auto text {g_strdup_vprintf (format, args)};
    va_end (args);
    GncSeLockPlan plan {false, text, 0, {}};
    g_free (text);
    return plan;
}

/* Finds what locking through @a date would lock, in the order to lock
 * it, and makes sure that all of it can be locked. Changes nothing. */
static GncSeLockPlan
make_plan (QofBook* book, const GDate& date,
           std::vector<Transaction*>& to_lock, std::vector<PeriodKey>& keys)
{
    if (!g_date_valid (&date))
        return plan_error ("%s", _("The date is not valid."));
    GDate today;
    gnc_gdate_set_today (&today);
    if (g_date_compare (&date, &today) > 0)
        return plan_error ("%s", _("A period cannot be locked before it has "
                                   "ended: the date is after today."));
    auto lock_date {gnc_se_book_get_lock_date (book)};
    if (lock_date && g_date_compare (&date, &*lock_date) <= 0)
        return plan_error ("%s", _("The book is already locked through that "
                                   "date. The lock date can only be moved "
                                   "forward."));

    for (auto trans : unposted_transactions (book))
    {
        if (!is_entry (trans))
            continue;
        auto posted {xaccTransGetDatePostedGDate (trans)};
        if (g_date_compare (&posted, &date) > 0)
            continue;
        if (lock_date && g_date_compare (&posted, &*lock_date) <= 0)
            return plan_error (_("There is a preliminary transaction in the "
                                 "period that is already locked: %s. Move it "
                                 "to an open period or delete it."),
                               describe (trans).c_str ());
        if (!xaccTransIsBalanced (trans))
            return plan_error (_("A transaction is not balanced: %s."),
                               describe (trans).c_str ());
        for (auto split : get_splits (trans, true))
            if (!xaccSplitGetAccount (split))
                return plan_error (_("A transaction has a split without an "
                                     "account: %s."),
                                   describe (trans).c_str ());
        to_lock.push_back (trans);
    }
    std::stable_sort (to_lock.begin (), to_lock.end (), entered_before);

    GncSeLockPlan plan {true, "", static_cast<int> (to_lock.size ()), {}};
    std::map<PeriodKey, size_t> group_index;
    keys.reserve (to_lock.size ());
    for (auto trans : to_lock)
    {
        auto series {effective_series (book, gnc_se_trans_get_series (trans))};
        if (!series)
            return plan_error (_("A transaction is in a voucher series that "
                                 "the book does not have: %s."),
                               describe (trans).c_str ());
        keys.emplace_back (series->code,
                           gnc_se_book_get_period (
                               book, *series,
                               xaccTransGetDatePostedGDate (trans)));
        auto [iter, inserted] = group_index.try_emplace (keys.back (),
                                                         plan.groups.size ());
        if (inserted)
            plan.groups.push_back ({keys.back ().first, keys.back ().second, 0,
                                    read_period_state (book, keys.back ()).next});
        ++plan.groups[iter->second].count;
    }
    return plan;
}

GncSeLockPlan
gnc_se_plan_lock (QofBook* book, const GDate& date)
{
    g_return_val_if_fail (book, plan_error ("No book."));
    std::vector<Transaction*> to_lock;
    std::vector<PeriodKey> keys;
    return make_plan (book, date, to_lock, keys);
}

GncSeLockResult
gnc_se_lock_through (QofBook* book, const GDate& date,
                     const std::string& signature)
{
    g_return_val_if_fail (book, lock_error ("No book."));

    Command command {book};
    /* What has happened to the accounts is recorded before the lock is. */
    gnc_se_history_sync (book);

    std::vector<Transaction*> to_lock;
    std::vector<PeriodKey> keys;
    auto plan {make_plan (book, date, to_lock, keys)};
    if (!plan.ok)
        return {false, 0, plan.error};

    BookEdit edit {book};
    if (gnc_se_book_get_series (book).empty ())
        gnc_se_book_add_series (book, DEFAULT_SERIES, _("Vouchers"),
                                GncSePeriodType::FISCAL_YEAR);

    /* The book gets the fiscal years of what is locked. They are the
     * years the plan worked out, so the periods stay the same. */
    migrate_fiscal_years (book);
    if (!to_lock.empty ())
    {
        auto earliest {date};
        for (auto trans : to_lock)
        {
            auto posted {xaccTransGetDatePostedGDate (trans)};
            if (g_date_compare (&posted, &earliest) < 0)
                earliest = posted;
        }
        ensure_fiscal_year (book, earliest);
    }
    ensure_fiscal_year (book, date);

    std::map<PeriodKey, PeriodState> states;
    int locked = 0;
    bool failed = false;
    lock_in_progress = true;
    for (size_t i = 0; i < to_lock.size () && !failed; ++i)
    {
        auto [iter, inserted] = states.try_emplace (keys[i]);
        if (inserted)
            iter->second = read_period_state (book, keys[i]);
        if (lock_transaction (to_lock[i], keys[i], iter->second))
            ++locked;
        else
            failed = true;
    }
    lock_in_progress = false;

    /* Record what was numbered even if something went wrong, so that
     * the series stay consistent with their transactions. */
    for (const auto& [key, state] : states)
        write_period_state (book, key, state);
    mark_book (book);
    if (failed)
    {
        auto result {lock_error ("%s", _("A transaction could not be locked. "
                                         "The lock date was not moved."))};
        result.locked = locked;
        return result;
    }

    set_kvp<GDate> (inst (book), date, {SE, "lock-date"});

    char date_text[MAX_DATE_LENGTH + 1] = "";
    qof_print_gdate (date_text, sizeof date_text, &date);
    std::string numbered;
    for (const auto& group : plan.groups)
    {
        PeriodKey key {group.series, group.period};
        auto last {group.first_number + group.count - 1};
        if (!numbered.empty ())
            numbered += "; ";
        /* Series and period, first and last number, and the start of
         * the hash of the last one. */
        numbered += group.series + " " + group.period + ": " +
            std::to_string (group.first_number) + "-" + std::to_string (last) +
            " [" + states[key].head.substr (0, 16) + "]";
    }
    history_append (book, "lock", trimmed (signature),
                    numbered.empty ()
                    ? text_printf (_("The book was posted through %s. No "
                                     "transactions were numbered."), date_text)
                    : text_printf (_("The book was posted through %s. "
                                     "Numbered: %s."),
                                   date_text, numbered.c_str ()));
    return {true, locked, ""};
}

static void
migrate_fiscal_years (QofBook* book)
{
    auto lock_date {gnc_se_book_get_lock_date (book)};
    if (!lock_date || !child_keys (inst (book), {SE, FISCAL_YEARS}).empty ())
        return;

    auto earliest {*lock_date};
    for (auto trans : all_transactions (book))
    {
        if (!gnc_se_trans_is_locked (trans))
            continue;
        auto posted {xaccTransGetDatePostedGDate (trans)};
        if (g_date_valid (&posted) && g_date_compare (&posted, &earliest) < 0)
            earliest = posted;
    }
    ensure_fiscal_year (book, earliest);
    ensure_fiscal_year (book, *lock_date);
}

GncSeLockResult
gnc_se_close_fiscal_year (QofBook* book, const GDate& date,
                          const std::string& signature)
{
    g_return_val_if_fail (book, lock_error ("No book."));
    Command command {book};
    if (!g_date_valid (&date))
        return lock_error ("%s", _("The date is not valid."));
    auto who {trimmed (signature)};
    if (who.empty ())
        return lock_error ("%s", _("Closing a fiscal year takes a signature."));

    BookEdit edit {book};
    migrate_fiscal_years (book);
    auto year {gnc_se_book_get_fiscal_year (book, date)};
    if (year.closed)
        return lock_error (_("Fiscal year %s is already closed."),
                           year.key.c_str ());
    GDate today;
    gnc_gdate_set_today (&today);
    if (g_date_compare (&year.end, &today) > 0)
        return lock_error (_("Fiscal year %s has not ended yet."),
                           year.key.c_str ());

    ensure_fiscal_year (book, date);
    for (const auto& other : gnc_se_book_get_fiscal_years (book))
        if (!other.closed && g_date_compare (&other.start, &year.start) < 0)
            return lock_error (_("Fiscal year %s is still open. Close it "
                                 "first."), other.key.c_str ());

    int locked = 0;
    auto lock_date {gnc_se_book_get_lock_date (book)};
    if (!lock_date || g_date_compare (&*lock_date, &year.end) < 0)
    {
        auto result {gnc_se_lock_through (book, year.end, who)};
        if (!result.ok)
            return result;
        locked = result.locked;
    }

    set_kvp<Time64> (
        inst (book), Time64 {gnc_time (nullptr)},
        {SE, FISCAL_YEARS, year.key, "closed-at"});
    set_string (inst (book), {SE, FISCAL_YEARS, year.key, "closed-by"}, who);
    history_append (book, "fiscal-year", who,
                    text_printf (_("Fiscal year %s, %s to %s, was closed."),
                                 year.key.c_str (),
                                 shown_date (year.start).c_str (),
                                 shown_date (year.end).c_str ()));
    return {true, locked, ""};
}

/* ------------------------------------------------------------------ */
/* Deadlines                                                          */

/* The last day on which a transaction dated @a posted may be posted. */
static GDate
deadline (const Transaction* trans, GDate posted, GncSeDeferral deferral)
{
    auto splits {get_splits (trans, true)};
    bool cash {std::any_of (splits.begin (), splits.end (),
                            [] (const Split* split)
                            {
                                auto account {xaccSplitGetAccount (split)};
                                return account &&
                                    xaccAccountGetType (account) == ACCT_TYPE_CASH;
                            })};
    GDate due {posted};
    if (cash)
    {
        /* The next working day (5 kap. 2 § BFL, BFNAR 2013:2 point 3.1). */
        do
            g_date_add_days (&due, 1);
        while (g_date_get_weekday (&due) == G_DATE_SATURDAY ||
               g_date_get_weekday (&due) == G_DATE_SUNDAY);
        return due;
    }
    /* 50 days after the end of the month or quarter (points 3.6, 3.7). */
    int month = g_date_get_month (&posted);
    if (deferral == GncSeDeferral::QUARTER)
        month = (month - 1) / 3 * 3 + 3;
    g_date_set_dmy (&due, 1, static_cast<GDateMonth> (month),
                    g_date_get_year (&posted));
    g_date_set_day (&due, g_date_get_days_in_month (g_date_get_month (&due),
                                                    g_date_get_year (&due)));
    g_date_add_days (&due, 50);
    return due;
}

GncSeOverdue
gnc_se_overdue (QofBook* book, const GDate& today)
{
    GncSeOverdue result {0, 0, std::nullopt};
    g_return_val_if_fail (book && g_date_valid (&today), result);

    auto deferral {gnc_se_book_get_deferral (book)};
    for (auto trans : unposted_transactions (book))
    {
        if (!is_entry (trans))
            continue;
        auto posted {xaccTransGetDatePostedGDate (trans)};
        if (!g_date_valid (&posted))
            continue;
        auto due {deadline (trans, posted, deferral)};
        if (g_date_compare (&due, &today) >= 0)
            continue;
        /* A cash transaction's deadline is at most three days away. */
        if (g_date_days_between (&posted, &due) <= 3)
            ++result.cash;
        else
            ++result.other;
        if (!result.oldest || g_date_compare (&posted, &*result.oldest) < 0)
            result.oldest = posted;
    }
    return result;
}

/* ------------------------------------------------------------------ */
/* Processing history                                                 */

static const char* HISTORY = "history";

/* True while the history is being written, so that what the writing
 * itself sets off is not recorded. */
static bool history_busy = false;

static std::string
history_chain_start (const QofBook* book)
{
    std::string text;
    put (text, "gnc-se-history-1");
    put (text, guid_string (qof_book_get_guid (book)));
    return sha256 (text);
}

static std::string
history_chain_next (const std::string& previous, const GncSeEvent& event)
{
    std::string text;
    put (text, "gnc-se-event-1");
    put (text, previous);
    put (text, std::to_string (event.number));
    put (text, std::to_string (event.time));
    put (text, event.type);
    put (text, event.signature);
    put (text, event.text);
    return sha256 (text);
}

static Path
event_path (int64_t number, const char* field)
{
    return {SE, HISTORY, "events", std::to_string (number), field};
}

static bool
history_started (const QofBook* book)
{
    return get_int (inst (book), {SE, HISTORY, "next"}) > 0;
}

/* --- Where the history is kept ---------------------------------------
 *
 * In the book's slots, or in a store that the backend has given the
 * book (design 06). The functions below are the only ones that know. */

static const char* STORE_KEY = "gnc-se-history-store";

static GncSeHistoryStore*
store_of (const QofBook* book)
{
    auto holder {static_cast<std::shared_ptr<GncSeHistoryStore>*> (
        qof_book_get_data (book, STORE_KEY))};
    return holder ? holder->get () : nullptr;
}

static std::optional<GncSeStoredEvent>
slot_event (const QofBook* book, int64_t number)
{
    auto hash {get_string (inst (book), event_path (number, "hash"))};
    if (hash.empty ())
        return std::nullopt;
    auto time {get_kvp<Time64> (inst (book), event_path (number, "time"))};
    return GncSeStoredEvent {
        {number, time ? time->t : 0,
         get_string (inst (book), event_path (number, "type")),
         get_string (inst (book), event_path (number, "signature")),
         get_string (inst (book), event_path (number, "text"))},
        hash};
}

static void
set_slot_event (QofBook* book, const GncSeStoredEvent& stored)
{
    auto number {stored.event.number};
    set_kvp<Time64> (inst (book), Time64 {stored.event.time},
                     event_path (number, "time"));
    set_string (inst (book), event_path (number, "type"), stored.event.type);
    set_string (inst (book), event_path (number, "signature"),
                stored.event.signature);
    set_string (inst (book), event_path (number, "text"), stored.event.text);
    set_string (inst (book), event_path (number, "hash"), stored.hash);
}

static void
delete_slot_event (QofBook* book, int64_t number)
{
    for (auto field : {"time", "type", "signature", "text", "hash"})
        delete_kvp (inst (book), event_path (number, field));
}

/* The event with that number, if it is there. */
static std::optional<GncSeStoredEvent>
history_event (const QofBook* book, int64_t number)
{
    if (auto store {store_of (book)})
        return store->event (number);
    return slot_event (book, number);
}

static Path
watched_path (const std::string& kind, const std::string& key,
              const char* field)
{
    return {SE, HISTORY, kind, key, field};
}

static std::optional<GncSeWatched>
slot_watched (const QofBook* book, const std::string& kind,
              const std::string& key)
{
    auto state {get_string (inst (book), watched_path (kind, key, "state"))};
    if (state.empty ())
        return std::nullopt;
    return GncSeWatched {
        state, get_string (inst (book), watched_path (kind, key, "text"))};
}

static void
set_slot_watched (QofBook* book, const std::string& kind,
                  const std::string& key, const GncSeWatched& watched)
{
    set_string (inst (book), watched_path (kind, key, "state"), watched.state);
    set_string (inst (book), watched_path (kind, key, "text"), watched.text);
}

static void
delete_slot_watched (QofBook* book, const std::string& kind,
                     const std::string& key)
{
    delete_kvp (inst (book), watched_path (kind, key, "state"));
    delete_kvp (inst (book), watched_path (kind, key, "text"));
}

static std::optional<GncSeWatched>
history_watched (const QofBook* book, const std::string& kind,
                 const std::string& key)
{
    if (auto store {store_of (book)})
        return store->watched (kind, key);
    return slot_watched (book, kind, key);
}

static void
history_set_watched (QofBook* book, const std::string& kind,
                     const std::string& key, const GncSeWatched& watched)
{
    if (auto store {store_of (book)})
        store->set_watched (kind, key, watched);
    else
        set_slot_watched (book, kind, key, watched);
}

static void
history_erase_watched (QofBook* book, const std::string& kind,
                       const std::string& key)
{
    if (auto store {store_of (book)})
        store->erase_watched (kind, key);
    else
        delete_slot_watched (book, kind, key);
}

static std::vector<std::string>
history_watched_keys (const QofBook* book, const std::string& kind)
{
    if (auto store {store_of (book)})
        return store->watched_keys (kind);
    return child_keys (inst (book), {SE, HISTORY, kind});
}

static void
write_event (QofBook* book, const char* type, const std::string& signature,
             const std::string& text)
{
    auto number {std::max<int64_t> (get_int (inst (book),
                                             {SE, HISTORY, "next"}), 1)};
    auto previous {get_string (inst (book), {SE, HISTORY, "head"})};
    if (previous.empty ())
        previous = history_chain_start (book);

    GncSeEvent event {number, gnc_time (nullptr), type,
                      signature.empty () ? current_actor : signature, text};
    GncSeStoredEvent stored {event, history_chain_next (previous, event)};
    if (auto store {store_of (book)})
        store->append (stored);
    else
        set_slot_event (book, stored);
    /* The position in the chain is always in the book. */
    set_int (inst (book), {SE, HISTORY, "next"}, number + 1);
    set_string (inst (book), {SE, HISTORY, "head"}, stored.hash);
}

static std::string
account_name (const Account* account)
{
    std::string code {view (xaccAccountGetCode (account))};
    std::string name {view (xaccAccountGetName (account))};
    return code.empty () ? name : code + " " + name;
}

/* Whether the account is one of the book's own: not the root, and not
 * in the tree of scheduled-transaction templates or in a loose tree. */
static bool
account_is_watched (QofBook* book, const Account* account)
{
    if (gnc_account_is_root (account))
        return false;
    auto top {gnc_account_get_root (const_cast<Account*> (account))};
    return top == gnc_book_get_root_account (book);
}

static GncSeWatched
watched_account (const Account* account)
{
    auto parent {gnc_account_get_parent (account)};
    auto type {xaccAccountGetType (account)};

    std::string state;
    put (state, view (xaccAccountTypeEnumAsString (type)));
    put (state, view (xaccAccountGetCode (account)));
    put (state, view (xaccAccountGetName (account)));
    put (state, parent ? guid_string (xaccAccountGetGUID (parent)) : "");

    auto name {account_name (account)};
    auto text {parent && !gnc_account_is_root (parent)
               /* Translators: an account, its type, and the account it
                * lies under: "1930 Bank (Bank), under 19 Cash". */
               ? text_printf (_("%s (%s), under %s"), name.c_str (),
                              xaccAccountGetTypeStr (type),
                              account_name (parent).c_str ())
               : text_printf ("%s (%s)", name.c_str (),
                              xaccAccountGetTypeStr (type))};
    /* Only where there are any, so that an account without them is what
     * it was to a history that began before there were such codes. */
    if (auto box {gnc_se_account_get_vat_box (account)}; !box.empty ())
    {
        put (state, "vat-box");
        put (state, box);
        /* Translators: a box of the VAT return, after an account. */
        text += text_printf (_(", VAT box %s"), box.c_str ());
    }
    if (auto code {gnc_se_account_get_reporting_code (account)}; !code.empty ())
    {
        put (state, "reporting-code");
        put (state, code);
        /* Translators: the codes of an account in tax forms, after it. */
        text += text_printf (_(", reporting code %s"), code.c_str ());
    }
    if (auto names {get_string (inst (account), {SE, "earlier-names"})};
        !names.empty ())
    {
        put (state, "earlier-names");
        put (state, names);
        /* What somebody else wrote there may be no list at all. */
        if (auto list {gnc_se_account_get_earlier_names (account)};
            !list.empty ())
            /* Translators: the name that an account had, and the first day
             * that it had another one, after the account. */
            text += text_printf (_(", named %s before %s"),
                                 list.back ().name.c_str (),
                                 list.back ().until.c_str ());
    }
    if (auto left {gnc_se_account_get_left_chart (account)}; !left.empty ())
    {
        put (state, "left-chart");
        put (state, left);
        /* Translators: the first day that an account is not in the chart
         * of accounts, after the account. */
        text += text_printf (_(", not in the chart from %s"), left.c_str ());
        if (auto by {gnc_se_account_get_replaced_by (account)}; !by.empty ())
        {
            put (state, "replaced-by");
            put (state, by);
            GncGUID guid;
            auto other {string_to_guid (by.c_str (), &guid)
                        ? xaccAccountLookup (&guid, gnc_account_get_book (account))
                        : nullptr};
            if (other)
                /* Translators: the account that took the place of another
                 * one, after that one. */
                text += text_printf (_(", replaced by %s"),
                                     account_name (other).c_str ());
        }
    }
    return {state, text};
}

static GncSeWatched
watched_tax_table (const GncTaxTable* table)
{
    std::vector<std::pair<std::string, std::string>> entries; /* state, text */
    for (auto node = gncTaxTableGetEntries (table); node; node = node->next)
    {
        auto entry {static_cast<GncTaxTableEntry*> (node->data)};
        auto account {gncTaxTableEntryGetAccount (entry)};
        auto percent {gncTaxTableEntryGetType (entry) == GNC_AMT_TYPE_PERCENT};
        auto amount {gncTaxTableEntryGetAmount (entry)};

        std::string state;
        put (state, account ? guid_string (xaccAccountGetGUID (account)) : "");
        put (state, percent ? "percent" : "value");
        put (state, numeric_string (amount));
        auto text {text_printf (percent ? "%s %g %%" : "%s %g",
                                account ? account_name (account).c_str () : "",
                                gnc_numeric_to_double (amount))};
        entries.emplace_back (state, text);
    }
    std::sort (entries.begin (), entries.end ());

    GncSeWatched result;
    std::string name {view (gncTaxTableGetName (table))};
    put (result.state, name);
    result.text = name + ":";
    for (const auto& [state, text] : entries)
    {
        put (result.state, state);
        result.text += " " + text + ";";
    }
    return result;
}

/* Compares one account or tax table with what the history knows about
 * it, records the difference and remembers the new state. With @a log
 * false the state is only remembered. */
static void
sync_watched (QofBook* book, const char* kind, const GncGUID* guid,
              const GncSeWatched* now, bool log, const char* added,
              const char* changed, const char* removed)
{
    auto key {guid_string (guid)};
    auto old {history_watched (book, kind, key)};

    if (!now)
    {
        if (!old)
            return;
        history_erase_watched (book, kind, key);
        if (log)
            write_event (book, kind, "", text_printf (removed, old->text.c_str ()));
        return;
    }
    if (old && now->state == old->state)
        return;
    history_set_watched (book, kind, key, *now);
    if (!log)
        return;
    write_event (book, kind, "",
                 !old
                 ? text_printf (added, now->text.c_str ())
                 : text_printf (changed, old->text.c_str (), now->text.c_str ()));
}

static void
sync_account (QofBook* book, const Account* account, bool gone, bool log)
{
    GncSeWatched now;
    /* An account that is being set up counts once it has a name. */
    bool present {!gone && account_is_watched (book, account) &&
                  !view (xaccAccountGetName (account)).empty ()};
    if (present)
        now = watched_account (account);
    sync_watched (book, "account", xaccAccountGetGUID (account),
                  present ? &now : nullptr, log,
                  _("Account added: %s."),
                  _("Account changed: %s is now %s."),
                  _("Account removed: %s."));
}

/* A tax table that is a copy made for a posted invoice is not one the
 * user changes. */
static void
sync_tax_table (QofBook* book, const GncTaxTable* table, bool gone, bool log)
{
    if (gncTaxTableGetParent (table))
        return;
    /* A table that is being set up counts once it has a name. */
    if (!gone && view (gncTaxTableGetName (table)).empty ())
        return;
    GncSeWatched now;
    if (!gone)
        now = watched_tax_table (table);
    sync_watched (book, "tax-table", qof_instance_get_guid (table),
                  gone ? nullptr : &now, log,
                  _("Tax table added: %s"),
                  _("Tax table changed: %s is now %s"),
                  _("Tax table removed: %s"));
}

static std::string
program_text ()
{
    return std::string {"GnuCash SE "} + gnc_version () + " (" +
        gnc_build_id () + ")";
}

/* Brings what the history knows up to date with the whole book. */
static void
sync_everything (QofBook* book, bool log)
{
    auto program {program_text ()};
    if (get_string (inst (book), {SE, HISTORY, "program"}) != program)
    {
        set_string (inst (book), {SE, HISTORY, "program"}, program);
        if (log)
            write_event (book, "program", "",
                         text_printf (_("The book is now kept with %s."),
                                      program.c_str ()));
    }

    std::vector<std::string> seen;
    gnc_account_foreach_descendant (
        gnc_book_get_root_account (book), [&] (Account* account)
        {
            seen.push_back (guid_string (xaccAccountGetGUID (account)));
            sync_account (book, account, false, log);
        });
    std::sort (seen.begin (), seen.end ());
    for (const auto& key : history_watched_keys (book, "account"))
        if (!std::binary_search (seen.begin (), seen.end (), key))
        {
            GncGUID guid;
            if (string_to_guid (key.c_str (), &guid))
                sync_watched (book, "account", &guid, nullptr, log, "", "",
                              _("Account removed: %s."));
        }

    seen.clear ();
    for (auto node = gncTaxTableGetTables (book); node; node = node->next)
    {
        auto table {static_cast<GncTaxTable*> (node->data)};
        if (gncTaxTableGetParent (table))
            continue;
        seen.push_back (guid_string (qof_instance_get_guid (table)));
        sync_tax_table (book, table, false, log);
    }
    std::sort (seen.begin (), seen.end ());
    for (const auto& key : history_watched_keys (book, "tax-table"))
        if (!std::binary_search (seen.begin (), seen.end (), key))
        {
            GncGUID guid;
            if (string_to_guid (key.c_str (), &guid))
                sync_watched (book, "tax-table", &guid, nullptr, log, "", "",
                              _("Tax table removed: %s"));
        }
}

/* The first entry: from here on changes are recorded. */
static void
history_start (QofBook* book)
{
    sync_everything (book, false);
    auto accounts {history_watched_keys (book, "account").size ()};
    auto tables {history_watched_keys (book, "tax-table").size ()};
    write_event (book, "start", "",
                 text_printf (_("The processing history starts. The book is "
                                "kept with %s and has %d accounts and %d tax "
                                "tables."),
                              program_text ().c_str (),
                              static_cast<int> (accounts),
                              static_cast<int> (tables)));
}

static void
history_append (QofBook* book, const char* type, const std::string& signature,
                const std::string& text)
{
    auto was_busy {history_busy};
    history_busy = true;
    {
        BookEdit edit {book};
        if (!history_started (book))
            history_start (book);
        write_event (book, type, signature, text);
    }
    history_busy = was_busy;
}

void
gnc_se_history_record (QofBook* book, const char* type, const std::string& text)
{
    g_return_if_fail (book && type);
    history_append (book, type, "", text);
}

void
gnc_se_history_sync (QofBook* book)
{
    g_return_if_fail (book);
    if (history_busy || !gnc_se_book_is_se (book) ||
        qof_book_is_readonly (book) || qof_book_shutting_down (book))
        return;

    history_busy = true;
    {
        BookEdit edit {book};
        if (history_started (book))
            sync_everything (book, true);
        else
            history_start (book);
    }
    history_busy = false;
}

void
gnc_se_history_hold (QofBook* book)
{
    g_return_if_fail (book);
    history_busy = true;
}

void
gnc_se_history_release (QofBook* book, const std::string& text, const char* type)
{
    g_return_if_fail (book && type);
    history_busy = true;
    if (gnc_se_book_is_se (book) && !qof_book_is_readonly (book))
    {
        BookEdit edit {book};
        /* What is in the book now is what the history knows of; nothing
         * of it is recorded again by the next sync. */
        if (history_started (book))
            sync_everything (book, false);
        else
            history_start (book);
        write_event (book, type, "", text);
    }
    history_busy = false;
}

/* Records a change of an account or a tax table as it happens. */
static void
history_event_handler (QofInstance* entity, QofEventId event_type,
                       gpointer handler_data, gpointer event_data)
{
    if (history_busy || !(event_type & (QOF_EVENT_MODIFY | QOF_EVENT_DESTROY)))
        return;
    bool is_account = GNC_IS_ACCOUNT (entity) != 0;
    if (!is_account && !GNC_IS_TAXTABLE (entity))
        return;
    auto book {qof_instance_get_book (entity)};
    if (!book || qof_book_shutting_down (book) || qof_book_is_readonly (book) ||
        qof_session_load_in_progress () || !history_started (book))
        return;

    bool gone {(event_type & QOF_EVENT_DESTROY) != 0};
    history_busy = true;
    {
        BookEdit edit {book};
        if (is_account)
            sync_account (book, GNC_ACCOUNT (entity), gone, true);
        else
            sync_tax_table (book, GNC_TAXTABLE (entity), gone, true);
    }
    history_busy = false;
}

static void
history_watch (bool on)
{
    static gint handler_id = 0;
    if (on && !handler_id)
        handler_id = qof_event_register_handler (history_event_handler, nullptr);
    else if (!on && handler_id)
    {
        qof_event_unregister_handler (handler_id);
        handler_id = 0;
    }
}

std::shared_ptr<GncSeHistoryStore>
gnc_se_book_get_history_store (const QofBook* book)
{
    g_return_val_if_fail (book, nullptr);
    auto holder {static_cast<std::shared_ptr<GncSeHistoryStore>*> (
        qof_book_get_data (book, STORE_KEY))};
    return holder ? *holder : nullptr;
}

/* Replaces the book's store; nothing is moved. */
static void
attach_store (QofBook* book, std::shared_ptr<GncSeHistoryStore> store)
{
    delete static_cast<std::shared_ptr<GncSeHistoryStore>*> (
        qof_book_get_data (book, STORE_KEY));
    qof_book_set_data_fin (
        book, STORE_KEY,
        store ? new std::shared_ptr<GncSeHistoryStore> {std::move (store)}
              : nullptr,
        [] (QofBook*, gpointer, gpointer data)
        {
            delete static_cast<std::shared_ptr<GncSeHistoryStore>*> (data);
        });
}

void
gnc_se_book_set_history_store (QofBook* book,
                               std::shared_ptr<GncSeHistoryStore> store)
{
    g_return_if_fail (book && store);

    /* Move what the slots hold. With nothing there, the book is left
     * untouched: it may be one that is being loaded. */
    auto next {get_int (inst (book), {SE, HISTORY, "next"})};
    std::vector<GncSeStoredEvent> events;
    for (int64_t number = 1; number < next; ++number)
        if (auto stored {slot_event (book, number)})
            events.push_back (*stored);
    auto accounts {child_keys (inst (book), {SE, HISTORY, "account"})};
    auto tables {child_keys (inst (book), {SE, HISTORY, "tax-table"})};
    if (!events.empty () || !accounts.empty () || !tables.empty ())
    {
        /* The book is not saved here: this is called while a backend
         * saves or loads the book, and it writes the book itself. */
        for (const auto& stored : events)
        {
            /* The store may already have it: a book whose history was
             * moved but which was not saved afterwards. */
            if (!store->event (stored.event.number))
                store->append (stored);
            delete_slot_event (book, stored.event.number);
        }
        for (auto kind : {"account", "tax-table"})
            for (const auto& key :
                 std::string_view {kind} == "account" ? accounts : tables)
            {
                if (auto watched {slot_watched (book, kind, key)})
                    store->set_watched (kind, key, *watched);
                delete_slot_watched (book, kind, key);
            }
        qof_instance_set_dirty (inst (book));
    }
    attach_store (book, std::move (store));
}

void
gnc_se_history_to_book (QofBook* book)
{
    g_return_if_fail (book);
    auto store {gnc_se_book_get_history_store (book)};
    if (!store)
        return;
    /* The book is not saved here; whoever asked for this saves it. */
    for (const auto& stored : store->events ())
        set_slot_event (book, stored);
    for (auto kind : {"account", "tax-table"})
        for (const auto& key : store->watched_keys (kind))
            if (auto watched {store->watched (kind, key)})
                set_slot_watched (book, kind, key, *watched);
    qof_instance_set_dirty (inst (book));
    attach_store (book, nullptr);
}

void
gnc_se_set_actor (const std::string& actor)
{
    current_actor = trimmed (actor);
}

const std::string&
gnc_se_get_actor ()
{
    return current_actor;
}

bool
gnc_se_command_begin (QofBook* book)
{
    g_return_val_if_fail (book, false);
    auto store {store_of (book)};
    return store ? store->begin () : true;
}

bool
gnc_se_command_commit (QofBook* book)
{
    g_return_val_if_fail (book, false);
    auto store {store_of (book)};
    return store ? store->commit () : true;
}

bool
gnc_se_command_rollback (QofBook* book)
{
    g_return_val_if_fail (book, false);
    auto store {store_of (book)};
    return store ? store->rollback () : true;
}

std::vector<GncSeEvent>
gnc_se_book_get_history (const QofBook* book)
{
    std::vector<GncSeEvent> events;
    g_return_val_if_fail (book, events);
    if (auto store {store_of (book)})
    {
        for (const auto& stored : store->events ())
            events.push_back (stored.event);
        return events;
    }
    auto next {get_int (inst (book), {SE, HISTORY, "next"})};
    for (int64_t number = 1; number < next; ++number)
        if (auto stored {slot_event (book, number)})
            events.push_back (stored->event);
    return events;
}

static const char*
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
    case GncSeIssueType::UNLOCKED_BEFORE_LOCK_DATE:
        return "preliminary-in-locked-period";
    case GncSeIssueType::CORRECTION_WITHOUT_ORIGINAL:
        return "correction-without-original";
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

void
gnc_se_history_record_issues (QofBook* book,
                              const std::vector<GncSeIssue>& issues)
{
    g_return_if_fail (book);
    if (!gnc_se_book_is_se (book) || qof_book_is_readonly (book))
        return;

    std::string list;
    for (const auto& found : issues)
    {
        if (!list.empty ())
            list += "; ";
        list += issue_code (found.type);
        if (!found.series.empty ())
            list += " " + found.series + " " + found.period;
        else if (!found.period.empty ())
            list += " " + found.period;
        if (found.number > 0)
            list += " " + std::to_string (found.number);
        if (!guid_equal (&found.guid, guid_null ()))
            list += " " + guid_string (&found.guid);
    }
    /* The same findings are recorded once, not every time they are
     * found again. */
    auto digest {issues.empty () ? std::string {} : sha256 (list)};
    if (digest == get_string (inst (book), {SE, HISTORY, "last-check"}))
        return;

    BookEdit edit {book};
    history_append (book, "check", "",
                    issues.empty ()
                    ? std::string {_("The check of the voucher series finds "
                                     "nothing wrong any more.")}
                    : text_printf (_("The check of the voucher series found "
                                     "%d things wrong: %s"),
                                   static_cast<int> (issues.size ()),
                                   list.c_str ()));
    set_string (inst (book), {SE, HISTORY, "last-check"}, digest);
}

static std::string
time_text (time64 time)
{
    if (!time)
        return "-";
    auto text {gnc_print_time64 (time, "%Y-%m-%d %H:%M:%S")};
    std::string result {text ? text : ""};
    g_free (text);
    return result;
}

std::string
gnc_se_history_text (QofBook* book)
{
    g_return_val_if_fail (book, "");
    gnc_se_history_sync (book);

    std::string out;
    out += _("Processing history");
    out += "\n";
    out += text_printf (_("Book %s. Produced %s with %s."),
                        guid_string (qof_book_get_guid (book)).c_str (),
                        time_text (gnc_time (nullptr)).c_str (),
                        program_text ().c_str ());
    out += "\n\n";
    out += _("Entries: number, time, kind, signature, what happened");
    out += "\n";
    for (const auto& event : gnc_se_book_get_history (book))
        out += std::to_string (event.number) + "\t" + time_text (event.time) +
            "\t" + event.type + "\t" +
            (event.signature.empty () ? "-" : event.signature) + "\t" +
            event.text + "\n";

    out += "\n";
    out += _("Fiscal years: key, first day, last day, closed");
    out += "\n";
    for (const auto& year : gnc_se_book_get_fiscal_years (book))
        out += year.key + "\t" + shown_date (year.start) + "\t" +
            shown_date (year.end) + "\t" +
            (year.closed ? time_text (year.closed_at) + " " + year.closed_by
                         : std::string {"-"}) + "\n";

    std::map<PeriodKey, std::vector<Transaction*>> groups;
    for (auto trans : all_transactions (book))
        if (gnc_se_trans_is_locked (trans))
            groups[{get_string (inst (trans), {SE, "series"}),
                    gnc_se_trans_get_period (trans)}].push_back (trans);

    out += "\n";
    out += _("Posted transactions: voucher, date, entered, posted, "
             "description, correction");
    out += "\n";
    for (auto& [key, transactions] : groups)
    {
        std::sort (transactions.begin (), transactions.end (),
                   [] (const Transaction* a, const Transaction* b)
                   {
                       return gnc_se_trans_get_number (a) <
                           gnc_se_trans_get_number (b);
                   });
        out += text_printf (_("Series %s, period %s"), key.first.c_str (),
                            key.second.c_str ());
        out += "\n";
        for (auto trans : transactions)
        {
            char date[MAX_DATE_LENGTH + 1] = "";
            auto posted {xaccTransGetDatePostedGDate (trans)};
            qof_print_gdate (date, sizeof date, &posted);
            auto locked_at {get_kvp<Time64> (
                    inst (trans), {SE, "locked-at"})};

            std::string correction;
            if (auto original {gnc_se_trans_get_corrected (trans)})
            {
                correction = text_printf (
                    _("corrects %s, signed %s"),
                    gnc_se_trans_get_voucher (original).c_str (),
                    gnc_se_trans_get_signature (trans).c_str ());
                if (auto why {gnc_se_trans_get_reason (trans)}; !why.empty ())
                    correction += ": " + why;
            }
            if (auto by {gnc_se_trans_get_correction (trans)})
            {
                if (!correction.empty ())
                    correction += "; ";
                auto voucher {gnc_se_trans_get_voucher (by)};
                correction += voucher.empty ()
                    ? std::string {_("has a correcting entry that is not "
                                     "posted yet")}
                    : text_printf (_("corrected by %s"), voucher.c_str ());
            }

            out += gnc_se_trans_get_voucher (trans) + "\t" + date + "\t" +
                time_text (xaccTransGetDateEntered (trans)) + "\t" +
                time_text (locked_at ? locked_at->t : 0) + "\t" +
                std::string {view (xaccTransGetDescription (trans))} + "\t" +
                correction + "\n";
        }
    }
    return out;
}

/* ------------------------------------------------------------------ */
/* Books and vouchers from another program (design 14)                */

static const char* IMPORT = "import";
static const char* DIMENSION = "dimension";
static const char* VOIDED = "voided";
/* What a slot holds at most: the SQL backend has 4,096 characters. */
static const size_t SLOT_MOST_BYTES = 3500;

/* Texts in one slot: with ";" between, and what would be taken for that
 * written as in an address. Control characters become spaces. */
static std::string
joined (const std::vector<std::string>& texts)
{
    std::string out;
    for (const auto& text : texts)
    {
        if (&text != &texts.front ())
            out += ';';
        for (unsigned char c : text)
            if (c == ';')
                out += "%3B";
            else if (c == '%')
                out += "%25";
            else
                out += c < 0x20 || c == 0x7f ? ' ' : static_cast<char> (c);
    }
    return out;
}

static std::vector<std::string>
parted (const std::string& text)
{
    std::vector<std::string> out (1);
    for (size_t i = 0; i < text.size (); ++i)
        if (text[i] == ';')
            out.emplace_back ();
        else if (text.compare (i, 3, "%3B") == 0)
        {
            out.back () += ';';
            i += 2;
        }
        else if (text.compare (i, 3, "%25") == 0)
        {
            out.back () += '%';
            i += 2;
        }
        else
            out.back () += text[i];
    return out;
}

static int64_t
whole_number (const std::string& text)
{
    if (text.empty () || text.size () > 18 ||
        !std::all_of (text.begin (), text.end (),
                      [] (unsigned char c) { return g_ascii_isdigit (c); }))
        return 0;
    return std::stoll (text);
}

/* What iso_date() wrote. */
static std::optional<GDate>
stored_date (const std::string& text)
{
    int year, month, day;
    if (text.size () != 10 ||
        sscanf (text.c_str (), "%4d-%2d-%2d", &year, &month, &day) != 3 ||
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

bool
gnc_se_trans_set_origin (Transaction* trans, const GncSeOrigin& origin)
{
    g_return_val_if_fail (trans, false);
    if (gnc_se_trans_is_locked (trans) || origin.import < 1)
        return false;
    auto text {joined ({std::to_string (origin.import), origin.voucher,
                        origin.entered ? iso_date (*origin.entered) : "",
                        origin.signature})};
    if (text.size () > SLOT_MOST_BYTES)
        return false;
    xaccTransBeginEdit (trans);
    set_string (inst (trans), {SE, ORIGIN}, text);
    qof_instance_set_dirty (inst (trans));
    xaccTransCommitEdit (trans);
    return true;
}

std::optional<GncSeOrigin>
gnc_se_trans_get_origin (const Transaction* trans)
{
    g_return_val_if_fail (trans, std::nullopt);
    auto stored {get_string (inst (trans), {SE, ORIGIN})};
    if (stored.empty ())
        return std::nullopt;
    auto parts {parted (stored)};
    parts.resize (4);
    GncSeOrigin origin {static_cast<int> (whole_number (parts[0])), parts[1],
                        std::nullopt, parts[3]};
    origin.entered = stored_date (parts[2]);
    return origin;
}

bool
gnc_se_split_set_objects (Split* split, const std::vector<GncSeObject>& objects)
{
    g_return_val_if_fail (split, false);
    std::vector<std::string> texts;
    for (const auto& object : objects)
        texts.insert (texts.end (),
                      {object.dimension, object.code, object.name});
    auto text {joined (texts)};
    if (text.size () > SLOT_MOST_BYTES)
        return false;
    if (objects.empty ())
        delete_kvp (QOF_INSTANCE (split), {SE, OBJECTS});
    else
        set_string (QOF_INSTANCE (split), {SE, OBJECTS}, text);
    qof_instance_set_dirty (QOF_INSTANCE (split));
    return true;
}

std::vector<GncSeObject>
gnc_se_split_get_objects (const Split* split)
{
    std::vector<GncSeObject> objects;
    g_return_val_if_fail (split, objects);
    auto stored {get_string (QOF_INSTANCE (const_cast<Split*> (split)),
                             {SE, OBJECTS})};
    if (stored.empty ())
        return objects;
    auto parts {parted (stored)};
    for (size_t i = 0; i + 2 < parts.size (); i += 3)
        objects.push_back ({parts[i], parts[i + 1], parts[i + 2]});
    return objects;
}

static bool
dimension_is_valid (const std::string& number)
{
    return number.size () <= 3 && whole_number (number) > 0;
}

std::vector<GncSeDimension>
gnc_se_book_get_dimensions (const QofBook* book)
{
    std::vector<GncSeDimension> result;
    g_return_val_if_fail (book, result);
    for (const auto& number : child_keys (inst (book), {SE, DIMENSION}))
    {
        auto parts {parted (get_string (inst (book), {SE, DIMENSION, number}))};
        parts.resize (2);
        result.push_back ({number, parts[0], parts[1]});
    }
    std::sort (result.begin (), result.end (),
               [] (const GncSeDimension& a, const GncSeDimension& b)
               { return whole_number (a.number) < whole_number (b.number); });
    return result;
}

bool
gnc_se_book_set_dimension (QofBook* book, const GncSeDimension& dimension)
{
    g_return_val_if_fail (book, false);
    auto text {joined ({dimension.name, dimension.parent})};
    if (!dimension_is_valid (dimension.number) || text.size () > SLOT_MOST_BYTES ||
        (!dimension.parent.empty () && !dimension_is_valid (dimension.parent)))
        return false;
    Path path {SE, DIMENSION, dimension.number};
    if (get_string (inst (book), path) == text)
        return true;
    BookEdit edit {book};
    set_string (inst (book), path, text);
    qof_instance_set_dirty (inst (book));
    mark_book (book);
    /* Translators: the number of a kind of object, such as 1, and its name,
     * such as "Cost centre". */
    history_append (book, "settings", "",
                    text_printf (_("Dimension %s is \"%s\"."),
                                 dimension.number.c_str (),
                                 dimension.name.c_str ()));
    return true;
}

std::vector<GncSeImport>
gnc_se_book_get_imports (const QofBook* book)
{
    std::vector<GncSeImport> result;
    g_return_val_if_fail (book, result);
    for (const auto& number : child_keys (inst (book), {SE, IMPORT}))
    {
        auto stored {get_string (inst (book), {SE, IMPORT, number})};
        if (auto which {whole_number (number)};
            which > 0 && stored.size () > SHA256_LENGTH)
            result.push_back ({static_cast<int> (which),
                               stored.substr (0, SHA256_LENGTH),
                               stored.substr (SHA256_LENGTH + 1)});
    }
    std::sort (result.begin (), result.end (),
               [] (const GncSeImport& a, const GncSeImport& b)
               { return a.number < b.number; });
    return result;
}

int
gnc_se_book_add_import (QofBook* book, const std::string& sha256,
                        const std::string& body)
{
    g_return_val_if_fail (book, 0);
    if (!is_sha256 (sha256) || has_control_character (body) ||
        body.size () > GNC_SE_IMPORT_MOST_BYTES)
        return 0;
    auto all {gnc_se_book_get_imports (book)};
    auto number {all.empty () ? 1 : all.back ().number + 1};
    BookEdit edit {book};
    set_string (inst (book), {SE, IMPORT, std::to_string (number)},
                sha256 + ":" + body);
    qof_instance_set_dirty (inst (book));
    mark_book (book);
    return number;
}

void
gnc_se_history_release_import (QofBook* book, const std::string& sha256,
                               const std::string& text)
{
    gnc_se_history_release (book, text + " " + sha256, IMPORT);
}

/* Every import has its entry in the history and the other way around. */
static void
verify_imports (QofBook* book, std::vector<GncSeIssue>& issues)
{
    std::map<std::string, int> expected;
    for (const auto& event : gnc_se_book_get_history (book))
        if (event.type == IMPORT && event.text.size () >= SHA256_LENGTH)
            ++expected[event.text.substr (event.text.size () - SHA256_LENGTH)];
    for (const auto& made : gnc_se_book_get_imports (book))
        if (--expected[made.sha256] < 0)
            issues.push_back ({GncSeIssueType::IMPORT_CHANGED, "", "",
                               made.number, 0, *guid_null ()});
    for (const auto& [sha256, missing] : expected)
        if (missing > 0)
            issues.push_back ({GncSeIssueType::IMPORT_CHANGED, "", "", 0,
                               missing, *guid_null ()});
}

/* --- Known gaps --- */

using Range = std::pair<int64_t, int64_t>; /* From first through last. */

static std::string
ranges_text (const std::vector<Range>& ranges)
{
    std::string text;
    for (const auto& [first, last] : ranges)
    {
        if (!text.empty ())
            text += ", ";
        text += std::to_string (first);
        if (last > first)
            text += "-" + std::to_string (last);
    }
    return text;
}

/* The slots that hold the gaps of a period: "gaps", "gaps-2", ... */
static Path
gaps_path (const PeriodKey& key, int part)
{
    return {SE, "series", key.first, "periods", key.second,
            part == 1 ? "gaps" : "gaps-" + std::to_string (part)};
}

static std::vector<Range>
read_gaps (const QofBook* book, const PeriodKey& key)
{
    std::vector<Range> ranges;
    for (int part = 1;; ++part)
    {
        auto stored {get_string (inst (book), gaps_path (key, part))};
        if (stored.empty ())
            return ranges;
        for (const auto& text : parted (stored))
        {
            auto dash {text.find ('-')};
            auto first {whole_number (text.substr (0, dash))};
            auto last {dash == std::string::npos
                       ? first : whole_number (text.substr (dash + 1))};
            if (first > 0 && last >= first)
                ranges.emplace_back (first, last);
        }
    }
}

static void
write_gaps (QofBook* book, const PeriodKey& key, const std::vector<Range>& ranges)
{
    int part = 1;
    std::string text;
    auto store = [&]
    {
        if (!text.empty ())
            set_string (inst (book), gaps_path (key, part++), text);
        text.clear ();
    };
    for (const auto& range : ranges)
    {
        auto one {ranges_text ({range})};
        if (text.size () + one.size () + 1 > SLOT_MOST_BYTES)
            store ();
        text += (text.empty () ? "" : ";") + one;
    }
    store ();
}

std::vector<std::pair<int64_t, int64_t>>
gnc_se_book_get_known_gaps (const QofBook* book, const std::string& series,
                            const std::string& period)
{
    std::vector<std::pair<int64_t, int64_t>> none;
    g_return_val_if_fail (book, none);
    return read_gaps (book, {series, period});
}

/* What is missing from @a first through @a last and is not known to be. */
static std::vector<Range>
unknown_gaps (const std::vector<Range>& known, int64_t first, int64_t last)
{
    std::vector<Range> missing;
    for (const auto& [from, to] : known)
    {
        if (to < first)
            continue;
        if (from > last)
            break;
        if (from > first)
            missing.emplace_back (first, from - 1);
        first = to + 1;
    }
    if (first <= last)
        missing.emplace_back (first, last);
    return missing;
}

/* --- Vouchers that were voided elsewhere --- */

/* The slots that hold those of a period: "voided", "voided-2", ... */
static Path
voided_path (const PeriodKey& key, int part)
{
    return {SE, "series", key.first, "periods", key.second,
            part == 1 ? VOIDED : std::string {VOIDED} + "-" + std::to_string (part)};
}

static constexpr size_t VOIDED_FIELDS {8};

static std::string
voided_text (const GncSeVoided& one)
{
    return joined ({std::to_string (one.number), iso_date (one.date),
                    std::to_string (one.seq), std::to_string (one.origin.import),
                    one.origin.voucher,
                    one.origin.entered ? iso_date (*one.origin.entered) : "",
                    one.origin.signature, one.text});
}

/* What a slot is known by in the processing history. */
static std::string
voided_sum (const PeriodKey& key, const std::string& stored)
{
    std::string text;
    put (text, key.first);
    put (text, key.second);
    put (text, stored);
    return sha256 (text);
}

static std::vector<GncSeVoided>
read_voided (const PeriodKey& key, const std::string& stored)
{
    std::vector<GncSeVoided> result;
    auto parts {parted (stored)};
    for (size_t i = 0; i + VOIDED_FIELDS <= parts.size (); i += VOIDED_FIELDS)
    {
        auto date {stored_date (parts[i + 1])};
        auto number {whole_number (parts[i])};
        if (!date || number < 1)
            continue;
        result.push_back ({key.first, key.second, number, *date, parts[i + 7],
                           whole_number (parts[i + 2]),
                           {static_cast<int> (whole_number (parts[i + 3])),
                            parts[i + 4], stored_date (parts[i + 5]),
                            parts[i + 6]}});
    }
    return result;
}

/* Goes through the slots of every period that has any. */
template <typename Work> static void
each_voided_slot (const QofBook* book, Work&& work)
{
    for (const auto& code : child_keys (inst (book), {SE, "series"}))
        for (const auto& period :
                 child_keys (inst (book), {SE, "series", code, "periods"}))
        {
            PeriodKey key {code, period};
            for (int part = 1;; ++part)
            {
                auto stored {get_string (inst (book), voided_path (key, part))};
                if (stored.empty ())
                    break;
                work (key, stored);
            }
        }
}

/* Adds slots after those that are there, and an entry in the processing
 * history for each of them: it says what the slot has, and ends with the sum
 * that the slot is known by. */
static void
write_voided (QofBook* book, const PeriodKey& key,
              const std::vector<GncSeVoided>& voided)
{
    int part = 1;
    while (!get_string (inst (book), voided_path (key, part)).empty ())
        ++part;
    std::string stored, told;
    auto store = [&]
    {
        if (stored.empty ())
            return;
        set_string (inst (book), voided_path (key, part++), stored);
        /* Translators: the vouchers, each with its number, date and text; then
         * a checksum follows. */
        history_append (book, VOIDED, "",
                        text_printf (_("Voided before they were imported: %s."),
                                     told.c_str ()) +
                            " " + voided_sum (key, stored));
        stored.clear ();
        told.clear ();
    };
    for (const auto& one : voided)
    {
        auto text {voided_text (one)};
        if (stored.size () + text.size () + 1 > SLOT_MOST_BYTES)
            store ();
        stored += (stored.empty () ? "" : ";") + text;
        told += (told.empty () ? "" : "; ") + key.first + " " +
            std::to_string (one.number) + ", " + iso_date (one.date) +
            (one.text.empty () ? "" : ", \"" + one.text + "\"");
    }
    store ();
}

std::vector<GncSeVoided>
gnc_se_book_get_voided (const QofBook* book)
{
    std::vector<GncSeVoided> result;
    g_return_val_if_fail (book, result);
    each_voided_slot (book, [&] (const PeriodKey& key, const std::string& stored)
                      {
                          for (auto& one : read_voided (key, stored))
                              result.push_back (std::move (one));
                      });
    std::sort (result.begin (), result.end (),
               [] (const GncSeVoided& a, const GncSeVoided& b)
               {
                   return std::tie (a.series, a.period, a.number) <
                       std::tie (b.series, b.period, b.number);
               });
    return result;
}

/* Every slot has its entry in the history and the other way around, and its
 * numbers are gaps that are known. */
static void
verify_voided (QofBook* book, std::vector<GncSeIssue>& issues)
{
    std::map<std::string, int> expected;
    for (const auto& event : gnc_se_book_get_history (book))
        if (event.type == VOIDED && event.text.size () >= SHA256_LENGTH)
            ++expected[event.text.substr (event.text.size () - SHA256_LENGTH)];
    /* The slots of a period come one after another, and there can be many. */
    std::optional<PeriodKey> period;
    std::vector<Range> known;
    auto is_gap = [&known] (int64_t number)
    {
        auto after {std::upper_bound (known.begin (), known.end (), number,
                                      [] (int64_t value, const Range& gap)
                                      { return value < gap.first; })};
        return after != known.begin () && number <= std::prev (after)->second;
    };
    each_voided_slot (book, [&] (const PeriodKey& key, const std::string& stored)
    {
        auto voided {read_voided (key, stored)};
        if (period != key)
        {
            period = key;
            known = read_gaps (book, key);
            std::sort (known.begin (), known.end ());
        }
        if (--expected[voided_sum (key, stored)] < 0)
            issues.push_back ({GncSeIssueType::IMPORT_CHANGED, key.first,
                               key.second,
                               voided.empty () ? 0 : voided[0].origin.import, 0,
                               *guid_null ()});
        else
            for (const auto& one : voided)
                if (!is_gap (one.number))
                    issues.push_back ({GncSeIssueType::IMPORT_CHANGED, key.first,
                                       key.second, one.origin.import, 0,
                                       *guid_null ()});
    });
    for (const auto& [sum, missing] : expected)
        if (missing > 0)
            issues.push_back ({GncSeIssueType::IMPORT_CHANGED, "", "", 0,
                               missing, *guid_null ()});
}

/* --- Posting with numbers that were given elsewhere --- */

struct GncSeImporter::State
{
    struct Numbered
    {
        PeriodState state;
        std::vector<Range> gaps;
        int count = 0;
        int64_t first = 0;
        int64_t last = 0;
        std::vector<GncSeVoided> voided;
    };

    QofBook* book;
    int64_t first_seq;
    int transactions;
    std::vector<GncSeFiscalYear> years;
    std::map<std::string, GncSeSeries> series;
    std::map<PeriodKey, Numbered> numbered;

    /* Where the series stands in the period of the date; null if it lacks
     * one. */
    std::pair<const PeriodKey*, Numbered*> find (const std::string& code,
                                                 const GDate& date)
    {
        auto found {series.find (code)};
        if (found == series.end () || !g_date_valid (&date))
            return {};
        std::string period {PERIOD_ALL};
        if (found->second.period_type == GncSePeriodType::FISCAL_YEAR)
        {
            auto year {std::find_if (years.begin (), years.end (),
                                     [&] (const GncSeFiscalYear& one)
                                     { return year_contains (one, date); })};
            if (year == years.end ())
                return {};
            period = year->key;
        }
        auto [iter, inserted] = numbered.try_emplace (PeriodKey {code, period});
        if (inserted)
        {
            iter->second.state = read_period_state (book, iter->first);
            iter->second.gaps = read_gaps (book, iter->first);
        }
        return {&iter->first, &iter->second};
    }

    static void leave_out (Numbered& to, int64_t next)
    {
        if (next <= to.state.next)
            return;
        if (!to.gaps.empty () && to.gaps.back ().second + 1 == to.state.next)
            to.gaps.back ().second = next - 1;
        else
            to.gaps.emplace_back (to.state.next, next - 1);
        to.state.next = next;
    }
};

GncSeImporter::GncSeImporter (QofBook* book, int transactions)
    : m {std::make_unique<State> (book, 0, std::max (transactions, 0),
                                  gnc_se_book_get_fiscal_years (book),
                                  std::map<std::string, GncSeSeries> {},
                                  std::map<PeriodKey, State::Numbered> {})}
{
    for (auto& one : gnc_se_book_get_series (book))
        m->series.emplace (one.code, one);
    auto& open {open_register (book)};
    m->first_seq = open.next_seq;
    open.next_seq += m->transactions;
}

GncSeImporter::~GncSeImporter () = default;

bool
GncSeImporter::post (Transaction* trans, const std::string& series,
                     int64_t number, int place)
{
    g_return_val_if_fail (trans && xaccTransIsOpen (trans), false);
    auto [key, numbered] = m->find (series, xaccTransGetDatePostedGDate (trans));
    if (!key || number < numbered->state.next || number > 999999999999 ||
        place < 0 || place >= m->transactions ||
        gnc_se_trans_is_locked (trans) || !xaccTransIsBalanced (trans) ||
        get_splits (trans, true).empty ())
        return false;
    for (auto split : get_splits (trans, true))
        if (!xaccSplitGetAccount (split))
            return false;

    State::leave_out (*numbered, number);
    set_int (inst (trans), {SE, "seq"}, m->first_seq + place);
    /* It is in the hash, and the engine would fill it in after that. */
    if (xaccTransRetDateEntered (trans) == 0)
        xaccTransSetDateEnteredSecs (trans, gnc_time (nullptr));
    /* The edit in there is a part of the caller's, and is not saved. */
    if (!lock_transaction (trans, *key, numbered->state))
        return false;
    lock_in_progress = true;
    xaccTransCommitEdit (trans);
    lock_in_progress = false;
    if (gnc_se_trans_get_number (trans) != number)
        return false;
    if (numbered->count++ == 0)
        numbered->first = number;
    numbered->last = number;
    return true;
}

bool
GncSeImporter::post_voided (GncSeVoided voided, int place)
{
    auto [key, numbered] = m->find (voided.series, voided.date);
    if (!key || voided.number < numbered->state.next ||
        voided.number > 999999999999 || place < 0 || place >= m->transactions ||
        voided.origin.import < 1)
        return false;
    voided.period = key->second;
    voided.seq = m->first_seq + place;
    for (auto size {voided_text (voided).size ()}; size > SLOT_MOST_BYTES;
         size = voided_text (voided).size ())
    {
        if (voided.text.empty ())
            return false;
        /* A byte is stored as three at the most, so this is never too much,
         * and a text of any length is short enough after a few turns. */
        auto cut {std::clamp<size_t> ((size - SLOT_MOST_BYTES) / 3, 1,
                                      voided.text.size ())};
        auto start {voided.text.c_str ()};
        auto end {g_utf8_find_prev_char (
            start, start + (voided.text.size () - cut) + 1)};
        voided.text.resize (end ? static_cast<size_t> (end - start) : 0);
    }
    State::leave_out (*numbered, voided.number + 1);
    numbered->voided.push_back (std::move (voided));
    return true;
}

int64_t
GncSeImporter::next_number (const std::string& series, const GDate& date) const
{
    auto numbered {m->find (series, date).second};
    return numbered ? numbered->state.next : 1;
}

std::vector<GncSeImporter::Group>
GncSeImporter::groups () const
{
    std::vector<Group> result;
    for (const auto& [key, one] : m->numbered)
        result.push_back ({key.first, key.second, one.count, one.first, one.last,
                           ranges_text (one.gaps), one.state.head});
    return result;
}

void
GncSeImporter::finish (const std::optional<GDate>& lock_date)
{
    BookEdit edit {m->book};
    for (auto& [key, one] : m->numbered)
    {
        write_period_state (m->book, key, one.state);
        write_gaps (m->book, key, one.gaps);
        write_voided (m->book, key, one.voided);
        one.voided.clear ();
    }
    auto now {gnc_se_book_get_lock_date (m->book)};
    if (lock_date && g_date_valid (&*lock_date) &&
        (!now || g_date_compare (&*now, &*lock_date) < 0))
        set_kvp<GDate> (inst (m->book), *lock_date, {SE, "lock-date"});
    qof_instance_set_dirty (inst (m->book));
    mark_book (m->book);
}

/* ------------------------------------------------------------------ */
/* Verification                                                       */

static GncSeIssue
issue (GncSeIssueType type, const PeriodKey& key, int64_t number,
       int64_t count, const Transaction* trans)
{
    return {type, key.first, key.second, number, count,
            trans ? *xaccTransGetGUID (trans) : *guid_null ()};
}

std::vector<GncSeIssue>
gnc_se_verify (QofBook* book)
{
    std::vector<GncSeIssue> issues;
    g_return_val_if_fail (book, issues);

    auto lock_date {gnc_se_book_get_lock_date (book)};
    std::map<PeriodKey, std::vector<Transaction*>> groups;
    auto fiscal_years {gnc_se_book_get_fiscal_years (book)};

    for (auto trans : all_transactions (book))
    {
        auto posted {xaccTransGetDatePostedGDate (trans)};
        bool in_locked_period {lock_date &&
                               g_date_compare (&posted, &*lock_date) <= 0};
        if (gnc_se_trans_is_locked (trans))
        {
            PeriodKey key {get_string (inst (trans), {SE, "series"}),
                           gnc_se_trans_get_period (trans)};
            groups[key].push_back (trans);
            auto number {gnc_se_trans_get_number (trans)};
            if (!xaccTransGetReadOnly (trans))
                issues.push_back (issue (GncSeIssueType::MISSING_READ_ONLY, key,
                                         number, 0, trans));
            if (!in_locked_period && !gnc_se_trans_get_origin (trans))
                issues.push_back (issue (GncSeIssueType::LOCKED_AFTER_LOCK_DATE,
                                         key, number, 0, trans));
            /* Numbered in the fiscal year that the date lies in. */
            auto series {find_series (book, key.first)};
            if (!fiscal_years.empty () && series &&
                series->period_type == GncSePeriodType::FISCAL_YEAR)
            {
                auto year {std::find_if (fiscal_years.begin (),
                                         fiscal_years.end (),
                                         [&] (const GncSeFiscalYear& candidate)
                                         {
                                             return year_contains (candidate,
                                                                   posted);
                                         })};
                if (year == fiscal_years.end () || year->key != key.second)
                    issues.push_back (issue (GncSeIssueType::PERIOD_MISMATCH,
                                             key, number, 0, trans));
            }
            if (get_guid (inst (trans), {SE, "corrects"}))
            {
                auto original {gnc_se_trans_get_corrected (trans)};
                if (!original || !gnc_se_trans_is_locked (original))
                    issues.push_back (
                        issue (GncSeIssueType::CORRECTION_WITHOUT_ORIGINAL, key,
                               number, 0, trans));
            }
        }
        else if (in_locked_period && is_entry (trans))
            issues.push_back (issue (GncSeIssueType::UNLOCKED_BEFORE_LOCK_DATE,
                                     {}, 0, 0, trans));
    }

    /* Periods that the book says have been numbered, with or without
     * transactions left in them. */
    for (const auto& code : child_keys (inst (book), {SE, "series"}))
        for (const auto& period :
                 child_keys (inst (book), {SE, "series", code, "periods"}))
            groups.try_emplace (PeriodKey {code, period});

    for (auto& [key, transactions] : groups)
    {
        if (!find_series (book, key.first))
            issues.push_back (issue (GncSeIssueType::UNKNOWN_SERIES, key, 0, 0,
                                     nullptr));

        std::stable_sort (transactions.begin (), transactions.end (),
                          [] (const Transaction* a, const Transaction* b)
                          {
                              return gnc_se_trans_get_number (a) <
                                  gnc_se_trans_get_number (b);
                          });

        auto state {read_period_state (book, key)};
        auto known {gnc_se_book_get_known_gaps (book, key.first, key.second)};
        int64_t expected = 1;
        auto previous {chain_start (book, key.first, key.second)};
        bool previous_known = true;
        for (auto trans : transactions)
        {
            auto number {gnc_se_trans_get_number (trans)};
            if (number < expected)
            {
                issues.push_back (issue (GncSeIssueType::DUPLICATE_NUMBER, key,
                                         number, 0, trans));
                continue;
            }
            for (const auto& [first, last] : unknown_gaps (known, expected,
                                                           number - 1))
            {
                issues.push_back (issue (GncSeIssueType::GAP, key, first,
                                         last - first + 1, nullptr));
                previous_known = false;
            }
            /* Each transaction is checked against the hash stored on
             * the one before it, so that one changed transaction is
             * reported as one. */
            auto stored {get_string (inst (trans), {SE, "hash"})};
            if (previous_known && chain_next (previous, trans) != stored)
                issues.push_back (issue (GncSeIssueType::CHANGED, key, number,
                                         0, trans));
            previous = stored;
            previous_known = true;
            expected = number + 1;
        }

        auto missing {unknown_gaps (known, expected, state.next - 1)};
        for (const auto& [first, last] : missing)
            issues.push_back (issue (GncSeIssueType::GAP, key, first,
                                     last - first + 1, nullptr));
        if (!missing.empty ())
            continue;
        if (state.next < expected)
            issues.push_back (issue (GncSeIssueType::COUNTER_MISMATCH, key,
                                     state.next, 0, nullptr));
        else if (previous_known && state.head != previous)
            issues.push_back (issue (GncSeIssueType::HEAD_MISMATCH, key,
                                     expected - 1, 0, nullptr));
    }
    /* The processing history. */
    auto next_event {get_int (inst (book), {SE, HISTORY, "next"})};
    auto previous_hash {history_chain_start (book)};
    bool previous_hash_known = true;
    for (int64_t number = 1; number < next_event; ++number)
    {
        auto stored {history_event (book, number)};
        if (!stored ||
            (previous_hash_known &&
             history_chain_next (previous_hash, stored->event) != stored->hash))
            issues.push_back (issue (GncSeIssueType::HISTORY_CHANGED, {}, number,
                                     0, nullptr));
        previous_hash_known = stored.has_value ();
        previous_hash = stored ? stored->hash : "";
    }
    if (next_event > 1 && previous_hash_known &&
        get_string (inst (book), {SE, HISTORY, "head"}) != previous_hash)
        issues.push_back (issue (GncSeIssueType::HISTORY_CHANGED, {},
                                 next_event - 1, 0, nullptr));
    verify_vat_returns (book, issues);
    verify_imports (book, issues);
    verify_voided (book, issues);
    gnc_se_documents_verify (book, issues);
    gnc_se_records_verify (book, issues);
    return issues;
}
