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
and an account that reaches books somewhere that asks for it has to have it.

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

*(Branch `feat/quotas-and-registration`; written out when the branch begins.)*

- Quotas for each organisation, set by the owner, with defaults in the settings: companies, users (home
  users and guests that said yes), storage (books and supporting documents, as the book hosts say), mail in
  an hour. At the limit the thing that would pass it is refused with 403 `quota.…`, and nothing else is.
- `GET /organisation/usage` for the administrator, and with the owner's list.
- Registration: `[registration] mode = closed | approval | open`. A form with organisation, name, user
  name and e-mail address; a link to the address confirms it; with `approval` the owner then says yes. The
  one who registers becomes administrator of a new organisation. Limits by address (design 22, section 4)
  and in all.

## 4. PostgreSQL for the control database

*(Branch `feat/postgres-control-database`; written out when the branch begins.)*

- The store gets a thin layer with two back ends, SQLite and libpq, and the same tests run against both.
- `gcse-gateway database move --to postgres://…` copies a control database from SQLite while the gateway is
  stopped.

## 5. Backup and container

*(Branch `feat/backup-and-container`; written out when the branch begins.)*

- `gcse-gateway backup` and `restore` for the whole server or one company, while the server runs.
- A role of its own for each company's PostgreSQL database, and processes that cannot read each other
  (the debt in design 11).
- A container image with everything in it, and an example with PostgreSQL and Caddy. Built in CI, not
  published.

## 6. Measured

*(Two hundred companies of which twenty run: written when it has been measured.)*
