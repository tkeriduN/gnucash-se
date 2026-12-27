/********************************************************************\
 * gnc-se.hpp -- GnuCash SE: lock date and voucher numbering        *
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

/** @file gnc-se.hpp
 *  @brief Posting ("bokföring") of transactions as Swedish law requires it.
 *
 * A transaction is preliminary until it is locked. Locking is done for
 * all transactions up to and including a date, the book's lock date,
 * which can only move forward. When a transaction is locked it gets
 * the next number in its voucher series, in the order the transactions
 * were entered, and from then on it cannot be changed or deleted. A
 * hash chain per series makes changes made outside GnuCash SE
 * detectable.
 *
 * Design: docs/design/01-locks-and-numbering.md.
 */

#ifndef GNC_SE_HPP
#define GNC_SE_HPP

#include <glib.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <qof.h>
#include <Transaction.h>

#include "gnc-se.h"

/** How the numbers of a voucher series run. */
enum class GncSePeriodType
{
    FISCAL_YEAR, ///< The numbers start again at 1 every fiscal year.
    CONTINUOUS,  ///< One sequence for as long as the book is used.
};

struct GncSeSeries
{
    std::string code;        ///< E.g. "A". Letters and digits, at most 8.
    std::string description;
    GncSePeriodType period_type;
};

/** When transactions other than cash payments have to be posted at
 *  the latest (BFNAR 2013:2, points 3.6 and 3.7). */
enum class GncSeDeferral
{
    MONTH,   ///< 50 days after the end of the month.
    QUARTER, ///< 50 days after the end of the quarter (turnover at most 3 MSEK).
};

/** Preliminary transactions that should have been posted by now. */
struct GncSeOverdue
{
    int cash;  ///< With a cash account: due the next working day.
    int other; ///< Others: due according to the book's deferral.
    std::optional<GDate> oldest; ///< The earliest date among them.
};

/** What locking through a date would number in one series' period. */
struct GncSeLockGroup
{
    std::string series;
    std::string period;
    int count;            ///< Transactions to lock.
    int64_t first_number; ///< The number the first of them gets.
};

/** What gnc_se_lock_through() would do. */
struct GncSeLockPlan
{
    bool ok;           ///< False if the date cannot be locked; see error.
    std::string error;
    int total;         ///< Transactions to lock in all.
    std::vector<GncSeLockGroup> groups;
};

/** A fiscal year of the book. */
struct GncSeFiscalYear
{
    std::string key;       ///< Its name in the voucher series, e.g. "2026".
    GDate start;
    GDate end;
    bool stored;           ///< False for a year that is only worked out.
    bool closed;
    time64 closed_at;
    std::string closed_by; ///< The signature of who closed it.
};

/** Whether something could be done, and if not, why. */
struct GncSeResult
{
    bool ok;
    std::string error;
};

/** An entry in the processing history ("behandlingshistorik"). */
struct GncSeEvent
{
    int64_t number;        ///< 1, 2, 3, ...
    time64 time;           ///< When it was recorded.
    std::string type;      ///< "start", "lock", "correction", "settings",
                           ///< "fiscal-year", "account", "tax-table",
                           ///< "program", "check", "document",
                           ///< "document-removed", "document-link", "vat",
                           ///< "import", "register", "record" or
                           ///< "record-removed".
    std::string signature; ///< Who did it, where that was asked for.
    std::string text;      ///< What happened, in the language of the user.
};

/** An entry of the processing history as it is stored: the event and
 *  its hash in the chain. */
struct GncSeStoredEvent
{
    GncSeEvent event;
    std::string hash;
};

/** What the processing history knows about an account or a tax table:
 *  a state to compare with, and a text to show. */
struct GncSeWatched
{
    std::string state;
    std::string text;
};

/** Where a book's processing history is kept when it is not in the
 *  book's own slots (design 06). A backend that stores every slot as a
 *  row, like the SQL backend, provides one that keeps the history in
 *  tables of its own. @a kind is "account" or "tax-table", and @a key
 *  the object's GUID as text. */
class GncSeHistoryStore
{
public:
    virtual ~GncSeHistoryStore () = default;

    /** The stored events, oldest first. */
    virtual std::vector<GncSeStoredEvent> events () const = 0;
    virtual std::optional<GncSeStoredEvent> event (int64_t number) const = 0;
    virtual void append (const GncSeStoredEvent& event) = 0;

    virtual std::optional<GncSeWatched>
    watched (const std::string& kind, const std::string& key) const = 0;
    virtual void set_watched (const std::string& kind, const std::string& key,
                              const GncSeWatched& watched) = 0;
    virtual void erase_watched (const std::string& kind,
                                const std::string& key) = 0;
    /** The keys of what is known of a kind, in order. */
    virtual std::vector<std::string>
    watched_keys (const std::string& kind) const = 0;

    /** Start, finish or undo a unit of work in the storage; see
     *  gnc_se_command_begin(). */
    virtual bool begin () { return true; }
    virtual bool commit () { return true; }
    virtual bool rollback () { return true; }
};

/** The outcome of gnc_se_correct(). */
struct GncSeCorrection
{
    bool ok;                  ///< False if nothing was created; see error.
    std::string error;
    Transaction* correction;  ///< The correcting entry, preliminary.
    Transaction* replacement; ///< A copy of the original to put right, or null.
};

/** The outcome of gnc_se_lock_through(). */
struct GncSeLockResult
{
    bool ok;           ///< False if nothing was locked; see error.
    int locked;        ///< Number of transactions that were locked.
    std::string error; ///< Why nothing was locked.
};

enum class GncSeIssueType
{
    GAP,                   ///< Numbers are missing in a series, other than
                           ///< those that were missing in the program that
                           ///< the series came from.
    DUPLICATE_NUMBER,      ///< Two transactions carry the same number.
    CHANGED,               ///< A locked transaction no longer matches its hash.
    HEAD_MISMATCH,         ///< The series' recorded last hash does not match.
    COUNTER_MISMATCH,      ///< The series' next number is lower than a used number.
    UNKNOWN_SERIES,        ///< Locked transactions in a series the book lacks.
    MISSING_READ_ONLY,     ///< A locked transaction has lost its read-only mark.
    LOCKED_AFTER_LOCK_DATE,///< A locked transaction is dated after the lock date.
                           ///< Not of one that came posted from another
                           ///< program (GncSeImporter).
    UNLOCKED_BEFORE_LOCK_DATE, ///< A preliminary transaction on or before the lock date.
    CORRECTION_WITHOUT_ORIGINAL, ///< A posted correcting entry whose original is gone or not posted.
    HISTORY_CHANGED,       ///< An entry in the processing history is missing or changed.
    PERIOD_MISMATCH,       ///< A posted transaction is numbered in another
                           ///< fiscal year than the one its date lies in.
    DOCUMENT_CHANGED,      ///< What is known of a supporting document is not
                           ///< what the processing history says.
    DOCUMENT_MISSING,      ///< The history knows of documents that are gone.
    DOCUMENT_LINK_BROKEN,  ///< A document belongs to a transaction that is
                           ///< gone, or the other way round.
    DOCUMENT_FILE_MISSING, ///< The file of a document is not there. Found by
                           ///< the one who keeps the files, not here.
    DOCUMENT_FILE_CHANGED, ///< It is not what it was. Likewise.
    VAT_RETURN_CHANGED,    ///< A VAT return that was made is not what the
                           ///< processing history says, or is gone.
    IMPORT_CHANGED,        ///< An import, likewise.
    RECORD_CHANGED,        ///< A sealed business record (gnc-se-records.hpp),
                           ///< likewise.
    RECORD_GAP,            ///< Numbers are missing among those of a kind.
    RECORD_VOUCHER_BROKEN, ///< A record and a transaction that go together do
                           ///< not both say so.
};

/** Something gnc_se_verify() found. */
struct GncSeIssue
{
    GncSeIssueType type;
    std::string series;  ///< Empty when the issue is not about a series. For
                         ///< a business record: its kind.
    std::string period;  ///< The period within the series, e.g. "2026". For
                         ///< VAT_RETURN_CHANGED: the period of the return.
    int64_t number;      ///< The (first) number concerned, or 0. For
                         ///< HISTORY_CHANGED: the number of the entry; for
                         ///< a document, a VAT return, an import or a
                         ///< record: its number.
    int64_t count;       ///< For GAP and the like: how many are
                         ///< missing.
    GncGUID guid;        ///< The transaction concerned, or the null GUID.
};

/** Why the guard last refused an edit, or empty. Cleared by the next
 *  accepted edit. */
const std::string& gnc_se_last_rejection ();

/** @name Book settings
 @{ */

/** Whether the book is kept in GnuCash SE: something has been locked
 *  or one of the settings below has been made. */
bool gnc_se_book_is_se (const QofBook* book);

/** The date through which the book is locked, if any. */
std::optional<GDate> gnc_se_book_get_lock_date (const QofBook* book);

/** Whether a transaction dated @a date would fall in the locked period. */
bool gnc_se_date_is_locked (const QofBook* book, const GDate& date);

/** First day of the fiscal year as {month, day}; {1, 1} by default.
 *  It is the pattern for fiscal years as long as the book has none of
 *  its own; see gnc_se_book_get_fiscal_years(). */
std::pair<int, int> gnc_se_book_get_fiscal_year_start (const QofBook* book);

/** Set the first day of the fiscal year.
 *  @return false if the date is not a valid day of a non-leap year, or
 *  if the book already has fiscal years: then the year is changed by
 *  moving the last day of the latest one. */
bool gnc_se_book_set_fiscal_year_start (QofBook* book, int month, int day);

/** @name Fiscal years
 *
 * A book gets its fiscal years as they are needed: the first time a
 * period is locked, twelve-month years from the first day set with
 * gnc_se_book_set_fiscal_year_start(), and after that one year after
 * the other. A year can be defined beforehand, and the last day of the
 * latest year can be moved, which gives a shortened or an extended
 * year (at most 18 months, 3 kap. 3 § BFL). The years follow each
 * other without gaps.
 *
 * Each year has a key, which is also the period of the voucher series
 * that are numbered per fiscal year: the year it starts in, or its
 * first day when two years start in the same calendar year.
 @{ */

/** The fiscal years the book has, earliest first. */
std::vector<GncSeFiscalYear> gnc_se_book_get_fiscal_years (const QofBook* book);

/** The fiscal year that @a date lies in: one of the book's, or the one
 *  it would get. */
GncSeFiscalYear gnc_se_book_get_fiscal_year (const QofBook* book,
                                             const GDate& date);

/** Define a fiscal year. If the book has none it gets this one as its
 *  first. A year that starts the day after the latest one ends is
 *  added. A year that starts on the same day as the latest one moves
 *  that year's last day.
 *
 *  Refused if the year is longer than 18 months, if the year to change
 *  is closed, or if a period after the new last day is already locked. */
GncSeResult gnc_se_book_define_fiscal_year (QofBook* book, const GDate& start,
                                            const GDate& end);
/** @} */

/** The book's voucher series. Empty until a series has been added or
 *  something has been locked. */
std::vector<GncSeSeries> gnc_se_book_get_series (const QofBook* book);

/** Add a voucher series.
 *  @return false if the code is invalid or already used. */
bool gnc_se_book_add_series (QofBook* book, const std::string& code,
                             const std::string& description,
                             GncSePeriodType period_type);

/** The series of transactions that have not been given one; "A" by
 *  default. */
std::string gnc_se_book_get_default_series (const QofBook* book);

/** @return false if the book has no such series. */
bool gnc_se_book_set_default_series (QofBook* book, const std::string& code);

/** How long posting may be put off; MONTH by default. */
GncSeDeferral gnc_se_book_get_deferral (const QofBook* book);
void gnc_se_book_set_deferral (QofBook* book, GncSeDeferral deferral);

/** The period of @a series in which a transaction dated @a date is
 *  numbered: the year in which the fiscal year starts, or "all" for a
 *  CONTINUOUS series. */
std::string gnc_se_book_get_period (const QofBook* book,
                                    const GncSeSeries& series,
                                    const GDate& date);
/** @} */

/** @name Transactions
 @{ */

/** The transaction's voucher series: its own, or the book's default. */
std::string gnc_se_trans_get_series (const Transaction* trans);

/** Choose the series of a preliminary transaction.
 *  @return false if the transaction is locked or the book has no such
 *  series. */
bool gnc_se_trans_set_series (Transaction* trans, const std::string& code);

/** The period of the series in which the transaction was numbered, or
 *  empty for a preliminary transaction. */
std::string gnc_se_trans_get_period (const Transaction* trans);

/** The transaction's number in its series, or 0 for a preliminary
 *  transaction. */
int64_t gnc_se_trans_get_number (const Transaction* trans);

/** Series and number as shown to the user, e.g. "A 12", or empty for a
 *  preliminary transaction. */
std::string gnc_se_trans_get_voucher (const Transaction* trans);

/** What the transaction's num field held before it was locked. */
std::string gnc_se_trans_get_former_num (const Transaction* trans);
/** @} */

/** @name Corrections
 *
 * A posted transaction is corrected with a correcting entry, a new
 * transaction with its own voucher (BFNAR 2013:2 points 2.17, 2.18).
 * The two refer to each other, and the correcting entry says who made
 * it and why.
 @{ */

/** Create a correcting entry for a posted transaction: a preliminary
 *  transaction dated @a date that takes back the original, split by
 *  split. With @a with_replacement a preliminary copy of the original
 *  is created as well, to be changed into what should have been
 *  posted.
 *
 *  Nothing is created if the original is not posted or already has a
 *  correcting entry, if @a date is in the locked period, or if
 *  @a signature is empty.
 *
 *  @param signature Who makes the correction.
 *  @param reason Why; may be empty. */
GncSeCorrection gnc_se_correct (Transaction* original, const GDate& date,
                                const std::string& signature,
                                const std::string& reason,
                                bool with_replacement);

/** The correcting entry of a transaction, or null. A correcting entry
 *  that has been deleted while it was preliminary no longer counts. */
Transaction* gnc_se_trans_get_correction (const Transaction* original);

/** The transaction that a correcting entry corrects, or null. */
Transaction* gnc_se_trans_get_corrected (const Transaction* correction);

/** The transaction that this one was created to replace, or null. */
Transaction* gnc_se_trans_get_replaced (const Transaction* replacement);

/** Who made a correcting entry, and why. */
std::string gnc_se_trans_get_signature (const Transaction* trans);
std::string gnc_se_trans_get_reason (const Transaction* trans);
/** @} */

/** Work out what gnc_se_lock_through() would lock, without changing
 *  the book. */
GncSeLockPlan gnc_se_plan_lock (QofBook* book, const GDate& date);

/** Lock every preliminary transaction dated on or before @a date and
 *  move the book's lock date to @a date.
 *
 *  The transactions are numbered per series and period in the order
 *  they were entered. Scheduled-transaction templates, voided
 *  transactions and transactions without splits are left alone.
 *
 *  Nothing is locked if @a date is not after the current lock date or
 *  is after today, if any transaction to lock is unbalanced, has a
 *  split without an account or is in a series the book lacks, or if
 *  there is a preliminary transaction in the period that is already
 *  locked.
 *
 *  @param signature Who locks; recorded in the processing history. */
GncSeLockResult gnc_se_lock_through (QofBook* book, const GDate& date,
                                     const std::string& signature = "");

/** Close the fiscal year that @a date lies in: lock it through its last
 *  day and mark it closed. Closing entries are made before this, like
 *  any other transactions of the year.
 *
 *  Refused if the year has not ended, if an earlier year is still
 *  open, if @a signature is empty, or if the lock is refused.
 *  @return As gnc_se_lock_through(); locked may be 0. */
GncSeLockResult gnc_se_close_fiscal_year (QofBook* book, const GDate& date,
                                          const std::string& signature);

/** Count the preliminary transactions that should have been posted
 *  before @a today. Weekends are not working days; holidays are not
 *  known. */
GncSeOverdue gnc_se_overdue (QofBook* book, const GDate& today);

/** @name Processing history
 *
 * A record, kept in the book, of what has been done to the system
 * (BFNAR 2013:2 point 9.16): periods locked, corrections made, settings
 * changed, accounts and tax tables added, changed or removed, and the
 * versions of the program that have been used. The entries are chained
 * with hashes like the voucher series. When each transaction was
 * entered and posted is recorded on the transaction itself.
 *
 * The history starts the first time something is recorded, with the
 * accounts and tax tables as they are then.
 @{ */

/** The entries, oldest first. */
std::vector<GncSeEvent> gnc_se_book_get_history (const QofBook* book);

/** Add an entry, signed by the one who acts (gnc_se_set_actor()): for
 *  what the other parts of GnuCash SE in the engine do. */
void gnc_se_history_record (QofBook* book, const char* type,
                            const std::string& text);

/** Record what has changed without being noticed as it happened: a new
 *  program version, and accounts and tax tables changed while events
 *  were off or in another program. Called when a book has been opened
 *  and before a period is locked. Does nothing in a book that is not
 *  kept in GnuCash SE or is read-only. */
void gnc_se_history_sync (QofBook* book);

/** Record what gnc_se_verify() found, unless it is what was recorded
 *  the last time. */
void gnc_se_history_record_issues (QofBook* book,
                                   const std::vector<GncSeIssue>& issues);

/** @name Many accounts at once
 *
 * An account that is added or changed gets an entry of its own. Where
 * many are added in one go, as when a chart of accounts is read from a
 * template, one entry says it better than a thousand. From
 * gnc_se_history_hold() until gnc_se_history_release() accounts and tax
 * tables are not recorded one by one; the release takes the book as it
 * then is for known and records one entry with @a text. The two are
 * called in pairs, by one caller at a time.
 @{ */
void gnc_se_history_hold (QofBook* book);
void gnc_se_history_release (QofBook* book, const std::string& text,
                             const char* type = "account");
/** @} */

/** The processing history as text: the entries, and every posted
 *  transaction with its voucher number and when it was entered and
 *  posted. */
std::string gnc_se_history_text (QofBook* book);

/** Keep the book's processing history in @a store from now on. What the
 *  book's slots hold of it is moved there; the position in the chain
 *  (the next number and the last hash) stays in the book, so that a
 *  store that has been changed, cut short or lost does not match the
 *  book. Called by the backend, not by programs. */
void gnc_se_book_set_history_store (QofBook* book,
                                    std::shared_ptr<GncSeHistoryStore> store);

/** The store that keeps the book's processing history, or nothing if
 *  it is in the book's slots. */
std::shared_ptr<GncSeHistoryStore> gnc_se_book_get_history_store (
    const QofBook* book);

/** Put the processing history back into the book's slots and let go of
 *  the store, e.g. before the book is written to an XML file. */
void gnc_se_history_to_book (QofBook* book);
/** @} */

/** @name Settings of the book
 *
 * Short texts that belong to the book, such as the company's name and
 * the currency the books are kept in. @a name is made of the letters
 * a-z, digits and hyphens. A change is recorded in the processing
 * history.
 @{ */
std::string gnc_se_book_get_setting (const QofBook* book,
                                     const std::string& name);
/** @return false if the name is not valid. */
bool gnc_se_book_set_setting (QofBook* book, const std::string& name,
                              const std::string& value);
/** @} */

/** @name Voucher templates
 *
 * A template is a voucher to start from: which accounts, and how an
 * amount is spread over them. The engine keeps it for whoever uses the
 * book and does not read it: @a body is the program's own text. A
 * template is one slot of the book, so that the SQL backend stores it
 * as one row; @a name and @a body together are therefore at most
 * GNC_SE_TEMPLATE_MOST_BYTES bytes, and neither holds control
 * characters. That a template was added, changed or removed is recorded
 * in the processing history, with its name.
 @{ */
struct GncSeTemplate
{
    std::string id;   ///< 32 hexadecimal digits, given by the engine.
    std::string name; ///< What the user calls it; no two are the same.
    std::string body;
};

constexpr size_t GNC_SE_MOST_TEMPLATES = 200;
constexpr size_t GNC_SE_TEMPLATE_MOST_BYTES = 3500;

/** The book's templates, in the order of their ids. */
std::vector<GncSeTemplate> gnc_se_book_get_templates (const QofBook* book);

std::optional<GncSeTemplate> gnc_se_book_get_template (const QofBook* book,
                                                       const std::string& id);

/** Add a template (@a id empty) or change the one with @a id.
 *  @return its id; empty if the name is empty or another template's, if
 *  name or body holds a control character, if the two are too large, if
 *  there is no template with @a id, or if the book has as many as it
 *  takes. */
std::string gnc_se_book_set_template (QofBook* book, const std::string& id,
                                      const std::string& name,
                                      const std::string& body);

/** @return false if the book has no such template. */
bool gnc_se_book_remove_template (QofBook* book, const std::string& id);
/** @} */

/** @name VAT returns that have been made
 *
 * The engine keeps them for whoever uses the book and does not read them:
 * @a body is the program's own text. Each is one slot of the book, which is
 * never changed or removed. That it was made is recorded in the processing
 * history as an entry of type "vat", whose text ends with the SHA-256 of
 * the file for Skatteverket; gnc_se_verify() holds the two against each
 * other.
 @{ */
struct GncSeVatReturn
{
    std::string period;  ///< The year and the last month: "202603".
    int number;          ///< 1 for the first one of the period, then 2, ...
    std::string sha256;  ///< Of the file: 64 hexadecimal digits.
    std::string body;
};

constexpr size_t GNC_SE_VAT_RETURN_MOST_BYTES = 3500;

/** By period, and those of a period in the order they were made. */
std::vector<GncSeVatReturn> gnc_se_book_get_vat_returns (const QofBook* book);

/** Keep one more for @a period. @a text is what the history says of it.
 *  @return its number, or 0 if the period or the checksum is not one, or if
 *  @a body is too large or holds a control character. */
int gnc_se_book_add_vat_return (QofBook* book, const std::string& period,
                                const std::string& sha256,
                                const std::string& body,
                                const std::string& text);
/** @} */

/** The transaction's place in the order of entry: a running number from
 *  when it was first saved in GnuCash SE, or 0 if it has none. */
int64_t gnc_se_trans_get_seq (const Transaction* trans);

/** @name What has been saved since it was last asked for
 *
 * For one who keeps something beside the book that follows from its
 * transactions (a register in memory) and has to bring it up to date.
 * Every transaction that the guard lets through is noted, whoever saved
 * it and whatever was changed: new, changed, posted, corrected and
 * deleted ones. A transaction may be noted more than once, and one that
 * is noted may be gone.
 @{ */
struct GncSeTouched
{
    /** Anything may have been changed: this is the first time it is
     *  asked for, or the book has been read from its storage or the guard
     *  has been away since the last time. @a transactions is then empty. */
    bool all;
    std::vector<GncGUID> transactions;
};

/** What has been saved in the book since this was last called. One
 *  caller per book: what is given out is given out once. */
GncSeTouched gnc_se_take_touched (QofBook* book);
/** @} */

/** @name The voucher that carries the year's result
 *
 * At the end of a fiscal year its result is carried from the income
 * statement accounts to equity with a voucher. A report of the year's
 * income and expenses has to be able to leave that voucher out, or it
 * would always come to nothing. The mark is set when the voucher is
 * made, while it is preliminary.
 @{ */
void gnc_se_trans_mark_result_transfer (Transaction* trans);
bool gnc_se_trans_is_result_transfer (const Transaction* trans);
/** @} */

/** @name Transactions and the VAT return
 *
 * A VAT period is the year and the last month of the period that a return
 * is for, as Skatteverket writes it: "202603". Both marks are set while the
 * transaction is preliminary and are protected like its contents once it is
 * posted. They return false, and change nothing, for a posted transaction
 * and for what is not a year and a month.
 @{ */

/** The VAT period that a transaction belongs to when that is not the one
 *  its date is in: it puts right something in a period that has been
 *  reported. Empty for all others. */
bool gnc_se_trans_set_vat_period (Transaction* trans, const std::string& period);
std::string gnc_se_trans_get_vat_period (const Transaction* trans);

/** The period whose VAT the transaction moves to the settlement account.
 *  Such a transaction is no part of any return. Empty for all others. A
 *  correcting entry of one, and its replacement, are marked the same. An
 *  empty @a period takes the mark away. */
bool gnc_se_trans_mark_vat_transfer (Transaction* trans,
                                     const std::string& period);
std::string gnc_se_trans_get_vat_transfer (const Transaction* trans);
/** @} */

/** @name What an account is reported as
 *
 * The box of the VAT return that the account belongs to, two digits such
 * as "10" or "48", and the codes that tax forms know it by, one or more
 * with a space between (in a SIE file: #SRU). Empty if the account has
 * none. Which boxes there are is for the caller to know. A change is
 * recorded in the processing history, as a change of the account.
 @{ */
constexpr size_t GNC_SE_REPORTING_CODE_MOST_BYTES = 60;

std::string gnc_se_account_get_vat_box (const Account* account);
/** @return false if the box is neither empty nor two digits. */
bool gnc_se_account_set_vat_box (Account* account, const std::string& box);
std::string gnc_se_account_get_reporting_code (const Account* account);
/** @return false if the code is something else than groups of letters a-z
 *  and digits with one space between, or is too long. A group may be two
 *  with "/" between: the first for a balance above zero and the second for
 *  one below, as in "7411/7510". */
bool gnc_se_account_set_reporting_code (Account* account,
                                        const std::string& code);
/** @} */

/** @name The names that an account had, and when it left the chart
 *
 * A chart of accounts comes in editions, and from the first day of a year
 * an account may have another name than before. The account remembers the
 * name it had and the first day that it no longer applied, so that a
 * report of an earlier year can show the account as it was called then.
 * Changing the name in any other way changes it for all time.
 *
 * An account that an edition no longer has is kept when it has been used.
 * It says from which day it is not in the chart, and which account took
 * its place, if any did.
 *
 * Days are written as 2027-01-01. A change is recorded in the processing
 * history, as a change of the account.
 @{ */
constexpr size_t GNC_SE_EARLIER_NAMES_MOST_BYTES = 3500;

struct GncSeEarlierName
{
    std::string until; ///< The first day that the name did not apply.
    std::string name;
};

/** The names that the account had before the one it has, the oldest
 *  first. */
std::vector<GncSeEarlierName>
gnc_se_account_get_earlier_names (const Account* account);
/** The name that the account had on a day: the one it has, unless a later
 *  change of edition gave it that. Without a day, the name it has. */
std::string gnc_se_account_name_at (const Account* account,
                                    const std::string& day);
/** Give the account another name from a day, and remember the one it had.
 *  @return false if the day is no day or is not after the day of the last
 *  such change, if the new name is empty or holds control characters, or if
 *  the list would be too long. The same name as before changes nothing.
 *  Control characters in the name it had are remembered as spaces. */
bool gnc_se_account_rename_from (Account* account, const std::string& day,
                                 const std::string& name);
/** The first day that the account is not in the chart; empty if it is. */
std::string gnc_se_account_get_left_chart (const Account* account);
/** The GUID of the account that took its place; empty if none did. */
std::string gnc_se_account_get_replaced_by (const Account* account);
/** Say that the account is not in the chart from a day, and what took its
 *  place; an empty day takes both back.
 *  @return false if the day is no day, or if the replacement is the
 *  account itself, is of another book, or is given without a day. */
bool gnc_se_account_set_left_chart (Account* account, const std::string& day,
                                    const Account* replaced_by);
/** @} */

/** @name The order of a voucher's lines
 *
 * The engine does not promise to keep a transaction's splits in the
 * order they were entered, and the SQL backend does not: it reads them
 * back as the database returns them. A split therefore carries its
 * place among the lines, 1, 2, 3, ...; 0 if it has none. Set while the
 * transaction is being edited.
 @{ */
int64_t gnc_se_split_get_line (const Split* split);
void gnc_se_split_set_line (Split* split, int64_t line);
/** @} */

/** @name Who is acting
 *
 * The server sets this before each command, to the user who is logged
 * in; there is one book and one engine thread in a process. Entries in
 * the processing history that are not given a signature of their own
 * (changed accounts, tax tables, settings and fiscal years) get it.
 * Empty until it is set, and then those entries have no signature.
 @{ */
void gnc_se_set_actor (const std::string& actor);
const std::string& gnc_se_get_actor ();
/** @} */

/** @name One unit of work in the storage
 *
 * The engine saves each object on its own. Between gnc_se_command_begin()
 * and gnc_se_command_commit() everything that is saved becomes one unit
 * in the book's storage: all of it is kept, or with
 * gnc_se_command_rollback() none of it. They can be nested. With a
 * storage that writes the whole book at once (XML) they do nothing.
 *
 * A rollback undoes what was stored, not what is in memory: after one,
 * the book has to be loaded again.
 @{ */
bool gnc_se_command_begin (QofBook* book);
bool gnc_se_command_commit (QofBook* book);
bool gnc_se_command_rollback (QofBook* book);
/** @} */

/** @name Books and vouchers from another program
 *
 * Design 14. A company that moves here brings its posted transactions
 * with the series and numbers that they have: GncSeImporter posts them one
 * by one, whatever the lock date is. Numbers that the other program left
 * out become known gaps of the series, which gnc_se_verify() says nothing
 * of; the chain of hashes goes on across them.
 *
 * What a transaction was in the other program, and the objects on its
 * lines, are protected and hashed like its contents once it is posted, and
 * hashed only where there are any.
 @{ */

/** Where a transaction came from. */
struct GncSeOrigin
{
    int import = 0;             ///< The number of the import, from 1.
    std::string voucher;        ///< Series and number there, e.g. "A 12".
    std::optional<GDate> entered; ///< When it was entered there.
    std::string signature;      ///< Who entered it there.
};

/** @return false if the transaction is posted or the texts are too long.
 *  Set while the transaction is being edited, or by itself. */
bool gnc_se_trans_set_origin (Transaction* trans, const GncSeOrigin& origin);
std::optional<GncSeOrigin> gnc_se_trans_get_origin (const Transaction* trans);

/** Something that a line is about, such as a cost centre or a project. */
struct GncSeObject
{
    std::string dimension;      ///< Its number, e.g. "1" for cost centre.
    std::string code;
    std::string name;           ///< May be empty.
    bool operator== (const GncSeObject&) const = default;
};

/** The objects of a line. Set while its transaction is being edited.
 *  @return false if there are more than the line can hold. */
bool gnc_se_split_set_objects (Split* split,
                               const std::vector<GncSeObject>& objects);
std::vector<GncSeObject> gnc_se_split_get_objects (const Split* split);

/** A kind of object, by its number. */
struct GncSeDimension
{
    std::string number;         ///< Digits.
    std::string name;
    std::string parent;         ///< The number of the one it is a part of.
};

/** The company's dimensions, in the order of their numbers. */
std::vector<GncSeDimension> gnc_se_book_get_dimensions (const QofBook* book);
/** Add a dimension, or name it anew.
 *  @return false if the number is not one to three digits. */
bool gnc_se_book_set_dimension (QofBook* book, const GncSeDimension& dimension);

/** An import that was made. Like a VAT return: one slot of the book that
 *  the engine keeps and does not read, with an entry of type "import" in the
 *  processing history. */
struct GncSeImport
{
    int number;                 ///< 1, 2, 3, ...
    std::string sha256;         ///< Of the file.
    std::string body;
};

constexpr size_t GNC_SE_IMPORT_MOST_BYTES = 3500;

std::vector<GncSeImport> gnc_se_book_get_imports (const QofBook* book);
/** To be followed by gnc_se_history_release_import() with the same checksum.
 *  @return its number, or 0 if the checksum is not one, or if @a body is too
 *  large or holds a control character. */
int gnc_se_book_add_import (QofBook* book, const std::string& sha256,
                            const std::string& body);
/** gnc_se_history_release() with an entry of type "import" that ends with
 *  the checksum: gnc_se_verify() holds the imports against them. */
void gnc_se_history_release_import (QofBook* book, const std::string& sha256,
                                    const std::string& text);

/** A voucher that was voided in the other program: a number, a date and a
 *  text, and nothing that was posted. */
struct GncSeVoided
{
    std::string series;
    std::string period;         ///< The period of the series.
    int64_t number = 0;
    GDate date;
    std::string text;
    int64_t seq = 0;            ///< Its place in the order of entry.
    GncSeOrigin origin;
};

/** Posts transactions with numbers that they bring with them. One lives for
 *  the length of an import, within one unit of work; nothing else is posted
 *  meanwhile. */
class GncSeImporter
{
public:
    /** @a transactions is how many there will be at most: they get their
     *  places in the order of entry from what follows on those that the
     *  book has. */
    GncSeImporter (QofBook* book, int transactions);
    ~GncSeImporter ();
    GncSeImporter (const GncSeImporter&) = delete;
    GncSeImporter& operator= (const GncSeImporter&) = delete;

    /** Post a transaction that has just been made and filled in and is
     *  still being edited, as number @a number of @a series in the period
     *  of its date, and end the edit. Numbers of a series come in order; what
     *  is left out becomes a known gap. @a place is its place among those of
     *  the import, from 0.
     *  @return false if it could not be: the series or the fiscal year of the
     *  date is not there, the number is not after the last one, or the
     *  transaction is not balanced. The unit of work is then to be rolled
     *  back. */
    bool post (Transaction* trans, const std::string& series, int64_t number,
               int place);

    /** Take a number for a voucher that was voided there: it becomes a known
     *  gap that has a date and a text. Its period and its place in the order
     *  of entry are set here; @a place is as in post(). A text that there is
     *  no room for is cut.
     *  @return false where post() would be: no such series or fiscal year, or
     *  a number that is not after the last one. */
    bool post_voided (GncSeVoided voided, int place);

    /** The number that comes next in a series for a transaction of that day;
     *  1 where nothing has been numbered yet. */
    int64_t next_number (const std::string& series, const GDate& date) const;

    /** What has been numbered: the groups as in a lock, with the count of
     *  those posted and the first number. */
    struct Group
    {
        std::string series;
        std::string period;
        int count;
        int64_t first;
        int64_t last;
        std::string gaps;       ///< "5-7, 12"; empty if there are none.
        std::string head;       ///< The hash of the last one.
    };
    std::vector<Group> groups () const;

    /** Write where the series stand and what was voided, and move the lock
     *  date forward to @a lock_date if there is one and it is later than the
     *  book's. The processing history says what was voided. */
    void finish (const std::optional<GDate>& lock_date);

private:
    struct State;
    std::unique_ptr<State> m;
};

/** The numbers that were missing when the series came from another program,
 *  as ranges from first through last. */
std::vector<std::pair<int64_t, int64_t>>
gnc_se_book_get_known_gaps (const QofBook* book, const std::string& series,
                            const std::string& period);

/** The vouchers that were voided before they came here, by series, period and
 *  number. Each number is one of the known gaps too. gnc_se_verify() holds
 *  them against the processing history. */
std::vector<GncSeVoided> gnc_se_book_get_voided (const QofBook* book);
/** @} */

/** Check the locked transactions against their series: unbroken
 *  numbering and unchanged content, and the processing history.
 *  @return what is wrong; empty if nothing is. */
std::vector<GncSeIssue> gnc_se_verify (QofBook* book);

#endif /* GNC_SE_HPP */
