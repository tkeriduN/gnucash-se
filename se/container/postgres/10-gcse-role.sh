#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# Run by the image of PostgreSQL the first time the database server starts
# (compose.yaml): the role that the gateway signs in as. It may make
# databases and roles, which is what a database and a role for each company
# takes, and is no superuser. The password is not written in a statement
# that a log could keep: psql sets it with \password, which sends what the
# server stores and not the password.
set -eu

password=$(cat "${GCSE_ROLE_PASSWORD_FILE:?}")
case "$password" in
'' | *'
'*) echo "10-gcse-role.sh: the password is empty or more than one line" >&2; exit 1 ;;
esac

psql -v ON_ERROR_STOP=1 --username "${POSTGRES_USER:-postgres}" --dbname postgres <<SQL
CREATE ROLE gcse LOGIN CREATEDB CREATEROLE;
SQL
# \password asks twice, on the terminal or else on standard input.
printf '%s\n%s\n' "$password" "$password" |
    psql -v ON_ERROR_STOP=1 --username "${POSTGRES_USER:-postgres}" --dbname postgres \
        -c '\password gcse' > /dev/null
