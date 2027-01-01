#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""The book host as a process: gcse-server started, called and stopped.

    test-server.py PATH/TO/gcse-server

What a request is answered with is tested without sockets in
test-gcse-http; here is what only a process shows: the sockets, the
limits, the two ways to listen, the stream of events, how it starts and
how it ends.
"""

import hashlib
import json
import os
import shutil
import signal
import socket
import stat
import subprocess
import sys
import threading
import time
import unittest
import urllib.parse

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bookhost import LANGUAGE, BookHost  # noqa: E402

BINARY = None


def voucher(accounts, date, amount, debit="5010", credit="1930", text="Hyra"):
    return {
        "date": date,
        "text": text,
        "lines": [
            {"account": accounts[debit], "amount": amount},
            {"account": accounts[credit], "amount": "-" + amount},
        ],
    }


def add_accounts(host):
    accounts = {}
    for number, name, kind in (
        ("1930", "Företagskonto", "bank"),
        ("2099", "Årets resultat", "equity"),
        ("3001", "Försäljning", "income"),
        ("5010", "Lokalhyra", "expense"),
    ):
        made = host.post("/accounts", {"number": number, "name": name, "type": kind})
        assert made.status == 201, made
        accounts[number] = made.json["id"]
    return accounts


class Served(unittest.TestCase):
    """A company that is being served for the length of each test."""

    arguments = ()
    listen = "127.0.0.1:0"

    def setUp(self):
        self.host = BookHost(BINARY)
        self.addCleanup(self.host.close)
        self.host.create()
        self.host.start(*self.arguments, listen=self.listen_address())

    def listen_address(self):
        return self.listen


class TheBooks(Served):
    def test_from_entry_to_report_and_over_a_restart(self):
        host = self.host
        self.assertEqual(host.get("/api/v1/health", login=False).json, {"status": "ok"})
        server = host.get("/api/v1/server", login=False).json
        self.assertEqual(server["license"], "AGPL-3.0-or-later")
        # No web client is served, so a browser has no way in.
        self.assertEqual(server["sign_in"], [])
        description = host.get("/api/v1/openapi.yaml", login=False)
        self.assertEqual(description.status, 200)
        self.assertIn(b"openapi: 3.1", description.body)

        accounts = add_accounts(host)
        first = host.post("/vouchers", voucher(accounts, "2026-01-15", "12000.00"))
        second = host.post("/vouchers", voucher(accounts, "2026-01-20", "800.00"))
        later = host.post("/vouchers", voucher(accounts, "2026-02-15", "12000.00"))
        for made in (first, second, later):
            self.assertEqual(made.status, 201, made)
            self.assertIn("server-timing", made.headers)
        self.assertEqual(first.headers["location"], f"{host.base}/vouchers/{first.json['id']}")

        # Post January.
        plan = host.get("/lock/plan?date=2026-01-31")
        self.assertEqual(plan.json["total"], 2)
        locked = host.post("/lock", {"date": "2026-01-31", "plan_etag": plan.json["etag"]})
        self.assertEqual(locked.status, 200, locked)
        self.assertEqual(locked.json["posted"], 2)
        posted = host.get(f"/vouchers/{first.json['id']}")
        self.assertEqual(posted.json["voucher"], "A 1")

        # What is posted is corrected, not changed.
        refused = host.request(
            "PUT",
            f"/vouchers/{first.json['id']}",
            body=voucher(accounts, "2026-01-15", "1.00"),
            headers={"If-Match": posted.headers["etag"]},
        )
        self.assertEqual((refused.status, refused.code), (409, "voucher.posted"))
        corrected = host.post(
            f"/vouchers/{first.json['id']}/correction",
            {"date": "2026-02-01", "reason": "Fel belopp", "with_replacement": True},
        )
        self.assertEqual(corrected.status, 201, corrected)
        self.assertEqual(corrected.json["correction"]["signature"], "local")

        # A voucher that is not posted is changed and removed.
        etag = later.headers["etag"]
        self.assertEqual(host.request("DELETE", f"/vouchers/{later.json['id']}").status, 428)
        changed = host.request(
            "PUT",
            f"/vouchers/{later.json['id']}",
            body=voucher(accounts, "2026-02-16", "12500.00"),
            headers={"If-Match": etag},
        )
        self.assertEqual(changed.status, 200, changed)
        stale = host.request("DELETE", f"/vouchers/{later.json['id']}", headers={"If-Match": etag})
        self.assertEqual((stale.status, stale.code), (412, "conflict"))

        # Reading again what has not changed.
        # (The correction changed the voucher: it now names what corrects it.)
        old = host.get(f"/vouchers/{first.json['id']}", headers={"If-None-Match": posted.headers["etag"]})
        self.assertEqual(old.status, 200)
        self.assertEqual(old.json["corrected_by"], corrected.json["correction"]["id"])
        again = host.get(f"/vouchers/{first.json['id']}", headers={"If-None-Match": old.headers["etag"]})
        self.assertEqual(again.status, 304)
        self.assertEqual(again.body, b"")
        head = host.request("HEAD", "/vouchers")
        self.assertEqual(head.status, 200)
        self.assertEqual(head.body, b"")
        self.assertGreater(int(head.headers["content-length"]), 100)

        balance = host.get("/reports/trial-balance?from=2026-01-01&to=2026-12-31").json
        self.assertEqual(balance["debit"], balance["credit"])
        ledger = host.get(f"/reports/ledger?from=2026-01-01&to=2026-12-31&account={accounts['1930']}")
        self.assertEqual(ledger.status, 200, ledger)
        self.assertEqual(host.request("POST", "/verify", body={}).json, {"issues": []})
        history = host.get("/history").json["items"]
        self.assertTrue(any(event.get("signature") == "local" for event in history))

        # Stopped and started again, the books are what they were.
        before = {
            "company": host.get("").json,
            "vouchers": host.get("/vouchers").json,
            "balance": balance,
            "ledger": ledger.json,
            "history": host.get("/history").json,
        }
        epoch = host.ready["epoch"]
        self.assertEqual(host.stop(), 0)
        self.assertFalse(os.path.exists(host.connection_file))
        host.start()
        self.assertNotEqual(host.ready["epoch"], epoch)
        after = {
            "company": host.get("").json,
            "vouchers": host.get("/vouchers").json,
            "balance": host.get("/reports/trial-balance?from=2026-01-01&to=2026-12-31").json,
            "ledger": host.get(
                f"/reports/ledger?from=2026-01-01&to=2026-12-31&account={accounts['1930']}"
            ).json,
            "history": host.get("/history").json,
        }
        self.assertEqual(before, after)
        self.assertEqual(host.request("POST", "/verify", body={}).json, {"issues": []})

    def test_many_at_once_are_done_one_at_a_time(self):
        host = self.host
        accounts = add_accounts(host)
        statuses = []

        def enter(worker):
            for number in range(10):
                made = host.post(
                    "/vouchers",
                    voucher(accounts, "2026-03-01", f"{worker * 100 + number + 1}.00"),
                    headers={"Idempotency-Key": f"worker-{worker}-voucher-{number}"},
                )
                statuses.append(made.status)

        workers = [threading.Thread(target=enter, args=(worker,)) for worker in range(8)]
        for worker in workers:
            worker.start()
        for worker in workers:
            worker.join()
        self.assertEqual(statuses, [201] * 80)
        self.assertEqual(len(host.get("/vouchers?limit=1000").json["items"]), 80)
        # The same again changes nothing: every answer is the first one.
        again = host.post(
            "/vouchers",
            voucher(accounts, "2026-03-01", "1.00"),
            headers={"Idempotency-Key": "worker-0-voucher-0"},
        )
        self.assertEqual(again.status, 201)
        self.assertEqual(again.headers.get("idempotent-replay"), "true")
        self.assertEqual(len(host.get("/vouchers?limit=1000").json["items"]), 80)
        plan = host.get("/lock/plan?date=2026-03-31").json
        locked = host.post("/lock", {"date": "2026-03-31", "plan_etag": plan["etag"]})
        self.assertEqual(locked.json["posted"], 80)
        self.assertEqual(host.request("POST", "/verify", body={}).json, {"issues": []})

    def test_several_requests_on_one_connection(self):
        connection = self.host.connection()
        try:
            for _ in range(3):
                answer = self.host.get("/accounts", connection=connection)
                self.assertEqual(answer.status, 200)
                self.assertNotEqual(answer.headers.get("connection"), "close")
            missing = self.host.get("/vouchers/none", connection=connection)
            self.assertEqual(missing.status, 404)
            self.assertEqual(self.host.get("/accounts", connection=connection).status, 200)
        finally:
            connection.close()


class TheToken(Served):
    def test_who_may_call(self):
        host = self.host
        self.assertEqual(stat.S_IMODE(os.stat(host.connection_file).st_mode), 0o600)
        self.assertEqual(len(host.token), 64)
        self.assertEqual(host.get("/accounts").status, 200)

        none = host.get("/accounts", login=False)
        self.assertEqual((none.status, none.code), (401, "auth.required"))
        self.assertEqual(none.headers["www-authenticate"], "Bearer")
        wrong = host.get("/accounts", login=False, headers={"Authorization": "Bearer " + "0" * 64})
        self.assertEqual(wrong.status, 401)

        # The headers that the gateway uses are not taken over TCP.
        forged = host.get("/accounts", headers={"X-GCSE-Role": "administrator"})
        self.assertEqual((forged.status, forged.code), (400, "request.invalid"))

        # A page somewhere else that found the port: neither by another
        # name for the machine, nor from the page's own origin.
        other_host = host.get("/accounts", headers={"Host": "evil.example"})
        self.assertEqual((other_host.status, other_host.code), (400, "request.host"))
        other_origin = host.get("/accounts", headers={"Origin": "https://evil.example"})
        self.assertEqual((other_origin.status, other_origin.code), (403, "request.origin"))
        self.assertNotIn("access-control-allow-origin", other_origin.headers)

        # Neither the token nor where the books are is ever written out.
        log = host.read_log()
        self.assertIn('"event":"request"', log)
        self.assertNotIn(host.token, log)
        self.assertNotIn(host.token, json.dumps(host.ready))
        self.assertNotIn("book.gnucash", log)
        self.assertNotIn("Bearer", log)

    def test_the_role_given_at_the_start(self):
        self.assertEqual(self.host.stop(), 0)
        self.host.start("--user", "greta", "--role", "reader")
        self.assertEqual(self.host.get("/accounts").status, 200)
        refused = self.host.post("/accounts", {"name": "Kassa", "type": "cash"})
        self.assertEqual((refused.status, refused.code), (403, "auth.forbidden"))


class TheLimits(Served):
    def request_line(self, extra=b"", method=b"GET", path=None, body=b""):
        path = path or (self.host.base + "/accounts").encode()
        return (
            method + b" " + path + b" HTTP/1.1\r\n"
            b"Host: 127.0.0.1:" + str(self.host.port).encode() + b"\r\n"
            b"Authorization: Bearer " + self.host.token.encode() + b"\r\n" + extra + b"\r\n" + body
        )

    def status(self, received):
        self.assertTrue(received.startswith(b"HTTP/1.1 "), received[:200])
        return int(received[9:12])

    def test_a_request_that_is_well_formed(self):
        received = self.host.raw(self.request_line(b"Connection: close\r\n"))
        self.assertEqual(self.status(received), 200)

    def test_what_is_too_large(self):
        large_header = self.request_line(b"X-Padding: " + b"a" * 20000 + b"\r\n")
        received = self.host.raw(large_header)
        self.assertEqual(self.status(received), 431)
        self.assertIn(b"request.too-large", received)

        large_body = self.request_line(
            b"Content-Type: application/json\r\nContent-Length: 2000000\r\n",
            method=b"POST",
            body=b"x" * 2000000,
        )
        received = self.host.raw(large_body)
        self.assertEqual(self.status(received), 413)
        self.assertIn(b"request.too-large", received)
        # The server is as it was.
        self.assertEqual(self.host.get("/accounts").status, 200)

    def test_a_body_with_two_lengths(self):
        # What a go-between and the server could cut in two places.
        smuggled = self.request_line(
            b"Content-Type: application/json\r\n"
            b"Content-Length: 4\r\n"
            b"Transfer-Encoding: chunked\r\n",
            method=b"POST",
            body=b"0\r\n\r\nGET /api/v1/health HTTP/1.1\r\nHost: x\r\n\r\n",
        )
        received = self.host.raw(smuggled)
        self.assertEqual(self.status(received), 400)
        self.assertEqual(received.count(b"HTTP/1.1 "), 1)

        twice = self.request_line(b"Content-Length: 2\r\nContent-Length: 3\r\n", method=b"POST", body=b"{}")
        self.assertEqual(self.status(self.host.raw(twice)), 400)

    def test_two_requests_sent_at_once(self):
        one = self.request_line()
        received = self.host.raw(one + one)
        self.assertEqual(self.status(received), 400)
        self.assertEqual(received.count(b"HTTP/1.1 "), 1)

    def test_what_is_not_http(self):
        self.assertEqual(self.status(self.host.raw(b"\x16\x03\x01\x02\x00\x01\x00\r\n\r\n")), 400)
        self.assertEqual(self.status(self.host.raw(b"GET http://x/ HTTP/1.1\r\nHost: x\r\n\r\n")), 400)
        self.assertEqual(self.host.raw(b"", half_close=True), b"")

    def test_a_header_given_twice(self):
        for name in (b"Host", b"Authorization", b"If-Match"):
            twice = self.request_line(name + b": x\r\n" + (name + b": y\r\n" if name == b"If-Match" else b""))
            self.assertEqual(self.status(self.host.raw(twice)), 400, name)
        harmless = self.request_line(b"Accept: a\r\nAccept: b\r\nConnection: close\r\n")
        self.assertEqual(self.status(self.host.raw(harmless)), 200)

    def test_an_address_that_cannot_be_read(self):
        bad = self.request_line(path=(self.host.base + "/vouchers?from=%zz").encode())
        self.assertEqual(self.status(self.host.raw(bad)), 400)


class TheWebClient(unittest.TestCase):
    """A book host on its own serves the web client and logs browsers in."""

    def setUp(self):
        self.host = BookHost(BINARY)
        self.addCleanup(self.host.close)
        self.host.create()
        self.host.make_web_root()
        self.host.start()
        self.origin = self.host.url

    def browser(self, method, path, body=None, cookie=None, csrf=None, headers=None):
        """A request as the book host's own page in a browser would send it."""
        headers = dict(headers or {})
        if cookie:
            headers["Cookie"] = cookie
        if method not in ("GET", "HEAD"):
            headers.setdefault("Origin", self.origin)
            if csrf:
                headers["X-GCSE-CSRF"] = csrf
        return self.host.request(method, path, body=body, headers=headers, login=False)

    def log_in(self):
        # A client asks how a browser signs in here before it shows anything.
        self.assertEqual(self.host.get("/api/v1/server", login=False).json["sign_in"], ["code"])
        code = self.host.post("/api/v1/session/codes").json["code"]
        made = self.browser("POST", "/api/v1/session", {"code": code})
        self.assertEqual(made.status, 201, made)
        return made.headers["set-cookie"].split(";")[0], made.json["csrf_token"]

    def test_the_files(self):
        host = self.host
        page = host.file("/")
        self.assertEqual(page.status, 200)
        self.assertIn(b"<title>GnuCash SE</title>", page.body)
        self.assertEqual(page.headers["content-type"], "text/html; charset=utf-8")
        self.assertEqual(page.headers["cache-control"], "no-cache")
        self.assertIn("frame-ancestors 'none'", page.headers["content-security-policy"])
        self.assertIn("script-src 'self';", page.headers["content-security-policy"])
        self.assertEqual(page.headers["x-content-type-options"], "nosniff")
        self.assertEqual(page.headers["referrer-policy"], "no-referrer")
        self.assertNotIn("set-cookie", page.headers)

        # The client's own addresses, and the files it is made of.
        self.assertEqual(host.file("/c/x/vouchers").body, page.body)
        chunk = host.file("/_app/immutable/chunk.abc123.js")
        self.assertEqual(chunk.headers["cache-control"], "public, max-age=31536000, immutable")
        self.assertEqual(host.file("/missing.js").status, 404)
        again = host.file("/app.js", headers={"If-None-Match": host.file("/app.js").headers["etag"]})
        self.assertEqual((again.status, again.body), (304, b""))
        head = host.file("/", method="HEAD")
        self.assertEqual((head.status, head.body), (200, b""))
        self.assertEqual(int(head.headers["content-length"]), len(page.body))
        self.assertEqual(host.file("/", method="POST", body={}).status, 405)

        # The API is the API: never the page, and never kept.
        missing = host.get("/api/v1/nothing", login=False)
        self.assertEqual((missing.status, missing.code), (404, "not-found"))
        self.assertEqual(host.get("/api/v1/health", login=False).headers["cache-control"], "no-store")
        # A page that found the port through a name of its own gets nothing.
        self.assertEqual(host.file("/", headers={"Host": "evil.example"}).status, 400)

    def test_a_browser_logs_in_with_a_code(self):
        host = self.host
        self.assertEqual(self.browser("GET", "/api/v1/session").status, 401)
        asked = host.post("/api/v1/session/codes", {"expires_in": 120})
        self.assertEqual(asked.status, 201, asked)
        code = asked.json["code"]
        self.assertEqual(asked.json["url"], f"{host.url}/#code={code}")

        made = self.browser("POST", "/api/v1/session", {"code": code})
        self.assertEqual(made.status, 201, made)
        cookie = made.headers["set-cookie"]
        self.assertTrue(cookie.startswith(f"gcse_session_{host.port}="), cookie)
        self.assertIn("HttpOnly", cookie)
        self.assertIn("SameSite=Strict", cookie)
        self.assertIn("Path=/api", cookie)
        session, csrf = cookie.split(";")[0], made.json["csrf_token"]
        # Good once.
        self.assertEqual(self.browser("POST", "/api/v1/session", {"code": code}).code, "session.code-invalid")

        who = self.browser("GET", "/api/v1/session", cookie=session)
        self.assertEqual((who.json["user"], who.json["login"]), ("local", "browser"))
        self.assertNotIn("role", who.json)
        self.assertEqual(who.json["permissions"], [])
        # What the session may do in the company is said with the company.
        (company,) = self.browser("GET", "/api/v1/companies", cookie=session).json["items"]
        self.assertEqual((company["role"], company["state"]), ("administrator", "ready"))
        self.assertIn("vouchers.write", company["permissions"])

        account = {"number": "1930", "name": "Företagskonto", "type": "bank"}
        self.assertEqual(self.browser("POST", "/accounts", account, cookie=session, csrf=csrf).status, 201)
        self.assertEqual(len(self.browser("GET", "/accounts", cookie=session).json["items"]), 1)

        # The cookie alone changes nothing: not without the value that only
        # the page has, and not from a page of another program.
        other = {"number": "1940", "name": "Sparkonto", "type": "bank"}
        refused = self.browser("POST", "/accounts", other, cookie=session)
        self.assertEqual((refused.status, refused.code), (403, "session.csrf"))
        elsewhere = self.browser(
            "POST", "/accounts", other, cookie=session, csrf=csrf, headers={"Origin": "http://127.0.0.1:1"}
        )
        self.assertEqual((elsewhere.status, elsewhere.code), (403, "request.origin"))
        both = self.host.request("GET", "/accounts", headers={"Cookie": session})
        self.assertEqual((both.status, both.code), (400, "request.invalid"))
        self.assertEqual(len(self.browser("GET", "/accounts", cookie=session).json["items"]), 1)

        # The stream of events with the cookie.
        connection = host.connection(10)
        self.addCleanup(connection.close)
        connection.request("GET", host.base + "/events", headers={"Cookie": session})
        stream = connection.getresponse()
        self.assertEqual(stream.status, 200)
        self.assertEqual(stream.getheader("Content-Type"), "text/event-stream")
        connection.close()

        # Neither the code, the session nor the CSRF value is ever written out.
        log = host.read_log()
        for secret in (code, session.split("=")[1], csrf):
            self.assertNotIn(secret, log)

        ended = self.browser("DELETE", "/api/v1/session", cookie=session, csrf=csrf)
        self.assertEqual(ended.status, 204)
        self.assertIn("Max-Age=0", ended.headers["set-cookie"])
        self.assertEqual(self.browser("GET", "/accounts", cookie=session).code, "session.ended")

    def test_a_restart_ends_the_sessions(self):
        session, csrf = self.log_in()
        self.assertEqual(self.browser("GET", "/accounts", cookie=session).status, 200)
        port = self.host.port
        self.assertEqual(self.host.stop(), 0)
        self.host.start(listen=f"127.0.0.1:{port}")
        self.assertEqual(self.browser("GET", "/accounts", cookie=session).code, "session.ended")

    def test_a_cookie_given_twice(self):
        session, _ = self.log_in()
        request = (
            f"GET {self.host.base}/accounts HTTP/1.1\r\nHost: 127.0.0.1:{self.host.port}\r\n"
            f"Cookie: {session}\r\nCookie: other=1\r\nConnection: close\r\n\r\n"
        ).encode()
        self.assertTrue(self.host.raw(request).startswith(b"HTTP/1.1 400 "))


class WhereTheWebClientIsServed(unittest.TestCase):
    def setUp(self):
        self.host = BookHost(BINARY)
        self.addCleanup(self.host.close)
        self.host.create()

    def test_not_behind_the_gateway(self):
        root = self.host.make_web_root()
        socket_path = os.path.join(self.host.directory, "host.sock")
        for arguments in (
            ("serve", "--listen", "unix:" + socket_path, "--trust-headers", "--web-root", root),
            ("serve", "--listen", "unix:" + socket_path, "--connection-file", "x", "--web-root", root),
        ):
            code, _, error = self.host.run(*arguments)
            self.assertEqual(code, 2, arguments)
            self.assertIn("--web-root", error)

    def test_a_web_root_that_is_wrong(self):
        self.host.web_root = os.path.join(self.host.directory, "nothing")
        self.host.start(wait=False)
        self.assertEqual(self.host.wait(), 1)
        self.assertIn('"code":"web-root.invalid"', self.host.read_log())
        # One that asks for more of the policy than a build may.
        self.host.make_web_root({"index.html": "<!doctype html>", "gcse-web.json": '{"script-src": ["\'unsafe-inline\'"]}'})
        self.host.start(wait=False)
        self.assertEqual(self.host.wait(), 1)
        self.assertIn("may only hold checksums", self.host.read_log())

    def test_without_a_web_root(self):
        self.host.start()
        self.assertEqual(self.host.file("/").status, 404)
        refused = self.host.post("/api/v1/session/codes")
        self.assertEqual((refused.status, refused.code), (404, "session.unavailable"))
        self.assertEqual(self.host.get("/api/v1/session").json["login"], "token")


class TheUnixSocket(Served):
    arguments = ("--trust-headers",)

    def listen_address(self):
        return "unix:" + os.path.join(self.host.directory, "host.sock")

    def test_the_gateway_says_who_calls(self):
        host = self.host
        path = host.socket_path
        self.assertTrue(stat.S_ISSOCK(os.stat(path).st_mode))
        self.assertEqual(stat.S_IMODE(os.stat(path).st_mode), 0o600)
        self.assertEqual(host.ready["url"], "unix:" + path)

        nobody = host.get("/accounts")
        self.assertEqual((nobody.status, nobody.code), (401, "auth.required"))
        self.assertEqual(host.get("/api/v1/health").json, {"status": "ok"})

        host.user = ("anna", "accountant")
        made = host.post("/accounts", {"number": "1910", "name": "Kassa", "type": "cash"})
        self.assertEqual(made.status, 201, made)
        answer = host.get("/accounts", headers={"X-GCSE-Request-Id": "gateway-7"})
        self.assertEqual(answer.headers["x-request-id"], "gateway-7")
        self.assertIn('"request_id":"gateway-7"', host.read_log())
        self.assertIn('"user":"anna"', host.read_log())
        self.assertTrue(
            any(event.get("signature") == "anna" for event in host.get("/history").json["items"])
        )

        host.user = ("greta", "reader")
        refused = host.post("/accounts", {"number": "1920", "name": "Plusgiro", "type": "bank"})
        self.assertEqual((refused.status, refused.code), (403, "auth.forbidden"))
        host.user = ("greta", "root")
        self.assertEqual(host.get("/accounts").status, 401)

        # Another book host on the same socket is refused; this one stays.
        second = BookHost(BINARY, host.directory)
        second.log_file = os.path.join(host.directory, "second.log")
        second.start("--trust-headers", listen="unix:" + path, wait=False)
        self.assertEqual(second.wait(), 6)
        host.user = ("anna", "accountant")
        self.assertEqual(host.get("/accounts").status, 200)

        self.assertEqual(host.stop(), 0)
        self.assertFalse(os.path.exists(path))

    def test_a_socket_file_that_was_left_behind(self):
        host = self.host
        path = host.socket_path
        self.assertEqual(host.stop(signal.SIGKILL), -signal.SIGKILL)
        self.assertTrue(os.path.exists(path))
        host.start("--trust-headers", "--break-lock", listen="unix:" + path)
        host.user = ("anna", "reader")
        self.assertEqual(host.get("/accounts").status, 200)


class TheEvents(Served):
    arguments = ("--heartbeat", "1")

    def test_what_changes_is_told(self):
        host = self.host
        accounts = add_accounts(host)
        stream = host.events()
        self.addCleanup(stream.close)
        self.assertEqual(stream.status, 200)
        self.assertEqual(stream.headers["content-type"], "text/event-stream")
        self.assertEqual(stream.headers["cache-control"], "no-store")

        # Where a new listener starts from.
        start = stream.next()
        self.assertEqual(set(start), {"id"})
        epoch = host.ready["epoch"]
        self.assertTrue(start["id"].startswith(epoch + "-"))

        made = host.post("/vouchers", voucher(accounts, "2026-01-15", "100.00"))
        event = stream.next_event()
        self.assertEqual(event["event"], "change")
        self.assertEqual(json.loads(event["data"]), {"resources": ["vouchers"], "by": "local"})
        first_change = event["id"]

        # A request that was refused and one that only reads change nothing.
        host.post("/vouchers", voucher(accounts, "2026-02-30", "100.00"))
        host.get("/vouchers")
        plan = host.get("/lock/plan?date=2026-01-31").json
        host.post("/lock", {"date": "2026-01-31", "plan_etag": plan["etag"]})
        event = stream.next_event()
        self.assertEqual(event["event"], "change")
        self.assertIn("lock", json.loads(event["data"])["resources"])
        self.assertIn("history", json.loads(event["data"])["resources"])

        # The connection is kept alive while nothing happens.
        beat = stream.next()
        self.assertEqual(beat, {"comment": ""})

        # A client that was away gets what it missed.
        back = host.events(last_event_id=first_change)
        self.addCleanup(back.close)
        missed = back.next_event()
        self.assertEqual(missed["event"], "change")
        self.assertIn("lock", json.loads(missed["data"])["resources"])

        # One that asks to go on from what the server does not have,
        # reads everything again.
        for unknown in ("0000000000000000-1", epoch + "-999", "nonsense"):
            lost = host.events(last_event_id=unknown)
            self.addCleanup(lost.close)
            reset = lost.next_event()
            self.assertEqual(reset["event"], "reset", unknown)
            self.assertTrue(reset["id"].startswith(epoch + "-"))
        self.assertIsNotNone(made)

    def test_a_change_says_which_window_it_came_from(self):
        host = self.host
        accounts = add_accounts(host)
        stream = host.events()
        self.addCleanup(stream.close)
        stream.next()
        made = host.post("/vouchers", voucher(accounts, "2026-03-01", "10.00"),
                         headers={"X-GCSE-Client": "window-one"})
        self.assertEqual(made.status, 201, made)
        self.assertEqual(json.loads(stream.next_event()["data"]),
                         {"resources": ["vouchers"], "by": "local", "client": "window-one"})
        # What is no name for a window is refused, and nothing is done.
        for name in ("short", "x" * 65, "with space", "semi;colon"):
            refused = host.post("/vouchers", voucher(accounts, "2026-03-02", "10.00"),
                                headers={"X-GCSE-Client": name})
            self.assertEqual((refused.status, refused.code), (400, "request.invalid"), name)
        refused = host.events(client="no")
        self.addCleanup(refused.close)
        self.assertEqual(refused.status, 400)

    def test_who_is_here_is_told(self):
        host = self.host
        watcher = host.events()
        self.addCleanup(watcher.close)
        # Nobody is here, and nothing is said about it.
        self.assertEqual(set(watcher.next()), {"id"})

        def present(stream):
            event = stream.next_event()
            self.assertEqual(event["event"], "presence")
            self.assertNotIn("id", event)
            return json.loads(event["data"])["present"]

        def put(client, body, expect=204):
            answer = host.request("PUT", "/presence/" + client, body)
            self.assertEqual(answer.status, expect, answer)
            return answer

        one = host.events(client="window-one")
        self.addCleanup(one.close)
        here = [{"client": "window-one", "user": "local"}]
        self.assertEqual(present(one), here)
        self.assertEqual(present(watcher), here)

        # Where the window is, and that it is changing something there.
        put("window-one", {"resource": "vouchers/abc", "editing": True})
        there = [{"client": "window-one", "user": "local", "resource": "vouchers/abc", "editing": True}]
        self.assertEqual(present(one), there)
        self.assertEqual(present(watcher), there)
        # Saying the same again tells nobody anything.
        put("window-one", {"resource": "vouchers/abc", "editing": True})

        # Another window comes, and is told who is here already.
        two = host.events(client="window-two")
        self.addCleanup(two.close)
        both = there + [{"client": "window-two", "user": "local"}]
        self.assertEqual(present(two), both)
        self.assertEqual(present(one), both)
        self.assertEqual(present(watcher), both)
        # One who only listens is told as well, when someone is here.
        late = host.events()
        self.addCleanup(late.close)
        late.next()
        self.assertEqual(present(late), both)

        # A window that has no stream is not here, and cannot say where it is.
        self.assertEqual(put("window-three", {"resource": "accounts"}, expect=404).code, "presence.not-found")
        self.assertEqual(put("no", {}, expect=404).code, "presence.not-found")
        # What cannot be a place.
        for body in ({"resource": "with space"}, {"resource": "x" * 201}, {"editing": "yes"},
                     {"resource": "vouchers", "more": 1}):
            refused = put("window-one", body, expect=400)
            self.assertEqual(refused.code, "request.invalid", body)

        # The same window with two streams is here until the last is closed.
        again = host.events(client="window-two")
        self.assertEqual(present(again), both)
        two.close()
        put("window-two", {"resource": "accounts"})
        moved = there + [{"client": "window-two", "user": "local", "resource": "accounts"}]
        self.assertEqual(present(one), moved)
        again.close()
        self.assertEqual(present(one), there)
        # And nobody, when the last one has gone.
        one.close()
        self.assertEqual([present(watcher) for _ in range(3)], [moved, there, []])
        # Nothing of it is in the books.
        self.assertEqual([item for item in host.get("/history?limit=100").json["items"]
                          if "window" in json.dumps(item)], [])

    def test_who_may_listen(self):
        refused = self.host.connection()
        self.addCleanup(refused.close)
        refused.request("GET", self.host.base + "/events")
        self.assertEqual(refused.getresponse().status, 401)

    def test_a_stop_ends_the_streams(self):
        stream = self.host.events()
        self.addCleanup(stream.close)
        stream.next()
        self.assertEqual(self.host.stop(), 0)
        while True:
            if stream.next() is None:
                break


TYPST = shutil.which("typst")
PDFTOTEXT = shutil.which("pdftotext")


def text_of(pdf):
    """The text of a PDF as it is laid out, with ordinary spaces."""
    read = subprocess.run([PDFTOTEXT, "-layout", "-enc", "UTF-8", "-", "-"], input=pdf, capture_output=True,
                          timeout=60, check=True)
    return " ".join(read.stdout.decode().replace("\u00a0", " ").split())


def file_name(answer):
    """The name that an answer gives its file, and whether it is to be shown."""
    how, _, name = answer.headers["content-disposition"].partition("; filename*=UTF-8''")
    return how, urllib.parse.unquote(name)


class ThePdfs(unittest.TestCase):
    """The reports as PDF: Typst as a program of its own beside the book host."""

    def setUp(self):
        self.host = BookHost(BINARY)
        self.addCleanup(self.host.close)
        self.host.create()
        self.work = self.host.connection_file + ".pdf-work"

    def a_typst(self, body):
        """A program that says it is Typst, and then does what @a body says."""
        path = os.path.join(self.host.directory, "typst")
        with open(path, "w", encoding="utf-8") as file:
            file.write("#!/bin/sh\nif [ \"$1\" = --version ]; then echo 'typst 0.15.1 (test)'; exit 0; fi\n"
                       + body + "\n")
        os.chmod(path, 0o755)
        return path

    def the_books(self):
        """A month of rent and a sale with VAT, posted; and a month that is not."""
        host = self.host
        accounts = add_accounts(host)
        for number, name, kind, more in (
            ("2611", "Utgående moms 25 %", "liability", {"vat_box": "10"}),
            ("2650", "Redovisningskonto för moms", "liability", {}),
            ("3002", "Försäljning varor", "income", {"vat_box": "05"}),
        ):
            made = host.post("/accounts", {"number": number, "name": name, "type": kind, **more})
            self.assertEqual(made.status, 201, made)
            accounts[number] = made.json["id"]
        company = host.get("")
        chosen = host.request("PATCH", "", body={"vat_period": "month", "vat_start": "2026-01-01",
                                                 "vat_above_40_million": True,
                                                 "vat_settlement_account": accounts["2650"]},
                              headers={"If-Match": company.json["etag"]})
        self.assertEqual(chosen.status, 200, chosen)
        self.assertEqual(host.post("/vouchers", voucher(accounts, "2026-01-15", "12000.00")).status, 201)
        sale = {"date": "2026-01-20", "text": "Försäljning & <frakt>",
                "lines": [{"account": accounts["1930"], "amount": "1250.00"},
                          {"account": accounts["3002"], "amount": "-1000.00"},
                          {"account": accounts["2611"], "amount": "-250.00"}]}
        self.assertEqual(host.post("/vouchers", sale).status, 201)
        plan = host.get("/lock/plan?date=2026-01-31")
        locked = host.post("/lock", {"date": "2026-01-31", "plan_etag": plan.json["etag"]})
        self.assertEqual(locked.status, 200, locked)
        self.assertEqual(host.post("/vouchers", voucher(accounts, "2026-02-15", "12000.00")).status, 201)
        return accounts

    def needs_typst(self):
        if not (TYPST and PDFTOTEXT):
            if os.environ.get("GCSE_REQUIRE_PDF"):
                self.fail("Typst and pdftotext are required here (GCSE_REQUIRE_PDF)")
            self.skipTest("no Typst or no pdftotext")

    def an_invoice(self):
        """The draft of one, and what it takes to issue it: where it is."""
        host = self.host
        for number, name, kind in (("1510", "Kundfordringar", "receivable"), ("3001", "Försäljning", "income"),
                                   ("2611", "Utgående moms", "liability")):
            made = host.post("/accounts", {"number": number, "name": name, "type": kind})
            self.assertEqual(made.status, 201, made)
        now = host.get("/invoice-settings")
        wanted = {name: value for name, value in now.json.items()
                  if name not in ("etag", "logo", "remarks", "numbers_begun")}
        kept = host.request("PUT", "/invoice-settings", headers={"If-Match": now.headers["etag"]}, body=wanted | {
            "address": {"street": "Storgatan 1", "postal_code": "111 22", "city": "Stockholm"}, "seat": "Stockholm",
            "vat_number": "SE556000017501", "f_tax": True, "pay_to": {"bankgiro": "5555-5551"}, "language": "sv",
            "invoice_numbers": {"format": "F-{nr:3}", "first": 1}})
        self.assertEqual(kept.status, 200, kept)
        customer = host.post("/customers", {"name": "Köparen AB", "address": {
            "street": "Gatan 1", "postal_code": "222 22", "city": "Lund"}})
        draft = host.post("/invoices", {"customer": customer.json["id"], "date": "2026-05-04", "lines": [
            {"text": "Rådgivning\ntvå dagar", "quantity": "2", "unit": "dag", "price": "500", "vat": "25"}]})
        self.assertEqual(draft.status, 201, draft)
        return f"/invoices/{draft.json['id']}"

    def test_every_report_in_both_languages(self):
        self.needs_typst()
        host = self.host
        host.start()
        self.assertTrue(host.get("/api/v1/server").json["pdf"])
        accounts = self.the_books()
        before = sorted(os.listdir(self.work))
        self.assertIn("statement.typ", before)
        self.assertEqual(os.stat(self.work).st_mode & 0o777, 0o700)

        year = "from=2026-01-01&to=2026-12-31"
        period = "2026-01-01_2026-12-31"
        # The address, the name of the file in each language, and what is to
        # be read in it in each language.
        reports = (
            (f"/reports/balance?{year}", f"Balansrapport Testbolaget AB {period}",
             f"Balance report Testbolaget AB {period}",
             ("Balansrapport", "Utgående balans", "1930 Företagskonto", "−22 750,00"),
             ("Balance report", "Closing balance", "1930 Företagskonto", "−22,750.00")),
            (f"/reports/result?{year}", f"Resultatrapport Testbolaget AB {period}",
             f"Result report Testbolaget AB {period}",
             ("Resultatrapport", "Ackumulerat", "5010 Lokalhyra", "24 000,00"),
             ("Result report", "Year to date", "5010 Lokalhyra", "24,000.00")),
            (f"/reports/trial-balance?{year}", f"Saldobalans Testbolaget AB {period}",
             f"Trial balance Testbolaget AB {period}",
             ("Saldobalans", "Ingående saldo", "Lokalhyra", "24 000,00", "25 250,00"),
             ("Trial balance", "Opening balance", "Lokalhyra", "24,000.00", "25,250.00")),
            (f"/reports/ledger?account={accounts['1930']}&{year}", f"Huvudbok 1930 Testbolaget AB {period}",
             f"General ledger 1930 Testbolaget AB {period}",
             ("Huvudbok", "1930 Företagskonto", "Motkonto", "Försäljning & <frakt>", "1 250,00", "Preliminär"),
             ("General ledger", "1930 Företagskonto", "Against", "Försäljning & <frakt>", "1,250.00", "Not posted")),
            (f"/reports/general-ledger?{year}", f"Huvudbok Testbolaget AB {period}",
             f"General ledger Testbolaget AB {period}",
             ("Huvudbok", "1930 Företagskonto", "5010 Lokalhyra", "2611 Utgående moms 25 %", "Periodens omslutning"),
             ("General ledger", "1930 Företagskonto", "5010 Lokalhyra", "Debits and credits of the period")),
            (f"/vouchers?sort=entered&{year}", f"Grundbok Testbolaget AB {period}",
             f"Journal Testbolaget AB {period}",
             ("Grundbok", "A 1", "A 2", "Registrerad", "Försäljning & <frakt>", "3 verifikationer"),
             ("Journal", "A 1", "A 2", "Entered", "Försäljning & <frakt>", "3 vouchers")),
            (f"/vouchers?series=A&posted=true&text=frakt&{year}", f"Verifikationslista Testbolaget AB {period}",
             f"Vouchers Testbolaget AB {period}",
             ("Verifikationslista", "Urval: serie A, text “frakt”", "1 verifikation ·", "1 250,00"),
             ("Vouchers", "Selection: series A, text “frakt”", "1 voucher ·", "1,250.00")),
            ("/vat/periods/202601?posted=true", "Momsrapport Testbolaget AB 2026-01-01_2026-01-31",
             "VAT report Testbolaget AB 2026-01-01_2026-01-31",
             ("Momsrapport", "Utgående moms på försäljning eller uttag", "Moms att betala", "250"),
             ("VAT report", "Output VAT on sales or withdrawals", "VAT to pay", "250")),
        )
        for target, swedish, english, in_swedish, in_english in reports:
            for language, name, expected in (("sv", swedish, in_swedish), ("en", english, in_english)):
                with self.subTest(target=target, language=language):
                    answer = host.get(f"{target}&format=pdf&language={language}")
                    self.assertEqual(answer.status, 200, answer.body[:300])
                    self.assertEqual(answer.headers["content-type"], "application/pdf")
                    self.assertEqual(file_name(answer), ("inline", name + ".pdf"))
                    self.assertEqual(answer.headers["cache-control"], "private, no-store")
                    self.assertEqual(answer.headers["x-content-type-options"], "nosniff")
                    self.assertIn("default-src 'none'", answer.headers["content-security-policy"])
                    self.assertIn("pdf;dur=", answer.headers["server-timing"])
                    self.assertEqual(int(answer.headers["content-length"]), len(answer.body))
                    self.assertTrue(answer.body.startswith(b"%PDF-1.7"), answer.body[:20])
                    # For the archive, and for those who do not see it.
                    self.assertIn(b"<pdfaid:part>2</pdfaid:part>", answer.body)
                    self.assertIn(b"<pdfuaid:part>1</pdfuaid:part>", answer.body)
                    text = text_of(answer.body)
                    for part in ("Testbolaget AB", "556000-0000", *expected):
                        self.assertIn(part, text)
        # The language of the company when none is asked for; saved when
        # that is asked for.
        own = host.get(f"/reports/trial-balance?{year}&format=pdf&download=true")
        self.assertEqual(file_name(own), (
            "attachment", ("Saldobalans" if LANGUAGE == "sv" else "Trial balance") + f" Testbolaget AB {period}.pdf"))
        # Only the headings.
        short = text_of(host.get(f"/reports/balance?{year}&format=pdf&language=sv&accounts=false").body)
        self.assertNotIn("Företagskonto", short)
        self.assertIn("Balansrapport", short)
        # With HEAD it is made and its length told.
        head = host.request("HEAD", f"/reports/trial-balance?{year}&format=pdf")
        self.assertEqual((head.status, head.body), (200, b""))
        self.assertGreater(int(head.headers["content-length"]), 1000)
        # What a report was made of is gone when it has been made.
        self.assertEqual(sorted(os.listdir(self.work)), before)
        self.assertEqual(host.stop(), 0)
        self.assertFalse(os.path.exists(self.work))
        log = host.read_log()
        self.assertIn('"pdf_us"', log)
        self.assertIn('"event":"pdf"', log.replace(" ", ""))
        self.assertNotIn("frakt", log)

    def test_the_pdf_of_an_invoice(self):
        self.needs_typst()
        host = self.host
        host.start()
        path = self.an_invoice()
        draft = host.get(path)
        shown = host.get(f"{path}/pdf")
        self.assertEqual(shown.status, 200, shown.body[:300])
        text = text_of(shown.body)
        for part in ("Utkast: faktura", "Köparen AB", "222 22 Lund", "Rådgivning", "1 250,00"):
            self.assertIn(part, text)
        self.assertNotIn("QR", text)
        # Nothing is kept of a draft.
        self.assertNotIn("file", host.get(path).json)
        self.assertEqual(host.get("/documents").json["items"], [])

        issued = host.post(f"{path}/issue", None, headers={"If-Match": draft.headers["etag"]})
        self.assertEqual(issued.status, 200, issued.body[:300])
        kept = issued.json["file"]
        self.assertEqual(host.get(path).headers["etag"], issued.headers["etag"])
        pdf = host.get(f"{path}/pdf?download=true")
        self.assertEqual(hashlib.sha256(pdf.body).hexdigest(), kept["sha256"])
        self.assertEqual(len(pdf.body), kept["size"])
        self.assertEqual(file_name(pdf), ("attachment", "Faktura F-001.pdf"))
        self.assertEqual(pdf.headers["etag"], f'"{kept["sha256"]}"')
        self.assertEqual(host.get(f"{path}/pdf", headers={"If-None-Match": pdf.headers["etag"]}).status, 304)
        self.assertIn(b"<pdfaid:part>2</pdfaid:part>", pdf.body)
        self.assertIn(b"<pdfuaid:part>1</pdfuaid:part>", pdf.body)
        text = text_of(pdf.body)
        for part in ("Faktura F-001", "Köparen AB", "222 22 Lund", "Rådgivning", "två dagar", "1 000,00",
                     "Moms 25 % på 1 000,00", "250,00", "Att betala SEK", "1 250,00", "5555-5551",
                     issued.json["reference"], "Org.nr 556000-0000", "Momsreg.nr SE556000017501",
                     "Styrelsens säte: Stockholm", "Godkänd för F-skatt", "Sida 1 av 1"):
            self.assertIn(part, text)
        # It is on the voucher, and stays there.
        voucher = host.get(f"/vouchers/{issued.json['voucher']}").json
        self.assertEqual([one["name"] for one in voucher["documents"]], ["Faktura F-001.pdf"])
        document = host.get(f"/documents/{kept['document']}")
        self.assertEqual(document.json["invoice"], issued.json["id"])
        refused = host.request("DELETE", f"/vouchers/{voucher['id']}/documents/{kept['document']}")
        self.assertEqual((refused.status, refused.json["code"]), (409, "document.of-invoice"))
        self.assertEqual(host.request("DELETE", f"/documents/{kept['document']}",
                                      headers={"If-Match": document.headers["etag"]}).json["code"],
                         "document.of-invoice")
        events = [one for one in host.get("/history?order=desc&limit=5").json["items"] if "F-001" in one["text"]]
        self.assertEqual({one["signature"] for one in events}, {"local"})
        self.assertEqual(host.request("POST", "/verify", body={}).json, {"issues": []})
        self.assertEqual(host.stop(), 0)

    def test_the_pdf_of_a_reminder(self):
        self.needs_typst()
        host = self.host
        host.start()
        path = self.an_invoice()
        now = host.get("/invoice-settings")
        wanted = {name: value for name, value in now.json.items()
                  if name not in ("etag", "logo", "remarks", "numbers_begun")}
        self.assertEqual(host.request("PUT", "/invoice-settings", headers={"If-Match": now.headers["etag"]},
                                      body=wanted | {"reminder_fee": "60"}).status, 200)
        draft = host.get(path)
        issued = host.post(f"{path}/issue", None, headers={"If-Match": draft.headers["etag"]})
        self.assertEqual(issued.status, 200, issued)
        # What it costs to be late stands on the invoice.
        text = text_of(host.get(f"{path}/pdf").body)
        for part in ("dröjsmålsränta enligt räntelagen", "påminnelse debiteras 60"):
            self.assertIn(part, text)
        # Due on 3 June; thirty days at 10 percent of 1 250.
        first = host.post(f"{path}/reminders", {"date": "2026-07-03", "due": "2026-07-13"})
        self.assertEqual((first.status, first.json.get("total")), (201, "1320.27"), first)
        pdf = host.get(f"/reminders/{first.json['id']}/pdf?download=true")
        self.assertEqual(pdf.status, 200, pdf.body[:300])
        self.assertEqual(file_name(pdf), ("attachment", "Påminnelse F-001.pdf"))
        self.assertIn(b"<pdfuaid:part>1</pdfuaid:part>", pdf.body)
        text = text_of(pdf.body)
        for part in ("Påminnelse", "Avser faktura F-001", "Köparen AB", "2026-06-04 – 2026-07-03", "10,27", "60,00",
                     "Att betala SEK", "1 320,27", "2026-07-13", "5555-5551", issued.json["reference"], "10 %"):
            self.assertIn(part, text)
        second = host.post(f"{path}/reminders", {"date": "2026-08-03", "text": "Hör av er!"}).json
        text = text_of(host.get(f"/reminders/{second['id']}/pdf").body)
        for part in ("Påminnelse 2", "Hör av er!", "Tidigare påminnelseavgifter", "Tidigare påminnelser: 2026-07-03"):
            self.assertIn(part, text)
        # It is what it was when it was made, and the same file every time.
        self.assertEqual(host.get(f"/reminders/{first.json['id']}/pdf").body, pdf.body)
        self.assertEqual(host.get(f"/reminders/{first.json['id']}/pdf?download=perhaps").status, 400)
        self.assertEqual(host.stop(), 0)

    def test_the_pdfs_say_the_compensation_for_late_payment(self):
        self.needs_typst()
        host = self.host
        host.start()
        path = self.an_invoice()
        now = host.get("/invoice-settings")
        wanted = {name: value for name, value in now.json.items()
                  if name not in ("etag", "logo", "remarks", "numbers_begun")}
        kept = host.request("PUT", "/invoice-settings", headers={"If-Match": now.headers["etag"]},
                            body=wanted | {"reminder_fee": "60", "late_compensation": True})
        self.assertEqual((kept.status, kept.json.get("late_compensation")), (200, True), kept)
        draft = host.get(path)
        issued = host.post(f"{path}/issue", None, headers={"If-Match": draft.headers["etag"]})
        self.assertEqual((issued.status, issued.json["seller"].get("late_compensation")), (200, "450.00"), issued)
        # A business is told of the compensation, and not of a fee besides it.
        text = text_of(host.get(f"{path}/pdf").body)
        self.assertIn("förseningsersättning med 450,00 SEK", text)
        self.assertNotIn("påminnelse debiteras", text)
        # Due on 3 June; thirty days at 10 percent of 1 250, and 450.
        first = host.post(f"{path}/reminders", {"date": "2026-07-03", "due": "2026-07-13"})
        self.assertEqual((first.status, first.json.get("compensation"), first.json.get("total")),
                         (201, "450.00", "1710.27"), first)
        self.assertNotIn("fee", first.json)
        text = text_of(host.get(f"/reminders/{first.json['id']}/pdf").body)
        for part in ("Förseningsersättning enligt lag (1981:739)", "450,00", "1 710,27"):
            self.assertIn(part, text)
        self.assertEqual(host.get(path).json["claimed"], {"interest": "10.27", "compensation": "450.00"})
        # Once: the next reminder has what was asked for, and cannot ask again.
        again = host.post(f"{path}/reminders", {"date": "2026-08-03", "compensation": True})
        self.assertEqual((again.status, again.json.get("code")), (409, "reminder.compensation-twice"), again)
        second = host.post(f"{path}/reminders", {"date": "2026-08-03"})
        self.assertEqual((second.status, second.json.get("earlier_compensation")), (201, "450.00"), second)
        text = text_of(host.get(f"/reminders/{second.json['id']}/pdf").body)
        self.assertIn("Förseningsersättning från en tidigare påminnelse", text)
        self.assertNotIn("Förseningsersättning enligt lag", text)
        # A private person is told of the fee that was agreed on.
        person = host.post("/customers", {"name": "Per Persson", "person": True, "address": {
            "street": "Gatan 2", "postal_code": "222 22", "city": "Lund"}})
        self.assertEqual(person.status, 201, person)
        other = host.post("/invoices", {"customer": person.json["id"], "date": "2026-05-04", "lines": [
            {"text": "Rådgivning", "quantity": "1", "price": "500", "vat": "25"}]})
        issued = host.post(f"/invoices/{other.json['id']}/issue", None, headers={"If-Match": other.headers["etag"]})
        self.assertEqual(issued.status, 200, issued)
        text = text_of(host.get(f"/invoices/{other.json['id']}/pdf").body)
        self.assertIn("påminnelse debiteras 60", text)
        self.assertNotIn("förseningsersättning", text)
        refused = host.post(f"/invoices/{other.json['id']}/reminders", {"date": "2026-07-03", "compensation": True})
        self.assertEqual((refused.status, refused.json.get("code")), (422, "reminder.compensation-consumer"), refused)
        self.assertEqual(host.stop(), 0)

    def test_the_pdf_of_an_invoice_with_rot(self):
        self.needs_typst()
        host = self.host
        host.start()
        self.an_invoice()
        host.post("/accounts", {"number": "1513", "name": "Delad faktura", "type": "receivable"})
        anna = host.post("/customers", {"name": "Anna Berg", "person": True, "organisation_number": "811218-9876",
                                        "address": {"street": "Villagatan 3", "city": "Lund"}}).json["id"]
        draft = host.post("/invoices", {
            "customer": anna, "date": "2026-05-04", "house_work": {"kind": "rot", "property": "NYBY 1:1"},
            "lines": [{"text": "Golv", "quantity": "10", "unit": "tim", "price": "1000", "vat": "25",
                       "cost": "labour", "work": "BYGG"},
                      {"text": "Trall", "quantity": "1", "price": "2000", "vat": "25", "cost": "material",
                       "work": "BYGG"}]})
        path = f"/invoices/{draft.json['id']}"
        issued = host.post(f"{path}/issue", None, headers={"If-Match": draft.headers["etag"]})
        self.assertEqual(issued.status, 200, issued)
        text = text_of(host.get(f"{path}/pdf").body)
        for part in ("ROT-avdrag (30 % av arbetskostnaden)", "−3 750,00", "11 250,00 SEK", "NYBY 1:1", "811218-9876",
                     "Bygg", "12 500,00", "Avdraget är preliminärt"):
            self.assertIn(part, text)
        self.assertEqual(host.stop(), 0)

    def test_an_invoice_is_issued_without_its_pdf(self):
        self.needs_typst()
        host = self.host
        host.start("--typst", self.a_typst("echo no >&2; exit 1"))
        path = self.an_invoice()
        issued = host.post(f"{path}/issue", None, headers={"If-Match": host.get(path).headers["etag"]})
        self.assertEqual((issued.status, issued.json["number"]), (200, "F-001"))
        self.assertNotIn("file", issued.json)
        self.assertEqual(host.get(f"{path}/pdf").json["code"], "pdf.failed")
        self.assertEqual(host.stop(), 0)
        # The next time there is a program that can make it.
        host.start()
        first = host.get(f"{path}/pdf")
        self.assertEqual(first.status, 200)
        kept = host.get(path).json["file"]
        self.assertEqual(hashlib.sha256(first.body).hexdigest(), kept["sha256"])
        self.assertEqual(host.get(f"{path}/pdf").body, first.body)
        self.assertEqual(host.stop(), 0)

    def test_the_open_invoices_as_a_pdf(self):
        self.needs_typst()
        host = self.host
        host.start()
        path = self.an_invoice()
        draft = host.get(path)
        self.assertEqual(host.post(f"{path}/issue", None, headers={"If-Match": draft.headers["etag"]}).status, 200)
        for language, expected in (
                ("sv", ("Kundreskontra", "1 Köparen AB", "F-001", "2026-06-03", "1 250,00", "Över 90", "1 faktura",
                        "1510", "Skillnad", "0,00")),
                ("en", ("Accounts receivable", "1 Köparen AB", "1,250.00", "Over 90", "1 invoice", "Difference"))):
            answer = host.get(f"/reports/receivables?date=2026-12-31&format=pdf&language={language}")
            self.assertEqual(answer.status, 200, answer.body[:300])
            text = text_of(answer.body)
            for part in expected:
                self.assertIn(part, text)

        # And what the company owes itself.
        for number, name, kind in (("2440", "Leverantörsskulder", "payable"), ("2641", "Ingående moms", "asset")):
            self.assertEqual(host.post("/accounts", {"number": number, "name": name, "type": kind}).status, 201)
        cost = host.post("/accounts", {"number": "5010", "name": "Lokalhyra", "type": "expense"}).json["id"]
        supplier = host.post("/suppliers", {"name": "Hyresvärden AB"}).json["id"]
        made = host.post("/supplier-invoices", {"supplier": supplier, "number": "A-17", "date": "2026-05-10",
                                                "total": "1250", "lines": [{"account": cost, "vat": "25"}]})
        self.assertEqual(made.status, 201, made)
        for language, expected in (
                ("sv", ("Leverantörsreskontra", "1 Hyresvärden AB", "A-17", "1 250,00", "2440", "0,00")),
                ("en", ("Accounts payable", "1 Hyresvärden AB", "1,250.00", "Difference"))):
            answer = host.get(f"/reports/payables?date=2026-12-31&format=pdf&language={language}")
            self.assertEqual(answer.status, 200, answer.body[:300])
            text = text_of(answer.body)
            for part in expected:
                self.assertIn(part, text)

    def test_the_bank_reconciliation_as_a_pdf(self):
        self.needs_typst()
        host = self.host
        host.start()
        accounts = self.the_books()
        made = host.post("/bank-accounts", {"name": "Företagskontot", "account": accounts["1930"], "bank": "Nordea"})
        self.assertEqual(made.status, 201, made)
        one = f"/bank-accounts/{made.json['id']}"
        january = ("Datum;Text;Belopp;Saldo\n2026-01-15;Hyra januari;-12 000,00;-12 000,00\n"
                   "2026-01-21;Insättning & <kund>;1 250,00;-10 750,00\n"
                   "2026-01-28;Bankavgift;-50,00;-10 800,00\n").encode()
        sends = {"Content-Type": "application/octet-stream"}
        checked = host.post(f"{one}/statement-check", january, headers=sends)
        self.assertEqual((checked.status, checked.json["new_lines"]), (200, 3), checked)
        read_in = host.post(f"{one}/statements?name=januari.csv&plan_etag={checked.json['etag']}", january,
                            headers=sends)
        self.assertEqual(read_in.status, 201, read_in)
        lines = host.get("/bank-lines").json["items"]
        rent = next(each for each in host.get("/vouchers").json["items"] if each["date"] == "2026-01-15")
        ticked = host.post("/bank-matches", {"how": "voucher", "lines": [{"line": lines[0]["id"]}],
                                             "voucher": rent["id"]})
        self.assertEqual(ticked.status, 201, ticked)

        # The sale is in the books and its money at the bank, and nobody has
        # said that the two are the same; the bank's charge is not entered.
        told = host.get(f"{one}/reconciliation?date=2026-01-31").json
        self.assertEqual((told["book_balance"], told["bank_balance"], told["difference"], told["unexplained"]),
                         ("-10750.00", "-10800.00", "50.00", "0.00"), told)
        self.assertEqual((told["book_only_sum"], told["bank_only_sum"]), ("1250.00", "1200.00"), told)
        for language, name, expected in (
                ("sv", "Bankavstämning Företagskontot Testbolaget AB 2026-01-31.pdf",
                 ("Bankavstämning", "Företagskontot", "1930 Företagskonto", "Saldo enligt banken", "−10 800,00",
                  "Saldo enligt bokföringen", "−10 750,00", "Skillnad (bokföringen minus banken)", "50,00",
                  "I bokföringen men inte hos banken (1 verifikation)", "Hos banken men inte i bokföringen (2 rader)",
                  "−1 200,00", "Oförklarat", "0,00", "Insättning & <kund>", "Bankavgift", "Att göra",
                  "Försäljning & <frakt>", "A 2")),
                ("en", "Bank reconciliation Företagskontot Testbolaget AB 2026-01-31.pdf",
                 ("Bank reconciliation", "Balance at the bank", "−10,800.00", "Balance in the books",
                  "In the books but not at the bank (1 voucher)", "At the bank but not in the books (2 lines)",
                  "Not explained", "To do", "Insättning & <kund>"))):
            with self.subTest(language=language):
                answer = host.get(f"{one}/reconciliation?date=2026-01-31&format=pdf&language={language}")
                self.assertEqual(answer.status, 200, answer.body[:300])
                self.assertEqual(file_name(answer), ("inline", name))
                self.assertIn(b"<pdfuaid:part>1</pdfuaid:part>", answer.body)
                text = text_of(answer.body)
                for part in ("Testbolaget AB", "556000-0000", *expected):
                    self.assertIn(part, text)
        # Before anything was read in there is only what the books say.
        early = host.get(f"{one}/reconciliation?date=2026-01-10&format=pdf&language=sv")
        self.assertEqual(early.status, 200, early.body[:300])
        self.assertIn("Inget kontoutdrag", text_of(early.body))
        self.assertNotIn("Skillnad", text_of(early.body))

    def test_a_report_with_too_many_lines(self):
        host = self.host
        marker = os.path.join(host.directory, "ran")
        host.start("--typst", self.a_typst(f"touch {marker}; exit 1"), "--pdf-lines", "8")
        self.the_books()
        # Three vouchers with seven lines between them are ten lines.
        for target in ("/vouchers?sort=entered&format=pdf",
                       "/reports/general-ledger?from=2026-01-01&to=2026-12-31&format=pdf"):
            refused = host.get(target)
            self.assertEqual((refused.status, refused.json["code"]), (422, "report.too-large"), target)
        # It was refused before anything was made of it.
        self.assertFalse(os.path.exists(marker))
        self.assertEqual(host.get("/vouchers?sort=entered").status, 200)
        self.assertEqual(host.get("/vouchers?sort=entered&to=2026-01-31&format=pdf").json["code"], "pdf.failed")
        self.assertTrue(os.path.exists(marker))

    def test_a_typst_that_hangs_keeps_nothing_else_waiting(self):
        host = self.host
        host.start("--typst", self.a_typst("sleep 60"), "--pdf-timeout", "1500")
        accounts = self.the_books()
        before = sorted(os.listdir(self.work))
        target = "/reports/trial-balance?from=2026-01-01&to=2026-12-31&format=pdf"
        answers = []

        def ask():
            answer = host.get(target, connection=host.connection(60))
            answers.append((answer.status, answer.json["code"], answer.headers.get("retry-after")))

        # One is made at a time and four wait: the rest are told at once
        # that there are too many.
        askers = [threading.Thread(target=ask) for _ in range(8)]
        started = time.monotonic()
        for asker in askers:
            asker.start()
        deadline = time.monotonic() + 5
        while len(answers) < 3 and time.monotonic() < deadline:
            time.sleep(0.02)
        self.assertEqual(sorted(answers), [(503, "server.busy", "1")] * 3)
        self.assertLess(time.monotonic() - started, 1.4)
        # The books are answered about and written in meanwhile.
        began = time.monotonic()
        self.assertEqual(host.get("/reports/trial-balance?from=2026-01-01&to=2026-12-31").status, 200)
        self.assertEqual(host.post("/vouchers", voucher(accounts, "2026-03-01", "1.00")).status, 201)
        self.assertLess(time.monotonic() - began, 1.0)
        for asker in askers:
            asker.join(60)
        self.assertEqual(sorted(code for _, code, _ in answers), ["pdf.too-slow"] * 5 + ["server.busy"] * 3)
        self.assertEqual({status for status, _, _ in answers}, {503})
        # Each was stopped at its time, one after the other.
        self.assertGreater(time.monotonic() - started, 5 * 1.5)
        self.assertLess(time.monotonic() - started, 5 * 1.5 + 10)
        self.assertEqual(sorted(os.listdir(self.work)), before)
        # There is room again.
        answer = host.get(target, connection=host.connection(60))
        self.assertEqual(answer.json["code"], "pdf.too-slow")
        self.assertEqual(host.stop(), 0)
        self.assertIn("pdf.too-slow", host.read_log())

    def test_without_typst(self):
        host = self.host
        host.start("--typst", os.path.join(host.directory, "not-there"))
        self.assertFalse(host.get("/api/v1/server").json["pdf"])
        self.assertFalse(os.path.exists(self.work))
        self.the_books()
        refused = host.get("/reports/trial-balance?from=2026-01-01&to=2026-12-31&format=pdf")
        self.assertEqual((refused.status, refused.json["code"]), (501, "pdf.unavailable"))
        self.assertEqual(host.get("/reports/trial-balance?from=2026-01-01&to=2026-12-31").status, 200)
        self.assertEqual(host.stop(), 0)
        self.assertIn("pdf-unavailable", host.read_log())

    def test_a_typst_that_is_too_old_or_something_else(self):
        host = self.host
        for said in ("typst 0.13.1 (abc)", "cat 9.1", ""):
            path = os.path.join(host.directory, "other")
            with open(path, "w", encoding="utf-8") as file:
                file.write(f"#!/bin/sh\necho '{said}'\n")
            os.chmod(path, 0o755)
            code, out, _ = host.run("catalog", "--json", "--typst", path)
            self.assertEqual(code, 0)
            told = json.loads(out)["pdf"]
            self.assertFalse(told["available"], said)
            self.assertTrue(told["detail"], said)
        code, out, _ = host.run("catalog", "--json", "--typst", self.a_typst("exit 1"))
        self.assertEqual(json.loads(out)["pdf"], {"available": True, "typst": "0.15.1"})

    def test_a_directory_that_was_left_behind(self):
        host = self.host
        os.mkdir(self.work)
        with open(os.path.join(self.work, "job-7.json"), "w", encoding="utf-8") as file:
            file.write("{}")
        host.start("--typst", self.a_typst("exit 1"))
        self.assertNotIn("job-7.json", os.listdir(self.work))
        self.assertIn("statement.typ", os.listdir(self.work))
        # Killed, it leaves its directory; the next one starts all the same.
        host.stop(signal.SIGKILL)
        self.assertTrue(os.path.exists(self.work))
        host.start("--typst", self.a_typst("exit 1"), "--break-lock")
        self.assertTrue(host.get("/api/v1/server").json["pdf"])
        # Where it is said to be, it is.
        self.assertEqual(host.stop(), 0)
        elsewhere = os.path.join(host.directory, "elsewhere")
        host.start("--typst", self.a_typst("exit 1"), "--pdf-work", elsewhere)
        self.assertIn("statement.typ", os.listdir(elsewhere))
        self.assertFalse(os.path.exists(self.work))

    def test_wrong_use(self):
        host = self.host
        for arguments in (("--pdf-jobs", "0"), ("--pdf-jobs", "17"), ("--pdf-lines", "0"),
                          ("--pdf-lines", "1000001"), ("--pdf-timeout", "0"), ("--pdf-jobs", "two")):
            code, out, error = host.run("serve", "--listen", "127.0.0.1:0", "--connection-file",
                                        host.connection_file, *arguments)
            self.assertEqual((code, out), (2, ""), arguments)
            self.assertIn("gcse-server", error)


class HowItStartsAndEnds(unittest.TestCase):
    def setUp(self):
        self.host = BookHost(BINARY)
        self.addCleanup(self.host.close)

    def test_wrong_use(self):
        host = self.host
        for arguments in (
            (),
            ("fly",),
            ("serve",),
            ("serve", "--listen", "0.0.0.0:8080", "--connection-file", "x"),
            ("serve", "--listen", "192.168.1.1:8080", "--connection-file", "x"),
            ("serve", "--listen", "127.0.0.1:99999", "--connection-file", "x"),
            ("serve", "--listen", "127.0.0.1:0"),
            ("serve", "--listen", "127.0.0.1:0", "--trust-headers"),
            ("serve", "--listen", "127.0.0.1:0", "--connection-file", "x", "--role", "root"),
            ("serve", "--listen", "127.0.0.1:0", "--connection-file", "x", "--unknown"),
            ("create",),
            ("create", "--name", "X", "--fiscal-year-start", "July"),
            ("create", "--name", "X", "--chart", "bas-1976"),
        ):
            code, out, error = host.run(*arguments)
            self.assertEqual(code, 2, arguments)
            self.assertEqual(out, "", arguments)
            self.assertIn("gcse-server", error)
        # Where the books are must be said, and never with a password
        # on the command line.
        code, _, error = host.run("create", "--name", "X", storage=False)
        self.assertEqual(code, 2)
        code, _, error = host.run(
            "create", "--name", "X", "--storage", "postgres://gnc:hemligt@127.0.0.1/gcse", storage=False
        )
        self.assertEqual(code, 2)
        self.assertNotIn("hemligt", error)
        self.assertEqual(host.run("--help")[0], 0)

    def test_files_have_limits_of_their_own_and_are_not_in_the_log(self):
        host = self.host
        host.create()
        host.start("--max-document-size", str(3 * 1024 * 1024))
        self.assertEqual(host.get("/api/v1/server").json["max_document_size"], 3 * 1024 * 1024)
        large = b"%PDF-1 " + os.urandom(3 * 1024 * 1024 - 7)
        made = host.request("POST", "/documents?name=hemligt-namn.pdf&note=hemlig-not", body=large)
        self.assertEqual(made.status, 201, made)
        self.assertEqual(made.json["size"], len(large))
        content = host.get(f"/documents/{made.json['id']}/content")
        self.assertEqual(content.body, large)
        # The answer says nothing but what it is, and lets nothing in it run.
        self.assertIn("default-src 'none'", content.headers["content-security-policy"])
        self.assertIn("frame-ancestors 'self'", content.headers["content-security-policy"])
        self.assertEqual(content.headers["x-content-type-options"], "nosniff")
        self.assertEqual(content.headers["cache-control"], "private, no-cache")
        head = host.request("HEAD", f"/documents/{made.json['id']}/content")
        self.assertEqual((head.status, head.headers["content-length"], head.body), (200, str(len(large)), b""))
        # In the directory beside the book, for this user alone.
        stored = os.path.join(host.storage[len("sqlite3://"):] + ".documents", made.json["sha256"][:2],
                              made.json["sha256"])
        self.assertEqual(os.stat(stored).st_mode & 0o777, 0o600)

        # One byte more is too much; a file that does not say how long it
        # is, is not taken; and other requests are as limited as before.
        self.assertEqual(host.request("POST", "/documents?name=a", body=large + b"x").status, 413)
        token = f"Authorization: Bearer {host.token}\r\nHost: 127.0.0.1:{host.port}\r\n"
        answer = host.raw(f"POST {host.base}/documents?name=a HTTP/1.1\r\n{token}Transfer-Encoding: chunked\r\n\r\n"
                          "5\r\nhello\r\n0\r\n\r\n".encode())
        self.assertIn(b" 411 ", answer.split(b"\r\n")[0])
        self.assertIn(b"request.length-required", answer)
        self.assertEqual(host.request("POST", "/vouchers", body=b"{" + b" " * (2 * 1024 * 1024) + b"}").status, 413)

        # Who may not is told so before anything is sent.
        for extra, status in (("", 401), ("Authorization: Bearer wrong\r\n", 401)):
            answer = host.raw(f"POST {host.base}/documents?name=a HTTP/1.1\r\nHost: 127.0.0.1:{host.port}\r\n{extra}"
                              "Content-Length: 3000000\r\n\r\n".encode())
            self.assertIn(f" {status} ".encode(), answer.split(b"\r\n")[0])

        # A file that is not what it was is not given.
        with open(stored, "r+b") as file:
            file.write(b"%PDF-2")
        broken = host.get(f"/documents/{made.json['id']}/content")
        self.assertEqual((broken.status, broken.json["code"]), (500, "document.file-unreadable"))
        self.assertIn("x-request-id", broken.headers)
        checked = host.request("POST", "/documents/check")
        self.assertEqual(checked.json["faults"], [{"document": made.json["id"], "fault": "changed"}])
        self.assertEqual(host.stop(), 0)
        log = host.read_log()
        self.assertIn("document.file-unreadable", log)
        for secret in ("hemligt-namn", "hemlig-not"):
            self.assertNotIn(secret, log)

    def test_a_file_is_left_or_taken_away_with_the_request_that_brought_it(self):
        host = self.host
        host.create()
        host.start()
        directory = host.storage[len("sqlite3://"):] + ".documents"

        def kept(content):
            name = hashlib.sha256(content).hexdigest()
            return os.path.exists(os.path.join(directory, name[:2], name))

        def send(content, query="name=a", **arguments):
            return host.request("POST", "/documents?" + query, body=content, **arguments)

        nowhere = "name=a&voucher=" + "0" * 32
        # What comes of nothing is not left behind.
        self.assertEqual(send(b"one", nowhere).json["code"], "voucher.not-found")
        self.assertFalse(kept(b"one"))
        # Nor is the file of a request that was answered before, when its
        # document has been deleted since.
        key = {"Idempotency-Key": "the-same-request"}
        made = send(b"two", headers=key)
        self.assertEqual(made.status, 201)
        self.assertTrue(kept(b"two"))
        self.assertEqual(send(b"two", headers=key).json["id"], made.json["id"])
        self.assertTrue(kept(b"two"))
        deleted = host.request("DELETE", f"/documents/{made.json['id']}", headers={"If-Match": made.headers["etag"]})
        self.assertEqual(deleted.status, 204)
        self.assertFalse(kept(b"two"))
        self.assertEqual(send(b"two", headers=key).status, 201)
        self.assertFalse(kept(b"two"))
        # One that was there before, and that no document has, may be all
        # there is of it: it stays, whatever becomes of the request.
        name = hashlib.sha256(b"three").hexdigest()
        os.makedirs(os.path.join(directory, name[:2]), exist_ok=True)
        with open(os.path.join(directory, name[:2], name), "wb") as file:
            file.write(b"three")
        self.assertEqual(send(b"three", nowhere).json["code"], "voucher.not-found")
        self.assertTrue(kept(b"three"))

        # A text in the address is a text: the books take no other, and go
        # on as before. A note is lines of text, and not endless.
        for query in ("name=a&note=%FF", "name=%C3", "name=a&note=" + "x" * 1001):
            refused = send(b"four", query)
            self.assertEqual((refused.status, refused.json["code"]), (400, "request.invalid"), query[:20])
        self.assertEqual(host.get("/documents?text=%C3").status, 400)
        self.assertEqual(send(b"four", "name=a&note=%1B%5B2Jrad%0Atv%C3%A5").json["note"], "[2Jrad\ntvå")
        self.assertEqual(host.get("/documents").status, 200)

    def test_a_sie_file_is_looked_at_and_then_read_in(self):
        host = self.host
        host.create()
        host.start()
        directory = host.storage[len("sqlite3://"):] + ".documents"
        content = ('#FLAGGA 0\r\n#SIETYP 4\r\n#FNAMN "Annat namn"\r\n#RAR 0 20250101 20251231\r\n'
                   '#KONTO 1930 "F\u00f6retagskonto"\r\n#KONTO 2081 Aktiekapital\r\n#KONTO 5010 Hyra\r\n'
                   '#IB 0 1930 100\r\n#IB 0 2081 -100\r\n#UB 0 1930 50\r\n#UB 0 2081 -100\r\n#RES 0 5010 50\r\n'
                   '#VER A 12 20250415 "Hyra hemlig"\r\n{\r\n#TRANS 5010 {} 50\r\n#TRANS 1930 {} -50\r\n}\r\n'
                   ).encode("cp437")
        name = hashlib.sha256(content).hexdigest()
        stored = os.path.join(directory, name[:2], name)

        def send(path, body=content, **headers):
            return host.request("POST", path, body=body,
                                headers={key.replace("_", "-"): value for key, value in headers.items()})

        checked = send("/sie/check")
        self.assertEqual(checked.status, 200, checked)
        self.assertEqual((checked.json["stopped"], checked.json["new_accounts"]), (False, 3), checked.json)
        # Looked at and not kept, and nothing has been done.
        self.assertFalse(os.path.exists(stored))
        self.assertEqual(host.get("/accounts").json["items"], [])
        self.assertEqual(send("/sie/check", b"").status, 400)

        etag = checked.json["etag"]
        self.assertEqual(send("/sie/imports?name=bok.se").status, 400)
        self.assertEqual(send("/sie/imports?name=bok.se&plan_etag=other").status, 412)
        self.assertEqual(send(f"/sie/imports?name=bok.se&plan_etag={etag}", content + b"\r\n").status, 412)
        self.assertFalse(os.path.exists(stored))
        wanted, key = f"/sie/imports?name=bok.se&plan_etag={etag}", {"Idempotency_Key": "import-2025"}
        made = send(wanted, **key)
        self.assertEqual(made.status, 201, made)
        self.assertEqual((made.json["kind"], made.json["vouchers"], made.json["series"]), ("books", 1, "A 12-12"))
        # A lost answer is asked for again, and nothing is done twice.
        self.assertEqual(send(wanted, **key).json, made.json)
        self.assertEqual(len(host.get("/sie/imports").json["items"]), 1)
        self.assertTrue(os.path.exists(stored))

        self.assertEqual(host.get("/documents?inbox=true").json["items"], [])
        document = host.get(f"/documents/{made.json['document']}")
        self.assertEqual(document.json["import"], 1)
        refused = host.request("DELETE", f"/documents/{made.json['document']}",
                               headers={"If-Match": document.headers["etag"]})
        self.assertEqual((refused.status, refused.code), (409, "document.of-import"))
        again = send("/sie/check").json["etag"]
        self.assertEqual(send(f"/sie/imports?name=bok.se&plan_etag={again}").code, "sie.stopped")
        self.assertEqual(host.request("POST", "/verify").json, {"issues": []})
        self.assertEqual(host.stop(), 0)
        self.assertNotIn("hemlig", host.read_log())

        # The same after a restart.
        host.start()
        self.assertEqual(host.get("/sie/imports").json["items"], [made.json])
        self.assertEqual(host.request("POST", "/verify").json, {"issues": []})
        posted = [one["voucher"] for one in host.get("/vouchers").json["items"]]
        self.assertEqual(posted, ["IB 1", "A 12"])

    def test_a_name_is_only_a_name(self):
        host = self.host
        host.create()
        host.start()
        for name, kept, shown in (
            ("..%2F..%2Fetc%2Fpasswd", "passwd", "passwd"),
            ("a%0D%0ASet-Cookie%3A%20x%3D1.pdf", "aSet-Cookie: x=1.pdf", "aSet-Cookie%3A%20x%3D1.pdf"),
            ("%22%3B%20filename%3Dx.exe", '"; filename=x.exe', "%22%3B%20filename%3Dx.exe"),
        ):
            made = host.request("POST", f"/documents?name={name}", body=b"%PDF-1 " + name.encode())
            self.assertEqual((made.status, made.json["name"]), (201, kept))
            content = host.get(f"/documents/{made.json['id']}/content")
            self.assertEqual(content.headers["content-disposition"], "inline; filename*=UTF-8''" + shown)
            self.assertNotIn("set-cookie", content.headers)
        # What can run in a browser is never given as what it is.
        for body in (b"<svg xmlns='http://www.w3.org/2000/svg' onload='alert(1)'/>", b"<!doctype html><script>1</script>"):
            made = host.request("POST", "/documents?name=bild.png", body=body)
            self.assertFalse(made.json["shown"])
            content = host.get(f"/documents/{made.json['id']}/content")
            self.assertEqual(content.headers["content-type"], "application/octet-stream")
            self.assertTrue(content.headers["content-disposition"].startswith("attachment;"))

    def test_routes(self):
        code, out, _ = self.host.run("routes", "--json")
        self.assertEqual(code, 0)
        routes = json.loads(out)
        self.assertEqual(len(routes), 160)
        self.assertIn(
            {
                "method": "POST",
                "path": "/companies/{company}/vouchers",
                "operation": "createVoucher",
                "permission": "vouchers.write",
                "if_match": False,
                "idempotency_key": True,
            },
            routes,
        )
        self.assertIn("createVoucher", self.host.run("routes")[1])

    def test_create(self):
        host = self.host
        company = host.create("Provbolaget AB", "--fiscal-year-start", "07-01")
        self.assertEqual(company["name"], "Provbolaget AB")
        self.assertEqual(company["fiscal_year_start"], "07-01")
        self.assertEqual(company["currency"], "SEK")
        # The books are for the user that the server runs as.
        self.assertEqual(stat.S_IMODE(os.stat(host.storage[len("sqlite3://"):]).st_mode), 0o600)
        # There already: nothing is written over.
        code, _, error = host.run("create", "--name", "Ett annat")
        self.assertEqual(code, 5, error)
        host.start()
        self.assertEqual(host.get("").json["name"], "Provbolaget AB")

    def test_what_goes_wrong_is_said_in_a_line_of_json(self):
        # For the program that started this one: the gateway reads the line.
        host = self.host
        host.create()
        code, out, error = host.run("create", "--name", "Ett annat")
        self.assertEqual((code, out), (5, ""))
        line = json.loads(error.strip().splitlines()[-1])
        self.assertEqual(line["event"], "error")
        self.assertRegex(line["code"], r"^storage\.")
        self.assertTrue(line["detail"])
        self.assertIn("time", line)

    def test_the_catalog_is_told_to_a_program_that_cannot_read_it(self):
        host = self.host
        code, out, error = host.run("catalog", "--json", storage=False)
        self.assertEqual(code, 0, error)
        catalog = json.loads(out)
        self.assertEqual(
            [chart["id"] for chart in catalog["charts"]],
            ["bas-2026-ab-k2", "bas-2026-ef", "bas-2026", "bas-2019-k2", "bas-2019-k1"],
        )
        # The older editions are there for the companies that have them.
        self.assertEqual([chart["begin_with"] for chart in catalog["charts"]], [True, True, True, False, False])
        layouts = {layout["id"] for layout in catalog["layouts"]}
        self.assertEqual(layouts, {"bas-2026", "by-type"})
        for entry in catalog["charts"] + catalog["layouts"]:
            # Every text in both languages: the reader chooses.
            self.assertEqual(set(entry["title"]), {"sv", "en"}, entry)
        for chart in catalog["charts"]:
            self.assertIn(chart["report_layout"], layouts)
            self.assertNotIn("file", chart)
        # For people, a line each.
        code, out, _ = host.run("catalog", storage=False)
        self.assertEqual(code, 0)
        self.assertEqual(len(out.splitlines()), 8)
        self.assertRegex(out.splitlines()[-1], r"^pdf     (Typst [0-9.]+|none: .+)$")
        # Where there are no data files there is nothing, which is no error.
        code, out, _ = host.run("catalog", "--json", "--data-dir", host.directory, storage=False)
        told = json.loads(out)
        # Whether it finds Typst is told too, with the version or with why not.
        self.assertEqual(set(catalog["pdf"]),
                         {"available", "typst"} if catalog["pdf"]["available"] else {"available", "detail"})
        # Without the templates there are no PDFs, with Typst or without.
        pdf = told.pop("pdf")
        self.assertEqual((pdf["available"], set(pdf)), (False, {"available", "detail"}))
        self.assertEqual((code, told), (0, {"charts": [], "layouts": []}))
        self.assertEqual(host.run("catalog", "--no-such-option", storage=False)[0], 2)

    def test_which_company_the_books_are_is_told(self):
        # For the gateway, when it takes in a company whose books exist.
        host = self.host
        made = host.create("Gamla bolaget AB")
        code, out, error = host.run("info", "--language", LANGUAGE)
        self.assertEqual(code, 0, error)
        told = json.loads(out)
        self.assertEqual((told["id"], told["name"]), (made["id"], "Gamla bolaget AB"))
        # Books that are open somewhere are not opened to look at.
        host.start()
        code, out, error = host.run("info", "--language", LANGUAGE)
        self.assertEqual((code, out), (4, ""))
        self.assertEqual(json.loads(error.strip().splitlines()[-1])["code"], "storage.locked")
        self.assertEqual(host.stop(), 0)
        # Where there are none, that is said.
        other = BookHost(BINARY)
        self.addCleanup(other.close)
        self.assertEqual(other.run("info", "--language", LANGUAGE)[0], 5)

    def test_where_the_books_are_is_wiped_from_the_environment(self):
        # The address may carry the password of a database. Once read it
        # is not to be found in what the system shows of the process.
        host = self.host
        host.create()
        host.start()
        # And the system shows nothing of the process's environment or
        # memory to other processes of its user at all: only one that may
        # trace any process reads it, and a build that a sanitizer watches.
        try:
            with open(f"/proc/{host.process.pid}/environ", "rb") as file:
                environment = file.read()
        except PermissionError:
            environment = b""
        else:
            self.assertTrue(os.geteuid() == 0 or "ASAN_OPTIONS" in os.environ,
                            "the environment of the book host was read by another process")
        self.assertNotIn(host.storage.encode(), environment)
        self.assertNotIn(b"book.gnucash", environment)
        for name in ("mem", "maps", "smaps_rollup"):
            if os.geteuid() != 0 and "ASAN_OPTIONS" not in os.environ:
                with self.assertRaises(PermissionError, msg=name):
                    open(f"/proc/{host.process.pid}/{name}", "rb").close()
        with open(f"/proc/{host.process.pid}/cmdline", "rb") as file:
            self.assertNotIn(b"book.gnucash", file.read())
        # It was read before it was wiped.
        self.assertEqual(host.get("").status, 200)

    def test_create_with_a_chart_of_accounts(self):
        host = self.host
        # A chart that there is none of: said, with those that there are,
        # and no company is created.
        code, out, error = host.run("create", "--name", "X", "--chart", "bas-1976")
        self.assertEqual((code, out), (2, ""))
        self.assertIn("bas-2026-ab-k2, bas-2026-ef, bas-2026", error)
        host.create("Mallbolaget AB", "--chart", "bas-2026-ef")
        host.start()
        accounts = host.get("/accounts").json["items"]
        self.assertEqual(len(accounts), 1164)
        self.assertEqual({account["currency"] for account in accounts}, {"SEK"})
        history = host.get("/history?limit=1000").json["items"]
        self.assertEqual(len([event for event in history if event["type"] == "account"]), 1)
        self.assertEqual(host.post("/chart", {"template": "bas-2026"}).status, 409)
        # The same after a restart, with nothing more recorded.
        self.assertEqual(host.stop(), 0)
        host.start()
        self.assertEqual(len(host.get("/accounts").json["items"]), 1164)
        self.assertEqual(len(host.get("/history?limit=1000").json["items"]), len(history))
        # The data files can be somewhere else; there, there may be none.
        self.assertEqual(host.stop(), 0)
        host.start("--data-dir", host.directory)
        self.assertEqual(host.request("GET", "/api/v1/chart-templates", root=True).json["items"], [])

    def test_the_storage_given_in_a_file(self):
        host = self.host
        uri_file = os.path.join(host.directory, "storage")
        with open(uri_file, "w", encoding="utf-8") as file:
            file.write(host.storage + "\n")
        code, out, error = host.run("create", "--name", "Filbolaget", "--storage-uri-file", uri_file, storage=False)
        self.assertEqual(code, 0, error)
        code, _, _ = host.run(
            "create", "--name", "X", "--storage-uri-file", uri_file, "--storage", host.storage, storage=False
        )
        self.assertEqual(code, 2)

    def test_storage_that_is_not_there(self):
        self.host.start(wait=False)
        self.assertEqual(self.host.wait(), 5)
        self.assertIn('"code":"storage.not-found"', self.host.read_log())
        self.assertFalse(os.path.exists(self.host.connection_file))

    def test_a_port_that_is_taken(self):
        taken = socket.socket()
        self.addCleanup(taken.close)
        taken.bind(("127.0.0.1", 0))
        taken.listen(1)
        self.host.create()
        self.host.start(listen=f"127.0.0.1:{taken.getsockname()[1]}", wait=False)
        self.assertEqual(self.host.wait(), 6)

    def test_a_company_that_another_process_has(self):
        host = self.host
        host.create()
        host.start()
        second = BookHost(BINARY, host.directory)
        second.connection_file = os.path.join(host.directory, "second.json")
        second.log_file = os.path.join(host.directory, "second.log")
        second.start(wait=False)
        self.assertEqual(second.wait(), 4)
        self.assertIn('"code":"storage.locked"', second.read_log())
        # The first one is not disturbed, and lets go when it is stopped.
        self.assertEqual(host.get("/accounts").status, 200)
        self.assertEqual(host.stop(signal.SIGINT), 0)
        second.start()
        self.assertEqual(second.get("/accounts").status, 200)
        self.assertEqual(second.stop(), 0)

    def test_a_process_that_was_killed_leaves_its_lock(self):
        host = self.host
        host.create()
        host.start()
        accounts = add_accounts(host)
        made = host.post("/vouchers", voucher(accounts, "2026-01-15", "100.00"))
        self.assertEqual(made.status, 201)
        self.assertEqual(host.stop(signal.SIGKILL), -signal.SIGKILL)

        host.start(wait=False)
        self.assertEqual(host.wait(), 4)
        # Whoever knows that no other process has the company takes it over.
        host.start("--break-lock")
        # What was answered was stored.
        self.assertEqual(host.get(f"/vouchers/{made.json['id']}").status, 200)
        self.assertEqual(host.stop(), 0)
        host.start()
        self.assertEqual(host.stop(), 0)

    @unittest.skipUnless(LANGUAGE == "sv", "the system has no Swedish")
    def test_the_language_of_the_company(self):
        # The texts that are stored for good are in the company's
        # language: a process in another language does not serve it.
        host = self.host
        host.create("English Ltd", "--language", "en")
        host.start(wait=False)
        self.assertEqual(host.wait(), 1)
        self.assertIn("company.language-mismatch", host.read_log())
        host.start("--language", "en")
        self.assertEqual(host.get("").json["language"], "en")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print(__doc__, file=sys.stderr)
        sys.exit(2)
    BINARY = os.path.abspath(sys.argv.pop(1))
    unittest.main(verbosity=2)
