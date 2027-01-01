# GnuCash SE – roadmap

State as of 2026-12-09. Background: [`swedish-requirements.md`](swedish-requirements.md) (the legal
requirements with sources), the designs in [`design/`](design/) (what is built) and
[`deviations-from-upstream.md`](deviations-from-upstream.md) (the hooks in upstream's code). The plan below
was approved by Isak 2026-11-27 and replaces the earlier order of steps.

## Why a fork

Bokföringslagen (BFL, the Swedish Bookkeeping Act) requires controls that GnuCash lacks:

| Requirement | Source | GnuCash today (`future`, 2026-11-25) |
|---|---|---|
| What is posted is to be durable; as long as the entries can be changed nothing is posted | BFNAR 2.1 with commentary (BFNAR: general advice from the Swedish Accounting Standards Board, BFN) | The write protection is rolling ("today minus N days") and is only checked in the interface |
| Correction only through a separate correction entry with a voucher of its own, and it is to be visible on the corrected entry | BFL ch. 5 §§ 5 and 9, BFNAR 2.17–2.18, 5.15–5.16 | Free editing; `xaccTransReverse` links only from the original to the correction |
| An unbroken voucher series that the system can check | BFNAR 5.9–5.10, 9.6 | The number field is free text; no series, no check |
| Processing history with entry date and system changes | BFL ch. 5 § 11, BFNAR 9.16 | The entry date exists; the transaction log (`*.log`) is no history in the sense of the law |
| Fiscal year per book | BFL ch. 3 | Missing (upstream's bug 493789) |

Upstream has declined locks and numbering: "I don't think that lock date and transaction numbering are feasible
with GnuCash's overall design. We've always advised businesses that require that level of built-in controls
that GnuCash isn't suitable for them." (John Ralls, gnucash-devel 2026-11-26). They are therefore built here, in
an independent project that only uses GnuCash as a starting point and a source of ongoing changes.

## Built so far

The basic functions in the engine (`libgnucash/se`), built 2026-11-26–27. The numbers are those of the designs.

| Design | Content | Legal requirement |
|---|---|---|
| [01](design/01-locks-and-numbering.md) | Period locking with one lock date per book that can only be moved forwards. Voucher series, one per fiscal year by default. Numbers are assigned at locking in the order of entry. A block against changing and deleting locked transactions. A check that the series is unbroken. Detection of changes made outside SE | BFNAR 2.1, 5.9–5.10 |
| [02](design/02-corrections.md) | Correction voucher from a locked entry, with a reference in both directions and who and when | BFL ch. 5 §§ 5 and 9, BFNAR 2.17–2.18, 5.15–5.16 |
| [03](design/03-processing-history.md) | A log of lockings, corrections and system changes that goes with the book, and a listing of every posted entry with the time of entry and the time of posting | BFL ch. 5 § 11, BFNAR 9.16 |
| [04](design/04-fiscal-years.md) | Fiscal years per book, also non-calendar, shortened and extended ones; series per year; closing the fiscal year | BFL ch. 3 |

The functions were reached through a plug-in in GnuCash's GTK program. It was removed 2026-11-27 (step 0 below),
so until the web client handles the core (step 5) they exist only as an API in the engine, with tests.

Not built, of the legal requirements in the background material: system documentation (BFNAR 9.2), step 17
below.

## 1. The goal

GnuCash SE becomes a server program with a web client. The same program is run as a server service for several
simultaneous users or locally on one computer. All work, both bookkeeping and administration, goes through an
API. GnuCash's C++ engine with the SE module is the core; the GTK interface is no longer used.

## 2. Decisions (Isak 2026-11-27)

| Question | Decision |
|---|---|
| Interface | GTK is dropped entirely. The web client is the only interface, for bookkeeping and for administration |
| The GTK program | Taken out of the build at once. The files in `gnucash/` are left untouched so that the sync with upstream gives no conflicts |
| The engine | libgnucash + the SE module are kept now. The API must not leak the engine's peculiarities. Checkpoint K1 (section 6) decides whether the engine is replaced behind the API |
| Operating model | Self-hosted operations with several companies, shared users and authorisation per company. It is to be possible to set up the same program as SaaS: separate organisations, self-registration, quotas |
| Local mode | The same server program, listens only on the own computer, opens the web client in the browser. A program window of its own (Tauri) and installation packages later |
| Licence | New parts (server, CLI, web client) AGPL-3.0-or-later. The GnuCash code and `libgnucash/se` remain GPL-2.0-or-later. Only FOSS in dependencies, services, typefaces, icons and sounds |
| Server technology | C++ with Boost.Beast, Asio and JSON (Boost is already required by the engine) |
| Web client | Svelte/SvelteKit with TypeScript, built to static files that the server delivers |
| Authorisation | Four fixed roles per company (administrator, accountant, clerk, reader), built internally on individual permissions so that roles of one's own can come later |
| Sign-in | Local accounts, API keys, built-in OIDC and in addition trusted headers from an auth proxy |
| SE data | May be moved from the book's KVP to tables of its own in the company's database if the measurement in step 1 requires it. The latest checksum of the chain stays in KVP |
| Account codes | VAT box and reporting code per account are stored under `se/` keys of our own now. Does not wait for the upstream track |
| Currency | Multi-currency from the first version |
| PDF | Created on the server from the first version, with Typst as a separate process. Sending invoices by e-mail is included |
| Number formats | Variables in braces (`F-{nr:3}`), with more variables than in the first sketch (section 8) |
| Bank import | A step of its own after the first version. Isak describes what is good and bad in iOrdning's solution when the design is written |
| Bolagsverket (the Swedish Companies Registration Office) | The bridge (agreement, certificate) is a separate project. SE mirrors Bolagsverket's API v2.1 against a configurable address |
| The first version | The core plus supporting documents, VAT, SIE import and customer and supplier invoices (section 5) |
| SIE | Built here through the API. Import is included in the first version (step 9); export is the first step after it (step 12) |

Further choices (may be changed):
- The server is built and tested for Linux first. macOS and Windows go on building the engine in CI and get the
  server in the step for local mode.
- Upstream's CI workflows are kept with a changed default value, and everything new is tested in a workflow of
  its own.
- The company's book is stored with GnuCash's SQL backend: PostgreSQL on a server, SQLite locally. XML becomes
  import and export only. Ordinary GnuCash can thereby still open a book for inspection.
- The reports (general ledger, balance, result, list of vouchers, VAT) are built new. GnuCash's Guile reports
  are not used, since they disappear from the build with GTK.
- Scheduled transactions, budget and securities are not part of the plan.

Decisions from 2026-11-26 that are changed (section 11): "all SE data in KVP" (see above) and "no network code
towards authorities" (still holds for Skatteverket, the Swedish Tax Agency; for Bolagsverket the client is
built against the bridge in step 21). The way of working stands: one step at a time on a branch of its own,
design first, green CI, ask Isak before merge, push on request.

## 3. What the investigation showed

**Upstream 6.0:** freeze 2027-02-07, release 2027-03-28. It will be a modernisation of the toolchain (C++23,
CMake 4, new minimum versions), still GTK3. Nothing changes in the SQL backend, the session layer,
`Transaction.cpp` or KVP, and upstream has no plans for a multi-user mode or an API. So the plan does not
collide with 6.0. In motion right now: `Split.cpp`, `Scrub.cpp`, `qofid`, `guid`, `gnc-uri` and occasional
files that are being converted from C to C++.

**The engine:**
- The whole book is in memory. The engine is not thread-safe and has a great deal of process-global state, so
  it will be one process per open company.
- The SQL backend writes one object at a time. A command that touches several objects (the booking of an
  invoice) is therefore not atomic in the database today.
- The book's KVP rows are all rewritten at every change to the book, and every nested KVP frame costs the SQL
  backend a query of its own. That gave 1–2 s per change to the book in step 1. Since step 2 SE stores flat
  keys and has the processing history in tables of its own: a change to the book takes 10–22 ms.
- Load time and memory grow with the book. After step 2, in an optimised build from PostgreSQL: 1.8 s and
  108 MB for 10,000 vouchers, 7.9 s and 456 MB for 50,000. A new voucher takes 10–12 ms, a locking 3 ms per
  voucher, the report reads under 0.1 s ([design 05](design/05-server-architecture.md), section 2.6).
- The SQL backend did not free the results of its SELECT queries. Fixed in step 2 (it is in ordinary GnuCash
  too).
- Without GTK, 91 of the earlier 141 tests remain (all green 2026-11-27, see
  [`build-environment.md`](build-environment.md)). The 50 that disappeared are reports (31), import (13) and
  GTK (6).
- Guile is still required by the build but is not linked into the server.
- Logic that exists only in the GTK layer and has to be rebuilt in the server: the balance check and the
  exchange rate at entry, default values on invoice lines, the selection in the payment dialogue, the closing
  transfer.

**External:**
- Bolagsverket's API is v2.1 (create a submission token, check, submit). It requires an agreement with a legal
  person, an organisation certificate and allowlisted IP addresses. The signing is done with BankID at
  Bolagsverket. Format: iXBRL, K2 taxonomy 2024-09-12.
- iOrdning: CSV bank statements, matching against vouchers on date and amount, "Skapa verifikation" (create a
  voucher) and suggestions based on earlier entries. No particular "new bank import" could be substantiated.
- Existing web projects around GnuCash write directly in the database and go past the engine. They cannot be
  reused, since they would also go past SE's locks.

Verified since the plan was written: the build without GTK is green in CI on Linux, macOS and Windows, and
libdbi works against PostgreSQL 18 (but the engine cannot itself create the database, see design 05). Not
investigated: whether the name "GnuCash" can be used for a program without GnuCash's interface.

## 4. Architecture

```
web client (SvelteKit)      CLI (gcse)      other programs
          \                     |                /
           +------ HTTPS: REST + JSON, SSE -----+
                            |
        gateway: sign-in, authorisation, company register, quotas
                            |  the same HTTP + JSON over a Unix socket
        book host per company: command layer -> engine + SE guard
                            |
        the company's database (PostgreSQL or SQLite) + files of supporting documents
```

- **Book host:** one process per open company with the book in memory and a single engine thread that takes
  commands in a queue. It serves the whole API for its company. Local mode is a lone book host on 127.0.0.1.
- **Gateway:** an authenticating intermediary that starts and stops book hosts, holds a lock of its own per
  company and passes on who the user is and which role the user has. The book host checks the role against
  every command.
- **Command layer** (`se/core`): typed commands and queries with data formats of their own (voucher, account,
  invoice). Every command is run in a database transaction. If a command goes wrong halfway the database is
  rolled back and the book host is restarted, since the memory cannot be rolled back. Unbalanced vouchers are
  refused.
- **Concurrency:** the engine thread serialises all writes. The client sends along the version it started from
  (ETag) and gets a clear conflict reply if someone else got there first. Changes are streamed to the clients
  with SSE.
- **Who:** the signature in SE is the signed-in user, and all history events get an actor.
- **Control database:** organisations, users, sessions, API keys, roles and the company register. SQLite
  first, PostgreSQL in the SaaS step. The concept of an organisation is in the data model from the start.
- **Supporting documents** are accounting information and are stored with the company: files addressed by
  SHA-256, a link on the voucher.
- **API:** `se/api/openapi.yaml` (OpenAPI 3.1) is the source. The web client's types are generated from it,
  and every reply is checked against it in the tests.
- **TLS** is handled by a reverse proxy (Caddy or nginx) in front of the gateway.
- **Local mode:** a random port, a check of Host and Origin and a one-time code at start, so that other web
  pages cannot call the local server.

**The tree:** everything new in one top-level directory `se/` (`core/`, `server/`, `cli/`, `web/`, `api/`,
`test/`) with AGPL-3.0-or-later, SPDX headers and `LICENSES/`. One single hook in the top-level
`CMakeLists.txt`. `libgnucash/se` stays in the engine.

## 5. The steps

Size: S, M, L, XL. Every step begins with a design in `docs/design/`.

| # | Step | Delivers | Size | Greatest risk |
|---|---|---|---|---|
| **0** (built 2026-11-27) | Reorganisation | GTK out of the build through a default value of our own. The hooks in GTK files are reverted; `gnc-plugin-se.*` and `util/se/gui-test` are removed. `distcheck` is replaced by `check` in CI, a workflow of our own `se-ci.yml`, a check that `gnucash/` is identical to upstream. The directory `se/` with licence files. A new baseline (91 tests). The roadmap and the list of deviations are rewritten | S–M | The build without GTK is untried on Windows and macOS |
| **1** (measured 2026-11-27, [design 05](design/05-server-architecture.md)) | Measurement and architecture (K0) | PostgreSQL in the build environment, book generator, measurements (load time, memory, time per change to the book, libdbi against PostgreSQL). `docs/design/05-server-architecture.md` with the limits for K1 | M | libdbi against PostgreSQL |
| **2** (built 2026-11-27, [design 06](design/06-engine-for-server.md)) | The engine for server | Command transaction in the SQL backend, actor per command, sequence number per entry (`se-seq`), fixed settings and language per book host. The history to tables of its own if K0 requires it | M | The last new hooks in the engine. Should be finished before upstream's freeze |
| **3** (built 2026-11-27, [design 07](design/07-command-layer.md)) | Command layer v1 | Chart of accounts, voucher with multi-currency, lock, correction, fiscal years with the closing transfer, history, queries for the reports | L | That the engine's peculiarities leak out into the API |
| **4** (built 2026-12-03, [design 08](design/08-book-host-and-api.md)) | Book host, API v1 and CLI | HTTP server, OpenAPI, ETag, contract tests, `gcse` | L | Hand-written HTTP code |
| **5** (built 2026-12-07, [design 09](design/09-web-client.md) and [design 10](design/10-reports-and-closing.md)) | Web client | 5a: design system, sign-in, chart of accounts, keyboard-driven entry of vouchers. 5b: reports, lock, correction, history, fiscal years, settings | XL | The scope |
| **6** (built 2026-12-09, [design 11](design/11-gateway.md); operations in [`operations.md`](operations.md)) | Gateway | Control database, local accounts, sessions, API keys, roles, company register, start and stop of book hosts | L | Security code |
| K1 (measured and decided 2026-12-09, [design 05](design/05-server-architecture.md) section 7.1) | Checkpoint for the engine | The engine is kept. Before step 7: the list of vouchers and the trial balance in the command layer are made independent of the size of the book, and the queue wait is measured again at 50,000 vouchers. Done 2026-12-10 (design 05 section 7.2): the queue wait is 0.2–2.5 ms against the limit of 100. A book with 25,000 lines on one account did not pass (150 ms), because the engine went through all the lines of an account for each new one; dealt with 2026-12-16 (section 7.3): 26 ms | S | – |
| **7** (built 2026-12-16, [design 12](design/12-supporting-documents.md); backup in [`operations.md`](operations.md)) | Supporting documents | Upload up to 25 MB a file, storage by SHA-256, links to vouchers, an inbox, the document beside the voucher. On a posted voucher a document can be added and struck out, never removed | M | – |
| **8** (built 2026-12-17, [design 13](design/13-vat.md)) | VAT | VAT box and reporting code per account, VAT report per period, reporting of a period with the transfer to the settlement account, correcting returns, eSKD file. The file is yet to be tried in Skatteverket's e-service | M | That the file is not accepted as it is |
| **9** (built 2026-12-17, [design 14](design/14-sie-import.md); moving a company in [`operations.md`](operations.md)) | SIE import | Reads SIE types 1–4 of edition 4C. A company's books from another program: chart of accounts, fiscal years, opening balances and posted vouchers with the numbers that they had; gaps are known and recorded. Vouchers from another system: preliminary. Reporting codes and objects come along. The file is checked first, and all or nothing is imported. Step 9b (built 2026-12-22, section 10 of the design), after a real file had been read through: whether the balances agree is said first, vouchers without rows are kept as voided, accounts that are not used are hidden, several years are imported one after the other, and a company that was only a try can be taken away. Yet to be tried with recent exports from the programs that are most used | M–L | That a file is not as the specification says |
| **10** (built 2026-12-18, [design 15](design/15-pdf-and-mail.md); Typst and e-mail in [`operations.md`](operations.md)) | PDF and e-mail | Every report as a PDF made by Typst in the book host (PDF/A-2a and PDF/UA-1), with a limit of lines. Each company sends from its own mail account (STARTTLS or TLS, never to a private network unless allowed), reports and test messages, and the server's account sends invitations. A log of what was sent with the SHA-256 of each attachment. Not tried with a real mail service | M | Two places to maintain the look in |
| **11** (built 2026-12-23, [design 16](design/16-invoices.md)) | Invoices | Customers, suppliers and articles with numbers in a format of one's own. Customer invoices with every way of charging VAT, currencies, credit notes, a PDF with payment reference and QR code, sending, payments, reminders with interest and a fee. Supplier invoices from the inbox. Lists of what is owed that agree with the books. ROT and RUT with the file for Skatteverket. The invoice method and the cash method. The records are the project's own (`se_records`), sealed in the history, and not the engine's invoices. Yet to be tried: the file in Skatteverket's e-service | XL | That a case in the VAT law has been read wrongly |
| | **The first usable version** | | | |
| **12** (built 2026-12-31, [design 20](design/20-sie-export.md)) | SIE export | The books of a fiscal year as a SIE file of type 4E or 1–3 according to edition 4C, with all mandatory records, in codepage 437 with a checksum: the chart with account types and reporting codes, the balances of the year and of the year before, balances by month and by object, and the posted vouchers with their series, numbers and the day they were entered. Preliminary vouchers only when they are asked for. In the API (two operations), in `gcse sie export` and on a page of the web client. A file that is written is read in again by the import as the same books. Tried with sietest.sie.se: the files pass without their checksum records, and with them the service answers with an internal error | M | |
| **13** (built 2027-01-01, [design 21](design/21-real-time.md)) | Real time | What is shown follows what others do: lists, balances and the overview read again what a change touched, without the page being loaded again, and a mark says whether the connection is up. A change says who made it and from which window, so that one's own window does not read again what it just wrote. Presence: who else has the company open, and who has the same voucher, invoice or setting open to change it; it is kept in the memory of the book host and is nowhere in the books. A collision is said when it happens, with who and what, and at a save that is refused one's own version is shown beside the other and one chooses. `gcse events` shows the stream. Not built: editing the same voucher together, chat, notifications outside the web client | M | |
| **14** (built 2027-01-01, [design 22](design/22-sign-in.md); sections 12–14 of [`operations.md`](operations.md)) | Sign-in | A second factor for accounts with a password: one-time codes from an authenticator app (TOTP) with recovery codes, which an organisation can require and an administrator can reset. Sign-in services (OpenID Connect) that the organisation's administrator adds: authorisation code with PKCE, and an ID token whose signature, algorithm, issuer, audience, time and nonce are checked here. A user has to be there already unless the service is set to make new ones, without roles. Trusted headers from a sign-in proxy, taken only from addresses that are named; behind such a proxy the lock against guessing counts addresses too, and the log has them. `gcse login https://server` shows a code that is approved in the web client, and `gcse` speaks TLS. Tried against a sign-in service and a proxy of the tests' own, not against real ones. Not built: passkeys, SAML, LDAP, SCIM, roles out of a service's groups | M | Security code of our own |
| **15** (built 2027-01-01 for Linux, [design 23](design/23-local-mode-and-packages.md); sections 15–17 of [`operations.md`](operations.md)) | Local mode and packaging | Book hosts on demand: a company's books are read in when somebody asks for them and put away when nobody has for a while, as a setting. Local mode: `gcse-desktop` starts the gateway on the user's own computer and opens the browser without a sign-in; the start page lists the companies on the computer, each company opens in a window of its own with nothing inside it that switches to another, and the program ends when the last window has been closed for a while. A company as one backup file, read in again on the same computer, another one or a server. A `deb` package for Ubuntu 26.04 under `/opt/gnucash-se` with the web client, Typst, a menu entry and a systemd unit that is not enabled; it is built in CI, tried by being installed in a clean container, and published nowhere. Yet to come, in a round of their own: Windows, macOS and Flatpak; after that a window of the program's own (Tauri). The package is not signed | M–L | Windows and macOS |
| **16** (built 2027-01-01, [design 24](design/24-organisations-and-operation.md); sections 18–23 of [`operations.md`](operations.md)) | SaaS | Several organisations on one server, each with its own companies, users, log, sign-in services and mail, and nothing of one reached from another. A user of one organisation can be a guest in another after saying yes. The server's owner adds and suspends organisations, sets their quotas and sees what they use, and sees no books. Quotas for companies, users, storage and mail in an hour. Registration that is closed (the default), after approval, or open, always with a confirmed e-mail address. PostgreSQL for the control database beside SQLite, with a command that moves one to the other. `gcse-gateway backup` and `restore` of the whole server or of one company while the server runs, a database role for each company, and a container image with an example with PostgreSQL and Caddy. The image is published nowhere, and the example with the three together is tried in CI only. Not built: payment, several servers that share the companies | L | The number of open companies per server |
| **17** (built 2027-01-01, [design 25](design/25-system-documentation.md)) | System documentation | The system documentation that BFL ch. 5 § 11 and BFNAR 2013:2 chapter 9 ask for, written by the program for each company from what is in its books: the chart of accounts with earlier names and editions, how the accounts are used and summed (report layout, VAT boxes, reporting codes, the roles of accounts), the series and how an entry is followed from voucher to report and back, the rules by which the program makes entries by itself, the archive plan, and how the records are taken out in a form that can be read. Four notes are the company's own: who keeps the books, where backups and paper are, other systems, and anything else. A version is kept, sealed and with an entry in the history, when something is posted for the first time and at the end of a fiscal year in which the documentation changed, and whenever somebody asks; earlier versions are read as they were. On a page of the web client, as a PDF and in `gcse documentation` | S–M | |
| **18** (built 2026-12-27, [design 17](design/17-bank-import.md)) | Bank import | Statements from the internet bank as CSV, pasted rows, Excel or ISO 20022 (camt.052, camt.053, camt.054): the layouts of four banks are data, and the columns of any other file are pointed out once. A check before anything is read in, overlapping statements, and the file kept as a supporting document. Lines are held against vouchers that are there, payments of invoices (several in one payment) and transfers between the company's own accounts, and are suggested to be what lines like them were entered as before, with the same shares of the new amount. Nothing is entered without being accepted. Striking out with a reason, taking back, and a reconciliation with a PDF. Not built: OFX, which no Swedish bank gives, and rules of the company's own, which the history and the voucher templates stand in for. Yet to be tried: a file from each of the four banks | L | That a bank's file is not as it was described |
| **19** (built 2026-12-27, [design 18](design/18-sru.md)) | SRU | The balance sheet and the income statement of the income tax return: INK2R for a limited company and the same part of NE for a sole trader. What the company is (limited company or sole trader) is a setting. The fields of the form for a period of taxation and the table from account numbers to fields are data; a company gets its reporting codes with its chart, or as suggestions to accept. The rows of a fiscal year in whole kronor with the accounts behind each field, checks that stop or remark, a PDF, and the two files (`INFO.SRU`, `BLANKETTER.SRU`), which are kept as they were made with an entry in the processing history. Not built: the main form INK2, the tax adjustments INK2S, NE from R12 on, the calculation of tax. Yet to be tried: uploading a file at Skatteverket, and whether a limited company can send INK2R by itself | L | That Skatteverket does not take INK2R without INK2 and INK2S |
| **20** (built 2026-12-27, [design 19](design/19-chart-editions.md)) | Change of BAS edition (BAS: the standard Swedish chart of accounts) | The chart of accounts is updated to another edition from the first day of a fiscal year. The company's accounts are held against the new chart by number, and the plan is shown first: new accounts, other names (the chart's or the company's own, account by account), other headings and types, accounts that are gone (unused ones are hidden, used ones are kept and marked, with a replacement that is suggested and has to be confirmed), the company's own accounts, and what points at accounts that are gone. A balance on a replaced account is moved by a voucher on the day of the change. An account remembers the names it had, and reports, vouchers and PDFs show the name of their day; the report layout, the roles of accounts (which numbers are the VAT settlement account, the result of the year and so on) and the VAT rules go by the edition in force on the day, and the invoicing rules by the edition in force today. Built and tried with BAS 2019 to BAS 2026. Not built: undoing a change, a change in the middle of a fiscal year, joining two accounts that both have vouchers. The upstream track has only the generator of templates; the change of edition is built here | L | BAS 2027 was not published when the step was built |
| 21 | Annual report | iXBRL for K2, a client that mirrors Bolagsverket's API v2.1 with a configurable address, API key or client certificate, tested against a mock of our own | L–XL | The taxonomy |

Dependencies: 0 → 1 → 2 → 3 → 4, after that 5 and 6 in parallel, in order as needed. 7, 8, 9 and 11 require 5
and 6; 9 also requires 8 (the SRU codes), and 11 requires 10 and K1.

**Sync with upstream:** directly after step 0, the week after the freeze 2027-02-07 and at 6.0 (2027-03-28). A
GTK build is run only on the sync branches, as a check that upstream's code still builds with us.

## 6. Checkpoint K1: keep or replace the engine

Comes after step 6 and before the invoices, which are the part most tied to the engine. Measured with the same
scripts as in step 1, on books with 10,000 and 50,000 vouchers, and with simultaneous users through the
gateway. The limits are in [design 05](design/05-server-architecture.md) section 7, where what has already
been measured is also found; the measurement through the gateway is described in
[design 11](design/11-gateway.md) section 12.

| Measure | Limit |
|---|---|
| Memory per open company | at most 200 MB at 10,000 vouchers and 750 MB at 50,000 (Isak 2026-11-27; raised from 500 MB on 2026-12-24) |
| The web client's start against a book host that is running, from sign-in to the first view | at most 3 s, whatever the size of the book (Isak 2026-11-27) |
| Server start: loading of a company with 50,000 vouchers | at most 30 s (Isak 2026-11-27) |
| Write command, 95th percentile | at most 150 ms (proposed) |
| Report, 95th percentile | at most 500 ms (proposed) |
| Queue wait with 20 simultaneous users, 95th percentile | at most 100 ms (proposed) |
| Open companies per GB of memory | measured |
| Number of hooks in upstream code and time per sync | measured |

"Cold start from PostgreSQL" is no longer a measure of its own: the book hosts are started with the server and
kept running.

If two or more limits fail, the engine is replaced behind the API.

**Measured 2026-12-09** (design 05 section 7.1). At 10,000 vouchers all limits are met. At 50,000 the queue
wait with 20 users is not met (858 ms against 100 ms), and the memory ends up just above the limit with SQLite
(536 MB; 462 MB with PostgreSQL). What fails the queue wait is two scans in the command layer (the list of
vouchers and the trial balance), not the engine. The proposal is to keep the engine, fix the two scans before
the invoices and measure again.

**Decided (Isak 2026-12-09):** the engine is kept. The limit for the queue wait is judged against the scenario
where the users pause between the calls (S1). The two scans are fixed as the next piece of work, and the
measurement is then made again on the large book.

## 7. New tools and dependencies

| Step | Dependency | Licence | For what |
|---|---|---|---|
| 1 | libdbd-pgsql, libpq, PostgreSQL | LGPL, PostgreSQL | The company's database on a server |
| 4 | Boost.Beast, Asio, JSON (already there) | BSL-1.0 | HTTP, SSE, JSON |
| 5 | Svelte, SvelteKit, Vite, Vitest, openapi-typescript | MIT | Web client and tests |
| 5 | TypeScript, Playwright | Apache-2.0 | Types, tests in a browser (only at build and test) |
| 5 | Inter, Lucide | OFL-1.1, ISC | Typeface and icons |
| 6 | libsodium, SQLite | ISC, public domain | Passwords (argon2id), random numbers; control database |
| 10 | Typst, libcurl | Apache-2.0, curl | PDF; e-mail (SMTP) |
| 11 | Nayuki's QR Code generator (copied into `se/third-party`), names of countries from the CLDR | MIT, Unicode-3.0 | The code to pay an invoice with; addresses abroad |
| 14 | OpenSSL | Apache-2.0 | One-time codes (HMAC-SHA-1), the signatures of ID tokens, TLS in `gcse`. The ID tokens are read and checked by code of our own; jwt-cpp was not taken in |
| 15 | Tauri (later) | MIT/Apache-2.0 | A program window of its own |
| Operations | Caddy or nginx | Apache-2.0, BSD | TLS in front of the server |

Apache-2.0 libraries go well together with AGPL-3.0. The build image needs to be rebuilt in steps 1, 6, 10 and
14; nothing requires system packages on the host (node 24, npm 11, podman and psql 18 are already there).

## 8. Details

**Number formats (counters), built in step 11:**
- Syntax with variables in braces. The selection is settled in the design from what the engine has, at least:
  sequence number with optional width (`{nr}`, `{nr:3}`), year, short year, month, day, week, quarter, the
  company's date format (`{datum}`), fiscal year, document type, customer or supplier number.
- Every field gets an explanation with all variables, a preview of the next number and a pre-filled default
  value.
- The sequence number continues without restarting (unbroken series). The number is taken in the same database
  transaction as the invoice, so that a crash does not give a gap.
- Translated to the engine's printf format in the command layer; no hook in the engine.

**Bank import, step 18:** an inbox in the web client where bank statement lines are matched against vouchers
and unmatched lines are entered in the books with suggestions. Known shortcomings of iOrdning to avoid: the
heading is copied word for word from the earlier voucher, and there are no suggestions when the amount varies.

**Modern look:** a design system with shared design tokens, light and dark mode, Swedish and English,
WCAG 2.2 AA, the keyboard first (command palette, entry without a mouse).

## 9. Tests

| Layer | Method |
|---|---|
| Engine and SE | Existing tests (91 without GTK), `test-gnc-se` |
| Command layer | gtest against the engine with SQLite in a temporary file, a subset against PostgreSQL in CI. Fault injection: abort in the middle of a command, reload, the book is to be unchanged |
| API | Contract tests against `openapi.yaml` with a real book host |
| Web client | Vitest for logic, Playwright against a real book host with a test book |
| SIE | The SIE group's example files in, comparison of balances and vouchers; export is checked with sietest.sie.se |
| The whole chain | Enter, lock, correct, take out a report; after that `gnc_se_verify()` and a check that the book can be opened for inspection |
| Performance | Book generator and measurement scripts from step 1, the same at K1 |

## 10. Risks

- There is no usable SE program from step 0 until the web client handles the core (step 5).
- Hand-written HTTP and sign-in code in C++ requires security review, OIDC in particular.
- Multi-currency, PDF and e-mail in the first version make it clearly larger.
- libdbi is in practice unmaintained; the behaviour against PostgreSQL is tried in step 1.
- A heavy report blocks entry in the same company, since everything goes through one engine thread. Measured.

## 11. Decisions from 2026-11-26 that stand

| Question | Decision |
|---|---|
| Base branch | `future` (the coming 6.0) |
| Relation to upstream | Independent project. Upstream is the starting point and the source of changes through sync; the fork sends nothing back |
| Book format | An SE book is used in SE. Ordinary GnuCash is to be able to open it for inspection, not for work. No feature flag. Changes outside SE are detected and reported as errors. Changed 2026-11-27: history and the like may be moved out of KVP if the measurement in step 1 requires it, and are then not visible in ordinary GnuCash |
| Locks and numbering | Period locking (no "Bokför direkt", posting directly); one series per fiscal year by default |
| Authorities | SE writes files (SIE, eSKD XML, SRU) that are uploaded in the authority's e-service. No network code towards Skatteverket. Changed 2026-11-27 for Bolagsverket: step 21 |
| AI marking | The trailer `Assisted-by: Claude Code` in commits. No requirement of `Signed-off-by` |
| BAS data | Changed 2026-12-06: the BAS chart of accounts is used. Using the chart of accounts is permitted; it is BAS's own delivery in JSON format that is under licence, and it is not used. The chart templates for BAS 2026 (the whole one, limited company K2, sole trader) are the default choices when a company is set up, and the report layouts for BAS are data that belong to the chart of accounts (step 5b, design 10) |

## 12. Demarcation from the upstream work

Isak also contributes to `Gnucash/gnucash` in a separate track (a clone of its own, a plan of its own). What
goes into the engine upstream comes here through the sync. What upstream builds in the GTK program
(`gnucash/`) comes along in the tree but is not built here.

| Area | The upstream track | The fork |
|---|---|---|
| Locks, numbering, correction, processing history, fiscal years | Rejected by upstream 2026-11-26, or no work, respectively | Built here |
| Fixes to the sv_SE templates and the template loader, BAS 2026 chart templates | The fixes are merged in upstream's `stable`; the BAS 2026 templates have not been sent yet | Picked in advance 2026-12-06 ([deviations](deviations-from-upstream.md), "Picked from upstream in advance"); otherwise they come through sync |
| Account matching when account trees are merged | Merged in upstream's `stable` (#2380) | Comes through sync; not needed here, where a template is read into an empty chart of accounts |
| SIE export and import | Planned upstream (for 6.0) | Built here through the API (import step 9, export step 12). Upstream's code is expected to end up in the GTK program, which is not built here; if the parsing ends up in the engine it can be reused |
| Reporting codes per account | Postponed until after 6.0 | `se/` keys of our own now (step 8); upstream's solution is mapped in if it comes |
| VAT: report and eSKD file | Nothing decided | Built here (step 8) |
| SRU | Postponed until after 6.0 | Built here (step 19) |
| Switching between BAS editions | Only the generator of templates is there; no tool for the change | Built here (step 20). New templates are taken from the generator as before |
