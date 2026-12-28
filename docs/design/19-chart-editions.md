# Design 19 – Chart editions: updating the chart of accounts (step 20)

Status: plan approved 2026-12-26 (step 20 in [the roadmap](../roadmap.md)); being built. What has been built is
under "As built" in each section, and where that differs from the plan above it, "As built" is what holds.
Builds on [design 10](10-reports-and-closing.md) (chart templates, report layouts as data that belongs to the
chart), [design 13](13-vat.md) (codes of an account, suggestions), [design 14](14-sie-import.md) (a plan that is
looked at and then carried out as it was shown), [design 16](16-invoices.md) (rules of invoicing as data) and
[design 18](18-sru.md) (tables of reporting codes).

## 1. What the step builds

A company has the chart of accounts that it was created with, or the accounts that came with it in a SIE file.
BAS publishes a new edition of its chart every year: some accounts are added, some get other names, a few are
taken away. Until now a company stayed with what it had, and a company that moved here with an older chart had
no layout of the reports, no boxes of the VAT return and no reporting codes for the accounts that it lacked.

With this step a company's chart can be **updated to another edition from the first day of a fiscal year**. What
would be done is shown first, group by group, and nothing is done that was not shown and confirmed.

Isak's decisions 2026-12-25:

- **The name that applied then**: reports of an earlier year show an account under the name it had that year.
- One round with steps 18 and 19, built independently.

What follows from the plan:

- **Nothing is guessed.** A changed name is taken or left for each account, or for all at once. An account that
  is no longer in the chart and has been used is kept; which account replaces it is suggested and has to be
  confirmed.
- **An account with vouchers never changes its number**, and two accounts with vouchers are never made one.
- **The older years keep what they had**: their names, their layout of the reports and their rules.
- BAS 2027 was not published when this was built. The mechanism is built and tried with BAS 2019 to BAS 2026,
  and with a company that moved in with a SIE file; a new edition is then data: template files, a line in
  `se/data/charts.json`, and a file of what replaces what.

Not in the step: undoing a change, a change in the middle of a fiscal year, moving the vouchers of one account
to another, and a change to a chart that is not BAS.

## 2. An edition has a date

Today the setting `chart-template` says which template the company's accounts were read from, and everything
that goes with a chart (the layout of the reports, the suggestions for VAT boxes and reporting codes, the rules
of invoicing) is chosen once, for all time, or for all companies of the server.

- `chart-template` stays what it is: **the template that the company began with**. It is never changed.
- A new setting, `chart-editions`, is the list of changes, the oldest first. Each has the day it is in force
  from (the first day of a fiscal year), the template, the SHA-256 of the template file as it was read, and the
  layout of the reports that the company had until then.
- **The edition of a day** is the last one in the list that is in force that day, and before the first of them
  the template the company began with. A company that was never updated has an empty list, and everything is
  as before.
- The day of a change is the first day of a fiscal year that is not closed (section 5).

What is chosen by the edition of a day:

| What | The day |
|---|---|
| The layout of the balance and result reports | The last day of the report. An explicit `layout` in the request goes before, as today |
| The accounts that have a part to play (section 3) | The day of the voucher, or the last day of the period |
| The rules of invoicing | Today: the day the invoice, the payment or the reminder is made (see "As built") |
| Suggestions for VAT boxes and reporting codes | The newest edition: the suggestions are for the accounts as they are now |
| The name of an account (section 4) | The last day of the report; in a list of vouchers, the day of the voucher |

The layout of the reports is the company's own choice (`report-layout`), which can be changed in the settings.
A change of edition sets it to the layout of the new chart and remembers what it was. A report that ends before
the change uses what was remembered, in the same way as a name (section 4): the first edition that begins after
the report's last day says what applied before it.

The command layer knows nothing of the server's catalog. The book host tells it, when the company is opened,
what the server knows of each chart (`Company::set_charts`): its id, its roles, the id of its rules of
invoicing and its layout. The rules of invoicing are given as a set for each id instead of one set for all.

**As built (branch 10, `feat/chart-edition-data`).** `se/core/chart-roles.*`, without the engine, has the
editions as they are kept (one line of text in the setting: `FROM CHART CHECKSUM LAYOUT` for each, a semicolon
between, a hyphen for a part that is empty), `chart_on()` and `layout_on()`. What is not written that way, and
an edition that does not begin after the one before, is left out when the setting is read.
`Company::set_charts()` takes what the server knows of each chart (`chart::Facts`: id, roles, the id of the
rules of invoicing, the layout), and `Invoicing::set_rules_of_charts()` the rules by id; the book host gives
both when it opens the company. `Company::report_layout_on (day)` is what the balance and result reports ask
when the request names no layout. The company says its editions (`chart_editions` in the API, absent for a
company that has the chart it began with), and they are part of its `etag` only when there are any.

Two things differ from the table above:

- **The rules of invoicing are those of the edition that is in force today**, not on the date of the document.
  An invoice is made today for a day that may be in another year, and what it is entered on has to be accounts
  that the company has now; a document that is already issued remembers the accounts that it was entered on,
  so nothing that is made later asks the old rules. Rules whose id the server does not have are the rules for
  all, as for a company whose chart it does not know.
- **A preview of something that would be entered** (a payment, a reminder, a supplier's invoice, the move at
  the end of a period with the cash method) and the register of a bank account show the names of today.

## 3. Roles instead of numbers

The code has account numbers in it: 2650 (the VAT account that a return is settled on), 1650 (the same, as a
claim), 3740 (rounding), 2099, 2019 and 2010 (the equity that the result of the year is carried to, for a SIE
file that does not say) and 8999 (the result of the year). They are BAS numbers, and whether they stay the same
is for BAS to decide. They move to the data of the chart, in `se/data/charts.json`:

```json
"roles": {
  "vat-settlement": "2650",
  "vat-claim": "1650",
  "vat-rounding": "3740",
  "result-of-the-year": "8999",
  "equity-for-the-result": ["2099", "2019", "2010"]
}
```

- A chart entry may have its own `roles`; one that has none has those of the file's `default_roles`.
- The roles of a day are those of the edition of that day. The company's own choices (`vat-settlement`,
  `vat-rounding` in the settings, which name accounts by id) still go before, as today.
- **A fallback stays in the code**, in one place (`se/core/chart-roles.hpp`), with the numbers above: a book
  host that is started without a catalog, and a company whose chart the server does not know, must work as they
  did. The data goes before it wherever there is data.

**As built (branch 10).** `chart::Roles` in `se/core/chart-roles.hpp` is both the fallback and the type. The
catalog reads `default_roles` and each chart's `roles` (a key that it does not know is an error when the server
starts, as is a chart whose `invoicing` names a file that is not there). The VAT return of a period is settled
on the account of the edition that is in force on the period's last day; whether an account *is* a settlement
or a rounding account, for leaving it out of the VAT of a period, is asked of every edition that the company
has had, since what was moved to an account stays moved. The SIE import has the roles of the newest edition.

The rules of invoicing already name accounts by key, with the number as data (`se/data/invoicing/*.json`); a
chart entry says which file goes with it (`"invoicing": "bas-2026"`).

## 4. The names that an account had

An account has one name. When a change of edition gives it another, the account remembers the old one and the
day it stopped applying: a key of its own on the account (`se/earlier-names`), a list of lines, each a day and
the name that the account had **until the day before**, the oldest first.

- `name_at (account, day)`: the name of the first line whose day is after `day`; else the name the account has.
- The list is part of what the processing history watches of an account, added only where there is one, so that
  an account without it is what it was to a history that began before.
- Only a change of edition writes it. Renaming an account by hand changes its name for all time, as before: it
  is the correction of a name, not a new name from a day.
- The API gives the list with the account (`earlier_names`), and the list of accounts shows the name of today.

Where the name of a day is used: the trial balance, the ledger of an account and the general ledger, the
journal and a voucher's lines, the balance and result reports, the VAT report, the rows of the tax form, the
bank reconciliation, and through them every PDF. Reports that span several years (a ledger from 2024 to 2027)
show the name of their last day.

**As built (branch 10).** In the engine: `gnc_se_account_rename_from()`, `gnc_se_account_name_at()`,
`gnc_se_account_get_earlier_names()`, and for the accounts that leave the chart
`gnc_se_account_set_left_chart()`, `gnc_se_account_get_left_chart()` and `gnc_se_account_get_replaced_by()`
(used from branch 11). A new name has to begin after the last one that was given that way; the list has a
limit in bytes. The API calls the day of a line `until`: the first day that the name did not apply. The names
are part of the account's `etag` only when there are any.

## 5. The plan of a change

`se/core/chart-edition.*`, which knows nothing of the engine, is given the company's accounts as they are, the
accounts of the template to change to, the accounts of the template the company has now (when the server knows
it), the file of replacements between the two, and what points at accounts. It answers with a plan. Accounts
are held together **by number**.

| Group | What it is | What is done |
|---|---|---|
| New | In the new chart, not in the company | Created, under the heading that the new chart gives it, with its VAT box and reporting code |
| Name | In both, under different names | The new name, or the company's own kept: chosen for each account or for all. An old name that only differs by beginning with the account's number is the same name |
| Place | In both, under another heading | Moved to the heading of the new chart |
| Type | In both, as another type of account | Changed if the account has no vouchers; else left and listed, for the company to know |
| Gone, unused | In the chart the company has now, not in the new one, without vouchers | Hidden |
| Gone, used | The same, with vouchers | Kept, and marked as not in the chart from the day of the change. A replacement is suggested when the file of replacements has one; taken only if confirmed |
| Back | In the new chart, and marked as not in the chart by an earlier change | The mark is taken away. One that is hidden stays hidden |
| Own | In neither chart | Left as they are |
| To look at | Voucher templates, accounts chosen in the settings of invoicing and VAT, articles, customers and suppliers, bank accounts and unpaid invoices that point at an account that is gone | Listed. Nothing is changed in them |

- When the server does not know the chart the company has now (a company that came with a SIE file), no account
  can be said to be gone: those that are not in the new chart are the company's own. Hiding the unused ones
  among them is offered as a choice of its own.
- **A replacement** means two things: the account that is gone says which account took its place (shown where
  the account is shown), and, for an account of the balance sheet, its balance on the day before the change is
  moved to the replacement by a voucher on the day of the change. The voucher is shown in the plan and created
  with the change. The vouchers of earlier years stay on the old account.
- **The day** is the first day of a fiscal year that is not closed and that begins after every earlier change.
  Vouchers may be there already in that year: they stay on the accounts they are on.
- The file of replacements, `se/data/charts/replacements/FROM--TO.json`, is written by hand from the two charts
  and BAS's lists of changes, which never say what replaces an account that is taken away. Each line has the
  number that is gone, the number suggested instead and a note of why. A file that is missing means no
  suggestions.
- The plan has an `etag` over everything that would be done.

**As built (branch 11, `feat/chart-edition-change`).** `chart::plan()` in `se/core/chart-edition.*` gets a
`chart::Given` and answers with a `chart::Plan`; `chart::settle()` holds what was chosen against the plan and
answers with the work to do, or with the choice that the plan does not allow.

- **What holds accounts together** is a key: the number; for a heading without one, the digits that its name
  begins with (the headings of the older BAS charts are written "10 Immateriella anläggningstillgångar"); and
  without them the name. Such a heading gets its number with the change, whether its new name is taken or not.
- **The balance** of an account that is gone is what stands on it at the end of the day before the change,
  posted or not. The plan shows it for each account; it does not show the voucher itself, which has one line
  for each account that is replaced and one for each replacement.
- **A replacement** has to be an account that is there after the change, no heading, not the account itself,
  and of the same kind (balance sheet or result) as the one it replaces. An account in another currency than
  the company's is neither replaced nor a replacement (422 `chart-edition.replacement-currency`): its balance
  is in that currency, and moving it is a transaction between currencies that somebody has to make. A balance
  is not moved between accounts of different boxes of the VAT return either (422
  `chart-edition.replacement-vat`): it would be VAT of the first period of the year.
- **A free number:** the newer BAS charts write "(Fritt konto 1240 för …)" where a number is free for the company to
  use as it likes. That is not a name to take, and the account keeps what the company calls it.
- **Names** that the list of an account has no room for (3,500 bytes) are refused before anything is done (422
  `chart-edition.names-too-long`); the change can be made with the account's own name kept. Control characters
  in a name that an account had are remembered as spaces.
- **Balances are counted in hundredths**, which is right for the currencies that a company's books are kept in
  here (SEK and EUR).
- **When the day of the change is posted already** (the company posted through it before changing), the plan
  says that balances cannot be moved (`balances_movable`), and a replacement of an account that something
  stands on is refused (409 `chart-edition.balances-posted`). The change can be made without it, and the
  balance moved by hand on a later day.
- **A heading that is gone** is hidden when nothing that shows is left under it.
- **To look at** are voucher templates, the accounts chosen for VAT and for invoicing, articles, customers,
  suppliers and bank accounts. Drafts of invoices and unpaid invoices are not listed: an invoice that is
  issued is posted on the accounts it names, which are kept as they have vouchers, and a draft says so when it
  is issued.
- **The plan's `etag`** is over the day, the template and the SHA-256 of its file, whether the day is posted,
  and every line of the plan with the balances. A voucher that changes a balance of an account that is gone
  makes it another plan.
- **The files of replacements** that are there: `bas-2019-k2--bas-2026-ab-k2.json` and
  `bas-2019-k1--bas-2026-ef.json`. `se/data/test/check-charts.py` (the test `test-gcse-chart-data`) holds them
  against both templates: every account that is replaced is in the older chart and not in the newer, every
  replacement is in the newer, and the accounts with a part to play (section 3) are in the charts that a
  company can begin with.

## 6. The change

One command: the template, the day, the `etag` of the plan that was looked at, and what was confirmed (the
names to take, the replacements, whether unused accounts of the company's own are hidden).

- The plan is worked out again. If it is not what was looked at, nothing is done (412, as for a SIE import).
- All of it or nothing, in one database transaction, and **one event** in the processing history for the
  accounts, that says what was done, with the template and the SHA-256 of its file.
- In this order: new accounts; names (each with the old name remembered from the day); places and types; what
  is hidden and marked; the vouchers that move balances; the settings (`chart-editions`, `report-layout`).
- VAT boxes and reporting codes of accounts that the company already had are not touched: the suggestions that
  are there for them (design 13 and 18) show what the new chart would give.
- Permission: a new one, `chart.change`, for the administrator and the accountant.

**As built (branch 11).** `Company::chart_edition_plan()` and `Company::change_chart_edition()` in
`se/core/gcse-core.cpp`; both see the company through the same function, so that what is done is what the plan
said.

- The change is one command (one database transaction) with the history held, so that all the accounts get one
  event: "The chart of accounts was changed to the template … (SHA-256 …) from …: N accounts added, …". A
  setting that changes (`chart-editions`, `report-layout`) is recorded by itself, as always.
- **One voucher** moves the balances, on the day of the change, with a text that says what it is. It is an
  ordinary voucher, not posted, and can be corrected like any other.
- **`chart-template` is not changed**: it is the chart the company began with. The setting `chart-editions`
  gets a line with the day, the template, the checksum and the layout of the reports that the company had
  until then; `report-layout` becomes the one of the new template. What the server suggests for the boxes of
  the VAT return and for the reporting codes, and the chart that accounts of a SIE file get their types from,
  follow the last edition from then on.
- **Something that the plan should have kept from happening** (an account that is not there, a name that the
  engine refuses) stops the change: nothing of it is kept, the books are read again, and the answer is 503
  `chart-edition.failed`.
- **An account says** when it left the chart and what took its place (`left_chart`, `replaced_by`), beside the
  names it had (section 4).
- Not built: undoing a change. A change that was made by mistake is followed by another one, from a later
  year; the names are remembered with their days, so nothing is lost by it.

## 7. The API, `gcse` and the web client

- `GET /companies/{company}/chart-edition?chart=ID&from=DAY`: the plan.
- `POST /companies/{company}/chart-edition`: the change.
- `GET /chart-templates` says of each chart whether it is one to begin with (`begin_with`). The older editions
  (`bas-2019-k2`, `bas-2019-k1`) are in the list for companies that have them; the web client does not offer
  them to a new company, and the API does not refuse them.
- The company says its editions (`chart_editions`).
- `gcse chart plan|change`.
- The web client: Update the chart of accounts, from the page of the accounts: choose the chart and the year,
  look at each group, choose names, confirm replacements, and see what there is to look at afterwards.

**As built (branch 11).** Two operations, which makes 181 in all, in `se/server/chart-edition-routes.cpp`.

- `GET /companies/{company}/chart-edition?template=ID&from=DAY` (`getChartEditionPlan`, for whoever may read
  the accounts): the plan, group by group, with its `etag`. The parameter is `template`, as in the request that
  reads a chart into an empty company.
- `POST /companies/{company}/chart-edition` (`changeChartEdition`, permission `chart.change`): `template`,
  `from`, `plan_etag`, and the choices `all_names`, `names`, `replacements` and `hide_own_unused`. It takes an
  `Idempotency-Key`, and names the plan in the body, as the other requests that carry out something that was
  looked at; a plan that is no longer the plan is 412.
- The template to change to is one that a company can begin with; an older edition is refused (422
  `chart.template-unknown`). The chart to change from is the one of the last edition, or the one the company
  began with; when the server's catalog does not know it, `from_known` is false.
- `gcse chart plan ID --from DAY` shows the plan. `gcse chart change ID --from DAY [--all-names] [--suggested]
  [--hide-own] [ACCOUNT ...] [GONE=INSTEAD ...]` shows it, asks, and makes the change: a word is the key of an
  account that gets its new name, `GONE=INSTEAD` a replacement, and `--suggested` takes the suggestions that
  the server is certain of.
- The gateway passes both on. Its own list of chart templates says `begin_with` as the book host's does.

**As built (branch 12, `feat/web-chart-edition`).** The page `c/[company]/accounts/edition` ("Update the chart of
accounts"), reached from the page of the accounts by whoever has `chart.change`; what is shown and what is sent
is worked out in `src/lib/chart-edition/plan.ts`.

- **What is chosen first:** one of the charts that a company can begin with (the first that the company does not
  have is chosen beforehand), and the first day of the next fiscal year or of this one (the next is chosen
  beforehand; a year that is closed is not offered). The plan is asked for with a button, and is taken away
  when either choice is changed, so that what is on the screen is always the plan of what is chosen.
- **The groups** are those of section 5, each under its own heading and only when it has something. The
  accounts that are added, those that are hidden and the company's own are counted, with the list behind a
  disclosure, since there can be a thousand of them.
- **Names:** an account that has another name in the chart is **chosen beforehand** to take it, with a box for
  each and one for all; the names that only differ by the number in front are one question. The plan of the
  step said "the new name, or the company's own kept": taking the chart's name is what a company that updates
  its chart most often wants, and every one of them is on the screen with its box.
- **Replacements:** a field for each account that is gone and has vouchers, with the accounts that can be a
  replacement as a list to choose from. The server's suggestion is shown beside the field with its reason and
  is **not filled in**: a button takes it. A replacement that is no account after the change, that is the
  account itself, or that would move a balance on a posted day is said at the field, and the change cannot be
  asked for until it is put right.
- **The change** is asked for in a dialog that says that it cannot be undone, with the key that the plan got
  when it was read, so that asking again after a lost answer changes the chart once. A plan that is no longer
  the plan (412) is read again and shown, and what was chosen is kept where the new plan still has it.
- **Afterwards** the page says what was done, with the voucher that moved balances and the ways to the
  suggestions for VAT boxes and reporting codes.
- **The page of the accounts** says of an account when it left the chart, what took its place and the names it
  had before.
- An account's name is shown without the number that the older charts write in front of it, where the number
  is shown beside it anyway.

## 8. Measured, and what has not been tried

`util/se/chart-measure`, 2026-12-27, in an optimised build through the gateway: a company with BAS 2019 (K2) and
50,000 vouchers over five years on some sixty accounts, updated to BAS 2026 for limited companies (K2) from the
first day of the latest year, with every name taken and every suggested replacement.

| | SQLite | PostgreSQL |
|---|---|---|
| The plan (median of five) | 94 ms | 96 ms |
| The change: 900 accounts added, 380 renamed, 88 moved, 26 hidden, one voucher | 1.5 s | 2.2 s |
| Memory of the book host after loading / at most, with the change | 411 / 424 MB | not known / 371 MB |
| The check of the books afterwards | 1.5 s, nothing found | 1.2 s, nothing found |

| Median of twenty, before → after the change | SQLite | PostgreSQL |
|---|---|---|
| Trial balance, the year before | 2.2 → 4.4 ms | 2.3 → 2.8 ms |
| Balance report, this year | 2.7 → 4.7 ms | 2.4 → 3.9 ms |
| Result report, the year before | 3.9 → 5.8 ms | 3.1 → 4.8 ms |
| General ledger of the bank account (50,000 lines, 200 shown) | 162 → 157 ms | 109 → 112 ms |
| Voucher list, the 50 latest | 4.0 → 2.8 ms | 2.9 → 2.9 ms |
| The accounts | 11 → 39 ms | 8.4 → 36 ms |

The reports take a few milliseconds longer. There are three times as many accounts afterwards, which is the likely
reason; it was not looked into. The trial balance
of an earlier year is the same row by row, with names and amounts, in both.

The memory right after loading was read wrongly with PostgreSQL (20 MB; the reason is in design 17, section 8). The
limit is 750 MB.

The change is one command and holds up the company's other requests while it is made. It is made once a year at
most.

Not tried: BAS 2027, which was not published when this was built; a chart that somebody has changed in many ways of
their own over the years; and a company whose accounts are in several currencies, for which there are only the tests.

## 9. Security review

The web client for the tax return and the change of edition were reviewed before the merge (2026-12-27), by reading
the code. No vulnerability was found. What was noted along the way, and what became of it:

- **A name with a control character, or with more earlier names than there is room for, made the change impossible:**
  the engine refused it in the middle of the change, which was undone and the books read again, every time it was asked
  for. Control characters are now remembered as spaces, and a list that would be too long is refused before anything
  is done.
- **An account that comes back in a later edition was still marked as gone.** It is a group of its own in the plan now
  (section 5).
- **The key of the plan did not cover the names of the company's own accounts**, which are shown and can be hidden. It
  does.
- **A balance could be moved into or out of a box of the VAT return**, and would have been VAT of the first period of
  the year. That is refused (section 5).
- **`gcse sru files`** writes both files or none, readable by the user alone: for a sole trader they hold a personal
  identity number.
- The change takes the permission `chart.change`, and the plan and everything it names are of the company in the
  address. A template is named by its id in the server's catalog and is never a path.
