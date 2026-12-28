#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""Hold the tables from account to field of a tax form (se/data/sru/) against
the forms (se/data/sru/forms/) and the charts that name them
(se/data/charts.json): every code is a field of the form, on the side of the
books that the account is on; no number has two codes; and every account of a
chart that can be entered on has a code, or is known to have no place in the
form."""

import gzip
import json
import pathlib
import re
import sys

# Accounts that a form has no field for: who files the form does not use them.
NO_PLACE = {
    # The equity of a sole trader and of the partners of a partnership.
    "INK2R": set(range(2010, 2080)),
    # Group contributions, and what an association pays back to its members.
    "NE": {8820, 8830, 8840},
}
# Which parts of a form the accounts of a class belong to.
PARTS = {"1": {"assets"}, "2": {"equity-liabilities"}}
OF_RESULT = {"result", "year"}


def spans(ranges):
    for one in ranges:
        first, _, last = one.partition("-")
        yield int(first), int(last or first)


def accounts_of(path):
    """The accounts that can be entered on: number to name."""
    data = path.read_bytes()
    if data[:2] == b"\x1f\x8b":
        data = gzip.decompress(data)
    found = {}
    for account in re.findall(r"<gnc:account.*?</gnc:account>", data.decode("utf-8"), re.S):
        code = re.search(r"<act:code>(.*?)</act:code>", account)
        name = re.search(r"<act:name>(.*?)</act:name>", account)
        if code and name and "placeholder" not in account:
            found.setdefault(code[1], name[1])
    return found


def latest_form(data, name):
    """The fields of the latest period that there is of a form."""
    forms = [json.loads(path.read_text("utf-8")) for path in sorted((data / "sru" / "forms").glob("*.json"))]
    of_name = sorted((form for form in forms if form["form"] == name), key=lambda form: form["period"])
    return of_name[-1] if of_name else None


def check_table(name, table, form, problems):
    fields = {field["code"]: field for field in form["fields"]}
    taken = {}
    for code, ranges in table["codes"].items():
        halves = code.split("/")
        if len(halves) > 2 or any(half not in fields for half in halves):
            problems.append(f"{name}: {code} is not of {form['form']} {form['period']}")
            continue
        if len(halves) == 2 and (fields[halves[0]]["sign"], fields[halves[1]]["sign"]) != ("+", "-"):
            problems.append(f"{name}: {code} is not a field for income and one for a cost")
        parts = {fields[half]["part"] for half in halves}
        for first, last in spans(ranges):
            if first > last:
                problems.append(f"{name}: {first}-{last} ends before it starts")
            for number in range(first, last + 1):
                if number in taken:
                    problems.append(f"{name}: {number} has both {taken[number]} and {code}")
                taken[number] = code
                if not parts <= PARTS.get(str(number)[0], OF_RESULT):
                    problems.append(f"{name}: {number} has {code}, which is on the other side of the books")
    for part in table.get("review", []):
        if not part["why"].get("sv") or not part["why"].get("en"):
            problems.append(f"{name}: a group to look at says why in one language only")
        for first, last in spans(part["accounts"]):
            # What has no place in the form may be said with a reason too.
            numbers = set(range(first, last + 1))
            if not numbers & set(taken) and not numbers <= NO_PLACE.get(form["form"], set()):
                problems.append(f"{name}: {first}-{last} is to look at and has no code")
    return taken


def main(data_directory, accounts_directory):
    data = pathlib.Path(data_directory)
    problems = []
    tables = {}
    for chart in json.loads((data / "charts.json").read_text("utf-8"))["charts"]:
        accounts = accounts_of(pathlib.Path(accounts_directory) / chart["file"])
        for name in chart.get("sru", []):
            table = json.loads((data / "sru" / f"{name}.json").read_text("utf-8"))
            if table["id"] != name:
                problems.append(f"{name}: the file says that it is {table['id']}")
            form = latest_form(data, table["form"])
            if form is None:
                problems.append(f"{name}: there are no fields of {table['form']}")
                continue
            if name not in tables:
                tables[name] = check_table(name, table, form, problems)
            taken = tables[name]
            if not accounts:
                problems.append(f"{chart['id']}: no accounts were read")
            for number, title in sorted(accounts.items()):
                if len(number) != 4 or not number.isdigit():
                    continue
                if int(number) not in taken and int(number) not in NO_PLACE.get(table["form"], set()):
                    problems.append(f"{chart['id']}: {number} {title}: no field of {table['form']}")
    for path in sorted((data / "sru" / "forms").glob("*.json")):
        form = json.loads(path.read_text("utf-8"))
        if path.name != f"{form['form'].lower()}-{form['period'].lower()}.json":
            problems.append(f"{path.name}: the file says that it is {form['form']} {form['period']}")
        codes = [field["code"] for field in form["fields"]]
        if len(codes) != len(set(codes)):
            problems.append(f"{path.name}: a code is there twice")
    for path in sorted((data / "sru").glob("*.json")):
        if path.stem not in tables:
            problems.append(f"{path.name}: no chart names it")
    if not tables:
        problems.append("no chart names any table")
    for problem in problems:
        print(problem, file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
