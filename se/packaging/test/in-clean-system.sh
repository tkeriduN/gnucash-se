#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# Install the package of GnuCash SE on a system that has nothing of it, and
# use it. Run as root in a container of the distribution that the package is
# for (util/se/package-test does that):
#
#   in-clean-system.sh /path/to/gnucash-se_VERSION_amd64.deb
#
# What it shows: the dependencies of the package resolve with what the
# distribution has, the files are where the design says, the entry of the
# menu and the unit of the service are valid, and the program works for an
# ordinary user from the menu entry to a PDF (installed.py).
set -eu

deb=$1
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
export DEBIAN_FRONTEND=noninteractive

step() { printf '\n== %s\n' "$1"; }

step "What the tests themselves need"
apt-get update -q
# systemd first, so that the package finds systemd-sysusers when it is set up.
apt-get install -y -q --no-install-recommends python3 systemd desktop-file-utils >/dev/null

step "Install the package, with what it depends on"
dpkg-deb --info "$deb"
apt-get install -y -q --no-install-recommends "$deb"

step "Where the files are"
for file in \
    /opt/gnucash-se/bin/gcse /opt/gnucash-se/bin/gcse-server \
    /opt/gnucash-se/bin/gcse-gateway /opt/gnucash-se/bin/gcse-desktop \
    /opt/gnucash-se/libexec/gnucash-se/typst \
    /opt/gnucash-se/share/gnucash-se/web/index.html \
    /opt/gnucash-se/share/gnucash-se/api/openapi.yaml \
    /opt/gnucash-se/share/gnucash/se/charts.json \
    /opt/gnucash-se/share/doc/gnucash-se/LICENSES/AGPL-3.0-or-later.txt \
    /opt/gnucash-se/share/doc/gnucash-se/typst/LICENSE \
    /opt/gnucash-se/share/doc/gnucash-se/typst/NOTICE \
    /opt/gnucash-se/share/doc/gnucash-se/examples/gateway.conf \
    /usr/share/applications/gnucash-se.desktop \
    /usr/share/icons/hicolor/scalable/apps/gnucash-se.svg \
    /usr/lib/systemd/system/gcse-gateway.service \
    /usr/lib/sysusers.d/gnucash-se.conf
do
    [ -e "$file" ] || { echo "FAILED: $file is missing" >&2; exit 1; }
done
for program in gcse gcse-desktop gcse-gateway; do
    [ "$(readlink /usr/bin/$program)" = "/opt/gnucash-se/bin/$program" ] ||
        { echo "FAILED: /usr/bin/$program is not a link to the program" >&2; exit 1; }
done
# Nothing that came with the package is for anybody but root to write, and what is not a
# program is not marked as one.
loose=$(dpkg -L gnucash-se | while read -r file; do
            [ -L "$file" ] || [ ! -e "$file" ] || find "$file" -maxdepth 0 -perm /022; done)
[ -z "$loose" ] || { echo "FAILED: writable by others than root:" >&2; echo "$loose" | head >&2; exit 1; }
for file in /usr/lib/systemd/system/gcse-gateway.service /usr/lib/sysusers.d/gnucash-se.conf \
            /usr/share/applications/gnucash-se.desktop /opt/gnucash-se/share/gnucash-se/api/openapi.yaml
do
    [ ! -x "$file" ] || { echo "FAILED: $file is marked as a program" >&2; exit 1; }
done
# Nothing of the distribution's own GnuCash is touched: outside /opt there is
# only what is listed above.
outside=$(dpkg -L gnucash-se | grep -v '^/opt/gnucash-se' | while read -r path; do
    [ -d "$path" ] && [ ! -L "$path" ] || echo "$path"; done | sort | tr '\n' ' ')
wanted="/usr/bin/gcse /usr/bin/gcse-desktop /usr/bin/gcse-gateway /usr/lib/systemd/system/gcse-gateway.service /usr/lib/sysusers.d/gnucash-se.conf /usr/share/applications/gnucash-se.desktop /usr/share/icons/hicolor/scalable/apps/gnucash-se.svg "
[ "$outside" = "$wanted" ] ||
    { printf 'FAILED: outside /opt/gnucash-se the package has\n  %s\nand not\n  %s\n' "$outside" "$wanted" >&2; exit 1; }
echo "ok: the files are in place, and nothing else outside /opt/gnucash-se"

step "The programs start"
gcse --version
gcse-gateway --version
/opt/gnucash-se/bin/gcse-server --version
/opt/gnucash-se/libexec/gnucash-se/typst --version

step "The menu entry and the service"
desktop-file-validate /usr/share/applications/gnucash-se.desktop
exec_line=$(sed -n 's/^Exec=//p' /usr/share/applications/gnucash-se.desktop)
[ -x "$exec_line" ] || { echo "FAILED: the menu entry starts $exec_line, which is not there" >&2; exit 1; }
systemd-analyze verify /usr/lib/systemd/system/gcse-gateway.service
getent passwd gcse >/dev/null || { echo "FAILED: the user of the service was not made" >&2; exit 1; }
echo "ok: the entry of the menu is valid, the unit is valid, the user gcse is there"

step "As somebody who has just installed it"
useradd -m anna
# Where this script is may be closed to others than the one who runs it.
install -m 644 "$here/installed.py" /tmp/installed.py
runuser -u anna -- env HOME=/home/anna python3 /tmp/installed.py

step "Taken away again"
apt-get remove -y -q gnucash-se >/dev/null
[ ! -e /opt/gnucash-se/bin/gcse ] && [ ! -e /usr/bin/gcse ] && [ ! -e /usr/share/applications/gnucash-se.desktop ] ||
    { echo "FAILED: files of the package are left" >&2; exit 1; }
[ -f /home/anna/.local/share/gnucash-se/control.sqlite ] ||
    { echo "FAILED: the books went with the program" >&2; exit 1; }
echo "ok: the program is gone, and what was entered is still there"
