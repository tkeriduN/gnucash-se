<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd
-->

# se/ – server, API och webbklient

Här ligger allt som GnuCash SE lägger ovanpå bokföringsmotorn. Katalogen finns bara i forken.

| Katalog | Innehåll | Status |
|---|---|---|
| `cmake/` | forkens standardvärden för bygget (`SeDefaults.cmake`) | finns |
| `core/` | kommandolagret `gcse-core`: ett företags bokföring som kommandon och frågor, det enda som anropar motorn ([design 07](../docs/design/07-command-layer.md)) | finns |
| `common/` | det som programmen delar och som inte känner motorn: Boost.JSON kompilerad i en fil, och `gcse-common` med HTTP-transporten, begäran och svar, rollerna, hemligheter, loggen och webbklientens filer | finns |
| `server/` | bokvärden `gcse-server`: ett företags bokföring över HTTP ([design 08](../docs/design/08-book-host-and-api.md)). | bokvärden finns |
| `gateway/` | gatewayen `gcse-gateway`: konton, inloggning, flera företag och start av bokvärdar ([design 11](../docs/design/11-gateway.md)); länkar ingenting av motorn och byggs där libsodium, SQLite och libpq finns | påbörjad (steg 6) |
| `cli/` | kommandoradsklienten `gcse`, som talar med en bokvärd genom API:t | finns |
| `web/` | webbklienten (SvelteKit), se [design 09](../docs/design/09-web-client.md) och [`web/README.md`](web/README.md) | stomme, designsystem och inloggning finns; vyerna byggs |
| `api/` | `openapi.yaml`, källan för API:t, och kontrollen av den ([design 08](../docs/design/08-book-host-and-api.md)) | finns |
| `test/` | tester för hela kedjan | planerat |
| `tools/` | utvecklingsverktyg: `gcse-bench` genererar en bok och mäter motorn med den | finns |

Planen står i [`../docs/roadmap.md`](../docs/roadmap.md).

## Prova

Från byggkatalogen, i byggmiljön (`docs/build-environment.md`):

```sh
export GNC_UNINSTALLED=YES GNC_BUILDDIR=$PWD            # motorns lagringsmoduler hittas i byggträdet
export GCSE_STORAGE_URI=sqlite3:///tmp/prov/bok.gnucash
bin/gcse-server create --name "Provbolaget AB" --chart bas-2026-ab-k2     # kontoplan ur en mall
bin/gcse-server serve --listen 127.0.0.1:8080 --connection-file /tmp/prov/anslutning.json &

export GCSE_CONNECTION_FILE=/tmp/prov/anslutning.json
bin/gcse account show 1930                                                   # ur BAS 2026
bin/gcse voucher add --date 2026-01-15 --text "Hyra januari" 5010:12000 1930:-12000
bin/gcse template add Hyra --text Lokalhyra 5010:100% 1930:=        # en konteringsmall
bin/gcse lock run 2026-01-31
bin/gcse report trial-balance 2026-01-01 2026-12-31
```

Med `--web-root KATALOG` serverar bokvärden också webbklienten ur den katalogen, och `bin/gcse open` ger en
adress med engångskod som loggar in en webbläsare ([design 09](../docs/design/09-web-client.md)).
`util/se/web-preview start` gör båda delarna för granskning.

`gcse --help` och `gcse-server --help` visar resten. Bokvärden lyssnar bara på den egna maskinen; den som
anropar visar den token som står i anslutningsfilen.

## Licens

Allt i den här katalogen är fri programvara under **GNU Affero General Public License, version 3 eller
senare** (`AGPL-3.0-or-later`). Licenstexten finns i [`LICENSES/AGPL-3.0-or-later.txt`](LICENSES/AGPL-3.0-or-later.txt).
Undantag: komponenterna som är inkopierade ur shadcn-svelte (`web/src/lib/components/ui/`) behåller MIT.
Licenstexterna för det webbklienten byggs av ligger också i `LICENSES/`.
Varje fil bär ett SPDX-huvud:

```
SPDX-License-Identifier: AGPL-3.0-or-later
```

Resten av trädet, alltså GnuCash och SE-modulen i `libgnucash/se`, har kvar GnuCash licens (GPL version 2 eller
senare, se `LICENSE` i repots rot). GPL version 3 tillåter att ett sådant program kombineras med kod under AGPL
version 3. Ett program som länkar både motorn och koden här distribueras därför under AGPL version 3 eller
senare. Den som låter andra använda en ändrad version över nätverk ska erbjuda dem källkoden (avsnitt 13 i
licensen).

Beroenden får bara ha licenser som går ihop med detta, och ska vara fri programvara.
