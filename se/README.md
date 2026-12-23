<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd
-->

# se/ – server, API and web client

Everything that GnuCash SE puts on top of the accounting engine is here. The directory exists only in the
fork.

| Directory | Contents | Status |
|---|---|---|
| `cmake/` | the fork's default values for the build (`SeDefaults.cmake`) | exists |
| `core/` | the command layer `gcse-core`: a company's books as commands and queries, the only thing that calls the engine ([design 07](../docs/design/07-command-layer.md)) | exists |
| `common/` | what the programs share and that does not know the engine: Boost.JSON compiled in one file, and `gcse-common` with the HTTP transport, request and response, the roles, secrets, the log and the web client's files | exists |
| `server/` | the book host `gcse-server`: a company's books over HTTP ([design 08](../docs/design/08-book-host-and-api.md)). | exists |
| `gateway/` | the gateway `gcse-gateway`: accounts, sign-in, several companies and starting of book hosts ([design 11](../docs/design/11-gateway.md)); links nothing of the engine and is built where libsodium, SQLite and libpq are present | exists |
| `cli/` | the command-line client `gcse`, which talks to a book host through the API | exists |
| `web/` | the web client (SvelteKit), see [design 09](../docs/design/09-web-client.md) and [`web/README.md`](web/README.md) | exists |
| `api/` | `openapi.yaml`, the source of the API, and the check of it ([design 08](../docs/design/08-book-host-and-api.md)) | exists |
| `test/` | tests for the whole chain | planned |
| `tools/` | development tools: `gcse-bench` generates a book and measures the engine with it | exists |

The plan is in [`../docs/roadmap.md`](../docs/roadmap.md).

## Trying it out

From the build directory, in the build environment (`docs/build-environment.md`):

```sh
export GNC_UNINSTALLED=YES GNC_BUILDDIR=$PWD        # the engine's storage modules are found in the build tree
export GCSE_STORAGE_URI=sqlite3:///tmp/try/book.gnucash
bin/gcse-server create --name "Provbolaget AB" --chart bas-2026-ab-k2     # chart of accounts from a template
bin/gcse-server serve --listen 127.0.0.1:8080 --connection-file /tmp/try/connection.json &

export GCSE_CONNECTION_FILE=/tmp/try/connection.json
bin/gcse account show 1930                                                   # from BAS 2026
bin/gcse voucher add --date 2026-01-15 --text "Hyra januari" 5010:12000 1930:-12000
bin/gcse template add Hyra --text Lokalhyra 5010:100% 1930:=        # a voucher template
bin/gcse lock run 2026-01-31
bin/gcse report trial-balance 2026-01-01 2026-12-31
```

With `--web-root DIRECTORY` the book host also serves the web client from that directory, and
`bin/gcse open` gives an address with a one-time code that signs a browser in
([design 09](../docs/design/09-web-client.md)).
`util/se/web-preview book-host` does both for review.

Several users and several companies go through the gateway, which starts a book host for each company:
[`../docs/operations.md`](../docs/operations.md) says how it is set up on a server, and
`util/se/web-preview start` shows the web client through it, with two users and two companies.

`gcse --help` and `gcse-server --help` show the rest. The book host listens only on the local machine;
whoever calls presents the token that is in the connection file.

## Licence

Everything in this directory is free software under the **GNU Affero General Public License, version 3 or
later** (`AGPL-3.0-or-later`). The licence text is in
[`LICENSES/AGPL-3.0-or-later.txt`](LICENSES/AGPL-3.0-or-later.txt).
Exception: the components that are copied in from shadcn-svelte (`web/src/lib/components/ui/`) keep MIT.
The licence texts for what the web client is built from are also in `LICENSES/`, and so is that of the names of
the countries (`data/pdf/countries.json`, from the Unicode CLDR). Source code of others that is copied in is in
[`third-party/`](third-party/README.md).
Every file carries an SPDX header:

```
SPDX-License-Identifier: AGPL-3.0-or-later
```

The rest of the tree, that is GnuCash and the SE module in `libgnucash/se`, keeps GnuCash's licence (GPL
version 2 or later, see `LICENSE` in the root of the repository). GPL version 3 allows such a program to be
combined with code under AGPL version 3. A program that links both the engine and the code here is therefore
distributed under AGPL version 3 or later. Whoever lets others use a modified version over a network must
offer them the source code (section 13 of the licence).

Dependencies may only have licences that are compatible with this, and must be free software.
