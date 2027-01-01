# Design 25 – System documentation (step 17)

Status: built on `feat/system-documentation` (step 17 in [the roadmap](../roadmap.md); plan approved 2026-12-31).
What has been built is under "As built", and where that differs from the plan above it, "As built" is what holds.
Builds on [design 03](03-processing-history.md) (the processing history), [design 10](10-reports-and-closing.md)
(data that belongs to the chart of accounts), [design 15](15-pdf-and-mail.md) (PDF), [design 16](16-invoices.md)
(records that are sealed) and [design 19](19-chart-editions.md) (editions of the chart).

## 1. What the step builds

The Swedish Accounting Act asks a company for descriptions of how its system of bookkeeping is organised and
built, enough to give an overview of it (5 kap. 11 § bokföringslagen): the system documentation. The program
knows most of what such a description has to say, since it is the system. With this step it writes the
description of each company itself, keeps the versions that have been replaced, and shows them on the screen
and as a PDF. What only the company knows, such as who keeps its books and where its backups are, the company
adds in words of its own.

Not in the step: documentation of other systems than this program (a payroll program, a cash register), which
the company describes itself in its additions; a manual of the program; the annual report.

## 2. What is asked for

From Bokföringsnämnden's general advice BFNAR 2013:2 with its guidance ("Bokföring", as updated 2024-09-16),
chapter 9 and point 8.3. The points, and where the program answers them:

| Point | What it asks | Section here |
|---|---|---|
| 9.2 a, 9.3 | The chart of accounts: the accounts with their names and numbers. A standard chart may be referred to, and is then itself accounting information to keep | `chart` |
| 9.2 b | How the accounts are used and how they are put together in the closing, unless the chart shows it | `use` |
| 9.2 c, 9.4 | A plan of the system (samlingsplan): its parts, how they are connected, how it is built | `parts` |
| 9.2 d, 8.3 | A plan of the archive: what is kept, and where | `archive` |
| 9.6 | How vouchers are identified, when there are several series: how they are divided and what period they cover | `vouchers` |
| 9.7, 9.8 | The audit trails, when one event has different identifiers in different parts of the system | `trail` |
| 9.9, 9.10 | The rules of processing that change an account or an amount by themselves, or make entries of their own (automatkonteringar) | `rules` |
| 9.11 | The flows of information, when the system has several computerised parts | `parts` |
| 9.12 | How information that is kept electronically is put on paper, and how a reviewer gets at it where there are access codes | `paper` |
| 9.13 | Cash registers | `other` (the company's own words) |
| 5 kap. 11 § second paragraph | Where information from the company's other bookkeeping is to be had | `other` (the company's own words) |
| 9.15 | How and where the processing history is made | `history` |

Three remarks in the guidance decide how it is kept:

- **A version that is replaced is kept** (comment to 9.1): "Om någon del av systemdokumentationen … ändras ska
  även den ersatta versionen sparas så att det under hela arkiveringstiden är möjligt att följa och förstå
  bokföringen vid varje tidpunkt." The documentation is accounting information, kept as long as the books.
- **The processing history says what held at a point in time** (comment before 9.16): which version of the chart,
  the plan of the system and the rules of processing. Example 9.1 accepts "Kontoplaner för respektive
  räkenskapsår finns sparade i bokföringssystemet och förändringar under året framgår av systemets
  behandlingshistorik": a kept version for each fiscal year, and the changes between them in the history.
- **Changes of the system are in the history with their dates** (9.16): the examples are a new version of the
  program, a changed rate of an automatic entry, a new account.

A company with a simple system need not have what 9.2 lists (9.5). A system that makes entries by itself, or
has a computerised part for invoices, is not simple, so the program always writes all of it.

## 3. The document

One document for each company, put together when it is asked for, out of what the books hold, the data that
belongs to the chart of accounts, and texts that come with the program. It is in the language of the company.

It is made of **sections**, each with an id, a title, the points of the advice that it answers, and **blocks**
in order: a paragraph of text, a heading, a table with a title, column headings and rows of text, or a note,
which is the company's own words. Nothing in it needs the program to be understood: a version that was kept years ago
is shown by the same few lines of code whatever the program has learnt since, and reads the same on paper.

| Section | What it says | Where it comes from |
|---|---|---|
| `system` | The company, the program and its version, the rules of processing that it has, how the books are stored | The settings; the program |
| `chart` | The chart that the company began with and each change to another edition with its day; every account with its number, name, kind, VAT box and reporting code; the names that accounts had before; the accounts that have left the chart | The accounts; the editions ([design 19](19-chart-editions.md)) |
| `use` | Which accounts each heading of the balance report and the result report sums; which accounts each box of the VAT return sums; that the rows of the tax form follow the reporting codes; the accounts that have a part to play (VAT settlement, rounding, the result of the year) | The layout of the reports; the codes of the accounts; the roles of the chart |
| `parts` | The parts of the system, which of them the company uses, how each of them reaches the books, and that they share one set of books; who keeps the books (the company's words) | The program; whether there are invoices, accounts at banks, returns, imports |
| `vouchers` | The series, what fills each of them, how their numbers run; preliminary and posted vouchers; the order of entry; vouchers that were imported with their numbers | The series; the settings of the invoicing |
| `trail` | For each kind of information the identifiers that lead from it to the voucher and back: an invoice and its number, a payment, a line of a statement, a supporting document, a correction, a return | The program |
| `rules` | Every entry that the program makes by itself: what sets it off, what it works out, and the accounts that it is posted on in this company; the voucher templates of the company | The rules of invoicing and the settings; the roles; the templates |
| `archive` | What is kept, in which form and where; how long; how it is carried elsewhere (SIE, backup, PDF); where the backups are and who keeps them (the company's words) | The program; whether the company has a directory of documents |
| `paper` | How each kind of information is put on paper; who can read what, and how a reviewer is let in | The program |
| `history` | What the processing history holds, that its entries are chained, and how it is checked and read | The program |
| `other` | Other systems that belong to the bookkeeping, and where their information is (the company's words) | The company |

**The company's own words** are four notes: `bookkeeping` (who keeps the books, and how often), `archive` (where
backups and papers are kept), `other-systems` (payroll, cash registers and the like) and `other`. Each is plain
text of at most 4 000 characters. They are kept as an open record, and a change is entered in the history.

**The rules of processing** are texts that come with the program, in Swedish and English, with the company's
accounts and rates put into them. They have a **stamp**: the first twelve characters of the SHA-256 of the
texts, in both languages. A change of a text is a change of the stamp, with nothing for anybody to remember.
Amounts that a rule works with (the largest rounding, the compensation for late payment) are written in the
text itself, so that a rule that changes is a text that changes.

**The fingerprint** of a document is the SHA-256 of its sections, the company and the stamp. The version of the
program is beside the sections, in what the document says about itself (`about`), and not in the fingerprint: a
new version of the program that processes nothing differently is no new documentation. The moment it was put
together is not in it at all.

## 4. Versions that are kept

A version is the whole document as it was, sealed: a record of the kind `system-documentation` with a number
from 1, its fingerprint, the stamp of the rules, the version of the program, who kept it and why. Sealing
enters it in the processing history with its checksum, and the check of the books holds it against that
([design 16](16-invoices.md) section 3). A version cannot be changed or taken away.

A version is kept

1. **when somebody asks for it** (`request`), if the document differs from the last version kept;
2. **when vouchers are posted** (`posting`) and no version has been kept: after a period has been posted, a
   VAT return has been made or a fiscal year has been closed, and after a move from another program has posted
   its vouchers;
3. **when a fiscal year is closed** (`year-closed`), if the document differs from the last version kept.

So there is a version from the moment there are posted vouchers, and one for each fiscal year that something
changed in. What changes between them is in the processing history with its day, as it has been since
[design 03](03-processing-history.md): an account, a code, a setting, a template, and a new version of the
program ("The book is now kept with GnuCash SE …", entered the first time a book is opened with another
build). The rules of processing that a new version of the program replaced are therefore in the last version
kept before that entry, and the ones that replaced them in the next. Nothing is kept when nothing has changed.

The version is kept after the posting, and only when the posting was done: one that is refused leaves nothing
behind. Should the version not be kept (a server without the texts), the posting stands, the log of the book
host says why, and the next posting or closing tries again.

## 5. The command layer

The document is put together by the book host, which has the catalogue and the texts; the command layer has
what it reads (the accounts, the series, the settings, the invoicing) and keeps what it is given.

- `Company::system_documentation_versions()`, `system_documentation_version(number)`: what has been kept.
- `Company::keep_system_documentation({content, fingerprint, rules, program, reason})`: seals a version.
  Refused with `system-documentation.unchanged` when the fingerprint is that of the last version, and with
  `system-documentation.too-large` above 4 MB.
- `Company::system_documentation_notes()`, `set_system_documentation_notes(notes, etag)`.

## 6. The API, `gcse` and the web client

| Operation | | Permission |
|---|---|---|
| `GET /companies/{company}/system-documentation` | The document as it is now, whether it differs from the last version kept, and the notes. `format=pdf` | `reports.read` |
| `PUT /companies/{company}/system-documentation/notes` | The company's own words. `If-Match` | `system-documentation.write` |
| `GET /companies/{company}/system-documentation/versions` | The versions kept, the latest first | `reports.read` |
| `POST /companies/{company}/system-documentation/versions` | Keep the document as it was looked at: the body names its fingerprint | `system-documentation.write` |
| `GET /companies/{company}/system-documentation/versions/{version}` | A version as it was kept. `format=pdf` | `reports.read` |

A new permission, `system-documentation.write`, for the administrator and the accountant.

`gcse documentation show [VERSION] [--pdf --output FILE]`, `versions`, `keep` and `note NAME [TEXT | --stdin]`
(without a text, the note is shown).

The web client has a page "Systemdokumentation" in the group of the system: the sections with a list of
contents, whether the document has changed since the last version with a button to keep it, the versions kept,
the PDF, and the four notes for whoever may write them.

The PDF is set by a template of its own (`system-documentation.typ`) that knows the blocks and nothing of what
they say.

## 7. Checked

- Every section against a book made by hand: the accounts, the editions, the headings, the boxes, the series,
  the rules with the company's own accounts.
- A version is kept by each of the three occasions, and by none of them when nothing has changed.
- A version that was kept reads as it was after the books have changed; the check of the books finds a version
  that has been tampered with.
- The texts are there in both languages with the same places to fill in (a check of the data).
- One refusal for each role that lacks the permission.

## 8. As built (`feat/system-documentation`)

**Where it is.** The texts are `se/data/system-documentation/texts.json` (the titles, the sentences and the
fourteen rules of processing, in Swedish and English; `check-system-documentation.py` holds the two languages
against each other, test `test-gcse-system-documentation-data`). The catalogue of the book host reads them and
works out the stamp. `se/server/system-documentation.cpp` puts the document together and has the five routes;
the command layer (`gcse-core`) keeps the versions and the notes and knows nothing of what a document says. The
PDF is `se/data/pdf/system-documentation.typ`. The web client has `src/lib/system-documentation/document.ts` and
the page `routes/c/[company]/system-documentation`.

**The document** is `{title, language, own, company, about, sections}`. `about` is a list of labels and values
(the program with its version, the stamp of the rules) that is shown under the title and is not in the
fingerprint. A block is `text`, `heading`, `table` (`title`, `columns`, `rows` of texts) or `note` (`name`,
`title`, `text`, and `empty`: what is said when the company has written nothing). The fingerprint is the SHA-256
of `{company, rules, sections}` as the server writes them.

**What the sections are made of.** The whole chart of accounts is in every version, with the names that accounts
had before and the day they left the chart. `use` lists the headings of the layout with the ranges of accounts
that each of them sums, numbered as they are nested, the boxes of the VAT return with their accounts, and the
accounts with a part to play (one that the chart names and the company lacks is said to be "not in the chart").
`rules` has each rule with what sets it off and the company's own accounts put in, and the voucher templates as
they are. A part of the system that the company does not use (no invoices, no account at a bank) says so.

**When a version is kept.** `lock`, `createVatReturn`, `closeFiscalYear` and the SIE import that posts vouchers
keep a version after they have done their work, and name `system-documentation` among what the request changed,
so that a page that shows the documentation reads it again. The first version is kept as `posting` whichever of
them set it off. A new version of the program keeps no version by itself: the history has the entry with its
day, and the next closing keeps the document if the rules changed.

**The notes** are an open record of the kind `system-documentation-notes`; the history says which of them were
changed, and not what they say. A note is plain text with line breaks: control characters are refused by the
API as for any text (`request.invalid`), and by the command layer with `system-documentation.note-invalid`; more
than 4 000 characters with `system-documentation.note-too-long`.

**Refusals.** `system-documentation.changed` (409) when the fingerprint that was looked at is not the
document's any more, `system-documentation.unchanged` (409) when the last version says the same,
`system-documentation.not-found` (404), `system-documentation.unavailable` (503) on a server without the texts,
`report.too-large` (422) for a PDF with more lines than the server sets.

**The web page** shows the document as it is now or, with `?version=N`, a version that was kept. The notes are
written in a form above the document, each field naming the section it is shown in; a field grows with what is
written in it (`field-sizing: content`, with a largest height) and counts characters as the server does. When
somebody else changes the books the page reads the document again; what is being written in the form stays, and
a change of the notes by somebody else is said above it.

**Not built.** The processing history and single vouchers have no PDF of their own, and the section `paper` says
so: they are read on the screen and through the API. Nothing compares two versions; the history says what
changed between them.

**Checked.** `test-gcse-core` (versions and notes in SQLite, XML and PostgreSQL: what is kept is what was given,
refusals, after the books are opened again, the check of the books), `test-gcse-http` (the sections against
books made by hand, the three occasions, the roles), `test-gcse-contract` (the five operations), `test-gcse-cli`,
`test-gcse-pdf` (the template through Typst, a version in another language than its frame), 9 unit tests and
`system-documentation.spec.ts` in the web client (keyboard, axe, narrow and dark, English, a reader).
