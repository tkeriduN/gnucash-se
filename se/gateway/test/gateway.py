# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""A gateway to test: a directory of its own, a file of settings, and the
commands of gcse-gateway run against them. Only Python's standard library.
"""

import json
import os
import shutil
import signal
import subprocess
import tempfile
import threading
import time


class Gateway:
    """One gateway's settings and data, in a temporary directory."""

    def __init__(self, binary, public_url="http://127.0.0.1:8743"):
        self.binary = binary
        self.directory = tempfile.mkdtemp(prefix="gcse-gateway-")
        self.data = os.path.join(self.directory, "data")
        self.config = os.path.join(self.directory, "gateway.conf")
        self.public_url = public_url
        # A port that the system chooses: tests are run side by side.
        self.settings = {"data-dir": self.data, "public-url": public_url, "listen": "127.0.0.1:0"}
        self.postgres = {}
        self.book_hosts = {}
        self.process = None
        self.log = []          # What the gateway wrote to standard error, a line of JSON each.
        self.since = 0         # Where in the log the gateway that runs now began.
        self.log_lock = threading.Condition()
        self.write_config()

    def write_config(self, mode=0o600):
        lines = [f"{name} = {value}" for name, value in self.settings.items()]
        if self.postgres:
            lines.append("[postgres]")
            lines += [f"{name} = {value}" for name, value in self.postgres.items()]
        if self.book_hosts:
            lines.append("[book-hosts]")
            lines += [f"{name} = {value}" for name, value in self.book_hosts.items()]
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

    # --- The gateway as a running program ---------------------------------

    def start(self, *arguments, wait=True):
        """Start "gcse-gateway serve"; gives its first line, which says that
        it runs."""
        with self.log_lock:
            self.since = len(self.log)
        self.process = subprocess.Popen(
            [self.binary, "serve", "--config", self.config, *arguments],
            env=self.environment(),
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        self.reader = threading.Thread(target=self._read_log, args=(self.process,), daemon=True)
        self.reader.start()
        if not wait:
            return None
        line = self.process.stdout.readline()
        if not line:
            raise RuntimeError(f"the gateway ended with {self.process.wait(timeout=30)}: {self.log}")
        return json.loads(line)

    def _read_log(self, process):
        for line in process.stderr:
            try:
                entry = json.loads(line)
            except ValueError:
                entry = {"event": "text", "line": line.rstrip("\n")}
            with self.log_lock:
                self.log.append(entry)
                self.log_lock.notify_all()

    def wait_for(self, wanted, timeout=30, after=None):
        """The first line of the log that @a wanted says yes to, with its
        number; fails if none comes in time. Looked for from line number
        @a after on, or among what the gateway that runs now has written."""
        deadline = time.monotonic() + timeout
        with self.log_lock:
            after = self.since if after is None else after
            seen = after
            while True:
                for number in range(seen, len(self.log)):
                    if wanted(self.log[number]):
                        return number, self.log[number]
                seen = len(self.log)
                left = deadline - time.monotonic()
                if left <= 0:
                    raise AssertionError(f"not in the log after {timeout} s; the log: {self.log[after:]}")
                self.log_lock.wait(left)

    def wait_state(self, company, state, timeout=30, after=None):
        """The company's book host gets into this state."""
        return self.wait_for(
            lambda entry: entry.get("event") == "company"
            and entry.get("company") == company
            and entry.get("state") == state,
            timeout,
            after,
        )

    def states(self, company):
        """The states that the company's book host has been in, under the
        gateway that runs now (or ran last)."""
        with self.log_lock:
            return [entry["state"] for entry in self.log[self.since:]
                    if entry.get("event") == "company" and entry.get("company") == company]

    def _forget_process(self):
        # What it wrote last is read before the pipes are closed.
        self.reader.join(timeout=10)
        for pipe in (self.process.stdout, self.process.stderr):
            if pipe:
                pipe.close()
        self.process = None

    def stop(self, timeout=60):
        """Tell the gateway to stop, and wait for it; its exit code."""
        if self.process is None:
            return None
        self.process.send_signal(signal.SIGTERM)
        code = self.process.wait(timeout=timeout)
        self._forget_process()
        return code

    def kill(self):
        """End the gateway at once, as a crash would."""
        self.process.kill()
        self.process.wait(timeout=30)
        self._forget_process()

    def company_directory(self, company):
        return os.path.join(self.data, "companies", company["directory"])

    def socket_of(self, company):
        return os.path.join(self.data, "run", company["directory"] + ".sock")

    def close(self):
        if self.process is not None:
            if self.process.poll() is None:
                self.process.kill()
                self.process.wait(timeout=30)
            self._forget_process()
        shutil.rmtree(self.directory, ignore_errors=True)
