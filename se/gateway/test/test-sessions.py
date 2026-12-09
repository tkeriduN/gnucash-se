#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""The gateway as a browser meets it: choosing a password with a link,
signing in and out, the cookie, and what keeps another site's page and a
guesser of passwords out.

    test-sessions.py PATH/TO/gcse-gateway PATH/TO/gcse-server

Only Python's standard library.
"""

import http.client
import json
import os
import re
import sqlite3
import statistics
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

PASSWORDS = {
    "anna": "korrekt häst batteri häftklammer",
    "bob": "bobs-egna-långa-lösenord",
    "eve": "eve-var-här-en-gång-2026",
    "frank": "frank-glömmer-aldrig-detta",
    "gun": "gun-har-också-ett-lösenord",
}

# Every secret that a test has used: none of them may be in the log.
SECRETS = set(PASSWORDS.values())

GATEWAY = None
PORT = 0
COMPANY = None
LINKS = {}


def token_of(link):
    return re.fullmatch(r".*/#set-password=([0-9a-f]{64})", link).group(1)


class Browser:
    """What a browser keeps and sends: the cookie, the page's origin and
    the value against requests from other sites."""

    def __init__(self, port=None, origin=None, host=None):
        self.port = port or PORT
        self.origin = origin or f"http://127.0.0.1:{self.port}"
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
            SECRETS.update((self.cookie.split("=", 1)[1], self.csrf))
        return answer

    def events(self, company):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=30)
        connection.request("GET", f"/api/v1/companies/{company['id']}/events",
                           headers={"Cookie": self.cookie, "Accept": "text/event-stream"})
        return EventStream(connection, connection.getresponse())


def signed_in(username):
    browser = Browser()
    answer = browser.sign_in(username, PASSWORDS[username])
    assert answer.status == 201, answer
    return browser


def choose_password(username, password, link=None):
    """Use the user's link, as the page that the link opens does."""
    token = token_of(link or LINKS[username])
    SECRETS.add(token)
    return Browser().call("POST", "/password-link", {"token": token, "password": password})


def log_rows(action=None):
    """The entries of the gateway's own log of who did what."""
    database = sqlite3.connect(f"file:{GATEWAY.data}/control.sqlite?mode=ro", uri=True)
    try:
        rows = database.execute(
            "SELECT action, actor, target, detail, login, request_id FROM audit_log ORDER BY id").fetchall()
    finally:
        database.close()
    return [row for row in rows if action is None or row[0] == action]


def setUpModule():
    global GATEWAY, PORT, COMPANY
    gateway = GATEWAY = Gateway(BINARY)
    gateway.settings.update({"server-binary": BOOK_HOST, "listen": "127.0.0.1:0"})
    gateway.book_hosts = {"first-backoff-ms": 100}
    gateway.write_config()
    gateway.init()
    LINKS["anna"] = gateway.json("user", "add", "anna", "--display-name", "Anna Berg", "--admin")["link"]
    for name in ("bob", "dan", "eve", "frank", "gun"):
        LINKS[name] = gateway.json("user", "add", name)["link"]
    COMPANY = gateway.json("company", "add", "--name", "Alfa AB", "--administrator", "anna", "--language", LANGUAGE)
    for name in ("bob", "frank", "gun"):
        gateway.json("member", "set", COMPANY["id"], name, "reader")
    ready = gateway.start()
    PORT = int(ready["url"].rsplit(":", 1)[1])
    gateway.wait_state(COMPANY["id"], "ready", timeout=120)
    # Dan never chooses a password; Eve chooses one and is then shut out.
    for name in ("anna", "bob", "eve", "frank", "gun"):
        chosen = choose_password(name, PASSWORDS[name])
        assert chosen.status == 204, chosen
    gateway.json("user", "set", "eve", "--disabled", "yes")


def tearDownModule():
    GATEWAY.close()


class SigningIn(unittest.TestCase):
    def test_a_password_lets_in_and_the_cookie_is_the_session(self):
        browser = Browser()
        self.assertEqual(browser.call("GET", "/server").json["sign_in"], ["password"])
        answer = browser.sign_in("anna", PASSWORDS["anna"])
        self.assertEqual(answer.status, 201, answer)
        self.assertEqual(set(answer.json), {"user", "display_name", "login", "permissions", "csrf_token"})
        self.assertEqual((answer.json["user"], answer.json["display_name"], answer.json["login"]),
                         ("anna", "Anna Berg", "browser"))
        self.assertEqual(answer.json["permissions"], ["users.manage", "companies.create", "audit.read"])
        self.assertRegex(answer.json["csrf_token"], r"^[0-9a-f]{64}$")
        self.assertEqual(answer.headers["cache-control"], "no-store")
        # Not for scripts to read and not sent along from other sites. This
        # gateway is reached without TLS on the machine itself, so the
        # cookie cannot be marked for TLS only; the port is in its name.
        self.assertRegex(answer.headers["set-cookie"],
                         rf"^gcse_session_{PORT}=[0-9a-f]{{64}}; Path=/; HttpOnly; SameSite=Strict$")
        again = browser.call("GET", "/session")
        self.assertEqual(again.json, answer.json)
        self.assertEqual([one["name"] for one in browser.call("GET", "/companies").json["items"]], ["Alfa AB"])
        # What is the company's is asked of its book host, as Anna.
        made = browser.call("POST", f"/companies/{COMPANY['id']}/accounts",
                            {"number": "1930", "name": "Företagskonto", "type": "bank"},
                            headers={"Idempotency-Key": "konto-1930-s"})
        self.assertEqual(made.status, 201, made)
        self.assertNotIn("set-cookie", made.headers)
        history = browser.call("GET", f"/companies/{COMPANY['id']}/history?order=desc&limit=1").json["items"]
        self.assertEqual(history[0]["signature"], "anna")
        # Neither the cookie nor what is derived from it is in the database.
        stored = GATEWAY.stored()
        self.assertNotIn(browser.cookie.split("=")[1].encode(), stored)
        self.assertNotIn(browser.csrf.encode(), stored)
        self.assertNotIn(PASSWORDS["anna"].encode(), stored)
        # That she signed in is in the log, once.
        mine = [row for row in log_rows("login.succeeded") if row[5] == answer.headers["x-request-id"]]
        self.assertEqual([(row[1], row[2], row[4]) for row in mine], [("anna", "anna", "browser")])

    def test_the_name_is_taken_in_capitals_too(self):
        browser = Browser()
        self.assertEqual(browser.sign_in("Bob", PASSWORDS["bob"]).json["user"], "bob")
        self.assertEqual(browser.call("GET", "/session").json["permissions"], [])

    def test_the_ways_to_fail_are_answered_alike(self):
        tried = {
            "nobody": Browser().sign_in("nobody-at-all", "ett-långt-fel-lösenord"),
            "invited": Browser().sign_in("dan", "ett-långt-fel-lösenord"),
            "disabled": Browser().sign_in("eve", PASSWORDS["eve"]),
            "wrong": Browser().sign_in("bob", "ett-långt-fel-lösenord"),
        }
        bodies = set()
        for case, answer in tried.items():
            self.assertEqual((answer.status, answer.code), (401, "auth.credentials-invalid"), case)
            self.assertNotIn("set-cookie", answer.headers, case)
            body = dict(answer.json)
            body.pop("request_id")
            bodies.add(json.dumps(body, sort_keys=True))
        self.assertEqual(len(bodies), 1, bodies)
        # A name that is no user's is not in the log: it may be a password
        # typed in the wrong field.
        failed = {row[5]: row for row in log_rows("login.failed")}
        nobody = failed[tried["nobody"].headers["x-request-id"]]
        self.assertEqual((nobody[1], nobody[2]), ("", ""))
        self.assertNotIn("nobody-at-all", json.dumps(log_rows()))
        wrong = failed[tried["wrong"].headers["x-request-id"]]
        self.assertEqual((wrong[1], wrong[2], wrong[4]), ("bob", "bob", "browser"))

    def test_a_name_that_is_no_users_costs_what_a_wrong_password_does(self):
        def spent(username, number):
            began = time.monotonic()
            answer = Browser().sign_in(username, f"ett-långt-fel-lösenord-{number}")
            self.assertEqual(answer.status, 401, answer)
            return time.monotonic() - began

        # Each kind in turn, so that what else the machine does falls on
        # both alike. Gun is tried four times: far from being shut out.
        known, unknown, invited = [], [], []
        for number in range(4):
            known.append(spent("gun", number))
            unknown.append(spent(f"nobody-{number}", number))
            invited.append(spent("dan", number))
        # Without the computation an answer would come a hundred times
        # sooner: that is what is looked for, on a machine that does other
        # things too.
        self.assertGreater(min(known), 0.01)
        for others in (unknown, invited):
            self.assertGreater(statistics.median(others), statistics.median(known) / 3, (known, others))
            self.assertLess(statistics.median(others), statistics.median(known) * 3, (known, others))
        Browser().sign_in("gun", PASSWORDS["gun"])

    def test_what_is_sent_has_to_be_a_sign_in_from_the_servers_own_page(self):
        browser = Browser()
        good = {"username": "bob", "password": PASSWORDS["bob"]}
        refused = browser.call("POST", "/session", good, origin=False)
        self.assertEqual((refused.status, refused.code), (403, "request.origin"))
        for origin in ("http://evil.example", f"https://127.0.0.1:{PORT}", "null"):
            refused = browser.call("POST", "/session", good, origin=origin)
            self.assertEqual((refused.status, refused.code), (403, "request.origin"), origin)
        for site in ("cross-site", "same-site", "none"):
            refused = browser.call("POST", "/session", good, headers={"Sec-Fetch-Site": site})
            self.assertEqual((refused.status, refused.code), (403, "request.origin"), site)
        refused = browser.call("POST", "/session", good, headers={"Content-Type": "text/plain"})
        self.assertEqual((refused.status, refused.code), (415, "request.media-type"))
        # A one-time code is how a book host on its own signs a browser in.
        refused = browser.call("POST", "/session", {"code": "abc"})
        self.assertEqual((refused.status, refused.code), (404, "session.unavailable"))
        for body in ({"username": "bob"}, {"password": "x" * 12}, {**good, "code": "abc"}, {**good, "extra": 1},
                     {"username": "b" * 65, "password": "x" * 12}, {"username": "bob", "password": "x" * 1025},
                     {"username": "", "password": "x" * 12}, {"username": 1, "password": "x" * 12}, [], "bob"):
            refused = browser.call("POST", "/session", body)
            self.assertEqual((refused.status, refused.code), (400, "request.invalid"), body)
        refused = browser.call("POST", "/session", raw=b'{"username": "bob", ')
        self.assertEqual((refused.status, refused.code), (400, "request.invalid"))
        self.assertEqual(browser.call("PUT", "/session", good).status, 405)
        self.assertEqual(browser.call("POST", "/session", good, headers={"Sec-Fetch-Site": "same-origin"}).status, 201)

    def test_a_planted_cookie_never_becomes_a_session(self):
        planted = f"gcse_session_{PORT}=" + "a" * 64
        browser = Browser()
        browser.cookie = planted
        answer = browser.sign_in("bob", PASSWORDS["bob"])
        self.assertEqual(answer.status, 201, answer)
        self.assertNotEqual(browser.cookie, planted)
        self.assertEqual(browser.call("GET", "/session").status, 200)
        other = Browser()
        refused = other.call("GET", "/session", cookie=planted)
        self.assertEqual((refused.status, refused.code), (401, "session.ended"))
        # One that is no session is asked to be forgotten.
        self.assertRegex(refused.headers["set-cookie"], rf"^gcse_session_{PORT}=; Path=/; HttpOnly; SameSite=Strict; "
                                                         r"Max-Age=0$")
        # Two sign-ins are two sessions, with nothing in common.
        second = signed_in("bob")
        self.assertNotEqual(second.cookie, browser.cookie)
        self.assertNotEqual(second.csrf, browser.csrf)

    def test_one_way_of_saying_who_in_each_request(self):
        browser = signed_in("anna")
        key = GATEWAY.json("key", "add", "anna")["token"]
        SECRETS.add(key)
        refused = browser.call("GET", "/session", headers={"Authorization": "Bearer " + key})
        self.assertEqual((refused.status, refused.code), (400, "request.invalid"))
        # With a key alone nothing of what a browser has to show is asked for.
        alone = Browser().call("GET", "/session", origin=False, headers={"Authorization": "Bearer " + key})
        self.assertEqual(alone.json["login"], "token")
        self.assertNotIn("csrf_token", alone.json)


class FromTheServersOwnPage(unittest.TestCase):
    def change(self, browser, number, **how):
        return browser.call("POST", f"/companies/{COMPANY['id']}/accounts",
                            {"number": number, "name": "Konto " + number, "type": "expense"}, **how)

    def test_a_change_needs_the_origin_and_the_value_of_the_session(self):
        browser = signed_in("anna")
        other = signed_in("anna")
        refused = self.change(browser, "5010", csrf=False)
        self.assertEqual((refused.status, refused.code), (403, "session.csrf"))
        for wrong in ("0" * 64, other.csrf, browser.csrf[:-1], browser.csrf.upper() + "x", ""):
            refused = self.change(browser, "5010", headers={"X-GCSE-CSRF": wrong})
            self.assertEqual((refused.status, refused.code), (403, "session.csrf"), wrong)
        refused = self.change(browser, "5010", origin=False)
        self.assertEqual((refused.status, refused.code), (403, "request.origin"))
        refused = self.change(browser, "5010", origin="http://evil.example")
        self.assertEqual((refused.status, refused.code), (403, "request.origin"))
        for site in ("cross-site", "same-site", "none"):
            refused = self.change(browser, "5010", headers={"Sec-Fetch-Site": site})
            self.assertEqual((refused.status, refused.code), (403, "request.origin"), site)
        # Nothing of that was done.
        accounts = browser.call("GET", f"/companies/{COMPANY['id']}/accounts").json["items"]
        self.assertNotIn("5010", [account["number"] for account in accounts])
        made = self.change(browser, "5010", headers={"Sec-Fetch-Site": "same-origin"})
        self.assertEqual(made.status, 201, made)
        # What is only read needs neither, and is not sent from another site.
        self.assertEqual(browser.call("GET", "/companies", origin=False, csrf=False).status, 200)
        self.assertEqual(browser.call("GET", "/companies", headers={"Sec-Fetch-Site": "none"}).status, 200)
        refused = browser.call("GET", "/companies", headers={"Sec-Fetch-Site": "cross-site"})
        self.assertEqual((refused.status, refused.code), (403, "request.origin"))

    def test_signing_out_is_a_change(self):
        browser = signed_in("bob")
        refused = browser.call("DELETE", "/session", csrf=False)
        self.assertEqual((refused.status, refused.code), (403, "session.csrf"))
        refused = browser.call("DELETE", "/session", origin=False)
        self.assertEqual((refused.status, refused.code), (403, "request.origin"))
        self.assertEqual(browser.call("GET", "/session").status, 200)

    def test_the_request_is_addressed_to_this_server(self):
        browser = signed_in("bob")
        refused = browser.call("GET", "/session", headers={"Host": "evil.example"})
        self.assertEqual((refused.status, refused.code), (400, "request.host"))
        refused = Browser().call("POST", "/session", {"username": "bob", "password": PASSWORDS["bob"]},
                                 headers={"Host": "evil.example"})
        self.assertEqual((refused.status, refused.code), (400, "request.host"))


class SigningOut(unittest.TestCase):
    def test_the_session_ends_and_the_others_go_on(self):
        browser = signed_in("bob")
        other = signed_in("bob")
        gone = browser.call("DELETE", "/session")
        self.assertEqual((gone.status, gone.body), (204, b""))
        self.assertRegex(gone.headers["set-cookie"], rf"^gcse_session_{PORT}=; Path=/; HttpOnly; SameSite=Strict; "
                                                      r"Max-Age=0$")
        for path in ("/session", "/companies", f"/companies/{COMPANY['id']}/accounts"):
            refused = browser.call("GET", path)
            self.assertEqual((refused.status, refused.code), (401, "session.ended"), path)
        self.assertEqual(other.call("GET", "/session").status, 200)
        rows = [row for row in log_rows("logout") if row[5] == gone.headers["x-request-id"]]
        self.assertEqual([(row[1], row[4]) for row in rows], [("bob", "browser")])
        # Signing out of what is no session any more does nothing.
        self.assertEqual(browser.call("DELETE", "/session").status, 401)

    def test_a_stream_ends_with_the_session_that_opened_it(self):
        browser = signed_in("bob")
        other = signed_in("bob")
        stream = browser.events(COMPANY)
        self.addCleanup(stream.close)
        kept = other.events(COMPANY)
        self.addCleanup(kept.close)
        self.assertEqual((stream.status, kept.status), (200, 200))
        self.assertIn("id", stream.next())
        self.assertIn("id", kept.next())
        self.assertEqual(browser.call("DELETE", "/session").status, 204)
        began = time.monotonic()
        while (block := stream.next()) is not None:
            self.assertLess(time.monotonic() - began, 1.0, block)
        self.assertLess(time.monotonic() - began, 1.0)
        # The other session's stream is still told what changes.
        anna = signed_in("anna")
        made = anna.call("POST", f"/companies/{COMPANY['id']}/accounts",
                         {"number": "6110", "name": "Kontorsmateriel", "type": "expense"})
        self.assertEqual(made.status, 201, made)
        self.assertEqual(kept.next_event()["event"], "change")

    def test_a_stream_ends_when_what_let_it_be_opened_is_gone(self):
        GATEWAY.json("user", "add", "hal")
        GATEWAY.json("member", "set", COMPANY["id"], "hal", "reader")
        key = GATEWAY.json("key", "add", "hal")["token"]
        SECRETS.add(key)
        connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=30)
        self.addCleanup(connection.close)
        connection.request("GET", f"/api/v1/companies/{COMPANY['id']}/events", headers={"Authorization": "Bearer " + key})
        stream = EventStream(connection, connection.getresponse())
        self.assertEqual(stream.status, 200)
        self.assertIn("id", stream.next())
        # Taken out of the company on the server itself, behind the
        # gateway's back: it looks for that now and then.
        GATEWAY.json("member", "remove", COMPANY["id"], "hal")
        began = time.monotonic()
        while (block := stream.next()) is not None:
            self.assertLess(time.monotonic() - began, 20, block)
        self.assertLess(time.monotonic() - began, 20)

    def test_a_session_has_so_many_streams_and_no_more(self):
        browser = signed_in("gun")
        streams = []
        for _ in range(16):
            stream = browser.events(COMPANY)
            self.addCleanup(stream.close)
            self.assertEqual(stream.status, 200)
            streams.append(stream)
        refused = browser.events(COMPANY)
        self.addCleanup(refused.close)
        self.assertEqual(refused.status, 503)
        self.assertEqual(json.loads(refused.response.read())["code"], "server.busy")
        # That is the session's limit, not the user's.
        again = signed_in("gun").events(COMPANY)
        self.addCleanup(again.close)
        self.assertEqual(again.status, 200)
        streams[0].response.close()
        streams[0].close()
        deadline = time.monotonic() + 10
        while True:
            retried = browser.events(COMPANY)
            self.addCleanup(retried.close)
            if retried.status == 200 or time.monotonic() > deadline:
                break
            time.sleep(0.1)
        self.assertEqual(retried.status, 200)


class Guessing(unittest.TestCase):
    def guess_until_shut_out(self, username):
        for number in range(10):
            answer = Browser().sign_in(username, f"gissning-nummer-{number:02}")
            self.assertEqual((answer.status, answer.code), (401, "auth.credentials-invalid"), number)
        began = time.monotonic()
        refused = Browser().sign_in(username, "gissning-nummer-10")
        spent = time.monotonic() - began
        self.assertEqual((refused.status, refused.code), (429, "auth.throttled"), refused)
        self.assertTrue(1 <= int(refused.headers["retry-after"]) <= 30, refused.headers)
        self.assertNotIn("set-cookie", refused.headers)
        return refused, spent

    def test_the_eleventh_guess_is_refused_without_being_looked_at(self):
        before = signed_in("frank")
        refused, _ = self.guess_until_shut_out("frank")
        # Also the right password has to wait now.
        right = Browser().sign_in("frank", PASSWORDS["frank"])
        self.assertEqual((right.status, right.code), (429, "auth.throttled"))
        # Nothing was computed for the two that were refused: they are not
        # in the log as failures.
        failures = [row for row in log_rows("login.failed") if row[2] == "frank"]
        self.assertEqual(len(failures), 10)
        self.assertEqual(json.loads(failures[-1][3]), {"shut_out_for": 30})
        self.assertEqual(json.loads(failures[0][3]), {})
        # The session that Frank had goes on, and others sign in as before.
        self.assertEqual(before.call("GET", "/session").status, 200)
        self.assertEqual(Browser().sign_in("bob", PASSWORDS["bob"]).status, 201)

    def test_a_name_that_is_no_users_is_shut_out_the_same(self):
        refused, _ = self.guess_until_shut_out("nobody-to-guess")
        self.assertEqual(set(refused.json), {"type", "title", "status", "code", "detail", "request_id"})
        self.assertNotIn("nobody-to-guess", json.dumps(log_rows()))


class ManyAtOnce(unittest.TestCase):
    def test_passwords_are_computed_a_few_at_a_time(self):
        answers = []
        lock = threading.Lock()

        def guess(number):
            answer = Browser().sign_in(f"stranger-{number}", "ett-långt-fel-lösenord")
            with lock:
                answers.append(answer)

        threads = [threading.Thread(target=guess, args=(number,)) for number in range(50)]
        for thread in threads:
            thread.start()
        # What else is asked meanwhile is answered as always.
        waits = []
        while any(thread.is_alive() for thread in threads):
            began = time.monotonic()
            self.assertEqual(Browser().call("GET", "/health").status, 200)
            waits.append(time.monotonic() - began)
            time.sleep(0.02)
        for thread in threads:
            thread.join()
        self.assertEqual(len(answers), 50)
        codes = [answer.code for answer in answers]
        self.assertEqual(set(codes), {"auth.credentials-invalid", "auth.busy"}, codes)
        busy = [answer for answer in answers if answer.code == "auth.busy"]
        self.assertGreaterEqual(len(busy), 5, codes)
        self.assertEqual((busy[0].status, busy[0].headers["retry-after"]), (503, "1"))
        if waits:
            self.assertLess(statistics.median(waits), 1.0, waits)
        # Fifty at once would be 3 GB; two at a time are 128 MiB and what
        # the gateway is otherwise.
        with open(f"/proc/{GATEWAY.process.pid}/status") as file:
            peak = int(re.search(r"VmHWM:\s+(\d+) kB", file.read()).group(1))
        self.assertLess(peak, 1024 * 1024, peak)
        # A name that was only told to wait is not held to have failed.
        self.assertEqual(Browser().sign_in("bob", PASSWORDS["bob"]).status, 201)


class ChoosingAPassword(unittest.TestCase):
    def test_the_link_is_good_once_and_does_not_sign_in(self):
        link = GATEWAY.json("user", "add", "ines")["link"]
        token = token_of(link)
        SECRETS.add(token)
        browser = Browser()
        for password, why in (("kort", "too short"), ("x" * 11, "one short of enough"), ("x" * 1025, "too long")):
            refused = browser.call("POST", "/password-link", {"token": token, "password": password})
            self.assertEqual((refused.status, refused.code, refused.json.get("field")),
                             (400, "password.unacceptable", "password"), why)
        password = "ines-väljer-själv-sitt-lösenord"
        SECRETS.add(password)
        refused = Browser().sign_in("ines", password)
        self.assertEqual(refused.status, 401)
        chosen = browser.call("POST", "/password-link", {"token": token, "password": password})
        self.assertEqual((chosen.status, chosen.body), (204, b""))
        self.assertNotIn("set-cookie", chosen.headers)
        self.assertEqual(Browser().sign_in("ines", password).status, 201)
        again = browser.call("POST", "/password-link", {"token": token, "password": "ett-helt-annat-lösenord"})
        self.assertEqual((again.status, again.code), (404, "link.invalid"))
        self.assertEqual(Browser().sign_in("ines", password).status, 201)
        stored = GATEWAY.stored()
        self.assertNotIn(token.encode(), stored)
        self.assertNotIn(password.encode(), stored)
        rows = [row for row in log_rows("password.chosen") if row[5] == chosen.headers["x-request-id"]]
        self.assertEqual([(row[1], row[2], row[4]) for row in rows], [("ines", "ines", "link")])

    def test_a_new_link_makes_the_old_one_good_for_nothing(self):
        first = token_of(GATEWAY.json("user", "add", "jon")["link"])
        second = token_of(GATEWAY.json("user", "link", "jon")["link"])
        SECRETS.update((first, second))
        password = "jon-har-ett-långt-lösenord"
        SECRETS.add(password)
        refused = Browser().call("POST", "/password-link", {"token": first, "password": password})
        self.assertEqual((refused.status, refused.code), (404, "link.invalid"))
        self.assertEqual(Browser().call("POST", "/password-link", {"token": second, "password": password}).status, 204)

    def test_what_is_sent_has_to_be_a_link_from_the_servers_own_page(self):
        token = token_of(GATEWAY.json("user", "add", "kim")["link"])
        SECRETS.add(token)
        good = {"token": token, "password": "kim-väljer-ett-lösenord"}
        browser = Browser()
        refused = browser.call("POST", "/password-link", good, origin=False)
        self.assertEqual((refused.status, refused.code), (403, "request.origin"))
        refused = browser.call("POST", "/password-link", good, headers={"Sec-Fetch-Site": "cross-site"})
        self.assertEqual((refused.status, refused.code), (403, "request.origin"))
        refused = browser.call("POST", "/password-link", good, headers={"Content-Type": "text/plain"})
        self.assertEqual((refused.status, refused.code), (415, "request.media-type"))
        for body in ({"token": token}, {"password": good["password"]}, {**good, "username": "kim"},
                     {"token": 7, "password": good["password"]}, []):
            refused = browser.call("POST", "/password-link", body)
            self.assertEqual((refused.status, refused.code), (400, "request.invalid"), body)
        for wrong in ("0" * 64, token[:-1], token.upper(), "../" + token, "x" * 200):
            refused = browser.call("POST", "/password-link", {**good, "token": wrong})
            self.assertEqual((refused.status, refused.code), (404, "link.invalid"), wrong)
        self.assertEqual(browser.call("GET", "/password-link").status, 405)
        # After all that the link is still good.
        self.assertEqual(browser.call("POST", "/password-link", good).status, 204)

    def test_a_new_password_ends_what_the_old_one_let_in(self):
        password = "lea-börjar-med-det-här"
        again = "lea-byter-till-det-här"
        SECRETS.update((password, again))
        first = token_of(GATEWAY.json("user", "add", "lea")["link"])
        GATEWAY.json("member", "set", COMPANY["id"], "lea", "reader")
        self.assertEqual(Browser().call("POST", "/password-link", {"token": first, "password": password}).status, 204)
        browser = Browser()
        self.assertEqual(browser.sign_in("lea", password).status, 201)
        stream = browser.events(COMPANY)
        self.addCleanup(stream.close)
        self.assertIn("id", stream.next())
        # A link that is made changes nothing until it is used.
        second = token_of(GATEWAY.json("user", "link", "lea")["link"])
        SECRETS.update((first, second))
        self.assertEqual(browser.call("GET", "/session").status, 200)
        self.assertEqual(Browser().call("POST", "/password-link", {"token": second, "password": again}).status, 204)
        refused = browser.call("GET", "/session")
        self.assertEqual((refused.status, refused.code), (401, "session.ended"))
        began = time.monotonic()
        while (block := stream.next()) is not None:
            self.assertLess(time.monotonic() - began, 1.0, block)
        self.assertEqual(Browser().sign_in("lea", password).status, 401)
        self.assertEqual(Browser().sign_in("lea", again).status, 201)


class BehindTls(unittest.TestCase):
    """A gateway whose users reach it by a name, with TLS in front."""

    @classmethod
    def setUpClass(cls):
        gateway = cls.gateway = Gateway(BINARY, public_url="https://bok.example.se")
        cls.addClassCleanup(gateway.close)
        gateway.settings.update({"server-binary": BOOK_HOST, "listen": "127.0.0.1:0"})
        gateway.write_config()
        gateway.init()
        cls.link = gateway.json("user", "add", "anna", "--admin")["link"]
        cls.port = int(gateway.start()["url"].rsplit(":", 1)[1])

    def test_the_cookie_is_for_this_host_alone_and_for_tls_alone(self):
        self.assertTrue(self.link.startswith("https://bok.example.se/#set-password="), self.link)
        token = token_of(self.link)
        password = "anna-bakom-tls-har-ett-lösenord"
        SECRETS.update((token, password))
        browser = Browser(port=self.port, origin="https://bok.example.se", host="bok.example.se")
        self.assertEqual(browser.call("POST", "/password-link", {"token": token, "password": password}).status, 204)
        answer = browser.sign_in("anna", password)
        self.assertEqual(answer.status, 201, answer)
        self.assertRegex(answer.headers["set-cookie"],
                         r"^__Host-gcse_session=[0-9a-f]{64}; Path=/; Secure; HttpOnly; SameSite=Strict$")
        self.assertEqual(browser.call("GET", "/session").json["user"], "anna")
        # The same page without TLS is another origin.
        refused = browser.call("POST", "/session", {"username": "anna", "password": password},
                               origin="http://bok.example.se")
        self.assertEqual((refused.status, refused.code), (403, "request.origin"))
        gone = browser.call("DELETE", "/session")
        self.assertEqual(gone.status, 204)
        self.assertRegex(gone.headers["set-cookie"],
                         r"^__Host-gcse_session=; Path=/; Secure; HttpOnly; SameSite=Strict; Max-Age=0$")
        for line in self.gateway.log:
            text = json.dumps(line)
            for secret in (token, password, answer.json["csrf_token"]):
                self.assertNotIn(secret, text)


class ZzNothingSecretIsLogged(unittest.TestCase):
    """Run last: by then the others have used their secrets."""

    def test_no_password_cookie_or_link_is_in_any_log(self):
        self.assertGreater(len(SECRETS), 20)
        with GATEWAY.log_lock:
            written = "\n".join(json.dumps(entry, ensure_ascii=False) for entry in GATEWAY.log)
        self.assertIn('"event": "request"', written)
        self.assertIn("/api/v1/session", written)
        audit = json.dumps(log_rows(), ensure_ascii=False)
        self.assertIn("login.succeeded", audit)
        for secret in SECRETS:
            self.assertNotIn(secret, written)
            self.assertNotIn(secret, audit)


if __name__ == "__main__":
    BINARY, BOOK_HOST = sys.argv[1], sys.argv[2]
    del sys.argv[1:3]
    unittest.main()
