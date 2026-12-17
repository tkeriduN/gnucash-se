#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""Hold the boxes of the VAT return (se/data/vat/) against the charts that
name them (se/data/charts.json): every account whose name speaks of VAT has a
box or a reason for having none, and every account that is named exists."""

import gzip
import json
import pathlib
import re
import sys

SPEAKS_OF_VAT = re.compile(r"moms|\bVMB\b", re.IGNORECASE)


def numbers(ranges):
    for one in ranges:
        first, _, last = one.partition("-")
        yield from (str(number) for number in range(int(first), int(last or first) + 1))


def accounts_of(path):
    data = path.read_bytes()
    if data[:2] == b"\x1f\x8b":
        data = gzip.decompress(data)
    found = {}
    for account in re.findall(r"<gnc:account.*?</gnc:account>", data.decode("utf-8"), re.S):
        code = re.search(r"<act:code>(.*?)</act:code>", account)
        name = re.search(r"<act:name>(.*?)</act:name>", account)
        if code and name:
            found.setdefault(code[1], name[1])
    return found


def main(data_directory, accounts_directory):
    data = pathlib.Path(data_directory)
    problems = []
    seen = {}
    for chart in json.loads((data / "charts.json").read_text("utf-8"))["charts"]:
        if "vat" not in chart:
            continue
        vat = json.loads((data / "vat" / f"{chart['vat']}.json").read_text("utf-8"))
        boxed = {n: box for box, ranges in vat["boxes"].items() for n in numbers(ranges)}
        left = {n for part in vat["left_out"] for n in numbers(part["accounts"])}
        accounts = accounts_of(pathlib.Path(accounts_directory) / chart["file"])
        if not accounts:
            problems.append(f"{chart['id']}: no accounts were read")
        for number, name in accounts.items():
            # Groups have two digits, and what is in stock (14) is not sold.
            if len(number) != 4 or number.startswith("14"):
                continue
            if SPEAKS_OF_VAT.search(name) and number not in boxed and number not in left:
                problems.append(f"{chart['id']}: {number} {name}: neither a box nor a reason")
            # What a name says about the rate and the kind is to agree.
            rate = re.search(r"Utgående moms.*?\b(25|12|6)\s*%", name)
            if rate and number in boxed:
                expected = {"25": "0", "12": "1", "6": "2"}[rate[1]]
                if boxed[number][1] != expected or boxed[number][0] not in "136":
                    problems.append(f"{chart['id']}: {number} {name}: box {boxed[number]}")
            if name.startswith(("Ingående moms", "Debiterad ingående", "Beräknad ingående")):
                if boxed.get(number, "48") != "48":
                    problems.append(f"{chart['id']}: {number} {name}: box {boxed[number]}")
        seen.setdefault(chart["vat"], (set(boxed) | left, set()))[1].update(accounts)
    for name, (named, there) in seen.items():
        # A range may pass over numbers that BAS does not use, but its ends
        # are accounts.
        vat = json.loads((data / "vat" / f"{name}.json").read_text("utf-8"))
        ranges = [r for rs in vat["boxes"].values() for r in rs]
        ranges += [r for part in vat["left_out"] for r in part["accounts"]]
        for end in {e for r in ranges for e in r.split("-")} - there:
            problems.append(f"{name}: {end} is in none of the charts")
    if not seen:
        problems.append("no chart names any boxes")
    for problem in problems:
        print(problem, file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
