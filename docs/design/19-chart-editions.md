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

## 6. The change

One command: the template, the day, the `etag` of the plan that was looked at, and what was confirmed (the
names to take, the replacements, whether unused accounts of the company's own are hidden).

- The plan is worked out again. If it is not what was looked at, nothing is done (412, as for a SIE import).
- All of it or nothing, in one database transaction, and **one event** in the processing history that says what
  was done, with the template and the SHA-256 of its file.
- In this order: new accounts; names (each with the old name remembered from the day); places and types; what
  is hidden and marked; the vouchers that move balances; the settings (`chart-editions`, `report-layout`).
- VAT boxes and reporting codes of accounts that the company already had are not touched: the suggestions that
  are there for them (design 13 and 18) show what the new chart would give.
- Permission: a new one, `chart.change`, for the administrator and the accountant.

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

## 8. What has not been tried

(Filled in as the step is built.)
