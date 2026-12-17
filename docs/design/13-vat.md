# Design 13 – VAT (step 8)

Status: plan approved 2026-12-17 (step 8 in [the roadmap](../roadmap.md)); built branch by branch. What has
been built is under "As built" in each section, and where that differs from the plan above it, "As built" is
what holds. Builds on [design 01](01-locks-and-numbering.md) (locks), [design 02](02-corrections.md)
(corrections), [design 07](07-command-layer.md) (registers) and
[design 10](10-reports-and-closing.md) (reports, data that belongs to the chart of accounts).

## 1. What the step builds

Which box of the VAT return (momsruta) and which reporting codes an account belongs to; the VAT report for a
period; reporting the period, which posts it and moves the VAT to the settlement account; and the file that is
uploaded in Skatteverket's e-service (eSKD). The rules are in [the requirements](../swedish-requirements.md),
section D.

Isak's decisions 2026-12-17:

- **Reporting a period posts it**: everything through its last day is locked in the same step.
- **The transfer** to the settlement account (2650) is shown beforehand and made by itself in the same step.
- **Reporting codes** (SRU codes) are kept, shown and changed. Filling them in for the user comes with step 19.

Not in the step: Skatteverket's API (it needs an agreement), the EC sales list (periodisk sammanställning),
the One Stop Shop, PDF. Nothing is sent to Skatteverket by the program.

## 2. Boxes and codes of an account

| What | Where |
|---|---|
| The boxes: number, element in the file, section of the form, sign, titles | `se/core/vat.cpp`. The rules of section 5 speak of them by number, so they are code and not data |
| The box of an account, the slot `se-vat-box` | the account. At most one; box 49 is worked out and belongs to no account |
| The reporting codes, the slot `se-reporting-code` | the account. Letters and digits, several with a space between, as a SIE file may have several `#SRU` for an account |
| Which box an account of BAS 2026 belongs to by its number | `se/data/vat/bas-2026.json`, data that belongs to the chart, named by `se/data/charts.json` |

- **The box decides**, never the name of the account or a rate. When the rate of a kind of goods changes, as
  for food from April 2026 through 2027, other accounts are used and nothing here has to change.
- A change is recorded in the processing history as a change of the account. An account without codes is
  written there as it was before there were any, so that an older book gets no entries by being opened.
- **A new company** gets the boxes with its chart of accounts, in the same entry in the history.
- **A company that has a chart already** is given suggestions: the accounts whose box differs from that of
  their number. Nothing is set until someone has looked at them and chosen which to accept.
- There is no official table from BAS account to box. The suggestions are worked out from the names of the
  accounts and Skatteverket's description of the boxes. Where that does not settle it the account gets no
  box, and the file says why (`left_out`): deferred VAT, the settlement account, OSS, freight that follows
  what was sold, purchases that are exempt.
- Box 07 is sales less what the goods cost (3211 and 4211). Accounts for a negative margin are left out, since
  a negative margin is reported as 0.

### 2.1 As built (`feat/account-codes`)

- `gnc_se_account_get/set_vat_box()` and `gnc_se_account_get/set_reporting_code()` in the SE module;
  `Account`, `NewAccount` and `AccountChange` have `vat_box` and `reporting_code`;
  `Company::vat_box_suggestions()` and `accept_vat_boxes()`, the latter one entry in the history that lists the
  accounts; `ChartSource::vat`; `Catalog::vat_for_chart()`.
- `test-gcse-vat-data` holds the data against the three charts: each account whose name speaks of VAT has a
  box or a reason, the rate in the name agrees with the box, and each account that is named exists.

## 3. Periods

The company chooses month, quarter, year (its fiscal year) or none, and the date from which VAT is reported
here. Both are settings, and so is whether the taxable amount is above 40 million, which changes the due date
for months. A period is known by its last day; Skatteverket writes it YYYYMM, the last month.

The due date is shown for months and quarters, as in the requirements, section D3. For a full year it depends
on the form of the company and on trade with other EU countries, and the page says so instead of giving a date.
A due date on a Saturday, a Sunday or a holiday is not moved to the next weekday; the date shown is then early
and never late.

## 4. The report

For each box: what its accounts come to in the period, with the sign of the box, and the accounts under it. The
amount to declare is whole kronor with the öre dropped, also for a negative amount. For tax that follows from
SFF ch. 22 § 1 ("så att öretal faller bort"); for taxable amounts no rule has been found, and they are treated
the same. Box 49 is worked out from the amounts to declare: 10–12, 30–32 and 60–62 less 48.

**What is left out:**

- **Transfers.** A voucher that moves VAT to the settlement account would take the period's VAT back to
  nothing. Those the program makes are marked. One made by hand, or imported, is known by its lines: all of
  them are on accounts with a box for VAT (10–12, 30–32, 48, 60–62), on the settlement accounts (the chosen
  one, 2650, 1650) or on the one for rounding (the chosen one, 3740), with at least one of each of the first
  two. They are listed under the report.
- **Vouchers that belong to another VAT period** (section 6.2) are counted there and not by their date.

The report takes its sums from the registers of design 07 section 9, where these two are kinds of their own
beside "posted" and "carries the year's result".

### 4.1 As built (`feat/vat-report`)

- `se/core/vat.*` has the rules: boxes, periods, due dates, dropping the öre, Skatteverket's checks and the
  file. It knows nothing of the engine or of a company, and is tested by itself with the examples on
  Skatteverket's page (`test-gcse-vat`).
- The SE module has the two marks on a voucher, `se-vat-transfer` and `se-vat-period`, each with a period as
  its value ("202603"). They are set while the voucher is preliminary. Once it is posted the guard protects
  them, and the checksum of the voucher covers them; it does so only where they are set, so that the checksums
  of all other vouchers are what they were. A correcting entry of a transfer is marked as one too.
- The registers have two kinds more, and a set with the vouchers of those kinds. What an account is to a
  transfer (VAT, settlement, rounding) is looked up once. When a box, the number of an account or a chosen
  account changes that, the registers are built anew.
- The settings are part of the company's details (`CompanyInfo::vat`): period, start, whether the taxable
  amount is above 40 million, and the two accounts. If a period is chosen without a start, it is the first
  month of the fiscal year that it is today.
- Remarks of our own are `tax-without-box` (accounts 261–264 except the deferred ones, whose fourth digit is
  8), `sales-without-box` (income accounts in class 3 except 37, 38, 396 and 397) and `preliminary`.

## 5. Checks

Skatteverket checks a return in two ways (service description of the VAT return API, section 4.1.1.5). The
formal checks stop it from being signed, and here they stop the period from being reported: FK001–FK006 (an
amount in one section of the form needs one in the other) and FK009 (box 49 agrees). The reasonableness
checks are warnings: RK002–RK009 and RK011.

Warnings of our own: amounts on accounts for VAT that have no box, sales on accounts that have none,
preliminary vouchers in the period, and an earlier period that has not been reported.

## 6. Reporting

### 6.1 A period for the first time

One command, all or nothing, made from a plan that was looked at: the plan's etag is sent along, and if
anything has changed since, the command is refused.

1. The transfer is made with the last day of the period: each VAT account is emptied, box 49 goes to the
   settlement account and the öre to the account for rounding. If that day is already locked, it is dated the
   first open day. What a transfer made by hand in the period has moved already is not moved again, and the
   transfer can be left out altogether.
2. Everything through the last day is locked (design 01).
3. The amounts are saved with who, when and the SHA-256 of the file, in one slot per return
   (`se-vat-return:…`) and in the processing history. The file is made again from what was saved, the same
   byte for byte.

A period that has not ended is not reported. One without any VAT can be: the file then says 0.

The program knows that a file was made, not that it was signed. The page says that the return is filed only
when it has been uploaded and signed at Skatteverket.

### 6.2 What is found afterwards

The period is locked, so what puts it right has a later date. Skatteverket wants it in the period it belongs
to. A voucher can therefore say that it **belongs to a VAT period** that has been reported (`se-vat-period`).
It is set while the voucher is preliminary and cannot be changed after that. The report of that period then
differs from what was reported, which is shown, and a **correcting return** is made: a whole new file, and a
transfer of the difference. The vouchers it takes in are to be posted first. Earlier returns are kept.

### 6.3 As built (`feat/vat-returns`)

- The SE module keeps the returns: `gnc_se_book_add_vat_return()` gives the next number of the period and
  enters an event of the type `vat` in the processing history, whose text ends with the SHA-256 of the file.
  What is in a return is the command layer's: the kind and the days of the period, when and by whom, the
  organisation number, the voucher that moved the VAT, and the amounts. A return is at most 3,500 bytes.
- The voucher that a return made cannot be changed or deleted while it is preliminary (it is when the period was
  posted already); it is posted as it is, and corrected after that. Any other voucher with the mark loses it when
  it is changed: its lines say whether it still moves VAT. If a transfer has been taken back by a correction, the
  VAT is moved by hand, since the period has nothing new to report.
- A correction of a voucher that was said to belong to a period belongs to the same one, unless it is told
  otherwise.
- The etag of the `filing` covers the amounts, the transfer and which vouchers would be posted. If the posting
  stops on the way, nothing of the command is kept and the books are read again from the storage.
- `Company::vat_report()` with the preliminary vouchers has a `filing`: the transfer that would be made, its
  date, how many vouchers would be posted, what stands in the way, and an etag. `Company::file_vat_return()`
  makes the same report again and refuses with `conflict` if the etag is not the same.
- What stands in the way: the period has not ended, the books say what was reported already, a voucher that
  was moved to the period is not posted, the posting is refused, an account for the transfer is missing, the
  books are not in kronor, the organisation number is missing, or a check of Skatteverket's that stops.
- The transfer empties what is left on the VAT accounts after the transfers that are there. The first one and
  the one of a correcting return are therefore the same calculation.
- A period that has been reported keeps its days and its kind, also if the company chooses other periods later;
  the others are laid out around it. The day that VAT is reported from cannot be changed any more.
- The state of a period is `open`, `reported` or `changed`. It is `changed` when the books, preliminary
  vouchers included, would declare something else than the last return did.
- Only a period that has been reported can be given to a voucher, or to a correction. Other vouchers go by
  their date.
- The check of the books makes the file of every return again and holds it against the SHA-256, and the
  returns against the processing history (`vat-return-changed`).

## 7. The file

From Skatteverket's page on the file: ISO 8859-1, `<eSKDUpload Version="6.0">`, no DOCTYPE, `OrgNr` with a
hyphen, `Period` as YYYYMM, whole kronor with a minus sign directly before a negative amount, empty boxes left
out, `MomsBetala` always there. The elements are in the order of the page's table. The page's own examples are
not all in that order, so it seems not to matter, but **only an upload in the e-service can tell**; that is yet
to be done.

## 8. The API and `gcse` as built (`feat/vat-api`)

Seven operations, 80 in all. They are under `/companies/{company}/vat`:

| Operation | What | Permission |
|---|---|---|
| `GET …/boxes` | The boxes of the return, in the order of the file | `accounts.read` |
| `GET …/suggestions` | Accounts whose numbers suggest another box than they have | `accounts.read` |
| `POST …/suggestions` | Give the accounts that are named those boxes, with the `etag` of what was looked at | `accounts.write` |
| `GET …/periods` | The periods, how each stands, and the returns that were made | `reports.read` |
| `GET …/periods/{period}` | The report; with the preliminary vouchers also `filing`, what reporting would do | `reports.read` |
| `POST …/periods/{period}/returns` | Report the period, with the `etag` of the `filing` | `posting.lock` |
| `GET …/periods/{period}/file` | The file of a return, or a draft | `reports.read` |

- A period is named by its year and last month, `202603`, which is what the file calls it.
- What is declared is whole kronor and has its own type of text, without decimals.
- The rest is new fields: `vat_period`, `vat_start`, `vat_above_40_million`, `vat_settlement_account` and
  `vat_rounding_account` of the company, `vat_box` and `reporting_code` of an account, `vat_period` and
  `vat_transfer` of a voucher, `vat_period` of a new voucher and of a correction.
- `gcse vat periods|report|file|return|suggest`. `gcse vat return` shows what would be done and asks before it
  does it, unless it is given `--yes`, as `gcse lock run` does.

## 9. The web client as built (`feat/web-vat`)

| View | What it does |
|---|---|
| **Moms** (`/vat`) | The periods, the latest first: when each is due, how it stands, what it comes to. Says what is missing: the choice of a period, boxes that are suggested and not set |
| A period (`/vat/{period}`) | The boxes under the parts of the form, with their accounts and links to the general ledger; remarks, transfers, vouchers moved here; reporting; the returns and their files |
| **Momsrutor** (`/accounts/vat-boxes`) | The suggestions beside what the accounts have. Accounts without a box are ticked from the start, those that were given another one are not. Below are the accounts that get no suggestion, with the reason |
| Chart of accounts | Box and reporting code, as columns and in the form |
| Settings | How often VAT is reported and from when, and the accounts for the transfer |
| A new voucher, a correction | "Belongs to the VAT period", only when a period has been reported |
| Overview | The period to take care of next, and when it is due |

- The report shows what is posted, with a switch for preliminary vouchers, like the other reports. What would
  be reported counts them always. The page therefore reads the report twice, and the part about reporting goes
  by the one with everything in it.
- A correction of a voucher that has anything in a box, dated in a period that has been reported, suggests
  that period. It can be taken away.
- The dialog says what is to be paid, how many vouchers are posted, through which day the books are locked, and
  the lines of the transfer. The focus is on "Cancel".
- That the return is filed only when the file has been uploaded and signed at Skatteverket is said in the
  dialog, after it is done, and under the list of returns.
- The holidays that move a due date are not worked out; the page says so.
- The voucher without a transfer (`without_transfer`) is in the API and `gcse` only.

## 10. Measured

2026-12-17, optimised build, SQLite, with 50,000 vouchers over five years, 1,300 accounts (131 of them with a
box) and VAT by the month (`gcse-bench queries`). Median and 95th percentile in milliseconds:

| | Lines spread evenly | Half of the vouchers on one account |
|---|---|---|
| Trial balance for a year, to compare with | 6.5 / 9.4 | 6.1 / 6.9 |
| VAT report for a month | 13 / 16 | 8 / 10 |
| Overview of the periods, 60 of them | 42 / 56 | 38 / 56 |

The report costs about twice the trial balance and not the same, since it also looks at what is not posted and
at the periods before it. The overview works out every period in one go. Both are below the 100 ms that others
may have to wait (design 05, section 7). The load test through the gateway does not include VAT.
