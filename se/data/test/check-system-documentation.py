#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2027 Isak Adamssvärd
"""Hold the texts of the system documentation
(se/data/system-documentation/texts.json) against themselves: Swedish and
English have the same texts, no text is empty, a text has the same places to
fill in ({name}) in both languages, the sections are the ones that the book
host writes, and every rule has an id of its own, a title and something to
say."""

import json
import pathlib
import re
import sys

SECTIONS = ["system", "chart", "use", "parts", "vouchers", "trail", "rules", "archive", "paper",
            "history", "other"]
# What the book host can fill in, wherever it stands.
PLACES = {"company", "chart", "day", "month", "account", "layout", "types", "number", "format",
          "first", "rules", "rate", "amount", "settlement", "vat_rounding", "result", "equity"}
PLACE = re.compile(r"\{([^{}]*)\}")


def compare(one, other, where, problems):
    """The same shape, and the same places in every text."""
    if isinstance(one, dict):
        if not isinstance(other, dict) or set(one) != set(other):
            problems.append(f"{where}: the two languages do not have the same texts")
            return
        for key in one:
            compare(one[key], other[key], f"{where}/{key}", problems)
    elif isinstance(one, list):
        if not isinstance(other, list) or len(one) != len(other):
            problems.append(f"{where}: the two languages do not have as many texts")
            return
        for index, (a, b) in enumerate(zip(one, other)):
            compare(a, b, f"{where}/{index}", problems)
    elif isinstance(one, str) and isinstance(other, str):
        for text in (one, other):
            if not text.strip():
                problems.append(f"{where}: an empty text")
            if "\u00a0" in text or "\t" in text or "\n" in text:
                problems.append(f"{where}: a text is one line of plain characters")
        places = sorted(PLACE.findall(one))
        if places != sorted(PLACE.findall(other)):
            problems.append(f"{where}: the places to fill in differ between the languages")
        for place in places:
            if place not in PLACES:
                problems.append(f"{where}: nothing fills in {{{place}}}")
        if one.count("{") != len(places) or one.count("}") != len(places):
            problems.append(f"{where}: a brace that is not a place to fill in")
    else:
        problems.append(f"{where}: neither a text, a list nor an object in both languages")


def main():
    directory = pathlib.Path(sys.argv[1])
    texts = json.loads((directory / "system-documentation" / "texts.json").read_text("utf-8"))
    problems = []
    if set(texts) != {"//", "sv", "en"}:
        problems.append("the file has a comment, sv and en, and nothing else")
        print("\n".join(problems))
        return 1
    compare(texts["sv"], texts["en"], "", problems)
    for language in ("sv", "en"):
        of = texts[language]
        if list(of.get("sections", {})) != SECTIONS:
            problems.append(f"{language}: the sections are {', '.join(SECTIONS)}, in that order")
        for section, said in of.get("sections", {}).items():
            for needed in ("title", "basis"):
                if needed not in said:
                    problems.append(f"{language}/sections/{section}: no {needed}")
        seen = set()
        for rule in of.get("rules", []):
            if set(rule) != {"id", "title", "text"} or not rule["text"]:
                problems.append(f"{language}/rules: a rule has an id, a title and a text")
                continue
            if not re.fullmatch(r"[a-z][a-z-]*", rule["id"]) or rule["id"] in seen:
                problems.append(f"{language}/rules: {rule['id']} is not an id of its own")
            seen.add(rule["id"])
    if [rule["id"] for rule in texts["sv"]["rules"]] != [rule["id"] for rule in texts["en"]["rules"]]:
        problems.append("the rules are not the same ones in both languages")
    for problem in problems:
        print(problem)
    print(f"{len(texts['sv']['rules'])} rules, {len(SECTIONS)} sections, {len(problems)} problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
