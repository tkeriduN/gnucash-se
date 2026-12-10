# Design 06 – the engine for server

Status: **built 2026-11-27** on the branch `feat/server-engine` (step 2 of the [roadmap](../roadmap.md)).
Builds on the measurement in [design 05](05-server-architecture.md); the result is in its section 2.6 and is
summarised in section 12 here.

## 1. What the step is to achieve

The measurement showed four things that have to be changed in the engine and the SE module before the command
layer is built on top:

| Problem (design 05) | Measured in an unoptimised build | Goal after the step |
|---|---|---|
| Every change to the book itself rewrites all the KVP frames of the book | 1.8–2.1 s per invoice number or history event (PostgreSQL, 1,300 accounts) | under 50 ms |
| Locking goes through all transactions in the book | 8.3 s for about 790 vouchers in a book with 50,000 | in proportion to what is locked |
| SE's data on every voucher makes the loading more expensive | +19 s and +120 MB at 50,000 vouchers | close to the engine's own 12 s and 320 MB |
| Memory grows with every change to the book in SQL | 2–3.5 MB per change | no growth |

In addition: one database transaction per command, an actor on every history event and an unambiguous order
of entry with several users.

## 2. The cause: nested KVP frames cost one SQL query each

The SQL backend stores KVP in the table `slots`. Every nested frame is a group of rows of its own with an
identity of its own:

- **on loading**, one SELECT is made per frame (`gnc-slots-sql.cpp`, `load_slot()` → `slots_load_info()`);
- **on saving** an object, all its frames are deleted recursively, with one SELECT and one DELETE per frame
  (`gnc_sql_slots_delete()`), and are then rewritten.

SE today puts everything under one frame `se` on the book and on every transaction. That gives one extra
SELECT per transaction on loading (50,000 queries), and on the book one frame per account, per tax table, per
event, per series, per period and per fiscal year.

**Rule from this step onwards: SE uses no nested KVP frames.** All SE values are flat keys directly on the
object, and what grows without limit (the event log) is not in KVP at all when the book is stored in SQL.

## 3. New storage

### 3.1 Flat keys

Today's path `se/a/b/c` becomes a single key `se-a:b:c` on the top level of the object. Examples:

| Today | After |
|---|---|
| transaction: `se/number`, `se/series`, `se/hash` | `se-number`, `se-series`, `se-hash` |
| book: `se/lock-date`, `se/version` | `se-lock-date`, `se-version` |
| book: `se/series/A/periods/2025/next` | `se-series:A:periods:2025:next` |
| book: `se/fiscal-years/2025/end` | `se-fiscal-years:2025:end` |

The code in `gnc-se.cpp` continues to work with paths; a single function turns the path into the key, and the
enumeration of "children" (series, periods, years) searches among the keys of the book for the prefix. Series
codes and period names contain only letters, digits and hyphens, so the colon is unambiguous as a separator.

Ordinary GnuCash that opens the book for review sees the keys as unknown values and leaves them untouched,
just as before.

### 3.2 The processing history

The event log and the history's state per account and tax table are kept in memory in a **history store**
that belongs to the book, and are saved by one of two routes:

| The book's storage | Where the history is saved |
|---|---|
| XML, or a book that exists only in memory | the book's KVP (flat keys `se-history:…`). There the quantity costs nothing extra, since the whole file is written anyway |
| SQL (SQLite, PostgreSQL) | two tables of their own in the company's database: `se_events` (one row per event) and `se_watched` (one row per account or tax table) |

In the book's KVP there is always, whatever the route, the position in the chain: the next event number
(`se-history:next`) and the latest hash (`se-history:head`). A database where the log has been changed, cut
short or removed then does not match the book, and `gnc_se_verify()` reports it as before.

The tables are handled by a new object backend in `libgnucash/backend/sql/` (`gnc-se-sql.cpp`), registered
among the others. It creates the tables, reads them in when the book is loaded, writes every new event as a
row, and writes the whole history when a book is saved to a new database (for example a book that has been
built in memory or read from XML). Before such a save the history is removed from the book's KVP, so that it
does not end up in two places.

The way back, from SQL to an XML file for export or review, goes through
`gnc_se_history_to_book()`, which puts the history in the book's KVP again. The command layer calls it before
an export.

Ordinary GnuCash that opens the database sees the bookkeeping but not the tables, that is, not the log
(decision 2026-11-27).

### 3.3 Consequences for functions already built

The keys change names, so books created before this step are not read as SE books afterwards. There are only
test books, so no conversion is built (design 05, section 6). The hashes are calculated on the content, not
on the names of the keys, so the reference hash in the tests does not change.

## 4. Locking without going through the book

The locking needs to know which transactions are not locked. Today it asks every transaction in the book.

The SE module instead keeps a **register of unlocked vouchers** per book, in memory:

- it is built once, the first time it is needed, by going through the book (at server start);
- after that it is kept up to date by the guard, which already sees every transaction that is saved or
  removed;
- the locking reads the register, and a locked transaction is taken out of it.

The register contains identities (GUID), not pointers, and belongs to the book so that it disappears with it.
`gnc_se_verify()` still goes through the whole book: it is an explicit check, not something that is done at
every command. Its time per voucher (0.28 ms) is examined with profiling in this step.

## 5. Order of entry

Voucher numbers are handed out in the order in which the vouchers were entered. Today that is decided by the
time of entry with a resolution of one second and, at equal time, by the GUID. With several users in the same
second the order then becomes arbitrary.

Every new transaction therefore gets a running number `se-seq` when it is saved the first time. The number is
taken from a counter in memory (the highest number in the book plus one; the counter is built together with
the register in section 4), so that a change to the book per voucher is not required. The locking orders by
`se-seq`, and falls back on time and GUID for transactions that lack a number.

## 6. Actor

`gnc_se_set_actor()` states who carries out what happens next (the command layer sets it before every
command; there is one book and one engine thread per process). History events that do not get an explicit
signature get the actor: changed accounts, tax tables, settings and fiscal years. Without an actor the
signature is empty, as today.

## 7. One database transaction per command

The SQL connection already nests transactions: the first `BEGIN` is a real transaction, the inner ones become
`SAVEPOINT`. The SQL route of the history store knows the connection, so the SE module gets three functions
that go through it: `gnc_se_command_begin()`, `gnc_se_command_commit()` and `gnc_se_command_rollback()`.
Between `begin` and `commit` everything is saved as one unit and synced to disk once. For XML they do
nothing.

That requires no change in `QofBackend`; the hook is in the new file in the SQL backend.

## 8. The memory leak in the SQL backend

`GncSqlResultPtr`, the result of a SELECT, was an ordinary pointer that the caller owns. Of some thirty
callers, three freed it. Everything that was read when a book was loaded leaked, as did one or more results
for every object that was saved: measured at 5–6 kB per saved change.

The correction is to make `GncSqlResultPtr` a `std::unique_ptr`. The callers use the result through
`auto`, `->`, `*` and comparison with `nullptr`, so only the three that freed by hand are changed, plus the
test's mock for the connection. The error is in ordinary GnuCash too.

The ASAN job also shows smaller leaks of copied values (GUID, numbers, texts) when an object is written
(`add_to_query` in `gnc-sql-column-table-entry.cpp`). They remain: after the correction above no growth shows
in the measurement (45 MB before and after 2,000 writes of each kind).

## 9. What is not done here

- Fixed preferences (`gnc-prefs`) and a fixed language per book host belong to the book host and are built
  with it (step 4).
- The error handler for PostgreSQL (design 05, section 3) is left; the server creates the database itself.
- `gnc_se_verify()` still goes through the whole book. In an optimised build it takes 0.6 s for 10,000
  vouchers and 3.0 s for 50,000, which is enough for an explicit check. The time goes to recalculating the
  hash of every voucher.
- The transaction log (`TransLog`) is still written by the engine unless it is switched off; the book host
  switches it off.

## 10. Order and checks

1. Flat keys (pure rearrangement in `gnc-se.cpp`), the tests green.
2. The history store with the KVP route; after that the SQL route with the tables.
3. The register of unlocked vouchers and `se-seq`.
4. Command transaction, actor.
5. The leak.
6. `bench-all small` and `full` are run again, and the results are entered in design 05.

After every point: `test-gnc-se` and the whole suite, and the small measurement.

## 11. Hooks in upstream's files

| File | Hook |
|---|---|
| `libgnucash/backend/sql/CMakeLists.txt` | the new source files `gnc-se-sql.cpp` and `gnc-se-sql.h` |
| `libgnucash/backend/sql/gnc-sql-backend.cpp`, `.hpp` | registration of the object backend, one call first in `sync()`, and three functions that pass transactions on to the connection |
| `libgnucash/backend/sql/gnc-sql-connection.hpp`, `gnc-sql-backend.hpp`, `gnc-slots-sql.cpp`, `gnc-bill-term-sql.cpp`, `test/utest-gnc-backend-sql.cpp` | `GncSqlResultPtr` as a `std::unique_ptr` (section 8) |

All are in `docs/deviations-from-upstream.md`.

## 12. Result

Measured with `bench-all` in an optimised build against PostgreSQL (the whole table in design 05, section
2.6):

| Goal (section 1) | Outcome |
|---|---|
| Change to the book under 50 ms | 10–22 ms (invoice number, renaming an account), whatever the size of the book |
| Locking in proportion to what is locked | 2.7–3.3 ms per voucher, the same in a book with 10,000 as with 50,000 |
| SE's part of the loading | the loading from PostgreSQL went from 31 s to 19 s in an unoptimised build; 7.9 s in an optimised one. No comparison with a book without SE data has been made after the step |
| No growth of memory | 45 MB before and after 2,000 writes of each kind (131 MB before the correction) |

Tests: `test-gnc-se` has 72 test cases (60 before the step), among them the history in SQL and in XML, a
history that has been cut short, a command that is rolled back, the order of entry and the register of
unlocked vouchers. The whole suite: 92 of 92.

Known limitations:

- Books from before the step are not read as SE books (section 3.3).
- A database that is saved again from ordinary GnuCash ("Save As") does not get the history's tables with it.
- After `gnc_se_command_rollback()` the memory does not match the database; the book has to be reloaded
  (design 05, section 4.2).
- The register of unlocked vouchers relies on the guard seeing every saved transaction. It is rebuilt when a
  book is loaded or the guard is set up, and `gnc_se_verify()` finds an unlocked voucher in a locked period
  regardless of the register.
