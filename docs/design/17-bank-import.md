# Design 17 – Bank import (step 18)

Status: built 2026-12-27 (step 18 in [the roadmap](../roadmap.md)). What has been built is under "As built" in each
section, and where that differs from the plan above it, "As built" is what holds. Builds on
[design 07](07-command-layer.md), [design 12](12-supporting-documents.md) (files),
[design 14](14-sie-import.md) (the two phases of an import) and [design 16](16-invoices.md) (records,
payments).

## 1. What the step builds

Every payment is typed in by hand today. With this step the statement of the bank account is read in, its
lines are held against what is in the books already, and the rest get a suggestion that somebody accepts.

Isak's decisions 2026-12-24:

- **The model** is the bank import of iOrdning: a list of the statement's lines with a suggestion for each,
  matching against what is posted, and suggestions from how lines like it were entered before. Rules that the
  user writes were not chosen; the history and the voucher templates do that work.
- **Banks from the start:** Swedbank and the savings banks, SEB, Handelsbanken and Nordea.
- **Nothing is posted without somebody accepting it.** Suggestions that are certain can be accepted several at
  a time.

What users of the model say is wrong with it, and what is done about each here:

| Said of the model | Here |
|---|---|
| One payment for several invoices cannot be matched | A line can be matched with several invoices, and several lines with one voucher (section 5) |
| A match needs the very same day | Within a number of days, which is data (five) |
| Two payments that are alike on the same day become one | A line is known by the bank's own id, or else by day, amount, text and its place among those that are alike (section 4) |
| The columns have to be pointed out at every import | The bank is known by the headings of its file; a file that is not known has its columns pointed out once, and that is kept with the bank account |
| The text of the earlier voucher is copied as it was | The text of a suggestion is made from the text of the bank's line |

Not in the step: rules written by the user, OFX (no Swedish bank gives it), the Bankgiro's own files (BgMax,
Total IN: withdrawn during 2026), a connection to the bank (PSD2), payment files to the bank, and bank
accounts in another currency than the company's.

## 2. What a bank gives

| Bank | In the internet bank | By a file service that is paid for |
|---|---|---|
| Swedbank, the savings banks | CSV | camt.053 |
| SEB | Excel (xlsx) | camt.053 |
| Handelsbanken | Excel (xlsx) | camt.053 |
| Nordea | CSV | camt.053 |

All four also show the transactions as a table on the screen, which can be copied and pasted. The files that
a small company has are therefore tables: text or Excel. camt.053 (ISO 20022, version .02 at all four) is for
those who have the banks' file services.

The statement is accounting information, and is kept in the form that it came in (the Swedish Bookkeeping
Act, chapter 7 section 1; BFNAR 2013:2). The file is therefore stored unchanged among the supporting
documents, and what is posted from a line points at the file and the line.

No file from a bank has been read while this was written: the headings of the formats in
`se/data/bank/formats.json` are from what others say of the files, and each format says so (`verified` is
false). A file that is of no known format is read by its headings, or by what its cells hold, so a format that
is wrong costs the name of the bank and nothing else.

## 3. The reader

`se/core/bank-statement.*` turns bytes into a `File`: the lines of each account, the oldest first, and a list
of findings. It knows nothing of the engine or of a company. As for SIE files, a finding has a code that the
clients have a text for, the row it is about, and a weight (`STOPS`, `CONFIRM`, `REMARK`).

**What kind of file it is** is told from its first bytes, never from its name:

| Begins as | Read as |
|---|---|
| A zip archive | A workbook (xlsx): `xl/sharedStrings.xml` and the first sheet that has anything on it |
| XML | ISO 20022: camt.053 (statement), camt.052 (report) and camt.054 (notification), which are built alike |
| `%PDF`, or an Excel file of the old kind (xls) | Nothing: the finding says what it is, so that the client can say what to do instead |
| Anything else | A table as text: CSV, or rows that were pasted |

**A table as text** is UTF-8 (with or without a mark), UTF-16 with a mark (Excel's "Unicode text"), or else
Windows-1252. The separator is the one of `;`, tab, `,` and `|` that gives the most rows of the same width.
Quotation marks are those of CSV: a field in them may hold the separator, line ends and a mark written twice.

**Which column is which** is decided in this order, and the file says which it was (`format`):

1. **Somebody said** (`layout`): the columns were pointed out, now or at an earlier import to the same bank
   account.
2. **A known format** (its id): a row among the first forty has all the headings that the format asks for.
3. **Usual headings** (`headings`): a row among the first forty has headings for a day and an amount among
   those that banks and programs use ("Bokföringsdag", "Datum", "Belopp", "Insättning", "Uttag", "Saldo", …).
4. **What the cells hold** (`content`), for a table without a heading: the columns where nearly every cell is
   a day, and those where nearly every cell is money. Of two columns of days, the one that is never the
   earlier is the day of booking. Of two columns of money, the one that is the running sum of the other is the
   balance. The text is the column with the most in it of the rest. This is a guess, and has to be confirmed.
5. Otherwise the file stops with its first thirty rows, for somebody to point the columns out.

**Amounts** are whole hundredths. Blanks (also the ones that do not break), "kr" and "SEK", a minus sign
before or after or of the typographic kind, and brackets for a negative amount are read. Whether a comma or a
point stands before the hundredths is told from the amounts of the file together, and is a comma where they do
not say. An amount with more than hundredths is rounded and has to be confirmed. The numbers of a workbook are
written with a point whatever the language, and are read so.

**Days** are read as `2026-03-31`, `20260331`, `31.03.2026`, `31/03/2026` and `26-03-31`, with or without a
time after them. Where a day can be read in more than one way, the days of the file together say which; where
they do not, a year of two digits comes first, as Swedish days are written, and a year of four digits last
means day, month, year. A number in a workbook is the number of days since the end of 1899.

**Rows** where neither a day nor an amount can be read hold no transaction (a title, a sum, a heading that
comes again) and are counted. A row where one of the two can be read and the other not has to be confirmed: a
line may be missing.

**The order** of the lines is the bank's within a day, and that matters: two payments that are alike on the
same day are two lines, and the place among them is part of how a line is known again. Banks give the newest
line first or last. Where the file has a balance after each line, the balance says which way it goes, also
within a day; otherwise the days do. A balance that does not follow from the one before and the amount has to
be confirmed. From the balances come the opening and the closing balance of the statement.

**A file with several accounts** (Swedbank's has a column for the account) gives a statement for each.

**ISO 20022** is read without comparing namespaces or versions, since the banks' files differ in them and
agree in what the elements are called:

- The account is the IBAN, or else the other identification (a BBAN at Swedish banks), digits only.
- The booked balances are read: at the beginning `OPBD` (or `PRCD`), at the end `CLBD`. They are held against
  the sum of the entries.
- Only entries that are booked are lines (`<Sts>BOOK</Sts>` in the older versions, `<Sts><Cd>BOOK</Cd></Sts>`
  in the newer). The others are counted and said.
- The sign is the entry's indicator of credit or debit. A reversal is an entry like any other: its indicator
  already says which way the money went.
- The bank's id for the line is `AcctSvcrRef`, or else `NtryRef`.
- An entry with one transaction under it gets that transaction's reference, text and counterparty. An entry
  with several (payments that the bank booked as one sum) keeps them as its parts, each with its own amount
  and reference.
- The reference is looked for where it may be: the structured reference of the creditor (`CdtrRefInf/Ref`),
  the number of the document (`RfrdDocInf/Nb`), and the end-to-end id unless it is "NOTPROVIDED". What was
  written freely (`Ustrd`, `AddtlRmtInf`) is text.

**What can go wrong in a file somebody else wrote:**

- A workbook is a zip archive of XML. The archive is read by a reader of our own in `se/common/zip.*`, which
  takes no zip64, encryption or other method than deflate, checks every size and offset and every checksum,
  and has a limit on entries and on unpacked bytes (32 MiB), so that a small file cannot unfold into a large
  one.
- XML is read with libxml2 through `se/common/xml.*`, with the network off and no entities loaded. A document
  with a document type declaration is refused before it is parsed.
- Limits: 100,000 rows, 64 columns, 2,000 bytes in a cell, 500 in a text, 2,000 listed findings, 400,000
  elements in an XML document.

Findings:

| Code | Weight | Meaning |
|---|---|---|
| `bank.not-a-statement` | stops | Not a table with at least two columns, a workbook or one of the three messages |
| `bank.is-pdf`, `bank.old-workbook` | stops | A PDF, or an Excel file of the old kind |
| `bank.too-large`, `bank.damaged`, `bank.unsupported` | stops | Beyond a limit; cut short or wrong inside; a kind of archive or XML that is not read |
| `bank.layout-unknown` | stops | The columns could not be told; the first rows are there to point them out in |
| `bank.no-lines` | stops | Nothing in the file is a transaction |
| `bank.layout-guessed` | confirm | The columns were told from what the cells hold |
| `bank.row-unreadable` | confirm | A row with a day or an amount that cannot be read; the detail is the cell |
| `bank.amount-rounded` | confirm | An amount with more than hundredths |
| `bank.balance-broken` | confirm | A balance that does not follow; the detail is the difference |
| `bank.amount-in-other-currency` | confirm | An entry in another currency than its account |
| `bank.format-untried` | remark | The format has not been tried with a file from the bank itself |
| `bank.rows-skipped` | remark | Rows under the heading that hold no transaction; the detail is how many |
| `bank.dates-out-of-order` | remark | The days go both ways; the lines were put in order |
| `bank.several-accounts` | remark | The file has more than one account |
| `bank.entry-not-booked` | remark | An entry that is not booked; the detail is its status |
| `bank.parts-differ` | remark | The parts of an entry do not add up to it |

### 3.1 As built (`feat/bank-statement-readers`)

- `gcse::bank::read()`, `formats_from_json()`, `heading_key()`; `gcse::zip` and `gcse::xml` in `se/common`
  (`gcse-common`, which the core now links). `se/data/bank/formats.json` has five formats, none verified.
- `sie::decode()` is public, for Windows-1252.
- Tests: `test-gcse-bank-statement` (also 1,600 files that were changed at random, under ASAN in CI) and
  `test-gcse-common` (the zip and XML readers).
- Different from the plan: the day order and the decimal sign are told for the file as a whole, not per column.
  A workbook's styles are not read, so in a workbook without a heading a column of numbers between 20,000 and
  80,000 is taken for days; with a heading it is not.

## 4. Bank accounts, and reading a statement in

As planned:

- **Bank accounts:** a register that says which account of the books (1930, 1940, …) is which account at the
  bank, with the bank, the account number or IBAN, and the layout that was last used.
- **Two phases**, as for SIE: the file is checked and what would be done is shown (the period, new lines, lines
  that are there already, whether the balances agree with the last statement); then exactly that is done, by
  naming the plan's etag.
- **Lines that are there already:** statements may overlap. A line is known by the bank's id, or else by day,
  amount, text and its place among the lines of the day that are alike.
- **The file** is stored unchanged as a supporting document.
- **Storage:** records (`se_records`, design 16): `bank-account` (open), `bank-statement` and `bank-line`
  (sealed, with a checksum in the history). `gnc_se_verify()` holds them already.
- **Rights:** `bank.read` (all roles) and `bank.write` (administrator, accountant, registrar).

What the plan of a statement finds, besides what the reader found in the file:

| Code | Weight | When |
|---|---|---|
| `bank.account-unclear` | stops | The file has several accounts and none of them is known as this one |
| `bank.wrong-account` | stops | The file is of another of the company's bank accounts |
| `bank.other-currency` | stops | The file is in another currency than the company's |
| `bank.nothing-new` | stops | Every line of the file is there already |
| `bank.account-differs` | confirm | The file names an account that is not known as this one |
| `bank.new-in-read-period` | confirm | New lines on days that an earlier statement covered; the detail is how many |
| `bank.gap` | confirm | The balance before the first new line is not the one after the last line there was; the detail is the difference |
| `bank.known-lines` | remark | Lines that are there already; the detail is how many |

### 4.1 As built (`feat/bank-statements`)

- **Command layer:** `gcse::Bank` (`se/core/bank.hpp`), reached through `Company::bank()`; its types are in
  `bank-types.hpp` and their JSON in `bank-fields.hpp`. The plan is made by `bank::make_plan()`
  (`bank-import.*`), which knows nothing of the engine: it gets the file as it was read and what the account
  has already (`bank::Known`).
- **Records:** `bank-account` (open; entering, changing and deleting each make an event), `bank-statement`
  (sealed and numbered, owned by the account) and `bank-lines` (sealed, owned by the statement). The lines are
  kept 500 to a record and not one by one as planned: 30,000 lines are 60 records and 60 events in the history,
  not 30,000. A line is known by the id of its statement and its place there (`<statement>-<number>`), which
  never changes.
- **One reader of what has changed:** the engine tells one consumer per book which records changed, and that
  is the invoicing. `Invoicing::listen()` passes it on, so that the bank keeps what it remembers in step.
  With `GCSE_CHECK_REGISTERS` everything that is remembered is held against the storage at every request.
- **Lines that are there already:** the key of a line is its day, its amount and the bank's id, or else its
  text (`bank::line_key`). A line of a file is known when the account has at least as many lines with its key
  as the file has up to and including that line, so two payments that are alike on one day are two lines, and
  the second file that has them both adds none.
- **Balances:** a file that says the balance before and after but none per line (ISO 20022) gets the balance
  after each line worked out, when the lines add up. The balance after the last line there is, and the days
  that statements have covered, are what the next file is held against.
- **Which account:** a file that names an account is of the bank account when the name is its number or one
  that an earlier file used (`known_as`, at most 20). An IBAN and the number it was made from are the same
  account when at least seven of the last digits agree. A name that is new has to be confirmed, and is then
  remembered.
- **Columns:** those that somebody pointed out, or that were told from the cells and confirmed, are kept on
  the account and tried on the next table that says nothing of its columns.
- **What was looked at is what is read in:** the etag is over the account and its version, the file's
  SHA-256, the columns, what the account would remember, which lines are new and every finding. If any of it
  is different when the file comes again, the answer is 412.
- **The file** is a supporting document with `bank_statement` set. It is not in the inbox and cannot be
  deleted (`document.of-bank-statement`). An account of the books that a bank account uses cannot be deleted
  (`account.in-bank`), and neither can a bank account with statements, nor can it move to another account of
  the books (`bank.account-in-use`); it can be hidden.
- **API:** eleven operations (168 in all): `listBankAccounts`, `createBankAccount`, `getBankAccount`,
  `replaceBankAccount`, `deleteBankAccount`, `checkBankStatement`, `importBankStatement`,
  `listBankStatements`, `getBankStatement`, `listBankLines` and `getBankLine`. The file is the body, as for a
  supporting document, and the columns are a JSON object in the address. The book host reads the known
  formats from the catalog (`Catalog::bank_formats()`).
- **`gcse bank`** `list`, `show`, `add`, `set`, `rm`, `check`, `import`, `statements` and `lines`. A table
  whose columns are not known is shown with the numbers of its columns, for `--layout "date=2 text=1
  amount=4"`.
- **Tests:** `test-gcse-bank-import` (the plan, without the engine), `test-gcse-bank` (through
  `gcse::Company`, in SQLite, XML and PostgreSQL), the contract test, `test-gcse` and the role matrix.
- **Not in this branch:** nothing is entered in the books from a line, so every line is `todo`. That is
  section 5.

## 5. Matching and suggestions

In `se/core/bank-match.*` without the engine. For each line that is to be done, in this order:

1. a voucher on the same bank account with the same amount within five days;
2. a customer invoice that is not paid: its payment reference or number in the line, or else the amount and
   the name of the payer;
3. a supplier invoice that is not paid: amount, name, bankgiro;
4. several invoices in one payment, and several lines for one voucher;
5. a transfer between two bank accounts of the company: two lines become one voucher;
6. how lines with a text like it were entered before: the accounts and their **shares** of the earlier
   voucher, worked out anew for the amount of the line, with a text made from the line's. The suggestion says
   how many times it has been entered so.

A payment of an invoice is made with the command that there is (design 16), with rounding, exchange difference
and fee. A line without a suggestion is entered beside the line, with the quick line, a template or the form.
Striking a line out needs a reason; a match can be taken back; both are in the history. The reconciliation
says the balance of the bank, the balance of the books and what explains the difference, on a day, also as a
PDF.

### 5.1 As built (`feat/bank-matching`)

**What a match is**

- A match (`bank-match`, a sealed record) says what lines are in the books. It has one line or several, each
  with how much of the line it takes, and it is one of four things: a voucher that was there (`voucher`), a
  voucher that was entered for the lines (`entered`), a payment of invoices (`payment`), or nothing, with a
  reason (`struck`).
- **A line can be taken in parts.** A line has what is `left` of it, and is `todo` until nothing is: 12,500
  that paid one invoice of 1,250 and something else is two matches. A line that is struck out is struck out
  whole.
- **The amounts have to agree.** What the lines of a match come to on each account of the books is what the
  voucher puts on that account (`bank.amount-differs`). A voucher is held against the lines of a bank account
  once (`bank.voucher-matched`), so two payments of 250 on one day cannot both be the same voucher.
- **Lines of two bank accounts** in one match are a transfer between them: the voucher has both accounts. A
  payment of invoices is of one bank account (`bank.several-accounts`).
- **The match does not own the voucher.** Taking a match back removes what tied the lines to the voucher and
  leaves the voucher, or the payment, in the books; it is then suggested again as a voucher that is there. A
  voucher that was entered by mistake is removed afterwards as any other voucher, and a payment is undone as
  any other payment. Both the match and its taking back are events in the history, with the lines by the
  numbers of their statements.
- **While it is held against lines, a voucher stays.** It cannot be deleted (`voucher.matched`, 409), and it
  can be changed only so that the bank account gets what it got. A payment whose voucher is held against
  lines cannot be undone until the match is taken back.
- **The voucher says which lines it is** (`Voucher.bank_lines`), through the match; there are no links to the
  file among the supporting documents. The file is reached from the line's statement.
- **Refusals:** `bank.line-done` (409: nothing is left of the line), `bank.amount-too-large` (more than is
  left, or the other way), `bank.reason-missing`, `voucher.voided`, and `bank-line.not-found` and
  `voucher.not-found` with the field that named them (422).

**Suggestions**

- `Bank::suggest()` gives at most five for a line, the likeliest first, each with the `match` that makes it
  so: what is suggested is sent as it is, or changed first. Nothing is entered until somebody sends it. A
  suggestion that can hardly be anything else is `certain`, which is what a client goes by when it offers to
  accept several at once; there is no operation that accepts many.
- **A voucher that is there:** on the account, with the amount that is left of the line, at most five days
  from it (`days` in `se/data/bank/formats.json`). The nearest day first. Lines that are alike get a voucher
  each. It is certain when there are as many such lines as such vouchers. When a voucher fits, nothing else
  is suggested for the line: entering another one would enter it twice.
- **Invoices that are not paid** (`bank::invoices_for`), to customers for money that comes in and from
  suppliers for money that goes out: the payment reference or the invoice's number as a word of its own in
  the line, the name of the party (`names_alike`: banks write in capitals, leave "AB" out and cut names
  short), or a supplier's bankgiro, plusgiro or IBAN. Several invoices of one party that together are the
  amount are one suggestion. What the bank says a line was made up of (camt) is tried part by part. Certain:
  the amount agrees and the reference is there, or the number is and no other invoice is named so. The
  suggestion says what would be rounded off and what would be a gain or a loss on the exchange, worked out
  by the command that enters payments.
- **A transfer:** a line of another of the company's bank accounts with the same amount the other way, at
  most five days apart. The suggestion is one voucher for both lines.
- **As it was entered before:** the lines that have the same counterparty and the same words in their text,
  leaving out every word with a digit in it (`text_key`), and were entered as a voucher, the newest twenty
  (`history`). The way that was the most usual
  is suggested: the same accounts with the same **shares**, for this amount (`bank::scaled`; the largest line
  takes what the rounding leaves). It says `times` of `of`. Certain from three times on (`certain_after`),
  when it was never entered in another way. Lines that were said to be a voucher that was there are learned
  from as well as lines that a voucher was entered for; payments of invoices are not, and neither is a
  match of several lines or of a part of one.
- **The text of a voucher** that is entered for a line is the line's own: who it was, when the text does not
  say, and the text (`bank::voucher_text`). The heading of the earlier voucher is not copied.

**The reconciliation**

- `Bank::reconciliation(account, day)`: the balance of the books, the last balance that the bank said up to
  the day, the difference, and what explains it: what the two differed by before the first line that was read
  in (`opening_difference`), the lines up to the day that are not in the books on it (to do, struck out, or
  held against a voucher of a later day), the vouchers on the account that are not on the statements then
  (also those held against a later line), and what the bank's balances say has moved without a line
  (`unread`: a statement is missing in between). `unexplained` is what none of that explains, and is nothing;
  a test enters, matches, strikes and takes back at random and asks for it every time.
- **A voucher from before the first line** that a line is held against is on both sides: the line is not
  listed, and what it took is taken off `opening_difference`. The rent that was entered two days before the
  first statement begins is then not a difference to explain, which it was for every new user when the match
  counted only with a voucher from the first day on (changed in `feat/web-bank`, where the page showed it).
- Before the first line, and for an account whose bank says no balances, only the balance of the books is
  told. The lists are cut at 1,000 for a screen, with their counts and sums whole; the PDF
  (`se/data/pdf/bank-reconciliation.typ`) has all of them, up to the limit for a report.

**The API and `gcse`**

- Four operations (172 in all): `createBankMatch`, `getBankMatch`, `deleteBankMatch` (with `If-Match`) and
  `getBankReconciliation` (JSON or PDF). `listBankLines` takes `suggestions=true`; `getBankLine` always says
  them. `BankAccount.todo` is how many lines are left to do.
- **Who may:** `bank.write` for a match, which a clerk has. A match that is a payment of invoices also needs
  `invoices.issue`, as entering the payment itself does; a clerk is refused it (403) whichever way it comes.
- `gcse bank lines --suggest`, `suggest`, `accept`, `match`, `pay`, `strike`, `undo` and `reconcile`. A line
  is named by the number of its statement and its place there (`2-14`). `gcse voucher show` says which lines
  a voucher is.

**Tests**

- `test-gcse-bank-match` (the rules, without the engine) and `test-gcse-bank` (through `gcse::Company`, in
  SQLite, XML and PostgreSQL), with a test for each shortcoming of the program that the step was modelled on:
  several invoices in one payment, a day that differs, two payments that are alike, an amount that varies,
  and a heading that is not copied. `gnc_se_verify()` finds a match that was changed in the storage.
- The contract test, the role matrix, `test-gcse` and the PDF in both languages.

**Not there**

- One match with several vouchers (several matches of one line do that), credit notes that are paid out to a
  customer, and rules of the company's own. An amount in another currency than the company's is not learned
  from.

## 6. The web client

Three pages under `routes/c/[company]/bank`, with Bank in the menu beside the supporting documents for the
one who has `bank.read`. Nothing is entered in the books without somebody having said so, and everything can
be done with the keyboard alone.

### 6.1 As built (`feat/web-bank`)

**The lines (`/bank`)**

- A bank account is chosen at the top (`?account=`), and the page says where it is entered in the books, how
  many lines are to do, and the day and balance that the bank last said. Beside it: read a statement in, the
  reconciliation, and the dialog of the bank account (`bank-account-dialog.svelte`: name, the account in the
  books, bank and number; an account without statements can be removed, one with statements hidden).
- The list has the lines to do first (the view can be changed to done, struck out or all, and searched). It
  is read 25 lines at a time with `suggestions=true`, since a suggestion costs the server more than a line
  does, and a line in the list says what kind of suggestion it has.
- **Accept the certain ones:** one button sends the first suggestion of every line on the screen where the
  server says that it can hardly be anything else (`certainMatches`): a transfer once for its two lines, and a
  voucher for one line only. Payments of invoices are among them only for the one who has `invoices.issue`.
  The page then says how many were done and how many could not be; those stay to do, to be looked at one
  by one.
- **Beside the line,** as in the inbox of the supporting documents: what the line says, what has been said of
  it before (which can be taken back), its suggestions, and four ways to go on:
  - **Enter it:** the quick line, a voucher template or the form (`voucher-writer.svelte`), begun with the
    day, the bank account's line and the text that the server would give the voucher. A suggestion from the
    history can be changed first; it is then the draft of the form. The voucher and the match are one command
    (`how: entered`), so there is never a voucher without its line.
  - **A voucher that is there:** `voucher-finder.svelte` shows the vouchers on the account with the amount
    that is left when nothing is searched for, and leaves out those that already are a line.
  - **Invoices** (with `invoices.issue`): the open invoices of customers or suppliers in the company's
    currency (`bank-invoice-picker.svelte`). Several can be chosen, each with its part; one alone takes what
    is left of the line, and the server works out rounding, fee and what is over.
  - **Not to be entered,** with the reason, which is asked for at the field when it is missing.
- When something has been done the lines are read again, and the place is kept: the same line while something
  is left of it, otherwise the one after it, with the focus on its heading. A line can thus be taken after
  line from the top without the mouse.

**Reading a statement in (`/bank/import`)**

- A file is chosen or dropped (`sie-chooser.svelte`, which now takes its texts and file types from the page),
  or rows are pasted from the internet bank. The check is shown first: the period, the lines that are new and
  those that are there already, the bank's balances, and what was found, by weight.
- **The columns** are shown, and can be pointed out, when the reader did not know the file or had to guess; a
  file is read again with them, and they are kept with the bank account. Day and amount have to be there.
- What has to be confirmed has a tick box. The import names the plan that was looked at; when the books have
  changed in between (412) the file is checked again and the page says that it was.
- Under it are the statements that have been read in for the account.

**The reconciliation (`/bank/reconciliation`)**

- A day is chosen (the last day that was read in when none is). The page says the balance of the bank and of
  the books, the difference, and what it is made up of, with the lines and the vouchers behind it. The PDF is
  opened or sent from the same place as for the reports (`report-output.svelte`).

**Changes in what was there**

- `voucher-editor.svelte` takes a `send` of the page's own for a new voucher, and `voucher-writer.svelte` a
  draft to begin with; without a key it keeps no draft in the browser. `voucher-finder.svelte` takes a
  question to show before anything is searched for, vouchers to leave out and its texts.
- The frame that the table of the form scrolls in is positioned. Without that, a text that is hidden for the
  eye in the last column widened the whole page on a narrow screen, on every page with the form.
- Enter in the account field of the bank account dialog takes the account. It sent the form as well.

**Tests**

- `bank.spec.ts`, ten tests on one book host: a bank account from the menu, a file that is looked at and read
  in, pasted rows without headings, lines taken from the top with the keyboard (accepted, entered, found,
  struck out), a match taken back, the search, the reconciliation, a narrow screen in the dark, English, and
  one who only reads. axe is run on every page and dialog.
- `bank.test.ts` (the layout of columns, drafts, what "accept the certain ones" sends), and the test of the
  texts, which reads the codes of what is found in a statement and of the errors out of the server's sources.

**Not there**

- The voucher of a match is shown with its number and day, not its text. Bank accounts in another currency
  than the company's.

## 7. What has not been tried

- **A file from any of the four banks.** The layouts in `se/data/bank/formats.json` are written from what
  other programs and the banks' help pages say of the files, and are marked as not tried. One export from each
  bank makes its layout verified. A file that none of them fits is still read: its columns are found in what
  it holds and confirmed, or pointed out, and that is remembered for the bank account.
- **camt files from a bank.** The tests have files written after the standard and the banks' descriptions of
  what they send; none is a bank's own.
- **Workbooks from a bank.** The reader is tried with workbooks that the tests make themselves, with shared
  strings, inline strings, dates as numbers and several sheets. A workbook's styles are not read (section 3.1).

## 8. Measured

`util/se/bank-measure` on the build server, 2026-12-27, in the optimised build and through the gateway, as in
design 05 section 7. The company has BAS 2026 and five fiscal years. Month by month it got its vouchers, each
with a line on the bank account 1930, and a statement of the bank for the month: eight lines of ten were held
against the vouchers that they were, most of the others were entered as lines like them had been before, and the
rest were struck out; then the month was posted. That is 50,000 vouchers and 30,000 lines of statements, with
the last month left as it was read in: 500 lines to do, 400 of them vouchers that are there. Logs:
`.build/release/bank-measure-sqlite.log` and `bank-measure-postgres.log`.

| | SQLite | PostgreSQL | Limit |
|---|---|---|---|
| Loading the company | 14.8 s | 10.1 s | 30 s: passes |
| Memory of the book host after loading, and at most | 528 MB, 587 MB | 494 MB, 513 MB | 750 MB: passes |
| What one line is suggested to be, the engine | 6 ms | 5 to 6 ms | 150 ms: passes |
| 25 lines with what they are suggested to be, for each line | 0.8 ms | 0.5 ms | 150 ms: passes |
| Accept, enter, strike out, take back, the engine | 18, 20, 14 and 14 ms | 14, 17, 14 and 14 ms | 150 ms: passes |
| The reconciliation, today and two years ago | 178 and 163 ms | 157 and 147 ms | 500 ms: passes |
| Queue wait with 20 users, 95th percentile | 31 ms | 6 ms | 100 ms: passes |

One user alone, 50 calls of each; the engine's part and the whole call through the gateway, medians in ms
(SQLite):

| | Engine | All of it |
|---|---|---|
| Bank accounts; lines to do, the first 25; the latest 25 that are done; lines searched by text | 0.0; 9.6; 0.5; 1.3 | 1.0; 12; 1.8; 2.5 |
| Look at a statement of 500 lines; look at it and read it in | 5.4; – | 20; 454 |
| The check of the books, once | 3,000 | 3,000 |

Twenty users for two minutes at work on vouchers, each with two seconds between the calls (`gcse-load.py`),
while one more asked for the first 25 lines with what they are suggested to be, again and again: 9.8 calls a
second, the 95th percentile of the whole wait 57 ms, and the one with the lines waited 91 ms (median); with
PostgreSQL 28 ms and 81 ms. The check of the books found nothing.

PostgreSQL was measured twice. The first time the memory right after loading was read as 27 MB, which a book host
with these books cannot have; the times were as in the table (queue wait 14 ms), and the memory afterwards the
same. The second time, which is the one in the table, the reading was 494 MB. The same thing happened again when
the change of chart was measured, and then the reason was found: the script read `/proc/PID/smaps_rollup`, which
the kernel (6.1) cuts short when another thread of the process changes its memory meanwhile. In a trial, 102 of 400
readings of a process of 310 MB were too low, some as low as 4 MB, while `VmRSS` was right every time. The script
reads that now. The highest use of memory was always taken from `VmHWM` and is not affected.

**It did not pass at first, three times over**, and each time a sample of the engine thread
(`.build/prof/sample`) showed where the time went:

| | Filling a year | One line, suggested | The reconciliation | Queue wait, p95 |
|---|---|---|---|---|
| As first built | twice as long for the second year as for the first; cut off | – | – | – |
| A changed match moves only itself | 5 to 6 minutes | 386 ms | 527 ms | 377 ms |
| The vouchers of an account from the registers | 5 to 6 minutes | 147 ms | 304 ms | 76 ms |
| Kept until something is saved, and only the vouchers that can matter | 5 to 6 minutes | 6 ms | 178 ms | 31 ms |

- **Every changed match built all the tables over all the matches anew**: five sixths of the engine thread's time
  while the company was filled. A match that is made or taken back now moves only itself in the tables
  (`place_match`). Under `GCSE_CHECK_REGISTERS` the tables are also built from nothing after every change and
  compared, and the book host stops if they differ.
- **Asking the engine about every voucher of the bank account**: whether it is voided and which day it has are
  looked up in what the engine keeps with a transaction, twice for each of 50,000 vouchers, for every question
  about suggestions. The command layer's registers were told both when the voucher was saved
  (`Books::vouchers_on`, `Books::day_of`), and the bank finds the matches of a voucher by its identity and not by
  the text of it.
- **The same answer worked out again and again**: the vouchers of an account are kept until a transaction is
  saved, and a line is only held against the vouchers of its amount within the days that count, so the tens of
  thousands of older vouchers are not looked at for the few lines that are left. Under `GCSE_CHECK_REGISTERS`
  what is kept is compared with what the books say at every use.
- **The reconciliation** still goes through every line of the account and every match up to its day, which is
  what it has to say something about. It is asked for seldom, and passes as a report.
- **The memory** is about what a book of 50,000 vouchers took before there was a bank in it; 30,000 lines and
  their matches are some tens of megabytes.

**Not measured:** more than one bank account, statements read in while others work, and the web client's own
time.

**The example.** `util/se/example-bank` gives a company with example data two statements for the account 1930:
an older one that is dealt with, as somebody would have done it, and a newer one with a line of every kind left
to do. `util/se/web-preview bank` does it for the example company of the preview.

## 9. Security review

The bank and the tax return were reviewed together before the merge (2026-12-27), by reading the code. No
vulnerability was found. What was looked at closest: the readers of files that somebody else has made (zip, XML,
tables), the permission of every operation, that a number of another company leads nowhere, and what is written into
the files and pages that are given out. What was noted along the way:

- **What stops a file is always said.** The list of findings has a limit, and beyond it a finding that stops the
  import was only counted. A file with 2,000 rows that could not be read could then be read in without a line, as an
  empty statement. What stops is kept whatever the limit is.
- **An amount has one limit** (999,999,999,999.99), however it is written in the file, and sums of amounts from files
  stay at the largest number there is instead of becoming another one (`bank::added`).
- **XML in a character set that is not read is refused** by the name that its declaration gives. The search for a
  document type is over the bytes, and would not find one that is written in other bytes. A document has to begin
  with `<`, which one in EBCDIC does not. The parser fetches nothing and unfolds nothing in any case.
- **Control characters do not come with the text** of a line, also those from U+0080 on, which `gcse` would otherwise
  give to a terminal.
- **`gcse` writes no control characters to a terminal**, whoever they came from: the server, a file or an error.
- **An amount that is typed for a single invoice is sent.** The web client left it out, and the payment became what
  the line had. It is now refused when it is something else.
- **To enter a payment from a bank line takes `invoices.issue` as well.** The route asks for it, not the command
  layer, which does not know who has which role. A new way in has to ask as well.
- **Taking back what was done with a line leaves the voucher or the payment where it is**, so it is no way around the
  permission for payments.
- **The tables over lines and matches point into what is kept**, and are right only after `refresh()`, which every
  public operation of the bank begins with. A new one has to.
