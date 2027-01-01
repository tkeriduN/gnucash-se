#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""Book hosts on demand: a company rests until somebody asks for it, and
again when nothing has used it for a while.

    test-on-demand.py PATH/TO/gcse-gateway PATH/TO/gcse-server

Most of it is run against the program that stands in for the book host
(fake-book-host.py); the last part against the real one. Only Python's
standard library. Design: docs/design/23-local-mode-and-packages.md,
section 2.
"""

import http.client
import json
import os
import sqlite3
import sys
import threading
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "server", "test"))
from gateway import Gateway  # noqa: E402
from bookhost import LANGUAGE, Answer, EventStream  # noqa: E402

BINARY = ""
BOOK_HOST = ""
FAKE = os.path.join(HERE, "fake-book-host.py")


def wait_until(condition, timeout=10):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if condition():
            return True
        time.sleep(0.05)
    return condition()


class OnDemand(unittest.TestCase):
    """A gateway that reads books in on demand, and a user with a key."""

    server_binary = None
    idle_stop = 600

    def setUp(self):
        self.gateway = Gateway(BINARY)
        self.addCleanup(self.gateway.close)
        self.gateway.settings["server-binary"] = self.server_binary or FAKE
        self.gateway.book_hosts = {"first-backoff-ms": 50, "stop-timeout-ms": 5000, "start-timeout-ms": 60000,
                                   "on-demand": "yes", "idle-stop-ms": self.idle_stop}
        self.gateway.write_config()
        self.gateway.init()
        self.gateway.json("user", "add", "anna", "--admin")
        self.key = self.gateway.json("key", "add", "anna")["token"]
        self.port = None

    def company(self, name="Provbolaget AB", plan=None):
        company = self.gateway.json("company", "add", "--name", name, "--administrator", "anna",
                                    "--language", LANGUAGE)
        if plan is not None:
            with open(os.path.join(self.gateway.company_directory(company), "plan.json"), "w") as file:
                json.dump(plan, file)
        return company

    def start(self):
        ready = self.gateway.start()
        self.port = int(ready["url"].rsplit(":", 1)[1])
        return ready

    def call(self, method, path, body=None, company=None, headers=None, timeout=60):
        if company:
            path = f"/companies/{company['id']}{path}"
        headers = {"Authorization": "Bearer " + self.key, **(headers or {})}
        data = None
        if body is not None:
            data = json.dumps(body).encode()
            headers["Content-Type"] = "application/json"
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=timeout)
        try:
            connection.request(method, "/api/v1" + path, body=data, headers=headers)
            response = connection.getresponse()
            return Answer(response.status, response.getheaders(), response.read())
        finally:
            connection.close()

    def events(self, company):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=20)
        connection.request("GET", f"/api/v1/companies/{company['id']}/events",
                           headers={"Authorization": "Bearer " + self.key, "Accept": "text/event-stream"})
        return EventStream(connection, connection.getresponse())

    def state(self, company):
        """What the API says of the company right now."""
        listed = self.call("GET", "/companies")
        self.assertEqual(listed.status, 200, listed)
        return next(one["state"] for one in listed.json["items"] if one["id"] == company["id"])

    def open(self, company, timeout=60):
        """Ask for the company the way a client does: again, for as long as
        the answer is that it is being read."""
        deadline = time.monotonic() + timeout
        while True:
            answer = self.call("GET", "/accounts", company=company)
            if answer.code != "company.loading" or time.monotonic() > deadline:
                return answer
            time.sleep(0.05)

    def starts(self, company):
        """Every time the company's book host was started with "serve"."""
        path = os.path.join(self.gateway.company_directory(company), "starts.jsonl")
        try:
            with open(path) as file:
                return [start for start in map(json.loads, file) if start["arguments"][0] == "serve"]
        except OSError:
            return []

    def clean_stop(self, company):
        """What the control database remembers of how the company's book
        host was last stopped."""
        control = sqlite3.connect(os.path.join(self.gateway.data, "control.sqlite"), timeout=10)
        try:
            return control.execute("SELECT clean_stop FROM companies WHERE id = ?", (company["id"],)).fetchone()[0]
        finally:
            control.close()


class WithTheStandIn(OnDemand):
    def test_a_company_rests_until_it_is_asked_for_and_again_when_nobody_does(self):
        gateway = self.gateway
        company = self.company()
        ready = self.start()
        self.assertEqual(ready["companies"], 1)
        # Nothing was started: no process, and the company's lock is free.
        gateway.wait_state(company["id"], "resting")
        self.assertEqual(gateway.states(company["id"]), ["resting"])
        self.assertEqual(self.starts(company), [])
        self.assertEqual(self.state(company), "resting")
        # Looking at the list of companies wakes nothing.
        time.sleep(0.3)
        self.assertEqual(self.starts(company), [])

        # The first one to ask is told that the books are being read, and
        # to ask again in a second.
        first = self.call("GET", "/accounts", company=company)
        self.assertEqual((first.status, first.code, first.headers.get("retry-after")),
                         (503, "company.loading", "1"), first)
        gateway.wait_state(company["id"], "ready")
        answer = self.open(company)
        self.assertEqual(answer.status, 200, answer)
        self.assertEqual(answer.json["company"], company["id"])
        self.assertEqual(self.state(company), "ready")
        (start,) = self.starts(company)
        self.assertNotIn("--break-lock", start["arguments"])

        # Nothing uses it: after the time that is set it is stopped in good
        # order, and that is remembered.
        stopping, _ = gateway.wait_state(company["id"], "stopping", timeout=10)
        gateway.wait_state(company["id"], "resting", after=stopping)
        self.assertEqual(gateway.states(company["id"]),
                         ["resting", "waiting", "starting", "ready", "stopping", "resting"])
        self.assertTrue(wait_until(lambda: self.clean_stop(company) == 1))
        self.assertFalse(os.path.exists(gateway.socket_of(company)))
        self.assertEqual(self.state(company), "resting")

        # Asked for again, it is read again; there is nothing to break.
        self.assertEqual(self.open(company).status, 200)
        self.assertEqual(len(self.starts(company)), 2)
        self.assertNotIn("--break-lock", self.starts(company)[1]["arguments"])
        # The gateway stops in good order with one that runs and, later,
        # one that rests.
        self.assertEqual(gateway.stop(), 0)
        self.assertEqual(self.clean_stop(company), 1)

    def test_what_is_being_used_is_not_put_to_rest(self):
        gateway = self.gateway
        company = self.company(plan=[{"ready": True, "slow": 2.0}])
        self.start()
        self.assertEqual(self.open(company).status, 200)
        # A request that takes longer than the time that is set: the book
        # host is there to answer it.
        slow = self.call("GET", "/accounts?slow=yes", company=company)
        self.assertEqual(slow.status, 200, slow)
        self.assertEqual(gateway.states(company["id"]), ["resting", "waiting", "starting", "ready"])
        # A stream that is open: for as long as somebody listens.
        stream = self.events(company)
        self.addCleanup(stream.close)
        self.assertEqual(stream.status, 200)
        self.assertIn("id", stream.next())
        time.sleep(self.idle_stop / 1000 * 3)
        self.assertEqual(gateway.states(company["id"]), ["resting", "waiting", "starting", "ready"])
        # Nobody listens any more: it rests.
        stream.close()
        stopping, _ = gateway.wait_state(company["id"], "stopping", timeout=10)
        gateway.wait_state(company["id"], "resting", after=stopping, timeout=10)
        self.assertEqual(len(self.starts(company)), 1)

    def test_asked_for_on_its_way_to_rest_it_is_started_again(self):
        gateway = self.gateway
        company = self.company(plan=[{"ready": True, "linger": 1.0}])
        self.start()
        self.assertEqual(self.open(company).status, 200)
        gateway.wait_state(company["id"], "stopping", timeout=10)
        # It is neither there nor gone: the one who asks waits for it.
        self.assertEqual(self.state(company), "resting")
        asked = self.call("GET", "/accounts", company=company)
        self.assertEqual((asked.status, asked.code), (503, "company.loading"), asked)
        self.assertEqual(self.open(company).status, 200)
        states = gateway.states(company["id"])
        self.assertEqual(states[:8], ["resting", "waiting", "starting", "ready", "stopping", "waiting", "starting",
                                      "ready"], states)
        self.assertEqual(len(self.starts(company)), 2)
        # It had stopped in good order in between.
        self.assertNotIn("--break-lock", self.starts(company)[1]["arguments"])

    def test_one_that_ends_with_nobody_there_is_not_started_for_nobody(self):
        gateway = self.gateway
        # It gets ready and then ends by itself, as a crash would have it.
        company = self.company(plan=[{"ready": True, "then_exit": 1, "after": 0.3}, {"ready": True}])
        other = self.company("Andra Bolaget AB", plan=[{"ready": True, "then_exit": 3, "after": 0.3},
                                                       {"ready": True}])
        self.start()
        for one in (company, other):
            first = self.call("GET", "/accounts", company=one)
            self.assertEqual(first.code, "company.loading", first)
            was_ready, _ = gateway.wait_state(one["id"], "ready")
            gateway.wait_state(one["id"], "resting", after=was_ready, timeout=10)
            self.assertEqual(gateway.states(one["id"]), ["resting", "waiting", "starting", "ready", "resting"])
        time.sleep(0.5)
        self.assertEqual((len(self.starts(company)), len(self.starts(other))), (1, 1))
        # What the first left in the storage is broken when it is asked
        # for; the second said "start me again", which is an end in good
        # order.
        self.assertTrue(wait_until(lambda: self.clean_stop(other) == 1))
        self.assertEqual(self.clean_stop(company), 0)
        self.assertEqual(self.open(company).status, 200)
        self.assertEqual(self.open(other).status, 200)
        self.assertIn("--break-lock", self.starts(company)[1]["arguments"])
        self.assertNotIn("--break-lock", self.starts(other)[1]["arguments"])

    def test_one_that_ends_while_it_is_used_is_there_for_the_next_request(self):
        gateway = self.gateway
        company = self.company(plan=[{"ready": True, "then_exit": 1, "after": 1.0, "slow": 5.0}, {"ready": True}])
        self.start()
        self.assertEqual(self.open(company).status, 200)
        # The request was taken and never answered: what was only to be
        # read can be asked for again, and the book host is on its way.
        lost = self.call("GET", "/accounts?slow=yes", company=company)
        self.assertEqual((lost.status, lost.code), (503, "company.loading"), lost)
        # Started again at once, or by the one who asks again: which of
        # them is a matter of what the gateway learnt first.
        self.assertEqual(self.open(company).status, 200)
        self.assertEqual(len(self.starts(company)), 2)
        self.assertIn("--break-lock", self.starts(company)[1]["arguments"])
        self.assertNotIn("failed", gateway.states(company["id"]))

    def test_one_that_cannot_be_started_fails_as_it_always_did(self):
        gateway = self.gateway
        company = self.company(plan=[{"exit": 5}])
        locked = self.company("Låsta Bolaget AB", plan=[{"exit": 4}])
        self.start()
        self.assertEqual(self.call("GET", "/accounts", company=company).code, "company.loading")
        gateway.wait_state(company["id"], "failed")
        refused = self.call("GET", "/accounts", company=company)
        self.assertEqual((refused.status, refused.code, refused.headers.get("retry-after")),
                         (503, "company.unavailable", "30"), refused)
        self.assertEqual(self.state(company), "unavailable")
        self.assertEqual(self.call("GET", "/accounts", company=locked).code, "company.loading")
        gateway.wait_state(locked["id"], "locked")
        self.assertEqual(self.state(locked), "unavailable")
        # Asking again starts nothing.
        time.sleep(0.3)
        self.assertEqual((len(self.starts(company)), len(self.starts(locked))), (1, 1))

    def test_a_company_that_is_made_is_read_at_once(self):
        gateway = self.gateway
        self.start()
        made = self.call("POST", "/companies", {"name": "Nya Bolaget AB", "language": LANGUAGE},
                         headers={"Idempotency-Key": "nya-bolaget-1"}, timeout=120)
        self.assertEqual(made.status, 201, made)
        # Whoever made it is about to open it.
        gateway.wait_state(made.json["id"], "ready")
        self.assertIn(made.json["state"], ("loading", "ready"))
        self.assertEqual(gateway.states(made.json["id"])[:2], ["resting", "waiting"])

    def test_what_is_set_is_read_or_refused(self):
        gateway = self.gateway
        for name, value, said in (("on-demand", "sometimes", "yes or no"),
                                  ("idle-stop-ms", "0", "at least 1"),
                                  ("idle-stop-ms", "soon", "at least 1"),
                                  ("most-running", "-1", "a number"),
                                  ("most-running", "many", "a number")):
            gateway.book_hosts = {name: value}
            gateway.write_config()
            code, out, error = gateway.run("serve")
            self.assertEqual((code, out), (1, ""), (name, value, error))
            self.assertIn("config.invalid", error)
            self.assertIn(said, error, (name, value))


class WithALimit(OnDemand):
    """At most two book hosts at once, and nothing rests by itself."""

    idle_stop = 600000

    def setUp(self):
        super().setUp()
        self.gateway.book_hosts["most-running"] = 2
        self.gateway.write_config()

    def test_the_one_unused_the_longest_gives_way_and_one_in_use_never_does(self):
        gateway = self.gateway
        slow = [{"ready": True, "slow": 3.0}]
        a, b, c = (self.company(name, plan=slow) for name in ("Alfa AB", "Beta AB", "Gamma AB"))
        self.start()
        self.assertEqual(self.open(a).status, 200)
        self.assertEqual(self.open(b).status, 200)
        # Alfa is used again: Beta is the one that has gone unused the longest.
        time.sleep(0.1)
        self.assertEqual(self.open(a).status, 200)
        self.assertEqual([self.state(one) for one in (a, b, c)], ["ready", "ready", "resting"])
        first = self.call("GET", "/accounts", company=c)
        self.assertEqual((first.status, first.code), (503, "company.loading"), first)
        self.assertEqual(self.open(c).status, 200)
        self.assertEqual(gateway.states(b["id"])[-2:], ["stopping", "resting"])
        self.assertEqual(gateway.states(a["id"]), ["resting", "waiting", "starting", "ready"])
        # Never more than two at once: Gamma was started when Beta had stopped.
        stopping, _ = gateway.wait_state(b["id"], "stopping")
        rested, _ = gateway.wait_state(b["id"], "resting", after=stopping)
        started, _ = gateway.wait_state(c["id"], "starting")
        self.assertLess(rested, started)
        self.assertTrue(wait_until(lambda: self.clean_stop(b) == 1))

        # Both that run are in use: there is no room for a third, and
        # nobody is thrown out for it.
        answers = []
        busy = [threading.Thread(target=lambda one=one: answers.append(
            self.call("GET", "/accounts?slow=yes", company=one))) for one in (a, c)]
        for thread in busy:
            thread.start()
        time.sleep(0.5)
        full = self.call("GET", "/accounts", company=b)
        self.assertEqual((full.status, full.code, full.headers.get("retry-after")),
                         (503, "company.too-many-open", "5"), full)
        self.assertEqual(self.state(b), "resting")
        for thread in busy:
            thread.join(timeout=30)
        self.assertEqual([answer.status for answer in answers], [200, 200])
        self.assertEqual(len(self.starts(b)), 1)
        # A stream is a use as well.
        stream = self.events(a)
        self.addCleanup(stream.close)
        self.assertIn("id", stream.next())
        other = self.events(c)
        self.addCleanup(other.close)
        self.assertIn("id", other.next())
        self.assertEqual(self.call("GET", "/accounts", company=b).code, "company.too-many-open")
        # When one of them is let go of, it gives way.
        other.close()
        self.assertTrue(wait_until(
            lambda: self.call("GET", "/accounts", company=b).code != "company.too-many-open"))
        self.assertEqual(self.open(b).status, 200)
        self.assertEqual(gateway.states(c["id"])[-2:], ["stopping", "resting"])
        self.assertEqual(gateway.states(a["id"]), ["resting", "waiting", "starting", "ready"])


class WithTheBookHost(OnDemand):
    """The real one: what is in the books is there after a rest."""

    idle_stop = 1500

    def setUp(self):
        self.server_binary = BOOK_HOST
        super().setUp()

    def test_the_books_are_the_same_after_a_rest(self):
        gateway = self.gateway
        company = self.company()
        self.start()
        self.assertEqual(self.state(company), "resting")
        self.assertEqual(self.open(company, timeout=120).status, 200)
        made = self.call("POST", "/accounts", {"number": "2442", "name": "Skuld 3", "type": "payable"},
                         company=company, headers={"Idempotency-Key": "konto-2442"})
        self.assertEqual(made.status, 201, made)
        # Someone listens: it stays.
        stream = self.events(company)
        self.addCleanup(stream.close)
        self.assertEqual(stream.status, 200)
        self.assertIn("id", stream.next())
        time.sleep(self.idle_stop / 1000 * 2.5)
        self.assertEqual(self.state(company), "ready")
        stream.close()
        stopping, _ = gateway.wait_state(company["id"], "stopping", timeout=60)
        gateway.wait_state(company["id"], "resting", after=stopping, timeout=60)
        self.assertTrue(wait_until(lambda: self.clean_stop(company) == 1))
        # Nothing of it is left running, and its socket is gone.
        self.assertFalse(os.path.exists(gateway.socket_of(company)))

        # Read again, in good order: the account is there.
        answer = self.open(company, timeout=120)
        self.assertEqual(answer.status, 200, answer)
        self.assertIn("2442", [account["number"] for account in answer.json["items"]])
        self.assertEqual(gateway.states(company["id"]).count("starting"), 2)
        self.assertNotIn("backoff", gateway.states(company["id"]))
        self.assertEqual(gateway.stop(), 0)


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit("usage: test-on-demand.py PATH/TO/gcse-gateway PATH/TO/gcse-server")
    BINARY = sys.argv.pop(1)
    BOOK_HOST = sys.argv.pop(1)
    unittest.main(verbosity=2)
