# Design 03 – processing history

Status: **built 2026-11-26** on the branch `feat/history`. Builds on designs 01 and 02.

> **2026-11-27:** The GTK interface described here has been removed (step 0 in the [roadmap](../roadmap.md));
> the engine applies unchanged. The sections on the interface and on test runs describe what existed up to
> and including `50fe4e5fa7` and are the model for the web client.
>
> **The storage is changed in [design 06](06-engine-for-server.md):** the paths `se/a/b` below are now flat
> keys `se-a:b`, and with SQL the processing history is in tables of its own.

The system documentation (BFNAR 9.2; BFNAR is general advice from the Swedish Accounting Standards Board,
BFN) is **not** included: Isak struck it 2026-11-26, since the program is to be rebuilt heavily (server mode)
and the documentation would then be done twice. It remains as an unmet requirement in `../roadmap.md`.

## 1. What the law requires and what the feature does

| Requirement | Source (see `../swedish-requirements.md`, section A3) | Feature in SE |
|---|---|---|
| Processing history so that each bookkeeping entry can be followed | bokföringslagen (BFL, the Swedish Bookkeeping Act) ch. 5 § 11 | Each posted transaction carries voucher number, time of registration and time of posting, and corrections refer both ways (design 01, 02). `gnc_se_history_text()` sets them out |
| The history shall show the bookkeeping entries that have been added to the system, and the date of registration | BFNAR 9.16 | The same listing: voucher, date, entered, posted, description, correction |
| The history shall describe changes in the system that affect how the bookkeeping entries are processed, and when they were introduced. Examples: new program versions, a changed VAT rate for automatic account coding, new accounts | BFNAR 9.16 with commentary | The event log in the book (section 2) |

## 2. The event log

The log is in the book and goes with it. Each event has a number, a time, a kind, a signature (where one has
been asked for) and a text.

| Kind | Event | Signature |
|---|---|---|
| `start` | The history begins: program version and the number of accounts and tax tables at that moment | – |
| `lock` | A period was posted: date, and per series and period which numbers were handed out and the beginning of the last voucher's checksum | yes |
| `correction` | A correction voucher was created: for which voucher, date, reason | yes |
| `settings` | The first day of the fiscal year, the postponement or the default series was changed, or a series was added | – |
| `fiscal-year` | A fiscal year was set up, had its last day moved or was closed (design 04) | at closing |
| `account` | An account was added, removed, or got a new number, name, type or parent account | – |
| `tax-table` | A tax table was added, removed or changed (name, account, rate) | – |
| `program` | The book was opened for writing with a different program version than the last time | – |
| `check` | The check of the voucher series found discrepancies (or no longer finds any) | – |

The history begins the first time something is to be logged, that is when the book starts being kept in SE.
The chart of accounts and the tax tables are then saved as the starting point without being logged account
by account.

**Accounts and tax tables** are compared with the state that the history last knew of, which is saved in the
book per account and table. The comparison is made
- directly when the engine reports a change (`qof_event_register_handler()`), and
- for the whole book when it is opened, before each locking and when the history is shown
  (`gnc_se_history_sync()`).

The second path catches changes that were made while events were switched off (e.g. when a whole chart of
accounts is read in) or in another program. Such changes get the time when they were discovered, not when
they were made.

**The signature** is asked for every time in the interface (the dialogs "Post through" and correction) and
is passed as a parameter to the engine. Events that follow from ordinary editing (accounts, tax tables,
settings) have no signature.

## 3. Storage and protection

```
se/history/next                      next event number
se/history/head                      checksum of the latest event
se/history/events/<n>/time|type|signature|text|hash
se/history/account/<guid>/state|text      last known state per account
se/history/tax-table/<guid>/state|text    last known state per tax table
se/history/program                   program version last used
se/history/last-check                checksum of the discrepancies last logged
```

The events are chained like the voucher series:
`h(n) = SHA-256(h(n−1) ‖ number ‖ time ‖ kind ‖ signature ‖ text)`, with `h(0)` derived from the book's GUID.
`gnc_se_verify()` reports an event that is missing or has been changed. Each locking writes the beginning of
the series' latest checksum into its event, so the history and the series bind each other.

As for the series, the chain protects against mistakes and against changes outside SE, not against someone
who rewrites the file and recalculates the chain.

## 4. Presentation

Actions → Bookkeeping → Processing history… shows the history as text and can save it as a file:
the events in order, and after that, per series and period, each posted transaction with voucher number,
bookkeeping date, time of registration, time of posting, description and reference to a correction.

## 5. Known limitations

- **There is no system documentation** (see the top).
- A tax table that is built up in several steps in the interface can give several events one after another,
  one per intermediate state.
- The event texts are written in the language the program is running in when they are created.
- Changes that are discovered afterwards (section 2) have the time of the discovery.
- The log grows with the book. An event is five small values; thousands of events are no problem, but there
  is no archiving of old events.
- The history is shown as text. There is no search or filtering.
