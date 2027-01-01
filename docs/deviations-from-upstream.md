# Deviations from upstream

Everything that GnuCash SE adds to or changes in relation to `upstream/future`. The list is there for the
syncs: every row is a place where a merge of `upstream/future` can give conflicts or silently changed
behaviour.

## Principles

1. **Files of our own rather than changes in upstream's files.** New functionality is in directories of its
   own (`docs/`, `util/se/`, and for code a module of its own, see the designs). In upstream's files only
   small, marked hooks are made.
2. **Every hook in an upstream file is in the table below**, with why it is needed and what happens if
   upstream changes the code around it. A hook without a row here is an error.
3. **KVP keys of our own under a prefix of our own**, so that they never collide with upstream's keys and so
   that ordinary GnuCash only sees unknown slots that it leaves untouched. Since design 06 they are flat keys
   that begin with `se-` directly on the object (`se-number`, `se-series:A:periods:2025:next`), no nested
   frames: every nested frame costs the SQL backend a query of its own. Upstream's existing keys are reused
   only when that has been explicitly decided and noted here.
4. **No feature flag in the book** (`gnc-features`): it would make ordinary GnuCash refuse to open the book
   even for inspection (decision 2026-11-26).
5. **One-way**: changes from upstream are taken in through the sync. The fork sends nothing back and has no
   contact with the upstream project.
6. **Upstream's style** in upstream files (code style, commit subjects `[Module] Short subject`), so that the
   syncs are simple.
7. **`gnucash/` is not built and not changed** (decision 2026-11-27). The GTK program is still in the tree,
   exactly as upstream has it, so that a merge of `upstream/future` never gives conflicts there. The CI job
   "gnucash/ is identical to upstream" (`.github/workflows/se-ci.yml`) compares the directory against the
   merge base and turns red at the slightest difference. If code from there is needed (e.g. the CSV parsers)
   it is built as source files in a target of its own under `se/`, without being moved.
8. **New code on top of the engine is in `se/`** under AGPL-3.0-or-later (see `se/README.md`).
   `libgnucash/se` is compiled into the engine and keeps GnuCash's licence.

## Files and directories that exist only in the fork

| Path | Contents | Sync risk |
|---|---|---|
| `docs/` | the fork's documentation (upstream has `doc/`, which is left untouched) | none |
| `libgnucash/se/` | lock date, voucher series, numbering at locking, the guard, checksum chain, check, time limits, correction voucher, processing history, supporting documents and fiscal years (`gnc-se.h`, `gnc-se.hpp`, `gnc-se.cpp`), with tests in `test/`. The sources are compiled into `gnc-engine` | none (uses the engine's public functions and also `qofinstance-p.h` and `kvp-frame.hpp` for KVP) |
| `libgnucash/backend/sql/gnc-se-sql.cpp`, `gnc-se-sql.h` | the processing history in tables of its own (`se_events`, `se_watched`) when the book is stored in SQL: an object backend like the others in the directory (design 06) | small: follows `GncSqlObjectBackend`. If that interface or `GncSqlBackend` is changed the file must follow |
| `se/` | the fork's default values for the build (`cmake/SeDefaults.cmake`), the licence text of the AGPL and the place for the command layer, server, CLI and web client | none |
| `.github/workflows/se-ci.yml` | the fork's own CI jobs: the check that `gnucash/` is untouched, the SE tests against PostgreSQL and under ASAN (with the gateway, which the inherited workflows do not build), the web client on its own and in a browser, and a full build with GTK on branches named `chore/sync-upstream-…` | none |
| `util/se/` | the build environment and what is run in it: the build container (`future-env`, `containers/`), PostgreSQL (`pg-env`), the web environment (`web-env`), the measurements (`bench-all`, `k1-measure`), the preview (`web-preview`) and the check of the documents' links (`check-doc-links`). Is outside `util_DIST` in `util/CMakeLists.txt` and is therefore not included in the source tarball | none |

## Changes in upstream's files

| File | Change | Why | Sync risk | Since |
|---|---|---|---|---|
| `CMakeLists.txt` | `include (…/se/cmake/SeDefaults.cmake)` before the `option()` block, and `add_subdirectory (se)` after `util` | The first line gives `WITH_GNUCASH` the default value OFF (an option that is already defined keeps its value), so that the GTK program is not built. The second builds the fork's own code | Small: three lines plus comments. If upstream renames the option or removes it, `SeDefaults.cmake` must follow | 2026-11-27 |
| `README` → `README.gnucash`, `CMakeLists.txt` | GnuCash's own `README` is named `README.gnucash`; `README.md` in the root is the project's own. `toplvl_DIST_local` lists the two names | The repository is to describe GnuCash SE and not appear to be GnuCash (Isak 2026-12-09) | Small: git follows the rename, so a change in upstream's `README` ends up in `README.gnucash`. The list in `CMakeLists.txt` can give a conflict on one line | 2026-12-09 |
| `.github/workflows/ci-tests.yml` | `ninja distcheck` has been replaced by `ninja check` in the Ubuntu job | `distcheck` refuses to run without `WITH_GNUCASH` (`common/cmake_modules/MakeDist.cmake`) | Small: one line. The other workflows (ASAN, Arch, macOS, coverage, and Windows but for the next row) are untouched and build without GTK through the default value | 2026-11-27 |
| `.github/workflows/windows-tests.yml` | `perl` is installed beside `git` in MSYS2 | MSYS2's `git` no longer brings Perl with it. The build then finds the runner's own Perl, which has no `pod2man`, and stops at the manual page of `finance-quote-wrapper` | Small: one word. To be dropped when upstream has put it right | 2026-12-16 |
| `libgnucash/backend/sql/CMakeLists.txt` | `gnc-se-sql.cpp` and `gnc-se-sql.h` in the source lists | Builds the files above into `gnc-backend-sql` | Small: two lines | 2026-11-27 |
| `libgnucash/backend/sql/gnc-sql-backend.cpp`, `gnc-sql-backend.hpp` | (1) `GncSqlSeHistoryBackend` is registered last in `ObjectBackendRegistry`; (2) `gnc_sql_se_before_sync()` is called first in `sync()`; (3) three new public functions `begin_transaction()`, `commit_transaction()` and `rollback_transaction()` that only pass on to the connection | (1) and (2): the tables of the history are created, read and written, and the history is taken out of the book's KVP before the book is saved to a new database. (3): one database transaction per command, `gnc_se_command_begin()` and others | Small to medium: the lines are marked `// GnuCash SE` and touch no existing line, but `sync()` and the registry are central. If upstream reworks the registration the line must be moved along | 2026-11-27 |
| `libgnucash/backend/sql/gnc-sql-connection.hpp`, `gnc-sql-backend.hpp`, `gnc-slots-sql.cpp`, `gnc-bill-term-sql.cpp`, `test/utest-gnc-backend-sql.cpp` | `GncSqlResultPtr` is `std::unique_ptr<GncSqlResult>` instead of a plain pointer, the three `delete result;` that existed have been removed, and the test's mock of the connection hands out a new result per query instead of a pointer to a member | The result of a SELECT is owned by the caller, and of some thirty callers three freed it. Everything that was read at loading and one or more results per saved object leaked. It is a bug in ordinary GnuCash too | Medium: two alias lines and three removed lines, but every new caller upstream that does `delete result;` gives a compilation error after a sync (easy to see and fix). May disappear if upstream fixes the same thing | 2026-11-27 |
| `libgnucash/backend/dbi/gnc-backend-dbi.cpp` | in `session_begin()`: `if (m_exists) dbi_conn_close(conn);` before the second `conn_setup()` when a book is created | When the database already exists and is empty, the first connection is still open there and was never closed. The server creates the database itself (design 05, section 3), so every new company left a connection open. The bug is in ordinary GnuCash too, but is not seen there since the database normally does not exist in advance | Small: one line with a comment | 2026-11-27 |
| `libgnucash/backend/dbi/gnc-backend-dbi.cpp` | in the `session_begin()` for SQLite: `dbi_conn_set_option_numeric (conn, "sqlite3_timeout", 20000);` before `dbi_conn_connect()` | A backup of a company is taken with SQLite's own backup, also while the book host has the book open (design 23, section 3.8). The copy holds a read lock for a moment at a time, and SQLite's default is to fail a write at once when somebody reads; with a time to wait, the save waits those milliseconds | Small: one line with a comment, marked `// GnuCash SE` | 2026-12-31 |
| `libgnucash/CMakeLists.txt` | `add_subdirectory (se)` and `${se_DIST}` | Builds `libgnucash/se/` | Small: two lines in a file that is seldom changed | 2026-11-26 |
| `po/POTFILES.in` | the line for `libgnucash/se/gnc-se.cpp` | The file is rewritten by the build when a source file with translatable texts is added | Small: regenerated at the next build after a sync | 2026-11-26 |
| `po/sv.po` | a block last in the file with Swedish translations of the engine's SE texts (64 of them since the GTK texts were removed 2026-11-27) | SE is to be in Swedish | Medium: upstream rewrites the file at every release. The block is last and is marked; after a sync it is checked that it is still there (`msgfmt --check po/sv.po`) | 2026-11-26 |
| `libgnucash/engine/CMakeLists.txt` | `engine_se_SOURCES` (the files of `libgnucash/se`) is added to `gnc-engine`, and `libgnucash/se` to the include path | The locks are to apply to all programs that use the engine, and the engine itself needs to ask for the lock date and locked transactions | Small | 2026-11-26 |
| `libgnucash/engine/gnc-engine.cpp` | `gnc_se_init()` in `gnc_engine_init_part1()` | Sets the guard when the engine is started | Small: one line | 2026-11-26 |
| `libgnucash/engine/qofbook.cpp` | `qof_book_uses_autoreadonly()` and `qof_book_get_autoreadonly_gdate()` take the lock date into account (the day after is the first open day; the later of the two thresholds applies) | The register already follows this threshold: locked rows cannot be edited and dates in a locked period are refused, without new interface code | Medium: two functions with several callers. If upstream changes the meaning of the threshold the hook must be reviewed. The callers are the GTK register; the hook is reviewed when the command layer is built | 2026-11-26 |
| `libgnucash/engine/gncInvoice.c` | `gncInvoiceUnpost()` returns FALSE if the invoice's transaction or a link transaction in its lot is locked | Unposting removes the transactions; without the hook the guard stopped the removal but the invoice was still marked as not posted | Small: one block before the function's work | 2026-11-26 |
| `libgnucash/engine/Account.cpp`, `AccountP.hpp` | `gnc_account_insert_split()` puts a new line in its place instead of sorting all of the account's lines. The account keeps track of whether a line may have moved (`splits_unordered`, set by `gnc_account_set_splits_unordered()` and when lines are added while the account is edited); only then are the lines looked through, and sorted as before if they are out of order. The result is the same | With 25,000 lines on an account the sort was about half of what a new voucher cost (design 05, section 7.3), and looking through the lines of the accounts was five sixths of what an invoice or a payment cost in a company with 20,000 invoices (section 7.4) | Medium: a member of the private struct, one function, and a few statements in a function that upstream last changed in 2024. What tells the account is in the two rows below; if upstream adds something that the lines are ordered by (`xaccSplitOrder()`), it has to tell the account too. The tests of `test-gnc-se` change, delete and roll back at random and look at the order | 2026-12-16, 2026-12-23 |
| `libgnucash/engine/Transaction.cpp` | `splits_may_be_out_of_place()`, called first in `trans_cleanup_commit()` and in `xaccTransRollbackEdit()`: the accounts of the transaction's lines are told when the date, the number, the description or the closing mark has changed, or a line of theirs has; after a rollback always | The account no longer finds out by itself (the row above) | Small: one function and two calls, which touch no existing line | 2026-12-23 |
| `libgnucash/engine/Split.cpp` | in `xaccSplitCommitEdit()`: if the amount of a new line is rounded after the line was put in its place, the account is told | The amount is among what the lines are ordered by | Small: four lines around one existing call | 2026-12-23 |
| `libgnucash/engine/Account.cpp` | `xaccAccountDestroy()` does not delete an account that has locked transactions (its own or its sub-accounts') | Deleting an account removes the account's splits even from read-only transactions | Small | 2026-11-26 |
| `libgnucash/app-utils/gnc-sx-instance-model.c` | `create_transactions_for_instance()` creates nothing if the date of the instance is locked, and puts a message in the error list | A scheduled transaction must not end up in a locked period | Small | 2026-11-26 |
| `libgnucash/engine/Transaction.h`, `Transaction.cpp` | `GncTransCommitGuard`, `gnc_trans_set_commit_guard()` and a call first in `xaccTransCommitEdit()`: if the guard says no, the edit is rolled back with `xaccTransRollbackEdit()` | The only way to stop changing and deleting of locked transactions regardless of who calls the engine. Without a registered guard nothing changes | Medium: `xaccTransCommitEdit()` is central. The block is first in the function and touches no existing line | 2026-11-26 |
| `libgnucash/engine/Transaction.cpp` | `xaccTransSetDatePostedGDate()` opens and closes an edit around the whole function | The function wrote the date to KVP (`date-posted`) *before* `xaccTransBeginEdit()`. The copy that a rollback starts from then already had the new date, so a refused change of date remained in KVP. It is a bug even without SE | Small: two lines. May disappear if upstream fixes the same thing | 2026-11-26 |
| `libgnucash/engine/qofsession.h`, `qofsession.cpp` | `qof_session_load_in_progress()` and a counter around the two calls of `m_backend->load()` | A backend that loads a book creates the transactions through the same `Begin/CommitEdit` as an edit. The guard must be able to tell loading from editing | Small: the counter touches nothing else | 2026-11-26 |

## Picked from upstream in advance

Changes that upstream has made (or Isak has made for upstream) but that have not reached `upstream/future`
yet. They are picked in commit by commit (`git cherry-pick -x`) and disappear from this list when a sync
brings in the same changes; if the files are then unchanged the sync merges cleanly.

| Commit here | Origin | Contents | Since |
|---|---|---|---|
| `9465b30375`, `356ca1e65c`, `96e1cb6104` | `upstream/stable` `4a7b4d3c86`, `92350988b0`, `f0a06d4ff3` | Fixes in the Swedish account templates (`bas_2019_k1`, `acctchrt_common`) | 2026-12-06 |
| `af918f8818`, `cafe52ad83` | `upstream/stable` `8ac38c66cf`, `9219fd3536` | The template loader (`io-example-account.cpp`): does not read past the end of the buffer, and skips a template that cannot be read instead of giving up the whole directory. The test part of the second commit (`gtest-load-example-account.cpp`) is left out: the file does not exist in `future`, where the test is still named `test-load-example-account.cpp` | 2026-12-06 |
| `7259527665` | `4c567632d8` on the branch `feat/sv-se-bas-2026-templates` in the clone of the upstream track (not in upstream yet) | The account templates for BAS 2026 (BAS is the standard Swedish chart of accounts): `bas_2026.gnucash-xea` (the whole chart of accounts), `bas_2026_ab_k2.gnucash-xea` (limited company, K2) and `bas_2026_ef.gnucash-xea` (sole trader), and the lines for them in `data/accounts/sv_SE/CMakeLists.txt` | 2026-12-06 |

Not picked: `140aa9088e` (the account matching in `gnc-account-merge.c`, #2380). It also changes
`gnucash/gnome/assistant-hierarchy.cpp`, which the fork keeps identical to upstream, and the fork does not
merge account trees: a chart template is loaded into an empty chart of accounts (design 10).

## Removed 2026-11-27

When the GTK program was taken out of the build, all hooks under `gnucash/` were restored to upstream's
content: `datecell-gnome.c`, `split-register.c`, `dialog-invoice.c`, `gnc-plugin-page-register.cpp`,
`gnc-split-reg.c`, `top-level.c` and the two CMake files. The plug-in `gnc-plugin-se` (the menu
"Åtgärder → Bokföring", Actions → Bookkeeping) and the trial run on a virtual screen (`util/se/gui-test/`,
`util/se/containers/future-gui/`) were removed. The code remains in the history (last commit with it:
`50fe4e5fa7`) as a model for the web client.

## Changed behaviour without a code change

Things that SE does differently by using upstream's mechanisms in a new way (e.g. setting an existing KVP
key).

| Mechanism | How SE uses it | Status |
|---|---|---|
| Tables of our own in the book's database | `se_events` and `se_watched` are created beside GnuCash's tables and entered in the table `versions`. Ordinary GnuCash does not read them and does not touch them, but a "Save As" from there to a new database does not take them along | built (design 06) |
| KVP `trans-read-only` on transactions | Is set when SE locks a transaction, so that the inherited code (register, deletion, voiding) handles locked entries. Decision 2026-11-26, design 01 sections 4–5 | built (`gnc_se_lock_through()`) |
| QOF events (`qof_event_register_handler()`) | SE listens for changes of accounts and tax tables and enters them in the processing history. Only in books that are kept in SE | built (`history_event_handler()` in `gnc-se.cpp`) |
| The transaction's `num` | Is overwritten with the voucher number (`A 12`) at locking; the old text is saved in `se-former-num` | built |
