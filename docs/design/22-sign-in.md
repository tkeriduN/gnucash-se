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

- The organisation's administrator adds a **sign-in service**: a name for the button, the issuer's address,
  the client id and the client secret (sealed). The gateway reads the service's own description
  (`/.well-known/openid-configuration`) and keys (JWKS), and keeps them for a while.
- **Authorization code with PKCE, `state` and `nonce`.** The browser is sent to the service and comes back to
  `GET /sign-in/{service}/callback`; the gateway exchanges the code for an ID token over HTTPS.
- **The ID token is checked by us, point by point**: the signature against the service's keys (RS256, ES256;
  never `none`, never a symmetric algorithm), the issuer, the audience, the times, the nonce.
- **Who it is.** The pair of issuer and `sub` is linked to a user. The first time, a user is found by an
  e-mail address that the service says is verified, and only if the administrator has said for that service
  that its addresses are to be believed. A service can be set to make new users at their first sign-in; they
  have no roles until somebody gives them some.
- Addresses of the service are fetched with libcurl, HTTPS only, and never from a private address unless the
  configuration allows it (the same rule as for SMTP servers, design 15).

## 4. Trusted headers

- In the configuration file, not in the web client: `[trusted-proxy]` with the addresses that the proxy
  calls from, the header that names the user, and optionally the headers for the name and the e-mail address.
- A request **from one of those addresses** with the header is that user's; from any other address the
  header is removed before anything looks at it.
- The gateway makes its own session at the first request, as for the other ways in, so that sessions are
  listed and ended the same way.
- The same section says which header carries the caller's address (`X-Forwarded-For`, the last hop that the
  proxy added). It is believed only from the proxy's addresses.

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

## 6. The control database (schema 4)

One migration for the whole step, added to in each branch before anything is released; the tables of a branch
are listed under its "As built".

## 7. New dependency

**OpenSSL** (Apache-2.0), `libcrypto`: HMAC-SHA-1 for the codes (libsodium has no SHA-1), RSA and ECDSA for
the ID tokens, and through libcurl TLS for `gcse`. It is already on every machine that the gateway is built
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
- (`gcse`) a code that is guessed, used twice or too old
