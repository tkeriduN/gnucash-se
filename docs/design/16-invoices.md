# Design 16 – invoices (step 11)

Status: plan approved 2026-12-23 (step 11 in [the roadmap](../roadmap.md)); built branch by branch. What has
been built is under "As built" in each section, and where that differs from the plan above it, "As built" is
what holds. Builds on [design 07](07-command-layer.md), [design 12](12-supporting-documents.md) (documents, and
the tables beside the books), [design 13](13-vat.md) (the boxes of the VAT return) and
[design 15](15-pdf-and-mail.md) (PDF and e-mail).

## 1. What the step builds

Customers, suppliers and articles; customer invoices from draft to paid; supplier invoices from the inbox to
paid; what is owed in both directions on any day; reminders and interest; tax reductions for work in homes
(ROT and RUT); and the cash method for the smallest companies.

Isak's decisions 2026-12-23: all of it in one go; the cash method last; a register of articles, reminders with
interest, a QR code for payment, and ROT and RUT are part of it.

Not in the step: e-invoices (Peppol), payment files and matching against the bank (step 18), quotes, orders,
recurring invoices, stock, approval by several people, import of a customer register, the periodic statement
(periodisk sammanställning) as a file, reminders sent by themselves, debt collection, self-billing, margin
schemes, and the tax reduction for green technology. Exchange rates are typed in.

## 2. Our own invoices, not the engine's

The engine has invoices (`gncInvoice`, `gncOwner`, `gncTaxTable`), and they are not used:

- Neither they nor their customers are in the processing history or in any hash, and a posted one can be
  changed.
- Paying one invoice with a credit note makes an extra transaction, which would take a voucher number.
- An invoice in euro is posted in euro, while everything here adds the values of the lines up as kronor.
- Reverse charge, rounding to whole kronor and VAT stated in kronor on an invoice in another currency are not
  there.

An invoice here is a record beside the books, and what it does to the books is an ordinary voucher. The price
is that GnuCash itself sees the vouchers and not the invoices, which is enough for an audit of the books.

## 3. Business records

`libgnucash/se/gnc-se-records.hpp`; table `se_records`, with a fallback in KVP for XML, as for the documents.
A record has an id, a kind, a number, the record it belongs to, the voucher it goes with, and a body that the
engine does not read. The command layer writes JSON there, always with the fields in the same order.

| | Open | Sealed |
|---|---|---|
| Changed, removed | yes | no |
| In the processing history | if there is something to say: customers, suppliers and articles, but not drafts | always, with the SHA-256 of all of it |
| Number | may have one | the next one of its kind, taken in the same database transaction |
| Voucher | none | one that says so (`se-record`), or one that it only refers to |

- **What is sealed never changes.** What happens to an invoice afterwards is records of its own: a payment, a
  delivery, a reminder, its file. What is still owed is worked out from them.
- **Withdrawing.** A sealed record without a number, whose voucher is not posted, can be taken back together
  with the voucher: a payment that was entered by mistake a minute ago. The history keeps that it was there.
  Once the voucher is posted, a correcting voucher and a record about it are what is left.
- **The mark on the voucher** is protected once the voucher is posted, and is hashed only when it is there, so
  that no voucher in an older book gets another hash. While the voucher is preliminary the command layer refuses
  to change, delete or correct it by itself (`voucher.of-invoice`).
- **The check** (`gnc_se_verify()`) finds a record that was changed or is gone (`record-changed`), a number that
  is missing (`record-gap`) and a record and a voucher that do not both say that they go together
  (`record-voucher-broken`).

| Kind | What | Sealed | Number | Voucher |
|---|---|---|---|---|
| `customer`, `supplier`, `article` | The registers | no | yes, or the user's own | – |
| `logo` | The file of a logotype | no | – | – |
| `seller` | What the company said of itself on an invoice | yes | – | – |
| `invoice` | A customer invoice or credit note; open while it is a draft | when issued | yes | yes, except with the cash method |
| `supplier-invoice` | Likewise, from a supplier | when entered in the books | yes | yes, likewise |
| `settlement` | A payment, or something else that makes what is owed less or more | yes | – | mostly |
| `delivery`, `reminder` | That an invoice was sent, or asked for again | yes | – | – |
| `invoice-file` | Which document is the PDF of an invoice | yes | – | – |
| `claim` | A request to Skatteverket for ROT or RUT | yes | – | – |
| `cash-closing` | What was unpaid at the end of a year, with the cash method | yes | – | yes |

## 4. Numbers

An invoice needs "a unique serial number based on one or more series" (ML ch. 17 § 24). The number is a
running number that never starts again, written the way a format says:

| Variable | Is | Example |
|---|---|---|
| `{nr}`, `{nr:4}` | the running number, filled up with zeros to that length | 7, 0007 |
| `{år}`, `{år2}` | the year of the invoice date | 2027, 27 |
| `{månad}`, `{dag}`, `{vecka}`, `{kvartal}` | likewise; two digits, and one for the quarter | 03, 09, 10, 1 |
| `{datum}` | the date | 2027-03-09 |
| `{räkenskapsår}` | the fiscal year as its series are named | 2027 |
| `{typ}` | F for an invoice, K for a credit note | F |
| `{kund}` | the number of the customer or the supplier | 1001 |

Each has an English name too (`year`, `yy`, `month`, `day`, `week`, `quarter`, `date`, `fiscal-year`, `type`,
`party`). Exactly one `{nr}` is needed. Registers use the variables that do not need a date or a party. The
running number can be chosen once, before the first one is taken, by a company that goes on from another
program. Credit notes are in the same series as invoices.

## 5. What an invoice comes to

Whole öre, never floating point. Quantities and prices have at most four decimals, discounts two and exchange
rates six.

1. A line is quantity × price, less the discount in percent, rounded to öre.
2. The lines are added up per VAT code. VAT is worked out on that sum and rounded to öre, not line by line and
   not to whole kronor.
3. With prices that include VAT (private customers only: an invoice to a company has to state the price
   without) VAT is the part of the sum that it is.
4. The total can be rounded to whole kronor. The difference is outside the VAT and goes to account 3740.
5. In another currency each sum is translated on its own with the rate of the invoice, and what is owed is the
   sum of them.

**A credit note** is what the invoice comes to with everything that has been credited so far, less what it came
to before. Credited in parts, the parts therefore are exactly the invoice, whatever is rounded in between.

### VAT codes

`se/data/invoicing/bas-2026.json`: what is on the invoice, which accounts, and what else is asked for.

| Code | Rate | Sales | VAT | The invoice says |
|---|---|---|---|---|
| `25`, `12`, `6` | 25, 12, 6 % | 3001, 3002, 3003 | 2611, 2621, 2631 | |
| `exempt` | – | 3004 | – | why it is exempt; the text can be changed |
| `construction` | – | 3231 | – | "Omvänd betalningsskyldighet" and the VAT number of the buyer |
| `eu-goods`, `eu-services` | – | 3108, 3308 | – | likewise |
| `export-goods`, `export-services` | – | 3105, 3305 | – | that it is an export, or that the service is supplied abroad |

The code of a line follows from how the customer is taxed and what the article is, and can be changed. The
account can too; its box in the VAT return comes from the account, as for everything else that is posted.
Which account is used for what can be changed per company in the settings of the invoices.

### What an invoice says

ML (2023:200) ch. 17 § 24 (date, number, VAT numbers, names and addresses, quantity and kind, day of delivery if
it is another, amounts per rate, unit prices without VAT, rates, VAT, and the reference when no VAT is
charged), § 22 (a credit note refers to its invoice), § 29 (VAT in kronor when the invoice is in another currency),
and for a limited company its name, seat and organisation number (Aktiebolagslagen ch. 28 § 5, read
2026-12-23). "Godkänd för F-skatt" is not asked for by the law as far as could be found; a payer may rely on it
when it stands in a document about the work (SFL ch. 10 § 12), and Skatteverket lists it for ROT and RUT. It is a
setting. An invoice that lacks something it has to have is not issued; the answer says what.

## 6. The life of a customer invoice

**Draft** → **issued** → paid, credited or lost. Issuing, in one command:

1. what the customer and the company are called and where they are is written into the invoice;
2. the number is taken and the record sealed;
3. the voucher is made, dated as the invoice, in the series chosen for invoices. It is preliminary until the
   period is posted, like any other;
4. the PDF is made after that, by the thread that makes PDFs, and is kept as a supporting document of the voucher.
   If that is interrupted it is made again from what was sealed. An invoice without its file is not sent.

An invoice that another program has issued can be brought in: its number, dates and amounts, and no voucher,
since what is owed is in the opening balances. From then on it is paid like the others.

## 7. What is owed

A settlement has a date, and says how much of which invoices it settles, in the currency of the invoice and in
kronor as they stood in the books.

| Kind | Voucher |
|---|---|
| `payment` | Bank against 1510 or 2440. Differences: öre 3740, exchange rates 3960 and 7960, bank charges 6570, interest 8313, fees 3990; too much paid is kept as an advance on the account |
| `linked` | None of its own: the payment is in the books already |
| `offset` | None: a credit note against an invoice of the same customer and currency |
| `loss` | 6351 and the VAT against 1510 |
| `house-work` | What Skatteverket pays, against 1513; what it refuses goes over to the customer on 1510 |

The list of what is owed on a day is worked out from the invoices and the settlements up to then, by age, and is
held against the balance of the accounts. If they differ, for example since somebody posted directly on 1510,
the difference is shown.

## 8. Registers and settings

As built in `feat/parties-and-articles`.

- **What is kept and what is told.** A `...Content` (customer, article, settings) is what somebody wrote: it is
  the body of the record, of the request and of the response alike. The response adds what the server says of
  it (`id`, `etag`, `in_use`, `remarks`). Each type names its fields once (`invoice-fields.hpp`), and the
  storage, the API and the files of rules are all read and written from that list (`json-fields.hpp`). A change
  sends all of it (`PUT` with `If-Match`), so that nothing is left out by mistake.
- **Numbers of a register** are written by the format of the settings and are the highest one that is written
  that way, plus one. They may also be typed, and are unique in their register. The invoices take theirs from
  the engine, which leaves no gaps.
- **Formats** have text and variables in braces: `{nr}` or `{nr:4}` (once, always), and for invoices also
  `{år}`, `{år2}`, `{månad}`, `{dag}`, `{vecka}`, `{kvartal}`, `{datum}`, `{räkenskapsår}`, `{typ}` and `{kund}`
  (or `{year}`, `{yy}`, `{month}`, `{day}`, `{week}`, `{quarter}`, `{date}`, `{fiscal-year}`, `{type}`, `{party}`).
  The number never begins again, whatever the format says.
- **Refused or remarked on.** What cannot be right is refused: a bankgiro number, an IBAN or a BIC with the
  wrong check digits. What is unusual is a remark: an organisation number or a plusgiro number whose check digit
  is wrong, a customer in the EU without a VAT number. No source was found that says that every plusgiro number
  has a check digit, which is why it is only remarked on.
- **Rules** (`se/data/invoicing/`) say which accounts and VAT codes go with a chart of accounts. An account is
  found by its number unless the settings name another. An account that the settings, a supplier or an article
  names cannot be deleted (`account.in-invoicing`).
- **The logotype** is a file among the documents that no list shows, at most 1 MB and 4000 pixels a side, PNG or
  JPEG. Only what the settings name can be fetched there.
- **Permissions**: `invoices.read` (everyone), `invoices.write` (not a reader), `invoices.issue` (administrators
  and accountants). What is on every invoice, first of all where it is paid to, is changed by an administrator
  (`company.write`).
- **The code** is in files of its own. `Company::invoicing()` gives the class `Invoicing`; it reaches the books
  through a narrow interface (`books.hpp`) that `Company` implements, so that `gcse-core.cpp` does not grow with
  the invoices. The routes are in `invoicing-routes.cpp`.
- The command line has `customer`, `supplier`, `article` and `invoicing`, with the fields of the API as
  `FIELD=VALUE`.

## 9. Customer invoices

As built in `feat/customer-invoices`.

- **A draft can be anything that can be read.** Saving refuses only what makes no sense (an amount that is no
  number, a customer that is not there). What the draft lacks to be issued is told with it, as `hindrances`
  with a code and a field, and issuing refuses with the first of them. The same reckoning answers
  `calculateInvoice`, so that a form shows what the server would do and reckons nothing itself.
- **The version of a draft covers all that is told of it**, with the amounts, the names and the terms. If the
  customer, the settings or the rate have changed since somebody looked, issuing answers 412.
- **Issuing** is one command: the record is sealed with its number, the voucher is entered with its mark, and
  the seller's details are kept once for all the invoices that say the same. The number is taken inside the
  command, so that one that fails leaves no gap.
- **What is kept of an issued invoice** is the request with all that was left empty filled in, the buyer, a
  reference to the seller, and the amounts. Nothing is worked out again when it is shown.
- **The voucher** belongs to the invoice (`Voucher.of`). It is preliminary until its period is posted, as all
  others, but cannot be changed, deleted or corrected by itself (`voucher.of-invoice`): the invoice says what
  it says.
- **A credit note** is an invoice with `credit`, and its amounts are positive. Each line names the line it
  credits and gives a quantity or an amount; price, discount, VAT, account and rate are those of the invoice.
  Its sums are what the invoice comes to with all that is credited, less what was credited before. Several
  credit notes therefore come to exactly the invoice, with its roundings.
- **Another currency.** The sums are reckoned in the currency of the invoice, then in kronor by the rate for each
  VAT code; the receivable is the sum of those, so that the voucher always balances.
- **Invoices from another program** are entered with their number, total and what is left to pay. They are in the
  opening balances and are not posted. One that nothing has been done with can be taken away again.
- **The list is a register in memory**, one row an invoice, drafts first and then the newest. It is kept up to
  date from what the engine says has changed. With `GCSE_CHECK_REGISTERS` every change is compared with a
  register made anew.
- **Remarks**, which stop nothing: VAT that is unusual for the customer, an address in an unusual country, no
  address on a simplified invoice (up to 4 000 kronor), and that the company has not said where it is paid.

## 10. The PDF

As built in `feat/invoice-pdf`.

- **It is made once.** Issuing makes the PDF before it answers, on the thread for PDFs, and enters it with a command
  of its own: the file among the documents, the document on the voucher, and a sealed record (`invoice-file`) that
  ties it to the invoice. The invoice is issued before that, and stays issued if the PDF fails or there is no
  room for it now: then it is made when it is first asked for. It is dated when the invoice was issued, so that
  the same invoice gives the same file. If two are made at once the first is kept.
- **It is kept with the invoice.** Its document cannot be deleted, taken off the voucher or struck out
  (`document.of-invoice`). An invoice without a voucher has the file and no document, so that it does not turn up
  in the inbox. A company without a directory for documents gets the PDF made every time.
- **A draft** is shown as it would be, with the word across the page and no number, and nothing of it is kept.
- **A page of its own**, in the language of the invoice: who it is from and what it is at the top, the facts to the
  left and the address to the right, the lines, what it comes to by VAT rate, what has to be said about the
  VAT, and how to pay. At the foot of each page are the address, how to reach the company, its numbers, its
  seat, and that it is approved for F-tax. The number of a private person is left out. Abroad the IBAN is given
  and not the bankgiro number.
- **The logotype** goes to Typst as a file beside the data. If it is one that Typst cannot read the name of the
  company stands in its place, and the log says so.
- **The QR code** follows UsingQR (`uqr` 1): the payee, the reference, the days, the
  amount, and the bankgiro number, or else plusgiro, or else IBAN. It is beside the amount and has error
  correction M or better. It is made by a library that is copied into the tree, and tested by reading the
  picture back. That a bank reads it has to be tried with the app of a bank.
- **Response::then** in the book host is what makes this possible: after the work on a thread for files or PDFs, a
  last step on the engine thread, before the answer is given.

## 11. Payments and what is owed

As built in `feat/invoice-payments`.

- **A payment is worked out before it is entered.** `calculatePayment` answers with the parts, the differences and
  the voucher that would be made, and `createPayment` does the same reckoning, so that a form shows what the server
  would do.
- **What came in decides.** One invoice without an amount of its own gets what was paid. A difference under one
  krona goes to 3740 and the invoice is settled; a larger one leaves the invoice open. Too much paid leaves it with
  a negative amount, which can be paid back or offset against another invoice.
- **Another currency.** The part of the invoice is given in its currency and what came in in kronor. The receivable
  goes down in the kronor that it stood in, in proportion, and the last part takes what is left, so that nothing
  stays behind on the account. The difference is a gain (3960) or a loss (7960).
- **A payment that is in the books already** is linked, and no voucher is made. Its voucher has to have moved the
  receivable by as much as the parts say, together with what it has been linked to before. Such a voucher cannot then be corrected or deleted by itself
  (`voucher.linked`): the link is taken away first. The voucher of a payment entered here belongs to it in the same
  way (`voucher.of-payment`).
- **A credit note settles its invoice when it is issued**, as far as something is owed on it. What is left over can be
  offset or paid back.
- **A loss** takes back the VAT of the invoice in proportion to what is lost, by rate, against the accounts for
  outgoing VAT; the rest is 6351. Of an invoice from another program the VAT is not known, which is remarked on. **Not verified in a source:** whether the taxable amount in box 05 of the VAT return is to go down
  too. Here only the VAT goes down.
- **Taking a payment back.** If its voucher is preliminary, or it has none, the payment is withdrawn and says so.
  If it is posted, a correction is entered and a settlement of the kind `undone` puts back what was owed.
- **What is owed on a day** (`getReceivables`) is worked out from the settlements up to that day, by age from the due
  date: not due, 1–30, 31–60, 61–90 and over 90 days. An invoice that is dated later counts with what was paid in advance. The sum is held against the balance of the accounts for
  receivables, and a difference is shown and not explained away. It is a PDF as the other reports.
- **Sales to the EU** (`getEuSales`) adds up issued invoices and credit notes by VAT number, goods and services
  apart, for the recapitulative statement. The file itself is not made.
- **A random run of invoices, credit notes, payments in several currencies, losses and undone payments** is compared
  with the balance of the receivables in the tests.

## 12. The web client

As built in `feat/web-invoices`. The menu has a group "Sales": invoices, payments, customers, articles and accounts
receivable. What the invoices say of the company is a page under the settings.

- **The form shows what the server would do.** While an invoice or a payment is written, `calculateInvoice` or
  `calculatePayment` is asked after a short pause. The sums, the VAT, the remarks and what is still missing come from
  there, and nothing is reckoned in the browser.
- **A draft can be saved however little it says.** "Issue" saves it first and shows what stands in the way at each
  field. Leaving with something that is not saved asks first.
- **The keyboard is enough.** Enter goes to the same field of the next line, and from the last line to a new one;
  Ctrl+Enter saves. A customer who is not in the register is entered in a dialog without leaving the invoice.
- **An issued invoice is shown as it was issued**, with what has been settled, its credit notes and its voucher. A
  credit note starts with all that is left to credit, line by line.
- **A voucher that belongs to an invoice or a payment** says so and leads there. It has no buttons for changing,
  deleting or correcting.
- **Accounts receivable** shows ages and open items, compared with the ledger. When they differ the page says by how
  much and why that can be.

## 13. Invoices from suppliers

As built in `feat/supplier-invoices`. In the API it is a `SupplierInvoice`; in the C++ code a `Bill`.

- **There are no drafts.** The paper is a voucher the day it arrives, so the invoice is entered in one go, sealed,
  with a preliminary voucher. `calculateSupplierInvoice` tells beforehand how it would be posted and what is missing.
- **It gets a number of its own here** (`serial`) beside the number of the supplier. The number is one more than the
  highest that is kept. The same number from the same supplier is remarked on, and so is an OCR number whose check
  digit is wrong; neither stops anything, since both happen on real invoices.
- **What stands on the invoice is what is entered:** its total with VAT. A line without an amount gets what is left of
  the total, so that the common invoice is an account and a sum. Less than one krona that is left over goes to 3740.
  The VAT of a line is worked out from its rate, and can be entered lower when not all of it may be deducted.
- **Reverse charge.** Purchases in construction and from abroad give outgoing and incoming VAT at once. When the
  account of the line has no box of its own in the VAT return, the purchase is also entered on an account that has
  one and taken off again on a contra account (`bought-contra`, optional, since BAS 2026 has
  none). Without the contra account it is remarked that the box will lack the purchase (`no-vat-box`).
- **Imported goods from outside the EU have no code of their own.** Their VAT is reported on what the customs decided and
  not on the invoice, so it is posted by hand. The invoice is entered without VAT.
- **The day in the books** is the date of the invoice, or the first day that is not posted when that is later.
- **Changing one** takes the old one back and enters a new one with the same `serial` and the same documents, in one
  command, as long as its voucher is preliminary and nothing has been paid. The new one has a new id. **Taking one
  away** withdraws it; when its voucher is posted a correction is entered instead, and a settlement of the kind
  `void` says that nothing is owed.
- **The documents** belong to the voucher, as for all others. In the inbox a paper becomes a voucher or an invoice
  from a supplier, with the paper beside the form.
- **The form starts as the last invoice** of the supplier, with its account and VAT. Enter goes to the next field and
  does not enter the invoice: it is in the books at once, so that takes the button or Ctrl+Enter.
- **To pay** lists what is open by due date, with where it is paid and the reference. What has been paid in the bank is
  ticked and entered: one payment and one voucher an invoice, each with an idempotency key of its own, so that a
  try that was cut off can be made again. An invoice in another currency, or paid in part, goes through the
  dialog, which asks for what left the bank.
- **Accounts payable** (`getPayables`) is the counterpart of accounts receivable, compared with 2440.

## 14. Sending, reminders and interest

As built in `feat/send-invoices`.

**Sending**

- **What is mailed is the file that is kept.** The gateway asks for `/invoices/ID/pdf` or `/reminders/ID/pdf` as the
  user, as it does for a report, and nothing that the browser says of the file is believed.
- **The gateway notes that it was sent.** When the mail server has taken the message, it calls
  `addInvoiceDelivery` with the addresses and the message id. The same message id is one delivery. If the note fails, the message has
  still been sent: the user is told that it was, and the gateway's log says that it was not noted.
- **Anybody who may issue can say that it was sent** by post or in another way. An invoice that another program
  issued was sent by that; only its reminders are sent from here.
- **The address is not in the history.** A delivery is a record of its own (`delivery`), sealed in the history by its
  checksum; the text there says that the invoice was sent, not to whom.
- **The message is in the language of the invoice**, and goes to the address that the customer has now. Both can be
  changed before it is sent.
- A draft is mailed like any other PDF, and is not marked as sent.

**Late payment interest**

- By law (räntelagen 1975:635 §§ 3–6) interest runs from the due date when that was set in advance, at the reference
  rate and 8 percentage points. The settings say if it is that, a rate that was agreed on, or none.
- **An invoice keeps the terms it was issued with.** They are printed on it, and its reminders go by them whatever the
  settings say later. An older invoice, without terms, goes by the law.
- The reference rate is decided for half a year at a time (§ 9). Those that are known are in
  `se/data/reference-rates.json`; a company adds the next one in its settings, and does not have to wait for a new
  version of the program. When one is missing the latest one is used, and that is remarked on.
- **The interest is worked out in periods** with the same rate and the same amount unpaid, from the day after the due
  date up to the day of the reminder, on a year of 365 days. What has been paid of it already is
  taken off.

**Reminders**

- A reminder is a record sealed like an invoice: what was open, the interest by period, the fee, the fees of earlier
  reminders that are not paid, the compensation for late payment, and what it comes to. **Nothing is posted** until
  the customer pays: then interest goes to 8313 and fees and compensation to 3990, none with VAT.
- **The fee** is at most 60 kronor (lag 1981:739 §§ 2 and 4) and has to have been agreed on when the debt arose. It is
  therefore off to begin with, and stands on the invoice when it is on. It is suggested on the first reminder only;
  another one is possible and remarked on, since the law allows only what was reasonably called for.
- **The compensation for late payment** (förseningsersättning, § 4 a of the same law) is 450 kronor, and is owed by a
  business or a public body that pays another business too late. It takes no agreement, and a term that gives it up is
  void (§ 6). As built in `feat/late-payment-compensation`:
  - A setting says whether reminders ask for it; it is off to begin with, since many do not ask for it. When it is on,
    an invoice in kronor to a customer that is no private person says so, in the place of what it says of the fee.
  - A reminder asks for it once for an invoice, in kronor, of a customer that is not marked as a private person **now**
    (the reminder goes to the customer as it is now). It can be ticked or unticked on each reminder, whatever the
    setting says; of a private person, for an invoice in another currency, or a second time, it is refused.
  - **Not both** (§ 5): a fee for a reminder is owed only as far as the fees come to more than the compensation, and
    no fee of at most 60 kronor does. So no fee is suggested or accepted with it; fees that earlier reminders asked
    for are no longer asked for; and what was paid of them is taken off the compensation, on a line of its own.
  - The amount is in the code beside the 60 kronor, and an invoice keeps the amount it was issued with.
  - It is in the books when it is paid, as a fee is: a payment says both as `fee`, and it goes to 3990 without VAT.
    What an invoice has left of it is told as `claimed.compensation`.
  - **Not verified in a source:** that it is outside VAT, as a fee for a reminder is (it is compensation for a
    cost, and no payment for something sold). Not built: more than eight unpaid fees, which would come to more than
    the compensation; and an invoice in another currency, where the directive behind the law has 40 euros.
- The PDF is set from the sealed record each time, and is not kept as a file.
- The last reminder can be taken away as long as it has not been sent.
- **A payment does not take the interest and the fee for granted.** Many customers pay the invoice alone. The dialog says what the
  reminders have asked for and fills it in when that is chosen. Interest that is paid with several invoices in one payment is
  not known to be of any one of them, and is not taken off the next reminder.

**Not built:** interest that is still owed when the invoice itself has been paid: what comes in for it later is an
ordinary voucher.

## 15. ROT and RUT

As built in `feat/house-work`. The customer pays a part of the invoice, and Skatteverket the rest once the company has
asked for it. Sources: inkomstskattelagen (1999:1229) ch. 67, Skatteverket's instructions SKV 4551 and SKV 4552 and its schema
for the request (`Begaran.xsd`, version 1.1), all read on 2026-12-23.

**On the invoice**

- `house_work` says which of the two it is, where the work is done (for ROT: the property, or the housing association and
  the flat) and who gets the reduction. **With nobody named it is the customer.** Up to ten can share it, equally or
  by an amount for each.
- Each line says if it is labour, material or something else, and what kind of work it belongs to. Labour says how many hours,
  unless its quantity is in hours already or the kind has a flat rate.
- **The deduction** is 30 percent (ROT) or 50 percent (RUT) of what the labour costs with VAT, in whole kronor rounded
  down. The rates, the yearly limits and the kinds of work are data with the day they hold from (`se/data/house-work.json`). An
  invoice from before the first rate cannot be issued with a deduction.
- More than the limit of a year on invoices issued here is **remarked on, not refused**: what a buyer has got through others is
  not known, nor how much tax the buyer has to reduce.
- The customer's part is what the invoice says is to be paid, what the reference and the QR code are for, and what
  reminders, interest and the list of open invoices go by.
- **A credit note** takes back as much of the deduction as the labour that is left no longer gives. Credit notes that
  together credit all of the labour take back all of it, to the krona.

**In the books**

| When | Debit | Credit |
|---|---|---|
| The invoice is issued | 1510 the customer's part, 1513 the deduction | 3001 and 2611, all of it |
| The customer pays | 1930 | 1510 |
| Skatteverket pays | 1930 what came in, 1510 what was refused | 1513 what was asked for |
| Something is paid back | 1513 as far as it had been credited, 1510 the rest | 1930 |

VAT is on all of the invoice. What Skatteverket refuses is a debt of the customer again, and the invoice is open. **No
source was found for when a customer can be charged for it**, so the invoice only says that the deduction is
preliminary; a company that has agreed on more writes that itself in the text of the invoice.

**The request**

- Work has to be paid for before it can be asked for, and only as large a part of the deduction as was paid of
  the rest. It is asked for **by the year of payment**, by 31 January of the year after, with ROT and RUT apart, and with at most 100
  buyers in a file.
- `getHouseWork` lists what can be asked for. A request is a record sealed in the history (`claim`), with what is said of
  each buyer as it stands in the file, so that the file can be got again. It can be taken away until the decision is entered.
- **The file is version 1.1 of the schema**, which holds from 2027-01-01 and has questions about subcontractors and hired staff. The program sends
  nothing: somebody signed in at Skatteverket hands the file in. The tests write files that are checked against the schema by
  hand (`GCSE_HOUSE_WORK_FILES`), since the schema is not ours to keep in the repository.
- **With several buyers** the hours, the labour and the material are divided between them in proportion to what each gets.
  Skatteverket does not say how they are to be divided; this is our own choice.
- The decision is a payment of the type `claim`: what came in of each invoice, all of it if nothing is said. What was refused is moved
  to the customer. A payment back is of the type `repaid`. Both can be undone like any other payment.

**Personal identity numbers** are in the customer register, on the invoice and in the request, which all who may read invoices can
see. The file is for those who may issue invoices. They are in no log and not in the text of the history.

**Not built:** the deduction for green technology, and asking Skatteverket for its decisions.

## 16. The cash method

As built in `feat/cash-method`. A company with a turnover of normally at most three million kronor may enter an invoice in the books when
it is paid, and account for the VAT then. What is not paid at the end of the year is entered then. Sources, read on
2026-12-23: bokföringslagen (1999:1078) ch. 5 § 2, mervärdesskattelagen (2023:200) ch. 7 §§ 16, 17, 26, 29 and 33.

**The setting**

- `methods` in the settings for invoices says which method holds from which day. The one from before the first day is the invoice
  method, so nothing changes for a company that says nothing.
- **It changes on the first day of a fiscal year**, and not for a time that has invoices already. Skatteverket has to be told of, or asked
  for, the change; the program only says so.
- An invoice goes by the method of its own date, and a credit note by that of the invoice that it credits.

**An invoice that is not in the books**

- It gets its number, its PDF and its seal in the history as any other. It has no voucher, and says so. **The papers are put on
  the voucher of the payment**, since that is what they are the evidence of; until then they cannot be deleted, and are not
  in the inbox.
- It may be dated in a period that is posted: nothing is entered there.
- **A payment enters its share of every line** of the invoice, income or cost and VAT alike, and the last payment takes what is left,
  so that the shares are together exactly the invoice. Fees, interest and differences are as with the other method.
- What is lost of an unpaid invoice gives no voucher, for it was never income. A credit note that is set off against its own invoice
  takes the same lines from both.
- The list of open invoices is compared with the account after what is not in the books has been taken off, and says how
  much that is (`not_in_books`).
- **Goods to and from other EU countries are entered at once** also by this method, since their VAT falls due by the invoice (ch. 7
  §§ 26 and 29). Which kinds of VAT that holds for is data (`by_invoice`), and the invoice remarks on it.

**The end of the year**

- `createCashClosing` enters what was unpaid on the last day of the fiscal year, on that day: one voucher for customers and one for suppliers, with the
  VAT, and a record of what was entered of each invoice (`cash-closing`). From then on those invoices are treated as by the
  invoice method: a payment settles 1510 or 2440 and touches neither income nor VAT.
- It can be made again when an invoice of the year turns up later; only what is missing is entered. It can be taken back as long as the
  voucher is not posted and nothing has been paid or credited of its invoices since.
- **A payment in the new year waits for it.** Without the closing nobody could tell what the payment is of, the debt or the income, so it is refused
  (`payment.year-not-closed`), unless the end of the year is posted already.
- Those who are about to miss it are told: the plan for posting and the page of fiscal years name the year, and **the VAT return of
  the last period stops** until it is made, since that VAT belongs there (ch. 7 § 16).

**Known limits**

- Invoices from another program that are entered as already issued are taken to be in the books. A company that moves here with the cash
  method and unpaid invoices has them entered at the end of its last year there.
- **How the VAT on the part that Skatteverket pays for ROT or RUT is accounted for by this method was not found** in the
  law or in Skatteverket's guidance. It is entered when each part is paid, in proportion.
- The program does not check the turnover.

## 17. Measured

`util/se/invoice-measure` on the build server, 2026-12-23, in the optimised build and through the gateway, as in design 05 section 7.
The company has BAS 2026 and five fiscal years. Month by month it got 12 000 ordinary vouchers and 20 000 invoices, nine of ten to
one of 500 customers and the others from suppliers; what was invoiced one month was paid the next, all but one in ten, and the month
was posted. That is about 50 000 vouchers, with 34 000 lines on 1510, 30 000 on 1930 and 18 000 on the accounts for sales and VAT.
The invoice method; SQLite. Log: `.build/release/invoice-measure.log`.

| | Measured | Limit (design 05 section 7) |
|---|---|---|
| Loading the company | 14.5 s | 30 s: passes |
| Memory of the book host after loading | 558 MB (592 MB at most) | 750 MB: passes. The limit was 500 MB when this was measured, and was raised on 2026-12-24 (536 MB without invoices, section 7.1 there) |
| Issue an invoice, the engine | median 214 ms, 95th percentile 221 ms | 150 ms: **does not pass** |
| A payment, the engine | median 163 ms, 95th percentile 200 ms | 150 ms: **does not pass** |
| A draft, an invoice from a supplier, an ordinary voucher | 16, 45 and 15 ms | 150 ms: passes |
| What customers owe, today and two years ago | 123 and 111 ms | 500 ms: passes |
| Sales to the EU, a year | 192 ms | 500 ms: passes |
| Queue wait with 20 users, 95th percentile | 135 ms | 100 ms: **does not pass** |

One user alone, 50 calls of each; the engine's part and the whole call through the gateway, medians in ms:

| | Engine | All of it |
|---|---|---|
| Invoices, the latest 50; those not paid; one invoice | 0.9; 1.2; 0.2 | 2.6; 3.2; 1.5 |
| Invoices searched by the name of the customer | 52 | 54 |
| Invoices from suppliers and payments, the latest 50 | 0.9; 2.8 | 2.4; 4.9 |
| Customers, the first 50 | 9 | 11 |
| What is owed to suppliers | 20 | 23 |
| Work out an invoice | 0.2 | 1.4 |
| Issue an invoice | 214 | 423 |
| The check of the books, once | 3 500 | 3 500 |

Twenty users for two minutes, each with two seconds between the calls, half of which have to do with invoices (`gcse-load.py
--invoices`): 9.7 calls a second, the 95th percentile of the whole wait 357 ms and of the engine's part 173 ms. The check of the
books found nothing.

- **What is read is fast.** The lists and one invoice take a few milliseconds. The search by name and the three reports take a
  twentieth to a fifth of a second, and are the ones to look at if the books grow further.
- **Issuing and paying are slow because of the accounts they enter lines on, not because of the invoices.** A sample of the engine
  thread while the company was filled showed five sixths of its time in `gnc_account_insert_split()`: before it puts a new line in
  its place it looks through all the lines of the account to see that they are in order (design 05 section 7.3), and each comparison
  reads the transactions' key-value data, about 2.5 microseconds for each line. An invoice enters lines on three accounts that have
  tens of thousands of lines each, and a payment on two. The cost grows with the accounts: the first year was filled in 7 minutes and
  the third in 15, 80 minutes in all. **The account now keeps track of whether its lines are in order** (design 05 section
  7.4), and with that issuing an invoice takes the engine 50 ms, a payment 25 ms, and the queue wait with twenty users is 57 ms
  (36 ms with PostgreSQL): all pass.
- **Half of what issuing an invoice takes is its PDF**, which is made after the invoice is in the books and outside the engine thread,
  so that nobody else waits for it.
- **The queue wait follows from the two commands:** a fifth of a second each on the one engine thread, with the others waiting.
- **The memory** is about 20 MB more than a book of 50 000 vouchers without invoices took in SQLite.

**Not measured:** PostgreSQL (the run was cut off by a restart of the server when four of the five years were filled; they were filled
at about the pace of SQLite), the cash method, and the web client's own time.

## 18. Security review

A review of the whole round against `future` (2026-12-23), reading the code. The permissions of the routes, the addresses that a
browser is sent to, the XML and the Typst data, the kept PDFs, the mailing of an invoice through the gateway, idempotency and the
log held up. What was changed after it, in `chore/invoice-documentation`:

- **A clerk could remove a debt.** Drafts are a clerk's to delete, and the same operation takes an invoice from another program
  that nothing has been done with. That one is owed, so it takes `invoices.issue` now.
- **A rate or an amount beyond reason** went through the calculation and could not be read back from what was kept. A rate is at
  most 10,000 and an amount at most ten thousand million, wherever they are typed and in what they come to.
- **A changed bank account of a supplier** was easy to miss, which is how invoice fraud works. An invoice keeps how its supplier was paid when it
  was entered. *To pay* and the invoice say so when that has changed, and the processing history says from what to what (of an
  IBAN only the last four characters).
- **An exception nobody expected** ended the book host. Now the one who asked gets `500 server.failed`, the log says what it was,
  and the books are loaded again.

Not changed, on purpose or for later:

- Everybody who may read invoices sees the personal identity numbers of private customers, since they are on the invoice.
- What is searched for is in the address (`?text=`), so a proxy that logs whole addresses logs a personal identity number that somebody searches
  for; see [operations](../operations.md). Our own logs have no query.
- A credit note from a supplier that a clerk enters is set off against its invoice at once, although other settlements take
  `invoices.issue`: it is what the paper says, and both can be taken back.
- The first who asks for the PDF of an invoice has it made and kept, if the server was stopped before that; a reader too. What it
  says is settled when the invoice is issued.
