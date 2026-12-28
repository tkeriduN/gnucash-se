# Design 18 – Tax forms: the accounts in the income tax return (step 19)

Status: plan approved 2026-12-26 (step 19 in [the roadmap](../roadmap.md)); being built. What has been built is
under "As built" in each section, and where that differs from the plan above it, "As built" is what holds.
Builds on [design 04](04-fiscal-years.md) (fiscal years), [design 10](10-reports-and-closing.md) (reports, data
that belongs to the chart of accounts), [design 13](13-vat.md) (codes of an account, suggestions, a return that
is saved) and [design 15](15-pdf-and-mail.md) (PDF).

## 1. What the step builds

A company's income tax return has a part that is the books put in Skatteverket's rows: the balance sheet and the
income statement, each row with a field code (an SRU code). An account has had a place for such a code since
step 8, but nothing filled it in and nothing used it. With this step the codes are filled in, the rows are
worked out for a fiscal year and checked, and they are written as the two files that Skatteverket's file
transfer takes.

Isak's decisions 2026-12-25:

- **Only the accounts**: for a limited company the form INK2R (pages 2 and 3 of Inkomstdeklaration 2), for a
  sole trader the rows B1–B16 and R1–R11 of the form NE. The tax adjustments (INK2S, NE from R12) are made at
  Skatteverket.

The rows are worked out by a procedure of their own, as the VAT report is, and not by the layout of the balance
report: the rows are Skatteverket's, and the code of each account decides.

Not in the step: the first page of INK2, INK2S, NE from R12 on, working out the tax, partnerships (INK4),
associations and foundations (INK3), the simplified annual closing of a sole trader (K1), and Skatteverket's
API for Inkomstdeklaration 2–4. Nothing is sent to Skatteverket by the program.

## 2. What Skatteverket takes

From Skatteverket's page "Teknisk information om filöverföring", which has replaced the brochure SKV 269 since
2024, from the field tables for the period 2026P4 and the list of value types that come with them
(`_Nyheter_from_beskattningsperiod_2026P4.zip`), and from their guidance on how the return is filed.

**Two files.** `INFO.SRU` says who sends, `BLANKETTER.SRU` holds the forms. ISO 8859-1; a record is a line that
begins with `#`; at most 5 MB.

| File | Records, in this order | Notes |
|---|---|---|
| `INFO.SRU` | `#DATABESKRIVNING_START`, `#PRODUKT SRU`, `#SKAPAD`, `#PROGRAM`, `#FILNAMN BLANKETTER.SRU`, `#DATABESKRIVNING_SLUT`, `#MEDIELEV_START`, `#ORGNR`, `#NAMN`, `#ADRESS`, `#POSTNR`, `#POSTORT`, `#KONTAKT`, `#EMAIL`, `#TELEFON`, `#MEDIELEV_SLUT` | Mandatory: `#PRODUKT`, `#FILNAMN`, `#ORGNR`, `#NAMN`, `#POSTNR`, `#POSTORT`. If the file or one of them is missing, everything is rejected |
| `BLANKETTER.SRU` | For each form: `#BLANKETT`, `#IDENTITET`, `#NAMN`, then `#UPPGIFT` in any order, `#BLANKETTSLUT`. Last in the file: `#FIL_SLUT` | A field code at most once in a block; a record without a value is not sent |

- **The number** is twelve digits everywhere: a personal identity number with its century, an organisation
  number with `16` before it (556000-0100 is `165560000100`).
- **`#BLANKETT`** names the form and the period: `INK2R-2026P4`, `NE-2026P4`. **`#IDENTITET`** is the number, the
  day and the time that the block was made: `#IDENTITET 165560000100 20270115 101500`.
- **The period** follows the last day of the fiscal year: P1 January–April, P2 May–June, P3 July–August,
  P4 September–December, of the year that the day is in. The field tables are published for a period.
- **Amounts** are whole numbers without leading zeros, a negative one with `-` first. The type `Numeriskt_A` is
  from −999 999 999 999 through 999 999 999 999, `Numeriskt_B` from 0. Whole kronor: the öre are dropped, as
  in the VAT return.
- **The sign of the form holds.** The table says for each field whether the form prints `+` or `-` before it,
  or nothing (`*`). A cost in a `-` field is sent as a positive amount, and an amount is negative only when it
  goes against the sign of the form.
- **Blocks stand by themselves**: "Något samband mellan blankettblocken förekommer inte." A block that is sent
  again with a later day replaces the earlier one, and a correction is always a whole block.

**What the accounts alone are worth at Skatteverket** differs between the two forms of company.

- **A sole trader:** the file is imported in the e-service Min inkomstdeklaration (Bilagor, Enskild
  näringsverksamhet, Importera), and what is not done is completed there. This is what the step is for.
- **A limited company:** the file transfer takes a block INK2R by itself, but Skatteverket's guidance says that
  all three parts of Inkomstdeklaration 2 are always filed, that a file is sent when the whole return is done
  in the program that makes it, and that what was sent by file cannot be seen or changed in an e-service. That
  the rest can be filled in at Skatteverket after INK2R has been sent by file **is not established**. The step
  therefore gives a limited company the rows as a report, as a PDF and as a file, and says on the page what the
  file holds and what it does not. The rows with their field codes are what is typed in, or read in, wherever
  the rest of the return is made. A file that is a whole return needs INK2 and INK2S as well, with a form for
  the rows that do not follow from the books; that is a step of its own if Isak wants it.

## 3. The form of the company

A company gets a setting for what it is: a **limited company** (aktiebolag) or a **sole trader** (enskild
firma). Nothing else has a form here yet.

- It is suggested, never set by itself: from the organisation number (a number of a legal person that begins
  with 5 is a limited company, a personal identity number is a sole trader) and from the chart of accounts the
  company started from. Where the two disagree nothing is suggested.
- A company without a form gets no rows, and the page says why.
- A sole trader's fiscal year is the calendar year, so its form is always of P4.

**As built (`feat/sru-forms`).** The setting is `legal-form` in the books and `legal_form` of the company in the
API and in `gcse company set --legal-form`: `limited-company`, `sole-trader`, or nothing. It is not only
suggested: a company that is made is taken to be what its number and its chart say, unless
`gcse-server create --legal-form` says otherwise, and a company without a form that reads a chart of accounts
is taken to be it then. The chart brings the codes of one form, so the form has to be known when it is read.
What was taken is in the processing history, and anyone who may change the company's settings can change it or
take it away. A company from before this step has none until somebody chooses. Any other value is refused
(`company.legal-form-unknown`). The rule is `sru::suggested_legal_form()`.

## 4. Fields and codes

| What | Where |
|---|---|
| The fields of a form for a period: code, row of the form, type, sign, part, titles; which pairs of fields are one row; which fields hold the first and the last day of the year and the result | `se/data/sru/forms/`, one file per form and period that the tables were read for |
| Which field an account of BAS 2026 belongs to by its number, for each form; which accounts somebody should look at, and why | `se/data/sru/`, data that belongs to the chart, named by `se/data/charts.json` |
| The code of an account, the slot `se-reporting-code` (step 8) | the account. A field code, or two with `/` between: the first when the amount is income, the second when it is a cost |

- **The code decides**, never the number or the name of the account. An account that the company has made
  itself gets its code as any other field of the account, and a code from a SIE file is kept.
- **A pair** is written on the accounts that can go either way, as BAS does in its tables: `7411/7510` for the
  change of stock. Where the two fields are the same row of the form (the form's data says which are), the
  accounts with the pair are added up and the sum decides. Otherwise each account decides for itself, as in NE,
  where exchange differences are interest income (R4) or interest costs (R8) by which way they went.
- **The fields are those of the latest table that is not later than the year's period**, or the first table
  that there is when the year is from before all of them. When the table is of another period than the year,
  the rows are shown with a remark that says so. Skatteverket publishes the tables in November, and a field
  code keeps its meaning from year to year; the block of the file is named after the period of the year.
- **A new company** gets the codes with its chart of accounts, in the same entry in the history as the boxes of
  the VAT return.
- **A company that has a chart already** is given suggestions, as for the boxes of the VAT return: the accounts
  whose code differs from that of their number. Nothing is set until someone has looked at them and chosen
  which to accept.
- **To look at.** Some accounts cannot be settled by their number, and the data says so with the suggestion:
  purchases, which are goods for resale (3.6) or raw materials (3.5) by what the company does; the group
  accounts that cover both associated companies and other companies with an ownership interest; for a sole
  trader, which income is exempt from VAT (R2).

**Where the tables come from.** The fields are Skatteverket's own tables for 2026P4. The table from account to
field is written here from the names of the fields and of the accounts of BAS 2026, and then held against the
tables that BAS publishes (INK2 of 2024-11-19 and NE of 2023-10-02, both for BAS 2023). They agree but for
this:

| Accounts | BAS's table | Here | Why |
|---|---|---|---|
| 1080–1087 | 7201 (2.1) | 7202 (2.2) | The row is now "Pågående förbättringar och förskott", and the accounts are for projects under way |
| 1430 | none | 7242 (2.14) | Semi-finished goods are goods being made |
| 4000–4799 | 7511 or 7512, for the company to say | 4000–4299 to 7512, 4300–4899 to 7511 | BAS 2026 names 40 and 42 goods for resale and 43–48 raw materials and consumables. Marked to look at |
| 2860–2872 | none (the table has 2874–2879 only) | 7367 (2.47) | Short-term liabilities to group and associated companies, as 2460–2472 |
| 2473, 2873 | none | 7369 (2.48) | Liabilities to other companies with an ownership interest |
| 25xx for a sole trader | "nothing is reported here" | 7381 (B14) | The accounts are tax liabilities; BAS expects them not to be used |

The NE table is the one for a sole trader who does not make a simplified annual closing, since the chart for
sole traders here is the whole of BAS. VAT and the employees' tax are then other liabilities (B16), not tax
liabilities (B14), as BAS has it.

**As built (`feat/sru-forms`).** The fields are `ink2r-2026p4.json` (84 fields, nine pairs that are one row) and
`ne-2026p4.json` (27 fields); the tables are `bas-2026-ink2r.json` and `bas-2026-ne.json`, and a chart names its
tables under `"sru"` in `charts.json`. A chart that is read gives each account the code of its number from the
table of the company's form, in the same entry in the history; a company without a form gets no codes. The
book host reads forms and tables at its start and refuses a table with a code that is no field of its form.
`se/data/test/check-sru.py` (the test `test-gcse-sru-data`) holds the data together: every code is a field on
the right side of the form, no number has two codes, and every account of a chart that vouchers can be entered
on has a code, but for those that have no row in the form (2010–2079 in INK2R, the equity of a sole trader;
8820, 8830 and 8840 in NE: group contributions and what an association pays back to its members). Suggestions
for a company that has its chart already come with the API (`feat/sru-api`).

## 5. The rows of a year

For a fiscal year, with every voucher that is dated in it or before it.

- **A row of the balance sheet** is the balance on the last day of the year of the accounts with its code. An
  asset is positive when it is a debit, equity and liabilities when they are a credit.
- **A row of the income statement** is what the year moved on the accounts with its code, without the voucher
  that moves the result of the year to equity. Income is positive when it is a credit, a cost when it is a
  debit; a pair goes to the field of the way it went.
- **The result of the year** (3.26 or 3.27, R11) is worked out: income less costs, from the exact amounts. It is
  not read from an account. The accounts that have the code of the result field (899x in BAS, and in SIE files
  from other programs) are where the result is moved from, and they are left out of the rows.
- **The result in the balance sheet.** When the voucher for the result of the year has been made, the balance
  sheet agrees. When it has not, the assets exceed equity and liabilities by the result; it is then added to the
  row that the data names (free equity 2.28, equity B10), with a remark. Any other difference stops.
- **Whole kronor**: each row is added up exactly and the öre dropped. The rows can therefore differ from each
  other by a krona or two; the check of the balance is made on the exact amounts.
- Each row lists the accounts behind it with their amounts, so that a figure can be followed to the ledger.

**As built (`feat/sru-forms`).** `sru::work_out()` in `se/core/sru.cpp` makes the rows from a list of accounts
with their codes and amounts and knows nothing of the engine; `Company::tax_form_statement()` gives it the
balances through the last day of the year and what the year moved without the voucher that moves the result.
Vouchers that are not posted are counted, so that the rows can be looked at while the year is being closed;
that the year is not posted is among what stops the files. A row has the code, the row of the form, its part
and sign, the title in the company's language, the amount in whole kronor, the exact amount and the accounts
behind it. The statement has an etag over the year, the form, the rows and what was found.

## 6. Checks

What stops the files from being made:

| Id | What |
|---|---|
| `sru.form-unknown` | The company has no form, or one that has no rows here |
| `sru.account-without-code` | An account has a balance or was moved in the year and has no code of the form. Says which |
| `sru.code-of-other-part` | An account of the balance sheet has a code of the income statement, or the other way |
| `sru.balance-differs` | Assets differ from equity and liabilities by something else than the result of the year |
| `sru.negative-not-allowed` | A field that takes no negative amount got one: a provision to a tax allocation reserve that is a credit |
| `sru.amount-too-large` | A row has more than the twelve digits that a field takes |
| `sru.year-not-ended`, `sru.year-not-posted` | The year has not ended, or is not posted through its last day |
| `sru.identity-missing` | No organisation number, or a sole trader's without its century |
| `sru.sender-incomplete` | The name, the postal code or the town of the company is missing |
| `sru.not-in-kronor` | The books are in another currency |

Remarks:

| Id | What |
|---|---|
| `sru.result-not-moved` | The result of the year has not been moved to equity, and was added to the row for it |
| `sru.fields-of-other-period` | The fields are those of another period than the year's |
| `sru.changed` | The books say something else than what was last saved as filed |

Skatteverket's own rules in the tables are held by how the rows are worked out: 7450 and 7550 are never both
there, and neither are the two fields of a pair that is one row.

## 7. Filing

- **The files** are made from the rows: `INFO.SRU` with the company as the sender, and `BLANKETTER.SRU` with
  one block, the first and the last day of the year (7011, 7012) and every row that is not zero. Names that
  ISO 8859-1 cannot write get `?` for the letters it lacks.
- **Saving what was filed** is one command, made from rows that were looked at: their etag is sent along. The
  rows are saved with who and when, with the SHA-256 of both files and an entry in the processing history. The
  files are made again from what was saved, the same byte for byte, and the check of the books holds them
  against the sums. Nothing is saved until someone says that the files are what was filed; a draft is not kept.
- **A year** is `open`, `filed` or `changed`: changed when the books would give other rows than those last
  saved. A new filing is a whole new block with a later day, which is how Skatteverket takes a correction.
- **A PDF** of the rows with the accounts behind them, to keep with the annual closing.
- **The page says what comes after**: the files are uploaded at Skatteverket (Filöverföring, or for a sole
  trader the import in Min inkomstdeklaration), the rest of the return is filled in, and it is signed there.
  The program knows that files were made, not that a return was filed.
- The identity number of a sole trader is in the file, where it has to be. It is not written in the processing
  history, in a log or in an address.

### As built (`feat/sru-api`)

- **Seven operations** (179 in all) under `/companies/{company}/sru`: `listSruSuggestions` and
  `acceptSruSuggestions` (the codes that the numbers of the accounts suggest, as for the boxes of the VAT
  return), `listSruYears`, `getSruStatement` (JSON or PDF), `createSruFiling`, `getSruFiling` and `getSruFile`.
  The routes are in `se/server/tax-form-routes.cpp`.
- **Making the files is saving them.** There is no draft to fetch: `createSruFiling` makes both files of the
  rows as they are and keeps them, and what is fetched afterwards is what was kept. The request names the etag
  of the rows that were looked at (412 otherwise), as the reporting of a VAT period does. It is refused while
  a finding stops (409 `sru.stopped`) and when the last files of the year already say what the books say (409
  `sru.unchanged`).
- **What is kept** is a sealed record of the kind `tax-form-filing`, numbered in its own series: the year, the
  form, the period, the rows that are not zero and the two files as they were made (base64), with the SHA-256
  of each. The files are kept and not made again, so that a later version of the program, or a company that
  has changed its name or its address since, still gives the bytes that were made. The entry in the processing
  history names the form, the period, the year and the checksum of `BLANKETTER.SRU`; the check of the books
  holds the record against it.
- **The state** of a year is worked out and not stored: `filed` when the form, the period, the days of the
  year and the rows that are not zero are those of the last filing, `changed` otherwise, with the remark
  `sru.changed`. Files that were made are never taken away.
- **A new permission**, `sru.file`, for the administrator and the accountant, makes the files. The rows and
  the files are read with `reports.read`; the suggestions are read with `accounts.read` and accepted with
  `accounts.write`.
- **The suggestions** come from the table of the company's form that goes with the chart of accounts the
  company was created from, or else the first of the form (BAS 2026). A company that nobody has said what it
  is has none (409 `sru.no-form`). Accepting is one entry in the processing history, which names each account
  with the code it had and the one it got.
- **The files are answered** as `text/plain; charset=iso-8859-1`, always as attachments, with the names that
  Skatteverket asks for. `INFO.SRU` says `GnuCash SE` and its version as the program.
- **The PDF** is the template `se/data/pdf/sru.typ`: the fields that are not empty under the parts of the form,
  with what is in the books and what is filed, the accounts behind them unless `accounts=false`, the findings,
  and when files were made.
- **`gcse`**: `sru years`, `sru show YEAR`, `sru suggest [--accept …]`, `sru make YEAR` and
  `sru files FILING --output DIRECTORY`, which writes both files with their names and writes over nothing.

### As built (`feat/web-sru`)

- **Tax return** ("Deklaration") is a page of its own in the menu, for whoever reads reports: the fiscal years,
  the latest first, each with the form and the period of taxation that its block is named after
  (`INK2R-2026P4`) and how its files stand (the year is not over, no files made, files made, changed since the
  files). A company that nobody has said what it is is told so, with what its organisation number and its chart
  point to and the way to the setting; accounts whose codes are not those that are suggested are counted, with
  the way to look at them.
- **The form of the company** is a field among the company's details in the settings: limited company, sole
  trader, or another form, which has no tax form here.
- **Reporting codes** is a page under the chart of accounts, built as the one for the boxes of the VAT return:
  the accounts whose code is not the suggested one, with what they have and what is suggested. Those whose
  number settles the field are chosen beforehand; one that somebody has to look at says why and is not.
  Nothing is changed until the chosen ones are accepted.
- **A year** shows the rows under the parts of the form, each field with its amount in whole kronor and, when
  asked for, the accounts behind it with what stands on each and a way into the general ledger. Fields that
  nothing is in are left out unless all are asked for; both choices are in the address, so that a page can be
  sent to somebody. What stops the files is said where they are made, with where it is put right; remarks
  come after the rows.
- **The files** are made with a button, in a dialog that says what making them means: they are kept as they
  are made, and nothing is sent. The request names the rows that were looked at; when they are no longer those
  (412), the page reads them again and says so. Each filing is listed with who made it and when, and its two
  files to fetch, with their checksums. The page says what comes after, for the form that the company has. For
  a sole trader: the files are read into the e-service of the income tax return, where the rest is filled in
  and signed. For a limited company: the files hold only INK2R, the main form and INK2S are not made here, and
  that Skatteverket takes INK2R by itself has not been tried (section 2), so the page asks the reader to find
  out from Skatteverket how the rest is filed before uploading.
- **The PDF** of the rows is fetched from the year, with or without the accounts, as the page shows them.
- What a row holds is worked out by the server; `src/lib/sru/statement.ts` only orders the rows under the
  parts, names the block and says which year there is to take care of next.

## 8. What has not been tried

- **No file has been uploaded at Skatteverket.** The entrance for test files for 2026P4 opened 2026-12-15 and
  the one for filing opens 2027-01-07; both need an e-identification.
- Whether a limited company can file with only INK2R sent by file (section 2).
- The line ends: the description writes a line feed and names carriage return with line feed as the DOS form
  of it. The files have the latter.
- The table from account to field is our own reading (section 4).

## 9. The example

`util/se/example-sru` takes a company with example data to the files of its latest year that has ended, as somebody
would have done it: it says what the company is, accepts the codes that the account numbers settle and those that
the rows of the year cannot do without, and makes the files. What it leaves is what there is to look at, among it the
accounts that nothing depends on yet. `util/se/web-preview sru` does it for the example company of the preview, whose
chart was loaded before the reporting codes came with one: it gets some eleven hundred of them in one go.
