# Design 24 – Organisations and operation (step 16)

Written before the code of step 16, which is built in four branches: `feat/organisations`,
`feat/quotas-and-registration`, `feat/postgres-control-database` and `feat/backup-and-container`. What has
been built is under "As built" in each section, and where that differs from the plan above it, "As built" is
what holds. Builds on [design 11](11-gateway.md) (the gateway and its control database),
[design 22](22-sign-in.md) (sessions, sign-in services, the address of the caller) and
[design 23](23-local-mode-and-packages.md) (book hosts on demand).

## 1. What the step builds

Until now a server is one organisation: its companies, its users, its log. The step makes a server something
that several organisations can share without meeting, and that somebody can run for others.

| What | In short |
|---|---|
| Several organisations | Each with its own companies, users, log, sign-in services and mail. Nothing of one is reached from another |
| The server's owner | A role above the organisations: adds them, suspends them, sets their quotas, sees what they use. **It sees no books** |
| Guests | A user of one organisation can be let into another (the accounting firm with several clients), and has to say yes first |
| Quotas | For each organisation: companies, users, storage, mail in an hour. Its administrator sees how much is used |
| Registration | Closed (the default), after approval, or open. Always with a confirmed e-mail address |
| Resting companies | The setting of step 15 (book hosts on demand), which is what makes many organisations cost little |
| PostgreSQL for the control database | Beside SQLite, with a command that moves one to the other |
| Backup | `gcse-gateway backup` and `restore`, of the whole server or of a company, while the server runs |
| A container image | With everything in it, and an example with PostgreSQL and Caddy |

Not in the step: payment and invoicing of customers, several servers that share the companies, publishing
of the image.

## 2. Organisations

### 2.1 What belongs to an organisation and what to the server

The control database has had the column since its first version; what changes is that there is more than
one value in it.

| Belongs to | What |
|---|---|
| An organisation | Its companies (and so their members, their mail accounts and what they sent), the list of who its members are and which of them are its administrators, its sign-in services and who its users are at them, its mail account for invitations, its log, whether it asks for a second factor, its quotas |
| The server | The users: **a user name is one person on the whole server**, with one password and one second factor. The organisations themselves. Who the server's owners are. The server's own log and the server's own mail account |
| A user | Their sessions, their keys (each key is for one organisation), the programs they have let in |

A user name is unique on the server because it is the signature in the books and because signing in asks for
nothing but a name and a password. It follows that a name that is taken is known to be taken, to whoever
tries to make a user of it or to register with it. That is what every service with user names has, and the
limit on tries (design 11, section 8) is what stands against guessing passwords for them.

### 2.2 Home and guests

Every user has a **home organisation**: the one whose administrator made them (or the one that was made
when they registered). The account is the home organisation's to look after: its name, its e-mail address,
whether it is shut out, links to choose a password with, taking a lost second factor off.

Another organisation can let the user in as a **guest**: its administrator names them exactly, the user
sees the invitation under *My account* and says yes or no. Until they have said yes the organisation sees
nothing of them but the name it typed, and they reach nothing of it. A guest can be given roles in the
organisation's companies and can be made one of its administrators; the organisation can end the
membership, and so can the guest. What an organisation cannot do with a guest is everything that is the
account's: an administrator of one organisation who could send a link to choose a password to any user they
had named would own every account on the server.

Why the yes: without it any administrator could put any user on their list, and read their name and that
they exist in the answer.

### 2.3 Which organisation a request is in

A session is the user's, not an organisation's: somebody who works for two clients has both open, in a tab
each, signed in once. So the organisation is a matter of each request:

1. A request for a company (`/companies/{company}/…`) is in the organisation that the company belongs to.
   Whether the caller reaches the company is decided as before, by their role in it.
2. Otherwise the request can name the organisation with the header `X-GCSE-Organisation` (its id or its
   short name). The caller has to be a member of it.
3. Otherwise it is in the caller's home organisation, if they are a member of one.
4. A key is for the organisation that its owner made it in, and every request with it is in that one.

`GET /companies` lists the companies that the caller reaches in every organisation, each with the
organisation it belongs to, so that the start page of somebody with several clients is one list. What is
about an organisation as a whole (its users, its log, its sign-in services, adding a company) is in the
organisation of the request, and the web client has a chooser on those pages for those who are members of
more than one.

In the gateway every question to the control database is asked **in** an organisation: the thread that owns
the database is given the organisation with the task, enters it before the task runs and leaves it after.
Inside a task the store answers for that organisation alone, as it always has for the only one. A task
that is asked without an organisation runs in none: it finds no company, no member and no service, and
whatever it tried to add to an organisation is refused (`organisation.not-found`; behind that stands the
foreign key of the database itself). What is the server's own (finding whose session a cookie is, the organisations, the server's log) is what such a task
is for.

### 2.4 The second factor

An organisation may ask for a second factor (design 22, section 2.4). With several organisations a user is
asked for one when **any** organisation that they are a member of asks for it: the factor is the account's,
and an account that reaches books somewhere that asks for it has to have it. A session through a sign-in
service or the proxy is not asked (design 22): the service is trusted with it. That service is the **home**
organisation's choice, so an organisation that asks for a second factor and takes in guests relies on the
guests' home for it. It is said here because it is not what "any organisation's requirement holds" reads
like; an organisation for which that is not enough asks no guests in from organisations with a service.

### 2.5 Signing in

- With a password: as before. The name is the account's, on the whole server.
- Through a sign-in service: a service belongs to an organisation, so the sign-in page has to know which
  organisation it is for. An organisation has a **short name** (2 to 40 of a-z, 0-9 and `-`), and its page
  is `/o/SHORT-NAME`: the web client remembers it and shows the services of that organisation.
  `GET /server?organisation=SHORT-NAME` gives them, and `/sign-in/{service}?organisation=SHORT-NAME` begins.
  On a server with one organisation none of that is needed: it is the one.
  A user that a service makes at first sign-in has that organisation as home. An e-mail address that the
  service says is verified finds a user among the organisation's own (home) users only.
- Through a proxy (trusted headers): the proxy is the server's, so the users it makes get the organisation
  that the settings name (`[trusted-proxy] organisation`), which can be left out while there is one.
- A program with a code (`gcse login`): the session is the user's, as a browser's.

### 2.6 The server's owner

A flag on the user, set on the server itself: `gcse-gateway user set NAME --server-owner yes`. Nobody is
the owner until that has been said, also on a server that is brought up from an older version.

| The owner can | The owner cannot (through the API) |
|---|---|
| List the organisations, with how many companies and users each has and how much they use | Read or change anything in an organisation that they are not a member of: no company, no user, no log |
| Add an organisation, with its first administrator (a new user, who gets a link, or an existing one, who is asked) | Make themselves a member of an organisation |
| Change an organisation's name and short name, suspend it and let it in again, set its quotas | Take an organisation away (not in this step: suspended is as far as it goes) |
| Read the server's log: what owners did, and sign-ins that failed for names that are nobody's | |

Whoever has the machine has the databases, and this is no protection against them. It is what keeps the
role in the program from being a way into the books.

**The owner's account is the owner's own and the server's** (after the security review). An owner is also
a user of an organisation, and its administrators look after its users: they could give the owner a new
password link, take the second factor off, or change the address that a link is sent to, and so be the
owner of the server. Those are refused for an account that is an owner's (403 `user.server-owner`): the
name, the address, shutting out, a password link and the factor are changed by the owner themselves or
with `gcse-gateway` on the server. A sign-in service that is trusted about addresses links no owner by
address either. The organisation's administrators still give the owner roles in companies and take them
away, as for anybody.

A **suspended** organisation: its book hosts are stopped, every request in it is refused with 403
`organisation.suspended`, its keys open nothing, and its companies are left out of what its members list.
Nothing is deleted. The members' accounts are not touched: a guest goes on working for their other clients.

### 2.7 The log

Each organisation has its log, as before. What is about an account (signed in, failed to, changed password,
second factor) is written in the log of the user's home organisation. What the server's owner does to an
organisation is written in the server's log and in the organisation's. A sign-in that fails for a name
that is no user's goes to the server's log (without the name, as before); on a server with one
organisation it goes to that one's log, as it always has, since its administrators are the ones who look
after the server.

### 2.8 The API

| Operation | For | What |
|---|---|---|
| `GET /organisations` | The owner | The organisations |
| `POST /organisations` | The owner | Add one, with its first administrator |
| `GET`, `PATCH /organisations/{organisation}` | The owner | One of them; its name, short name, whether it is suspended |
| `GET /server/audit-log` | The owner | The server's log |
| `GET`, `PATCH /organisation` | An administrator of the organisation | Its own name; reads also its short name |
| `POST /users` with `guest: true` | An administrator | Ask an existing user in |
| `DELETE /users/{user}` | An administrator | End a guest's membership (a home user is never removed) |
| `GET /account/organisations` | Anyone signed in | The organisations they are a member of, and the ones that ask them in |
| `POST`, `DELETE /account/organisations/{organisation}` | Anyone signed in | Say yes to an invitation; say no, or leave as a guest |

`GET /session` says which organisation the request was in, and whether the user is an owner (the permission
`organisations.manage`). A company in `GET /companies` says its organisation. A user in `GET /users` says
whether they are a guest and whether they have said yes.

### 2.9 The commands on the server

`gcse-gateway organisation add|list|set`, and `--organisation SHORT-NAME` on the commands that are about one
(`user add`, `company add`, `member set`, …), which can be left out while there is one. `init` takes
`--short-name`; left out, it is made from the name.

### 2.10 What is checked

For every table that has an organisation: with two organisations, each with an administrator, a company, a
user, a key, a sign-in service and a mail account, the one's administrator asks for the other's by every
address and with every id, and gets what somebody gets for a thing that does not exist. The same with a key.
A guest reaches nothing before the yes. An administrator cannot change a guest's account. The owner reaches
no company and no user list. A suspended organisation answers nothing and runs nothing.

### 2.11 As built (`feat/organisations`)

Schema 7 of the control database. What was built is what is above, with these things settled on the way:

| Matter | As built |
|---|---|
| Who the owner is | `Asker::owner()`: the flag on the user, **and** a browser session or a program let in with a code. A key never acts as the owner, whoever made it: what is above the organisations is not handed to a script |
| A new organisation | `POST /organisations` makes the organisation and then its first administrator, as two steps in one request. A name that is somebody's makes an invitation (they have to say yes, section 2.2); a name that is nobody's makes a user with that organisation as home, and the answer has the link, once. The same short name twice is 409 `organisation.slug-taken` |
| An invitation | The administrator names the user exactly. A name that is nobody's is 404 `user.not-found`, so that a name on the server is known to exist by whoever asks: the same as section 2.1 says of registering. What the guest is asked in **as** can be changed before they answer (`asked_as_administrator` in `GET /users`), and is nothing that they are until they have said yes: `administrator` stays false, for the organisation and for themselves |
| A guest's account | Is trusted as its home keeps it: a guest whom the home shuts out is shut out here, and a guest who is an administrator here stays one on paper and reaches nothing. Changing the name, the address or whether they are shut out is 403 `user.guest`; so is a link to choose a password and taking the second factor off |
| Leaving | A guest leaves with `DELETE /account/organisations/{organisation}`; the home cannot be left (409 `user.home`). The administrator ends it with `DELETE /users/{user}`, which is 409 for a home user: they are never removed |
| Suspended | Every request in the organisation is 403 `organisation.suspended`, but `/session`, `/account/organisations…` (where another is chosen) and, for the owner, `/organisations…` and `/server/audit-log`. Its book hosts are stopped when the API shuts it and started when the API lets it in again (also when that is asked while they are still on their way down). **Shut with the command on the server**, the book hosts run until the gateway is started again; nothing reaches them meanwhile |
| The page to sign in at | `/o/SHORT-NAME` in the web client, which asks `GET /server?organisation=SHORT-NAME`: 404 `organisation.not-found` for none, 400 for what is no short name. The page then says whose it is, and its services begin at `/sign-in/{service}?organisation=SHORT-NAME` |
| Which organisation the web client asks in | The one of `/o/SHORT-NAME`, else the one chosen last in this browser (`localStorage`, a convenience: the server decides what is reached), else the home. It is sent as `X-GCSE-Organisation` with every request that is not for a company. Members of more than one have a chooser in the heading, and the pages are read again when it changes. One that is no longer theirs falls back to the home |
| The start page | The companies of every organisation that the user is in, under a heading for each when there is more than one |
| Invitations | Shown in the heading until they are answered, under *My account* |
| Mail for invitations | Each organisation's own account, as before. The server's own account comes with registration (section 3) |
| The commands | `gcse-gateway organisation add|list|set` (`--name`, `--short-name`, `--suspended`), `user set NAME --server-owner yes|no`, and `--organisation` on what is about one. `gcse organisation list|accept|leave` for the user's own |

**Checked by** `test-gcse-gateway-organisations` (19 cases: two organisations that ask for each other's things
by every address, with a session and with a key; guests before and after the yes; the owner, who reaches no
company and no user list; one that is shut and let in again), the store's own cases for every table, the
contract test (an owner, three organisations, a guest who comes and goes) and the web client's
`organisations.spec.ts`.

**Not built, and known:** an organisation cannot be taken away; the owner cannot see what an organisation
uses (that is section 3); a user cannot move to another home.

## 3. Quotas and registration

*(Branch `feat/quotas-and-registration`.)*

### 3.1 Quotas

Four numbers for each organisation. Each can be left out, which is no limit.

| Quota | What is counted | At the limit |
|---|---|---|
| Companies | The organisation's companies that are not removed | A new company, and one taken out of the trash, is refused: 403 `quota.companies` |
| Users | Those on the organisation's list: its own users, its guests, and those it has asked in who have not answered | A new user and an invitation are refused: 403 `quota.users`. So is a user that a sign-in service or a proxy would make |
| Storage | The books and the supporting documents of its companies, as they lie on the disk (for books in PostgreSQL, the size of the database) | A new company, and what is sent as a file (a supporting document, a SIE file, a bank statement), is refused: 403 `quota.storage`. **Bookkeeping is never refused**: a company has to be able to record what happens, whatever its organisation owes the one who runs the server |
| Mail in an hour | What the organisation's accounts sent in the last hour, the companies' and its own together | The message is refused: 429 `quota.mail` |

- **Who sets them:** the server's owner, for each organisation (`PATCH /organisations/{organisation}`,
  `gcse-gateway organisation set`). An organisation is made with the defaults of the settings
  (`[quotas] companies`, `users`, `storage-mb`, `mail-per-hour`), which are copied to it then: changing the
  settings changes what the next organisation gets, not the ones that there are.
- **Who sees them:** the organisation's administrator (`quotas` and `usage` in `GET /organisation`, the page
  *The organisation*), and the owner in the list of organisations.
- **Storage is measured** by the gateway itself, which knows where every company lies: when it starts, then
  every ten minutes, right after a file has been taken and after a company has been made. Nothing is asked of
  the book hosts, so a company
  that rests is measured like one that runs. What is in the trash is not counted: it is the administrator's to
  bring back, and nothing that they can delete.
- The limit of the settings on what one mail account sends in an hour (`[mail] per-hour`) stays beside the
  organisation's quota.

### 3.2 Registration

`[registration] mode = closed | approval | open`; closed is the default, and then nothing of this answers.

1. The sign-in page has *Register* when the server takes registrations (`GET /server` says which way). The
   form asks for the organisation's name, the person's name, a user name and an e-mail address.
2. `POST /registrations` keeps the request and sends a link to the address, from the **server's own mail
   account** (`[server-mail]` in the settings: the server's, like the flag of its owner). The answer is the
   same whether or not the address is anybody's.
3. The link (`/register#confirm=…`, good for 24 hours) confirms the address: `POST /registrations/confirmation`.
   - `open`: the organisation is made, with the defaults for quotas, and the person as its administrator.
     The answer has a link to choose a password with, and the page goes straight on to that.
   - `approval`: the request waits. The owner sees it under *The server* (`GET /registrations`) and says yes
     or no (`POST /registrations/{registration}/decision`); the person is told by mail, and with a yes gets
     the link to choose a password.
4. What is made is what the owner would have made by hand: an organisation, and a user with it as home.

| Matter | How |
|---|---|
| A user name that is taken | Refused when it is asked for (409 `user.exists`): section 2.1 says why that is known anyway. A name that a confirmed request waits with is held for it |
| Too many | At most `[registration] per-hour` requests on the server in an hour (20), at most 5 from one address, at most 3 to one e-mail address in a day. Beyond that 429 `registration.limit` |
| Requests that are never confirmed | Forgotten after 24 hours, and at most 1000 are kept |
| Without a mail account | `approval` and `open` are refused when the gateway starts: an address that is not confirmed is nobody's |
| The log | The server's: asked for (with the organisation's name, not the address), confirmed, approved or refused, and the organisation that was made |

A registration gives nobody anything that they did not type: the organisation is new and empty, and its
administrator is the one who holds the address.

### 3.3 As built (`feat/quotas-and-registration`)

Schema 8 of the control database: four quotas on an organisation (empty is no limit), what each company stores
and when that was measured, and the registrations. Five operations, 224 in all. What was built is what is
above, with these things settled on the way:

| Matter | As built |
|---|---|
| The first organisation | The one that `init` makes has no limits: it is the server's own, and a server with one organisation works as it did. The defaults of `[quotas]` are for those that are added or register after it |
| Where the numbers are | `quotas` (`companies`, `users`, `storage` in bytes, `mail_per_hour`; `null` is no limit) and `usage` (`companies`, `users`, `storage`, `storage_measured_at`, `mail_last_hour`) on the organisation: in `GET /organisation` for its administrators, and in the owner's `GET /organisations`. There is no operation for the usage alone |
| Changing them | `quotas` in `POST /organisations` and `PATCH /organisations/{organisation}`, by the owner in a browser or a program let in with a code; only the numbers that are named change. `gcse-gateway organisation add|set … --companies --users --storage-mb --mail-per-hour N|none`. A quota below what the organisation has is taken: nothing is removed, and nothing more is let in |
| Users | Counted as the list shows them: home users, guests, and those who are asked in and have not answered. A user who is shut out is still on the list and still counted |
| Storage | Measured as section 3.1 says, and also when the owner has changed an organisation. The gateway keeps which organisations are full; a file that is sent to one is refused with 403 `quota.storage` **before it is read**. The measure is up to ten minutes old, so an organisation can get somewhat past its limit. What is in the trash is not counted |
| Mail | The organisation's quota counts what the log of sent mail has for the last hour; a message that is on its way out is not in it yet, so a burst can get a few past the limit. The server's own messages (registration) are no organisation's and are not counted or kept in that log |
| The refusals | 403 `quota.companies`, `quota.users`, `quota.storage`; 429 `quota.mail`; a quota that is no whole number from 0 is 400 `request.invalid` in the API and `quota.invalid` from the command |
| The server's mail | `[server-mail] host`, `port`, `security` (`starttls` or `tls`), `username`, `password`, `from-name`, `from-address` in the settings, with the password in that file, which only the gateway's user may read. It is trusted like the rest of the file: `[mail] allow-private-hosts` and `ca-file` apply to it |
| The messages | In Swedish and English, one after the other in the same message: the server does not know what the one who asks reads |
| When the link cannot be sent | `POST /registrations` is 503 `registration.mail-failed`. The request is kept and counted like any that is never confirmed; it holds no name, so the same can be asked for again |
| When the answer cannot be sent | The decision stands. Its answer to the owner has `told: false` and, for a yes, the link to choose a password, once: the owner hands it over some other way. The command on the server prints the link likewise |
| A name that waits | Only a confirmed request holds its user name, from the confirmation until the owner has answered; a no gives it back at once. Two who ask for the same name both get a link, and the first to confirm has the name: the other's link is then answered with 409 `user.exists` |
| `open` | The one who confirms the address stands in the log as the one who decided |
| `closed` | `POST /registrations` and `POST /registrations/confirmation` are not there: they answer as any address does to somebody who is not signed in. Requests from when the server took registrations stay in the owner's list |
| Where a request comes from | The address that connects, or the one that a trusted proxy names (`[trusted-proxy] client-address-header`). Behind a proxy without that setting, every request comes from the proxy, and five an hour is the limit for everybody together |
| The commands | `gcse-gateway registration list [--all]`, `approve ID`, `refuse ID` |
| The web client | `/register`, with a link from the page to sign in at when the server takes registrations; the requests under *The server*, with yes and no; what the organisation uses of what it may under *The organisation*, and the quotas in the owner's list and in the dialog that changes an organisation |

**Checked by** `test-gcse-gateway-quotas` (19 cases: each quota at its limit and just under, with the API and
with the commands; registration with approval, open and closed; the limits on how many register; the message
that cannot be sent; nothing secret in the logs), four cases of the store's own, the contract test (a
registration that is confirmed and approved and one that is refused) and the web client's
`registration.spec.ts`.

**Not built, and known:** nobody is told when an organisation gets near a limit; a request that waits is not
forgotten until it is answered; there is no page where the one who registered sees how the request stands.

## 4. PostgreSQL for the control database

What the gateway keeps of its own (users, roles, the register of companies, sessions, the logs) is a file of
SQLite in the data directory. That is right for one machine. Where the companies already have their databases
on a PostgreSQL server, the control database can be on that server too: one thing to back up, and a gateway
whose machine can be replaced without anything being carried over.

### 4.1 One store, two back ends

- The store talks to `Database` (`se/gateway/database.hpp`): prepare, bind, step, a transaction, the version
  of the schema. There are two of them, one on SQLite and one on libpq, which the gateway already links to
  make the companies' databases.
- **The SQL is written once**, as SQLite takes it, and said to PostgreSQL by a translation of the text: `?3` is
  `$3`, `group_concat (x)` is `string_agg (x, ',')`. Nothing else differs in the statements, and where
  something did, the statement was rewritten so that both take it.
- **The schema is the same list of migrations.** For PostgreSQL `INTEGER` is `BIGINT`, `AUTOINCREMENT` is an
  identity column, and text is compared byte by byte (`COLLATE "C"`), as SQLite compares it: a user name is
  the same or another in both, whatever the locale of the server. A table without a number of its own gets a
  `rowid` that counts its rows, so that "in the order they were made" is the same question in both.
- **One writer at a time**, in both. SQLite has it by `BEGIN IMMEDIATE`. In PostgreSQL every transaction of
  the store begins by taking one advisory lock, so that two of the gateway's connections are never inside
  one at the same time and a transaction reads what it will write over. It waits five seconds for the lock,
  as SQLite does for its own. The gateway's writes are short and few; nothing is gained by letting them run
  side by side, and the rules that lean on their order (the last administrator, a link that is used once, a
  code that is used once) stay true without a second proof.
- The version of the schema is `user_version` in SQLite and a table of one row in PostgreSQL.
- A connection that the server has closed (it was restarted) is made again once, outside a transaction; a
  transaction that loses its connection fails, and the request with it.

### 4.2 Where it is

```ini
[postgres]
host = 127.0.0.1
user = gcse
password = …
control-database = gcse_control
```

- **The same server and the same role** as the companies' databases. A second server for the control
  database alone would be one more thing to keep running, with nothing that it gives.
- The name is of `a-z`, `0-9` and `_`, and is none of those that the companies' databases get (`gcse_` and
  twelve hexadecimal digits). `company adopt` does not take the control database for a company's.
- `gcse-gateway init` makes the database if the server has none of the name, and refuses one that has a
  control database in it: two gateways do not share one.
- Not with `profile = local`, which has no `[postgres]`.
- How the server is connected to has the password in it. It is in the file of the settings and nowhere else:
  what is said about the database, in answers, errors and logs, is its name and its host.

### 4.3 Moving

```sh
gcse-gateway database show
gcse-gateway database move                          # from the file to the database of the settings
gcse-gateway database move --from-postgres NAME     # from a database to the file
```

- **It is moved to where the settings say that it is**, from the other place. So the order is: stop the
  gateway, change the settings, move, start. The command that moves and the gateway that starts afterwards
  read the same settings, and cannot disagree on where the control database is.
- The command holds the gateway's own lock on the data directory. Under a gateway that runs it is refused
  (exit code 4): the gateway would go on writing to what was left.
- Everything is copied in one transaction, table by table and column by column by name, with the numbers that
  the rows had. The target gets all of it or nothing, and nothing is copied onto a control database that is
  in use.
- **What was moved from is left.** The file gets the name `control.sqlite.moved`, so that a gateway with the
  old settings finds nothing and says so, instead of starting on what is no longer true. A database on the
  server is left as it is. Both are taken away by hand when the gateway has run on the new place.
- The move is in the log (`gateway.database-moved`), in the place that was moved to.

### 4.4 As built (`feat/postgres-control-database`)

| Matter | As built |
|---|---|
| The layer | `se/gateway/database.hpp/.cpp`: `Database` with `sqlite()` and `postgres()`, `Statement`, `Transaction`, `copy_tables()`, and the two translations, which the tests call by themselves |
| Parameters | Sent as text with their types (text and 64-bit whole numbers); a result is read whole before its first row is handed out |
| The lock | `pg_advisory_xact_lock` on one number, with `lock_timeout` of five seconds |
| The command | `gcse-gateway database show | move [--from-postgres NAME]`, with `--json` |
| Checked by | The store's own tests, all of them, once more on PostgreSQL (`test-gcse-gateway-store-postgres`; those about files that earlier versions left are skipped there); the translations by themselves; a copy from each back end to the other, compared row by row and then used; `test-gcse-gateway-database` (where it is, the refusals, a gateway that is set up in a database, a move there and back with a browser that stays signed in, two gateways on one database); and the contract test through the gateway, whose second round has both the companies and the control database in PostgreSQL |

**Not built, and known:** the gateway does not run on a server other than the companies'; several gateways
on one control database (the step after this one, and not a small one: the book hosts are one gateway's);
the numbers in the design's measurements are all with the control database in SQLite.

## 5. Backup and container

### 5.1 A backup of the whole server

```sh
gcse-gateway backup --to /var/backups/gnucash-se [--with-key]
gcse-gateway restore /var/backups/gnucash-se/gcse-backup-20270105T031500Z
```

- **While the server runs.** `backup` takes nothing from the gateway but a read of the control database at
  one moment (the copy of section 4.3, into a file). Each company's books are copied as they are at one
  moment (SQLite's own backup, `pg_dump` for a database), and a supporting document is a file that never
  changes once it is written. Nobody waits for it.
- **What it makes** is a new directory, `gcse-backup-` and the moment in UTC, with:
  - `manifest.json`: the kind and the version of the format, when and by which version of the program it
    was made, the companies, and every file in the directory with its size and SHA-256;
  - `control.sqlite`: the control database, **as a file of SQLite wherever it is kept**, so a backup of a
    server on PostgreSQL is read in on one without, and the other way round;
  - `companies/ID.gcse-backup` for every company that the copy of the control database lists: the file of
    design 23, section 3.8, which can also be read in by itself (`company restore`);
  - `mail.key`, only with `--with-key`.
- The file of a company has its books as `book.sqlite` or, for a company in PostgreSQL, as `book.pgdump`
  (the custom format of `pg_dump`, without owners and privileges). **A company in PostgreSQL could not be
  backed up as a file before**; `backup.not-a-file` is gone. Such a file is read in only where there is a
  database server (`backup.needs-postgres`), into a new database with a role of its own (5.2).
- The directory is written under the name `….partial` and gets its name when all of it is there and
  synced: what has the name of a backup is a whole one. Nothing is written into a directory that is there.
- **The key of the server is left out unless it is asked for.** Secrets in the control database (the
  passwords of mail accounts, the secrets of sign-in services, second factors) are sealed with `mail.key`.
  A backup without it gives them to nobody; with it, whoever has the backup reads them. The command says
  which it made, and the operations document says to keep one copy of the key with the settings.
- **Not in it:** the settings file (it has the password of the database server), the trash, and what the
  gateway writes to standard error.
- Sessions are in the control database and come along. A session that was ended after the backup was made
  is alive again in a server that is read in from it; they grow old as they would have.

**Restoring** is for a server that has nothing: no control database where the settings say that it is
kept, no company in the data directory, and no gateway that runs (the command holds the gateway's lock).

1. The manifest is read, and **every file is measured against it before anything is put anywhere**. Only
   the names that such a backup has are accepted: nothing with a path of its own.
2. Every company's file is read as far as its own manifest, and must be the company that its name says.
3. The key is put in place, if it came along and there is none here.
4. The copy of the control database says where each company's books are to be: the directory, the name of
   the file, or the database and its role. Each file is unpacked there, with every member checked as in
   design 23; a dump is read into a database that is made for it (`pg_restore --single-transaction`), and
   never into one that is there.
5. Last, the control database is copied to where the settings say. That is what makes the server one that
   is set up.

A restore that fails **takes away what it made**, the directories, the databases and their roles, and a key
that it put there; the server is as empty as it was. (The draft said that it would leave what it made to be
looked at. All or nothing is what the move of section 4.3 does, and what can be asked of again.)

`pg_dump` and `pg_restore` are found in `PATH` (the package `postgresql-client`); they must be at least as
new as the server. The password is handed to them in `PGPASSWORD`, never as an argument, and of what they
say on failure the last line is passed on: it names the database and the role, and never the password.
Without them: `backup.tool-missing`.

### 5.2 A role for each company's database

Until now every book host connected to PostgreSQL as the gateway's own role, which reads every company's
database and the control database. From here on:

- A company that is made in PostgreSQL gets **a role of its own**, named as its database (`gcse_` and
  twelve digits). The role may log in and nothing more, owns the database, and `CONNECT` and `TEMPORARY` on
  the database are taken from `PUBLIC`: no other company's role gets in.
- The book host is given that role and nothing else. What it is started with no longer opens another
  company's books or the gateway's own database.
- **The password is stored nowhere.** It is `keyed_hash(the key of the server, "postgres-role:" + role)`,
  worked out when it is needed. The register has the name of the role (`companies.storage_role`, schema 9);
  an empty one is the old way. (The draft had a secret of its own in the control database. The key that
  there is already is kept outside the database, which is the point: a dump of the control database then
  opens no company.)
- The password is sent to the server as the verifier that the server stores (`PQencryptPasswordConn`), so
  it is in no statement that a log keeps.
- The gateway's role needs `CREATEROLE` as well as `CREATEDB`. It is made a member of each company's role,
  so that it can still measure, dump and drop the database (from PostgreSQL 16, with `INHERIT` and `SET`
  said outright).
- `[postgres] company-roles = no` keeps the old way, for a server whose role may not make roles.
- Companies that were there before keep connecting as the gateway's role.
- A database that is taken in with `company adopt` and is owned by a role of this kind is reached as that
  role, which is given this server's password for it then. `gcse-gateway database roles` gives every
  company's role the password that the key of this server makes: after the key was lost or replaced.

**Processes that cannot be read.** The gateway and every book host mark themselves as not dumpable
(`PR_SET_DUMPABLE`, first in `main`): another process of the same user can then neither attach to them nor
read their memory or their environment through `/proc`, and they leave no core file. That is the debt of
design 11, section 12. A program that is built to be watched by a sanitizer is left as it is.

**What this does not give.** All book hosts still run as the same user of the system, and the files are
that user's: a book host that somebody has taken over can read the settings file, the key and the books of
companies in SQLite. Separating them fully takes a user of the system for each company, or a sandbox
around each book host; neither is built.

### 5.3 The container

- **The image is made from the package** of design 23, section 4, not from the source tree (the draft had
  two stages that built the program). What is tried as a package is then what runs in the container, and
  the image is built in a minute. `util/se/container` builds it from the package that `util/se/package`
  made; by hand, `--build-context package=DIR`.
- Besides the package: the driver and the tools of PostgreSQL, the Swedish locale, certificates, and `tini`
  as the first process. The gateway runs as the user `gcse` (980), with the settings in `/etc/gnucash-se`
  and the data in `/var/lib/gnucash-se`, both volumes.
- `gcse-container` is what the image runs. `serve` writes the settings from the environment if there are
  none (`GCSE_PUBLIC_URL`, `GCSE_LISTEN`, `GCSE_ORGANISATION_NAME`, `GCSE_POSTGRES_*`, `GCSE_CONTROL_DATABASE`,
  `GCSE_ON_DEMAND`), sets the gateway up if it is not, and runs it; `settings` writes the settings and
  stops, for a restore; anything else is that command of `gcse-gateway`.
- **Nobody is made an administrator by the container.** That gives a link that is a secret, and what a
  container says ends up in logs.
- `se/container/compose.yaml` is an example with PostgreSQL 18 and Caddy: the companies and the control
  database on the server, a role for the gateway that is no superuser and has a password of its own, HTTPS
  in front.
- **The gateway listens on the network of the container**, which is the one place where it listens on
  anything but the machine itself: `listen = 0.0.0.0:8743` is taken only with `listen-on-network = yes`,
  which the container writes and nothing else does. It is refused with `profile = local`, and with it a
  proxy that names the user always shows a secret. The proxy's addresses are given to the container
  (`GCSE_PROXY_ADDRESSES`), since the limit on tries per address would otherwise see one caller: the proxy.
  (The first draft of the container wrote `0.0.0.0` into settings that the gateway refused, and the test
  of the container set the address itself and so never saw it. Found in the security review.)
- **It is not published anywhere.**

### 5.4 As built (`feat/backup-and-container`)

| Matter | As built |
|---|---|
| The commands | `gcse-gateway backup --to DIR [--with-key]`, `restore DIR`, `database roles`, all with `--json`; `company backup` and `company restore` also for a company in PostgreSQL |
| The code | `back_up_server()`, `restore_server()`, `dump_books()`, `load_books()` in `se/gateway/backup.cpp`; the roles in `se/gateway/companies.cpp` (`make_company_database()`, `database_login()`, `set_company_roles()`); `control_database_set_up()`; `keep_to_itself()` in `se/common/process.cpp` |
| The log | `gateway.backed-up` (how many companies, whether the key is in it) and `gateway.restored` |
| Exit codes | 4 when a gateway runs (`gateway.running`), 2 for what is asked wrong, 1 for the rest |
| The settings | `[postgres] company-roles = yes` |
| The container | `se/container/` (`Containerfile`, `entrypoint.sh`, `compose.yaml`, `example.env`, `Caddyfile`, `postgres/10-gcse-role.sh`), `util/se/container`, `util/se/container-test` |
| Checked by | `test-gcse-gateway-backup`: a server with two companies is backed up while it runs and read in elsewhere, where the same password and key open the same books and the check of the books finds nothing; fourteen backups that are not what they say are refused and leave nothing; the key comes along only when asked for; with a database server, each company's role is let into its own database and no other, the book hosts are on the server as those roles, a lost key is made up for with `database roles`, a server with databases is backed up and read in, and one company moves between two servers. The store's test of schema 9. `util/se/pg-env` asks every role but its own two for a password |

**Not built, and known:** no backup of one organisation by itself; no schedule and no thinning of old
backups (a timer and the tools that there are); a backup is not encrypted (the directory is the user's
alone, and the tools that carry it away encrypt); a company's role is not taken away from a database that
is adopted without one; the compose example is tried in CI and not on the machine that this was built on,
which has no compose.

## 6. Measured

**Two hundred companies of which twenty run** (2027-01-01, `util/se/k1-measure --resting 200:20`, optimised
build, on the server that the program is built on; book hosts on demand, each company with books of its own of
10,000 vouchers in SQLite, the control database in SQLite):

| What | Measured |
|---|---|
| The gateway from its start to its first answer, with 200 companies at rest | 1.0 s |
| The gateway's memory with 200 companies at rest | 21 MB |
| Waking a company, twenty one after the other | 2.5 s in the middle, 2.9 s at most |
| The twenty book hosts together when they run | 2,460 MB, which is 123 MB each |
| The gateway's memory with twenty running | 22 MB |
| One more when twenty is the most that may run | 2.9 s: one is stopped in good order to make room |

- **A company at rest costs its row and nothing else.** What a server needs is decided by how many companies
  are worked in at the same time, not by how many it has: about 125 MB for each company of ordinary size that
  runs, and 450 to 550 MB for one of 50,000 vouchers (design 05 section 7).
- **Waking is as slow as the reading of the books** and no slower for there being many companies; the times
  for other sizes of books are in [design 23](23-local-mode-and-packages.md), section 2.4.
- Taking over the 200 books took 2.6 s each, nearly all of it the book host reading the books once to say
  which company they are.
- Not measured: two hundred companies in PostgreSQL, the control database in PostgreSQL, many companies
  woken at the same moment, and more than one organisation (`most-running` is one limit for the whole server).
