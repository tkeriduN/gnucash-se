# Design 12 – supporting documents (step 7)

Status: plan approved 2026-12-16 (step 7 in [the roadmap](../roadmap.md)); built branch by branch. What has
been built is under "As built" in each section, and where that differs from the plan above it, "As built" is
what holds. Builds on [design 06](06-engine-for-server.md) (how SE data is stored), [design 07](07-command-layer.md),
[design 08](08-book-host-and-api.md) and [design 11](11-gateway.md).

## 1. What the step builds

A voucher is to refer to the documents it rests on: the receipt, the invoice, the agreement. They are
accounting information (räkenskapsinformation) and are kept as they came, for seven years, easy to bring out
([background](../swedish-requirements.md), sections A1 and A5: BFL ch. 5 §§ 6–7, ch. 7 §§ 1–2). Step 7 lets
them be stored with the company, linked to its vouchers and looked at beside them.

Isak's decisions 2026-12-16:

- **An inbox.** A document can be uploaded before it is in the books, and is entered from there. That also
  meets the rule that vouchers are put in order as they come in while the bookkeeping is postponed
  (BFNAR 3.5).
- **The wrong file on a posted voucher is struck out**, with a reason. It stays where it is.
- **25 MB a file** unless the settings of the gateway say otherwise.

Not in the step: documents by e-mail, reading receipts (OCR), quotas per company (step 16), a ZIP of a whole
year, and attachments to invoices (step 11). Files are not searched for viruses; nothing in them is ever run
on the server.

## 2. The file and the row about it

| What | Where |
|---|---|
| The file | `documents/<two characters>/<sha256>` in the company's directory, readable by its user alone. It is never changed |
| Its name, kind, size, SHA-256, note, who uploaded it and when | `se_documents`, a table in the company's database |
| Which vouchers it belongs to, and whether it is struck out there | `se_document_links`, likewise |

The tables follow those of the processing history (`libgnucash/backend/sql/gnc-se-sql.cpp`) and are written
in the same database transaction as the command. The rows are not kept as KVP of the book, since the engine
writes all the values of the book again whenever one of them is changed. For a book in XML (tests and export)
there is a fallback in KVP, as for the history.

**In which order:** the file is written and made sure of on the disk first, and then the row is saved. Being
interrupted between the two can leave a file without a row, and never a row without its file. Removing goes
the other way round. Half-written files are removed at start. A whole file that no row knows is left, and the
check tells of it: after a restore with an older database those files are the latest documents.

## 3. Rules

| | In the inbox, or on a preliminary voucher | On a posted voucher |
|---|---|---|
| Link a document | yes | yes: what comes late is to be put there |
| Unlink it | yes, and it is in the inbox again | no |
| Strike it out, with a reason | – | yes; it is shown struck out, with who, when and why |
| Delete the document | yes, if no posted voucher has it | no |

- A document can belong to several vouchers (an invoice and its payment).
- When a preliminary voucher is deleted its documents go back to the inbox. A correction with a copy to put
  right gives the copy the documents of the original.
- A file that is there already is taken again, and the answer says where it is (`Document::same_file`): that catches a receipt that
  is about to be entered twice.
- Uploading, linking, striking out and deleting are written in the processing history. The entry of an upload
  has the SHA-256 of the file, so the chain of the history also shows a file that has been exchanged.
- The permissions are those of the vouchers (`vouchers.read`, `vouchers.write`); striking out needs
  `posting.correct`.

### 3.1 As built (`feat/document-store`)

- **The SE module** (`libgnucash/se/gnc-se-documents.*`): `GncSeDocumentStore` has all of what is known in
  memory and is told of each change; one kind of it writes to the tables, one to the slots of an XML book.
  The tables share the code and the hook of the history (`GncSqlSeHistoryBackend`), so no new hook was
  needed. A book from before gets the tables when it is opened.
- A document has a running number in the order they came in, which is not given again.
- **The history** has the kinds `document` (added), `document-removed` and `document-link` (put on a voucher,
  taken off it, struck out, renamed). The first two end with the SHA-256.
- **The check** (`gnc_se_verify()`) finds `document-changed` and `document-missing` (what is known is not
  what the history says was added and removed) and `document-link-broken`. The command layer adds
  `document-file-missing` and `document-file-changed`, by the size of the files. That a link to a posted
  voucher has been taken out of the table behind the back of the program is not found, since the history
  names vouchers as people do; nor is it found that a file of the right size has other contents: that is seen
  when it is read, or by the check that reads all of them.
- **The command layer:** `Company::documents()`, `document()`, `add_document()`, `update_document()`,
  `delete_document()`, `link_document()`, `unlink_document()`, `strike_document()`, `document_list()`;
  `Voucher::documents` and `VoucherQuery::documents`. A document on a voucher is part of the voucher's etag.
- **The files** (`se/core/document-files.*`) know nothing of the engine and can be used from any thread.
  `add_document()` makes sure that the file is in place before it saves the row, and the file of a deleted
  document is removed on the engine's thread, so a file is never removed between the two.
- A document that is struck out on its only voucher is not in the inbox: it has been dealt with. It can still
  be put on another voucher.
- `OpenOptions::documents` is the directory. Without it the documents can be read about and no more.

## 4. Kinds of files

Every kind is taken, since a document is to be kept in the form it came. The kind is decided by what is in
the file, not by its name. PDF, PNG, JPEG, GIF and WebP are shown in the browser; everything else, SVG, HTML
and XML among it, is only given as a download. Every answer with a file has `nosniff` and a closed content
policy of its own. Names are rid of paths and control characters.

## 5. Large requests in the transport

Until now the whole of a request was read, at most 1 MB in 30 seconds, before anybody knew who was asking. A
file is 25 times that, and may come over a slow telephone line. So:

- The headers are read first, and whoever handles the request asks for the body when it is known who the
  caller is and that they may.
- A large body may take as long as it gets further: it is the standstill that is limited. The same goes for a
  large answer.
- All large bodies that are held at one time have a limit together.
- Everything else is as it was.

### 5.1 As built (`feat/large-bodies`)

In `se/common/transport.*`:

- `Listener::leave_body (which)` says which requests are handed over with the body unread. They are then
  `body_pending()`, and `Exchange::read_body (then)` reads it, or says why not: `NoLength` (the request does
  not say how long it is), `TooLarge`, `Busy`. `take_body()` gives the body without copying it.
- A request that is answered without its body having been read is the last one on its connection.
- A client that asks with `Expect: 100-continue` is told to go on when the body is asked for, and not before.
- `TransportLimits` has `large_body` (0: none), `large_bodies` (128 MB together), `stall` (30 s without
  getting further) and `large` (30 minutes in all). An answer of more than 1 MB is written piece by piece
  under the same two times.
- The limit of 1 MB for other requests is held against the length in the headers, before anything is read,
  and against what comes when the length is not said.

Nothing uses it yet: the gateway and the book host do from the branch with the API, where there is a request
to try it with. `test-gcse-common` tries the transport itself over the loopback with a client that sends at
its own pace: 7 test cases.

## 6. The API, the book host, the gateway and `gcse`

Ten operations, which makes 73: `listDocuments` (also the inbox alone), `uploadDocument`, `getDocument`,
`updateDocument`, `deleteDocument`, `getDocumentContent`, `linkDocument`, `unlinkDocument`, `strikeDocument`
and `checkDocuments`. A voucher says which documents it has, and `listVouchers` takes `documents`.

### 6.1 As built (`feat/document-api`)

- **The file is the body**, as it is, and not a form; its name, its note and the voucher to put it on are in
  the address. `Idempotency-Key` covers the file too: the same key with another file is refused.
- **The gateway settles who is asking before a byte is read:** the key or the cookie, the value against other
  sites, the role in the company (`vouchers.write`) and whether the company is running. The book host is given
  the directory (`--documents`, `companies/<name>/documents`, also where the books are in PostgreSQL) and the
  largest size (`--max-document-size`). `[documents] max-size` in `gateway.conf` is in megabytes, and
  `GET /server` says what it is, so that a client can say so before it sends.
- **A book host on its own** keeps the files beside a book in SQLite (`book.gnucash.documents`).
- **Files have two threads of their own in the book host** (`Response::later`, `App::take_file()`): storing,
  reading and checking files keeps neither the network nor the engine waiting.
- **A file that nothing came of** (the key was used, the voucher is not there) is removed again.
- **The content** is held against its SHA-256 before it is given; one that is not what it was is answered
  with 500 and `document.file-unreadable`. It has `Cache-Control: private, no-cache` and an ETag, so a browser
  asks each time and is not sent it twice. The gateway passes on `Content-Disposition` and
  `Content-Security-Policy`, which only such an answer has.
- Linking and unlinking take no `If-Match`: the link is made or it is not. The description says so
  (`x-gcse-no-version`), and the check of it wants a reason.
- `checkDocuments` reads every file. The gateway waits two minutes for an answer, so for a company with very
  many files it is run with `gcse` against the book host.
- The log has neither the names nor the notes of documents, nor the address's query.
- **After the security review** (2026-12-16, nothing above its bar): an address that is not UTF-8 is refused,
  since PostgreSQL refuses such a text and JSON cannot carry it; a note in the address has the limit of the
  description, and control characters in notes are left out; who the caller is, and whether the company is
  theirs, is asked again when the file has come, because that can be half an hour later; a file is taken away
  after a request that came to nothing only if that request put it there; and the history has the note that was
  changed, not only that it was.
- The content of a file may be kept by the browser that fetched it (`private, no-cache`), and is asked for again
  each time, so that a document of 25 MB is not sent each time it is looked at. Other answers are `no-store`.
- `gcse document add|list|show|get|set|link|unlink|strike|rm|check`. A document is named by its number or its
  id. `get` writes over nothing.

## 7. The web client

### 7.1 As built (`feat/web-documents`)

- **Beside the voucher** (`documents-panel.svelte`): the list, the document that is looked at, and where more
  are added. On a wide screen it is a column of its own, as soon as there is a document to look at; otherwise
  it is below the voucher. It is the same on a voucher that exists and on one that is being written.
- **Added** by dropping files anywhere on the page, by pasting, with a button, and on a phone with the camera
  (`document-adder.svelte`). What is pasted is taken as files only if there is no text with it: a cell that was
  copied in a spreadsheet comes both as text and as a picture.
- **Sent one after another**, with `XMLHttpRequest`, because `fetch` does not say how much has been sent
  (`src/lib/documents/`). A file that is larger than `max_document_size` is not sent at all. One that failed is
  sent again with the same `Idempotency-Key`. The browser asks before the client is left while files are sent.
- **Shown by the browser itself:** pictures, and PDF files in a frame. The page's own policy and that of the
  file let Chromium's viewer in, which a test sees to, so no PDF library was needed. A browser that shows no PDF
  file in a page (`navigator.pdfViewerEnabled`, phones) gets a link to open it.
- **A voucher that is not saved yet:** what is added is sent at once and is in the inbox, and is put on the
  voucher when it is saved. A file that is still being sent then is put on the voucher that it was added to, and
  the next voucher does not wait for it. What was added is remembered with the rest of the draft.
- **The version of a voucher covers its documents.** A change that is being written is therefore moved to the
  version that a document made; but not if anything else in the voucher has changed, so that what somebody else
  did is never written over.
- **The same file again:** the answer's `same_file` is looked up, and the voucher that has it is named with a
  link.
- On a posted voucher there is only *Mark as wrong*, with a reason; on one that is not, *Take off*.
- The list of vouchers has the number of documents, without those that were the wrong ones, and a choice of the
  vouchers that have documents or have none.

### 7.2 As built (`feat/web-inbox`)

- **Documents** in the menu is the inbox: a pile of files is dropped there, and one after another is looked at on
  the left and entered on the right. When the voucher is saved its document is put on it, the next document is
  shown, and the focus is where the next voucher begins (the quick line or the date).
- **The same form as for any new voucher** (`voucher-writer.svelte`, which the page for new vouchers uses too),
  with the quick line and the templates. What is being written is kept for the inbox by itself.
- **Several files that are one receipt** are marked *Include* and go on the same voucher.
- **A voucher that exists already:** the latest vouchers without a document are there to choose among, and there
  is a search with text, amount or number (`voucher-finder.svelte`).
- **All documents** can be looked up by name and note, the latest first, with the vouchers that have them. The
  name and the note can be changed; the file cannot.
- The overview says how many documents wait in the inbox, with a link.

## 8. Operations, as built (`chore/document-operations`)

- **Backup** ([`operations.md`](../operations.md), section 4): the files are in the data directory. While the
  service runs, the database is copied first and the files after it, which is the order of section 2 the other
  way round: every document that the copy of the books knows of has its file among those copied later.
- **Taking in a company:** `gcse-gateway company adopt --documents DIRECTORY` copies the files. Without it,
  `FILE.documents` is taken if it is there. Only files that are named as such files are, are taken, and no
  links. `gcse-server info --documents DIRECTORY` then reads them through; a company that lacks some is taken in
  and the command says how many, since the books are what they are and the file may turn up.

## 9. Measured (2026-12-16)

A book of 50,000 vouchers in an optimised build, through the gateway, with the 20 users of scenario S1 (design 05,
section 7). In S4 four others at the same time send, fetch and delete files of 25 MB without a pause, for two
minutes. None of the about 130 files was refused. The limit for the wait for the engine is 100 ms.

| 95th percentile unless stated otherwise | SQLite, S1 | SQLite, S4 | PostgreSQL, S1 | PostgreSQL, S4 |
|---|---|---|---|---|
| Wait for the engine, all the users | 3.3 ms | 10.4 ms | 0.5 ms | 5.4 ms |
| Answer, all the users | 24 ms | 32 ms | 19 ms | 30 ms |
| Sending a file | – | 1.5 s | – | 1.5 s |
| Fetching a file | – | 0.9 s | – | 0.9 s |
| Memory of the book host afterwards | 535 MB | 535 MB | 462 MB | 613 MB, see below |
| Memory at most | 538 MB | 634 MB | 469 MB | 662 MB, see below |

In the first measurement the book host did not give the memory of the files back: with SQLite it was left with
662 MB, after 736 MB at most. The C library learns from the first large block that is freed that such blocks are
common, and keeps them from then on. `Listener::leave_body()` sets the limit instead (`M_MMAP_THRESHOLD`, 1 MB),
and the SQLite columns are measured with that. The PostgreSQL columns are from before it and have not been
measured again.

`util/se/k1-measure --scenarios "S1 S4" --uploads 4` makes the measurement.

## 10. Branches

1. `feat/large-bodies`: section 5.
2. `feat/document-store`: the tables, the files, the rules and the check, in the SE module and the command
   layer.
3. `feat/document-api`: the API, the book host, the gateway and `gcse`.
4. `feat/web-documents`: documents on the voucher.
5. `feat/web-inbox`: the inbox.
6. `chore/document-operations`: backup, adopting a company with its documents, the preview.
