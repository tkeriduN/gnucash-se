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

### As built (`feat/sie-export`)

**Where it is.** `Company::sie_export` in `se/core/gcse-core.cpp` fills in a `sie::File` from the books and hands
it to the writer of section 2; `SieExportQuery`, `SieExport` and `SieRemark` in `gcse-core.hpp`. Two operations
in `se/server/app.cpp` and `openapi.yaml` (183 in all), `gcse sie export`, and in the web client the page
`routes/c/[company]/sie/export` with `src/lib/sie/export.ts`.

**What differs from sections 3 and 4 as they were first written.**

| Planned | Built | Why |
|---|---|---|
| One address that answers with JSON or with the file, by `Accept` | `GET …/sie/export` says what the file would hold, `GET …/sie/export/file` is the file, with the same parameters | The web client fetches the file with a link, and a browser that follows a link sends an `Accept` of its own |
| `?type=4&year=2026` | `year` (the key of a fiscal year, or a day in one), `type` (`1` to `4`, `4` if it is not said) and `preliminary` | A day says which year as well as its key does, for a year that is not a calendar year |
| `gcse sie export --type 4 --year 2026 --output FILE` | `gcse sie export YEAR [--type N] [--preliminary] [--output FILE]`; without `--output` it says what the file would hold and writes nothing | The year is what the command is about, as for `gcse vat` and `gcse sru` |
| A section on the SIE page | A page of its own, *SIE export*, beside *SIE import* in the menu | The import page is long, and the two are not done on the same occasion |
| Remarks: accounts without a type, preliminary vouchers left out | `sie-export.year-open` (the year is not closed: the file shows the books as they are now) and `sie-export.opening-not-zero` (the opening balances do not come to zero: the result of the year before has not been moved to equity). The number of preliminary vouchers is a number of its own in the reply | Every account here has a kind, so none is without a type. The two that are said are what a reader of the file would otherwise find out as a difference |
| Preliminary vouchers "are left out unless they are asked for" | When they are asked for they are in the file **without numbers**, after the posted ones | They have none here until they are posted, and a number made up for the file would be taken for one of the series |

**The file is named** after the company, the year and the type: `Testbolaget AB 2025 SIE4.se`, with what is
not a letter, a digit or a space taken out of the company's name. It is sent as `application/octet-stream`
with a `Content-Disposition` that says the name, like the other files of the program.

**Who may.** Whoever may read the reports (`reports.read`): all four roles. The file holds what the journal,
the ledger and the two reports show, and nothing of the invoices, the supporting documents or the history.

**Checked** (section 5): `SieTest` in `se/core/test/test-gcse-core.cpp`, in every storage: a year is written as
each of the four types and holds what it should; a file of type 4 is read into an empty company with the
import of design 14 and gives the same trial balance, the same vouchers with the same series and numbers,
and a clean check of the books; preliminary and voided vouchers; what is refused (a year that is not there,
a type that is none) and what is remarked on. `HttpTest.TheBooksAsASieFile`, the contract test, `gcse` and a
test in a browser, which fetches a file of type 4 and one of type 1 and looks into them.

## 5. Checks

- A file of type 4 from a company is imported into an empty company, and the two have the same trial balance
  and the same vouchers.
- The SIE group's test service (sietest.sie.se) is tried with the files of the made-up example company.

### As built (`feat/sie-export`)

**The test service** (tried 2026-12-31 with files of the made-up company of `util/se/example-sie`, moved in and
written out again: 300 vouchers in three series, objects in two dimensions):

- The file of type 4 and the file of type 1, **with their checksum records taken out**, pass everything that the
  service looks at: the file extension, `#FLAGGA` first, CR/LF, codepage 437, the syntax, the mandatory
  records, and that every voucher balances. Its one remark is that the file has no year to compare with
  (`#RAR -1`), which the made-up company does not have.
- **With the checksum records, as the program writes the files, the service answers "internal server error"**
  and tests nothing; for a file of type 1 as well as of type 4, and whatever the checksum is. The records are
  where other programs put them (after `#FLAGGA` and last), and the sums are the same as a calculation made
  apart from the program gives (a few lines of Python with zlib's CRC-32 over the labels and fields). Whether
  the service fails in the same way on the checksums of other programs is not known: only our own files were
  sent to it.
- The files are still written with the checksum. The specification describes it, the programs that are most
  used write it, and the older files of other programs that have one are found right by our reader, which
  works it out the same way (design 14).

**Measured** (2027-01-01, `util/se/sie-measure`, optimised build, through the gateway, on the server that the
program is built on; the made-up company of `util/se/example-sie` moved in and its year written out again):

| Books | Storage | Saying what a file of type 4 would hold | Giving the file | The file | Types 1 and 2 |
|---|---|---|---|---|---|
| 5,000 vouchers | SQLite | 0.12 s | 0.11 s | 0.7 MB | 0.05 s |
| 5,000 vouchers | PostgreSQL | 0.10 s | 0.12 s | 0.7 MB | 0.05 s |
| 50,000 vouchers | SQLite | 1.1 s | 1.2 s | 7.0 MB | 0.5 s |
| 50,000 vouchers | PostgreSQL | 1.0 s | 1.1 s | 7.0 MB | 0.5 to 0.6 s |

- The book host's memory is the same after the export as before it (66 MB and 314 MB).
- The file is made twice when the page is used as it is meant: once to say what it would hold, once to give
  it. Nothing is kept in between, so what is given is what the books hold then.
- **The engine's thread is held for as long as a file takes: a second for the largest books, which is twice
  what a report may take** (500 ms, design 05 section 7); with 10,000 vouchers it is about a fifth of a
  second. Others who work in the company wait that long. It was left so: an export is made a few times a
  year.
- The import that came before, for comparison: 5 s and 56 s in SQLite, 22 s and 203 s in PostgreSQL, as in
  design 14.

**Not done:** types 2 and 3 were not sent to the service (they differ from type 4 in which records they hold,
which the tests of section 2 check); a file with a year to compare with was not sent.
