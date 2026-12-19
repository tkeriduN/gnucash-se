# Design 15 – PDF and e-mail (step 10)

Status: plan approved 2026-12-18 (step 10 in [the roadmap](../roadmap.md)); built branch by branch. What has
been built is under "As built" in each section, and where that differs from the plan above it, "As built" is
what holds. Builds on [design 08](08-book-host-and-api.md) (the book host and its threads),
[design 10](10-reports-and-closing.md) (the reports), [design 11](11-gateway.md) (the gateway, its control
database and its users) and [design 12](12-supporting-documents.md) (answers that are files).

## 1. What the step builds

The reports as PDF, made on the server; e-mail from a company's own account, with a report attached; and an
invitation to a new user by e-mail. Step 11 (invoices) uses both.

Isak's decisions 2026-12-18:

- **Each company has its own SMTP server and account.** There is no account that the companies share.
- **Links by e-mail are invitations only**: an administrator sends the link with which a user chooses a
  password. Nobody asks for a link themselves ("forgot my password" is not built).
- **The PDF replaces printing from the browser** for the reports, so that how a report looks on paper is
  decided in one place.

Not in the step: invoices, and keeping what was sent (step 11); a queue with retries; HTML messages; a logotype
and the company's address (step 11); a company's own templates; a PDF of a single voucher; e-mail from a book
host that runs without a gateway (step 15); receiving e-mail.

## 2. Who does what

| | The book host | The gateway |
|---|---|---|
| PDF | makes it: the report's data from the engine, then Typst as a process of its own | passes the answer on, as any other |
| E-mail | knows nothing of it | holds the accounts and their passwords, fetches the attachment from the book host as the user who sends, builds the message, hands it to the SMTP server, keeps the log |

The passwords of the mail accounts are then in one place, and a book host, which reads files that others
wrote (SIE, supporting documents), never has them. The gateway still links nothing of the engine.

## 3. Making a PDF

**Typst** is the program that sets the pages ([typst.app](https://typst.app), Apache-2.0). It is run as a
process of its own for each PDF, in the version that `util/se/get-typst` pins (0.15.1): the program that the
Typst project publishes, statically linked, held against its checksum when it is fetched.

- **The data is a file, never code.** The engine thread makes the report, the same JSON as the API answers
  with. It is written to a file in the book host's private working directory, and the template reads it with
  `json()`. Nothing of it is put into the text of a template, so a name of an account that looks like Typst
  code is only a name.
- **What Typst may read** is its root, the working directory: the templates, copied there when the book host
  starts, and the data of the jobs. The fonts are given with `--font-path` and the fonts of the system are
  not used, so that a PDF looks the same wherever it is made. No package is imported, so nothing is fetched
  from the network.
- **Limits:** a time (60 s), an address space, the size of the file written, and the lowest priority. A job
  that goes over is ended and answered with an error; its files are removed either way.
- **Off the engine thread.** The engine thread makes the data and goes on with the next request. Typst is run
  on a thread of its own, one job at a time unless the host is started with more, with a short queue; a full
  queue is answered `503 server.busy`.
- **Without Typst** (not installed, or older than the templates need) the book host starts as usual, says so
  in its log and in the company's information (`pdf: false`), and answers a request for a PDF with
  `501 pdf.unavailable`.
- The time in the PDF's own information is the time of the request, given to Typst, so that the same request
  at the same time gives the same file.

### 3.1 As built (`feat/pdf-renderer`)

- `se/common/process.*` (moved from `se/gateway`, now in `gcse-common`): `Spawn` has a working directory and
  limits (address space, processor time, size of a file, lowest priority); `run_to_end()` answers a program
  that was stopped at the time limit as an answer and not as an error; `find_program()` is public.
- `se/server/pdf.*` (in `gcse-http`; the plan said `se/core`, but what it sets is the API's JSON, which is the
  book host's): `pdf::find_program()` asks Typst for its version and wants 0.15.0 or later;
  `pdf::Renderer::make()` makes the working directory (mode 0700, emptied if a host that did not end in order
  left it) and copies the templates; `render()` writes `job-N.json` readable by the user alone, runs
  `typst compile --root WORK --font-path FONTS --ignore-system-fonts --package-path WORK
  --package-cache-path WORK --pdf-standard a-2a,ua-1 --creation-timestamp T --input data=job-N.json` with an
  empty environment, and removes the files of the job however it went. A failure is `TooLong` or `Failed`,
  with what Typst said for the server's log only, since it can quote the data.
- The limits as built: 60 s, 4 GiB of address space, 256 MiB for the PDF. They are settings of the renderer;
  branch 3 decides which the book host lets its operator change.
- `util/se/get-typst` pins Typst 0.15.1 and its SHA-256 for x86-64 and ARM64; the build image, the three jobs
  of `se-ci.yml` that run the tests, and operations use it.
- A balance report of one page takes about 0.1 s, most of it Typst starting and reading the typeface.
- The same request at the same time gives the same file, byte for byte (tested).

## 4. The templates

In `se/data/pdf/`, installed with the other data of the server:

| File | What |
|---|---|
| `base.typ` | the page (A4, margins), the header (company, organisation number, report, period, whether preliminary vouchers are in it), the footer (page x of y, when it was made) |
| `format.typ` | amounts and dates as text. Amounts come as strings (`"-1234.50"`) and are set as text, never as floating-point numbers |
| `texts.json` | every text of the templates, in Swedish and English |
| `statement.typ`, `trial-balance.typ`, `ledger.typ`, `journal.typ`, `vat.typ` | one for each kind of report |
| `fonts/InterVariable.ttf` | Inter 4.1 (OFL-1.1), the typeface of the web client |
| `fonts/LastResortHE-Regular.ttf` | Last Resort 18.000 of the Unicode Consortium (OFL-1.1): a sign for every character that no other typeface has (section 4.2) |

- **Language:** `language=sv|en` on the request; without it, the company's. It decides the texts and how
  amounts are written (`−1 234,50` and `−1,234.50`); dates are ISO in both.
- **Figures** are tabular (all digits the same width) and right-aligned; a negative amount has a real minus
  sign.
- **A table that goes over a page** repeats its head.
- **Standards:** PDF/A-2a (for keeping) and PDF/UA-1 (for reading with assistive technology): the title and
  the language of the document are set, tables are tagged with their header cells. Typst refuses to write a
  file that does not meet a standard it was asked for, so each PDF that is made has passed that check. Where
  a template cannot meet both, it is made as PDF/A-2b, and that is written here.

### 4.1 As built (`feat/pdf-renderer`)

- `base.typ` (`report()`: the page, header and footer, the heading and the line under it; `texts-of()`;
  `figures()` for tabular digits), `format.typ` (`amount()`, `is-zero()`, `period()`), `texts.json`, and
  `statement.typ` for the balance report and the result report.
- What a template is given is one JSON value: `language`, `made` (the time as text), `program`, `company`
  (`name`, `organisation_number`), `report` (what the API answers) and `options` (for the statements:
  `accounts`, false to leave the rows of the accounts out, as "Show accounts" does on the screen).
- Tabular digits are used for amounts only: in running text and in dates they make the hyphens of a date look
  spaced out.
- A balance report that does not balance says so, in a frame above the table, with the difference.
- Typst 0.15 reads the variable Inter (`InterVariable.ttf`, one file for all weights) and writes it into the
  PDF as the weights that are used. Both standards (PDF/A-2a and PDF/UA-1) are met by the statements.
- `test-gcse-pdf`: 15 cases; the name of an account written as Typst code (`#import`, `$1+1$`, `#panic()`)
  comes out as it was written.

### 4.2 As built (`feat/report-pdfs`)

- `trial-balance.typ`; `ledger.typ`, which sets the general ledger and one account alone (the answer of
  `getGeneralLedger` or of `getLedger`: with `accounts` or without); `journal.typ`, which is the journal when
  `options.order` is `entered` and the list of vouchers otherwise; `vat.typ`.
- `options`, beyond what the report says itself: `posted_only` (trial balance, ledger, vouchers), `order`,
  `from` and `to` (vouchers), `accounts` (statements and VAT: false leaves the accounts out). A voucher or a
  VAT return can carry its time in the company's time zone (`entered_local`, `made_local`); without it the
  time of the API is shown as it is, in UTC.
- The ledger has the same column widths for every account, so that the amounts stand under each other down
  the page. A credit is in its own column, without a sign. A voucher that is not posted says so where its
  number would be.
- **Any text can be set.** Typst refuses to write a PDF/A or a PDF/UA with a character that no typeface
  draws, or with one that the standard forbids: one emoji in the text of one voucher would stop every report
  that the voucher is in. So:
  - the typefaces are Inter, then the two that Typst carries (DejaVu Sans Mono, Libertinus Serif: Hebrew,
    Arabic, symbols), then **Last Resort**, which has a sign for every character of Unicode: a box that says
    which script it belongs to. An emoji or a Chinese name is drawn as such a box, and is still in the file as
    the character it is, for searching and copying;
  - `pdf::settable()` replaces what cannot be in the file at all with U+FFFD: control characters other than
    tab and the ends of lines, U+FEFF, U+FFFE, half a surrogate pair and the private-use areas. It is done on
    the JSON text, to characters as they are and as escapes, by `Renderer::render()` itself, so that no
    caller can leave it out.
- `test-gcse-pdf`: 26 cases. Each template is set in Swedish and English and read back; a ledger of 150
  entries goes over several pages with the header, the head of the table and "page x of y" on each; a text
  with an emoji, Chinese, Hebrew, a bell, a byte-order mark, a private-use character and half a pair is set,
  and the file meets both standards.

## 5. The reports as PDF in the API

No new operations: the operations of the reports take `format=pdf`.

| Operation | PDF |
|---|---|
| `getBalanceReport`, `getResultReport` | the report with its columns, `compare` as on the screen |
| `getTrialBalance` | all accounts with opening, debit, credit and closing |
| `getLedger` | one account |
| `getGeneralLedger` | every account with entries in the period |
| `listVouchers` | the vouchers with their lines: the journal with `sort=entered`, otherwise the list as filtered |
| `getVatReport` | the boxes of the period, what was reported and the remarks |

- With `format=pdf` there are no pages of the API: `limit` and `after` are refused, and the whole report is
  made, up to the limit of section 6.
- `download=true` answers with `Content-Disposition: attachment`; otherwise `inline`, and the browser shows
  it. The name of the file says the report, the company and the period.
- The answer is `application/pdf`, `Cache-Control: private, no-store`, and a CSP that lets it do nothing.
- The permission is that of the report (`reports.read`; for the vouchers, `vouchers.read`).

## 6. Large reports

A general ledger of a whole book can be thousands of pages. Putting it together takes the engine thread, and
setting it takes Typst time and memory. Both are measured (section 13), and from that a limit on the number
of lines of one PDF is set. A request over it is answered `422 report.too-large`, so that the client can say:
choose a shorter period.

### 6.1 As built (`feat/report-pdfs`)

- What Typst needs grows with the lines of the tables and with little else: 1.0 to 1.3 ms and 65 to 95 kB
  of memory for a line, and a little over 1 kB of the file. Other ways of setting the same lines (a grid for each line,
  tables of 200 lines, rows of a fixed height) cost the same or a third less; only lines that are not a
  table at all cost a third as much, and they would say nothing of columns and headers to assistive
  technology. So the tables stay, and the number of lines is limited.
- **The limit is 10 000 lines** of one report (`pdf::Settings::lines`; a setting of the server from branch
  3): at most about 13 seconds, 1 GB and a file of 13 MB, which can also be sent by mail. The limit on time is 60
  seconds and on memory 4 GiB, which is room for four times that.
- The command layer gives a report whole or not at all: `whole` on `VoucherQuery`, `LedgerQuery` and
  `GeneralLedgerQuery` is the most lines that are wanted. The page size and the cursor are then not used,
  and with more lines than that the answer is `report.too-large` (on the field `to`), before the lines are
  made. A line is an entry of a ledger, and each account of the general ledger is one more; a voucher is one
  line and each line of it one more.
- The balance report, the result report, the trial balance and the VAT report have at most a line for each
  account of the chart (1 280 in BAS 2026: under two seconds), and no limit.

## 7. Mail accounts

A mail account is where messages are handed in: the SMTP server (host, port, and whether TLS is there from the
start or begun with STARTTLS), the account and its password, the name and the address that messages are from,
an address for replies, and a signature that ends the messages.

- **A company's account** is set by the company's administrator, under Settings. It is used for what the
  company sends.
- **The server's account** is set by an administrator of the organisation, under Administration. It is used
  for invitations and nothing else; a company without an account of its own sends nothing.
- Both are kept in the control database. **The password** is encrypted (libsodium, `crypto_secretbox`) with a
  key that is in a file of its own in the data directory (`mail.key`, readable by the gateway's user only),
  made the first time it is needed. A copy of the control database alone then does not give the passwords.
  The API never gives a password back; it says whether one is set.
- **"Send a test message"** hands a message to the server for an address the administrator gives, and shows
  what the server answered.

## 8. Sending

The client asks the gateway to send: recipients, subject, text, and what to attach, as the address of a PDF in
the same company (`/reports/balance?from=…&to=…`).

1. The gateway checks the permission, the limits and the addresses.
2. It fetches the attachment from the company's book host, as the user who sends and with that user's role, so
   that nobody attaches what they could not read. Only an answer that is a PDF is taken.
3. It builds the message: plain text in UTF-8, the signature, the attachments; `From` with the company's name
   and address, `Reply-To`, `Date`, `Message-ID`.
4. It hands the message to the SMTP server (libcurl), on a thread of its own, and answers when the server has
   taken it or refused it. There is no queue: the user sees at once whether it went, and sends again if not.
5. It writes the log (section 9).

**Protections:**

- **TLS is required**, from the start or with STARTTLS, and the certificate is checked. Unencrypted SMTP is
  not offered.
- **The server may not be on a private network** (loopback, 10/8, 172.16/12, 192.168/16, link-local, and the
  same in IPv6) unless the gateway's configuration file allows it (`[mail] allow-private-hosts`). Otherwise the
  setting would be a way to reach what only the server itself can reach. The address that is connected to is
  the one that was checked.
- **Only SMTP**: libcurl is told to use no other protocol and to follow nothing.
- **Addresses and the subject** are held against line breaks and control characters before they are put in a
  header; an address is `local@domain` and nothing else.
- **Limits:** 20 recipients, 20 MB of attachments, and a number of messages for each company and hour
  (`[mail] per-hour`, 100 unless set).
- **Permissions:** `mail.send` (administrator and accountant) and `mail.manage` (administrator).
- What the SMTP server said is shown to the one who sent, cut to a line; never the password, which is also
  never in the log of the program.

## 9. The log of what was sent

A table in the control database: the company (or the server), who sent, when, to whom, the subject, the name,
size and SHA-256 of each attachment, and how it went (taken by the server, or refused and why). The company's
page **Sent** lists it. The file that was sent is not kept: a report can be made again from the books. An
invoice has to be kept as it was sent, and that comes with step 11.

## 10. Invitations

A user may have an e-mail address. When an administrator makes a user, or a new link for one, the link can be
sent to that address from the server's account. A link that is sent is not shown on the screen, and the log
says to whom it went. The link is as before: one use, 72 hours.

## 11. The web client

- The reports and the VAT period: **PDF** where **Print** was, which opens the file in the browser; and
  **Send…**, with recipients, subject and text filled in to change. Without Typst on the server the button is
  there but off, and says why.
- The rules for printing the reports are taken out of the style sheet.
- **Settings** has the company's mail account; **Administration** has the server's, the users' addresses and
  "send the link".
- The page **Sent**.

## 12. Tests

- Each report is made in Swedish and English and its text read back (`pdftotext`): headings, accounts, and
  sums equal to what the API answers. Hostile text (Typst code, quotation marks, control characters) comes out
  as text.
- Limits: a report that is too large, Typst that hangs, Typst that is not there, a full queue; nothing is left
  in the working directory.
- Mail against a test server (`se/gateway/test/smtp-sink.py`): headers, attachment with the SHA-256 of the
  log, Swedish letters in subject and names, TLS from the start and STARTTLS, a wrong password, a recipient
  that is refused, a connection that is dropped.
- One refusing test for each protection of section 8, and that a password is in no answer and no log.
- The contract tests through the book host and the gateway; a control database of schema 1 is upgraded.
- In the browser: the PDF opens, a report is sent and read at the test server, the settings, an invitation.

## 13. Measured

### 13.1 Typst (branch 2)

Typst 0.15.1 on the build server (one core at a time; `--pdf-standard a-2a,ua-1`), on data made up for the
purpose, with the templates as they are.

| Report | Lines | Pages | Time | Memory (most) | File |
|---|---|---|---|---|---|
| Journal, 2 000 vouchers | 8 000 | 145 | 9 s | 0.6 GB | 8 MB |
| Journal, 5 000 vouchers | 20 000 | 361 | 25 s | 1.3 GB | 21 MB |
| Journal, 10 000 vouchers | 40 000 | 722 | 39 s | 2.6 GB | 43 MB |
| General ledger, 2 000 vouchers | 6 000 | 100 | 9 s | 0.6 GB | 8 MB |
| General ledger, 5 000 vouchers | 15 000 | 247 | 23 s | 1.5 GB | 20 MB |
| General ledger, 10 000 vouchers | 30 000 | 493 | 40 s | 2.9 GB | 40 MB |

A line of the journal has five cells and one of the ledger seven: about 1.0 and 1.3 ms a line, 65 and 95 kB
of memory, and 1.1 and 1.3 kB of the file. (The two rows of 5 000 vouchers were measured while the server
was building, and are a little slow for that.)

- The time is in the layout of the tables (`layout_table` in `--timings`: 5.9 of 8.4 seconds), in one pass.
- The tags for assistive technology make the file 13 to 20 times larger (7.1 MB against 0.3 MB for 6 000
  lines of seven cells) and cost almost nothing in time and memory. They are kept.
- The variable Inter costs nothing against a static one, and tabular figures nothing against none.

What it takes to put the reports together, and the whole way through the book host with books of 10 000 and
50 000 vouchers, is measured in branch 3, where there is an address to ask.
