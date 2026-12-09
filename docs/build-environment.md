# Byggmiljö

GnuCash SE byggs på grenen `future` (blivande GnuCash 6.0). `future` kräver nyare bibliotek än de flesta
distributioner har i dag, så bygget körs i en podman-container med Ubuntu 26.04, samma distribution som
upstreams CI för `future`.

Sedan 2026-11-27 byggs bara motorn, bindningarna och forkens egen kod. GnuCash GTK-program (`gnucash/`) ligger
kvar i trädet men byggs inte: `se/cmake/SeDefaults.cmake` ger `WITH_GNUCASH` standardvärdet OFF.

## Containern

Filer i `util/se/`:

| Fil | Innehåll |
|---|---|
| `containers/future-ubuntu2604/Containerfile` | image med samma paket som upstreams CI-jobb "Ubuntu-26.04 CI Tests" |
| `future-env` | kör ett kommando i containern med repots rot monterad på samma sökväg som på värden |
| `pg-env` | körs inne i containern: startar en tillfällig PostgreSQL-server och kör sedan kommandot |
| `bench-all` | körs inne i containern: mäter motorn med en genererad bok mot XML, SQLite och PostgreSQL |

`future-env` kör utan nätverk, med 4 processorer och `nice -n 19`. Arbetskatalogen är `.build/future`
(annan katalog under `.build/` med `FUTURE_BUILD`). Rotlös podman: root i containern motsvarar den egna
användaren, så byggfilerna ägs av den. Miljövariabler (`GNUCASH_SRC`, `FUTURE_IMAGE`, `FUTURE_BUILD`,
`FUTURE_NET`, `FUTURE_CPUS`, `TZ`) beskrivs i skriptets huvud.

Versioner i imagen (2026-11-24) mot kraven i `README.dependencies` på `future`:

| | Imagen | Krav |
|---|---|---|
| cmake | 4.2.3 | 4.0 |
| glib | 2.88.0 | 2.88.0 |
| gtk3 | 3.24.52 | 3.24.52 |
| boost | 1.90 | 1.90 |
| ICU | 78.2 | 78.0 |
| swig | 4.4.0 | 4.4.0 |
| python | 3.14.4 | 3.14 |
| guile | 3.0.11 | 3.0 |
| gcc | 15.2.0 | C++23 |

Flera ligger exakt på minimikravet. Höjer upstream kraven behöver imagen byggas om, eller byta bas.
Imagen innehåller fortfarande GTK och WebKit, eftersom den också används för det fullständiga bygget nedan.
Utöver upstreams paket har den PostgreSQL 18, `libdbd-pgsql` och valgrind (eget lager i Containerfile,
tillagt 2026-11-27), svenska språkfiler, PyYAML och jsonschema (2026-12-02) samt libsodium, SQLite och
libpq med huvudfiler för gatewayen (2026-12-09; webbimagen byggs om efter den). Bygg om imagen med kommandot nedan när Containerfile ändras.

## Kommandon

Byggkatalogen `.build/` står i `.git/info/exclude`.

```sh
podman build -t localhost/gnucash-future:ubuntu26.04 util/se/containers/future-ubuntu2604   # en gång
mkdir -p .build/future && cd .build/future
../../util/se/future-env cmake -G Ninja -DWITH_PYTHON=ON \
    -DCMAKE_INSTALL_PREFIX="$PWD/../inst-future" ../..                    # första gången
../../util/se/future-env ninja -j4
../../util/se/future-env sh -c 'CTEST_PARALLEL_LEVEL=4 ninja -j4 check'
../../util/se/future-env ctest -R <namn> --output-on-failure
../../util/se/future-env                                                   # interaktivt skal
```

Utvecklingsservern delas med produktionssiter: högst 4 jobb och ett bygge i taget.

### PostgreSQL och mätning

`pg-env` ger kommandot en tom PostgreSQL-server som försvinner med containern, och sätter `GCSE_PG_URL` och
`TEST_PGSQL_URL`. Med den senare kör upstreams `test-backend-dbi` också sina sex PostgreSQL-fall.

```sh
cd .build/future
../../util/se/future-env ../../util/se/pg-env \
    ctest -R "test-backend-dbi|test-gnc-se|test-gcse-" --output-on-failure
```

Samma sak körs i CI-jobbet "GnuCash SE with PostgreSQL" (`se-ci.yml`). Genom `pg-env` kör `test-gcse-core`
också sina PostgreSQL-fall, och `test-gcse-contract` utför hela API:t en gång till med boken i PostgreSQL.

### Bokvärden och `gcse`

Programmen hamnar i `bin/gcse-server` och `bin/gcse` (bara på Linux, `WITH_SE_SERVER`). Fyra tester hör till
dem ([design 08](design/08-book-host-and-api.md), avsnitt 9):

```sh
../../util/se/future-env ctest -R "test-gcse-(http|server|contract|cli)" --output-on-failure
../../util/se/future-env sh -c 'mkdir -p /tmp/no-locales &&
    LOCPATH=/tmp/no-locales ctest -R test-gcse- --output-on-failure'      # som en maskin utan svenska
```

Den andra raden är den som motsvarar upstreams arbetsflöden, som saknar svenska språkfiler: med en tom
`LOCPATH` hittar varken testerna eller de processer de startar någon annan locale än `C.UTF-8`.
`GCSE_TEST_LANGUAGE=en` räcker inte som kontroll: den väljer engelska i testerna, men en `gcse-server` som
ett test startar utan `--language` hittar ändå svenskan i byggimagen. (2026-12-03 var fyra jobb röda av just
det.) Kör raden före varje push.

- `test-gcse-http` är gtest utan nätverk. De tre andra är Python och startar `gcse-server` som process på
  127.0.0.1 (containern har inget nätverk utåt, men loopback finns). `test-gcse-server` och `test-gcse-cli`
  klarar sig med Pythons standardbibliotek; `test-gcse-contract` hoppas över utan PyYAML och jsonschema, om
  inte `GCSE_REQUIRE_CONTRACT` är satt.
- `test-gcse-common` (gtest) provar det som bokvärden och gatewayen delar (`se/common`) genom att anropa
  det. Transporten provas där den används, mot en server över dess socketar.
- **Gatewayen** (`bin/gcse-gateway`, [design 11](design/11-gateway.md)) byggs bara där libsodium, SQLite och
  libpq finns; `-DGCSE_REQUIRE_GATEWAY=ON` gör ett saknat bibliotek till ett fel (så konfigurerar `se-ci.yml`).
  Den lokala byggkatalogen behöver konfigureras om en gång efter att imagen har fått biblioteken
  (`../../util/se/future-env cmake -DGCSE_REQUIRE_GATEWAY=ON .`). Dess tester heter `test-gcse-gateway-*`;
  `test-gcse-gateway-links` läser det byggda programmet och faller om något av motorn är länkat i det,
  `test-gcse-gateway-store` (gtest) provar kontrolldatabasen, `test-gcse-gateway-commands` (Python)
  programmets kommandon, `test-gcse-gateway-proxy` (Python) gatewayen som anropare möter den,
  `test-gcse-gateway-sessions` (Python) inloggning, kaka, utloggning och det som håller andra webbplatser
  och lösenordsgissare ute, `test-gcse-gateway-admin` (Python) kontot, användarna, medlemmarna, nya företag
  och loggen, `test-gcse-gateway-contract` (Python, PyYAML och jsonschema) alla anrop genom gatewayen mot
  `openapi.yaml`, och
  `test-gcse-gateway-supervisor` (Python) start, omstart och stopp av bokvärdar,
  mot låtsasprogrammet `se/gateway/test/fake-book-host.py` och mot `gcse-server` (och mot PostgreSQL när
  det körs genom `pg-env`). Gatewayen vägrar köra som root; testerna sätter `GCSE_GATEWAY_ALLOW_ROOT=yes` när de
  själva körs som root, vilket de gör i byggcontainern.
- Testhjälpen `se/server/test/bookhost.py` startar och stoppar bokvärden. Ett skalskript som startar en
  bokvärd i bakgrunden i containern måste själv stoppa den (`kill $!`; `kill %1` fungerar inte i `sh`), annars
  blir containern stående.
- Provkörning för hand står i [`se/README.md`](../se/README.md).

**Mät i ett optimerat bygge.** Standardbygget i `.build/future` har ingen byggtyp och därmed ingen
kompilatoroptimering; det är bra för felsökning men flera gånger långsammare i allt som är beräkning.
Mätningarna görs i ett eget bygge bredvid:

```sh
mkdir -p .build/release
FUTURE_BUILD=release util/se/future-env cmake -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo ../..
FUTURE_BUILD=release util/se/future-env ninja -j4
FUTURE_BUILD=release util/se/future-env ../../util/se/pg-env ../../util/se/bench-all medium   # ca 2 min
FUTURE_BUILD=release util/se/future-env ../../util/se/pg-env ../../util/se/bench-all full     # ca 10 min
```

Storlekarna är `small` (2 000 verifikationer), `medium` (10 000) och `full` (50 000), alla med 1 300 konton.
`bench-all` skriver ut byggtypen först.

Imagen har också valgrind. Profilera en del av en körning med t.ex.
`valgrind --tool=callgrind --toggle-collect='gnc_se_lock_through*' bin/gcse-bench measure <URI>` och läs
resultatet med `callgrind_annotate --inclusive=yes`. SQL-satserna en körning skickar syns med
`PG_OPTIONS="-c log_statement=all -c log_duration=on"` till `pg-env`; loggens sökväg finns i `$PG_ENV_LOG`.

Mätprogrammet är `bin/gcse-bench` (`se/tools/gcse-bench.cpp`); resultat och tolkning står i
[`design/05-server-architecture.md`](design/05-server-architecture.md). Mätningen är inget bygge, men den belastar
en kärna och disken i många minuter: kör den inte samtidigt som ett bygge.

### Webbklienten

Webbklienten ligger i `se/web/` ([design 09](design/09-web-client.md)); dess egna kommandon står i
[`se/web/README.md`](../se/web/README.md).

- **Värden** har Node 24 och nätverk: `(cd se/web && npm ci)` installerar beroendena, och lint, typkontroll,
  enhetstester och bygge kan köras där.
- **Webbimagen** `localhost/gnucash-future-web:ubuntu26.04` är byggimagen med Node 24 och Playwrights
  Chromium. Den byggs en gång, efter byggimagen:
  `podman build -t localhost/gnucash-future-web:ubuntu26.04 util/se/containers/future-web`.
- **`util/se/web-env KOMMANDO`** kör i webbimagen med `se/web` som arbetskatalog och `GCSE_SERVER_BIN`,
  `GCSE_CLI_BIN` och `GCSE_GATEWAY_BIN` satta till programmen i byggkatalogen. Testerna i webbläsare körs
  där; de flesta mot en ensam bokvärd (`tests/e2e/bookhost.ts`), inloggningen mot en riktig gateway
  (`tests/e2e/gateway.ts`, som utan `GCSE_GATEWAY_BIN` letar efter `gcse-gateway` bredvid `gcse-server`):

```sh
(cd se/web && npm ci && npm run build)
util/se/web-env npm run test:e2e          # ca 60 tester, två minuter; skärmbilder i se/web/screenshots/
```

- **`util/se/web-preview start`** visar klienten på serverns 127.0.0.1:8743 genom gatewayen, med två
  användare (`anna`, administratör, och `bodil`) och två företag som ligger kvar i `.build/gw-preview/`.
  Första gången skrivs en länk ut för var och en av användarna, och `util/se/web-preview links` ger nya
  länkar när som helst; den som öppnar länken väljer lösenordet. `stop` stoppar. Finns den ensamma
  bokvärdens provföretag (`.build/web-preview/`) tas en kopia av det in som första företag.
  `util/se/web-preview book-host` visar i stället en ensam bokvärd som förut, och `url` skriver ut dess
  adress med engångskod. Från en annan dator: `ssh -L 8743:127.0.0.1:8743 …` med samma portnummer i båda
  ändar. Katalognamnet är kort med avsikt: sökvägen till bokvärdarnas socketar får högst hundra tecken.
  Byggkatalogen har en ärvd åtkomstlista som går före `umask`, så skriptet sätter rättigheterna på
  gatewayens inställningsfil uttryckligen.
- Miljövariabeln `GCSE_SERVER` är upptagen (där läser `gcse` serverns adress); använd den inte till annat.
- Versionerna av Node och Playwright står på två ställen som ska bytas samtidigt: imagens `Containerfile`
  och `se/web/package.json`.

### Mätningen för K1

Hela mätningen genom gatewayen (design 05 avsnitt 7.1) körs i ett optimerat bygge, ungefär 35 minuter, och
ska inte köras samtidigt som ett bygge eller webbläsartesterna:

```sh
cd .build/release
FUTURE_BUILD=release ../../util/se/future-env ../../util/se/pg-env \
    ../../util/se/k1-measure --density 5,10,20 > k1-measure.log
# därefter webbklientens start, mot boken som mätningen lämnade:
cd ../..
FUTURE_BUILD=release GCSE_K1_BOOK=$PWD/.build/release/k1/book-full.gnucash \
    util/se/web-env npx playwright test -c playwright.k1.config.ts --trace off
```

`k1-measure --sizes small --seconds 10` är en provkörning på en minut. Resultaten läggs i
`.build/release/k1/` som JSON; `se/tools/gcse-load.py` går också att köra för sig mot en gateway som är igång.

### Hela GnuCash med GTK (bara vid synk)

På en synkgren (`chore/sync-upstream-…`) byggs och testas dessutom hela GnuCash, som kontroll av att det som
togs in från upstream fortfarande bygger. CI gör det i jobbet "Full GnuCash build" (`se-ci.yml`). Lokalt, i en
egen byggkatalog:

```sh
mkdir -p .build/gtk
FUTURE_BUILD=gtk util/se/future-env cmake -G Ninja -DWITH_GNUCASH=ON -DWITH_PYTHON=ON ../..
FUTURE_BUILD=gtk util/se/future-env ninja -j4
FUTURE_BUILD=gtk util/se/future-env sh -c 'CTEST_PARALLEL_LEVEL=4 ninja -j4 check'
```

## Baslinje

### Utan GTK (gäller nu)

`chore/drop-gtk-build` ovanpå `future` `50fe4e5fa7` (upstream `515c96a83d`, 2026-11-25). Uppmätt 2026-11-27 på
utvecklingsservern, bygge från tom katalog:

| Steg | Resultat | Tid |
|---|---|---|
| `cmake` | ok, `WITH_GNUCASH=OFF` utan flagga | ca 8 s |
| `ninja -j4` | 492 steg, ok | 2 min 59 s |
| `ninja -j4 check` (tidszon America/Los_Angeles, som upstreams CI) | **91 av 91 gröna** | 2 min 25 s, varav testerna 6,0 s |

- De 91 testerna: motorn 38, Guile-bindningarna 16, XML-backenden 13, core-utils 6, app-utils 6, gnc-module 5,
  SQL-backenden 2, Python-bindningarna 2, DBI 1, tax 1 och `test-gnc-se` 1.
- I testerna: 373 gtest-testfall, 135 Scheme-kontroller (`[pass]`) och 281 GLib-testfall (`ok`).
- Kompilatorvarningar: en "non-literal format string" från Guile-kompileringen och länkvarningen om `mktemp`
  (`gnc-xml-backend.cpp`). Inga fel; C/C++ byggs med `-Werror`.
- De 50 tester som försvann med GTK-programmet: rapporterna 31, import-export 13, GTK-lagret 6. Rapporttesterna
  körde hela motorn och fångade därför en del som motorns egna tester inte gör; det fullständiga bygget på
  synkgrenarna (ovan) kör dem fortfarande.
- Bygget utan GTK är grönt i CI på macOS och Windows (grenen `chore/drop-gtk-build`, 2026-11-27).
- Med forkens egna tester (bara på Linux): `test-gcse-bench` (steg 1), `test-gcse-core` (steg 3) och från
  steg 4 `test-gcse-openapi`, `test-gcse-http`, `test-gcse-server`, `test-gcse-contract` och `test-gcse-cli`:
  **98 av 98** (uppmätt 2026-12-06 på `feat/voucher-search`; testerna tar ca 55 s, varav `test-gcse-server` är
  det längsta). `test-gnc-se` har 77 testfall, `test-gcse-core` 44 (66 när det körs genom `pg-env`, då också mot
  PostgreSQL), `test-gcse-http` 31, `test-gcse-server` 34 och `test-gcse-cli` 9 (från `feat/chart-templates`, steg 5b).
  Från steg 6 tillkommer `test-gcse-common` (9 testfall) och, där gatewayen byggs, `test-gcse-gateway-links`:
  **100 av 100**; `test-gcse-server` har då 37 testfall.
- `test-gcse-core` och servertesterna körs som en bokvärd, på svenska och svensk tid. Saknar systemet svenska
  språkfiler körs de på engelska, om inte `GCSE_REQUIRE_SV` är satt. `GCSE_TEST_LANGUAGE=en` kör dem på
  engelska även där svenska finns. Kör också testerna med en tom `LOCPATH` före en push (se "Bokvärden och
  `gcse`" ovan), eftersom upstreams arbetsflöden saknar svenska språkfiler. `test-gcse-openapi` och `test-gcse-contract` hoppas över utan PyYAML och jsonschema, om
  inte `GCSE_REQUIRE_CONTRACT` är satt. Byggimagen har båda.

### Med GTK (till och med 2026-11-27)

`future` på `515c96a83d` (orörd upstream) plus forkens `docs/` och `util/se/`: `ninja -j4` 1121 steg på
5 min 23 s, `ninja -j4 check` 140 av 140 gröna på 3 min 22 s. Med forkens kod 141 av 141 (`50fe4e5fa7`).

## Att känna till

- Raderna `not ok … FATAL-WARNING` och `FATAL-CRITICAL` i `Testing/Temporary/LastTest.log` (36 st, i
  `test-engine` och `test-qof`) är förväntade: testerna startar delprocesser som ska avbrytas, och
  huvudprocessen rapporterar sedan `ok`.
- Det fullständiga bygget med GTK kör AqBanking-testerna, som lämnar en transaktionslogg i **källträdet**
  (`gnucash/import-export/aqb/test/file-book-hbcislot.gnucash.<tid>.log`). Ta bort den efter testkörningen;
  committa den inte. Bygget utan GTK lämnar inget i källträdet utom `po/POTFILES.in`, som cmake skriver om.
- **En ändrad `po/sv.po` går inte att bygga om över den gamla språkfilen.** Filerna i `.build/` ärver en
  åtkomstlista från värden, och `msgfmt` försöker kopiera den till den nya filen, vilket nekas i containern
  ("Operation not permitted"). Ta bort den gamla först:
  `rm .build/future/share/locale/sv/LC_MESSAGES/gnucash.mo`, och bygg sedan.
- `test-backend-dbi` med PostgreSQL (genom `pg-env`) lämnar på samma sätt
  `libgnucash/backend/dbi/test/test-dbi.xml.<tid>.log` i källträdet. Ta bort dem.
- Testerna skapar tomma kataloger under `~/.local/share/gnucash/` och `~/.config/gnucash/`.
- `ninja distcheck` går inte utan GTK-programmet (`common/cmake_modules/MakeDist.cmake`), och är därför utbytt
  mot `ninja check` i CI. Källtarboll görs inte från forken i dag.
- ASAN-bygge körs i CI, inte lokalt.
