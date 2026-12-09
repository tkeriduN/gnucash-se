# Design 10 – kontoplansmallar, rapporter och bokslut (steg 5b)

Status: godkänd plan 2026-12-06; byggs gren för gren. Det som är byggt står under "Som byggt" i varje
avsnitt. Föregås av [design 09](09-web-client.md) (5a) och bygger på [design 07](07-command-layer.md) och
[design 08](08-book-host-and-api.md).

## 1. Vad steget bygger

Webbklienten får det som behövs för att föra en bok hela året: kontoplan ur en mall, huvudbok, saldobalans,
grundbok, balansrapport, resultatrapport, sökning, bokföring (lås), rättelse, behandlingshistorik med
kontroll, räkenskapsår med bokslutsomföring, och inställningar.

Beslut av Isak 2026-12-06:

- **Huvudboken** visas ett konto i taget och som hela boken i följd, konto för konto.
- Rapporterna heter **balansrapport** och **resultatrapport**. Orden balansräkning och resultaträkning
  används inte i programmet; de hör till årsredovisningen, som blir en egen modul.
- **BAS 2026 är grunden.** Kontomallarna för BAS 2026 är förval när ett företag läggs upp.
  Rapportuppställningarna för BAS är **data som hör till kontoplanen**, inte kod; ett företag med en annan
  kontoplan väljer en annan uppställning.
- Rapporterna visar som standard **bara bokförda** verifikationer; en växel tar med de preliminära.
- Med i steget: grundbok, sökning i verifikationer, utskriftsvänliga rapporter, jämförelse med föregående år.

Grenar, ovanpå varandra: `chore/bas-2026-from-upstream`, `feat/chart-templates`, `feat/report-ledger`,
`feat/report-statements`, `feat/voucher-search`, `feat/web-posting`, `feat/web-history`,
`feat/web-fiscal-years`, `feat/web-settings`.

## 2. Kontoplansmallar

### 2.1 Mallarna

Kontomallarna är GnuCash egna filer (`data/accounts/sv_SE/*.gnucash-xea`). BAS 2026 finns i tre utföranden:

| Id | Fil | Innehåll |
|---|---|---|
| `bas-2026-ab-k2` | `bas_2026_ab_k2.gnucash-xea` | aktiebolag som tillämpar K2 (1 280 konton) |
| `bas-2026-ef` | `bas_2026_ef.gnucash-xea` | enskild firma (1 164 konton) |
| `bas-2026` | `bas_2026.gnucash-xea` | hela kontoplanen (1 354 konton) |

I filerna är BAS tvåsiffriga kontogrupper rubrikkonton med nummer `10`, `19`, `20` … direkt under roten, och
de vanliga kontona ligger under dem. Kontoklasserna 1–8 finns inte som konton.

Vilka mallar som erbjuds står i **`se/data/charts.json`** (id, fil under kontomallskatalogen, titel på
svenska och engelska, förvald rapportuppställning). Filen installeras i `share/gnucash/se/` och läses av
bokvärden när den startar (`se/server/catalog.cpp`). En ny mall är en ny rad där, ingen ny kod.

### 2.2 Inläsning

`Company::load_chart(ChartSource)` läser en mall in i ett företag vars kontoplan är tom:

1. Mallen tolkas med motorns egen läsare, `gnc_read_example_account()` (biblioteket
   `gnc-backend-xml-utils`), före allt annat. En mall som inte går att läsa ändrar ingenting.
2. Inom ett kommando (en transaktion i lagringen) klonas varje konto, överordnat före underordnat, med
   `xaccCloneAccount()` och får företagets valuta.
3. Kontonummer är unika i kommandolagret. Har mallen samma nummer två gånger (2087 i hela BAS 2026) läses
   det första in och de övriga hoppas över och redovisas.
4. Inställningarna `chart-template` (mallens id) och `report-layout` (dess förvalda uppställning) sätts.

**Behandlingshistoriken.** Ett konto som läggs till ger normalt en händelse var. En mall på 1 300 konton
skulle ge 1 300 händelser, och lika många sparningar av boken. Motorn får därför
`gnc_se_history_hold()` och `gnc_se_history_release(book, text)`: under tiden antecknas inga konton ett och
ett, och när inläsningen är klar förs alla konton in som kända och **en** händelse skrivs: mallens id,
filens kontrollsumma (SHA-256), antalet konton och vilka nummer som hoppades över. Kontrollsumman gör att
det i efterhand går att visa exakt vilka konton som lästes in.

`Company::create()` med `NewCompany.chart` tolkar mallen innan lagringen skapas (en trasig mall skapar
inget företag), och läser sedan in den i det nyöppnade företaget på samma väg.

### 2.3 API, `gcse` och klienten

| Anrop | Rättighet | |
|---|---|---|
| `GET /chart-templates` | `accounts.read` | mallarna ur `charts.json`, titlar på serverns språk |
| `POST /companies/{company}/chart` | `accounts.write` | `{template}`; 409 `chart.not-empty` om kontoplanen har konton |

`gcse-server create --chart ID` lägger upp företaget med mallen; utan flaggan är kontoplanen tom.
`gcse chart list` och `gcse chart load ID`.

I klienten erbjuder sidan Kontoplan valet av mall när kontoplanen är tom, för den som får ändra den.

### 2.4 Som byggt (grenarna `chore/bas-2026-from-upstream` och `feat/chart-templates`)

- **BAS 2026** kom in som inplockade commits (rättningarna i de svenska mallarna och mall-laddaren ur
  `upstream/stable`, mallarna ur upstreamspårets gren), se
  [avvikelser](../deviations-from-upstream.md), "Plockat ur upstream i förväg". #2380 (kontomatchning) är inte
  plockad: den rör `gnucash/` och behövs inte, eftersom en mall läses in i en tom kontoplan.
- **Motorn:** `gnc_se_history_hold()` och `gnc_se_history_release(book, text)` (`gnc-se.cpp`). Händelsen
  har typen `account`.
- **Kommandolagret:** `ChartSource`, `ChartLoaded`, `Company::load_chart()`, `NewCompany.chart`,
  `data_directory()`. Mallens innehåll kontrolleras när filen läses (`read_template()`), alltså innan något
  företag skapas: en kontotyp som inte förs här eller ett konto utan namn ger `chart.template-invalid`, en
  fil som inte går att läsa eller ligger utanför mallkatalogen `chart.template-unreadable`. `gcse-core`
  länkar `gnc-backend-xml-utils`.
- **Bokvärden:** `se/data/charts.json` installeras i `share/gnucash/se/`; `se/server/catalog.hpp/.cpp` läser
  den vid start (`--data-dir` pekar ut en annan katalog; saknas filen finns inga mallar att erbjuda, är den
  trasig startar inte servern). `Config.catalog` och `Config.language`. `listChartTemplates` och `loadChart`
  (201 med `{template, accounts, skipped}`; okänd mall ger 422 `chart.template-unknown`). API:t har 42 anrop.
- **`gcse-server create --chart ID`**, `gcse chart list`, `gcse chart load ID`.
- **Klienten:** valet visas på sidan Kontoplan när kontoplanen är tom och användaren har `accounts.write`:
  radioknappar (tre val), förvalt det första, och knappen Läs in kontoplanen.
- **Mätt** (ooptimerat bygge, skapa företag och läsa in mallen): BAS 2026 för aktiebolag, 1 280 konton, tar
  ca 1 s i SQLite och 1,7 s i PostgreSQL; genom API:t in i ett befintligt företag 0,4 respektive 1,2 s.
- **Tester:** `test-gnc-se` (ett testfall till, 77), `test-gcse-core` (en liten testmall och en trasig i
  `se/core/test/data/`, kopierade till byggträdets mallkatalog under `se-test/`; de tre BAS-filerna läses in
  mot varje lagring; 34 testfall, 51 genom `pg-env`), `test-gcse-http`, `test-gcse-server`,
  `test-gcse-contract` (ett eget företag för mallen, även i PostgreSQL), `test-gcse-cli`, och
  `tests/e2e/chart.spec.ts`.
- **Hela BAS 2026** har kontonumret 2087 två gånger; det första läses in ("Bunden överkursfond"), och det
  andra redovisas som överhoppat i svaret och i behandlingshistoriken.

## 3. Huvudbok, saldobalans och grundbok

- **Filtret på bokförda:** rapportanropen får `posted`. Klienten skickar `posted=true` som förval och
  utelämnar det när växeln "Ta med preliminära" är på.
- **Huvudbokens rader** (`LedgerLine`) får det som BFNAR 2.2–2.3 kräver per post: serie, nummer,
  registreringsordning (`sequence`), registreringstid, om posten är bokförd, och motkonton. På ett konto i
  annan valuta också beloppet i kontots valuta.
- **Hela huvudboken:** `GET …/reports/general-ledger` ger alla konton med rörelse eller saldo i perioden, i
  kontoordning, vart och ett med ingående saldo, rader och utgående saldo. Sidindelat över raderna.
- **Grundboken:** `sort=entered` på verifikationslistan ger registreringsordning.
- I kommandolagret görs summeringen av en gemensam genomgång, `Impl::sum_splits(intervall, posted_only)`,
  som saldobalansen byggs om på och som balans- och resultatrapporten använder.
- **Vyerna** ligger under `…/reports/`: `ledger` (konto, period, ingående saldo, datum, ver.nr, text,
  motkonto, debet, kredit, saldo; varje rad länkar till verifikationen; föregående och nästa konto från
  tangentbordet; läget Alla konton), `trial-balance` och `journal`.
- **Utskrift:** en utskriftsstilmall gömmer skalet och reglagen, sätter rubrik (företag, rapport, period),
  upprepar tabellhuvudet och bryter sida mellan konton. PDF på servern kommer i steg 10.
- **Menyn** grupperas: Bokföring, Rapporter, Register, System.

### 3.1 Som byggt (gren `feat/report-ledger`)

- **Kommandolagret:** `Impl::account_ledger()` (ingående saldo, periodens debet och kredit, och raderna i
  datum- och registreringsordning; med filtret på bokförda) är den gemensamma genomgången för
  `trial_balance(from, to, posted_only)`, `ledger()` och nya `general_ledger()`. `LedgerLine` har `series`,
  `number`, `sequence`, `entered`, `posted`, `counter_accounts` (motkontonas nummer, sorterade) och
  `foreign_amount`; `Ledger` har periodens `debit` och `credit`. `VoucherQuery.by_entry` ger
  registreringsordning. (`sum_splits` över godtyckliga intervall kommer med balans- och resultatrapporten.)
- **Hela huvudboken:** markören är kontots plats i kontoplanen och hur många av dess rader som är givna
  (`12.500`). `limit` räknar rader över sidans konton; ett konto utan rörelser i perioden tar en rads plats.
  Ett konto vars rader inte ryms har `more`, och fortsätter på nästa sida med `continued`. Summorna gäller
  alltid hela perioden.
- **API:** `getGeneralLedger`, `posted` på de tre rapportanropen (`true` = bara bokförda; utelämnat eller
  `false` = allt), `sort=entered` på `listVouchers`. API:t har 43 anrop.
- **Klienten:** `src/lib/reports/period.ts` (perioden och växeln ligger i sidans adress, så att en rapport
  går att länka till och ladda om), `report-controls.svelte` (räkenskapsåren ur API:t, den här och förra
  månaden, eget intervall med datumfältens kortformer, växeln Ta med preliminära, Skriv ut),
  `ledger-table.svelte`, och vyerna under `src/routes/c/[company]/reports/`. I huvudboken byter
  Alt+PageUp och Alt+PageDown konto. Raderna hämtas 500 åt gången; "Läs in alla rader" hämtar resten inför
  en utskrift.
- **Utskrift:** `@media print` i `layout.css` och Tailwinds `print:`-klasser; sidofältet, sidhuvudet och
  reglagen göms, och rapporten får en rad som säger period och om preliminära är med.
- **Kontoplanens saldon** (sidan Kontoplan) räknar fortfarande allt som är registrerat, också preliminärt.
- **Fel som hittades:** layouten för ett företag öppnade företaget i en effekt som också läste företagets
  uppgifter, så att varje sida frågade servern efter företaget i en ändlös slinga (drygt 500 anrop per
  sekund) ända sedan 5a. Rättat (`untrack`), med ett test som lämnar fem vyer ifred och räknar anropen.

## 4. Balansrapport och resultatrapport

### 4.1 Uppställningar som data

En **rapportuppställning** är en fil, `se/data/report-layouts/<id>.json`, installerad bredvid `charts.json`.
Den beskriver för var och en av de två rapporterna ett träd av rubriker:

- Ett **löv** pekar ut konton, antingen med nummerintervall (`"accounts": ["10-13"]`: alla konton vars
  nummer börjar med 10, 11, 12 eller 13) eller med kontotyp (`"types": ["asset", "bank"]`).
- `"sign": "credit"` visar ett avsnitt med omvänt tecken (skulder, eget kapital, intäkter).
- `"headings": "chart"` lägger kontona under kontoplanens egna rubrikkonton (BAS tvåsiffriga grupper).
- En **summa** utan lista summerar allt ovanför sig (rörelseresultat, resultat efter finansiella poster,
  beräknat resultat).
- `"computed": "result"` i balansrapporten är periodens resultat, så att rapporten går jämnt upp.
- `"rest": true` är avsnittet **Övriga konton**: allt som inget löv pekar ut hamnar där. Saknar filen ett
  sådant avsnitt lägger kommandolagret till det. Inget konto med saldo faller någonsin utanför rapporten.

Två uppställningar följer med: `bas-2026` (BAS kontogrupper: 10–13, 14–19, 20, 21, 22, 23, 24–29; 30–39,
40–79 med undernivåer, 80–84, 88, 89) och `by-type` (efter kontotyp och kontoplanens egna rubriker, för
vilken kontoplan som helst). Om ett konto hör till balans- eller resultatrapporten avgörs alltid av
kontotypen; uppställningen avgör bara var i rapporten det står.

Företaget väljer uppställning med inställningen `report-layout`. Kontoplansmallen sätter förvalet.

### 4.2 Rapporterna

`GET …/reports/balance` och `…/reports/result` med `from`, `to`, `compare=previous-year`, `posted` och
`layout`. Svaret är kolumner och platta rader (rubrik, konto, summa, beräknad rad; med nivå).

| Rapport | Kolumner |
|---|---|
| Balansrapport | ingående balans, period, utgående balans; med jämförelse också utgående balans ett år tidigare |
| Resultatrapport | period, ackumulerat under räkenskapsåret; med jämförelse också samma två för året före |

Verifikationen för årets resultat (bokslutsomföringen) märks när den skapas, så att resultatrapporten kan
visa resultatet före omföringen också efter att den är gjord.

### 4.3 Som byggt (gren `feat/report-statements`)

- **Filformatet** (`se/data/report-layouts/bas-2026.json`, `by-type.json`): `format`, `id` (= filnamnet),
  `title` och listorna `balance` och `result`. En del är en av fem sorter, som avgörs av vilka nycklar den
  har: `children` (grupp), `accounts` eller `types` (konton), `rest`, `computed: "result"` och `total`.
  `sign: "credit"` gäller delen och allt under den. En okänd nyckel nekas, så att ett stavfel inte tyst
  ändrar en rapport.
- **Kontroll:** `gcse::check_layout()` (unika id, giltiga intervall och kontotyper, högst en restdel,
  resultatraden bara i balansrapporten). Bokvärden läser alla filer i `report-layouts/` vid start
  (`Catalog`) och startar inte med en uppställning som inte går att använda.
- **Kommandolagret:** `LayoutNode`, `ReportLayout`, `ReportQuery`, `Report` med `ReportColumn` och
  `ReportRow`; `Impl::sum_splits()` summerar varje konto över en uppsättning tidsspann i en genomgång;
  `Impl::report()` lägger ut rapporten. Ett konto ställs under den första del som pekar ut det. En rubrikrad
  bär summan av det som står under den. Kontoplanens egna rubrikkonton används som mellanrubriker när
  delen har `headings: "chart"` och kontona under delen har olika rubrikkonton (har alla samma, skulle
  rubriken sägas två gånger). Saknar uppställningen en restdel läggs "Övriga konton" till sist.
- **Balansrapporten** har alltid raden för resultatet som inte är omfört: summan av alla intäkts- och
  kostnadskonton fram till kolumnens datum, med omföringsverifikationerna medräknade. `difference` är
  summan av allt i varje kolumn och är noll när boken balanserar.
- **Resultatrapporten** räknar inte verifikationer märkta som bokslutsomföring
  (`gnc_se_trans_mark_result_transfer()`, nyckeln `se-result-transfer`). I BAS-uppställningen står
  kontona 8990–8999 efter summan Beräknat resultat, för den som har fört om resultatet för hand.
- **Jämförelsen** flyttar perioden ett år bakåt (`g_date_subtract_years`); den ackumulerade kolumnen börjar
  då vid början av det räkenskapsår som den flyttade perioden börjar i.
- **Företaget:** `report_layout` och `chart_template` i `Company`; `report_layout` i `CompanyChange`
  (422 `report-layout.unknown` för en uppställning som inte finns). Utan val, eller med ett val som inte
  längre finns, används `by-type`.
- **API:** `getBalanceReport`, `getResultReport` (`from`, `to`, `posted`, `compare=previous-year`,
  `layout`) och `listReportLayouts`. API:t har 46 anrop.
- **Klienten:** `statement.svelte` är båda vyerna. Växlarna Jämför med föregående år och Visa konton ligger
  i adressen med perioden. Valet av uppställning kommer med inställningarna (avsnitt 9).

## 5. Sökning

`listVouchers` får `text` (verifikationens text och radernas), `voucher` ("A 12" eller "12") och `amount`.
Ett sökfält i verifikationslistan tolkar det skrivna som verifikationsnummer, belopp eller text.

**Som byggt (gren `feat/voucher-search`).** `VoucherQuery.text` (skiftlägesokänsligt, i verifikationens text
eller en rads), `.voucher` (serie och nummer, eller bara nummer för alla serier; fel form ger
`voucher.number-invalid`) och `.amount` (en rad med det beloppet, debet eller kredit). De verkar
tillsammans med de övriga urvalen. I klienten tolkar `src/lib/vouchers/search.ts` fältet: `#12` är nummer
12 i vilken serie som helst; en serie och ett nummer (`A 12`, `A12`) är ett verifikationsnummer **bara om
serien finns i företaget**, så att "Faktura 12" och "Februari 1" söks som text; bara siffror är ett belopp;
allt annat är text. Under fältet står hur det skrivna tolkades. Sökningen ställs när fältet lämnas eller
med Enter. (På vägen rättades länken till en verifikation i listan: dess upplästa namn innehöll inte den
synliga texten, WCAG 2.5.3.)

## 6. Bokföra och rätta

- **Bokför** (`…/posting`): bokfört till och med, försenade verifikationer, datum, planen (serie, period,
  antal, första nummer), och en bekräftelse som säger att det inte går att ångra. Har något ändrats sedan
  planen visades (412) läses planen om.
- **Rättelse:** knappen Rätta på en bokförd verifikation (datum, anledning, och om en kopia att rätta till
  ska skapas). Verifikationssidan visar länkarna rättar, rättad av och ersätter, registreringstid och
  signatur.

### 6.1 Som byggt (`feat/web-posting`)

Ingen ändring i servern eller API:t: allt fanns sedan steg 4.

- **Bokför** (`routes/c/[company]/posting`): läget ur `GET …/lock` (bokfört till och med, försenade med
  antal kontanta och övriga och den äldstas datum). Den som har `posting.lock` får datumfältet (förval: sista
  dagen i föregående månad om den inte redan är bokförd; kortformerna från registreringen), knappen "Visa vad
  som bokförs" och planen ur `GET …/lock/plan` som tabell (serie, period, antal, första till sista nummer).
  Bokföringen görs med planens `plan_etag` efter en bekräftelsedialog där Avbryt har fokus. Svarar servern
  412 visas ett meddelande och den nya planen; inget bokförs förrän den är bekräftad. `lock.refused` visas med
  motorns egen anledning. Efteråt läses företaget om (`company.open`), så att översikten och registreringen
  ser det nya låsdatumet. Andra roller ser läget men inget att bokföra med, och menyvalet visas inte.
- **Rättelse** (`correction-dialog.svelte`): knappen Rätta visas på en bokförd verifikation för den som har
  `posting.correct`, och inte om verifikationen redan har en rättelse. Dialogen frågar efter datum (förval
  dagens), anledning (obligatorisk) och om en kopia att rätta till ska skapas. Fel på datumet (t.ex.
  `voucher.date-locked`) visas i fältet. Efteråt visas kopian om den skapades, annars rättelseverifikationen.
- **Verifikationssidan** visar registreringstid (i läsarens tid), och länkarna Rättar, Rättad av och
  Ersätter med den andra verifikationens nummer (eller "preliminär") och datum, samt anledning och signatur.
  Länkarna visas också ovanför redigeringen av en preliminär rättelse eller kopia. De pekade verifikationerna
  hämtas var för sig (högst tre anrop).
- **Översikten** visar en notis om försenade verifikationer och genvägar (ny verifikation, bokför, huvudbok,
  balansrapport, resultatrapport) efter vad rollen får göra.
- Avvikelse från planen: ingen. Inte gjort: en länk från originalet till kopian ("ersatt av"); API:t har
  bara pekaren åt andra hållet.
- Tester: `tests/e2e/posting.spec.ts` (5 testfall: översikten, bokföring från tangentbordet, föråldrad plan,
  rättelse med kopia, läsarrollen), med axe och skärmbilderna `overview-overdue`, `posting-plan`,
  `posting-confirm`, `correction-dialog`, `voucher-corrected`.

## 7. Behandlingshistorik och kontroll

`order=desc` på `listHistory`; vyn visar senaste först. Knappen Kontrollera bokföringen (`books.verify`)
visar det kontrollen hittar, med länk till verifikationen.

### 7.1 Som byggt (`feat/web-history`)

- **API:** `order` (`asc`, `desc`) på `listHistory`; markören fortsätter i den ordning den gavs i.
  `Company::history(limit, after, descending)`. Antalet anrop är oförändrat (46).
- **Vyn** (`routes/c/[company]/history`, menygruppen System, rättigheten `history.read`): tabell med nummer,
  tid (i läsarens tid), signatur, händelse och beskrivning, senaste först, 50 åt gången med "Visa fler"
  (fokus flyttas till den första nya raden). Händelsetypen (`lock`, `correction`, `account`, `settings`,
  `fiscal-year`, `template`, `tax-table`, `check`, `start`, `program`) visas med klientens ord; en okänd typ
  visas som den är. Beskrivningen är motorns text, på företagets språk, som den skrevs.
- **Kontrollen:** knappen Kontrollera bokföringen (`books.verify`) anropar `POST …/verify`. Resultatet visas
  ovanför tabellen och får fokus: antingen att inget hittades, eller en lista där varje fel har klientens text
  för koden, serie, period och nummer när de finns, och en länk till verifikationen när felet gäller en.
  Historiken läses om efteråt, eftersom det som hittas förs in där.
- Registreraren har inte `history.read` och ser inte menyvalet; läsaren ser historiken men inte kontrollen.
- Inte gjort: filter på händelsetyp eller tid, och `gcse history` har ingen flagga för omvänd ordning.
- Tester: `the_history_is_read_in_pages` (båda riktningarna), `test-gcse-http`, kontraktstestet;
  `tests/e2e/history.spec.ts` (3 testfall) med skärmbilderna `history` och `history-check`. Felen i
  kontrollens lista är inte provade i webbläsare (det går inte att åstadkomma dem genom API:t).

## 8. Räkenskapsår

Lista (nyckel, första och sista dag, upplagt eller beräknat, avslutat av vem), lägg upp eller förläng,
verifikation för årets resultat, avsluta året med bekräftelse.

### 8.1 Som byggt (`feat/web-fiscal-years`)

Ingen ändring i servern eller API:t.

- **Vyn** (`routes/c/[company]/fiscal-years`, menygruppen Register, rättigheten `fiscal-years.read`): tabell
  med år (nyckel), första och sista dag och läge (upplagt, avslutat och av vem). `GET …/fiscal-years` ger
  bara upplagda år; innan något år är upplagt säger sidan att åren räknas från dagen då räkenskapsåret
  börjar. (Ett år med `stored: false` skulle visas som "Beräknat" med knappen Lägg upp.)
- **Lägg upp** (`fiscal-years.write`): dialog med första och sista dag. Förslaget är året efter det senaste,
  eller, när inget år finns, det räkenskapsår som dagens datum ligger i. **Ändra sista dag** finns på det
  senast upplagda året så länge det inte är avslutat (första dagen är då låst i dialogen); det är samma anrop
  (`POST …/fiscal-years`). Motorns skäl visas vid nej (`fiscal-year.refused`), t.ex. längre än 18 månader.
- **Årets resultat:** på ett år som har tagit slut och inte är avslutat. Dialogen frågar efter resultatkonto
  (bara intäkts- och kostnadskonton erbjuds), konto för eget kapital (bara sådana) och text (förval "Årets
  resultat <år>"). Inga kontonummer är förvalda: det vore att hårdkoda en kontoplan. Efteråt visas en notis
  med länk till verifikationen, som är preliminär tills året avslutas.
- **Avsluta året:** bara på det äldsta år som inte är avslutat, och först när det har tagit slut (motorn
  kräver den ordningen). Bekräftelsedialog med Avbryt i fokus; efteråt sägs hur många verifikationer som
  bokfördes, och företaget läses om så att låsdatumet stämmer i resten av klienten.
- Tester: `tests/e2e/fiscal-years.spec.ts` (3 testfall: lägg upp och flytta sista dag, årets resultat och
  avslut, läsarrollen), skärmbilderna `fiscal-years` och `fiscal-year-result`.

## 9. Inställningar

Företagets uppgifter (namn, organisationsnummer, standardserie, anståndsregel), serier, rapportuppställning.
Valuta, språk och räkenskapsårets början visas men ändras inte.

### 9.1 Som byggt (`feat/web-settings`)

Ingen ändring i servern eller API:t.

- **Vyn** (`routes/c/[company]/settings`, menygruppen System, rättigheten `company.read`).
- **Företagets uppgifter** (`company.write`, alltså administratören): namn, organisationsnummer, serien som
  föreslås, anståndsregel (per månad eller kvartal) och rapportuppställning (ur `GET /report-layouts`).
  `PATCH /companies/{company}` skickas med `If-Match` och innehåller bara det som har ändrats. Svarar servern
  412 visas det som gäller nu och ett meddelande om att någon annan har ändrat under tiden; inget skrivs
  över. Efter sparning läses företaget om, så att namnet och låsreglerna stämmer i resten av klienten.
  Formuläret säger när det finns osparade ändringar och kan återställas. Andra roller ser uppgifterna som
  text.
- **Bestämt när bokföringen lades upp:** valuta, språk, räkenskapsårets början och kontoplansmallen visas
  utan att kunna ändras.
- **Verifikationsserier:** tabell (kod, beskrivning, numrering, vilken som föreslås) och dialogen Lägg till
  serie (kod, beskrivning, numrering per räkenskapsår eller löpande). Koden skrivs om till versaler.
  `series.exists` och `series.code-invalid` visas i fältet.
- Inte gjort: ändra eller ta bort en serie (API:t har inte det), och inställningar för användare och roller
  (gatewayens sak, steg 6).
- Tester: `tests/e2e/settings.spec.ts` (4 testfall: ny serie, ändrade uppgifter, ändring av någon annan under
  tiden, läsarrollen), skärmbilden `settings`.

## 10. Det som inte ingår

K2-uppställning, årsredovisning, SRU och moms (stegen 8, 19, 21); PDF på servern (10); SIE (9, 12);
ändringsström i klienten (13); redigering av rapportuppställningar i gränssnittet; byte mellan BAS-årgångar
(20); full synk mot upstream.
