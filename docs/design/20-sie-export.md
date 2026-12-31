# Design 20 – SIE export (step 12)

Status: the writer is built (branch `feat/sie-writer`); the export from a company's books is planned here and
built in the branch after it. What has been built is under "As built" in each section, and where that differs
from the plan above it, "As built" is what holds. Builds on [design 14](14-sie-import.md) (the reader, and
what an import keeps), [design 04](04-fiscal-years.md) and [design 08](08-book-host-and-api.md).

## 1. What the step builds

A company's books leave the program as a SIE file: to an accountant or an auditor, to the program that makes
the annual report, or to another bookkeeping program for good. The format is in
[the requirements](../swedish-requirements.md), section C1.

- A file is of **type 1** (balances of the year), **2** (balances per period), **3** (balances per object) or
  **4E** (everything, with the vouchers), for one fiscal year. The year before comes along to be held against,
  as chapter 6 of the specification asks.
- **Every mandatory record** of the type is written, in codepage 437, with a checksum.
- The file is fetched in the web client, beside the import, and with `gcse sie export`.

Not in the step: SIE 5, type 4I (vouchers alone, for another program to number), budgets, quantities (which
are not kept here), and `#RTRANS`/`#BTRANS` (a posted voucher is never changed here; a correction is a voucher
of its own, and is written as one).

The program "writes SIE types 1–4 according to edition 4C". It is not said to be approved, and the logotype is
not used: both are for the members of the SIE association (specification 3.2). Point 2.2 forbids calling a
file SIE when only some of the mandatory records are written; all of them are.

## 2. The writer

`sie::write (File)` in `se/core/sie.*` turns the same `File` that the reader fills in into bytes. It knows
nothing of the engine or of a company. Where the reader takes what real files do, the writer does only what
the specification says:

| Point | What is written |
|---|---|
| Character set | Codepage 437 (`#FORMAT PC8`), the only one the edition knows. Lines end in CR LF |
| 5.7 | A name or a text always stands within quotation marks; a number, a date or a code does when it has to (it is empty, or has a space, a mark or a brace in it). A mark inside a field has a backslash before it. A control character becomes a space |
| 5.9, 5.10 | Amounts with a point and two decimals, a minus sign before and never a plus sign; dates as `YYYYMMDD` |
| 5.12 | The flag, what the file is, the chart of accounts, the balances, the vouchers |
| 5.17 | A balance of zero is left out |
| Chapter 6 | What the type may not hold is left out, so that one `File` can be written as each type (table below) |
| Chapter 10 | `#KSUMMA` after the flag and last, with the CRC-32 of the labels and the fields as they are read: without the marks around them, the backslash before a mark, and the braces |
| Chapter 12 | The fields have their places: an empty one before one that is filled in is written as `""`, and those that are last are left out |

| Record | 1 | 2 | 3 | 4E |
|---|---|---|---|---|
| `#FLAGGA`, `#KSUMMA`, `#PROGRAM`, `#FORMAT`, `#GEN`, `#SIETYP`, `#FNAMN`, `#RAR` | ● | ● | ● | ● |
| `#FTYP`, `#ORGNR`, `#ADRESS`, `#KPTYP`, `#VALUTA` (when there is something to say) | ● | ● | ● | ● |
| `#KONTO`, `#KTYP`, `#SRU` | ● | ● | ● | ● |
| `#IB`, `#UB`, `#RES` | ● | ● | ● | ● |
| `#OMFATTN`, `#PSALDO` for the account | – | ● | ● | ● |
| `#DIM`, `#UNDERDIM`, `#OBJEKT`, `#OIB`, `#OUB`, `#PSALDO` for an object | – | – | ● | ● |
| `#VER`, `#TRANS` | – | – | – | ● |

**Characters that the code page lacks.** Codepage 437 has the Swedish letters and those of western Europe,
and little else. What programs put in place of the keys of the keyboard is written as the key: typographic
quotation marks and apostrophes, dashes, the ellipsis and spaces of other widths; the euro sign becomes `EUR`.
Any other character is written as `?`, and the writer says how many there were (`Written::replaced`), so that
whoever fetches the file is told that it does not say everything the books do.

**A backslash last in a text** would be read as one before the mark that ends the field: the specification
has a way to write a mark, and none to write a backslash. A space is written after it, which a reader takes
away.

**What the writer does not check.** That the rows of a voucher come to zero, that the vouchers of a series are
in order of their numbers, and that balances and vouchers agree, is for whoever fills in the `File`
(section 3).

### As built (`feat/sie-writer`)

- `Written write (const File&)`, with `Written {bytes, replaced}`. The `File` got what the reader did not
  keep before: `company_type` (`#FTYP`), `address` (`#ADRESS`), and the balances per object
  (`object_opening`, `object_closing`, `object_periods`). The reader fills them in too, so that a file can be
  read and written again; an import still reads none of them in, and still says so.
- Tests (`se/core/test/test-gcse-sie.cpp`, the suite `SieWriter`): a file with one of everything is written,
  read back and is the same, and written again is the same bytes; each type holds what it may and no more;
  the order of the records; a checksum that was worked out apart from the program; texts with marks,
  backslashes, braces, control characters and characters that the code page lacks; the places of the fields;
  amounts and what is zero.
- `GCSE_SIE_FILES` names a directory of files from other programs, which are not passed on with the project.
  Each one that the reader takes is written and read again, and what it holds has to be the same.

## 3. What a file is made of

The command layer fills in a `File` from the books of one fiscal year (`Company::sie_export`).

| In the file | From the books |
|---|---|
| `#PROGRAM`, `#GEN` | The program and its version; the day and who asked for the file |
| `#FNAMN`, `#ORGNR`, `#FTYP` | The company's settings; the legal form as `AB` or `E` |
| `#ADRESS` | The address of the invoice settings, when it is filled in |
| `#RAR` | The year asked for as 0, and the one before as −1 when the books have it |
| `#KPTYP`, `#VALUTA` | `EUBAS97` for a BAS chart (the specification reads every later BAS as that); the currency of the books |
| `#KONTO`, `#KTYP`, `#SRU` | Every account with a number that is not a heading, with the name of the last day of the year; the type from the account's kind; the reporting code, two records for a pair |
| `#IB`, `#UB`, `#RES` | The trial balance of each of the two years |
| `#PSALDO` | The change per month and account |
| `#DIM`, `#UNDERDIM`, `#OBJEKT` | The dimensions of the company, and the objects that the lines of the two years name |
| `#OIB`, `#OUB`, `#PSALDO` per object | Worked out from the lines that name an object |
| `#VER`, `#TRANS` | The posted vouchers of the year, per series in order of their numbers, with the day they were entered. One that was voided is written without rows, so that the numbers of the file are unbroken |

- **Preliminary vouchers** have no number, and are left out unless they are asked for. Balances and vouchers
  always agree: the balances are of the same vouchers that the file holds.
- **The transfer of the year's result** is a voucher like any other in the file, and the balances have it.
- **Hidden accounts** are written when they have a balance or a line in either year.
- The reply says what the file holds before it is fetched: the years, the number of accounts and vouchers,
  how many characters were replaced, and remarks (accounts without a type, vouchers that are preliminary and
  left out).

## 4. API, `gcse` and the web client

- `GET /companies/{company}/sie/export?type=4&year=2026` answers with JSON that says what the file would
  hold, or with the file itself when that is what is asked for (`Accept`), named after the company and the
  year. Whoever may read the reports may fetch the file: it holds nothing that they do not show.
- `gcse sie export --type 4 --year 2026 --output FILE`.
- The web client: a section on the SIE page, with the type, the year and what the file will hold.

## 5. Checks

- A file of type 4 from a company is imported into an empty company, and the two have the same trial balance
  and the same vouchers.
- The SIE group's test service (sietest.sie.se) is tried with the files of the made-up example company.
