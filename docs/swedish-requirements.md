<!-- Copied 2026-11-26 from Isak's companion repository gnucash-sweden (its document svenska-krav.md,
     state 2026-11-24) and translated into English 2026-12-09. Verbatim quotations are kept in Swedish, each
     followed by a translation that is this project's own and not an official one. Corrections and additions
     are made here in this project from now on. -->
<!-- Research compiled 2026-11-24 by an AI agent. [V] = read in the primary source, [S] = secondary source,
     [EJ VERIFIERAT] = not confirmed. Check against the sources before basing any decision on anything here. -->

# Background: Swedish legal requirements and technical interfaces for GnuCash (limited company with K2 and sole trader with K1)

The report reflects the situation on 2026-11-24. **[V]** means that I have read the information in the primary source, in most cases as full text from the PDF via `pdftotext`. **[S]** means a secondary source. **[EJ VERIFIERAT]** (not verified) means that I could not fetch or confirm the information. No files have been written to disk; everything has been read via stdout or in memory.

**Most important for the plan:**
- **Locking of posted entries is the biggest legal requirement on GnuCash.** BFN (Bokföringsnämnden, the Swedish Accounting Standards Board) states explicitly that a program in which entries can be deleted or changed has not *posted* (bokfört) anything until the entries are locked. GnuCash therefore needs locking, correction only by a new voucher, unbroken number series and a log of all changes.
- **The BAS chart of accounts is a possible blocker.** (BAS is the standard Swedish chart of accounts.) The machine-readable JSON version has a licence that is not compatible with the GPL. The PDF and Excel files have no licence text at all. Written permission from BAS should be requested before anything new is added to GnuCash.
- **The APIs presuppose a company with an agreement and secret keys, not one program instance per user.** This applies to both Skatteverket (the Swedish Tax Agency) and Bolagsverket (the Swedish Companies Registration Office). The realistic alternative is file upload to Skatteverket and paper to Bolagsverket, or a central service run by a legal entity.

---

## A. Bokföringslagen (BFL 1999:1078, the Swedish Bookkeeping Act) and BFNAR 2013:2 (general advice from BFN)

Sources:
- Text of the Act (as amended up to and including SFS 2024:342; SFS is Svensk författningssamling, the Swedish Code of Statutes): https://www.riksdagen.se/sv/dokument-och-lagar/dokument/svensk-forfattningssamling/bokforingslag-19991078_sfs-1999-1078/ [V]
- BFN's guidance (vägledning) "Bokföring" (Bookkeeping), VL 13:2 (updated 2024-09-16): https://www.bfn.se/wp-content/uploads/vl13-2-bokforing.pdf [V]

### A1. Journal and general ledger, vouchers
- **BFL ch. 5 § 1 (in Swedish: 5 kap. 1 § BFL):** it must be possible to present the business transactions in order of registration (the journal, grundbokföring) and in systematic order (the general ledger, huvudbokföring). It must be possible to check that the accounting entries are complete.
- **BFL ch. 1 § 2 item 6:** an accounting entry (bokföringspost) is "varje enskild notering i grundbokföringen eller huvudbokföringen" (every individual notation in the journal or the general ledger).
- **BFNAR point 2.2:** within the systematic order, the order of registration must be evident per account. If several number series are used, the order must be evident within each series.
- **BFNAR point 2.3:** for every accounting entry it must be possible to read:
  - order of registration
  - accounting period (calendar month or equivalent, point 1.8)
  - voucher number or other identifier
  - account coding (kontering)
  - posted amount

  In computer-based bookkeeping the date of registration must always be evident from the processing history (the commentary on point 2.3, with reference to point 9.16).
- **BFL ch. 5 § 6:** there must be a voucher for every business transaction. A joint voucher is permitted for similar transactions and for one day's cash sales.
- **BFL ch. 5 § 7 – what a voucher must contain:**
  - when it was compiled and when the business transaction occurred
  - what the transaction concerns, what amount it is for and which counterparty it involves
  - where necessary, a reference to underlying documents and where they are kept
  - voucher number or other identifier, plus what is needed to connect the voucher to the posted transaction
- **BFNAR point 5.4:** the information in the voucher must be durable and must not be deleted.
- **BFNAR point 5.9 (unbroken sequence):** "En serie av verifikationsnummer eller andra identifieringstecken ska vara obruten för en tidsperiod. Serien ska föras i en följd utan att mellanliggande nummer eller tecken hoppas över. Det ska i bokföringssystemet gå att kontrollera att verifikationsserien är obruten." (A series of voucher numbers or other identifiers shall be unbroken for a period of time. The series shall be kept in one sequence without intermediate numbers or characters being skipped. It shall be possible in the bookkeeping system to check that the voucher series is unbroken.)
- **BFNAR point 5.10:** several number series are permitted if the bookkeeping remains easy to survey. A series can start again every fiscal year or run over several years.
- **BFNAR point 9.6:** the system documentation must describe how the series are divided and what period of time they cover.

### A2. Correction and what "posted" (bokförd) means – the central point for GnuCash
- **BFL ch. 5 § 5:** when an accounting entry is corrected, it must be stated when the correction was made and by whom. If the correction is made with a separate correction entry, it must be possible, when examining the corrected entry, to see "utan svårighet" (without difficulty) that it has been corrected.
- **BFL ch. 5 § 9:** the same requirement applies to correction of a voucher.
- **BFNAR point 2.1:** "Bokföringen ska göras på ett varaktigt sätt. Det innebär att det som har bokförts inte ska kunna raderas eller på annat sätt göras oläsligt." (The bookkeeping shall be done in a durable way. This means that it shall not be possible to delete what has been posted or to make it illegible in any other way.)
- **The commentary on point 2.1 (pp. 15–16), verbatim:**
  - "I en manuell bokföring görs noteringen på ett varaktigt sätt t.ex. genom att affärshändelsen noteras med bläck och i ett bokföringsprogram genom att registreringen inte kan tas bort eller ändras." (In manual bookkeeping the notation is made in a durable way e.g. by the business transaction being noted in ink, and in a bookkeeping program by the registration not being possible to remove or change.)
  - "Detsamma gäller så kallad preliminär bokföring, dvs. registrering av en affärshändelse i ett bokföringsprogram i vilket bokföringsposterna kan raderas eller ändras fram till dess att en aktiv åtgärd vidtas för att låsa bokföringen. Så länge bokföringen inte är låst, kan affärshändelserna inte anses bokförda. Bokföringen måste låsas så att den blir varaktig senast vid den tidpunkt då affärshändelserna ska vara bokförda enligt bestämmelserna i kapitel 3." (The same applies to so-called preliminary bookkeeping, i.e. registration of a business transaction in a bookkeeping program in which the accounting entries can be deleted or changed until an active measure is taken to lock the bookkeeping. As long as the bookkeeping is not locked, the business transactions cannot be considered posted. The bookkeeping must be locked so that it becomes durable no later than the time when the business transactions are to be posted under the provisions of chapter 3.)
  - It is "först när en affärshändelse är bokförd som bestämmelserna om rättelser blir aktuella" (only when a business transaction has been posted that the provisions on corrections become relevant).
- **BFNAR point 2.17:** "I en datorbaserad bokföring ska en bokföringspost rättas genom en särskild rättelsepost." (In computer-based bookkeeping an accounting entry shall be corrected by a separate correction entry.) Striking through is only permitted in manual bookkeeping.
- **BFNAR point 2.18:** a correction entry is a new accounting entry and must have a voucher of its own.
- **The commentary on point 2.18:**
  - The correction entry is posted in the period in which the error was discovered.
  - If the work on the period in which the error arose has not been finished, the correction is assigned to that period.
  - The information about the correction can be given "genom att ange rättelsepostens verifikationsnummer på verifikationen till den rättade bokföringsposten" (by stating the correction entry's voucher number on the voucher of the corrected accounting entry).
- **BFNAR points 5.15–5.16:** the original information in a corrected voucher must be clearly evident. A replaced voucher remains accounting information (räkenskapsinformation).

**Conclusion for GnuCash:** free editing is permitted as long as the entries are *unposted* (preliminära). GnuCash needs an explicit "post/lock" action. After it, no changes or deletions may be made, only correction vouchers with a reference back to the corrected entry. The locking must take place no later than the time limits given in A4.

### A3. System documentation and processing history
- **BFL ch. 5 § 11:** the company must have system documentation (an overview of the system) and processing history (so that every accounting entry can be followed).
- **BFNAR point 9.2 – the system documentation must contain:**
  - a) the chart of accounts
  - b) how accounts are used and summed to the closing of the books, if that is not evident from the chart of accounts
  - c) an overall plan (samlingsplan)
  - d) an archive plan (arkivplan) (point 8.3)

  Exception for *simple bookkeeping systems* (enkla bokföringssystem) (point 9.5). But "Används automatkonteringar i bokföringsprogrammet anses bokföringssystemet inte vara enkelt." (If automatic account coding is used in the bookkeeping program, the bookkeeping system is not considered to be simple.)
- **BFNAR point 9.3:** the chart of accounts is a compilation of account names and, where applicable, account numbers.
- **BFNAR point 9.4:** the samlingsplan documents how the system is built up and how the parts fit together.
- **BFNAR point 9.9:** processing rules, for example automatic account coding (automatkontering), must be described.
- **BFNAR point 9.12:** it must be described how electronic accounting information is produced as a printout on paper.
- **The commentary on point 9.1:** if the system documentation is changed, the replaced version must be kept.
- **BFNAR point 9.16:** "Behandlingshistoriken ska visa de bokföringsposter som har tillförts bokföringssystemet samt, i datorbaserade system, registreringsdatum. Behandlingshistoriken ska även beskriva förändringar i bokföringssystemet som påverkar bokföringsposternas behandling samt när dessa förändringar infördes." (The processing history shall show the accounting entries that have been added to the bookkeeping system and, in computer-based systems, the date of registration. The processing history shall also describe changes in the bookkeeping system that affect the processing of the accounting entries, and when these changes were introduced.) The commentary's examples are new program versions, a changed VAT rate for automatic account coding and new accounts in the chart of accounts.

### A4. Time of posting, the cash method and the invoice method
- **BFL ch. 5 § 2:**
  - Cash receipts and payments must be posted no later than the following working day.
    *Addition in GnuCash SE 2026-11-26 [V]:* "kontanta" (cash) covers notes and coins, postal money orders, received cheques and other payment orders that can immediately be converted into money, not bank giro or plusgiro, payment cards or the company's own cheques (BFNAR 1.9 with commentary, VL 13:2 p. 12). See also `design/01-locks-and-numbering.md`, section 3.1.
  - Other business transactions must be posted "så snart det kan ske" (as soon as possible).
  - Companies with a net turnover normally not exceeding SEK 3 million may wait until payment is made (kontantmetoden, the cash method). At the end of the year all unpaid receivables and liabilities must be posted.
- **BFNAR points 3.1–3.3:** definitions of "påföljande arbetsdag" (the following working day) and "så snart det kan ske".
- **BFNAR point 3.4:** receivables and liabilities may be posted only when the invoice is issued or received (faktureringsmetoden, the invoice method).
- **Permitted postponement (does not apply to cash payments in order of registration):**
  - Point 3.6: 50 days after the end of the month.
  - Point 3.7: 50 days after the end of the quarter with a turnover not exceeding SEK 3 million.
  - Point 3.8: 60 days after the fiscal year with at most 50 vouchers and 250 business transactions and a turnover not exceeding SEK 1 million.
  - Point 3.9: a sole trader may wait until the tax return date if the three conditions are met (among them no cross-border EU trade).
- **BFNAR point 3.5:** postponement requires that the vouchers are meanwhile put in order as they come in.
- **BFNAR points 3.14–3.15:** the cash method.
- Skatteverket ties the VAT method to this: the invoice method, or the year-end method (bokslutsmetoden) at no more than SEK 3 million. https://www.skatteverket.se/foretag/moms/deklareramoms/narskajagdeklareramoms.4.6d02084411db6e252fe80008988.html [V]

### A5. Archiving (BFL ch. 7, amended by SFS 2024:342)
- **Ch. 7 § 1:** accounting information is kept as a paper document or as an electronic document that can be printed immediately. Documents received or drawn up are kept in the condition, in the format and with the content they had when they arrived or were compiled.
- **Ch. 7 § 2:**
  - The documents must be durable and easily accessible.
  - They are kept "fram till och med det sjunde året efter utgången av det kalenderår då räkenskapsåret avslutades" (up to and including the seventh year after the end of the calendar year in which the fiscal year ended).
  - Storage in Sweden. Equipment and systems for printing must also be available in Sweden.
- **Ch. 7 § 3 a:** storage in another EU country (or certain countries outside the EU) is permitted if:
  - the place is notified to Skatteverket
  - Skatteverket and Tullverket (Swedish Customs) can get immediate electronic access
  - the information can be printed immediately in Sweden
- **Ch. 7 § 6 – transfer:** documents may be destroyed if the information is transferred to another paper or electronic document without risk of it being changed or lost. This is the core of the 2024 amendment.
- **The 2024 amendment:** SFS 2024:342 is based on prop. 2023/24:78 (a government bill, "Avskaffat krav på bevarande av räkenskapsinformation i original", abolished requirement to preserve accounting information in the original) and entered into force on 1 July 2024 [S – SFS PDF and KPMG; https://svenskforfattningssamling.se/sites/default/files/sfs/2024-05/SFS2024-342.pdf]. BFNAR 2024:1 repealed points 7.2 and 7.6 [V].
- **BFNAR point 7.5:** information the company has drawn up itself is considered compiled when it has been given the form and the format in which it is to be presented.
- **BFNAR point 8.2:** electronic accounting information must be backed up. The copy is kept separate from the original.
- **BFNAR point 8.3:** an archive plan where needed.

### A6. Fiscal year, closing and the K rules
- **BFL ch. 3 § 1:** the fiscal year is 12 months. Natural persons have the calendar year. Others may have a fiscal year other than the calendar year (brutet räkenskapsår).
- **Ch. 3 § 3:** a shortened or extended fiscal year (at most 18 months) when the obligation to keep books begins or the fiscal year is changed.
- **Ch. 6 § 1:** limited companies must always close with an annual report.
- **Ch. 6 § 3:** other companies close with annual accounts. With a net turnover normally not exceeding SEK 3 million they may be *simplified annual accounts* (förenklat årsbokslut) (ch. 6 § 6).
- **Ch. 6 § 7:** the annual accounts must be ready no later than 6 months after the end of the fiscal year.
- **Ch. 4 § 3:** an opening balance sheet when the obligation to keep books begins.
- **Ch. 4 § 6:** accounting currency SEK. Limited companies may use EUR.

**Rules in force** (BFN: https://www.bfn.se/redovisningsregler/allmanna-rad/ and https://www.bfn.se/redovisningsregler/beslutade-redovisningsregler/ [V]):
- **Sole trader with simplified annual accounts:** K1, BFNAR 2006:1. Guidance, consolidated 2026: https://www.bfn.se/wp-content/uploads/vl06-1-k1enskilda-kons2026.pdf
- **Small limited company:** K2, BFNAR 2016:10. Guidance, consolidated 2026: https://www.bfn.se/wp-content/uploads/vl16-10-k2-kons2026.pdf. The alternative is K3, BFNAR 2012:1.

**Changes from BFN's review of the K rules 2025–2026** [V]:
- **K2 (decision 2025-06-16), applied to fiscal years beginning after 2025-12-31:**
  - new scope (tenant-owner associations, bostadsrättsföreningar, are moved to K3)
  - changed formats for the income statement and the balance sheet
  - the accrual threshold is raised to SEK 7,000
  - errors may be corrected against the opening balance
  - new rules on shareholder contributions
- **K3:** changes decided 2025-06-16 and 2025-12-15 (BFNAR 2025:3).
- **Annual accounts (årsbokslut), BFNAR 2017:3 (decision 2026-05-18):** applied to fiscal years beginning after 2026-12-31.
- **K1, BFNAR 2006:1:**
  - Decision 2025-03-24: the limit for immediate deduction is raised to half a price base amount (prisbasbelopp).
  - Decision 2026-10-29: disclosures on untaxed reserves are removed. Box B11 is changed and boxes U1–U4 are dropped. Applies to fiscal years beginning after 2025-12-31.
- **Announced but not decided – SOU 2026:59 (a government inquiry report, September 2026):**
  - a new category *micro-enterprises* (mikroföretag) in ÅRL (årsredovisningslagen, the Swedish Annual Accounts Act) (at most one of: more than 3 employees, balance sheet total above SEK 1.5 million, net turnover above SEK 3 million)
  - the threshold for larger companies is raised to SEK 55 million balance sheet total and SEK 110 million net turnover
  - proposed entry into force 2028-01-01
  - https://data.riksdagen.se/dokument/HEB359.html [V, the proposal]

  I have not read in detail which simplifications micro-enterprises would get [EJ VERIFIERAT].

### A7. Must the chart of accounts be BAS?
No. BAS-föreningen (the BAS association) writes: "Det är inte lagstadgat vilken kontoplan som ska användas i Sverige … Uppskattningsvis använder 95 % av alla företag i Sverige någon form av BAS-kontoplan." (It is not laid down by law which chart of accounts is to be used in Sweden … An estimated 95% of all companies in Sweden use some form of the BAS chart of accounts.) https://www.bas.se/om-bas/ [V]

The legal requirement is only that there is a chart of accounts as part of the system documentation (BFNAR 9.2–9.3). In practice it is required that every account can be linked to SRU codes for the tax return and to the lines of the annual report.

---

## B. The BAS chart of accounts 2026

### B1. Structure [V]
- **Account classes:**
  - 1 Assets
  - 2 Equity and liabilities
  - 3 Revenue
  - 4 Goods and materials
  - 5–6 Other external costs
  - 7 Personnel and depreciation
  - 8 Financial items, appropriations and tax
  - Classes 0 and 9 lie outside the formal chart (statistics and internal accounting).
  - Source: https://www.bas.se/kontoplaner/kontoplanens-uppbyggnad-och-anvandning/
- **Levels:** two-digit account groups (for example "10 IMMATERIELLA ANLÄGGNINGSTILLGÅNGAR", intangible fixed assets), main accounts at xxx0 and sub-accounts.
- **Marking in the PDF BAS_kontoplan_2026_v2.pdf** (https://www.bas.se/wp-content/uploads/2026/04/BAS_kontoplan_2026_v2.pdf) [V, full text]:
  - The heading reads "KONTOPLAN BAS 2026 v 1.1".
  - The legend is "**# = Konton som inte ska användas när K2 tillämpas**" (accounts that are not to be used when K2 is applied), for example 1010#.
  - The symbol ■ does not occur in the 2026 PDF.
  - BAS's web page still says that accounts "som är tillräckliga för de flesta företag [är] markerade med en fyrkant ■" (that are sufficient for most companies [are] marked with a square ■) (https://www.bas.se/kontoplaner/skapa-en-egen-kontoplan/). In Excel and JSON this corresponds to the column "Lämplig för basuppsättning" (suitable for the basic set) and the field `isBasic` respectively.
  - A free account is given as for example "1230 (Fritt konto för …)" (free account for …).
- **Accounts per form of business:** the same account number can have different names and uses per form of business. Example: 2010 "Eget kapital" (equity) and 2019 "Årets resultat, delägare 1" (the result for the year, partner 1) for sole traders and trading partnerships (handelsbolag), against 2081 "Aktiekapital" (share capital) for limited companies. The Excel column is called "Företagsformer" (forms of business) and the JSON field `validForOrganizationTypes`.

### B2. Changes in 2026 compared with 2025 and how they are published
- **Publication:** for 2026 there is no comparison page on the web, only an Excel file: "För 2026 presenterar vi en Excelfil med alla ändringar då det är relativt omfattande." (For 2026 we present an Excel file with all the changes, as it is relatively extensive.) https://www.bas.se/kontoplaner/jamfor-kontoplaner/ → https://www.bas.se/wp-content/uploads/2026/01/Kontoplansforandringar_2026.xlsx [V]
- **The file's sheets:** "Konton 2026" with 1,290 rows, "Konton 2025" with 1,230 rows and SRU columns, and "Ändr. i kontoplanen just 260114" with 272 rows.
- **My count on the last sheet:** 113 new accounts, 54 removed, 105 with a changed name [V, own count].
  - **New**, examples: restructured 1090–1099 and 121x/122x; 1686; Periodiseringsfond 2027 (tax allocation reserve 2027) (2127/2137); an entirely new purchasing tree 4010–4099 and 4300–4890 with variants for reverse charge, EU and import per VAT rate; detailed vehicle accounts 5621–5699.
  - **Removed**, examples: 1213, 1223–1259 (car and computer accounts), 1580, 2128/2138 (tax allocation reserve 2018), 2331/2332, 4790, 5211–5252, 5490–5493, 6213–6215 (paging, fax, telex), 6410, 7833–7835.
  - The background is, among other things, BFN's changed K2/K3 [S: https://www.faronline.se/nyheter/2026/januari/forandringar-i-bas-kontoplan-2026/].
- **Rhythm and versions:**
  - The chart of accounts is updated annually ("BAS-kontoplanen uppdateras årligen", https://www.bas.se/kontoplaner/allmant-om-kontoplanen/).
  - Revisions during the year occur: the change sheet was adjusted on 2026-01-14, and the PDF and xlsx "v2" were uploaded in April 2026 with the internal heading "v 1.1".
  - How often v2 revisions come is not described anywhere [EJ VERIFIERAT].
- **Coming:** the project "Framtidens kontoplan" (the chart of accounts of the future) continues with a major restructuring. https://www.bas.se/kontoplaner/framtidens-kontoplan/

### B3. Machine-readable formats and SRU mapping [V]
- **Free to download:**
  - BAS 2026 as PDF and XLSX
  - an English translation
  - BAS 2018 for K1 and "K1 Mini" as PDF and XLS
  - https://www.bas.se/kontoplaner/
- **For payment:** "BAS-kontoplanen 2026 i JSON-format" (the BAS chart of accounts 2026 in JSON format) for **SEK 4,000 excl. VAT**. https://www.bas.se/kontoplaner/kontoplanen-i-maskinlasbart-format/
  - Spec: "Kontoplan Dataformat" (chart of accounts data format), March 2026, https://www.bas.se/wp-content/uploads/2026/04/Kontoplan-Dataformat.pdf
  - One file, `listOfAccounts.json`, in UTF-8 with **1,283 accounts** and 14 fields per account: `accountNumber`, Swedish and English name, `isBasic` (380 accounts), `allowedInK2` (1,253), `validForOrganizationTypes`, normal transaction and normal balance, `newInstruction`, `isSubAccount`, sub-accounts, related accounts and contra accounts, and `SRU` with codes for NE, INK2, INK3 and INK4.
  - The document states INK3 = trading partnerships (handelsbolag) and INK4 = economic associations (ekonomiska föreningar). That appears to be the wrong way round compared with Skatteverket's forms, where INK3 refers to non-profit associations and foundations and INK4 to trading partnerships. This should be checked.
- **SRU tables as PDF and XLSX:** https://www.bas.se/kontoplaner/sru/
  - INK2 in grouped form and as ranges, dated 2024-11-19
  - INK3, INK4
  - NE for K1 (2020) and NE for others (2023)
  - There is no SRU table marked 2026. The latest INK2 table is from 2024.
- **SIE file with the chart of accounts:** not available on bas.se [EJ VERIFIERAT that any exists].
- **Independent of BAS:** Skatteverket publishes the field codes per form (INK2R, INK2S, NE and others) as Excel in a zip file. It is only the mapping *account → SRU* that is BAS's work. See E1.

### B4. Licence and copyright – possible blocker [V, verbatim quotations]
**"Allmänna villkor – BAS-kontogruppen i Stockholm AB" (general terms and conditions), version 2026-04-14**, https://www.bas.se/wp-content/uploads/2026/04/Allmanna-Villkor-2026.pdf. The terms apply to *the machine-readable (JSON) chart of accounts*:
- **2.1:** "…får användas för eget bruk i Användarens interna verksamhet eller vidarelicenseras till tredje part genom integrering med av Användaren tillhandahållna affärssystem, i enlighet med punkten 4.3. den Maskinläsbara BAS-kontoplanen får inte användas på annat sätt eller för andra ändamål." (…may be used for the User's own use in the User's internal operations or be sublicensed to third parties through integration with business systems provided by the User, in accordance with clause 4.3. the Machine-readable BAS chart of accounts may not be used in any other way or for other purposes.)
- **3.2:** "När BAS-kontopgruppen tillgängliggör en ny årsversion … får den tidigare inte användas för utveckling av nya produkter eller för försäljning i produkter där den nya versionen av kontoplanen ska användas." (When BAS-kontogruppen makes a new annual version available … the earlier one may not be used for development of new products or for sale in products in which the new version of the chart of accounts is to be used.)
- **4.1:** "icke-exklusiv, icke-överlåtbar och icke-vidareupplåtbar rätt" (non-exclusive, non-transferable and non-sublicensable right).
- **4.3:** "…rätt att integrera Maskinläsbara BAS-kontoplanen i sådant affärssystem för vidarelicensering till tredje part … rätt att göra mindre anpassningar av innehållet, såsom till exempel förkortningar av kontonamn…" (…right to integrate the Machine-readable BAS chart of accounts in such a business system for sublicensing to third parties … right to make minor adaptations of the content, such as for example abbreviations of account names…)
- **4.4:** "Annan användning … förutsätter BAS-kontogruppens skriftliga godkännande." (Other use … requires BAS-kontogruppen's written approval.)
- **4.5:** "Användaren ska inte (a) obehörigen kopiera, sprida, eller bearbeta, exempelvis genom översättning, innehåll … eller (b) underlicensiera, hyra ut, låna ut, eller på annat sätt låta obehörig tredje part få tillgång…" (The User shall not (a) without authorisation copy, distribute, or adapt, for example by translation, content … or (b) sublicense, rent out, lend, or in any other way let an unauthorised third party gain access…)
- **4.6:** BAS may audit the use.
- **6.2:** copyright notices may not be removed.

**Assessment:**
- **The JSON variant:** the terms are tied to a named customer and give a right to *sublicense* but not to distribute freely. That is not compatible with the GPL's requirement of free redistribution. It cannot be put in GnuCash's source code.
- **PDF and Excel:** the files have no licence text and no © notice. I searched for "copyright", "upphovs", "©" and "licens" in both and got no hits. The page only says "Kontoplanen … kan laddas ner här." (The chart of accounts … can be downloaded here.) No licence does not mean that the copyright has been waived. Whether a chart of accounts with numbers and names is protected by copyright or by catalogue protection (katalogskydd) is a legal question that has not been investigated here [EJ VERIFIERAT].
- **GnuCash already has BAS 2019:** the files `data/accounts/sv_SE/bas_2019_k1.gnucash-xea` and `bas_2019_k2_grund.gnucash-xea` (409 accounts) were added in a commit on 2020-01-03, "L12N:sv_SE: Update account hierarchies according to BAS 2019" (https://github.com/Gnucash/gnucash/tree/stable/data/accounts/sv_SE) [V]. The files contain only the text "För mer information om BAS kontoplaner se https://www.bas.se/" (For more information about BAS charts of accounts see https://www.bas.se/). I did not find any documented permission from BAS.
- **Recommendation:** request written permission under clause 4.4 via info@bas.se before a BAS 2026 template is added.

### B5. Number of accounts and official selections
- **Number:** 1,283 accounts according to the JSON spec. The Excel sheet has 1,290 rows, because some accounts occur several times for different forms of business. My count in the PDF gave about 1,275.
- **Selections:**
  - "basuppsättning" (basic set): 380 accounts according to the JSON spec, 388 rows in Excel
  - "BAS 2018 för K1" and "K1 Mini" (one account per line of the annual accounts)
  - Bokföringsboken and Bokslutsboken are sold as books
- There is no official "BAS Mini 2026" [EJ VERIFIERAT].

---

## C. SIE

### C1. Types, version, character set and records [V]
**The current specification is *SIE filformat, utgåva 4C, 2025-08-06* (SIE file format, edition 4C),** not 4B (2008-09-30). https://sie.se/wp-content/uploads/2026/02/SIE_filformat_ver_4C_2025-08-06.pdf
- Point 1.7: "I denna uppdatering … har inga förändringar gjorts gällande själva filformatet." (In this update … no changes have been made concerning the file format itself.)
- 4C contains clarifications, examples according to BAS 2025 and a new approval process.

**File types** (spec ch. 4 and https://sie.se/format/):

| Type | Content |
|---|---|
| 1 | Annual balances (IB, UB, result). Permitted mainly for historical reasons; point 4.4 recommends at least type 2 in new implementations. |
| 2 | As type 1 plus period balances and period budget (#PSALDO, #PBUDGET). |
| 3 | As type 2 plus balances per object (#DIM, #OBJEKT, #OIB, #OUB). |
| 4E | Export with all vouchers (#VER, #TRANS). |
| 4I | Import of vouchers from feeder systems. File extension `.SI`; other types `.SE`. |

**General rules:**
- Point 5.8: the character repertoire is IBM PC 8-bit extended ASCII, **codepage 437**. `#FORMAT PC8` is the only permitted value.
- Point 5.5: every record ends with LF; CR before LF is permitted.
- Point 5.7:
  - The fields are separated by spaces or TAB.
  - Quotation marks are only needed if the field contains spaces.
  - A quotation mark inside a field is written `\"`.
  - Control characters (ASCII 0–31 and 127) are forbidden.
- Point 5.4: sub-records are written within `{` and `}`, and the braces stand alone on a line each.
- Point 5.9: amounts with a point as the decimal separator, at most two decimals, a minus sign before the amount, no plus sign.
- Point 5.10: dates as YYYYMMDD.
- Amounts: "Kreditsaldo anges med negativt belopp" (a credit balance is given as a negative amount), that is, debit is positive.
- Point 5.12, order: flag record → identification records → chart of accounts → balance and voucher records.
- Ch. 12: the fields are positional. An empty field before a filled-in one is written `""`.
- Points 7.1–7.3: unknown labels and unknown extra fields at the end of a record must be ignored by the reader.
- Point 7.2: only labels that are in the standard may be written.
- Points 2.1–2.2: a program that exports only a subset of the mandatory records "följer inte SIE-standarden och får inte marknadsföras som ett sådant" (does not follow the SIE standard and may not be marketed as such).

**Mandatory records** (ch. 6; ● = mandatory, o = optional, – = forbidden):

| Record | 1 | 2 | 3 | 4I | 4E |
|---|---|---|---|---|---|
| #FLAGGA, #PROGRAM, #FORMAT, #GEN, #FNAMN | ● | ● | ● | ● | ● |
| #SIETYP | o | ● | ● | ● | ● |
| #RAR | ●† | ●† | ●† | o | ●† |
| #KONTO | ● | ● | ● | o | ● |
| #SRU | ● | ● | o | o | o |
| #IB, #UB, #RES | ●† | ●† | ●† | – | ●† |
| #PSALDO, #PBUDGET | – | ● | ● | – | o |
| #DIM, #OBJEKT | – | – | ● | o | o |
| #OIB, #OUB | – | – | ●† | – | o |
| #VER, #TRANS, #RTRANS, #BTRANS | – | – | – | o | o |
| #ORGNR, #KPTYP, #KTYP, #KSUMMA, #TAXAR, #FTYP, #VALUTA | o | o | o | o | o |

- † means that the records must be present for the current and the previous year if the previous year exists.
- Point 5.16: #UB for year 0 must always be present, as must either #UB for year −1 or #IB for year 0.
- Point 5.17: balance records with a zero amount can be omitted.

**Syntax** (ch. 11–12):
```
#FLAGGA x
#PROGRAM programnamn version
#FORMAT PC8
#GEN datum sign
#SIETYP typnr
#FNAMN företagsnamn
#ORGNR orgnr förvnr verknr          (orgnr with a hyphen after the sixth digit)
#RAR årsnr start slut                (0 = current, -1 = previous …)
#KPTYP typ                           (BAS95|BAS96|EUBAS97|NE2007; "BAS2xxx" is read as EUBAS97)
#KONTO kontonr kontonamn
#KTYP kontonr T|S|K|I
#SRU konto SRU-kod                   (several records per account permitted)
#IB / #UB årsnr konto saldo kvantitet
#RES årsnr konto saldo kvantitet
#PSALDO / #PBUDGET årsnr period(YYYYMM) konto {dim obj} saldo kvantitet
#DIM dimnr namn    #UNDERDIM dimnr namn superdim    #OBJEKT dimnr objnr namn
#OIB / #OUB årsnr konto {dim obj} saldo kvantitet
#VER serie vernr verdatum vertext regdatum sign
{
#TRANS kontonr {objektlista} belopp transdat transtext kvantitet sign
#RTRANS …   (added row; must be followed directly by an identical #TRANS)
#BTRANS …   (removed row)
}
#KSUMMA [crc]
```
- The rows of a voucher must sum to zero.
- Within a series the vouchers are written in ascending number order.
- Series and number may be empty in 4I; the recipient then does the numbering itself.
- **Reserved dimensions:** 1 cost centre, 2 cost unit (kostnadsbärare), 6 project, 7 employee, 8 customer, 9 supplier, 10 invoice. From 20 the dimensions are free.
- **#KSUMMA:** CRC-32 with polynomial EDB88320H, start FFFFFFFFH, inverted at the end. It is calculated on labels and fields without spaces, quotation marks and braces, in CP437. Spec ch. 10 has C code.
- **#RTRANS and #BTRANS** are a direct fit for transferring GnuCash's correction history.
- **What an importing program must do** (read in full 2026-12-17):
  - ignore unknown labels, and unknown fields at the end of a record (7.1, 7.3); ignore empty lines (5.6);
  - not delete the file, and set its flag to 1 once it has been read (7.4). A program that gets the file uploaded
    cannot write to it; a check on the SHA-256 serves the purpose;
  - make the accounts that the file declares and the chart lacks (#KONTO, point 5), and should point out names
    that differ (point 6);
  - may ignore #RTRANS and #BTRANS (#RTRANS point 5, #BTRANS point 5). The #TRANS that follows an #RTRANS is the
    same row;
  - check the checksum if it supports it and the file has one, and refuse a file that has the first #KSUMMA but
    not the last (10.3, 10.6).
- **What the specification does not say:** anything about gaps, the same number twice, numbers that are no
  numbers, dates out of order or outside the fiscal year, or how balances and vouchers are to agree.
- #PSALDO is the change in the period, not the balance after it. In type 3 there is one for the account and one
  for each object; the latter are parts of the former.
- #BKOD is forbidden in 4I. #OMFATTN is mandatory in types 2 and 3. Dimension 2 is a sub-dimension of 1 (8.17).
  #TAXAR has had no meaning since tax year 2013 (addition by the SIE group, 2013-09-13).
- The SIE group's example file has no stated terms, so it is not passed on here.

### C2. SIE 5 [V]
- Specification: "SIE 5 – Ett nytt filformat för överföring av generiska redovisningsdata" (a new file format for transfer of generic accounting data), 2016-12-09. https://sie.se/wp-content/uploads/2020/08/SIE-5-rev-161209-konsoliderad.pdf
- XSD: https://sie.se/sie5.xsd. Sample files: https://sie.se/wp-content/uploads/2020/07/Sample-files.zip
- The format is XML with English labels, subledgers, a fixed asset register and attached documents.
- **A signature is required:** "Varje program som skriver filer av typ SIE 5 ska skriva minst en elektronisk signatur och ska bifoga signaturernas certifikat i SIE-filen" (every program that writes files of type SIE 5 shall write at least one electronic signature and shall attach the signatures' certificates in the SIE file) (XMLDsig). The certificate may be self-signed. A bookkeeping order (bokföringsorder) needs no signature.
- SIE 4 is still the de facto standard that the SIE group itself describes. How widespread SIE 5 is today I have not been able to establish [EJ VERIFIERAT]. There is no legal requirement for SIE. SIE 4 is enough in practice.

### C3. Licence, approval and test tools [V]
- **Licence:**
  - Spec point 1.1: "Formatbeskrivningen är öppen för alla att använda." (The format description is open for everyone to use.)
  - sie.se: "…men enbart SIE-föreningens medlemmars programvaror kan bli godkända." (…but only the software of the SIE association's members can be approved.)
  - Spec point 3.2: approval "ges inte för andra som implementerar stöd för SIE" (is not given to others who implement support for SIE).
  - Point 3.5: the approval gives the right to use the SIE logotype with the stated types, for example "1, 2, 4, 4L".
  - There is no formal licence such as CC or similar in the document.
- **Calling oneself SIE-compatible:** spec ch. 2 requires that all mandatory records for the stated type are written. Logotype and approval require membership. The members are companies; the form of association for an OSS project is [EJ VERIFIERAT].
- **Test tools:** online test at https://sietest.sie.se/. Sample files: https://sie.se/wp-content/uploads/2024/01/SIE4-Exempelfil-Sample-file-1.zip and the SIE 5 samples above.

### C4. Open implementations [V via GitHub API]

| Project | Language | Licence | Remark |
|---|---|---|---|
| mfatgg/GnuCash-SIE4-export | Python | none stated | SIE4 export from a GnuCash database, last changed 2024 |
| idstam/jsisie | C# | MIT | SIE parser for .NET |
| blinfo/Sie4j | Java | GPL-3.0 | reads and writes, active 2026 |
| byrokrat/accounting | PHP | GPL-3.0 | SIE and more |
| barsoom/sie | Ruby | none in the GitHub metadata | parser and generator |
| johanwilfer/siephp | PHP | MIT | export, subset |
| magnusfroste/sie-parser | JS | MIT | |
| solidfox/sie-parser | Python | MIT | |
| JonasNorling/sie4parser | Python | none stated | |
| akeamc/sie4 | Rust | none stated | |

I found no C or C++ library. I have not reviewed the quality of the projects.

---

## D. VAT

### D1. Boxes, XML elements, API fields and BAS accounts
Boxes and elements: Skatteverket's service description (tjänstebeskrivning) for the VAT return API, section 4.1.1.3 [V]. The BAS column is **my own derivation from the account names in BAS 2026**. I have not found any official table BAS account → box. What the program suggests is in `se/data/vat/bas-2026.json`.

| Box | Name | XML element (eSKD) | API field | Typical BAS 2026 accounts |
|---|---|---|---|---|
| 05 | Sales subject to VAT | ForsMomsEjAnnan | momspliktigForsaljning | 3001, 3002, 3003, (3106) |
| 06 | Withdrawals subject to VAT | UttagMoms | momspliktigaUttag | withdrawal accounts (VAT 2612/2622/2632) |
| 07 | Profit margin taxation | UlagMargbesk | vinstmarginal | 3211 less 4211 (VAT 2616/2626/2636); a negative margin (3212, 4212) is reported as 0 |
| 08 | Rental income, voluntary tax liability | HyrinkomstFriv | hyresInkomst | VAT 2613/2623/2633 |
| 10–12 | Output VAT 25/12/6% | MomsUtgHog/Medel/Lag | momsForsaljningUtgaendeHog/Medel/Lag | 2610–2613, 2620–2623, 2630–2633 |
| 20 | Purchases of goods from the EU | InkopVaruAnnatEg | inkopVarorEU | 4515–4517, 4075–4077 |
| 21 | Purchases of services from the EU | InkopTjanstAnnatEg | inkopTjansterEU | 4535–4537 |
| 22 | Purchases of services from outside the EU | InkopTjanstUtomEg | inkopTjansterUtanforEU | 4531–4533 |
| 23 | Purchases of goods in Sweden, reverse charge | InkopVaruSverige | inkopVarorSE | 4415–4417, 4065–4067 |
| 24 | Purchases of services in Sweden, reverse charge | InkopTjanstSverige | inkopTjansterSE | 4425–4427 |
| 30–32 | Output VAT on purchases | MomsInkopUtgHog/Medel/Lag | momsInkopUtgaende… | 2614, 2624, 2634 |
| 35 | Goods to the EU | ForsVaruAnnatEg | forsaljningVarorEU | 3108 |
| 36 | Goods outside the EU | ForsVaruUtomEg | forsaljningVarorUtanforEU | 3105 |
| 37/38 | Triangular trade | InkopVaruMellan3p / ForsVaruMellan3p | inkopVaror3pHandel / forsaljningVaror3pHandel | – |
| 39 | Services to the EU (the main rule) | ForsTjSkskAnnatEg | forsaljningTjansterEU | 3308 |
| 40 | Other services abroad | ForsTjOvrUtomEg | ovrigForsaljningTjansterUtanforSE | 3305 |
| 41 | The purchaser liable for tax in Sweden | ForsKopareSkskSverige | forsaljningBskKopareSE | 3231 |
| 42 | Other sales | ForsOvrigt | momsfriForsaljning | 3004 and others |
| 48 | Input VAT | MomsIngAvdr | ingaendeMomsAvdrag | 2640–2649 |
| 49 | VAT to pay or to be refunded | MomsBetala | summaMoms | the contra entry goes to 2650 |
| 50 | Taxable amount on import | MomsUlagImport | import | 4545–4547, 4085–4087 |
| 60–62 | Output VAT on import | MomsImportUtgHog/Medel/Lag | momsImportUtgaende… | 2615, 2625, 2635 |

### D2. Skatteverket's API and the file alternative
**API Momsdeklaration (VAT return), version 1.0** [V].
- Service description (document version 1.5): https://www7.skatteverket.se/portal-wapi/open/apier-och-oppna-data/utvecklarportalen/v1/getFile/tjanstebeskrivning-momsdeklaration-v1-0/pdf/1.0.7/Tjanstebeskrivning-Momsdeklaration-v1.pdf
- General terms and conditions (allmänna villkor) (version 1.0, valid from 2025-11-20): https://www7.skatteverket.se/portal-wapi/open/apier-och-oppna-data/utvecklarportalen/v1/getFile/allmanna-villkor-momsdeklaration

**Operations:**
- Save a draft: `POST /utkast/{redovisare}/{period}`, where the period is given as YYYYMM and the reporting party (redovisare) with 12 digits.
- Check: `POST /kontrollera/{redovisare}/{period}`.
- Lock: `PUT /las/…`.
- Unlock, delete (`DELETE /utkast/…`), fetch (`GET` or `POST /utkast`).
- Fetch submitted information and fetch decided information.

**Signing:**
- It is not done through the API. "Det är alltså inte möjligt att skriva under direkt via API." (It is thus not possible to sign directly via the API.)
- The lock operation returns a deep link. Since August 2026 the link goes to Skatteverket's e-service "Skriv under digitalt" (sign digitally), where an authorised person logs in with an e-ID (e-legitimation) and can sign several drafts at the same time (the RSS feed of Utvecklarportalen, the developer portal, 2026-08-26).
- Drafts are removed after 30 days if nobody has worked on them.

**Authorisation for the end user:** authorised signatory (firmatecknare), tax return agent (deklarationsombud), the agent role "Momsdeklaration" or representative of simple partnerships (enkla bolag) and shipping partnerships (partrederier).

**Authentication (OAuth2):**
- Authorization Code Grant: client ID + client secret + organisation e-ID (organisationslegitimation, Expisoft) or e-ID.
- Client Credentials Grant: with an organisation e-ID.
- Every call also requires the APIgw client ID and secret and the header `skv_client_correlation_id`.
- The redirect URI must be pre-registered (format `https://domännamn[:port]/[resurs]`). The documentation's example uses `https://localhost/test`.
- Skatteverket writes about ACG: "används främst när den anropande programvaran är serverbaserad" (is used mainly when the calling software is server-based).
- Endpoints for organisation e-ID: `orgoauth2[.test].skatteverket.se`. For e-ID: `peroauth2[.test].skatteverket.se`. The refresh token is valid for 65 minutes.
- Source: https://www.skatteverket.se/omoss/digitalasamarbeten/borjaanvandaapier/authorizationcodegrantacg.4.96cca41179bad4b1aa8f05.html [V]

**Test environment:** a "komplett testtjänst" (complete test service) (sandbox) with dynamic test data. Keys are ordered through a form, but the terms of use must be accepted.

**Conditions for production** (general terms and conditions, clause 4.1):
- An agreement with Skatteverket is required.
- "Programvaruföretaget" (the software company) must be registered in the register of limited companies or the trade register, registered for VAT and approved for F-skatt (F-tax). It "kan även vara enskild näringsidkare" (can also be a sole trader) with F- or FA-skatt and VAT registration.
- No debts with Kronofogden (the Swedish Enforcement Authority).
- Personal data that is received must be processed in an environment within the EU/EEA (clause 4.2).
- The users must be informed that the obligation to provide information is fulfilled only when the return has been signed (clause 5).
- Skatteverket may check compliance and suspend the software company (clauses 6 and 12).

**Alternative without an agreement – file upload:** in the e-service "Lämna momsdeklaration" (file a VAT return) there is the option "Deklarera via fil" (file by means of a file), where the file must be XML. https://www.skatteverket.se/sdginstruktioner/howtouseoureservicefilevatreturn.4.7da1d2e118be03f8e4fc83.html [V]
- **The format of the file** (read 2026-12-17) [V]: https://www.skatteverket.se/foretag/moms/deklareramoms/lamnamomsdeklarationviafilietjansten.4.2fb39afe18dabf1e4d223cc.html
  - `<?xml version="1.0" encoding="ISO-8859-1"?>`, then `<eSKDUpload Version="6.0">` with `<OrgNr>` (xxxxxx-xxxx) and `<Moms>`. **No DOCTYPE.** The one that Microsoft's documentation gives points to a DTD that answers 404.
  - In `<Moms>`: `<Period>` (YYYYMM: the month, the last month of the quarter, or the last month of the tax year), the boxes of D1, `<MomsBetala>` and `<TextUpplysningMoms>` (at most 300 characters).
  - The order of the page's table: 05–08, 10–12, 20–24, 30–32, 35–42, 50, 60–62, 48, 49, the text. Some of the page's own examples have another order, so whether the order matters is not settled [EJ VERIFIERAT].
  - Amounts are whole kronor. `MomsBetala` is always there (0 if there is nothing to report), without a sign when there is VAT to pay and with a minus sign directly before the digits when there is VAT to be refunded. Boxes without an amount are left out.
  - A file with an error in its format is not taken. One that is wrong in substance is saved but cannot be signed. A correction is a new file with the whole return for the same period.
- **Öre:** amounts of tax are given in whole kronor "så att öretal faller bort" (the öre are dropped), SFF (2011:1261) ch. 22 § 1 [V]. For taxable amounts I have found no explicit rule.
- **What goes in box 42** [V]: sales that are exempt and belong in no other box, e.g. letting of property without VAT, and also insurance compensation and grants that are not payment for goods or services. https://www.skatteverket.se/foretag/moms/deklareramoms/fyllaimomsdeklarationen.4.3a2a542410ab40a421c80004214.html

### D3. Accounting periods and due dates [V]
Source: https://www.skatteverket.se/foretag/moms/deklareramoms/narskajagdeklareramoms.4.6d02084411db6e252fe80008988.html

**Periods by taxable amount:**
- At most SEK 1 million: full year, alternatively quarter or month.
- At most SEK 40 million: quarter, alternatively month.
- Above SEK 40 million: month.

**Due dates:**
- **Quarter:** the 12th of the second month after the period; in August the 17th.
- **Month, at most SEK 40 million:** the 12th of the second month after the period; in January and August the 17th.
- **Month, above SEK 40 million:** the 26th of the month after the period; in December the 27th.
- **Full year, sole trader without EU trade:** 12 May the year after (26 June with byråanstånd, the deferral for clients of accounting firms).
- **Full year, sole trader with EU trade:** 26 February.
- **Full year, limited company without EU trade:** in connection with the income tax return according to Skatteverket's table. Example: fiscal years ending September–December give 12 July on paper and 17 August digitally.
- **Late filing fee:** SEK 625.

---

## E. Income tax return

### E1. INK2 with INK2R and INK2S, NE to INK1, and the SRU file format [V]
Sources:
- Technical information on file transfer (replaces SKV 269 from 2024-01-01): https://www.skatteverket.se/foretag/inkomstdeklaration/forredovisningsbyraer/tekniskinformationomfiloverforing.4.13948c0e18e810bfa0cca8.html
- The zip file "Nyheter from beskattningsperiod 2026P4" (news from taxation period 2026P4) (document changed 2026-11-09): https://www.skatteverket.se/download/18.5fb2fa71a0b0adb74a564b/1794382662598/_Nyheter_from_beskattningsperiod_2026P4.zip

**The contents of the zip file:**
- field name tables per form: `INK2_`, `INK2R_`, `INK2S_SKV2002-34-01-26-04.xls`, `NE_SKV2161-14-02-26-02.xls`, `INK1_…`, `N3A`, `N8`, `T1`, `T2`, `K10` and others
- `Vardeforrad_2027.xls`, `Filexempel.xlsx`
- a PDF with pictures of the forms and field names

**Form blocks:** INK2-2026P4, INK2R-2026P4 (pages 2–3, räkenskapsschema, the schedule of accounts), INK2S-2026P4 (page 4, tax adjustments), NE-2026P4 (pages 1–2) and INK1-2026P4. INK1 and INK2 are filed as *drafts* which must then be signed on "Mina sidor" (My pages).

**File format:**
- Two files: `INFO.SRU` (alternatively `INFOSRU`) and `BLANKETTER.SRU`.
- Character encoding **ISO 8859-1**, at most 5.0 MB.
- Every record is written `#POST<WS>värde<LF>`. Amounts without a sign and without leading zeros; negative amounts with "-". Personal identity numbers and organisation numbers with 12 digits (organisation numbers with the prefix 16).
- **INFO.SRU, in fixed order:**
  `#DATABESKRIVNING_START`, `#PRODUKT SRU`, (`#MEDIAID`), (`#SKAPAD`), (`#PROGRAM`), `#FILNAMN BLANKETTER.SRU`, `#DATABESKRIVNING_SLUT`, `#MEDIELEV_START`, `#ORGNR`, `#NAMN`, (`#ADRESS`), `#POSTNR`, `#POSTORT`, (`#AVDELNING`/`#KONTAKT`/`#EMAIL`/`#TELEFON`/`#FAX`), `#MEDIELEV_SLUT`
- **BLANKETTER.SRU, per form block:**
  `#BLANKETT <typ>`, `#IDENTITET <orgnr> <datum> [tid]`, (`#NAMN`), `#UPPGIFT <fältkod> <värde>`…, at most one `#SYSTEMINFO`, `#BLANKETTSLUT`, and last in the file `#FIL_SLUT`.
- **Errors:**
  - Level 1 rejects the whole transmission.
  - Level 2 rejects individual blocks.
  - A later date of production replaces an earlier one.
  - Corrections must be filed as complete form blocks.
- Login with e-ID. Test files can be submitted about a month before production opens.
- **Important:** an income tax return sent by file transfer counts as filed only when it has been signed on Mina sidor. Appendices count as filed immediately.

### E2. API or file transfer
**API Inkomstdeklaration 2–4 (income tax return 2–4), version 1.0** (service description 1.02, 2025-10-24) [V]. https://www7.skatteverket.se/portal-wapi/open/apier-och-oppna-data/utvecklarportalen/v1/getFile/tjanstebeskrivning-inkomstdeklaration2-4-v1-02
- **Operations:**
  - File an income tax return to the company's own space (eget utrymme). The material submitted is **XBRL** according to the taxonomy on taxonomier.se, packed in JSON, at most 1 MB. The response contains a deep link to "Granska och skicka in" (review and submit) on Mina sidor.
  - Fetch a pre-filled income tax return, as SRU or PDF.
  - Fetch status.
- **Authorisation:** no agent authorisation is required to file to the company's own space, but signing and fetching require an agent role.
- Supported from tax return period 2020P4 for INK2.
- The general terms and conditions (version 1.0, from 2025-05-15) have the same requirements on the software company as the VAT terms: registration, F- or FA-skatt, sole trader permitted.

**API Inkomstdeklaration 1:** is included in Skatteverket's list of authorisation flows per API (ACG and CCG). https://www.skatteverket.se/omoss/digitalasamarbeten/borjaanvandaapier/auktorisationsflodenperapi.4.7da1d2e118be03f8e4f8246.html [V]. I could not fetch the service description, so whether the API covers the NE appendix is [EJ VERIFIERAT].

**Without an agreement:** the e-service **Filöverföring** (file transfer) with SRU files for INK1, INK2 and appendices (according to E1). It requires only an e-ID.

### E3. Rättslig vägledning (Skatteverket's legal guidance), page 3205
The page https://www4.skatteverket.se/rattsligvagledning/edition/2026.14/3205.html could not be read.
- curl and WebFetch gave "Request Rejected" and "Please enable JavaScript" respectively.
- Rendering via TinyFish gave empty content.
- The Wayback Machine had no saved copies.

What the page is about and what conclusions Skatteverket draws there: **[EJ VERIFIERAT]**. I am not guessing. It needs to be opened manually in an ordinary web browser.

---

## F. Annual report to Bolagsverket

### F1. Who can file digitally, and is it mandatory?
- Bolagsverket (the page updated 2026-07-27): "det för närvarande endast är **aktiebolag** som kan lämna in årsredovisningen, och när så krävs revisionsberättelsen, digitalt." (at present it is only **limited companies** that can file the annual report, and when so required the auditor's report, digitally.) It requires a program or a service that supports digital filing. https://bolagsverket.se/sjalvservice/etjanster/lamnainarsredovisningendigitalt.1663.html [V]
- Economic associations file on paper for fiscal year 2026 too, according to a news item of 2026-08-28 [V].
- **Obligation:** a memorandum from December 2022 proposed mandatory digital filing [V, https://www.regeringen.se/contentassets/d80917262ab14de5bbff617fcbda2b2c/digital-ingivning-av-arsredovisningar.pdf]. Secondary sources say that the proposal has not been carried out and that filing on paper is still permitted [S]. That no legal requirement has been decided is **[EJ VERIFIERAT against SFS]**, but Bolagsverket's own wording suggests that digital filing is voluntary.
- A sole trader files no annual report with Bolagsverket. The taxonomies for "Årsbokslut" (annual accounts) and "Förenklat årsbokslut" (simplified annual accounts) have the status "okänd" (unknown), that is, none is planned.

### F2. Format and taxonomies [V]
The format is **Inline XBRL (iXBRL, XHTML)** with an instance document. Taxonomies with status FINAL (https://www.taxonomier.se/taxonomier-info-final.html):

| Taxonomy | Versions |
|---|---|
| Annual report K2 for limited companies | 2024-09-12, 2021-10-31 (also economic associations, HB/KB (trading and limited partnerships) and branches 2024-09-12) |
| Annual report K3 for limited companies | 2021-10-31, 2020-12-01 |
| Consolidated accounts K3 | 2021-10-31, 2020-12-01 |
| Auditor's report for limited companies (with or without a group) | 2020-12-01 (and 2017-09-30) |
| Certificate of adoption (fastställelseintyg) for the annual report and consolidated accounts | 2020-12-01; ESEF 2022-09-01 |
| Extended information | 2017-09-30 |
| INK3/INK4 | 2026-08-31 (INK2: the version number was not visible on the page) |

- Whether a K2 taxonomy adapted to the K2 changes of 2026 is on the way: [EJ VERIFIERAT].
- **Examples:** https://www.taxonomier.se/taxonomier-k2-exempel.html. Bolagsverket's example 1 as XHTML, XBRL and PDF: https://xbrl.taxonomier.se/se/exempel/arsredovisning/exempel-1/arsredovisning-exempel-1.xhtml
- **Requirements on appearance** (https://bolagsverket.se/apierochoppnadata/lamnaforetagsinformation/apifordigitalinlamningavarsredovisningochrevisionsberattelse/forutsattningarvidinforandeavelektroniskaarsredovisningshandlingariinlinexbrlformat.5957.html):
  - The iXBRL file must give a "väl disponerad utskrift med sidbrytningar" (well laid out printout with page breaks) both in a web browser and as PDF in the test bench.
  - The visible content and the instance document must agree.
  - sign attributes, format attributes and the Transformation Registry must be used.
  - The examples show CSS for printing (`@media print`).
- **Bolagsverket's documents** (https://bolagsverket.se/apierochoppnadata/lamnaforetagsinformation/apifordigitalinlamningavarsredovisningochrevisionsberattelse/tekniskdokumentationfordigitalinlamningavarsredovisning.5937.html):
  - "Tekniskt ramverk" (technical framework) 1.2
  - "Teknisk guide" (technical guide) 3.6
  - "Anslutningsanvisningar" (connection instructions) 1.8
  - "Aviseringar" (notifications) 2.2
  - "Tillämpningsanvisning iXBRL" (application instructions for iXBRL) 1.8
  - "Kombinationer av taxonomirapporter" (combinations of taxonomy reports) 1.4

  I could not read the PDFs, because Bolagsverket shows a CAPTCHA for automated fetching. I did not try to get round it.

### F3. API, connection, signing and the architecture question
**API for filing digital annual reports, version 2.1** (Swagger 2.0) [V]. https://media.bolagsverket.se/diar/services/2.1/lamnaInArsredovisning-2.1.yaml
- Host `api.bolagsverket.se`, basePath `/lamna-in-arsredovisning/v2.1`.
- Operations:
  - `POST /skapa-inlamningtoken` (a call with personal identity number and organisation number)
  - `POST /kontrollera/{kontrolltoken}`
  - `POST /inlamning/{inlamningtoken}`: puts the annual report in the company's own space; "årsredovisningen ska skrivas under senare via webben" (the annual report is to be signed later via the web)
- Associated services (version 2025-02-13): annual report events 2.0, information 1.4, subscription 2.0, checksum 1.1, statistics 1.0.

**Signing:** the user uploads, states the personal identity number and e-mail address of a board member or the managing director, and that person "loggar in med sin e-legitimation, skriver under fastställelseintyget och skickar in" (logs in with their e-ID, signs the certificate of adoption and submits) in Bolagsverket's e-service [V].

**Authentication of the software:** whether it is done with a client certificate, and if so who issues it, is stated in the PDFs I could not read **[EJ VERIFIERAT]**.

**The connection process (the page updated 2026-09-02)** [V]. https://bolagsverket.se/apierochoppnadata/lamnaforetagsinformation/apifordigitalinlamningavarsredovisningochrevisionsberattelse/anslutningtilltjanstenlamnainarsredovisningendigitalt.5936.html
1. Test bench without an agreement. One's own public IP address must be opened in Bolagsverket's firewall.
2. Start-up meeting. **Fully booked for 2026**, with a queue for meetings in 2027 and invitations in February 2027 at the earliest.
3. Agreement: "Vi skriver endast avtal med **juridisk person** där verksamhetsbeskrivningen är relevant för uppdraget." (We only sign agreements with a **legal entity** whose description of business is relevant to the assignment.)
4. Review of test files, which "ofta tar flera månader" (often takes several months).
5. Production.

**Can a GPL desktop app where every user runs their own instance connect?**
- **Bolagsverket – no in practice:**
  - the agreement is only signed with a legal entity
  - the supplier is reviewed and approved
  - the supplier's IP addresses are put on an allowlist
  - an individual user's app is not an approved supplier

  Possible routes are a central service that a legal entity runs and that has been approved by Bolagsverket, or export to such a service, or filing on paper.
- **Skatteverket – the APIs require:**
  - an agreement with a "Programvaruföretag" (a limited company, a trading partnership or a sole trader with F-skatt and VAT registration)
  - **secret** OAuth keys (`client_secret` and the APIgw secret) and pre-registered redirect URIs
  - reception of personal data within the EU/EEA

  Secret keys cannot be in open source code or in distributed binaries.

  Two variants: (a) a central "broker" that is run by a legal entity, for example an association or a limited company, and that has the agreement and the keys, with GnuCash as the client; (b) that the users themselves, with their own limited company or their own sole-trader business with F-skatt and VAT registration, sign an agreement of their own and register their own keys and redirect URI. The terms do not exclude (b) in words, but whether Skatteverket accepts it is **[EJ VERIFIERAT]**.
- **Alternatives that work without an agreement today:**
  - **VAT:** XML upload in the e-service (the format is described in D2)
  - **income tax return:** SRU file transfer
  - **annual report:** paper
  - Signing always takes place at the authority with the user's own e-ID, so GnuCash does not need to be a BankID relying party.

### F4. Open tools for Swedish iXBRL
- **Arelle:** Apache 2.0, licence file "Copyright © 2011-present Workiva, Inc." [V]. Validates XBRL and iXBRL.
- **A ready-made Swedish iXBRL generator with an open licence:** I found none. The closest is digitalk2se/digitalk2-plugin (MIT, MCP plugin for K2). The generator must therefore be built from the taxonomy and the examples on taxonomier.se.

---

## G. Summary

### Prioritised list of requirements

**(i) Small limited company with K2**

*Required by law:*
1. Journal and general ledger with order of registration, period, voucher number, account coding and amount per entry (BFL 5:1, that is ch. 5 § 1; BFNAR 2.2–2.3).
2. **Locking and "posting" (bokföring)** that makes the entries immutable no later than the time limits in BFL 5:2 and BFNAR ch. 3.
3. **Correction only by a correction voucher**, with information on who and when and a mutual reference (BFL 5:5, 5:9, BFNAR 2.17–2.18, 5.15–5.16).
4. Unbroken voucher series that the system can check (BFNAR 5.9–5.10).
5. Voucher content according to BFL 5:7 and a link to supporting documents and attachments.
6. Processing history with dates of registration and a log of system changes (VAT rates, new accounts, versions) (BFL 5:11, BFNAR 9.16).
7. System documentation: export of the chart of accounts, of how accounts are summed to the closing of the books and of the samlingsplan; replaced versions are kept (BFNAR 9.2–9.4, 9.12).
8. Archive for seven years, printout on request, backup and export to a readable format (BFL ch. 7, BFNAR 8.2).
9. Fiscal years including a non-calendar and an extended year, opening balance and closing transactions (BFL ch. 3, 4:3, 5:3).
10. The ability to produce an annual report according to ÅRL and K2.

*Required in practice:*
- A BAS-compatible chart of accounts with versioning and migration between yearly editions (2025 → 2026: 113 new, 54 removed, 105 renamed accounts).
- VAT codes per account and a VAT report for boxes 05–62.
- SRU mapping per account for INK2R and INK2S.
- Export in SIE 4 (at least type 4E, preferably 1–3) and import of 4I.
- Export of the VAT return as XML and of the income tax return as SRU files.

*Good to have:* iXBRL for K2, SIE 5, API integration via a broker, dimensions and objects (SIE type 3), a fixed asset register (BFNAR ch. 4).

**(ii) Sole trader with simplified annual accounts (K1)**

*Required by law:* points 1–9 above. In addition:
- the cash method with posting of unpaid items at the end of the year (BFL 5:2, third paragraph)
- postponement according to BFNAR 3.7–3.9
- simplified annual accounts according to BFNAR 2006:1 with the 2026 changes (box B11, U1–U4 dropped)
- system documentation can be left out for a "simple system" (enkelt system) (BFNAR 9.5), but not if automatic account coding is used

*Required in practice:*
- NE mapping per account
- export of NE-2026P4 as SRU
- VAT return for the full year with due date 12 May
- a chart of accounts with equity for a sole trader (2010–2019 according to BAS)

*Good to have:* a K1 template corresponding to "BAS K1 Mini", SIE exchange with an accounting consultant.

### Legal and organisational blockers and possible ways round them

| Blocker | Possible route |
|---|---|
| **BAS licence** (the JSON licence is not compatible with the GPL; PDF and Excel have no licence) | Request written permission (clause 4.4, info@bas.se) for a GPL template. Alternatively: ship only structure, VAT codes and an import function that reads the user's own downloaded BAS xlsx at run time. Let lawyers assess whether numbers and names are protected. Raise the fact that GnuCash already has BAS 2019. |
| **BAS SRU mapping** (BAS's work, latest INK2 table 2024) | Build the mapping ourselves from Skatteverket's public field name tables (the zip file for 2026P4). The user confirms the SRU code per account. |
| **SIE approval and logotype** (members only) | Implement the whole spec and write "läser och skriver SIE typ 1–4 enligt 4C" (reads and writes SIE types 1–4 according to 4C) without the logotype. Validate against sietest.sie.se. Find out whether a project or an association can become a member [EJ VERIFIERAT]. |
| **Skatteverket's APIs** (agreement, secret keys, registered software company, EU/EEA) | (1) A file instead: VAT XML in the e-service and SRU via Filöverföring. (2) An optional broker that a legal entity runs with an agreement. (3) Ask Skatteverket (icc@skatteverket.se) whether users can register their own keys. |
| **The eSKD DTD unavailable** (404) | Not needed: Skatteverket's page describes the file, without a DOCTYPE (D2). Test against the e-service. |
| **Bolagsverket's API** (legal entities only, review for months, IP allowlist, queue until 2027) | Filing on paper (which still appears to be permitted), or export of iXBRL to an approved third-party service, or a legal entity of our own that goes through the connection process. |
| **Unknown authentication details at Bolagsverket** (client certificate?) | Read "Anslutningsanvisningar" 1.8 and "Tekniskt ramverk" 1.2 manually in a web browser (CAPTCHA). |
| **Rättslig vägledning 3205** unread | Open manually. |

### What I could not verify
- The content of Rättslig vägledning 3205.
- Whether the order of the elements in the VAT file matters (section D2); only an upload in the e-service can tell.
- How Bolagsverket's API authenticates the software.
- Whether digital filing with Bolagsverket has become mandatory through enacted law.
- How widespread SIE 5 is.
- The scope of the API for Inkomstdeklaration 1 (NE).
- How often BAS makes v2 revisions.
- Whether new K2 taxonomies for 2026 are on the way.
- Whether BAS lists are protected by copyright or catalogue protection.
