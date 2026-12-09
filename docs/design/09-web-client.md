# Design 09 – the web client

Status: **built 2026-12-05** (step 5a in [the roadmap](../roadmap.md)); written as a plan 2026-12-03. What
was built is under "as built" in sections 3.3, 5.3 and 6. The rest of the web client (step 5b: reports,
posting, corrections, history, fiscal years, settings) is in [design 10](10-reports-and-closing.md), and
signing in with a password and the administration in [design 11](11-gateway.md). Builds on
[design 05](05-server-architecture.md), section 4, and [design 08](08-book-host-and-api.md).

## 1. What the step builds

The web client is the only interface GnuCash SE is to have, for bookkeeping and for administration. Step 5
gives it its core: 5a design system, sign-in, chart of accounts and voucher entry without a mouse; 5b reports,
locks, correction, history, fiscal years and settings.

The gateway (accounts, passwords, several companies) is step 6 and does not exist yet. The web client is
therefore built against a book host on its own in local mode. The addresses (`/c/[company]/…` in the client,
`/api/v1/companies/{company}/…` in the API) are already those that apply behind the gateway, so nothing
moves when it comes.

Decisions by Isak 2026-12-03:

| Question | Decision |
|---|---|
| Review during the build | An SSH tunnel to a port on the development server, and screenshots from the automated tests |
| Entry in 5a | A classic table with Debit/Credit, a quick line and voucher templates |
| Design system | Tailwind CSS and shadcn-svelte, on condition that both are entirely free (section 5.1) |
| Order of work | Design, skeleton, design system with a showcase page and sign-in first; review before the chart of accounts and voucher entry are built |

## 2. Overview

```
browser                                      gcse-server (book host, local mode)
  SvelteKit, static files    <--- GET / ---   the web root (--web-root), read into memory
  data layer (fetch)         <-- /api/v1 -->  App::prepare: who? may they? -> the engine thread
  session cookie + CSRF header                 Sessions (in memory)
```

- The client is static files (SvelteKit in SPA mode). No server rendering and no Node process in operation.
- Everything the client does, it does through API v1. It has no ways of its own into the book.
- `se/api/openapi.yaml` is the source: the client's types are generated from it.

## 3. The book host: the web root and the browser session

### 3.1 Static files

`gcse-server serve --web-root DIRECTORY` serves the web client. The flag is accepted only together with TCP on
loopback and without `--trust-headers`; it also turns on the browser sessions (3.2).

- The whole web root is read into memory when the book host starts (path, content, type, ETag). No file
  system is touched per call, so an address can never lead out of the directory, and the network thread never
  waits for a disk. Limits: 5,000 files and 64 MiB.
- Static files are answered after the check of `Host` (the protection against DNS rebinding) and without
  signing in: the client is free software and contains no secrets.
- Everything under `/api` is and remains API: unknown addresses there give `problem+json`, never the client's
  page.
- An address without a file extension that is not a file gives `index.html` (the client has addresses of its
  own, e.g. `/c/…/vouchers`). A missing file with an extension gives 404. Only GET and HEAD.
- Cache: files under `/_app/immutable/` (names with a hash) get `immutable`; everything else `no-cache` with
  an ETag, so that a new version of the client takes effect at once.
- Security headers on every static answer:

  | Header | Value |
  |---|---|
  | `Content-Security-Policy` | `default-src 'self'; script-src 'self' …; style-src 'self' …; img-src 'self' data:; font-src 'self'; connect-src 'self'; object-src 'none'; base-uri 'none'; form-action 'self'; frame-ancestors 'none'` |
  | `X-Content-Type-Options` | `nosniff` |
  | `Referrer-Policy` | `no-referrer` |
  | `Cross-Origin-Resource-Policy`, `Cross-Origin-Opener-Policy` | `same-origin` |

  SvelteKit puts a small start script directly in `index.html`. The build writes its hash in the file
  `gcse-web.json` in the web root (`{"script-src": ["'sha256-…'"], …}`), which the book host reads and adds
  to the policy. The file is not served. Only hashes are accepted there (and `'unsafe-inline'` for
  `style-src-attr`, if the component library turns out to require it); anything else in the file makes the
  book host refuse to start.

### 3.2 The browser session in local mode

A browser cannot present a token from a file. In local mode it instead exchanges a **one-time code** for a
**session cookie** (design 05, section 4.1).

| Call | Who | What |
|---|---|---|
| `POST /api/v1/session/codes` | only with the token | Gives a one-time code and the address to open: `http://127.0.0.1:PORT/#code=…` |
| `POST /api/v1/session` | anyone, with a valid code | Exchanges the code for a session cookie. Answers with user, role, permissions and CSRF value |
| `GET /api/v1/session` | signed in | Who I am and what I may do (all ways of signing in) |
| `DELETE /api/v1/session` | signed in | Ends the browser session |

- **The code** is 256 random bits, is good once and for 60 seconds (at most 10 minutes if the one who asks
  for it says so). At most eight codes can be outstanding. No code is created when the book host starts, and
  no code is written in the ready line or the log: whoever has the token asks for one when it is needed.
- **`gcse open`** asks for a code and opens the address in the browser, or prints it (`--print`, and always
  when there is no screen).
- **The code is in the fragment of the address** (`#code=`). The fragment is never sent to the server and does
  not come along in `Referer`. The client first asks `GET /session`; if it is already signed in it does not
  care about the code. Otherwise it exchanges the code and then removes it from the address bar.
- **The cookie** is called `gcse_session_<port>` and is set with `HttpOnly; SameSite=Strict; Path=/api`. The
  port is in the name because cookies do not tell ports apart: two book hosts on the same computer would
  otherwise overwrite each other's. `Secure` cannot be set over http on loopback.
- **Protection against other web pages.** The cookie's `SameSite` is not enough: a page on another port on the
  same computer counts as the same site. With cookie sign-in every changing call (everything except GET and
  HEAD) therefore requires that `Origin` is there and is the book host's own, and that the header
  `X-GCSE-CSRF` carries the session's CSRF value, which only the host's own page can read from the answer to
  `GET /session`. If `Sec-Fetch-Site` is there it has to be `same-origin`.
- **The modes are not mixed.** `Authorization` and a session cookie in the same call are refused (400), in the
  same way as the gateway's headers are refused over TCP. The cookie is never accepted over the Unix socket,
  and never on a book host without a web root. `Cookie` may be given only once.
- **Who the session is.** The user and the role that the book host was started with (`--user`, `--role`). Real
  accounts come with the gateway, which then owns the sessions; the contract with the client (`GET /session`,
  the CSRF header) is the same.
- **The sessions are kept in memory**, at most 64 at a time, and end after twelve hours without a call. They
  disappear when the book host is restarted; the client then shows that the session has ended and keeps a
  draft that was begun (4.4).
- The session calls are answered without the engine and before the company is loaded, so that the client is
  there at once and can show that the book is being loaded (the requirement of at most 3 seconds, design 05).

### 3.3 As built (branch A1)

| Part | Where |
|---|---|
| Static files | `se/server/static.hpp/.cpp` (`StaticFiles`), loaded by `main.cpp` with `--web-root`; the hook in `App::prepare` (`se/server/app.cpp`) right after the check of `Host` and `Origin` |
| Sessions | `se/server/session.hpp/.cpp` (`Sessions`, with an injectable clock for the tests); the ways of signing in (`Login`: gateway, token, browser) are decided in one place in `App::prepare` |
| API | Four calls in `se/api/openapi.yaml` (now 35) and the schemas `Session`, `SessionCode`, `NewSessionCode`, `SessionRequest`; the parameter `X-GCSE-CSRF` |
| `gcse open` | `se/cli/gcse.cpp`: opens with `xdg-open` where there is a screen, otherwise (and with `--print`) the address is printed and the code is good for five minutes |

- `POST /session/codes` and `POST /session` answer 201. The rules "what creates takes `Idempotency-Key`" and
  "what changes takes `If-Match`" apply to resources in a company's book (`/companies/…`), not to the
  session; the check of the description (`check-openapi.py`) now says so.
- New error codes: `session.code-invalid` (401; the code is wrong, used or too old), `session.ended` (401;
  the cookie points at a session that no longer exists), `session.csrf` (403; the CSRF value is missing or
  wrong) and `session.unavailable` (404; the book host serves no web client). `request.origin` (403) is also
  given when a change with a cookie lacks `Origin` or has `Sec-Fetch-Site` other than `same-origin`.
- Only the holder of the token may ask for codes; a browser session cannot create more sessions.
- An address with `..` or `//` gives 404 also when it lacks a file extension, instead of the client's page.
- All answers, also the API's, now carry `Cross-Origin-Resource-Policy: same-origin`.
- Tests: `test-gcse-http` 27 test cases (seven new: files, check of `gcse-web.json`, the session store, and
  four with a browser against the core), `test-gcse-server` 33 (seven new against the process),
  `test-gcse-contract` performs all 35 operations, `test-gcse-cli` tries `gcse open`.

## 4. The web project (`se/web/`)

### 4.1 Structure

| Part | Choice |
|---|---|
| Framework | SvelteKit with `adapter-static` in SPA mode (no server rendering), Svelte 5, TypeScript in strict mode, Vite |
| Addresses | `/` (start and sign-in), `/c/[company]/accounts`, `/c/[company]/vouchers`, `/c/[company]/vouchers/new`, …; `/dev/components` (the showcase page) |
| API types | Generated from `se/api/openapi.yaml` with `openapi-typescript`; calls with `openapi-fetch` |
| Data layer | A thin layer on top: `ETag` and `If-Match`, `Idempotency-Key` on what creates, the CSRF header, and errors as `problem+json` |
| Licence | AGPL-3.0-or-later, an SPDX header in every file; components copied in keep MIT |

### 4.2 Languages

Swedish and English, as typed catalogues of our own: `sv.ts` is the source and `en.ts` must satisfy the same
type, so a missing text is a compilation error. No library for it; two languages do not justify one more
dependency tree.

Errors from the server are shown in the user's language through the error code (`code`), not the server's
text. A test requires that every error code the book host can give has a text in both languages. The engine's
own refusals (`lock.refused` and others, which carry the engine's text in the company's language) are shown
with the server's text under a translated heading.

### 4.3 Amounts and dates

- Amounts are decimal numbers as text all the way. A small module of our own counts in integers (millionths,
  the API's resolution); floating point is never used.
- Input the Swedish way: a comma as the decimal separator, a space as the thousands separator, a point is
  accepted.
- Dates: `YYYY-MM-DD` is shown and saved. Short forms on input: `15` (the 15th of the month that is shown),
  `15/1` (15 January of the current year), and `+` or `-` which step one day.

### 4.4 State

- What the client shows it reads from the server; after a change of its own it reads again what was changed.
  On 412 (someone else got there first) a message and the new content are shown. Change stream, presence and
  conflict display are step 13.
- **Drafts.** A voucher that has been begun is kept in `sessionStorage`, so that it survives a reload and a
  new sign-in.
- Choices that concern only the one who is looking (theme, language, the state of the sidebar) are in
  `localStorage`.

## 5. The design system

### 5.1 Foundation and licences

Tailwind CSS 4 and components from shadcn-svelte, checked in under `se/web/src/lib/components/ui/`.
shadcn-svelte is not a library that comes along in operation, but a tool that copies in the components'
source code; the files become the project's own and are adapted here.

Isak's condition is that everything is free software. According to the npm registry 2026-12-03:

| Package | Licence |
|---|---|
| tailwindcss, @tailwindcss/vite | MIT |
| shadcn-svelte, bits-ui, tailwind-merge, tailwind-variants, clsx, tw-animate-css | MIT |
| svelte, @sveltejs/kit, vite, vitest, openapi-typescript, openapi-fetch | MIT |
| typescript, @playwright/test | Apache-2.0 |
| @lucide/svelte (icons) | ISC |
| Inter (typeface) | OFL-1.1 |
| lightningcss (build time), @axe-core/playwright (test) | MPL-2.0 |

Tailwind Labs sells ready-made templates under the name Tailwind Plus; they are not used. The condition is
upheld by a **licence check** in CI: a script of our own goes through the whole locked dependency tree and
fails on every licence that is not on the list (MIT, ISC, BSD-2/3-Clause, Apache-2.0, OFL-1.1, MPL-2.0, 0BSD,
CC0-1.0, BlueOak-1.0.0, Unlicense). The script also writes `THIRD-PARTY-NOTICES`. The licence texts are in
`se/LICENSES/`.

### 5.2 Appearance and accessibility

- Design tokens of our own (CSS variables) for colour, typography, spacing and density. Bookkeeping is tables
  and figures: dense but airy enough to read, tabular figures (`font-variant-numeric: tabular-nums`), amounts
  right-aligned.
- Light and dark mode; the system's choice is the starting point. The colours are pairs (`light-dark()`), and
  the page follows `color-scheme`; a choice of one's own is in `<meta name="color-scheme">` and is set by a
  small script in a file of its own before the first paint (no inline script, because of the policy in 3.1).
  No class is set by script, so the page is right even before the scripts have run.
- Inter, self-hosted. Lucide icons. No resources are fetched from other servers.
- WCAG 2.2 AA: contrast, visible focus that is not hidden by sticky headers, targets of at least 24 px,
  `prefers-reduced-motion`, `forced-colors`. Every view is checked with axe in the tests.
- **The keyboard first.** Everything can be done without a mouse. A command palette (Ctrl+K) to go to a view
  or perform an action, and a help dialog (Ctrl+/) with the keyboard shortcuts. No shortcuts on a single key:
  such a one would fire while someone is typing or speaking to the computer.
- **The showcase page** `/dev/components` shows every component in both themes and in both languages. It is
  the basis for Isak's review and for the screenshots.

### 5.3 As built (branch A2)

| Part | Where |
|---|---|
| Skeleton | `se/web/`: SvelteKit 3.4, Svelte 5.60, Vite 8, Tailwind 4.3, TypeScript 6.0 (the project template's choice; `openapi-typescript` 7 states TypeScript 5 as its requirement but is run here with the project's), all with exact versions in `package.json` |
| Design system | `src/routes/layout.css` (tokens), 25 components from shadcn-svelte 1.8 (the preset "nova", dense) under `src/lib/components/ui/`, Inter, Lucide |
| Languages, theme | `src/lib/i18n/` (`sv.ts`, `en.ts`), `src/lib/theme.svelte.ts`, `static/theme.js` |
| Data layer, session | `src/lib/api/client.ts`, `src/lib/session.svelte.ts`, `src/lib/company.svelte.ts` |
| Shell | `src/lib/components/app/`: sidebar, command palette (Ctrl+K), keyboard help (Ctrl+/), menu for theme and language, sign-in page |
| Views | `/` (on to the company), `/c/[company]` (overview), placeholders for the chart of accounts and vouchers, `/dev/components` (the showcase page) |
| Build environment | the image `gnucash-future-web` (`util/se/containers/future-web/`: Node 24.21, Playwright 1.65 with Chromium), `util/se/web-env`, `util/se/web-preview` |
| CI | the jobs "GnuCash SE web client" and "GnuCash SE web client in a browser" in `se-ci.yml` |

- **What was copied in was changed in four places:** fixed English texts ("Close", "Toggle Sidebar") are
  taken from the language catalogues; the sidebar remembers its state in `localStorage` instead of in a
  cookie (which would otherwise be sent to the server); the sidebar's content area is no longer a `<main>`
  (the view is); and the command palette's name is inside the dialog. The library `mode-watcher` is not used;
  the theme is handled according to 5.2.
- **The menu for theme and language stays open** after a choice, so that both can be set in one go.
- **The content policy in practice:** one inline script (SvelteKit's start) is let in through its hash, and
  `style` attributes are allowed (`style-src-attr 'unsafe-inline'`), since the components set sizes and
  positions on the elements. Style sheets and scripts otherwise only from the server itself. No violations of
  the policy in the tests.
- **Hardening in the book host that came along:** API calls with `Sec-Fetch-Site` other than `same-origin` or
  `none` are refused (403) before any sign-in is tried, whatever they concern; static answers carry
  `X-Frame-Options: DENY` and a `Permissions-Policy` that turns off camera, microphone, location, payment and
  USB.
- **The licence check:** 291 packages in the locked tree, all on the list (227 MIT, 24 Apache-2.0,
  14 MPL-2.0, 10 ISC, 8 BSD-2-Clause, 3 BlueOak-1.0.0, 2 BSD-3-Clause, and one each of OFL-1.1, Python-2.0,
  0BSD and "MIT OR CC0-1.0"). One package, `svelte-toolbelt`, states no licence in `package.json`; it is
  delivered with the text of the MIT licence and has been checked by hand. `THIRD-PARTY-NOTICES` and Inter's
  licence come along with the built client.
- **Tests:** 83 unit tests (among other things that the languages have the same texts and that every error
  code in the server's source code has a text in both languages) and 11 tests in Chromium against a real book
  host: sign-in with a one-time code, sign-out, a session that the server no longer knows, the keyboard, theme
  and language, the showcase page in four combinations. Every test is checked with axe (WCAG 2.2 AA) and
  fails on violations of the content policy.
- **Not done yet:** a development server with fast reloading (Vite) against a book host; today the client is
  built and served by `gcse-server`.

## 6. Views in 5a

### 6.1 Shell

A sidebar with the views, the company's name, language and theme, who is signed in, a link to the source code
(from `GET /server`; AGPL, section 13). The state "the company is being loaded" (503 `company.loading`) is
shown with progress instead of an empty page, and "the session has ended" with how to sign in again
(`gcse open`).

### 6.2 Chart of accounts

A list with number, name, type, currency and balance; search by number or name; add, change, remove. The
balances are fetched from the trial balance (`GET …/reports/trial-balance`) and put together with the list
of accounts in the client; no new call is needed. An account that is in use cannot be removed (409
`account.in-use`), and that is said in plain words.

**As built (branch B, `feat/web-accounts`).** The view `src/routes/c/[company]/accounts/+page.svelte`. The
search matches a number from its beginning and a name anywhere. Hidden accounts are shown only when asked
for. The form is in a dialog with the browser's own fields and lists; an error from the server is attached to
the field it concerns (`field`) and the field gets focus. The currency can be given only when the account is
added. A change sends only what has changed, with `If-Match`; if someone else got there first a message is
shown and the latest is loaded, and nothing is overwritten. Whoever lacks `accounts.write` sees the chart of
accounts without buttons. With the view came `src/lib/money.ts` (amounts as integers in millionths; reading
of Swedish input; formatting per language), `src/lib/dates.ts` and `src/lib/api/errors.ts` (the server's
errors as text in the user's language).

### 6.3 Vouchers

A **list of vouchers** (the latest first, selection by date, series, posted or not, account) and **voucher
entry**. The three ways of entering share one model, `VoucherDraft`: reading, checking and conversion to the
API's `NewVoucher` are there, and the table is a view of it.

**The table**

- Head: date, series, text. Lines: account, name (shown, not typed), debit, credit, line text.
- An ordinary table with real input fields, not `role="grid"`: the grid pattern has two modes (moving and
  typing), and here every cell is always editable. Every field is named by the column heading and the line's
  number.
- The account field is a combobox: type a number or part of a name; number matches before name matches.
- Keys:

  | Key | Does |
  |---|---|
  | Tab, Shift+Tab | Next and previous field, in order |
  | Enter | Next field; in an empty account cell on the last line: save, if the difference is zero |
  | Ctrl+Enter | Save, from anywhere |
  | Up arrow, down arrow | The same column in the line above or below (when the list of accounts is closed) |
  | `=` in an amount field | Fills in what is left for the voucher to balance |
  | Alt+Insert, Ctrl+Delete | New line, remove the line |

- The difference between debit and credit is shown all the time, and is read out to screen readers when a
  field is left.
- The client checks everything itself before it sends (the server reports one error at a time); the server's
  errors are attached to the right cell through `field` (`lines[2].amount`).
- A date in a locked period is warned about at once, not only on saving.
- After saving: a message, and a new empty voucher with the same date and series and the cursor in the date
  field.
- Unposted vouchers can be changed and removed (`If-Match`, 412 is handled). Posted ones are shown locked,
  with correction in 5b.
- Amounts in another currency: the column for the account's currency is shown when an account in another
  currency is chosen, and `foreign_amount` is always preserved on editing.

**As built (branch C, `feat/web-vouchers`).**

| Part | Where |
|---|---|
| The model | `src/lib/vouchers/draft.ts`: the lines hold what has been typed, right or wrong; sums, difference, `=` (what is left), a check that says everything that is wrong at once, and conversion to and from the API with line keys, so that the server's `lines[2].amount` ends up on the right cell |
| The account field | `src/lib/components/app/account-combobox.svelte`: ARIA combobox with a list. Focus stays in the field; the list is drawn on top (`popover`) so that the table's frame does not cut it off |
| The form | `src/lib/components/app/voucher-editor.svelte`, used by `…/vouchers/new` and `…/vouchers/[voucher]` |
| The list | `…/vouchers/+page.svelte`: the latest first (`order=desc`), 50 at a time with "Show more", selection by date, series, status and account |
| Dates | `parseDateInput()` in `src/lib/dates.ts`: `15`, `15/1`, `0115`, `260115`, `+`, `-`, `+3` |

- The account field: a digit or a part of the name opens the list; number matches before name matches; Enter
  and Tab take the account pointed at; Alt+Down arrow opens the list without anything having been typed. When
  the list is closed the arrows are the form's (the line above or below). An exact number, or a single match,
  becomes the account when the field is left.
- There is always an empty line last to go on in, and a voucher has at least two lines.
- Errors are shown together at the top (`role="alert"`) with line numbers, every faulty field is marked
  (`aria-invalid`) and points at its text, and the first faulty field gets focus. An error disappears when
  the field is typed in.
- The difference is visible all the time but is read out only when an amount field is left.
- The draft of a new voucher is in `sessionStorage` (`gcse-draft-<company>`) until it is saved or cleared.
  After saving, the next one begins with the same date and series, with the date selected.
- A posted voucher is shown as it stands, without fields. An unposted one is changed (PUT with `If-Match`) or
  removed after a question; if someone else has changed it that is said, and nothing is overwritten.
- Addition to the API: `order=asc|desc` on `GET …/vouchers` (`VoucherQuery.descending` in the command
  layer).
- Two faults that the tests in a browser found during the build: the page loaded itself twice and then
  emptied what had been typed in the meantime, and the list lost a selection that was changed while an answer
  was on its way. Both are fixed (one load; only the answer to the latest question is shown).

**The quick line**

A whole voucher on one line, in the same form as `gcse voucher add` with a few additions:

```
15 Hyra januari 5010:12000 1930:=
[date] [text …] ACCOUNT:AMOUNT[@FOREIGN] …
```

- The date is optional (otherwise the one in the head) and takes the short forms in 4.3.
- The colon makes the lines unambiguous against the text. A positive amount is debit and a negative one
  credit; `=` is what is left; `12000k` and `12000d` are accepted as credit and debit.
- The line is read in the client while one types and is previewed in the table; Enter moves it over there,
  and one more Enter saves (or Ctrl+Enter at once).

**As built (branch D, `feat/web-quick-line`).** The reading is in `src/lib/vouchers/quick-line.ts` and the
field in `src/lib/components/app/quick-line.svelte`, at the top of the page for a new voucher (the field
before the date, Shift+Tab from the start).

- A part that is an account number, a colon and an amount is a line; everything else is date and text. The
  first part is the date if it can be read as one (otherwise the voucher keeps the table's date).
- Amounts: positive is debit, negative credit; `k` (or `c`) and `d` after the amount say the side and take
  precedence over the sign; `=` is what is left, on at most one line; after `@` comes the amount in the
  account's currency.
- What cannot be read is said part by part ("4711:100: there is no such account"), in the preview while one
  types and aloud (`role="alert"`) only when the line is asked to be taken. A line with errors changes
  nothing.
- Enter puts the line in the table and sets focus on the save button, so that one more Enter saves.
  Ctrl+Enter saves at once. After a save that came from the quick line the next voucher begins there.
- The next line can be typed and sent while the previous voucher is on its way to the server: the line then
  waits in its field until the table is free. (Fixed 2026-12-09: earlier the line was written into the
  previous voucher's table, the save was skipped and the line disappeared without a message. The fault first
  showed in CI, where the server is slow.) If the previous voucher was not saved the line stays in the field
  and nothing is overwritten.
- Invoking templates (`/hyra 12000`) came with the templates in branch E; see below.

**Voucher templates**

- A template has a name, text, series and lines. Every line has an account, a side (debit or credit), a line
  text and a share: a fixed amount, a percentage of the template's amount, or "the rest". Exactly one line is
  "the rest" and takes the rounding.
- Used from the table (choose a template, give an amount) or from the quick line: `/hyra 12000`.
- New resource `…/voucher-templates` (list, create, get, change, remove; `ETag` and `If-Match`). Reading for
  all roles, writing for administrator and accountant.
- Storage: flat keys `se-template:<id>` in the book's data through new functions in the SE module, within a
  command transaction. The settings function (`gnc_se_book_set_setting`) will not do: it enters the whole
  value in the processing history on every change and takes at most 40 characters in the name. Limits: 200
  templates, 40 lines per template.
- A change of a template gives a short event in the processing history (the template's name, not the
  content). An account that a template points at cannot be removed.

**As built (branch E, `feat/web-templates`).** The templates go through all layers.

- **The engine** (`libgnucash/se`): `gnc_se_book_get_templates/get_template/set_template/remove_template`. A
  template is one key `se-template:<id>` on the book (id = 32 hex digits), with the value
  `<length of the name>:<name><content>`, that is, one row in the SQL backend. The engine does not interpret
  the content; it keeps the limits (200 templates, 3,500 bytes for name and content, no control characters),
  sees to it that two templates do not have the same name and enters "The voucher template “X” was added /
  was changed / was removed" in the processing history (type `settings`). A change that changes nothing gives
  no event.
- **The command layer** (`se/core`): `Company::templates()`, `voucher_template()`, `create_template()`,
  `update_template()`, `delete_template()`. The content is stored as text: `1;` (the format), the voucher's
  text, the series, and per line account, side, share, value and line text, with `|` between and `;` after;
  `%`, `;`, `|` and control characters in the texts are written as `%XX`. Checks: name (at most 60
  characters, one line, no spaces first or last, unique regardless of case), series, 2–40 lines, accounts
  that exist and can be posted to, exactly one rest line, value above zero (amounts with the currency's
  decimals, percentages at most 1000).
- **Deviation from the plan:** an account that a template uses is refused with the code of its own
  `account.in-template` (not `account.in-use`), so that the client can say why. The same code refuses to make
  such an account a heading account. The rest line has no side: it ends up where the voucher balances.
- **The API:** `/companies/{company}/voucher-templates` and `…/{template}` (five calls; the API thereby has
  40). Reading with `vouchers.read`, writing with the new permission `templates.write` (administrator and
  accountant). The list comes whole and in order of name. `gcse template list|show|add|rm`, with lines written
  `ACCOUNT:SHARE`: `1930:-100% 2640:20% 5010:=`.
- **The client:** the calculation is in `src/lib/vouchers/templates.ts`. Percentages are counted in integers
  (millionths), rounded each on its own to the currency's decimals (a half is rounded away from zero, as the
  server does), and the rest line takes what is left over, so the voucher always balances. The number of
  decimals is taken from the browser's knowledge of the currency (`Intl.NumberFormat`).
  - In voucher entry: the fields Template and Amount to spread below the quick line (shown when there are
    templates). The template is put in the table only when it is asked for (the button, or Enter in the
    amount field), never merely by being chosen. Without an amount the accounts come without amounts, to be
    filled in. Focus lands on the save button.
  - On the quick line: `[date] [text …] /NAME [AMOUNT]`. The name is the template's, regardless of case, or
    as much of its beginning as tells it apart from the others. A text before the slash replaces the
    template's.
  - The view Voucher templates (`/c/<company>/templates`): a list with every line's share, and add, change
    and remove for whoever has `templates.write`. The dialog (`template-dialog.svelte`) says everything that
    is wrong at once and sets focus in the first faulty field; choosing "The rest" on a line takes it from
    the line that had it. "Save as template" in voucher entry opens the same dialog with the voucher's
    accounts and amounts, and the last line as the rest line.
- **Found along the way:** the XML storage names its backup after the second, so a third save within the same
  second fails. The command layer swallowed that error when a company was closed; now a warning is written in
  the log. (Shows only in tests: the book host does not save that often, and the server uses SQL.)

### 6.4 Additions to the API during 5a

Only additions within v1; the contract test is extended so that every new call is run.

| Addition | Branch |
|---|---|
| The session calls (3.2) | A1 |
| `order=desc` on the list of vouchers (today ascending only) | C |
| The voucher templates | E |

Search by text, voucher number and amount, and balance sheet and income statement, belong to 5b.

## 7. 5b in brief

Reports (trial balance, general ledger, and new calls for balance sheet and income statement), locking with
the plan shown beforehand, correction of posted vouchers, the processing history, fiscal years with the
closing transfer, and settings (the company's details, series). Planned in a round of its own when 5a is
built and reviewed.

## 8. Tests and build environment

| Layer | How |
|---|---|
| The book host's session and static files | `test-gcse-http` (without a network): single use, an expired code, the wrong `Origin`, a missing CSRF header, a cookie over the Unix socket, two ways of signing in in one call, paths, cache and security headers. `test-gcse-server` against the process, and `test-gcse-contract` runs the new calls |
| The client's logic | Vitest: amounts, dates, the reading of the quick line, `VoucherDraft`, the data layer, that the language catalogues are complete |
| The whole client | Playwright against a real `gcse-server` with a fresh book per test file (seeded through the API): sign-in, chart of accounts, voucher entry without a mouse. An axe check per view, a test that fails on violations of the content policy, screenshots in both themes and in both languages |
| Licences | The licence check (5.1) |

- **Build environment:** the image `gnucash-future-web` is the build image with Node and Playwright's
  Chromium; the script `util/se/web-env` runs commands in it. The dependencies are installed with exact,
  locked versions and without install scripts (`npm ci --ignore-scripts`).
- **CI:** the jobs `web` (lint, type check, Vitest, build, licence check) and `web-e2e` (builds the book
  host, runs Playwright, saves the screenshots) in `se-ci.yml`.
- **Review:** `util/se/web-preview` starts a book host with the web root on a fixed port on the development
  server's 127.0.0.1 and prints the address with a one-time code. It is reached with
  `ssh -L PORT:127.0.0.1:PORT …` with the same port number at both ends, since the book host answers only on
  its own address.

## 9. Order

| Branch | Content |
|---|---|
| A1 `feat/web-session` | This design; static files and browser session in the book host; `gcse open`; additions to the API description; tests |
| A2 `feat/web-foundation` | The web image, the skeleton in `se/web/`, the design system with the showcase page, the sign-in, the shell, the licence check, the CI jobs, `web-preview`. **Review by Isak** |
| B `feat/web-accounts` | The chart of accounts |
| C `feat/web-vouchers` | Entry with the table, list of vouchers, change and remove |
| D `feat/web-quick-line` | The quick line |
| E `feat/web-templates` | The voucher templates through all layers |
| 5b | Planning of its own |

## 10. What is not included, and risks

- Accounts, passwords, several companies and a sign-in page with a user name: the gateway, step 6.
- Change stream, presence and conflict display in the client: step 13. Packaging and a window of its own:
  step 15.
- Supporting documents, VAT and invoices: steps 7, 8 and 11.
- **The toolchain is new** (SvelteKit 3, Vite 8, TypeScript 7, Tailwind 4) and untried here; it is tried
  first in A2, and the versions are locked.
- **Security code by hand** (session, CSRF, content policy): a small branch of its own, negative tests, ASAN.
- **The scope:** the quick line and the templates make 5a larger; the templates go through engine, command
  layer, API and client.
- **The appearance** cannot be judged in a design document; hence the review after A2.
