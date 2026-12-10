# Operations: GnuCash SE with several users and several companies

This is how `gcse-gateway` is run with its book hosts on a server. What is described here is built and
tested in the tests except where it explicitly says otherwise; the example files are in
[`se/gateway/examples/`](../se/gateway/examples/).
How the gateway is constructed, and why, is in [design 11](design/11-gateway.md).

Local mode (a single book host that one person starts on their own computer, `gcse open`) is not affected by
this.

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
  one that crashes is restarted.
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
only on its public address), and not buffer the response to `/api/v1/companies/…/events` (the event stream).

## 3. Where the books are kept

| | SQLite (default) | PostgreSQL |
|---|---|---|
| Chosen with | nothing | the section `[postgres]` in the settings file |
| A company is | the file `companies/<name>/book.gnucash` in the data directory | a database of its own `gcse_<name>` |
| The role needs | – | `CREATEDB` |

The choice applies to the companies that are created afterwards; a company stays where it was created.
`<name>` is random and is shown by `gcse-gateway company list` (the field `directory`).

The data directory also holds `control.sqlite` (users, roles, keys, the register of companies and the log;
no passwords in clear text and no bookkeeping) and `run/` (the book hosts' sockets).

An existing GnuCash SE book is taken in with
`gcse-gateway company adopt --file BOOK.gnucash --administrator anna` (the book is copied in) or
`--database NAME` (a database that already exists on the server in `[postgres]`).

## 4. Backup

What is to be saved is **the data directory** and, with PostgreSQL, **the companies' databases**. The
settings file contains the password of the database and is saved separately.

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

**Restoring:** stop the service, put the data directory back (and the databases with `pg_restore`), start.
The control database and the companies must be from the same point in time: a company that is in the
register but has no book cannot be opened, and a book that is missing from the register is not seen until it
is taken in with `company adopt`.

Try the restore some time before it is needed.

## 5. Upgrading

Stop the service, replace the programs (`gcse-gateway`, `gcse-server`, the web client's files), start. The
control database is brought to the new version at start; a gateway of an older version refuses to open a
database of a newer one. Take a backup first.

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

- **Limit the number of requests per sender** to `POST /api/v1/session`. The gateway blocks a user name
  after ten failed attempts and computes at most two passwords at a time, but it does not see the sender's
  address behind the proxy, and every attempt with a made-up name costs one computation and one line in the
  log.
- No other way in: the gateway listens on `127.0.0.1`, and the firewall only needs to let in 443.

## 8. When something is wrong

| What is seen | Cause and remedy |
|---|---|
| The gateway does not start, `config.*` | The settings file: wrong permissions (must be 600), unknown setting, public address without https |
| `listen.failed` | The port is taken, or another gateway is already running on the same data directory |
| A company is shown as "Cannot be opened right now" | Its book host has given up after repeated failures: see the journal for the company's id; restart the service when the cause has been remedied |
| `storage.locked` in the journal | Something else has the book open (an ordinary GnuCash that is inspecting it). The gateway only breaks locks that its own book hosts have left behind |
| A user cannot get in | Disabled, or too many failed attempts (wait, at most a quarter of an hour). New link: Users in the web client or `gcse-gateway user link NAME` |
| No administrator can get in | `gcse-gateway user link NAME` on the server gives a new link; `user set NAME --administrator yes` gives the role |
