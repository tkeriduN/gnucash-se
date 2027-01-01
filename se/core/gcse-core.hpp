// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file gcse-core.hpp
 *  @brief The command layer of GnuCash SE: one company's books, as
 *  commands that change them and queries that read them.
 *
 *  Nothing from the accounting engine shows here, so that the engine can
 *  be replaced without the API changing. Design:
 *  docs/design/07-command-layer.md.
 *
 *  Conventions: identities are text that the caller does not interpret.
 *  Amounts are decimal numbers as text ("1234.50"), never floating
 *  point. Dates are "YYYY-MM-DD". Points in time are seconds since 1970.
 *  A resource that can be changed has an etag; a change names the etag
 *  it started from and is refused with the error "conflict" if the
 *  resource has changed since.
 *
 *  Not thread-safe, and one company per process: the engine holds one
 *  book per process.
 */

#ifndef GCSE_CORE_HPP
#define GCSE_CORE_HPP

#include "chart-edition.hpp"
#include "chart-roles.hpp"
#include "document-files.hpp"
#include "reminder-types.hpp"
#include "sru.hpp"

#include <cstdint>
#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gcse
{

/** Why something was refused. @a code is stable and is what clients
 *  translate and act on; @a message is English, for logs, or the
 *  engine's own (translated) message where the refusal came from there;
 *  @a field names the part of the request that is wrong, if one is. */
struct Error
{
    std::string code;
    std::string message;
    std::string field;
};

template <typename T> using Result = std::expected<T, Error>;

/** One page of a list. @a next is the cursor for the page after this
 *  one, empty when there is none. */
template <typename T> struct Page
{
    std::vector<T> items;
    std::string next;
};

/** The SHA-256 of @a bytes: 64 characters of 0-9 and a-f. */
std::string sha256_hex (std::string_view bytes);

/* --- The process ------------------------------------------------------ */

/** What holds for the whole process, since the engine keeps it in
 *  globals. @a language is "sv" or "en": the language of the texts that
 *  the engine writes, among them the entries of the processing history,
 *  which are stored for good. @a timezone is an IANA name; it decides
 *  which day a point in time belongs to. */
struct ProcessOptions
{
    std::string language = "sv";
    std::string timezone = "Europe/Stockholm";
};

/** Set the language, the time zone and the date format of the process.
 *  Call it once, before any company is created or opened; a program that
 *  does not call it runs untranslated in the time zone it was started
 *  in. Refused ("process.locale-missing") if the system lacks the
 *  language, and ("process.busy") once a company has been opened. */
Result<void> init_process (const ProcessOptions& options);

/** Where the data files that come with the program are: account
 *  templates below "accounts", GnuCash SE's own below "se". */
std::string data_directory ();

/* --- The company ------------------------------------------------------ */

/** Which box of the VAT return accounts belong to by their numbers, for a
 *  chart of accounts that follows BAS. Data that belongs to the chart, not
 *  to the program (se/data/vat/). */
struct VatSuggestions
{
    std::string id;
    std::map<std::string, std::string> boxes; ///< Account number to box.
};

/** A chart of accounts to start from: one of the engine's account
 *  template files. @a file is its path below the directory of account
 *  templates, e.g. "sv_SE/bas_2026_ab_k2.gnucash-xea". @a report_layout
 *  is the layout of the reports that goes with the chart; it becomes the
 *  company's unless it is empty. Which templates there are is for the
 *  caller to know (se/data/charts.json). The accounts get the boxes of the
 *  VAT return that @a vat has for their numbers, and the reporting codes
 *  that the table of @a sru for the company's tax form has for them. */
struct ChartSource
{
    std::string id;
    std::string file;
    std::string report_layout;
    VatSuggestions vat {};
    std::vector<sru::Table> sru {};
};

/** What reading a template came to. Account numbers are unique here; a
 *  number that the template has twice is read once, and said in
 *  @a skipped. */
struct ChartLoaded
{
    std::string template_id;
    int accounts;
    std::vector<std::string> skipped;
};

/** What a change of the chart of accounts to another edition is asked with
 *  (design 19): the template to change to; the template of the chart that
 *  the company has now, when the server knows it, without which no account
 *  can be said to be gone; and what the server has to suggest for accounts
 *  that the new chart does not have. */
struct ChartEditionSource
{
    ChartSource to;
    std::optional<ChartSource> from {};
    std::vector<chart::Replacement> replacements {};
};

/** What the change would do, group by group. Nothing of it is done until
 *  it is asked for with the @a etag. */
struct ChartEditionPlan
{
    std::string chart;         ///< The id of the template.
    std::string from;          ///< The first day of the new edition.
    std::string checksum;      ///< SHA-256 of the template file.
    /** The layout of the reports that the company has from then on; empty
     *  if it keeps the one it has. */
    std::string report_layout;
    chart::Plan plan;
    /** Whether what stands on an account that is replaced can be moved:
     *  not when the day is posted already. */
    bool balances_movable;
    std::string currency;
    std::string etag;
};

/** What a change did. */
struct ChartEditionDone
{
    std::string chart;
    std::string from;
    int added;
    int renamed;
    int moved;
    int retyped;
    int hidden;
    int left;                  ///< Kept, and marked as not in the chart.
    int back;                  ///< Marked before, and in the chart again.
    /** The voucher that moved what stood on accounts that were replaced;
     *  empty if nothing was moved. */
    std::string voucher;
};

struct NewCompany
{
    std::string name;
    std::string organisation_number;
    std::string currency = "SEK"; ///< The currency the books are kept in.
    int fiscal_year_start_month = 1;
    int fiscal_year_start_day = 1;
    std::string language = "sv";  ///< See ProcessOptions; fixed once set.
    /** The chart of accounts; none if not set. A template that cannot be
     *  read creates no company. */
    std::optional<ChartSource> chart = std::nullopt;
    /** "limited-company" or "sole-trader"; empty for what the organisation
     *  number and the chart of accounts say, which may be nothing. */
    std::string legal_form {};
};

struct OpenOptions
{
    /** Take over a company that still carries the lock of a process that
     *  is gone. Whoever asks for this must know that no other process
     *  has the company open. */
    bool break_lock = false;
    /** The directory of the files of the supporting documents. Without
     *  one, what is known of the documents can be read and no more:
     *  "documents.unavailable". */
    std::string documents;
};

/** How the company reports VAT. */
struct VatSettings
{
    /** "month", "quarter", "year" (the fiscal year), "none", or empty when
     *  nothing has been chosen. */
    std::string period;
    /** The first day whose VAT is reported from these books, the first of
     *  a month. What is before it has been reported elsewhere. */
    std::string start;
    /** The taxable amount of a year is above 40 million kronor, which
     *  brings the due date of a month forward. */
    bool above_40_million;
    /** The accounts that the VAT is moved to, and the öre that are not
     *  declared; empty for those with the numbers 2650 and 3740. */
    std::string settlement_account;
    std::string rounding_account;
};

/** @a deferral is how long posting may be put off: "month" (50 days
 *  after the end of the month) or "quarter". */
struct CompanyInfo
{
    std::string id;
    std::string name;
    std::string organisation_number;
    std::string currency;
    std::string language;
    std::string lock_date;       ///< Posted through this date; empty if nothing is.
    int fiscal_year_start_month;
    int fiscal_year_start_day;
    std::string default_series;
    std::string deferral;
    std::string etag;
    /** The layout of the balance report and the result report that the
     *  company has chosen; empty if it has chosen none. */
    std::string report_layout;
    /** The template that the chart of accounts was read from, if any. */
    std::string chart_template;
    VatSettings vat;
    /** What the company is: "limited-company", "sole-trader", or empty when
     *  nobody has said. It decides which tax form the company has rows of
     *  (design 18). */
    std::string legal_form {};
    /** The changes of the chart of accounts to another edition, the oldest
     *  first; none for a company that has the chart it began with. */
    std::vector<chart::Edition> chart_editions {};
};

/** What to change; what is not set stays as it is. */
struct CompanyChange
{
    std::optional<std::string> name;
    std::optional<std::string> organisation_number;
    std::optional<std::string> default_series;
    std::optional<std::string> deferral;
    /** The id of a layout; that there is such a layout is for the caller
     *  to know. */
    std::optional<std::string> report_layout;
    /** As in VatSettings. If a period is chosen without a start, it is the
     *  first month of the fiscal year that it is today. */
    std::optional<std::string> vat_period;
    std::optional<std::string> vat_start;
    std::optional<bool> vat_above_40_million;
    std::optional<std::string> vat_settlement_account;
    std::optional<std::string> vat_rounding_account;
    /** "limited-company", "sole-trader" or empty. */
    std::optional<std::string> legal_form;
};

/** A voucher series. @a period_type is "fiscal-year" (the numbers start
 *  again at 1 every fiscal year) or "continuous". */
struct Series
{
    std::string code;        ///< Letters and digits, at most 8; e.g. "A".
    std::string description;
    std::string period_type;
    bool is_default;
};

struct NewSeries
{
    std::string code;
    std::string description;
    std::string period_type = "fiscal-year";
};

/* --- Accounts --------------------------------------------------------- */

/** @a type is one of "asset", "bank", "cash", "receivable", "payable",
 *  "liability", "equity", "income" and "expense"; an account of a kind
 *  that the API does not offer reads as "other". */
struct Account
{
    std::string id;
    std::string number;
    std::string name;
    std::string type;
    std::string currency;
    std::string parent;      ///< Empty for an account at the top.
    std::string description;
    bool placeholder;        ///< A heading: no vouchers on it.
    bool hidden;
    std::string vat_box;     ///< "10", "48", ... (vat.hpp); empty if none.
    /** The codes that tax forms know the account by, with a space between
     *  (in a SIE file: #SRU); empty if it has none. */
    std::string reporting_code;
    std::string etag;
    /** The names that the account had before the one it has, the oldest
     *  first, each with the first day that it did not apply: a change of
     *  the chart to another edition gave the account another name from
     *  that day. Reports of a day show the name of that day. */
    struct EarlierName
    {
        std::string until;
        std::string name;
    };
    std::vector<EarlierName> earlier_names {};
    /** The first day that the account is not in the chart of accounts,
     *  after a change of the chart to an edition that does not have it;
     *  empty for an account that is in the chart. It is kept as it has
     *  vouchers. */
    std::string left_chart {};
    /** The id of the account that took its place then; empty if none did. */
    std::string replaced_by {};
};

struct NewAccount
{
    std::string number;
    std::string name;
    std::string type;
    std::string currency;    ///< Empty: the company's currency.
    std::string parent;      ///< Empty: at the top.
    std::string description;
    bool placeholder = false;
    std::string vat_box {};
    std::string reporting_code {};
};

/** What to change; what is not set stays as it is. */
struct AccountChange
{
    std::optional<std::string> number;
    std::optional<std::string> name;
    std::optional<std::string> type;
    std::optional<std::string> parent;
    std::optional<std::string> description;
    std::optional<bool> placeholder;
    std::optional<bool> hidden;
    std::optional<std::string> vat_box;        ///< Empty: none.
    std::optional<std::string> reporting_code; ///< Empty: none.
};

/** An account whose number has another box in the suggestions than the
 *  account has. */
struct VatBoxSuggestion
{
    std::string account;
    std::string number;
    std::string name;
    std::string current;     ///< The box that the account has; may be empty.
    std::string suggested;
};

struct VatBoxSuggestions
{
    std::vector<VatBoxSuggestion> items; ///< In the order of the chart.
    std::string etag;
};

/* --- Vouchers --------------------------------------------------------- */

/** Something that a line is about, such as a cost centre or a project.
 *  Dimensions have a number, "1" to "999", and the company has names for
 *  them. */
struct LineObject
{
    std::string dimension;
    std::string code;
    std::string name;        ///< May be empty.
    /* Filled in when read, ignored when written: */
    std::string dimension_name {};
};

/** Where a voucher that came in a SIE file was before. */
struct VoucherOrigin
{
    int import;              ///< The number of the import.
    std::string program;     ///< What wrote the file, with its version.
    /** "A 12"; or the label that the balances had in the file: "#IB". */
    std::string voucher;
    std::string entered;     ///< The day that it was entered there, if known.
    std::string signature;   ///< Who entered it there, if known.
};

/** One line of a voucher. @a amount is in the company's currency,
 *  positive for debit and negative for credit. On an account in another
 *  currency @a foreign_amount is the amount in the account's currency,
 *  with the same sign; otherwise it is empty. */
struct VoucherLine
{
    std::string account;
    std::string amount;
    std::string foreign_amount;
    std::string text;
    /* Filled in when read, ignored when written: */
    std::string account_number;
    std::string account_name;
    std::vector<LineObject> objects {}; ///< Written as given.
};

struct NewVoucher
{
    std::string date;
    std::string text;
    std::string series;      ///< Empty: the company's default series.
    std::vector<VoucherLine> lines;
    /** The VAT period that the voucher belongs to when that is not the one
     *  its date is in: one that has been reported, by its key. Empty for
     *  most. */
    std::string vat_period {};
};

/** A supporting document on a voucher. One that was struck out was the
 *  wrong one, and is still there. */
struct VoucherDocument
{
    std::string id;
    std::string name;
    std::string kind;        ///< E.g. "application/pdf".
    int64_t size;
    bool struck;
    std::string struck_by;
    int64_t struck_at;       ///< 0 if it is not struck out.
    std::string reason;
};

/** What a voucher of the invoicing was made for (docs/design/16-invoices.md). */
struct VoucherOf
{
    std::string kind;        ///< "invoice".
    std::string id;
    std::string number;      ///< Of the invoice.
};

struct Voucher
{
    std::string id;
    std::string date;
    std::string text;
    std::string series;
    bool posted;             ///< Locked and numbered; cannot be changed.
    /** It was voided in the program that the books were moved here from: it
     *  is posted, and has a number, a date and a text but no lines. */
    bool voided;
    std::string period;      ///< The period of the series, once posted.
    int64_t number;          ///< The number in the series; 0 until posted.
    std::string voucher;     ///< "A 12"; empty until posted.
    int64_t entered;         ///< When it was first saved.
    int64_t sequence;        ///< Its place in the order of entry.
    std::vector<VoucherLine> lines;
    std::string corrects;      ///< The voucher this one corrects.
    std::string corrected_by;  ///< The voucher that corrects this one.
    std::string replaces;      ///< The voucher this one replaces.
    std::string signature;     ///< Who made the correction.
    std::string reason;        ///< Why the correction was made.
    std::vector<VoucherDocument> documents; ///< In the order they were put there.
    std::string vat_period;    ///< As in NewVoucher.
    /** The VAT period whose VAT the voucher moves to the settlement
     *  account, if it was made for that. */
    std::string vat_transfer;
    /** What of the invoicing made it, if anything did: it goes with that,
     *  and is not changed or corrected by itself. */
    std::optional<VoucherOf> of;
    std::optional<VoucherOrigin> origin; ///< If it was imported.
    std::string etag;
    /** The lines of bank statements that it is held against: their ids. */
    std::vector<std::string> bank_lines {};
};

struct VoucherQuery
{
    std::string from;        ///< First date; empty for no limit.
    std::string to;          ///< Last date; empty for no limit.
    std::string series;      ///< Empty for all.
    std::optional<bool> posted;
    std::string account;     ///< Only vouchers with a line on this account.
    int limit = 100;
    std::string after;       ///< The cursor from the page before.
    bool descending = false; ///< The latest first; the cursor goes on that way.
    /** In the order the vouchers were entered, whatever their dates: the
     *  order of the journal ("grundbok"). Otherwise by date and then in
     *  the order of entry. */
    bool by_entry = false;
    /** Only vouchers with this in their text or in the text of a line,
     *  whatever the case of the letters. */
    std::string text;
    /** Only the voucher with this number: "A 12", "A12", or "12" for
     *  number 12 in any series. */
    std::string voucher;
    /** Only vouchers with a line of this amount, debit or credit. */
    std::string amount;
    /** Only vouchers that have a document that is not struck out, or only
     *  those that have none; voided ones are in neither. */
    std::optional<bool> documents;
    /** Not a page but all of it, for a report that is made in one piece:
     *  @a limit and @a after are not used, and the answer is refused with
     *  "report.too-large" when it has more lines than this: a voucher is
     *  one line and each line of it one more. 0 for pages. */
    size_t whole = 0;
};

/* --- Supporting documents --------------------------------------------- */

/** A voucher that a document is on. */
struct DocumentVoucher
{
    std::string id;
    std::string voucher;     ///< "A 12"; empty until posted.
    std::string date;
    std::string text;
    bool posted;
    bool struck;
    std::string struck_by;
    int64_t struck_at;
    std::string reason;
};

struct Document
{
    std::string id;
    int64_t number;          ///< 1, 2, 3, ... in the order they came in.
    std::string name;
    std::string kind;
    int64_t size;
    std::string sha256;
    std::string note;
    int64_t added;
    std::string added_by;
    std::vector<DocumentVoucher> vouchers;
    /** Other documents with the same file: it has come in twice. */
    std::vector<std::string> same_file;
    /** The import that the document is the file of, if the books were moved
     *  here with it: it is kept, and is not in the inbox. 0 for others. */
    int import;
    /** The invoice that the document is the PDF of: kept with it. */
    std::string invoice;
    std::string etag;
    /** The bank statement that the document is the file of: kept with it,
     *  and not in the inbox. */
    std::string bank_statement {};
};

/** A document whose file is in place (DocumentFiles::store()). */
struct NewDocument
{
    std::string name;
    std::string note;
    StoredFile file;
    std::string voucher;     ///< Put it on this voucher too; empty for none.
};

/** A file that there is to be, and the documents that it belongs to. */
struct DocumentFile
{
    StoredFile file;
    std::vector<std::string> documents;
};

struct DocumentChange
{
    std::optional<std::string> name;
    std::optional<std::string> note;
};

struct DocumentQuery
{
    /** Only those that are on no voucher, or only those that are. */
    std::optional<bool> inbox;
    std::string text;        ///< In the name or the note, whatever the case.
    int limit = 100;
    std::string after;       ///< The cursor from the page before.
    bool descending = false; ///< The latest first.
};

/* --- Voucher templates ------------------------------------------------ */

/** One line of a voucher template. @a share says where the line gets its
 *  amount when the template is used with an amount: "amount" (@a value,
 *  always the same), "percent" (@a value percent of the amount) or "rest"
 *  (what the other lines leave, on the side that makes the voucher
 *  balance). @a side is "debit" or "credit"; a rest line has none.
 *  @a value is a positive decimal number; a rest line has none. */
struct TemplateLine
{
    std::string account;
    std::string side;
    std::string share;
    std::string value;
    std::string text;
    /* Filled in when read, ignored when written: */
    std::string account_number;
    std::string account_name;
};

/** A voucher to start from. It has at least two lines and at most
 *  Company::most_template_lines, exactly one of them a rest line. */
struct NewVoucherTemplate
{
    std::string name;        ///< At most 60 characters; no two are the same.
    std::string text;        ///< The text of the voucher.
    std::string series;      ///< Empty: the series that is the default then.
    std::vector<TemplateLine> lines;
};

struct VoucherTemplate
{
    std::string id;
    std::string name;
    std::string text;
    std::string series;
    std::vector<TemplateLine> lines;
    std::string etag;
};

/* --- Posting, correcting, fiscal years -------------------------------- */

struct LockGroup
{
    std::string series;
    std::string period;
    int count;
    int64_t first_number;
};

/** What a lock through @a date would post. A lock cannot be undone, so
 *  it names the etag of the plan that was looked at, and is refused if
 *  the plan is no longer the same. */
struct LockPlan
{
    std::string date;
    int total;               ///< Vouchers that would be posted.
    std::vector<LockGroup> groups;
    /** The last days of fiscal years with the cash method that have invoices
     *  which are neither paid nor entered: after the lock it is too late. */
    std::vector<std::string> cash_closings;
    std::string etag;
};

struct LockOutcome
{
    std::string date;
    int posted;
};

struct CorrectionRequest
{
    std::string date;
    std::string reason;
    bool with_replacement = false; ///< Also make a copy to put right.
    /** As in NewVoucher, for the correcting voucher and the copy. Without
     *  it they belong to the period that the voucher was said to belong to,
     *  if it was; empty for the one of their date. */
    std::optional<std::string> vat_period {};
};

struct Correction
{
    Voucher correction;
    std::optional<Voucher> replacement;
};

struct FiscalYear
{
    std::string key;         ///< Its name in the voucher series, e.g. "2026".
    std::string start;
    std::string end;
    bool stored;             ///< False for a year that is only worked out.
    bool closed;
    std::string closed_by;
};

/** What is waiting to be posted past its time limit. */
struct Overdue
{
    int cash;                ///< Cash transactions past the next working day.
    int other;
    std::string oldest;      ///< The earliest date among them; empty if none.
};

/* --- History and checks ----------------------------------------------- */

struct Event
{
    int64_t number;
    int64_t time;
    std::string type;
    std::string signature;
    std::string text;
};

struct Issue
{
    std::string code;        ///< E.g. "gap", "changed", "history-changed".
    std::string series;
    std::string period;
    int64_t number;
    std::string voucher;     ///< The voucher concerned, if one is.
    std::string document;    ///< The supporting document, if one is.
                             ///< For "vat-return-changed" the period is that
                             ///< of the return and the number its number;
                             ///< for "import-changed" the number is its.
};

/* --- Reports ---------------------------------------------------------- */

struct TrialBalanceRow
{
    std::string account;
    std::string number;
    std::string name;
    std::string type;
    std::string opening;     ///< Balance sheet accounts: all before the period.
                             ///< Income and expense: from the start of the
                             ///< fiscal year that the period begins in.
    std::string debit;       ///< The period's debits, in the company's currency.
    std::string credit;      ///< The period's credits, as a positive number.
    std::string closing;
};

struct TrialBalance
{
    std::string from;
    std::string to;
    std::string currency;
    std::vector<TrialBalanceRow> rows; ///< Accounts with a balance or movement.
    std::string debit;                 ///< Sums of the period.
    std::string credit;
};

/** One entry on an account, with what the law asks of an entry in the
 *  ledger: its voucher, its place in the order of entry, and what it was
 *  entered against. */
struct LedgerLine
{
    std::string voucher_id;
    std::string voucher;     ///< "A 12"; empty for one that is not posted.
    std::string date;
    std::string text;
    std::string amount;
    std::string balance;     ///< The account's balance after this line.
    std::string series;
    int64_t number;          ///< The number in the series; 0 until posted.
    int64_t sequence;        ///< The voucher's place in the order of entry.
    int64_t entered;         ///< When the voucher was first saved.
    bool posted;
    /** The numbers of the other accounts of the voucher, in its order. */
    std::vector<std::string> counter_accounts;
    /** On an account in another currency: the amount in that currency. */
    std::string foreign_amount;
};

struct LedgerQuery
{
    std::string account;
    std::string from;
    std::string to;
    int limit = 500;
    std::string after;       ///< The cursor from the page before.
    bool posted_only = false; ///< Leave out vouchers that are not posted.
    /** Not a page but all of it, for a report that is made in one piece:
     *  @a limit and @a after are not used, and the answer is refused with
     *  "report.too-large" when it has more lines than this: every entry
     *  is one. 0 for pages. */
    size_t whole = 0;
};

/** One page of an account's ledger for a period. @a opening, @a debit,
 *  @a credit and @a closing are for the whole period; each line carries
 *  the balance after it, whichever page it is on. */
struct Ledger
{
    Account account;
    std::string from;
    std::string to;
    std::string opening;
    std::string closing;
    std::vector<LedgerLine> lines;
    std::string next;        ///< The cursor for the next page; empty at the end.
    std::string debit;       ///< The period's debits.
    std::string credit;      ///< The period's credits, as a positive number.
};

struct GeneralLedgerQuery
{
    std::string from;
    std::string to;
    int limit = 500;         ///< Lines in all, over the accounts of the page.
    std::string after;
    bool posted_only = false;
    /** Not a page but all of it, for a report that is made in one piece:
     *  @a limit and @a after are not used, and the answer is refused with
     *  "report.too-large" when it has more lines than this: every entry
     *  is one, and every account one more. 0 for pages. */
    size_t whole = 0;
};

/** One account of the general ledger. Its sums are for the whole period.
 *  Where the lines of an account do not fit on a page, @a more says that
 *  they go on on the next one, and there @a continued says that the
 *  first of them were on the page before. */
struct LedgerSection
{
    Account account;
    std::string opening;
    std::string debit;
    std::string credit;
    std::string closing;
    std::vector<LedgerLine> lines;
    bool continued;
    bool more;
};

/** The whole ledger ("huvudbok") for a period: every account that has a
 *  balance or an entry, in the order of the chart, a page at a time. */
struct GeneralLedger
{
    std::string from;
    std::string to;
    std::string currency;
    std::vector<LedgerSection> accounts;
    std::string next;
};

/* --- The balance report and the result report ------------------------- */

/** One part of the layout of a report (design 10, section 4). The layout
 *  is data that belongs to the chart of accounts, not to the program: the
 *  server reads it from a file and hands it over as this.
 *
 *  @a kind is "group" (a heading over @a children), "accounts" (a heading
 *  over the accounts that @a ranges or @a types point out), "rest" (the
 *  accounts that nothing else points out), "result" (in the balance
 *  report: the result that has not been carried to equity) or "total"
 *  (the sum of every account above it in the report). */
struct LayoutNode
{
    std::string kind;
    std::string id;
    std::map<std::string, std::string> title; ///< By language: "sv", "en".
    /** Shown with the sign turned: liabilities, equity, income. Set for a
     *  node and everything under it. */
    bool credit = false;
    /** Account numbers by their first digits, as inclusive ranges:
     *  "19", "10-13", "8900-8989". */
    std::vector<std::string> ranges;
    std::vector<std::string> types; ///< Account types, as in Account::type.
    /** Put the accounts under the headings that the chart itself has. */
    bool chart_headings = false;
    std::vector<LayoutNode> children;
};

struct ReportLayout
{
    std::string id;
    std::vector<LayoutNode> balance;
    std::vector<LayoutNode> result;
};

/** Whether a layout is one that the reports can be made with; if not,
 *  why ("report-layout.invalid"). */
Result<void> check_layout (const ReportLayout& layout);

struct ReportQuery
{
    std::string from;
    std::string to;
    bool posted_only = false;           ///< Leave out vouchers that are not posted.
    bool compare_previous_year = false; ///< Columns for the year before as well.
};

/** A column of a report: what it is ("opening", "period", "closing",
 *  "previous-closing"; "period", "year", "previous-period",
 *  "previous-year") and the dates it covers. @a from is empty for a
 *  balance, which covers everything up to @a to. */
struct ReportColumn
{
    std::string id;
    std::string from;
    std::string to;
};

/** A row of a report. @a kind is "heading" (with the sum of what is
 *  under it), "account", "computed" or "total"; @a level is how deep in
 *  the layout it stands. The amounts are as they are to be shown, one for
 *  each column. */
struct ReportRow
{
    std::string kind;
    int level;
    std::string id;      ///< Of the part of the layout; empty for an account.
    std::string label;
    std::string account; ///< The account's identity, on its row.
    std::string number;  ///< The account's number; a heading of the chart has one too.
    std::vector<std::string> amounts;
};

struct Report
{
    std::string kind;    ///< "balance" or "result".
    std::string layout;
    std::string from;
    std::string to;
    std::string currency;
    bool posted_only;
    std::vector<ReportColumn> columns;
    std::vector<ReportRow> rows;
    /** The balance report: assets less equity and liabilities, for each
     *  column; zero when the books balance. Empty for the result report. */
    std::vector<std::string> difference;
};

/* --- VAT -------------------------------------------------------------- */

/** A VAT return that was made. */
struct VatReturn
{
    int number;              ///< 1 for the first one of the period.
    int64_t made;            ///< When.
    std::string made_by;
    std::string organisation_number; ///< As it is in the file.
    std::string sha256;      ///< Of the file.
    std::string voucher;     ///< The one that moved the VAT; empty if none did.
    std::map<std::string, int64_t> declared; ///< By box, 49 too.
};

/** A span of time that a VAT return is for. */
struct VatPeriod
{
    std::string key;         ///< "202603": the year and the last month.
    std::string start;
    std::string end;
    std::string due;         ///< Empty if it is not known: see vat.hpp.
    bool ended;              ///< Its last day has passed.
    /** "open" until a return has been made, then "reported", or "changed"
     *  when the books say something else than the last return did. */
    std::string state;
    /** Box 49 as it is now, with the vouchers that are not posted. */
    int64_t to_pay;
    std::vector<VatReturn> returns; ///< The first one first.
};

/** What an account comes to in a box, with the sign of the box. */
struct VatAccount
{
    std::string account;
    std::string number;
    std::string name;
    std::string amount;
};

/** A box of the VAT return. @a amount is what its accounts come to, and
 *  @a declared what is declared: whole kronor, the öre dropped. Box 49 is
 *  worked out from the other boxes. */
struct VatBox
{
    std::string number;      ///< "05", "10", ...
    std::string section;     ///< The part of the form; see vat.hpp.
    std::string title;       ///< In the company's language.
    std::string amount;
    int64_t declared;
    std::vector<VatAccount> accounts;
};

/** Something to look at before the period is reported. @a code is the id of
 *  one of Skatteverket's checks ("FK001", "RK009") or one of these:
 *  "tax-without-box" (VAT on accounts without a box), "sales-without-box",
 *  "preliminary" (vouchers in the period that are not posted),
 *  "earlier-not-reported" (periods before this one), "cash-closing-due"
 *  (invoices that are not paid at the end of a fiscal year with the cash
 *  method, and that have not been entered). */
struct VatRemark
{
    std::string code;
    bool stops;              ///< The period cannot be reported as it is.
    std::string text;        ///< In the company's language.
    std::vector<VatAccount> accounts; ///< Debit positive.
    int count;               ///< Of vouchers, or of periods.
};

/** A voucher that the report does not count by its date. */
struct VatVoucher
{
    std::string id;
    std::string voucher;     ///< "A 12"; empty until posted.
    std::string date;
    std::string text;
    bool posted;
};

/** What reporting a period would do, as it is now. */
struct VatFiling
{
    /** Why it cannot be done, if it cannot, besides the remarks that stop
     *  it. The codes are those that file_vat_return() refuses with. */
    std::vector<Error> hindrances;
    int to_post;             ///< Vouchers that would be posted.
    /** The voucher that would move the VAT to the settlement account: its
     *  date, and its lines with debit positive. No lines if there is
     *  nothing to move. */
    std::string transfer_date;
    std::vector<VatAccount> transfer;
    std::string etag;        ///< For file_vat_return().
};

struct VatReport
{
    VatPeriod period;
    std::string currency;
    bool posted_only;
    std::vector<VatBox> boxes;       ///< All of them, in the order of the file.
    std::vector<VatRemark> remarks;
    /** Those that move the VAT of the period to the settlement account:
     *  they are not counted. */
    std::vector<VatVoucher> transfers;
    /** Those that belong to the period though their date does not. */
    std::vector<VatVoucher> moved;
    /** Only in a report with the vouchers that are not posted: they would
     *  be, so that report has what would be declared. */
    std::optional<VatFiling> filing;
};

/** What came of reporting a period. */
struct VatFiled
{
    VatReturn made;
    int posted;              ///< Vouchers that were posted.
    std::optional<Voucher> transfer;
};

/** The file for Skatteverket's e-service. */
struct VatFile
{
    std::string name;
    std::string content;
};

/* --- The rows of a tax form (design 18) ------------------------------- */

struct TaxFormAccount
{
    std::string id;
    std::string number;
    std::string name;
    std::string amount;      ///< In the sign of the row, exact.
};

/** A field of the form with what the year comes to in it. */
struct TaxFormRow
{
    std::string code;        ///< "7201".
    std::string row;         ///< "2.1": what the form calls it.
    /** "assets", "equity-liabilities", "result", or "year" for the result
     *  of the year. */
    std::string part;
    std::string sign;        ///< "+", "-" or empty: what the form prints.
    std::string title;       ///< In the company's language.
    int64_t amount;          ///< In whole units, as it is filed.
    std::string exact;
    std::vector<TaxFormAccount> accounts;
    /** The result of the year, when it is in the row without having been
     *  moved to an account of it; empty otherwise. */
    std::string result_added;
};

/** What a check of the rows found. @a id is one of "sru.…" (sru.hpp). */
struct TaxFormFinding
{
    std::string id;
    bool stops;              ///< The files cannot be made as it is.
    std::string text;        ///< In the company's language.
    std::vector<std::string> accounts; ///< Their numbers.
    std::vector<std::string> fields;   ///< Their codes.
    std::string amount;      ///< Where there is one.
};

/** One of the two files that were made of the rows. */
struct TaxFormFile
{
    std::string name;        ///< "INFO.SRU" or "BLANKETTER.SRU".
    int64_t size;
    std::string sha256;
};

struct TaxFormFiledRow
{
    std::string code;
    int64_t amount;          ///< In whole units.
    bool operator== (const TaxFormFiledRow&) const = default;
};

/** The files that were made of the rows of a year, and the rows as they
 *  were then. It is kept as it is: a new one is made when the books say
 *  something else. */
struct TaxFormFiling
{
    int64_t number;          ///< In the series of the company's filings.
    std::string year;        ///< The key of the fiscal year.
    std::string start;
    std::string end;
    std::string form;
    std::string period;
    std::string fields_of;
    Moment made_at;
    std::string made_by;
    std::string result;      ///< Of the year, exact.
    std::vector<TaxFormFiledRow> rows; ///< Those that are not zero.
    std::vector<TaxFormFile> files;
};

/** The rows of a fiscal year in the tax form of the company: INK2R for a
 *  limited company, the balance sheet and the income statement of NE for a
 *  sole trader. Without a form (nobody has said what the company is, or it
 *  is something that has none here) there are no rows, and a finding says
 *  so. */
struct TaxFormStatement
{
    std::string year;        ///< The key of the fiscal year.
    std::string start;
    std::string end;
    std::string currency;
    std::string legal_form;
    std::string form;        ///< "INK2R", "NE", or empty.
    std::string period;      ///< "2026P4": the period that the year is of.
    /** The period that the fields were read for, which may be an earlier
     *  one. */
    std::string fields_of;
    std::vector<TaxFormRow> rows; ///< Every field, in the order of the form.
    std::string result;      ///< Of the year; a profit is positive.
    std::vector<TaxFormFinding> findings;
    bool stopped;            ///< A finding stops.
    /** "open": no files have been made of the year; "filed": the last files
     *  say what the books say; "changed": they do not. "none" without a
     *  form. */
    std::string state;
    std::vector<TaxFormFiling> filings; ///< Of the year, the first first.
    std::string etag;
};

/** A fiscal year and how far its tax form has come. */
struct TaxFormYear
{
    std::string year;        ///< The key of the fiscal year.
    std::string start;
    std::string end;
    bool closed;
    std::string form;        ///< "INK2R", "NE", or empty.
    std::string period;
    std::string state;       ///< As in TaxFormStatement.
    int filings;
    Moment filed_at;         ///< When the last files were made, if any were.
};

struct TaxFormYears
{
    std::string legal_form;  ///< What the company is said to be, or empty.
    /** What its organisation number and its chart of accounts say, or
     *  empty; for the one who is to say. */
    std::string suggested_legal_form;
    std::vector<TaxFormYear> items; ///< The latest first.
};

/** An account whose number has another field in the table than the
 *  account has. */
struct TaxFormSuggestion
{
    std::string account;
    std::string number;
    std::string name;
    std::string current;     ///< The codes that the account has; may be empty.
    std::string suggested;
    /** The number does not settle it: why somebody should look at it, in
     *  the company's language. Empty otherwise. */
    std::string review;
};

struct TaxFormSuggestions
{
    std::string form;        ///< The form that the codes are fields of.
    std::string table;       ///< The id of the table.
    std::vector<TaxFormSuggestion> items; ///< In the order of the chart.
    std::string etag;
};

/** One of the two files, as it is fetched. */
struct TaxFormFileContent
{
    std::string name;
    std::string content;     ///< In ISO 8859-1.
};

/* --- System documentation (design 25) --------------------------------- */

/** A version of the system documentation that has been kept. @a reason is
 *  "request", "posting" or "year-closed". */
struct SystemDocumentationVersion
{
    int64_t number = 0;
    Moment kept_at;
    std::string kept_by;
    std::string reason;
    std::string fingerprint; ///< SHA-256 of what the document says, in hex.
    std::string rules;       ///< The stamp of the rules of processing.
    std::string program;     ///< "GnuCash SE 5.90".
    int64_t size = 0;        ///< Of the document, in bytes.
};

/** A version with its document: JSON, as it was given to be kept. */
struct SystemDocumentationKept
{
    SystemDocumentationVersion version;
    std::string content;
};

/** A document to keep. The command layer does not read it: what it says
 *  is the book host's to know (design 25 section 5). */
struct NewSystemDocumentation
{
    std::string content;
    std::string fingerprint;
    std::string rules;
    std::string program;
    std::string reason = "request";
};

/** The company's own words in the system documentation; each at most 4 000
 *  characters. */
struct SystemDocumentationNotes
{
    std::string bookkeeping;   ///< Who keeps the books, and how often.
    std::string archive;       ///< Where backups and papers are kept.
    std::string other_systems; ///< Payroll, cash registers and the like.
    std::string other;
    std::string etag {};
};

/* --- SIE import (design 14) ------------------------------------------- */

/** What is chosen for an import; what is empty is suggested. */
struct SieChoices
{
    std::string encoding;    ///< "cp437", "utf-8" or "windows-1252".
    /** "books": the company's books, posted with the numbers of the file;
     *  or "vouchers": entered as preliminary. */
    std::string kind;
    std::map<std::string, std::string> series; ///< Here, by that in the file.
    /** The number of the account that what the opening balances do not come
     *  to is put on. */
    std::string difference_account;
    std::string lock_date;
    /** Date vouchers in a posted period the first open day. */
    bool redate = false;
};

/** Something found in the file, or about what it would become. @a weight is
 *  "stops", "confirm" or "remark"; @a code is stable, and is what clients
 *  have a text for; @a line is 0 if it is not about a line. */
struct SieFinding
{
    std::string weight;
    std::string code;
    int line;
    std::string detail;
};

struct SieSeries
{
    std::string in_file;
    std::string code;
    bool is_new;
    int vouchers;
    int64_t first;           ///< 0 for vouchers that are not posted.
    int64_t last;
    std::string gaps;        ///< Numbers that the file lacks: "5–7, 12".
    /** Numbers of vouchers that have no rows in the file: they were voided. */
    std::string voided;
    bool renumbered;
};

/** A voucher that would be made from the balances of the file. */
struct SieBalanceVoucher
{
    std::string series;
    int64_t number;
    std::string date;
    std::string origin;      ///< "opening", "year", "month" or "result".
    int rows;
    std::string debit;       ///< What the rows on the debit side come to.
};

struct SieDifference
{
    std::string account;
    std::string in_file;
    std::string here;        ///< What the vouchers of the file come to.
};

/** What the file says of its balances, against what its vouchers come to
 *  and what stands here. The states are "agrees", "differs",
 *  "not-in-file", "from-balances", "from-file" and "not-checked". */
struct SieReconciliation
{
    std::string closing;     ///< #UB and #RES of the year of the file.
    int compared;            ///< Accounts.
    int differing;
    std::vector<SieDifference> differences; ///< The first ones.
    std::string opening;     ///< #IB against what stands here.
    int opening_differing;
};

/** How many findings there are of a code, also of those not listed;
 *  @a effect is "balances", "numbering" or "none". */
struct SieFindingCount
{
    std::string code;
    std::string weight;
    std::string effect;
    int count;
};

/** What a file has that is not read in: "budget", "object-balances",
 *  "object-periods", "quantities", or "record" with its label. */
struct SieNotRead
{
    std::string what;
    std::string record;
    int count;
};

struct SieOtherName
{
    std::string number;
    std::string here;
    std::string in_file;
};

struct SieYear
{
    std::string start;
    std::string end;
};

/** What is in a file, and what would be done with it. */
struct SieCheck
{
    std::string sha256;
    std::string encoding;
    bool encoding_certain;   ///< The guess is sure.
    std::vector<std::string> samples; ///< Texts with letters beyond ASCII.
    int type;
    std::string program;
    std::string program_version;
    std::string written;
    std::string company;
    std::string organisation_number;

    std::string kind;
    std::string kind_reason; ///< "chosen", "balances" or "no-balances".
    bool has_vouchers;       ///< The company has vouchers already.
    std::vector<SieYear> years; ///< To be set up, or there already.
    int accounts;            ///< In the file.
    int new_accounts;
    int hidden_accounts;     ///< Of the new ones: nothing in the file is on them.
    int shown_accounts;      ///< Hidden here, and used by the file.
    std::vector<SieOtherName> other_names;
    std::vector<SieSeries> series;
    int vouchers;            ///< Those of the file that would be read in.
    /** Those that would be made from balances alone: opening balances, and
     *  years that the file has no vouchers for. */
    int balance_vouchers;
    std::vector<SieBalanceVoucher> balance_entries;
    /** What the opening balances come to, if that is not zero, and the
     *  number of the account that it would be put on. */
    std::string difference;
    std::string difference_account;
    std::string lock_date;   ///< The books would be posted through this day.
    int in_posted_period;
    std::string open_day;    ///< The first day that can be entered on.
    SieReconciliation reconciliation;
    /** Rows that were added to and removed from vouchers in the other
     *  program; what the vouchers became is what is read in. */
    int rows_added;
    int rows_removed;
    std::vector<SieNotRead> not_read;

    std::vector<SieFinding> findings;
    int more_findings;       ///< Beyond those that are listed.
    std::vector<SieFindingCount> finding_counts;
    bool stopped;            ///< It cannot be imported as it is.
    bool to_confirm;         ///< Not without somebody saying that it is right.
    std::string etag;        ///< For import_sie().
};

/** An import that was made. */
struct SieImport
{
    int number;
    int64_t time;
    std::string imported_by;
    std::string kind;
    std::string file_name;
    std::string sha256;
    std::string document;    ///< The file, among the supporting documents.
    std::string program;
    std::string start;       ///< The fiscal year of the file, for "books".
    std::string end;
    int vouchers;
    int balance_vouchers;
    int accounts;            ///< That were made.
    std::string series;      ///< "A 1-295, B 1-12".
};

/** What a SIE file of the books is to hold. */
struct SieExportQuery
{
    /** 1: the balances of the year; 2: those of the periods too; 3: and
     *  what of them belongs to objects; 4: and the vouchers. */
    int type = 4;
    std::string year;        ///< The key of a fiscal year, or a day in one.
    bool posted_only = true; ///< Without what is preliminary.
    std::string program;     ///< What writes the file, and its version.
    std::string program_version;
    std::string written_by;  ///< Who asked for it; may be empty.
};

/** Something about a file that whoever takes it should know. */
struct SieRemark
{
    std::string code;        ///< "sie-export.opening-not-zero", …
    std::string detail;      ///< An amount or a number, as text.
};

/** The books of a fiscal year as a SIE file. */
struct SieExport
{
    int type;
    std::string file_name;   ///< What to call it: the company, the year, ".se".
    FiscalYear year;
    /** The year before, whose balances are in the file to compare with. */
    std::optional<FiscalYear> previous;
    bool posted_only;
    int accounts;
    int vouchers;            ///< With the voided ones; 0 unless type 4.
    int voided;              ///< Of them: written without rows.
    /** Preliminary vouchers of the year: left out if posted_only, and
     *  otherwise in the file, without numbers. */
    int preliminary;
    int objects;             ///< 0 unless type 3 or 4.
    /** Characters that the character set of the files lacks, written as
     *  "?". */
    int replaced;
    std::vector<SieRemark> remarks;
    std::string bytes;       ///< The file: codepage 437, with a checksum.
};

/* --- The company's books ---------------------------------------------- */

/** One company's books. If a command fails after it has begun to change
 *  the books, what is in memory is no longer what is stored: from then
 *  on needs_reload() is true and everything else is refused with
 *  "reload-required", until the company has been closed and opened
 *  again. */
class Invoicing;
class Bank;

class Company
{
public:
    /** Create a company in new storage. @a uri is the engine's:
     *  "sqlite3:///path", "postgres://user:password@host/database" (an
     *  existing, empty database) or "xml:///path". */
    static Result<std::unique_ptr<Company>> create (const std::string& uri,
                                                    const NewCompany& company);
    static Result<std::unique_ptr<Company>> open (const std::string& uri,
                                                  const OpenOptions& options = {});
    ~Company ();
    Company (const Company&) = delete;
    Company& operator= (const Company&) = delete;

    bool needs_reload () const;

    /** Build what is kept in memory beside the books (the registers of
     *  the list of vouchers and of what the accounts come to) now, and
     *  not when the first one asks. For a book host, before it says that
     *  it is ready. */
    void warm ();

    /** Who the commands that follow are made by; signs what they do. */
    void set_actor (const std::string& actor);

    Result<CompanyInfo> info () const;
    Result<CompanyInfo> update_company (const CompanyChange& change,
                                        const std::string& etag);

    Result<std::vector<Series>> series () const;
    Result<Series> add_series (const NewSeries& series);

    /** Read a chart of accounts from a template into a company that has
     *  no accounts ("chart.not-empty" otherwise). One unit in the storage
     *  and one entry in the processing history. */
    Result<ChartLoaded> load_chart (const ChartSource& source);

    /** What the server knows of the charts that companies have: which
     *  accounts have a part to play, and which rules and layout go with
     *  each. Told when the company has been opened, and kept in memory
     *  only; without it, and for a chart that is not among them, the
     *  accounts are those of chart::Roles. */
    void set_charts (std::vector<chart::Facts> charts);
    /** The layout of the reports for a report that ends on a day: the one
     *  that the company has chosen, or, before a change of the chart to
     *  another edition, the one it had then. Empty if it had none. */
    Result<std::string> report_layout_on (const std::string& day) const;

    /** What it would take to change the chart of accounts to another
     *  edition from @a day, which is the first day of a fiscal year that
     *  is not closed and is after every earlier change
     *  ("chart-edition.day-invalid", "chart-edition.year-closed",
     *  "chart-edition.day-before-edition"). Design 19. */
    Result<ChartEditionPlan> chart_edition_plan (const ChartEditionSource& source,
                                                 const std::string& day) const;
    /** Make the change: all of it or nothing, and one event in the
     *  processing history. @a etag is that of the plan that was looked at
     *  ("conflict" if it is not what would be done now), and @a choices
     *  what was chosen in it ("chart-edition.name-not-in-plan",
     *  "chart-edition.replacement-not-in-plan",
     *  "chart-edition.replacement-invalid",
     *  "chart-edition.replacement-currency" for an account in another
     *  currency than the company's, "chart-edition.balances-posted" when
     *  something would be moved on a day that is posted). */
    Result<ChartEditionDone> change_chart_edition (const ChartEditionSource& source,
                                                   const std::string& day,
                                                   const chart::Choices& choices,
                                                   const std::string& etag);

    Result<std::vector<Account>> accounts () const;
    Result<Account> account (const std::string& id) const;
    Result<Account> create_account (const NewAccount& account);
    Result<Account> update_account (const std::string& id,
                                    const AccountChange& change,
                                    const std::string& etag);
    /** Refused for an account that has accounts under it, vouchers, or a
     *  voucher template that uses it. */
    Result<void> delete_account (const std::string& id, const std::string& etag);

    /** The accounts that have another box of the VAT return than @a from
     *  has for their numbers. */
    Result<VatBoxSuggestions>
    vat_box_suggestions (const VatSuggestions& from) const;
    /** Give some of those accounts, by their ids, the boxes suggested.
     *  @a etag is that of the suggestions that were looked at. One entry in
     *  the processing history. @return how many accounts were changed. */
    Result<int> accept_vat_boxes (const VatSuggestions& from,
                                  const std::vector<std::string>& accounts,
                                  const std::string& etag);

    Result<Voucher> create_voucher (const NewVoucher& voucher);
    Result<Voucher> voucher (const std::string& id) const;
    Result<Page<Voucher>> vouchers (const VoucherQuery& query) const;
    /** Only a voucher that is not posted can be changed or deleted. */
    Result<Voucher> update_voucher (const std::string& id,
                                    const NewVoucher& voucher,
                                    const std::string& etag);
    Result<void> delete_voucher (const std::string& id, const std::string& etag);

    /** The supporting documents. Their files are kept in the directory
     *  that the company was opened with; whoever adds a document has put
     *  its file there first, which needs neither this class nor its
     *  thread. */
    const DocumentFiles* document_files () const;
    Result<Page<Document>> documents (const DocumentQuery& query) const;
    Result<Document> document (const std::string& id) const;
    Result<Document> add_document (const NewDocument& document);
    /** A file was put in place for a document that did not come to be:
     *  remove it, unless a document has it. */
    void drop_file (const std::string& sha256);
    Result<Document> update_document (const std::string& id,
                                      const DocumentChange& change,
                                      const std::string& etag);
    /** Refused for one that is on a posted voucher ("document.posted").
     *  Its file goes too, unless another document has the same. */
    Result<void> delete_document (const std::string& id, const std::string& etag);
    /** Each of these gives the voucher as it is then. */
    Result<Voucher> link_document (const std::string& id,
                                   const std::string& voucher);
    Result<Voucher> unlink_document (const std::string& id,
                                     const std::string& voucher);
    Result<Voucher> strike_document (const std::string& id,
                                     const std::string& voucher,
                                     const std::string& reason);
    /** The files that there are to be, each once: for reading them all
     *  through, which is not for the engine's thread. */
    Result<std::vector<DocumentFile>> document_list () const;

    /** Customers, articles, invoices and what is owed (invoicing.hpp). */
    Invoicing& invoicing ();
    /** The accounts at banks and their statements (bank.hpp). */
    Bank& bank ();

    static constexpr size_t most_template_lines = 40;

    /** The company's voucher templates, by name. */
    Result<std::vector<VoucherTemplate>> templates () const;
    Result<VoucherTemplate> voucher_template (const std::string& id) const;
    Result<VoucherTemplate> create_template (const NewVoucherTemplate& made);
    Result<VoucherTemplate> update_template (const std::string& id,
                                             const NewVoucherTemplate& made,
                                             const std::string& etag);
    Result<void> delete_template (const std::string& id,
                                  const std::string& etag);

    Result<LockPlan> plan_lock (const std::string& date) const;
    /** @a plan_etag is the etag of the plan for the same date. */
    Result<LockOutcome> lock_through (const std::string& date,
                                      const std::string& plan_etag);
    Result<Overdue> overdue () const;
    Result<Correction> correct (const std::string& id,
                                const CorrectionRequest& request);

    Result<std::vector<FiscalYear>> fiscal_years () const;
    Result<FiscalYear> define_fiscal_year (const std::string& start,
                                           const std::string& end);
    /** Lock the fiscal year that @a date lies in through its last day and
     *  mark it closed. */
    Result<LockOutcome> close_fiscal_year (const std::string& date);
    /** Enter the voucher for the result of the fiscal year that @a date
     *  lies in: between @a result_account (income statement) and
     *  @a equity_account (balance sheet), dated the last day of the year,
     *  with @a text as its text. It is preliminary until the year is
     *  locked. */
    Result<Voucher> result_voucher (const std::string& date,
                                    const std::string& result_account,
                                    const std::string& equity_account,
                                    const std::string& text);

    /** The processing history: the oldest entry first, or with
     *  @a descending the latest first. The cursor goes on in the order it
     *  was given in. */
    Result<Page<Event>> history (int limit = 100,
                                 const std::string& after = "",
                                 bool descending = false) const;
    /** Check the series, the processing history and the supporting
     *  documents, whose files are to be there and of the right size. What
     *  is found is recorded in the history, unless it is what was found
     *  the last time. */
    Result<std::vector<Issue>> verify ();

    /** With @a posted_only, vouchers that are not posted are left out. */
    Result<TrialBalance> trial_balance (const std::string& from,
                                        const std::string& to,
                                        bool posted_only = false) const;
    Result<Ledger> ledger (const LedgerQuery& query) const;
    Result<GeneralLedger> general_ledger (const GeneralLedgerQuery& query) const;
    /** The balance report ("balansrapport"): what stands on the balance
     *  sheet accounts when the period begins, what the period changed and
     *  what stands there when it ends, laid out as @a layout says. */
    Result<Report> balance_report (const ReportLayout& layout,
                                   const ReportQuery& query) const;
    /** The result report ("resultatrapport"): income and expenses of the
     *  period and of the fiscal year up to its end. The voucher that
     *  carries a year's result to equity is not counted. */
    Result<Report> result_report (const ReportLayout& layout,
                                  const ReportQuery& query) const;

    /** The rows of the fiscal year with the key @a year in the company's
     *  tax form ("fiscal-year.not-found"). @a forms are the fields of the
     *  forms that there are (se/data/sru/forms/). Design 18. */
    Result<TaxFormStatement>
    tax_form_statement (std::span<const sru::Form> forms,
                        const std::string& year) const;
    /** The fiscal years, the latest first, and how far the tax form of
     *  each has come. */
    Result<TaxFormYears> tax_form_years (std::span<const sru::Form> forms) const;
    /** The accounts whose codes are not those that @a table gives their
     *  numbers: what a company that had its chart of accounts before it had
     *  the table is offered. */
    Result<TaxFormSuggestions> tax_form_suggestions (const sru::Table& table) const;
    /** Give the accounts with the ids @a accounts the codes that are
     *  suggested for them; @a etag is that of the suggestions ("conflict").
     *  One entry in the processing history. Returns how many. */
    Result<int> accept_tax_form_codes (const sru::Table& table,
                                       const std::vector<std::string>& accounts,
                                       const std::string& etag);
    /** Make the two files of the rows of a year, and keep them with the
     *  rows as they are. @a etag is that of the statement that was looked
     *  at ("conflict"); @a program is the name and the version that
     *  INFO.SRU says made it. Refused when a finding stops ("sru.stopped")
     *  and when the last files of the year say what the books say
     *  ("sru.unchanged"). */
    Result<TaxFormFiling> file_tax_form (std::span<const sru::Form> forms,
                                         const std::string& year,
                                         const std::string& etag,
                                         const std::string& program);
    /** What was made with a number ("sru-filing.not-found"). */
    Result<TaxFormFiling> tax_form_filing (int64_t number) const;
    /** One of its files, "INFO.SRU" or "BLANKETTER.SRU", as it was made
     *  ("sru-file.not-found"). */
    Result<TaxFormFileContent> tax_form_file (int64_t number,
                                              const std::string& name) const;

    /** The VAT periods from the day that VAT is reported from here through
     *  the one that it is today. None if the company does not report VAT. */
    Result<std::vector<VatPeriod>> vat_periods () const;
    /** The VAT report for the period with the key @a period
     *  ("vat.period-not-found"). Design 13. */
    Result<VatReport> vat_report (const std::string& period,
                                  bool posted_only = true) const;
    /** Report a period: make the voucher that moves the VAT to the
     *  settlement account, unless @a without_transfer, post everything
     *  through the last day of the period, and keep what was declared. For
     *  a period that was reported before, a return that replaces the last
     *  one. @a etag is that of VatReport::filing. Nothing is sent to
     *  anyone. */
    Result<VatFiled> file_vat_return (const std::string& period,
                                      const std::string& etag,
                                      bool without_transfer = false);
    /** The file of a return that was made, by its number, the same as it
     *  was then; or with 0 a draft, with what would be declared now. */
    Result<VatFile> vat_file (const std::string& period, int number) const;

    /** What importing a SIE file would do. Nothing is changed. @a chart has
     *  the headings and types that accounts get, and the layout of the
     *  reports if the company has chosen none. */
    Result<SieCheck> check_sie (std::string_view bytes, const SieChoices& choices,
                                const ChartSource& chart) const;
    /** Do it: all of it or nothing. @a file is the same file, in place among
     *  the files of the documents, and @a etag that of the check with the
     *  same choices. @a confirmed: what had to be confirmed has been. */
    Result<SieImport> import_sie (const NewDocument& file,
                                  const SieChoices& choices,
                                  const ChartSource& chart,
                                  const std::string& etag, bool confirmed);
    /** The imports that were made, the first one first. */
    Result<std::vector<SieImport>> sie_imports () const;
    /** The books of a fiscal year as a SIE file of type 1 to 4 (edition
     *  4C), with the year before to compare with. Nothing is changed and
     *  nothing is kept: the same question gives the same file as long as
     *  the books are the same, but for the day it says it was written. */
    Result<SieExport> sie_export (const SieExportQuery& query) const;

    /* --- System documentation (design 25) ------------------------------ */

    /** The versions that have been kept, the first one first. */
    Result<std::vector<SystemDocumentationVersion>>
    system_documentation_versions () const;
    /** "system-documentation.not-found" if there is no such version. */
    Result<SystemDocumentationKept> system_documentation_version (int64_t number) const;
    /** Keep a version: it is sealed, and entered in the processing history
     *  with its checksum. Refused with "system-documentation.unchanged"
     *  when the fingerprint is that of the last version kept, and with
     *  "system-documentation.too-large" above 4 MB. */
    Result<SystemDocumentationVersion>
    keep_system_documentation (const NewSystemDocumentation& document);
    static constexpr size_t largest_system_documentation {4 * 1024 * 1024};

    Result<SystemDocumentationNotes> system_documentation_notes () const;
    /** Every note is given: one that is empty is taken away. */
    Result<SystemDocumentationNotes>
    set_system_documentation_notes (const SystemDocumentationNotes& notes,
                                    const std::string& etag);

private:
    struct Impl;
    explicit Company (std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m;
};

} // namespace gcse

#endif /* GCSE_CORE_HPP */
