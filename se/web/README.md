<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd
-->

# se/web – webbklienten

Webbklienten för GnuCash SE: statiska filer (SvelteKit i SPA-läge) som talar med en bokvärd genom API v1 och
ingenting annat. Design: [`docs/design/09-web-client.md`](../../docs/design/09-web-client.md).

| Katalog                        | Innehåll                                                                                               |
| ------------------------------ | ------------------------------------------------------------------------------------------------------ |
| `src/routes/`                  | vyerna: `/` (start), `/c/[company]/…` (ett företag), `/dev/components` (provsidan för designsystemet)  |
| `src/lib/api/`                 | datalagret; `schema.d.ts` genereras ur `../api/openapi.yaml` (`npm run api`)                           |
| `src/lib/money.ts`, `dates.ts` | belopp (heltal i miljondelar, aldrig flyttal) och datum (`ÅÅÅÅ-MM-DD`)                                 |
| `src/lib/reports/`             | rapporternas period och urval, som ligger i sidans adress                                              |
| `src/lib/vouchers/`            | verifikationen medan den skrivs (`draft.ts`), det den skrivs mot (`books.ts`), snabbraden och mallarna |
| `src/lib/i18n/`                | texterna: `sv.ts` är källan, `en.ts` måste ha samma form                                               |
| `src/lib/components/ui/`       | komponenter ur shadcn-svelte (MIT, se `LICENSE` där), anpassade här                                    |
| `src/lib/components/app/`      | klientens egna delar: skalet, kommandopaletten, inloggningssidan                                       |
| `tests/e2e/`                   | Playwright mot en riktig `gcse-server`                                                                 |
| `scripts/`                     | `licenses.js` (licenskontrollen), `web-settings.js` (körs efter bygget)                                |

## Kommandon

Beroendena installeras på värden, som har nätverk; resten går lika bra där som i `util/se/web-env`.

```sh
npm ci                 # exakt det som står i package-lock.json, utan installationsskript
npm run api            # generera om typerna efter en ändring i ../api/openapi.yaml
npm run lint           # prettier och eslint
npm run check          # typkontroll
npm test               # enhetstester (Vitest)
npm run build          # bygg till build/
npm run licenses       # skriv om THIRD-PARTY-NOTICES; med "-- --check": kontrollera bara
```

Testerna i webbläsare behöver `gcse-server` och Chromium och körs därför i webbmiljön, från repots rot:

```sh
util/se/web-env npm run test:e2e      # bygg klienten först; skärmbilderna hamnar i se/web/screenshots/
util/se/web-preview start             # visa klienten på 127.0.0.1:8743 (se skriptet)
```

## Att känna till

- **Bokvärden serverar klienten** (`gcse-server serve --web-root se/web/build`) och loggar in webbläsaren med
  en engångskod (`gcse open`). Ingen Node-process körs i drift.
- **Innehållspolicyn** släpper bara in serverns egna filer. SvelteKits startskript ligger inbäddat i
  `index.html`; `scripts/web-settings.js` skriver dess kontrollsumma till `build/gcse-web.json`, som bokvärden
  läser. Skript som skrivs in i sidan på annat sätt körs inte, och testerna faller på varje brott mot policyn.
- **Tema och språk** väljs per webbläsare (`localStorage`); `static/theme.js` sätter dem före första
  målningen. Temat följer systemet om inget är valt, genom `<meta name="color-scheme">` och `light-dark()` i
  `src/routes/layout.css`; ingen klass sätts av skript.
- **Nya komponenter** hämtas med `npx shadcn-svelte@VERSION add NAMN`. Ge filerna SPDX-huvud som de andra,
  för in texter som står på engelska i komponenten i `src/lib/i18n/`, och kör licenskontrollen.
- **Varje beroende är fri programvara.** `npm run licenses -- --check` går igenom hela det låsta trädet och
  körs i CI. Ett paket utan licensuppgift kontrolleras för hand och förs in i `scripts/licenses.js`.
