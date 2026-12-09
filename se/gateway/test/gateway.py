# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""A gateway to test: a directory of its own, a file of settings, and the
commands of gcse-gateway run against them. Only Python's standard library.
"""

import json
import os
import shutil
import subprocess
import tempfile


class Gateway:
    """One gateway's settings and data, in a temporary directory."""

    def __init__(self, binary, public_url="http://127.0.0.1:8743"):
        self.binary = binary
        self.directory = tempfile.mkdtemp(prefix="gcse-gateway-")
        self.data = os.path.join(self.directory, "data")
        self.config = os.path.join(self.directory, "gateway.conf")
        self.public_url = public_url
        self.settings = {"data-dir": self.data, "public-url": public_url}
        self.postgres = {}
        self.write_config()

    def write_config(self, mode=0o600):
        lines = [f"{name} = {value}" for name, value in self.settings.items()]
        if self.postgres:
            lines.append("[postgres]")
            lines += [f"{name} = {value}" for name, value in self.postgres.items()]
        if os.path.exists(self.config):
            os.remove(self.config)
        with open(os.open(self.config, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "w") as file:
            file.write("# The settings of a gateway under test.\n" + "\n".join(lines) + "\n")
        os.chmod(self.config, mode)

    def environment(self, allow_root=True):
        environment = dict(os.environ)
        environment.pop("GCSE_GATEWAY_CONFIG", None)
        environment.pop("GCSE_GATEWAY_ALLOW_ROOT", None)
        # In the container that the tests run in, root is the only user.
        if allow_root and os.geteuid() == 0:
            environment["GCSE_GATEWAY_ALLOW_ROOT"] = "yes"
        return environment

    def run(self, *arguments, config=True, allow_root=True, environment=None):
        """Run gcse-gateway to its end; (code, standard out, standard error)."""
        command = [self.binary, *arguments]
        if config:
            command += ["--config", self.config]
        done = subprocess.run(
            command,
            env={**self.environment(allow_root), **(environment or {})},
            capture_output=True,
            text=True,
            timeout=120,
        )
        return done.returncode, done.stdout, done.stderr

    def json(self, *arguments):
        """A command that is expected to work, and what it says as JSON."""
        code, out, error = self.run(*arguments, "--json")
        if code != 0:
            raise RuntimeError(f"gcse-gateway {' '.join(arguments)} ended with {code}: {error}")
        return json.loads(out)

    def init(self, organisation="Testbyrån AB"):
        return self.json("init", "--organisation", organisation)

    def stored(self):
        """Everything in the files of the control database, as bytes: to
        look for what must not be there."""
        found = b""
        for name in sorted(os.listdir(self.data)):
            if name.startswith("control.sqlite"):
                with open(os.path.join(self.data, name), "rb") as file:
                    found += file.read()
        return found

    def close(self):
        shutil.rmtree(self.directory, ignore_errors=True)
