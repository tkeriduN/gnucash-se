# Operations: GnuCash SE with several users and several companies

This is how `gcse-gateway` is run with its book hosts on a server. What is described here is built and
tested in the tests except where it explicitly says otherwise; the example files are in
[`se/gateway/examples/`](../se/gateway/examples/).
How the gateway is constructed, and why, is in [design 11](design/11-gateway.md).

The same gateway on a person's own computer, started from the menu and without a sign-in, is section 16.
A book host by itself (`gcse open`) is for development and is not affected by any of this.

## 1. What is run

```
browser / gcse ── HTTPS (Caddy or nginx) ── gcse-gateway (127.0.0.1:8743) ── one gcse-server per company
                                              │
                                  control database (SQLite) + data directory
```

- **`gcse-gateway`** knows who the users are and which companies they reach. It listens only on the local
  machine.
- **`gcse-server`** (the book host) is started by the gateway, one per company, and is reached only over a
  Unix socket in the gateway's data directory. The book hosts are started with the gateway and kept running;
  one that crashes is restarted. A server with many companies can have them read in when they are asked for
  instead (section 15).
- **Typst** makes the reports into PDFs; the book hosts run it (section 10). Everything else works without it.
- **The companies' own mail servers** take the messages that the gateway hands in (section 11). Nothing is
  sent from the server itself.
- **A proxy with TLS** is what the network reaches. The gateway refuses to start with a public address that
  is not `https` (unless it is the local machine), since passwords and cookies would otherwise go in clear
  text.

## 2. First set-up

```sh
# A user of its own that owns everything and nothing else.
useradd --system --home-dir /var/lib/gcse --shell /usr/sbin/nologin gcse
install -d -o gcse -g gcse -m 700 /var/lib/gcse
install -d -o root -g gcse -m 750 /etc/gcse
install -o gcse -g gcse -m 600 se/gateway/examples/gateway.conf /etc/gcse/gateway.conf   # and edit it

# The control database and the first administrator.
export GCSE_GATEWAY_CONFIG=/etc/gcse/gateway.conf
sudo -u gcse --preserve-env=GCSE_GATEWAY_CONFIG gcse-gateway init --organisation "Byrån AB"
sudo -u gcse --preserve-env=GCSE_GATEWAY_CONFIG gcse-gateway user add anna --display-name "Anna Andersson" --admin
```

`user add` prints a link. Whoever opens the link chooses the password, so it is handed over in such a way
that only the user sees it. The link is valid once and for 72 hours; `gcse-gateway user link anna` gives a
new one. Everything else (more users, companies, members) is then done in the web client by the
administrator.

The gateway refuses to run as root, and refuses to read a settings file that others can read.

Then the service ([`gcse-gateway.service`](../se/gateway/examples/gcse-gateway.service)) and the proxy
([`Caddyfile`](../se/gateway/examples/Caddyfile)):

```sh
install -m 644 se/gateway/examples/gcse-gateway.service /etc/systemd/system/
systemctl daemon-reload && systemctl enable --now gcse-gateway
```

The unit file has been checked with `systemd-analyze verify`, but the service has not been test-run under
systemd here, and the Caddy example has not been test-run (no Caddy in the build environment). What the
proxy has to do is little: pass everything on to `127.0.0.1:8743` with `Host` unchanged (the gateway answers
only on its public address), not buffer the response to `/api/v1/companies/…/events` (the event stream), and
let through a request as large as the largest supporting document (section 7).

## 3. Where the books are kept

| | SQLite (default) | PostgreSQL |
|---|---|---|
| Chosen with | nothing | the section `[postgres]` in the settings file |
| A company is | the file `companies/<name>/book.gnucash` in the data directory | a database of its own `gcse_<name>` |
| The role needs | – | `CREATEDB` |

The choice applies to the companies that are created afterwards; a company stays where it was created.
`<name>` is random and is shown by `gcse-gateway company list --json` (the field `directory`).

**The supporting documents** are files in `companies/<name>/documents/` in the data directory, also when the
books are in PostgreSQL. A file is named by the SHA-256 of what is in it and is never changed. What it is
called, who added it and which vouchers it belongs to is in the books. The largest file that is taken is 25 MB
unless `[documents] max-size` in the settings says otherwise. There is no limit to how much a company may
store: keep an eye on the disk.

The data directory also holds `control.sqlite` (users, roles, keys, the register of companies and the log;
no passwords in clear text and no bookkeeping) and `run/` (the book hosts' sockets).

An existing GnuCash SE book is taken in with
`gcse-gateway company adopt --file BOOK.gnucash --administrator anna` (the book is copied in) or
`--database NAME` (a database that already exists on the server in `[postgres]`). Its supporting documents are
copied from `--documents DIRECTORY`; without it, from `BOOK.gnucash.documents` if that is there, which is where
a book host on its own keeps them. The command reads the files through and says if any are missing or are not
what they were.

**Removing a company.** An administrator of the organisation removes a company in the web client, under
*All companies* → *Members*, and types its name to confirm it. When no gateway runs,
`gcse-gateway company remove ID --confirm NAME` does the same. Everybody's role in the company ends, API keys
that were for it alone are revoked, and its mail account is forgotten. **Nothing of the books is deleted:**

- The company's directory, with the supporting documents and, with SQLite, the book, is moved to
  `trash/<id>-<time>/` in the data directory. `company.json` in it says which company it was, who removed it
  and when, and whether its books were last closed in good order (`clean_stop`).
- A PostgreSQL database is given the name `gcse_trash_<id>_<time>`.

If the move cannot be made (the database server does not answer, for example), the company is removed all the
same. The gateway's log says why, and the move is made when the gateway starts the next time.

The trash is never emptied by the program. A company that kept books has to keep them for seven years (section
4), also after it has moved to another program. What was only a try can be deleted by hand:

```sh
ls /var/lib/gcse/trash/                              # which there are; read company.json in each
rm -r /var/lib/gcse/trash/<id>-<time>                # the directory
dropdb gcse_trash_<id>_<time>                        # with PostgreSQL, the database
```

**Taking it back** is done with `company adopt`, since the books in the trash are books that exist:

```sh
gcse-gateway company adopt --file /var/lib/gcse/trash/<id>-<time>/book.gnucash \
  --documents /var/lib/gcse/trash/<id>-<time>/documents --administrator anna
# with PostgreSQL:
gcse-gateway company adopt --database gcse_trash_<id>_<time> \
  --documents /var/lib/gcse/trash/<id>-<time>/documents --administrator anna
```

If `clean_stop` is `false` in `company.json`, the books may still be locked, and `company adopt` says so. Open
them once and close them again, which takes the lock away, and then adopt them:

```sh
GCSE_STORAGE_URI=sqlite3:///var/lib/gcse/trash/<id>-<time>/book.gnucash \
  gcse-server serve --listen unix:/tmp/gcse-once.sock --break-lock     # end it with Ctrl+C
```

It is the same company with the same history. The members it had are in the gateway's log, in the entry about
the removal, and are let in again by hand. Restart the gateway for the company to be opened.

## 4. Backup

What is to be saved is **the data directory**, which has the supporting documents in it, and, with PostgreSQL,
**the companies' databases**. The settings file contains the password of the database and is saved separately.
The data directory also has `mail.key`, which the passwords of the mail accounts and the secrets of the
users' two-step verification are sealed with: a control database without its key has accounts whose passwords
have to be set again (section 11) and users whose second factor has to be reset (section 8).

Books and supporting documents are accounting records. They are to be kept through the seventh year after the
end of the calendar year in which the fiscal year ended, and the backup is to be kept apart from what it is a
copy of (BFL ch. 7 § 2, BFNAR 8.2; see [the requirements](swedish-requirements.md), A5).

**With the command for it**, while the server runs: `gcse-gateway backup --to DIRECTORY` writes the control
database, every company's books and every supporting document into a new directory, and `gcse-gateway
restore` reads such a directory into a server that has nothing. Section 21 has it. What follows here is how
the same is done by hand.

**Simplest and always correct: stop, copy, start.**

```sh
systemctl stop gcse-gateway                   # the book hosts save and stop
tar -C /var/lib -czf /backup/gcse-$(date +%F).tar.gz gcse
# with PostgreSQL also, for each company:
pg_dump -Fc -f /backup/gcse_<name>-$(date +%F).dump gcse_<name>
systemctl start gcse-gateway
```

The stop takes a few seconds, and the start as long as it takes to load the companies (about two seconds
per 10,000 vouchers).

**While running**, a correct copy of the control database can be taken with `sqlite3 control.sqlite ".backup
COPY"`, and of the PostgreSQL databases with `pg_dump`. An SQLite book that a book host has open, on the
other hand, must not be copied as a file while running: the copy may be taken in the middle of a write.
Companies in SQLite are therefore backed up with the stop above (or with a snapshot of the file system).

The supporting documents can be copied while running, **but after the database**:

```sh
pg_dump -Fc -f /backup/gcse_<name>-$(date +%F).dump gcse_<name>
rsync -a /var/lib/gcse/companies/<name>/documents/ /backup/gcse_<name>-documents/
```

A file is put in place before the books know of it. If the database is taken first, every document that it
knows of is therefore among the files that are copied afterwards; the other way round, the latest ones would be
missing. The one exception is a document that somebody deletes between the two, which can only be one that is
not on a posted voucher. Files that are on the disk already never change, so `rsync` only copies the new ones.

**Restoring:** stop the service, put the data directory back (and the databases with `pg_restore`), start.
The control database and the companies must be from the same point in time: a company that is in the
register but has no book cannot be opened, and a book that is missing from the register is not seen until it
is taken in with `company adopt`.

The supporting documents may be from a later point in time than the books, but not from an earlier one. After a
restore, have the files checked: `gcse document check` with a key to the company reads every one of them and
says which are missing or changed, and how many files there are that the books do not know of. Those are
documents that were added after the copy of the books was taken. They are never removed by the program, and can
be added to the books again as any other files.

Try the restore some time before it is needed.

**Where the server is.** Accounting records are to be kept in Sweden. They may be kept in another country of the
EU if the place is notified to Skatteverket, if Skatteverket and Tullverket can get immediate electronic access
to them, and if they can be printed at once in Sweden (BFL ch. 7 § 3 a). It is the company that has to see to
it, and it holds for the supporting documents as it does for the books. Find out where a rented server is
before anybody's books are put there.

## 5. Upgrading

Stop the service, replace the programs (`gcse-gateway`, `gcse-server`, the web client's files), start. The
control database is brought to the new version at start; a gateway of an older version refuses to open a
database of a newer one. Take a backup first.

**Companies from before there was VAT in the program** open as they are, and nothing in their books is changed
by it. Until somebody chooses how often VAT is reported, they have no VAT periods. The company's administrator
then does two things in the web client (an accountant can do the first one):

1. *Chart of accounts → VAT boxes*: look at the boxes that the account numbers suggest, and accept them.
   Companies that are set up with a BAS chart from now on have them from the start.
2. *Settings → VAT*: how often VAT is reported, and from which day it is reported here. Earlier periods were
   reported elsewhere and are not shown.

The same from the command line:

```sh
gcse vat suggest                       # what is suggested
gcse vat suggest --accept --all
gcse company set --vat-period quarter --vat-start 2026-01-01
```

## 6. Logs

The gateway and the book hosts write one line of JSON per event on standard error, that is to the journal
under systemd (`journalctl -u gcse-gateway`). Every request has an id (`request_id`) that is the same in the
gateway's line, in the book host's line and in the response to the client (`X-Request-Id`). Passwords,
cookies, keys and links are never written; a test searches the logs for every secret that the tests have
used.

Who has done what with users, keys, members and companies is in the gateway's own log, which the
administrator reads in the web client (Log). What is done in the books is in the company's processing
history.

## 7. What the proxy should do besides TLS

- **Say where a request came from,** and tell the gateway to believe it (`[trusted-proxy]` with
  `client-address-header`, section 13). The gateway blocks a user name after ten failed attempts and computes
  at most two passwords at a time; with the address it also blocks an address after thirty, and the logs say
  where somebody signed in from. Without it the gateway does not see the sender's address behind the proxy,
  and the proxy should then **limit the number of requests per sender** to `POST /api/v1/session` itself:
  every attempt with a made-up name costs one computation and one line in the log.
- **Let the supporting documents through.** The largest request is a file of `[documents] max-size` (25 MB).
  Caddy has no limit of its own. nginx has one of 1 MB, and answers 413 to anything larger:

  ```nginx
  client_max_body_size 26m;       # [documents] max-size and a little more
  proxy_request_buffering off;    # the gateway refuses who may not send before the file is read
  ```

  The gateway itself takes a file only from somebody who may add it, at most 128 MB at a time in all, and gives
  up on a sender that nothing more comes from.
- **Wait for a SIE import.** It is one request, and the answer comes when all of it is done: minutes for a large
  company (section 9). The gateway waits for half an hour. Caddy has no limit of its own. nginx gives up after
  60 seconds and answers 504, although the import goes on and is finished:

  ```nginx
  location ~ ^/api/v1/companies/[^/]+/sie/ {
      proxy_pass http://127.0.0.1:8743;
      proxy_set_header Host $host;
      client_max_body_size 26m;
      proxy_request_buffering off;
      proxy_read_timeout 1800s;
  }
  ```
- **Do not keep the queries in an access log.** What somebody searches for is in the address (`?text=`), and it can be
  the personal identity number of a customer. Our own logs have the path only. nginx writes the whole address in its
  usual format; one with `$uri` instead of `$request` does not:

  ```nginx
  log_format no_query '$remote_addr [$time_local] "$request_method $uri" $status $body_bytes_sent';
  access_log /var/log/nginx/gcse.log no_query;
  ```

  Caddy keeps no access log unless it is told to (`log`).
- No other way in: the gateway listens on `127.0.0.1`, and the firewall only needs to let in 443.

## 8. When something is wrong

| What is seen | Cause and remedy |
|---|---|
| The gateway does not start, `config.*` | The settings file: wrong permissions (must be 600), unknown setting, public address without https |
| `listen.failed` | The port is taken, or another gateway is already running on the same data directory |
| A company is shown as "Cannot be opened right now" | Its book host has given up after repeated failures: see the journal for the company's id; restart the service when the cause has been remedied |
| `storage.locked` in the journal | Something else has the book open (an ordinary GnuCash that is inspecting it). The gateway only breaks locks that its own book hosts have left behind |
| A supporting document cannot be opened, `document.file-*` | Its file is missing or is not what it was. *Processing history → Check the books* says which; put the file back from a backup, under the same name |
| Supporting documents cannot be added, 413 | The file is larger than `[documents] max-size`, or than the proxy lets through (section 7) |
| A VAT period cannot be reported | The page of the period says what stands in the way, and `gcse vat report PERIOD` does too. `vat.*` in the answer of the API is the same |
| Skatteverket does not accept the VAT file | The program sends nothing to Skatteverket, so the message is in the e-service. What has been uploaded there is not a return until it is signed and can be taken away again. The file has not been tried in the e-service yet ([design 13](design/13-vat.md), section 7): report what it says |
| The PDF button is off, "Typst is not there", `pdf.unavailable` | The book hosts found no Typst: install it (section 10) and restart the service |
| `report.too-large` | The report has more lines than `[pdf] lines`: choose a shorter period, or raise the limit (section 10) |
| `pdf.too-slow`, `server.busy` with a PDF | Typst took longer than it may, or too many PDFs were asked for at once in the company: try again, or raise `[pdf] jobs` |
| A message is not sent, `mail.*` | The page says why, with what the mail server answered, and *Sent* has it too. `mail.tls-failed`: the server's certificate is not trusted (`[mail] ca-file`); `mail.login-failed`: the account or the password; `mail.private-host`: the server is on the local network (`[mail] allow-private-hosts`); `mail.limit`: `[mail] per-hour` |
| `mail.password-unreadable` | `mail.key` is not the one that the password was sealed with (a restore without it): set the password of the account again |
| A user cannot get in | Disabled, or too many failed attempts (wait, at most a quarter of an hour). New link: Users in the web client or `gcse-gateway user link NAME` |
| No administrator can get in | `gcse-gateway user link NAME` on the server gives a new link; `user set NAME --administrator yes` gives the role |
| A user has lost the phone with the authenticator app | A recovery code signs in, once each. Without those: *Users → Reset two-step verification* in the web client, or `gcse-gateway user reset-two-factor NAME` on the server. A link to choose a password does not turn the second factor off |
| No administrator gets past the code | `gcse-gateway user reset-two-factor NAME` on the server |
| Right codes are refused for everyone | The codes follow the clock: the server's is more than half a minute off. Keep it right with NTP |
| Codes cannot be checked after a restore, `server.unavailable` | `mail.key` is not the one that the secrets of the second factor were sealed with: `gcse-gateway user reset-two-factor NAME` for each, and they turn it on again |
| Signing in through a sign-in service ends at the sign-in page with a reason | The page says which of seven it is. The finer reason is in the gateway's log: `"event":"sign-in"` with the service, the code, a detail (`token.signature`, `token.issuer`, `private-host` and so on) and the id of the request. See section 12 |
| A sign-in service cannot be added, `sign-in-service.unreachable` | The gateway could not read `{issuer}/.well-known/openid-configuration`: the address is not exactly the service's issuer, the certificate is not trusted (`[sign-in] ca-file`), or the service is on the local network (`[sign-in] allow-private-hosts`) |
| Everyone who signs in through a service is told that the answer was not accepted | The clock of the server is more than a minute off (keep it right with NTP), the address registered with the service is not `{public-url}/sign-in/{id}/callback`, or the client id or secret is not the service's |
| The secret of a sign-in service cannot be read after a restore | `mail.key` is not the one that it was sealed with: enter the client secret again under *Administration → Sign-in* |
| The gateway does not start and names `[trusted-proxy]`, `config.invalid` | The message says which setting. Most often: `user-header` with a proxy on the same machine and no `secret-header` and `secret-file`; a secret file that others can read (must be 600 and the gateway user's); a header that is named twice |
| Behind a sign-in proxy the web client says that there is no user for the one who is signed in | `auth.proxy-no-user`: the proxy let in somebody who is no user here. Add the user under *Users* with the name that the proxy sends, or set `create-users = yes`. `auth.proxy-disabled`: the user is shut out here |
| Behind a sign-in proxy the sign-in form is shown all the same | The request was not taken as the proxy's: it comes from an address that is not in `addresses`, the secret is missing or another, or the header with the user is not the one in `user-header` (the proxy may send it only to some paths). The gateway's log has `client` for each request, and says nothing about a request that it does not believe |
| The log has the proxy's address, or none, for everybody | `client-address-header` is not set, the proxy does not send the header, or the proxy's own address is not in `addresses` (it is skipped only when it is) |
| Everybody is told to wait when signing in, `429` | Thirty failed attempts from one address within a quarter of an hour. If that address is a second proxy or a load balancer in front, add it to `addresses`, so that the address before it is the one that counts |
| A company takes a while to open the first time, "The company is being loaded" | With `on-demand = yes` its books are read in when somebody asks for them (section 15). That is what it costs; a company that has to be there at once is on a server without the setting |
| `company.too-many-open` | `[book-hosts] most-running` companies are open and every one of them is in use. It is opened when one of them has been let go of; raise the limit if the machine has the memory |
| The answer to a SIE import does not arrive | The import may have been made all the same: see *Imports that were made* on the page. The page, and `gcse sie import`, can be asked again without harm: a company's books are not read in twice, and for vouchers the program says that the file has been imported before. See section 7 for what a proxy has to wait for |

## 9. Moving a company here from another program

A company moves with a SIE file of type 4E, which every Swedish bookkeeping program can export: it has the
chart of accounts, the opening balances and all the vouchers of one fiscal year. What the import does and why is
in [design 14](design/14-sie-import.md).

1. **Export one file for each fiscal year** that is to be moved, from the old program. Types 1–3 have balances
   only; they give figures to compare with, but no vouchers.
2. **Make the company without a chart of accounts** (*Companies* in the web client, or
   `gcse-gateway company add`). Its accounts come from the files. The organisation number should be the one in
   the files.
3. **Choose all the files at once**, on the page *SIE import*, as an accountant or administrator of the company.
   They are checked and imported one at a time, the oldest year first, and each one is confirmed. The page says
   first whether the balances of the file agree with its vouchers. If they do not, look at the accounts that it
   lists in the old program before going on: the books here get what the vouchers come to.
4. **Choose how far the books are locked.** The vouchers keep their numbers and are posted at once, which cannot
   be undone. For a year that is not closed yet, choose an earlier day in *Lock the books through*, so that the
   rest of the year can be entered here.
5. **Compare** the trial balance with the old program, and have the books checked under *Processing history*.
6. **Look at the VAT boxes** under *Chart of accounts*. A SIE file does not have them, so they are suggested from the
   account numbers.

To try it first, do it in a company of its own. A company cannot be emptied again, but an administrator of the
organisation can take it away as a whole (section 3).

The same from the command line, with a key to the company:

```sh
gcse sie check 2024.se                    # changes nothing
gcse sie import 2024.se --confirmed       # asks before it does it; --yes does not
gcse sie import 2025.se --confirmed --lock-date 2025-09-30
gcse sie list
```

**What does not come along:** supporting documents, customers, suppliers and invoices (SIE has none of them),
the budget, and the trace of changes to vouchers in the old program. **The old program's books, with its
processing history and supporting documents, are still accounting records and have to be kept** as they are,
for as long as section 4 says. The imported file itself is kept with the company here, unchanged.

**Time.** 5,000 vouchers take about 5 seconds with SQLite and 20 with PostgreSQL; 50,000 take about 1 minute and
3½ minutes. The company answers nobody else in the meantime, so a large import is best made when nobody is
working in it. Other companies are not affected.

The import has been tried with files from about ten older programs and with files made for the purpose, but not
with recent exports from the programs that are most used today.

## 10. Reports as PDF

The book hosts make the PDFs with [Typst](https://typst.app), version 0.15 or later, a program of its own that is
run for each PDF. It is not built with GnuCash SE. `util/se/get-typst` fetches the version that the program is
tested with, holds it against its checksum and puts it in a directory:

```sh
util/se/get-typst /usr/local/bin
```

The book hosts find it with `[pdf] typst` in the settings file, or else in the `PATH` of the gateway. Whether
they do is said by `gcse-server catalog` and by `pdf` in `GET /api/v1/server`. Without Typst everything works
but the PDFs: the button is off, and the API answers 501 `pdf.unavailable`.

Typst is given the data of the report as a file, in a directory of its own that is removed afterwards, and
reads nothing else: no fonts of the system (they are in `share/gnucash/se/pdf`), nothing from the network. It is
stopped when it takes longer than it may, and a book host makes one PDF at a time (`[pdf] jobs`) with four that
wait; the books are not held up in the meantime.

**Large reports.** A line takes Typst about a millisecond and 0.1 MB of memory, so the limit of 10,000 lines
(`[pdf] lines`) is some ten to twenty seconds and one gigabyte. A report with more lines is refused with
`report.too-large`, and a shorter period is to be chosen: the ledger of a whole year of 50,000 vouchers is
refused, a quarter is not. The measurements are in [design 15](design/15-pdf-and-mail.md), section 13.

**Invoices need Typst.** The PDF of an invoice is made when the invoice is issued, and kept with the company's
supporting documents. Without Typst an invoice can be issued and posted, but not sent; its PDF is then made the first time that
it is asked for with Typst in place, from what was sealed when it was issued.

The PDFs are PDF/A-2a and PDF/UA-1. A proxy has nothing to do for them: the largest takes less than the 60
seconds that nginx waits.

## 11. E-mail

**Each company sends from its own account.** Its administrator sets the mail server, the account and the
password, the sender and a signature under *Settings → E-mail*, and tries it there with a test message. The
server has an account of its own under *Administration → E-mail*, which sends nothing but the links of new users.
Both are kept in the control database; the passwords are sealed with `mail.key` in the data directory, which
the gateway makes the first time it is needed. The API never gives a password back.

**What is sent.** A report as PDF that a user sends from its page (it is fetched from the book host as that user,
so nobody attaches what they could not read), a test message, and an invitation. The gateway hands the message
to the company's server and answers when that has taken it or refused it: there is no queue, and nothing is
tried again by itself. Every message is in a log, with when, by whom, to whom, the subject, the name, size and
SHA-256 of every attachment, and what the mail server answered; the company sees its own under *Sent*. The
attachments themselves are not kept.

**The connection** is always encrypted, with STARTTLS (port 587) or TLS from the start (465), and the server's
certificate has to hold. A relay with a certificate of its own is trusted with `[mail] ca-file`. A server on a
private network (`127.0.0.1`, `10.x`, `192.168.x` and the like) is refused, so that the setting of an account
cannot be used to reach the services of the local network; `[mail] allow-private-hosts = yes` allows it for a
relay of your own. At most `[mail] per-hour` messages (100) are sent from one account in an hour.

**That the mail arrives** is a matter for the account's own server and domain, since that is what sends it: the
domain of the sender's address needs SPF that names the server, DKIM signing on the server, and DMARC. The
program signs nothing itself, and the sender's address has to be one that the account may send as. A message
that the server took may still end in the recipient's spam; the log says only that it was handed in.

**Not tried here:** sending through a real mail service. The tests send to an SMTP server of their own, with
STARTTLS and TLS, logins, refusals and broken connections.

## 12. Sign-in services (OpenID Connect)

**What it is.** The users sign in with the account that they have with the organisation already: at Keycloak,
Authentik, Dex, Entra ID, Google Workspace or any other service that speaks OpenID Connect. The service says
who somebody is; what they may do is decided here, as before. Passwords here work as before beside it.

**Setting one up.**

1. At the service, register a client (a "web application", confidential, with the authorization code flow) and
   give it the address `{public-url}/sign-in/{id}/callback` to send back to, where `{id}` is the short name you
   will give the service here. The scopes are `openid`, `email` and `profile`.
2. In the web client, under *Administration → Sign-in*, add the service: the short name, the name for its
   button, the issuer exactly as the service names itself, the client id and the client secret. The gateway reads
   the service's description at once and refuses an issuer that it cannot read.
3. The sign-in page now has a button for the service.

**Who gets in.** A user who is linked to the service. Nobody is, to begin with, and there are two ways to
become it, both off until they are turned on for the service:

| Switch | What it does | Turn it on when |
|---|---|---|
| Link users by verified e-mail address | The first time somebody signs in, they become the one user here who has the same address, if the service says the address is verified | The service is the organisation's own, so that the addresses in it are the organisation's. **Not** for a service where anyone can register any address: whoever controls what the service says decides who becomes whom here, the administrators too |
| Create users at their first sign-in | One whom the service knows and who is no user here becomes one, without roles in any company | Everyone at the service may have an account here. An administrator still gives them their roles |

With both off, nobody gets in through the service; turn at least the first on, and give the users their addresses
under *Users*. A user's link can be taken away under *Users*, and is made again at their next sign-in only if
the switches allow it.

**What it means for the rest.**

- A session through a service is not asked for a code of the second factor, also where the organisation requires
  one of everybody: asking for it is then the service's matter. Require it there.
- Turning a service off, changing its issuer or taking it away signs out those who came in through it. Another
  issuer also takes the users' links away.
- A user who was made by a service has no password here until an administrator makes them a link to choose one.
- The client secret is sealed with `mail.key` in the data directory, like the passwords of the mail accounts:
  keep it with the backups.

**The connection** to the service is `https` with a certificate that holds, and never to a service on a private
network unless `[sign-in] allow-private-hosts = yes` allows it, for a service on the organisation's own network.
`[sign-in] ca-file` names certificates to trust beside the system's, and `[sign-in] timeout` (10) is how many
seconds a request to the service may take. The gateway needs to reach the service; the service never needs to
reach the gateway.

**`allow-private-hosts` does not go with open registration** (section 19). With it, whoever is the
administrator of an organisation can name a host on the server's own network as a service and is told
whether it answered; with open registration that is anybody.

**Turning a service off** ends the browser sessions that came through it. API keys, and programs that a
user let in with `gcse login`, are the user's until they are revoked: to shut a person out, shut the user
out (`disabled`), which ends everything of theirs at once.

**The proxy** in front has to pass `/sign-in/` on to the gateway like everything else; the examples in
`se/gateway/examples/` do.

**Not tried here:** a real sign-in service. The tests sign in through one of their own, which also gets things
wrong the way a broken or hostile one would: tokens with the wrong signature, issuer, audience, time or nonce,
unsigned tokens, codes used twice and codes that are somebody else's.

## 13. A proxy that signs the users in (trusted headers)

**What it is.** For an organisation that already has a sign-in proxy in front of its services: Authelia,
Authentik, oauth2-proxy or the like. The proxy signs somebody in and tells the gateway who it is in a header.
The gateway believes it **only from the proxy**, and never from anybody else. It is set in the configuration
file, not in the web client, since it decides who is believed about everything.

The same section says where a request first came from, which is worth setting also when nobody is signed in by
the proxy: the block against guessing and the logs then go by the caller's address.

```ini
[trusted-proxy]
# Where the proxy calls from: addresses, ranges (10.1.2.0/24) and unix.
addresses = 127.0.0.1
client-address-header = X-Forwarded-For
# Leave user-header out if the proxy does not sign anybody in.
user-header = Remote-User
# Required with user-header when the proxy is on this machine.
secret-header = X-Proxy-Secret
secret-file = /etc/gcse/proxy.secret
#name-header = Remote-Name
#email-header = Remote-Email
#create-users = no
#sign-out-url = https://auth.example.se/logout
```

**The secret.** On the machine itself, `127.0.0.1` is every program that runs there: without a secret any of
them could say who it is. So a proxy on the same machine has to send a secret with every request, and the
gateway does not start with `user-header` and a local address without one. Make it and let only the gateway's
user read it:

```sh
sudo sh -c 'umask 077; openssl rand -hex 32 > /etc/gcse/proxy.secret'
sudo chown gcse: /etc/gcse/proxy.secret
```

The file is one line of 24 to 512 characters. The proxy gets the same value its own way (an environment file
of its service, below). For a proxy on another machine the secret is optional but costs nothing. Without a
secret, `client-address-header` alone is accepted from this machine: a local program could then say that it
calls from somewhere else, which gets it past the block per address and puts that address in the logs.

**The proxy has to do three things.**

1. **Take the header away from what comes in.** Whatever the browser sent under the name of the user header must
   never reach the gateway. The sign-in proxies say how; the examples below do it.
2. Set the header from what the sign-in proxy answered, for **every** path, `/api/` too.
3. Add the caller's address to `X-Forwarded-For`. Caddy and nginx (`$proxy_add_x_forwarded_for`) add it at the
   right-hand end, which is where the gateway looks: it reads from the right, past the addresses in
   `addresses`, and what the caller itself wrote to the left is never used.

Caddy with a sign-in proxy that is asked about each request (Authelia in the example, on port 9091):

```caddy
bok.example.se {
	request_header -Remote-User
	request_header -Remote-Name
	request_header -Remote-Email
	forward_auth 127.0.0.1:9091 {
		uri /api/authz/forward-auth
		copy_headers Remote-User Remote-Name Remote-Email
	}
	reverse_proxy 127.0.0.1:8743 {
		header_up X-Proxy-Secret {env.GCSE_PROXY_SECRET}
		flush_interval -1
	}
}
```

nginx with oauth2-proxy:

```nginx
location / {
    auth_request /oauth2/auth;
    error_page 401 = /oauth2/sign_in;
    auth_request_set $user  $upstream_http_x_auth_request_user;
    auth_request_set $email $upstream_http_x_auth_request_email;
    proxy_set_header Remote-User  $user;      # replaces whatever the browser sent
    proxy_set_header Remote-Email $email;
    proxy_set_header X-Proxy-Secret "…";      # from a file that only root and nginx read (include)
    proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
    proxy_set_header Host $host;
    proxy_pass http://127.0.0.1:8743;
}
```

**Who gets in.** The one whose **user name here** is what the header says, compared without regard to case.
Choose the header that carries a name that is stable and the organisation's own. Somebody that the proxy lets
in and that is no user here is told so; with `create-users = yes` they become a user without roles instead,
with the name and the address from `name-header` and `email-header`. What the proxy says about the name and
address of a user who is already here changes nothing.

**What it means for the rest.**

- A session that began through the proxy lasts only as long as the proxy names the same user. When somebody is
  signed out at the proxy, or the proxy names another, the session here is over at the next request.
- *Sign out* ends the session here and goes on to `sign-out-url`. Without one there is no *Sign out* in the web
  client for such a session: the next page would sign in again.
- The second factor is the proxy's matter for these sessions, as with a sign-in service (section 12).
- Passwords and API keys work as before beside it. `gcse` and other programs use an API key or sign in with
  a code (section 14); let `Authorization` through the proxy for them, or give them a way past the sign-in
  proxy to `/api/`.
- The secret, the user header and the cookie are never in the gateway's logs.

**The gateway still listens on this machine only.** A proxy on another machine reaches it through something on
this one that forwards (a tunnel, or a small proxy here); ranges in `addresses` are for that. The exception is
a gateway in a container (section 23), which listens on the network of the container with
`listen-on-network = yes`. There the header that names the user always needs the secret, wherever the proxy
calls from: whatever else is on that network could say that it is the proxy.

**Not tried here:** Authelia, Authentik or oauth2-proxy themselves, and the two examples above as they stand.
The tests call the gateway from one address that is the proxy's and one that is not, with and without the
secret, and with headers that lie.

## 14. `gcse` from another machine

**What it is.** `gcse` on somebody's own computer, or on another server, against this one over the network,
as a user and without an API key lying in a script:

```
$ gcse login https://bok.example.org
Open

    https://bok.example.org/device

in a browser where you are signed in, and type the code

    BCDF-GHJK

Waiting for your answer there (the code is good for 10 minutes) ...
Signed in to https://bok.example.org as anna.
$ gcse company show
$ gcse logout
```

The user opens the address in a browser where they are signed in the usual way (password, second factor,
sign-in service or proxy), types the code, is shown what asks, and says yes. From then on `gcse` on that
machine is that user, at this server, until `gcse logout`.

**What the server needs.** Nothing is set: the four operations are there. Two things have to be right in
front of it:

- `public-url` is the address that users open. It is where `gcse` sends them.
- The proxy passes `/api/` on with `Authorization` as it came. Where a proxy signs the users in (section 13),
  the programs need a way to `/api/v1/device-codes`, `/api/v1/device-codes/token` and the rest of `/api/`
  that does not go through the sign-in; the page `/device` is opened by a person and goes through it.

**What the session is.** It is listed under *My account* by the name the program gave (`--name`, or "gcse on"
and the name of the machine), and is ended there, by `gcse logout`, by a change of password, or by itself after
thirty days without use and ninety days at most. It does what a key for everything does for its user, and
not what is kept for a person at a browser: passwords, keys, the second factor, taking a company away, or
letting another program in.

**On the machine of `gcse`.** The token is in `~/.config/gnucash-se/gcse-sessions.json` (or under
`XDG_CONFIG_HOME`), readable by its owner alone; a file that others can read is not used. Only `https://` is
taken to another machine. The certificate is checked against the system's authorities; a server with an
authority of its own is named with `--ca-file FILE` (or `GCSE_CA_FILE`) at `gcse login`, and that is
remembered. There is no way to turn the check off.

**For a script that runs unattended** an API key is still the right thing (`gcse-gateway key add`, or *My
account*): it can be for one company and one role, and it does not end by itself.

**In the log:** `device.approved` and `device.denied` with who answered, what the program called itself and
where it asked from; `login.succeeded` with the login `device` when the program fetched its token.

**Not tried here:** a server on another machine with a certificate from a public authority. The tests put TLS
of their own in front of the gateway, with a certificate that `--ca-file` names, one by an authority that
nobody has heard of, and one for another name.

## 15. Companies that rest (book hosts on demand)

By default every company's books are read in when the gateway starts and kept in memory, so that nobody waits
for them: some hundred megabytes for a company of 10 000 vouchers, half a gigabyte for one of 50 000
([design 05](design/05-server-architecture.md), section 7). For a server with many companies of which
few are worked in on a given day, that is memory for nothing.

```
[book-hosts]
on-demand = yes
idle-stop-ms = 600000
most-running = 0
```

- **`on-demand = yes`**: a company rests, with no process and no memory, until somebody asks for its books.
  The first request starts its book host and is answered `503 company.loading`; the web client and `gcse`
  wait and ask again by themselves. The list of companies says `resting` for it.
- **`idle-stop-ms`**: a book host that has had no request and no open stream of events for this long is
  stopped in good order, and the company rests again. A window of the web client that shows the company
  holds a stream open, so a company rests only when nobody has it on the screen. Ten minutes by default.
- **`most-running`**: the most book hosts at once; 0 is as many as are asked for. At the limit, the one
  that has gone unused the longest gives way to the one that is asked for. One that is in use never does:
  when all of them are, the answer is `503 company.too-many-open` until one has been let go of.

What it costs is the wait of the first one in: the time that the reading takes, which is in the log as
`load_ms` with `"state":"ready"` and in the control database for each company. Measured on the server that
the program is built on: under a second for a company with 2,000 vouchers, two to three seconds with
10,000, and ten to fifteen seconds with 50,000 ([design 23](design/23-local-mode-and-packages.md), section
2.4). A server whose companies are large and worked in every day is better off as it is by default, with
every company running.

What does not change: a book host that ends while somebody uses it is started again at once; one that cannot
be started is `unavailable` until the service has been restarted; the lock that a book host of the gateway's
own left in the storage is broken when the company is next read in, and nobody else's ever is. A company that
was just made is read in at once.

In the log a company goes `resting` → `waiting` → `starting` → `ready` → `stopping` → `resting`.

## 16. On one's own computer (local mode)

`gcse-desktop` is the program in the menu. It runs the same gateway and the same web client as a server, for
one person on one machine: nobody signs in, a company is opened in a window of its own, and only what is
open is kept in memory. How it is constructed is in
[design 23](design/23-local-mode-and-packages.md), section 3.

```sh
gcse-desktop              # start it if it does not run, and open the browser
gcse-desktop --where      # say where the settings and the data are
gcse-desktop --print-url  # print the address instead of opening it (good once, for a minute)
gcse-desktop --quit       # end it
```

**Where things are.**

| What | Where |
|---|---|
| Settings | `~/.config/gnucash-se/gateway.conf` (`XDG_CONFIG_HOME`), written the first time |
| The companies | `~/.local/share/gnucash-se/companies/<Name>-<id>/` (`XDG_DATA_HOME`): `book.sqlite` and `documents/` |
| The register of the companies | `~/.local/share/gnucash-se/control.sqlite` |
| Backups | `~/.local/share/gnucash-se/backups/` unless the settings say another folder |
| Companies that were taken away | `~/.local/share/gnucash-se/trash/`: nothing is deleted |

`--config-dir` and `--data-dir` put them somewhere else. The start page says where the folders are.

**The settings** that are for this profile:

```
profile = local
data-dir = /home/anna/.local/share/gnucash-se
listen = 127.0.0.1:8743

[local]
user = anna
quit-after-ms = 300000
backup-dir = /media/anna/backup/gnucash-se
```

- **`profile = local`**: the gateway listens to this machine only, has no `[postgres]` and no
  `[trusted-proxy]`, needs no `public-url`, and reads a company's books in when it is opened (section 15,
  with two minutes of `idle-stop-ms` unless something else is said).
- **`user`**: the one user, who is the administrator of everything. `gcse-desktop` writes the name that the
  person logs in to the computer with; it is who the history of the books says made an entry. The user is
  made by `gcse-gateway init`, so a name that is changed here afterwards names nobody.
- **`quit-after-ms`**: the program ends by itself when no window has been open and nothing has been asked
  for this long. Five minutes by default; 0 is never.
- **`backup-dir`**: where *Back up* on the start page writes its files, and where *Read in* looks for them.

**Who gets in.** The gateway writes `run/local.json` in the data directory, readable by its owner alone,
with a secret that is new at every start. `gcse-desktop` gets a one-time code for the secret and opens the
browser with it; the browser then has a session like any other. Another user of the same machine cannot
read the file, and a page of another site cannot use the session (design 23, 3.4). **The data directory
must stay the owner's alone**: whoever can read it can read the books anyway.

**Backup.** A company is saved as one file, `<name>-<date>.gcse-backup`, with the books and every supporting
document: a tar archive with a list of its files and their SHA-256 sums. It is made while the company is
open, and read in again on the same computer, on another one or on a server. A company that is here already
is never replaced: take it away first, or read the file in somewhere else.

```sh
gcse-gateway company backup ID [--to DIR] --config FILE
gcse-gateway company restore FILE [--administrator USER] --config FILE
```

The two commands are in both profiles, for companies whose books are in SQLite. That is how a company moves
from a computer to a server or back. The folder of backups is on the same disk as the books until somebody
copies the files somewhere else, **and the law asks that they are** (section 4): a backup is to be kept apart
from what it is a copy of.

**What is not there** in this profile: passwords, users and members, sign-in services, the second factor.
API keys and `gcse login` work, for the one user.

**Other users of the same computer.** Nobody signs in, so the program lets in only programs of the user
that runs it: it asks the system whose each connection is, and answers nothing to anybody else. What was
let in ends when the program ends. What this does not cover: while the program is not running, another
user of the computer can put a page of their own at the address that the program used, and somebody who
opens that address then is shown it. **Do not run the program this way on a computer that is shared with
people you would not trust with the books**; use a server with sign-in there. `[local] own-user-only = no`
turns the check off, for a system where `/proc/net/tcp` cannot be read (the program then says 403
`request.other-user` to everything).

**The folder of backups is to be the user's own.** What is in it is listed on the start page as it calls
itself and is read in when *Read in* is pressed; a link in it is not followed. On a disk that others write
to (a stick that is passed around), look at what is read in.

## 17. The package for Ubuntu

`gnucash-se_VERSION_amd64.deb` is built for Ubuntu 26.04 by `util/se/package` and by the workflow of the
repository, which keeps the file with its run for a week. **No package is published anywhere, and none is
signed**: it is for trying, and for one's own machines. What it holds and why is in
[design 23](design/23-local-mode-and-packages.md), section 4.

```sh
sudo apt install ./gnucash-se_VERSION_amd64.deb
```

| Where | What |
|---|---|
| `/opt/gnucash-se` | Everything: the programs, the engine, the web client, the charts of accounts, Typst with its licence |
| `/usr/bin/gcse`, `gcse-desktop`, `gcse-gateway` | Links to the programs |
| The menu | *GnuCash SE*, which starts `gcse-desktop` (section 16) |
| `/usr/lib/systemd/system/gcse-gateway.service` | The service, for a server. **Not enabled, and it does nothing without a file of settings** |
| `/usr/lib/sysusers.d/gnucash-se.conf` | The user `gcse` that the service runs as |

Nothing of the distribution's own GnuCash is touched, and the two can be installed side by side. Removing
the package takes the program away and leaves every book, setting and backup where it is.

**On one's own computer** there is nothing more to do: start *GnuCash SE* from the menu.

**As a server**, with the paths that the packaged unit names:

```sh
install -d -o gcse -g gcse -m 700 /etc/gnucash-se /var/lib/gnucash-se
install -o gcse -g gcse -m 600 /opt/gnucash-se/share/doc/gnucash-se/examples/gateway.conf \
    /etc/gnucash-se/gateway.conf
# In the file: data-dir = /var/lib/gnucash-se, public-url = the address that users open.
# server-binary and web-root are left out: they are found beside the program.
runuser -u gcse -- gcse-gateway init --config /etc/gnucash-se/gateway.conf --organisation "Byrån AB"
runuser -u gcse -- gcse-gateway user add anna --display-name "Anna Andersson" --admin \
    --config /etc/gnucash-se/gateway.conf
systemctl enable --now gcse-gateway
```

The rest is as in section 2: the link that `user add` prints, and a proxy with TLS in front.

The package depends on what the programs are linked with and on the driver for SQLite books
(`libdbd-sqlite3`). It recommends `xdg-utils` (to open the browser) and `language-pack-sv` (companies whose
language is Swedish need the Swedish locale), and suggests `libdbd-pgsql` for books in PostgreSQL.

The package for Ubuntu is the only one. Other distributions, Windows and macOS are not built yet.

## 18. Several organisations on one server

**What it is.** A server can be shared by organisations that never meet: each has its own companies, users,
log, sign-in services and mail account, and nothing of one is reached from another. A server with one
organisation works as it always has, and needs none of this. How it is built and why is in
[design 24](design/24-organisations-and-operation.md).

**The one who looks after the server** is a user with a flag that is set on the server itself, and nowhere
else:

```sh
gcse-gateway user set anna --server-owner yes
```

In the web client they then have *The server* in the menu: the organisations, a new one with its first
administrator, its name and short name, shutting it and letting it in again, and the server's log. **The role
opens no books**: an owner reads and changes nothing in an organisation that they are not a member of. It is
used in a browser or from `gcse login`, never with an API key.

**An owner's account is changed by the owner or on the server.** The administrators of the organisation
that the owner belongs to look after its other users; for the owner they get 403 `user.server-owner` when
they ask for a password link, take the second factor off, shut the account out or change its name or
address. On the server: `gcse-gateway user set`, `user link` and `user reset-two-factor`. **An
administrator is made in a browser or on the server**, not with an API key or from `gcse login`.

**On the server:**

```sh
gcse-gateway organisation add --name "Kundbyrån AB" --short-name kund
gcse-gateway organisation list
gcse-gateway organisation set kund --name "Kundbyrån i Norr AB"
gcse-gateway organisation set kund --suspended yes
gcse-gateway user add eva --admin --organisation kund
gcse-gateway company add --name "Kunden AB" --organisation kund
```

The commands that are about one organisation (`user add`, `company add`, `member set`, `key add`, …) take
`--organisation` with its short name or its id. It can be left out while the server has one.

| Matter | How it is |
|---|---|
| User names | One name is one person on the whole server, with one password and one second factor |
| Home | Every user belongs to the organisation that made them. That one looks after the account: its name, its address, whether it is shut out, links to choose a password |
| Guests | An administrator asks a user of another organisation in by their exact name (*Users*, *Ask a guest in*). They answer under *My account*, and until they have said yes they reach nothing and nothing is shown of them. A guest gets roles like anybody, and either side can end it |
| Where somebody signs in | With a password: at the server's address, as before. Through a sign-in service: at `https://SERVER/o/SHORT-NAME`, which shows the services of that organisation. Hand that address out to those who use one |
| Which organisation one works in | A company is in its organisation, whoever opens it. For what is about an organisation as a whole, a member of several chooses in the heading of the web client; `gcse` and other programs send the header `X-GCSE-Organisation` with the short name, or use a key, which is for the organisation it was made in |
| A second factor | Is asked of a user when any organisation that they are a member of asks for it |
| The log | Each organisation has its own. What is about an account is in the log of its home. What the owner does is in the server's log and in the organisation's |

**Shutting an organisation** (`--suspended yes`, or in the web client) refuses every request in it with 403
`organisation.suspended` and deletes nothing. From the web client its book hosts are stopped at once, and
started when it is let in again. **With the command on the server they run until the gateway is started
again**; nothing reaches them meanwhile. The users are not touched: a guest goes on with their other clients.

**What is not there:** an organisation cannot be taken away, only shut.

## 19. Quotas and registration

**Quotas.** An organisation can be given limits on four things. A limit that is not set is no limit, and a
server with one organisation needs none.

| Quota | What is counted | What is refused at the limit |
|---|---|---|
| Companies | Its companies, without those in the trash | A new company, and one that is taken out of the trash |
| Users | Its own users, its guests, and those it has asked in who have not answered | A new user and an invitation |
| Storage | The books and the supporting documents of its companies, as they lie on the disk or in PostgreSQL | A new company and every file that is sent (a supporting document, a SIE file, a bank statement) |
| Mail in an hour | What its accounts sent in the last hour | The message |

**Bookkeeping is never refused.** A company whose organisation is full goes on recording vouchers, posting
and reporting.

The defaults for a new organisation are in the settings, and are copied to it when it is made:

```ini
[quotas]
companies = 5
users = 10
storage-mb = 2000
mail-per-hour = 50
```

Changing them later changes what the next organisation gets. The organisation that `init` made has no
limits. The one who looks after the server sets the numbers of each organisation in the web client (*The
server*, *Change name, short name and limits*), or on the server:

```sh
gcse-gateway organisation set kund --companies 10 --storage-mb 5000
gcse-gateway organisation set kund --users none
gcse-gateway organisation list
```

The list shows what each organisation has of what it may have. Its administrators see the same for their own
under *The organisation*. Storage is measured when the gateway starts, every ten minutes and when a file has
been taken, so the number can be some minutes old.

**Registration.** With it, somebody can get an organisation of their own from the page to sign in at. It is
closed unless the settings say otherwise:

```ini
[registration]
mode = approval

[server-mail]
host = smtp.example.se
port = 587
security = starttls
username = gnucash-se@example.se
password = …
from-name = GnuCash SE
from-address = gnucash-se@example.se
```

| Mode | What happens |
|---|---|
| `closed` | Nobody registers. The default |
| `approval` | The one who asks confirms their e-mail address with a link, and then waits. The server's owner says yes or no under *The server*, or with the commands below, and the person is told by mail |
| `open` | The organisation is made as soon as the address is confirmed |

What is made is an organisation with the default quotas, and a user who administers it and chooses a password
with a link. The server's mail account is needed for both modes, and the gateway does not start without it:
the link is what shows that the address is somebody's. The password of the account is in the settings file,
which only the gateway's user may read.

```sh
gcse-gateway registration list          # those who wait
gcse-gateway registration list --all    # and those who have been answered
gcse-gateway registration approve ID
gcse-gateway registration refuse ID
```

| Matter | How it is |
|---|---|
| The link | Good for 24 hours, once |
| How many | At most `per-hour` requests on the server in an hour (20), five from one address in an hour, and three to one e-mail address in a day |
| Behind a proxy | Set `client-address-header` in `[trusted-proxy]` (section 13). Without it every request comes from the proxy's address, and five an hour is the limit for everybody together |
| A user name | Is one person's on the whole server, so a name that is taken is refused when it is asked for. A name that a confirmed request waits with is held for it, and is free again after a no |
| When the answer cannot be mailed | The decision stands, and the owner is shown the link to choose a password, once, to hand over some other way |
| The log | The server's log has who asked (the organisation's name, not the address), who confirmed and what the owner answered |

**Before opening a server to anybody:** an open registration gives every visitor with an e-mail address an
organisation, with companies, storage and mail. Set the quotas first, and prefer `approval` unless the server
is meant for the public.

## 20. The control database in PostgreSQL

What the gateway keeps of its own (users, roles, the register of companies, sessions, the logs) is the file
`control.sqlite` in the data directory. With `[postgres]` in the settings it can be a database on that server
instead, beside the companies' databases:

```ini
[postgres]
host = 127.0.0.1
user = gcse
password = …
control-database = gcse_control
```

**A new server** needs nothing more: `gcse-gateway init` makes the database.

**A server that has run on the file** is moved like this:

```sh
systemctl stop gcse-gateway
# add control-database = gcse_control to [postgres] in the settings
gcse-gateway database move
systemctl start gcse-gateway
```

The move copies everything or nothing. Afterwards the file is called `control.sqlite.moved`; take it away
when the gateway has run on the database for a while. Users keep their passwords, keys and second factors,
and browsers that were signed in still are.

**Back to the file:** stop the gateway, take `control-database` out of the settings, and say which database
it is in:

```sh
gcse-gateway database move --from-postgres gcse_control
```

The database is left on the server with what it held. Drop it when the gateway has run on the file.

`gcse-gateway database show` says where the control database is and whether there is one there. The command
to move is refused while the gateway runs, and never copies onto a control database that is in use.

**Backing up.** With the control database on the server, a dump of the server (`pg_dumpall`, or the server's
own backups) has both the companies and who may do what in them. The supporting documents are still files in
the data directory.

## 21. Backing up the whole server

```sh
gcse-gateway backup --to /var/backups/gnucash-se
```

makes a new directory there, `gcse-backup-20270105T031500Z` (the moment, in UTC), **while the server runs**.
Nobody is kept waiting: the gateway's own database is read at one moment, each company's books are copied as
they are at one moment (SQLite's own backup, or `pg_dump` for a company in PostgreSQL), and a supporting
document never changes once it is written. In the directory:

| File | What it is |
|---|---|
| `manifest.json` | What the backup is, when and by which version it was made, the companies in it, and every file with its size and SHA-256 |
| `control.sqlite` | The gateway's own database: users, roles, the register of companies, keys, sessions, the logs. Always a file of SQLite, also when the server keeps it in PostgreSQL (section 20) |
| `companies/ID.gcse-backup` | One for each company: its books and its supporting documents. The same file as `gcse-gateway company backup` writes (section 16), and it can be read in by itself with `company restore` |
| `mail.key` | Only with `--with-key`: see below |

The directory is the user's alone (0700), and it has its name only when all of it is there: a backup that
was interrupted is left as `….partial` and is none. Nothing is ever written into a directory that is there,
so every run makes a new one. Which ones to keep, and copying them to another machine, is for the tools that
do that already (`rsync`, `restic`, the backup of the hosting): **the law asks that the copy is kept apart
from what it is a copy of** (section 4).

A timer is enough to run it every night:

```ini
# /etc/systemd/system/gcse-backup.service
[Service]
Type=oneshot
User=gcse
ExecStart=/usr/bin/gcse-gateway backup --to /var/backups/gnucash-se --config /etc/gnucash-se/gateway.conf
```

**What is not in it**

- **The settings file.** It has the password of the database server, and is the administrator's to keep.
- **The key of the server**, `mail.key` in the data directory, unless `--with-key` is given. The passwords of
  mail accounts, the secrets of sign-in services and the users' second factors are sealed with it, and with
  PostgreSQL the passwords of the companies' roles are made from it (section 22). A backup without the key
  gives those secrets to nobody who gets hold of it; a backup with the key is to be kept as the key itself.
  Keep one copy of `mail.key` with the settings, somewhere else than the backups.
- **The trash** (companies that were removed) and what the gateway writes to its log on standard error.

**Reading it in** is for a server that has nothing: settings, and a data directory with no control database
and no company. No gateway may run on it.

```sh
# the settings file is in place; mail.key is put in the data directory first, if it was kept apart
gcse-gateway restore /var/backups/gnucash-se/gcse-backup-20270105T031500Z
gcse-gateway serve            # or: systemctl start gcse-gateway
```

- Every file is compared with the manifest **before anything is put anywhere**. A backup in which a file is
  missing, has been changed or does not belong is refused.
- It is all or nothing. A restore that fails takes away what it made, the databases too, and says why.
- The control database goes to where the settings say that it is kept, so a backup of a server on the file
  is read in on one with the database on PostgreSQL, and the other way round.
- A company's books go back to the kind of storage they were in. A backup with companies in PostgreSQL needs
  `[postgres]` in the settings, and a database server that has neither their databases nor their roles: it
  never writes over a database that is there. `pg_dump` and `pg_restore` are the programs of PostgreSQL
  (`postgresql-client`), at least as new as the server.
- Afterwards the server is what it was at the moment of the backup: the same users with the same passwords
  and keys, the same companies. What was entered after that moment is not in it.
- Without the key, neither in the backup nor in the data directory, the command says so: mail accounts'
  passwords and sign-in services' secrets are then entered again (sections 11 and 12), and users' second
  factors reset (section 8).

That a backup was made, and that one was read in, is in the log of the server (`gateway.backed-up`,
`gateway.restored`).

**Read in only a backup that is yours.** What a backup says is believed: its users, passwords and keys become
the server's, and with a database server the dumps in it are run as SQL, as each company's own role, or as
the gateway's role when `company-roles = no` (section 22). A backup that somebody else could write to is
then a way to act with those rights. Where its companies are kept is checked against the data directory
before anything is put anywhere.

**Try it.** A backup that nobody has read in is a hope. Read one in on another machine now and then, start
the gateway there and run *Processing history → Check the books* in a company.

## 22. A role for each company's database

With `[postgres]` in the settings, every company that is made gets **a role of its own** on the database
server, with the same name as its database (`gcse_` and twelve digits). The role owns the database, may log
in and nothing more, and nobody else is let into the database: `CONNECT` is taken from `PUBLIC`. The book
host of a company is started with that role, so what it holds does not open another company's books or the
gateway's own database.

- **The gateway's role needs `CREATEROLE`** besides `CREATEDB`:

  ```sql
  CREATE ROLE gcse LOGIN CREATEDB CREATEROLE PASSWORD '…';
  -- or, for a role that is there:
  ALTER ROLE gcse CREATEROLE;
  ```

- **The passwords of the companies' roles are stored nowhere.** Each is made from the key of the server
  (`mail.key`) and the name of the role. If the key is lost or replaced, the book hosts are refused by the
  database server; `gcse-gateway database roles` gives every company's role the password that the key of
  this server makes, and they get in again.
- `company-roles = no` under `[postgres]` keeps the old way, where every book host connects as the gateway's
  role, for a server whose role may not make roles.
- Companies that were there before keep connecting as the gateway's role; nothing is changed for them.
- A database that is taken in with `company adopt` and is owned by such a role (one that another server of
  GnuCash SE made) is reached as that role, which gets the password that this server makes for it. The
  server that it came from no longer gets in.
- `pg_hba.conf` has to ask these roles for their password (`scram-sha-256`), as it does the gateway's. With
  `trust` for the whole network, the roles separate nothing.

The gateway and the book hosts also mark themselves as not to be read by other processes: another process
of the same user can neither attach to them nor read their memory or their environment. **What this does
not give:** all book hosts still run as one user of the system, and the files are that user's. Separating
them fully takes a user of the system for each company, or a sandbox around each book host; neither is
built.

## 23. In a container

The image is the package for Ubuntu (section 17) with what a server needs besides: the driver and the
tools of PostgreSQL, the Swedish locale, and `tini` as the first process. **It is not published anywhere**:
it is built where it is used.

```sh
util/se/package               # the package, in .build/package
util/se/container             # the image: localhost/gnucash-se:VERSION and :latest
util/se/container-test        # run it, use it, back it up, read the backup in
```

By hand, with the package in `DIR`: `podman build -f se/container/Containerfile --build-context
package=DIR --build-arg PACKAGE_SHA256=$(sha256sum DIR/gnucash-se_*.deb | cut -d' ' -f1) -t gnucash-se
se/container` (`docker buildx build` takes the same arguments). The checksum is checked in the build, and it
is what makes podman take a package that was built again under the same version: without it podman uses
the step that it ran before, with the old package.

**What it runs.** The gateway, as the user `gcse` (980), which starts the book hosts. Two volumes:

| Volume | What is in it |
|---|---|
| `/etc/gnucash-se` | The settings, `gateway.conf` |
| `/var/lib/gnucash-se` | The data directory: the control database, the companies, `mail.key` |

A settings file that is there is used as it is. Without one, it is written the first time from the
environment, and is the file to change from then on:

| Variable | What it says |
|---|---|
| `GCSE_PUBLIC_URL` | The address that users open. Needed |
| `GCSE_LISTEN` | Where the gateway listens: `0.0.0.0:8743`, on the network of the container. The settings then say `listen-on-network = yes`, without which the gateway takes `127.0.0.1:PORT` only |
| `GCSE_PROXY_ADDRESSES` | Where the proxy in front calls from, as addresses or ranges. It is then believed about where a request first came from (`X-Forwarded-For`, section 13) |
| `GCSE_ORGANISATION_NAME` | What the first organisation is called |
| `GCSE_POSTGRES_HOST`, `GCSE_POSTGRES_PORT`, `GCSE_POSTGRES_USER` | With a host, companies are kept in databases on that server. The role (`gcse`) needs `CREATEDB` and `CREATEROLE` |
| `GCSE_POSTGRES_PASSWORD_FILE` | The file that holds the role's password (a secret of the container), or `GCSE_POSTGRES_PASSWORD` with the password itself |
| `GCSE_CONTROL_DATABASE` | With it, the gateway's own database is on that server too, by this name (section 20) |
| `GCSE_ON_DEMAND` | `yes`: books are read in when they are asked for (section 15) |

```sh
podman run -d --name gcse -p 127.0.0.1:8743:8743 \
    -e GCSE_PUBLIC_URL=https://bokforing.example.se \
    -v gcse-settings:/etc/gnucash-se -v gcse-data:/var/lib/gnucash-se \
    --stop-timeout 90 localhost/gnucash-se
podman exec -it gcse gcse-container user add anna --admin
```

- **The gateway speaks HTTP.** Put a proxy with TLS in front, and publish the port to that proxy only: the
  example binds it to 127.0.0.1. Inside the container it listens on every address (`listen-on-network =
  yes`): what is on the network of the container reaches it, so nothing else belongs there.
- **Say where the proxy calls from** (`GCSE_PROXY_ADDRESSES`, or `[trusted-proxy]` in the settings). Without
  it every request comes from the proxy's address as far as the gateway can tell, and the tries of one
  caller count as everybody's: ten wrong passwords from anywhere shut every sign-in out for a while.
- **Nobody is made an administrator by the container**, since that gives a link that is a secret, and what
  a container says ends up in logs. `gcse-container` followed by anything is that command of `gcse-gateway`
  with the settings of the container.
- **Stopping** takes as long as the book hosts take to save: give it time (`--stop-timeout 90`,
  `stop_grace_period` in compose).
- **Backing up:** `podman exec gcse gcse-container backup --to /backups` with a third volume there (section
  21). **Reading one in** is done in a container that is not the running one, on empty volumes:

  ```sh
  podman run --rm -e GCSE_PUBLIC_URL=… -v new-settings:/etc/gnucash-se -v new-data:/var/lib/gnucash-se \
      localhost/gnucash-se settings
  podman run --rm -v new-settings:/etc/gnucash-se -v new-data:/var/lib/gnucash-se -v backups:/backups:ro \
      localhost/gnucash-se restore /backups/gcse-backup-20270105T031500Z
  ```

- **A new version** is a new image on the same volumes. The control database is brought to the version of
  the program when the gateway starts; take a backup first (section 5).

**With PostgreSQL and Caddy.** `se/container/compose.yaml` is an example of the three together: the
database server with a role for the gateway (`postgres/10-gcse-role.sh` makes it the first time), the
gateway with the companies and its own database there, and Caddy in front with a certificate. Copy
`example.env` to `.env` and say there which name users open, write two passwords into the files
`postgres-password` (the superuser of the database server) and `gcse-password` (the gateway's role, which
is no superuser and is the only one of the two that the gateway holds), and `podman compose up -d` (or
`docker compose`). The network of the three has addresses that are said (`GCSE_NETWORK`), so that the
gateway knows where Caddy calls from.

## 24. The system documentation of a company

Every company has a system documentation that the program writes: the chart of accounts, how the accounts
are used and summed, the series and where a voucher can be followed, the rules by which the program makes
entries by itself, the archive plan, and how the books are taken out in a form that can be read
([design 25](design/25-system-documentation.md)). It is under System in the web client, and:

```sh
gcse documentation show                      # as it is now
gcse documentation show --pdf --output documentation.pdf
gcse documentation versions                  # the versions that have been kept
gcse documentation show 2 --pdf --output version-2.pdf
gcse documentation keep                      # keep what it says now as a new version
gcse documentation note archive --stdin < where-the-backups-are.txt
```

- **Versions are kept by the program.** The first one when something is posted for the first time (a
  period is locked, a VAT return is filed, a SIE file is imported), and then at the end of each fiscal year
  when the documentation no longer says what the last version says. Anybody who may write it
  (administrators and accountants) can keep one in between. A version is a sealed record in the books of the
  company, with an event in the processing history, and is never changed or removed.
- **What only the company knows is written by the company:** who keeps the books, where backups and paper
  documents are, which other systems hold accounting records. Those four notes are part of the
  documentation, and the one about the archive is where what sections 5 and 21 of this document lead to
  belongs: where the backups of this server go and how long they are kept.
- **The rules follow the program.** A new version of the program that makes its entries differently gives a
  documentation that differs from the last version kept, and the web client says so. Nothing is kept by the
  upgrade itself; the processing history has the day on which the rules changed.
- **The versions are in the books**, so a backup of a company (sections 5 and 21) has them, and they come
  along when a company is moved to another server.
