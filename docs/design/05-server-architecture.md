# Design 05 – server architecture and measurement

Status: **written 2026-11-27** (step 1 of the [roadmap](../roadmap.md)), supplemented the same day with the
measurement after step 2 (section 2.6), 2026-12-09 with the measurement at checkpoint K1 (section 7.1) and
2026-12-10 with the measurement after the registers (section 7.2) and 2026-12-16 with what an account with
many lines costs (section 7.3).
The architecture has since been built, in steps 2 to 6 (designs 06 to 11); where it was built otherwise than
is said here, those designs say so. The limits in section 7 were proposals; what was decided is in sections
7 and 7.1.

## 1. What the step is to settle

The plan builds the server around GnuCash's engine and lets a later checkpoint (K1) decide whether the engine
is to be replaced behind the API. Before that, three questions need answers:

1. What does the engine cost with a book of realistic size: load time, memory, time per write, time per
   report?
2. Does GnuCash's SQL backend (libdbi) work against PostgreSQL, and what does it cost?
3. Does the decision to put all SE data in the book's KVP hold, or does something have to be moved?

The answers govern what step 2 ("The engine for server") is to do and which limits K1 is measured against.

## 2. The measurement (K0)

### 2.1 Method

`se/tools/gcse-bench.cpp` is a small program that links the engine:

- `generate URI` builds a book in memory and saves it: 1,300 accounts in a flat chart of accounts (the size of
  a BAS chart of accounts, BAS being the standard Swedish chart of accounts; the names are made up), a number
  of whole fiscal years with vouchers of two to four lines, every month locked with `gnc_se_lock_through()`
  and every year except the last one closed. The last two months are left open.
- `measure URI` opens the book and measures: load time and memory, single writes (new voucher, changed text,
  next invoice number, renaming an account, locking four weeks), the reads behind the reports (balance of
  all accounts, general ledger and voucher list for one fiscal year) and `gnc_se_verify()`.
- `selftest` does both with a small book in SQLite and is run as the test `test-gcse-bench`.

`util/se/bench-all` runs the same thing against XML, SQLite and PostgreSQL, and `util/se/pg-env` starts a
temporary PostgreSQL server in the build container. Commands:

```sh
cd .build/future
../../util/se/future-env ../../util/se/pg-env ../../util/se/bench-all small   # or full
```

**Two corrections to sections 2.2–2.5**, discovered during step 2:

- The measurements there were made in the default build, which has no build type and therefore no **compiler
  optimisation**. The times for what is computation in the engine (loading, locking, checking, report
  reads) are therefore several times too high. The times for database writes are affected little. Section 2.6
  has measurements in an optimised build.
- The row "lock four weeks" locks not only the vouchers that the measurement itself adds, but also those that
  the book generator has left open in those weeks: about 185 in the small book and 790 in the large one. The
  first version of this document stated 30 and 20 respectively.

Environment: the development server (shared with other things), the build container Ubuntu 26.04, PostgreSQL
18 with `fsync` on, everything on the same disk, one processor core per measurement. The figures are from one
run per size and are to be read as orders of magnitude, not as exact values. The writes are repeated 30 times
(small book) and 20 times (large book) respectively; the tables show the median.

### 2.2 Small book: 1,300 accounts, 1 year, 2,000 vouchers (6,000 lines)

| | XML | SQLite | PostgreSQL |
|---|---|---|---|
| Save the whole book the first time | 0.2 s | 3.2 s | 8.5 s |
| Load | 0.6 s | 5.6 s | 1.5 s |
| Memory after loading | 34 MB | 50 MB | 45 MB |
| New voucher | 0.5 ms | 51 ms | 13 ms |
| Change the text of a voucher | 0.2 ms | 14 ms | 3.5 ms |
| **Next invoice number** (the book's counter) | 0.01 ms | **980 ms** | **1,640 ms** |
| **Rename an account** (history event) | 0.1 ms | **1,140 ms** | **1,910 ms** |
| Lock four weeks (about 185 vouchers) | 0.16 s | 4.4 s | 3.0 s |
| Balance of all accounts | 0.7 ms | 0.9 ms | 0.7 ms |
| General ledger, one year | 13 ms | 16 ms | 10 ms |
| Voucher list, one year | 21 ms | 33 ms | 19 ms |
| `gnc_se_verify()` | 0.45 s | 0.60 s | 0.38 s |
| Memory after the measurement's about 90 changes to the book | 39 MB | 235 MB | 353 MB |

XML writes nothing until the whole file is saved (0.23 s here), so its write times are only the work in
memory and show what the engine itself costs.

### 2.3 Large book: 1,300 accounts, 5 years, 50,000 vouchers (about 150,000 lines)

| | XML | SQLite | PostgreSQL |
|---|---|---|---|
| Build the book in memory, with 58 lockings | 188 s | 189 s | 206 s |
| Save the whole book the first time | 5.7 s | 81 s | 195 s |
| **Load** | 17 s | 83 s | **31 s** |
| **Memory after loading** | 176 MB | 496 MB | **444 MB** |
| New voucher | 3.7 ms | 57 ms | 15 ms |
| Change the text of a voucher | 0.3 ms | 11 ms | 3.3 ms |
| **Next invoice number** (the book's counter) | 0.01 ms | 1,380 ms | **1,820 ms** |
| **Rename an account** (history event) | 0.3 ms | 1,440 ms | **2,080 ms** |
| **Lock four weeks** (about 790 vouchers) | 0.9 s | 17 s | **8.3 s** |
| Balance of all accounts, the first time | 1.1 s | 1.3 s | 1.1 s |
| Balance of all accounts, after that | 1 ms | 3 ms | 1 ms |
| General ledger, one year (30,000 lines) | 111 ms | 147 ms | 131 ms |
| Voucher list, one year (10,000 vouchers) | 189 ms | 194 ms | 191 ms |
| **`gnc_se_verify()`** | 14 s | 15 s | **14 s** |
| Memory after the measurement's about 40 changes to the book | 180 MB | 511 MB | 557 MB |
| Size on disk | 13 MB | 110 MB | 176 MB |

In PostgreSQL the book has 398,000 rows in the table `slots` (KVP), about eight per voucher. 4,400 of them
are the SE history in the book's own KVP.

### 2.4 The same book without locks, series and history

To separate the engine's cost from that of the SE module, the same book was made once more with `--no-lock`,
that is, as ordinary GnuCash would have it (54,000 rows in `slots` instead of 398,000). Only the loading was
measured.

| | XML | SQLite | PostgreSQL |
|---|---|---|---|
| Build the book in memory | 85 s | 87 s | 83 s |
| Save the whole book the first time | 3.6 s | 40 s | 83 s |
| Load | 12 s | 30 s | 12 s |
| Memory after loading | 129 MB | 371 MB | 322 MB |

The engine itself thus accounts for about 12 s of load time and 320 MB at 50,000 vouchers from PostgreSQL;
SE's data on every voucher adds 19 s and 120 MB. Counted per thousand vouchers that is about 0.25 s and 6 MB
for the engine, and 0.4 s and 2.5 MB more for SE as it stores them today.

### 2.5 Conclusions

1. **The reads are no problem.** The data behind the reports is produced in milliseconds from memory,
   whatever the storage.
2. **Every change to the book itself costs one to two seconds in SQL**, already with a small book. That
   applies to every invoice number, every history event and every locking. The cause is how the SQL backend
   stores KVP: every nested frame is a group of rows of its own, and when an object is saved all its frames
   are deleted and rewritten, with one SELECT and one DELETE per frame
   (`libgnucash/backend/sql/gnc-slots-sql.cpp`, `gnc_sql_slots_delete()`). The SE history puts one frame per
   account in the book's KVP (`se/history/account/<guid>/…`), that is 1,300 frames, and one frame per event.
   The cost grows with the number of accounts and with the length of the history, not with the number of
   vouchers.
3. **A voucher costs several database transactions.** The transaction and every line are saved separately,
   each with its own COMMIT (and its own sync to disk). Hence 51 ms in SQLite. It is also a correctness error
   for a server: a crash in the middle leaves half a voucher in the database.
4. **Memory grows with every change to the book in SQL**, by about 2–3.5 MB each time in the measurement. In
   XML it does not grow, so it lies in the SQL backend or libdbi. The cause has not been investigated. A book
   host lives long, so it has to go or be explained (step 2, with an ASAN build).
5. **Locking and checking are expensive.** Locking 790 vouchers takes 8.3 s against PostgreSQL, a good
   10 ms per voucher, and `gnc_se_verify()` takes 14 s. In addition, every locking goes through all
   transactions in the book to find the unlocked ones, which grows with the book and not with what is locked.
6. **Load time and memory grow with the book**: 12 s and 320 MB from PostgreSQL at 50,000 vouchers already
   without SE. With SE as it is stored today it is 31 s and 444 MB. A book with 10,000 vouchers ends up, at
   the same rate, at around 2.5 s and 85 MB without SE. The whole book in memory is the engine's basic
   assumption and cannot be changed with a hook.
7. **Ordinary writes hold up**: a new voucher takes 15 ms against PostgreSQL (95th percentile 20 ms).

The decision of 2026-11-27 was that SE data may be moved out of the book's KVP "if the measurement requires
it". **The measurement requires it** for the history's state per account and for the event log. See section 6.

Point 6 governs how the book hosts are started and kept running (4.1) and is, together with the memory, what
decides the question of the engine at K1 (section 7).

### 2.6 After step 2

Step 2 ([design 06](06-engine-for-server.md)) remade SE's storage into flat keys, moved the processing
history to tables of its own, let the locking use a register of unlocked vouchers and corrected a memory leak
in the SQL backend.

**The same measurement as 2.3 (unoptimised build, 50,000 vouchers, PostgreSQL), before and after:**

| | Before (K0) | After step 2 |
|---|---|---|
| Load | 31 s | 19 s |
| Next invoice number | 1,820 ms | 14 ms |
| Rename an account | 2,080 ms | 24 ms |
| Lock four weeks (about 790 vouchers) | 8.3 s | 2.9 s |
| Memory after the measurement's changes to the book | 557 MB | 463 MB |
| Size of the database | 176 MB | 136 MB |

**Optimised build (`RelWithDebInfo`, `-O2`) after step 2, PostgreSQL.** These are the figures to compare the
limits in section 7 with:

| | 10,000 vouchers | 50,000 vouchers |
|---|---|---|
| Load | 1.8 s | 7.9 s |
| Memory after loading | 108 MB | 456 MB |
| Memory once freed memory has been returned to the system | 83 MB | 336 MB |
| New voucher, median / 95th percentile | 12 ms / 20 ms | 10 ms / 19 ms |
| Change the text of a voucher | 3.6 ms | 3.2 ms |
| Next invoice number | 11 ms | 10 ms |
| Rename an account | 20 ms | 22 ms |
| Locking, per voucher | 3.3 ms (175 in 0.58 s) | 2.7 ms (787 in 2.2 s) |
| Balance of all accounts, the first time / after that | 34 ms / 0.3 ms | 0.42 s / 0.6 ms |
| General ledger, one year | 10 ms | 49 ms |
| Voucher list, one year | 6 ms | 33 ms |
| `gnc_se_verify()` | 0.63 s | 3.0 s |
| Size of the database | 35 MB | 135 MB |

The same book from XML: loading 1.5 s and 6.9 s respectively, and 50 MB and 165 MB respectively. SQLite:
loading 2.2 s and 11 s respectively, new voucher 40 ms (every save is synced to disk separately), 117 MB and
530 MB respectively.

What remains to be explained:

- **Memory is two to three times larger from SQL than from XML** for the same book, even once freed memory
  has been returned. During the loading all the rows read are in memory at the same time as the objects are
  built from them, and what is left over is probably scattered (fragmented). Not investigated.
- A new voucher in memory takes 0.3 ms in the medium-sized book and 1.2 ms in the large one. Something in the
  engine's saving thus grows with the book. It does not show against PostgreSQL, where the database write
  dominates.
- The chart of accounts in the measurement is used evenly (section 8).

## 3. PostgreSQL through libdbi

- **Works:** saving, loading and single writes go through against PostgreSQL 18 with `libdbd-pgsql`, and
  upstream's `test-backend-dbi` passes with `TEST_PGSQL_URL` set.
- **The engine cannot create a new database.** `error_handler<DbType::DBI_PGSQL>` in
  `libgnucash/backend/dbi/gnc-backend-dbi.cpp` recognises "the database does not exist" by the error message
  *beginning* with `FATAL:  database`. Since PostgreSQL 14, libpq's message begins with
  `connection to server at "…", port … failed: `, so the condition never applies and the attempt ends with
  "Unable to connect". This applies to ordinary GnuCash too. The server therefore creates the database itself
  (it is to do that anyway, with the right owner and permissions) and then opens it as existing and empty.
- **The database swells** from thousands of rows being deleted and rewritten at every change to the book:
  60 MB for the small book after the measurement. That disappears with the measures in section 6.
- **The password is in the URI** that the engine is given. The book host gets the URI from the gateway over
  its own channel; it is never logged and is not on the command line.
- Not tried: reconnection after the server has been restarted or the connection has lain idle, and the
  behaviour over a network instead of on the same machine.

## 4. Architecture

### 4.1 Processes

```
web client      CLI (gcse)      other programs
      \             |              /
       +---- HTTPS: REST + JSON, SSE ----+        TLS in a reverse proxy (Caddy, nginx)
                    |
   gateway: sign-in, authorisation, company register, quotas
                    |   the same HTTP + JSON over a Unix socket
   book host per company: command layer -> engine + SE guard
                    |
   the company's database (PostgreSQL or SQLite) and supporting document files
```

**The book host** is one process per open company. The engine has process-global state (current session,
event handlers, the guard, date format) and is not thread-safe, so one book per process is a condition, not a
choice. The book host has:

- a network thread (Boost.Asio) that receives HTTP on a Unix socket or on 127.0.0.1;
- **one engine thread** that alone touches the engine and takes commands and queries from a queue, one at a
  time.

All reading goes through the same thread. The measurement shows that the reads of the reports take
milliseconds, so that holds; a really heavy query still blocks entry in that company, and that is measured
at K1.

**The gateway** is an authenticating intermediary. It owns the control database (organisations, users,
sessions, API keys, roles, company register), starts and shuts down the book hosts (see "Start-up and idling"
below), and passes requests on with trusted headers: user, role, request id. The book host trusts the headers
because only the gateway reaches its socket (file permissions), and itself checks the role against every
command.

Gateway and book host speak **the same HTTP + JSON** as the clients. That gives one protocol and one
OpenAPI description, and local mode is the book host alone. The gateway can therefore be built after the
book host (step 6 after step 4).

**Start-up and idling.** Requirement (Isak 2026-11-27): that the server takes half a minute to start with a
book of 50,000 vouchers is entirely in order, but the web client must never take more than 3 seconds to
start, whatever the size of the book. The loading of the book must therefore not be in the user's way:

- The gateway starts the book hosts **when the server starts**, not when the first user arrives, and keeps
  them running.
- A book host is shut down when idle only if its measured load time is short (guide value under 2 seconds),
  so that the next user does not notice the restart. Large books stay in memory. That makes the memory per
  open company what limits how many companies a server holds (section 7).
- The web client itself is static files and is there at once. If a company's book host is nevertheless busy
  loading (after a server start, an upgrade or a crash), the client shows that with progress instead of
  standing empty, and the rest of the client (company list, settings) works in the meantime.
- In local mode, program start and server start are the same thing. There the books are usually small; for a
  large book the same progress is shown.

**Locks and crashes.** The gateway holds a lock of its own per company, so that two book hosts never open the
same book. The engine's `gnclock` row remains after a crash; since the gateway's lock is the one that counts,
the book host opens with lock breaking. A book host that crashes is restarted at the next request, and the
clients learn of it through the epoch of the change feed (4.4).

**Local mode** is a book host with SQLite on 127.0.0.1: random port, checking of `Host` and `Origin`, and a
one-time code at start that the browser exchanges for a session. Without those three, any web page whatever
could call the local server.

### 4.2 The command layer

`se/core` is a C++ library between the HTTP layer and the engine. This is where the concepts of the API are
translated into those of the engine, and the reverse, so that the engine can be replaced without the API
changing.

- **Commands** change (create a voucher, lock through, correct, add an account) and **queries** read
  (general ledger, voucher list). Both are typed structures with data formats of their own; nothing from the
  engine (`Transaction*`, KVP, GUID types) is visible outside the layer.
- **Validation before the engine.** A voucher that does not balance is refused; the engine's imbalance
  account is not used. A transaction that has once been created cannot be refused safely in the guard (lesson
  from design 01), so everything that can be checked in advance is checked in advance.
- **A command is one database transaction.** The SQL connection already supports nesting: the first `BEGIN`
  becomes a real transaction and the inner ones become `SAVEPOINT` (`gnc-dbisqlconnection.cpp`,
  `begin_transaction()`). The command layer opens the outer one before the command and ends it after. Then
  everything or nothing is saved, and there is one sync to disk per command instead of one per object.
- **Errors in the middle of a command.** The database is rolled back, but the engine's memory cannot be
  rolled back as a whole. The book host then exits and is restarted from the database. It is to be rare,
  since the validation comes first; when it happens it costs a reload of the company (up to half a minute for
  a large book), during which the clients see that the company is being loaded.
- **Actor.** Every command carries the signed-in user. The SE module gets a "current actor" that is set
  before the command, so that all history events get a signature, including those that lack one today
  (accounts, tax tables, settings).

### 4.3 Concurrency

The engine thread serialises all writes within a company. That is enough for invoice counters and voucher
numbering, provided that the number is taken in the same command as the object it belongs to.

Between users, optimistic concurrency applies: every resource has an `ETag`, the client sends `If-Match` when
it changes something, and the server answers `412 Precondition Failed` if somebody else got there first. A
change without `If-Match` is refused with `428`. The ETag is a hash of the resource's content, so no version
counter needs to be stored.

The order of the vouchers within the series is today based on the time of entry with a resolution of one
second and the GUID as tie-breaker. With several users that becomes arbitrary, so every entry gets a running
number (`se-seq`) that decides the order.

### 4.4 Change feed

`GET …/events` is an SSE stream per company. Every event has a running number and says which resource was
changed; the client fetches the new content itself. The running number is in the book host's memory together
with an **epoch** that is changed when the book host starts. A client that reconnects with a `Last-Event-ID`
from an old epoch gets a `reset` event and reads again what it shows.

### 4.5 API principles

| Area | Choice |
|---|---|
| Source | `se/api/openapi.yaml` (OpenAPI 3.1). The web client's types are generated from it, and every response is checked against it in the tests |
| Addresses | `/api/v1/…`, resources per company under `/api/v1/companies/{company}/…`. English names in the API, with a glossary against the Swedish concepts |
| Version | Only additions within `v1`. What breaks gets `v2` |
| Amounts | Decimal numbers as a string (`"1234.50"`) together with a currency code. Never floating point |
| Dates | Bookkeeping date as `YYYY-MM-DD`. Points in time according to RFC 3339 in UTC |
| Identities | Opaque strings. The client is not to interpret them |
| Errors | `application/problem+json` (RFC 9457) with a stable code for the program and a text for the human, in the language of `Accept-Language` |
| Changes | `ETag` and `If-Match` (4.3) |
| Retries | `Idempotency-Key` on calls that create something, so that a resent call does not give two vouchers |
| Lists | Paging with a cursor (`limit`, `after`), never the whole book in one response |
| Events | SSE (4.4) |
| Sign-in | Web: session cookie (`HttpOnly`, `Secure`, `SameSite=Lax`) and CSRF protection on changing calls. CLI and other programs: API key as `Authorization: Bearer` |

### 4.6 Storage

| What | Where |
|---|---|
| The company's book | GnuCash's SQL backend: one PostgreSQL database per company on a server, one SQLite file locally. Ordinary GnuCash can open it for review. XML is only import and export |
| SE data | Most of it in KVP as today; the event log and the history's state per account are moved (section 6) |
| Supporting documents | Files in one directory per company, named after their SHA-256. The link is on the voucher. Supporting documents are accounting records and belong to the company, not to the control database |
| Control database | Organisations, users, sessions, API keys, roles, company register. SQLite first, PostgreSQL when the SaaS step comes. The concept of organisation is there from the beginning |

### 4.7 The engine's global state

- **Current session.** The engine itself asks for `gnc_get_current_session()` in several places (`Scrub.cpp`,
  `gnc-optiondb.cpp`, `engine-helpers.c`), and the function silently creates an empty book if no session is
  set (`gnc-session.c`). The book host sets its session with `gnc_set_current_session()` directly after the
  loading and checks before every command that the book of the current session is the book host's.
- **Preferences.** The engine reads user preferences through `gnc-prefs`. Without a registered source the
  answers are zero and false. The book host registers a source of its own with fixed values, so that the
  behaviour does not depend on the machine.
- **Language.** The texts of the history are written in the language of the process. The book host runs with
  one fixed language per company.

## 5. Security in brief

- The gateway is the only one that is exposed. The book hosts listen only on a Unix socket or 127.0.0.1.
- Passwords are stored with argon2id (libsodium). API keys are stored as hashes and shown once.
- Authorisation is decided by permissions per command; the four roles are fixed sets of permissions.
- Trusted headers from an auth proxy are accepted only when that is switched on and only from stated
  addresses.
- Hand-written HTTP and sign-in code is reviewed specially (the risks of the roadmap); OIDC comes in a step
  of its own.
- Sign-ins and administrative actions are logged in the control database, separate from the processing
  history of the bookkeeping.

## 6. What step 2 is to do

The measurement gives step 2 ("The engine for server") this content, in order of priority:

1. **Command transaction**: a small hook in the SQL backend that lets the command layer open and end an outer
   transaction. Solves conclusion 3 (atomicity, and one disk write per command).
2. **The history's state per account and tax table out of the book's KVP.** The state is put on the account
   and the tax table itself respectively (one value per object instead of one frame per object in the book).
   Solves the main part of conclusion 2.
3. **The event log behind a storage interface in the SE module.** KVP remains as storage for XML; with SQL
   the events are written to a table of their own in the company's database, one row per event. The latest
   hash of the chain stays in the book's KVP, so that a book whose log has been changed or lost is still
   revealed. Ordinary GnuCash then sees the bookkeeping but not the log.
4. **Locking and checking that do not go through the whole book**: the locking is to touch only the
   transactions after the previous lock date, and the check is to be possible per series and period.
   Solves conclusion 5.
5. **SE's data per voucher** (series, period, number, hash etc., today eight KVP rows per voucher) is
   reviewed: fewer and flatter values give shorter load time and less memory (conclusion 6, SE's part).
6. **The growth of memory per change to the book** is investigated with an ASAN build and measured again
   after points 2 and 3.
7. **Actor per command, running number per entry (`se/seq`), fixed preferences and fixed language** (4.2,
   4.3, 4.7).
8. The measurement is run again with `bench-all` and entered here.

Points 2, 3 and 5 change how functions already built store their data. The books that exist today are only
test books, so no conversion of old books is built.

Open before step 2: the error handler for PostgreSQL (section 3) can be corrected with one line, but the
server does not need the correction. It is left for the time being.

## 7. Limits for K1 (proposal)

K1 comes after the gateway and before the invoices. Measured with `bench-all` at 10,000 and 50,000 vouchers
plus concurrent clients against the API.

| Measure | Proposed limit | After step 2 (optimised build, PostgreSQL) |
|---|---|---|
| Memory per open company | at most 200 MB at 10,000 vouchers, 500 MB at 50,000 | 108 MB and 456 MB respectively (83 and 336 MB once freed memory has been returned) |
| The web client's start against a book host that is running (sign-in to first view) | at most 3 s, whatever the size of the book | not measurable before the API; the reads behind the views take under 0.1 s, the first calculation of balances 0.4 s in the large book |
| Server start: loading of a company with 50,000 vouchers | at most 30 s | 7.9 s |
| Write command, 95th percentile | at most 150 ms | new voucher 20 ms, change to the book 12–37 ms; locking 2.7–3.3 ms per voucher |
| Report, 95th percentile | at most 500 ms | general ledger 54 ms, voucher list 36 ms |
| Queue wait with 20 concurrent users, 95th percentile | at most 100 ms | not measurable before the API |
| Open companies per GB of memory | measured | – |
| Number of hooks in upstream code and time per sync | measured | – |

With these figures the engine passes all the proposed limits that can be measured today. The memory at 50,000
vouchers is close to the limit. Locking a whole month in a large book (800 vouchers) takes a good two
seconds; it is a single command and should be shown with progress rather than measured against the limit for
ordinary writes.

If two or more limits fail at K1, the engine is replaced behind the API.

The outcome is in section 7.1.

**Decided (Isak 2026-11-27):** the load time at server start may be half a minute for 50,000 vouchers. The
web client's start must never exceed 3 seconds. Therefore the book hosts are kept running (4.1), and "cold
start" is no longer a measure of its own.

**The memory limit (Isak 2026-11-27):** at most 200 MB at 10,000 vouchers and at most 500 MB at 50,000
applies as the starting point. Measured after step 2: 108 MB and 456 MB respectively.

**Raised on 2026-12-24 (Isak):** at most **750 MB at 50,000 vouchers**. A company of that size may take that
much; the 200 MB at 10,000 vouchers stand. What has been measured since is within it: 536 MB at K1 (7.1) and
515 to 592 MB with 20,000 invoices among the vouchers (7.4). The tables below say what was measured against
the limit that held then.

### 7.1 Measured at K1 (2026-12-09)

Measured through the gateway with `util/se/k1-measure` (optimised build, the same books as in section 2, a
gateway with 21 users with an API key each) and the load generator `se/tools/gcse-load.py`, one process per
user. The scenarios are in [design 11](11-gateway.md) section 12: S1 is 20 users with a pause of 2 s on
average (70% reads, 20% writes, 8% reports, 2% posting plan), S3 is S1 while somebody checks the books
and posts a month, S2 is 20 users without a pause. Each scenario ran for two minutes. The times are in
milliseconds: "wait" is the whole time at the client, "queue" the wait for the engine thread and "engine" the
time in the engine (both from `Server-Timing`). A call that never reaches the engine (`/health`) took 0.2 ms
(95th percentile 0.4 ms), so the gateway's own cost does not show in the figures.

**Against the limits:**

| Measure | Limit | 10,000 vouchers | 50,000 vouchers |
|---|---|---|---|
| Memory per open company (Rss after load) | 200 MB / 500 MB | 114 MB (PostgreSQL), 123 MB (SQLite): passes | 462 MB (PostgreSQL): passes. 536 MB (SQLite): **over** |
| The web client's start, sign-in to first view | 3 s | – | median 0.74 s, at most 0.94 s: passes |
| Server start, loading of a company | 30 s at 50,000 | 1.7 s (PostgreSQL), 1.9 s (SQLite) | 7.1 s (PostgreSQL), 9.4 s (SQLite): passes |
| Write command, 95th percentile (engine time) | 150 ms | 10 ms (PostgreSQL), 20 ms (SQLite): passes | 11 ms, 19 ms: passes |
| Report, 95th percentile (engine time) | 500 ms | trial balance 65 ms, general ledger for one account 1 ms: passes | trial balance 270 ms (PostgreSQL), 312 ms (SQLite): passes |
| Queue wait with 20 users (S1), 95th percentile | 100 ms | 40 ms (PostgreSQL), 42 ms (SQLite): passes | **858 ms (PostgreSQL), 1,022 ms (SQLite): does not pass** |
| Open companies per GB | measured | 16–22 directly after start (SQLite, 5–20 companies, shared memory counted once); in use about 8 | about 2 |
| Hooks in upstream code and time per sync | measured | step 6 added no hook in upstream's files; no sync was made during the step, so the time was not measured | |

The web client's start was measured with `se/web/tests/k1/client-start.spec.ts` (nine rounds, each time a
browser that has never been there) against the book with 50,000 vouchers in SQLite. The time includes the
half second that the measurement waits for the network to fall silent; the page itself was shown in 0.25 s,
the voucher list in 0.42 s and the trial balance in 0.93 s after a click.

**All three scenarios** (all calls except the heavy ones; 50th / 95th / 99th percentile):

| Book and storage | Scenario | Calls per second | Wait | Queue | Engine |
|---|---|---|---|---|---|
| 10,000, PostgreSQL | S1 | 9.5 | 17 / 74 / 100 | 0 / 40 / 65 | 8 / 58 / 66 |
| | S3 | 9.4 | 20 / 95 / 566 | 0 / 57 / 500 | 8 / 61 / 70 |
| | S2 | 45.1 | 435 / 647 / 729 | 410 / 614 / 698 | 8 / 62 / 71 |
| 10,000, SQLite | S1 | 9.5 | 20 / 78 / 120 | 0 / 42 / 69 | 13 / 58 / 69 |
| | S3 | 9.5 | 18 / 81 / 129 | 0 / 45 / 85 | 12 / 57 / 68 |
| | S2 | 45.8 | 432 / 614 / 690 | 407 / 585 / 653 | 12 / 58 / 67 |
| 50,000, PostgreSQL | S1 | 7.9 | 284 / 995 / 1,405 | 200 / 858 / 1,265 | 9 / 275 / 297 |
| | S3 | 8.0 | 292 / 1,294 / 2,421 | 196 / 1,222 / 2,402 | 8 / 271 / 295 |
| | S2 | 10.8 | 1,811 / 2,603 / 3,010 | 1,736 / 2,535 / 2,878 | 9 / 276 / 301 |
| 50,000, SQLite | S1 | 7.6 | 390 / 1,162 / 1,523 | 254 / 1,022 / 1,411 | 14 / 299 / 337 |
| | S3 | 7.5 | 386 / 1,535 / 2,707 | 257 / 1,386 / 2,538 | 14 / 292 / 321 |
| | S2 | 10.5 | 1,840 / 2,791 / 3,140 | 1,731 / 2,692 / 3,026 | 14 / 282 / 310 |

No call was refused in any run. The heavy commands in S3: checking the books 0.4–0.5 s at 10,000 vouchers
and 2.3–2.6 s at 50,000; posting a month 0.5–1.0 s and 1.4–2.7 s respectively. While such a command is
running all the others wait, which is what the 99th percentile in S3 shows.

**Why the queue gets long in the large book.** The engine time per kind of call (median, PostgreSQL):

| Call | 10,000 | 50,000 |
|---|---|---|
| New voucher | 6 ms | 7 ms |
| One voucher | 0.1 ms | 0.1 ms |
| The chart of accounts | 13 ms | 13 ms |
| General ledger for one account | 0.3 ms | 0.8 ms |
| Voucher list, one page of 50 | 48 ms | **247 ms** |
| Trial balance for one year | 53 ms | **247 ms** |

Two calls grow with the size of the book, and they are common: the voucher list is 30% of the calls in S1.
At eight calls a second they together occupy about 70% of the company's only engine thread, and then a queue
arises. The cause lies in the command layer, not in the engine: `Company::vouchers()` goes through and sorts
all the vouchers of the book for every page (the debt is already in design 07), and the trial balance sums
all lines at every call. What the engine itself does, entering a voucher, reading a voucher and reading the
lines of an account, takes as long in the large book as in the small one.

**Decided (Isak 2026-12-09):** the limit for queue wait is judged against S1; the engine is kept; the two
scans are dealt with as the next piece of work, before the invoices, and S1 is then measured again on the
large book. The proposal that the decision follows:

1. **The limit of 100 ms queue wait is judged against S1.** S2 (no pause at all) saturates an engine thread
   by definition, and S3 shows what a heavy command costs the others.
2. **The engine is kept.** One limit fails clearly (queue wait at 50,000 vouchers) and one ends up just over
   with SQLite (the memory, 536 MB against 500), but what makes the queue wait fail is two scans in the
   command layer, which would remain with any engine whatever behind the same code. At 10,000 vouchers all
   limits are passed with a margin.
3. **The two scans are dealt with before the invoices, and S1 is measured again on the large book:** a sorted
   register of the vouchers that is kept up to date at every change (so that a page costs its own size), and
   balances per account that are not recalculated from the beginning at every report. If the two calls come
   down towards ten to twenty milliseconds the queue should become as in the smaller book; that is an
   estimate and is to be measured, not assumed.
4. **Heavy commands** (the check, posting a large month) stop all the others for a couple of seconds in a
   large book. That does not need to be solved now, but in the long run it should be possible to run the
   check without holding up the queue.

**What is uncertain in the measurement:**

- One run per scenario, on a shared server. The load generator ran on the same machine as the server (the
  container has four processor cores), so S2 shows the ceiling of the machine as much as that of the server.
- The memory directly after start in SQLite is not reliable: the book host for the smaller book showed 14 MB
  while the larger one was being loaded, which cannot be the whole book (probably swapped-out memory). After
  S1 it showed 123 MB. The table therefore uses the values after load. For the same reason "companies per GB
  directly after start" is an upper bound; in use it is about half.
- The books are synthetic with the vouchers spread evenly over all accounts (section 8).
- The writes in the measurement are new vouchers. Changes, corrections and year-end closing were not measured
  under load.

### 7.2 After the registers (2026-12-10)

The two scans were replaced by registers in the command layer ([design 07](07-command-layer.md), section 9),
and the measurement was made again on the book with 50,000 vouchers. Two things were added to the
measurement first, since the books of section 2 hide what costs per line of an account:

- `gcse-bench generate --bank-share=50` makes a book in which half of the vouchers have a line on one and the
  same account, as a bank account has in real books. With 50,000 vouchers that account has 25,000 lines; in
  the even book no account has more than about 150.
- `gcse-bench queries` opens a book through the command layer and times single calls, without a server.

**Single calls** (optimised build, SQLite, median in milliseconds; before is `future` at `dad0099f88`):

| Call | 10,000 before | 10,000 after | 50,000 before | 50,000 after |
|---|---|---|---|---|
| Voucher list, the latest 50 | 42 | 0.6 | 277 | 0.7 |
| Voucher list, the page after | 41 | 0.6 | 291 | 0.7 |
| Voucher list, in the order of entry | 43 | 0.6 | 268 | 0.8 |
| Voucher list, one month | 32 | 0.7 | 199 | 0.9 |
| Voucher list, not posted | 39 | 0.6 | 238 | 0.9 |
| Voucher list, of one account | 37 | 0.3 | 226 | 0.9 |
| Voucher list, searched by text | 41 | 3.5 | 242 | 114 |
| Trial balance for a year | 38 | 4.2 | 281 | 5.1 |
| Trial balance, posted only | 61 | 4.0 | 396 | 5.3 |
| New voucher, then the list | 66 | 12 | 303 | 12 |
| New voucher, then the trial balance | 67 | 17 | 284 | 16 |

Building the registers takes 0.07 s at 10,000 vouchers and 0.36–0.40 s at 50,000; the book host does it
before it says that it is ready. The memory of the process was the same before and after (118 MB and
531 MB): what the registers take, about 20 MB at 50,000 vouchers, is less than what the scans left behind
them in the heap.

**Through the gateway, S1 on 50,000 vouchers** (`util/se/k1-measure --sizes full`, as in 7.1; 50th / 95th /
99th percentile in milliseconds):

| Storage | | Calls per second | Wait | Queue | Engine |
|---|---|---|---|---|---|
| PostgreSQL | before | 7.9 | 284 / 995 / 1,405 | 200 / 858 / 1,265 | 9 / 275 / 297 |
| | after | 9.5 | 3.5 / 18 / 27 | 0 / 0.2 / 7 | 1.6 / 13 / 24 |
| SQLite | before | 7.6 | 390 / 1,162 / 1,523 | 254 / 1,022 / 1,411 | 14 / 299 / 337 |
| | after | 9.4 | 4.2 / 21 / 31 | 0 / 2.5 / 13 | 2.1 / 16 / 24 |

**The queue wait with 20 users is 0.2 ms (PostgreSQL) and 2.5 ms (SQLite) at the 95th percentile, against the
limit of 100 ms: passes.** Without a pause (S2) the server answered 201 calls a second with PostgreSQL and
165 with SQLite, against 11 before. In S3 the others still wait while the books are checked (2.0–2.3 s) or a
month is posted (1.2–2.3 s): the 99th percentile of the queue there is 1.2–1.4 s, as before. The other
limits are as in 7.1: loading 6.5 s (PostgreSQL) and 8.6 s (SQLite) with the registers built, memory 462 MB
and 536 MB (SQLite still over the 500).

**A book with a bank account does not pass, and the cause is in the engine.** The same measurement on the
book with 25,000 lines on one account (SQLite), with half of the users' new vouchers and of the ledgers they
ask for on that account (`k1-measure --books … --bank-share 50`):

| | Wait | Queue | Engine |
|---|---|---|---|
| All calls, S1 | 10 / 196 / 328 | 0 / **150** / 260 | 2.4 / 174 / 194 |
| New voucher | 144 / 281 / 425 | 0 / 149 / 203 | 24 / **194** / 258 |
| General ledger of an account | 73 / 180 / 258 | 0 / 105 / 256 | 70 / 84 / 99 |

The queue wait is 150 ms against the limit of 100, and a new voucher takes 194 ms in the engine against the
limit of 150 for a write. Single calls on that book (median): a new voucher with a line on the bank account
197 ms, against 9 ms on other accounts; at 5,000 lines on the account (the book with 10,000 vouchers) 31 ms.
The general ledger of the bank account for a year 68 ms, against 0.2 ms for another account.

- **The engine puts all the lines of an account in order again for each line that the account gets**
  (`gnc_account_insert_split()` in `Account.cpp`: `std::sort` of the whole account), and goes through them
  all again to work out the running balances. Neither the command layer nor the registers have any part in
  it. Making the book itself showed the same thing: 52 minutes for the book with a bank account against one
  minute for the even one. A trial in which the new line was put in its place instead of the account being
  sorted (not committed) took a new voucher from 169 to 101 ms: the sort is less than half of it. The rest
  is found in section 7.3.
- **The general ledger of an account** goes through all the lines of the account whatever the period is
  (the command layer; design 07, section 9).

The first of these was looked into and dealt with 2026-12-16, see section 7.3. The same vouchers spread over accounts with fewer lines cost nothing
extra, so what matters is the number of lines on the largest account, not the size of the book: at 5,000
lines a new voucher takes 31 ms, which passes.

**What is uncertain:** one run per scenario, on a shared server, with the load generator on the same machine.
The single calls are 30 repetitions each. The share of 50% on one account is a guess at what a real book
looks like, not a measurement of one.

### 7.3 What an account with many lines costs in the engine (2026-12-16)

Section 7.2 left open why a new voucher with a line on an account with 25,000 lines takes about 200 ms. A
profile of `Company::create_voucher()` (callgrind, the book with 5,000 lines on one account) showed two
causes, of about the same size:

1. **The sort:** `gnc_account_insert_split()` sorts all the lines of the account for each new one, 44% of the
   instructions. Comparing two lines of the same day is dear: it looks up whether the voucher is a closing
   entry, reads the numbers as text and compares them as the language orders letters.
2. **The running balances:** `xaccAccountRecomputeBalance()` works out four running balances anew for every
   line of the account, 51%. Nearly all of that is addition of fractions in 128 bits.

**Nothing in the command layer or the SE module reads the running balances.** What the accounts come to is
worked out from the values of the lines. The engine has a setting that puts them off,
`gnc_account_set_defer_bal_computation()`.

What was done:

- **The balances are put off** for every account of an open company (`gcse-core.cpp`). No change in the
  engine.
- **A new line is put in its place** (`Account.cpp`, about ten lines): if the other lines are in order, which
  is looked at, the new one is moved to its place; if not, they are all sorted as before. The lines lie
  exactly as they would have. The look is needed: a voucher that has been dated to another day leaves the
  lines out of order until the next sort.

**Each by itself and both together**, all in one run (optimised build, SQLite, 50,000 vouchers with 25,000
lines on one account; median of 60 new vouchers with a line on that account, two rounds):

| | New voucher | Instructions (5,000 lines) |
|---|---|---|
| As before | 208, 226 ms | 890 million |
| The balances put off | 159, 148 ms | |
| The line put in its place | 129, 126 ms | |
| Both | 62, 56 ms | 183 million |

On other accounts a new voucher took 12–15 ms throughout. Most of what remains on the large account is the
look at whether the lines are in order.

**Through the gateway** (as the last table of 7.2: SQLite, half of the new vouchers and ledgers on the large
account; S1, 50th / 95th / 99th percentile in milliseconds):

| | Before | After | Limit (95th) |
|---|---|---|---|
| Queue wait, all calls | 0 / 150 / 260 | 0.1 / **26** / 56 | 100: passes |
| New voucher, engine | 24 / 194 / 258 | 21 / **70** / 84 | 150: passes |
| General ledger of an account, engine | 70 / 84 / 99 | 76 / 106 / 113 | 500: passes |

Without a pause (S2) the server answered 69 calls a second on this book. The general ledger of the large
account is as before; that is in the command layer and is not changed here.

**Making a whole book** with 25,000 lines on one account in memory took 52 minutes before and 9 minutes
after. It still grows with the square of the number of lines. If the accounts are held in an edit while the
book is filled (`xaccAccountBeginEdit()` on each, and commit at the end), the engine sorts each account once:
**9 seconds**. That was an experiment in `gcse-bench` and is not in the code; it is how an import of a whole
book should be written (SIE, step 9).

**Ruled out:**

- Holding the accounts in an edit all the time, which would need no change in the engine: what the engine
  itself changes on an account would then not be stored until the edit ends.
- Trusting the engine's mark for lines that are out of order instead of looking: every saved line sets it,
  also when nothing is out of order, so it says nothing.

**What is uncertain:** the server was more loaded than in 7.2 (loading the same book took 11 s against 8 s),
so times from the two sections are not to be compared with each other; the table of the four variants is from
one run.

### 7.4 An account that knows whether its lines are in order (2026-12-23)

Section 7.3 left the look through the account's lines, to see that they are in order before a new one is put in
its place. With invoices it became what the commands cost (design 16 section 17): a company with 20,000
invoices has 34,000 lines on 1510, 30,000 on 1930 and 18,000 on the accounts for sales and VAT, an invoice
enters lines on three of them and a payment on two, and a sample of the engine thread showed five sixths of its
time in that look. A comparison of two lines of the same day takes about 2.5 microseconds here.

**What was done:** the account keeps a mark of its own for "a line may have moved" (`splits_unordered` in
`AccountP.hpp`), and looks through its lines only when the mark is set.

- The mark is set when a transaction that already has lines on the account is committed with another date,
  number, description or closing mark, or with a changed line; when an edit is rolled back, since the lines may
  have been sorted by what it said meanwhile; when the amount of a new line is rounded after it was put in its
  place; and when lines are added while the account itself is edited, as when a book is loaded.
- It is not set when a new line is put in its place. That is the difference from the engine's own mark
  (`sort_dirty`), which every saved line sets and which was ruled out in 7.3 for that reason.
- With the mark set, the account does what it did before: it looks, and sorts if the lines are out of order.
  So nothing takes longer than before, and the lines lie exactly as they would have.
- Three files of the engine tell the account (`docs/deviations-from-upstream.md`). `test-gnc-se` changes,
  deletes, moves and rolls back at random and looks at the order after every new line; with either of the
  two calls in `Transaction.cpp` taken away it fails.

**Measured** with `util/se/invoice-measure` as in design 16 section 17 (optimised build, through the gateway,
about 50,000 vouchers of which 20,000 are invoices; one user alone, medians, and twenty users at work):

| | Before (SQLite) | After (SQLite) | After (PostgreSQL) | Limit |
|---|---|---|---|---|
| Issue an invoice, the engine | 214 ms | 50 ms | 52 ms | 150 ms |
| A payment, the engine | 163 ms | 25 ms | 23 ms | 150 ms |
| An invoice from a supplier, the engine | 45 ms | 30 ms | 37 ms | 150 ms |
| The same commands among twenty users, the engine, 95th percentile | 221 and 200 ms | 80 and 37 ms | 76 and 38 ms | 150 ms |
| Queue wait with twenty users, 95th percentile | 135 ms | 57 ms | 36 ms | 100 ms |
| Filling the company through the API | 80 min | 34 min | 31 min | |
| Memory of the book host after the twenty users | 579 MB | 579 MB | 515 MB | 750 MB (500 MB until 2026-12-24) |

Before, PostgreSQL was not measured to the end: the run was cut off by a restart of the server.

- **All the limits for time are met.** What is read is as before, as is the memory, which was over the limit
  of 500 MB that held then with both ways of storing (it was 536 MB with SQLite and 462 MB with PostgreSQL
  without invoices, 7.1). The limit has since been raised to 750 MB (section 7), which it is within.
- Most of what issuing an invoice takes now is its PDF, which is made outside the engine thread. A sample of
  the engine thread while the company was filled in PostgreSQL showed it waiting for the database in seven
  samples of eight.
- **What remains:** a voucher that is changed so that its lines move (another date, most often) makes the
  next new line on each of its accounts look through the lines, and sort them if needed, once. The reports of
  what is owed take a tenth to a fifth of a second and are in the command layer.

## 8. Known limitations of the measurement

- One run per size, on a shared server. No confidence intervals. Two runs of the same measurement have
  differed by up to 30% on single rows (loading 1.4 and 1.8 s for the same book).
- The chart of accounts is flat and the vouchers are randomised evenly over all accounts. In real books most
  of the lines are on a few accounts (bank, VAT, accounts receivable), and the engine recalculates the
  balances of an account when it gets a new line. The write times for a real book may therefore be higher
  than here. That was measured 2026-12-10 with a book in which half of the vouchers have a line on one
  account, and they are (section 7.2).
- Building the book without locks took 85 s for 50,000 vouchers, that is 1.7 ms per voucher in memory. Why so
  much has not been investigated.
- No invoices, customers or supporting documents in the book.
- Everything on one machine: the network delay to a database server on another machine is not included.
- The measurement program changes the book it measures (adds vouchers and locks them).
