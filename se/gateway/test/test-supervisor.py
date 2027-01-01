#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""The gateway and its book hosts: started, watched, started again and
stopped; and companies made and taken in.

    test-supervisor.py PATH/TO/gcse-gateway PATH/TO/gcse-server

Most of it is run against a program that stands in for the book host and
ends the way each test asks (fake-book-host.py); the last part against the
real one. Only Python's standard library.
"""

import contextlib
import fcntl
import hashlib
import http.client
import json
import os
import shutil
import signal
import socket
import sqlite3
import struct
import subprocess
import sys
import threading
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "server", "test"))
from gateway import Gateway  # noqa: E402
from bookhost import LANGUAGE, Answer, BookHost, UnixConnection, psql  # noqa: E402

BINARY = ""
BOOK_HOST = ""
FAKE = os.path.join(HERE, "fake-book-host.py")

# What a book host is given of the gateway's environment, and no more.
# GCSE_CHECK_REGISTERS makes a book host check its registers against the books,
# which the tests have it do.
ALLOWED = {"PATH", "LANG", "LC_ALL", "LOCPATH", "TZ", "TZDIR", "LD_LIBRARY_PATH", "GNC_UNINSTALLED",
           "GNC_BUILDDIR", "ASAN_OPTIONS", "LSAN_OPTIONS", "UBSAN_OPTIONS", "GCSE_STORAGE_URI",
           "GCSE_CHECK_REGISTERS"}


def alive(pid):
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    # A process that has ended and is not yet collected is not alive.
    try:
        with open(f"/proc/{pid}/stat") as file:
            return file.read().rsplit(")", 1)[1].split()[0] != "Z"
    except OSError:
        return False


def shown_of(pid, name):
    """What the system shows of a process in /proc; nothing, where it shows
    that of the process to nobody (the process is not dumpable)."""
    try:
        with open(f"/proc/{pid}/{name}", "rb") as file:
            return file.read()
    except PermissionError:
        return b""


def keeps_to_itself(pid):
    """Whether the memory and the environment of the process are closed to
    this one. Root may be let in all the same, and a build that a sanitizer
    watches is left readable: there nothing is said by this."""
    if os.geteuid() == 0 or "ASAN_OPTIONS" in os.environ:
        return True
    for name in ("environ", "mem", "maps"):
        try:
            open(f"/proc/{pid}/{name}", "rb").close()
            return False
        except PermissionError:
            pass
    return True


def wait_until(condition, timeout=10):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if condition():
            return True
        time.sleep(0.05)
    return condition()


class WithTheStandIn(unittest.TestCase):
    """The book host is a program that ends as the test asks."""

    def setUp(self):
        self.gateway = Gateway(BINARY)
        self.addCleanup(self.gateway.close)
        self.gateway.settings["server-binary"] = FAKE
        self.gateway.book_hosts = {"first-backoff-ms": 50, "stop-timeout-ms": 3000, "start-timeout-ms": 20000}
        self.gateway.write_config()
        self.gateway.init()

    def company(self, name="Provbolaget AB", plan=None):
        company = self.gateway.json("company", "add", "--name", name)
        if plan is not None:
            with open(os.path.join(self.gateway.company_directory(company), "plan.json"), "w") as file:
                json.dump(plan, file)
        return company

    def server(self, ready):
        """What the gateway that said @a ready tells anyone about itself."""
        connection = http.client.HTTPConnection("127.0.0.1", int(ready["url"].rsplit(":", 1)[1]), timeout=30)
        try:
            connection.request("GET", "/api/v1/server")
            return json.loads(connection.getresponse().read())
        finally:
            connection.close()

    def starts(self, company):
        """Every time the company's book host was started with "serve"."""
        path = os.path.join(self.gateway.company_directory(company), "starts.jsonl")
        with open(path) as file:
            return [start for start in map(json.loads, file) if start["arguments"][0] == "serve"]

    def test_a_company_is_made_started_and_stopped_in_good_order(self):
        gateway = self.gateway
        company = self.company()
        self.assertRegex(company["id"], r"^[0-9a-f]{32}$")
        self.assertRegex(company["directory"], r"^[0-9a-f]{12}$")
        self.assertEqual((company["storage"], company["state"], company["language"]), ("sqlite", "active", "sv"))
        directory = gateway.company_directory(company)
        self.assertEqual(os.stat(directory).st_mode & 0o777, 0o700)
        self.assertEqual(gateway.json("company", "list")["items"], [company])

        ready = gateway.start()
        self.assertEqual((ready["event"], ready["companies"]), ("ready", 1))
        self.assertRegex(ready["url"], r"^http://127\.0\.0\.1:\d+$")
        gateway.wait_state(company["id"], "ready")
        self.assertEqual(gateway.states(company["id"]), ["waiting", "starting", "ready"])
        (start,) = self.starts(company)
        arguments = start["arguments"]
        self.assertEqual(arguments[:3], ["serve", "--listen", "unix:" + gateway.socket_of(company)])
        self.assertIn("--trust-headers", arguments)
        self.assertEqual(arguments[arguments.index("--language") + 1], "sv")
        self.assertEqual(arguments[arguments.index("--timezone") + 1], "Europe/Stockholm")
        # How it makes PDFs: with the Typst that it finds itself, when none is named.
        self.assertEqual(arguments[arguments.index("--pdf-jobs") + 1], "1")
        self.assertEqual(arguments[arguments.index("--pdf-lines") + 1], "10000")
        self.assertNotIn("--typst", arguments)
        # Stopped in good order the last time (it never ran): nothing to break.
        self.assertNotIn("--break-lock", arguments)
        # From now on it is not, and that was remembered before it was started.
        self.assertEqual(start["clean_stop"], 0)
        # Where the books are is said in the environment, never as an argument.
        self.assertEqual(start["environment"]["GCSE_STORAGE_URI"], f"sqlite3://{directory}/book.gnucash")
        self.assertNotIn("book.gnucash", " ".join(arguments))
        # Of the gateway's own environment it gets what it needs and no more.
        self.assertLessEqual(set(start["environment"]), ALLOWED)
        # The company's lock, and nothing else that the gateway has open:
        # not the control database, not another company's lock.
        self.assertTrue(start["descriptor_3"])
        self.assertLessEqual(len(start["descriptors"]), 6, start["descriptors"])
        self.assertEqual(os.stat(gateway.socket_of(company)).st_mode & 0o777, 0o600)

        self.assertEqual(gateway.stop(), 0)
        self.assertEqual(gateway.states(company["id"])[-2:], ["stopping", "stopped"])
        self.assertFalse(alive(start["pid"]))
        # Stopped in good order: the next start breaks nothing either.
        gateway.start()
        gateway.wait_state(company["id"], "ready")
        self.assertNotIn("--break-lock", self.starts(company)[-1]["arguments"])
        self.assertEqual(gateway.stop(), 0)

    def test_the_book_hosts_are_told_how_the_pdfs_are_to_be_made(self):
        gateway = self.gateway
        gateway.pdf = {"typst": "/opt/typst/typst", "jobs": 3, "lines": 2500}
        gateway.write_config()
        company = self.company()
        ready = gateway.start()
        gateway.wait_state(company["id"], "ready")
        (start,) = self.starts(company)
        arguments = start["arguments"]
        self.assertEqual(arguments[arguments.index("--typst") + 1], "/opt/typst/typst")
        self.assertEqual(arguments[arguments.index("--pdf-jobs") + 1], "3")
        self.assertEqual(arguments[arguments.index("--pdf-lines") + 1], "2500")
        # The catalog is asked for with the same Typst, so that what the
        # gateway says of PDFs is what its book hosts will do: the stand-in
        # says that it has Typst when it is told of one.
        self.assertIs(self.server(ready)["pdf"], True)
        self.assertEqual(gateway.stop(), 0)
        gateway.pdf = {}
        gateway.write_config()
        self.assertIs(self.server(gateway.start())["pdf"], False)
        self.assertEqual(gateway.stop(), 0)

    def test_one_that_ends_is_started_again_and_what_it_left_is_broken(self):
        gateway = self.gateway
        company = self.company(plan=[{"ready": True, "then_exit": 1}, {"ready": True}])
        gateway.start()
        first, _ = gateway.wait_state(company["id"], "ready")
        gateway.wait_state(company["id"], "backoff", after=first)
        gateway.wait_state(company["id"], "ready", after=first + 1)
        starts = self.starts(company)
        self.assertEqual(len(starts), 2)
        self.assertNotIn("--break-lock", starts[0]["arguments"])
        # It ended without releasing what it held: that is ours to break.
        self.assertIn("--break-lock", starts[1]["arguments"])
        self.assertEqual(gateway.stop(), 0)

    def test_one_that_asks_to_be_started_again_is_at_once(self):
        gateway = self.gateway
        company = self.company(plan=[{"ready": True, "then_exit": 3}, {"ready": True}])
        gateway.start()
        first, _ = gateway.wait_state(company["id"], "ready")
        gateway.wait_state(company["id"], "ready", after=first + 1)
        starts = self.starts(company)
        self.assertEqual(len(starts), 2)
        # It stopped in good order: nothing of ours is left to break.
        self.assertNotIn("--break-lock", starts[1]["arguments"])
        self.assertEqual(gateway.stop(), 0)

    def test_one_that_keeps_asking_to_be_started_again_is_given_up_on(self):
        gateway = self.gateway
        company = self.company(plan=[{"ready": True, "then_exit": 3, "after": 0.05}])
        gateway.start()
        _, entry = gateway.wait_state(company["id"], "failed", timeout=60)
        self.assertEqual(entry["reason"], "host.reload-loop")
        self.assertEqual(len(self.starts(company)), 6)
        self.assertEqual(gateway.stop(), 0)

    def test_what_another_try_cannot_put_right_is_not_tried_again(self):
        gateway = self.gateway
        expected = {}
        for code, state, reason in ((4, "locked", "storage.locked"), (5, "failed", "storage.failed"),
                                    (2, "failed", "host.usage"), (6, "failed", "host.listen")):
            company = self.company(f"Bolag {code}", plan=[{"exit": code}])
            expected[company["id"]] = (company, state, reason)
        self.assertEqual(gateway.start()["companies"], 4)
        for company, state, reason in expected.values():
            _, entry = gateway.wait_state(company["id"], state)
            self.assertEqual(entry["reason"], reason)
        time.sleep(0.5)
        for company, state, _ in expected.values():
            self.assertEqual(len(self.starts(company)), 1, state)
            self.assertEqual(gateway.states(company["id"])[-1], state)
        # A lock that is someone else's is never broken by the gateway.
        locked = next(company for company, state, _ in expected.values() if state == "locked")
        self.assertNotIn("--break-lock", self.starts(locked)[0]["arguments"])
        self.assertEqual(gateway.stop(), 0)

    def test_one_that_never_gets_ready_is_given_up_on(self):
        gateway = self.gateway
        company = self.company(plan=[{"exit": 1}])
        gateway.start()
        _, entry = gateway.wait_state(company["id"], "failed", timeout=60)
        self.assertEqual(entry["reason"], "host.failed")
        self.assertEqual(len(self.starts(company)), 5)
        self.assertEqual(gateway.states(company["id"]).count("backoff"), 4)
        self.assertEqual(gateway.stop(), 0)

    def test_one_that_hangs_is_stopped_and_tried_again(self):
        gateway = self.gateway
        gateway.book_hosts["start-timeout-ms"] = 400
        gateway.write_config()
        company = self.company(plan=[{"hang": True}, {"ready": True}])
        gateway.start()
        gateway.wait_for(lambda entry: entry.get("code") == "host.start-timeout")
        gateway.wait_state(company["id"], "ready")
        starts = self.starts(company)
        self.assertEqual(len(starts), 2)
        self.assertFalse(alive(starts[0]["pid"]))
        self.assertEqual(gateway.stop(), 0)

    def test_books_of_another_company_are_not_served(self):
        gateway = self.gateway
        company = self.company(plan=[{"ready": True, "company": "f" * 32}])
        gateway.start()
        _, entry = gateway.wait_state(company["id"], "failed")
        self.assertEqual(entry["reason"], "company.mismatch")
        self.assertNotIn("ready", gateway.states(company["id"]))
        (start,) = self.starts(company)
        self.assertTrue(wait_until(lambda: not alive(start["pid"])))
        self.assertEqual(gateway.stop(), 0)

    def test_one_that_does_not_stop_when_told_is_stopped(self):
        gateway = self.gateway
        gateway.book_hosts["stop-timeout-ms"] = 400
        gateway.write_config()
        company = self.company(plan=[{"ready": True, "deaf": True}, {"ready": True}])
        gateway.start()
        gateway.wait_state(company["id"], "ready")
        began = time.monotonic()
        self.assertEqual(gateway.stop(), 0)
        self.assertLess(time.monotonic() - began, 5)
        self.assertFalse(alive(self.starts(company)[0]["pid"]))
        self.assertTrue(any(entry.get("event") == "book-host-ended" and entry.get("signal") == 9
                            for entry in gateway.log))
        # That was not in good order, and is remembered as such.
        gateway.start()
        gateway.wait_state(company["id"], "ready")
        self.assertIn("--break-lock", self.starts(company)[1]["arguments"])
        self.assertEqual(gateway.stop(), 0)

    def test_the_book_hosts_end_with_the_gateway(self):
        gateway = self.gateway
        company = self.company()
        gateway.start()
        gateway.wait_state(company["id"], "ready")
        pid = self.starts(company)[0]["pid"]
        self.assertTrue(alive(pid))
        self.assertEqual(self.starts(company)[0]["clean_stop"], 0)
        gateway.kill()
        self.assertTrue(wait_until(lambda: not alive(pid)), "the book host outlived the gateway")
        # The gateway did not get to say that it was stopped in good order.
        gateway.start()
        gateway.wait_state(company["id"], "ready")
        self.assertIn("--break-lock", self.starts(company)[1]["arguments"])
        self.assertEqual(gateway.stop(), 0)

    def test_that_a_book_host_runs_is_remembered_before_it_does(self):
        gateway = self.gateway
        company = self.company()
        gateway.start()
        gateway.wait_state(company["id"], "ready")
        self.assertEqual(gateway.stop(), 0)
        # Nothing can be written in the control database for a while.
        control = sqlite3.connect(os.path.join(gateway.data, "control.sqlite"), isolation_level=None,
                                  check_same_thread=False)
        self.addCleanup(control.close)
        control.execute("BEGIN IMMEDIATE")
        gateway.start()
        gateway.wait_state(company["id"], "waiting")
        time.sleep(0.7)
        self.assertEqual(len(self.starts(company)), 1, "it was started before that was remembered")
        control.execute("ROLLBACK")
        gateway.wait_state(company["id"], "ready")
        self.assertEqual(self.starts(company)[1]["clean_stop"], 0)
        self.assertEqual(gateway.stop(), 0)
        self.assertEqual(control.execute("SELECT clean_stop FROM companies").fetchall(), [(1,)])

        # Told to stop before it was started: there is nothing to break.
        control.execute("BEGIN IMMEDIATE")
        gateway.start()
        gateway.wait_state(company["id"], "waiting")
        release = threading.Timer(0.3, control.execute, ["ROLLBACK"])
        release.start()
        self.assertEqual(gateway.stop(), 0)
        release.join()
        self.assertEqual(len(self.starts(company)), 2)
        self.assertEqual(control.execute("SELECT clean_stop FROM companies").fetchall(), [(1,)])

    def test_a_book_host_that_was_left_behind_is_put_out(self):
        gateway = self.gateway
        company = self.company()
        directory = gateway.company_directory(company)
        # A book host of an earlier gateway that for some reason lives on:
        # it holds the company's lock and listens on its socket.
        lock = os.open(os.path.join(directory, "lock"), os.O_RDWR | os.O_CREAT, 0o600)
        fcntl.flock(lock, fcntl.LOCK_EX)
        orphan = subprocess.Popen(
            [FAKE, "serve", "--listen", "unix:" + gateway.socket_of(company), "--trust-headers"],
            env={**os.environ, "GCSE_STORAGE_URI": f"sqlite3://{directory}/book.gnucash"},
            pass_fds=(lock,), stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        self.addCleanup(orphan.kill)
        self.addCleanup(orphan.stdout.close)
        os.close(lock)
        self.assertIn("ready", orphan.stdout.readline())

        gateway.start()
        _, entry = gateway.wait_for(lambda entry: entry.get("state") == "evicting")
        self.assertEqual(entry["pid"], orphan.pid)
        gateway.wait_state(company["id"], "ready")
        self.assertEqual(orphan.wait(timeout=10), 0)
        starts = self.starts(company)
        self.assertEqual(len(starts), 2)
        self.assertNotEqual(starts[1]["pid"], orphan.pid)
        self.assertIn("--break-lock", starts[1]["arguments"])
        self.assertEqual(gateway.stop(), 0)

    def test_only_so_many_load_at_once(self):
        gateway = self.gateway
        companies = [self.company(f"Bolag {number}", plan=[{"ready": True, "delay": 0.4}])
                     for number in range(5)]
        gateway.start()
        for company in companies:
            gateway.wait_state(company["id"], "ready")
        loading, most = set(), 0
        for entry in gateway.log:
            if entry.get("event") != "company":
                continue
            if entry["state"] == "starting":
                loading.add(entry["company"])
            elif entry["state"] != "waiting":
                loading.discard(entry["company"])
            most = max(most, len(loading))
        self.assertEqual(most, 2)
        self.assertEqual(gateway.stop(), 0)
        for company in companies:
            self.assertEqual(gateway.states(company["id"])[-1], "stopped")

    def test_one_gateway_for_a_data_directory(self):
        gateway = self.gateway
        gateway.start()
        code, out, error = gateway.run("serve")
        self.assertEqual((code, out), (4, ""))
        self.assertIn("gateway.running", error)
        self.assertEqual(gateway.stop(), 0)
        # When it has stopped, the directory is free again.
        gateway.start()
        self.assertEqual(gateway.stop(), 0)

    def test_the_directories_are_still_nobody_elses(self):
        gateway = self.gateway
        os.chmod(os.path.join(gateway.data, "run"), 0o755)
        code, out, error = gateway.run("serve")
        self.assertEqual((code, out), (1, ""))
        self.assertIn("data-dir.open", error)
        os.chmod(os.path.join(gateway.data, "run"), 0o700)
        other = Gateway(BINARY)
        self.addCleanup(other.close)
        code, _, error = other.run("serve")
        self.assertEqual(code, 1)
        self.assertIn("gcse-gateway init", error)

    def test_a_company_is_removed_by_command_when_no_gateway_runs(self):
        gateway = self.gateway
        company = gateway.json("company", "add", "--name", "Provet AB")
        other = gateway.json("company", "add", "--name", "Andra AB")
        for arguments in (("company", "remove"), ("company", "remove", company["id"]),
                          ("company", "remove", "--confirm", "Provet AB"),
                          ("company", "list", company["id"]), ("company", "list", "--confirm", "Provet AB")):
            self.assertEqual(gateway.run(*arguments)[0], 2, arguments)
        remove = ("company", "remove", company["id"], "--confirm", "Provet AB")
        gateway.start()
        gateway.wait_state(company["id"], "ready")
        code, _, error = gateway.run(*remove)
        self.assertEqual(code, 1)
        self.assertIn("company.lock-held", error)
        self.assertEqual(gateway.stop(), 0)

        gone = gateway.json(*remove)
        self.assertEqual((gone["id"], gone["name"]), (company["id"], "Provet AB"))
        self.assertTrue(gone["trash"].startswith(os.path.join(gateway.data, "trash", company["id"] + "-")))
        self.assertTrue(os.path.isdir(gone["trash"]))
        self.assertEqual([one["id"] for one in gateway.json("company", "list")["items"]], [other["id"]])
        code, _, error = gateway.run(*remove)
        self.assertEqual(code, 1)
        self.assertIn("company.not-found", error)
        # The gateway runs the others and knows nothing of it.
        self.assertEqual(gateway.start()["companies"], 1)
        gateway.wait_state(other["id"], "ready")
        self.assertEqual(gateway.states(company["id"]), [])
        self.assertEqual(gateway.stop(), 0)

    def test_a_company_that_cannot_be_made_leaves_nothing_behind(self):
        gateway = self.gateway
        code, out, error = gateway.run("company", "add", "--name", "FAIL AB")
        self.assertEqual((code, out), (1, ""))
        self.assertIn("storage.failed", error)
        self.assertEqual(os.listdir(os.path.join(gateway.data, "companies")), [])
        self.assertEqual(gateway.json("company", "list")["items"], [])
        # Who is to be its administrator has to be someone.
        code, _, error = gateway.run("company", "add", "--name", "X", "--administrator", "nobody")
        self.assertEqual(code, 1)
        self.assertIn("user.not-found", error)
        self.assertEqual(os.listdir(os.path.join(gateway.data, "companies")), [])
        for arguments in (("company",), ("company", "fly"), ("company", "add"), ("company", "adopt"),
                          ("company", "adopt", "--file", "a", "--database", "b")):
            self.assertEqual(gateway.run(*arguments)[0], 2, arguments)
        for arguments in (("--language", "de"), ("--timezone", "../../etc/passwd"), ("--timezone", "/etc/localtime")):
            code, _, error = gateway.run("company", "add", "--name", "X", *arguments)
            self.assertEqual(code, 1, arguments)
        self.assertEqual(os.listdir(os.path.join(gateway.data, "companies")), [])
        gateway.json("user", "add", "anna")
        made = gateway.json("company", "add", "--name", "Annas AB", "--administrator", "anna",
                            "--organisation-number", "556000-0000")
        self.assertEqual(made["organisation_number"], "556000-0000")


class WithTheBookHost(unittest.TestCase):
    """The book host is gcse-server."""

    def setUp(self):
        self.gateway = Gateway(BINARY)
        self.addCleanup(self.gateway.close)
        self.gateway.settings["server-binary"] = BOOK_HOST
        self.gateway.book_hosts = {"first-backoff-ms": 100}
        self.gateway.write_config()
        self.gateway.init()

    def call(self, company, method, path, body=None, role="administrator", user="anna"):
        """A request to the company's book host, as the gateway will send them."""
        connection = UnixConnection(self.gateway.socket_of(company))
        try:
            headers = {"X-GCSE-User": user, "X-GCSE-Role": role}
            data = None
            if body is not None:
                data = json.dumps(body).encode()
                headers["Content-Type"] = "application/json"
                headers["Idempotency-Key"] = os.urandom(8).hex()
            connection.request(method, f"/api/v1/companies/{company['id']}{path}", body=data, headers=headers)
            response = connection.getresponse()
            return Answer(response.status, response.getheaders(), response.read())
        finally:
            connection.close()

    def pid_of(self, company):
        """The process that listens on the company's socket."""
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            sock.connect(self.gateway.socket_of(company))
            pid, _, _ = struct.unpack("3i", sock.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12))
            return pid
        finally:
            sock.close()

    def test_a_company_is_made_served_and_outlives_its_book_host(self):
        gateway = self.gateway
        company = gateway.json("company", "add", "--name", "Provbolaget AB", "--organisation-number", "556000-0000",
                               "--language", LANGUAGE)
        directory = gateway.company_directory(company)
        self.assertEqual(os.stat(os.path.join(directory, "book.gnucash")).st_mode & 0o777, 0o600)
        gateway.start()
        _, ready = gateway.wait_state(company["id"], "ready", timeout=120)
        self.assertGreaterEqual(ready["load_ms"], 0)

        served = self.call(company, "GET", "")
        self.assertEqual(served.status, 200, served)
        self.assertEqual((served.json["id"], served.json["name"]), (company["id"], "Provbolaget AB"))
        account = self.call(company, "POST", "/accounts", {"number": "1930", "name": "Företagskonto", "type": "bank"})
        self.assertEqual(account.status, 201, account)
        # The role that the gateway says is the one that the book host holds to.
        refused = self.call(company, "POST", "/accounts", {"number": "1940", "name": "X", "type": "bank"},
                            role="reader")
        self.assertEqual(refused.status, 403)

        # Where the books are is not to be read off the process.
        pid = self.pid_of(company)
        for name in ("environ", "cmdline"):
            self.assertNotIn(b"book.gnucash", shown_of(pid, name), name)
        # Nor is anything else of it, or of the gateway, for another
        # process of the same user to read.
        for process in (pid, gateway.process.pid):
            self.assertTrue(keeps_to_itself(process))

        # The book host is killed: it is started again, breaks the lock it
        # left, and what was entered is there.
        mark = len(gateway.log)
        os.kill(pid, signal.SIGKILL)
        gateway.wait_state(company["id"], "backoff", after=mark)
        gateway.wait_state(company["id"], "ready", timeout=120, after=mark)
        self.assertNotEqual(self.pid_of(company), pid)
        accounts = self.call(company, "GET", "/accounts", role="reader")
        self.assertEqual([one["number"] for one in accounts.json["items"]], ["1930"])
        # What the book host logs is passed on, with whose it is.
        self.assertTrue(any(entry.get("event") == "request" and entry.get("company") == company["id"]
                            and entry.get("user") == "anna" for entry in gateway.log))

        self.assertEqual(gateway.stop(), 0)
        self.assertFalse(os.path.exists(gateway.socket_of(company)))
        # Stopped in good order, it starts again without anything to break.
        gateway.start()
        gateway.wait_state(company["id"], "ready", timeout=120)
        self.assertEqual(self.call(company, "GET", "/accounts").status, 200)
        self.assertEqual(gateway.stop(), 0)

    def test_books_that_exist_are_taken_in(self):
        gateway = self.gateway
        book = os.path.join(gateway.directory, "old.gnucash")
        made = subprocess.run(
            [BOOK_HOST, "create", "--name", "Gamla bolaget AB", "--language", LANGUAGE],
            env={**gateway.environment(), "GCSE_STORAGE_URI": "sqlite3://" + book},
            capture_output=True, text=True, timeout=120)
        self.assertEqual(made.returncode, 0, made.stderr)
        original = json.loads(made.stdout)

        company = gateway.json("company", "adopt", "--file", book, "--language", LANGUAGE)
        self.assertEqual((company["id"], company["name"], company["storage"]),
                         (original["id"], "Gamla bolaget AB", "sqlite"))
        # A copy is what the gateway keeps; what it was given is as it was.
        self.assertTrue(os.path.exists(book))
        # The same company is not taken in twice.
        code, _, error = gateway.run("company", "adopt", "--file", book, "--language", LANGUAGE)
        self.assertEqual(code, 1)
        self.assertIn("company.exists", error)
        self.assertEqual(len(os.listdir(os.path.join(gateway.data, "companies"))), 1)
        # What is no book is not taken in, and leaves nothing.
        with open(os.path.join(gateway.directory, "text"), "w") as file:
            file.write("no book\n")
        for wrong in (os.path.join(gateway.directory, "text"), os.path.join(gateway.directory, "none")):
            self.assertEqual(gateway.run("company", "adopt", "--file", wrong, "--language", LANGUAGE)[0], 1, wrong)
        self.assertEqual(len(os.listdir(os.path.join(gateway.data, "companies"))), 1)
        code, _, error = gateway.run("company", "adopt", "--database", "gcse_x")
        self.assertEqual(code, 1)
        self.assertIn("[postgres]", error)

        gateway.start()
        gateway.wait_state(company["id"], "ready", timeout=120)
        self.assertEqual(self.call(company, "GET", "").json["name"], "Gamla bolaget AB")
        self.assertEqual(gateway.stop(), 0)

    def test_a_book_that_was_left_half_written_is_put_right(self):
        gateway = self.gateway
        book = os.path.join(gateway.directory, "whole.gnucash")
        made = subprocess.run(
            [BOOK_HOST, "create", "--name", "Avbrutna bolaget AB", "--language", LANGUAGE],
            env={**gateway.environment(), "GCSE_STORAGE_URI": "sqlite3://" + book},
            capture_output=True, text=True, timeout=120)
        self.assertEqual(made.returncode, 0, made.stderr)
        # What a program that is killed in the middle of a change leaves: a
        # book with some of it, and beside it what takes that away again.
        half = os.path.join(gateway.directory, "half.gnucash")
        changing = sqlite3.connect(book, isolation_level=None)
        self.addCleanup(changing.close)
        changing.execute("PRAGMA cache_size = 1")
        changing.execute("BEGIN")
        changing.execute("DELETE FROM slots")
        changing.execute("CREATE TABLE much (text TEXT)")
        changing.executemany("INSERT INTO much VALUES (?)", [("x" * 1000,)] * 500)
        shutil.copyfile(book, half)
        shutil.copyfile(book + "-journal", half + "-journal")
        self.assertGreater(os.path.getsize(half + "-journal"), 0)
        changing.execute("ROLLBACK")
        before = open(half, "rb").read()
        self.assertNotEqual(before, open(book, "rb").read())

        company = gateway.json("company", "adopt", "--file", half, "--language", LANGUAGE)
        self.assertEqual((company["id"], company["name"]), (json.loads(made.stdout)["id"], "Avbrutna bolaget AB"))
        self.assertEqual(open(half, "rb").read(), before)
        with contextlib.closing(sqlite3.connect(
                os.path.join(gateway.company_directory(company), "book.gnucash"))) as copy:
            self.assertEqual(copy.execute("SELECT name FROM sqlite_master WHERE name = 'much'").fetchall(), [])

    def test_a_directory_that_was_made_after_the_move_to_the_trash_is_taken_away(self):
        gateway = self.gateway
        company = gateway.json("company", "add", "--name", "Sena bolaget AB", "--language", LANGUAGE)
        directory = gateway.company_directory(company)
        gone = gateway.json("company", "remove", company["id"], "--confirm", "Sena bolaget AB")
        os.mkdir(directory, 0o700)
        with open(os.path.join(directory, "lock"), "w"):
            pass
        gateway.start()
        self.assertEqual(gateway.stop(), 0)
        self.assertFalse(os.path.exists(directory))
        self.assertTrue(os.path.isfile(os.path.join(gone["trash"], "book.gnucash")))
        # What holds anything else is left as it is.
        os.mkdir(directory, 0o700)
        with open(os.path.join(directory, "note"), "w"):
            pass
        gateway.start()
        self.assertEqual(gateway.stop(), 0)
        self.assertTrue(os.path.exists(os.path.join(directory, "note")))

    def test_the_supporting_documents_come_along_with_the_books(self):
        gateway = self.gateway
        receipts = [b"%PDF-1.4 the receipt\n", b"a note about the lunch\n", b"a picture that is lost\n"]
        names = [hashlib.sha256(receipt).hexdigest() for receipt in receipts]
        host = BookHost(BOOK_HOST)
        self.addCleanup(host.close)
        host.create("Gamla bolaget AB")
        host.start()
        for number, receipt in enumerate(receipts):
            self.assertEqual(host.request("POST", f"/documents?name=receipt-{number}", body=receipt).status, 201)
        self.assertEqual(host.stop(), 0)
        book = host.storage[len("sqlite3://"):]
        beside = book + ".documents"
        self.assertEqual(sorted(name for _, _, files in os.walk(beside) for name in files), sorted(names))

        # What is no document's file is left behind, also when its name is
        # like one, and a link is not followed.
        shelf = os.path.join(beside, names[0][:2])
        secret = os.path.join(gateway.directory, "secret")
        for path in (secret, os.path.join(beside, "notes.txt"), os.path.join(shelf, "f" * 63),
                     os.path.join(beside, "draft-1-1")):
            with open(path, "w") as file:
                file.write("not a document\n")
        os.symlink(secret, os.path.join(shelf, names[0][:2] + "0" * 62))
        os.unlink(os.path.join(beside, names[2][:2], names[2]))

        companies = os.path.join(gateway.data, "companies")

        def adopt(*arguments):
            return gateway.run("company", "adopt", "--file", book, "--language", LANGUAGE, *arguments)

        # A directory that is not there is a mistake, and leaves nothing.
        code, _, error = adopt("--documents", os.path.join(gateway.directory, "none"))
        self.assertEqual(code, 1)
        self.assertIn("storage.missing", error)
        self.assertEqual(os.listdir(companies), [])
        self.assertEqual(gateway.run("company", "add", "--name", "X", "--documents", beside)[0], 2)

        # Without being told, the directory beside the book is taken.
        code, out, error = adopt("--json")
        self.assertEqual(code, 0, error)
        company = json.loads(out)
        self.assertEqual(company["documents"], {"files": 3, "missing": 1, "changed": 0})
        self.assertIn("1 are not there", error)
        kept = os.path.join(gateway.company_directory(company), "documents")
        self.assertEqual(sorted(name for _, _, files in os.walk(kept) for name in files), sorted(names[:2]))
        for directory, _, files in os.walk(kept):
            self.assertEqual(os.stat(directory).st_mode & 0o777, 0o700, directory)
            for name in files:
                self.assertEqual(os.stat(os.path.join(directory, name)).st_mode & 0o777, 0o600, name)
        # What was given is as it was.
        self.assertTrue(os.path.exists(os.path.join(shelf, names[0])))

        # Taken in again it is refused, and the files that were copied for it go.
        code, _, error = adopt()
        self.assertEqual(code, 1)
        self.assertIn("company.exists", error)
        self.assertEqual(os.listdir(companies), [company["directory"]])

        gateway.start()
        gateway.wait_state(company["id"], "ready", timeout=120)
        listed = self.call(company, "GET", "/documents").json["items"]
        first = next(one for one in listed if one["name"] == "receipt-0")
        content = self.call(company, "GET", f"/documents/{first['id']}/content")
        self.assertEqual((content.status, content.body), (200, receipts[0]))
        self.assertEqual(gateway.stop(), 0)

    @unittest.skipUnless(os.environ.get("GCSE_PG_URL"), "only where a PostgreSQL server is at hand")
    def test_a_company_in_a_database_of_its_own(self):
        gateway = self.gateway
        # util/se/pg-env: the role gnc with the password gnc may make databases.
        gateway.postgres = {"host": "127.0.0.1", "user": "gnc", "password": "gnc"}
        gateway.write_config()
        company = gateway.json("company", "add", "--name", "Databasbolaget AB", "--language", LANGUAGE)
        database = "gcse_" + company["directory"]
        self.addCleanup(psql, f"DROP DATABASE IF EXISTS {database} WITH (FORCE)")
        self.assertEqual(company["storage"], "postgres")
        # No book in the directory: only the company's lock will be there.
        self.assertEqual(os.listdir(gateway.company_directory(company)), [])

        gateway.start()
        gateway.wait_state(company["id"], "ready", timeout=120)
        self.assertEqual(self.call(company, "GET", "").json["name"], "Databasbolaget AB")
        self.assertEqual(self.call(company, "POST", "/accounts",
                                   {"number": "1930", "name": "Företagskonto", "type": "bank"}).status, 201)
        pid = self.pid_of(company)
        for name in ("environ", "cmdline"):
            self.assertNotIn(b"postgres://", shown_of(pid, name), name)
        self.assertEqual(gateway.stop(), 0)
        # The address of the database, which has the password in it, is in no log.
        self.assertNotIn("postgres://", json.dumps(gateway.log))
        self.assertNotIn(b"postgres://", gateway.stored())

        # The same database can be taken in by another gateway, where it is.
        other = Gateway(BINARY)
        self.addCleanup(other.close)
        other.settings["server-binary"] = BOOK_HOST
        other.postgres = dict(gateway.postgres)
        other.write_config()
        other.init()
        taken = other.json("company", "adopt", "--database", database, "--language", LANGUAGE)
        self.assertEqual((taken["id"], taken["storage"]), (company["id"], "postgres"))
        for wrong in ("no_such_database", "Robert'); DROP TABLE users;--"):
            self.assertEqual(other.run("company", "adopt", "--database", wrong, "--language", LANGUAGE)[0], 1)

        # Removed, its database has another name, by which it is found again.
        # A server that cannot be reached right then is tried the next time.
        reachable = dict(other.postgres)
        other.postgres["port"] = "1"
        other.write_config()
        code, out, error = other.run("company", "remove", company["id"], "--confirm", "Databasbolaget AB")
        self.assertEqual(code, 0, error)
        self.assertIn("still where they were", error)
        self.assertEqual(other.json("company", "list")["items"], [])
        self.assertTrue(os.path.isdir(other.company_directory(taken)))
        other.postgres = reachable
        other.write_config()
        other.start()
        self.assertEqual(other.stop(), 0)
        self.assertFalse(os.path.exists(other.company_directory(taken)))
        kept = os.listdir(os.path.join(other.data, "trash"))
        self.assertEqual(len(kept), 1)
        renamed = "gcse_trash_" + kept[0].replace("-", "_").lower()
        self.addCleanup(psql, f"DROP DATABASE IF EXISTS {renamed} WITH (FORCE)")
        with open(os.path.join(other.data, "trash", kept[0], "company.json")) as file:
            self.assertEqual(json.load(file)["database"], renamed)
        self.assertEqual(other.run("company", "adopt", "--database", database, "--language", LANGUAGE)[0], 1)
        back = other.json("company", "adopt", "--database", renamed, "--language", LANGUAGE)
        self.assertEqual(back["id"], company["id"])

        # A server that is not there is said to be so, without the password.
        gateway.postgres = {"host": "127.0.0.1", "port": "1", "user": "gnc", "password": "ett-hemligt-ord"}
        gateway.write_config()
        code, out, error = gateway.run("company", "add", "--name", "X")
        self.assertEqual((code, out), (1, ""))
        self.assertIn("storage.unreachable", error)
        self.assertNotIn("ett-hemligt-ord", error)
        self.assertEqual(len(os.listdir(os.path.join(gateway.data, "companies"))), 1)


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit("usage: test-supervisor.py PATH/TO/gcse-gateway PATH/TO/gcse-server")
    BINARY = sys.argv.pop(1)
    BOOK_HOST = sys.argv.pop(1)
    unittest.main(verbosity=2)
