#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# What the container of GnuCash SE runs (se/container/Containerfile).
#
#   serve            (what is run if nothing is said) write the settings if
#                    there are none, set the gateway up if it is not, and run it
#   settings         write the settings if there are none, and nothing more:
#                    before "restore", which wants a gateway that is not set up
#   anything else    a command of gcse-gateway, with the settings of the
#                    container: "user add anna --admin", "backup --to DIR", ...
#
# The settings are the file $GCSE_GATEWAY_CONFIG. One that is there is used as
# it is. Without one, it is written the first time from the environment:
#
#   GCSE_PUBLIC_URL               the address that users open (needed)
#   GCSE_LISTEN                   where the gateway listens (0.0.0.0:8743: the
#                                 network of the container, which a proxy in
#                                 front reaches and nobody else should)
#   GCSE_PROXY_ADDRESSES          where that proxy calls from, as addresses
#                                 or ranges (10.89.43.0/24): it is then
#                                 believed about where a request first came
#                                 from (X-Forwarded-For), so that the tries
#                                 of one caller are not counted as everybody's
#   GCSE_ORGANISATION_NAME        what the first organisation is called
#   GCSE_POSTGRES_HOST            with it, companies are kept in databases on
#   GCSE_POSTGRES_PORT            that server (5432)
#   GCSE_POSTGRES_USER            the role (gcse), which needs CREATEDB and
#                                 CREATEROLE
#   GCSE_POSTGRES_PASSWORD_FILE   the file that holds its password, or
#   GCSE_POSTGRES_PASSWORD        the password itself
#   GCSE_CONTROL_DATABASE         with it, the gateway's own database is on
#                                 that server too, by this name
#   GCSE_ON_DEMAND                yes: books are read in when they are asked
#                                 for, and put away when nobody uses them
#
# Nobody is made an administrator here, since that gives a link that is a
# secret, and what a container says ends up in logs. When the gateway runs:
#
#   podman exec -it NAME gcse-container user add anna --admin
set -eu
umask 077

config=${GCSE_GATEWAY_CONFIG:-/etc/gnucash-se/gateway.conf}
export GCSE_GATEWAY_CONFIG="$config"

say() { printf 'gcse-container: %s\n' "$1" >&2; }

# A value that is written into the settings is one line, with nothing at its
# ends that the file would lose.
one_line() {
    case "$2" in
    *'
'*) say "$1 is more than one line."; exit 2 ;;
    ' '*|*' ') say "$1 begins or ends with a space."; exit 2 ;;
    esac
}

write_settings() {
    [ -n "${GCSE_PUBLIC_URL:-}" ] || {
        say "There are no settings ($config), and GCSE_PUBLIC_URL does not say which address users open."
        exit 2
    }
    one_line GCSE_PUBLIC_URL "$GCSE_PUBLIC_URL"
    listen=${GCSE_LISTEN:-0.0.0.0:8743}
    one_line GCSE_LISTEN "$listen"
    new="$config.new"
    {
        printf '# Written by gcse-container the first time it ran. It is the file that is used\n'
        printf '# from then on: change it here. What can be set: docs/operations.md.\n'
        printf 'data-dir = /var/lib/gnucash-se\n'
        printf 'public-url = %s\n' "$GCSE_PUBLIC_URL"
        printf 'listen = %s\n' "$listen"
        case "$listen" in
        0.0.0.0:*) printf 'listen-on-network = yes\n' ;;
        esac
        if [ -n "${GCSE_POSTGRES_HOST:-}" ]; then
            password=${GCSE_POSTGRES_PASSWORD:-}
            if [ -n "${GCSE_POSTGRES_PASSWORD_FILE:-}" ]; then
                password=$(cat "$GCSE_POSTGRES_PASSWORD_FILE")
            fi
            [ -n "$password" ] || {
                say "GCSE_POSTGRES_HOST is given without a password (GCSE_POSTGRES_PASSWORD_FILE)."
                exit 2
            }
            one_line GCSE_POSTGRES_HOST "$GCSE_POSTGRES_HOST"
            one_line "the password of PostgreSQL" "$password"
            printf '\n[postgres]\n'
            printf 'host = %s\n' "$GCSE_POSTGRES_HOST"
            printf 'port = %s\n' "${GCSE_POSTGRES_PORT:-5432}"
            printf 'user = %s\n' "${GCSE_POSTGRES_USER:-gcse}"
            printf 'password = %s\n' "$password"
            if [ -n "${GCSE_CONTROL_DATABASE:-}" ]; then
                one_line GCSE_CONTROL_DATABASE "$GCSE_CONTROL_DATABASE"
                printf 'control-database = %s\n' "$GCSE_CONTROL_DATABASE"
            fi
        elif [ -n "${GCSE_CONTROL_DATABASE:-}" ]; then
            say "GCSE_CONTROL_DATABASE is given without GCSE_POSTGRES_HOST."
            exit 2
        fi
        if [ "${GCSE_ON_DEMAND:-no}" = yes ]; then
            printf '\n[book-hosts]\non-demand = yes\n'
        fi
        if [ -n "${GCSE_PROXY_ADDRESSES:-}" ]; then
            one_line GCSE_PROXY_ADDRESSES "$GCSE_PROXY_ADDRESSES"
            printf '\n[trusted-proxy]\n'
            printf 'addresses = %s\n' "$GCSE_PROXY_ADDRESSES"
            printf 'client-address-header = X-Forwarded-For\n'
        fi
    } > "$new"
    chmod 600 "$new"
    mv "$new" "$config"
    say "The settings are written to $config."
}

case "${1:-serve}" in
serve) ;;
settings)
    [ -f "$config" ] || write_settings
    exit 0
    ;;
*) exec gcse-gateway "$@" ;;
esac

[ -f "$config" ] || write_settings

# Set up the first time: the data directory and the gateway's own database,
# with one organisation and nobody in it.
state=$(gcse-gateway database show --json) || {
    say "It cannot be seen whether the gateway is set up (what it said is above)."
    exit 2
}
case "$state" in
*'"set_up":true'*) ;;
*)
    gcse-gateway init --organisation "${GCSE_ORGANISATION_NAME:-GnuCash SE}"
    say "Make the first administrator with: gcse-container user add NAME --admin"
    ;;
esac

exec gcse-gateway serve
