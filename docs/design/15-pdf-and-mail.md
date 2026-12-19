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
  in its log and in what the server tells about itself (`pdf: false` of `GET /server`), and answers a request
  for a PDF with `501 pdf.unavailable`.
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
- The limits as built: 60 s, 4 GiB of address space, 60 MiB for the PDF (256 MiB until branch 3). They are settings of the renderer;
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

### 5.1 As built (`feat/pdf-api`)

- **The request.** `format=json|pdf`, and with `pdf`: `language=sv|en` (the company's without it),
  `download=true` and, for the balance report, the result report and the VAT report, `accounts=false`. What
  says how a PDF is to be is refused without `format=pdf`, and `limit` and `after` with it (400, with the
  field). What is wrong with the request is said before whether the server makes PDFs at all.
- **The answer** is made in two parts. The engine thread puts the report together and hands on what the
  template reads: `language`, `made` (the minute, by the clock of the company), `program`, `company`, `report`
  (what the API answers as JSON, unchanged) and `options`. For the vouchers the engine adds what a reader of
  paper needs and the API leaves to the client: when each was entered by the company's clock, the number of
  the voucher that one corrects, is corrected by or replaces, and what the list was narrowed to, an account
  by its number. Typst then sets it on a thread of its own (`Response::heavy`).
- **The name of the file** is the report, an account if it is of one, the company and the period:
  `Huvudbok 1930 Provbolaget AB 2026-01-01_2026-12-31.pdf`, in the language of the PDF, without what a file
  system could take for something else.
- **Headers:** `Content-Disposition` (`inline`, or `attachment` with `download=true`), the same
  `Content-Security-Policy` as a supporting document, `Cache-Control: private, no-store` (it is made anew of
  the books as they are), and `Server-Timing` with `pdf;dur=`. The log of the server has `pdf_us` for the
  request.
- **Refusals:** `501 pdf.unavailable` (no Typst), `422 report.too-large` (section 6), `503 pdf.too-slow`
  (stopped at the time limit), `500 pdf.failed` (Typst failed; what it said is in the server's log only, since
  it can quote the books), `503 server.busy` (too many are waiting).
- **One at a time.** A book host makes `--pdf-jobs` PDFs at the same time (1 by default) and lets four more
  wait; the request after that is refused at once, before the engine has put its report together
  (`Prepared::heavy`, counted in `server.cpp`). The pool is separate from the one that reads and writes the
  files of the supporting documents, so neither waits for the other, and the engine waits for neither.
- **The book host:** `--typst PROGRAM` (else `typst` in `PATH`), `--pdf-jobs N` (1 to 16), `--pdf-lines N`
  (the limit of section 6), `--pdf-work DIRECTORY` (else beside the connection file or the socket, with
  `.pdf-work` after its name). A Typst that is missing, too old or something else is never a reason not to
  start: the log says `pdf-unavailable` and why. `gcse-server catalog` says whether it finds Typst and the
  templates, so that the gateway knows before any book host runs.
- **The gateway:** `[pdf]` in its settings (`typst`, `jobs`, `lines`), passed on to every book host; `pdf` of
  `GET /server` is what the catalog said; a request with `format=pdf` is waited for seven minutes and not
  two.
- **`gcse`:** `report balance|result|trial-balance|ledger|general-ledger|journal`, of which four are new, each
  with `--posted`; `--compare` and `--layout` on the two statements; and `--pdf --output FILE [--language
  sv|en]` on every report, on `vat report` and on `voucher list`. A file that is there is not written over.
- **Changed from the plan:** `pdf` is told by `GET /server` and not in the company's information, since it is
  a property of the installation and the same for every company. A count of one is written as one ("1
  voucher"). In the journal, the signature of a voucher is shown with the correction it belongs to and not as
  who entered the voucher, which the books do not say.
- Tests: `test-gcse-http` (what the template is given, the names of the files, every refusal, with a script
  in the place of Typst), `test-gcse-server` (every report in both languages with the real Typst, read back
  with `pdftotext`; a report that is too large; a Typst that hangs, with eight requests at once; no Typst; a
  working directory that was left behind), `test-gcse-contract` and `test-gcse-gateway-contract` (every
  operation with `format=pdf` against the description), `test-gcse-cli`, and the gateway's settings and what
  it tells its book hosts.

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
  seconds and on memory 4 GiB, which is room for four times that. (In real books a general ledger costs about
  twice as much a line, since every account has a heading and a table of its own: about 21 seconds and 21 MB
  at the limit; section 13.2.)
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

### 7.1 As built (`feat/mail-sender`)

- **Schema 2 of the control database:** `users.email`; `mail_accounts`, one for each owner (a company's id, or
  empty for the server's) with the server, port, `tls` or `starttls`, the login, the sealed password, the
  sender's name and address, the address for replies, the signature, and when and by whom it was set; and
  `mail_log` (section 9.1). The gateway brings a database of schema 1 to 2 when it opens it.
- **`mail.key`** in the data directory: 32 random bytes as 64 hexadecimal digits, made with `O_EXCL` the first
  time it is needed (of two processes that both find no key, one makes it and the other reads it) and given
  mode 0600 also where the directory has a default ACL. A key that others can read, a link, or a file that is
  not a key is not used. `crypto_secretbox` with a nonce of its own each time a password is sealed. The key is
  not in the database, so a copy of `control.sqlite` alone gives no password; a backup needs both, or the
  passwords are set again.
- The gateway's log says that an account was set or removed, with the server, port, security, sender's
  address, and whether the password was `set`, `kept` or is `none`; never the password, nor a user's address.
- `[mail]` in the settings: `allow-private-hosts` (no), `ca-file` (certificates trusted beside the system's,
  for a relay of one's own), `timeout` (60 seconds) and `per-hour` (100), which branch 5 uses.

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

### 8.1 As built (`feat/mail-sender`)

- **`se/gateway/mail.*`** knows nothing else of the gateway: `check_account`, `check_message`, `compose`,
  `send`. A test program, `gcse-mail-probe`, runs it on what it is given.
- **The message:** `Date` (UTC), `From` (the name in quotes, or as encoded words if it is not ASCII),
  `Reply-To`, `To`, `Subject` (encoded words of UTF-8 and base64 of at most 75 characters, folded),
  `Message-ID` (128 random bits at the domain of the sender), `MIME-Version`. The text is quoted-printable in
  UTF-8, with the signature after `-- `; an attachment is base64, its name in ASCII for old readers and in
  full as RFC 2231 has it. Every line is at most 78 characters, and the whole message is ASCII.
- **Addresses** are ASCII `local@domain` with a domain of two labels at least: no name, no quotation marks,
  no IP literal. An internationalised domain is written in its ASCII form (`xn--…`); an address with letters
  such as å in its local part cannot be sent to (SMTPUTF8 is not used).
- **Handing it in:** libcurl, with the protocols `smtp` and `smtps` and nothing else, no proxy (whatever the
  environment says), and `CURLUSESSL_ALL`, so that a server that does not offer STARTTLS is never given the
  login nor anything else. TLS 1.2 at least; the certificate and the host name are checked against the
  system's certificates and `ca-file`. The address that libcurl connects to is checked in its callback that
  opens the socket, so a name that gives another address the second time it is looked up changes nothing;
  the socket is closed on exec, so that no book host inherits it.
- **The outcome** is `sent`, or one of `mail.private-host`, `mail.unreachable`, `mail.no-answer` (the
  timeout), `mail.tls-failed`, `mail.login-failed`, `mail.refused` (the server said 4xx or 5xx) and
  `mail.failed` (the connection was dropped, and the rest). What the server said is the reply that took the
  message (250) or the last one that refused something, on one line of ASCII of at most 300 characters; what
  libcurl said to the server, which has the login in it, is never looked at.
- **What a message may be:** 1 to 20 recipients, a subject of 1 to 200 characters on one line, a text of at
  most 100 000 characters, 20 MB of attachments together; a signature of at most 2 000 characters. Every text
  is UTF-8 without control characters (line breaks and tabs in the text and the signature).
- Not in this branch: the operations, the limit per hour, the log written, invitations (branch 5).
- Tests: `test-gcse-gateway-mail` (`gcse-mail-probe` against `se/gateway/test/smtp-sink.py`, with
  certificates made by `openssl`): the message read back by Python's `email`; STARTTLS with a login, TLS from
  the start, a server without a login; a server that does not offer STARTTLS, a certificate that nothing
  trusts and one for another host; a private network, by address and by name; a wrong password, a recipient
  and a sender that are refused; a server that hangs at the greeting and in the data, one that drops the
  connection, a port that nobody listens on and a name that is not there; and in every case, that the
  password is in no output. `test-gcse-gateway-store`: sealing and the key file, addresses and hosts, encoded
  headers, private addresses, a database of schema 1, an account with its password sealed, the log of what
  was sent and the count per hour.

## 9. The log of what was sent

A table in the control database: the company (or the server), who sent, when, to whom, the subject, the name,
size and SHA-256 of each attachment, and how it went (taken by the server, or refused and why). The company's
page **Sent** lists it. The file that was sent is not kept: a report can be made again from the books. An
invoice has to be kept as it was sent, and that comes with step 11.

### 9.1 As built (`feat/mail-sender`)

`mail_log` has, for each message tried: when, the account's owner (a company, or the server), the kind
(`message`, `test` or `invitation`), who sent it, the recipients, the subject, each attachment's name, size
and SHA-256, whether it was sent, the code and the server's reply if not, the Message-ID and the request.
The limit per hour counts every message tried with an account, sent or not.

## 10. Invitations

A user may have an e-mail address. When an administrator makes a user, or a new link for one, the link can be
sent to that address from the server's account. A link that is sent is not shown on the screen, and the log
says to whom it went. The link is as before: one use, 72 hours.

### 10.1 As built (`feat/mail-api`)

**Eleven operations**, all the gateway's own (`x-gcse-served-by: [gateway]`); the description has 94.

| Operation | Address | Who |
|---|---|---|
| `getMailAccount`, `setMailAccount`, `removeMailAccount` | `GET`, `PUT`, `DELETE /companies/{company}/mail-account` | reads: `mail.send`; changes: `mail.manage` |
| `testMailAccount` | `POST /companies/{company}/mail-account/test` | `mail.manage` |
| `sendMail`, `listSentMail` | `POST`, `GET /companies/{company}/mail` | `mail.send` |
| `getServerMailAccount`, `setServerMailAccount`, `removeServerMailAccount` | `GET`, `PUT`, `DELETE /mail-account` | an administrator of the organisation; changes in a browser session only |
| `testServerMailAccount` | `POST /mail-account/test` | an administrator of the organisation |
| `listServerMail` | `GET /mail` | an administrator of the organisation |

- **Permissions.** `mail.send` (administrator and accountant) and `mail.manage` (administrator) are given by the
  gateway with a company, as `members.manage` is; a book host that is run on its own sends no mail and does
  not name them. A key with a role in the company counts as that role. The session of an administrator of
  the organisation has `mail.manage` for the server's account.
- **The server's account is changed in a browser only.** It sends the links that passwords are chosen with:
  whoever could point it at a server of their own with a key would read the next invitation. A company's
  account can be changed with a key of its administrator, who could read the company's reports anyway.
- **An account** is `MailAccountChange` in and `MailAccount` out: the password is never given, only
  `password_set`. Without `password` the password that is set stays; an empty one takes it away. It stays only
  while the server, the port, the encryption and the login stay the same: otherwise `422
  mail.password-required`, so that whoever may change the account cannot point it at a server of their own and
  be told the password there (found by the security review). The account
  is checked as `mail::check_account()` checks it (the field is named), not tried: the test message is for
  that. The password is sealed on the database's thread with `mail.key`; a key that cannot be read or made is
  `503 server.unavailable`.
- **Sending** (`se/gateway/front.cpp`, `se/gateway/mailing.*`):
  1. The role, `Content-Type`, `Idempotency-Key` (needed, as for a new company) and the body: the recipients,
     the subject and the text as `check_message()` has them, and at most ten attachments, each an address
     below the company with `format=pdf` once, of plain segments (no `.`, `..`, escaped character or
     fragment).
  2. On the database's thread: the account, a message already sent with the caller's key (then that is the
     answer, `Idempotent-Replay: true`, and nothing is sent), and how many were tried in the last hour. With
     what is on its way, the limit is `[mail] per-hour`: `429 mail.limit` with `Retry-After`. Two requests
     with the same key at once: the second is `409 idempotency.in-progress`.
  3. The attachments are fetched one after the other from the company's book host as the caller, with the
     caller's role, as any request is passed on; an answer that is not `200 application/pdf` stops it. What
     the book host refused a report with is what the message is refused with, with the field
     `attachments[N]`. The name of the file is the one the book host gave.
  4. On a thread of its own (two, and eight that wait; then `503 server.busy`): the password is unsealed,
     the message composed and handed in, and the password forgotten.
  5. The log is written, and the answer is `201` with the entry of the log; a message that was not sent is
     `502` with its code (`mail.refused`, `mail.login-failed` …) and what the server said in `detail`. A
     password that `mail.key` no longer opens is `409 mail.password-unreadable`.
- **Test messages** say that the account works, in the company's language; the server's in Swedish and
  English. They count against the limit as any message.
- **Invitations.** `NewUser` has `email` and `send_link`, `UserChange` has `email` (empty takes it away), and
  `createPasswordLink` takes `{"send": true}`. Whether the link can be sent (an address, the server's account,
  the limit) is known before the user is made: a user is never taken away. A link that was sent is not in the
  answer (`PasswordLink.url` is absent) and `invitation` says to whom it went; one that could not be sent is in
  the answer with `invitation.sent: false` and the code, to be handed over in another way. The message is in
  Swedish and English, since the user has no language here, and its text has the user name, the address of the
  server and when the link ends.
- **`gcse`**: `mail show|set|rm|test|send|list`, with `--server-account` for the server's; the password is read
  from standard in with `--password-stdin`, never from an argument. **`gcse-gateway user add|set --email`.**
- **Changed from the plan:** eleven operations and not "about ten"; no `Idempotency-Key` on the test message
  (it changes nothing that a second one would make wrong); the log does not compare the body of a request
  that comes again with a key, as the book host does, but answers with what was sent.
- Tests: `test-gcse-gateway-mail-api` (against `smtp-sink.py`, with the attachment where the book hosts make
  PDFs): the accounts, who may do what, every refusal before anything is sent (line breaks in addresses and
  the subject, too many recipients, attachments outside the company or not PDFs, what the book host refuses),
  a report sent and its SHA-256 in the log, the same key twice, what the server refuses, a wrong password, the
  log a page at a time, the limit per hour, invitations sent and not sent, `gcse`, and that no password, key,
  cookie or token is in the gateway's log or database. `test-gcse-gateway-contract` carries out every
  operation of mail against the description, where openssl is there for the certificate of the SMTP server.

## 11. The web client

- The reports and the VAT period: **PDF** where **Print** was, which opens the file in the browser; and
  **Send…**, with recipients, subject and text filled in to change. Without Typst on the server the button is
  there but off, and says why.
- The rules for printing the reports are taken out of the style sheet.
- **Settings** has the company's mail account; **Administration** has the server's, the users' addresses and
  "send the link".
- The page **Sent**.

### 11.1 As built (`feat/web-pdf-mail`)

- `report-output.svelte` is beside the period of every report (`report-controls.svelte` takes `output`: the
  address of the PDF below the company, from `src/lib/reports/pdf.ts`, and the report's name) and of the VAT
  period. **PDF** fetches the file first and opens it in a tab of its own (`blob:`), so that a refusal
  (`report.too-large`, `pdf.unavailable`) is said on the page and not as JSON in a new tab; a browser that will
  not open a tab after the wait gets a link. The PDF is in the language of the page (`language`), whatever the
  company's. The whole ledger, a ledger account, the journal and the VAT report carry their choices along
  (`posted`, `compare`, `accounts`).
- **Send…** (`send-dialog.svelte`) is shown to whoever has `mail.send`. It asks for the company's account
  first and, when there is none, says where it is set. The recipients are one field of the type `email` with
  `multiple`, and commas, semicolons and spaces all separate them (`src/lib/mail/recipients.ts`). One
  `Idempotency-Key` is used for what is in the form: sending again after a lost answer sends nothing twice,
  and a changed message gets a new key. What the mail server said is shown after the code's text
  (`describeFailure`).
- `mail-account.svelte` is the account, for a company under **Settings** (read with `mail.send`, changed with
  `mail.manage`) and for the server at **E-mail** under the administration (`/admin/mail`, `mail.manage`). The
  password is a field of the type `password` with `autocomplete="new-password"`, so that a browser does not
  fill in the user's own; a stored one is kept unless a new one is typed or "remove" is ticked. The usual port
  follows the encryption (587 and 465) unless another was typed. A test message is sent from the same place.
- `sent-mail.svelte` is the log, a page at a time: **Sent** in the company's menu (`mail.send`) and below the
  server's account. Each attachment has its name, size and SHA-256.
- **Users** has an address per user, "send the link by e-mail" when a user is added (on when there is an
  address and the server has an account), and "send a new link by e-mail". A link that was sent is not shown;
  one that could not be is shown once, with why.
- The rules for paper are gone from `layout.css`, and with them the `print:` classes, the company names that
  only paper showed and the texts about printing.
- Tests: `tests/e2e/mail.spec.ts` against `smtp-sink.py` with STARTTLS and a certificate of its own, which the
  gateway of the browser tests trusts (`MailSink` in `tests/e2e/gateway.ts`; every gateway of the tests has
  one): the account set and tried, a report sent to two (the PDF in the message), what the mail server
  refuses, the log, a reader who sends nothing, and an invitation by mail. `reports.spec.ts` opens the whole
  ledger as a PDF from a book host on its own, which shows no **Send…**.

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

### 13.2 Through the book host (branch 3)

`util/se/pdf-measure` serves a copy of a book made by `gcse-bench generate` (BAS 2026, about 1 300 accounts,
five fiscal years) in the optimised build, and asks for every report as a PDF for the last fiscal year, its
first quarter and its first month. Engine is the time on the engine thread, Typst the time on the PDF thread.
Logs: `.build/release/pdf-measure2.log`.

10 000 vouchers (`even-medium`):

| Report | Period | Lines | Engine | Typst | Whole request | Pages | File |
|---|---|---|---|---|---|---|---|
| Balance report | year | | 0.01 s | 0.78 s | 0.80 s | 7 | 0.3 MB |
| Result report, with the year before | year | | 0.05 s | 2.04 s | 2.10 s | 18 | 0.9 MB |
| Trial balance | year | | 0.04 s | 2.96 s | 3.00 s | 23 | 1.4 MB |
| General ledger | year | 7 233 | 0.19 s | 15.05 s | 15.26 s | 265 | 16.4 MB |
| General ledger | quarter | 2 506 | 0.09 s | 5.85 s | 5.95 s | 135 | 8.4 MB |
| Journal | year | 7 936 | 0.11 s | 10.39 s | 10.52 s | 136 | 8.3 MB |
| Journal | month | 656 | 0.06 s | 1.09 s | 1.16 s | 12 | 0.7 MB |

50 000 vouchers (`even-full`), and with a fifth of them on one bank account (`skewed-full`):

| Report | Period | Lines | Engine | Typst | Whole request | Pages | File |
|---|---|---|---|---|---|---|---|
| Trial balance | year | | 0.05 s | 3.07 s | 3.12 s | 23 | 1.4 MB |
| General ledger | year | 31 262 | | | 0.23 s | | `report.too-large` |
| General ledger | quarter | 8 784 | 0.54 s | 18.45 s | 19.01 s | 303 | 18.6 MB |
| General ledger | month | 3 688 | 0.50 s | 8.50 s | 9.00 s | 176 | 11.0 MB |
| Journal | year | 39 931 | | | 0.20 s | | `report.too-large` |
| Journal | quarter | 9 980 | 0.35 s | 12.00 s | 12.35 s | 172 | 10.4 MB |
| Ledger of the bank account (skewed) | year | 5 021 | 0.22 s | 9.55 s | 9.78 s | 110 | 6.7 MB |
| Ledger of the bank account (skewed) | month | 399 | 0.07 s | 0.89 s | 0.96 s | 9 | 0.5 MB |

- **The engine is not what takes the time:** under a second for every report, also of 50 000 vouchers; the
  rest is Typst. A refusal for too many lines comes in a quarter of a second, before any line is made.
- **A line of a journal or a ledger of one account takes Typst 1.2 to 1.9 ms; a line of the general
  ledger 2.1 ms**, since each of its about 1 300 accounts has a heading and a table of its own. At the limit
  of 10 000 lines that is about 21 seconds and 21 MB for a general ledger, and 12 seconds and 10 MB for a
  journal: under the time limit of 60 seconds and the gateway's 64 MB. The statements and the trial balance
  of a chart this size take 1 to 3 seconds.
- **Memory:** the book host grows by about 30 MB while a PDF is made (the report as JSON) and gives it back:
  157 MB at the most for 10 000 vouchers (122 before), 566 MB for 50 000 (533 before). What Typst uses is its
  own process, and is in section 13.1.
- The same request varies by up to a third from one run to the next (the server is shared). A year of
  50 000 vouchers is too large as one PDF of the journal or the general ledger: a quarter of it is not.

## 14. Security review

A review of all seven branches against `future` (2026-12-18), reading the code. Header and SMTP injection,
the running of Typst, the addresses of attachments, DNS rebinding, the options given to libcurl, the
permissions, CSRF, idempotency, `mail.key` and the web client held up. What was changed after it, in
`chore/pdf-mail-documentation`:

- **A kept password went to a new server.** A `PUT` of an account without `password` kept the password that
  was set, whatever happened to the host. Whoever may change the account could point it at a server of their
  own, send a test message, and be told the password there in `AUTH`: a valid certificate is no protection
  when the domain is theirs. Now the password is kept only while the server, the port, the encryption and the
  login stay the same; otherwise `422 mail.password-required` (in `Store::set_mail_account()`, so for the
  company's account and the server's alike, and for `gcse`).
- **A key changed where links go.** An organisation administrator's key could change a user's `email`, and
  the next link sent from a browser would go there. `email` is now changed in a browser session only, as a
  link is sent from one.
- **An encoded name in an attachment's address** (`form%61t=json`) was not counted as `format`. The book host
  answered JSON, which the gateway refused, as it takes only `application/pdf`; now the address is refused
  first: a name in its query has no `%`.

Not changed, on purpose or for later:

- A sealed password is not bound to its account (no associated data): it could be moved between rows by one
  who can write to the control database, who has more than that already.
- The test of private addresses does not know every reserved range (for example 198.18.0.0/15 and 6to4), nor
  the gateway's own public address. A connection still needs TLS with a certificate that the host's name is
  in, and what such a server says back is cut to a line of 300 characters.
- What the SMTP server says when it refuses is shown to whoever sent and is in the log of the company. That is
  what makes a refusal understood.
- A company's administrator can send the test message, with its fixed text, to any address.
- A PDF is shown inline from the gateway's address. Typst makes no active content; were files of the user ever
  put in a PDF, `download=true` would be the safer default for them.
