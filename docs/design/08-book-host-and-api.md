# Design 08 – the book host, API v1 and `gcse`

Status: **built 2026-12-03** (step 4 of the [roadmap](../roadmap.md)). The API is described in
[`se/api/openapi.yaml`](../../se/api/openapi.yaml) and the command layer has been completed for it (the branch
`feat/api-design`); the book host and the command line client are built against the description (the branch
`feat/book-host`). Section 9 says where what was built differs from the design. Builds on
[design 05](05-server-architecture.md), sections 4–5, and [design 07](07-command-layer.md).

## 1. What the step builds

| Part | Where | What |
|---|---|---|
| API v1 | `se/api/openapi.yaml` | The description is the source: the server is tested against it, and the web client's types are generated from it (step 5) |
| The book host | `se/server/`, the program `gcse-server` | One process per open company: HTTP around `gcse::Company` |
| The command line client | `se/cli/`, the program `gcse` | Talks to a book host (later the gateway) through the API |

Decisions by Isak 2026-12-02: the server part of the event stream is built in this step; the contract tests are
written in Python; the server's texts are in the company's language, and the clients can translate on the
error code.

## 2. The API

### 2.1 Paths

Everything that belongs to a company is under `/api/v1/companies/{company}/…`. The book host serves those
paths itself and refuses another company's id with 404; `GET /api/v1/companies` answers with its only company.
The gateway (step 6) then becomes a pure intermediary that chooses the book host by id, without rewriting
paths, `Location` or the event stream, and the web client does not have to change addresses when the gateway
comes.

| Resource | Calls |
|---|---|
| `/health`, `/server`, `/openapi.yaml` | GET, without signing in |
| `/companies`, `/companies/{company}` | GET; GET, PATCH |
| `…/series` | GET, POST |
| `…/accounts`, `…/accounts/{account}` | GET, POST; GET, PATCH, DELETE |
| `…/vouchers`, `…/vouchers/{voucher}` | GET, POST; GET, PUT, DELETE |
| `…/vouchers/{voucher}/correction` | POST |
| `…/lock`, `…/lock/plan` | GET, POST; GET |
| `…/fiscal-years`, `…/fiscal-years/{year}/close`, `…/result-voucher` | GET, POST; POST; POST |
| `…/history`, `…/verify` | GET; POST |
| `…/reports/trial-balance`, `…/reports/ledger` | GET |
| `…/events` | GET (event stream) |

31 operations and 45 schemas. The names in the API are English; the glossary is in section 8.

### 2.2 Rules

| Area | Rule |
|---|---|
| Field names | `snake_case` |
| Amounts | Decimal numbers as text, never JSON numbers. A number as an amount is refused |
| Date and time | `YYYY-MM-DD`; points in time RFC 3339 in UTC (`entered_at`, `at`) |
| Empty values | A value that is missing is left out of the reply (no `""`, no `null`). That way `required` in the description can be relied on |
| Unknown fields | A request with a field that the description does not have is refused (`request.invalid`). All objects have `additionalProperties: false` |
| Errors | `application/problem+json` (RFC 9457): `type`, `title`, `status`, `detail`, `code`, `field`, `request_id` |
| Versions | Every resource that can be changed has `etag` in the reply and as an `ETag` header. A change requires `If-Match`: without it 428, with an old one 412 |
| Creation | 201 with `Location`. `Idempotency-Key` is optional; the same key within a day gives the first reply again |
| Lists | `{items, next}`; `limit` and `after`. The chart of accounts and the fiscal years are given whole |
| Cache | `Cache-Control: no-store` on everything |

### 2.3 Status codes

| Status | When | Codes from the command layer |
|---|---|---|
| 400 | the request cannot be interpreted | `request.invalid`, `cursor.invalid` |
| 401, 403 | not signed in; lacks the permission | `auth.required`, `auth.forbidden` |
| 404 | the resource does not exist | `*.not-found` without `field`, unknown path, another company |
| 409 | the state does not allow it | `account.number-taken`, `account.in-use`, `account.has-children`, `series.exists`, `voucher.posted`, `voucher.not-posted`, `voucher.already-corrected`, `voucher.date-locked`, `voucher.refused`, `lock.refused`, `correction.refused`, `fiscal-year.refused`, `result.nothing-to-enter` |
| 412 | the resource has been changed since it was read | `conflict` (also a lock plan that no longer holds) |
| 422 | the content is wrong | `date.invalid`, `amount.*`, `voucher.unbalanced`, `voucher.too-few-lines`, `voucher.zero-line`, `voucher.heading-account`, `voucher.unknown-series`, `voucher.foreign-amount-*`, `account.name-missing`, `account.type-unknown`, `account.parent-*`, `currency.unknown`, `series.code-invalid`, `series.period-type-unknown`, `company.name-missing`, `company.deferral-unknown`, `result.account-invalid`, and `*.not-found` with `field` (an id in the request that does not exist) |
| 428 | `If-Match` is missing | `precondition.required` |
| 503 | the server cannot just now | `company.loading`, `server.busy`, `reload-required`, `storage.failed` |

`*.not-found` means two things in the command layer: the resource in the address does not exist (404), or an
id inside the request points wrong (422). The book host tells them apart by whether the error has a `field`.

### 2.4 Locking

A locking cannot be undone. The client therefore reads the plan (`GET …/lock/plan?date=`), shows it, and sends
the plan's `etag` with the locking (`POST …/lock` with `{date, plan_etag}`). If something has been added or
changed in the period since the plan was read, the server answers 412 and nothing is locked.

### 2.5 The event stream

`GET …/events` is an SSE stream. Every successful command gives an event `change` with the resources it
changed (`{"resources": ["vouchers/…", "lock"]}`); the client reads them again itself. The event's `id` is an
epoch (new every time the book host starts) and a sequence number. A client that comes back with a
`Last-Event-ID` that the server no longer has gets `reset` and reads again everything it shows. Heartbeat
every 25 seconds. Who made a change, which window it came from and who is here were added in step 13:
[design 21](21-real-time.md).

## 3. Additions to the command layer (built)

The review before the step found gaps in `gcse::Company` that are closed on the branch `feat/api-design`:

| Addition | Why |
|---|---|
| `needs_reload()`, and that all queries and commands are refused when a command has gone wrong halfway | Earlier only the commands were refused; the queries would have read from memory what the database had rolled back |
| `init_process({language, timezone})` | Sets the language of the engine's texts, the time zone and the date format for the process. The texts of the history are saved for good in that language, so a company is refused in a process that runs another language than the company's |
| `open(uri, {break_lock})` | After a crash the engine's lock is left behind |
| `series()`, `add_series()` | The client cannot choose a series without them. The series that a book has as its default without it being in the list is entered in the list first |
| `update_company()` | Name, organisation number, default series and deferral rule could only be set when the company was created |
| `ledger(LedgerQuery)` in pages | A year can be tens of thousands of lines |
| `LockPlan.etag` and `lock_through(date, plan_etag)` | Section 2.4 |
| `result_voucher(…, text)` | The text was hard-coded in Swedish in the layer |
| `verify()` enters the findings in the processing history | The engine had the function, but it was not called |

Settings for `gnc-prefs` need no source of their own: without a registered source the engine answers with zero
and false, the same on all machines, and the server does not link the part of GnuCash that reads the user's
settings.

## 4. The book host

### 4.1 Threads

The main thread is the **engine thread**: it opens the company and is the only one that calls `gcse::Company`.
A **network thread** runs Asio. A request is handled in two stages:

1. On the network thread: sign-in, permission, parsing and checking of JSON. The result is a finished reply
   (on an error) or a function that takes the company and gives a reply.
2. The function is put in the engine thread's queue, is run there, and the reply is handed back to the network
   thread.

Invalid calls never reach the engine. The queue has a ceiling; above it the book host answers 503 with
`Retry-After`. The time in the queue and the time in the engine are measured per call and given in
`Server-Timing`, which also gives the measure "queue wait" for the checkpoint for the engine (design 05,
section 7).

The network thread starts before the company is loaded: during the loading `/health` answers with `loading`
and everything else with 503 `company.loading` (the requirement that the client is never to be left without an
answer, design 05, section 4.1).

### 4.2 Two ways to listen

| | `unix:PATH` | `127.0.0.1:PORT` |
|---|---|---|
| For | the gateway | standalone running, development, tests |
| Who the caller is | trusted headers (`X-GCSE-User`, `X-GCSE-Role`, `X-GCSE-Request-Id`), only with `--trust-headers` | a secret token (`Authorization: Bearer`), compared in constant time; user and role are given when the book host is started |
| Protection | the socket file is created with the permissions 0600; the caller's user id is checked | only loopback addresses are accepted; `Host` must be the book host's own address; a foreign `Origin` is refused |

The modes are not mixed: trusted headers over TCP give 400, they are not silently disregarded. No CORS headers
are sent.

### 4.3 Limits

Headers at most 16 KiB (431), body at most 1 MiB (413), time limits for reading and writing, at most 256
connections and 64 event streams, no pipelining. A request with both `Content-Length` and
`Transfer-Encoding` is refused: that is the surface where an intermediary and a server can interpret the same
request differently (request smuggling). A body without `Content-Type: application/json` is refused with 415.

### 4.4 Shutdown and errors

- **SIGTERM and SIGINT:** no new connections, the queue is run to its end, the company is closed (the lock is
  released), code 0.
- **The company becomes broken** (`needs_reload()`): everything except `/health` answers 503, and the process
  ends with code 3, which means "restart me". Whoever started the book host (the gateway, or a service manager)
  does so.
- **Lock after a crash:** `--break-lock`. Standalone it is used by someone who knows that no other process has
  the company; the gateway owns the lock per company and gives the flag itself.

### 4.5 Permissions

| Permission | Administrator | Accountant | Clerk | Reader |
|---|---|---|---|---|
| `company.read`, `accounts.read`, `vouchers.read`, `fiscal-years.read`, `reports.read`, `events.read`, `invoices.read`, `bank.read` | x | x | x | x |
| `vouchers.write` (enter, change and remove unposted vouchers), `invoices.write`, `bank.write` | x | x | x | |
| `accounts.write`, `templates.write`, `posting.lock`, `posting.correct`, `fiscal-years.write`, `books.verify`, `invoices.issue`, `sru.file`, `chart.change`, `system-documentation.write` | x | x | | |
| `history.read` | x | x | | x |
| `company.write` (the company's details, series) | x | | | |

The roles are fixed sets of permissions; roles of one's own can be added later without the calls changing.
Every call in the route table has a permission, and a test compares the whole matrix against a table of the
right answers.

### 4.6 Start-up

```
gcse-server create --name NAME [--organisation-number NUMBER] [--currency SEK]
                   [--fiscal-year-start MM-DD] [--language sv] [--timezone Europe/Stockholm]
gcse-server serve  --listen unix:PATH | 127.0.0.1:PORT
                   [--trust-headers] [--connection-file FILE] [--user NAME --role ROLE]
                   [--language sv] [--timezone Europe/Stockholm] [--break-lock]
                   [--heartbeat SECONDS] [--openapi FILE] [--quiet]
gcse-server routes [--json]
```

The storage address is given in the environment variable `GCSE_STORAGE_URI` or in a file
(`--storage-uri-file`); on the command line (`--storage`) only an address without a password is accepted. When
the book host listens it writes one line of JSON on standard output (address, company, epoch). The token is
never printed, only written to `--connection-file` (permissions 0600), where `gcse` reads it. The log is lines
of JSON without bodies, without `Authorization` and without the storage address.

Exit codes: 0, 1 other error, 2 wrong use, 3 restart required, 4 the company is locked, 5 the storage is
missing, exists already or is not an SE book, 6 cannot listen.

### 4.7 The division of the code

- **`gcse-http`**, a core without Beast that can be tested without a network: types of its own for request and
  reply, router (one table: method, template, permission, whether `If-Match` is required, whether
  `Idempotency-Key` is taken), problem replies, conditions, idempotency, sign-in, permissions, JSON in and out,
  the routes, the event journal.
- **The transport:** listener, connection (one template, for TCP and for Unix socket), the engine thread,
  `main`.
- **`se/common/json.cpp`** is the only file that compiles Boost.JSON (header-only), shared with `gcse`. No new
  lines are needed in upstream's CMake.

## 5. `gcse`

```
gcse [--server ADDRESS] [--connection-file FILE] [--company ID] [--json] NOUN VERB …
```

`gcse --help` lists all commands with their flags.

Subcommands: `company show|set`, `account list|show|add|set|rm`,
`voucher list|show|add|set|rm|correct`, `series list|add`, `lock status|plan|run`,
`year list|add|close|result`, `history`, `verify`, `report trial-balance|ledger`, `events`, `server info`.

- Finds the server through a flag, then `GCSE_SERVER` and `GCSE_CONNECTION_FILE`, then
  `$XDG_RUNTIME_DIR/gcse/connection.json`. The token is read from the connection file or `GCSE_TOKEN`. Only a
  server on the own machine is accepted (`http://127.0.0.1:PORT` or `unix:PATH`), since the token would
  otherwise go unprotected over the network. Against a Unix socket that trusts its callers, `--user` and
  `--role` say who is calling.
- `gcse voucher add --date 2026-01-15 --text Hyra 5010:12000 1930:-12000`: account numbers are looked up in
  the chart of accounts. Alternatively a whole voucher as JSON on standard input.
- `set` and `rm` fetch the resource's `etag` and send `If-Match` themselves. `lock run` reads the plan, shows
  it and asks before it locks (`--yes` skips the question).
- `--json` writes the server's reply unchanged, so the same schemas apply.
- Exit codes: 0, 1 refused, 2 wrong use, 3 no contact, 4 not signed in or lacks the permission,
  5 conflict, 6 server error.

## 6. Tests

| Layer | How |
|---|---|
| The description itself | `se/api/test/check-openapi.py` (the test `test-gcse-openapi`): every reference leads somewhere, every schema is valid, objects refuse unknown fields, the field names are `snake_case`, what creates takes `Idempotency-Key`, what changes takes `If-Match` |
| The command layer | `test-gcse-core`: 13 test cases per storage (SQLite, XML, and PostgreSQL through `pg-env`), run in Swedish and Swedish time where the system has the language |
| The core `gcse-http` | gtest without a network, against a real company in SQLite: routing, JSON with errors per field, status codes, conditions, idempotency, the role matrix, token, `Host` and `Origin`, the journal |
| The whole book host | Python (only the standard library), run by ctest: starts `gcse-server` and runs enter, lock, correct, report, check, restart. SIGTERM, aborted process and `--break-lock`. Raw connections for the limits |
| Contract | Python with PyYAML and jsonschema: every request and reply is checked against `openapi.yaml`; the server's routes are compared in both directions against the description; the test fails if a call in the description has never been run |
| `gcse` | `test-gcse-cli`, the same test environment: a whole fiscal year through the commands, output with `--json` against the schemas, exit codes, how the server is found, Unix socket |

The Python tests are skipped where the packages are missing (upstream's workflows), and the command layer's
tests are run in English where the system lacks Swedish language files. The fork's own workflow requires both
(`GCSE_REQUIRE_CONTRACT`, `GCSE_REQUIRE_SV`).

## 7. What is not included, and debts

- Browser sign-in in local mode (one-time code to cookie) and static files: step 5, built 2026-12-03
  ([design 09](09-web-client.md), section 3). The API thereby had 35 operations, and has 40 since the voucher
  templates were added (design 09, section 6.3).
- Accounts, sessions, API keys, locks per company, start and stop of book hosts: step 6.
- Presence and showing of conflicts in the web client: step 13. Windows and macOS: step 15.
- **Idempotency does not survive a restart.** The keys are in memory. A crash between a command having been
  saved and the reply having reached the client can give a duplicated unposted voucher, which can be removed.
- **The engine's refusals have no sub-code.** `lock.refused`, `correction.refused`, `fiscal-year.refused` and
  `voucher.refused` carry the engine's text in the company's language. A client in another language cannot
  translate them until the SE module gives a code per cause.
- **The language cannot be changed** for a company that has a history; the texts there are written for good.
- **One engine thread:** a check (up to 3 s in a large book) or a large locking (2 s) stops everything else in
  the company for that long. Measured with `Server-Timing`.
- **The book host's and the command layer's own error texts are in English.** Only the engine's texts
  (refusals, the processing history) are in the company's language. The decision of 2026-12-02 was that the
  server's texts are in the company's language; what remains is to pass the `detail` texts of the command
  layer and the book host through gettext and translate them (`po/sv.po`). The clients can already translate
  on `code`.
- **Exit with code 3** (the company has to be loaded again) is built but not tried as a process: no test can
  today make a company in SQLite break to order. The core's part (`set_broken`, 503) is tested.
- **`--openapi` points by default into the source tree.** GnuCash SE is not installed yet; the packaging
  (step 15) gives the file a place.

## 8. Glossary

| API | Swedish |
|---|---|
| company | företag |
| account, chart of accounts | konto, kontoplan |
| voucher, line | verifikation, rad |
| series | verifikationsserie |
| posted, preliminary | bokförd (locked and numbered), preliminär |
| lock, lock plan | låsning ("bokför till och med", "Post through" in the English interface), plan för låsningen |
| correction, replacement | rättelseverifikation, ersättande verifikation |
| fiscal year, result voucher | räkenskapsår, verifikation för årets resultat |
| history, event | behandlingshistorik, händelse |
| verify, issue | kontroll, avvikelse |
| trial balance, ledger | saldobalans, huvudbok |
| deferral | senareläggning av bokföringen (posting later: 50 days after the end of the month or of the quarter) |

## 9. As built (2026-12-03)

The API is unchanged from branch A, with one correction in the description: `Problem.detail` had a description
with a comma that YAML read as two keys.

| Area | What was built, where the design was silent or said otherwise |
|---|---|
| `Content-Type` | `application/json` is required when the call has a body. Calls without a body in the description (`…/close`, `…/verify`) are taken without the header; the contract test showed that the design's "every POST" did not agree with the description. The protection against pages on other websites is the token and the check of `Origin`, not this header |
| `Idempotency-Key` | Only successful replies are saved (key + user, 24 hours, at most 10,000 replies and 32 MiB). A refused call did nothing and may be sent again with the same key when it is right. The same key with another request gives 422 `idempotency.key-reused`. The reply on a repeat carries `Idempotent-Replay: true` |
| `If-None-Match` | 304 on the two resources the description names: an account and a voucher |
| HEAD and OPTIONS | Derived from the route table: HEAD answers as GET without a body (with `Content-Length`), OPTIONS with `Allow` |
| Headers given twice | `Host`, `Authorization`, `Content-Type`, `Content-Length`, `Transfer-Encoding`, `If-Match`, `If-None-Match`, `Idempotency-Key`, `Origin`, `Last-Event-ID` and all `X-GCSE-*` are refused (400) if they occur more than once |
| Refused calls in the transport | After a reply that the transport itself gives (431, 413, 400) the connection is closed, but only after the client has received the reply: the book host stops writing, receives for up to two seconds and then closes |
| The event stream | A new listener first gets a line with only `id:` (the position to continue from). `change` carries `{"resources": […]}`, `reset` carries `{}`. The heartbeat is a comment line. The journal holds the 1,024 latest changes; a listener that does not read is closed when 1 MiB is waiting for it. The reply ends with the connection being closed (`Connection: close`) |
| Log | One line of JSON per call on standard error: `event`, `time`, `method`, `path` (without the query part), `status`, `request_id`, `user`, `us` (microseconds), `queue_us`, `engine_us`. In addition `listening`, `stopping`, `stopped` and `error` |
| The ready line | `{"event":"ready","url":…,"company":…,"epoch":…}` on standard output when the company is loaded. The connection file (`{"url", "token"}`) is written already when the book host listens, and is removed when it ends |
| File permissions | The process sets `umask 077`: the book (SQLite), the connection file and the socket file can only be read by the user that runs the book host |
| Unix socket without `--trust-headers` | Allowed: then the token applies, and the headers are refused as over TCP |
| `gcse` | A call that only reads, or that carries a key, is made once more if the reply is lost on the way. `verify` ends with code 5 when the check finds something. `lock run` and `year close` show the plan and ask; without a terminal `--yes` is required |
| CI | No job of its own for the server. The tests are named `test-gcse-*` and are run by `check` in the inherited workflows (Ubuntu, ASAN, Arch, coverage) and by the job "GnuCash SE with PostgreSQL", which also requires Swedish and the contract packages and runs the contract test against both SQLite and PostgreSQL |

Tests (all are run by `ninja check`):

| Test | Content |
|---|---|
| `test-gcse-http` | 20 test cases without a network, against a company in SQLite |
| `test-gcse-server` | 26 test cases against the process: the chain with restart, 80 simultaneous entries, token, `Host`/`Origin`, limits and raw connections, Unix socket, event stream, start and exit (the codes 0, 1, 2, 4, 5, 6), lock after an aborted process |
| `test-gcse-contract` | All 31 operations in the description performed and compared with it, refusals with nine status codes, routes compared in both directions, every query parameter used |
| `test-gcse-cli` | 6 test cases against a book host |

