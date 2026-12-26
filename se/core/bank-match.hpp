// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file bank-match.hpp
 *  @brief What a line of a bank statement could be in the books: a voucher
 *  that is there already, the payment of invoices, or what lines like it
 *  were entered as before; and what explains the difference between the
 *  bank's balance and that of the books. Knows nothing of the engine or of
 *  a company: the command layer says what there is and does what is chosen.
 *
 *  Amounts are in hundredths, money in above zero and money out below.
 *
 *  Design: docs/design/17-bank-import.md.
 */

#ifndef GCSE_BANK_MATCH_HPP
#define GCSE_BANK_MATCH_HPP

#include "bank-statement.hpp"

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gcse::bank
{

/** How lines are held against the books. It is data: "matching" in
 *  se/data/bank/formats.json. */
struct Matching
{
    /** A voucher is a line's when they are no more days apart. */
    int days {5};
    /** So many earlier lines with a text like it are looked at. */
    int history {20};
    /** Lines like it have been entered in one way so many times before
     *  that way is certain. */
    int certain_after {3};
    bool operator== (const Matching&) const = default;
};

/** That of a data file; what the file does not say is as above. The error
 *  is a sentence for a log. */
std::expected<Matching, std::string> matching_from_json (std::string_view text);

/* --- Texts ------------------------------------------------------------- */

/** What lines that are alike have in common: who it was, and the words of
 *  the text in lower case without those that have digits in them (days,
 *  references, the numbers of cards). Empty when nothing is left. */
std::string text_key (std::string_view counterparty, std::string_view text);

/** The text of a voucher that is made from a line: who it was, when the
 *  text does not say, and the text. At most @a most bytes. */
std::string voucher_text (std::string_view counterparty, std::string_view text,
                          size_t most = 100);

/** Whether a number or a reference is in a text as a word of its own, in
 *  whichever case. */
bool has_number (std::string_view text, std::string_view number);

/** Whether two names can be of the same company or person: banks write in
 *  capitals, leave "AB" out and cut a name short. */
bool names_alike (std::string_view one, std::string_view other);

/* --- Vouchers that are there ------------------------------------------- */

struct Dated
{
    Date date;
    int64_t amount {0};
};

struct Paired
{
    /** The vouchers that the line could be, the likeliest first, as places
     *  in the list that was given. */
    std::vector<size_t> with;
    /** The first one is this line's: no line before it took it. */
    bool own {false};
    /** And it can be no other's: there are as many vouchers as lines of
     *  the amount around the day. */
    bool certain {false};
};

/** Lines that nothing has been done with, and vouchers on the account that
 *  no line has been held against: a line and a voucher go together when
 *  the amounts are the same and they are at most @a days apart. Two lines
 *  that are alike get a voucher each. One answer for each line. */
std::vector<Paired> pair_up (const std::vector<Dated>& lines,
                             const std::vector<Dated>& vouchers, int days);

/* --- Invoices that are not paid ---------------------------------------- */

struct OpenInvoice
{
    bool supplier {false};
    /** Its number: the company's own of one to a customer, the supplier's
     *  of one from a supplier. */
    std::string number;
    /** What is to be said when it is paid (OCR). */
    std::string reference;
    std::string party; ///< An id: invoices of one party can be paid together.
    std::string name;
    int64_t open {0};  ///< In its currency, more than nothing.
    bool foreign {false};
    /** Where a supplier is paid: bankgiro, plusgiro or IBAN, as
     *  account_key() has them. */
    std::vector<std::string> accounts;
};

/** What was paid: a line, or one of the parts that the bank says it was
 *  made up of. */
struct Paid
{
    int64_t amount {0};
    std::string text;
    std::string reference;
    std::string counterparty;
    std::string counterparty_account;
};

struct InvoiceHit
{
    /** Places in the list that was given. */
    std::vector<size_t> invoices;
    bool by_reference {false}; ///< The reference of each is in the line.
    bool by_number {false};    ///< The number of each is.
    bool by_name {false};      ///< The line names the party,
    bool by_account {false};   ///< or its account.
    bool amount_agrees {false}; ///< What is open of them is what was paid.
    bool certain {false};
};

/** The invoices that a payment could be for, the likeliest first, at most
 *  @a most. What is less than @a rounding from what is open counts as all
 *  of it. */
std::vector<InvoiceHit> invoices_for (const Paid& paid,
                                      const std::vector<OpenInvoice>& open,
                                      int64_t rounding, size_t most = 5);

/* --- As it was entered before ------------------------------------------ */

/** A line of a voucher, other than the one on the bank account. */
struct Share
{
    std::string account;
    int64_t amount {0};
    std::string text;
    bool operator== (const Share&) const = default;
};

/** The lines of an earlier voucher for another amount: each has the same
 *  share of it, and together they come to all of it. @a was and @a is are
 *  what the bank account got, then and now. A line that would come to
 *  nothing is left out. Nothing if the two are not the same way, or if the
 *  earlier lines do not come to what the bank account got. */
std::optional<std::vector<Share>> scaled (const std::vector<Share>& earlier,
                                          int64_t was, int64_t is);

/** Which accounts a voucher was entered on, and which way on each: two
 *  vouchers with the same answer were entered in the same way. */
std::string way_of (const std::vector<Share>& lines);

/* --- The bank's balance and that of the books -------------------------- */

struct ReconciledLine
{
    Date date;
    int64_t amount {0};
    std::optional<int64_t> balance;
    /** What has been done with it: a place in the list of matches, and how
     *  much of the line it took. */
    struct Taken
    {
        size_t match {0};
        int64_t amount {0};
    };
    std::vector<Taken> taken;
};

struct ReconciledMatch
{
    /** The days of its lines on this account. */
    std::vector<Date> lines;
    /** The day of its voucher; none for a line that was struck out. */
    std::optional<Date> voucher;
};

/** A voucher that is on the account of the books: its day, what the
 *  account got, and the match that it has if it has one. */
struct ReconciledVoucher
{
    Date date;
    int64_t amount {0};
    std::optional<size_t> match;
};

struct Reconciliation
{
    /** The bank's balance at the end of the day, and the day of the line
     *  that says so; nothing if no line of the account has a balance. */
    std::optional<int64_t> bank_balance;
    std::optional<Date> bank_date;
    /** The day of the first line: the books are held against the bank
     *  from then on. */
    std::optional<Date> first;
    /** The bank's balance before the first line. */
    std::optional<int64_t> bank_opening;
    /** What the bank's balances say has moved up to the day that no line
     *  says: statements are missing in between. */
    int64_t unread {0};
    /** What lines up to the day took of vouchers from before the first
     *  line: it was in the books before the bank was held against them,
     *  and has been found at the bank since. */
    int64_t early {0};
    /** Lines up to the day that are not in the books on it: a place in the
     *  list, and how much of the line. */
    struct Left
    {
        size_t line {0};
        int64_t amount {0};
    };
    std::vector<Left> bank_only;
    int64_t bank_only_sum {0};
    /** Vouchers from the first day to the day that are not on the
     *  statement then: places in the list. */
    std::vector<size_t> book_only;
    int64_t book_only_sum {0};
};

/** Hold the lines of an account, in their order, against the vouchers on
 *  the account of the books, on a day. A match counts when all of it is
 *  there: its lines and its voucher up to the day. The voucher may be from
 *  before the first line; what its lines took is then @a early, and not
 *  a difference that was there before the bank was read in. Then
 *
 *      books (day) - bank (day) = books (before first) - bank_opening - early
 *                                 + book_only_sum - bank_only_sum - unread
 *
 *  for as long as a match's lines come to what its voucher puts on the
 *  account. */
Reconciliation reconcile (const std::vector<ReconciledLine>& lines,
                          const std::vector<ReconciledMatch>& matches,
                          const std::vector<ReconciledVoucher>& vouchers,
                          const Date& day);

} // namespace gcse::bank

#endif // GCSE_BANK_MATCH_HPP
