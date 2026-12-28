#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""Hold what se/data/charts.json says of each chart against its template, and
the files of what replaces what between two charts
(se/data/charts/replacements/) against both: the accounts that have a part to
play are accounts of the chart that can be entered on, in a chart that a
company can begin with (an older chart is as it is, and a role without an
account there is nobody's); an account that is said to be replaced is in the older chart and not in the newer one, and what
is suggested for it is an account of the newer one that can be entered on."""

import gzip
import json
import pathlib
import re
import sys

BECAUSE = {"same-name", "moved", "narrower"}
WITHOUT = {"not-in-selection", "ended"}
ROLES = {"vat-settlement", "vat-claim", "vat-rounding", "result-of-the-year", "equity-for-the-result"}
# A chart need not have these: the role is then nobody's.
MAY_LACK = {"vat-claim", "equity-for-the-result"}


def accounts_of(path):
    """Number to whether the account can be entered on."""
    data = path.read_bytes()
    if data[:2] == b"\x1f\x8b":
        data = gzip.decompress(data)
    found = {}
    for account in re.findall(r"<gnc:account.*?</gnc:account>", data.decode("utf-8"), re.S):
        code = re.search(r"<act:code>(.*?)</act:code>", account)
        if code:
            found.setdefault(code[1], "placeholder" not in account)
    return found


def check_roles(chart, roles, accounts, problems):
    unknown = set(roles) - ROLES
    if unknown:
        problems.append(f"{chart}: {sorted(unknown)} are no roles")
    if accounts is None:
        return
    for role in ROLES & set(roles):
        value = roles[role]
        numbers = value if isinstance(value, list) else [value]
        there = [number for number in numbers if accounts.get(number)]
        if role == "equity-for-the-result":
            if not there:
                problems.append(f"{chart}: none of {numbers} is an account to carry the result to")
        elif not there and role not in MAY_LACK:
            problems.append(f"{chart}: {role} is {value}, which is no account of the chart to enter on")


def check_replacements(path, charts, problems):
    name = path.name
    try:
        told = json.loads(path.read_text("utf-8"))
    except ValueError as error:
        problems.append(f"{name}: {error}")
        return
    if told.get("format") != 1:
        problems.append(f"{name}: format is not 1")
    older, newer = told.get("from"), told.get("to")
    if name != f"{older}--{newer}.json":
        problems.append(f"{name}: is not named after {older} and {newer}")
    if older not in charts or newer not in charts:
        problems.append(f"{name}: {older} or {newer} is not a chart of charts.json")
        return
    before, after = charts[older], charts[newer]
    seen = set()
    for one in told.get("replacements", []):
        account, by = one.get("account"), one.get("by")
        if set(one) - {"account", "by", "because", "look"}:
            problems.append(f"{name}: {account} has something that is not known")
        if one.get("because") not in BECAUSE:
            problems.append(f"{name}: {account} is replaced because of {one.get('because')!r}")
        if account in seen:
            problems.append(f"{name}: {account} is there twice")
        seen.add(account)
        if account not in before:
            problems.append(f"{name}: {account} is not in {older}")
        if account in after:
            problems.append(f"{name}: {account} is in {newer} as well")
        if not after.get(by):
            problems.append(f"{name}: {by}, for {account}, is no account of {newer} to enter on")
    for one in told.get("without", []):
        account = one.get("account")
        if one.get("because") not in WITHOUT:
            problems.append(f"{name}: {account} is without a successor because of {one.get('because')!r}")
        if account in seen:
            problems.append(f"{name}: {account} is there twice")
        seen.add(account)
        if account not in before or account in after:
            problems.append(f"{name}: {account} is not an account that only {older} has")


def main():
    data, templates = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
    listed = json.loads((data / "charts.json").read_text("utf-8"))
    problems = []
    charts = {}
    default = listed.get("default_roles", {})
    check_roles("default_roles", default, None, problems)
    for chart in listed["charts"]:
        accounts = accounts_of(templates / chart["file"])
        charts[chart["id"]] = accounts
        check_roles(chart["id"], {**default, **chart.get("roles", {})},
                    accounts if chart.get("begin_with", True) else None, problems)
    files = sorted((data / "charts" / "replacements").glob("*.json"))
    for path in files:
        check_replacements(path, charts, problems)
    for problem in problems:
        print(problem)
    print(f"check-charts: {len(charts)} charts, {len(files)} files of replacements, {len(problems)} problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
