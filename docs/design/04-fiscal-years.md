# Design 04 – fiscal years

Status: **built 2026-11-26** on the branch `feat/fiscal-years`. Builds on designs 01–03.

> **2026-11-27:** The GTK interface described here has been removed (step 0 in the [roadmap](../roadmap.md));
> the engine applies unchanged. The sections on the interface and on test runs describe what existed up to
> and including `50fe4e5fa7` and are the model for the web client.
>
> **The storage is changed in [design 06](06-engine-for-server.md):** the paths `se/a/b` below are now flat
> keys `se-a:b`, and with SQL the processing history is in tables of its own.

## 1. What the law requires and what the feature does

| Requirement | Source (see `../swedish-requirements.md`, section A6) | Feature in SE |
|---|---|---|
| The fiscal year is twelve months; the calendar year or a non-calendar ("broken") year | bokföringslagen (BFL, the Swedish Bookkeeping Act) ch. 3 § 1 | A list of fiscal years per book. New years are twelve months and follow directly on the preceding one |
| Shortened or extended fiscal year, at most 18 months, when the obligation to keep accounts begins or the fiscal year is changed | BFL ch. 3 § 3 | The first year can be given freely, and the last day of the latest year can be moved. Longer than 18 months is refused |
| Voucher series may start again each fiscal year | BFNAR 5.10 (BFNAR: general advice from the Swedish Accounting Standards Board, BFN) | Series that are numbered per fiscal year use the year's key as the period |
| The current bookkeeping is closed for each fiscal year | BFL ch. 6 | "Close the fiscal year" posts everything up to and including the last day of the year and marks the year as closed. The closing entries themselves are made with GnuCash's "Close Book" or by hand, before the closing |

Annual report, annual accounts and simplified annual accounts (BFL ch. 6) are not included.

## 2. The fiscal years

Each year has a first day, a last day and a **key**. The key is also the period in the voucher series that
are numbered per fiscal year (`A 2026`). The key is set when the year is set up and never changes:

- the calendar year in which the fiscal year begins (`2026`), or
- the first day of the year (`2026-07-01`) if the book already has a year that begins in the same calendar
  year, which happens after a shortened year.

These are the same keys that design 01 worked out from the start day, so books that were locked before
design 04 continue in their periods.

The years follow one another without gaps. They come about in three ways:

1. **By themselves at locking.** When something is posted, the book gets the years in which what is posted
   lies. If the book has no years, they start from the start day in the settings (default 1 January);
   otherwise twelve-month years are added after the latest year (or before the earliest).
2. **In advance**, when the first year is not twelve months. A newly started company gives, for example,
   2024-11-15 to 2025-12-31.
3. **By moving the last day of the latest year**: a shortened or extended year when the fiscal year is
   changed. The last day cannot be moved to before the lock date, and a closed year cannot be changed.

`gnc_se_book_get_fiscal_year(book, date)` always answers: with one of the book's years, or with the year the
book would get. The plan for a locking (`gnc_se_plan_lock()`) uses the same calculation that the locking
then saves, so the preview agrees with the outcome.

Once the book has got fiscal years, the start day is no longer a setting
(`gnc_se_book_set_fiscal_year_start()` refuses). The year is then changed through item 3.

## 3. Closing a fiscal year

`gnc_se_close_fiscal_year(book, date, signature)`:

1. refuses if the year has not ended, if an earlier year is open (the years are closed in order) or if the
   signature is missing;
2. posts up to and including the last day of the year with `gnc_se_lock_through()`, if that has not already
   been done;
3. marks the year as closed, with time and signature;
4. writes an event in the processing history.

A closed year cannot be changed. What is posted in it is corrected like everything else that is posted, with
a correction voucher in an open period.

## 4. Storage

```
se/fiscal-years/<key>/start          first day
se/fiscal-years/<key>/end            last day
se/fiscal-years/<key>/closed-at      when the year was closed
se/fiscal-years/<key>/closed-by      signature
se/fiscal-year-start                 start day (MM-DD), a pattern as long as the book has no years
```

Changes to the years (set up, last day moved, closed) are in the processing history as events of the kind
`fiscal-year`. `gnc_se_verify()` reports a posted transaction that is numbered in another year than the one
its date lies in, which reveals whether the dates of the years have been changed outside SE.

A book that was locked before design 04 gets its years the first time something is changed (locking, a year
is given, a year is closed): from the earliest posted transaction to the lock date, with the same keys that
it already uses.

## 5. Interface

- **Voucher series and fiscal years…**: the list of the book's years, and the button "Set or change a
  fiscal year…" with first and last day. The start day (day and month) can only be changed as long as the
  book has no years.
- **Close the fiscal year…**: proposes the earliest open year, shows what is numbered and requires a
  signature.
- The processing history lists the years.

## 6. Known limitations

- Closing entries (transfer of the result for the year) are not created by SE. They are made with the
  inherited "Close Book" or by hand, and must have been made before the year is closed.
- No check that the annual accounts are finished in time (BFL ch. 6 § 7: six months).
- A year cannot be split or merged afterwards, and a closed year cannot be opened again.
- No check of *why* a year is shortened or extended; the law only allows it in certain situations.
- Opening balances and year-change routines (an opening balance for a new year) are handled as in GnuCash,
  that is not specially at all: the accounts run on.
