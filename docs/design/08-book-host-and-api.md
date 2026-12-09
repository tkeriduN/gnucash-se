# Design 08 – bokvärden, API v1 och `gcse`

Status: **byggt 2026-12-03** (steg 4 i [färdplanen](../roadmap.md)). API:t är beskrivet i
[`se/api/openapi.yaml`](../../se/api/openapi.yaml) och kommandolagret är kompletterat för det (grenen
`feat/api-design`); bokvärden och kommandoradsklienten är byggda mot beskrivningen (grenen `feat/book-host`).
Avsnitt 9 säger var det som byggdes skiljer sig från skissen. Bygger på
[design 05](05-server-architecture.md), avsnitt 4–5, och [design 07](07-command-layer.md).

## 1. Vad steget bygger

| Del | Var | Vad |
|---|---|---|
| API v1 | `se/api/openapi.yaml` | Beskrivningen är källan: servern testas mot den, och webbklientens typer genereras ur den (steg 5) |
| Bokvärden | `se/server/`, programmet `gcse-server` | En process per öppet företag: HTTP runt `gcse::Company` |
| Kommandoradsklienten | `se/cli/`, programmet `gcse` | Talar med en bokvärd (senare gatewayen) genom API:t |

Beslut av Isak 2026-12-02: händelseströmmens serverdel byggs i det här steget; kontraktstesterna skrivs i
Python; serverns texter är på företagets språk, och klienterna kan översätta på felkoden.

## 2. API:t

### 2.1 Sökvägar

Allt som hör till ett företag ligger under `/api/v1/companies/{company}/…`. Bokvärden serverar de sökvägarna
själv och nekar ett annat företags id med 404; `GET /api/v1/companies` svarar med sitt enda företag. Gatewayen
(steg 6) blir då en ren mellanhand som väljer bokvärd efter id, utan att skriva om sökvägar, `Location` eller
händelseströmmen, och webbklienten slipper byta adresser när gatewayen kommer.

| Resurs | Anrop |
|---|---|
| `/health`, `/server`, `/openapi.yaml` | GET, utan inloggning |
| `/companies`, `/companies/{company}` | GET; GET, PATCH |
| `…/series` | GET, POST |
| `…/accounts`, `…/accounts/{account}` | GET, POST; GET, PATCH, DELETE |
| `…/vouchers`, `…/vouchers/{voucher}` | GET, POST; GET, PUT, DELETE |
| `…/vouchers/{voucher}/correction` | POST |
| `…/lock`, `…/lock/plan` | GET, POST; GET |
| `…/fiscal-years`, `…/fiscal-years/{year}/close`, `…/result-voucher` | GET, POST; POST; POST |
| `…/history`, `…/verify` | GET; POST |
| `…/reports/trial-balance`, `…/reports/ledger` | GET |
| `…/events` | GET (händelseström) |

31 anrop och 45 scheman. Namnen i API:t är engelska; ordlistan står i avsnitt 8.

### 2.2 Regler

| Område | Regel |
|---|---|
| Fältnamn | `snake_case` |
| Belopp | Decimaltal som text, aldrig JSON-tal. Ett tal som belopp nekas |
| Datum och tid | `ÅÅÅÅ-MM-DD`; tidpunkter RFC 3339 i UTC (`entered_at`, `at`) |
| Tomma värden | Ett värde som saknas utelämnas ur svaret (inget `""`, inget `null`). Därmed går `required` i beskrivningen att lita på |
| Okända fält | En begäran med ett fält som beskrivningen inte har nekas (`request.invalid`). Alla objekt har `additionalProperties: false` |
| Fel | `application/problem+json` (RFC 9457): `type`, `title`, `status`, `detail`, `code`, `field`, `request_id` |
| Versioner | Varje resurs som kan ändras har `etag` i svaret och som `ETag`-huvud. Ändring kräver `If-Match`: utan den 428, med en gammal 412 |
| Skapande | 201 med `Location`. `Idempotency-Key` är valfri; samma nyckel inom ett dygn ger det första svaret igen |
| Listor | `{items, next}`; `limit` och `after`. Kontoplanen och räkenskapsåren lämnas hela |
| Cache | `Cache-Control: no-store` på allt |

### 2.3 Statuskoder

| Status | När | Koder ur kommandolagret |
|---|---|---|
| 400 | begäran går inte att tolka | `request.invalid`, `cursor.invalid` |
| 401, 403 | inte inloggad; saknar rättighet | `auth.required`, `auth.forbidden` |
| 404 | resursen finns inte | `*.not-found` utan `field`, okänd sökväg, annat företag |
| 409 | läget tillåter det inte | `account.number-taken`, `account.in-use`, `account.has-children`, `series.exists`, `voucher.posted`, `voucher.not-posted`, `voucher.already-corrected`, `voucher.date-locked`, `voucher.refused`, `lock.refused`, `correction.refused`, `fiscal-year.refused`, `result.nothing-to-enter` |
| 412 | resursen har ändrats sedan den lästes | `conflict` (även en låsplan som inte längre gäller) |
| 422 | innehållet är fel | `date.invalid`, `amount.*`, `voucher.unbalanced`, `voucher.too-few-lines`, `voucher.zero-line`, `voucher.heading-account`, `voucher.unknown-series`, `voucher.foreign-amount-*`, `account.name-missing`, `account.type-unknown`, `account.parent-*`, `currency.unknown`, `series.code-invalid`, `series.period-type-unknown`, `company.name-missing`, `company.deferral-unknown`, `result.account-invalid`, och `*.not-found` med `field` (ett id i begäran som inte finns) |
| 428 | `If-Match` saknas | `precondition.required` |
| 503 | servern kan inte just nu | `company.loading`, `server.busy`, `reload-required`, `storage.failed` |

`*.not-found` betyder två saker i kommandolagret: resursen i adressen finns inte (404), eller ett id inne i
begäran pekar fel (422). Bokvärden skiljer dem på om felet har ett `field`.

### 2.4 Låsning

En låsning går inte att ångra. Klienten läser därför planen (`GET …/lock/plan?date=`), visar den, och skickar
planens `etag` med låsningen (`POST …/lock` med `{date, plan_etag}`). Har något tillkommit eller ändrats i
perioden sedan planen lästes svarar servern 412 och ingenting låses.

### 2.5 Händelseströmmen

`GET …/events` är en SSE-ström. Varje lyckat kommando ger en händelse `change` med de resurser det ändrade
(`{"resources": ["vouchers/…", "lock"]}`); klienten läser själv om dem. Händelsens `id` är en epok (ny varje
gång bokvärden startar) och ett löpnummer. En klient som kommer tillbaka med ett `Last-Event-ID` som servern
inte längre har får `reset` och läser om allt den visar. Hjärtslag var 25:e sekund. Webbklientens användning
(närvaro, konfliktvisning) byggs i steg 13.

## 3. Kompletteringar i kommandolagret (byggda)

Granskningen inför steget hittade luckor i `gcse::Company` som är täppta på grenen `feat/api-design`:

| Tillägg | Varför |
|---|---|
| `needs_reload()`, och att alla frågor och kommandon nekas när ett kommando har gått fel halvvägs | Tidigare nekades bara kommandona; frågorna skulle ha läst ur minnet det som databasen hade rullat tillbaka |
| `init_process({language, timezone})` | Sätter språket för motorns texter, tidszonen och datumformatet för processen. Historikens texter sparas för gott på det språket, så ett företag nekas i en process som kör ett annat språk än företagets |
| `open(uri, {break_lock})` | Efter en krasch ligger motorns lås kvar |
| `series()`, `add_series()` | Klienten kan inte välja serie utan dem. Serien som en bok har som standard utan att den står i listan förs in i listan först |
| `update_company()` | Namn, organisationsnummer, standardserie och anståndsregel gick bara att sätta när företaget skapades |
| `ledger(LedgerQuery)` i sidor | Ett år kan vara tiotusentals rader |
| `LockPlan.etag` och `lock_through(date, plan_etag)` | Avsnitt 2.4 |
| `result_voucher(…, text)` | Texten var hårdkodad på svenska i lagret |
| `verify()` för in fynden i behandlingshistoriken | Motorn hade funktionen, men den anropades inte |

Inställningar för `gnc-prefs` behöver ingen egen källa: utan registrerad källa svarar motorn med noll och
falskt, lika på alla maskiner, och servern länkar inte den del av GnuCash som läser användarens inställningar.

## 4. Bokvärden

### 4.1 Trådar

Huvudtråden är **motortråden**: den öppnar företaget och är den enda som anropar `gcse::Company`. En
**nätverkstråd** kör Asio. En begäran behandlas i två led:

1. På nätverkstråden: inloggning, rättighet, tolkning och kontroll av JSON. Resultatet är ett färdigt svar
   (vid fel) eller en funktion som tar företaget och ger ett svar.
2. Funktionen läggs i motortrådens kö, körs där, och svaret lämnas tillbaka till nätverkstråden.

Ogiltiga anrop når aldrig motorn. Kön har ett tak; över det svarar bokvärden 503 med `Retry-After`. Tiden i
kö och tiden i motorn mäts per anrop och lämnas i `Server-Timing`, vilket också ger mätvärdet "köväntan" inför
kontrollpunkten för motorn (design 05, avsnitt 7).

Nätverkstråden startar innan företaget är inläst: under laddningen svarar `/health` med `loading` och allt
annat med 503 `company.loading` (kravet att klienten aldrig ska stå utan svar, design 05, avsnitt 4.1).

### 4.2 Två sätt att lyssna

| | `unix:SÖKVÄG` | `127.0.0.1:PORT` |
|---|---|---|
| För | gatewayen | fristående körning, utveckling, tester |
| Vem anroparen är | betrodda huvuden (`X-GCSE-User`, `X-GCSE-Role`, `X-GCSE-Request-Id`), bara med `--trust-headers` | en hemlig token (`Authorization: Bearer`), jämförd i konstant tid; användare och roll ges när bokvärden startas |
| Skydd | socketfilen skapas med rättigheterna 0600; anroparens användar-id kontrolleras | bara loopback-adresser godtas; `Host` måste vara bokvärdens egen adress; främmande `Origin` nekas |

Lägena blandas inte: betrodda huvuden över TCP ger 400, inte tyst bortseende. Inga CORS-huvuden skickas.

### 4.3 Gränser

Huvud högst 16 KiB (431), kropp högst 1 MiB (413), tidsgränser för läsning och skrivning, högst 256
anslutningar och 64 händelseströmmar, ingen pipelining. En begäran med både `Content-Length` och
`Transfer-Encoding` nekas: det är den yta där en mellanhand och en server kan tolka samma begäran olika
(request smuggling). En kropp utan `Content-Type: application/json` nekas med 415.

### 4.4 Avstängning och fel

- **SIGTERM och SIGINT:** inga nya anslutningar, kön körs klart, företaget stängs (låset släpps), kod 0.
- **Företaget blir trasigt** (`needs_reload()`): allt utom `/health` svarar 503, och processen avslutas med kod
  3, som betyder "starta om mig". Den som startade bokvärden (gatewayen, eller en tjänstehanterare) gör det.
- **Lås efter en krasch:** `--break-lock`. Fristående används den av den som vet att ingen annan process har
  företaget; gatewayen äger låset per företag och ger flaggan själv.

### 4.5 Rättigheter

| Rättighet | Administratör | Redovisare | Registrerare | Läsare |
|---|---|---|---|---|
| `company.read`, `accounts.read`, `vouchers.read`, `fiscal-years.read`, `reports.read`, `events.read` | x | x | x | x |
| `vouchers.write` (registrera, ändra och ta bort preliminära) | x | x | x | |
| `accounts.write`, `templates.write`, `posting.lock`, `posting.correct`, `fiscal-years.write`, `books.verify` | x | x | | |
| `history.read` | x | x | | x |
| `company.write` (företagets uppgifter, serier) | x | | | |

Rollerna är fasta uppsättningar av rättigheter; egna roller kan läggas till senare utan att anropen ändras.
Varje anrop i ruttabellen har en rättighet, och ett test jämför hela matrisen mot en facittabell.

### 4.6 Uppstart

```
gcse-server create --name NAMN [--organisation-number NR] [--currency SEK]
                   [--fiscal-year-start MM-DD] [--language sv] [--timezone Europe/Stockholm]
gcse-server serve  --listen unix:SÖKVÄG | 127.0.0.1:PORT
                   [--trust-headers] [--connection-file FIL] [--user NAMN --role ROLL]
                   [--language sv] [--timezone Europe/Stockholm] [--break-lock]
                   [--heartbeat SEKUNDER] [--openapi FIL] [--quiet]
gcse-server routes [--json]
```

Lagringsadressen ges i miljövariabeln `GCSE_STORAGE_URI` eller i en fil (`--storage-uri-file`); på
kommandoraden (`--storage`) godtas bara en adress utan lösenord. När bokvärden lyssnar skriver den en rad JSON på standard ut
(adress, företag, epok). Token skrivs aldrig ut, bara till `--connection-file` (rättigheter 0600), där `gcse`
läser den. Loggen är rader av JSON utan kroppar, utan `Authorization` och utan lagringsadress.

Avslutningskoder: 0, 1 övrigt fel, 2 fel användning, 3 omstart krävs, 4 företaget är låst, 5 lagringen saknas,
finns redan eller är inte en SE-bok, 6 kan inte lyssna.

### 4.7 Kodens indelning

- **`gcse-http`**, en kärna utan Beast som går att testa utan nätverk: egna typer för begäran och svar, router
  (en tabell: metod, mall, rättighet, om `If-Match` krävs, om `Idempotency-Key` tas), problemsvar, villkor,
  idempotens, inloggning, rättigheter, JSON in och ut, rutterna, händelsejournalen.
- **Transporten:** lyssnare, anslutning (en mall, för TCP och för Unix-socket), motortråden, `main`.
- **`se/common/json.cpp`** är den enda fil som kompilerar Boost.JSON (header-only), delad med `gcse`. Inga nya
  rader behövs i upstreams CMake.

## 5. `gcse`

```
gcse [--server ADRESS] [--connection-file FIL] [--company ID] [--json] SUBSTANTIV VERB …
```

`gcse --help` listar alla kommandon med sina flaggor.

Underkommandon: `company show|set`, `account list|show|add|set|rm`,
`voucher list|show|add|set|rm|correct`, `series list|add`, `lock status|plan|run`,
`year list|add|close|result`, `history`, `verify`, `report trial-balance|ledger`, `events`, `server info`.

- Hittar servern genom flagga, sedan `GCSE_SERVER` och `GCSE_CONNECTION_FILE`, sedan
  `$XDG_RUNTIME_DIR/gcse/connection.json`. Token läses ur anslutningsfilen eller `GCSE_TOKEN`. Bara en
  server på den egna maskinen godtas (`http://127.0.0.1:PORT` eller `unix:SÖKVÄG`), eftersom token annars
  skulle gå oskyddad över nätet. Mot en Unix-socket som litar på sina anropare anger `--user` och `--role`
  vem som anropar.
- `gcse voucher add --date 2026-01-15 --text Hyra 5010:12000 1930:-12000`: kontonummer slås upp mot
  kontoplanen. Alternativt en hel verifikation som JSON på standard in.
- `set` och `rm` hämtar resursens `etag` och skickar `If-Match` själva. `lock run` läser planen, visar den och
  frågar innan den låser (`--yes` hoppar över frågan).
- `--json` skriver serverns svar oförändrat, så samma scheman gäller.
- Avslutningskoder: 0, 1 nekat, 2 fel användning, 3 ingen kontakt, 4 inte inloggad eller saknar rättighet,
  5 konflikt, 6 serverfel.

## 6. Test

| Lager | Hur |
|---|---|
| Beskrivningen själv | `se/api/test/check-openapi.py` (testet `test-gcse-openapi`): varje hänvisning leder någonstans, varje schema är giltigt, objekt nekar okända fält, fältnamnen är `snake_case`, det som skapar tar `Idempotency-Key`, det som ändrar tar `If-Match` |
| Kommandolagret | `test-gcse-core`: 13 testfall per lagring (SQLite, XML, och PostgreSQL genom `pg-env`), körda på svenska och svensk tid där systemet har språket |
| Kärnan `gcse-http` | gtest utan nätverk, mot ett riktigt företag i SQLite: routning, JSON med fel per fält, statuskoder, villkor, idempotens, rollmatrisen, token, `Host` och `Origin`, journalen |
| Hela bokvärden | Python (bara standardbiblioteket), kört av ctest: startar `gcse-server` och kör registrera, låsa, rätta, rapport, kontroll, omstart. SIGTERM, avbruten process och `--break-lock`. Råa anslutningar för gränserna |
| Kontrakt | Python med PyYAML och jsonschema: varje begäran och svar kontrolleras mot `openapi.yaml`; serverns rutter jämförs åt båda håll mot beskrivningen; testet faller om ett anrop i beskrivningen aldrig har körts |
| `gcse` | `test-gcse-cli`, samma testmiljö: ett helt räkenskapsår genom kommandona, utdata med `--json` mot scheman, avslutningskoder, hur servern hittas, Unix-socket |

Python-testerna hoppas över där paketen saknas (upstreams arbetsflöden), och kommandolagrets tester körs på
engelska där systemet saknar svenska språkfiler. Forkens eget arbetsflöde kräver båda delarna
(`GCSE_REQUIRE_CONTRACT`, `GCSE_REQUIRE_SV`).

## 7. Det som inte ingår, och skulder

- Webbläsarinloggning i lokalt läge (engångskod till kaka) och statiska filer: steg 5, byggt 2026-12-03
  ([design 09](09-web-client.md), avsnitt 3). API:t hade därmed 35 anrop, och har 40 sedan
  konteringsmallarna kom till (design 09, avsnitt 6.3).
- Konton, sessioner, API-nycklar, lås per företag, start och stopp av bokvärdar: steg 6.
- Närvaro och konfliktvisning i webbklienten: steg 13. Windows och macOS: steg 15.
- **Idempotens överlever inte en omstart.** Nycklarna ligger i minnet. En krasch mellan att ett kommando har
  sparats och att svaret har nått klienten kan ge en dubblerad preliminär verifikation, som går att ta bort.
- **Motorns nekanden har ingen delkod.** `lock.refused`, `correction.refused`, `fiscal-year.refused` och
  `voucher.refused` bär motorns text på företagets språk. En klient på ett annat språk kan inte översätta dem
  förrän SE-modulen lämnar en kod per orsak.
- **Språket kan inte bytas** för ett företag som har en historik; texterna där är skrivna för gott.
- **En motortråd:** en kontroll (upp till 3 s i en stor bok) eller en stor låsning (2 s) stoppar allt annat i
  företaget så länge. Mäts med `Server-Timing`.
- **Bokvärdens och kommandolagrets egna feltexter är på engelska.** Bara motorns texter (nekanden,
  behandlingshistoriken) är på företagets språk. Beslutet 2026-12-02 var att serverns texter är på företagets
  språk; det som återstår är att föra kommandolagrets och bokvärdens `detail`-texter genom gettext och
  översätta dem (`po/sv.po`). Klienterna kan redan översätta på `code`.
- **Avslutning med kod 3** (företaget måste läsas in igen) är byggd men inte provad som process: inget test
  kan i dag få ett företag i SQLite att gå sönder på beställning. Kärnans del (`set_broken`, 503) är testad.
- **`--openapi` pekar som standard in i källträdet.** GnuCash SE installeras inte än; paketeringen (steg 15)
  ger filen en plats.

## 8. Ordlista

| API | Svenska |
|---|---|
| company | företag |
| account, chart of accounts | konto, kontoplan |
| voucher, line | verifikation, rad |
| series | verifikationsserie |
| posted, preliminary | bokförd (låst och numrerad), preliminär |
| lock, lock plan | låsning ("bokför till och med"), plan för låsningen |
| correction, replacement | rättelseverifikation, ersättande verifikation |
| fiscal year, result voucher | räkenskapsår, verifikation för årets resultat |
| history, event | behandlingshistorik, händelse |
| verify, issue | kontroll, avvikelse |
| trial balance, ledger | saldobalans, huvudbok |
| deferral | senareläggning av bokföringen (50 dagar efter månadens eller kvartalets slut) |

## 9. Som byggt (2026-12-03)

API:t är oförändrat mot gren A, med en rättelse i beskrivningen: `Problem.detail` hade en beskrivning med
kommatecken som YAML läste som två nycklar.

| Område | Vad som byggdes, där skissen var tyst eller sade annat |
|---|---|
| `Content-Type` | `application/json` krävs när anropet har en kropp. Anrop utan kropp i beskrivningen (`…/close`, `…/verify`) tas utan huvudet; kontraktstestet visade att skissens "varje POST" inte stämde med beskrivningen. Skyddet mot sidor på andra webbplatser är token och kontrollen av `Origin`, inte detta huvud |
| `Idempotency-Key` | Bara lyckade svar sparas (nyckel + användare, 24 timmar, högst 10 000 svar och 32 MiB). Ett nekat anrop gjorde ingenting och får skickas igen med samma nyckel när det är rätt. Samma nyckel med en annan begäran ger 422 `idempotency.key-reused`. Svaret vid upprepning bär `Idempotent-Replay: true` |
| `If-None-Match` | 304 på de två resurser beskrivningen anger: ett konto och en verifikation |
| HEAD och OPTIONS | Härleds ur ruttabellen: HEAD svarar som GET utan kropp (med `Content-Length`), OPTIONS med `Allow` |
| Huvuden som anges två gånger | `Host`, `Authorization`, `Content-Type`, `Content-Length`, `Transfer-Encoding`, `If-Match`, `If-None-Match`, `Idempotency-Key`, `Origin`, `Last-Event-ID` och alla `X-GCSE-*` nekas (400) om de förekommer mer än en gång |
| Nekade anrop i transporten | Efter ett svar som transporten själv ger (431, 413, 400) stängs anslutningen, men först sedan klienten har fått svaret: bokvärden slutar skriva, tar emot i upp till två sekunder och stänger sedan |
| Händelseströmmen | En ny lyssnare får först en rad med bara `id:` (läget att fortsätta från). `change` bär `{"resources": […]}`, `reset` bär `{}`. Hjärtslaget är en kommentarsrad. Journalen håller de 1 024 senaste ändringarna; en lyssnare som inte läser stängs när 1 MiB väntar på den. Svaret avslutas med att anslutningen stängs (`Connection: close`) |
| Logg | En rad JSON per anrop på standard fel: `event`, `time`, `method`, `path` (utan frågedel), `status`, `request_id`, `user`, `us` (mikrosekunder), `queue_us`, `engine_us`. Dessutom `listening`, `stopping`, `stopped` och `error` |
| Klart-raden | `{"event":"ready","url":…,"company":…,"epoch":…}` på standard ut när företaget är inläst. Anslutningsfilen (`{"url", "token"}`) skrivs redan när bokvärden lyssnar, och tas bort när den avslutas |
| Filrättigheter | Processen sätter `umask 077`: boken (SQLite), anslutningsfilen och socketfilen kan bara läsas av användaren som kör bokvärden |
| Unix-socket utan `--trust-headers` | Tillåtet: då gäller token, och huvudena nekas som över TCP |
| `gcse` | Ett anrop som bara läser, eller som bär en nyckel, görs om en gång om svaret går förlorat på vägen. `verify` avslutar med kod 5 när kontrollen hittar något. `lock run` och `year close` visar planen och frågar; utan terminal krävs `--yes` |
| CI | Inget eget jobb för servern. Testerna heter `test-gcse-*` och körs av `check` i de ärvda arbetsflödena (Ubuntu, ASAN, Arch, täckning) och av jobbet "GnuCash SE with PostgreSQL", som också kräver svenska och kontraktspaketen och kör kontraktstestet mot både SQLite och PostgreSQL |

Tester (alla körs av `ninja check`):

| Test | Innehåll |
|---|---|
| `test-gcse-http` | 20 testfall utan nätverk, mot ett företag i SQLite |
| `test-gcse-server` | 26 testfall mot processen: kedjan med omstart, 80 samtidiga registreringar, token, `Host`/`Origin`, gränser och råa anslutningar, Unix-socket, händelseström, start och avslut (koderna 0, 1, 2, 4, 5, 6), lås efter avbruten process |
| `test-gcse-contract` | Alla 31 anrop i beskrivningen utförda och jämförda med den, nekanden med nio statuskoder, rutter jämförda åt båda håll, varje frågeparameter använd |
| `test-gcse-cli` | 6 testfall mot en bokvärd |

