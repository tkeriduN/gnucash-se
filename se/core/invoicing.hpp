// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file invoicing.hpp
 *  @brief The commands and queries of the invoicing. As for the rest of the
 *  command layer (gcse-core.hpp), nothing of the engine shows here.
 *
 *  Design: docs/design/16-invoices.md.
 */

#ifndef GCSE_INVOICING_HPP
#define GCSE_INVOICING_HPP

#include "cash-types.hpp"
#include "claim-types.hpp"
#include "gcse-core.hpp"
#include "invoice-types.hpp"
#include "payment-types.hpp"
#include "supplier-invoice-types.hpp"

#include <functional>
#include <memory>
#include <string>

namespace gcse
{

class Books;

class Invoicing
{
public:
    explicit Invoicing (Books& books);
    ~Invoicing ();
    Invoicing (const Invoicing&) = delete;
    Invoicing& operator= (const Invoicing&) = delete;

    /** The rules for the company's chart of accounts. Until they are given
     *  there are no accounts to post on and no ways to charge VAT. */
    void set_rules (InvoicingRules rules);
    /** The rules of the charts that have their own, by the id that a chart
     *  names them with (chart::Facts::invoicing). The company has those of
     *  the chart that it has today; where that chart names none, or names
     *  some that are not here, it has those of set_rules(). */
    void set_rules_of_charts (std::map<std::string, InvoicingRules> rules);
    const InvoicingRules& rules () const;
    Result<InvoicingRulesTold> rules_told (const std::string& language) const;

    Result<InvoiceSettings> settings () const;
    Result<InvoiceSettings> update_settings (const InvoiceSettingsContent& content,
                                             const std::string& etag);
    /** @a file is in place in the directory of the documents. PNG or JPEG
     *  ("logo.not-an-image"), at most 1 MB and 4000 pixels each way. */
    Result<InvoiceSettings> set_logo (const StoredFile& file);
    Result<InvoiceSettings> remove_logo ();
    static constexpr int64_t largest_logo {1024 * 1024};

    /** How a number would be written: for the one who chooses a format.
     *  @a use is "invoice" or "register". */
    Result<std::string> number_example (const std::string& format, int64_t number,
                                        const std::string& use) const;

    Result<Page<Party>> parties (PartyKind kind, const RegisterQuery& query) const;
    Result<Party> party (PartyKind kind, const std::string& id) const;
    Result<Party> create_party (PartyKind kind, const PartyContent& content);
    Result<Party> update_party (PartyKind kind, const std::string& id,
                                const PartyContent& content,
                                const std::string& etag);
    /** Refused for one that has invoices ("customer.in-use"): it can be
     *  hidden. */
    Result<void> delete_party (PartyKind kind, const std::string& id,
                               const std::string& etag);

    Result<Page<Article>> articles (const RegisterQuery& query) const;
    Result<Article> article (const std::string& id) const;
    Result<Article> create_article (const ArticleContent& content);
    Result<Article> update_article (const std::string& id,
                                    const ArticleContent& content,
                                    const std::string& etag);
    Result<void> delete_article (const std::string& id, const std::string& etag);

    /* Customer invoices, in invoices.cpp. A draft can be anything that can
     * be read; what it lacks to be issued is in InvoiceWorkedOut. */
    Result<Page<InvoiceRow>> invoices (const InvoiceQuery& query) const;
    Result<Invoice> invoice (const std::string& id) const;
    /** What an invoice comes to and what it lacks, before it is saved. */
    Result<InvoiceWorkedOut> work_out (const InvoiceContent& content) const;
    Result<Invoice> create_invoice (const InvoiceContent& content);
    Result<Invoice> update_invoice (const std::string& id,
                                    const InvoiceContent& content,
                                    const std::string& etag);
    /** A draft; or one from another program that nothing has been done
     *  with here, unless @a only_a_draft ("auth.forbidden"): that is a debt. */
    Result<void> delete_invoice (const std::string& id, const std::string& etag,
                                 bool only_a_draft = false);
    /** Give it its number, post it and close it for good. The etag is of
     *  what was looked at, with the amounts and the names. */
    Result<Invoice> issue_invoice (const std::string& id, const std::string& etag);
    /** A draft of a credit note for all that is left to credit. */
    Result<Invoice> credit_invoice (const std::string& id);
    Result<Invoice> enter_existing (const ExistingInvoice& what);

    /** What to put on paper; not for one from another program
     *  ("invoice.existing"). */
    Result<InvoicePrint> print_invoice (const std::string& id) const;
    /** The PDF of an issued invoice has been made and is in the directory of
     *  the documents: it goes with the invoice for good, and among the
     *  documents of its voucher. If it has one already, that one is kept. */
    Result<Invoice> keep_invoice_file (const std::string& id,
                                       const StoredFile& file,
                                       const std::string& name);

    /* That an invoice was sent, and that it was asked for again, in
     * reminders.cpp. */
    /** The same message is one delivery: said again, it is the one that is
     *  there. */
    Result<Delivery> add_delivery (const std::string& id,
                                   const NewDelivery& delivery);
    /** What a reminder would ask for. */
    Result<ReminderWorkedOut> work_out (const std::string& id,
                                        const NewReminder& reminder) const;
    Result<Reminder> create_reminder (const std::string& id,
                                      const NewReminder& reminder);
    Result<Reminder> reminder (const std::string& id) const;
    Result<ReminderPrint> print_reminder (const std::string& id) const;
    /** The last one of its invoice, if it has not been sent. */
    Result<void> delete_reminder (const std::string& id, const std::string& etag);

    /* What settles invoices, in payments.cpp. */
    Result<Page<Payment>> payments (const PaymentQuery& query) const;
    Result<Payment> payment (const std::string& id) const;
    /** What it would be, before it is made. */
    Result<PaymentWorkedOut> work_out (const NewPayment& payment) const;
    Result<Payment> create_payment (const NewPayment& payment);
    /** A payment that has been checked, to be entered inside the command
     *  of another part of the command layer (the bank import, where a line
     *  of a statement and what it was entered as are kept together). */
    struct ReadyPayment
    {
        virtual ~ReadyPayment () = default;
        PaymentWorkedOut told;
    };
    Result<std::unique_ptr<ReadyPayment>> ready (const NewPayment& payment) const;
    /** Inside a command: the id of the payment, or empty if it was not
     *  entered. */
    std::string enter (const ReadyPayment& payment);
    /** The invoices that something is left to pay of, by their dates. */
    std::vector<UnpaidInvoice> unpaid () const;
    /** One whose voucher is posted is taken back by another, with a
     *  correcting voucher: that is what is returned. Any other is taken
     *  away, with its voucher, and nothing is returned. */
    Result<std::optional<Payment>> undo_payment (const std::string& id,
                                                 const UndoPayment& how,
                                                 const std::string& etag);
    /** What the customers owe on a day; an empty one is today. */
    Result<OpenItemsReport> receivables (const std::string& date,
                                         const std::string& customer) const;
    /** What is owed to the suppliers, more than nothing when it is owed. */
    Result<OpenItemsReport> payables (const std::string& date,
                                      const std::string& supplier) const;
    /** By the dates of the invoices. */
    Result<EuSalesReport> eu_sales (const std::string& from,
                                    const std::string& to) const;

    /* ROT and RUT, in claims.cpp. That the tax agency has paid, or refused
     * to, is a payment. */
    /** What the customers have paid their part of, and has not been asked
     *  for. */
    Result<ClaimableList> claimable () const;
    Result<ClaimList> claims () const;
    Result<HouseWorkClaim> claim (const std::string& id) const;
    Result<HouseWorkClaim> create_claim (const NewHouseWorkClaim& claim);
    /** One that has not been decided on, and was not sent in after all. */
    Result<void> delete_claim (const std::string& id, const std::string& etag);

    /* Invoices from suppliers, in supplier-invoices.cpp. There are no drafts:
     * one is posted when it is entered, by a voucher that is preliminary
     * like any other. */
    Result<Page<BillRow>> bills (const BillQuery& query) const;
    Result<Bill> bill (const std::string& id) const;
    /** @a replaces is the one that it would be entered instead of. */
    Result<BillWorkedOut> work_out (const BillContent& content,
                                    const std::string& replaces) const;
    Result<Bill> create_bill (const NewBill& bill);
    /** Another in its place, with its number here and its documents; only
     *  while its voucher is preliminary and nothing has been paid. The new
     *  one has an id of its own. */
    Result<Bill> replace_bill (const std::string& id, const NewBill& bill,
                               const std::string& etag);
    /** Away with it, or if its voucher is posted: voided, with a correcting
     *  voucher, and then what it is afterwards is returned. */
    Result<std::optional<Bill>> withdraw_bill (const std::string& id,
                                               const UndoPayment& how,
                                               const std::string& etag);
    Result<Bill> enter_existing (const ExistingBill& what);

    /* The cash method, in cash-method.cpp. Which one the company has is in
     * the settings. */
    /** What has not been paid at the end of the fiscal year that @a date is
     *  in, and is entered then; empty: the first year that has something
     *  left, or the one that is now. */
    Result<CashClosingPlan> cash_closing (const std::string& date) const;
    /** Enter it: a voucher for the customers and one for the suppliers. */
    Result<CashClosings> create_cash_closing (const NewCashClosing& wanted);
    /** While its voucher is preliminary and nothing has been done since with
     *  what it entered. */
    Result<void> delete_cash_closing (const std::string& id,
                                      const std::string& etag);
    /** The last days of the years up to @a date that have something left to
     *  enter: once they are posted it is too late. */
    std::vector<std::string> cash_closings_due (const std::string& date) const;

    /** What a voucher with the mark of a record was made for. */
    std::optional<VoucherOf> voucher_of (const std::string& record) const;
    /** The payment that a voucher was linked to, or empty. */
    std::string payment_of_voucher (const std::string& voucher) const;

    /** The invoice whose PDF a document is, or empty. */
    std::string invoice_of_document (const std::string& document) const;
    /** Whether an invoice from a supplier that has no voucher yet has it. */
    bool is_of_bill (const std::string& document) const;

    /** Whether the settings, a register or a draft names the account. */
    bool uses_account (const std::string& id) const;
    /** The files that the invoicing has among those of the documents. */
    std::vector<StoredFile> files () const;

    /** The records of a book are told of to one who asks, and that is the
     *  invoicing: another part of the command layer that keeps records
     *  (the bank import) is told here which of them have been put or
     *  removed, all of them the first time and when all may have changed.
     *  look() finds out now. */
    using RecordListener =
        std::function<void (bool all, const std::vector<std::string>& ids)>;
    void listen (RecordListener listener);
    void look () const;
    /** Asked before a voucher of the invoicing is taken away: why it has
     *  to stay, if it has to (a line of a bank statement is held against
     *  it). */
    using VoucherGuard =
        std::function<std::optional<Error> (const std::string& voucher)>;
    void guard_vouchers (VoucherGuard guard);

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

/** The size of a PNG or JPEG in pixels, from its first bytes; nothing if it
 *  is neither. */
struct ImageSize
{
    int width;
    int height;
};
std::optional<ImageSize> image_size (std::string_view bytes);

} // namespace gcse

#endif /* GCSE_INVOICING_HPP */
