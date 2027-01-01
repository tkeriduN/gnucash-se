# GnuCash SE

GnuCash SE is an independent project that started from [GnuCash](https://www.gnucash.org), for Swedish
limited companies (K2) and sole traders (K1). SE stands for Server Edition: a server program with a web
client, built on GnuCash's accounting engine, which is run as a service for several simultaneous users or
locally on one computer. What Swedish law requires but does not fit into GnuCash itself is built here:

- fixed locks: posted entries cannot be changed or deleted (BFNAR 2.1; BFNAR is general advice from the
  Swedish Accounting Standards Board, BFN),
- unbroken voucher series that the system can check (BFNAR 5.9–5.10),
- correction only through a correction voucher with references both ways (BFL ch. 5 § 5, BFNAR 2.17–2.18;
  BFL is bokföringslagen, the Swedish Bookkeeping Act),
- processing history (BFL ch. 5 § 11, BFNAR 9.16),
- fiscal years per book (BFL ch. 3),
- supporting documents kept as they came, on the vouchers they belong to (BFL ch. 5 §§ 6–7 and ch. 7),
- VAT per period, with a file (eSKD) for the e-service of Skatteverket, the Swedish Tax Agency,
- SIE import: a company's books from another program, with the numbers that the vouchers had,
- every report as an archivable PDF, sent by e-mail from the company's own account with a log of what was sent,
- invoices to customers and from suppliers with payments, reminders, ROT and RUT, by the invoice method or the
  cash method (mervärdesskattelagen, the VAT Act, ch. 7 and 17),
- bank statements read in from the internet bank's file and held against the vouchers and invoices that they
  are, with the file kept as it came (BFL ch. 7 § 1) and a reconciliation of the bank's balance and the books',
- the balance sheet and the income statement of the income tax return (INK2R, NE) worked out from the books,
  with the files (SRU) for Skatteverket,
- a change of the chart of accounts to a newer edition of BAS (the standard Swedish chart of accounts), in
  which earlier years keep the names and the report layout that they had,
- on the way: SIE export; later iXBRL for the annual report.

What is built today is the engine (`libgnucash/se`), the book host with its API (`gcse-server`), the command
`gcse`, the web client (`se/web`) and the gateway for several users and several companies (`gcse-gateway`).
GnuCash's GTK program is no longer built in the fork. What is done and what remains is in
[`roadmap.md`](roadmap.md).

Upstream's maintainers have judged that locks and voucher numbering do not fit GnuCash's overall design
(John Ralls on gnucash-devel 2026-11-26). GnuCash SE is therefore an independent project with a direction of
its own. GnuCash is the starting point and the source of ongoing changes, which are taken in through sync.
The fork sends nothing back and has no contact with the upstream project.

## Relation to upstream

| Remote | Repository | Role |
|---|---|---|
| `origin` | `tkeriduN/gnucash-se` | this fork (not a GitHub fork, so no "Sync fork" button) |
| `upstream` | `Gnucash/gnucash` | the source that the fork follows |

Branches:

| Branch | Follows | Role |
|---|---|---|
| `future` | `upstream/future` (the coming 6.0) | **working branch**: all features of our own are built here |
| `stable` | `upstream/stable` (5.x) | sync branch against upstream's stable release; no features of our own |
| `feat/…`, `fix/…`, `docs/…`, `chore/…` | `future` | our own work, one branch per change |

The fork is based on `future` because 6.0 (feature freeze 2027-02-07, release 2027-03-28) changes the engine
(KVP only through accessors, less GLib). Code of our own on 5.x would have to be moved in March. `future` is
the default branch of the repository; when 6.0 has been released, the fork follows whatever upstream then
calls its stable branch.

### Syncing with upstream

```sh
git fetch upstream --tags
git switch -c chore/sync-upstream-YYYY-MM-DD future
git merge upstream/future          # merge, not rebase: the branch is shared
# resolve conflicts, build and test (docs/build-environment.md), merge into future
```

The fork's changes are kept small and contained so that the syncs are cheap: files and modules of our own
rather than changes in the middle of upstream's code. Every change in an upstream file is entered in
[`deviations-from-upstream.md`](deviations-from-upstream.md). The directory `gnucash/` (the GTK program) is
not built and is kept identical to upstream. On the sync branches (`chore/sync-upstream-…`) CI also builds
the whole of GnuCash with GTK, as a check that what was taken in still builds and passes upstream's own
tests.

## Book format

A book that has been created or opened in GnuCash SE is an SE book and is used in SE. Ordinary GnuCash must
be able to open it to inspect the contents, but working in the same book in both GnuCash and SE is not
supported. SE stores its data (locks, series, history) in the book's KVP data and sets no feature flag, since
such a flag makes ordinary GnuCash refuse to open the book altogether. Changes that are nevertheless made
outside SE are detected and reported as errors; see
[`design/01-locks-and-numbering.md`](design/01-locks-and-numbering.md).

## Contents of docs/

| File | Contents |
|---|---|
| [`roadmap.md`](roadmap.md) | the fork's goals, decisions and order |
| [`swedish-requirements.md`](swedish-requirements.md) | legal requirements and technical interfaces (BFL, BFNAR, BAS, SIE, VAT, tax return, annual report) |
| [`deviations-from-upstream.md`](deviations-from-upstream.md) | everything the fork changes in upstream's files |
| [`build-environment.md`](build-environment.md) | building and testing the fork |
| [`operations.md`](operations.md) | running the gateway: set-up on a server, sign-in services, local mode, the package, several organisations, backup, the container, upgrading, troubleshooting |
| [`design/`](design/) | designs, one per feature: 01 locks and numbering, 02 correction voucher, 03 processing history, 04 fiscal years, 05 server architecture and measurement, 06 the engine for a server, 07 the command layer, 08 the book host, API v1 and `gcse`, 09 the web client, 10 reports and closing of the books, 11 the gateway and the measurement for checkpoint K1, 12 supporting documents, 13 VAT, 14 SIE import, 15 PDF and mail, 16 invoices, 17 bank import, 18 tax forms (SRU), 19 editions of the chart of accounts, 20 SIE export, 21 real time, 22 sign-in, 23 local mode and packages, 24 organisations and operation, 25 system documentation |
| [`../se/README.md`](../se/README.md) | the directory for server, API and web client, and its licence |

The BAS chart of accounts is used (decision 2026-12-06, see `roadmap.md`): the account templates for BAS 2026
are in `data/accounts/sv_SE/`, beside those of BAS 2019 for companies that come with an older chart. BAS's own delivery in JSON format is licensed and is not used
(`swedish-requirements.md`, section B4).

## Licence

The GnuCash code and the SE module in the engine (`libgnucash/se`): GNU General Public License, version 2 or
version 3 (most files "version 2 or later"); details in `LICENSE` in the root of the repository.

Everything under `se/` (command layer, server, command-line client, web client): GNU Affero General Public
License, version 3 or later; see [`../se/README.md`](../se/README.md). Only free software is used as a
dependency.
