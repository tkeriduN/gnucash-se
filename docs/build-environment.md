# Build environment

GnuCash SE is built on the branch `future` (the coming GnuCash 6.0). `future` requires newer libraries than
most distributions have today, so the build runs in a podman container with Ubuntu 26.04, the same
distribution as upstream's CI for `future`.

Since 2026-11-27 only the engine, the bindings and the project's own code are built. GnuCash's GTK program
(`gnucash/`) is still in the tree but is not built: `se/cmake/SeDefaults.cmake` gives `WITH_GNUCASH` the
default value OFF.

## The container

Files in `util/se/`:

| File | Contents |
|---|---|
| `containers/future-ubuntu2604/Containerfile` | image with the same packages as upstream's CI job "Ubuntu-26.04 CI Tests" |
| `future-env` | runs a command in the container with the root of the repository mounted at the same path as on the host |
| `pg-env` | is run inside the container: starts a temporary PostgreSQL server and then runs the command |
| `bench-all` | is run inside the container: measures the engine with a generated book against XML, SQLite and PostgreSQL |

`future-env` runs without network, with 4 processors and `nice -n 19`. The working directory is
`.build/future` (another directory under `.build/` with `FUTURE_BUILD`). Rootless podman: root in the
container corresponds to your own user, so the build files are owned by it. The environment variables
(`GNUCASH_SRC`, `FUTURE_IMAGE`, `FUTURE_BUILD`, `FUTURE_NET`, `FUTURE_CPUS`, `TZ`) are described in the head
of the script.

Versions in the image (2026-11-24) against the requirements in `README.dependencies` on `future`:

| | The image | Requirement |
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

Several are exactly at the minimum requirement. If upstream raises the requirements, the image has to be
rebuilt, or change its base.
The image still contains GTK and WebKit, since it is also used for the full build below.
Besides upstream's packages it has PostgreSQL 18, `libdbd-pgsql` and valgrind (a layer of its own in the
Containerfile, added 2026-11-27), Swedish language files, PyYAML and jsonschema (2026-12-02), and libsodium,
SQLite and libpq with header files for the gateway (2026-12-09; the web image is rebuilt after it), and for
PDF and e-mail (2026-12-18) libcurl with header files, pdftotext (poppler-utils), openssl and Typst. Typst is
not a package of the distribution: `util/se/get-typst` fetches the program that the Typst project publishes,
in the version pinned in that script, and holds it against its checksum. The same script installs it in the CI
and on a server ([operations](operations.md)). Rebuild the image with the command below when the Containerfile
is changed, and the web image after it.

## Commands

The build directory `.build/` is listed in `.git/info/exclude`.

```sh
podman build -t localhost/gnucash-future:ubuntu26.04 \
    -f util/se/containers/future-ubuntu2604/Containerfile util/se                   # once
mkdir -p .build/future && cd .build/future
../../util/se/future-env cmake -G Ninja -DWITH_PYTHON=ON \
    -DCMAKE_INSTALL_PREFIX="$PWD/../inst-future" ../..                    # the first time
../../util/se/future-env ninja -j4
../../util/se/future-env sh -c 'CTEST_PARALLEL_LEVEL=4 ninja -j4 check'
../../util/se/future-env ctest -R <name> --output-on-failure
../../util/se/future-env                                                   # interactive shell
```

The development server is shared with production sites: at most 4 jobs and one build at a time.

### PostgreSQL and measurement

`pg-env` gives the command an empty PostgreSQL server that disappears with the container, and sets
`GCSE_PG_URL` and `TEST_PGSQL_URL`. With the latter, upstream's `test-backend-dbi` also runs its six
PostgreSQL cases.

```sh
cd .build/future
../../util/se/future-env ../../util/se/pg-env \
    ctest -R "test-backend-dbi|test-gnc-se|test-gcse-" --output-on-failure
```

The same thing is run in the CI job "GnuCash SE with PostgreSQL" (`se-ci.yml`). Through `pg-env`,
`test-gcse-core` also runs its PostgreSQL cases, and `test-gcse-contract` runs through the whole API once
more with the book in PostgreSQL.

### The book host and `gcse`

The programs end up in `bin/gcse-server` and `bin/gcse` (only on Linux, `WITH_SE_SERVER`). These tests
belong to them ([design 08](design/08-book-host-and-api.md), section 9):

```sh
../../util/se/future-env ctest -R "test-gcse-(http|server|contract|cli)" --output-on-failure
../../util/se/future-env sh -c 'mkdir -p /tmp/no-locales &&
    LOCPATH=/tmp/no-locales ctest -R test-gcse- --output-on-failure'      # like a machine without Swedish
```

The second line is the one that corresponds to upstream's workflows, which lack Swedish language files: with
an empty `LOCPATH` neither the tests nor the processes they start find any other locale than `C.UTF-8`.
`GCSE_TEST_LANGUAGE=en` is not enough as a check: it selects English in the tests, but a `gcse-server` that
a test starts without `--language` still finds the Swedish in the build image. (On 2026-12-03 four jobs were
red because of exactly that.) Run the line before every push.

- `test-gcse-http` is gtest without network. The other three are Python and start `gcse-server` as a process
  on 127.0.0.1 (the container has no outward network, but loopback exists). `test-gcse-server` and
  `test-gcse-cli` manage with Python's standard library; `test-gcse-contract` is skipped without PyYAML and
  jsonschema, unless `GCSE_REQUIRE_CONTRACT` is set.
- `test-gcse-common` (gtest) tests what the book host and the gateway share (`se/common`) by calling it. The
  transport is tested where it is used, against a server over its sockets.
- `test-gcse-pdf` (gtest) makes PDFs with Typst from the templates in `se/data/pdf` and reads their text back
  with pdftotext. Where either program is missing, the tests that need it are skipped, unless
  `GCSE_REQUIRE_PDF` is set (as in `se-ci.yml`). What does not need Typst (the limits, the working directory,
  a Typst that fails or hangs) is run everywhere, with shell scripts standing in for it.
- **The gateway** (`bin/gcse-gateway`, [design 11](design/11-gateway.md)) is built only where libsodium,
  SQLite, libpq and (from step 10) libcurl are present; `-DGCSE_REQUIRE_GATEWAY=ON` makes a missing library an
  error (that is how `se-ci.yml` configures). The local build directory has to be reconfigured once after the
  image has got the libraries (`../../util/se/future-env cmake -DGCSE_REQUIRE_GATEWAY=ON .`). Its tests are
  named `test-gcse-gateway-*`; `test-gcse-gateway-links` reads the built program and fails if anything of the
  engine is linked into it, `test-gcse-gateway-store` (gtest) tests the control database,
  `test-gcse-gateway-commands` (Python) the program's commands, `test-gcse-gateway-proxy` (Python) the gateway
  as callers meet it, `test-gcse-gateway-sessions` (Python) sign-in, cookie, sign-out and what keeps other
  websites and password guessers out, `test-gcse-gateway-admin` (Python) the account, the users, the members,
  new companies and the log, `test-gcse-gateway-contract` (Python, PyYAML and jsonschema) all operations
  through the gateway against `openapi.yaml`, `test-gcse-gateway-mail` (Python, openssl) e-mail against the
  SMTP test server `se/gateway/test/smtp-sink.py`, and `test-gcse-gateway-supervisor` (Python) starting,
  restarting and stopping of book hosts, against the dummy program `se/gateway/test/fake-book-host.py` and
  against `gcse-server` (and against PostgreSQL when it is run through `pg-env`). The gateway refuses to run
  as root; the tests set `GCSE_GATEWAY_ALLOW_ROOT=yes` when they themselves are run as root, which they are in
  the build container.
- The test helper `se/server/test/bookhost.py` starts and stops the book host. A shell script that starts a
  book host in the background in the container must stop it itself (`kill $!`; `kill %1` does not work in
  `sh`), otherwise the container is left running.
- Trying it out by hand is described in [`se/README.md`](../se/README.md).

**Measure in an optimised build.** The default build in `.build/future` has no build type and therefore no
compiler optimisation; that is good for debugging but several times slower in everything that is
computation. The measurements are made in a build of their own beside it:

```sh
mkdir -p .build/release
FUTURE_BUILD=release util/se/future-env cmake -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo ../..
FUTURE_BUILD=release util/se/future-env ninja -j4
FUTURE_BUILD=release util/se/future-env ../../util/se/pg-env ../../util/se/bench-all medium   # about 2 min
FUTURE_BUILD=release util/se/future-env ../../util/se/pg-env ../../util/se/bench-all full     # about 10 min
```

The sizes are `small` (2,000 vouchers), `medium` (10,000) and `full` (50,000), all with 1,300 accounts.
`bench-all` prints the build type first.

The image also has valgrind. Profile a part of a run with e.g.
`valgrind --tool=callgrind --toggle-collect='gnc_se_lock_through*' bin/gcse-bench measure <URI>` and read
the result with `callgrind_annotate --inclusive=yes`. The SQL statements that a run sends are shown with
`PG_OPTIONS="-c log_statement=all -c log_duration=on"` given to `pg-env`; the path of the log is in
`$PG_ENV_LOG`.

The measuring program is `bin/gcse-bench` (`se/tools/gcse-bench.cpp`); results and interpretation are in
[`design/05-server-architecture.md`](design/05-server-architecture.md). The measurement is not a build, but
it loads one core and the disk for many minutes: do not run it at the same time as a build.

### The web client

The web client is in `se/web/` ([design 09](design/09-web-client.md)); its own commands are in
[`se/web/README.md`](../se/web/README.md).

- **The host** has Node 24 and network: `(cd se/web && npm ci)` installs the dependencies, and lint, type
  checking, unit tests and build can be run there.
- **The web image** `localhost/gnucash-future-web:ubuntu26.04` is the build image with Node 24 and
  Playwright's Chromium. It is built once, after the build image:
  `podman build -t localhost/gnucash-future-web:ubuntu26.04 util/se/containers/future-web`.
- **`util/se/web-env COMMAND`** runs in the web image with `se/web` as working directory and
  `GCSE_SERVER_BIN`, `GCSE_CLI_BIN` and `GCSE_GATEWAY_BIN` set to the programs in the build directory. The
  browser tests are run there; most against a single book host (`tests/e2e/bookhost.ts`), the sign-in
  against a real gateway (`tests/e2e/gateway.ts`, which without `GCSE_GATEWAY_BIN` looks for `gcse-gateway`
  beside `gcse-server`):

```sh
(cd se/web && npm ci && npm run build)
util/se/web-env npm run test:e2e          # about 60 tests, two minutes; screenshots in se/web/screenshots/
```

- **`util/se/web-preview start`** shows the client on the server's 127.0.0.1:8743 through the gateway, with
  two users (`anna`, administrator, and `bodil`) and two companies that are kept in `.build/gw-preview/`.
  The first time a link is printed for each of the users, and `util/se/web-preview links` gives new links
  at any time; whoever opens the link chooses the password. `stop` stops it. If the single book host's
  example company (`.build/web-preview/`) exists, a copy of it is taken in as the first company.
  `util/se/web-preview book-host` instead shows a single book host as before, and `url` prints its address
  with a one-time code. From another computer: `ssh -L 8743:127.0.0.1:8743 …` with the same port number at
  both ends. The directory name is short on purpose: the path to the book hosts' sockets may be at most a
  hundred characters. The build directory has an inherited access control list that takes precedence over
  `umask`, so the script sets the permissions on the gateway's settings file explicitly.
- The environment variable `GCSE_SERVER` is taken (that is where `gcse` reads the server's address); do not
  use it for anything else.
- The versions of Node and Playwright are stated in two places that are to be changed at the same time: the
  image's `Containerfile` and `se/web/package.json`.

### The measurement for K1

The whole measurement through the gateway (design 05 section 7.1) is run in an optimised build, about 35
minutes, and must not be run at the same time as a build or the browser tests:

```sh
cd .build/release
FUTURE_BUILD=release ../../util/se/future-env ../../util/se/pg-env \
    ../../util/se/k1-measure --density 5,10,20 > k1-measure.log
# then the start of the web client, against the book that the measurement left:
cd ../..
FUTURE_BUILD=release GCSE_K1_BOOK=$PWD/.build/release/k1/book-full.gnucash \
    util/se/web-env npx playwright test -c playwright.k1.config.ts --trace off
```

`k1-measure --sizes small --seconds 10` is a trial run of one minute. The results are put in
`.build/release/k1/` as JSON; `se/tools/gcse-load.py` can also be run on its own against a gateway that is
running.

### The package for Ubuntu

The `.deb` ([design 23](design/23-local-mode-and-packages.md), section 4) is built in the same container,
in a build directory of its own (`.build/package`, optimised, with `/opt/gnucash-se` as its prefix), from
the web client that is built on the host:

```sh
(cd se/web && npm ci && npm run build)
util/se/package          # fetches Typst on the host, configures, builds, runs cpack -G DEB
util/se/package-test     # installs the file in a clean ubuntu:26.04 container and uses it
```

`package` is a whole build of the engine (about a quarter of an hour with four compilers), so it follows
the rule of one build at a time. `package-test` needs the network in its container, for `apt`: it installs
the package with what it depends on, looks at where the files are, validates the menu entry and the unit of
the service, and then runs `se/packaging/test/installed.py` as an ordinary user, from `gcse-desktop` to a
PDF. The same two steps are the job "GnuCash SE package for Ubuntu" of `se-ci.yml`, which keeps the file
with its run for a week. Nothing is published, and nothing is signed.

### The whole of GnuCash with GTK (only at a sync)

On a sync branch (`chore/sync-upstream-…`) the whole of GnuCash is built and tested as well, as a check that
what was taken in from upstream still builds. CI does it in the job "Full GnuCash build" (`se-ci.yml`).
Locally, in a build directory of its own:

```sh
mkdir -p .build/gtk
FUTURE_BUILD=gtk util/se/future-env cmake -G Ninja -DWITH_GNUCASH=ON -DWITH_PYTHON=ON ../..
FUTURE_BUILD=gtk util/se/future-env ninja -j4
FUTURE_BUILD=gtk util/se/future-env sh -c 'CTEST_PARALLEL_LEVEL=4 ninja -j4 check'
```

## Baseline

### Without GTK (applies now)

`chore/drop-gtk-build` on top of `future` `50fe4e5fa7` (upstream `515c96a83d`, 2026-11-25). Measured
2026-11-27 on the development server, build from an empty directory:

| Step | Result | Time |
|---|---|---|
| `cmake` | ok, `WITH_GNUCASH=OFF` without a flag | about 8 s |
| `ninja -j4` | 492 steps, ok | 2 min 59 s |
| `ninja -j4 check` (time zone America/Los_Angeles, like upstream's CI) | **91 of 91 green** | 2 min 25 s, of which the tests 6.0 s |

- The 91 tests: the engine 38, the Guile bindings 16, the XML backend 13, core-utils 6, app-utils 6,
  gnc-module 5, the SQL backend 2, the Python bindings 2, DBI 1, tax 1 and `test-gnc-se` 1.
- In the tests: 373 gtest test cases, 135 Scheme checks (`[pass]`) and 281 GLib test cases (`ok`).
- Compiler warnings: one "non-literal format string" from the Guile compilation and the linker warning about
  `mktemp` (`gnc-xml-backend.cpp`). No errors; C/C++ is built with `-Werror`.
- The 50 tests that disappeared with the GTK program: the reports 31, import-export 13, the GTK layer 6. The
  report tests ran the whole engine and therefore caught some things that the engine's own tests do not; the
  full build on the sync branches (above) still runs them.
- The build without GTK is green in CI on macOS and Windows (the branch `chore/drop-gtk-build`, 2026-11-27).
- With the project's own tests (only on Linux): `test-gcse-bench` (step 1), `test-gcse-core` (step 3) and
  from step 4 `test-gcse-openapi`, `test-gcse-http`, `test-gcse-server`, `test-gcse-contract` and
  `test-gcse-cli`: **98 of 98** (measured 2026-12-06 on `feat/voucher-search`; the tests take about 55 s, of
  which `test-gcse-server` is the longest). `test-gnc-se` has 77 test cases, `test-gcse-core` 44 (66 when it
  is run through `pg-env`, then also against PostgreSQL), `test-gcse-http` 31, `test-gcse-server` 34 and
  `test-gcse-cli` 9 (from `feat/chart-templates`, step 5b).
  From step 6 `test-gcse-common` (9 test cases) is added and, where the gateway is built,
  `test-gcse-gateway-links`: **100 of 100**; `test-gcse-server` then has 37 test cases.
- `test-gcse-core` and the server tests are run as a book host, in Swedish and on Swedish time. If the system
  lacks Swedish language files they are run in English, unless `GCSE_REQUIRE_SV` is set.
  `GCSE_TEST_LANGUAGE=en` runs them in English even where Swedish is present. Also run the tests with an
  empty `LOCPATH` before a push (see "The book host and `gcse`" above), since upstream's workflows lack
  Swedish language files. `test-gcse-openapi` and `test-gcse-contract` are skipped without PyYAML and
  jsonschema, unless `GCSE_REQUIRE_CONTRACT` is set. The build image has both.

### With GTK (up to and including 2026-11-27)

`future` at `515c96a83d` (untouched upstream) plus the fork's `docs/` and `util/se/`: `ninja -j4` 1121 steps
in 5 min 23 s, `ninja -j4 check` 140 of 140 green in 3 min 22 s. With the fork's code 141 of 141
(`50fe4e5fa7`).

## Good to know

- The lines `not ok … FATAL-WARNING` and `FATAL-CRITICAL` in `Testing/Temporary/LastTest.log` (36 of them, in
  `test-engine` and `test-qof`) are expected: the tests start subprocesses that are meant to abort, and the
  main process then reports `ok`.
- The full build with GTK runs the AqBanking tests, which leave a transaction log in the **source tree**
  (`gnucash/import-export/aqb/test/file-book-hbcislot.gnucash.<time>.log`). Remove it after the test run; do
  not commit it. The build without GTK leaves nothing in the source tree except `po/POTFILES.in`, which cmake
  rewrites.
- **A changed `po/sv.po` cannot be rebuilt over the old language file.** The files in `.build/` inherit an
  access control list from the host, and `msgfmt` tries to copy it to the new file, which is denied in the
  container ("Operation not permitted"). Remove the old one first:
  `rm .build/future/share/locale/sv/LC_MESSAGES/gnucash.mo`, and then build.
- `test-backend-dbi` with PostgreSQL (through `pg-env`) in the same way leaves
  `libgnucash/backend/dbi/test/test-dbi.xml.<time>.log` in the source tree. Remove them.
- The tests create empty directories under `~/.local/share/gnucash/` and `~/.config/gnucash/`.
- `ninja distcheck` does not work without the GTK program (`common/cmake_modules/MakeDist.cmake`), and has
  therefore been replaced by `ninja check` in CI. No source tarball is made from the fork today.
- **The tests on another day.** A test can depend on the day it is run without saying so: an invoice dated
  the fifth of January is overdue in December and not on the second of January, and a year that has ended
  waits for its closing. `util/se/later-day DAYS COMMAND` runs a command inside a container with the clock
  moved forward for every process of it:
  `../../util/se/future-env ../../util/se/later-day 10 ctest -R "test-gnc-se|test-gcse-"` and
  `util/se/web-env ../../util/se/later-day 10 npm run test:e2e -- --trace off`. Run them before a new year,
  for the second of January and for a day in July. (2026-12-23: two tests of the invoices fell on
  2027-01-02, and were changed.)
- An ASAN build is run in CI (the job "GnuCash SE under ASAN" in `se-ci.yml`, which fails on a finding; the
  inherited ASAN job does not). Locally it is a build directory of its own, about six minutes:
  `cd .build/asan && FUTURE_BUILD=asan ../../util/se/future-env sh -c 'ninja -j4 && ctest -R "test-gnc-se|test-gcse-"'`.
