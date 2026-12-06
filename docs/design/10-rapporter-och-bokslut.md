# Design 10 – kontoplansmallar, rapporter och bokslut (steg 5b)

Status: godkänd plan 2026-12-06; byggs gren för gren. Det som är byggt står under "Som byggt" i varje
avsnitt. Föregås av [design 09](09-webbklient.md) (5a) och bygger på [design 07](07-kommandolager.md) och
[design 08](08-bokvard-och-api.md).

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

## 5. Sökning

`listVouchers` får `text` (verifikationens text och radernas), `voucher` ("A 12" eller "12") och `amount`.
Ett sökfält i verifikationslistan tolkar det skrivna som verifikationsnummer, belopp eller text.

## 6. Bokföra och rätta

- **Bokför** (`…/posting`): bokfört till och med, försenade verifikationer, datum, planen (serie, period,
  antal, första nummer), och en bekräftelse som säger att det inte går att ångra. Har något ändrats sedan
  planen visades (412) läses planen om.
- **Rättelse:** knappen Rätta på en bokförd verifikation (datum, anledning, och om en kopia att rätta till
  ska skapas). Verifikationssidan visar länkarna rättar, rättad av och ersätter, registreringstid och
  signatur.

## 7. Behandlingshistorik och kontroll

`order=desc` på `listHistory`; vyn visar senaste först. Knappen Kontrollera bokföringen (`books.verify`)
visar det kontrollen hittar, med länk till verifikationen.

## 8. Räkenskapsår

Lista (nyckel, första och sista dag, upplagt eller beräknat, avslutat av vem), lägg upp eller förläng,
verifikation för årets resultat, avsluta året med bekräftelse.

## 9. Inställningar

Företagets uppgifter (namn, organisationsnummer, standardserie, anståndsregel), serier, rapportuppställning.
Valuta, språk och räkenskapsårets början visas men ändras inte.

## 10. Det som inte ingår

K2-uppställning, årsredovisning, SRU och moms (stegen 8, 19, 21); PDF på servern (10); SIE (9, 12);
ändringsström i klienten (13); redigering av rapportuppställningar i gränssnittet; byte mellan BAS-årgångar
(20); full synk mot upstream.
