#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""What gcse-gateway is linked with, and that it runs.

    test-links.py PATH/TO/gcse-gateway

The gateway must not have the engine in it: not the shared libraries of
GnuCash, not Guile, not libdbi, and not the command layer, which is linked
statically where it is used and so is looked for by its names. Exits with 77
(skipped) where there is no tool to read the program with.
"""

import json
import re
import shutil
import subprocess
import sys
import unittest

BINARY = ""

# A library with one of these in its name is the engine or comes with it.
FORBIDDEN = ("libgnc", "libgnucash", "libguile", "libdbi", "libgcse-core")
# Names that only the command layer and the engine define.
FORBIDDEN_NAMES = ("gcse::Company::", "gnc_se_", "qof_session_", "xaccMallocTransaction")


def needed(binary):
    """The shared libraries that the program asks for, by name."""
    for tool, pattern in (
        (["readelf", "-d"], r"\(NEEDED\).*\[(.+)\]"),
        (["objdump", "-p"], r"^\s*NEEDED\s+(\S+)"),
    ):
        if shutil.which(tool[0]):
            out = subprocess.run(tool + [binary], capture_output=True, text=True, check=True).stdout
            return re.findall(pattern, out, flags=re.MULTILINE)
    return None


class TheProgram(unittest.TestCase):
    def test_it_is_linked_with_nothing_of_the_engine(self):
        libraries = needed(BINARY)
        if libraries is None:
            self.skipTest("neither readelf nor objdump is here")
        self.assertTrue(libraries, "a program with no libraries at all is not the one meant")
        for library in libraries:
            for part in FORBIDDEN:
                self.assertNotIn(part, library, f"gcse-gateway is linked with {library}")
        # What it is there for is linked.
        for wanted in ("libsodium", "libsqlite3", "libpq", "libcurl"):
            self.assertTrue(
                any(wanted in library for library in libraries), f"{wanted} is not linked: {libraries}"
            )

    def test_it_has_none_of_the_command_layer_in_it(self):
        if not shutil.which("nm"):
            self.skipTest("nm is not here")
        listed = subprocess.run(
            ["nm", "-C", "--defined-only", BINARY], capture_output=True, text=True
        )
        if listed.returncode != 0 or not listed.stdout.strip():
            self.skipTest("the program has no symbols to read")
        for name in FORBIDDEN_NAMES:
            self.assertNotIn(name, listed.stdout, f"gcse-gateway defines {name}")

    def test_it_says_what_it_is(self):
        said = subprocess.run([BINARY, "--version", "--json"], capture_output=True, text=True)
        self.assertEqual(said.returncode, 0, said.stderr)
        about = json.loads(said.stdout)
        self.assertEqual(about["name"], "gcse-gateway")
        self.assertRegex(about["version"], r"^\d+\.\d+")
        for library in ("libsodium", "sqlite", "libpq", "libcurl"):
            self.assertTrue(about["libraries"][library], library)

    def test_what_it_does_not_know_is_a_mistake_in_how_it_was_called(self):
        for arguments in (["--no-such-option"], ["no-such-command"], []):
            said = subprocess.run([BINARY] + arguments, capture_output=True, text=True)
            self.assertEqual(said.returncode, 2, (arguments, said.stderr))
            self.assertEqual(said.stdout, "")
            self.assertIn("gcse-gateway", said.stderr)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit("usage: test-links.py PATH/TO/gcse-gateway")
    BINARY = sys.argv.pop(1)
    if needed(BINARY) is None and not shutil.which("nm"):
        sys.exit(77)
    unittest.main(verbosity=2)
