# Design 14 – SIE import (step 9)

Status: built 2026-12-17 (step 9 in [the roadmap](../roadmap.md)). What has
been built is under "As built" in each section, and where that differs from the plan above it, "As built" is
what holds. Builds on [design 01](01-locks-and-numbering.md) (locks, numbers),
[design 04](04-fiscal-years.md), [design 07](07-command-layer.md),
[design 12](12-supporting-documents.md) (files) and [design 13](13-vat.md) (reporting codes).

## 1. What the step builds

A company that has its books in another program moves here with its chart of accounts, fiscal years, balances
and vouchers; and vouchers from another system, such as payroll, are read in. Both come as SIE files of type 1
to 4. The format is in [the requirements](../swedish-requirements.md), section C1.

Isak's decisions 2026-12-17:

- **A move:** the vouchers are posted at once, with the series and numbers that they have in the file.
- **A file of vouchers** (type 4I) with a date in a period that is posted: the import stops, and offers the
  first open day.
- **Objects** (cost centres, projects): kept on the line and shown. No reports per object yet.

Not in the step: export (step 12), SIE 5, budgets, quantities, reports per object, sub-ledgers (which SIE 4
does not have), and filling up a year that has been imported with a newer file from the other program.

The program "reads SIE types 1–4 according to edition 4C". It is not said to be approved, and the logotype is
not used: both are for the members of the SIE association.

## 2. The reader

`se/core/sie.*` turns bytes into a `File` and a list of findings. It knows nothing of the engine or of a
company. A finding has a code that the clients have a text for, a line number, and a weight:

| Weight | Meaning |
|---|---|
| `STOPS` | The file cannot be read in as it is: a record, a date or an amount that cannot be read, a row outside a voucher, a file that was cut short |
| `CONFIRM` | Somebody has to say that it is right all the same: a checksum that does not agree |
| `REMARK` | Good to know: records that are not read, a file that another program has marked as read |

The specification is silent about much that real files do. What the reader makes of it:

- **Character set:** codepage 437 is the only one allowed (5.8), but files in UTF-8 and Windows-1252 exist.
  Valid UTF-8 beyond ASCII is UTF-8; otherwise the Swedish letters decide by majority, since single bytes are
  wrong even in the SIE group's own example. Some texts are shown, and whoever imports can choose another.
- **Texts** have at most 2,000 bytes, since a column in the storage has 2,048. Control characters become spaces.
- **Quotation marks** inside a text that were not escaped: the mark that ends a field has a space after it.
- **Amounts** with a comma, a plus sign or zeros beyond two decimals, and dates with hyphens, are read.
- **#RTRANS and #BTRANS** (rows that were added and removed) are counted only. The row after an #RTRANS is the
  same row as #TRANS (#RTRANS, point 4), and what was removed is not bookkeeping. The file is kept, so nothing
  is lost.
- **A #VER inside a voucher** means that the `}` before it is missing. The rows could be anybody's, so the file is
  stopped, although the sum may come to zero.
- **The checksum** is checked when there is one (10.3). The first #KSUMMA without the last is a file that was
  cut short, and is refused (10.6).
- **Limits:** a line of 64 KiB, a text of 4,000 bytes, 200 listed findings. Amounts are whole hundredths in 64
  bits, at most 15 digits before the point.

### 2.1 As built (`feat/sie-reader`)

- `gcse::sie::read()`, `guess_encoding()`, `is_sie()`; `test-gcse-sie`, which also reads 4,000 files that have
  been damaged at random, and runs under ASAN in CI.
- The files in the test are our own. The SIE group's example has no terms that allow passing it on, nor do the
  older test files that are found in other projects. 73 of them, from some twenty programs, were read on the
  development machine: all that are SIE files are read without a finding that stops, the checksums of the five
  that have one agree, and four have a voucher that does not balance (two of them are the same file).
- **No recent export** from the programs that are most used today has been tried.

## 3. Two kinds of import

A file does not say whether it is of a company's books (4E) or of vouchers alone (4I): both have `#SIETYP 4`.
A file with balances is taken to be the former. Whoever imports can choose the other.

| | A move (`books`) | Vouchers (`vouchers`) |
|---|---|---|
| Files | Types 1, 2, 3, 4E | Type 4I |
| Becomes | Posted vouchers with the numbers of the file | Preliminary vouchers, numbered when they are posted |
| Asks for | No voucher here in the fiscal year of the file | Accounts that exist here or are declared in the file |
| Several files | One fiscal year in each, the oldest first | As many as there are; the same file again has to be confirmed |

Import is in two calls with the same file: **check**, which changes nothing and says what would be done, and
**import**, with the etag of the check. All of it is done, or nothing.

## 4. A move

### 4.1 Numbers

- A voucher keeps its series and its number, and the series goes on from there. The vouchers of a series are
  chained in the order of their numbers, as if they had been posted here.
- **Gaps** are the other program's. They are kept with the period of the series as known gaps, and are told in
  the processing history. The check of the books (`gnc_se_verify()`) says nothing of them, but of every other.
  The chain goes on across a known gap, so a voucher that is taken away is found even if somebody were to write
  its number down as a known gap.
- A voucher **without rows** is not read in, and its number becomes a known gap. (Since step 9b it is kept as a
  voided one, section 10.2.)
- A series **that cannot be kept** gets a new code or new numbers: one without a code or with one that is not
  allowed here, numbers that are no whole numbers, or the same number twice. A proposal is made and has to be
  confirmed. The number in the file is kept beside.

### 4.2 Posted, and the lock date

An imported voucher is protected by itself, whatever the lock date is. The lock date is suggested as the date
of the last voucher, at most today, and can be set earlier: then vouchers can still be entered in the time
after it, for instance to finish last year's closing here, and get the numbers that follow. The check of the
books therefore does not ask that the date of an imported voucher is in the locked period.

### 4.3 Opening balances and years that are known by their balances only

Both become posted vouchers in a series of their own, `IB`, whose numbers never start over. The check, the
chain and the reports then need nothing new.

- **The opening balance** is dated the day before the first year, so that every report has it as what was there
  when the year began.
- If it **does not come to zero** (the result of the year before has not been moved to equity), the difference is
  shown and is put on an account that is chosen; 2099 is suggested.
- **A year without vouchers** (types 1 to 3, and the year before in a 4E file) becomes one voucher for the year,
  or one for each month when the file has balances per period and they agree with those of the year. This is
  what gives the reports something to compare with. The result of the year is a voucher of its own, marked as
  the one that moves the result to equity, or the result report would show nothing for the year.
- If what a file says of the year before does not hold together (no #IB −1, or #UB −1 is not #IB 0 for another
  reason than the result), only the opening balance is read, and that is said.
- **The next year's file** is compared: what the file opens with against what stands here. A difference has to be
  confirmed; what stands here is what holds.

Among the vouchers of the file, one with rows on 899x and equity only is marked as the one that moves the result.

### 4.4 The chart of accounts

- Accounts that are missing are made. The type is that of the same number in the BAS chart if it is of the kind
  that #KTYP says, and otherwise follows #KTYP and the number.
- With no chart here, the headings are those of the BAS 2026 chart that are needed. Accounts of the template that
  the file does not have are not made.
- An account that exists keeps its name; the difference is shown. #SRU fills reporting codes that are empty.
- Boxes of the VAT return are not set. The page leads on to the suggestions of design 13.

## 5. A file of vouchers

- The vouchers are preliminary and can be changed. They go into the series with the same code if there is one,
  and into the default series otherwise; another can be chosen.
- The number in the file is kept and shown. It is not used as a number here, since numbers are given when
  vouchers are posted.
- The file becomes a supporting document of each of its vouchers.
- With a date in a posted period the import stops and lists the vouchers. If it is chosen, they are dated the
  first open day, and the date of the file is put in the text.

## 6. What is checked

| | |
|---|---|
| Stops | What the reader stops at; a voucher that does not balance; another currency; accounts that are neither here nor declared (4I); a date outside the fiscal year; vouchers here already in the year; a fiscal year that does not follow on those here; balances that do not come to zero; a voucher that begins before the one before it has ended; texts that the books cannot hold |
| Has to be confirmed | Another organisation number; a wrong checksum; the same file again; series that cannot be kept; opening balances that differ from what stands here; something would be posted in a year that is closed here; there are vouchers here after the year |
| Is said | Marked as read (#FLAGGA 1); balances in the file that do not agree with its vouchers (since step 9b this has to be confirmed, section 10.1); accounts with other names; rows with another date than their voucher, which get that of the voucher; what is not read |

## 7. What is kept

- **The file**, unchanged, among the supporting documents, with its SHA-256. One from a move is shown with the
  import and not in the inbox, and cannot be deleted.
- **On the voucher** (`se-origin`): which import it came with, the number and the day of entry in the other
  program, and the signature there. Shown beside when it was entered here. Hashed when it is there, so vouchers
  without it keep their hashes.
- **On the line** (`se-objects`): dimension, code and name of each object. The name is kept on the line, and not
  in a register: a register of every customer and project among the settings of the book would be written again
  with each change to them. Names of dimensions are few, and are with the company.
- **In the processing history**, an entry of the kind `import`: the file and its SHA-256, the program, the years,
  the series with their first and last numbers, the known gaps, and what got new numbers.
- **With the company**, a list of the imports.

### 7.1 As built: the engine (`feat/imported-vouchers`)

- `GncSeImporter` (`gnc-se.hpp`) posts transactions with numbers that were given elsewhere, for one import:
  `post()`, `skip()` for a number that is left out, and `finish()`, which writes where each series stands, its
  known gaps and the lock date. Outside it the guard refuses a number that is set by hand, as before.
- A transaction is filled in, numbered, hashed and committed in **one** edit, so it is saved once. The time that
  it was entered is set before it is hashed, since the engine would otherwise fill it in afterwards.
- The caller holds the accounts open (`xaccAccountBeginEdit()`) while the book is filled. Otherwise each row makes
  the engine sort and add up its account anew (design 05, section 7.3).
- Known gaps are text (`1-2, 5-7`) beside the period of the series, in as many slots as are needed: a slot holds
  at most 4,095 characters in the SQL backend.
- `gnc_se_verify()` has one finding more, `import-changed`: an import without its entry in the history, or the
  other way round. An import's record and its entry both have the SHA-256 of the file.
- Books from before this step get no entries and keep every hash. The chain test with a known hash is unchanged.

### 7.2 As built: the command layer (`feat/sie-import`)

- **The plan and its carrying out are apart.** `gcse::sie::make_plan()` (`se/core/sie-import.*`) takes what was
  read, what stands in the books and what was chosen, and gives a `Plan`: accounts, series, years, vouchers and
  findings. It knows nothing of the engine and is tested with made-up companies (`test-gcse-sie-import`).
  `Company::check_sie()` shows the plan; `Company::import_sie()` makes it again, compares the etag and carries it
  out as one unit of work.
- **What has to be confirmed** is one answer, `confirmed`, and not one for each finding: the etag covers the whole
  plan, so what is confirmed is what was shown. The codes that were confirmed are in the processing history.
- At most 20 findings with the same code are listed; the others are counted.
- **A result that was moved without a row for it.** Some programs move the result of a year to equity and say
  nothing of it among `#RES`. The balances then come to zero by themselves; the row is added on 8999 and said
  (`sie.result-row-missing`). An opening balance that is put right with an account is also what the year began
  with, when the file ends the year that way.
- A file without balances is taken to be vouchers, so the books of a company whose file has no `#IB`, `#UB` or
  `#RES` at all have to be said to be books.
- The file of a move has `import` as a document, is not in the inbox and cannot be deleted (`document.of-import`).
  A file of vouchers is linked to each of them, like any other supporting document.
- The balances series is `IB2` and so on if the file has a series of its own with the name `IB`. The vouchers in it
  have `#IB`, `#UB`, `#PSALDO` or `#RES` as their number in the file.
- An import without accounts here gives the company the report layout of the chart that the headings are from.
  That, and new series, are otherwise for somebody with `company.write`; here they come with the books, so
  `posting.lock` is enough, and both are in the processing history.
- A posted voucher is posted whatever the lock date is. That is why a voucher in a year that is closed, and a year
  with vouchers after it, have to be confirmed. The voucher for the result of the year before is dated the last
  day of that year, and the finding says so.
- A name in the file that begins with `#` is kept in quotation marks, so that it is not taken for a label of
  balances.
- `VoucherLine.objects` is written as it is given: who changes a preliminary voucher says what the objects are.
- The tests import two years in a row of some hundred vouchers that are made at random, and hold each account
  against #UB and #RES of the file, in SQLite, XML and PostgreSQL, before and after the books are opened again.

## 8. API, command line and web client

Three operations: check a file, import it, list the imports. The file is the body, as for a supporting
document, and the choices are in the address. All of them need `posting.lock`, which an accountant and an
administrator have: a move posts. `gcse sie check`, `import` and `list`.

The book host answers nobody else while it imports. How long that is is measured, and the gateway waits longer
for this answer than for others.

The web client has a page, SIE import, where a file is chosen, looked at and imported, and where the choices
are shown when they matter. An empty company is offered it beside the charts of accounts.

### 8.1 As built: API and command line (`feat/sie-api`)

- `POST /companies/{company}/sie/check`, `POST …/sie/imports` and `GET …/sie/imports`. The list is read with
  `vouchers.read`: it says where vouchers come from. There is no operation of its own for dimensions and objects;
  they come with the voucher and its lines, and 83 operations in all are enough.
- **The plan is named in the address, `plan_etag`,** and not in `If-Match`: an operation takes `If-Match` or
  `Idempotency-Key`, never both, and an import needs the key. A plan that is no longer the one that was shown is
  answered with 412 `conflict`. The etag covers what the plan would do, so other choices that come to the
  same plan have the same etag.
- The import is refused with 409 `sie.stopped` or `sie.not-confirmed`, and nothing has changed then.
- The gateway waits half an hour for the answer to an import, and `gcse` does too. A proxy in front of it has
  to be told the same.
- A voucher in the API has `origin` (its import, and its number, date and signature in the file), and
  its lines have `objects`.

### 8.2 As built: the web client (`feat/web-sie`)

- The page SIE import (`routes/c/[company]/sie`, the choices in `src/lib/sie/import.ts`) is in the menu for those
  with `posting.lock`. A file is chosen or dropped, checked, and shown: what it is, what would be read in, the
  choices, what stands in the way, what has to be confirmed and what is good to know.
- **Only what was chosen is sent.** The form is filled in with the suggestions of the server; what differs from
  them is a choice, and the rest is suggested again at the next check. Choosing another kind of file or another
  character set lets go of the choices that belonged to the first one.
- When a choice is changed there is no import button until the file has been checked again. What is imported is
  therefore always what is shown; a plan that has changed on the server (412) is checked and shown again.
- The file is read into memory when it is chosen, so that what is imported is what was checked.
- If no answer comes to an import, the same key is used when it is asked for again, and it is not made twice.
- There is a text in both languages for every finding; a test reads the codes in the source of the server.
- A company without vouchers is offered an import on the overview, beside the charts of accounts.
- A voucher shows its import, its number, date and signature in the file, and the objects of its lines. The
  editor shows the objects and sends them back as they were; they cannot be changed in the client yet.

## 9. Measured

`util/se/sie-measure`, through the gateway, optimised build, one company at a time, 2026-12-17. The file is made by
`util/se/example-sie`: one year, two to three lines per voucher, balances by month, cost centres and projects.

| Vouchers | File | Storage | Check | Import | Memory of the book host, at most | Check of the books | Loading afterwards |
|---|---|---|---|---|---|---|---|
| 5,000 | 0.7 MB | SQLite | 0.1 s | 5.1 s | 64 MB | 0.2 s | 1.6 s |
| 5,000 | 0.7 MB | PostgreSQL | 0.1 s | 21 s | 62 MB | 0.2 s | 1.0 s |
| 50,000 | 6.9 MB | SQLite | 0.8 s | 53 s | 312 MB | 2.4 s | 15 s |
| 50,000 | 6.9 MB | PostgreSQL | 0.8 s | 199 s | 308 MB | 2.4 s | 11 s |

The time grows with the number of vouchers and not faster, which is what holding the accounts open while the
books are filled was for ([design 05](05-server-architecture.md), section 7.3). With PostgreSQL the time is the
statements, one by one, of the SQL backend. The gateway's wait of half an hour is enough for nine times the
largest of these.

A client that stopped waiting after 1.5 seconds and asked again at once with the same key got the answer to
the first import, and there was one import.

Tried as well with 73 files from about ten older programs, which are not passed on here: 49 could be
imported, each with a clean check of the books afterwards; 9 were not SIE files, and 15 were stopped: 11 do not
add up in themselves, and 4 are vouchers for the accounts of the company that they were made for.

## 10. For somebody who moves here (step 9b)

On 2026-12-22 the check of a real file was read through as somebody sees it who tries the program for the first
time: a limited company's first year, some 470 vouchers and 1,200 accounts. The conclusion was that one dares to
import it, but has to work out by oneself that none of the remarks changes an amount. This step makes the page
say it. Four things were chosen (Isak 2026-12-22): vouchers without rows become voided ones; all accounts are
made, and those that are not used are hidden; an administrator of the organisation can take a company away; and
several files can be imported one after the other.

### 10.1 What the check says (`feat/sie-review-summary`)

- **Whether the balances agree** is an answer of its own, `reconciliation`: what #UB and #RES say against what the
  vouchers come to, account by account, and #IB against what stands here. It says how many accounts were
  compared, and lists those that differ. Until now an account that differed was a remark, and could be among the
  ones that were not listed. It now has to be confirmed.
- **Every finding is counted.** `finding_counts` has the number of each code, whatever the number that is listed
  (at most 1,000 of each), and its *effect*: on balances, on the numbering, or none. The effect is a fixed table
  in `sie-import.cpp`; a test reads every code in the source.
- **What is not read in** is listed (`not_read`): a budget, balances of objects, quantities and records that are
  not in types 1 to 4. **Changed rows** are two numbers, added and removed, and not a text.
- The balances that become vouchers are told one by one, with date, rows and amount (`balance_entries`).
- **Reporting codes in pairs**, `7411/7510`: the first for a balance above zero, the second for one below. They are
  kept and shown; step 19 is to use them. Other codes that cannot be read are still left out, and said.
- **Accounts that nothing in the file is on are made hidden**, and so is a heading with hidden accounts only. When
  the file of a later year uses one, it is shown again. An account that was here already is not touched otherwise.
- Why the file is taken for what it is (`kind_reason`), and whether the character set is certain.

### 10.2 Voided vouchers (`feat/sie-voided-vouchers`)

- A voucher that has a number and no rows in the file is kept as **voided**: its number, date and text, and the
  program that it was in. It is a known gap that says more. It has no transaction, since the engine has none
  without rows; it is in the settings of the book (`se-voided`), and in the entry `import` of the processing
  history, which is chained. `gnc_se_verify()` compares the two.
- It is in the list of vouchers, in the journal and in the PDF of the journal, at its number, and has a page. It
  cannot be corrected or changed (409 `voucher.voided`).
- A number that the file does not have at all is still a gap, and is shown as that.

### 10.3 Taking a company away (`feat/remove-company`)

What an import does cannot be undone. A company that was only a try can therefore be taken away as a whole:
[design 11](11-gateway.md), section 14.

### 10.4 The page (`feat/web-sie-review`)

- In this order: which company the file goes into and whether it has vouchers; what stops it; whether the
  balances agree; what does not come along; the file and what is read in; the choices; what has to be confirmed;
  what is good to know; the button, and beside it that it cannot be undone.
- Findings of one kind are one line with a count and what they affect. They are unfolded for the details, and
  all can be downloaded as a table (CSV).
- **Several files** are chosen at once. The page reads the year, the organisation number and whether there are
  balances from each, sorts them by year, and leaves out one of another company, a second one for the same year,
  and those that come after a year that is missing. They are checked and imported one at a time, since the check
  against the year before needs that one in the books, and each is confirmed. The kind, the character set and the
  series go along to the next file; the lock date and the account for a difference do not.
- *Posted through* is called *Lock the books through* here, and the page says that a lock cannot be lifted.
- If the company has no organisation number, that of the file is offered.
- Hidden accounts are not offered where an account is chosen. When something is typed that matches them they come
  last, and are marked.

`util/se/example-sie` makes files like the one that was read through: `--empty-vouchers`, `--changed-rows`,
`--sru-pairs`, `--full-chart` and `--years`.

### 10.5 The security review

Nothing that breaks a boundary was found. What was put right afterwards: the check of the books goes through the
gaps of a period once, not once for each slot of voided vouchers; a very long text of a voided voucher is
shortened in a few steps; the budget and the like are told of also when the file has more than fifty unknown
kinds of records. What concerned the gateway is in [design 11](11-gateway.md), section 14.
