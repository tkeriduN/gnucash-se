# Design 22 – Sign-in (step 14)

Written before the code of step 14, which is built in four branches: `feat/two-factor`, `feat/oidc-sign-in`,
`feat/proxy-sign-in` and `feat/cli-sign-in`. What has been built is under "As built" in each section, and where
that differs from the plan above it, "As built" is what holds. Builds on [design 11](11-gateway.md) (the
gateway: users, sessions, API keys, the control database) and [design 15](15-pdf-and-mail.md) (how a secret is
sealed).

## 1. What the step builds

Until now a person signs in to the gateway with a user name and a password, a program with an API key, and
`gcse` only reaches a server on the same computer. The step adds:

| Part | What |
|---|---|
| Second factor | One-time codes from an authenticator app (TOTP) with recovery codes, for accounts with a password. An organisation can require it |
| OIDC | The organisation's administrator adds a sign-in service; the sign-in page gets a button for it |
| Trusted headers | For a sign-in proxy in front of the gateway (Authelia, Authentik, oauth2-proxy): who the user is comes in a header, from addresses that are named |
| `gcse` over the network | `gcse login https://server` shows a code that is approved in the web client; the session of `gcse` is listed and ended under My account |
| The caller's address | Behind a trusted proxy the gateway knows who calls: the lock against guessing counts addresses too, and the log has them |

Not in the step: passkeys (WebAuthn), SAML, LDAP, SCIM, and roles out of the groups of a sign-in service.

**What does not change.** A session is a cookie that the gateway made; an API key is what a program has. The
second factor, the sign-in service and the proxy are three more ways to *get* a session. What a session may do
is decided as before, by the roles in the control database.

## 2. The second factor

### 2.1 What it is

- **TOTP** as in RFC 6238 with the values that every authenticator app takes without being told: HMAC-SHA-1,
  six digits, steps of 30 seconds. The secret is 20 random bytes, shown as base32 and as a QR code of the
  `otpauth://totp/…` address (issuer "GnuCash SE", or the name the server is given; account = the user name).
- **A code is taken for the step that is now and the one before and after it**, for clocks that are not quite
  right. **A code is taken once**: the step of the last code that was accepted is kept, and a code for that
  step or an earlier one is refused, so that what is read over a shoulder cannot be used again.
- **Ten recovery codes**, twelve characters each (60 bits), shown once when the factor is turned on. Each can
  be used once, in place of a code. They are kept hashed; a new set can be made, which voids the old one.
- **The secret is kept sealed** with the server's key, as the passwords of the mail accounts are (design 15,
  section 8): a copy of the control database alone does not give the codes.

### 2.2 Signing in

`POST /session` takes `code` beside `username` and `password`.

| The user has the factor | The request has `code` | Answer |
|---|---|---|
| no | no | as before |
| no | yes | as before; the code is not looked at |
| yes | no | `401 auth.second-factor-required`, when the password was right. Nothing is counted against the name |
| yes | yes, right | the session |
| yes | yes, wrong | `401 auth.second-factor-invalid`, counted and logged as a failed sign-in |

- The answer to a wrong password is the same whether or not the user has the factor: it is the password that
  is judged first, and only a right one is told that a code is needed.
- **Wrong codes are counted by a lock of their own**, of the same kind as that of wrong passwords (design 11,
  section 8): ten free tries, then waits that double. A six-digit code cannot be guessed through it. It is
  apart from the lock of the passwords because a right password clears that one, and whoever has the password
  could otherwise clear the count between guesses of the code. Only a right code clears the lock of the codes.
- The web client asks for the code on a second page of the same form and sends all three again. Nothing is
  kept on the server between the two requests.
- An API key is not asked for a code: it is what a program has, and it was made by one who was signed in.

### 2.3 Turning it on and off

All of it is for a browser session, never an API key, and each change asks for the password again.

| Operation | What |
|---|---|
| `GET /account/two-factor` | Whether it is on, since when, how many recovery codes are left, whether the organisation requires it |
| `POST /account/two-factor/setup` `{password}` | A new secret, not yet in use: base32, the `otpauth` address and the QR code as SVG. Good for ten minutes |
| `POST /account/two-factor` `{code}` | Proves that the app has the secret: turns the factor on and gives the recovery codes, once. The user's other browser sessions are ended |
| `POST /account/two-factor/recovery-codes` `{password, code}` | A new set of recovery codes |
| `POST /account/two-factor/removal` `{password, code}` | Turns it off. Refused (`403 two-factor.required`) when the organisation requires it, before the code is looked at, so that no recovery code is used up for nothing |

### 2.4 The organisation requires it

`GET`/`PUT /sign-in-settings` (the organisation's administrator, in a browser): `two_factor_required`.

- A user without the factor who signs in gets a session that reaches **only** their own account's two-factor
  operations, `GET /session`, `GET /server` and signing out, until the factor is on. Everything else answers
  `403 two-factor.enrolment-required`. The web client shows the page where it is turned on.
- The rule is asked at every request, so it holds for sessions that were there when the requirement was
  turned on.
- API keys keep working: a key is not a person at a keyboard. A user without the factor cannot make new ones,
  since that takes a session that is not limited.
- A user who signs in through a sign-in service (section 3) or a proxy (section 4) is not asked: the second
  factor is then that service's to ask for.

### 2.5 When the phone is lost

- A recovery code signs in, once each.
- **The organisation's administrator resets** a user's factor (`DELETE /users/{username}/two-factor`, in a
  browser): it is turned off, the recovery codes are void, the user's sessions are ended. It is in the log.
- **A link to choose a password does not turn the factor off.** A link would otherwise be a way around it.
  One who has lost both the password and the phone needs the reset and a link.
- The server's operator has `gcse-gateway user reset-two-factor NAME`, for the administrator who is locked out.

### 2.6 The log

`two-factor.enabled`, `two-factor.disabled`, `two-factor.reset` (by whom), `two-factor.recovery-codes` (a new
set), `two-factor.recovery-used` (how many are left), `sign-in.settings-changed`, and failed sign-ins say
whether it was the code that was wrong. No secret, code or recovery code is ever logged.

### 2.7 As built (`feat/two-factor`)

**Where it is.** `se/gateway/totp.*` (RFC 6238 on OpenSSL's HMAC, base32, the `otpauth` address, the recovery
codes), `se/gateway/two-factor.*` (judging a code, beginning and proving a setup, new recovery codes),
`se/common/qr.*` (the QR code as SVG, on the generator that the invoices use), schema 4 in
`se/gateway/store.cpp`, the operations in `front.cpp` (the user's own) and `admin.cpp` (reset, the
organisation's setting), `gcse-gateway user reset-two-factor NAME`. Eight operations in `openapi.yaml`.
In the web client: the second step of `sign-in.svelte`, `two-factor-setup.svelte` (used on My account and on
the page that a session is held at until a factor is on, `enrol-two-factor.svelte`), `two-factor-panel.svelte`,
`recovery-codes.svelte`, the column and the reset on the page of the users, and the page Sign-in under
administration.

**What differs from the sections above as they were first written.**

| Planned | Built | Why |
|---|---|---|
| Wrong codes counted by the lock of the passwords | A lock of their own (`codes`), which only a right code clears | A right password clears the lock of the passwords: signing in without a code, asking for a setup or changing the password would each have reset the count of wrong codes |
| `DELETE /account/two-factor` with a body | `POST /account/two-factor/removal` | A body with `DELETE` is not reliably passed on by proxies and clients, and the operation takes a password and a code |
| Recovery codes "kept hashed" | `keyed_hash` with the server's key over the user and the code | Sixty bits need no slow hash, and with the key a copy of the database alone cannot be searched |
| Who is asked, by how they signed in | `sessions.via` (`password` now; `oidc`, `proxy` and `device` in the next branches). A session is limited when it is `password`, the user has no factor and the organisation asks for one | The later ways of signing in need the same column |
| A limited session reaches `GET /server` and its own account | Also no stream of changes: `still_listens` ends those of a session that becomes limited | A stream that was open when the requirement was turned on would otherwise go on |
| Account name in the app = the user name | `user@host` of the server's public address, issuer "GnuCash SE" | One who has accounts on two servers can tell them apart in the app |

**In the web client.** The code is typed into one field for both kinds (six digits or a recovery code),
marked `autocomplete="one-time-code"`; spaces are taken out before it is sent. The password is held in the
form's own memory between the two steps and nowhere else. The QR code is shown as an image (a `data:` address),
so that whatever the picture holds is drawn and never run. The recovery codes can be copied as text; the page
keeps them only while they are shown. Where the organisation asks for a factor, saving the setting asks the
session again what it may do, so an administrator without a factor is taken to turning one on at once.

## 3. OIDC

### 3.1 What it is

The organisation's administrator adds a **sign-in service**: a short id that is in its addresses, a name for
the button, the issuer's address, the client id and the client secret. The sign-in page gets a button for each
service that is on. The service says who the person is; what they may do is decided here, as before.

| A service has | What |
|---|---|
| `id` | Two to 32 of `a`–`z`, `0`–`9` and `-`; in the addresses below, and never changed |
| `name` | What the button says |
| `issuer` | An `https` address, without a query. The service's description is read at `{issuer}/.well-known/openid-configuration` |
| `client_id`, `client_secret` | As the service gave them. The secret is sealed with the server's key and never given back |
| `trust_email` | Whether an address that the service says is verified finds a user here (3.4). Off unless it is turned on |
| `create_users` | Whether one that the service knows and this server does not becomes a user here, without roles. Off unless it is turned on |
| `enabled` | A service that is off has no button and signs nobody in; those who are linked to it stay linked |

At the service the administrator registers the address `{public-url}/sign-in/{id}/callback`.

### 3.2 The way through

Authorization code with PKCE (S256), `state` and `nonce`, with the gateway as a confidential client.

| Step | What |
|---|---|
| 1 | The browser opens `GET /sign-in/{id}`. The gateway reads the service's description if it has none that is fresh, makes a `state`, a `nonce` and a PKCE verifier (256 random bits each), and keeps them in its memory for ten minutes together with the checksum of a fourth random value, which it gives the browser as a cookie |
| 2 | The gateway answers `303` to the service's `authorization_endpoint` with `response_type=code`, `scope=openid email profile`, the client id, the callback address, `state`, `nonce` and the challenge |
| 3 | The service sends the browser back to `GET /sign-in/{id}/callback?code=…&state=…` |
| 4 | The gateway takes what it kept for that `state` out of its memory (so that it is used once), and goes on only if the browser has the cookie that belongs to it and the service is the same |
| 5 | It exchanges the code at the `token_endpoint` (`client_secret_basic`, or `client_secret_post` if that is all the service takes), with the verifier |
| 6 | It checks the ID token (3.3), finds the user (3.4), begins a session and answers `303` to `/` with the session's cookie |

- **These two addresses are outside `/api`**, since everything under it refuses a request that a browser says
  comes from another site, and the way back from the service is exactly that. Nothing else is outside it but
  the files of the web client. They take `GET` only, change nothing by being opened, and the second does
  nothing without a `state` that the gateway made and the cookie that goes with it.
- **The cookie of step 1** is `HttpOnly`, `SameSite=Lax` (it has to come along on the way back from another
  site, which `Strict` would not), `Secure` with `https`, and good for ten minutes. It ties what the service
  sends back to the browser that began: a link to the callback that somebody else made signs nobody in
  (login CSRF), since the browser that opens it lacks the cookie.
- **The session's cookie is as for a password** (`SameSite=Strict`). A browser stores it from the answer to a
  navigation, and the web client's own requests carry it from then on.
- **What goes wrong on the way** ends at `/#sign-in-error=CODE`, where the web client says it in words. `CODE`
  is one of a fixed few (3.6), never text from the service or from the address: nothing of what a stranger
  sends is shown on the page.
- **At most 1 000 sign-ins are on their way at once**; the oldest give way. Beginning one costs no more than
  a request for a file, once the service's description is read.

### 3.3 The ID token is checked by us

Point by point, and each has a test that refuses:

| Point | Rule |
|---|---|
| Shape | Three parts; a header and a payload that are JSON objects; at most 16 kB |
| Algorithm | `RS256` or `ES256`, by the header **and** by the kind of the key. Never `none`, never a symmetric algorithm, never another one because the header says so |
| Key | The one in the service's keys (JWKS) with the token's `kid`, of the right kind and for signing; without a `kid` only if there is exactly one key that fits. RSA keys of less than 2 048 bits are not taken |
| Signature | Verified with OpenSSL (`EVP_DigestVerify`) over the first two parts as they came |
| `iss` | Exactly the issuer that the administrator entered, which is also what the description has to say |
| `aud` | Is, or holds, the client id; with more than one audience `azp` has to be the client id |
| `exp`, `iat`, `nbf` | Not expired, not from the future, with a minute's allowance for clocks; `exp` has to be there |
| `nonce` | The one of step 1 |
| `sub` | There, and at most 255 bytes |

- The keys are kept for an hour. A `kid` that is not among them has them read again, at most once a minute
  for a service, so that a service that has changed keys works at once and a flood of made-up tokens does not
  become a flood of requests to the service.
- Only the ID token is used. The access token is not kept, and the service's `userinfo` is not asked.

### 3.4 Who it is

| In this order | The session is for |
|---|---|
| The pair of service and `sub` is linked to a user | That user |
| `trust_email` is on, the token says `email_verified: true`, and exactly one user has that address | That user, who is linked from now |
| `create_users` is on | A new user without roles: the name is made from the address or the name in the token, the display name is the token's `name`. An address that another user here has already is neither kept nor made a name of |
| Otherwise | Nobody: `no-user` |

- **A user who is shut out stays out**, and one who was invited and has not chosen a password is made active
  by a sign-in through a service that they are linked to: the service is then how they sign in.
- **Why the address is not believed unless it is turned on.** Whoever runs the service decides what it says.
  A service where anyone can register any address would otherwise sign a stranger in as the administrator.
  It is for the organisation's own service, where the addresses are the organisation's.
- **A linked user can still sign in with their password**, if they have one. A user who was made by a
  service has none until they are sent a link to choose one.
- **The second factor is the service's to ask for** (2.4): a session through a service is not limited where
  the organisation requires a factor, and is not asked for a code.
- The log has `sign-in.linked` (user, service), `sign-in.user-created` and the sign-in itself with the
  service; the subject is not logged in full, since it may be an address. A failed sign-in is logged with its
  code.
- The administrator sees which services a user is linked to and can take a link away
  (`DELETE /users/{username}/identities/{service}`), which also ends the sessions that came through it.

### 3.5 Reading from the service

- With libcurl: `https` only, TLS 1.2 or later, the certificate checked, no redirects followed, no proxy, an
  answer of at most 1 MiB, ten seconds for all of it.
- **Never from a private address** (the rule of the SMTP servers, design 15, section 9): the address that is
  connected to is the one that is checked. `[sign-in] allow-private-hosts = yes` in the configuration file
  lifts it, for a service on the organisation's own network; `ca-file` names a certificate authority of its
  own. `timeout` changes the ten seconds.
- The addresses in the description (`authorization_endpoint`, `token_endpoint`, `jwks_uri`) have to be
  `https` too; the browser is never sent anywhere else, and `issuer` in it has to be the one entered.
- The requests are made on threads of their own, two at a time with eight waiting: the network thread never
  waits for a service, and a slow service holds up nothing but sign-ins through services.

### 3.6 The operations

In the API, for the organisation's administrator; changes only from a browser session:

| Operation | What |
|---|---|
| `GET /sign-in-services` | The services, without their secrets |
| `POST /sign-in-services` | Add one. The description is read first: an issuer that cannot be read is refused (`422 sign-in-service.unreachable`) |
| `PATCH /sign-in-services/{service}` | Change the name, the issuer, the client id, the secret or the three switches. A new issuer without a new secret is refused, as for a mail account |
| `DELETE /sign-in-services/{service}` | Take it away, with its links. The sessions that came through it end |
| `DELETE /users/{username}/identities/{service}` | Take a user's link away |

`GET /server` says how one signs in: `sign_in` has `"password"` and, when there is a service that is on,
`"oidc"`; `sign_in_services` has the id and the name of each.

What `/#sign-in-error=` can say: `unavailable` (the service cannot be reached or answered wrongly), `denied`
(the service said no, or the person did), `expired` (the sign-in was begun too long ago, or in another
browser), `invalid` (the token did not pass 3.3), `no-user` (nobody here is that person), `disabled` (the user
is shut out), `busy` (too many are signing in). Why a token did not pass is in the server's log, not on the
page.

### 3.7 As built (`feat/oidc-sign-in`)

**Where it is.** `se/gateway/oidc.*` (the addresses, the challenge, the description, the keys and the check of
the ID token, on OpenSSL), `se/gateway/https.*` (the requests to the service, on libcurl with the rule about
private addresses), `se/gateway/sign-in.*` (the descriptions and keys that are kept, the sign-ins that are on
their way, the threads that ask the service), schema 5 in `se/gateway/store.cpp` (`sign_in_services`,
`identities`, `sessions.service`), the two addresses and `GET /server` in `front.cpp`, the operations in
`admin.cpp`, `[sign-in]` in `config.*`. Six operations in `openapi.yaml`. The tests have a sign-in service of
their own (`se/gateway/test/sign-in-service.py`), which gets things wrong the way it is told to.
In the web client: the buttons and the reason on `sign-in.svelte`, `sign-in-services.svelte` on the page Sign-in
under administration, the column and the unlinking on the page of the users, and how a browser was let in on
My account.

**What differs from the sections above as they were first written.**

| Planned | Built | Why |
|---|---|---|
| The operations of 3.6 | Also `GET /sign-in-services/{service}` | As for every other thing that is listed and changed |
| The description is read "if it has none that is fresh" | When an administrator adds a service or changes its issuer it is always read anew | What the administrator is told about the address has to be about the service as it is now, not as it was within the hour |
| A service that is turned off "signs nobody in" | It also ends the sessions that came through it; so does another issuer, which takes the users' links away as well | Turning a service off is how an organisation shuts out what came through it. A subject at another issuer is another person |
| A new user's name "from the address or the name in the token" | The address in lower case, if the service says it is verified, it is a valid user name here and it is free; otherwise `user-` and eight random hexadecimal digits | A name made from what a stranger chose could be made to look like somebody else's. An address that is not verified is not stored either |
| An ID token's `kid` | One that is there and is not a text is refused (`token.shape`) | It would otherwise be treated as if there were none |
| The list of a user's own sessions | Each says how it began (`via`: `password` or `oidc`) | The user sees which of their browsers were let in by the service |
| A failed sign-in "is logged with its code" | In the log of the organisation (`sign-in.failed`, about the service, with the code of 3.6), and in the server's log with the finer reason (`token.signature`, `token.nonce` and so on) and the id of the request | The finer reason is for whoever runs the server; neither holds the token, the code or the subject |

**In the web client.** A button is a link: a whole navigation to `/sign-in/{id}`, out of the program. The reason
that a sign-in ended without a session is read from the address when the program starts, taken out of it (and
out of the history) at once, and shown as one of seven fixed texts. The client secret is typed into a password
field and sent once; nothing gives it back, and an empty field keeps the one that is saved. The address to
register with the service is shown while the service is entered, to copy. Changes are made in a browser
session only, so `gcse` has no commands for the services.

## 4. Trusted headers

- In the configuration file, not in the web client: `[trusted-proxy]` with the addresses that the proxy
  calls from, the header that names the user, and optionally the headers for the name and the e-mail address.
- A request **from one of those addresses** with the header is that user's; from any other address the
  header is removed before anything looks at it.
- The gateway makes its own session at the first request, as for the other ways in, so that sessions are
  listed and ended the same way.
- The same section says which header carries the caller's address (`X-Forwarded-For`, the last hop that the
  proxy added). It is believed only from the proxy's addresses.

### 4.1 As built (`feat/proxy-sign-in`)

**Where it is.** `se/gateway/proxy-trust.*` (addresses and ranges, whether a request is the proxy's, the address
that a request first came from, what a header may say), `[trusted-proxy]` in `config.*`, the address of the
other end in `se/common/transport.*` (`Request::peer`), `Addresses` in `logins.*` (the block per address),
`Store::sign_in_by_proxy` in `store.cpp`, and in `front.cpp` the settling of whose connection it is before
anything else looks at a request. No new operations and no new tables: a session says how it began
(`via: "proxy"`), and `GET /server` has `"proxy"` in `sign_in`.

**The settings.**

| Setting | What |
|---|---|
| `addresses` | The addresses and ranges (`10.0.0.0/8`, `fd00::/8`) that the proxy calls from, and `unix` for the gateway's own socket. Required. A range that is everything (`/0`) is refused, and so is one with bits set after its prefix |
| `user-header` | The header that names the user who is signed in |
| `name-header`, `email-header` | The name and the address of a user that is made (`create-users`) |
| `create-users` | `yes`: somebody that the proxy names and that is not a user here becomes one, without roles. Off unless it is said |
| `client-address-header` | The header with the addresses that a request has come through (`X-Forwarded-For`) |
| `secret-header`, `secret-file` | A header that the proxy sends with every request, and a file that only the gateway's user reads with what it has to say: one line of 24 to 512 characters |
| `sign-out-url` | Where the browser goes when somebody signs out, to sign out of the proxy too |

**What is believed, and when.**

- A request is **the proxy's** when it comes from one of `addresses` and, if a secret is set, has it; the
  secret is compared in constant time. Nothing else makes it so. From anybody else the headers of the section
  are never read: they are not removed, they are simply nothing.
- **On the same machine the secret is required.** `127.0.0.1` says nothing about which program is calling: on a
  machine that several people or services use, any of them could say who it is. A configuration with
  `user-header` and an address of the machine itself, or `unix`, but no secret is refused when the gateway
  starts. From another machine the address is the proxy's alone if the network is, and the secret is the
  administrator's choice.
- A header is taken as it is, trimmed: valid UTF-8, no control characters, at most 64 characters for a user
  name, 200 for a name and 254 for an address. One that is not is as if it were not there. The user name is
  compared in lower case, as everywhere else.
- The headers that may be named are ordinary ones: not `Authorization`, `Cookie`, `Host` and the like, and none
  that begins with `X-GCSE-`. No header is named twice.

**The session.**

- It begins when the browser asks who it is (`GET /session`), which the web client does first of all: the
  answer has the session's cookie. Any other request without a session is answered `401` as before, so
  nothing is made by a request that changes something.
- **It lasts only while the proxy says the same.** A session that began through the proxy is checked at every
  request: if the request is not the proxy's, or names nobody, or names somebody else, the session is ended
  and its streams with it. The cookie alone lets nobody in. When the proxy names another user at
  `GET /session`, the new session is that user's.
- An API key (`Authorization`) goes before the header, and signing in with a password works as before. An
  organisation that wants neither closes them at the proxy.
- A user that is not here is refused with `403 auth.proxy-no-user`, one that is shut out with
  `403 auth.proxy-disabled`; the web client says so instead of showing a sign-in form that would lead nowhere.
  It is a line in the server's log (`"event":"sign-in","way":"proxy"` with the code and the id of the
  request), not an entry in the organisation's log: the page is asked for again and again.
- A user that the proxy names for the first time while invited becomes active. What the proxy says about the
  name and the address of a user **that is already here is not taken**: they are the organisation's to change.
- A user that is made gets the name that the proxy used, if it is a valid user name and free; no roles, and an
  entry in the log (`sign-in.user-created` with `"proxy": true`).
- Signing out ends the session here and sends the browser to `sign-out-url`. Without one the web client has
  no *Sign out* for such a session, since the next page would sign in again.

**The address of the caller.**

- From the proxy with `client-address-header`: the header is read **from the right**, past the addresses that
  are the proxy's own, and the first that is not is the caller's. What stands to the left of it is whatever the
  caller wrote and is never used. An entry that cannot be read ends it: the caller is then unknown, not
  guessed.
- Not from the proxy, from another machine: the other end of the connection. From this machine: unknown.
- The address is in the server's log (`client`), in the organisation's log with what is done, and with each
  session.
- **The block per address:** thirty failed attempts to sign in from one address within a quarter of an hour, and
  the next are refused with `429` until the oldest is that old, whatever name they try. An IPv6 address counts
  as its `/64`. It is counted when an attempt fails, so a few more than thirty that arrive at once can be
  tried. At most 20 000 addresses are kept; when that many are blocked or counted, new ones are not, and the
  block per user name still holds.

**What differs from the section as it was first written.**

| Planned | Built | Why |
|---|---|---|
| The header "is removed before anything looks at it" | It is never read unless the request is the proxy's | Nothing downstream sees it either way: the book hosts get the headers that the gateway makes, not the caller's |
| The addresses decide | Also a secret, required when the proxy is on the same machine | See above. The server that this is built on is such a machine |
| "The gateway makes its own session at the first request" | At `GET /session` | A session is not begun by a request that changes something, or by a picture |
| Nothing about what ends it | The session ends when the proxy stops naming the user | Otherwise somebody signed out at the proxy would stay in here for thirty days |
| Nothing about new users | `create-users`, off by default | As for the sign-in services (3.4) |

**Not built.** The gateway still listens on this machine only (`127.0.0.1` or a socket), so a proxy on another
machine reaches it through something that forwards; the addresses and ranges are for that, and for the
container of step 16. Roles from the proxy's groups are not read. The standard `Forwarded` header is not
read, only the `X-Forwarded-For` form.

## 5. `gcse` over the network

- `gcse` learns HTTPS (it speaks to a Unix socket and to 127.0.0.1 today), with the system's certificates.
- `gcse login https://server`: the device flow in the shape of RFC 8628, with the gateway as the only party.
  `gcse` asks for a code pair; it shows the short code and the address; the user opens the address in the web
  client, signed in as usual, sees what is asking and approves; `gcse` polls and gets a session token.
- The token is kept in `~/.config/gnucash-se/` with mode 0600, per server. `gcse logout` ends the session on
  the server and removes it.
- The session of `gcse` is a session like a browser's in the control database, marked as a device: it is
  listed under My account and can be ended there. It is sent as `Authorization: Bearer`, never as a cookie,
  so it needs no CSRF token and cannot be used by a web page.
- The short code is eight characters from an alphabet without look-alikes, good for ten minutes, and tries
  to guess it are counted by the lock.

### 5.1 As built (`feat/cli-sign-in`)

**Where it is.** The requests and the sessions of programs in `se/gateway/store.*` (schema 6, the table
`device_requests`), four operations in `se/gateway/front.cpp`, `login`, `logout`, TLS and the file of sessions
in `se/cli/gcse.cpp`, the page `/device` of the web client (`se/web/src/routes/(desk)/device`), and the tests
`test-gcse-gateway-device` (the flow, each refusal, `gcse` itself, TLS), `test-gcse-gateway-store` and
`tests/e2e/device.spec.ts`.

**The way through.**

| Step | Who | What |
|---|---|---|
| 1 | The program, nobody yet | `POST /device-codes` with what it calls itself. It gets a long code that is its own, a short code for its user, the address `…/device` of the web client, ten minutes and "ask every five seconds" |
| 2 | The program | Shows the short code and the address, and asks `POST /device-codes/token` with the long code: `pending` |
| 3 | The user, signed in at a browser | Opens the address, types the short code, and is shown what asks: the name the program gave, where it asked from if that is known, and when. `GET /device-codes/{code}` |
| 4 | The user | Yes or no: `POST /device-codes/{code}/approval` |
| 5 | The program | Asks again and gets the token, once (`gcsd_` and 64 hexadecimal digits), or `403 device.denied` |
| 6 | The program | Sends the token as `Authorization: Bearer`. `DELETE /session` ends it |

**What a program's session is.** A row among the sessions with `via = 'device'`, and nothing else is new about
how it is kept: the token is stored as its hash, it is of the password that its user had when they said yes,
and it ends when the user is shut out. What differs from a browser's:

| | A browser's session | A program's |
|---|---|---|
| How it is sent | A cookie | `Authorization: Bearer`. As a cookie it is no session, and a cookie's value is no token: each is looked up only as what it was made as |
| What a change needs | The server's own origin and the session's CSRF value | Nothing: no page of another site can send it |
| How long it lasts | Twelve hours without use, thirty days at most | Thirty days without use, ninety at most. A program on a server is used now and then, and a token that never ended would be a key by another name |
| What it reaches | Everything that its user does | What a key for everything reaches: not the password, the keys, the second factor, the sign-in settings, links to choose a password, the list of sessions, taking a company away, or letting another program in |
| The organisation asks for a second factor | It is limited until one is turned on | It goes on, as a key does. It was let in by a session that was not limited |
| Where it is listed | My account | My account, by the name the program gave, with "let in with a code" |

**Each point of security, and the test that refuses.**

| Point | How |
|---|---|
| The short code is guessed | Eight letters out of twenty (2.6 × 10¹⁰), ten minutes, at most 200 waiting at once. Looking at a code and answering it are counted together by user: ten wrong ones shut the user out as wrong passwords do. Only one who is signed in can try at all |
| The long code is guessed | 256 bits. It is stored as its hash |
| A code is used twice | A request that is settled is deleted when the program asks next, whatever the answer was; the short code is none as soon as it is answered |
| A code is too old | Ten minutes, for looking, answering and fetching alike. A yes that was not fetched in time is no session |
| A page of another site says yes with the user's cookie | The approval is a change from a browser: the origin and the CSRF value are asked for |
| Somebody who has a key, or a program's token, lets another program in | Refused: only a session at a browser says yes. A limited session says nothing either (2.4) |
| The user is tricked into typing the attacker's code | The page shows the name that the program gave and where it asked from, and says that a yes lets it do what the user can do. The address carries no code (no `verification_uri_complete`): a link that somebody sends cannot have the code filled in, so the user has typed something that they read off a program of their own. This is the weakness of every device flow and is not closed by more than that |
| The name of the program is made to look like something else | 1 to 64 printable ASCII characters, checked by the server; `gcse` replaces what is not |
| A program floods the table | Five waiting requests from one address (when the address is known, section 4), 200 in all; `429 device.too-many` |
| A program asks all the time | Five seconds between questions while it waits; `429 device.slow-down` |
| The password is changed between the yes and the fetching | The yes is of the password that was: `403 device.denied` |
| The token is read on the way | `gcse` takes `https://` to anything that is not this machine, and `http://` only to 127.0.0.1 and localhost. TLS 1.2 or later, the certificate checked against the system's authorities or `--ca-file` for the name that was asked for; there is no flag that turns the check off |
| The token is read on the disk | `$XDG_CONFIG_HOME/gnucash-se/gcse-sessions.json` (or `~/.config`), mode 0600 in a directory of mode 0700, written beside and renamed. A file that somebody else owns, that others can read or write, or that is a link, is not used, and `gcse` says so |
| The token is in a log | The long code and the token are in no log. The short code is in the address of the two requests that the page `/device` makes (`/api/v1/device-codes/CODE`), and so in the access log of the gateway and of a proxy in front. It opens nothing by itself: approving takes a session, and the code is spent within ten minutes |

**What differs from the section as it was first written.**

| Planned | Built | Why |
|---|---|---|
| "with the system's certificates" | Also `--ca-file` and `GCSE_CA_FILE`, remembered with the session | A server with an authority of its own (a company's, or a test's) is reached without changing the machine |
| TLS "through libcurl" (section 7) | Boost.Asio's TLS stream over OpenSSL | `gcse` speaks HTTP with Beast already, also for the stream of events; a second HTTP client for one scheme would be two of everything |
| "tries to guess it are counted by the lock" | Counted by the user who types, in a lock of its own | The lock of section 2 counts by the user name that is typed at sign-in; here the one who types is known |
| Nothing about what the session reaches | As a key for everything | A program is not a person at a keyboard: what the gateway keeps for a browser alone is kept from it too |
| Nothing about the server's address | `gcse login` names it, and it is then the server of every command that names none | One server is the usual case; `--server` still chooses |

**`gcse` without TLS.** Where OpenSSL is not found when `gcse` is built, it is built without `https://`, and
says so when it is asked for. The workflows inherited from GnuCash build it that way; the fork's own
(`se-ci.yml`) and the packages require OpenSSL.

**Not built.** Passkeys for `gcse`; a browser that is opened by `gcse` itself; scopes (a program that may only
read); a list of waiting requests for the user to choose from (the code is typed, which is the point).

## 6. The control database

One migration for each branch, in the order they are built: schema 4 with the second factor, schema 5 with the
sign-in services, schema 6 with the codes of `gcse`. (First written as one migration for the whole step; a
migration that is added to while branches are tested would leave the databases of the earlier branches' tests
at a version that means two things.) The tables of a branch are listed under its "As built".

### 6.1 After the security review of the step

What the review of steps 12 to 17 found about signing in, and what was done (gateway and tests on
`chore/operations-documentation`; each belongs to the branch that built the part):

| Found | What it is now | Why |
|---|---|---|
| A key, or a program let in with a code, could make a new administrator, choose its password with the link in the answer, and sign in as it in a browser: and so reach what is kept for a browser (password links, resetting a factor, how people sign in) | **An administrator is made by a person who is signed in in a browser, or on the server** (`POST /users` with `administrator`, `PATCH /users/{user}` with `administrator: true`; 403 `auth.forbidden` otherwise). A key still adds users without the rank | It was so for keys since step 6; programs let in with a code inherited it. The rule that a program does not get what is a browser's was not whole without this |
| A session that goes on after a password change is a password session, whatever the one before it came through | Left so, and said here: the user has just shown the password, and could sign in with it anyway | Turning a service off does not take a password away from one who has one |
| Sessions of programs (`gcse login`) and API keys that were made from a session through a service or the proxy stay when the service is turned off | Left so, and said here. **Shutting a person out is done by shutting the user out** (`disabled`), which ends everything of theirs at once; turning a service off ends the browser sessions that came through it | A key is the user's until it is revoked, however the user was signed in when it was made; the same holds for a program that they let in |
| The short code of `gcse login` is in the access log | Said in 5.1 (the table above said otherwise) | It gives nothing without a session |
| Gaps in what counts as a private address (192.0.0.0/24, 198.18.0.0/15, 2002::/16, 64:ff9b:1::/48) | Added (`mail::private_address`, which the sign-in services use too) | |
| With `[sign-in] allow-private-hosts = yes`, an organisation's administrator can learn whether an inner https host answers, by naming it as a service | Said in the operations document: **the setting does not go with open registration**, where anybody is the administrator of an organisation | The setting is for a server whose administrators are trusted with its network |
| A name out of an ID token could be cut in the middle of a character | Cut at a character; a name that is no text is not used | The proxy's name was checked already |
| `/sign-in/{id}?organisation=…` sends the browser to the address that the organisation's service names | Left so: it is what OIDC is. With open registration it is a redirect from the server's address to any https address | An in-between page that names the organisation would be the remedy; not built |
| `addresses = unix` without a secret is taken | Left so: the gateway listens on no Unix socket (`listen.invalid`), and one that did would be reached by its own user alone | |
| A text with a byte of zero was cut at it in PostgreSQL and kept whole in SQLite | No text of a request holds one (400) | What is checked is what is kept |

## 7. New dependency

**OpenSSL** (Apache-2.0), `libcrypto`: HMAC-SHA-1 for the codes (libsodium has no SHA-1), RSA and ECDSA for
the ID tokens, and `libssl` for TLS in `gcse` (5.1). It is already on every machine that the gateway is built
on, since libcurl is built with it.

## 8. Checked

One refusing test for each point of security, as in step 6:

- the examples of RFC 6238; a code for the step before and after; a code used twice; a code for another secret
- the lock counts wrong codes; a right password without a code is not counted
- a limited session reaches nothing but its own enrolment
- an API key is not asked for a code and cannot change the factor
- a link to choose a password leaves the factor on
- (OIDC) a wrong signature, another issuer, another audience, an expired token, a used code, a wrong nonce,
  `alg: none`, an HMAC "signature" made with the public key
- (proxy) the header from another address is not believed
- (`gcse`) a code that is guessed, used twice or too old; a yes from a key, from another program, from a
  page of another site and from a limited session; a token as a cookie and a cookie as a token; another
  password between the yes and the fetching; a certificate by an unknown authority and one for another name;
  a file of sessions that others can read (the table in 5.1)
