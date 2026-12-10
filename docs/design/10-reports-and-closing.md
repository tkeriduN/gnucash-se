# Design 10 – chart templates, reports and closing of the books (step 5b)

Status: **built 2026-12-07** (step 5b in [the roadmap](../roadmap.md)); plan approved 2026-12-06. What was
built is under "As built" in each section. Preceded by [design 09](09-web-client.md) (5a) and builds on [design 07](07-command-layer.md) and
[design 08](08-book-host-and-api.md).

## 1. What the step builds

The web client gets what is needed to keep a book the whole year: a chart of accounts from a template,
general ledger, trial balance, journal, balance report, result report, search, posting (locks), correction,
processing history with the check, fiscal years with the closing transfer, and settings.

Decisions by Isak 2026-12-06:

- **The general ledger** is shown one account at a time and as the whole ledger in sequence, account by
  account.
- The reports are called **balance report** and **result report** (balansrapport, resultatrapport). The
  words balance sheet and income statement (balansräkning, resultaträkning) are not used in the program;
  they belong to the annual report, which becomes a module of its own.
- **BAS 2026 is the foundation** (BAS: the standard Swedish chart of accounts). The account templates for
  BAS 2026 are the default when a company is set up. The report layouts for BAS are **data that belongs to
  the chart of accounts**, not code; a company with another chart of accounts chooses another layout.
- By default the reports show **only posted** vouchers; a switch includes the unposted ones.
- Included in the step: journal, search in vouchers, print-friendly reports, comparison with the previous
  year.

Branches, on top of one another: `chore/bas-2026-from-upstream`, `feat/chart-templates`, `feat/report-ledger`,
`feat/report-statements`, `feat/voucher-search`, `feat/web-posting`, `feat/web-history`,
`feat/web-fiscal-years`, `feat/web-settings`.

## 2. Chart templates

### 2.1 The templates

The account templates are GnuCash's own files (`data/accounts/sv_SE/*.gnucash-xea`). BAS 2026 comes in three
versions:

| Id | File | Content |
|---|---|---|
| `bas-2026-ab-k2` | `bas_2026_ab_k2.gnucash-xea` | limited companies that apply K2 (1,280 accounts) |
| `bas-2026-ef` | `bas_2026_ef.gnucash-xea` | sole traders (1,164 accounts) |
| `bas-2026` | `bas_2026.gnucash-xea` | the whole chart of accounts (1,354 accounts) |

In the files BAS's two-digit account groups are heading accounts with the numbers `10`, `19`, `20` …
directly under the root, and the ordinary accounts lie under them. The account classes 1–8 do not exist as
accounts.

Which templates are offered is stated in **`se/data/charts.json`** (id, file under the directory of account
templates, title in Swedish and English, default report layout). The file is installed in
`share/gnucash/se/` and is read by the book host when it starts (`se/server/catalog.cpp`). A new template is
a new entry there, no new code.

### 2.2 Loading

`Company::load_chart(ChartSource)` reads a template into a company whose chart of accounts is empty:

1. The template is parsed with the engine's own reader, `gnc_read_example_account()` (the library
   `gnc-backend-xml-utils`), before anything else. A template that cannot be read changes nothing.
2. Within one command (one transaction in the storage) every account is cloned, parent before child, with
   `xaccCloneAccount()` and gets the company's currency.
3. Account numbers are unique in the command layer. If the template has the same number twice (2087 in the
   whole of BAS 2026) the first is read in and the others are skipped and reported.
4. The settings `chart-template` (the template's id) and `report-layout` (its default layout) are set.

**The processing history.** An account that is added normally gives one event each. A template of 1,300
accounts would give 1,300 events, and as many saves of the book. The engine therefore gets
`gnc_se_history_hold()` and `gnc_se_history_release(book, text)`: in the meantime no accounts are noted one
by one, and when the loading is done all accounts are entered as known and **one** event is written: the
template's id, the file's checksum (SHA-256), the number of accounts and which numbers were skipped. The
checksum makes it possible to show afterwards exactly which accounts were read in.

`Company::create()` with `NewCompany.chart` parses the template before the storage is created (a broken
template creates no company), and then reads it into the newly opened company the same way.

### 2.3 API, `gcse` and the client

| Call | Permission | |
|---|---|---|
| `GET /chart-templates` | `accounts.read` | the templates from `charts.json`, titles in the server's language |
| `POST /companies/{company}/chart` | `accounts.write` | `{template}`; 409 `chart.not-empty` if the chart of accounts has accounts |

`gcse-server create --chart ID` sets the company up with the template; without the flag the chart of accounts
is empty. `gcse chart list` and `gcse chart load ID`.

In the client the page Chart of accounts offers the choice of template when the chart of accounts is empty,
for whoever may change it.

### 2.4 As built (the branches `chore/bas-2026-from-upstream` and `feat/chart-templates`)

- **BAS 2026** came in as cherry-picked commits (the fixes in the Swedish templates and the template loader
  from `upstream/stable`, the templates from the branch of the upstream track), see
  [deviations](../deviations-from-upstream.md), "Picked from upstream in advance". #2380 (account matching) is
  not picked: it touches `gnucash/` and is not needed, since a template is read into an empty chart of
  accounts.
- **The engine:** `gnc_se_history_hold()` and `gnc_se_history_release(book, text)` (`gnc-se.cpp`). The event
  has the type `account`.
- **The command layer:** `ChartSource`, `ChartLoaded`, `Company::load_chart()`, `NewCompany.chart`,
  `data_directory()`. The template's content is checked when the file is read (`read_template()`), that is,
  before any company is created: an account type that is not kept here or an account without a name gives
  `chart.template-invalid`, a file that cannot be read or lies outside the template directory
  `chart.template-unreadable`. `gcse-core` links `gnc-backend-xml-utils`.
- **The book host:** `se/data/charts.json` is installed in `share/gnucash/se/`; `se/server/catalog.hpp/.cpp`
  reads it at start (`--data-dir` points out another directory; if the file is missing there are no templates
  to offer, if it is broken the server does not start). `Config.catalog` and `Config.language`.
  `listChartTemplates` and `loadChart` (201 with `{template, accounts, skipped}`; an unknown template gives
  422 `chart.template-unknown`). The API has 42 operations.
- **`gcse-server create --chart ID`**, `gcse chart list`, `gcse chart load ID`.
- **The client:** the choice is shown on the page Chart of accounts when the chart of accounts is empty and
  the user has `accounts.write`: radio buttons (three choices), the first preselected, and the button Read the
  chart of accounts.
- **Measured** (unoptimised build, create a company and read in the template): BAS 2026 for limited companies,
  1,280 accounts, takes about 1 s in SQLite and 1.7 s in PostgreSQL; through the API into an existing company
  0.4 and 1.2 s respectively.
- **Tests:** `test-gnc-se` (one more test case, 77), `test-gcse-core` (a small test template and a broken one
  in `se/core/test/data/`, copied to the build tree's template directory under `se-test/`; the three BAS
  files are read in against every storage; 34 test cases, 51 through `pg-env`), `test-gcse-http`,
  `test-gcse-server`, `test-gcse-contract` (a company of its own for the template, also in PostgreSQL),
  `test-gcse-cli`, and `tests/e2e/chart.spec.ts`.
- **The whole of BAS 2026** has the account number 2087 twice; the first is read in ("Bunden överkursfond"),
  and the second is reported as skipped in the answer and in the processing history.

## 3. General ledger, trial balance and journal

- **The filter on posted:** the report calls get `posted`. The client sends `posted=true` by default and
  leaves it out when the switch "Include vouchers not posted" is on.
- **The lines of the general ledger** (`LedgerLine`) get what BFNAR (general advice from the Swedish
  Accounting Standards Board, BFN) 2.2–2.3 requires per entry: series, number, order of entry (`sequence`),
  time of entry, whether the entry is posted, and counter accounts. On an account in another currency also
  the amount in the account's currency.
- **The whole general ledger:** `GET …/reports/general-ledger` gives all accounts with entries or a balance
  in the period, in account order, each with opening balance, lines and closing balance. Paged over the
  lines.
- **The journal:** `sort=entered` on the list of vouchers gives the order of entry.
- In the command layer the summing is done by one common pass, `Impl::sum_splits(intervals, posted_only)`,
  on which the trial balance is rebuilt and which the balance report and the result report use.
- **The views** are under `…/reports/`: `ledger` (account, period, opening balance, date, voucher number,
  text, counter account, debit, credit, balance; every line links to the voucher; previous and next account
  from the keyboard; the mode All accounts), `trial-balance` and `journal`.
- **Printing:** a print style sheet hides the shell and the controls, sets a heading (company, report,
  period), repeats the table head and breaks the page between accounts. PDF on the server comes in step 10.
- **The menu** is grouped: Bookkeeping, Reports, Registers, System.

### 3.1 As built (branch `feat/report-ledger`)

- **The command layer:** `Impl::account_ledger()` (opening balance, the period's debit and credit, and the
  lines in order of date and entry; with the filter on posted) is the common pass for
  `trial_balance(from, to, posted_only)`, `ledger()` and the new `general_ledger()`. `LedgerLine` has
  `series`, `number`, `sequence`, `entered`, `posted`, `counter_accounts` (the counter accounts' numbers,
  sorted) and `foreign_amount`; `Ledger` has the period's `debit` and `credit`. `VoucherQuery.by_entry` gives
  the order of entry. (`sum_splits` over arbitrary intervals comes with the balance report and the result
  report.)
- **The whole general ledger:** the cursor is the account's place in the chart of accounts and how many of its
  lines have been given (`12.500`). `limit` counts lines across the page's accounts; an account without
  entries in the period takes the place of one line. An account whose lines do not fit has `more`, and
  continues on the next page with `continued`. The sums always apply to the whole period.
- **API:** `getGeneralLedger`, `posted` on the three report calls (`true` = only posted; left out or
  `false` = everything), `sort=entered` on `listVouchers`. The API has 43 operations.
- **The client:** `src/lib/reports/period.ts` (the period and the switch are in the page's address, so that a
  report can be linked to and reloaded), `report-controls.svelte` (the fiscal years from the API, this month
  and last month, another period with the date fields' short forms, the switch Include vouchers not posted,
  Print), `ledger-table.svelte`, and the views under `src/routes/c/[company]/reports/`. In the general ledger
  Alt+PageUp and Alt+PageDown change account. The lines are fetched 500 at a time; "Read all the lines"
  fetches the rest ahead of a printout.
- **Printing:** `@media print` in `layout.css` and Tailwind's `print:` classes; the sidebar, the page header
  and the controls are hidden, and the report gets a line that says the period and whether unposted vouchers
  are included.
- **The balances of the chart of accounts** (the page Chart of accounts) still count everything that is
  entered, unposted too.
- **Fault that was found:** the layout for a company opened the company in an effect that also read the
  company's details, so that every page asked the server for the company in an endless loop (just over 500
  calls per second) ever since 5a. Fixed (`untrack`), with a test that leaves five views alone and counts the
  calls.

## 4. Balance report and result report

### 4.1 Layouts as data

A **report layout** is a file, `se/data/report-layouts/<id>.json`, installed next to `charts.json`.
For each of the two reports it describes a tree of headings:

- A **leaf** points out accounts, either by number range (`"accounts": ["10-13"]`: all accounts whose
  number begins with 10, 11, 12 or 13) or by account type (`"types": ["asset", "bank"]`).
- `"sign": "credit"` shows a section with reversed sign (liabilities, equity, income).
- `"headings": "chart"` puts the accounts under the chart of accounts' own heading accounts (BAS's two-digit
  groups).
- A **total** without a list sums everything above it (operating result, result after financial items,
  calculated result).
- `"computed": "result"` in the balance report is the period's result, so that the report balances.
- `"rest": true` is the section **Other accounts**: everything that no leaf points out ends up there. If the
  file lacks such a section the command layer adds it. No account with a balance ever falls outside the
  report.

Two layouts come along: `bas-2026` (BAS's account groups: 10–13, 14–19, 20, 21, 22, 23, 24–29; 30–39,
40–79 with sublevels, 80–84, 88, 89) and `by-type` (by account type and the chart of accounts' own
headings, for any chart of accounts whatever). Whether an account belongs to the balance report or the result
report is always decided by the account type; the layout only decides where in the report it stands.

The company chooses its layout with the setting `report-layout`. The chart template sets the default.

### 4.2 The reports

`GET …/reports/balance` and `…/reports/result` with `from`, `to`, `compare=previous-year`, `posted` and
`layout`. The answer is columns and flat rows (heading, account, total, computed row; with level).

| Report | Columns |
|---|---|
| Balance report | opening balance, period, closing balance; with comparison also the closing balance one year earlier |
| Result report | period, year to date in the fiscal year; with comparison also the same two for the year before |

The voucher for the result for the year (the closing transfer) is marked when it is created, so that the
result report can show the result before the transfer also after it has been made.

### 4.3 As built (branch `feat/report-statements`)

- **The file format** (`se/data/report-layouts/bas-2026.json`, `by-type.json`): `format`, `id` (= the file
  name), `title` and the lists `balance` and `result`. A part is one of five kinds, decided by which keys it
  has: `children` (group), `accounts` or `types` (accounts), `rest`, `computed: "result"` and `total`.
  `sign: "credit"` applies to the part and everything under it. An unknown key is refused, so that a
  misspelling does not silently change a report.
- **Check:** `gcse::check_layout()` (unique ids, valid ranges and account types, at most one rest part,
  the result row only in the balance report). The book host reads all files in `report-layouts/` at start
  (`Catalog`) and does not start with a layout that cannot be used.
- **The command layer:** `LayoutNode`, `ReportLayout`, `ReportQuery`, `Report` with `ReportColumn` and
  `ReportRow`; `Impl::sum_splits()` sums every account over a set of time spans in one pass;
  `Impl::report()` lays out the report. An account is placed under the first part that points it out. A
  heading row carries the sum of what stands under it. The chart of accounts' own heading accounts are used
  as subheadings when the part has `headings: "chart"` and the accounts under the part have different
  heading accounts (if all have the same, the heading would be said twice). If the layout lacks a rest part,
  "Other accounts" is added last.
- **The balance report** always has the row for the result that has not been transferred: the sum of all
  income and expense accounts up to the column's date, with the transfer vouchers counted in. `difference` is
  the sum of everything in each column and is zero when the book balances.
- **The result report** does not count vouchers marked as closing transfer
  (`gnc_se_trans_mark_result_transfer()`, the key `se-result-transfer`). In the BAS layout the accounts
  8990–8999 stand after the total Calculated result, for whoever has transferred the result by hand.
- **The comparison** moves the period one year back (`g_date_subtract_years`); the year-to-date column then
  begins at the start of the fiscal year in which the moved period begins.
- **The company:** `report_layout` and `chart_template` in `Company`; `report_layout` in `CompanyChange`
  (422 `report-layout.unknown` for a layout that does not exist). Without a choice, or with a choice that no
  longer exists, `by-type` is used.
- **API:** `getBalanceReport`, `getResultReport` (`from`, `to`, `posted`, `compare=previous-year`,
  `layout`) and `listReportLayouts`. The API has 46 operations.
- **The client:** `statement.svelte` is both views. The switches Compare with the year before and Show
  accounts are in the address with the period. The choice of layout comes with the settings (section 9).

## 5. Search

`listVouchers` gets `text` (the voucher's text and the lines'), `voucher` ("A 12" or "12") and `amount`.
A search field in the list of vouchers reads what is typed as a voucher number, an amount or text.

**As built (branch `feat/voucher-search`).** `VoucherQuery.text` (case-insensitive, in the voucher's text
or a line's), `.voucher` (series and number, or only a number for all series; the wrong form gives
`voucher.number-invalid`) and `.amount` (a line with that amount, debit or credit). They work together with
the other selections. In the client `src/lib/vouchers/search.ts` reads the field: `#12` is number 12 in any
series whatever; a series and a number (`A 12`, `A12`) is a voucher number **only if the series exists in
the company**, so that "Faktura 12" (invoice 12) and "Februari 1" (February 1) are searched as text; only
digits is an amount; everything else is text. Below the field it says how what was typed was read. The
search is made when the field is left or with Enter. (Along the way the link to a voucher in the list was
fixed: its spoken name did not contain the visible text, WCAG 2.5.3.)

## 6. Posting and correcting

- **Post** (`…/posting`): posted through, overdue vouchers, date, the plan (series, period, count, first
  number), and a confirmation that says that it cannot be undone. If something has changed since the plan
  was shown (412) the plan is read again.
- **Correction:** the button Correct on a posted voucher (date, reason, and whether a copy to put right is
  to be created). The voucher page shows the links corrects, corrected by and replaces, time of entry and
  signature.

### 6.1 As built (`feat/web-posting`)

No change in the server or the API: everything was there since step 4.

- **Post** (`routes/c/[company]/posting`): the state from `GET …/lock` (posted through, overdue with the
  number of cash and other and the date of the oldest). Whoever has `posting.lock` gets the date field
  (default: the last day of the previous month if it is not already posted; the short forms from voucher
  entry), the button "Show what is posted" and the plan from `GET …/lock/plan` as a table (series, period,
  count, first to last number). The posting is done with the plan's `plan_etag` after a confirmation dialog in
  which Cancel has focus. If the server answers 412 a message and the new plan are shown; nothing is posted
  until it is confirmed. `lock.refused` is shown with the engine's own reason. Afterwards the company is read
  again (`company.open`), so that the overview and voucher entry see the new lock date. Other roles see the
  state but nothing to post with, and the menu item is not shown.
- **Correction** (`correction-dialog.svelte`): the button Correct is shown on a posted voucher for whoever
  has `posting.correct`, and not if the voucher already has a correction. The dialog asks for date (default
  today's), reason (required) and whether a copy to put right is to be created. Errors on the date (e.g.
  `voucher.date-locked`) are shown in the field. Afterwards the copy is shown if it was created, otherwise
  the correction voucher.
- **The voucher page** shows the time of entry (in the viewer's time), and the links Corrects, Corrected by
  and Replaces with the other voucher's number (or "not posted") and date, as well as reason and signature.
  The links are also shown above the editing of an unposted correction or copy. The vouchers pointed at are
  fetched one by one (at most three calls).
- **The overview** shows a notice about overdue vouchers and shortcuts (new voucher, post, general ledger,
  balance report, result report) according to what the role may do.
- Deviation from the plan: none. Not done: a link from the original to the copy ("replaced by"); the API has
  only the pointer in the other direction.
- Tests: `tests/e2e/posting.spec.ts` (5 test cases: the overview, posting from the keyboard, a stale plan,
  correction with a copy, the reader role), with axe and the screenshots `overview-overdue`, `posting-plan`,
  `posting-confirm`, `correction-dialog`, `voucher-corrected`.

## 7. Processing history and check

`order=desc` on `listHistory`; the view shows the latest first. The button Check the books (`books.verify`)
shows what the check finds, with a link to the voucher.

### 7.1 As built (`feat/web-history`)

- **API:** `order` (`asc`, `desc`) on `listHistory`; the cursor continues in the order it was given in.
  `Company::history(limit, after, descending)`. The number of calls is unchanged (46).
- **The view** (`routes/c/[company]/history`, the menu group System, the permission `history.read`): a table
  with number, time (in the viewer's time), signature, event and description, the latest first, 50 at a time
  with "Show more" (focus is moved to the first new row). The event type (`lock`, `correction`, `account`,
  `settings`, `fiscal-year`, `template`, `tax-table`, `check`, `start`, `program`) is shown with the client's
  words; an unknown type is shown as it is. The description is the engine's text, in the company's language,
  as it was written.
- **The check:** the button Check the books (`books.verify`) calls `POST …/verify`. The result is shown
  above the table and gets focus: either that nothing was found, or a list in which every fault has the
  client's text for the code, series, period and number when they are there, and a link to the voucher when
  the fault concerns one. The history is read again afterwards, since what is found is entered there.
- The clerk does not have `history.read` and does not see the menu item; the reader sees the history but not
  the check.
- Not done: filters on event type or time, and `gcse history` has no flag for reverse order.
- Tests: `the_history_is_read_in_pages` (both directions), `test-gcse-http`, the contract test;
  `tests/e2e/history.spec.ts` (3 test cases) with the screenshots `history` and `history-check`. The faults in
  the check's list are not tried in a browser (they cannot be brought about through the API).

## 8. Fiscal years

A list (key, first and last day, laid up or worked out, closed by whom), lay up or extend, voucher for the
result for the year, close the year with confirmation.

### 8.1 As built (`feat/web-fiscal-years`)

No change in the server or the API.

- **The view** (`routes/c/[company]/fiscal-years`, the menu group Registers, the permission
  `fiscal-years.read`): a table with year (key), first and last day and state (laid up, closed and by whom).
  `GET …/fiscal-years` gives only years that are laid up; before any year is laid up the page says that the
  years are counted from the day the fiscal year begins. (A year with `stored: false` would be shown as
  "Worked out" with the button Lay up.)
- **Lay up** (`fiscal-years.write`): a dialog with first and last day. The suggestion is the year after the
  latest, or, when there is no year, the fiscal year that today's date lies in. **Change the last day** is
  there on the year most recently laid up as long as it is not closed (the first day is then locked in the
  dialog); it is the same call (`POST …/fiscal-years`). The engine's reason is shown on a refusal
  (`fiscal-year.refused`), e.g. longer than 18 months.
- **The year's result:** on a year that has ended and is not closed. The dialog asks for result account (only
  income and expense accounts are offered), equity account (only such) and text (default "Result of the year
  <year>"). No account numbers are preselected: that would be to hard-code a chart of accounts. Afterwards a
  notice is shown with a link to the voucher, which is unposted until the year is closed.
- **Close the year:** only on the oldest year that is not closed, and only when it has ended (the engine
  requires that order). A confirmation dialog with Cancel in focus; afterwards it is said how many vouchers
  were posted, and the company is read again so that the lock date is right in the rest of the client.
- Tests: `tests/e2e/fiscal-years.spec.ts` (3 test cases: lay up and move the last day, the result for the
  year and closing, the reader role), the screenshots `fiscal-years` and `fiscal-year-result`.

## 9. Settings

The company's details (name, organisation number, default series, deferral rule), series, report layout.
Currency, language and the start of the fiscal year are shown but not changed.

### 9.1 As built (`feat/web-settings`)

No change in the server or the API.

- **The view** (`routes/c/[company]/settings`, the menu group System, the permission `company.read`).
- **The company** (`company.write`, that is, the administrator): name, organisation number, the series that
  is suggested, deferral rule (by month or quarter) and report layout (from `GET /report-layouts`).
  `PATCH /companies/{company}` is sent with `If-Match` and contains only what has changed. If the server
  answers 412, what applies now is shown and a message that someone else has made a change in the meantime;
  nothing is overwritten. After saving the company is read again, so that the name and the lock rules are
  right in the rest of the client. The form says when there are unsaved changes and can be reset. Other roles
  see the details as text.
- **Settled when the books were set up:** currency, language, the start of the fiscal year and the chart
  template are shown without being changeable.
- **Voucher series:** a table (code, description, numbering, which one is suggested) and the dialog Add a
  series (code, description, numbering per fiscal year or running). The code is rewritten in capitals.
  `series.exists` and `series.code-invalid` are shown in the field.
- Not done: changing or removing a series (the API does not have it), and settings for users and roles (the
  gateway's business, step 6).
- Tests: `tests/e2e/settings.spec.ts` (4 test cases: new series, changed details, a change by someone else in
  the meantime, the reader role), the screenshot `settings`.

## 10. What is not included

K2 layout, annual report, SRU and VAT (steps 8, 19, 21); PDF on the server (10); SIE (9, 12);
change stream in the client (13); editing of report layouts in the interface; switching between yearly
editions of BAS (20); a full sync with upstream.
