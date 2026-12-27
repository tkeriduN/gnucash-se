# Design 11 – the gateway: accounts, sign-in and several companies (step 6), and the measurements for K1

Status: **built 2026-12-09** (step 6 in [the roadmap](../roadmap.md)); plan approved the same day. What was
built is under "As built" in each section, and where that differs from the plan above it, "As built" is what
holds. Builds on [design 05](05-server-architecture.md) (the architecture and the limits for K1),
[design 08](08-book-host-and-api.md) (the book host and the API) and [design 09](09-web-client.md) (the
session in the web client).

## 1. What the step builds

Today there is only local mode: a single book host per company, one user (`--user`, `--role`) and sign-in
with a one-time code from `gcse open`. After the step several people can sign in with user name and password,
choose among several companies and have different roles in different companies, and all administration is
done in the web client.

The book host already has its half of the contract (design 08 section 4.2): `gcse-server serve --listen unix:…
--trust-headers` takes user, role and request id from `X-GCSE-User`, `X-GCSE-Role` and `X-GCSE-Request-Id`
and only lets in requests from the same Unix user. The gateway is a new program in front of unchanged
book hosts. Local mode remains.

Decisions by Isak 2026-12-09:

- **Storage:** a SQLite file per company in the gateway's data directory as the default. If a PostgreSQL
  connection is configured, the gateway creates a database per company there.
- **All administration in the web client** already now: sign-in, company chooser, own account (password,
  API keys, sessions), users and roles per company, creating a company with a chart template, log.
- **New users get a one-time link** (72 hours) and choose their password themselves. The same link is used
  when a password is to be reset. The administrator never sees the password.
- **K1 is measured as the last branch** in the same round.

Branches, on top of one another: `chore/gateway-groundwork` (0a), `chore/shared-http` (0b),
`feat/session-contract` (1), `feat/gateway-store` (2), `feat/gateway-supervisor` (3), `feat/gateway-proxy`
(4), `feat/gateway-sessions` (5), `feat/gateway-admin-api` (6), `feat/web-sign-in` (7), `feat/web-admin` (8),
`chore/gateway-operations` (9), `feat/k1-measurements` (10).

## 2. Architecture

```
browser / gcse ── HTTPS (Caddy/nginx) ── gcse-gateway (127.0.0.1) ── Unix socket per company ── gcse-server
                                           │
                               control database (SQLite) + data directory
```

### 2.1 The program

`gcse-gateway` is in `se/gateway/` (AGPL-3.0-or-later). It **links nothing of the engine**: a company's
book is touched only by the company's book host. The test `test-gcse-gateway-links` reads the built program
and fails if any of GnuCash's shared libraries, Guile, libdbi or the command layer's names are in it.

Dependencies: libsodium (passwords with argon2id, random numbers, hashes), SQLite (the control database),
libpq (creating a company's database in PostgreSQL) and Boost (Beast, Asio, JSON, program_options), which is
already used.

### 2.2 Threads

- **One IO thread** (Asio) for all connections, the proxy and the supervision of book hosts.
- **One thread for all SQLite.** The control database has one owner; no locks between threads.
- **Two threads for argon2** with a queue of eight. A storm of sign-ins thereby never delays those who are
  already signed in, and the memory is bounded (two computations of 64 MiB each at a time).

No authorisation is held in memory. Every request reads session or key and membership from the database, so
a changed role, a disabled user or a command from `gcse-gateway` on the server applies at once.

### 2.3 The data directory

```
<data>/                         0700, owned by the gateway's user
  gateway.lock                  flock: one gateway per data directory
  control.sqlite                the control database (0600)
  companies/<slug>/book.gnucash the company's book in SQLite mode
  companies/<slug>/lock         flock that the book host inherits (section 6.3)
  run/<slug>.sock               the book host's socket (0600), the directory 0700
```

`slug` is twelve random hexadecimal characters per company. Paths, socket names and database names are built
from it, never from the company's id or name. The socket's path may be at most 100 characters (the book
host's limit); the gateway checks that at start.

### 2.4 Settings

One file (`--config`, mode 0600 required) with: data directory, listening address (`127.0.0.1:PORT`), public
address (`https://bok.example.se`), path to `gcse-server`, the web client's directory, and optionally the
connection to PostgreSQL (host, port, role, password) for the companies' databases. The password for
PostgreSQL is only there.

**The storage URI is never stored in the control database.** The register has kind (`sqlite`, `postgres`)
and name; the URI is put together when the book host is started and is given to it in the environment
(`GCSE_STORAGE_URI`), never on the command line. The book host clears the variable from its environment when
it has read it.

## 3. The control database

SQLite with WAL, `foreign_keys=ON`, `synchronous=FULL`, STRICT tables. The schema has a version in `meta` and
is moved forward by the gateway at start. All SQL is in one file behind a class with domain methods; a second
layer (PostgreSQL) comes only with the SaaS step.

| Table | Columns |
|---|---|
| `meta` | `key`, `value` |
| `organisations` | `id`, `name`, `created_at` |
| `users` | `username` (lower case, `[a-z0-9._@-]`, 3–64 characters, never changed), `display_name`, `password_hash` (empty until chosen), `state` (`invited`, `active`, `disabled`), `auth_version`, `created_at`, `last_login_at` |
| `organisation_members` | `organisation_id`, `username`, `administrator` |
| `companies` | `id` (the book's id), `organisation_id`, `slug`, `name`, `organisation_number`, `language`, `timezone`, `storage_kind`, `storage_name`, `state` (`creating`, `active`, `disabled`), `clean_stop`, `last_load_ms`, `create_key`, `created_at`, `created_by` |
| `memberships` | `username`, `company_id`, `role`, `created_at`, `created_by` |
| `sessions` | `id_hash`, `handle` (public), `username`, `auth_version`, `created_at`, `last_seen_at`, `expires_at`, `user_agent`, `ip` |
| `api_keys` | `key_id` (public), `username`, `name`, `secret_hash`, `company_id`, `role_cap`, `created_at`, `expires_at`, `last_used_at`, `revoked_at` |
| `password_links` | `token_hash`, `username`, `created_at`, `expires_at`, `used_at`, `created_by` |
| `audit_log` | `id`, `at`, `organisation_id`, `actor`, `action`, `target_type`, `target`, `company_id`, `detail` (JSON, never secrets), `request_id`, `ip`, `login` |

Language and time zone are in the register because the book host must be started in the company's language
(`company.language-mismatch` otherwise). `auth_version` is raised when the password is changed or the user is
disabled; a session with an older version is no longer valid.

**Users are never removed, and user names are never reused.** The user name is the signature in the
processing history; a new person with an old name would inherit that history. A user is disabled.

### 3.1 As built (`feat/gateway-store`)

- **`se/gateway/store.hpp/.cpp`**: the class `Store` with the whole schema above as version 1 (`PRAGMA
  user_version`; a database newer than the program is not opened). All SQL is in `store.cpp`. Built in this
  branch: the organisation, users (`create_user`, `update_user`, `users`), passwords (`password_hash`,
  `set_password`, `rehash_password`), one-time links (`create_password_link`, `password_link_user`,
  `use_password_link`) and the log (`audit`, `audit_log`). The tables for companies, memberships, sessions and
  API keys exist, and get their methods in the branches that use them.
- Every change is a `BEGIN IMMEDIATE` transaction, so that the rule about the last administrator holds also
  when a command on the server and the gateway write at the same time. The clock is given from outside, so
  that the tests can move time. An error in the database itself (full disk, broken file) is thrown past the
  callers as an exception.
- **`se/gateway/secrets.hpp/.cpp`**: everything that is cryptography, and all of it is libsodium:
  `hash_password`, `verify_password`, `spend_a_verification` (for an unknown user), `password_needs_rehash`,
  `random_hex`, `token_hash` (SHA-256), `keyed_hash` (BLAKE2b with a key, for the CSRF value) and
  `same_secret`.
- **`se/gateway/config.hpp/.cpp`**: the settings file with lines `name = value` and the section `[postgres]`.
  It is accepted only if it is owned by the gateway's user and cannot be read by anyone else; unknown
  settings are refused; `public-url` must be https without a path, or http on the own computer, unless
  `allow-insecure-public-url = yes`.
- **Commands** (`commands.cpp`): `gcse-gateway init --organisation NAME` (the data directory with
  `companies/` and `run/`, all 0700, and the control database 0600), `user add NAME [--display-name]
  [--admin]`, `user link NAME`, `user set NAME [--display-name] [--administrator yes|no] [--disabled yes|no]`,
  `user list`; all take `--config` (or `GCSE_GATEWAY_CONFIG`) and `--json`. `user add` and `user link` print
  the address `<public-url>/#set-password=<token>`.
- **Root:** the commands refuse to run as root. In a container, where root is the only user,
  `GCSE_GATEWAY_ALLOW_ROOT=yes` says that it is intended; the tests set it when they themselves are run as
  root (the build container and the CI job with PostgreSQL).
- Deviation from the plan: the link carries only the token, not the user name. The user name is given in the
  response when the link is used.
- Tests: `test-gcse-gateway-store` (gtest, 13 test cases: passwords and tokens, the database is made once and
  opened again, a newer database is left untouched, user names, the link's lifetime and single use, password
  change, the last administrator, disabling without removal, the log and that no secret is in the database,
  two processes on the same database) and `test-gcse-gateway-commands` (Python, 13 test cases: the rules of
  the settings file, `init`, the user commands, root).

## 4. Authorisation

- **Organisation** is in the data model from the beginning; in this step there is one. Being
  **administrator of the organisation** is a property of its own, separate from the roles in the companies.
  Whoever has it manages users, companies and memberships and sees the whole log, but has no role in any
  company without giving it to themselves, and that is logged. Whoever creates a company becomes its
  administrator.
- **Role per company:** administrator, accountant, clerk, reader, with the same permissions as today
  (`role_has`). The company's administrator manages the company's members (by exact user name) and sees
  the company's log entries.
- The last active administrator of the organisation cannot be disabled or deprived of the property
  (409 `user.last-administrator`), checked in the same database transaction as the change.
- Whoever is not a member of a company gets 404 `company.not-found`, never 403: that the company exists is
  not something an outsider should be able to find out.
- **API key:** belongs to a user and can be bound to a company and a highest role. The role that is sent to
  the book host is the lowest of the membership's role and the key's cap. A key cannot create keys, change
  passwords or end sessions.

The permissions at server level (in `GET /session`): `users.manage`, `companies.create`, `audit.read`. In
the company `members.manage` is added for the company's administrator; only the gateway gives it, so it is
never seen against a single book host.

## 5. API

### 5.1 Change in the contract (branch 1)

Role and permissions are today global in `GET /session`. They move to the list of companies, since behind
the gateway they are different in different companies:

- `GET /companies` gives `CompanyAccess {id, name, organisation_number?, state, role?, permissions[]}`. It
  answers from the register and therefore works also while a company is loading. `Company` (with ETag, from
  `GET /companies/{company}`) is unchanged.
- `Session` keeps `user`, `login`, `csrf_token` and the server level's `permissions` (an empty list on a
  single book host) and gets `display_name`. `role` disappears.
- `POST /session` takes either `{code}` or `{username, password}`.
- `GET /server` gets `sign_in`: `[password]` at the gateway, `[code]` at a single book host.

The single book host gives the same shapes, so the web client has a single code path.

### 5.2 One description, two programs

`se/api/openapi.yaml` describes both. An operation is marked `x-gcse-served-by: [gateway]` or `[book-host]`
when only one of the programs answers it; without a mark both answer. The book host's contract test skips
the gateway's operations, and a new test runs the whole API through the gateway.

### 5.3 New operations (46 → 62; as built 63, see 5.5)

| Method and path | operationId | Who |
|---|---|---|
| `PUT /account/password` | `changePassword` | Signed in from a browser, with the current password |
| `POST /password-link` | `usePasswordLink` | Whoever has a valid link |
| `GET /account/sessions` | `listOwnSessions` | Signed in from a browser |
| `DELETE /account/sessions/{session}` | `endOwnSession` | Signed in from a browser |
| `GET /account/api-keys` | `listOwnApiKeys` | Signed in |
| `POST /account/api-keys` | `createOwnApiKey` | Signed in from a browser |
| `DELETE /account/api-keys/{key}` | `revokeOwnApiKey` | Signed in from a browser |
| `GET /users` | `listUsers` | Administrator of the organisation |
| `POST /users` | `createUser` | Administrator of the organisation; the response carries the link once |
| `PATCH /users/{username}` | `updateUser` | Administrator of the organisation |
| `POST /users/{username}/password-link` | `createPasswordLink` | Administrator of the organisation |
| `GET /companies/{company}/members` | `listMembers` | The company's administrator or administrator of the organisation |
| `PUT /companies/{company}/members/{username}` | `setMember` | The same |
| `DELETE /companies/{company}/members/{username}` | `removeMember` | The same |
| `POST /companies` | `createCompany` | Administrator of the organisation; with `Idempotency-Key` |
| `GET /audit-log` | `listAuditLog` | Administrator of the organisation; with `company=` the company's administrator |

The three operations under `/companies/{company}/members` are caught by the gateway before the proxy. A test
fails if the book host ever gets a route there.

`/chart-templates` and `/report-layouts` are outside a company but are today answered by the book host
through the engine queue. The gateway answers them itself, from what `gcse-server catalog --json` gives at
start.

New error codes (the families `user`, `password`, `link`, `key`, `member`, `upstream`, and in `auth`
`auth.credentials-invalid`, `auth.throttled`, `auth.busy`) get text in the web client.

### 5.4 As built (`feat/session-contract`)

Only the change in the existing contract; the sixteen new operations come with the branches where the
gateway answers them. The number of operations is unchanged (46), the number of schemas 68.

- **The description:** `CompanyAccess` (the entries in `GET /companies`: `id`, `name`,
  `organisation_number?`, `state` (`ready`, `loading`, `unavailable`), `role?`, `permissions`), `Session`
  without `role` and with `display_name` and the server level's `permissions`, `SessionRequest` as `oneOf` of
  `CodeSignIn` and `PasswordSignIn`, and `sign_in` in `ServerInfo`.
- **The mark `x-gcse-served-by`** (`[book-host]`, `[gateway]`; both if nothing is said) on operations and on
  individual parameters. `check-openapi.py` checks it and exempts what only the gateway answers from the
  rules about `If-Match` and `Idempotency-Key` in a company's book. `Contract` in `test-contract.py` takes
  the program being tested and skips the other program's operations. So far only `createSessionCode` is
  marked.
- **The book host** answers with the new shapes: the list has the company with the caller's role and
  permissions (the state is always `ready`); the session has an empty list; `sign_in` is `[code]` when the
  book host serves the web client and otherwise empty. `POST /session` with user name and password gives
  404 `session.unavailable` (a book host has no users); half the details or both ways at once give 400.
- **The web client:** `company.access` (the open company's entry from the list) and `company.can()`;
  `session.can()` applies only to the server level. The ten pages and the shell ask the company.
  `company.open()` fetches the company and the list at the same time. The role in the user menu is the role
  in the open company.
- Found along the way: the message that someone else had changed the company's details was cleared by the
  same code that fills the form again, and was seen only thanks to the order between two responses. It now
  stays until the next attempt to save.
- Tests: `test-gcse-http` (the shapes, the roles' permissions in the list, the four ways of not signing in
  with a password), `test-gcse-server`, the contract test, and the 56 unchanged Playwright tests against a
  single book host, which are the proof that local mode works as before.

### 5.5 As built (`feat/gateway-admin-api`)

The description now has **63 operations**: the sixteen in the table (one of them, `usePasswordLink`, came in
the branch before) and in addition `GET /users/{username}` (`getUser`), which the web client needs for a
user's page.

- **Where the responses are made.** What only needs the database (own sessions and keys, users, members,
  the log) is in `admin.hpp/.cpp` and runs on the database thread: `admin_request()` is told who is asking
  (`Asker`) and gives the response together with what the front is to do afterwards (`Outcome`: which users,
  sessions and memberships may no longer listen to events, and whether the own cookie is to be forgotten).
  Password change and new company take more than the database and are in the front.
- **Password change** (`PUT /account/password`): only with a browser session, with the current password,
  through the same throttle and the same two threads as the sign-in. A wrong current password gives
  400 `password.incorrect` (not 401, which the client reads as signed out). On a change all of the user's
  sessions are ended and the one asking gets a new cookie and a new `csrf_token` in the response; it is not
  counted as a new sign-in in the log.
- **Own sessions** are listed with a short name (`id`) that opens nothing; ending one's own is signing out.
  **Own keys:** a key can read the list but neither create nor revoke; at most fifty valid ones per user;
  `company` must be a company the owner has a role in (otherwise 404, as for a company that does not
  exist); `expires_at` is read only in the form the API itself writes.
- **A key that is bound to a company or has a role cap has no permissions at server level**, whoever the
  owner is: `GET /session` gives an empty list, and users, companies and log are refused with 403.
- **Users:** `POST /users` gives the user and the link in the same response, once. `PATCH` renames, disables,
  lets in again and gives or takes away the administrator role; whoever is disabled loses their sessions and
  their open streams at once.
- **Members:** three operations under `/companies/{company}/members`, which the gateway answers itself
  (`gcse-server routes` has no route there, and a test keeps it so). The company's administrator gets the
  permission `members.manage` in `GET /companies` (only the gateway gives it: 16 permissions instead of 15).
  Whoever has no role gets 404, whoever has another role 403. The administrator of the organisation sees to
  every company's members without being a member themselves, and can give themselves a role; that is in the
  log.
- **New company** (`POST /companies`): requires `Idempotency-Key` (400 `idempotency.key-missing`); the key is
  the caller's own (the user name is part of it). The chart of accounts is checked against the catalogue
  before anything is put on disk. The book is made by `gcse-server create` on a thread of its own with its
  own connection to the control database, one company at a time (four may wait, then 503), so neither the
  network thread nor the database thread stands still. The book host is started directly and the response
  (`CompanyAccess`, 201 with `Location`) says `loading` until it is ready. The same key again gives the same
  company with `Idempotent-Replay: true`.
- **The log** (`GET /audit-log`): latest first, `limit` and `after` as in the other lists, `company` for
  what concerns a company. The whole log is for the administrator of the organisation; a company's part
  also for the company's administrator. `detail` is an object and is left out when it is empty.
- **`gcse`** needs no change: with `--server http://127.0.0.1:PORT` and the key in `GCSE_TOKEN` it talks to
  the gateway as to a book host.
- **The contract test through the gateway** (`test-gcse-gateway-contract`,
  `se/gateway/test/test-contract-gateway.py`): the book host's scenario over a company's book (`books()` and
  `charts()` in `se/server/test/test-contract.py`, broken out so that they can be shared) is run through the
  gateway, and the gateway's own operations in a scenario of their own. All 62 operations that the gateway
  answers or passes on are performed at least once and held against the description, with the companies in
  SQLite and, through `pg-env`, in PostgreSQL.
- Other tests: `test-gcse-gateway-admin` (Python, 18 test cases: password change, sessions, keys, users,
  members, new companies, the log, `gcse` with a key, and that no secret is in any log),
  `test-gcse-gateway-store` 26 test cases.

## 6. The book hosts

### 6.1 State per company

`creating`, `starting`, `ready`, `stopping`, `backoff`, `failed`, `locked`, `stopped`.

- **Start:** all active companies are started with the gateway, at most two load at the same time. They are
  then kept running (design 05 section 4.1: the web client's start may never take more than three seconds).
  The load time is saved per company.
- **Ready:** the book host's first line on stdout (`{"event":"ready",…}`) is accepted only if its `company`
  is the register's id. Otherwise the book host is stopped and the company becomes `failed`: that catches a
  mixed-up storage. Gives up after 120 seconds.
- **Crash or exit code 1:** restart at once, then after 1, 2, 4 … at most 60 seconds. The counter is reset
  after five minutes as `ready`. Five failures without becoming ready give `failed`.
- **Exit code 3** ("restart me"): restart at once; more than five in ten minutes give `failed`.
- **Exit code 4** (locked): see 6.3. **Exit code 2, 5, 6:** `failed`.

### 6.2 What the client sees

| State | Response |
|---|---|
| `starting`, `backoff` | 503 `company.loading`, `Retry-After: 1`, from the gateway without connecting. The web client already waits on that code. |
| `failed`, `locked` | 503 `company.unavailable`, `Retry-After: 30` |
| The book host disappeared during a read | 503 `company.loading` |
| The book host disappeared during a change | 503 `company.interrupted`: the outcome is unknown, the client reads again |
| The event stream | Closed when the book host goes down |

### 6.3 Locks

- A `flock` on `gateway.lock` prevents two gateways on the same data directory.
- Per company a `flock` is taken on `companies/<slug>/lock`, on a descriptor that the book host
  **inherits**. The lock is then free exactly when none of our book hosts is alive, also if the gateway has
  crashed. The book host dies with the gateway (`PR_SET_PDEATHSIG`).
- If a company's lock is taken at start, an old book host is still alive. It is found through its socket
  (`SO_PEERCRED`), gets SIGTERM and then SIGKILL.
- `--break-lock` is given only when the gateway holds the company's `flock` **and** the register says that
  our previous stop was not clean (`clean_stop = 0`): then the lock left behind by the engine can only be
  ours. If the previous stop was clean, someone else has the book open (an ordinary GnuCash reviewing it):
  the company becomes `locked` and the lock is never broken by itself.
- That the stop was not clean is written to the control database **before** the book host is started, and the
  start waits for it. (Until 2026-12-27 it was written at the same time as the book host was started. A gateway
  that was killed in that moment left a lock behind that the next one took for someone else's.) If the start is
  called off in between, the note is taken back.

### 6.4 Starting a book host

`argv` and the environment are built before `fork`. The child does only what is allowed between `fork` and
`exec`: `prctl(PR_SET_PDEATHSIG)`, a check of the parent, a process group of its own, `dup2` of the pipes and
the lock, `close_range`, `execve`. The environment is explicit: `GCSE_STORAGE_URI` and a short allowlist
(`LOCPATH`, `GNC_UNINSTALLED`, `GNC_BUILDDIR`, `ASAN_OPTIONS`, `LD_LIBRARY_PATH`, `TZ`). The exit is awaited
with `pidfd_open`. The book host's stderr is received and written on with the company's id.

### 6.5 Creating a company

The gateway runs `gcse-server create` as a program of its own, in the background (a chart of accounts from
BAS, the standard Swedish chart of accounts, takes a second or so). In PostgreSQL mode it first creates the
database with libpq. All companies share a role in PostgreSQL in this step; separate roles per company give
no real separation as long as all book hosts run as the same Unix user (noted for the SaaS step).
`gcse-gateway company adopt` registers a book that already exists.

### 6.6 Stopping

Stop accepting, let requests in progress finish (at most 10 s), close streams, SIGTERM to all book hosts
(at most 20 s), SIGKILL to the rest (then `clean_stop` stays at 0), close the database.

### 6.7 As built (`feat/gateway-supervisor`)

- **`process.hpp/.cpp`**: `spawn()` (fork and exec with an explicit environment, standard input from
  `/dev/null`, pipes for stdout and stderr, the company's lock as descriptor 3, everything else marked to be
  closed at exec, `PR_SET_PDEATHSIG`, a process group of its own, and a pipe that says why a failed exec
  failed), `run()` (runs a program to the end with a time limit), `collect()` and `signal_child()` through
  the process's `pidfd`, and `child_environment()` (the allowlist).
- **`supervisor.hpp/.cpp`**: the states `waiting`, `starting`, `ready`, `backoff`, `stopping`, `stopped`,
  `failed`, `locked`, as 6.1 describes them. The reasons that come with `failed` and `locked`: `host.failed`
  (five starts in a row without becoming ready), `host.reload-loop`, `host.usage`, `host.listen`,
  `host.not-started`, `storage.failed`, `storage.locked`, `company.mismatch`, `company.lock-held`. A book
  host that hangs in the start is stopped (`host.start-timeout`) and counted as a failed start. Every change
  of state is logged as `{"event":"company","company":…,"state":…}`, and the book host's own log lines are
  written on with the company's id added.
- **Locks and `--break-lock`** as in 6.3. A book host left behind (the lock taken) is found through its
  socket, gets SIGTERM and after five seconds SIGKILL; after twenty seconds the gateway gives up
  (`company.lock-held`). `--break-lock` is given when the register says that the previous stop was not
  clean, and after a book host of our own has ended without being asked to. After exit code 3 (which is an
  orderly stop) it is not given.
- **`companies.hpp/.cpp`**: `create_company()` (directory 0700, in PostgreSQL mode `CREATE DATABASE` via
  libpq, then `gcse-server create`, then the register; what was set up is removed if any step fails),
  `adopt_company()` (a SQLite book is copied in, a database is used where it is; `gcse-server info` says
  which company it is) and `read_catalog()`. The language is `sv` or `en` and the time zone a name with no
  way out of the system's directory. The storage URI is put together in `storage_uri()` and exists only in
  the child's environment.
- **`Store`** has got the register: `add_company` (with a key for repeated attempts and an optional
  administrator, in one transaction), `companies`, `company`, `company_by_key`, `set_clean_stop`,
  `set_load_time`.
- **Commands:** `gcse-gateway company add|adopt|list` and `gcse-gateway serve [--quiet]`, which in this
  branch starts and supervises the book hosts but does not yet listen on anything. `serve` takes the data
  directory's lock (`gateway.lock`; exit code 4 if another gateway is running), checks that the directories
  are still only the gateway's and writes `{"event":"ready","companies":N}` on stdout.
- **Settings:** the section `[book-hosts]` (`loading-at-once`, `start-timeout-ms`, `stop-timeout-ms`,
  `first-backoff-ms`).
- **The book host** has got `gcse-server info`, which opens the book as a book host does and says which
  company it is (exit code 4 if the book is open somewhere else).
- A company that is set up with `company add` while the gateway is running gets its book host at the next
  start; through the API (branch 6) it is started directly.
- Tests: `test-gcse-gateway-supervisor` (Python, 18 test cases). Fifteen against `fake-book-host.py`, a
  program that ends with the code the test asks for: orderly start and stop with a check of arguments,
  environment and open descriptors; restart after a crash with `--break-lock`; exit code 3; repeated exit
  code 3; the exit codes 2, 4, 5 and 6; five failed starts; a hanging start; the wrong company in the book;
  a book host that does not obey SIGTERM; the book hosts die with the gateway; a book host left behind; at
  most two load at the same time; one gateway per data directory; the directories' permissions; a company
  that cannot be created leaves nothing behind. Three against `gcse-server`: create, serve, kill the book
  host and see it come back with what was registered; take in an existing book; and, where PostgreSQL
  exists, a company in a database of its own without the address with the password ending up in log,
  environment, command line or control database. `test-gcse-gateway-store` has 14 test cases (the
  register), `test-gcse-gateway-commands` 14 and `test-gcse-server` 38 (`info`).

## 7. The proxy

- **Buffer, do not stream.** The whole request is read (16 KiB headers, 1 MiB body, the book host's limits),
  checked, and a new request is built from the parsed form. The response is buffered too (cap 64 MiB). The
  book host builds the responses in memory anyway, and a dead book host can then be answered with a clean
  error instead of a cut-off response.
- **No reuse of connections** towards the book host: one Unix connection per request. A pool brings the race
  in which a change cannot safely be made again. The cost is measured at K1.
- **Caps below the book host's:** at most 128 requests and 60 streams per company, and 4 streams per
  session. Above the caps the gateway itself answers 503 `server.busy`.
- **Time limits:** 120 s for the book host's response, 75 s for an idle connection from the client.
- **Headers to the book host are an allowlist:** `Accept`, `Accept-Language`, `Content-Type`, `If-Match`,
  `If-None-Match`, `Idempotency-Key`, `Last-Event-ID`. The gateway sets `Host`, `Content-Length`,
  `Connection`, `X-GCSE-User`, `X-GCSE-Role`, `X-GCSE-Request-Id`. Everything else is dropped, among others
  `Cookie`, `Authorization`, `X-GCSE-CSRF`, `Origin` and `X-Forwarded-*`.
- **Forgery is refused, it is not washed away:** an incoming `X-GCSE-*` other than `X-GCSE-CSRF` gives 400.
- **Headers back are also an allowlist** (`Content-Type`, `ETag`, `Location`, `Retry-After`, `Allow`,
  `Idempotent-Replay`, `Cache-Control`, `X-Request-Id`, `Server-Timing` with `gateway;dur=` added, and
  others), never `Set-Cookie`. A 401 from a book host becomes 502 `upstream.failed`; otherwise the browser
  would believe that the session had ended.
- **The path:** the company's part must be exactly 32 hexadecimal characters. `%2f`, `%5c`, `%00`, `//`,
  `..` and control characters are refused. The rest is passed on unchanged; the book host checks the id
  again.
- **The event stream** is streamed. The gateway keeps a list of streams per session and closes them at
  sign-out, password change, disabling and change of role.

The HTTP transport (one request at a time, no extra bytes after the request, headers that may only be there
once, limits and time limits) is the one the book host already has in `se/server/server.cpp`. It is moved to
`se/common` in branch 0b and shared, so that there is one hand-written transport and not two.

### 7.1 As built (`feat/gateway-proxy`)

- **`serve` now listens.** `Listener` from `se/common/transport` accepts (2,048 connections, 1,024 streams,
  75 s for an idle connection), `Front` (`front.hpp/.cpp`) decides what is to be done with each request, and
  the control database has a thread of its own (`store-thread.hpp`): a request asks it once (who is the
  caller, does it reach the company, which companies does it reach) and gets the answer back on the network
  thread. The first line on stdout is `{"event":"ready","url":"http://127.0.0.1:PORT","companies":N}`. Exit
  code 6 if the address cannot be listened on.
- **Sign-in in this branch is the API key** (`Authorization: Bearer gcse_<id>_<secret>`). `Store` has got
  `create_api_key`, `api_keys`, `revoke_api_key` and `api_key_holder`, and the memberships: `set_member`,
  `remove_member`, `members`, `member_role`, `companies_of`. A key lets its owner in also if the owner has
  not chosen a password (a program has nothing to choose), but never one who is disabled. When the key was
  last used is noted at most once a minute.
- **The gateway's own responses:** `/health`, `/server` (`sign_in: [password]`) and `/openapi.yaml` without
  sign-in; `GET /session`; `GET /companies` from the register with the caller's role and permissions and the
  book host's state (`ready`, `loading`, `unavailable`); `GET /chart-templates` and `GET /report-layouts`
  from what `gcse-server catalog --json` said at start, in the language that the parameter `language` gives
  (only the gateway has that parameter); and the web client's files outside `/api`, with the same
  `StaticFiles` and CSP as the book host.
- **The proxy** as in section 7: the address is passed on as it came, but only if the company's part is 32
  hexadecimal characters and the path cannot be read in two ways; headers to and from the book host are
  allowlists; incoming `X-GCSE-*` (except the CSRF header), `Expect` and transfer codings other than
  `chunked` are refused; the request id is the gateway's own and goes along to the book host's log;
  `Server-Timing` gets `gateway;dur=` added. Whoever has no role in the company gets 404
  `company.not-found`, word for word the same response as for a company that does not exist. A key bound to
  a company reaches no other, and the role that is sent is the lowest of the membership's and the key's cap.
- **When the book host cannot answer:** 503 `company.loading` (`Retry-After: 1`) while it is starting or
  being restarted, 503 `company.unavailable` (`Retry-After: 30`) if it has given up, 503
  `company.interrupted` if a change was sent but no response came, 502 `upstream.failed` for a response that
  cannot be passed on.
- **The event stream** is read from the book host and passed on piece by piece. It is closed when the book
  host goes down, when the caller leaves, and when the gateway is stopped.
- **Stopping:** the streams are closed, the listener stops accepting and waits out what is in progress, then
  the book hosts are stopped, last the database thread.
- **Commands:** `gcse-gateway member set|remove|list` and `gcse-gateway key add|list|revoke`, for setting up
  and trying without a web client. The setting `openapi-file`.
- **The web client** has got texts for `company.unavailable`, `company.interrupted`, `upstream.failed` and
  `server.unavailable`, and `i18n.test.ts` now also reads `se/gateway/front.cpp`.
- Deferred to branch 6: the whole contract test run through the gateway (it requires that all of the
  gateway's operations exist). A cap per session for streams comes with the sessions in branch 5.
- Tests: `test-gcse-gateway-proxy` (Python, 16 test cases): who the caller is (no key, wrong key, revoked
  key, disabled owner), the list of companies per user and key, the language for the templates, a request
  all the way with signature and request id in the book host's log, conditional requests and HEAD, a company
  without a role, addresses that can be read in two ways, forged headers, Host and Origin, the transport's
  refusals, the web client's files, the event stream and a book host that is killed and comes back, and the
  stop. `test-gcse-gateway-store` has 16 test cases (memberships, keys) and `test-gcse-gateway-commands` 16.

## 8. Sign-in, sessions, keys and links

- **Password:** argon2id (`crypto_pwhash_str`, 64 MiB, 2 passes), recomputed at sign-in when the settings
  have changed. 12 to 1024 bytes.
- **Sign-in:** unknown user, disabled, invited and wrong password give the same response
  (401 `auth.credentials-invalid`) and cost the same time (an unknown user costs a dummy computation).
  After ten failures per user name, known or not: 429 `auth.throttled` with `Retry-After`, growing to
  15 minutes, checked before the computation. If the queue is full: 503 `auth.busy`.
- **Session:** the id is created only by the server at sign-in (256 bits), is stored as a hash and is
  changed at password change. A cookie that is sent along at sign-in is never accepted. Valid for 12 hours
  without activity.
- **Cookie:** `__Host-gcse_session; Secure; HttpOnly; SameSite=Strict; Path=/` when the public address is
  https. The gateway refuses to start with a public http address that is not the own computer, without an
  explicit flag.
- **CSRF:** every change with a cookie requires `Origin` equal to the public address, `Sec-Fetch-Site:
  same-origin` if it is there, and `X-GCSE-CSRF`. The value is derived from the cookie with a keyed hash and
  is not stored. The sign-in itself requires `Origin` and JSON.
- **Host:** must be the public address or the listening address. Links are built from the setting, never
  from `Host`.
- **API key:** `gcse_<id>_<64 hex>`, stored as SHA-256 of the secret, looked up by id and compared in
  constant time. Shown once.
- **One-time link:** 256 bits in the address's fragment (`/#set-password=…`), stored as a hash, one use,
  72 hours. A new link makes older ones invalid. Use ends all of the user's sessions and does not sign in.
- **The first administrator** is set up on the server: `gcse-gateway init`, `gcse-gateway user add --admin
  NAME` prints a link.

### 8.1 As built (`feat/gateway-sessions`)

- **Sign-in** (`POST /session` with `{username, password}`): the request must come from the server's own
  page (`Origin`, and `Sec-Fetch-Site: same-origin` if the header is there) and be JSON. The user name is
  accepted regardless of case. The order is: the throttle (`Throttle`), lookup in the database
  (`Store::credentials`), the computation on one of two threads (`Hashers`), and last the session
  (`Store::create_session`). A one-time code (the book host's way) gives 404 `session.unavailable`.
- **The same response and the same cost** for unknown user, invited, disabled and wrong password:
  401 `auth.credentials-invalid`, always after a computation (`spend_a_verification` when there is nothing
  to compare against). The response is sent only when the attempt is in the log.
- **The throttle** (`logins.hpp`) is in memory and counts per given name, known or not: ten free attempts,
  then 30 s, 60 s and so on up to 15 minutes (429 `auth.throttled` with `Retry-After`), without anything
  being looked up or computed. An attempt in progress counts as failed until it is decided, so many
  simultaneous attempts give no more guesses than many in a row. The right password or an hour without a
  failure resets. At most 10,000 names are held; a name that is shut out is never pushed out by other names.
  The throttle is reset when the gateway is restarted.
- **The computations:** two threads, eight in the queue, after that 503 `auth.busy` (`Retry-After: 1`)
  without anything being held against the name. The password is overwritten in memory when it has been
  used. If the stored form is of an older cost it is recomputed at a successful sign-in.
- **The session:** the cookie's value is 256 random bits and is stored as SHA-256; the session also has a
  short name (`handle`) that opens nothing. It is valid for twelve hours from the latest use (noted per
  minute) and at most thirty days. A user has at most 50 sessions; the oldest have to give way. Password
  change, a used link and disabling end the user's sessions.
- **The cookie:** `__Host-gcse_session=…; Path=/; Secure; HttpOnly; SameSite=Strict` when the public address
  is https, otherwise `gcse_session_PORT` without `Secure` (only the own computer reaches it). No `Max-Age`:
  the cookie ends with the browser, the session on the server. A cookie that is not a session is answered
  with 401 `session.ended` and a request to forget it. A cookie that is sent along at sign-in is never read.
- **CSRF:** every change with a cookie (the sign-out too) requires `Origin`, `Sec-Fetch-Site: same-origin`
  if the header is there, and `X-GCSE-CSRF` equal to `csrf_token` in the session's response. The value is
  BLAKE2b of the cookie with a key that only the gateway has (`Store::secret ("csrf")`) and is not stored.
  Key and cookie in the same request are refused with 400.
- **The one-time link** (`POST /password-link` with `{token, password}`, new operation `usePasswordLink`,
  the 47th): the link is checked before the password is computed; a password under 12 characters or over
  1,024 bytes gives 400 `password.unacceptable` and does not use up the link; a link that is not valid gives
  404 `link.invalid`. Use does not sign in, and closes the user's open streams.
- **Streams:** at most 16 per session. Sign-out closes the session's streams at once. In addition the
  database is asked every fifth second, as long as any stream is open, whether what each stream was opened
  with still holds (`Store::still_listens`): session or key, the user and the role in the company. That also
  catches what is changed from the server's command line.
- **Log:** `login.succeeded`, `login.failed` (with `shut_out_for` when the attempt led to a shut-out),
  `logout` and `password.chosen`, all with the request id. A name that is not any user's is not written in
  the log: it may be a password in the wrong field.
- **Left for branch 6:** changing one's own password (then the session's id is changed too), the list of
  own sessions, and that an administrator can end those of others.
- **Known:** failed attempts with made-up names fill the log with one line per computation (at most
  twenty or so a second); limiting per sender belongs to the proxy in front of the gateway (branch 9) and to
  step 14. A throttle can be used to keep a known user out for as long as someone has the energy to guess.
- Tests: `test-gcse-gateway-sessions` (Python, 23 test cases, a gateway with a real book host): sign-in
  and the cookie, the four ways of failing with the same response and the same time taken, a planted cookie,
  CSRF in all parts, Host, sign-out, streams that are closed with the session and when the role is removed,
  the cap per session, the throttle after ten attempts for a known and an unknown name, 50 simultaneous
  sign-ins (peak memory under 1 GB, `/health` answers as usual), all the refusals of the link, a gateway
  with an https address, and last that no secret the tests used is in the gateway's log or in the
  database's log. `test-gcse-gateway-store` has 25 test cases (the sessions' lifetime, the throttle, the
  threads).

## 9. Security list

Every row gets a refusing test of its own in the branch where the point is built.

| Point | Test |
|---|---|
| Session fixation | Sign in with a planted cookie; the planted value never becomes valid |
| The cookie's properties | Read them in Playwright; start with a public http address is refused |
| CSRF | Each of the three is missing or wrong: 403; sign-in without `Origin`: 403 |
| Host | Foreign `Host`: 400; a link never contains it |
| Enumeration and time | The same response for the four cases; the time within tolerance over several attempts |
| Throttling | The eleventh attempt is refused without a computation; a session in progress is not affected |
| argon2 under load | 50 simultaneous sign-ins: the memory bounded, other requests keep their response time |
| API key | The database never has the secret; a revoked, expired or company-bound key is refused correctly |
| One-time link | The second use, an expired link and an old link after a new one: all are refused; the link is not in the log |
| Smuggling | Double lengths, duplicates, extra bytes, unknown transfer coding: the raw-socket cases are run against the gateway |
| Forged headers | `X-GCSE-User`/`X-GCSE-Role` from outside: 400; the book host's log shows the real user |
| Paths | `%2e%2e`, `%2f`, upper case and 33 characters in the id: 404 or 400 |
| Socket directory | Start with directory 0755 is refused |
| The child's environment | The password for PostgreSQL is neither in `/proc/PID/cmdline` nor in any log, also after a start with the wrong password |
| Stream after sign-out | An open stream is ended within a second |
| Log | Every action gives exactly one line; no line has a secret |
| Never in a log | The whole test log is searched for every secret that the test used |
| Process | Start as root or with settings file 0644 is refused |

Before the question about merge a security review is also run over the gateway code.

## 10. The web client

- `session.svelte.ts`: `signIn(username, password)`, the state "choose a password" (the link is taken from
  the fragment as the code is today), only the server level's permissions.
- `company.svelte.ts`: the list of companies, `access` (role, permissions, state) and `company.can()`; the
  twelve files that call `session.can` change to it.
- `sign-in.svelte` gets the form in password mode and keeps today's card in code mode; new
  `set-password.svelte`.
- `/`: one company leads directly there; several give a chooser with name, number, role and state.
- The shell: switching company in the head of the sidebar; the user menu shows the role in this company
  and links to My account and the administration.
- New pages: `/account`, `/admin/users`, `/admin/companies`, `/admin/log`, `/c/[company]/members`.
- The existing Playwright tests go on running against a single book host (and are thereby the proof of
  local mode); new tests use the fixture `tests/e2e/gateway.ts`.

### 10.1 As built (`feat/web-sign-in`)

- **The session** (`session.svelte.ts`) asks `GET /server` how one signs in here (`way`: `password` or
  `code`) and has got the states `choose-password` and `link-invalid`. The link's token is taken from the
  address's fragment in the same way as the one-time code, is removed from the address bar and the history
  and is held only in memory. `signIn()`, `choosePassword()` (does not sign in), `forgetLink()` and
  `renew()` (for the password change in the next branch).
- **The sign-in** (`sign-in.svelte`): a real form with `autocomplete="username"` and `current-password`,
  without spell-checking and automatic capitals in the user name, and a button that shows the password
  typed (`password-field.svelte`). Errors are answered with the server's code translated, the password
  field is emptied and the user name stays. There is no "forgotten the password" function to click on: the
  text says that an administrator gives a new link. Against a single book host the card about `gcse open` is
  shown as before.
- **Choose a password** (`set-password.svelte`): one field (not two) with `autocomplete="new-password"`, so
  that the browser can suggest and save; at least twelve characters is checked in the client too.
  Afterwards the sign-in is shown with the message that the password is saved. A used-up link gives a page
  of its own with a way to the sign-in.
- **Start** (`routes/+page.svelte`): one company leads directly there; several give a list with name,
  organisation number, role and state; no company gives an explanation. `/?list` shows the list also for
  one who has only one.
- **The shell:** whoever reaches more than one company gets the company name in the sidebar as a menu with
  the other companies (with the role in each) and "All companies". `company.reachable` holds the list.
- The common frame for the pages outside a company is `entry-frame.svelte`; the form is at the top on
  small screens so that the keyboard does not cover the button.
- **Tests:** the fixture `tests/e2e/gateway.ts` starts a real `gcse-gateway` per test file (two companies,
  four users, the built client) and `sign-in.spec.ts` has five scenarios: sign-in with the wrong and the
  right password, the chooser and the switch of company with the keyboard, different roles in different
  companies (and that the server refuses what the page does not show), the link all the way (too short a
  password, saved, signed in without a company, the link a second time), and a session that is ended by a
  new password. The cookie's properties are read in the browser. All pages go through axe. The 56 older
  tests run unchanged against a single book host; together 61.

### 10.2 As built (`feat/web-admin`)

- **The pages outside the companies** are in the route group `routes/(desk)` with a common frame
  (`+layout.svelte`): a row with Companies, My account and, for the administrator of the organisation,
  Users, All companies and Log (`desk-nav.ts`, filtered on the server level's permissions). The company
  chooser (`/`) is in the same frame. Inside a company the same pages are reached from the user menu.
  Against a single book host none of the links are shown.
- **My account** (`/account`): password change (the response gives the new session, `session.renew()`; a
  hidden user name field helps the password manager), browsers signed in with "This one" and signing out of
  the others, and API keys: a new key (name, company, highest role, last day) is shown once in the dialog
  with a copy button (`secret-once.svelte`) and is then no longer on the page.
- **Users** (`/admin/users`): add (the link is shown once), rename, new link, disable and let in again,
  give and take away the administrator role. The server's no (the last administrator) is shown as a
  message.
- **All companies** (`/admin/companies`): a new request condition `GET /companies?all=true` (only the
  gateway, only the administrator of the organisation) gives all companies; those in which the
  administrator has no role come without `role` and with only `members.manage`. A new company is created
  with a chart template and language, with one `Idempotency-Key` per opened dialog; the list reads itself
  again until the company has been read in. Members of any company are reached from here
  (`/admin/companies/[company]`).
- **Members** (`members-panel.svelte`, also on `/c/[company]/members` for the company's administrator, with
  the menu entry Members under System): a role is changed directly in the list, users are added by exact
  user name and removed; below the list is shown what the log has about the company.
- **Log** (`/admin/log`): latest first, filter per company, "Show more" with `after`. The actions have text
  in both languages (`desk.logActions`); a user name that does not exist is shown as unknown.
- **Tests:** `tests/e2e/admin.spec.ts` (five scenarios against a real gateway): a key that is created, used
  and revoked, signing out another browser, password change with the wrong and the right password and a
  continued session; a new user who chooses a password with the link, is disabled and let in again, and the
  last administrator; a new company with BAS 2026 (1,280 accounts) and members of a company without a role
  of one's own; the company's administrator who sees to their own members but not those of others; the log
  for the organisation and per company. All pages go through axe. Together 66 Playwright tests.

## 11. Build and CI

- The gateway is built only where libsodium, SQLite and libpq exist. The inherited workflows from GnuCash do
  not install them and are not touched; the fork's `se-ci.yml` sets `-DGCSE_REQUIRE_GATEWAY=ON`, and there
  a missing library is an error.
- New job **"GnuCash SE under ASAN"** in `se-ci.yml`: all SE tests under address analysis, and an error
  there is an error (the inherited ASAN job may fail without the workflow turning red).
- The tests are called `test-gcse-gateway-*` and thereby come along in `ctest -R test-gcse-`.

### 11.1 As built (`chore/gateway-groundwork`)

- The build image has got `libsodium-dev`, `libsqlite3-dev` and `libpq-dev` (a layer of its own), and the
  web image is rebuilt on top of it.
- `se/gateway/` with `gcse-gateway --version [--json]`, which asks the three libraries what they are, and
  `test-gcse-gateway-links` (four test cases): nothing of the engine among the shared libraries, none of
  the command layer's names in the program, the three libraries linked, and exit code 2 for an unknown
  command.
- `se-ci.yml`: the three packages and `-DGCSE_REQUIRE_GATEWAY=ON` in the jobs with PostgreSQL and with a
  browser, and the new job "GnuCash SE under ASAN".
- The K1 table in `docs/roadmap.md` is corrected according to design 05 section 7.

### 11.2 As built (`chore/shared-http`)

- **`se/common/` has got the library `gcse-common`**, without anything of the engine: `http-message`
  (request, response, the problem response, the headers that all responses carry, the parsing of the
  address, time), `roles` (the four roles and the permission table, with `permission_names()` and
  `lower_role()` as new), `secret` (`secret_hex`, `same_secret`, `write_private`), `log`, `static` (the web
  client's files and CSP) and `transport`.
- **The transport is one:** `Listener` reads one request at a time and hands it over as an `Exchange`, which
  is answered at once, later (from any thread) or taken over as a stream (`stream`, `send`, `close`).
  Everything that is refused at transport level (two lengths, extra bytes after the request, duplicate
  headers, limits) is thereby refused alike for the book host and the gateway. `se/server/server.cpp`
  remains as the book host's part: the queue to the engine thread, the event stream from the journal, the
  heartbeat and the stop (865 lines became about 300 there and about 600 in the transport). The request now
  also carries the address as it came (`target`), which the proxy passes on unchanged.
- A stream that has finished sending has no time limit until there is more to send (before, it was kept
  alive by the heartbeat coming more often than the write limit).
- **`gcse-server catalog [--json]`** prints chart templates and report layouts with titles in both
  languages. `Catalog` cannot be moved out of the book host, since it checks the layouts with the command
  layer; the gateway instead asks the book host once at start.
- **The book host clears `GCSE_STORAGE_URI`** when it has read it: the value is overwritten where the
  process got it (what `/proc/PID/environ` shows) and is taken out of the environment, so that nothing it
  starts inherits it.
- **Errors from `gcse-server create`** are written as a JSON line on stderr (`event: error`, `code`,
  `detail`), as `serve` already did.
- Tests: new `test-gcse-common` (gtest, 9 test cases: the roles, secrets, private files, the problem
  response, addresses, keys, listening addresses); `test-gcse-server` has got three cases (37): the JSON
  line, the catalogue and the cleared environment. That the transport does as before is proved by the
  unchanged tests against the book host's sockets.

### 11.3 As built (`chore/gateway-operations`)

- **[`docs/operations.md`](../operations.md)** describes how the gateway is run on a server: the first
  set-up, where the books are, backup and restore, upgrading, logs, what the proxy is to do, and
  troubleshooting.
- **Examples** in `se/gateway/examples/`: `gateway.conf` (a test reads it in, also with everything that is
  commented out switched on, so that the example cannot become invalid), `gcse-gateway.service` (reviewed
  with `systemd-analyze verify`; not test-run under systemd) and `Caddyfile` (not test-run: no Caddy in the
  build environment).
- **`util/se/web-preview`** now starts the gateway with two users and two companies; the single book host
  remains as `book-host`. The old example company is taken in as a copy. Found along the way: a book that
  the single book host has left locked is refused by `company adopt` (the gateway only breaks its own
  locks), so the script first lets a book host open and close the copy with `--break-lock`; and the gateway
  refused to read a settings file that the build directory's inherited access list had made readable for
  others, despite `umask 077`.

## 12. The measurements for K1 (branch 10)

The limits are in design 05 section 7. What it has not been possible to measure earlier is queue wait with
20 simultaneous users, the web client's start and the number of open companies per GB.

- **Load generator** in Python (the standard library), one process per simulated user, so that the
  measurement is not limited by Python's own locking. A calibration against a request that does not touch
  the engine gives the noise floor.
- **Books** with 10,000 and 50,000 vouchers, optimised build, PostgreSQL through `pg-env`, SQLite as a
  second row.
- **Scenarios:** S1: 20 users with about 2 s think time (70% reads, 20% writes, 8% reports, 2% posting
  plan). S2: 20 users without a pause for two minutes. S3: S1 while someone checks the books and posts a
  month. Proposal: the limit of 100 ms queue wait is judged against S1; S2 and S3 are reported.
- **Reading:** queue wait and engine time from `Server-Timing`, which the gateway lets through and adds its
  own time to; memory per company from `/proc/PID` (`VmRSS`, and `smaps_rollup` for what is shared); server start from the measured load time;
  the web client's start with Playwright from sign-in to the first view; companies per GB by starting 5, 10
  and 20 copies.

### 12.1 As built (`feat/k1-measurements`)

- **`se/tools/gcse-load.py`**: the load generator. One process per user with a key of its own, the mix
  above, a pause with `--think` (0 for S2) and `--heavy` for S3. First a calibration against `/health`.
  Reports the number, the refused and percentiles for wait, queue and engine time per kind of request, as
  text and as JSON.
- **`util/se/k1-measure`**: runs the whole measurement in the build container through `pg-env`: makes the
  books with `gcse-bench`, takes them into a gateway (`company adopt`), reads the load time from the
  gateway's log and the book hosts' memory from `/proc`, runs S1, S3 and S2 against each book in PostgreSQL
  and SQLite, and with `--density` it starts 5, 10 and 20 companies for the measure companies per GB.
- **`gcse-bench generate`** now writes the company's name, currency and language in the book. Without them
  the book host did not open the measurement books (`company.currency-missing`); that was the risk the plan
  pointed out.
- **The web client's start** is measured with `se/web/tests/k1/client-start.spec.ts` (a configuration of its
  own, `playwright.k1.config.ts`, not a part of the tests), against a gateway that the fixture in
  `tests/e2e/gateway.ts` starts with the book that `k1-measure` has left.
- **The result** and the proposed decision are in [design 05](05-server-architecture.md) section 7.1. In
  short: at 10,000 vouchers all limits are met; at 50,000 the queue wait with 20 users is not met, and the
  cause is two scans in the command layer (the voucher list and the trial balance), not the engine.
- **After the security review** (no findings above the bar; the observations are in the review's report): a
  password link for a user who exists is created only in a browser session, so that a key cannot change
  someone's password; a key that is bound to a company or a role may not list the owner's other keys; a
  database error when a company is created gives a response (503) instead of ending the gateway; and the
  page My account says that the keys survive a password change and should be looked over.

## 13. What is not included

- OIDC, trusted headers from an auth proxy, device code for `gcse` over the network and two-factor (step
  14). `gcse` therefore talks to the gateway only on the same computer or through an SSH tunnel in this
  step.
- Self-registration, quotas, several organisations in the interface, PostgreSQL as control database and
  container image (step 16). Sending of links by e-mail (step 10).
- Administration commands in `gcse`: the web client is the administration surface, and `gcse-gateway` is
  enough to get going.
- Stopping book hosts that stand unused. The load time is saved per company, so that the rule can come
  later.
- Idempotency keys that survive a restart of the book host (design 08 section 7, unchanged).

## 14. Taking a company away (step 9b, `feat/remove-company`)

Books that have been imported or locked cannot be emptied again, and a company that was only a try stayed in the
list for ever. An administrator of the organisation can now take a company away.

- `POST /companies/{company}/removal` with the company's name, for one who has signed in with a browser: an API
  key does not do it, and neither does the administrator of the company. The name has to be the one in the list.
  It is a `POST` and not a `DELETE`, since it carries the name and nothing is deleted.
- `gcse-gateway company remove ID --confirm NAME` does the same on the server, while no gateway has the books open.
- **Order.** The book host is stopped. The lock of the company's books is taken; if another program has it, the
  book host is started again and nothing is done (`company.lock-held`). The control database is changed, and then the
  files are moved to `trash/<id>-<time>/` in the data directory, with a `company.json` that says what it was. A
  database in PostgreSQL is renamed to `gcse_trash_<id>_<time>`. If the move fails or the gateway stops in
  between, it is done at the next start. A directory that has come back after the move, made by a gateway that was
  about to open the books, is taken away then if it holds nothing but a lock file.
- **In the control database** the row stays, with `removed_at` and `removed_by` (schema 3). Memberships end, the
  API keys that were for this company alone are revoked, and its mail account with the password is forgotten.
  The log keeps who removed it, its name and its members. The id is not given to another company.
- **Nothing is deleted.** The trash is emptied by hand, and a company is taken back with `gcse-gateway company
  adopt`: [`operations.md`](../operations.md) says how. There is no operation for it in the API. A SQLite book is
  copied together with its `-journal` or `-wal`, so that one that was left half written is put right in the copy.
