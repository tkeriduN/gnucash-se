#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""The gateway on a person's own machine (profile = local), a company as
one file, and the program that starts it all.

    test-local.py PATH/TO/gcse-gateway PATH/TO/gcse-server PATH/TO/gcse-desktop

Only Python's standard library; its tarfile is the other program that
reads and writes the backups. Design:
docs/design/23-local-mode-and-packages.md, section 3.
"""

import hashlib
import http.client
import io
import json
import os
import pwd
import re
import shutil
import signal
import socket
import sqlite3
import stat
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "server", "test"))
from gateway import Browser, Gateway, audit_rows  # noqa: E402
from bookhost import LANGUAGE, Answer  # noqa: E402

BINARY = ""
BOOK_HOST = ""
DESKTOP = ""
FAKE = os.path.join(HERE, "fake-book-host.py")


def wait_until(condition, timeout=10):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if condition():
            return True
        time.sleep(0.05)
    return condition()


def ended(pid):
    """The process is no more; or nothing but its exit code is left of it,
    for a parent that never asks (in a container, nobody adopts it)."""
    try:
        with open(f"/proc/{pid}/stat") as file:
            return file.read().rsplit(")", 1)[1].split()[0] == "Z"
    except OSError:
        return True


def as_another_user(port, path="/api/v1/server"):
    """What a program of another user of this machine is answered, as
    (status, body). None where the test cannot be one: that takes root."""
    if os.geteuid() != 0:
        return None
    program = ("import http.client, sys\n"
               "one = http.client.HTTPConnection('127.0.0.1', int(sys.argv[1]), timeout=20)\n"
               "one.request('GET', sys.argv[2])\n"
               "answer = one.getresponse()\n"
               "print(answer.status, answer.read().decode('utf-8', 'replace'))\n")

    def other():
        os.setgroups([])
        os.setgid(65534)
        os.setuid(65534)

    try:
        done = subprocess.run([sys.executable, "-I", "-c", program, str(port), path], preexec_fn=other,
                              capture_output=True, timeout=60, cwd="/")
    except (OSError, subprocess.SubprocessError):
        return None
    if done.returncode != 0:
        return None
    status, _, body = done.stdout.decode("utf-8", "replace").partition(" ")
    return int(status), body


def members_of(path):
    """What Python's tarfile finds in the archive: (name, bytes) in order."""
    with tarfile.open(path, "r:") as archive:
        return [(member, archive.extractfile(member).read() if member.isfile() else b"") for member in archive]


def write_archive(path, members):
    """An archive of (name, bytes) or ready-made TarInfo, as Python writes
    them."""
    with tarfile.open(path, "w", format=tarfile.USTAR_FORMAT) as archive:
        for member in members:
            if isinstance(member, tarfile.TarInfo):
                archive.addfile(member)
                continue
            name, content = member
            info = tarfile.TarInfo(name)
            info.size = len(content)
            info.mode = 0o600
            archive.addfile(info, io.BytesIO(content))


class Local(unittest.TestCase):
    """A gateway for this machine alone, and the browser of its user."""

    server_binary = None
    quit_after = 0

    def setUp(self):
        self.gateway = Gateway(BINARY)
        self.addCleanup(self.gateway.close)
        gateway = self.gateway
        del gateway.settings["public-url"]
        gateway.settings.update({"profile": "local", "server-binary": self.server_binary or BOOK_HOST})
        gateway.book_hosts = {"first-backoff-ms": 50, "stop-timeout-ms": 5000, "start-timeout-ms": 120000}
        self.backups = os.path.join(gateway.directory, "kopior")
        gateway.local = {"quit-after-ms": self.quit_after, "backup-dir": self.backups}
        gateway.write_config()
        gateway.json("init")
        self.port = None

    def start(self):
        ready = self.gateway.start()
        self.port = int(ready["url"].rsplit(":", 1)[1])
        return ready

    def running(self):
        with open(os.path.join(self.gateway.data, "run", "local.json")) as file:
            return json.load(file)

    def ask_code(self, secret=None, headers=None):
        sent = {"Content-Length": "0", **(headers or {})}
        if secret is not False:
            sent["Authorization"] = "Bearer " + (secret or self.running()["secret"])
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=30)
        try:
            connection.request("POST", "/api/v1/local/codes", headers=sent)
            response = connection.getresponse()
            return Answer(response.status, response.getheaders(), response.read())
        finally:
            connection.close()

    def enter(self):
        """A browser that the program opened: let in with a code."""
        code = self.ask_code()
        self.assertEqual(code.status, 201, code)
        browser = Browser(self.port)
        answer = browser.call("POST", "/session", {"code": code.json["code"]})
        self.assertEqual(answer.status, 201, answer)
        browser.cookie = answer.headers["set-cookie"].split(";")[0]
        browser.csrf = answer.json["csrf_token"]
        return browser

    def make(self, browser, name="Provbolaget AB"):
        made = browser.call("POST", "/companies", {"name": name, "language": LANGUAGE},
                            headers={"Idempotency-Key": "ny-" + hashlib.sha256(name.encode()).hexdigest()[:12]})
        self.assertEqual(made.status, 201, made)
        return made.json

    def open(self, browser, company, timeout=120):
        deadline = time.monotonic() + timeout
        while True:
            answer = browser.call("GET", f"/companies/{company['id']}/accounts")
            if answer.code != "company.loading" or time.monotonic() > deadline:
                return answer
            time.sleep(0.05)

    def directories(self):
        return sorted(os.listdir(os.path.join(self.gateway.data, "companies")))

    def errors(self):
        """What the gateway wrote of things that went wrong: for the message
        of a test that fails."""
        with self.gateway.log_lock:
            return [entry for entry in self.gateway.log if entry.get("event") == "error"]


class Settings(unittest.TestCase):
    """What the settings of a machine of one's own may say."""

    def refused(self, change, section=None):
        gateway = Gateway(BINARY)
        self.addCleanup(gateway.close)
        del gateway.settings["public-url"]
        gateway.settings["profile"] = "local"
        change(gateway)
        gateway.write_config()
        code, _, error = gateway.run("init")
        self.assertEqual(code, 1, error)
        self.assertIn("config.invalid", error)
        return error

    def test_only_this_machine_and_only_files(self):
        self.refused(lambda gateway: gateway.settings.update({"public-url": "https://bok.example.se"}))
        self.refused(lambda gateway: setattr(gateway, "postgres", {"host": "localhost", "user": "gcse"}))
        self.refused(lambda gateway: setattr(gateway, "trusted_proxy",
                                             {"addresses": "127.0.0.1", "user-header": "Remote-User"}))
        self.refused(lambda gateway: gateway.settings.update({"profile": "desktop"}))

    def test_the_section_is_for_the_profile(self):
        gateway = Gateway(BINARY)
        self.addCleanup(gateway.close)
        gateway.local = {"quit-after-ms": 1000}
        gateway.write_config()
        code, _, error = gateway.run("init", "--organisation", "Testbyrån AB")
        self.assertEqual(code, 1)
        self.assertIn("[local] is for profile = local", error)
        # And so is naming the one user when the server is set up.
        gateway.local = {}
        gateway.write_config()
        code, _, error = gateway.run("init", "--organisation", "Testbyrån AB",
                                     "--display-name", "Åke Öberg")
        self.assertEqual(code, 2, error)
        self.assertIn("--display-name is for profile = local", error)
        self.assertFalse(os.path.exists(os.path.join(gateway.data, "control.sqlite")))

    def test_the_one_user_is_called_what_the_program_is_told(self):
        gateway = Gateway(BINARY)
        self.addCleanup(gateway.close)
        gateway.settings["profile"] = "local"
        gateway.settings.pop("public-url", None)
        gateway.local = {"user": "ake"}
        gateway.write_config()
        gateway.json("init", "--display-name", "Åke Öberg")
        users = gateway.json("user", "list")
        self.assertEqual([(user["username"], user["display_name"], user["administrator"])
                          for user in users["items"]], [("ake", "Åke Öberg", True)])

    def test_a_server_has_nothing_of_it(self):
        gateway = Gateway(BINARY)
        self.addCleanup(gateway.close)
        gateway.settings["server-binary"] = FAKE
        gateway.write_config()
        gateway.init()
        gateway.json("user", "add", "anna", "--admin")
        key = gateway.json("key", "add", "anna")["token"]
        port = int(gateway.start()["url"].rsplit(":", 1)[1])

        def call(method, path, headers=None, body=None):
            connection = http.client.HTTPConnection("127.0.0.1", port, timeout=30)
            try:
                connection.request(method, "/api/v1" + path, body=body, headers=headers or {})
                response = connection.getresponse()
                return Answer(response.status, response.getheaders(), response.read())
            finally:
                connection.close()

        self.assertEqual(call("GET", "/server").json["profile"], "server")
        self.assertEqual(call("POST", "/local/codes", {"Authorization": "Bearer " + "0" * 64}).status, 404)
        for path in ("/local", "/local/backups"):
            self.assertEqual(call("GET", path, {"Authorization": "Bearer " + key}).status, 404)
        self.assertFalse(os.path.exists(os.path.join(gateway.data, "run", "local.json")))
        self.assertEqual(gateway.stop(), 0)


class LetIn(Local):
    """Nobody is asked who they are, and nobody else gets in."""

    server_binary = FAKE

    def test_a_browser_is_let_in_with_a_code_once(self):
        self.start()
        running = self.running()
        path = os.path.join(self.gateway.data, "run", "local.json")
        self.assertEqual(stat.S_IMODE(os.stat(path).st_mode), 0o600)
        self.assertEqual(running["url"], f"http://127.0.0.1:{self.port}")
        self.assertEqual(running["pid"], self.gateway.process.pid)
        self.assertRegex(running["secret"], r"^[0-9a-f]{64}$")

        # The server says what it is, and that nobody types a password here.
        browser = Browser(self.port)
        about = browser.call("GET", "/server").json
        self.assertEqual((about["profile"], about["sign_in"]), ("local", ["code"]))
        self.assertEqual(browser.call("GET", "/session").status, 401)
        refused = browser.call("POST", "/session", {"username": "local", "password": "ett-långt-lösenord"})
        self.assertEqual((refused.status, refused.code), (404, "session.unavailable"))
        self.assertEqual(browser.call("POST", "/password-link", {"token": "0" * 64, "password": "x" * 20}).status, 404)

        # A code is for the one that has the secret, and not for a page.
        self.assertEqual(self.ask_code(secret=False).status, 401)
        self.assertEqual(self.ask_code(secret="0" * 64).status, 401)
        self.assertEqual(self.ask_code(headers={"Origin": f"http://127.0.0.1:{self.port}"}).status, 401)
        self.assertEqual(self.ask_code(headers={"Cookie": "gcse_session=x"}).status, 401)
        guessed = browser.call("POST", "/session", {"code": "0" * 32})
        self.assertEqual((guessed.status, guessed.code), (401, "session.code-invalid"))

        code = self.ask_code()
        self.assertEqual(code.status, 201, code)
        self.assertRegex(code.json["code"], r"^[0-9a-f]{32}$")
        # Not from another site's page.
        elsewhere = Browser(self.port, origin="https://annan.example.se")
        self.assertEqual(elsewhere.call("POST", "/session", {"code": code.json["code"]}).status, 403)
        answer = browser.call("POST", "/session", {"code": code.json["code"]})
        self.assertEqual(answer.status, 201, answer)
        self.assertEqual((answer.json["user"], answer.json["via"]), ("local", "local"))
        self.assertIn("HttpOnly", answer.headers["set-cookie"])
        again = Browser(self.port).call("POST", "/session", {"code": code.json["code"]})
        self.assertEqual((again.status, again.code), (401, "session.code-invalid"))

        browser.cookie = answer.headers["set-cookie"].split(";")[0]
        browser.csrf = answer.json["csrf_token"]
        session = browser.call("GET", "/session")
        self.assertEqual(session.status, 200)
        self.assertIn("companies.create", session.json["permissions"])
        where = browser.call("GET", "/local")
        self.assertEqual(where.status, 200, where)
        self.assertEqual(where.json["data_dir"], self.gateway.data)
        self.assertEqual(where.json["backup_dir"], self.backups)

        # What is the machine's own is for its user in a browser: not for a key.
        key = self.gateway.json("key", "add", "local")["token"]
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=30)
        connection.request("GET", "/api/v1/local", headers={"Authorization": "Bearer " + key})
        self.assertEqual(connection.getresponse().status, 403)
        connection.close()

        self.assertEqual(self.gateway.stop(), 0)
        self.assertFalse(os.path.exists(path))
        # Neither the secret nor a code is in what the gateway wrote.
        written = json.dumps(self.gateway.log)
        for secret in (running["secret"], code.json["code"], browser.cookie.split("=", 1)[1]):
            self.assertNotIn(secret, written)
        self.assertNotIn(running["secret"].encode(), self.gateway.stored())

    def test_only_the_user_of_the_program_is_let_in(self):
        self.start()
        browser = self.enter()
        self.assertEqual(browser.call("GET", "/local").status, 200)
        # The page is opened at the address that is listened on, and by no
        # other name of this machine.
        named = Browser(self.port, host=f"localhost:{self.port}", origin=f"http://localhost:{self.port}")
        refused = named.call("GET", "/server")
        self.assertEqual((refused.status, refused.code), (400, "request.host"))
        # A program of another user of the machine gets nothing: not what
        # the server says of itself, not a page, and nothing for a cookie
        # that it came by.
        tried = False
        for path in ("/api/v1/server", "/", "/api/v1/session"):
            answered = as_another_user(self.port, path)
            if answered is None:
                continue
            tried = True
            self.assertEqual(answered[0], 403, (path, answered))
            self.assertIn("request.other-user", answered[1])
        if not tried:
            print("test-local: not run as root, so not tried as another user of the machine", file=sys.stderr)
        # What was let in ends with the program: the cookie is of no use
        # to whatever listens there next.
        self.assertEqual(self.gateway.stop(), 0)
        self.start()
        again = Browser(self.port)
        again.cookie, again.csrf = browser.cookie, browser.csrf
        self.assertEqual(again.call("GET", "/session").status, 401)
        self.assertEqual(self.gateway.stop(), 0)
        # Where it is said that the machine has one user, nobody is asked
        # whose the program at the other end is.
        self.gateway.local["own-user-only"] = "no"
        self.gateway.write_config()
        self.start()
        answered = as_another_user(self.port)
        if answered is not None:
            self.assertEqual(answered[0], 200, answered)
        self.assertEqual(self.enter().call("GET", "/local").status, 200)
        self.assertEqual(self.gateway.stop(), 0)
        self.gateway.local["own-user-only"] = "maybe"
        self.gateway.write_config()
        code, _, error = self.gateway.run("user", "list")
        self.assertEqual(code, 1)
        self.assertIn("yes or no", error)

    def test_the_port_of_last_time_or_another(self):
        taken = socket.socket()
        self.addCleanup(taken.close)
        taken.bind(("127.0.0.1", 0))
        taken.listen(1)
        self.gateway.settings["listen"] = f"127.0.0.1:{taken.getsockname()[1]}"
        self.gateway.write_config()
        self.start()
        self.assertNotEqual(self.port, taken.getsockname()[1])
        self.assertEqual(self.running()["url"], f"http://127.0.0.1:{self.port}")
        # It is opened where it listens: a page from there is its own.
        self.assertEqual(self.enter().call("GET", "/local").status, 200)
        self.assertEqual(self.gateway.stop(), 0)

    def test_it_ends_from_the_page(self):
        self.start()
        browser = self.enter()
        self.assertEqual(browser.call("GET", "/local/quit").status, 405)
        # Not without the value against requests from other sites.
        self.assertEqual(browser.call("POST", "/local/quit", csrf=False).status, 403)
        self.assertEqual(browser.call("POST", "/local/quit").status, 202)
        self.assertEqual(self.gateway.process.wait(timeout=30), 0)
        self.assertFalse(os.path.exists(os.path.join(self.gateway.data, "run", "local.json")))


class EndsByItself(Local):
    """When nobody has a window open, the program ends."""

    server_binary = FAKE
    quit_after = 1500

    def test_it_ends_when_nobody_has_asked_for_a_while(self):
        began = time.monotonic()
        self.start()
        self.assertEqual(self.gateway.process.wait(timeout=30), 0)
        self.assertGreaterEqual(time.monotonic() - began, 1.4)
        self.gateway.wait_for(lambda entry: entry.get("event") == "quitting")
        self.assertFalse(os.path.exists(os.path.join(self.gateway.data, "run", "local.json")))

    def test_a_page_that_asks_keeps_it(self):
        self.start()
        browser = self.enter()
        for _ in range(8):
            time.sleep(0.5)
            self.assertEqual(browser.call("GET", "/companies").status, 200)
        self.assertIsNone(self.gateway.process.poll())
        self.assertEqual(self.gateway.process.wait(timeout=30), 0)

    def test_a_window_on_a_company_keeps_it(self):
        company = self.gateway.json("company", "add", "--name", "Provbolaget AB", "--administrator", "local",
                                    "--language", LANGUAGE)
        self.start()
        browser = self.enter()
        deadline = time.monotonic() + 60
        while True:
            stream = browser.events(company)
            if stream.status == 200 or time.monotonic() > deadline:
                break
            stream.close()
            time.sleep(0.05)
        self.addCleanup(stream.close)
        self.assertEqual(stream.status, 200)
        time.sleep(4)
        self.assertIsNone(self.gateway.process.poll())
        stream.close()
        self.assertEqual(self.gateway.process.wait(timeout=30), 0)
        # Its book host was stopped in good order with it.
        database = sqlite3.connect(os.path.join(self.gateway.data, "control.sqlite"))
        self.addCleanup(database.close)
        self.assertEqual(database.execute("SELECT clean_stop FROM companies").fetchall(), [(1,)])


class Companies(Local):
    """Companies on the disk, out to a file and back."""

    def document(self, browser, company, name, content):
        made = browser.call("POST", f"/companies/{company['id']}/documents?name={name}", raw=content,
                            headers={"Content-Type": "text/plain"})
        self.assertEqual(made.status, 201, made)
        return made.json

    def test_a_company_is_named_on_the_disk_and_rests_until_it_is_opened(self):
        self.start()
        browser = self.enter()
        company = self.make(browser, "Åkes Bygg & Måleri AB")
        (directory,) = self.directories()
        self.assertRegex(directory, r"^Akes-Bygg-Maleri-AB-[0-9a-f]{12}$")
        inside = os.path.join(self.gateway.data, "companies", directory)
        self.assertTrue(os.path.isfile(os.path.join(inside, "book.sqlite")))
        self.assertEqual(stat.S_IMODE(os.stat(inside).st_mode), 0o700)
        self.assertEqual(self.open(browser, company).status, 200)
        # The socket is named by the random end alone: its path is short.
        self.assertEqual(os.listdir(os.path.join(self.gateway.data, "run")).count(directory[-12:] + ".sock"), 1)
        self.assertEqual(self.gateway.stop(), 0)
        # After a start nothing is read in until somebody asks.
        self.start()
        browser = self.enter()
        listed = browser.call("GET", "/companies").json["items"]
        self.assertEqual([(one["name"], one["state"]) for one in listed], [("Åkes Bygg & Måleri AB", "resting")])
        self.assertEqual(self.open(browser, company).status, 200)
        self.assertEqual(self.gateway.stop(), 0)

    def test_a_company_goes_out_to_a_file_and_comes_back(self):
        self.start()
        browser = self.enter()
        company = self.make(browser)
        self.assertEqual(self.open(browser, company).status, 200)
        account = browser.call("POST", f"/companies/{company['id']}/accounts",
                               {"number": "1911", "name": "Handkassa", "type": "cash"},
                               headers={"Idempotency-Key": "konto-1911"})
        self.assertEqual(account.status, 201, account)
        first = self.document(browser, company, "kvitto.txt", b"Ett kvitto\n")
        second = self.document(browser, company, "avtal.txt", b"Ett avtal\n" * 5000)

        # Nothing is listed before there is anything, and the directory is made when it is needed.
        listed = browser.call("GET", "/local/backups")
        self.assertEqual((listed.status, listed.json), (200, {"directory": self.backups, "items": []}))
        for wrong in ({}, {"company": "x"}, {"company": company["id"], "to": "/tmp"}):
            self.assertEqual(browser.call("POST", "/local/backups", wrong).status, 400, wrong)
        self.assertEqual(browser.call("POST", "/local/backups", {"company": "0" * 32}).status, 404)
        self.assertEqual(browser.call("POST", "/local/backups", {"company": company["id"]}, csrf=False).status, 403)
        made = browser.call("POST", "/local/backups", {"company": company["id"]})
        self.assertEqual(made.status, 201, made)
        self.assertRegex(made.json["file"], r"^Provbolaget-AB-\d{4}-\d\d-\d\d\.gcse-backup$")
        self.assertEqual((made.json["company"], made.json["name"], made.json["documents"]),
                         (company["id"], "Provbolaget AB", 2))
        path = os.path.join(self.backups, made.json["file"])
        self.assertEqual(stat.S_IMODE(os.stat(path).st_mode), 0o600)
        self.assertEqual(os.path.getsize(path), made.json["size"])
        # A second one the same day is another file.
        again = browser.call("POST", "/local/backups", {"company": company["id"]})
        self.assertEqual(again.status, 201, again)
        self.assertRegex(again.json["file"], r"-2\.gcse-backup$")
        os.remove(os.path.join(self.backups, again.json["file"]))
        self.assertEqual([one["file"] for one in browser.call("GET", "/local/backups").json["items"]],
                         [made.json["file"]])
        self.assertEqual(len(audit_rows(self.gateway, "company.backed-up")), 2)

        # Any program that reads tar reads it: the manifest, the books, the documents.
        members = members_of(path)
        names = [member.name for member, _ in members]
        self.assertEqual(names[:2], ["manifest.json", "book.sqlite"])
        self.assertEqual(sorted(names[2:]), sorted(f"documents/{one['sha256'][:2]}/{one['sha256']}"
                                                   for one in (first, second)))
        manifest = json.loads(members[0][1])
        self.assertEqual((manifest["format"], manifest["kind"]), (1, "gnucash-se-company-backup"))
        self.assertEqual(manifest["company"]["id"], company["id"])
        for (member, content), listed in zip(members[1:], manifest["files"]):
            self.assertEqual((member.name, len(content), hashlib.sha256(content).hexdigest()),
                             (listed["name"], listed["size"], listed["sha256"]))
            self.assertTrue(member.isfile())
        self.assertTrue(members[1][1].startswith(b"SQLite format 3"))

        # Not read in over the company that is here.
        here = browser.call("POST", "/local/backups/restore", {"file": made.json["file"]})
        self.assertEqual((here.status, here.code), (409, "company.exists"))
        for wrong in ("../" + made.json["file"], "/etc/passwd", "ingen.txt", ".dold.gcse-backup"):
            self.assertEqual(browser.call("POST", "/local/backups/restore", {"file": wrong}).status, 400, wrong)
        missing = browser.call("POST", "/local/backups/restore", {"file": "saknas.gcse-backup"})
        self.assertEqual((missing.status, missing.code), (404, "backup.missing"))

        # Taken away, and back from the file: on another directory, with all that was in it.
        removed = browser.call("POST", f"/companies/{company['id']}/removal", {"name": "Provbolaget AB"})
        self.assertEqual(removed.status, 204, removed)
        self.assertEqual(self.directories(), [])
        back = browser.call("POST", "/local/backups/restore", {"file": made.json["file"]})
        self.assertEqual(back.status, 201, (back, self.errors()))
        self.assertEqual(back.json["documents"], {"files": 2, "missing": 0, "changed": 0})
        self.assertEqual((back.json["company"]["id"], back.json["company"]["role"]), (company["id"], "administrator"))
        (directory,) = self.directories()
        self.assertRegex(directory, r"^Provbolaget-AB-[0-9a-f]{12}$")
        self.assertFalse(os.listdir(os.path.join(self.gateway.data, "tmp")))
        accounts = self.open(browser, company)
        self.assertEqual(accounts.status, 200, accounts)
        self.assertIn("1911", [one["number"] for one in accounts.json["items"]])
        for document, content in ((first, b"Ett kvitto\n"), (second, b"Ett avtal\n" * 5000)):
            read = browser.call("GET", f"/companies/{company['id']}/documents/{document['id']}/content")
            self.assertEqual((read.status, read.body), (200, content))
        self.assertEqual(self.gateway.stop(), 0)

    def test_a_backup_is_whole_also_while_the_books_are_written(self):
        self.start()
        browser = self.enter()
        company = self.make(browser)
        self.assertEqual(self.open(browser, company).status, 200)
        answers = []
        done = threading.Event()

        def write():
            number = 3000
            while not done.is_set() and number < 3400:
                number += 1
                answers.append(browser.call("POST", f"/companies/{company['id']}/accounts",
                                            {"number": str(number), "name": f"Konto {number}", "type": "cash"},
                                            headers={"Idempotency-Key": f"konto-{number}"}).status)

        writer = threading.Thread(target=write)
        writer.start()
        try:
            files = []
            # Six copies, and more on a slow machine: until so much has been
            # written meanwhile that it says something.
            while len(files) < 6 or (len(answers) <= 5 and len(files) < 60):
                made = browser.call("POST", "/local/backups", {"company": company["id"]})
                self.assertEqual(made.status, 201, made)
                files.append(os.path.join(self.backups, made.json["file"]))
        finally:
            done.set()
            writer.join(timeout=120)
        # No write was turned away because a copy was being taken.
        self.assertGreater(len(answers), 5)
        self.assertEqual(set(answers), {201})
        counts = []
        for path in files:
            members = members_of(path)
            manifest = json.loads(members[0][1])
            self.assertEqual(hashlib.sha256(members[1][1]).hexdigest(), manifest["files"][0]["sha256"])
            with tempfile.NamedTemporaryFile(suffix=".sqlite") as book:
                book.write(members[1][1])
                book.flush()
                database = sqlite3.connect(book.name)
                try:
                    self.assertEqual(database.execute("PRAGMA integrity_check").fetchall(), [("ok",)])
                    # Who had the books open is not in the copy.
                    self.assertEqual(database.execute("SELECT COUNT(*) FROM gnclock").fetchone()[0], 0)
                    counts.append(database.execute("SELECT COUNT(*) FROM accounts").fetchone()[0])
                finally:
                    database.close()
        self.assertEqual(counts, sorted(counts))
        self.assertEqual(self.gateway.stop(), 0)


class Files(unittest.TestCase):
    """The file of a backup, from the command line of a server: what is not
    exactly what it says is not read in, and leaves nothing behind."""

    def gateway(self):
        gateway = Gateway(BINARY)
        self.addCleanup(gateway.close)
        gateway.settings["server-binary"] = BOOK_HOST
        gateway.write_config()
        gateway.init()
        gateway.json("user", "add", "anna", "--admin")
        return gateway

    def setUp(self):
        self.first = self.gateway()
        self.company = self.first.json("company", "add", "--name", "Provbolaget AB", "--administrator", "anna",
                                       "--language", LANGUAGE)
        # A supporting document, put where the book host keeps them: the
        # books do not know of it, and it comes along all the same.
        self.content = b"Ett underlag\n"
        self.sum = hashlib.sha256(self.content).hexdigest()
        shelf = os.path.join(self.first.company_directory(self.company), "documents", self.sum[:2])
        os.makedirs(shelf, mode=0o700)
        with open(os.path.join(shelf, self.sum), "wb") as file:
            file.write(self.content)
        # What is not a document's file stays behind.
        with open(os.path.join(shelf, "anteckning.txt"), "w") as file:
            file.write("inte ett underlag")
        os.symlink("/etc/passwd", os.path.join(shelf, "0" * 64))
        self.out = os.path.join(self.first.directory, "ut")
        os.mkdir(self.out)
        made = self.first.json("company", "backup", self.company["id"], "--to", self.out)
        self.path = made["file"]
        self.members = [(member.name, content) for member, content in members_of(self.path)]
        self.manifest = json.loads(self.members[0][1])

    def variant(self, members, manifest=None):
        """The archive with other members, written by Python; the manifest
        is the one given, or the real one."""
        if manifest is not None:
            members = [("manifest.json", json.dumps(manifest).encode())] + list(members[1:])
        path = os.path.join(self.out, f"variant-{len(os.listdir(self.out))}.gcse-backup")
        write_archive(path, members)
        return path

    def refused(self, gateway, path, code="backup.invalid"):
        before = sorted(os.listdir(os.path.join(gateway.data, "companies")))
        status, _, error = gateway.run("company", "restore", path)
        self.assertEqual(status, 1, error)
        self.assertIn(code, error)
        self.assertEqual(sorted(os.listdir(os.path.join(gateway.data, "companies"))), before)
        leftovers = os.path.join(gateway.data, "tmp")
        self.assertEqual(os.listdir(leftovers) if os.path.isdir(leftovers) else [], [])
        return error

    def test_what_the_command_line_makes_and_takes(self):
        self.assertEqual([name for name, _ in self.members],
                         ["manifest.json", "book.sqlite", f"documents/{self.sum[:2]}/{self.sum}"])
        self.assertEqual(self.members[2][1], self.content)
        self.assertEqual(self.manifest["company"]["name"], "Provbolaget AB")
        # Here it is already; and what is asked wrong is said.
        self.refused(self.first, self.path, "company.exists")
        self.assertEqual(self.first.run("company", "backup")[0], 2)
        self.assertEqual(self.first.run("company", "restore")[0], 2)
        self.assertEqual(self.first.run("company", "list", "--to", self.out)[0], 2)
        code, _, error = self.first.run("company", "backup", "0" * 32, "--to", self.out)
        self.assertEqual(code, 1)
        self.assertIn("company.not-found", error)
        code, _, error = self.first.run("company", "backup", self.company["id"], "--to", self.out + "/saknas")
        self.assertEqual(code, 1)
        self.assertIn("backup.directory", error)

        # On another server it becomes the same company, with its document.
        second = self.gateway()
        taken = second.json("company", "restore", self.path, "--administrator", "anna")
        self.assertEqual((taken["id"], taken["name"]), (self.company["id"], "Provbolaget AB"))
        self.assertRegex(taken["directory"], r"^[0-9a-f]{12}$")
        inside = second.company_directory(taken)
        self.assertTrue(os.path.isfile(os.path.join(inside, "book.gnucash")))
        with open(os.path.join(inside, "documents", self.sum[:2], self.sum), "rb") as file:
            self.assertEqual(file.read(), self.content)
        self.assertEqual(os.listdir(os.path.join(inside, "documents", self.sum[:2])), [self.sum])
        self.assertEqual(os.listdir(os.path.join(second.data, "tmp")), [])

    def test_an_archive_written_by_another_program_is_read(self):
        second = self.gateway()
        taken = second.json("company", "restore", self.variant(self.members))
        self.assertEqual(taken["id"], self.company["id"])

    def test_books_that_were_open_when_they_were_copied_are_read(self):
        # A copy that another program took of books that were open says that
        # somebody has them open. Nobody has: they are read in all the same.
        with tempfile.NamedTemporaryFile(suffix=".sqlite") as book:
            book.write(self.members[1][1])
            book.flush()
            database = sqlite3.connect(book.name)
            try:
                self.assertEqual(database.execute("SELECT COUNT(*) FROM gnclock").fetchone()[0], 0)
                database.execute("INSERT INTO gnclock VALUES ('another-machine', 4711)")
                database.commit()
            finally:
                database.close()
            with open(book.name, "rb") as file:
                content = file.read()
        files = self.manifest["files"]
        listed = {**files[0], "size": len(content), "sha256": hashlib.sha256(content).hexdigest()}
        path = self.variant([self.members[0], ("book.sqlite", content), self.members[2]],
                            {**self.manifest, "files": [listed, files[1]]})
        second = self.gateway()
        self.assertEqual(second.json("company", "restore", path)["id"], self.company["id"])

    def test_what_is_not_what_it_says_is_refused(self):
        second = self.gateway()
        manifest, book, document = self.members
        name = document[0]
        files = self.manifest["files"]

        def listing(*changed):
            return {**self.manifest, "files": list(changed)}

        # More than the manifest lists, less, or in another order.
        self.refused(second, self.variant(self.members + [("extra.txt", b"mer")]))
        self.refused(second, self.variant([manifest, book]))
        self.refused(second, self.variant([manifest, document, book]))
        self.refused(second, self.variant([book, manifest, document]))
        # Other content: of the same size, and of another.
        self.refused(second, self.variant([manifest, book, (name, b"X" + document[1][1:])]))
        self.refused(second, self.variant([manifest, book, (name, document[1] + b"mer")]))
        self.refused(second, self.variant([manifest, (book[0], b"SQLite format 3\0" + book[1][16:-1] + b"X"),
                                           document]))
        # A name that leads somewhere else, in the archive or in the manifest too.
        for elsewhere in ("../../ute", "/tmp/ute", "documents/../../ute", f"documents/{self.sum[:2]}/../{self.sum}",
                          f"documents/ff/{self.sum}", "documents/" + self.sum):
            self.refused(second, self.variant([manifest, book, (elsewhere, document[1])]))
            self.refused(second, self.variant([manifest, book, (elsewhere, document[1])],
                                              listing(files[0], {**files[1], "name": elsewhere})))
        self.refused(second, self.variant(self.members, listing({**files[0], "name": "book.gnucash"}, files[1])))
        self.refused(second, self.variant(self.members, listing(files[0], files[1], files[1])))
        self.refused(second, self.variant(self.members, listing()))
        # A link, a directory or a device where a file is listed.
        for kind, target in ((tarfile.SYMTYPE, "/etc/passwd"), (tarfile.LNKTYPE, "book.sqlite"),
                             (tarfile.DIRTYPE, ""), (tarfile.CHRTYPE, "")):
            other = tarfile.TarInfo(name)
            other.type = kind
            other.linkname = target
            self.refused(second, self.variant([manifest, book, other]))
        # Not for this company at all, not this kind of file, or from a later program.
        self.refused(second, self.variant(self.members, {**self.manifest, "company": {"name": "X"}}))
        self.refused(second, self.variant(self.members, {**self.manifest, "kind": "something-else"}))
        self.refused(second, self.variant(self.members, {**self.manifest, "format": 2}), "backup.newer")
        self.refused(second, self.variant([("manifest.json", b"{inte json"), book, document]))
        # Cut short, or no archive.
        with open(self.path, "rb") as file:
            whole = file.read()
        for length in (0, 100, 512, 2000, len(whole) - 1536):
            cut = os.path.join(self.out, f"kort-{length}.gcse-backup")
            with open(cut, "wb") as file:
                file.write(whole[:length])
            self.refused(second, cut)
        with open(os.path.join(self.out, "skräp.gcse-backup"), "wb") as file:
            file.write(os.urandom(4096))
        self.refused(second, os.path.join(self.out, "skräp.gcse-backup"))
        self.refused(second, os.path.join(self.out, "finns-inte.gcse-backup"), "backup.missing")
        # And the one that is whole is read after all that.
        self.assertEqual(second.json("company", "restore", self.path)["id"], self.company["id"])


class Desktop(unittest.TestCase):
    """gcse-desktop: sets up the first time, starts what does not run, and
    opens a browser that is let in."""

    def setUp(self):
        self.home = tempfile.mkdtemp(prefix="gcse-desktop-")
        self.addCleanup(shutil.rmtree, self.home, ignore_errors=True)
        self.environment = {name: value for name, value in os.environ.items()
                            if not name.startswith("XDG_") and name != "GCSE_BROWSER"}
        self.environment["HOME"] = self.home
        if os.geteuid() == 0:
            self.environment["GCSE_GATEWAY_ALLOW_ROOT"] = "yes"
        self.config = os.path.join(self.home, ".config", "gnucash-se", "gateway.conf")
        self.data = os.path.join(self.home, ".local", "share", "gnucash-se")
        self.addCleanup(self.end)

    def desktop(self, *arguments, environment=None):
        done = subprocess.run([DESKTOP, *arguments], env={**self.environment, **(environment or {})},
                              capture_output=True, text=True, timeout=180)
        return done.returncode, done.stdout, done.stderr

    def running(self):
        try:
            with open(os.path.join(self.data, "run", "local.json")) as file:
                return json.load(file)
        except OSError:
            return None

    def end(self):
        running = self.running()
        self.desktop("--quit")
        if running:
            try:
                os.kill(running["pid"], signal.SIGKILL)
            except OSError:
                pass

    def enter(self, address):
        self.assertRegex(address, r"^http://127\.0\.0\.1:\d+/#code=[0-9a-f]{32}$")
        port = int(address.split(":")[2].split("/")[0])
        browser = Browser(port)
        return browser, browser.call("POST", "/session", {"code": address.rsplit("=", 1)[1]})

    def test_from_nothing_to_a_browser_that_is_let_in(self):
        code, out, error = self.desktop("--where")
        self.assertEqual((code, out), (0, f"Settings: {self.config}\nData:     {self.data}\n"), error)
        self.assertFalse(os.path.exists(self.config))
        self.assertEqual(self.desktop("--quit")[:2], (0, "GnuCash SE does not run.\n"))

        code, out, error = self.desktop("--print-url")
        self.assertEqual(code, 0, error)
        browser, answer = self.enter(out.strip())
        self.assertEqual(answer.status, 201, answer)
        self.assertEqual(answer.json["via"], "local")
        # What it wrote is the user's alone.
        self.assertEqual(stat.S_IMODE(os.stat(self.config).st_mode), 0o600)
        for directory in (os.path.dirname(self.config), self.data):
            self.assertEqual(stat.S_IMODE(os.stat(directory).st_mode), 0o700)
        with open(self.config) as file:
            settings = file.read()
        self.assertIn("profile = local\n", settings)
        self.assertIn(f"data-dir = {self.data}\n", settings)
        # The one user is whoever has the account on the machine: that is
        # who the history of the books says made an entry.
        account = pwd.getpwuid(os.geteuid())
        if re.fullmatch(r"[a-z0-9][a-z0-9._-]{2,63}", account.pw_name):
            self.assertIn(f"[local]\nuser = {account.pw_name}\n", settings)
            self.assertEqual(answer.json["user"], account.pw_name)
        else:
            self.assertEqual(answer.json["user"], "local")
        called = account.pw_gecos.split(",")[0].rstrip()
        if called and called.isprintable() and len(called.encode()) <= 100:
            self.assertEqual(answer.json["display_name"], called)
        pid = self.running()["pid"]
        secret = self.running()["secret"]

        # Started again, it opens another window on the one that runs.
        shown = os.path.join(self.home, "shown")
        opener = os.path.join(self.home, "open")
        with open(opener, "w") as file:
            file.write(f"#!/bin/sh\nprintf '%s' \"$1\" > {shown}.new && mv {shown}.new {shown}\n")
        os.chmod(opener, 0o700)
        code, out, error = self.desktop("--browser", opener)
        self.assertEqual((code, out), (0, ""), error)
        self.assertTrue(wait_until(lambda: os.path.exists(shown)))
        with open(shown) as file:
            _, second = self.enter(file.read())
        self.assertEqual(second.status, 201, second)
        self.assertEqual(self.running()["pid"], pid)
        os.remove(shown)
        code, _, error = self.desktop(environment={"GCSE_BROWSER": opener})
        self.assertEqual(code, 0, error)
        self.assertTrue(wait_until(lambda: os.path.exists(shown)))

        # The data are where the settings say, from the first time on.
        code, _, error = self.desktop("--data-dir", os.path.join(self.home, "annat"), "--print-url")
        self.assertEqual(code, 1)
        self.assertIn("data-dir", error)
        self.assertEqual(self.desktop("--data-dir", "relativ")[0], 1)
        self.assertEqual(self.desktop("--något")[0], 2)

        code, out, error = self.desktop("--quit")
        self.assertEqual((code, out), (0, "GnuCash SE has ended.\n"), error)
        self.assertIsNone(self.running())
        self.assertTrue(wait_until(lambda: ended(pid)))
        # The secret of the run is not in what was written to the log.
        log = os.path.join(self.data, "gateway.log")
        self.assertEqual(stat.S_IMODE(os.stat(log).st_mode), 0o600)
        with open(log) as file:
            self.assertNotIn(secret, file.read())

    def test_the_directories_that_the_system_names(self):
        config = os.path.join(self.home, "inställningar")
        data = os.path.join(self.home, "data")
        environment = {"XDG_CONFIG_HOME": config, "XDG_DATA_HOME": data}
        code, out, error = self.desktop("--where", environment=environment)
        self.assertEqual(out, f"Settings: {config}/gnucash-se/gateway.conf\nData:     {data}/gnucash-se\n", error)
        # A path that is not whole is not taken from the environment.
        code, out, error = self.desktop("--where", environment={"XDG_DATA_HOME": "relativ"})
        self.assertIn(f"Data:     {self.data}\n", out)
        code, out, error = self.desktop("--where", "--config-dir", config, "--data-dir", data)
        self.assertEqual(out, f"Settings: {config}/gateway.conf\nData:     {data}\n", error)

    def test_a_file_of_someone_else_is_not_believed(self):
        code, out, error = self.desktop("--print-url")
        self.assertEqual(code, 0, error)
        path = os.path.join(self.data, "run", "local.json")
        real = self.running()
        self.end()
        self.assertTrue(wait_until(lambda: not os.path.exists(path)))
        # What somebody else could write, or what names another place, is
        # not where a code is asked for: a new gateway is started instead.
        listener = socket.socket()
        self.addCleanup(listener.close)
        listener.bind(("127.0.0.1", 0))
        listener.listen(5)
        with open(path, "w") as file:
            json.dump({**real, "url": f"http://127.0.0.1:{listener.getsockname()[1]}", "pid": os.getpid()}, file)
        os.chmod(path, 0o644)
        code, out, error = self.desktop("--print-url")
        self.assertEqual(code, 0, error)
        self.assertNotIn(f":{listener.getsockname()[1]}/", out)
        listener.settimeout(0.2)
        with self.assertRaises(OSError):
            listener.accept()
        self.assertEqual(self.enter(out.strip())[1].status, 201)


if __name__ == "__main__":
    if len(sys.argv) < 4:
        sys.exit("usage: test-local.py PATH/TO/gcse-gateway PATH/TO/gcse-server PATH/TO/gcse-desktop")
    BINARY = sys.argv.pop(1)
    BOOK_HOST = sys.argv.pop(1)
    DESKTOP = sys.argv.pop(1)
    unittest.main(verbosity=2)
