# Design 23 – Local mode and packages (step 15)

Written before the code of step 15, which is built in three branches: `feat/book-hosts-on-demand`,
`feat/local-mode` and `feat/install-and-packages`. What has been built is under "As built" in each section, and
where that differs from the plan above it, "As built" is what holds. Builds on [design 11](11-gateway.md) (the
gateway and how it runs the book hosts, section 6), [design 22](22-sign-in.md) (sessions) and
[design 09](09-web-client.md).

## 1. What the step builds

Until now the program is a server that somebody sets up: a gateway, a file of settings, users with passwords,
and every company's books read in when the server starts. The step makes it something that a person installs
on their own computer and starts from the menu.

| What | In short |
|---|---|
| Book hosts on demand | A company's books are read in when somebody asks for them and put away when nobody has for a while. A setting, off by default on a server. The same mechanism is what step 16 uses for companies that rest |
| Local mode | One program on the user's own computer: no sign-in, a start page with the companies on the computer, **a window for each company**, and the program ends by itself when the last window has been closed for a while |
| A backup as one file | A company's books and supporting documents as one file, written where the user wants it and read in again on the same computer, another one or a server |
| Packages | `deb` for Ubuntu 26.04, installed under `/opt/gnucash-se`, with a menu entry and a systemd unit for those who run it as a server |

Decided by Isak (2026-12-30): Linux now, Windows and macOS in a round of their own; one program with several
companies, but **it shall feel like changing company**: every company is opened in a tab or window of its
own, and there is nothing inside a company that switches to another. About thirty companies on one computer
is what to aim for, not hundreds. The web client is used as far as it goes, as on a server.

This changes the decision of November (a book host alone for each company, started by itself): the gateway
runs on the user's computer too. What the decision was for, that one works in one company at a time, is kept
by the windows. `gcse-server serve` by itself stays, for development and for tests.

Not in the step: Windows, macOS, a window of the program's own (Tauri), rpm, automatic updates, signing.

## 2. Book hosts on demand

### 2.1 What it is

Today the gateway starts a book host for every company when it starts, and keeps it running
([design 05](05-server-architecture.md) 4.1: the web client must never wait more than three seconds, and a
company with 50 000 vouchers takes eight to read in). That is right for a server with a handful of companies
that are worked in every day. It is wrong for thirty companies on a laptop, and for a server with two hundred
companies of which twenty are used on a given day.

With `on-demand = yes` under `[book-hosts]`:

- A company whose books nobody has asked for is **resting**: no process, no memory, no lock.
- The first request for it starts its book host. The request is answered `503 company.loading` with
  `Retry-After: 1`, as a request to a company that is being read in always was; the web client already shows
  that the books are being read and asks again.
- A book host that has had **no request and no open stream** for `idle-stop-ms` (ten minutes by default) is
  stopped in good order, and the company rests again. A window of the web client holds a stream open, so a
  company rests only when no window shows it.
- `most-running` is the most book hosts that run at once (0, the default, is no limit). When another is
  asked for at the limit, the one that has been unused the longest and that nothing is using is put to rest
  to make room. If every one is in use the request is answered `503 company.too-many-open`.

The default is as before: every company is started with the gateway and kept running.

### 2.2 States

The supervisor gets one state, `resting`, beside the ones it has.

```
            add (on demand)                     wake
 (nothing) ───────────────────▶ resting ───────────────────▶ waiting ─▶ starting ─▶ ready
                                   ▲                                                   │
                                   └──────────── stopped in good order ◀── idle ───────┘
```

- A company that is added to a gateway that runs on demand rests, except one that was just made: whoever
  made it is about to open it.
- A book host that crashes while somebody uses it is started again as before. One that crashes with nobody
  there rests; what it left in the storage is broken when it is next started (the rule of design 11, 6.4,
  is unchanged: only what our own book host left).
- `failed` and `locked` stay as they are until somebody tries again; a company does not rest out of them.
- In the API a resting company's `state` is `resting`: it can be opened, and opening it takes the time that
  reading it in takes.

### 2.3 What counts as use

| What | Counts |
|---|---|
| A request that is passed on to the book host | Yes, when it comes and when it is answered |
| An open stream of events | Yes, for as long as it is open |
| A PDF that the gateway asks the book host for to send by e-mail | Yes |
| Listing the companies, the administration of the gateway | No: they are answered out of the control database |

### 2.4 What it costs, measured

The time from the first request to the first answer for a company that rests, with the books of design 05,
and what a resting company costs the gateway (nothing but its row). The numbers decide what the operations
guide recommends.

**Measured 2027-01-01** (`util/se/k1-measure --wake 3`, optimised build, through the gateway, on the server
that the program is built on; each company put to rest and woken three times):

| Books | Storage | From the first request to the answer | Of which the book host reading the books | Memory when read in |
|---|---|---|---|---|
| 2,000 vouchers | SQLite | 0.7 to 0.8 s | 0.6 to 0.7 s | 49 MB |
| 2,000 vouchers | PostgreSQL | 0.5 to 0.6 s | 0.5 to 0.6 s | 44 MB |
| 10,000 vouchers | SQLite | 3.0 to 3.2 s | 2.8 to 2.9 s | 124 MB |
| 10,000 vouchers | PostgreSQL | 2.0 to 2.4 s | 1.9 to 2.1 s | 115 MB |
| 50,000 vouchers | SQLite | 13.4 to 15.5 s | 13.2 to 13.9 s | 535 MB |
| 50,000 vouchers | PostgreSQL | 9.0 to 11.3 s | 9.0 to 9.9 s | 464 MB |

- **Nearly all of the wait is the reading of the books.** Starting the process and the asking again add a
  tenth of a second or two, and at most one second (the web client asks again after `Retry-After: 1`).
- **A company of ordinary size is there in about the three seconds** that the web client may take to start
  (design 05 4.1), and a small one in under a second. **A company with 50,000 vouchers takes ten to fifteen
  seconds to wake**, with the web client saying that the books are being read. That is the price of the
  setting, and it is why the default on a server is still that every company runs. On one's own computer it
  is paid each time a company is opened after it has been closed for two minutes.
- What can be done about it, none of it built: keep named companies running on a server that otherwise
  rests (a setting for each company), or make the reading itself faster, which is the engine's.
- Many companies at rest, and waking twenty of two hundred: [design 24](24-organisations-and-operation.md),
  section 6.

### 2.5 As built (`feat/book-hosts-on-demand`)

As sections 2.1 to 2.3, with this said more exactly:

- Settings: `on-demand` (`yes` or `no`), `idle-stop-ms` (ten minutes by default, at least a second) and
  `most-running` (0 is no limit) under `[book-hosts]`. `idle-stop-ms` and `most-running` without `on-demand`
  are refused, so that nobody believes that they do something.
- The supervisor's state `resting` is `resting` in the API (`CompanyAccess.state`, the list of the
  administration) and in the log, where a company goes `resting` → `waiting` → `starting` → `ready` →
  `stopping` → `resting`. A company that is on its way to rest and is asked for is started again when it has
  stopped; whoever asked gets `503 company.loading` all the while.
- A request to a resting company wakes it and is answered `503 company.loading` with `Retry-After: 1`. At
  the limit, with every book host in use, it is `503 company.too-many-open` with `Retry-After: 5`. "In use"
  is a request that has not been answered or a stream that is open.
- A book host that ends with nobody there leaves its company resting, and is not started for nobody; one
  that ends while it is used is started again as it always was. **One that cannot be started is
  `unavailable`, as before, and is not tried again by a request**: a company whose books cannot be read
  would otherwise be started over and over by a window that asks every second.
- A company that is made, adopted or read in from a backup is read at once, whatever the limit says about
  the others: the limit makes room for it like for one that is asked for.
- The web client needed nothing new: it already showed that a company's books are being read, and the start
  of a company's page asks again by itself.

Section 2.4 is filled in when the measurement has been run.

## 3. Local mode

### 3.1 What the user sees

- **GnuCash SE** in the menu. It starts the program, if it does not run already, and opens the browser on
  the start page. There is no sign-in and no password.
- **The start page** lists the companies on the computer: open, make a new one, move one here with a SIE
  file, back up, read a backup in, take away. It says where the folder with the data is, and has *Quit*.
- **A company is opened in a tab of its own**, with the company's name in the title of the tab. Opening a
  company that is open already goes to its tab. Inside a company there is no list of other companies; the way
  to another one is the start page, which is a tab of its own.
- **Only what is open runs.** A company is read in when it is opened and put away a couple of minutes after
  its last tab was closed (section 2).
- **The program ends** when no tab has been open for five minutes, or with *Quit*.
- What does not belong on one's own computer is not shown: users, roles and members, passwords, the second
  factor, sign-in services.

### 3.2 Where the files are

| What | Where on Linux |
|---|---|
| The companies | `~/.local/share/gnucash-se/companies/<name>-<id>/` |
| In the folder of a company | `book.sqlite` (the books) and `documents/` (the supporting documents) |
| The register of the companies | `~/.local/share/gnucash-se/control.sqlite` |
| Settings | `~/.config/gnucash-se/` |

- The places follow the system's rules (`XDG_DATA_HOME`, `XDG_CONFIG_HOME`). The data can be moved as a
  whole with a setting.
- Every company is in a folder of its own, named after the company as it was called when it was made, so
  that one can see what belongs to which. The folder keeps its name when the company is renamed.
- On Windows and macOS later: `%APPDATA%\GnuCash SE\` and `~/Library/Application Support/GnuCash SE/`.

### 3.3 The parts

| Part | What it does |
|---|---|
| `gcse-desktop` | The program in the menu. Finds the data directory, makes it and its settings the first time, starts the gateway in the local profile if it does not run, asks it for a one-time code and opens the browser with it. It then ends; the gateway goes on |
| `gcse-gateway serve --local` | The gateway in the local profile: 127.0.0.1 only, one user, no passwords, book hosts on demand, and an end of its own when nobody is there |
| The web client | The same as on a server. `GET /server` says that the profile is local, and the client then shows the start page and leaves out what section 3.1 says |

### 3.4 Getting in without a password

Nobody signs in, but not everybody on the computer is let in: other users of the same machine reach
`127.0.0.1` too, and so does any web page that the user has open, through the browser.

| Step | What |
|---|---|
| 1 | When the gateway starts in the local profile it writes `run/local.json` in the data directory, readable by its owner alone: the port, its process id and a secret that is new at every start |
| 2 | `gcse-desktop` reads the file and asks the gateway for a one-time code with the secret (`POST /api/v1/local/codes`). No answer means that the file was left by a gateway that is gone: it starts one |
| 3 | It opens the browser at `http://127.0.0.1:PORT/#local=CODE`. What comes after `#` is not sent to any server and is not in any log |
| 4 | The web client takes the code out of the address, and signs in with it (`POST /api/v1/session` with the code). The code is good once, for one minute. What the browser gets is a session cookie like any other |

- The secret never leaves the file and the request of step 2. The code is in the address of a browser for a
  moment and worth nothing after it: what is left in the browser's history opens nothing.
- A browser that still has its session needs no code, and a page that is loaded again is still signed in.
- Without a session and without a code the client says how the program is started, and offers nothing else.
- **Another user of the machine** cannot read the file, so gets no code. That alone was not enough (found
  in the security review): the code is in the command line of the browser for a moment, where every user of
  the machine can read it, and the cookie of `127.0.0.1` is sent to whatever listens on any port there. So
  **the gateway lets in nobody but programs of the user that runs it**: for every connection it asks the
  kernel whose the socket at the other end is (`/proc/net/tcp`), and one that is another user's, or that
  the kernel does not name, gets 403 `request.other-user` for everything, pages included. A code or a
  cookie that another user came by is then of no use to them. `[local] own-user-only = no` turns it off,
  for a machine where that file cannot be read.
- **Sessions end with the program.** When the gateway starts in this profile, what was let in last time is
  taken away: a cookie that is left in a browser opens nothing in the next run, and nothing that listens
  on the port in between has any use of it.
- `gcse-desktop` believes `run/local.json` only while a gateway holds the lock of the data directory. A
  file that a gateway left when it was killed is then not a reason to send the secret to whatever listens
  on that port now, nor to end the process that has its number.
- **What is left, on a machine with several users:** while the program is *not* running, another user can
  listen on the port that it used last, and a user who opens that address then (from a bookmark, or the
  history) gets the other user's page under the program's address. Such a page can leave things in the
  browser that stay for that address (a service worker, stored data), and so be there the next time the
  program runs. It gets no cookie (they are gone) and the gateway answers nothing to the other user, but
  it acts in the victim's browser as the page of the program. The remedy is a window of the program's
  own that no other page shares, or a Unix socket: that is the program window of a later step (Tauri).
  **On a computer that is shared with people one does not trust, local mode is not the right way to run
  the program until then**; the operations document says so.
- **A web page of another site** cannot read answers from `127.0.0.1` (the gateway allows no other origin),
  cannot send the cookie with a request that changes something without the session's CSRF value, and cannot
  reach the gateway under a name of its own: requests whose `Host` is not the gateway's own address are
  refused (design 11, 4.2), which is what stops DNS rebinding.
- API keys and `gcse login` (design 22, section 5) work as on a server, for the one user.

### 3.5 The one user

The control database of a local installation has one organisation and one user, made by `gcse-desktop` the
first time, who is the administrator of the organisation and of every company. The user has no password and
cannot be given one in the local profile; signing in with a password is not offered and is refused.
The processing history signs with the user's name, which is the name of the account on the computer and can
be changed on the start page: the law asks who made an entry, and "local" says nothing.

### 3.6 One window for each company

- On the start page a company is a link that opens in a tab named after the company
  (`target="gcse-company-<id>"`): the browser opens a new tab, or goes to the one that has that name.
- Inside a company the list that switches company is not there. *All companies* opens the start page in the
  tab named `gcse-start`.
- The title of a tab is the company's name, then the page.
- The address of a company's page can still be typed or bookmarked; it opens that company. The rule is
  about what the program offers, not about what a browser can be made to do.

### 3.7 When the program ends

The gateway counts what is open: every page of the web client in the local profile holds one stream
(`GET /api/v1/local/events`), the start page too. When none has been open, and no request has come, for
`quit-after-ms` (five minutes by default; 0 is never), the gateway stops in good order, as it does when it is
told to: the book hosts are stopped first. *Quit* on the start page does the same at once
(`POST /api/v1/local/quit`), after asking: other tabs then say that the program has ended and how it is
started again.

### 3.8 A backup as one file

- *Back up* on the start page gives a file, `NAME-DATE.gcse-backup`, through the browser's own way of saving.
- The file is a **tar archive**, uncompressed: `manifest.json` first, then `book.sqlite`, then the files of
  `documents/`. The supporting documents are PDFs and pictures, which do not get smaller; and a tar archive
  is read by tools that everybody has, which matters for something that is kept for seven years.
- The manifest says what the file is: the version of the format, the company's id, name and organisation
  number, when it was made, by which version of the program, and the name, size and SHA-256 of every file
  in it.
- The books are copied with SQLite's own backup, which gives the state of one moment while the book host
  runs. The supporting documents are files that are never changed once written.
- *Read a backup in* makes a company out of such a file: the manifest is checked first, every name in the
  archive is one that the manifest lists and nothing else (no paths, no links), every file is checked against
  its size and sum, and the books are then taken in the way `gcse-gateway company adopt` takes books in.
  A company that is here already, also in the trash, is not replaced: the file is refused and says which
  company it is.
- A company whose books are in PostgreSQL is backed up with the server's own backup (step 16); this file
  is for books in SQLite, which is what a local installation has.

### 3.9 As built (`feat/local-mode`)

What differs from sections 3.1 to 3.8 is marked **differs**.

**Settings.** `profile = local` in the gateway's file of settings (not a flag of `serve`; **differs** from
3.3). The profile asks that `listen` is `127.0.0.1:PORT`, refuses `[postgres]` and `[trusted-proxy]`, needs
no `public-url`, and has book hosts on demand unless the file says otherwise, with two minutes of
`idle-stop-ms`. Under `[local]`: `quit-after-ms` (five minutes by default, 0 is never), `user` (`local` by
default) and `backup-dir` (`DATA/backups` by default). `[local]` in the server profile is refused.
`server-binary` and `web-root` default to places beside the program itself (`../share/gnucash-se/web`), so
that an installation that is moved as a whole still finds its parts.

**The files.** In the local profile a company is in `companies/<Name>-<12 hex>/` with the books in
`book.sqlite` and the documents in `documents/`. The name is the company's as it was when it was made, with
what is not a letter or a digit as a hyphen, and at most forty characters; the twelve characters are the
ones that the socket of the book host is named after. The server profile keeps its directories as they
were (the id alone, `books.sqlite`): a server that is upgraded has nothing moved.

**Getting in.** As 3.4, with `run/local.json` holding `url`, `pid` and `secret` (mode 0600). The address
that the browser is opened at is `URL/#code=CODE` (**differs**: not `#local=`). The operations:

| Operation | What |
|---|---|
| `POST /local/codes` | `Authorization: Bearer SECRET`, and neither `Origin` nor `Cookie`: a program asks, never a page. `201` with `code` and `expires_in` (60). Anything else is `401 auth.required` |
| `POST /session` with `{"code": …}` | The session, `via: "local"`. A code that is wrong, used or old is `401 session.code-invalid`. A password is `404 session.unavailable` |
| `GET /server` | `profile: "local"` and `sign_in: ["code"]` |
| `GET /local` | `data_dir`, `companies_dir`, `trash_dir`, `backup_dir`, `quit_after_ms` |
| `GET /local/backups`, `POST /local/backups`, `POST /local/backups/restore` | Section 3.8 below |
| `POST /local/quit` | `202`, and the gateway stops in good order |

All of `/local` but the codes is for the administrator of the organisation in a session of a browser: an
API key gets `403`. In the server profile all of it is `404`. The API has **208 operations**.

A secret that is good is not counted against anybody, and a wrong one is not either: the request can only
come from this machine, and the secret has 256 bits.

**The one user** is made by `gcse-gateway init` in the local profile, without a password, with the name of
`[local] user` (`local` when nothing is said) and, with `--display-name`, what they are called. `gcse-desktop`
takes both from the account on the computer the first time: the name that the user logs in with, when it is
one that the gateway takes for a user name, and the full name when the machine knows one. The history of the
books is signed with the first, and the second is what others would see in a list. **Differs** from 3.5: the
name is not changed on the start page but with `gcse-gateway user set`.

**One window for each company.** As 3.6. A company's link on the start page opens the window named
`gcse-company-<id>`; opening it again goes to that window without loading it again (`window.open('', name)`
finds it, and it is loaded only when it is new or shows something else). A link that is clicked with a
modifier key, or with the middle button, is left to the browser. Inside a company there is no switcher, the
menu has no *Members*, and where the user's menu was there is *All companies*, which goes to the window
`gcse-start`. The start page does not go into the only company by itself, as the server's does. What is
known not to work: **a window of a company that was not opened from the start page**, by a bookmark say, is
not found by the name, and a second one is opened.

**What is left out** of the client in the local profile: signing out, the switcher, members, and on the
start page everything of the administration. The pages for users, sign-in services and the log are not
linked to; they are still there under their addresses, and answer as they do on a server with one user.

**When the program ends.** **Differs** from 3.7: there is no stream of the gateway's own
(`/local/events`). The gateway looks at what it already knows: no request for `quit-after-ms`, no stream of
events open (a window of a company holds one) and no request being answered. The start page asks for the
companies every thirty seconds, and at once when it gets the focus, which is a request; so the program
lives while a start page or a company is on the screen. A page that gets no answer says that the program
has ended and how it is started. *Quit* asks first. The gateway logs `{"event":"quitting"}` and leaves
`clean_stop` set, as after a stop that it was told to make.

**A backup as one file.** As 3.8 for the format: a ustar archive with `manifest.json` (`format: 1`,
`kind: "gnucash-se-company-backup"`, the company, the program's version, and name, size and SHA-256 of
every file), `book.sqlite`, and `documents/<2 hex>/<64 hex>`. The file is
`<name>-<YYYY-MM-DD>[-N].gcse-backup`.

- **Differs: it is written to a folder, and read from one, not through the browser.** *Back up* writes the
  file in the backup folder of the settings, and the start page lists what is in that folder, with *Read
  in* for each file. The page says where the folder is, and the path can be copied; there is no button that
  opens the folder in the file manager. Why: a download of a company with a gigabyte of documents through
  the browser is a copy too many, and reading one in would be an upload of the same size to a program on
  the same disk. Putting the file somewhere else is a matter of copying it.
- The books are copied with SQLite's backup while the book host runs, and **the lock that the engine keeps
  as a row of the books (`gnclock`) is taken out of the copy**: the copy is not open anywhere. A file from
  another installation that has the row is read in all the same, with the row taken out.
- Refusals: `422 backup.invalid` (not an archive of ours, a name that the manifest does not list, a path, a
  link, a size or a sum that is wrong), `422 backup.newer` (a format that this program does not know),
  `404 backup.missing`, `422 backup.needs-postgres` (books that were in PostgreSQL, read in where there is
  no database server; from design 24, section 5, a company in PostgreSQL is backed up as a dump),
  `422 backup.directory`, `409 company.exists` (the company
  is here already, also in the trash; the answer says which), `503 backup.failed`. A file that is refused
  leaves nothing behind.
- `gcse-gateway company backup ID [--to DIR]` and `gcse-gateway company restore FILE [--administrator U]`
  do the same from the command line, **in both profiles**, for companies whose books are in SQLite. That is
  how a company is moved from a computer to a server, or back.
- Making a backup is in the log of the administration as `company.backed-up`.

**`gcse-desktop`.** Finds `XDG_CONFIG_HOME/gnucash-se` and `XDG_DATA_HOME/gnucash-se` (or `--config-dir`,
`--data-dir`), writes `gateway.conf` and runs `gcse-gateway init` the first time, starts the gateway as a
process of its own session if `run/local.json` leads to nothing that answers, asks for a code and opens the
browser: `--browser PROGRAM`, else `GCSE_BROWSER`, else `xdg-open`. `--print-url` prints the address instead
of opening it, `--where` says where the files are, `--quit` ends a gateway that runs. The port is the one
of the last time when it is free (the browser remembers theme and language by address), else another.
A `local.json` that somebody else could have written (not the user's own, or readable by others) is not
trusted.

**Two changes outside the gateway.**

- `Listener::listen` in `se/common/transport.cpp` closes its acceptor when the address could not be bound,
  so that another port can be tried with the same listener.
- **A hook in an inherited file**, `libgnucash/backend/dbi/gnc-backend-dbi.cpp`: SQLite is given twenty
  seconds to wait for a lock (`sqlite3_timeout`) before it gives up. A backup that is being copied holds a
  read lock for a moment, and without the wait a voucher that was saved in that moment failed with "database
  is locked". It is in [the list of deviations](../deviations-from-upstream.md).

**Not tried:** a code that has become too old (the test would have to wait a minute or move the clock of a
process that it starts), and the menu entry, which comes with the package (section 4).

## 4. Packages

### 4.1 What is installed

Everything is under `/opt/gnucash-se`, so that the package does not meet the distribution's GnuCash, which
has files with the same names:

| Where | What |
|---|---|
| `/opt/gnucash-se/bin` | `gcse-desktop`, `gcse-gateway`, `gcse-server`, `gcse` |
| `/opt/gnucash-se/lib` | The engine and its modules |
| `/opt/gnucash-se/share` | The web client, the description of the API, the charts of accounts and the other data, the templates and fonts of the PDFs, the translations |
| `/opt/gnucash-se/libexec` | Typst |
| `/usr/share/applications`, `/usr/share/icons` | The menu entry |
| `/usr/bin/gcse`, `/usr/bin/gcse-desktop`, `/usr/bin/gcse-gateway` | Links |
| `/usr/lib/sysusers.d/gnucash-se.conf` | The user `gcse` that the service runs as |
| `/usr/lib/systemd/system/gcse-gateway.service` | For running it as a server. Not enabled |

### 4.2 How it is built and tried

- `install()` rules for the programs, the web client and `openapi.yaml` (the debt from step 4: the book host
  looked for the description in the source tree), and CPack for the `deb`.
- Built in CI, in the image that the program is built and tested in (Ubuntu 26.04).
- Tried by installing it in a clean container of the same distribution: the dependencies resolve, the
  programs start, a company is made, a voucher is entered and a PDF comes out.
- **Nothing is published**: no release, no tag, no package outside CI.
- Flatpak for other distributions was to be tried; it moves to the round for Windows and macOS (section
  4.3).

### 4.3 As built (`feat/install-and-packages`)

**The programs find their files from where they are.** `gcse::installed (below)` (`se/common/process.*`)
gives the path of a file under the prefix that the running program is in (`…/bin/gcse-server` →
`…/share/…`), and nothing in a build tree. With it the gateway finds the web client and the description of
the API, and the book host finds Typst (`libexec/gnucash-se/typst`) and the description, without a setting.
A setting still goes first. The debt from step 4 (`--openapi` pointed into the source tree) is paid.

**The rules are in `se/packaging/CMakeLists.txt`**, and are there only with `-DGCSE_PACKAGE=ON`: an
ordinary build installs what it did before. The package is described in `se/cmake/SeDefaults.cmake`
(CPack, generator DEB).

| Choice | Why |
|---|---|
| Prefix `/opt/gnucash-se`, and `CMAKE_INSTALL_SYSCONFDIR=/opt/gnucash-se/etc` | With a prefix under `/opt`, CMake puts the settings in `/etc/opt/…`, outside the prefix, and the engine then gives up finding its files from where it is (binreloc is turned off). With the settings inside the prefix it stays on |
| What it depends on is worked out by `dpkg-shlibdeps` | The package names the libraries of the distribution that the programs are linked with, in the versions they were built against. `libdbd-sqlite3` is named by hand: it is loaded while the program runs, and no tool sees it |
| Recommended: `xdg-utils`, `language-pack-sv`. Suggested: `libdbd-pgsql`, `postgresql`, `caddy` or `nginx` | For those who use them: opening the browser, Swedish, a server with PostgreSQL behind a proxy |
| Typst comes with the package, with its licence and notices | It is one program without dependencies, in the version that `util/se/get-typst` pins and checks; the distribution has none |
| The service is installed and not enabled; the user `gcse` is made by `systemd-sysusers` | A desktop that installs the package runs no server. `docs/operations.md`, section 17, says how it is turned on |
| Nothing is started, stopped or removed by the scripts of the package beyond the service | Taking the package away leaves every company where it is: under the user's home, or in `/var/lib/gnucash-se` |
| The package is not signed and has no repository | Nothing is published in this step |

**Built and tried:** `util/se/package` builds it in the build container (`.build/package`), and
`util/se/package-test` installs it in a container of plain Ubuntu 26.04 and runs
`se/packaging/test/in-clean-system.sh`: the dependencies resolve from the distribution; the files are where
the table says and nowhere else, none of them writable by others than root; the four programs and Typst
start; the menu entry and the unit are valid (`desktop-file-validate`, `systemd-analyze verify`); then, as
an ordinary user, `gcse-desktop` starts the program, the code lets a browser in, a company is made with
the BAS chart, a fiscal year is set up, a voucher is entered, the trial balance comes out as a PDF, the
company is backed up to a file, the program is ended and nothing listens any more; and when the package
is removed the program is gone and what was entered is still there. The job `package` of `se-ci.yml` does
the same on every push, and keeps no file.

The package is 46 MB and takes 132 MB installed (with what it depends on, 257 MB on a system that had
none of it).

| Found on the way | What was done |
|---|---|
| CPack needs the program `file` to work out the dependencies | It is in the build image and in the job's list of packages |
| Where the build directory has default access lists (ACLs), the files of the package got the modes of the lists (`rw-rwxr--`), and systemd said that the unit was marked as a program | `util/se/package` takes the lists off the directory that CPack lays the files out in; the test fails on a file that others than root can write, or that is marked as a program and is none |

**Flatpak is not built.** It moves to the round for Windows and macOS. A Flatpak holds everything that
the runtime does not: Guile, Boost in the version that is built against, libdbi and its drivers,
libsodium and the engine itself would be built from source in a manifest of their own, and
`flatpak-builder` is neither in the build image nor on the server. That is more than this round holds,
as the plan said it might be.

## 5. Checked

- (on demand) a company rests until it is asked for; the first request starts it and later ones are
  answered; it rests again when nothing has used it for the time that is set, and not while a stream is
  open; at the limit the one unused the longest gives way, and one in use never does; a crash with nobody
  there is not a loop of restarts; the lock that a resting company's book host left is broken only when it
  was ours
- (local) the secret file is the owner's alone; a code is good once and for a minute; a wrong secret, a
  wrong code and a password get nobody in; a request under another `Host` is refused; the gateway ends when
  nothing is open and not before
- (local, in a browser) the start page, two companies in a tab each, no switcher inside a company, *Quit*
- (backup) out and in again gives the same books and the same documents; a file with a path, a link, a
  file too many, a wrong sum or a manifest that lies is refused and leaves nothing behind
- (package) installed in a clean container, as in 4.2
