# Design 09 – webbklienten

Status: **utkast 2026-12-03** (steg 5 i [färdplanen](../roadmap.md)). Byggt hittills: bokvärdens del
(`feat/web-session`, avsnitt 3.3) och stommen med designsystem, inloggning och skal (`feat/web-foundation`,
avsnitt 5.3). Här granskar Isak utseende och skiss; därefter byggs resten enligt avsnitt 9. Bygger på
[design 05](05-server-architecture.md), avsnitt 4, och [design 08](08-book-host-and-api.md).

## 1. Vad steget bygger

Webbklienten är det enda gränssnitt GnuCash SE ska ha, för bokföring och för administration. Steg 5 ger den
kärnan: 5a designsystem, inloggning, kontoplan och verifikationsregistrering utan mus; 5b rapporter, lås,
rättelse, historik, räkenskapsår och inställningar.

Gatewayen (konton, lösenord, flera företag) är steg 6 och finns inte än. Webbklienten byggs därför mot en
ensam bokvärd i lokalt läge. Adresserna (`/c/[företag]/…` i klienten, `/api/v1/companies/{company}/…` i API:t)
är redan de som gäller bakom gatewayen, så ingenting flyttas när den kommer.

Beslut av Isak 2026-12-03:

| Fråga | Beslut |
|---|---|
| Granskning under bygget | SSH-tunnel till en port på utvecklingsservern, och skärmbilder ur de automatiska testerna |
| Registrering i 5a | Klassisk tabell med Debet/Kredit, snabbrad och konteringsmallar |
| Designsystem | Tailwind CSS och shadcn-svelte, på villkor att båda är helt fria (avsnitt 5.1) |
| Arbetsgång | Skiss, stomme, designsystem med provsida och inloggning först; granskning innan kontoplan och registrering byggs |

## 2. Översikt

```
webbläsare                                   gcse-server (bokvärd, lokalt läge)
  SvelteKit, statiska filer  <--- GET / ---   webbroten (--web-root), läst till minnet
  datalager (fetch)          <-- /api/v1 -->  App::prepare: vem? får den? -> motortråden
  sessionskaka + CSRF-huvud                    Sessions (i minnet)
```

- Klienten är statiska filer (SvelteKit i SPA-läge). Ingen serverrendering och ingen Node-process i drift.
- Allt klienten gör, gör den genom API v1. Den har inga egna vägar in i boken.
- `se/api/openapi.yaml` är källan: klientens typer genereras ur den.

## 3. Bokvärden: webbroten och webbläsarsessionen

### 3.1 Statiska filer

`gcse-server serve --web-root KATALOG` serverar webbklienten. Flaggan godtas bara tillsammans med TCP på
loopback och utan `--trust-headers`; den slår också på webbläsarsessionerna (3.2).

- Hela webbroten läses till minnet när bokvärden startar (sökväg, innehåll, typ, ETag). Inget filsystem rörs
  per anrop, så en adress kan aldrig leda ut ur katalogen, och nätverkstråden väntar aldrig på en disk.
  Tak: 5 000 filer och 64 MiB.
- Statiska filer besvaras efter kontrollen av `Host` (skyddet mot DNS rebinding) och utan inloggning: klienten
  är fri programvara och innehåller inga hemligheter.
- Allt under `/api` är och förblir API: okända adresser där ger `problem+json`, aldrig klientens sida.
- En adress utan filändelse som inte är en fil ger `index.html` (klienten har egna adresser, t.ex.
  `/c/…/vouchers`). En saknad fil med ändelse ger 404. Bara GET och HEAD.
- Cache: filer under `/_app/immutable/` (namn med kontrollsumma) får `immutable`; allt annat `no-cache` med
  ETag, så att en ny version av klienten slår igenom direkt.
- Säkerhetshuvuden på varje statiskt svar:

  | Huvud | Värde |
  |---|---|
  | `Content-Security-Policy` | `default-src 'self'; script-src 'self' …; style-src 'self' …; img-src 'self' data:; font-src 'self'; connect-src 'self'; object-src 'none'; base-uri 'none'; form-action 'self'; frame-ancestors 'none'` |
  | `X-Content-Type-Options` | `nosniff` |
  | `Referrer-Policy` | `no-referrer` |
  | `Cross-Origin-Resource-Policy`, `Cross-Origin-Opener-Policy` | `same-origin` |

  SvelteKit lägger ett litet startskript direkt i `index.html`. Bygget skriver dess kontrollsumma i filen
  `gcse-web.json` i webbroten (`{"script-src": ["'sha256-…'"], …}`), som bokvärden läser och lägger till i
  policyn. Filen serveras inte. Bara kontrollsummor godtas där (och `'unsafe-inline'` för `style-src-attr`,
  om komponentbiblioteket visar sig kräva det); allt annat i filen gör att bokvärden vägrar starta.

### 3.2 Webbläsarsessionen i lokalt läge

En webbläsare kan inte visa en token ur en fil. I lokalt läge byter den i stället en **engångskod** mot en
**sessionskaka** (design 05, avsnitt 4.1).

| Anrop | Vem | Vad |
|---|---|---|
| `POST /api/v1/session/codes` | bara med token | Ger en engångskod och adressen att öppna: `http://127.0.0.1:PORT/#code=…` |
| `POST /api/v1/session` | vem som helst, med en giltig kod | Byter koden mot en sessionskaka. Svarar med användare, roll, rättigheter och CSRF-värde |
| `GET /api/v1/session` | inloggad | Vem jag är och vad jag får göra (alla inloggningssätt) |
| `DELETE /api/v1/session` | inloggad | Avslutar webbläsarsessionen |

- **Koden** är 256 slumpade bitar, gäller en gång och i 60 sekunder (högst 10 minuter om den som begär den
  säger det). Högst åtta koder kan vara utestående. Ingen kod skapas när bokvärden startar, och ingen kod
  skrivs i klart-raden eller loggen: den som har token begär en när den behövs.
- **`gcse open`** begär en kod och öppnar adressen i webbläsaren, eller skriver ut den (`--print`, och alltid
  när det inte finns någon skärm).
- **Koden ligger i adressens fragment** (`#code=`). Fragmentet skickas aldrig till servern och följer inte med
  i `Referer`. Klienten frågar först `GET /session`; är den redan inloggad bryr den sig inte om koden. Annars
  byter den in koden och tar sedan bort den ur adressfältet.
- **Kakan** heter `gcse_session_<port>` och sätts med `HttpOnly; SameSite=Strict; Path=/api`. Porten står i
  namnet därför att kakor inte skiljer på portar: två bokvärdar på samma dator skulle annars skriva över
  varandras. `Secure` går inte att sätta över http på loopback.
- **Skydd mot andra webbsidor.** Kakans `SameSite` räcker inte: en sida på en annan port på samma dator
  räknas som samma webbplats. Med kak-inloggning kräver därför varje ändrande anrop (allt utom GET och HEAD)
  att `Origin` finns och är bokvärdens egen, och att huvudet `X-GCSE-CSRF` bär sessionens CSRF-värde, som bara
  den egna sidan kan läsa ur svaret på `GET /session`. Finns `Sec-Fetch-Site` ska den vara `same-origin`.
- **Lägena blandas inte.** `Authorization` och sessionskaka i samma anrop nekas (400), på samma sätt som
  gatewayens huvuden nekas över TCP. Kakan godtas aldrig över Unix-socket, och aldrig på en bokvärd utan
  webbrot. `Cookie` får bara anges en gång.
- **Vem sessionen är.** Användaren och rollen som bokvärden startades med (`--user`, `--role`). Riktiga konton
  kommer med gatewayen, som då äger sessionerna; kontraktet mot klienten (`GET /session`, CSRF-huvudet) är
  detsamma.
- **Sessionerna ligger i minnet**, högst 64 åt gången, och upphör efter tolv timmar utan anrop. De försvinner
  när bokvärden startas om; klienten visar då att sessionen är slut och behåller ett påbörjat utkast (4.4).
- Sessionsanropen besvaras utan motorn och innan företaget är inläst, så att klienten är framme direkt och
  kan visa att boken läses in (kravet på högst 3 sekunder, design 05).

### 3.3 Som byggt (gren A1)

| Del | Var |
|---|---|
| Statiska filer | `se/server/static.hpp/.cpp` (`StaticFiles`), inläst av `main.cpp` vid `--web-root`; kroken i `App::prepare` (`se/server/app.cpp`) direkt efter kontrollen av `Host` och `Origin` |
| Sessioner | `se/server/session.hpp/.cpp` (`Sessions`, med injicerbar klocka för testerna); inloggningssätten (`Login`: gateway, token, webbläsare) avgörs på ett ställe i `App::prepare` |
| API | Fyra anrop i `se/api/openapi.yaml` (nu 35) och scheman `Session`, `SessionCode`, `NewSessionCode`, `SessionRequest`; parametern `X-GCSE-CSRF` |
| `gcse open` | `se/cli/gcse.cpp`: öppnar med `xdg-open` där det finns en skärm, annars (och med `--print`) skrivs adressen ut och koden gäller i fem minuter |

- `POST /session/codes` och `POST /session` svarar 201. Reglerna "det som skapar tar `Idempotency-Key`" och
  "det som ändrar tar `If-Match`" gäller resurser i ett företags bok (`/companies/…`), inte sessionen;
  kontrollen av beskrivningen (`check-openapi.py`) säger nu det.
- Nya felkoder: `session.code-invalid` (401; koden är fel, använd eller för gammal), `session.ended` (401;
  kakan pekar på en session som inte finns längre), `session.csrf` (403; CSRF-värdet saknas eller är fel) och
  `session.unavailable` (404; bokvärden serverar ingen webbklient). `request.origin` (403) ges också när en
  ändring med kaka saknar `Origin` eller har `Sec-Fetch-Site` annat än `same-origin`.
- Bara token-innehavaren får begära koder; en webbläsarsession kan inte skapa fler sessioner.
- En adress med `..` eller `//` ger 404 också när den saknar filändelse, i stället för klientens sida.
- Alla svar, även API:ts, bär nu `Cross-Origin-Resource-Policy: same-origin`.
- Tester: `test-gcse-http` 27 testfall (sju nya: filer, kontroll av `gcse-web.json`, sessionslagret, och fyra
  med en webbläsare mot kärnan), `test-gcse-server` 33 (sju nya mot processen), `test-gcse-contract` utför
  alla 35 anrop, `test-gcse-cli` provar `gcse open`.

## 4. Webbprojektet (`se/web/`)

### 4.1 Uppbyggnad

| Del | Val |
|---|---|
| Ramverk | SvelteKit med `adapter-static` i SPA-läge (ingen serverrendering), Svelte 5, TypeScript i strikt läge, Vite |
| Adresser | `/` (start och inloggning), `/c/[company]/accounts`, `/c/[company]/vouchers`, `/c/[company]/vouchers/new`, …; `/dev/components` (provsidan) |
| API-typer | Genereras ur `se/api/openapi.yaml` med `openapi-typescript`; anrop med `openapi-fetch` |
| Datalager | Ett tunt lager ovanpå: `ETag` och `If-Match`, `Idempotency-Key` på det som skapar, CSRF-huvudet, och fel som `problem+json` |
| Licens | AGPL-3.0-or-later, SPDX-huvud i varje fil; inkopierade komponenter behåller MIT |

### 4.2 Språk

Svenska och engelska, som egna typade kataloger: `sv.ts` är källan och `en.ts` måste uppfylla samma typ, så
en saknad text är ett kompileringsfel. Inget bibliotek för det; två språk motiverar inte ett till
beroendeträd.

Fel från servern visas på användarens språk genom felkoden (`code`), inte serverns text. Ett test kräver att
varje felkod som bokvärden kan ge har en text på båda språken. Motorns egna nekanden (`lock.refused` m.fl.,
som bär motorns text på företagets språk) visas med serverns text under en översatt rubrik.

### 4.3 Belopp och datum

- Belopp är decimaltal som text hela vägen. En egen liten modul räknar i heltal (miljondelar, API:ts
  upplösning); flyttal används aldrig.
- Inmatning på svenskt vis: komma som decimaltecken, mellanrum som tusentalsavgränsare, punkt godtas.
- Datum: `ÅÅÅÅ-MM-DD` visas och sparas. Kortformer vid inmatning: `15` (den 15:e i den månad som visas),
  `15/1` (15 januari i aktuellt år), och `+` eller `-` som stegar en dag.

### 4.4 Tillstånd

- Det klienten visar läser den från servern; efter en egen ändring läser den om det som ändrades. Vid 412
  (någon annan hann före) visas ett besked och det nya innehållet. Ändringsström, närvaro och konfliktvisning
  är steg 13.
- **Utkast.** En påbörjad verifikation hålls i `sessionStorage`, så att den överlever omladdning och ny
  inloggning.
- Val som bara gäller den som tittar (tema, språk, sidofältets läge) ligger i `localStorage`.

## 5. Designsystemet

### 5.1 Grund och licenser

Tailwind CSS 4 och komponenter ur shadcn-svelte, incheckade under `se/web/src/lib/components/ui/`.
shadcn-svelte är inget bibliotek som följer med i drift, utan ett verktyg som kopierar in komponenternas
källkod; filerna blir projektets egna och anpassas här.

Isaks villkor är att allt är fri programvara. Enligt npm-registret 2026-12-03:

| Paket | Licens |
|---|---|
| tailwindcss, @tailwindcss/vite | MIT |
| shadcn-svelte, bits-ui, tailwind-merge, tailwind-variants, clsx, tw-animate-css | MIT |
| svelte, @sveltejs/kit, vite, vitest, openapi-typescript, openapi-fetch | MIT |
| typescript, @playwright/test | Apache-2.0 |
| @lucide/svelte (ikoner) | ISC |
| Inter (typsnitt) | OFL-1.1 |
| lightningcss (byggtid), @axe-core/playwright (test) | MPL-2.0 |

Tailwind Labs säljer färdiga mallar under namnet Tailwind Plus; de används inte. Villkoret hålls av en
**licenskontroll** i CI: ett eget skript går igenom hela det låsta beroendeträdet och faller på varje licens
som inte står på listan (MIT, ISC, BSD-2/3-Clause, Apache-2.0, OFL-1.1, MPL-2.0, 0BSD, CC0-1.0, BlueOak-1.0.0,
Unlicense). Skriptet skriver också `THIRD-PARTY-NOTICES`. Licenstexterna ligger i `se/LICENSES/`.

### 5.2 Utseende och tillgänglighet

- Egna designtokens (CSS-variabler) för färg, typografi, avstånd och täthet. Bokföring är tabeller och
  siffror: tätt men luftigt nog att läsa, tabellsiffror (`font-variant-numeric: tabular-nums`), belopp
  högerställda.
- Ljust och mörkt läge; systemets val är utgångsläget. Färgerna är par (`light-dark()`), och sidan följer
  `color-scheme`; ett eget val ligger i `<meta name="color-scheme">` och sätts av ett litet skript i egen fil
  före första målningen (inget inbäddat skript, för policyn i 3.1). Ingen klass sätts av skript, så sidan är
  rätt även innan skripten har körts.
- Inter, självhostad. Lucide-ikoner. Inga resurser hämtas från andra servrar.
- WCAG 2.2 AA: kontrast, synligt fokus som inte skyms av klistrade rubriker, tryckytor minst 24 px,
  `prefers-reduced-motion`, `forced-colors`. Varje vy kontrolleras med axe i testerna.
- **Tangentbordet först.** Allt går att göra utan mus. Kommandopalett (Ctrl+K) för att gå till en vy eller
  utföra en åtgärd, och en hjälpruta (Ctrl+/) med kortkommandona. Inga kortkommandon på en ensam tangent: en
  sådan skulle slå till medan någon skriver eller talar till datorn.
- **Provsidan** `/dev/components` visar varje komponent i båda teman och på båda språken. Den är underlaget
  för Isaks granskning och för skärmbilderna.

### 5.3 Som byggt (gren A2)

| Del | Var |
|---|---|
| Stomme | `se/web/`: SvelteKit 3.4, Svelte 5.60, Vite 8, Tailwind 4.3, TypeScript 6.0 (projektmallens val; `openapi-typescript` 7 anger TypeScript 5 som sitt krav men körs här med projektets), allt med exakta versioner i `package.json` |
| Designsystem | `src/routes/layout.css` (tokens), 25 komponenter ur shadcn-svelte 1.8 (förinställningen "nova", tät) under `src/lib/components/ui/`, Inter, Lucide |
| Språk, tema | `src/lib/i18n/` (`sv.ts`, `en.ts`), `src/lib/theme.svelte.ts`, `static/theme.js` |
| Datalager, session | `src/lib/api/client.ts`, `src/lib/session.svelte.ts`, `src/lib/company.svelte.ts` |
| Skal | `src/lib/components/app/`: sidofält, kommandopalett (Ctrl+K), tangentbordshjälp (Ctrl+/), meny för tema och språk, inloggningssida |
| Vyer | `/` (vidare till företaget), `/c/[company]` (översikt), platshållare för kontoplan och verifikationer, `/dev/components` (provsidan) |
| Byggmiljö | imagen `gnucash-future-web` (`util/se/containers/future-web/`: Node 24.21, Playwright 1.65 med Chromium), `util/se/web-env`, `util/se/web-preview` |
| CI | jobben "GnuCash SE web client" och "GnuCash SE web client in a browser" i `se-ci.yml` |

- **Det som kopierades in ändrades på fyra ställen:** fasta engelska texter ("Close", "Toggle Sidebar") tas ur
  språkkatalogerna; sidofältet minns sitt läge i `localStorage` i stället för i en kaka (som annars skulle
  skickas till servern); sidofältets innehållsyta är inte längre ett `<main>` (vyn är det); och
  kommandopalettens namn ligger inne i dialogen. Biblioteket `mode-watcher` används inte; temat sköts enligt
  5.2.
- **Menyn för tema och språk stannar öppen** efter ett val, så att båda kan ställas in i ett svep.
- **Innehållspolicyn i praktiken:** ett inbäddat skript (SvelteKits start) släpps in genom sin kontrollsumma,
  och `style`-attribut tillåts (`style-src-attr 'unsafe-inline'`), eftersom komponenterna sätter mått och
  lägen på elementen. Stilmallar och skript i övrigt bara från servern själv. Inga brott mot policyn i
  testerna.
- **Härdning i bokvärden som följde med:** API-anrop med `Sec-Fetch-Site` annat än `same-origin` eller `none`
  nekas (403) innan någon inloggning prövas, vad de än gäller; statiska svar bär `X-Frame-Options: DENY` och
  en `Permissions-Policy` som stänger av kamera, mikrofon, plats, betalning och USB.
- **Licenskontrollen:** 291 paket i det låsta trädet, alla på listan (227 MIT, 24 Apache-2.0, 14 MPL-2.0,
  10 ISC, 8 BSD-2-Clause, 3 BlueOak-1.0.0, 2 BSD-3-Clause, och ett vardera av OFL-1.1, Python-2.0, 0BSD och
  "MIT OR CC0-1.0"). Ett paket, `svelte-toolbelt`, anger ingen licens i `package.json`; det levereras med
  MIT-licensens text och är kontrollerat för hand. `THIRD-PARTY-NOTICES` och Inters licens följer med den
  byggda klienten.
- **Tester:** 83 enhetstester (bland annat att språken har samma texter och att varje felkod i serverns
  källkod har en text på båda språken) och 11 tester i Chromium mot en riktig bokvärd: inloggning med
  engångskod, utloggning, en session som servern inte längre känner, tangentbordet, tema och språk,
  provsidan i fyra kombinationer. Varje test kontrolleras med axe (WCAG 2.2 AA) och faller på brott mot
  innehållspolicyn.
- **Inte gjort än:** utvecklingsserver med snabb omladdning (Vite) mot en bokvärd; i dag byggs klienten och
  serveras av `gcse-server`.

## 6. Vyer i 5a

### 6.1 Skal

Sidofält med vyerna, företagets namn, språk och tema, vem som är inloggad, länk till källkoden (ur
`GET /server`; AGPL, avsnitt 13). Läget "företaget läses in" (503 `company.loading`) visas med förlopp i
stället för en tom sida, och "sessionen är slut" med hur man loggar in igen (`gcse open`).

### 6.2 Kontoplan

Lista med nummer, namn, typ, valuta och saldo; sök på nummer eller namn; lägg till, ändra, ta bort. Saldona
hämtas ur saldobalansen (`GET …/reports/trial-balance`) och läggs ihop med kontolistan i klienten; inget nytt
anrop behövs. Ett konto som används kan inte tas bort (409 `account.in-use`), och det sägs i klartext.

**Som byggt (gren B, `feat/web-accounts`).** Vyn `src/routes/c/[company]/accounts/+page.svelte`. Sökningen
träffar ett nummer från dess början och ett namn var som helst. Dolda konton visas först när man ber om det.
Formuläret ligger i en dialog med webbläsarens egna fält och listor; ett fel från servern fästs på fältet
det gäller (`field`) och fältet får fokus. Valutan går bara att ange när kontot läggs upp. Ändring skickar
bara det som ändrats, med `If-Match`; har någon annan hunnit före visas ett besked och det senaste läses in,
och ingenting skrivs över. Den som saknar `accounts.write` ser kontoplanen utan knappar. Med vyn kom
`src/lib/money.ts` (belopp som heltal i miljondelar; tolkning av svensk inmatning; formatering per språk),
`src/lib/dates.ts` och `src/lib/api/errors.ts` (serverns fel som text på användarens språk).

### 6.3 Verifikationer

En **verifikationslista** (senaste först, urval på datum, serie, bokförd eller inte, konto) och
**registreringen**. De tre sätten att mata in delar en modell, `VoucherDraft`: tolkning, kontroll och
omvandling till API:ts `NewVoucher` ligger där, och tabellen är en vy över den.

**Tabellen**

- Huvud: datum, serie, text. Rader: konto, benämning (visas, skrivs inte), debet, kredit, radtext.
- En vanlig tabell med riktiga inmatningsfält, inte `role="grid"`: rutnätsmönstret har två lägen (flytta och
  skriva), och här är varje cell alltid skrivbar. Varje fält namnges av kolumnrubriken och radens nummer.
- Kontofältet är en combobox: skriv nummer eller del av namn; nummerträffar före namnträffar.
- Tangenter:

  | Tangent | Gör |
  |---|---|
  | Tab, Skift+Tab | Nästa och föregående fält, i ordning |
  | Enter | Nästa fält; i en tom kontocell på sista raden: spara, om differensen är noll |
  | Ctrl+Enter | Spara, varifrån som helst |
  | Pil upp, pil ned | Samma kolumn i raden över eller under (när kontolistan är stängd) |
  | `=` i ett beloppsfält | Fyller i det som återstår för att verifikationen ska balansera |
  | Alt+Insert, Ctrl+Delete | Ny rad, ta bort raden |

- Differensen mellan debet och kredit visas hela tiden, och läses upp för skärmläsare när ett fält lämnas.
- Klienten kontrollerar allt själv innan den skickar (servern rapporterar ett fel i taget); serverns fel
  fästs på rätt cell genom `field` (`lines[2].amount`).
- Ett datum i en låst period varnas för direkt, inte först vid sparning.
- Efter sparning: ett besked, och en ny tom verifikation med samma datum och serie och markören i datumfältet.
- Preliminära verifikationer kan ändras och tas bort (`If-Match`, 412 hanteras). Bokförda visas låsta, med
  rättelse i 5b.
- Belopp i annan valuta: kolumnen för kontots valuta visas när ett konto i annan valuta är valt, och
  `foreign_amount` bevaras alltid vid redigering.

**Som byggt (gren C, `feat/web-vouchers`).**

| Del | Var |
|---|---|
| Modellen | `src/lib/vouchers/draft.ts`: raderna håller det som skrivits, rätt eller fel; summor, differens, `=` (det som återstår), kontroll som säger allt som är fel på en gång, och omvandling till och från API:t med radnycklar, så att serverns `lines[2].amount` hamnar på rätt cell |
| Kontofältet | `src/lib/components/app/account-combobox.svelte`: ARIA-combobox med lista. Fokus stannar i fältet; listan ritas överst (`popover`) så att tabellens ram inte skär av den |
| Formuläret | `src/lib/components/app/voucher-editor.svelte`, använt av `…/vouchers/new` och `…/vouchers/[voucher]` |
| Listan | `…/vouchers/+page.svelte`: senaste först (`order=desc`), 50 åt gången med "Visa fler", urval på datum, serie, status och konto |
| Datum | `parseDateInput()` i `src/lib/dates.ts`: `15`, `15/1`, `0115`, `260115`, `+`, `-`, `+3` |

- Kontofältet: en siffra eller en del av namnet öppnar listan; nummerträffar före namnträffar; Enter och Tab
  tar det utpekade kontot; Alt+pil ned öppnar listan utan att något skrivits. När listan är stängd är pilarna
  formulärets (raden över eller under). Ett exakt nummer, eller en enda träff, blir kontot när fältet lämnas.
- Det finns alltid en tom rad sist att fortsätta i, och en verifikation har minst två rader.
- Fel visas samlat överst (`role="alert"`) med radnummer, varje felaktigt fält är märkt (`aria-invalid`) och
  pekar på sin text, och det första felaktiga fältet får fokus. Ett fel försvinner när fältet skrivs i.
- Differensen syns hela tiden men läses upp först när ett beloppsfält lämnas.
- Utkastet till en ny verifikation ligger i `sessionStorage` (`gcse-draft-<företag>`) tills det sparas eller
  töms. Efter sparning börjar nästa med samma datum och serie, med datumet markerat.
- En bokförd verifikation visas som den står, utan fält. En preliminär ändras (PUT med `If-Match`) eller tas
  bort efter en fråga; har någon annan ändrat den sägs det, och ingenting skrivs över.
- Tillägg i API:t: `order=asc|desc` på `GET …/vouchers` (`VoucherQuery.descending` i kommandolagret).
- Två fel som testerna i webbläsare hittade under bygget: sidan läste in sig två gånger och tömde då det som
  hunnit skrivas, och listan tappade ett urval som ändrades medan ett svar var på väg. Båda är rättade
  (en inläsning; bara svaret på den senaste frågan visas).

**Snabbraden**

En hel verifikation på en rad, i samma form som `gcse voucher add` med några tillägg:

```
15 Hyra januari 5010:12000 1930:=
[datum] [text …] KONTO:BELOPP[@UTLÄNDSKT] …
```

- Datumet är valfritt (annars det som står i huvudet) och tar kortformerna i 4.3.
- Kolonet gör raderna entydiga mot texten. Positivt belopp är debet och negativt kredit; `=` är det som
  återstår; `12000k` och `12000d` godtas som kredit och debet.
- Raden tolkas i klienten medan man skriver och förhandsvisas i tabellen; Enter flyttar över den dit, och
  ytterligare ett Enter sparar (eller Ctrl+Enter direkt).

**Som byggt (gren D, `feat/web-quick-line`).** Tolkningen ligger i `src/lib/vouchers/quick-line.ts` och
fältet i `src/lib/components/app/quick-line.svelte`, överst på sidan för ny verifikation (fältet före datumet,
Skift+Tab från start).

- En del som är ett kontonummer, ett kolon och ett belopp är en rad; allt annat är datum och text. Första
  delen är datumet om den går att läsa som ett (annars behåller verifikationen tabellens datum).
- Belopp: positivt är debet, negativt kredit; `k` (eller `c`) och `d` efter beloppet säger sidan och går före
  tecknet; `=` är det som återstår, på högst en rad; efter `@` står beloppet i kontots valuta.
- Det som inte går att tolka sägs del för del ("4711:100: kontot finns inte"), i förhandsvisningen medan man
  skriver och högt (`role="alert"`) först när raden bes bli tagen. En rad med fel ändrar ingenting.
- Enter lägger raden i tabellen och ställer fokus på spara-knappen, så att ett Enter till sparar. Ctrl+Enter
  sparar direkt. Efter en sparning som kom från snabbraden börjar nästa verifikation där.
- Nästa rad kan skrivas och skickas medan den förra verifikationen är på väg till servern: raden väntar då
  i sitt fält tills tabellen är fri. (Rättat 2026-12-09: tidigare skrevs raden in i den förra verifikationens
  tabell, sparningen hoppades över och raden försvann utan besked. Felet syntes först i CI, där servern är
  långsam.) Sparades inte den förra verifikationen ligger raden kvar i fältet och inget skrivs över.
- Anrop av mallar (`/hyra 12000`) kom med mallarna i gren E; se nedan.

**Konteringsmallar**

- En mall har namn, text, serie och rader. Varje rad har konto, sida (debet eller kredit), radtext och en
  fördelning: fast belopp, procent av mallens belopp, eller "resten". Exakt en rad är "resten" och tar
  avrundningen.
- Används ur tabellen (välj mall, ange belopp) eller ur snabbraden: `/hyra 12000`.
- Ny resurs `…/voucher-templates` (lista, skapa, hämta, ändra, ta bort; `ETag` och `If-Match`). Läsning för
  alla roller, skrivning för administratör och redovisare.
- Lagring: platta nycklar `se-template:<id>` i bokens data genom nya funktioner i SE-modulen, inom en
  kommandotransaktion. Inställningsfunktionen (`gnc_se_book_set_setting`) duger inte: den för in hela värdet
  i behandlingshistoriken vid varje ändring och tar högst 40 tecken i namnet. Tak: 200 mallar, 40 rader per
  mall.
- En malländring ger en kort händelse i behandlingshistoriken (mallens namn, inte innehållet). Ett konto som
  en mall pekar på kan inte tas bort.

**Som byggt (gren E, `feat/web-templates`).** Mallarna går genom alla lager.

- **Motorn** (`libgnucash/se`): `gnc_se_book_get_templates/get_template/set_template/remove_template`. En
  mall är en nyckel `se-template:<id>` på boken (id = 32 hexsiffror), med värdet
  `<namnets längd>:<namn><innehåll>`, alltså en rad i SQL-backenden. Motorn tolkar inte innehållet; den
  håller taken (200 mallar, 3 500 byte för namn och innehåll, inga styrtecken), ser till att två mallar inte
  heter lika och för in "Konteringsmallen ”X” lades till / ändrades / togs bort" i behandlingshistoriken
  (typ `settings`). En ändring som inte ändrar något ger ingen händelse.
- **Kommandolagret** (`se/core`): `Company::templates()`, `voucher_template()`, `create_template()`,
  `update_template()`, `delete_template()`. Innehållet lagras som text: `1;` (formatet), verifikationens
  text, serien, och per rad konto, sida, fördelning, värde och radtext, med `|` emellan och `;` efter;
  `%`, `;`, `|` och styrtecken i texterna skrivs som `%XX`. Kontroller: namn (högst 60 tecken, en rad, inga
  blanksteg först eller sist, unikt oavsett skiftläge), serie, 2–40 rader, konton som finns och går att
  bokföra på, precis en restrad, värde över noll (belopp med valutans decimaler, procent högst 1000).
- **Avvikelse från planen:** ett konto som en mall använder nekas med den egna koden
  `account.in-template` (inte `account.in-use`), så att klienten kan säga varför. Samma kod nekar att göra
  ett sådant konto till rubrikkonto. Restraden har ingen sida: den hamnar där verifikationen går jämnt upp.
- **API:t:** `/companies/{company}/voucher-templates` och `…/{template}` (fem anrop; API:t har därmed 40).
  Läsning med `vouchers.read`, skrivning med den nya rättigheten `templates.write` (administratör och
  redovisare). Listan kommer hel och i namnordning. `gcse template list|show|add|rm`, med rader skrivna
  `KONTO:ANDEL`: `1930:-100% 2640:20% 5010:=`.
- **Klienten:** beräkningen ligger i `src/lib/vouchers/templates.ts`. Procent räknas i heltal (miljondelar),
  avrundas var för sig till valutans decimaler (en halv avrundas från noll, som servern gör), och restraden
  tar det som blir över, så verifikationen balanserar alltid. Antalet decimaler tas ur webbläsarens
  kännedom om valutan (`Intl.NumberFormat`).
  - I registreringen: fälten Mall och Belopp att fördela under snabbraden (visas när det finns mallar).
    Mallen läggs i tabellen först när den bes om (knappen eller Enter i beloppsfältet), aldrig bara av att
    den väljs. Utan belopp kommer kontona utan belopp, att fylla i. Fokus hamnar på spara-knappen.
  - På snabbraden: `[datum] [text …] /NAMN [BELOPP]`. Namnet är mallens, oavsett skiftläge, eller så mycket
    av början som skiljer den från de andra. En text före snedstrecket ersätter mallens.
  - Vyn Konteringsmallar (`/c/<företag>/templates`): lista med varje rads fördelning, och lägg till, ändra
    och ta bort för den som har `templates.write`. Dialogen (`template-dialog.svelte`) säger allt som är fel
    på en gång och ställer fokus i första felaktiga fältet; att välja "Resten" på en rad tar den från raden
    som hade den. "Spara som mall" i registreringen öppnar samma dialog med verifikationens konton och
    belopp, och sista raden som restrad.
- **Fynd på vägen:** XML-lagringen namnger sin säkerhetskopia efter sekunden, så en tredje sparning inom
  samma sekund misslyckas. Kommandolagret svalde det felet när ett företag stängdes; nu skrivs en varning i
  loggen. (Syns bara i tester: bokvärden sparar inte så tätt, och servern använder SQL.)

### 6.4 Tillägg i API:t under 5a

Bara tillägg inom v1; kontraktstestet utökas så att varje nytt anrop körs.

| Tillägg | Gren |
|---|---|
| Sessionsanropen (3.2) | A1 |
| `order=desc` på verifikationslistan (i dag bara stigande) | C |
| Konteringsmallarna | E |

Sökning på text, verifikationsnummer och belopp, och balans- och resultaträkning, hör till 5b.

## 7. 5b i korthet

Rapporter (saldobalans, huvudbok, och nya anrop för balans- och resultaträkning), låsning med planen visad
före, rättelse av bokförda verifikationer, behandlingshistoriken, räkenskapsår med bokslutsomföring, och
inställningar (företagets uppgifter, serier). Planeras i en egen omgång när 5a är byggt och granskat.

## 8. Test och byggmiljö

| Lager | Hur |
|---|---|
| Bokvärdens session och statiska filer | `test-gcse-http` (utan nätverk): engångsbruk, utgången kod, fel `Origin`, saknat CSRF-huvud, kaka över Unix-socket, två inloggningssätt i ett anrop, sökvägar, cache och säkerhetshuvuden. `test-gcse-server` mot processen, och `test-gcse-contract` kör de nya anropen |
| Klientens logik | Vitest: belopp, datum, snabbradens tolkning, `VoucherDraft`, datalagret, att språkkatalogerna är fullständiga |
| Hela klienten | Playwright mot en riktig `gcse-server` med en färsk bok per testfil (sådd genom API:t): inloggning, kontoplan, registrering utan mus. Axe-kontroll per vy, ett test som faller på brott mot innehållspolicyn, skärmbilder i båda teman och på båda språken |
| Licenser | Licenskontrollen (5.1) |

- **Byggmiljö:** imagen `gnucash-future-web` är byggimagen med Node och Playwrights Chromium; skriptet
  `util/se/web-env` kör kommandon i den. Beroendena installeras med exakta, låsta versioner och utan
  installationsskript (`npm ci --ignore-scripts`).
- **CI:** jobben `web` (lint, typkontroll, Vitest, bygge, licenskontroll) och `web-e2e` (bygger bokvärden, kör
  Playwright, sparar skärmbilderna) i `se-ci.yml`.
- **Granskning:** `util/se/web-preview` startar en bokvärd med webbroten på en fast port på
  utvecklingsserverns 127.0.0.1 och skriver ut adressen med engångskod. Den nås med
  `ssh -L PORT:127.0.0.1:PORT …` med samma portnummer i båda ändar, eftersom bokvärden bara svarar på sin
  egen adress.

## 9. Ordning

| Gren | Innehåll |
|---|---|
| A1 `feat/web-session` | Den här skissen; statiska filer och webbläsarsession i bokvärden; `gcse open`; tillägg i API-beskrivningen; tester |
| A2 `feat/web-foundation` | Webbimagen, stommen i `se/web/`, designsystemet med provsida, inloggningen, skalet, licenskontrollen, CI-jobben, `web-preview`. **Granskning av Isak** |
| B `feat/web-accounts` | Kontoplanen |
| C `feat/web-vouchers` | Registrering med tabell, verifikationslista, ändra och ta bort |
| D `feat/web-quick-line` | Snabbraden |
| E `feat/web-templates` | Konteringsmallarna genom alla lager |
| 5b | Egen planering |

## 10. Det som inte ingår, och risker

- Konton, lösenord, flera företag och inloggningssida med användarnamn: gatewayen, steg 6.
- Ändringsström, närvaro och konfliktvisning i klienten: steg 13. Paketering och eget fönster: steg 15.
- Underlag, moms och fakturor: steg 7, 8 och 11.
- **Verktygskedjan är ny** (SvelteKit 3, Vite 8, TypeScript 7, Tailwind 4) och oprövad här; den provas först
  i A2, och versionerna låses.
- **Säkerhetskod för hand** (session, CSRF, innehållspolicy): egen liten gren, negativa tester, ASAN.
- **Omfånget:** snabbraden och mallarna gör 5a större; mallarna går genom motor, kommandolager, API och
  klient.
- **Utseendet** går inte att bedöma i en skiss; därför granskningen efter A2.
