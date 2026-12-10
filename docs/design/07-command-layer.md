# Design 07 – the command layer

Status: **built 2026-11-27** on the branch `feat/command-layer` (step 3 of the [roadmap](../roadmap.md)).
Builds on [design 05](05-server-architecture.md), sections 4.2–4.5, and [design 06](06-engine-for-server.md).
What is built and what remains is in section 8.

## 1. What the layer is

`se/core` is a C++ library (`gcse-core`, AGPL-3.0-or-later) between the HTTP layer and the engine. It is the
only thing that calls the engine. Everything above it (the book host, the API, the CLI, the tests of the whole
chain) sees only the layer's own types, so that the engine can be replaced without the API changing
(checkpoint K1).

The interface is one class, `gcse::Company`: an open company. The methods are commands (which change) and
queries (which read). The header file `gcse-core.hpp` includes nothing from the engine.

## 2. Rules for the interface

| Area | Rule |
|---|---|
| Types | Structures of its own with text, numbers and lists. No pointers to the engine's objects, no KVP, no GUID types |
| Identities | Text that the caller is not to interpret (today the engine's GUID of 32 hexadecimal characters) |
| Amounts | Decimal numbers as text, `"1234.50"`, in the account's currency or in the accounting currency according to the description of the field. Never floating point. The layer calculates with the engine's rational numbers |
| Dates | `YYYY-MM-DD`. Points in time in seconds since 1970 (the API converts them to RFC 3339) |
| Errors | `gcse::Error` with a stable code (`voucher.unbalanced`), a message in English for logs and, where possible, which field the error concerns. The clients translate on the code. The engine's own messages (already translated) come along where the error comes from there |
| Results | `std::expected<T, Error>`: a value or an error, never exceptions across the boundary |
| Version | Every resource that can be changed has an `etag`, a checksum of its content. Changes take the etag the caller started from and are refused with `conflict` if the resource has been changed since then |
| Lists | Paged: `limit` and a cursor `after`; the reply has `next` when there is more |

## 3. One company per process

The engine handles one book per process (design 05, section 4.1). `Company::open()` and `Company::create()`
therefore refuse if a company is already open in the process. The layer sets the engine's current session to
the company's and turns off the transaction log. It is not thread-safe: the caller (the book host's engine
thread) runs one call at a time.

## 4. Commands

Every command:

1. checks everything that can be checked in advance and refuses with an error without having touched the book;
2. sets the actor (`gnc_se_set_actor()`), opens a unit in the storage (`gnc_se_command_begin()`), makes the
   change through the engine and ends the unit;
3. replies with the resource as it looks afterwards.

If something goes wrong after the change has begun, the storage is rolled back, and the company is marked as
broken: all following calls answer `reload-required` until the book host has been restarted. The memory cannot
be rolled back (design 05). The checks in point 1 are there so that this does not happen.

### 4.1 What is included in the first version

| Area | Commands and queries |
|---|---|
| Company | create (name, organisation number, accounting currency, the first day of the fiscal year), open, read the details |
| Chart of accounts | list, read, add, change, remove (only accounts without vouchers) |
| Vouchers | enter, read, list with a selection, change and remove (only unposted) |
| Posting | plan for locking, lock through, what is overdue |
| Correction | correction voucher, with or without a replacing voucher |
| Fiscal years | list, add, close; voucher for the result for the year |
| History and check | list events, check series and history |
| Reports | trial balance for a period, general ledger for an account, list of vouchers |

The balance report and the result report in the Swedish layout build on the trial balance and on codes per
account that come in step 8; they are built there.

### 4.2 Vouchers and currencies

A voucher has a date, a text, a series and lines. Every line has an account and an amount in the
**accounting currency**, positive for debit and negative for credit. The sum of the amounts must be zero;
otherwise the voucher is refused (`voucher.unbalanced`). The engine's imbalance account is not used.

A line on an account in **another currency** also has the amount in the account's currency
(`foreign_amount`), with the same sign. The rate is the quotient of the two and is not stored separately.
Exchange differences and conversion at the closing of the books belong to the invoices and the closing of the
books and are built with them.

Other checks: at least two lines, no amount zero, the accounts exist and are not heading accounts, the date is
valid and not in a locked period, the series exists.

A posted (locked) voucher cannot be changed or removed; the guard in the engine refuses even if the layer were
to let it through. It is corrected with a correction voucher.

The lines have an order, the one they were entered in. The engine does not promise to keep it, and the SQL
backend does not: it reads the lines in the order the database hands them over. Every line therefore carries
its place (`se-line`), and the layer always hands over the lines in that order. Lines that the engine itself
has created (in a correction voucher) have no place and come last, in the engine's order.

### 4.3 Account types

The API's account types are `asset`, `bank`, `cash`, `receivable`, `payable`, `liability`, `equity`, `income`
and `expense`. They correspond to the engine's types with the same meaning. Other types in the engine
(securities, trading accounts) are shown as `other` and cannot be chosen.

### 4.4 The result for the year

In Swedish bookkeeping the result accounts are not zeroed with transfers account by account. The result for
the year is entered with a voucher between a result account (BAS 8999; BAS is the standard Swedish chart of
accounts) and an account in equity (BAS 2099), and the reports calculate the result accounts per fiscal year.
`result_voucher()` calculates the result for the year and enters that voucher as unposted; it is locked with
the last locking of the year. The engine's "close book" is not used.

## 5. Settings on the book

The company's name, organisation number and accounting currency are stored as settings in the SE module
(`gnc_se_book_get_setting()` and `gnc_se_book_set_setting()`, keys `se-settings:<name>`). Every change
gives an event in the processing history. GnuCash's own book options are not used: they belong to the
dialogues of the GTK program.

## 6. Tests

`se/core/test/test-gcse-core.cpp` goes only through `gcse::Company`, against a book in SQLite and one in XML
in a temporary directory, and against PostgreSQL when there is a server (`GCSE_PG_URL`, which
`util/se/pg-env` sets). Every command is tried with a valid call and with the errors it is to refuse. The
book is reloaded and compared, and `verify()` is to be empty. Against PostgreSQL it is also checked that the
company closes its connection.

## 7. What is not done here

- HTTP, JSON and authorisation (steps 4 and 6). The layer trusts that the caller has checked the role.
- VAT codes and reporting codes per account (step 8), supporting documents (step 7), invoices (step 11), SIE
  (step 9).
- Fixed settings for `gnc-prefs` and language (the book host, step 4).

## 8. Built, and what remains

Everything in the table in 4.1 is built: `se/core/gcse-core.hpp` (the interface, with nothing from the engine)
and `gcse-core.cpp`. The test has ten test cases that are run per storage: 20 without PostgreSQL, 30 with. The
whole suite: 93 of 93.

In the SE module, settings on the book were added (`gnc_se_book_get_setting()` and `set`), the place of the
lines (`gnc_se_split_get_line()` and `set`) and `gnc_se_trans_get_seq()`.

Two faults in GnuCash's SQL backend were discovered and handled:

- **After a book has been saved to a new database** the backend still regards the objects as new and tries to
  insert them again at the next change (`UNIQUE constraint failed: books.guid`). `Company::create()`
  therefore closes the company and opens it again. No hook.
- **A connection was left open** when a book was created in a database that already existed. Fixed with one
  line in `gnc-backend-dbi.cpp` (in the list of deviations).

Added in step 4 ([design 08](08-book-host-and-api.md), section 3): refusal of all calls when the company is
broken, the language and time zone of the process (`init_process()`), breaking of locks, series, change of the
company's details, paged general ledger, the etag of the lock plan, text for the voucher for the result for
the year, and that the check enters its findings in the history. The test has 13 test cases per storage.

Remains, and belongs to later steps or to a decision:

- **The layer's own error messages are in English** and are translated by the clients on the code; the
  engine's texts (refusals at locking, correction and fiscal years, and the history) are in the company's
  language.
- **The list of vouchers goes through all vouchers** for every page. That is enough for the sizes that have
  been measured (design 05); an index per date can be added if it is needed.
- **The reports calculate in the accounting currency** with the amounts that are on the lines. Conversion of
  accounts in another currency to the rate of the day is not done.
- **`se-line` is not included in the voucher's checksum**, so the order of the lines on a posted voucher is
  not protected by the chain (the amounts, the accounts and the texts are).
