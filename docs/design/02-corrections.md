# Design 02 – correction voucher

Status: **built 2026-11-26** on the branch `feat/correction`. Builds on design 01 (locks and numbering).

> **2026-11-27:** The GTK interface described here has been removed (step 0 in the [roadmap](../roadmap.md));
> the engine applies unchanged. The sections on the interface and on test runs describe what existed up to
> and including `50fe4e5fa7` and are the model for the web client.
>
> **The storage is changed in [design 06](06-engine-for-server.md):** the paths `se/a/b` below are now flat
> keys `se-a:b`, and with SQL the processing history is in tables of its own.

## 1. What the law requires and what the feature does

| Requirement | Source (see `../swedish-requirements.md`, section A2) | Feature in SE |
|---|---|---|
| A posted entry is corrected by a separate correction entry, not by being changed | BFNAR 2.17 (BFNAR: general advice from the Swedish Accounting Standards Board, BFN) | A locked transaction cannot be changed (design 01). It is corrected with `gnc_se_correct()` |
| The correction entry is a new bookkeeping entry with a voucher of its own | BFNAR 2.18 | The correction is a transaction of its own that gets its own voucher number when it is posted |
| It shall be stated when the correction was made and by whom | bokföringslagen (BFL, the Swedish Bookkeeping Act) ch. 5 §§ 5 and 9 | The correction carries time of registration, signature (required) and reason |
| When the corrected entry is examined, it shall be possible to see without difficulty that it has been corrected | BFL ch. 5 § 5, the commentary to BFNAR 2.18 | The original points to the correction, and when the correction is posted its voucher number is written into the original's notes |
| The original information shall be clearly evident; a replaced voucher remains accounting information | BFNAR 5.15–5.16 | The original remains unchanged |
| The correction is posted in the period in which the error was discovered | the commentary to BFNAR 2.18 | The correction's date must be in an open period |

## 2. How a correction is made

1. The user stands on a posted transaction in the register and chooses Transaction → Add Reversing
   Transaction. For a posted transaction SE's dialog opens (for an unposted one the command works as in
   GnuCash).
2. The dialog asks for the correction's date (default today), **signature** (required, asked for every time)
   and reason, and whether a copy of the original is to be created as well.
3. SE creates the **correction entry**: an unposted transaction with the original's lines and reversed
   amounts, the description "Correction of A 12: …" and the same series as the original. With the copy, an
   unposted transaction with the original's lines and amounts is created as well, which the user changes to
   what should have been posted.
4. Both are unposted and can be changed or removed until they are posted with "Post through". They then get
   their voucher numbers (the correction the lower one), and the original's notes get the line
   "Corrected by A 15, dated …, signed …".

An original can have one correction at a time. If an unposted correction is removed, the original no longer
counts as corrected. A posted correction that is itself wrong is corrected in the same way as any other
posted transaction.

## 3. Storage

New keys under `se/`, all on transactions:

| Key | On | Content |
|---|---|---|
| `se/corrects` | the correction | GUID of the transaction that is corrected |
| `se/signature` | the correction | who made the correction |
| `se/reason` | the correction | the reason (may be empty) |
| `se/replaces` | the copy | GUID of the transaction that the copy replaces |
| `se/corrected-by` | the original | GUID of the correction |

The original also gets the inherited key `reversed-by`, which the register uses to jump to the reversing
transaction. The time of registration is the transaction's ordinary `date_entered`.

Protection:
- On a locked original, `se/corrected-by`, `reversed-by` and the notes are free fields (they are part neither
  of the checksum nor of what the guard compares), so the linking passes the guard without an exception.
- When the correction or the copy is posted, `se/corrects`, `se/signature`, `se/reason` and `se/replaces` are
  part of what the guard protects and of the checksum. They are hashed only when they exist, so transactions
  without them have the same checksum as in design 01 (the reference hash in the test is unchanged).
- The check (`gnc_se_verify()`) reports a posted correction whose original is missing or is not posted.

`xaccTransReverse()` is not used: it clones the original's KVP, where the lock keys are, and such a copy
is stopped by the guard. The correction is instead built from `xaccTransCloneNoKvp()`.

## 4. The signature

The signature is a parameter to `gnc_se_correct()` and is stored as text. The interface asks for it every
time and does not save it between the times (Isak's decision 2026-11-26). When the program gets users and
sign-in, it is the interface or the server that fills in the parameter; the engine and the book format do
not need to change.

## 5. Known limitations

- The correction always takes back the whole original. A partial correction is made by changing the copy to
  what is right, or by the user posting the difference themselves.
- The original's notes are a free field and can be changed by the user. The real reference is in
  `se/corrected-by` and `se/corrects`.
- The description "Correction of …" and the line in the notes are written in the language the program is
  running in when they are created.
- The correction and the copy are in the same lot as the original's lines (customer and supplier ledgers), in
  the same way as GnuCash's own reversing transaction.
