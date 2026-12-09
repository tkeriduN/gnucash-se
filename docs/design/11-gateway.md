# Design 11 – gatewayen: konton, inloggning och flera företag (steg 6), och mätningen för K1

Status: godkänd plan 2026-12-09; byggs gren för gren. Det som är byggt står under "Som byggt" i varje
avsnitt. Bygger på [design 05](05-server-architecture.md) (arkitekturen och gränserna för K1),
[design 08](08-book-host-and-api.md) (bokvärden och API:t) och [design 09](09-web-client.md) (sessionen i
webbklienten).

## 1. Vad steget bygger

I dag finns bara lokalt läge: en ensam bokvärd per företag, en användare (`--user`, `--role`) och inloggning
med engångskod från `gcse open`. Efter steget kan flera personer logga in med användarnamn och lösenord, välja
bland flera företag och ha olika roll i olika företag, och all administration sker i webbklienten.

Bokvärden har redan sin halva av kontraktet (design 08 avsnitt 4.2): `gcse-server serve --listen unix:…
--trust-headers` tar användare, roll och begärans-id ur `X-GCSE-User`, `X-GCSE-Role` och `X-GCSE-Request-Id`
och släpper bara in anrop från samma Unix-användare. Gatewayen är ett nytt program framför oförändrade
bokvärdar. Lokalt läge finns kvar.

Beslut av Isak 2026-12-09:

- **Lagring:** SQLite-fil per företag i gatewayens datakatalog som förval. Är en PostgreSQL-anslutning
  inställd skapar gatewayen en databas per företag där.
- **All administration i webbklienten** redan nu: inloggning, företagsväljare, eget konto (lösenord,
  API-nycklar, sessioner), användare och roller per företag, skapa företag med kontoplansmall, logg.
- **Nya användare får en engångslänk** (72 timmar) och väljer själva sitt lösenord. Samma länk används när ett
  lösenord ska återställas. Administratören ser aldrig lösenordet.
- **K1 mäts som sista gren** i samma omgång.

Grenar, ovanpå varandra: `chore/gateway-groundwork` (0a), `chore/shared-http` (0b), `feat/session-contract`
(1), `feat/gateway-store` (2), `feat/gateway-supervisor` (3), `feat/gateway-proxy` (4),
`feat/gateway-sessions` (5), `feat/gateway-admin-api` (6), `feat/web-sign-in` (7), `feat/web-admin` (8),
`chore/gateway-operations` (9), `feat/k1-measurements` (10).

## 2. Arkitektur

```
webbläsare / gcse ── HTTPS (Caddy/nginx) ── gcse-gateway (127.0.0.1) ── Unix-socket per företag ── gcse-server
                                              │
                                  kontrolldatabas (SQLite) + datakatalog
```

### 2.1 Programmet

`gcse-gateway` ligger i `se/gateway/` (AGPL-3.0-or-later). Det **länkar ingenting av motorn**: ett företags
bok rörs bara av företagets bokvärd. Testet `test-gcse-gateway-links` läser det byggda programmet och faller
om något av GnuCash delade bibliotek, Guile, libdbi eller kommandolagrets namn finns i det.

Beroenden: libsodium (lösenord med argon2id, slumptal, kontrollsummor), SQLite (kontrolldatabasen), libpq
(skapa ett företags databas i PostgreSQL) och Boost (Beast, Asio, JSON, program_options), som redan används.

### 2.2 Trådar

- **En IO-tråd** (Asio) för alla anslutningar, proxyn och övervakningen av bokvärdar.
- **En tråd för all SQLite.** Kontrolldatabasen har en ägare; inga lås mellan trådar.
- **Två trådar för argon2** med en kö på åtta. En storm av inloggningar fördröjer därmed aldrig dem som redan
  är inloggade, och minnet är begränsat (två beräkningar à 64 MiB åt gången).

Ingen behörighet hålls i minnet. Varje begäran läser session eller nyckel och medlemskap ur databasen, så en
ändrad roll, en avstängd användare eller ett kommando från `gcse-gateway` på servern gäller genast.

### 2.3 Datakatalogen

```
<data>/                         0700, ägd av gatewayens användare
  gateway.lock                  flock: en gateway per datakatalog
  control.sqlite                kontrolldatabasen (0600)
  companies/<slug>/book.gnucash företagets bok i SQLite-läget
  companies/<slug>/lock         flock som bokvärden ärver (avsnitt 6.3)
  run/<slug>.sock               bokvärdens socket (0600), katalogen 0700
```

`slug` är tolv slumpade hexadecimala tecken per företag. Sökvägar, socketnamn och databasnamn byggs av det,
aldrig av företagets id eller namn. Socketens sökväg får vara högst 100 tecken (bokvärdens gräns); gatewayen
kontrollerar det vid start.

### 2.4 Inställningar

En fil (`--config`, läge 0600 krävs) med: datakatalog, lyssningsadress (`127.0.0.1:PORT`), publik adress
(`https://bok.example.se`), sökväg till `gcse-server`, webbklientens katalog, och valfritt anslutningen till
PostgreSQL (värd, port, roll, lösenord) för företagens databaser. Lösenordet till PostgreSQL finns bara där.

**Lagrings-URI:n lagras aldrig i kontrolldatabasen.** Registret har typ (`sqlite`, `postgres`) och namn;
URI:n sätts ihop när bokvärden startas och ges den i miljön (`GCSE_STORAGE_URI`), aldrig på kommandoraden.
Bokvärden tömmer variabeln ur sin miljö när den har läst den.

## 3. Kontrolldatabasen

SQLite med WAL, `foreign_keys=ON`, `synchronous=FULL`, STRICT-tabeller. Schemat har en version i `meta` och
flyttas framåt av gatewayen vid start. All SQL ligger i en fil bakom en klass med domänmetoder; ett andra
lager (PostgreSQL) kommer först med SaaS-steget.

| Tabell | Kolumner |
|---|---|
| `meta` | `key`, `value` |
| `organisations` | `id`, `name`, `created_at` |
| `users` | `username` (gemener, `[a-z0-9._@-]`, 3–64 tecken, ändras aldrig), `display_name`, `password_hash` (tom tills valt), `state` (`invited`, `active`, `disabled`), `auth_version`, `created_at`, `last_login_at` |
| `organisation_members` | `organisation_id`, `username`, `administrator` |
| `companies` | `id` (bokens id), `organisation_id`, `slug`, `name`, `organisation_number`, `language`, `timezone`, `storage_kind`, `storage_name`, `state` (`creating`, `active`, `disabled`), `clean_stop`, `last_load_ms`, `create_key`, `created_at`, `created_by` |
| `memberships` | `username`, `company_id`, `role`, `created_at`, `created_by` |
| `sessions` | `id_hash`, `handle` (publik), `username`, `auth_version`, `created_at`, `last_seen_at`, `expires_at`, `user_agent`, `ip` |
| `api_keys` | `key_id` (publik), `username`, `name`, `secret_hash`, `company_id`, `role_cap`, `created_at`, `expires_at`, `last_used_at`, `revoked_at` |
| `password_links` | `token_hash`, `username`, `created_at`, `expires_at`, `used_at`, `created_by` |
| `audit_log` | `id`, `at`, `organisation_id`, `actor`, `action`, `target_type`, `target`, `company_id`, `detail` (JSON, aldrig hemligheter), `request_id`, `ip`, `login` |

Språk och tidszon står i registret därför att bokvärden måste startas på företagets språk
(`company.language-mismatch` annars). `auth_version` höjs när lösenordet byts eller användaren stängs av; en
session med en äldre version gäller inte längre.

**Användare tas aldrig bort, och användarnamn återanvänds aldrig.** Användarnamnet är signaturen i
behandlingshistoriken; en ny person med ett gammalt namn skulle ärva den historien. En användare stängs av.

### 3.1 Som byggt (`feat/gateway-store`)

- **`se/gateway/store.hpp/.cpp`**: klassen `Store` med hela schemat ovan som version 1 (`PRAGMA
  user_version`; en nyare databas än programmet öppnas inte). All SQL ligger i `store.cpp`. Byggt i den här
  grenen: organisationen, användare (`create_user`, `update_user`, `users`), lösenord (`password_hash`,
  `set_password`, `rehash_password`), engångslänkar (`create_password_link`, `password_link_user`,
  `use_password_link`) och loggen (`audit`, `audit_log`). Tabellerna för företag, medlemskap, sessioner och
  API-nycklar finns, och får sina metoder i de grenar som använder dem.
- Varje ändring är en `BEGIN IMMEDIATE`-transaktion, så att regeln om sista administratören håller också när
  ett kommando på servern och gatewayen skriver samtidigt. Klockan ges utifrån, så att testerna kan flytta
  tiden. Ett fel i databasen själv (full disk, trasig fil) kastas förbi anroparna som ett undantag.
- **`se/gateway/secrets.hpp/.cpp`**: allt som är kryptografi, och allt är libsodium: `hash_password`,
  `verify_password`, `spend_a_verification` (för okänd användare), `password_needs_rehash`, `random_hex`,
  `token_hash` (SHA-256), `keyed_hash` (BLAKE2b med nyckel, för CSRF-värdet) och `same_secret`.
- **`se/gateway/config.hpp/.cpp`**: inställningsfilen med rader `namn = värde` och avsnittet `[postgres]`.
  Den tas bara om den ägs av gatewayens användare och inte kan läsas av någon annan; okända inställningar
  nekas; `public-url` måste vara https utan sökväg, eller http på den egna datorn, om inte
  `allow-insecure-public-url = yes`.
- **Kommandon** (`commands.cpp`): `gcse-gateway init --organisation NAMN` (datakatalogen med `companies/` och
  `run/`, alla 0700, och kontrolldatabasen 0600), `user add NAMN [--display-name] [--admin]`, `user link NAMN`,
  `user set NAMN [--display-name] [--administrator yes|no] [--disabled yes|no]`, `user list`; alla tar
  `--config` (eller `GCSE_GATEWAY_CONFIG`) och `--json`. `user add` och `user link` skriver ut adressen
  `<public-url>/#set-password=<token>`.
- **Root:** kommandona vägrar köra som root. I en container, där root är den enda användaren, säger
  `GCSE_GATEWAY_ALLOW_ROOT=yes` att det är avsett; testerna sätter den när de själva körs som root
  (byggcontainern och CI-jobbet med PostgreSQL).
- Avvikelse från planen: länken bär bara token, inte användarnamnet. Användarnamnet ges i svaret när länken
  används.
- Tester: `test-gcse-gateway-store` (gtest, 13 testfall: lösenord och tokens, databasen görs en gång och
  öppnas igen, en nyare databas lämnas orörd, användarnamn, länkens livslängd och engångsbruk, lösenordsbyte,
  sista administratören, avstängning utan borttagning, loggen och att ingen hemlighet finns i databasen, två
  processer på samma databas) och `test-gcse-gateway-commands` (Python, 13 testfall: inställningsfilens
  regler, `init`, användarkommandona, root).

## 4. Behörighet

- **Organisation** finns i datamodellen från början; i det här steget finns en. Att vara
  **organisationsadministratör** är en egen egenskap, skild från rollerna i företagen. Den som har den
  hanterar användare, företag och medlemskap och ser hela loggen, men har ingen roll i något företag utan att
  ge sig själv den, och det loggas. Den som skapar ett företag blir dess administratör.
- **Roll per företag:** administratör, redovisare, registrerare, läsare, med samma rättigheter som i dag
  (`role_has`). Företagets administratör hanterar företagets medlemmar (på exakt användarnamn) och ser
  företagets loggposter.
- Den sista aktiva organisationsadministratören kan inte stängas av eller fråntas egenskapen
  (409 `user.last-administrator`), kontrollerat i samma databastransaktion som ändringen.
- Den som inte är medlem i ett företag får 404 `company.not-found`, aldrig 403: att företaget finns är inte
  något en utomstående ska kunna ta reda på.
- **API-nyckel:** hör till en användare och kan bindas till ett företag och en högsta roll. Rollen som
  skickas till bokvärden är den lägsta av medlemskapets roll och nyckelns tak. En nyckel kan inte skapa
  nycklar, byta lösenord eller avsluta sessioner.

Servernivåns rättigheter (i `GET /session`): `users.manage`, `companies.create`, `audit.read`. I företaget
tillkommer `members.manage` för företagets administratör; bara gatewayen ger den, så den syns aldrig mot en
ensam bokvärd.

## 5. API

### 5.1 Ändring i kontraktet (gren 1)

Roll och rättigheter är i dag globala i `GET /session`. De flyttar till företagslistan, eftersom de bakom
gatewayen är olika i olika företag:

- `GET /companies` ger `CompanyAccess {id, name, organisation_number?, state, role?, permissions[]}`. Den
  svarar ur registret och fungerar därför också medan ett företag laddar. `Company` (med ETag, från
  `GET /companies/{company}`) är oförändrad.
- `Session` behåller `user`, `login`, `csrf_token` och servernivåns `permissions` (tom lista på en ensam
  bokvärd) och får `display_name`. `role` försvinner.
- `POST /session` tar antingen `{code}` eller `{username, password}`.
- `GET /server` får `sign_in`: `[password]` hos gatewayen, `[code]` hos en ensam bokvärd.

Den ensamma bokvärden ger samma former, så webbklienten har en enda kodväg.

### 5.2 En beskrivning, två program

`se/api/openapi.yaml` beskriver båda. Ett anrop märks `x-gcse-served-by: [gateway]` eller `[book-host]` när
bara det ena programmet svarar på det; utan märkning svarar båda. Bokvärdens kontraktstest hoppar över
gatewayens anrop, och ett nytt test kör hela API:t genom gatewayen.

### 5.3 Nya anrop (46 → 62; som byggt 63, se 5.5)

| Metod och sökväg | operationId | Vem |
|---|---|---|
| `PUT /account/password` | `changePassword` | Inloggad i webbläsare, med nuvarande lösenord |
| `POST /password-link` | `usePasswordLink` | Den som har en giltig länk |
| `GET /account/sessions` | `listOwnSessions` | Inloggad i webbläsare |
| `DELETE /account/sessions/{session}` | `endOwnSession` | Inloggad i webbläsare |
| `GET /account/api-keys` | `listOwnApiKeys` | Inloggad |
| `POST /account/api-keys` | `createOwnApiKey` | Inloggad i webbläsare |
| `DELETE /account/api-keys/{key}` | `revokeOwnApiKey` | Inloggad i webbläsare |
| `GET /users` | `listUsers` | Organisationsadministratör |
| `POST /users` | `createUser` | Organisationsadministratör; svaret bär länken en gång |
| `PATCH /users/{username}` | `updateUser` | Organisationsadministratör |
| `POST /users/{username}/password-link` | `createPasswordLink` | Organisationsadministratör |
| `GET /companies/{company}/members` | `listMembers` | Företagets administratör eller organisationsadministratör |
| `PUT /companies/{company}/members/{username}` | `setMember` | Samma |
| `DELETE /companies/{company}/members/{username}` | `removeMember` | Samma |
| `POST /companies` | `createCompany` | Organisationsadministratör; med `Idempotency-Key` |
| `GET /audit-log` | `listAuditLog` | Organisationsadministratör; med `company=` företagets administratör |

De tre anropen under `/companies/{company}/members` fångas av gatewayen före proxyn. Ett test faller om
bokvärden någon gång får en rutt där.

`/chart-templates` och `/report-layouts` ligger utanför ett företag men svaras i dag av bokvärden genom
motorkön. Gatewayen svarar på dem själv, ur det som `gcse-server catalog --json` ger vid start.

Nya felkoder (familjerna `user`, `password`, `link`, `key`, `member`, `upstream`, och i `auth`
`auth.credentials-invalid`, `auth.throttled`, `auth.busy`) får text i webbklienten.

### 5.4 Som byggt (`feat/session-contract`)

Bara ändringen i det befintliga kontraktet; de sexton nya anropen kommer med de grenar där gatewayen svarar
på dem. Antalet anrop är oförändrat (46), antalet scheman 68.

- **Beskrivningen:** `CompanyAccess` (posterna i `GET /companies`: `id`, `name`, `organisation_number?`,
  `state` (`ready`, `loading`, `unavailable`), `role?`, `permissions`), `Session` utan `role` och med
  `display_name` och servernivåns `permissions`, `SessionRequest` som `oneOf` av `CodeSignIn` och
  `PasswordSignIn`, och `sign_in` i `ServerInfo`.
- **Märkningen `x-gcse-served-by`** (`[book-host]`, `[gateway]`; båda om inget sägs) på anrop och på enskilda
  parametrar. `check-openapi.py` kontrollerar den och undantar det som bara gatewayen svarar på från reglerna
  om `If-Match` och `Idempotency-Key` i ett företags bok. `Contract` i `test-contract.py` tar programmet som
  provas och hoppar över det andra programmets anrop. Än så länge är bara `createSessionCode` märkt.
- **Bokvärden** svarar med de nya formerna: listan har företaget med anroparens roll och rättigheter (läget är
  alltid `ready`); sessionen har en tom lista; `sign_in` är `[code]` när bokvärden serverar webbklienten och
  annars tom. `POST /session` med användarnamn och lösenord ger 404 `session.unavailable` (en bokvärd har inga
  användare); halva uppgifter eller båda sätten på en gång ger 400.
- **Webbklienten:** `company.access` (den öppna företagets post ur listan) och `company.can()`; `session.can()`
  gäller bara servernivån. De tio sidorna och skalet frågar företaget. `company.open()` hämtar företaget och
  listan samtidigt. Rollen i användarmenyn är rollen i det öppna företaget.
- Hittat på vägen: meddelandet om att någon annan hade ändrat företagets uppgifter rensades av samma kod som
  fyller formuläret på nytt, och syntes bara tack vare ordningen mellan två svar. Det står nu kvar till nästa
  försök att spara.
- Tester: `test-gcse-http` (formerna, rollernas rättigheter i listan, de fyra sätten att inte logga in med
  lösenord), `test-gcse-server`, kontraktstestet, och de 56 oförändrade Playwright-testerna mot en ensam
  bokvärd, som är provet på att lokalt läge fungerar som förut.

### 5.5 Som byggt (`feat/gateway-admin-api`)

Beskrivningen har nu **63 anrop**: de sexton i tabellen (ett av dem, `usePasswordLink`, kom i grenen före)
och dessutom `GET /users/{username}` (`getUser`), som webbklienten behöver för en användares sida.

- **Var svaren görs.** Det som bara behöver databasen (egna sessioner och nycklar, användare, medlemmar,
  loggen) ligger i `admin.hpp/.cpp` och körs på databastråden: `admin_request()` får veta vem som frågar
  (`Asker`) och ger svaret tillsammans med det som fronten ska göra efteråt (`Outcome`: vilka användare,
  sessioner och medlemskap som inte längre får lyssna på händelser, och om den egna kakan ska glömmas).
  Lösenordsbyte och nytt företag tar mer än databasen och ligger i fronten.
- **Lösenordsbyte** (`PUT /account/password`): bara med webbläsarsession, med nuvarande lösenord, genom samma
  spärr och samma två trådar som inloggningen. Fel nuvarande lösenord ger 400 `password.incorrect` (inte 401,
  som klienten läser som utloggad). Vid byte avslutas användarens alla sessioner och den som frågar får en ny
  kaka och ett nytt `csrf_token` i svaret; det räknas inte som en ny inloggning i loggen.
- **Egna sessioner** listas med ett kort namn (`id`) som inte öppnar något; att avsluta den egna är att logga
  ut. **Egna nycklar:** en nyckel kan läsa listan men varken skapa eller återkalla; högst femtio giltiga per
  användare; `company` måste vara ett företag ägaren har en roll i (annars 404, som för ett företag som inte
  finns); `expires_at` läses bara i den form API:t självt skriver.
- **En nyckel som är bunden till ett företag eller har ett rolltak har inga rättigheter på servernivån**,
  vem ägaren än är: `GET /session` ger en tom lista, och användare, företag och logg nekas med 403.
- **Användare:** `POST /users` ger användaren och länken i samma svar, en gång. `PATCH` byter namn, stänger
  av, släpper in och ger eller tar administratörsrollen; den som stängs av tappar sina sessioner och sina
  öppna strömmar genast.
- **Medlemmar:** tre anrop under `/companies/{company}/members`, som gatewayen svarar på själv
  (`gcse-server routes` har ingen rutt där, och ett test håller det så). Företagets administratör får
  rättigheten `members.manage` i `GET /companies` (bara gatewayen ger den: 16 rättigheter i stället för 15).
  Den som saknar roll får 404, den som har en annan roll 403. Organisationens administratör sköter varje
  företags medlemmar utan att själv vara medlem, och kan ge sig själv en roll; det står i loggen.
- **Nytt företag** (`POST /companies`): kräver `Idempotency-Key` (400 `idempotency.key-missing`); nyckeln är
  anroparens egen (användarnamnet ingår). Kontoplanen kontrolleras mot katalogen innan något läggs på disk.
  Boken görs av `gcse-server create` på en egen tråd med en egen anslutning till kontrolldatabasen, ett
  företag i taget (fyra får vänta, sedan 503), så varken nätverkstråden eller databastråden står stilla.
  Bokvärden startas direkt och svaret (`CompanyAccess`, 201 med `Location`) säger `loading` tills den är
  klar. Samma nyckel igen ger samma företag med `Idempotent-Replay: true`.
- **Loggen** (`GET /audit-log`): senaste först, `limit` och `after` som i övriga listor, `company` för det
  som rör ett företag. Hela loggen är för organisationens administratör; ett företags del också för
  företagets administratör. `detail` är ett objekt och utelämnas när det är tomt.
- **`gcse`** behöver ingen ändring: med `--server http://127.0.0.1:PORT` och nyckeln i `GCSE_TOKEN` talar
  det med gatewayen som med en bokvärd.
- **Kontraktstestet genom gatewayen** (`test-gcse-gateway-contract`, `se/gateway/test/test-contract-gateway.py`):
  bokvärdens scenario över ett företags bok (`books()` och `charts()` i `se/server/test/test-contract.py`,
  utbrutna för att kunna delas) körs genom gatewayen, och gatewayens egna anrop i ett eget scenario. Alla 62
  anrop som gatewayen svarar på eller skickar vidare utförs minst en gång och hålls mot beskrivningen, med
  företagen i SQLite och, genom `pg-env`, i PostgreSQL.
- Tester i övrigt: `test-gcse-gateway-admin` (Python, 18 testfall: lösenordsbyte, sessioner, nycklar,
  användare, medlemmar, nya företag, loggen, `gcse` med nyckel, och att ingen hemlighet finns i någon logg),
  `test-gcse-gateway-store` 26 testfall.

## 6. Bokvärdarna

### 6.1 Tillstånd per företag

`creating`, `starting`, `ready`, `stopping`, `backoff`, `failed`, `locked`, `stopped`.

- **Start:** alla aktiva företag startas med gatewayen, högst två laddar samtidigt. De hålls sedan igång
  (design 05 avsnitt 4.1: webbklientens start får aldrig ta mer än tre sekunder). Laddtiden sparas per företag.
- **Klar:** bokvärdens första rad på stdout (`{"event":"ready",…}`) godtas bara om dess `company` är registrets
  id. Annars stoppas bokvärden och företaget blir `failed`: det fångar en förväxlad lagring. Ger upp efter
  120 sekunder.
- **Krasch eller slutkod 1:** omstart genast, sedan efter 1, 2, 4 … högst 60 sekunder. Räknaren nollställs
  efter fem minuter som `ready`. Fem misslyckanden utan att bli klar ger `failed`.
- **Slutkod 3** ("starta om mig"): omstart genast; fler än fem på tio minuter ger `failed`.
- **Slutkod 4** (låst): se 6.3. **Slutkod 2, 5, 6:** `failed`.

### 6.2 Vad klienten ser

| Läge | Svar |
|---|---|
| `starting`, `backoff` | 503 `company.loading`, `Retry-After: 1`, från gatewayen utan att ansluta. Webbklienten väntar redan på den koden. |
| `failed`, `locked` | 503 `company.unavailable`, `Retry-After: 30` |
| Bokvärden försvann under en läsning | 503 `company.loading` |
| Bokvärden försvann under en ändring | 503 `company.interrupted`: utfallet är okänt, klienten läser om |
| Händelseströmmen | Stängs när bokvärden går ned |

### 6.3 Lås

- Ett `flock` på `gateway.lock` hindrar två gatewayer på samma datakatalog.
- Per företag tas ett `flock` på `companies/<slug>/lock`, på en deskriptor som bokvärden **ärver**. Låset är
  då ledigt precis när ingen av våra bokvärdar lever, också om gatewayen har kraschat. Bokvärden dör med
  gatewayen (`PR_SET_PDEATHSIG`).
- Är ett företags lås upptaget vid start lever en gammal bokvärd kvar. Den hittas genom sin socket
  (`SO_PEERCRED`), får SIGTERM och sedan SIGKILL.
- `--break-lock` ges bara när gatewayen håller företagets `flock` **och** registret säger att vårt förra stopp
  inte var rent (`clean_stop = 0`): då kan motorns kvarlämnade lås bara vara vårt. Var förra stoppet rent har
  någon annan boken öppen (en vanlig GnuCash som granskar den): företaget blir `locked` och låset bryts
  aldrig av sig självt.

### 6.4 Start av en bokvärd

`argv` och miljön byggs före `fork`. Barnet gör bara det som är tillåtet mellan `fork` och `exec`:
`prctl(PR_SET_PDEATHSIG)`, kontroll av föräldern, egen processgrupp, `dup2` av rören och låset,
`close_range`, `execve`. Miljön är uttrycklig: `GCSE_STORAGE_URI` och en kort vitlista (`LOCPATH`,
`GNC_UNINSTALLED`, `GNC_BUILDDIR`, `ASAN_OPTIONS`, `LD_LIBRARY_PATH`, `TZ`). Avslut väntas in med
`pidfd_open`. Bokvärdens stderr tas emot och skrivs vidare med företagets id.

### 6.5 Skapa ett företag

Gatewayen kör `gcse-server create` som eget program, i bakgrunden (en BAS-kontoplan tar någon sekund). I
PostgreSQL-läget skapar den först databasen med libpq. Alla företag delar roll i PostgreSQL i det här steget;
skilda roller per företag ger ingen verklig åtskillnad så länge alla bokvärdar kör som samma Unix-användare
(noteras för SaaS-steget). `gcse-gateway company adopt` registrerar en bok som redan finns.

### 6.6 Stopp

Sluta ta emot, låt pågående begäranden bli klara (högst 10 s), stäng strömmar, SIGTERM till alla bokvärdar
(högst 20 s), SIGKILL till resten (då står `clean_stop` kvar på 0), stäng databasen.

### 6.7 Som byggt (`feat/gateway-supervisor`)

- **`process.hpp/.cpp`**: `spawn()` (fork och exec med uttrycklig miljö, standard in från `/dev/null`, rör
  för stdout och stderr, företagets lås som deskriptor 3, allt annat märkt att stängas vid exec,
  `PR_SET_PDEATHSIG`, egen processgrupp, och ett rör som säger varför ett misslyckat exec misslyckades),
  `run()` (kör ett program till slut med tidsgräns), `collect()` och `signal_child()` genom processens
  `pidfd`, och `child_environment()` (vitlistan).
- **`supervisor.hpp/.cpp`**: tillstånden `waiting`, `starting`, `ready`, `backoff`, `stopping`, `stopped`,
  `failed`, `locked`, som 6.1 beskriver dem. Skälen som följer med `failed` och `locked`: `host.failed` (fem
  starter i rad utan att bli klar), `host.reload-loop`, `host.usage`, `host.listen`, `host.not-started`,
  `storage.failed`, `storage.locked`, `company.mismatch`, `company.lock-held`. En bokvärd som hänger i
  starten stoppas (`host.start-timeout`) och räknas som en misslyckad start. Varje tillståndsbyte loggas som
  `{"event":"company","company":…,"state":…}`, och bokvärdens egna loggrader skrivs vidare med företagets
  id tillagt.
- **Lås och `--break-lock`** som i 6.3. En kvarlämnad bokvärd (låset upptaget) hittas genom sin socket, får
  SIGTERM och efter fem sekunder SIGKILL; efter tjugo sekunder ger gatewayen upp (`company.lock-held`).
  `--break-lock` ges när registret säger att förra stoppet inte var rent, och efter att en egen bokvärd har
  slutat utan att bli ombedd. Efter slutkod 3 (som är ett ordnat stopp) ges den inte.
- **`companies.hpp/.cpp`**: `create_company()` (katalog 0700, i PostgreSQL-läget `CREATE DATABASE` via libpq,
  sedan `gcse-server create`, sedan registret; det som lades upp tas bort om något steg misslyckas),
  `adopt_company()` (en SQLite-bok kopieras in, en databas används där den är; `gcse-server info` säger
  vilket företag det är) och `read_catalog()`. Språket är `sv` eller `en` och tidszonen ett namn utan väg ut
  ur systemets katalog. Lagrings-URI:n sätts ihop i `storage_uri()` och finns bara i barnets miljö.
- **`Store`** har fått registret: `add_company` (med nyckel för upprepade försök och valfri administratör, i
  en transaktion), `companies`, `company`, `company_by_key`, `set_clean_stop`, `set_load_time`.
- **Kommandon:** `gcse-gateway company add|adopt|list` och `gcse-gateway serve [--quiet]`, som i den här
  grenen startar och övervakar bokvärdarna men ännu inte lyssnar på något. `serve` tar datakatalogens lås
  (`gateway.lock`; slutkod 4 om en annan gateway kör), kontrollerar att katalogerna fortfarande bara är
  gatewayens och skriver `{"event":"ready","companies":N}` på stdout.
- **Inställningar:** avsnittet `[book-hosts]` (`loading-at-once`, `start-timeout-ms`, `stop-timeout-ms`,
  `first-backoff-ms`).
- **Bokvärden** har fått `gcse-server info`, som öppnar boken som en bokvärd gör och säger vilket företag den
  är (slutkod 4 om boken är öppen någon annanstans).
- Ett företag som läggs upp med `company add` medan gatewayen kör får sin bokvärd vid nästa start; genom
  API:t (gren 6) startas den direkt.
- Tester: `test-gcse-gateway-supervisor` (Python, 18 testfall). Femton mot `fake-book-host.py`, ett program
  som slutar med den kod testet ber om: ordnad start och stopp med kontroll av argument, miljö och öppna
  deskriptorer; omstart efter krasch med `--break-lock`; slutkod 3; upprepad slutkod 3; slutkoderna 2, 4, 5
  och 6; fem misslyckade starter; hängande start; fel företag i boken; en bokvärd som inte lyder SIGTERM;
  bokvärdarna dör med gatewayen; en kvarlämnad bokvärd; högst två laddar samtidigt; en gateway per
  datakatalog; katalogernas rättigheter; ett företag som inte går att skapa lämnar inget efter sig. Tre mot
  `gcse-server`: skapa, servera, döda bokvärden och se den komma tillbaka med det som var registrerat; ta in
  en befintlig bok; och, där PostgreSQL finns, ett företag i egen databas utan att adressen med lösenordet
  hamnar i logg, miljö, kommandorad eller kontrolldatabas. `test-gcse-gateway-store` har 14 testfall
  (registret), `test-gcse-gateway-commands` 14 och `test-gcse-server` 38 (`info`).

## 7. Proxyn

- **Buffra, strömma inte.** Hela begäran läses (16 KiB huvud, 1 MiB kropp, bokvärdens gränser), kontrolleras,
  och en ny begäran byggs från den tolkade formen. Svaret buffras också (tak 64 MiB). Bokvärden bygger ändå
  svaren i minnet, och en död bokvärd kan då besvaras med ett rent fel i stället för ett avhugget svar.
- **Ingen återanvändning av anslutningar** mot bokvärden: en Unix-anslutning per begäran. En pool ger
  kapplöpningen där en ändring inte kan göras om säkert. Kostnaden mäts vid K1.
- **Tak under bokvärdens:** högst 128 begäranden och 60 strömmar per företag, och 4 strömmar per session.
  Över taken svarar gatewayen själv 503 `server.busy`.
- **Tidsgränser:** 120 s för bokvärdens svar, 75 s för en vilande anslutning från klienten.
- **Huvuden till bokvärden är en vitlista:** `Accept`, `Accept-Language`, `Content-Type`, `If-Match`,
  `If-None-Match`, `Idempotency-Key`, `Last-Event-ID`. Gatewayen sätter `Host`, `Content-Length`,
  `Connection`, `X-GCSE-User`, `X-GCSE-Role`, `X-GCSE-Request-Id`. Allt annat släpps, bland annat `Cookie`,
  `Authorization`, `X-GCSE-CSRF`, `Origin` och `X-Forwarded-*`.
- **Förfalskning nekas, den tvättas inte bort:** ett inkommande `X-GCSE-*` annat än `X-GCSE-CSRF` ger 400.
- **Huvuden tillbaka är också en vitlista** (`Content-Type`, `ETag`, `Location`, `Retry-After`, `Allow`,
  `Idempotent-Replay`, `Cache-Control`, `X-Request-Id`, `Server-Timing` med `gateway;dur=` tillagt, med
  flera), aldrig `Set-Cookie`. En 401 från en bokvärd blir 502 `upstream.failed`; annars skulle webbläsaren
  tro att sessionen var slut.
- **Sökvägen:** företagets del måste vara exakt 32 hexadecimala tecken. `%2f`, `%5c`, `%00`, `//`, `..` och
  styrtecken nekas. Resten skickas vidare oförändrad; bokvärden kontrollerar id:t igen.
- **Händelseströmmen** strömmas. Gatewayen håller en lista över strömmar per session och stänger dem vid
  utloggning, lösenordsbyte, avstängning och rolländring.

HTTP-transporten (en begäran i taget, inga extra byte efter begäran, huvuden som bara får finnas en gång,
gränser och tidsgränser) är den som bokvärden redan har i `se/server/server.cpp`. Den flyttas till
`se/common` i gren 0b och delas, så att det finns en handskriven transport och inte två.

### 7.1 Som byggt (`feat/gateway-proxy`)

- **`serve` lyssnar nu.** `Listener` ur `se/common/transport` tar emot (2 048 anslutningar, 1 024 strömmar,
  75 s för en vilande anslutning), `Front` (`front.hpp/.cpp`) avgör vad som ska göras med varje begäran, och
  kontrolldatabasen har en egen tråd (`store-thread.hpp`): en begäran frågar den en gång (vem är anroparen,
  når den företaget, vilka företag når den) och får svaret tillbaka på nätverkstråden. Första raden på stdout
  är `{"event":"ready","url":"http://127.0.0.1:PORT","companies":N}`. Slutkod 6 om adressen inte går att
  lyssna på.
- **Inloggning i den här grenen är API-nyckeln** (`Authorization: Bearer gcse_<id>_<hemlighet>`). `Store` har
  fått `create_api_key`, `api_keys`, `revoke_api_key` och `api_key_holder`, och medlemskapen: `set_member`,
  `remove_member`, `members`, `member_role`, `companies_of`. En nyckel släpper in sin ägare också om ägaren
  inte har valt lösenord (ett program har inget att välja), men aldrig en som är avstängd. När nyckeln
  senast användes noteras högst en gång i minuten.
- **Gatewayens egna svar:** `/health`, `/server` (`sign_in: [password]`) och `/openapi.yaml` utan inloggning;
  `GET /session`; `GET /companies` ur registret med anroparens roll och rättigheter och bokvärdens läge
  (`ready`, `loading`, `unavailable`); `GET /chart-templates` och `GET /report-layouts` ur det som
  `gcse-server catalog --json` sa vid start, på det språk som parametern `language` anger (bara gatewayen
  har den parametern); och webbklientens filer utanför `/api`, med samma `StaticFiles` och CSP som bokvärden.
- **Proxyn** som i avsnitt 7: adressen skickas vidare som den kom, men bara om företagets del är 32
  hexadecimala tecken och sökvägen inte kan läsas på två sätt; huvuden till och från bokvärden är vitlistor;
  inkommande `X-GCSE-*` (utom CSRF-huvudet), `Expect` och andra överföringskodningar än `chunked` nekas;
  begärans id är gatewayens eget och följer med till bokvärdens logg; `Server-Timing` får `gateway;dur=`
  tillagt. Den som saknar roll i företaget får 404 `company.not-found`, ordagrant samma svar som för ett
  företag som inte finns. En nyckel bunden till ett företag når inget annat, och rollen som skickas är den
  lägsta av medlemskapets och nyckelns tak.
- **När bokvärden inte kan svara:** 503 `company.loading` (`Retry-After: 1`) medan den startar eller startas
  om, 503 `company.unavailable` (`Retry-After: 30`) om den har gett upp, 503 `company.interrupted` om en
  ändring skickades men inget svar kom, 502 `upstream.failed` för ett svar som inte kan lämnas vidare.
- **Händelseströmmen** läses från bokvärden och skickas vidare bit för bit. Den stängs när bokvärden går
  ned, när anroparen går, och när gatewayen stoppas.
- **Stopp:** strömmarna stängs, lyssnaren slutar ta emot och väntar ut det som pågår, sedan stoppas
  bokvärdarna, sist databastråden.
- **Kommandon:** `gcse-gateway member set|remove|list` och `gcse-gateway key add|list|revoke`, för att sätta
  upp och prova utan webbklient. Inställningen `openapi-file`.
- **Webbklienten** har fått texter för `company.unavailable`, `company.interrupted`, `upstream.failed` och
  `server.unavailable`, och `i18n.test.ts` läser nu också `se/gateway/front.cpp`.
- Skjutet till gren 6: hela kontraktstestet kört genom gatewayen (det kräver att alla gatewayens anrop
  finns). Tak per session för strömmar kommer med sessionerna i gren 5.
- Tester: `test-gcse-gateway-proxy` (Python, 16 testfall): vem anroparen är (ingen nyckel, fel nyckel,
  återkallad nyckel, avstängd ägare), företagslistan per användare och nyckel, språket för mallarna, en
  begäran hela vägen med signatur och begärans id i bokvärdens logg, villkorade anrop och HEAD, företag utan
  roll, adresser som kan läsas på två sätt, förfalskade huvuden, Host och Origin, transportens nekanden,
  webbklientens filer, händelseströmmen och en bokvärd som dödas och kommer tillbaka, och stoppet.
  `test-gcse-gateway-store` har 16 testfall (medlemskap, nycklar) och `test-gcse-gateway-commands` 16.

## 8. Inloggning, sessioner, nycklar och länkar

- **Lösenord:** argon2id (`crypto_pwhash_str`, 64 MiB, 2 varv), räknas om vid inloggning när inställningarna
  har ändrats. 12 till 1024 byte.
- **Inloggning:** okänd användare, avstängd, inbjuden och fel lösenord ger samma svar
  (401 `auth.credentials-invalid`) och kostar samma tid (en okänd användare kostar en låtsasberäkning).
  Efter tio misslyckanden per användarnamn, känt eller inte: 429 `auth.throttled` med `Retry-After`, växande
  till 15 minuter, kontrollerat före beräkningen. Är kön full: 503 `auth.busy`.
- **Session:** id skapas bara av servern vid inloggning (256 bitar), lagras som kontrollsumma och byts vid
  lösenordsbyte. En kaka som skickas med vid inloggning godtas aldrig. Gäller 12 timmar utan aktivitet.
- **Kaka:** `__Host-gcse_session; Secure; HttpOnly; SameSite=Strict; Path=/` när den publika adressen är
  https. Gatewayen vägrar starta med en publik http-adress som inte är den egna datorn, utan uttrycklig flagga.
- **CSRF:** varje ändring med kaka kräver `Origin` lika med den publika adressen, `Sec-Fetch-Site:
  same-origin` om den finns, och `X-GCSE-CSRF`. Värdet härleds ur kakan med en nycklad kontrollsumma och
  lagras inte. Inloggningen själv kräver `Origin` och JSON.
- **Host:** måste vara den publika adressen eller lyssningsadressen. Länkar byggs ur inställningen, aldrig
  ur `Host`.
- **API-nyckel:** `gcse_<id>_<64 hex>`, lagrad som SHA-256 av hemligheten, slås upp på id och jämförs i
  konstant tid. Visas en gång.
- **Engångslänk:** 256 bitar i adressens fragment (`/#set-password=…`), lagrad som kontrollsumma, en
  användning, 72 timmar. En ny länk gör äldre ogiltiga. Användning avslutar användarens alla sessioner och
  loggar inte in.
- **Första administratören** läggs upp på servern: `gcse-gateway init`, `gcse-gateway user add --admin NAMN`
  skriver ut en länk.

### 8.1 Som byggt (`feat/gateway-sessions`)

- **Inloggning** (`POST /session` med `{username, password}`): begäran ska komma från serverns egen sida
  (`Origin`, och `Sec-Fetch-Site: same-origin` om huvudet finns) och vara JSON. Användarnamnet tas emot
  oavsett skiftläge. Ordningen är: spärren (`Throttle`), uppslag i databasen (`Store::credentials`),
  beräkningen på en av två trådar (`Hashers`), och sist sessionen (`Store::create_session`). En engångskod
  (bokvärdens sätt) ger 404 `session.unavailable`.
- **Samma svar och samma kostnad** för okänd användare, inbjuden, avstängd och fel lösenord:
  401 `auth.credentials-invalid`, alltid efter en beräkning (`spend_a_verification` när det inte finns något
  att jämföra mot). Svaret skickas först när försöket står i loggen.
- **Spärren** (`logins.hpp`) finns i minnet och räknar per angivet namn, känt eller inte: tio fria försök,
  sedan 30 s, 60 s och så vidare upp till 15 minuter (429 `auth.throttled` med `Retry-After`), utan att något
  slås upp eller beräknas. Ett försök som pågår räknas som misslyckat tills det är avgjort, så många
  samtidiga försök ger inte fler gissningar än många i följd. Rätt lösenord eller en timme utan misslyckande
  nollställer. Högst 10 000 namn hålls; ett namn som är spärrat trängs aldrig ut av andra namn. Spärren
  nollställs när gatewayen startas om.
- **Beräkningarna:** två trådar, åtta i kö, därefter 503 `auth.busy` (`Retry-After: 1`) utan att något
  läggs namnet till last. Lösenordet skrivs över i minnet när det har använts. Är den lagrade formen av en
  äldre kostnad räknas den om vid lyckad inloggning.
- **Sessionen:** kakans värde är 256 slumpade bitar och lagras som SHA-256; sessionen har dessutom ett kort
  namn (`handle`) som inte öppnar något. Den gäller tolv timmar från senaste användning (noterad per minut)
  och högst trettio dagar. En användare har högst 50 sessioner; de äldsta får ge vika. Lösenordsbyte, använd
  länk och avstängning avslutar användarens sessioner.
- **Kakan:** `__Host-gcse_session=…; Path=/; Secure; HttpOnly; SameSite=Strict` när den publika adressen är
  https, annars `gcse_session_PORT` utan `Secure` (bara den egna datorn når dit). Ingen `Max-Age`: kakan
  slutar med webbläsaren, sessionen på servern. En kaka som inte är en session besvaras med
  401 `session.ended` och en uppmaning att glömma den. En kaka som skickas med vid inloggning läses aldrig.
- **CSRF:** varje ändring med kaka (också utloggningen) kräver `Origin`, `Sec-Fetch-Site: same-origin` om
  huvudet finns, och `X-GCSE-CSRF` lika med `csrf_token` i sessionens svar. Värdet är BLAKE2b av kakan med
  en nyckel som bara gatewayen har (`Store::secret ("csrf")`) och lagras inte. Nyckel och kaka i samma
  begäran nekas med 400.
- **Engångslänken** (`POST /password-link` med `{token, password}`, nytt anrop `usePasswordLink`, det 47:e):
  länken kontrolleras innan lösenordet beräknas; ett lösenord under 12 tecken eller över 1 024 byte ger
  400 `password.unacceptable` och förbrukar inte länken; en länk som inte gäller ger 404 `link.invalid`.
  Användning loggar inte in, och stänger användarens öppna strömmar.
- **Strömmar:** högst 16 per session. Utloggning stänger sessionens strömmar genast. Dessutom frågas
  databasen var femte sekund, så länge någon ström är öppen, om det som varje ström öppnades med fortfarande
  gäller (`Store::still_listens`): session eller nyckel, användaren och rollen i företaget. Det fångar också
  det som ändras från serverns kommandorad.
- **Logg:** `login.succeeded`, `login.failed` (med `shut_out_for` när försöket ledde till spärr), `logout` och
  `password.chosen`, alla med begärans id. Ett namn som inte är någon användares skrivs inte i loggen: det
  kan vara ett lösenord i fel fält.
- **Kvar till gren 6:** byte av eget lösenord (då byts också sessionens id), listan över egna sessioner,
  och att en administratör kan avsluta andras.
- **Känt:** misslyckade försök med påhittade namn fyller loggen med en rad per beräkning (högst ett
  tjugotal i sekunden); begränsning per avsändare hör till proxyn framför gatewayen (gren 9) och till
  steg 14. En spärr kan användas för att hålla en känd användare ute så länge någon orkar gissa.
- Tester: `test-gcse-gateway-sessions` (Python, 23 testfall, en gateway med en riktig bokvärd): inloggning
  och kakan, de fyra sätten att misslyckas med samma svar och samma tidsåtgång, planterad kaka, CSRF i alla
  delar, Host, utloggning, strömmar som stängs med sessionen och när rollen tas bort, taket per session,
  spärren efter tio försök för känt och okänt namn, 50 samtidiga inloggningar (minnestopp under 1 GB,
  `/health` svarar som vanligt), länkens alla nekanden, en gateway med https-adress, och sist att ingen
  hemlighet som testerna använde finns i gatewayens logg eller i databasens logg. `test-gcse-gateway-store`
  har 25 testfall (sessionernas livslängd, spärren, trådarna).

## 9. Säkerhetslista

Varje rad får ett eget nekande test i den gren där punkten byggs.

| Punkt | Test |
|---|---|
| Sessionsfixering | Logga in med en planterad kaka; det planterade värdet blir aldrig giltigt |
| Kakans egenskaper | Läs dem i Playwright; start med publik http-adress vägras |
| CSRF | Var och en av de tre saknas eller är fel: 403; inloggning utan `Origin`: 403 |
| Host | Främmande `Host`: 400; en länk innehåller den aldrig |
| Uppräkning och tid | Samma svar för de fyra fallen; tiden inom tolerans över flera försök |
| Strypning | Elfte försöket nekas utan beräkning; en pågående session påverkas inte |
| argon2 under last | 50 samtidiga inloggningar: minnet begränsat, andra begäranden behåller sin svarstid |
| API-nyckel | Databasen har aldrig hemligheten; återkallad, utgången eller företagsbunden nyckel nekas rätt |
| Engångslänk | Andra användningen, utgången länk och gammal länk efter ny: alla nekas; länken finns inte i loggen |
| Smuggling | Dubbla längder, dubbletter, extra byte, okänd överföringskodning: rå-socketfallen körs mot gatewayen |
| Förfalskade huvuden | `X-GCSE-User`/`X-GCSE-Role` utifrån: 400; bokvärdens logg visar den riktiga användaren |
| Sökvägar | `%2e%2e`, `%2f`, versaler och 33 tecken i id: 404 eller 400 |
| Socketkatalog | Start med katalog 0755 vägras |
| Barnets miljö | Lösenordet till PostgreSQL finns varken i `/proc/PID/cmdline` eller i någon logg, också efter en start med fel lösenord |
| Ström efter utloggning | En öppen ström avslutas inom en sekund |
| Logg | Varje åtgärd ger exakt en rad; ingen rad har en hemlighet |
| Aldrig i logg | Hela testloggen söks igenom efter varje hemlighet som testet använde |
| Process | Start som root eller med inställningsfil 0644 vägras |

Före frågan om merge körs också en säkerhetsgranskning över gatewaykoden.

## 10. Webbklienten

- `session.svelte.ts`: `signIn(användarnamn, lösenord)`, läget "välj lösenord" (länken tas ur fragmentet som
  koden i dag), bara servernivåns rättigheter.
- `company.svelte.ts`: företagslistan, `access` (roll, rättigheter, läge) och `company.can()`; de tolv filer
  som anropar `session.can` byter till den.
- `sign-in.svelte` får formuläret i lösenordsläge och behåller dagens kort i kodläge; ny
  `set-password.svelte`.
- `/`: ett företag leder direkt dit; flera ger en väljare med namn, nummer, roll och läge.
- Skalet: företagsbyte i sidofältets huvud; användarmenyn visar rollen i det här företaget och länkar till
  Mitt konto och administrationen.
- Nya sidor: `/account`, `/admin/users`, `/admin/companies`, `/admin/log`, `/c/[company]/members`.
- De befintliga Playwright-testerna kör vidare mot en ensam bokvärd (och är därmed provet på lokalt läge);
  nya tester använder fixturen `tests/e2e/gateway.ts`.

### 10.1 Som byggt (`feat/web-sign-in`)

- **Sessionen** (`session.svelte.ts`) frågar `GET /server` hur man loggar in här (`way`: `password` eller
  `code`) och har fått lägena `choose-password` och `link-invalid`. Länkens token tas ur adressens fragment
  på samma sätt som engångskoden, tas bort ur adressfältet och historiken och hålls bara i minnet.
  `signIn()`, `choosePassword()` (loggar inte in), `forgetLink()` och `renew()` (för lösenordsbytet i nästa
  gren).
- **Inloggningen** (`sign-in.svelte`): ett riktigt formulär med `autocomplete="username"` och
  `current-password`, utan rättstavning och automatisk versal i användarnamnet, och en knapp som visar det
  skrivna lösenordet (`password-field.svelte`). Fel besvaras med serverns kod översatt, lösenordsfältet töms
  och användarnamnet står kvar. Det finns ingen "glömt lösenordet"-funktion att klicka på: texten säger att
  en administratör ger en ny länk. Mot en ensam bokvärd visas kortet om `gcse open` som förut.
- **Välj lösenord** (`set-password.svelte`): ett fält (inte två) med `autocomplete="new-password"`, så att
  webbläsaren kan föreslå och spara; minst tolv tecken kontrolleras också i klienten. Efteråt visas
  inloggningen med beskedet att lösenordet är sparat. En förbrukad länk ger en egen sida med väg till
  inloggningen.
- **Start** (`routes/+page.svelte`): ett företag leder direkt dit; flera ger en lista med namn,
  organisationsnummer, roll och läge; inget företag ger en förklaring. `/?list` visar listan också för den
  som bara har ett.
- **Skalet:** den som når fler än ett företag får företagsnamnet i sidofältet som en meny med de andra
  företagen (med rollen i vart och ett) och "Alla företag". `company.reachable` håller listan.
- Den gemensamma ramen för sidorna utanför ett företag är `entry-frame.svelte`; formuläret ligger överst på
  små skärmar så att tangentbordet inte täcker knappen.
- **Tester:** fixturen `tests/e2e/gateway.ts` startar en riktig `gcse-gateway` per testfil (två företag,
  fyra användare, den byggda klienten) och `sign-in.spec.ts` har fem scenarier: inloggning med fel och rätt
  lösenord, väljaren och företagsbytet med tangentbordet, olika roll i olika företag (och att servern nekar
  det sidan inte visar), länken hela vägen (för kort lösenord, sparat, inloggad utan företag, länken en
  andra gång), och en session som avslutas av ett nytt lösenord. Kakans egenskaper läses i webbläsaren.
  Alla sidor går genom axe. De 56 äldre testerna kör oförändrade mot en ensam bokvärd; tillsammans 61.

### 10.2 Som byggt (`feat/web-admin`)

- **Sidorna utanför företagen** ligger i ruttgruppen `routes/(desk)` med en gemensam ram (`+layout.svelte`):
  en rad med Företag, Mitt konto och, för organisationens administratör, Användare, Alla företag och Logg
  (`desk-nav.ts`, filtrerad på servernivåns rättigheter). Företagsväljaren (`/`) ligger i samma ram. Inne i
  ett företag nås samma sidor från användarmenyn. Mot en ensam bokvärd visas inga av länkarna.
- **Mitt konto** (`/account`): lösenordsbyte (svaret ger den nya sessionen, `session.renew()`; ett dolt
  användarnamnsfält hjälper lösenordshanteraren), inloggade webbläsare med "Den här" och utloggning av de
  andra, och API-nycklar: en ny nyckel (namn, företag, högsta roll, sista dag) visas en gång i dialogen med
  en kopieringsknapp (`secret-once.svelte`) och finns sedan inte kvar på sidan.
- **Användare** (`/admin/users`): lägg till (länken visas en gång), byt namn, ny länk, stäng av och släpp in,
  ge och ta administratörsrollen. Serverns nej (sista administratören) visas som besked.
- **Alla företag** (`/admin/companies`): nytt anropsvillkor `GET /companies?all=true` (bara gatewayen, bara
  organisationens administratör) ger alla företag; de som administratören saknar roll i kommer utan `role`
  och med enbart `members.manage`. Nytt företag skapas med kontoplansmall och språk, med en
  `Idempotency-Key` per öppnad dialog; listan läser om sig tills företaget är inläst. Medlemmar i vilket
  företag som helst nås härifrån (`/admin/companies/[company]`).
- **Medlemmar** (`members-panel.svelte`, också på `/c/[company]/members` för företagets administratör, med
  menyraden Medlemmar under System): roll byts direkt i listan, användare läggs till på exakt användarnamn
  och tas bort; under listan visas det loggen har om företaget.
- **Logg** (`/admin/log`): senaste först, filter per företag, "Visa fler" med `after`. Åtgärderna har text på
  båda språken (`desk.logActions`); ett användarnamn som inte finns visas som okänt.
- **Tester:** `tests/e2e/admin.spec.ts` (fem scenarier mot en riktig gateway): nyckel som skapas, används
  och återkallas, utloggning av en annan webbläsare, lösenordsbyte med fel och rätt lösenord och fortsatt
  session; ny användare som väljer lösenord med länken, stängs av och släpps in, och sista administratören;
  nytt företag med BAS 2026 (1 280 konton) och medlemmar i ett företag utan egen roll; företagets
  administratör som sköter sina medlemmar men inte andras; loggen för organisationen och per företag.
  Alla sidor går genom axe. Tillsammans 66 Playwright-tester.

## 11. Bygge och CI

- Gatewayen byggs bara där libsodium, SQLite och libpq finns. De ärvda arbetsflödena från GnuCash installerar
  dem inte och rörs inte; forkens `se-ci.yml` sätter `-DGCSE_REQUIRE_GATEWAY=ON`, och där är ett saknat
  bibliotek ett fel.
- Nytt jobb **"GnuCash SE under ASAN"** i `se-ci.yml`: alla SE-tester under adressanalys, och ett fel där är
  ett fel (det ärvda ASAN-jobbet får misslyckas utan att arbetsflödet blir rött).
- Testerna heter `test-gcse-gateway-*` och följer därmed med i `ctest -R test-gcse-`.

### 11.1 Som byggt (`chore/gateway-groundwork`)

- Byggimagen har fått `libsodium-dev`, `libsqlite3-dev` och `libpq-dev` (eget lager), och webbimagen är
  ombyggd ovanpå den.
- `se/gateway/` med `gcse-gateway --version [--json]`, som frågar de tre biblioteken vad de är, och
  `test-gcse-gateway-links` (fyra testfall): inget av motorn bland de delade biblioteken, inga av
  kommandolagrets namn i programmet, de tre biblioteken länkade, och slutkod 2 för okänt kommando.
- `se-ci.yml`: de tre paketen och `-DGCSE_REQUIRE_GATEWAY=ON` i jobben med PostgreSQL och med webbläsare,
  och det nya jobbet "GnuCash SE under ASAN".
- K1-tabellen i `docs/roadmap.md` är rättad efter design 05 avsnitt 7.

### 11.2 Som byggt (`chore/shared-http`)

- **`se/common/` har fått biblioteket `gcse-common`**, utan något av motorn: `http-message` (begäran, svar,
  problemsvaret, huvudena som alla svar bär, adressens tolkning, tid), `roles` (de fyra rollerna och
  rättighetstabellen, med `permission_names()` och `lower_role()` som nya), `secret` (`secret_hex`,
  `same_secret`, `write_private`), `log`, `static` (webbklientens filer och CSP) och `transport`.
- **Transporten är en:** `Listener` läser en begäran i taget och lämnar över den som en `Exchange`, som
  besvaras genast, senare (från valfri tråd) eller tas över som ström (`stream`, `send`, `close`). Allt som
  nekas på transportnivå (två längder, extra byte efter begäran, dubbla huvuden, gränser) nekas därmed lika
  för bokvärden och gatewayen. `se/server/server.cpp` är kvar som bokvärdens del: kön till motortråden,
  händelseströmmen ur journalen, pulsen och stoppet (865 rader blev ca 300 där och ca 600 i transporten).
  Begäran bär nu också adressen som den kom (`target`), som proxyn skickar vidare oförändrad.
- En ström som har skickat klart har ingen tidsgräns tills det finns mer att skicka (förut hölls den vid liv
  av att pulsen kom oftare än skrivgränsen).
- **`gcse-server catalog [--json]`** skriver ut kontoplansmallar och rapportuppställningar med titlar på båda
  språken. `Catalog` kan inte flyttas ur bokvärden, eftersom den kontrollerar uppställningarna med
  kommandolagret; gatewayen frågar i stället bokvärden en gång vid start.
- **Bokvärden tömmer `GCSE_STORAGE_URI`** när den har läst den: värdet skrivs över där processen fick det
  (det som `/proc/PID/environ` visar) och tas ur miljön, så att inget den startar ärver det.
- **Fel från `gcse-server create`** skrivs som en JSON-rad på stderr (`event: error`, `code`, `detail`), som
  `serve` redan gjorde.
- Tester: nytt `test-gcse-common` (gtest, 9 testfall: rollerna, hemligheter, privata filer, problemsvaret,
  adresser, nycklar, lyssningsadresser); `test-gcse-server` har fått tre fall (37): JSON-raden, katalogen
  och den tömda miljön. Att transporten gör som förut bevisas av de oförändrade testerna mot bokvärdens
  socketar.

### 11.3 Som byggt (`chore/gateway-operations`)

- **[`docs/operations.md`](../operations.md)** beskriver hur gatewayen körs på en server: första uppsättningen, var
  bokföringen ligger, säkerhetskopiering och återställning, uppgradering, loggar, vad proxyn ska göra, och
  felsökning.
- **Exempel** i `se/gateway/examples/`: `gateway.conf` (ett test läser in den, också med allt bortkommenterat
  påslaget, så att exemplet inte kan bli ogiltigt), `gcse-gateway.service` (granskad med
  `systemd-analyze verify`; inte provkörd under systemd) och `Caddyfile` (inte provkörd: ingen Caddy i
  byggmiljön).
- **`util/se/web-preview`** startar nu gatewayen med två användare och två företag; den ensamma bokvärden
  finns kvar som `book-host`. Det gamla provföretaget tas in som en kopia. Hittat på vägen: en bok som den
  ensamma bokvärden lämnat låst vägras av `company adopt` (gatewayen bryter bara sina egna lås), så skriptet
  låter först en bokvärd öppna och stänga kopian med `--break-lock`; och gatewayen vägrade läsa en
  inställningsfil som byggkatalogens ärvda åtkomstlista hade gjort läsbar för andra, trots `umask 077`.

## 12. Mätningen för K1 (gren 10)

Gränserna står i design 05 avsnitt 7. Det som inte har gått att mäta tidigare är köväntan med 20 samtidiga
användare, webbklientens start och antal öppna företag per GB.

- **Lastgenerator** i Python (standardbiblioteket), en process per simulerad användare, så att mätningen inte
  begränsas av Pythons egen låsning. En kalibrering mot ett anrop som inte rör motorn ger brusgolvet.
- **Böcker** med 10 000 och 50 000 verifikationer, optimerat bygge, PostgreSQL genom `pg-env`, SQLite som
  andra rad.
- **Scenarier:** S1: 20 användare med cirka 2 s tanketid (70 % läsningar, 20 % skrivningar, 8 % rapporter,
  2 % bokföringsplan). S2: 20 användare utan paus i två minuter. S3: S1 medan någon kontrollerar bokföringen
  och bokför en månad. Förslag: gränsen 100 ms köväntan döms mot S1; S2 och S3 redovisas.
- **Avläsning:** köväntan och motortid ur `Server-Timing`, som gatewayen släpper igenom och lägger sin egen
  tid till; minne per företag ur `/proc/PID/smaps_rollup`; serverstart ur uppmätt laddtid; webbklientens
  start med Playwright från inloggning till första vy; företag per GB genom att starta 5, 10 och 20 kopior.

### 12.1 Som byggt (`feat/k1-measurements`)

- **`se/tools/gcse-load.py`**: lastgeneratorn. En process per användare med egen nyckel, blandningen ovan,
  paus med `--think` (0 för S2) och `--heavy` för S3. Först en kalibrering mot `/health`. Redovisar antal,
  nekade och percentiler för väntan, kö och motortid per slag av anrop, som text och som JSON.
- **`util/se/k1-measure`**: kör hela mätningen i byggcontainern genom `pg-env`: gör böckerna med
  `gcse-bench`, tar in dem i en gateway (`company adopt`), läser laddtiden ur gatewayens logg och bokvärdarnas
  minne ur `/proc`, kör S1, S3 och S2 mot varje bok i PostgreSQL och SQLite, och med `--density` startar den
  5, 10 och 20 företag för måttet företag per GB.
- **`gcse-bench generate`** skriver nu företagets namn, valuta och språk i boken. Utan dem öppnade bokvärden
  inte mätböckerna (`company.currency-missing`); det var den risk som planen pekade ut.
- **Webbklientens start** mäts med `se/web/tests/k1/client-start.spec.ts` (egen konfiguration
  `playwright.k1.config.ts`, inte en del av testerna), mot en gateway som fixturen i `tests/e2e/gateway.ts`
  startar med boken som `k1-measure` lämnat.
- **Resultatet** och förslaget till beslut står i [design 05](05-server-architecture.md) avsnitt 7.1. I korthet:
  vid 10 000 verifikationer klaras alla gränser; vid 50 000 klaras inte köväntan med 20 användare, och
  orsaken är två genomsökningar i kommandolagret (verifikationslistan och saldobalansen), inte motorn.
- **Efter säkerhetsgranskningen** (inga fynd över ribban; iakttagelserna står i granskningens rapport): en
  lösenordslänk för en användare som finns skapas bara i en webbläsarsession, så att en nyckel inte kan byta
  någons lösenord; en nyckel som är bunden till ett företag eller en roll får inte lista ägarens övriga
  nycklar; ett databasfel när ett företag skapas ger ett svar (503) i stället för att avsluta gatewayen; och
  sidan Mitt konto säger att nycklarna överlever ett lösenordsbyte och bör ses över.

## 13. Det som inte ingår

- OIDC, betrodda huvuden från en auth-proxy, enhetskod för `gcse` över nätet och tvåfaktor (steg 14). `gcse`
  talar därför med gatewayen bara på samma dator eller genom en SSH-tunnel i det här steget.
- Självregistrering, kvoter, flera organisationer i gränssnittet, PostgreSQL som kontrolldatabas och
  containeravbild (steg 16). E-postutskick av länkar (steg 10).
- Administrationskommandon i `gcse`: webbklienten är administrationsytan, och `gcse-gateway` räcker för att
  komma igång.
- Stopp av bokvärdar som står oanvända. Laddtiden sparas per företag, så att regeln kan komma senare.
- Idempotensnycklar som överlever en omstart av bokvärden (design 08 avsnitt 7, oförändrat).
