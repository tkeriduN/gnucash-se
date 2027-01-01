# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""A book host to test against: gcse-server as a process, and a client.

Only the standard library, so that the tests of the process run wherever
the server is built.
"""

import http.client
import json
import locale
import os
import shutil
import signal
import socket
import subprocess
import tempfile
import threading
import time

# The book hosts that the tests start check their registers against the
# books at every answer, and end if the two differ (se/core/gcse-core.cpp).
os.environ.setdefault("GCSE_CHECK_REGISTERS", "1")


def test_language():
    """Swedish where the system has it, as in the tests of the layers below."""
    if os.environ.get("GCSE_TEST_LANGUAGE") == "en":
        return "en"
    try:
        locale.setlocale(locale.LC_MESSAGES, "sv_SE.UTF-8")
        locale.setlocale(locale.LC_MESSAGES, "C")
        return "sv"
    except locale.Error:
        if os.environ.get("GCSE_REQUIRE_SV"):
            raise
        return "en"


LANGUAGE = test_language()


def psql(statement):
    subprocess.run(
        ["psql", "-q", "-h", "127.0.0.1", "-U", "postgres", "-v", "ON_ERROR_STOP=1", "-c", statement],
        check=True,
        timeout=60,
    )


class Answer:
    """What came back: the status, the headers and the body."""

    def __init__(self, status, headers, body):
        self.status = status
        self.headers = {name.lower(): value for name, value in headers}
        self.body = body
        self.json = None
        if body and "json" in self.headers.get("content-type", ""):
            self.json = json.loads(body)

    @property
    def code(self):
        return (self.json or {}).get("code")

    def __repr__(self):
        return f"<{self.status} {self.body[:300]!r}>"


class UnixConnection(http.client.HTTPConnection):
    def __init__(self, path, timeout=30):
        super().__init__("localhost", timeout=timeout)
        self._path = path

    def connect(self):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(self.timeout)
        self.sock.connect(self._path)


class BookHost:
    """One gcse-server and the directory its company lives in."""

    def __init__(self, binary, directory=None, postgres=False):
        self.binary = binary
        self.own_directory = directory is None
        self.directory = directory or tempfile.mkdtemp(prefix="gcse-server-")
        self.storage = f"sqlite3://{self.directory}/book.gnucash"
        self.database = None
        if postgres:
            # A new, empty database in the server that util/se/pg-env runs.
            self.database = f"gcse_{os.getpid()}_{time.monotonic_ns()}"
            psql(f"CREATE DATABASE {self.database} OWNER gnc")
            self.storage = f"{os.environ['GCSE_PG_URL']}/{self.database}"
        self.connection_file = os.path.join(self.directory, "connection.json")
        self.log_file = os.path.join(self.directory, "server.log")
        self.process = None
        self.ready = None
        self.url = None
        self.token = None
        self.socket_path = None
        self.company = None
        self.user = None  # Over the Unix socket: (user, role).
        self.web_root = None  # Set by make_web_root(): the web client is served.

    # --- the process ---------------------------------------------------

    def make_web_root(self, files=None):
        """A small web client for the book host to serve."""
        self.web_root = os.path.join(self.directory, "web")
        files = files or {
            "index.html": "<!doctype html><title>GnuCash SE</title><script src=/app.js></script>",
            "app.js": "document.title = 'ready';",
            "_app/immutable/chunk.abc123.js": "export const one = 1;",
        }
        for name, content in files.items():
            path = os.path.join(self.web_root, name)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "w", encoding="utf-8") as file:
                file.write(content)
        return self.web_root

    def environment(self, storage=True):
        environment = dict(os.environ)
        if storage:
            environment["GCSE_STORAGE_URI"] = self.storage
        else:
            environment.pop("GCSE_STORAGE_URI", None)
        return environment

    def run(self, *arguments, storage=True):
        """Run gcse-server to its end; (code, standard out, standard error)."""
        # Where the system has no Swedish, every company is an English one;
        # a test that names no language must not depend on which it is.
        if arguments and arguments[0] in ("create", "serve") and "--language" not in arguments:
            arguments = (*arguments, "--language", LANGUAGE)
        done = subprocess.run(
            [self.binary, *arguments],
            env=self.environment(storage),
            capture_output=True,
            text=True,
            timeout=120,
        )
        return done.returncode, done.stdout, done.stderr

    def create(self, name="Testbolaget AB", *arguments):
        code, out, error = self.run(
            "create", "--name", name, "--organisation-number", "556000-0000", *arguments
        )
        if code != 0:
            raise RuntimeError(f"create ended with {code}: {error}")
        return json.loads(out)

    def start(self, *arguments, listen="127.0.0.1:0", wait=True):
        """Start serving. Returns once the server says that it is ready."""
        command = [self.binary, "serve", "--listen", listen]
        if "--trust-headers" not in arguments:
            command += ["--connection-file", self.connection_file]
        elif os.path.exists(self.connection_file):
            os.unlink(self.connection_file)
        command += arguments
        if self.web_root:
            command += ["--web-root", self.web_root]
        if self.database and "--documents" not in arguments:
            # Beside books in SQLite there is a place for them by itself.
            command += ["--documents", os.path.join(self.directory, "documents")]
        if "--language" not in arguments:
            command += ["--language", LANGUAGE]
        self.log = open(self.log_file, "ab")
        self.process = subprocess.Popen(
            command, env=self.environment(), stdout=subprocess.PIPE, stderr=self.log
        )
        if not wait:
            return None
        line = self._read_line(60)
        if not line:
            code = self.process.wait(timeout=30)
            self.process = None
            raise RuntimeError(f"the server ended with {code}: {self.read_log()[-2000:]}")
        self.ready = json.loads(line)
        self.company = self.ready["company"]
        if listen.startswith("unix:"):
            self.socket_path = listen[5:]
        else:
            self.url = self.ready["url"]
        if os.path.exists(self.connection_file):
            with open(self.connection_file, encoding="utf-8") as file:
                self.token = json.load(file).get("token")
        return self.ready

    def _read_line(self, timeout):
        result = []
        reader = threading.Thread(
            target=lambda: result.append(self.process.stdout.readline()), daemon=True
        )
        reader.start()
        reader.join(timeout)
        return result[0].decode() if result and result[0] else None

    def stop(self, sig=signal.SIGTERM, timeout=30):
        """Send the signal and wait; the code that the process ended with."""
        if not self.process:
            return None
        self.process.send_signal(sig)
        code = self.process.wait(timeout=timeout)
        self.process.stdout.close()
        self.process = None
        self.log.close()
        return code

    def wait(self, timeout=30):
        code = self.process.wait(timeout=timeout)
        self.process.stdout.close()
        self.process = None
        self.log.close()
        return code

    def read_log(self):
        with open(self.log_file, encoding="utf-8", errors="replace") as file:
            return file.read()

    def close(self):
        if self.process:
            self.process.kill()
            self.process.wait()
            self.process.stdout.close()
            self.log.close()
            self.process = None
        if self.database:
            psql(f"DROP DATABASE IF EXISTS {self.database} WITH (FORCE)")
            self.database = None
        if self.own_directory:
            shutil.rmtree(self.directory, ignore_errors=True)

    # --- the client ----------------------------------------------------

    @property
    def port(self):
        return int(self.url.rsplit(":", 1)[1])

    @property
    def base(self):
        return f"/api/v1/companies/{self.company}"

    def connection(self, timeout=120):
        """A connection for one request. The longest request of the tests,
        a change of the edition of the chart of a company with books, takes
        half a minute under the address sanitizer on a machine that does
        other things as well."""
        if self.socket_path:
            return UnixConnection(self.socket_path, timeout)
        return http.client.HTTPConnection("127.0.0.1", self.port, timeout=timeout)

    def headers(self, extra=None, login=True):
        headers = {}
        if login and self.socket_path and self.user:
            headers["X-GCSE-User"], headers["X-GCSE-Role"] = self.user
        elif login and self.token:
            headers["Authorization"] = "Bearer " + self.token
        headers.update(extra or {})
        return headers

    def request(self, method, path, body=None, headers=None, login=True, connection=None, root=False):
        """One request. @a path is below the company unless it starts with
        /api, or @a root says that it is a path of the server itself."""
        if not root and not path.startswith("/api"):
            path = self.base + path
        headers = self.headers(headers, login)
        data = None
        if body is not None:
            data = body if isinstance(body, bytes) else json.dumps(body).encode()
            headers.setdefault("Content-Type", "application/json")
        own = connection is None
        connection = connection or self.connection()
        try:
            connection.request(method, path, body=data, headers=headers)
            response = connection.getresponse()
            return Answer(response.status, response.getheaders(), response.read())
        finally:
            if own:
                connection.close()

    def get(self, path, **arguments):
        return self.request("GET", path, **arguments)

    def file(self, path, method="GET", **arguments):
        """A file of the web client: no login, the path as it is."""
        return self.request(method, path, login=False, root=True, **arguments)

    def post(self, path, body=None, **arguments):
        return self.request("POST", path, body={} if body is None else body, **arguments)

    def raw(self, data, timeout=10, half_close=False):
        """Send bytes as they are and read until the server closes."""
        if self.socket_path:
            sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            sock.settimeout(timeout)
            sock.connect(self.socket_path)
        else:
            sock = socket.create_connection(("127.0.0.1", self.port), timeout=timeout)
        try:
            try:
                sock.sendall(data)
                if half_close:
                    sock.shutdown(socket.SHUT_WR)
            except (BrokenPipeError, ConnectionResetError):
                pass  # Refused before all of it was sent; the answer is there.
            received = b""
            while True:
                try:
                    part = sock.recv(65536)
                except (socket.timeout, ConnectionResetError):
                    break
                if not part:
                    break
                received += part
            return received
        finally:
            sock.close()

    def events(self, last_event_id=None, timeout=10, client=None):
        """Open the stream of events; an EventStream to read from. With
        @a client the listener is a window that is here."""
        connection = self.connection(timeout)
        headers = self.headers({"Accept": "text/event-stream"})
        if last_event_id is not None:
            headers["Last-Event-ID"] = last_event_id
        connection.request("GET", self.base + "/events" + ("?client=" + client if client else ""),
                           headers=headers)
        return EventStream(connection, connection.getresponse())


class EventStream:
    """Server-sent events, read one at a time."""

    def __init__(self, connection, response):
        self.connection = connection
        self.response = response
        self.status = response.status
        self.headers = {name.lower(): value for name, value in response.getheaders()}
        self.last_id = None

    def next(self):
        """The next block: {"event", "id", "data", "comment"}; None at the end."""
        block = {}
        while True:
            try:
                line = self.response.readline()
            except (socket.timeout, TimeoutError):
                raise TimeoutError("no event came")
            except (ConnectionResetError, http.client.IncompleteRead):
                return None
            if not line:
                return None
            line = line.decode().rstrip("\n")
            if line == "":
                if block:
                    if "id" in block:
                        self.last_id = block["id"]
                    return block
                continue
            if line.startswith(":"):
                block["comment"] = line[1:].strip()
                continue
            name, _, value = line.partition(":")
            block[name] = value.lstrip(" ")

    def next_event(self, deadline=10):
        """The next block that is an event, past heartbeats and bare ids."""
        end = time.monotonic() + deadline
        while time.monotonic() < end:
            block = self.next()
            if block is None or "event" in block:
                return block
        raise TimeoutError("no event came")

    def close(self):
        # The response holds the socket too: without this the server is
        # not told that nobody listens any more.
        self.response.close()
        self.connection.close()
