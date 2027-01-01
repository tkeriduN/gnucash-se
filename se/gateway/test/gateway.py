# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""A gateway to test: a directory of its own, a file of settings, and the
commands of gcse-gateway run against them. Only Python's standard library.
"""

import http.client
import json
import os
import re
import shutil
import signal
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "server", "test"))
from bookhost import Answer, EventStream  # noqa: E402


def token_of(link):
    """The token of a link to choose a password with."""
    return re.fullmatch(r".*/#set-password=([0-9a-f]{64})", link).group(1)


def control_rows(gateway, statement):
    """Rows of the gateway's control database, where its settings say that
    it is: the file in the data directory, or a database on the server of
    the tests (util/se/pg-env), which is read as the server's own user."""
    name = gateway.postgres.get("control-database")
    if name:
        done = subprocess.run(
            ["psql", "-q", "-h", gateway.postgres.get("host", "127.0.0.1"), "-U", "postgres", "-d", name,
             "-v", "ON_ERROR_STOP=1", "-At", "-F", "\x1f", "-c", statement],
            check=True, capture_output=True, text=True, timeout=60)
        return [tuple(line.split("\x1f")) for line in done.stdout.splitlines()]
    database = sqlite3.connect(f"file:{gateway.data}/control.sqlite?mode=ro", uri=True)
    try:
        return database.execute(statement).fetchall()
    finally:
        database.close()


def audit_rows(gateway, action=None):
    """The entries of the gateway's own log of who did what, oldest first:
    (action, actor, target, detail, login, request id, company)."""
    rows = control_rows(
        gateway,
        "SELECT action, actor, target, detail, login, request_id, COALESCE(company_id, '')"
        " FROM audit_log ORDER BY id")
    return [row for row in rows if action is None or row[0] == action]


class Browser:
    """What a browser keeps and sends: the cookie, the page's origin and
    the value against requests from other sites. Every secret that it
    comes by is put in @a secrets, for a test to look for in the logs."""

    def __init__(self, port, secrets=None, origin=None, host=None):
        self.port = port
        self.secrets = secrets if secrets is not None else set()
        self.origin = origin or f"http://127.0.0.1:{port}"
        self.host = host
        self.cookie = None
        self.csrf = None

    def call(self, method, path, body=None, headers=None, cookie=True, origin=True, csrf=True, raw=None):
        sent = {}
        if self.host:
            sent["Host"] = self.host
        if origin:
            sent["Origin"] = self.origin if origin is True else origin
        if cookie is True:
            cookie = self.cookie
        if cookie:
            sent["Cookie"] = cookie
        if csrf and self.csrf and method not in ("GET", "HEAD"):
            sent["X-GCSE-CSRF"] = self.csrf if csrf is True else csrf
        data = raw
        if body is not None:
            data = json.dumps(body).encode()
        if data is not None:
            sent["Content-Type"] = "application/json"
        sent.update(headers or {})
        sent = {name: value for name, value in sent.items() if value is not None}
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=120)
        try:
            connection.request(method, "/api/v1" + path, body=data, headers=sent)
            response = connection.getresponse()
            return Answer(response.status, response.getheaders(), response.read())
        finally:
            connection.close()

    def sign_in(self, username, password, **how):
        answer = self.call("POST", "/session", {"username": username, "password": password}, **how)
        if answer.status == 201:
            self.cookie = answer.headers["set-cookie"].split(";")[0]
            self.csrf = answer.json["csrf_token"]
            self.secrets.update((self.cookie.split("=", 1)[1], self.csrf))
        return answer

    def events(self, company):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=30)
        connection.request("GET", f"/api/v1/companies/{company['id']}/events",
                           headers={"Cookie": self.cookie, "Accept": "text/event-stream"})
        return EventStream(connection, connection.getresponse())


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
        self.pdf = {}
        self.mail = {}
        self.sign_in = {}
        self.trusted_proxy = {}
        self.local = {}
        self.quotas = {}
        self.registration = {}
        self.server_mail = {}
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
        if self.pdf:
            lines.append("[pdf]")
            lines += [f"{name} = {value}" for name, value in self.pdf.items()]
        if self.mail:
            lines.append("[mail]")
            lines += [f"{name} = {value}" for name, value in self.mail.items()]
        if self.sign_in:
            lines.append("[sign-in]")
            lines += [f"{name} = {value}" for name, value in self.sign_in.items()]
        if self.trusted_proxy:
            lines.append("[trusted-proxy]")
            lines += [f"{name} = {value}" for name, value in self.trusted_proxy.items()]
        if self.local:
            lines.append("[local]")
            lines += [f"{name} = {value}" for name, value in self.local.items()]
        for section, settings in (("quotas", self.quotas), ("registration", self.registration),
                                  ("server-mail", self.server_mail)):
            if settings:
                lines.append(f"[{section}]")
                lines += [f"{name} = {value}" for name, value in settings.items()]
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
        if self.postgres.get("control-database"):
            dumped = subprocess.run(
                ["pg_dump", "-h", self.postgres.get("host", "127.0.0.1"), "-U", "postgres", "--inserts",
                 self.postgres["control-database"]],
                capture_output=True, timeout=120)
            # A database that is not there holds nothing; anything else that
            # goes wrong must not pass for "nothing was found".
            if dumped.returncode != 0 and b"does not exist" not in dumped.stderr:
                raise AssertionError("pg_dump: " + dumped.stderr.decode("utf-8", "replace"))
            found = dumped.stdout if dumped.returncode == 0 else b""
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
        # By the random end of the directory's name.
        return os.path.join(self.data, "run", company["directory"][-12:] + ".sock")

    def close(self):
        if self.process is not None:
            if self.process.poll() is None:
                self.process.kill()
                self.process.wait(timeout=30)
            self._forget_process()
        shutil.rmtree(self.directory, ignore_errors=True)
