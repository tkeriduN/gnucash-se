# GnuCash SE

**Server Edition.** A bookkeeping server with a web client and an API, for Swedish companies, that you host
yourself. Several people work in the same books at once, each with their own login and role, in one company
or in many.

> **An independent project.** GnuCash SE is not GnuCash, and it is not affiliated with or endorsed by the
> GnuCash project. It is built on GnuCash's accounting engine, which is why the name carries it and why this
> repository contains GnuCash's source tree. Questions and bug reports about GnuCash SE belong in this
> repository, not with GnuCash.

## What it is for

Swedish bookkeeping law asks things of a bookkeeping program that a general-purpose ledger does not do by
itself. GnuCash SE is built to do them, and to be used by a firm rather than by one person at one desk:

- **What is posted stays posted.** A posted voucher cannot be changed or removed. It is corrected with a
  correction voucher, with references both ways and a reason (the Swedish Bookkeeping Act, BFL, ch. 5 § 5,
  and the general advice BFNAR 2013:2).
- **Invoicing with the books.** An invoice that is issued is closed for good, gets the next number of an unbroken
  series and is posted with its VAT, by the invoice method or the cash method. It is changed with a credit note.
- **Unbroken voucher series.** Numbers are given when a period is posted, without gaps, and the program can
  verify afterwards that they are unbroken and that nothing posted has been altered.
- **Processing history.** What has been done to the books, by whom and when, kept by the program itself
  (BFL ch. 5 § 11).
- **Fiscal years** that are set up, closed and carried forward.
- **Several users and several companies.** Roles per company (administrator, accountant, clerk, reader),
  API keys for programs, and a log of who changed what.
- **Keyboard first.** Vouchers are registered without touching the mouse, a whole voucher on one line if you
  like.
- **API first.** Everything the web client does goes through a documented HTTP API
  ([`se/api/openapi.yaml`](se/api/openapi.yaml)), which a command-line client (`gcse`) and your own programs
  use as well.
- **Free software only**, in the program and in everything it depends on.

## Where it stands

GnuCash SE is under development and has made no release. What is built works and is tested, but the
interfaces still change, and it is not ready to keep a company's real books.

| Built | Next, in this order |
|---|---|
| Fixed locks, voucher numbering, corrections, processing history and fiscal years in the engine | Windows, macOS and Flatpak |
| A book host per company with API v1 (229 operations) and the command-line client `gcse` | Annual reports (iXBRL) |
| The web client: registration, voucher list and search, general ledger, trial balance, journal, balance and result reports, posting, corrections, history, fiscal years, settings | |
| The gateway: sign-in, sessions, API keys, roles per company, several companies, administration in the web client | |
| Charts of accounts from BAS 2026 (limited companies, sole traders) and report layouts that follow the chart | |
| Supporting documents: an inbox, and the document beside the voucher | |
| VAT: a box in the VAT return per account, the report of a period, and the file for Skatteverket, the Swedish Tax Agency. The file has not been tried in Skatteverket's e-service yet | |
| SIE import: a company moves here from another program with its numbers, and vouchers are read in from a payroll program for example. It reads SIE types 1–4 of format 4C, and has not been tried with recent exports from the programs that are most used today | |
| SIE export: the books of a fiscal year as a SIE file of type 1, 2, 3 or 4 (format 4C), with the balances of the year before, the objects and the vouchers with their series and numbers, in codepage 437 with a checksum. A file that is written here is read in again as the same books. Without its checksum records it passes the SIE group's test service; with them, the service fails with an error of its own | |
| Every report as a PDF made on the server (PDF/A and PDF/UA), sent by e-mail from the company's own account, with a log of what was sent; invitations of new users by e-mail. Not tried with a real mail service yet | |
| Customers, suppliers, articles and invoices: PDF with a payment reference and a QR code, sending, payments, credit notes, currencies, reminders with interest, supplier invoices from the inbox, lists of what is owed that agree with the books, the deductions for house work (ROT and RUT) with the file for Skatteverket, and the cash method. The file has not been tried in Skatteverket's e-service | |
| Bank statements: read in from the internet bank's file (CSV, Excel, ISO 20022) or from pasted rows after a check of what would be read in, held against the vouchers and invoices that they are, with suggestions from how lines like them were entered before, and a reconciliation of the bank's balance and the books'. Nothing is entered without being accepted. Not tried with a file from each of the four banks whose layouts are known | |
| The income tax return, as far as the books go: the balance sheet and the income statement of INK2R (limited companies) and of NE (sole traders) for a fiscal year, worked out from a reporting code per account, with the accounts behind each field, checks of what is in the way, a PDF, and the files (SRU) for Skatteverket. The rest of the return is not made here. No file has been uploaded at Skatteverket yet, and it is not known whether a limited company can send INK2R by itself | |
| A newer edition of the chart of accounts: a company with an older BAS chart, as one that moved here with a SIE file often has, is updated to BAS 2026 from the first day of a fiscal year. What would change is shown first, group by group; names, and what takes the place of an account that is gone, are chosen by somebody, and nothing is guessed. Earlier years keep the names and the report layout that they had. BAS 2027 is added as data when it is published | |
| Real time: what is shown follows what others do without the page being loaded again; one sees who else has the company open and who has the same voucher or invoice open to change it; and a collision is said when it happens, with one's own version beside the other's | |
| Sign-in: a second factor (one-time codes with recovery codes), sign-in services with OpenID Connect, trusted headers from a sign-in proxy, and `gcse login` against a server on the network with a code that is approved in the web client. Tried against a sign-in service and a proxy of the tests' own, not against real ones | |
| On one's own computer: a program in the menu that opens the browser without a sign-in, a start page with the companies on the computer, a window for each company, and a company as one backup file. A `deb` package for Ubuntu 26.04, which is built and tried in CI and published nowhere. Linux only so far | |
| Several organisations on one server that do not meet, a server's owner who sees no books, quotas, registration (closed, after approval or open), PostgreSQL for the control database, backup and restore of the whole server while it runs, and a container image that is built where it is used | |
| The system documentation that the law asks for, written by the program for each company from what is in its books, with the company's own notes, as a PDF, and with the versions it has had kept as they were | |

The plan in full is in [`docs/roadmap.md`](docs/roadmap.md).

## What it looks like

The pictures show the web client in English; it is in Swedish too. They are taken by a script
([`se/web/tests/readme/`](se/web/tests/readme/pictures.spec.ts)) against a real server with a small
consultancy's books.

**Signing in.** Users sign in with a name and a password that they have chosen themselves, through a
one-time link from an administrator. The administrator never sees the password.

![The sign-in page: user name, password and a button to show the password](docs/images/sign-in.png)

**Choosing a company.** One who has a role in several companies chooses among them, and can be an
administrator in one and a reader in another.

![The list of companies with the user's role in each](docs/images/companies.png)

**Registering a voucher.** A whole voucher is typed on the quick line (date, text, account and amount for
each line) and shown as the voucher it would be before it is taken. The table below it is for those who
prefer to tab through the fields.

![A new voucher typed on the quick line, with the preview of its lines](docs/images/new-voucher.png)

**Supporting documents.** Receipts and invoices are dropped in the inbox, or photographed with a phone, and
entered one after another with the document beside the voucher. The file stays on the voucher as it came. One
that turns out to be the wrong one on a posted voucher is struck out, with a reason, and never removed.

![The inbox with three receipts: one is shown beside the voucher that is being written](docs/images/inbox.png)

**The vouchers.** The latest first, with one search field for text, amount or voucher number. Vouchers that
are not posted yet are marked.

![The list of vouchers filtered by the word invoice](docs/images/vouchers.png)

**The general ledger.** An account read like a page of the ledger: the opening balance, every entry with its
voucher and the accounts on the other side, the balance after each line. Vouchers that are not posted are
left out unless asked for.

![The general ledger of the bank account for four months](docs/images/ledger.png)

**The balance report.** The headings come from a layout that belongs to the chart of accounts, not from the
program. The result report is built the same way.

![The balance report for the first quarter](docs/images/balance-report.png)

**PDF and e-mail.** Every report is a PDF that the server makes, in PDF/A for archiving and tagged for screen
readers, and can be sent from the company's own mail account with a few words. What is sent is logged, with a
checksum of each attachment.

![The send dialog over the balance report: to, subject and message, with the report as a PDF attachment](docs/images/send-report.png)

![The first page of the balance report as a PDF](docs/images/balance-report-pdf.png)

**Invoices.** An invoice is written, looked at with its amounts and its VAT, and issued. From then on it is as it
is: the buyer's and the seller's details, the amounts and the PDF are kept as they were that day.

![An issued invoice with its amounts, its payment and what was sent](docs/images/invoice.png)

![The invoice as a PDF, with the payment reference and the QR code](docs/images/invoice-pdf.png)

**What customers owe.** By customer and by how late it is, on any day, and compared with the account in the
books. What is late can be reminded of, with interest and a fee.

![The list of what customers owe, by how late it is](docs/images/receivables.png)

**Invoices from suppliers.** Entered with the document beside them, and shown by when they are due. The number of the
account at the bank and the payment reference are checked.

![The list of invoices from suppliers to pay](docs/images/to-pay.png)

**The bank.** A statement from the internet bank is checked and read in, and its lines are taken one by one:
the voucher or the invoice that a line is, or a suggestion from how lines like it were entered before. Nothing
is entered until somebody has accepted it.

![The lines of a bank statement that are left to do, and the suggestion for one of them](docs/images/bank.png)

**VAT.** The VAT of a period, box by box as in the Swedish VAT return, with the accounts behind each amount.
When the period is reported, the VAT is transferred to the settlement account, the period is posted, and
there is a file to upload in Skatteverket's e-service. The program sends nothing by itself.

![The VAT report for the first quarter with its boxes and accounts](docs/images/vat-report.png)

**The income tax return.** The balance sheet and the income statement of the tax form, field by field in whole
kronor, with the accounts behind each amount. What is in the way of the files is said where it is put right. The
files are made for uploading in Skatteverket's e-service, and the program sends nothing by itself.

![The fields of the tax form for a year with the accounts behind them](docs/images/tax-return.png)

**Moving in from another program.** A SIE file is checked first: whether its balances agree with its vouchers,
what would be made of it, what does not come along, and what there is to decide. The vouchers keep the numbers
that they had. Several years are chosen at once and imported one after the other.

![The check of a SIE file: whether the balances agree, the file, what is read in and the choices](docs/images/sie-import.png)

**A newer chart of accounts.** The accounts are held against a newer edition of BAS, and what would change is
shown first: new accounts, other names, and accounts that are gone, with a suggestion for what takes their
place. The change is in force from the first day of a fiscal year, and earlier years keep the names that they had.

![What a newer chart of accounts would change, with the accounts that are gone and their replacements](docs/images/chart-edition.png)

**Posting.** Before anything is posted the program shows what will happen: which vouchers get which numbers.
Posting locks the period.

![The plan before posting: the vouchers that will be numbered](docs/images/posting.png)

**The processing history.** Every posting, correction, change of the chart and change of a setting, with who
did it. A check goes through the voucher numbers and the history itself and says what it finds.

![The processing history of the company](docs/images/history.png)

**The system documentation.** What the law asks a company to have about its system of bookkeeping is written
by the program from what is in the books: the chart of accounts, how the accounts are summed, how an entry is
followed, the rules by which the program makes entries by itself, and the archive plan. The company adds what
only it knows, and the versions that the documentation has had are kept as they were.

![The system documentation: its state, a button to keep a version, and the contents](docs/images/system-documentation.png)

**At the same time.** What others do is seen as they do it, and a page that shows one voucher says who else
has it open, before two people change the same thing.

![A voucher, with a note that another user has it open too](docs/images/presence.png)

**Users.** An administrator adds users, hands each a link to choose a password with, and disables those who
are to have no access. A user is never removed, since the user name is the signature in the books.

![The users of the organisation](docs/images/users.png)

**Members of a company, and the log.** Who has which role in a company, and what has been changed.

![The members of a company with their roles, and the latest changes](docs/images/members.png)

## How it fits together

```
browser / gcse ── HTTPS (reverse proxy) ── gcse-gateway ── one gcse-server per company ── the engine
                                               │
                                   control database + data directory
```

- **`gcse-gateway`** knows who the users are and which companies they reach, and passes their requests on.
  It has none of the accounting engine in it.
- **`gcse-server`**, the book host, holds one company's books in memory and answers the API for it. The
  books are stored in SQLite or PostgreSQL.
- **The engine** is GnuCash's, with a module of this project's (`libgnucash/se`) for locks, numbering,
  corrections, history and fiscal years.
- **The web client** is static files (SvelteKit) served by the gateway.

On one's own computer the same two programs are started from the menu (`gcse-desktop`): the gateway listens
on the local machine only, there is no sign-in, and each company opens in a window of its own. A single book
host can also be run by itself without the gateway, which is what development and the tests do.

## Getting started

- Building and testing: [`docs/build-environment.md`](docs/build-environment.md).
- Trying a book host from the command line, and what is in `se/`: [`se/README.md`](se/README.md).
- Running the gateway on a server, on one's own computer or in a container, sign-in services, backups and
  upgrades: [`docs/operations.md`](docs/operations.md).
- The designs, one per part of the program: [`docs/design/`](docs/design/).

## What is in this repository

| Path | Contents |
|---|---|
| `se/` | The gateway, the book host, the command layer, the API description, the command-line client, the web client, the package and the container image |
| `libgnucash/se/` | The module in the engine for locks, numbering, corrections, history and fiscal years |
| `docs/` | The roadmap, the designs, the build environment and operations |
| `util/se/` | Scripts for the build environment, measurements and the preview |
| everything else | GnuCash's source tree, which the engine is built from. Its own description is in [`README.gnucash`](README.gnucash); what this project has changed in it is listed in [`docs/deviations-from-upstream.md`](docs/deviations-from-upstream.md) |

GnuCash's desktop program is in the tree but is not built or changed here.

## Origin and licence

GnuCash SE started from [GnuCash](https://www.gnucash.org) and follows its development: changes to the
engine are merged in from there. Nothing is sent back, and the two projects are separate.

- Everything under `se/` is licensed under the **GNU Affero General Public License, version 3 or later**
  (see [`se/README.md`](se/README.md) and `se/LICENSES/`). Whoever lets others use a modified version over a
  network has to offer them its source.
- GnuCash's code and the module in `libgnucash/se` keep GnuCash's licence, the **GNU General Public License,
  version 2 or later** for most files (see [`LICENSE`](LICENSE)).

The account templates for the BAS 2026 chart of accounts (`data/accounts/sv_SE/`) are written for this
project. BAS's own delivery of the chart as data is licensed and is not used.
