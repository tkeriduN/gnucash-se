<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd
-->

# se/web – the web client

The web client of GnuCash SE: static files (SvelteKit in SPA mode) that talk to the server through API v1
and nothing else. The server is the gateway, with several users and several companies, or a single book
host. Designs: [`docs/design/09-web-client.md`](../../docs/design/09-web-client.md),
[`10-reports-and-closing.md`](../../docs/design/10-reports-and-closing.md) and, for signing in and the
administration, [`11-gateway.md`](../../docs/design/11-gateway.md).

| Directory                      | Contents                                                                                                                      |
| ------------------------------ | ----------------------------------------------------------------------------------------------------------------------------- |
| `src/routes/`                  | the views: `/` (start), `/c/[company]/…` (one company), `/dev/components` (the sample page of the design system)              |
| `src/lib/api/`                 | the data layer; `schema.d.ts` is generated from `../api/openapi.yaml` (`npm run api`)                                         |
| `src/lib/money.ts`, `dates.ts` | amounts (integers in millionths, never floating point) and dates (`YYYY-MM-DD`)                                               |
| `src/lib/reports/`             | the period and selection of the reports, which are kept in the address of the page                                            |
| `src/lib/vouchers/`            | the voucher while it is being written (`draft.ts`), what it is written against (`books.ts`), the quick line and the templates |
| `src/lib/i18n/`                | the texts: `sv.ts` is the source, `en.ts` must have the same shape                                                            |
| `src/lib/components/ui/`       | components from shadcn-svelte (MIT, see `LICENSE` there), adapted here                                                        |
| `src/lib/components/app/`      | the client's own parts: the shell, the command palette, the sign-in page                                                      |
| `tests/e2e/`                   | Playwright against a real `gcse-server`                                                                                       |
| `scripts/`                     | `licenses.js` (the licence check), `web-settings.js` (run after the build)                                                    |

## Commands

The dependencies are installed on the host, which has network; the rest works just as well there as in
`util/se/web-env`.

```sh
npm ci                 # exactly what is in package-lock.json, without install scripts
npm run api            # regenerate the types after a change in ../api/openapi.yaml
npm run lint           # prettier and eslint
npm run check          # type checking
npm test               # unit tests (Vitest)
npm run build          # build to build/
npm run licenses       # rewrite THIRD-PARTY-NOTICES; with "-- --check": check only
```

The browser tests need `gcse-server` and Chromium and are therefore run in the web environment, from the
root of the repository:

```sh
util/se/web-env npm run test:e2e      # build the client first; the screenshots end up in se/web/screenshots/
util/se/web-preview start             # show the client on 127.0.0.1:8743 (see the script)
```

## Good to know

- **The server serves the client.** The gateway does (`web-root` in its settings), and users sign in with a
  name and a password. A book host on its own does too (`gcse-server serve --web-root se/web/build`), and
  signs the browser in with a one-time code (`gcse open`). No Node process runs in operation.
- **The content security policy** lets in only the server's own files. SvelteKit's start script is embedded
  in `index.html`; `scripts/web-settings.js` writes its checksum to `build/gcse-web.json`, which the book
  host reads. Scripts that are written into the page in any other way are not run, and the tests fail on
  every violation of the policy.
- **Theme and language** are chosen per browser (`localStorage`); `static/theme.js` sets them before the
  first paint. The theme follows the system if nothing is chosen, through `<meta name="color-scheme">` and
  `light-dark()` in `src/routes/layout.css`; no class is set by script.
- **New components** are fetched with `npx shadcn-svelte@VERSION add NAME`. Give the files SPDX headers like
  the others, move texts that are in English in the component into `src/lib/i18n/`, and run the licence
  check.
- **Every dependency is free software.** `npm run licenses -- --check` goes through the whole locked tree and
  is run in CI. A package without licence information is checked by hand and entered in
  `scripts/licenses.js`.
