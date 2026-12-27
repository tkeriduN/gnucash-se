// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file invoicing-impl.hpp
 *  @brief What the parts of the invoicing share. Inside the command layer
 *  only.
 */

#ifndef GCSE_INVOICING_IMPL_HPP
#define GCSE_INVOICING_IMPL_HPP

#include "books.hpp"
#include "cash-fields.hpp"
#include "claim-fields.hpp"
#include "house-work.hpp"
#include "invoice-fields.hpp"
#include "invoice-math.hpp"
#include "invoicing.hpp"
#include "number-format.hpp"
#include "payment-fields.hpp"
#include "supplier-invoice-fields.hpp"
#include "vat.hpp"

#include <glib.h>
#include <glib/gi18n.h>

#include <gnc-commodity.h>
#include <gnc-date.h>
#include <gnc-se-records.hpp>

#include <chrono>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>

namespace gcse
{

inline std::unexpected<Error>
refused (std::string code, std::string message, std::string field = "")
{
    return std::unexpected (
        Error {std::move (code), std::move (message), std::move (field)});
}

std::string trimmed (const std::string& text);
std::string folded_text (const std::string& text);
/** Without line breaks and what is around it. */
std::string one_line (std::string text);
bool is_language (const std::string& language);
std::optional<Error> wrong_days (int days);
/** The first @a digits of the SHA-256 of a text. */
std::string checksum_of (const std::string& text, size_t digits = 64);
std::string in_language (const TextIn& texts, const std::string& language);

/** "12.5" with 4 decimals is 125000. Nothing if it is no number, has more
 *  decimals than that, or comes to 10^16 or more: what write_scaled() writes
 *  can always be read again. */
std::optional<int64_t> parse_scaled (const std::string& text, int decimals);
/** And back, with no more zeros at the end than to @a least decimals. */
std::string write_scaled (int64_t value, int decimals, int least);

/** An amount of money in hundredths, written and read. What cannot be read
 *  is 0: it is what we have written ourselves. */
std::string money (int64_t amount);
int64_t from_money (const std::string& text);
/** Not more than an invoice can come to, either way. */
bool is_sane (int64_t amount);
/** A rate of exchange that can be: more than 0, and at most 10,000. */
bool is_rate (const std::string& text);
/** A number as it is kept, without zeros that say nothing; or a date. */
std::optional<Error> tidy_number (std::string& text, int decimals, int least,
                                  const std::string& at);
std::optional<Error> tidy_date (std::string& text, const char* at);
GDate g_date (const std::string& text);
/** The value of a split in hundredths, and the date of a voucher. */
int64_t minor_value (const Split* split);
std::string date_of (const Transaction* trans);
/** "lines[2].amount". */
std::string at_line (size_t i, const char* field);
std::string days_after (const std::string& date, int days);

/** For a reminder, in hundredths: lag (1981:739) § 4. */
inline constexpr int64_t highest_fee {60'00};
/** For having been paid too late by another business or a public body
 *  (förseningsersättning), in hundredths of a krona: § 4 a of the same. */
inline constexpr int64_t compensation_by_law {450'00};

inline std::string
id_text (const GncGUID* guid)
{
    char buffer[GUID_ENCODING_LENGTH + 1];
    guid_to_string_buff (guid, buffer);
    return buffer;
}

/** A translated text with other texts in it, for the processing history. */
template <typename... Texts>
std::string
said (const char* format, const Texts&... texts)
{
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
    auto made {g_strdup_printf (format, texts.c_str ()...)};
#pragma GCC diagnostic pop
    std::string result {made};
    g_free (made);
    return result;
}

/** Which file is the logotype; none if there is no name of a file. */
struct KeptLogo
{
    std::string sha256;
    int64_t size = 0;
    std::string kind;
};

template <> struct Fields<KeptLogo>
{
    static constexpr auto list = std::make_tuple (
        field ("sha256", &KeptLogo::sha256), field ("size", &KeptLogo::size),
        field ("kind", &KeptLogo::kind));
};

/** The kinds of records. They are in the storage for good. */
namespace kinds
{
inline constexpr const char* settings {"invoice-settings"};
inline constexpr const char* logo {"logo"};
inline constexpr const char* customer {"customer"};
inline constexpr const char* supplier {"supplier"};
inline constexpr const char* article {"article"};
inline constexpr const char* invoice {"invoice"};
inline constexpr const char* seller {"seller"};
inline constexpr const char* invoice_file {"invoice-file"};
inline constexpr const char* settlement {"settlement"};
inline constexpr const char* supplier_invoice {"supplier-invoice"};
inline constexpr const char* delivery {"delivery"};
inline constexpr const char* reminder {"reminder"};
inline constexpr const char* claim {"claim"};
inline constexpr const char* cash_closing {"cash-closing"};
} // namespace kinds

/** A part of what an invoice is posted as, but for what is owed: more than
 *  nothing in debit. Of one with the cash method, which is posted when it is
 *  paid. */
struct KeptLine
{
    std::string account;
    std::string amount;
};

template <> struct Fields<KeptLine>
{
    static constexpr auto list = std::make_tuple (
        field ("account", &KeptLine::account), field ("amount", &KeptLine::amount));
};

/** The body of an invoice that has been issued. */
struct KeptInvoice
{
    InvoiceContent content; ///< With what was left out filled in.
    std::string number;
    std::string reference;
    bool existing = false;
    InvoiceBuyer buyer;
    std::string seller;     ///< The record with what the company said of itself.
    bool round_total = false;
    InvoiceAmounts amounts;
    /** Of one from another program: what was left to pay when it was
     *  entered, and what that was in the books. */
    std::string open;
    std::string open_value;
    std::string receivable; ///< The account that it is owed on.
    std::string house_work; ///< And that of what the tax agency owes of it.
    /** With the cash method: it is not in the books until it is paid, and is
     *  then posted as these. On a credit note with house work the part of the
     *  tax agency is by itself: it goes against the invoice at once. */
    bool cash = false;
    std::vector<KeptLine> lines;
    std::vector<KeptLine> state_lines;
};

template <> struct Fields<KeptInvoice>
{
    using T = KeptInvoice;
    static constexpr auto list = std::make_tuple (
        field ("content", &T::content), field ("number", &T::number),
        field ("reference", &T::reference), field ("existing", &T::existing),
        field ("buyer", &T::buyer), field ("seller", &T::seller),
        field ("round_total", &T::round_total), field ("amounts", &T::amounts),
        field ("open", &T::open), field ("open_value", &T::open_value),
        field ("receivable", &T::receivable),
        field ("house_work", &T::house_work), field ("cash", &T::cash),
        field ("lines", &T::lines), field ("state_lines", &T::state_lines));
};

/** The PDF of an invoice; the record belongs to that of the invoice. */
struct KeptInvoiceFile
{
    std::string document;
    std::string sha256;
    int64_t size = 0;
};

template <> struct Fields<KeptInvoiceFile>
{
    using T = KeptInvoiceFile;
    static constexpr auto list = std::make_tuple (
        field ("document", &T::document), field ("sha256", &T::sha256),
        field ("size", &T::size));
};

/** The body of an invoice from a supplier. */
struct KeptBill
{
    BillContent content; ///< With what was left out filled in.
    int64_t serial = 0;
    bool existing = false;
    std::string name;
    std::optional<PaymentMeans> pay_to; ///< Of the supplier, when it was entered.
    BillAmounts amounts;
    std::string open;    ///< Of one from another program, as in KeptInvoice.
    std::string open_value;
    std::string payable; ///< The account that it is owed on.
    bool cash = false;   ///< As in KeptInvoice; its documents are then here
    std::vector<KeptLine> lines; ///< until it has a voucher.
    std::vector<std::string> documents;
};

template <> struct Fields<KeptBill>
{
    using T = KeptBill;
    static constexpr auto list = std::make_tuple (
        field ("content", &T::content), field ("serial", &T::serial),
        field ("existing", &T::existing), field ("name", &T::name),
        field ("pay_to", &T::pay_to),
        field ("amounts", &T::amounts), field ("open", &T::open),
        field ("open_value", &T::open_value), field ("payable", &T::payable),
        field ("cash", &T::cash), field ("lines", &T::lines),
        field ("documents", &T::documents));
};

/** The body of a delivery: what was said of it, and which one it is of those
 *  of the invoice. The record belongs to that of the invoice, as that of a
 *  reminder. */
struct KeptDelivery : NewDelivery
{
    int ordinal = 0;
};

template <> struct Fields<KeptDelivery>
{
    static constexpr auto list = std::tuple_cat (
        Fields<NewDelivery>::list,
        std::make_tuple (field ("ordinal", &KeptDelivery::ordinal)));
};

/** The body of a reminder. */
struct KeptReminder
{
    ReminderWorkedOut worked;
    std::string text;
    std::string language;
    InvoiceBuyer buyer;
    std::string seller; ///< The record with what the company said of itself.
};

template <> struct Fields<KeptReminder>
{
    using T = KeptReminder;
    static constexpr auto list = std::make_tuple (
        field ("worked", &T::worked), field ("text", &T::text),
        field ("language", &T::language), field ("buyer", &T::buyer),
        field ("seller", &T::seller));
};

/** The body of a request for house work. */
struct KeptClaim
{
    std::string kind;
    int year = 0;
    std::string name;
    std::string seller; ///< The number of the company.
    std::vector<ClaimCase> cases;
};

template <> struct Fields<KeptClaim>
{
    using T = KeptClaim;
    static constexpr auto list = std::make_tuple (
        field ("kind", &T::kind), field ("year", &T::year), field ("name", &T::name),
        field ("seller", &T::seller), field ("cases", &T::cases));
};

/** The body of what was entered at the end of a year: the invoices that had
 *  not been paid, with the cash method. */
struct KeptClosing
{
    struct Part
    {
        std::string invoice;
        std::string amount;
        std::string value;
        std::string state; ///< What the tax agency owed of it.
        std::vector<KeptLine> lines;
    };
    std::string date;
    bool suppliers = false;
    std::vector<Part> parts;
};

template <> struct Fields<KeptClosing::Part>
{
    using T = KeptClosing::Part;
    static constexpr auto list = std::make_tuple (
        field ("invoice", &T::invoice), field ("amount", &T::amount),
        field ("value", &T::value), field ("state", &T::state),
        field ("lines", &T::lines));
};

template <> struct Fields<KeptClosing>
{
    using T = KeptClosing;
    static constexpr auto list = std::make_tuple (
        field ("date", &T::date), field ("suppliers", &T::suppliers),
        field ("parts", &T::parts));
};

/** So much of the lines as @a part is of @a whole. In cash-method.cpp. */
std::vector<KeptLine> part_of_lines (const std::vector<KeptLine>& lines,
                                     int64_t part, int64_t whole);

/** The type of the settlement of one that was taken back when its voucher
 *  was posted. It is no payment. */
inline constexpr const char* voided {"void"};

/** Of a payment for house work: it is of the tax agency, and of no party. */
inline constexpr const char* tax_agency {"Skatteverket"};
inline bool
is_of_state (const std::string& type)
{
    return type == "claim" || type == "repaid";
}

/** The body of a payment, or of what else settles an invoice. */
struct KeptPayment
{
    struct Part
    {
        std::string invoice;
        std::string amount;
        std::string value;
        std::string received; ///< From the tax agency, for house work;
        std::string state;    ///< and what it owes less.
        /* With the cash method: how much of the value, and of what the tax
         * agency owes less, was not in the books before; and what that was
         * posted as. */
        std::string cash {};
        std::string state_cash {};
        std::vector<KeptLine> lines {};
    };
    std::string type;
    std::string date;
    std::string account;
    std::string amount;
    std::string charge;
    std::string interest;
    std::string fee;
    std::string rounding;
    std::string exchange;
    std::string note;
    std::vector<Part> parts;
    std::string undoes;
    std::string claim;
};

template <> struct Fields<KeptPayment::Part>
{
    using T = KeptPayment::Part;
    static constexpr auto list = std::make_tuple (
        field ("invoice", &T::invoice), field ("amount", &T::amount),
        field ("value", &T::value), field ("received", &T::received),
        field ("state", &T::state), field ("cash", &T::cash),
        field ("state_cash", &T::state_cash), field ("lines", &T::lines));
};

template <> struct Fields<KeptPayment>
{
    using T = KeptPayment;
    static constexpr auto list = std::make_tuple (
        field ("type", &T::type), field ("date", &T::date),
        field ("account", &T::account), field ("amount", &T::amount),
        field ("charge", &T::charge), field ("interest", &T::interest),
        field ("fee", &T::fee), field ("rounding", &T::rounding), field ("exchange", &T::exchange),
        field ("note", &T::note), field ("parts", &T::parts),
        field ("undoes", &T::undoes), field ("claim", &T::claim));
};

struct Invoicing::Impl
{
    explicit Impl (Books& of) : books {of} {}

    Books& books;
    /* The rules of the chart that the company has today (design 19); those
     * for all where the chart names none, or names some that are not here. */
    InvoicingRules rules_for_all;
    std::map<std::string, InvoicingRules> rules_by_id;
    const InvoicingRules& rules () const;
    RecordListener listener; ///< See Invoicing::listen().
    VoucherGuard guard;      ///< See Invoicing::guard_vouchers().

    /* The registers as they were read; brought up to date when something is
     * asked. */
    mutable std::map<std::string, Party> customers;
    mutable std::map<std::string, Party> suppliers;
    mutable std::map<std::string, Article> articles;

    /* What the lists of invoices need of each. An invoice is read from its
     * record when it is asked for: a big company has many. */
    struct Held
    {
        /** Of a draft only its id and state. Of one from a supplier that is
         *  who is in it as the customer. */
        InvoiceRow row;
        bool supplier {false};
        int64_t serial {0};    ///< Of one from a supplier.
        std::string booked;    ///< The date of its voucher.
        std::string reference;
        std::optional<PaymentMeans> pay_to; ///< As in KeptBill.
        std::string receivable; ///< The account that it is owed on.
        int64_t total {0};      ///< What there was to pay of it here,
        int64_t value {0};      ///< and what that was in the books.
        bool cash {false};      ///< It is in them when it is paid.
        /* With house work: what the tax agency is to pay, on which account,
         * and how much of it is for whom. */
        int64_t deduction {0};
        std::string state_account;
        std::string house_work; ///< "rot" or "rut".
        std::vector<std::pair<std::string, int64_t>> shares;
        bool operator== (const Held&) const = default;
    };
    /* A part of a payment. */
    struct Settled
    {
        std::string date;
        std::string payment;
        int64_t amount {0};
        int64_t value {0};
        int64_t cash {0}; ///< Of the value: what was not in the books before.
        auto operator<=> (const Settled&) const = default;
    };
    /* What the tax agency paid of an invoice, or refused to. */
    struct SettledByState
    {
        std::string date;
        std::string payment;
        int64_t received {0};
        int64_t state {0};
        int64_t cash {0}; ///< Of the state, as in Settled.
        auto operator<=> (const SettledByState&) const = default;
    };
    struct HeldClaim
    {
        std::string kind;
        int year {0};
        int64_t made {0};
        int64_t amount {0};
        /* By invoice, and by who gets the reduction. */
        std::map<std::string, std::map<std::string, int64_t>> cases;
        bool operator== (const HeldClaim&) const = default;
    };
    /* Entered at the end of a year. */
    struct Closed
    {
        std::string date;
        std::string closing;
        int64_t value {0};
        int64_t state {0};
        auto operator<=> (const Closed&) const = default;
    };
    struct HeldPayment
    {
        std::string type;
        std::string party;
        std::string date;
        int64_t made {0};
        std::string linked; ///< The voucher that was there already.
        std::string undoes;
        std::vector<std::string> invoices;
        int64_t interest {0};
        int64_t fee {0};
        std::string claim;
        bool operator== (const HeldPayment&) const = default;
    };
    /* That an invoice was sent, or a reminder of it made, in order. */
    struct Happened
    {
        std::string date;
        int ordinal {0}; ///< Of all of the same kind on the invoice.
        int64_t made {0};
        std::string id;
        std::string reminder;   ///< Of a delivery: that it was one.
        std::string message_id; ///< Of a delivery.
        int64_t fee {0};        ///< Of a reminder.
        int64_t interest {0};
        int64_t compensation {0}; ///< For late payment, asked for with it.
        auto operator<=> (const Happened&) const = default;
    };
    /* The drafts last, by when they were made; the others by date and
     * number. The lists begin at the end. */
    using Place = std::tuple<bool, std::string, int64_t, std::string>;
    struct Held_invoices
    {
        std::map<std::string, Held> all;
        std::map<std::string, Place> places;
        std::set<Place> order;
        std::set<Place> bills; ///< The same for those from suppliers.
        int64_t last_serial () const;
        std::set<std::string> voids;
        std::map<std::string, std::set<std::string>> credited_by;
        std::set<std::string> drafts;
        /* The invoice whose PDF a document is. For good, like the records. */
        std::map<std::string, std::string> of_document;
        /* By invoice, in order. An invoice that is not paid has none. */
        std::map<std::string, std::vector<Settled>> settled;
        std::map<std::string, HeldPayment> payments;
        std::set<std::tuple<std::string, int64_t, std::string>> payment_order;
        std::map<std::string, std::string> undone_by;
        std::map<std::string, std::set<std::string>> linked; ///< Payments by voucher.
        /* By invoice. One that was never sent has none. */
        std::map<std::string, std::set<Happened>> deliveries;
        std::map<std::string, std::set<Happened>> reminders;
        std::map<std::string, std::string> happened_to; ///< The invoice of each.
        /* House work: the invoices and credit notes with it, what the tax
         * agency has settled of each, and what it was asked for. */
        std::set<std::string> house_work;
        std::map<std::string, std::vector<SettledByState>> by_state;
        std::map<std::string, HeldClaim> claims;
        std::map<std::string, std::set<std::string>> claimed_by;
        /* With the cash method: what was entered of each invoice at the end
         * of a year, and which documents are of invoices from suppliers that
         * have no voucher yet. */
        std::map<std::string, std::vector<Closed>> closed;
        std::map<std::string, std::vector<std::string>> closings;
        std::set<std::pair<std::string, std::string>> of_bill;
        void take_closing (const GncSeRecord& record);
        void forget_closing (const std::string& id);
        void take_claim (const GncSeRecord& record);
        void forget_claim (const std::string& id);
        bool operator== (const Held_invoices&) const = default;
        void forget (const std::string& id);
        void take (const GncSeRecord& record);
        void take_file (const GncSeRecord& record);
        void take_bill (const GncSeRecord& record);
        void take_payment (const GncSeRecord& record);
        void forget_payment (const std::string& id);
        void take_happened (const GncSeRecord& record);
        void forget_happened (const std::string& id);
    };
    mutable Held_invoices invoices;

    const GncSeRecordStore& records () const;
    void refresh () const;
    template <typename T>
    static void take (std::map<std::string, T>& into, const GncSeRecord& record);
    /** The latest record of a kind that has one at a time. */
    const GncSeRecord* only (const char* kind) const;
    Result<void> keep_only (const char* kind, const std::string& body,
                            const std::string& event);

    InvoiceSettings settings () const;
    std::optional<KeptLogo> current_logo () const;
    std::map<std::string, Party>& register_of (PartyKind kind) const;
    Party told (Party party) const;

    /** The account that is used for something: the id, or empty. */
    std::string account_for (const std::string& key,
                             const InvoiceSettingsContent& chosen) const;
    std::optional<Error> wrong_account (const std::string& id,
                                        const std::string& field) const;
    std::optional<Error> wrong_currency (const std::string& code) const;
    static std::optional<Error> tidy (PaymentMeans& pay_to);
    static std::optional<Error> tidy (Address& address);
    static std::optional<Error> tidy_vat_number (std::string& number);

    Result<PartyContent> check (PartyKind kind, const PartyContent& content,
                                const std::string& id) const;
    Result<ArticleContent> check (const ArticleContent& content,
                                  const std::string& id) const;

    /* --- Customer invoices: invoices.cpp --- */

    struct Worked
    {
        InvoiceWorkedOut told;
        InvoiceContent filled; ///< The content with what was left out.
        const Party* customer {nullptr};
        bool round_total {false};
        reckon::Sums sums;     ///< Of a credit note too: more is more credit.
        /* With house work: what the tax agency pays, and what the customer
         * does. */
        int64_t deduction {0};
        int64_t to_pay () const { return sums.total - deduction; }
        int64_t to_pay_value () const { return sums.total_value - deduction; }
    };
    /** What has been credited of a line. */
    struct Credited
    {
        int64_t quantity {0};  ///< Four decimals.
        int64_t by_amount {0}; ///< Of the amount, what was not by quantity.
        int64_t amount {0};
    };

    std::optional<KeptInvoice> kept_invoice (const std::string& id) const;
    Result<InvoiceContent> check (const InvoiceContent& content) const;
    Worked work_out (const InvoiceContent& content) const;
    std::vector<Credited> credited (const std::string& id,
                                    const KeptInvoice& invoice) const;
    InvoiceSeller seller_now (const InvoiceSettings& chosen) const;
    /** The record that says it, or empty; and one that does, inside a
     *  command, made if there is none. */
    std::string seller_record (const InvoiceSeller& seller) const;
    std::string keep_seller (const InvoiceSeller& seller);
    Invoice told (const GncSeRecord& record) const;
    InvoiceRow row_of (const std::string& id) const;
    bool number_is_taken (const std::string& number) const;
    /** @a owed: with what the customer and the tax agency owe. */
    std::vector<VoucherLine> posting_of (const Worked& worked,
                                         bool owed = true) const;

    /* --- Payments: payments.cpp --- */

    /** What is open of an invoice, on a day or when all is counted. */
    struct Open
    {
        int64_t amount {0};
        int64_t value {0};
    };
    Open open_of (const std::string& id, const std::string& date = "") const;
    struct WorkedPayment
    {
        KeptPayment kept;
        PaymentWorkedOut told;
        std::string party;
        std::vector<VoucherLine> lines;
        const Transaction* linked {nullptr};
    };
    Result<WorkedPayment> work_out (const NewPayment& wanted) const;
    Payment told_payment (const GncSeRecord& record) const;
    /** Enter it, inside a command: its id, or empty if it was not done. */
    std::string enter_payment (const WorkedPayment& payment, const Books::Ready* voucher);
    /** A payment with its voucher, if it has one, both checked. */
    struct Prepared : ReadyPayment
    {
        WorkedPayment worked;
        std::unique_ptr<Books::Ready> voucher;
    };
    Result<std::unique_ptr<Prepared>> prepare (const NewPayment& payment) const;
    /** The credit note settles what it credits, as far as that is open. None
     *  if there is nothing to settle, or if it cannot be done without a
     *  voucher. To be worked out before the credit note is issued. */
    struct CreditNote
    {
        std::string credits;
        std::string date;
        int64_t total;
        int64_t value;
        std::string id;
        std::string number;
        bool cash {false};
        std::vector<KeptLine> lines {};
    };
    std::optional<WorkedPayment> settled_by_credit (const CreditNote& note) const;
    Result<OpenItemsReport> open_items (PartyKind kind, const std::string& date,
                                        const std::string& party) const;

    /* --- The cash method: cash-method.cpp --- */

    /** Whether what is dated so is entered in the books when it is paid. A
     *  credit note is as the invoice that it credits. */
    bool by_cash (const std::string& date, const std::string& credits = "") const;
    static std::string method_on (const std::vector<MethodChange>& methods,
                                  const std::string& date);
    /** The first of the settings that is not as it should be. */
    std::optional<Error> wrong_methods (std::vector<MethodChange>& methods,
                                        const std::vector<MethodChange>& before) const;
    /** What is owed of an invoice on the accounts for that, and what is owed
     *  and not in the books yet: by who the invoice is to, and by the tax
     *  agency. */
    struct Owed
    {
        int64_t value {0};
        int64_t state {0};
        int64_t both () const { return value + state; }
    };
    Owed in_books (const std::string& id, const std::string& date = "") const;
    Owed not_in_books (const std::string& id, const std::string& date = "") const;
    /** What it is still to be posted as. */
    std::vector<KeptLine> lines_left (const std::string& id,
                                      const std::string& date = "") const;
    /** What so much of what is not in the books is posted as. */
    std::vector<KeptLine> lines_for (const std::string& id, int64_t value) const;
    /** The last day of a year that has ended before @a date with the invoice
     *  not paid and not in the books, if it can still be entered. */
    std::string year_to_close (const std::string& id, const std::string& date) const;
    std::vector<std::string> years_due () const;
    std::string closing_voucher (const std::string& invoice) const;
    struct WorkedClosing
    {
        KeptClosing kept;
        CashClosingSide told;
        std::vector<VoucherLine> lines;
    };
    WorkedClosing work_out_closing (const std::string& date, bool suppliers) const;
    CashClosing told_closing (const GncSeRecord& record) const;
    CashClosingPlan closing_plan (const std::string& year_end) const;
    /** Put the papers of invoices on the voucher that they are posted with. */
    bool link_papers (const std::string& invoice, Transaction* trans);
    /** The PDFs of invoices among those of a voucher: without it they are in
     *  no place. */
    std::vector<std::string> papers_of (const Transaction* trans) const;
    void forget_papers (const std::vector<std::string>& papers);

    /* --- House work: claims.cpp --- */

    /** The content of one with house work, tidied; or why it cannot be. */
    std::optional<Error> check_house_work (InvoiceContent& content) const;
    /** Works out the deduction, once the lines have been added up; @a before
     *  and @a after are what has been credited of the lines of @a original,
     *  when it is a credit note. */
    void work_out_house_work (Worked& worked, const KeptInvoice* original,
                              const std::vector<Credited>& before,
                              const std::vector<Credited>& after) const;
    /** What the tax agency owes of an invoice, on a day or when all is
     *  counted. */
    struct OfState
    {
        int64_t deduction {0};
        int64_t credited {0};
        int64_t received {0};
        int64_t refused {0};
        int64_t open () const { return deduction - credited - received - refused; }
    };
    OfState of_state (const std::string& id, const std::string& date = "") const;
    std::optional<HouseWorkStatus> house_work_status (const std::string& id) const;
    /** How the deduction that is left is shared, by who gets it. */
    std::vector<std::pair<std::string, int64_t>>
    shares_left (const std::string& id) const;
    std::vector<Claimable> claimable () const;
    /** The payment that settles a request, or empty. */
    std::string settled_claim (const std::string& id) const;
    ClaimRow claim_row (const std::string& id) const;
    HouseWorkClaim told_claim (const GncSeRecord& record) const;
    Result<WorkedPayment> work_out_of_state (const NewPayment& wanted) const;

    /* --- Sent, and asked for again: reminders.cpp --- */

    /** The reference rates, with those of the settings; in order. */
    std::vector<ReferenceRate>
    reference_rates (const InvoiceSettingsContent& chosen) const;
    static std::optional<Error> tidy (std::vector<ReferenceRate>& rates);
    /** What has been asked for by reminders and is not paid. */
    /** What the reminders of an invoice have asked for and is not paid.
     *  When compensation for late payment is asked for, the fees are not owed
     *  besides it, and what was paid of them counts as paid of it (§ 5). */
    struct Claims
    {
        int64_t fee {0};
        int64_t interest {0};
        int64_t interest_paid {0};
        int64_t compensation {0};
        bool compensated {false}; ///< A reminder has asked for it.
        int64_t fees_paid {0};    ///< Of fees and compensation, in all.
    };
    Claims claims_on (const std::string& invoice) const;
    Result<KeptReminder> work_out (const Invoice& invoice,
                                   const NewReminder& wanted) const;
    Reminder told_reminder (const GncSeRecord& record) const;
    /** What an invoice says of having been sent and asked for again. */
    void tell_happened (Invoice& invoice) const;

    /* --- Invoices from suppliers: supplier-invoices.cpp --- */

    struct WorkedBill
    {
        BillWorkedOut told;
        BillContent filled;
        const Party* supplier {nullptr};
        std::string payable;
        bool cash {false};
        std::vector<VoucherLine> lines;
        int64_t total {0};
        int64_t value {0};
    };
    Result<BillContent> check (const BillContent& content) const;
    WorkedBill work_out (const BillContent& content,
                         const std::string& instead_of = "") const;
    std::optional<KeptBill> kept_bill (const std::string& id) const;
    BillRow bill_row (const std::string& id) const;
    Bill told_bill (const GncSeRecord& record) const;
    /** Checks what is to be entered and enters it, as one command with what
     *  is done @a before. */
    Result<Bill> enter_bill (const NewBill& bill, const std::string& instead_of);
    /** One that is not paid, not credited and as it was looked at. */
    Result<Bill> bill_to_undo (const std::string& id, const std::string& etag) const;

    std::chrono::year_month_day today () const;
    numbering::About about (std::chrono::year_month_day date, bool credit,
                            const std::string& party) const;
};

} // namespace gcse

#endif /* GCSE_INVOICING_IMPL_HPP */
