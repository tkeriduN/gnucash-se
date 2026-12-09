# Design 05 – serverarkitektur och mätning

Status: **utkast 2026-11-27** (steg 1 i [färdplanen](../fardplan.md)), kompletterat samma dag med mätningen
efter steg 2 (avsnitt 2.6). Arkitekturen är inte byggd. Gränsvärdena i avsnitt 7 är förslag som Isak fastställer.

## 1. Vad steget ska avgöra

Planen bygger servern runt GnuCash motor och låter en senare kontrollpunkt (K1) avgöra om motorn ska bytas
bakom API:t. Före det behövs svar på tre frågor:

1. Vad kostar motorn med en bok av realistisk storlek: laddtid, minne, tid per skrivning, tid per rapport?
2. Fungerar GnuCash SQL-backend (libdbi) mot PostgreSQL, och vad kostar den?
3. Håller beslutet att lägga all SE-data i bokens KVP, eller måste något flyttas?

Svaren styr vad steg 2 ("Motorn för server") ska göra och vilka gränser K1 mäts mot.

## 2. Mätningen (K0)

### 2.1 Metod

`se/tools/gcse-bench.cpp` är ett litet program som länkar motorn:

- `generate URI` bygger en bok i minnet och sparar den: 1 300 konton i en platt kontoplan (storleken hos en
  BAS-kontoplan; namnen är påhittade), ett antal hela räkenskapsår med verifikationer om två till fyra rader,
  varje månad låst med `gnc_se_lock_through()` och varje år utom det sista avslutat. De två sista månaderna
  lämnas öppna.
- `measure URI` öppnar boken och mäter: laddtid och minne, enskilda skrivningar (ny verifikation, ändrad text,
  nästa fakturanummer, namnbyte på ett konto, låsning av fyra veckor), läsningarna bakom rapporterna (saldo för
  alla konton, huvudbok och verifikationslista för ett räkenskapsår) och `gnc_se_verify()`.
- `selftest` gör båda med en liten bok i SQLite och körs som testet `test-gcse-bench`.

`util/se/bench-all` kör samma sak mot XML, SQLite och PostgreSQL, och `util/se/pg-env` startar en tillfällig
PostgreSQL-server i byggcontainern. Kommandon:

```sh
cd .build/future
../../util/se/future-env ../../util/se/pg-env ../../util/se/bench-all small   # eller full
```

**Två rättelser till avsnitt 2.2–2.5**, upptäckta under steg 2:

- Mätningarna där gjordes i standardbygget, som saknar byggtyp och därmed **kompilatoroptimering**. Tiderna
  för det som är beräkning i motorn (laddning, låsning, kontroll, rapportläsningar) är därför flera gånger
  för höga. Tiderna för databasskrivningar påverkas lite. Avsnitt 2.6 har mätningar i optimerat bygge.
- Raden "låsa fyra veckor" låser inte bara de verifikationer mätningen själv lägger till, utan också dem som
  bokgeneratorn lämnat öppna i de veckorna: ungefär 185 i den lilla boken och 790 i den stora. Den första
  versionen av det här dokumentet angav 30 respektive 20.

Miljö: utvecklingsservern (delad med annat), byggcontainern Ubuntu 26.04, PostgreSQL 18 med `fsync` på, allt på
samma disk, en processorkärna per mätning. Siffrorna är från en körning per storlek och ska läsas som
storleksordningar, inte som exakta värden. Skrivningarna är upprepade 30 gånger (liten bok) respektive 20
gånger (stor bok); tabellerna visar medianen.

### 2.2 Liten bok: 1 300 konton, 1 år, 2 000 verifikationer (6 000 rader)

| | XML | SQLite | PostgreSQL |
|---|---|---|---|
| Spara hela boken första gången | 0,2 s | 3,2 s | 8,5 s |
| Ladda | 0,6 s | 5,6 s | 1,5 s |
| Minne efter laddning | 34 MB | 50 MB | 45 MB |
| Ny verifikation | 0,5 ms | 51 ms | 13 ms |
| Ändra text på en verifikation | 0,2 ms | 14 ms | 3,5 ms |
| **Nästa fakturanummer** (bokens räknare) | 0,01 ms | **980 ms** | **1 640 ms** |
| **Byta namn på ett konto** (historikhändelse) | 0,1 ms | **1 140 ms** | **1 910 ms** |
| Låsa fyra veckor (ca 185 verifikationer) | 0,16 s | 4,4 s | 3,0 s |
| Saldo för alla konton | 0,7 ms | 0,9 ms | 0,7 ms |
| Huvudbok, ett år | 13 ms | 16 ms | 10 ms |
| Verifikationslista, ett år | 21 ms | 33 ms | 19 ms |
| `gnc_se_verify()` | 0,45 s | 0,60 s | 0,38 s |
| Minne efter mätningens ca 90 bokändringar | 39 MB | 235 MB | 353 MB |

XML skriver ingenting förrän hela filen sparas (0,23 s här), så dess skrivtider är bara minnesarbetet och
visar vad motorn själv kostar.

### 2.3 Stor bok: 1 300 konton, 5 år, 50 000 verifikationer (ca 150 000 rader)

| | XML | SQLite | PostgreSQL |
|---|---|---|---|
| Bygga boken i minnet, med 58 låsningar | 188 s | 189 s | 206 s |
| Spara hela boken första gången | 5,7 s | 81 s | 195 s |
| **Ladda** | 17 s | 83 s | **31 s** |
| **Minne efter laddning** | 176 MB | 496 MB | **444 MB** |
| Ny verifikation | 3,7 ms | 57 ms | 15 ms |
| Ändra text på en verifikation | 0,3 ms | 11 ms | 3,3 ms |
| **Nästa fakturanummer** (bokens räknare) | 0,01 ms | 1 380 ms | **1 820 ms** |
| **Byta namn på ett konto** (historikhändelse) | 0,3 ms | 1 440 ms | **2 080 ms** |
| **Låsa fyra veckor** (ca 790 verifikationer) | 0,9 s | 17 s | **8,3 s** |
| Saldo för alla konton, första gången | 1,1 s | 1,3 s | 1,1 s |
| Saldo för alla konton, därefter | 1 ms | 3 ms | 1 ms |
| Huvudbok, ett år (30 000 rader) | 111 ms | 147 ms | 131 ms |
| Verifikationslista, ett år (10 000 verifikationer) | 189 ms | 194 ms | 191 ms |
| **`gnc_se_verify()`** | 14 s | 15 s | **14 s** |
| Minne efter mätningens ca 40 bokändringar | 180 MB | 511 MB | 557 MB |
| Storlek på disk | 13 MB | 110 MB | 176 MB |

I PostgreSQL har boken 398 000 rader i tabellen `slots` (KVP), ungefär åtta per verifikation. 4 400 av dem
är SE-historiken i bokens egen KVP.

### 2.4 Samma bok utan lås, serier och historik

För att skilja motorns kostnad från SE-modulens gjordes samma bok en gång till med `--no-lock`, alltså som
vanlig GnuCash skulle ha den (54 000 rader i `slots` i stället för 398 000). Bara laddningen mättes.

| | XML | SQLite | PostgreSQL |
|---|---|---|---|
| Bygga boken i minnet | 85 s | 87 s | 83 s |
| Spara hela boken första gången | 3,6 s | 40 s | 83 s |
| Ladda | 12 s | 30 s | 12 s |
| Minne efter laddning | 129 MB | 371 MB | 322 MB |

Motorn själv står alltså för ungefär 12 s laddtid och 320 MB vid 50 000 verifikationer från PostgreSQL; SE:s
uppgifter på varje verifikation lägger till 19 s och 120 MB. Räknat per tusen verifikationer är det ungefär
0,25 s och 6 MB för motorn, och 0,4 s och 2,5 MB till för SE som den lagrar i dag.

### 2.5 Slutsatser

1. **Läsningarna är inget problem.** Rapporternas underlag tas fram på millisekunder ur minnet, oavsett lagring.
2. **Varje ändring av boken själv kostar en till två sekunder i SQL**, redan med en liten bok. Det gäller varje
   fakturanummer, varje historikhändelse och varje låsning. Orsaken är hur SQL-backenden lagrar KVP: varje
   nästlad ram är en egen grupp rader, och när ett objekt sparas raderas och skrivs alla dess ramar om, med en
   SELECT och en DELETE per ram (`libgnucash/backend/sql/gnc-slots-sql.cpp`, `gnc_sql_slots_delete()`).
   SE-historiken lägger en ram per konto i bokens KVP (`se/history/account/<guid>/…`), alltså 1 300 ramar, och
   en ram per händelse. Kostnaden växer med antalet konton och med historikens längd, inte med antalet
   verifikationer.
3. **En verifikation kostar flera databastransaktioner.** Transaktionen och varje rad sparas var för sig, var
   och en med egen COMMIT (och egen synkning till disk). Därav 51 ms i SQLite. Det är också ett korrekthetsfel
   för en server: en krasch mitt i lämnar en halv verifikation i databasen.
4. **Minnet växer vid varje bokändring i SQL** med ungefär 2–3,5 MB per gång i mätningen. I XML växer det inte,
   så det ligger i SQL-backenden eller libdbi. Orsaken är inte utredd. En bokvärd lever länge, så det måste
   bort eller förklaras (steg 2, med ASAN-bygge).
5. **Låsning och kontroll är dyra.** Att låsa 790 verifikationer tar 8,3 s mot PostgreSQL, drygt 10 ms per
   verifikation, och `gnc_se_verify()` tar 14 s. Dessutom går varje låsning igenom alla transaktioner i boken
   för att hitta de olåsta, vilket växer med boken och inte med det som låses.
6. **Laddtid och minne växer med boken**: 12 s och 320 MB från PostgreSQL vid 50 000 verifikationer redan
   utan SE. Med SE som det lagras i dag är det 31 s och 444 MB. En
   bok med 10 000 verifikationer hamnar enligt samma takt runt 2,5 s och 85 MB utan SE. Hela boken i minnet är
   motorns grundantagande och går inte att ändra med en krok.
7. **Vanliga skrivningar håller**: en ny verifikation tar 15 ms mot PostgreSQL (95:e percentilen 20 ms).

Beslutet 2026-11-27 var att SE-data får flyttas ur bokens KVP "om mätningen kräver det". **Mätningen kräver
det** för historikens läge per konto och för händelseloggen. Se avsnitt 6.

Punkt 6 styr hur bokvärdarna startas och hålls igång (4.1) och är, tillsammans med minnet, det som avgör
motorfrågan vid K1 (avsnitt 7).

### 2.6 Efter steg 2

Steg 2 ([design 06](06-motorn-for-server.md)) gjorde om SE:s lagring till platta nycklar, flyttade
behandlingshistoriken till egna tabeller, lät låsningen använda ett register över olåsta verifikationer och
rättade en minnesläcka i SQL-backenden.

**Samma mätning som 2.3 (ooptimerat bygge, 50 000 verifikationer, PostgreSQL), före och efter:**

| | Före (K0) | Efter steg 2 |
|---|---|---|
| Ladda | 31 s | 19 s |
| Nästa fakturanummer | 1 820 ms | 14 ms |
| Byta namn på ett konto | 2 080 ms | 24 ms |
| Låsa fyra veckor (ca 790 verifikationer) | 8,3 s | 2,9 s |
| Minne efter mätningens bokändringar | 557 MB | 463 MB |
| Databasens storlek | 176 MB | 136 MB |

**Optimerat bygge (`RelWithDebInfo`, `-O2`) efter steg 2, PostgreSQL.** Det här är siffrorna att jämföra
gränserna i avsnitt 7 med:

| | 10 000 verifikationer | 50 000 verifikationer |
|---|---|---|
| Ladda | 1,8 s | 7,9 s |
| Minne efter laddning | 108 MB | 456 MB |
| Minne sedan frigjort minne lämnats tillbaka till systemet | 83 MB | 336 MB |
| Ny verifikation, median / 95:e percentilen | 12 ms / 20 ms | 10 ms / 19 ms |
| Ändra text på en verifikation | 3,6 ms | 3,2 ms |
| Nästa fakturanummer | 11 ms | 10 ms |
| Byta namn på ett konto | 20 ms | 22 ms |
| Låsning, per verifikation | 3,3 ms (175 st på 0,58 s) | 2,7 ms (787 st på 2,2 s) |
| Saldo för alla konton, första gången / därefter | 34 ms / 0,3 ms | 0,42 s / 0,6 ms |
| Huvudbok, ett år | 10 ms | 49 ms |
| Verifikationslista, ett år | 6 ms | 33 ms |
| `gnc_se_verify()` | 0,63 s | 3,0 s |
| Databasens storlek | 35 MB | 135 MB |

Samma bok från XML: laddning 1,5 s respektive 6,9 s, och 50 MB respektive 165 MB. SQLite: laddning 2,2 s
respektive 11 s, ny verifikation 40 ms (varje sparning synkas till disk för sig), 117 MB respektive 530 MB.

Vad som återstår att förklara:

- **Minnet är två till tre gånger större från SQL än från XML** för samma bok, även sedan frigjort minne
  lämnats tillbaka. Under laddningen finns alla lästa rader i minnet samtidigt som objekten byggs av dem, och
  det som blir över är troligen utspritt (fragmenterat). Inte utrett.
- En ny verifikation i minnet tar 0,3 ms i den mellanstora boken och 1,2 ms i den stora. Något i motorns
  sparning växer alltså med boken. Det syns inte mot PostgreSQL, där databasskrivningen dominerar.
- Kontoplanen i mätningen används jämnt (avsnitt 8).

## 3. PostgreSQL genom libdbi

- **Fungerar:** spara, ladda och enskilda skrivningar går igenom mot PostgreSQL 18 med `libdbd-pgsql`, och
  upstreams `test-backend-dbi` går igenom med `TEST_PGSQL_URL` satt.
- **Motorn kan inte skapa en ny databas.** `error_handler<DbType::DBI_PGSQL>` i
  `libgnucash/backend/dbi/gnc-backend-dbi.cpp` känner igen "databasen finns inte" på att felmeddelandet
  *börjar* med `FATAL:  database`. Sedan PostgreSQL 14 börjar libpq:s meddelande med
  `connection to server at "…", port … failed: `, så villkoret slår aldrig till och försöket slutar med
  "Unable to connect". Det gäller även vanlig GnuCash. Servern skapar därför databasen själv (det ska den
  ändå göra, med rätt ägare och rättigheter) och öppnar den sedan som befintlig och tom.
- **Databasen sväller** av att tusentals rader raderas och skrivs om vid varje bokändring: 60 MB för den lilla
  boken efter mätningen. Det försvinner med åtgärderna i avsnitt 6.
- **Lösenordet står i URI:n** som motorn får. Bokvärden får URI:n från gatewayen över sin egen kanal; den
  loggas aldrig och står inte på kommandoraden.
- Inte prövat: återanslutning efter att servern har startats om eller anslutningen har legat vilande, och
  beteendet över nätverk i stället för på samma maskin.

## 4. Arkitektur

### 4.1 Processer

```
webbklient      CLI (gcse)      andra program
      \             |              /
       +---- HTTPS: REST + JSON, SSE ----+        TLS i en omvänd proxy (Caddy, nginx)
                    |
   gateway: inloggning, behörighet, företagsregister, kvoter
                    |   samma HTTP + JSON över Unix-socket
   bokvärd per företag: kommandolager -> motor + SE-vakt
                    |
   företagets databas (PostgreSQL eller SQLite) och underlagsfiler
```

**Bokvärden** är en process per öppet företag. Motorn har processglobalt tillstånd (aktuell session,
händelsehanterare, vakten, datumformat) och är inte trådsäker, så en bok per process är ett villkor, inte ett
val. Bokvärden har:

- en nätverkstråd (Boost.Asio) som tar emot HTTP på en Unix-socket eller på 127.0.0.1;
- **en motortråd** som ensam rör motorn och tar kommandon och frågor ur en kö, ett i taget.

All läsning går genom samma tråd. Mätningen visar att rapporternas läsningar tar millisekunder, så det håller;
en riktigt tung fråga blockerar ändå registreringen i det företaget, och det mäts vid K1.

**Gatewayen** är en autentiserande mellanhand. Den äger kontrolldatabasen (organisationer, användare,
sessioner, API-nycklar, roller, företagsregister), startar och stänger bokvärdarna (se "Uppstart och vila"
nedan), och skickar begäran vidare med betrodda huvuden: användare, roll, begärans-id. Bokvärden litar på huvudena därför att bara gatewayen når dess socket (filrättigheter), och
kontrollerar själv rollen mot varje kommando.

Gateway och bokvärd talar **samma HTTP + JSON** som klienterna. Det ger ett protokoll och en
OpenAPI-beskrivning, och lokalt läge är bokvärden ensam. Gatewayen kan därför byggas efter bokvärden
(steg 6 efter steg 4).

**Uppstart och vila.** Krav (Isak 2026-11-27): att servern tar en halv minut på sig att starta med en bok på
50 000 verifikationer är helt i sin ordning, men webbklienten får aldrig ta mer än 3 sekunder att starta,
oavsett bokens storlek. Laddningen av boken får alltså inte ligga i vägen för användaren:

- Gatewayen startar bokvärdarna **när servern startar**, inte när den första användaren kommer, och håller
  dem igång.
- En bokvärd stängs i vila bara om dess uppmätta laddtid är kort (riktvärde under 2 sekunder), så att nästa
  användare inte märker omstarten. Stora böcker ligger kvar i minnet. Det gör minnet per öppet företag till
  det som begränsar hur många företag en server rymmer (avsnitt 7).
- Webbklienten själv är statiska filer och är framme direkt. Om ett företags bokvärd ändå håller på att läsa
  in (efter en serverstart, en uppgradering eller en krasch) visar klienten det med förlopp i stället för att
  stå tom, och resten av klienten (företagslista, inställningar) fungerar under tiden.
- I lokalt läge är programstart och serverstart samma sak. Där är böckerna oftast små; för en stor bok visas
  samma förlopp.

**Lås och krasch.** Gatewayen håller ett eget lås per företag, så att två bokvärdar aldrig öppnar samma bok.
Motorns `gnclock`-rad ligger kvar efter en krasch; eftersom gatewayens lås är det som gäller öppnar bokvärden
med lås-brytning. En bokvärd som kraschar startas om vid nästa begäran, och klienterna får veta det genom
ändringsflödets epok (4.4).

**Lokalt läge** är en bokvärd med SQLite på 127.0.0.1: slumpad port, kontroll av `Host` och `Origin`, och en
engångskod vid start som webbläsaren byter mot en session. Utan de tre skulle vilken webbsida som helst kunna
anropa den lokala servern.

### 4.2 Kommandolagret

`se/core` är ett C++-bibliotek mellan HTTP-lagret och motorn. Det är här API:ts begrepp översätts till
motorns, och omvänt, så att motorn kan bytas utan att API:t ändras.

- **Kommandon** ändrar (skapa verifikation, lås till och med, rätta, lägg upp konto) och **frågor** läser
  (huvudbok, verifikationslista). Båda är typade strukturer med egna dataformat; ingenting ur motorn
  (`Transaction*`, KVP, GUID-typer) syns utanför lagret.
- **Validering före motorn.** En verifikation som inte balanserar nekas; motorns obalanskonto används inte. En
  transaktion som väl har skapats kan inte nekas säkert i vakten (lärdom från design 01), så allt som kan
  kontrolleras i förväg kontrolleras i förväg.
- **Ett kommando är en databastransaktion.** SQL-anslutningen stöder redan nästling: den första `BEGIN` blir
  en riktig transaktion och de inre blir `SAVEPOINT` (`gnc-dbisqlconnection.cpp`, `begin_transaction()`).
  Kommandolagret öppnar den yttre före kommandot och avslutar den efter. Då sparas allt eller inget, och det
  blir en synkning till disk per kommando i stället för en per objekt.
- **Fel mitt i ett kommando.** Databasen rullas tillbaka, men motorns minne kan inte rullas tillbaka som
  helhet. Bokvärden avslutar sig då och startas om från databasen. Det ska vara sällsynt, eftersom valideringen
  ligger före; när det händer kostar det en omladdning av företaget (upp till en halv minut för en stor bok),
  under vilken klienterna ser att företaget läses in.
- **Aktör.** Varje kommando bär den inloggade användaren. SE-modulen får en "aktuell aktör" som sätts före
  kommandot, så att alla historikhändelser får en signatur, även de som i dag saknar den (konton,
  momstabeller, inställningar).

### 4.3 Samtidighet

Motortråden serialiserar alla skrivningar inom ett företag. Det räcker för fakturaräknare och
verifikationsnumrering, förutsatt att numret tas i samma kommando som objektet det hör till.

Mellan användare gäller optimistisk samtidighet: varje resurs har en `ETag`, klienten skickar `If-Match` när
den ändrar, och servern svarar `412 Precondition Failed` om någon annan hann före. En ändring utan `If-Match`
nekas med `428`. ETag är en kontrollsumma av resursens innehåll, så ingen versionsräknare behöver lagras.

Verifikationernas ordning inom serien bygger i dag på registreringstid med sekundupplösning och GUID som
särskiljare. Med flera användare blir det godtyckligt, så varje registrering får ett löpnummer (`se/seq`) som
avgör ordningen.

### 4.4 Ändringsflöde

`GET …/events` är en SSE-ström per företag. Varje händelse har ett löpnummer och säger vilken resurs som
ändrades; klienten hämtar själv det nya innehållet. Löpnumret ligger i bokvärdens minne tillsammans med en
**epok** som byts när bokvärden startar. En klient som återansluter med `Last-Event-ID` från en gammal epok
får en `reset`-händelse och läser om det den visar.

### 4.5 API-principer

| Område | Val |
|---|---|
| Källa | `se/api/openapi.yaml` (OpenAPI 3.1). Webbklientens typer genereras ur den, och varje svar kontrolleras mot den i testerna |
| Adresser | `/api/v1/…`, resurser per företag under `/api/v1/companies/{company}/…`. Engelska namn i API:t, med ordlista mot de svenska begreppen |
| Version | Bara tillägg inom `v1`. Det som bryter får `v2` |
| Belopp | Decimaltal som sträng (`"1234.50"`) tillsammans med valutakod. Aldrig flyttal |
| Datum | Bokföringsdatum som `ÅÅÅÅ-MM-DD`. Tidpunkter enligt RFC 3339 i UTC |
| Identiteter | Ogenomskinliga strängar. Klienten ska inte tolka dem |
| Fel | `application/problem+json` (RFC 9457) med en stabil kod för programmet och en text för människan, på språket i `Accept-Language` |
| Ändringar | `ETag` och `If-Match` (4.3) |
| Omförsök | `Idempotency-Key` på anrop som skapar något, så att ett omsänt anrop inte ger två verifikationer |
| Listor | Sidindelning med markör (`limit`, `after`), aldrig hela boken i ett svar |
| Händelser | SSE (4.4) |
| Inloggning | Webb: sessionskaka (`HttpOnly`, `Secure`, `SameSite=Lax`) och CSRF-skydd på ändrande anrop. CLI och andra program: API-nyckel som `Authorization: Bearer` |

### 4.6 Lagring

| Vad | Var |
|---|---|
| Företagets bok | GnuCash SQL-backend: en PostgreSQL-databas per företag på server, en SQLite-fil lokalt. Vanlig GnuCash kan öppna den för granskning. XML är bara import och export |
| SE-data | Det mesta i KVP som i dag; händelseloggen och historikens läge per konto flyttas (avsnitt 6) |
| Underlag | Filer i en katalog per företag, namngivna efter sin SHA-256. Länken ligger på verifikationen. Underlag är räkenskapsinformation och hör till företaget, inte till kontrolldatabasen |
| Kontrolldatabas | Organisationer, användare, sessioner, API-nycklar, roller, företagsregister. SQLite först, PostgreSQL när SaaS-steget kommer. Begreppet organisation finns med från början |

### 4.7 Motorns globala tillstånd

- **Aktuell session.** Motorn frågar själv efter `gnc_get_current_session()` på flera ställen (`Scrub.cpp`,
  `gnc-optiondb.cpp`, `engine-helpers.c`), och funktionen skapar tyst en tom bok om ingen session är satt
  (`gnc-session.c`). Bokvärden sätter sin session med `gnc_set_current_session()` direkt efter laddningen och
  kontrollerar före varje kommando att den aktuella sessionens bok är bokvärdens.
- **Inställningar.** Motorn läser användarinställningar genom `gnc-prefs`. Utan en registrerad källa blir
  svaren noll och falskt. Bokvärden registrerar en egen källa med fasta värden, så att beteendet inte beror
  på maskinen.
- **Språk.** Historikens texter skrivs på processens språk. Bokvärden kör med ett fast språk per företag.

## 5. Säkerhet i korthet

- Gatewayen är den enda som exponeras. Bokvärdarna lyssnar bara på Unix-socket eller 127.0.0.1.
- Lösenord lagras med argon2id (libsodium). API-nycklar lagras som kontrollsummor och visas en gång.
- Behörighet avgörs av rättigheter per kommando; de fyra rollerna är fasta uppsättningar av rättigheter.
- Betrodda huvuden från en auth-proxy godtas bara när det är påslaget och bara från angivna adresser.
- Handskriven HTTP- och inloggningskod granskas särskilt (färdplanens risker); OIDC kommer i ett eget steg.
- Inloggningar och administrativa åtgärder loggas i kontrolldatabasen, skilt från bokföringens
  behandlingshistorik.

## 6. Vad steg 2 ska göra

Mätningen ger steg 2 ("Motorn för server") det här innehållet, i prioritetsordning:

1. **Kommandotransaktion**: en liten krok i SQL-backenden som låter kommandolagret öppna och avsluta en yttre
   transaktion. Löser slutsats 3 (atomicitet, och en diskskrivning per kommando).
2. **Historikens läge per konto och momstabell ut ur bokens KVP.** Läget läggs på kontot respektive
   momstabellen själv (ett värde per objekt i stället för en ram per objekt i boken). Löser huvuddelen av
   slutsats 2.
3. **Händelseloggen bakom ett lagringsgränssnitt i SE-modulen.** KVP blir kvar som lagring för XML; med SQL
   skrivs händelserna till en egen tabell i företagets databas, en rad per händelse. Kedjans senaste
   kontrollsumma ligger kvar i bokens KVP, så att en bok vars logg har ändrats eller tappats fortfarande
   avslöjas. Vanlig GnuCash ser då bokföringen men inte loggen.
4. **Låsning och kontroll som inte går igenom hela boken**: låsningen ska bara röra transaktionerna efter
   förra låsdatumet, och kontrollen ska kunna göras per serie och period. Löser slutsats 5.
5. **SE:s uppgifter per verifikation** (serie, period, nummer, kontrollsumma m.m., i dag åtta KVP-rader per
   verifikation) ses över: färre och plattare värden ger kortare laddtid och mindre minne (slutsats 6, SE:s
   del).
6. **Minnesökningen per bokändring** utreds med ASAN-bygge och mäts om efter punkt 2 och 3.
7. **Aktör per kommando, löpnummer per registrering (`se/seq`), fasta inställningar och fast språk** (4.2, 4.3,
   4.7).
8. Mätningen körs om med `bench-all` och förs in här.

Punkterna 2, 3 och 5 ändrar hur redan byggda funktioner lagrar sina data. Böcker som finns i dag är bara
testböcker, så någon omvandling av gamla böcker byggs inte.

Öppet inför steg 2: felhanteraren för PostgreSQL (avsnitt 3) kan rättas med en rad, men servern behöver inte
rättningen. Den lämnas tills vidare.

## 7. Gränsvärden för K1 (förslag)

K1 ligger efter gatewayen och före fakturorna. Mäts med `bench-all` vid 10 000 och 50 000 verifikationer plus
samtidiga klienter mot API:t.

| Mätvärde | Föreslagen gräns | Efter steg 2 (optimerat bygge, PostgreSQL) |
|---|---|---|
| Minne per öppet företag | högst 200 MB vid 10 000 verifikationer, 500 MB vid 50 000 | 108 MB respektive 456 MB (83 och 336 MB sedan frigjort minne lämnats tillbaka) |
| Webbklientens start mot en bokvärd som är igång (inloggning till första vy) | högst 3 s, oavsett bokstorlek | inte mätbart före API:t; läsningarna bakom vyerna tar under 0,1 s, den första saldoberäkningen 0,4 s i den stora boken |
| Serverstart: laddning av ett företag med 50 000 verifikationer | högst 30 s | 7,9 s |
| Skrivkommando, 95:e percentilen | högst 150 ms | ny verifikation 20 ms, bokändring 12–37 ms; låsning 2,7–3,3 ms per verifikation |
| Rapport, 95:e percentilen | högst 500 ms | huvudbok 54 ms, verifikationslista 36 ms |
| Köväntan med 20 samtidiga användare, 95:e percentilen | högst 100 ms | inte mätbart före API:t |
| Öppna företag per GB minne | mäts | – |
| Antal krokar i upstreamkod och tid per synk | mäts | – |

Med de här siffrorna klarar motorn alla föreslagna gränser som går att mäta i dag. Minnet vid 50 000
verifikationer ligger nära gränsen. En låsning av en hel månad i en stor bok (800 verifikationer) tar drygt
två sekunder; den är ett enda kommando och bör visas med förlopp snarare än mätas mot gränsen för vanliga
skrivningar.

Faller två eller fler gränser vid K1 byts motorn bakom API:t.

Utfallet står i avsnitt 7.1.

**Avgjort (Isak 2026-11-27):** laddtiden vid serverstart får vara en halv minut för 50 000 verifikationer.
Webbklientens start får aldrig överstiga 3 sekunder. Därför hålls bokvärdarna igång (4.1), och "kallstart"
är inte längre ett eget mått.

**Minnesgränsen (Isak 2026-11-27):** högst 200 MB vid 10 000 verifikationer och högst 500 MB vid 50 000
gäller som utgångsläge. Uppmätt efter steg 2: 108 MB respektive 456 MB.

### 7.1 Uppmätt vid K1 (2026-12-09)

Mätt genom gatewayen med `util/se/k1-measure` (optimerat bygge, samma böcker som i avsnitt 2, en gateway med
21 användare med var sin API-nyckel) och lastgeneratorn `se/tools/gcse-load.py`, en process per användare.
Scenarierna står i [design 11](11-gateway.md) avsnitt 12: S1 är 20 användare med i snitt 2 s paus (70 %
läsningar, 20 % skrivningar, 8 % rapporter, 2 % bokföringsplan), S3 är S1 medan någon kontrollerar bokföringen
och bokför en månad, S2 är 20 användare utan paus. Varje scenario gick i två minuter. Tiderna är i
millisekunder: "väntan" är hela tiden hos klienten, "kö" väntan på motortråden och "motor" tiden i motorn
(båda ur `Server-Timing`). Ett anrop som aldrig når motorn (`/health`) tog 0,2 ms (95:e percentilen 0,4 ms),
så gatewayens egen kostnad syns inte i siffrorna.

**Mot gränserna:**

| Mätvärde | Gräns | 10 000 verifikationer | 50 000 verifikationer |
|---|---|---|---|
| Minne per öppet företag (Rss efter last) | 200 MB / 500 MB | 114 MB (PostgreSQL), 123 MB (SQLite): klarar | 462 MB (PostgreSQL): klarar. 536 MB (SQLite): **över** |
| Webbklientens start, inloggning till första vy | 3 s | – | median 0,74 s, högst 0,94 s: klarar |
| Serverstart, laddning av ett företag | 30 s vid 50 000 | 1,7 s (PostgreSQL), 1,9 s (SQLite) | 7,1 s (PostgreSQL), 9,4 s (SQLite): klarar |
| Skrivkommando, 95:e percentilen (motortid) | 150 ms | 10 ms (PostgreSQL), 20 ms (SQLite): klarar | 11 ms, 19 ms: klarar |
| Rapport, 95:e percentilen (motortid) | 500 ms | saldobalans 65 ms, huvudbok för ett konto 1 ms: klarar | saldobalans 270 ms (PostgreSQL), 312 ms (SQLite): klarar |
| Köväntan med 20 användare (S1), 95:e percentilen | 100 ms | 40 ms (PostgreSQL), 42 ms (SQLite): klarar | **858 ms (PostgreSQL), 1 022 ms (SQLite): klarar inte** |
| Öppna företag per GB | mäts | 16–22 direkt efter start (SQLite, 5–20 företag, delat minne räknat en gång); i bruk ungefär 8 | ungefär 2 |
| Krokar i upstreamkod och tid per synk | mäts | steg 6 lade inte till någon krok i upstreams filer; ingen synk gjordes under steget, så tiden mättes inte | |

Webbklientens start mättes med `se/web/tests/k1/client-start.spec.ts` (nio omgångar, varje gång en webbläsare
som aldrig varit där) mot boken med 50 000 verifikationer i SQLite. I tiden ingår den halva sekund som
mätningen väntar på att nätverket ska tystna; sidan själv visades på 0,25 s, verifikationslistan på 0,42 s
och saldobalansen på 0,93 s efter klick.

**Alla tre scenarierna** (alla anrop utom de tunga; 50:e / 95:e / 99:e percentilen):

| Bok och lagring | Scenario | Anrop per sekund | Väntan | Kö | Motor |
|---|---|---|---|---|---|
| 10 000, PostgreSQL | S1 | 9,5 | 17 / 74 / 100 | 0 / 40 / 65 | 8 / 58 / 66 |
| | S3 | 9,4 | 20 / 95 / 566 | 0 / 57 / 500 | 8 / 61 / 70 |
| | S2 | 45,1 | 435 / 647 / 729 | 410 / 614 / 698 | 8 / 62 / 71 |
| 10 000, SQLite | S1 | 9,5 | 20 / 78 / 120 | 0 / 42 / 69 | 13 / 58 / 69 |
| | S3 | 9,5 | 18 / 81 / 129 | 0 / 45 / 85 | 12 / 57 / 68 |
| | S2 | 45,8 | 432 / 614 / 690 | 407 / 585 / 653 | 12 / 58 / 67 |
| 50 000, PostgreSQL | S1 | 7,9 | 284 / 995 / 1 405 | 200 / 858 / 1 265 | 9 / 275 / 297 |
| | S3 | 8,0 | 292 / 1 294 / 2 421 | 196 / 1 222 / 2 402 | 8 / 271 / 295 |
| | S2 | 10,8 | 1 811 / 2 603 / 3 010 | 1 736 / 2 535 / 2 878 | 9 / 276 / 301 |
| 50 000, SQLite | S1 | 7,6 | 390 / 1 162 / 1 523 | 254 / 1 022 / 1 411 | 14 / 299 / 337 |
| | S3 | 7,5 | 386 / 1 535 / 2 707 | 257 / 1 386 / 2 538 | 14 / 292 / 321 |
| | S2 | 10,5 | 1 840 / 2 791 / 3 140 | 1 731 / 2 692 / 3 026 | 14 / 282 / 310 |

Inget anrop nekades i någon körning. De tunga kommandona i S3: kontroll av bokföringen 0,4–0,5 s vid 10 000
verifikationer och 2,3–2,6 s vid 50 000; bokföring av en månad 0,5–1,0 s respektive 1,4–2,7 s. Medan ett
sådant kommando går väntar alla andra, vilket är vad 99:e percentilen i S3 visar.

**Varför kön blir lång i den stora boken.** Motortiden per slag av anrop (median, PostgreSQL):

| Anrop | 10 000 | 50 000 |
|---|---|---|
| Ny verifikation | 6 ms | 7 ms |
| En verifikation | 0,1 ms | 0,1 ms |
| Kontoplanen | 13 ms | 13 ms |
| Huvudbok för ett konto | 0,3 ms | 0,8 ms |
| Verifikationslista, en sida om 50 | 48 ms | **247 ms** |
| Saldobalans för ett år | 53 ms | **247 ms** |

Två anrop växer med bokens storlek, och de är vanliga: verifikationslistan är 30 % av anropen i S1. Vid åtta
anrop i sekunden upptar de tillsammans ungefär 70 % av företagets enda motortråd, och då uppstår kö. Orsaken
ligger i kommandolagret, inte i motorn: `Company::vouchers()` går igenom och sorterar bokens alla
verifikationer för varje sida (skulden står redan i design 07), och saldobalansen summerar alla rader vid
varje anrop. Det som motorn själv gör, att registrera, läsa en verifikation och läsa ett kontos rader, tar
lika lång tid i den stora boken som i den lilla.

**Avgjort (Isak 2026-12-09):** gränsen för köväntan döms mot S1; motorn behålls; de två genomsökningarna
åtgärdas som nästa arbete, före fakturorna, och S1 mäts sedan om på den stora boken. Förslaget som beslutet
följer:

1. **Gränsen 100 ms köväntan döms mot S1.** S2 (ingen paus alls) mättar en motortråd per definition, och S3
   visar vad ett tungt kommando kostar de andra.
2. **Motorn behålls.** En gräns faller klart (köväntan vid 50 000 verifikationer) och en hamnar strax över
   med SQLite (minnet, 536 MB mot 500), men det som fäller köväntan är två genomsökningar i kommandolagret,
   som skulle finnas kvar med vilken motor som helst bakom samma kod. Vid 10 000 verifikationer klaras alla
   gränser med marginal.
3. **De två genomsökningarna åtgärdas före fakturorna, och S1 mäts om på den stora boken:** ett sorterat
   register över verifikationerna som hålls aktuellt vid varje ändring (så att en sida kostar sin egen
   storlek), och saldon per konto som inte räknas om från början vid varje rapport. Om de två anropen kommer
   ned mot tio till tjugo millisekunder bör kön bli som i den mindre boken; det är en uppskattning och ska
   mätas, inte antas.
4. **Tunga kommandon** (kontrollen, bokföring av en stor månad) stoppar alla andra i ett par sekunder i en
   stor bok. Det behöver inte lösas nu, men kontrollen bör på sikt kunna köras utan att hålla kön.

**Det som är osäkert i mätningen:**

- En körning per scenario, på en delad server. Lastgeneratorn gick på samma maskin som servern (containern
  har fyra processorkärnor), så S2 visar maskinens tak lika mycket som serverns.
- Minnet direkt efter start i SQLite är inte tillförlitligt: bokvärden för den mindre boken visade 14 MB
  medan den större lästes in, vilket inte kan vara hela boken (troligen utväxlat minne). Efter S1 visade den
  123 MB. Tabellen använder därför värdena efter last. Av samma skäl är "företag per GB direkt efter start"
  en övre gräns; i bruk är det ungefär hälften.
- Böckerna är syntetiska med verifikationerna jämnt spridda över alla konton (avsnitt 8).
- Skrivningarna i mätningen är nya verifikationer. Ändring, rättelse och årsavslut mättes inte under last.

## 8. Kända begränsningar i mätningen

- En körning per storlek, på en delad server. Inga konfidensintervall. Två körningar av samma mätning har
  skilt upp till 30 % på enskilda rader (laddning 1,4 och 1,8 s för samma bok).
- Kontoplanen är platt och verifikationerna slumpade jämnt över alla konton. I verkliga böcker ligger de
  flesta raderna på några få konton (bank, moms, kundfordringar), och motorn räknar om ett kontos saldon när
  det får en ny rad. Skrivtiderna för en verklig bok kan därför vara högre än här; det mäts i steg 2 med en
  sned fördelning.
- Att bygga boken utan lås tog 85 s för 50 000 verifikationer, alltså 1,7 ms per verifikation i minnet. Varför
  så mycket är inte utrett.
- Inga fakturor, kunder eller underlag i boken.
- Allt på en maskin: nätverkets fördröjning mot en databasserver på annan maskin ingår inte.
- Mätprogrammet ändrar boken det mäter (lägger till verifikationer och låser dem).
