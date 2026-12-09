# Design 01 – fixed locks and unbroken voucher numbering

Status: **step 1 built 2026-11-26**: the engine in `libgnucash/se/` and the interface in
`gnucash/gnome/gnc-plugin-se.cpp` (section 10 shows what exists and what remains).
The design was reviewed by Isak 2026-11-26; the decisions are in section 9. Code references apply to
`upstream/future` `515c96a83d` (2026-11-25).

> **2026-11-27:** The GTK interface described here has been removed (step 0 in the [roadmap](../roadmap.md));
> the engine applies unchanged. The sections on the interface and on test runs describe what existed up to
> and including `50fe4e5fa7` and are the model for the web client.
>
> **The storage is changed in [design 06](06-engine-for-server.md):** the paths `se/a/b` below are now flat
> keys `se-a:b`, and with SQL the processing history is in tables of its own.

## 1. What the law requires and what the feature is to do

| Requirement | Source (see `../swedish-requirements.md`, section A) | Feature in SE |
|---|---|---|
| What is posted shall be durable. In a program where entries can be changed or deleted, nothing is posted until an active measure locks them | BFNAR 2.1 with commentary (BFNAR: general advice from the Swedish Accounting Standards Board, BFN) | **Locking** ("Post") as an explicit action. After it the entry cannot be changed or deleted in SE |
| Locking no later than the time limits in bokföringslagen (BFL, the Swedish Bookkeeping Act) ch. 5 § 2 and BFNAR ch. 3 (see 3.1) | BFNAR 2.1, ch. 3 | Period locking. SE reminds when unposted entries are older than the limit. No automatic locking in the first version |
| Each voucher has a voucher number or another identifying mark | BFL ch. 5 § 7, BFNAR 2.3 | Each locked transaction gets a series + a sequence number |
| The series shall be unbroken for a period of time, and it shall be possible to check this in the system | BFNAR 5.9 | Numbers are assigned at locking; a check function that shows gaps and discrepancies |
| Several series are permitted if the bookkeeping remains easy to survey; a series may start again each fiscal year or run over several years | BFNAR 5.10 | Default: one series that starts again each fiscal year. More series and continuous series can be added |
| The registration order shall be evident per series | BFNAR 2.2 | The numbers follow the registration order within the series |
| A posted entry is corrected only by a correction entry with a voucher of its own | BFNAR 2.17–2.18 | Editing a locked entry is refused; the user is referred to correction (design 02) |
| Processing history with date of registration; changes to the system are logged | BFNAR 9.16 | Locking and changed series settings become history events (design 03). This design only defines the interface |

Outside this design: the correction voucher itself (02), the processing history (03), fiscal years per book
(04). The design must not close the door on any of them.

## 2. Concepts

- **Unposted transaction**: everything that is not locked. Can be changed and deleted freely, exactly as in
  GnuCash today. Has no voucher number.
- **Posted (locked) transaction**: locked by SE. Carries series, number, time of locking and checksum.
- **Lock date** per book: all transactions with a bookkeeping date (`date_posted`) up to and including the
  lock date are locked. The lock date can only be moved forward. Differs from the inherited rolling threshold
  (`autoreadonly-days`), which can be changed freely and only applies in the interface.
- **Voucher series**: code (e.g. `A`), description, period (continuous or per fiscal year), next number.
  Each transaction belongs to a series; a default series per book, and in time per account type or import
  source (e.g. `L` for payroll, `B` for bank).
- **Registration order** (the order of entry, in the words of the later designs and the API): `date_entered`
  (time of registration, already exists in GnuCash), with the transaction's GUID as the tie-breaker when the
  times are equal.

## 3. Locking per period, numbering at locking

### 3.1 Period locking is enough according to the rules

Checked 2026-11-26 in BFN's guidance Bokföring (Bookkeeping), VL 13:2 (updated 2024-09-16):

- **Preliminary bookkeeping is permitted.** The commentary to point 2.1 (p. 15): "As long as the bookkeeping
  is not locked, the business transactions cannot be regarded as posted. The bookkeeping must be locked so
  that it becomes durable no later than the time when the business transactions are to be posted according
  to the provisions of chapter 3." No requirement that each entry is locked when it is registered. Locking
  may be done collectively, as long as it is done in time.
- **The time limits** (chapter 3):
  - *Cash receipts and payments*: no later than the following working day (BFL ch. 5 § 2, points 3.1–3.2,
    p. 33). "Cash" means notes and coins, postal money orders, cheques received and the like (point 1.9,
    p. 12), not bankgiro or plusgiro, payment cards or the company's own cheques. For cash payments only the
    presentation in systematic order may be postponed. The registration order shall be posted no later than
    the following working day (point 3.6 second paragraph with commentary, p. 35), except with a certified
    cash register (point 3.10).
  - *Other business transactions*: as soon as it can be done (3.3). Invoices may wait until the invoice has
    been issued or received (3.4). The bookkeeping may be postponed until 50 days after the end of the month
    (3.6), or of the quarter with a net turnover of at most SEK 3 million (3.7), if the vouchers are
    meanwhile put in order as they come in (3.5).
- **The voucher number** "shall be stated in a durable manner" (the commentary to 5.9–5.10, p. 52, with
  reference to 5.4). I have not found anything in the guidance that requires the number to be set already at
  registration.

**Conclusion:** period locking meets the requirements. A company with cash payments must lock no later than
the following working day, in practice "Post through yesterday" every working day. SE reminds about it (7).
"Post directly", that is locking when a transaction is saved, is not needed and is not built.

### 3.2 Numbering at locking

Programs that number when a voucher is saved must forbid deletion of unposted entries, otherwise there will
be gaps. That does not go together with GnuCash freely letting the user delete and change unposted entries.

SE therefore does this: when locking through date D, all unposted transactions with `date_posted` ≤ D are
taken, they are grouped per series and sorted in registration order, and the next number in the series is
assigned in that order. Deleted unposted entries have then never had a number, and the series is unbroken by
construction.

Consequences:
- Unposted entries have no number. The register shows "unposted" instead. This is consistent with BFNAR 2.1:
  unposted entries are not posted.
- After locking through D, SE does not accept new transactions with `date_posted` ≤ D: the register refuses
  the date, and what comes in by other means prevents the next locking (see 5 and 7). What is discovered
  later is posted in an open period (BFNAR 2.18 commentary), or as a correction.
- Paper supporting documents get their voucher number after the locking. Until then they are kept in the
  order in which they come in (point 3.5).
- If the transaction already has a text in `num` when it is locked (e.g. in a book that existed before SE),
  it is saved in `se/former-num` before the voucher number is written there.

## 4. Existing mechanisms in `future`

| Mechanism | Where | What it does | Use in SE |
|---|---|---|---|
| `xaccTransSetReadOnly` / `xaccTransGetReadOnly` / `xaccTransClearReadOnly`, KVP `trans-read-only` (a text with the reason) | `libgnucash/engine/Transaction.cpp` | `xaccTransDestroy` refuses to delete; `xaccSplitDestroy` refuses to remove splits; `xaccTransVoid` refuses; the register (`split-register-model.c`, `gnc-split-reg.c`) shows the reason and refuses to edit | **Also set by SE** at locking. The inherited code (the register, deletion, voiding) then handles locked entries without new interface code, and a book that is opened in ordinary GnuCash for review is protected against unintended changes |
| `xaccTransIsReadonlyByPostedDate`, `qof_book_get_num_days_autoreadonly` | `Transaction.cpp`, `qofbook.cpp` | Rolling threshold "today minus N days", only in the interface | Not used. SE has a fixed lock date of its own |
| Book counters `qof_book_get_counter`, `qof_book_increment_and_format_counter`, KVP `counters/<name>` and `counter_formats/<name>` | `libgnucash/engine/qofbook.cpp` | Generic counters with a format, used for invoice numbers etc. | **Not** used for the series: they can be changed freely in the book's properties (the Counters section). SE keeps the next number in keys of its own and checks against the locked transactions |
| The `num` field / split-action (`qof_book_use_split_action_for_num_field`) | `Transaction.cpp`, `qofbook.cpp` | Free number field | SE writes the formatted voucher number (`A 12`) in the transaction's `num` at locking, for display, printing and SIE. The truth is in SE's own keys |
| `date_entered`, `xaccTransGetDateEntered` | `Transaction.cpp` | Time of registration | Registration order (can be set by an import with `xaccTransSetDateEnteredSecs`; acceptable) |
| `xaccTransReverse`, KVP `reversed-by` | `Transaction.cpp` | Clones and negates; sets `reversed-by` on the original, no link back | Basis for correction (design 02). Note that the function edits the original, so the lock block must allow precisely that key |
| The transaction log `xaccTransWriteLog` (`*.log`) | `libgnucash/engine/TransLog.cpp` | Log for recovery after a crash, not a part of the book | Not processing history. Design 03 |
| `gnc-features` | `libgnucash/engine/gnc-features.cpp`, the check in `gnucash/gnome-utils/gnc-file.c` | An unknown feature in the book makes ordinary GnuCash show an error and not open the book at all, not even for review | **Not** used: review in ordinary GnuCash must work (decision 2026-11-26) |

### Pitfalls in the inherited code

- **`ScrubBusiness.c`** (`gncScrubBusinessSplit`): a read-only, non-voided transaction of type
  `TXN_TYPE_NONE` that is in a lot (accounts receivable and accounts payable) is interpreted as a
  double-posted invoice. The read-only mark is cleared, the memo is rewritten to "Please delete this
  transaction" and the split is taken out of the lot. Ordinary GnuCash can thus lift the protection from a
  manual, locked transaction against 1510 or 2440 at "Check & Repair" (the account tree,
  `gncScrubBusinessAccount`, and the register for a single transaction in a receivable or payable account).
  In SE the guard (5) stops both the clearing of the read-only mark and the memo change, so no special hook
  is needed in `ScrubBusiness.c`. The check (6.3) catches it when it has happened in ordinary GnuCash.
- **Invoices**: when an invoice is posted, a read-only mark is set with the reason "Generated from an
  invoice…", and "Unpost" clears it (`gncInvoice.c`). SE must not overwrite the reason on such transactions,
  and must refuse unposting of an invoice whose transaction is locked.
- **Log replay** (`gnc-log-replay.cpp`) clears and restores read-only marks. Replaying a log into a book
  with locked entries must go through the same block.
- `xaccTransBeginEdit` returns `void` and cannot refuse. The block must sit in `xaccTransCommitEdit`
  (roll back with `xaccTransRollbackEdit`) and in deletion.
- **Loading looks like editing.** A backend that reads a book creates each transaction with
  `xaccTransBeginEdit`/`xaccTransCommitEdit`. The engine had no information that a load is in progress, so
  the fork adds `qof_session_load_in_progress()`.
- **`xaccTransSetDatePostedGDate` wrote the date to KVP outside the edit session.** A refused change of date
  was then only half rolled back. Fixed in the fork (found by the tests).
- **Deleting an account** removes the account's splits even from read-only transactions
  (`xaccSplitDestroy` lets it through when the account is being deleted). See section 10.

## 5. Where the block sits

| Alternative | Protection | Change in inherited code |
|---|---|---|
| A. Interface only (like `autoreadonly`) | Weak: Python bindings, import, scrub and scripts get past | Small, but spread over many GUI files |
| B. Block in the engine | Strong in SE, whoever calls | A hook in `xaccTransCommitEdit` (deletion goes that way too), information about a load in progress in `qofsession.cpp` |
| C. Like B, plus the inherited key `trans-read-only` | Like B. In addition the inherited protection in the register, deletion and voiding works without new code, and during review in ordinary GnuCash | Like B |

**Recommendation: C.**

The content of the block: at `xaccTransCommitEdit` on an SE-locked transaction, the protected fields are
compared with the clone `trans->orig`. If any protected field has changed, the change is rolled back
(`xaccTransRollbackEdit`) and an error is reported. Protected fields: dates (bookkeeping and registration),
description, `num`, currency, and per split account, value, quantity, memo and action, as well as SE's own
keys and that `trans-read-only` is still there. Free after locking: reconciliation status and reconciliation
date, lot, document link, notes, `reversed-by`. This is the practice in Swedish programs: reconciliation
does not change the bookkeeping entry.

Code: source files of its own in `libgnucash/se/`, which are compiled into the engine library `gnc-engine`
(a separate library cannot be started by the engine without a circular dependency). The engine's own code
gets one call site for the block: a guard that `gnc_se_init()` sets when the engine is started:

```c
/* Transaction.h */
typedef gboolean (*GncTransCommitGuard) (Transaction *trans, const Transaction *orig);
void gnc_trans_set_commit_guard (GncTransCommitGuard guard);
```

The guard's rules (`commit_guard` in `gnc-se.cpp`), in this order:

1. If a load is in progress, everything is let through.
2. If the transaction was locked when the edit began: no to deletion, to a removed read-only mark and to
   every change of protected fields.
3. If the transaction has got a number during the edit: yes only if it is `gnc_se_lock_through()` that locks.
4. Otherwise (unposted): everything is allowed except *moving* the transaction *into* a locked period. That
   also includes restoring a voided transaction that is dated there. Templates for scheduled transactions,
   voided transactions and transactions without splits do not count.

A transaction that is being created is not refused, even if it is dated in a locked period. The code that
creates it (import, scheduled transactions, invoices) goes on using it after its commit, and a rollback of
something that has never been saved leaves an empty transaction that is then freed under the feet of that
code. Such transactions are instead stopped beforehand: the register refuses the date (see 7), scheduled
transactions are not created, and what comes in anyway (e.g. a bank import that overlaps a locked period) is
found by the check and prevents the next locking until it has been moved or removed.

The guard is built into the engine library and is set by `gnc_engine_init()`. It therefore applies in the
program, in `gnucash-cli` and in the Python and Guile bindings.

With a guard instead of SE logic in `Transaction.cpp`, the conflicts when syncing with upstream are small,
and the lock logic can be tested on its own. Everything else is in `libgnucash/se/`: locking, series, the
check, checksums, KVP access through accessors of its own (the 6.0 line: KVP only through accessors).

## 6. Storage and detection

### 6.1 KVP keys (prefix `se/`)

On the book:

| Key | Type | Content |
|---|---|---|
| `se/lock-date` | date | lock date D |
| `se/fiscal-year-start` | text | the first day of the fiscal year as `MM-DD`, default `01-01`. Since design 04 it is only the pattern for years that the book does not yet have; see [`04-fiscal-years.md`](04-fiscal-years.md) |
| `se/series/<code>/description` | text | e.g. "Vouchers" (the default series `A`) |
| `se/series/<code>/period` | text | `fiscal-year` (default) or `continuous` |
| `se/series/<code>/periods/<period>/next` | integer | the next number in the period. `<period>` is the year in which the fiscal year begins (e.g. `2025`), or `all` for a continuous series |
| `se/series/<code>/periods/<period>/head` | text | checksum of the period's most recently locked transaction (6.3) |
| `se/default-series` | text | default series |
| `se/version` | integer | format version of SE's keys |

On the transaction:

| Key | Type | Content |
|---|---|---|
| `se/series` | text | series (set already on the unposted entry, changeable until locking) |
| `se/period` | text | the period within the series that the number belongs to (set at locking) |
| `se/number` | integer | sequence number |
| `se/locked-at` | time | time of locking |
| `se/hash` | text | checksum (6.3) |
| `se/former-num` | text | the `num` text before the locking, if there was one |

Plus the inherited key `trans-read-only` with the reason "Posted in GnuCash SE (A 12). Correct it with a
correcting entry." when the transaction does not already have a reason from the invoice part.

KVP works the same in the XML backend and the SQL backend (the table `slots`). Ordinary GnuCash reads
unknown slots and writes them back untouched.

### 6.2 SE books and ordinary GnuCash

A book that has been created or opened in SE is an SE book. It is used in SE. Ordinary GnuCash shall be able
to open it to review the contents, but working in the same book in both GnuCash and SE is not supported
(decision 2026-11-26).

- SE therefore sets no feature flag (ordinary GnuCash would then refuse to open the book altogether, see 4).
- The register in ordinary GnuCash refuses to change and delete locked entries thanks to `trans-read-only`.
- What is nevertheless changed outside SE (e.g. through "Check & Repair", scripts or editing of the file,
  or new transactions before the lock date) is found by the check in 6.3 and counts as an error. SE has no
  workflow for taking in such changes.

### 6.3 Checksum chain and check

For each series and period a chain is formed: `h(n) = SHA-256(h(n−1) ‖ canonical(trans n))`, with `h(0)`
derived from the book's GUID, the series code and the period. `canonical` is a fixed, versioned
serialisation of the transaction's GUID, series, period and number followed by the protected fields (5) in a
set order (splits sorted by GUID), with amounts as reduced fractions and each field preceded by its length.
The hash is stored in `se/hash` on the transaction and the period's latest in `…/periods/<period>/head`.
A test with fixed GUIDs locks the format: if the serialisation changes, the test's hash changes, and then a
new format version is needed.

Each transaction is checked against the hash that is stored on the preceding transaction. A changed
transaction is therefore reported as one discrepancy, not as the rest of the series being wrong.

The check is run when a book is opened in SE and on request ("Check the voucher series"). It finds:
- gaps and duplicates in the numbering (a deleted or changed entry),
- transactions whose protected fields have been changed (the hash does not match),
- transactions with `date_posted` ≤ the lock date that have no number (created outside SE),
- locked transactions that lack `trans-read-only` (the scrub pitfall).

On a discrepancy SE repairs nothing silently. It shows what deviates and enters the discrepancy in the
processing history (03) when that exists. The user puts it right: a changed locked entry is restored or
corrected with a correction voucher, and an entry created outside SE before the lock date is removed and
registered again in an open period.

**Limit:** an open file can never be made tamper-proof. Anyone who rewrites the book and recalculates the
chain gets past the check. The chain protects against mistakes and against changes outside SE, not against
deliberate cheating. An outer anchor, e.g. the series' `head` in a printout, a SIE export or a signed history
file, can be added later. This shall be stated in the system documentation (BFNAR 9.2) that SE generates.

SHA-256: GLib `GChecksum` is already among the dependencies. If the 6.0 line with less GLib makes it
unsuitable in code close to the engine, there are other ways (a small built-in implementation). To be decided
when the code is written.

## 7. Interface

The menu **Actions → Bookkeeping** (`gnucash/gnome/gnc-plugin-se.cpp`, `gnucash/ui/gnc-plugin-se.ui`):

- **Post through…** The dialog proposes the last day of the previous month, shows how many transactions are
  posted and which numbers they get per series (`gnc_se_plan_lock()`), and says why it cannot be done when it
  cannot. Before the dialog opens the check is run: nothing is numbered on a series that is already broken.
  After the posting the user is reminded to save the book.
- **Check the voucher series** runs `gnc_se_verify()` and lists the discrepancies in plain language.
- **Voucher series and fiscal years…** The first day of the fiscal year, postponement (50 days after the end
  of the month or of the quarter), the series, the default series and a new series. A series cannot be
  removed or changed.

When an SE book is opened the check is run, and the user is reminded of unposted transactions that have
passed the time limit (3.1): cash payments (accounts of the type Cash) the following working day, others
according to the book's postponement. Public holidays are not known; Saturday and Sunday do not count as
working days.

**The register** gets its protection from the inherited mechanism for a read-only threshold
(`qof_book_uses_autoreadonly()`, `qof_book_get_autoreadonly_gdate()`), which now also takes the lock date
into account:

- rows up to and including the lock date cannot be edited, and the red line in the register shows where the
  locked period ends;
- a date in a locked period in a new or duplicated transaction is refused with a message, and the date is
  set to the first open day;
- locked transactions show their voucher number (`A 12`) in the Num column. Unposted ones have their own
  `num` text or none. The word "unposted" is not shown: the field is the user's until the locking.

Other: an invoice whose transaction is locked cannot be unposted (a message that refers to a credit note),
and a scheduled transaction that would end up in a locked period is not created (a message in the dialog
"Since Last Run").

The texts are English in the code and translated into Swedish last in `po/sv.po`.

## 8. Test plan

- gtest in `libgnucash/se/test/`:
  - locking numbers in registration order per series; deleted unposted entries give no gaps;
  - the lock date cannot be moved backwards;
  - the guard rolls back a change of each protected field, and lets through reconciliation, lot and
    `reversed-by`;
  - deletion and removal of a split are refused;
  - the checksum chain: an unchanged book gives no discrepancy; each type of discrepancy in 6.3 is detected;
  - the canonical serialisation is stable (golden values).
- Round trip: lock, save and reload in both XML and SQLite; all `se/` keys and `trans-read-only` remain.
- Review in ordinary GnuCash: open an SE book with the engine without SE (the same build with the guard
  unregistered), make changes through the engine and run scrub. Then load the book in SE and check that every
  change is detected.
- The whole inherited test suite shall be as green as the baseline (140/140 on `future`).

## 9. Decisions (Isak 2026-11-26)

| Question | Decision |
|---|---|
| Series by default | One series, `A`, that starts again each fiscal year. More series and continuous series can be added |
| Fiscal year before design 04 exists | The book setting `se/fiscal-year-start`, default 1 January |
| "Post directly" | Not built. Period locking meets the requirements (3.1) |
| Old `num` text at the first locking | Saved in `se/former-num` |
| The inherited key `trans-read-only` | Used (alternative C). It is a field in the book file that the code SE has inherited already respects, not any coupling to the upstream project |
| Changes and new entries made outside SE | Not supported. Ordinary GnuCash is only for review. The check (6.3) reports them as errors |

## 10. Built and remaining (2026-11-26)

Built:

- `libgnucash/se/` (`gnc-se.h` for C, `gnc-se.hpp`, `gnc-se.cpp`), compiled into `gnc-engine`:
  book settings, series, `gnc_se_plan_lock()`, `gnc_se_lock_through()`, the guard, the checksum chain,
  `gnc_se_verify()`, `gnc_se_overdue()`;
- the hooks in the engine: the guard in `xaccTransCommitEdit()`, the information about a load in progress,
  the lock date as read-only threshold, refused unposting of a locked invoice, refused deletion of an account
  with locked transactions, no scheduled transaction in a locked period;
- the interface according to section 7;
- tests: `libgnucash/se/test/gtest-gnc-se.cpp` (37 test cases, among them a round trip through XML and
  SQLite, invoice, account deletion, time limits and an independently calculated reference hash). The
  interface has been test-run on a virtual display with `util/se/gui-test/` (see
  `docs/build-environment.md`).

Known limitations:

1. **Imports** (bank file, CSV, QIF) can create transactions in a locked period. They are not refused at the
   import but are found by the check and prevent the next locking until they have been moved or removed. A
   block already in the import dialog would be better.
2. **Exchange gain transactions** and **closing transactions** ("Close Book") that the program creates with
   a date in a locked period are handled as in item 1. Closing transactions must therefore be created before
   the period is locked.
3. **Public holidays** are not known when the following working day is worked out.
4. **The registration order** is based on the time of registration with a resolution of one second.
   Transactions registered in the same second (e.g. at an import) are ordered among themselves by GUID, that
   is arbitrarily but stably.
5. The interface has no automatic test; it is test-run by hand or with the scripts in `util/se/gui-test/`.
6. Anyone who writes directly in the book file gets past the guard, and anyone who also recalculates the
   checksums gets past the check (see 6.3).
