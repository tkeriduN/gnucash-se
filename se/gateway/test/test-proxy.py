#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""The gateway as callers meet it: who they are, which companies they
reach, and their requests passed on to the company's book host.

    test-proxy.py PATH/TO/gcse-gateway PATH/TO/gcse-server

Callers show a key to the API here; signing in with a password is tested
with the sessions. Only Python's standard library.
"""

import http.client
import json
import os
import re
import signal
import socket
import struct
import sys
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "server", "test"))
from gateway import Gateway  # noqa: E402
from bookhost import LANGUAGE, Answer, EventStream  # noqa: E402

BINARY = ""
BOOK_HOST = ""

ALL = 26  # The permissions of an administrator in a company: the books, its members and its mail.


class Served(unittest.TestCase):
    """One gateway with two companies and three users, for all the tests
    of a class: starting book hosts takes a moment."""

    @classmethod
    def setUpClass(cls):
        gateway = cls.gateway = Gateway(BINARY)
        cls.addClassCleanup(gateway.close)
        web = os.path.join(gateway.directory, "web")
        os.makedirs(os.path.join(web, "_app", "immutable"))
        for name, content in (("index.html", "<!doctype html><title>GnuCash SE</title><script src=/app.js></script>"),
                              ("app.js", "document.title = 'ready';"),
                              ("_app/immutable/chunk.abc123.js", "export const one = 1;")):
            with open(os.path.join(web, name), "w") as file:
                file.write(content)
        gateway.settings.update({"server-binary": BOOK_HOST, "web-root": web, "listen": "127.0.0.1:0"})
        gateway.book_hosts = {"first-backoff-ms": 100}
        gateway.write_config()
        gateway.init()
        gateway.json("user", "add", "anna", "--display-name", "Anna Berg", "--admin")
        gateway.json("user", "add", "bob")
        gateway.json("user", "add", "cia")
        cls.a = gateway.json("company", "add", "--name", "Alfa AB", "--organisation-number", "556000-0001",
                             "--administrator", "anna", "--language", LANGUAGE)
        cls.b = gateway.json("company", "add", "--name", "Beta AB", "--administrator", "anna", "--language", LANGUAGE)
        gateway.json("member", "set", cls.a["id"], "bob", "reader")
        gateway.json("member", "set", cls.b["id"], "cia", "clerk")
        cls.keys = {
            "anna": gateway.json("key", "add", "anna", "--name", "Annas")["token"],
            "bob": gateway.json("key", "add", "bob")["token"],
            "cia": gateway.json("key", "add", "cia")["token"],
            # A key of Anna's that reaches one company, and only to read.
            "narrow": gateway.json("key", "add", "anna", "--company", cls.a["id"], "--role", "reader")["token"],
        }
        ready = gateway.start()
        cls.url = ready["url"]
        cls.port = int(cls.url.rsplit(":", 1)[1])
        assert ready["companies"] == 2, ready
        for company in (cls.a, cls.b):
            gateway.wait_state(company["id"], "ready", timeout=120)

    def call(self, method, path, body=None, key="anna", headers=None, company=None):
        """A request as a program with a key sends it. @a path is below
        the company if one is given, else below /api/v1; one that begins
        with / twice is taken as it is."""
        if path.startswith("//"):
            path = path[1:]
        elif company:
            path = f"/api/v1/companies/{company['id']}{path}"
        else:
            path = "/api/v1" + path
        headers = dict(headers or {})
        if key:
            headers.setdefault("Authorization", "Bearer " + self.keys.get(key, key))
        data = None
        if body is not None:
            data = json.dumps(body).encode()
            headers.setdefault("Content-Type", "application/json")
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=60)
        try:
            connection.request(method, path, body=data, headers=headers)
            response = connection.getresponse()
            return Answer(response.status, response.getheaders(), response.read())
        finally:
            connection.close()

    def raw(self, data, timeout=10):
        """Bytes as they are, and what comes back until the server closes."""
        sock = socket.create_connection(("127.0.0.1", self.port), timeout=timeout)
        try:
            try:
                sock.sendall(data)
            except (BrokenPipeError, ConnectionResetError):
                pass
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

    def host_pid(self, company):
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            sock.connect(self.gateway.socket_of(company))
            return struct.unpack("3i", sock.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12))[0]
        finally:
            sock.close()


class WhoTheCallerIs(Served):
    def test_the_server_says_what_it_is_to_anyone(self):
        self.assertEqual(self.call("GET", "/health", key=None).json, {"status": "ok"})
        server = self.call("GET", "/server", key=None).json
        self.assertEqual((server["name"], server["license"]), ("GnuCash SE", "AGPL-3.0-or-later"))
        # Here a browser signs in with a user name and a password.
        self.assertEqual(server["sign_in"], ["password"])
        description = self.call("GET", "/openapi.yaml", key=None)
        self.assertEqual(description.status, 200)
        self.assertIn(b"openapi: 3.1", description.body)
        self.assertEqual(self.call("POST", "/health", {}, key=None).status, 405)

    def test_everything_else_is_for_someone(self):
        for path in ("/session", "/companies", "/chart-templates", "/report-layouts", "/nothing"):
            refused = self.call("GET", path, key=None)
            self.assertEqual((refused.status, refused.code), (401, "auth.required"), path)
            self.assertEqual(refused.headers["www-authenticate"], "Bearer")
        refused = self.call("GET", "/accounts", key=None, company=self.a)
        self.assertEqual((refused.status, refused.code), (401, "auth.required"))
        good = self.keys["bob"]
        for wrong in ("nonsense", "gcse_0000000000000000_" + "0" * 64, good[:-1] + ("0" if good[-1] != "0" else "1"),
                      good[:-1], good.upper(), ""):
            self.assertEqual(self.call("GET", "/session", key=None, headers={"Authorization": "Bearer " + wrong}).status,
                             401, wrong)
        self.assertEqual(self.call("GET", "/session", key=None, headers={"Authorization": "Basic " + good}).status, 401)

    def test_a_key_says_who_and_what_they_may_do_outside_the_companies(self):
        anna = self.call("GET", "/session").json
        # The organisation that the request is in: the only one there is.
        organisation = anna.pop("organisation")
        self.assertEqual(anna, {"user": "anna", "display_name": "Anna Berg", "login": "token",
                                "permissions": ["users.manage", "companies.create", "audit.read", "mail.manage"]})
        self.assertEqual(set(organisation), {"id", "short_name", "name", "administrator"})
        self.assertEqual((organisation["short_name"], organisation["name"], organisation["administrator"]),
                         ("testbyran-ab", "Testbyrån AB", True))
        bob = self.call("GET", "/session", key="bob").json
        self.assertEqual((bob["user"], bob["display_name"], bob["permissions"]), ("bob", "bob", []))
        self.assertEqual((bob["organisation"]["id"], bob["organisation"]["administrator"]),
                         (organisation["id"], False))
        # Nothing happens to a caller with a key that "signs out".
        self.assertEqual(self.call("DELETE", "/session", key="bob").status, 204)
        self.assertEqual(self.call("GET", "/session", key="bob").status, 200)

    def test_a_key_that_is_revoked_is_good_no_more_at_once(self):
        made = self.gateway.json("key", "add", "cia", "--name", "tillfällig")
        self.assertEqual(self.call("GET", "/session", key=made["token"]).json["user"], "cia")
        # The key itself is in no table: only what it is checked against.
        self.assertNotIn(made["token"].encode(), self.gateway.stored())
        self.assertNotIn(made["token"].rsplit("_", 1)[1].encode(), self.gateway.stored())
        self.assertEqual(self.gateway.json("key", "revoke", "cia", made["id"]), {"id": made["id"], "revoked": True})
        self.assertEqual(self.call("GET", "/session", key=made["token"]).status, 401)
        self.assertTrue(self.gateway.json("key", "list", "cia")["items"][-1]["revoked"])
        # One who is shut out is shut out with every key they have.
        other = self.gateway.json("user", "add", "dan")
        key = self.gateway.json("key", "add", "dan")["token"]
        self.assertEqual(other["state"], "invited")
        self.assertEqual(self.call("GET", "/session", key=key).status, 200)
        self.gateway.json("user", "set", "dan", "--disabled", "yes")
        self.assertEqual(self.call("GET", "/session", key=key).status, 401)

    def test_the_companies_are_the_ones_the_caller_has_a_role_in(self):
        mine = self.call("GET", "/companies").json["items"]
        self.assertEqual([(one["name"], one["role"], one["state"], len(one["permissions"])) for one in mine],
                         [("Alfa AB", "administrator", "ready", ALL), ("Beta AB", "administrator", "ready", ALL)])
        self.assertEqual(mine[0]["organisation_number"], "556000-0001")
        self.assertNotIn("organisation_number", mine[1])
        self.assertEqual(set(mine[0]),
                         {"id", "name", "organisation_number", "state", "role", "permissions", "organisation"})
        self.assertEqual(mine[0]["organisation"], mine[1]["organisation"])
        self.assertEqual(set(mine[0]["organisation"]), {"id", "short_name", "name"})
        bobs = self.call("GET", "/companies", key="bob").json["items"]
        self.assertEqual([(one["id"], one["role"]) for one in bobs], [(self.a["id"], "reader")])
        self.assertNotIn("vouchers.write", bobs[0]["permissions"])
        cias = self.call("GET", "/companies", key="cia").json["items"]
        self.assertEqual([(one["name"], one["role"]) for one in cias], [("Beta AB", "clerk")])
        self.assertIn("vouchers.write", cias[0]["permissions"])
        # A key that is for one company, and to read, reaches that and no more.
        narrow = self.call("GET", "/companies", key="narrow").json["items"]
        self.assertEqual([(one["id"], one["role"]) for one in narrow], [(self.a["id"], "reader")])
        # Companies are made by an administrator of the organisation.
        self.assertEqual(self.call("POST", "/companies", {}, key="bob").status, 403)
        self.assertEqual(self.call("PUT", "/companies", {}, key="bob").status, 405)

    def test_what_comes_with_the_program_is_told_in_the_language_asked_for(self):
        charts = self.call("GET", "/chart-templates", key="bob").json["items"]
        self.assertEqual(
            [chart["id"] for chart in charts],
            ["bas-2026-ab-k2", "bas-2026-ef", "bas-2026", "bas-2019-k2", "bas-2019-k1"])
        # The older editions are there for the companies that have them.
        self.assertEqual([chart["begin_with"] for chart in charts], [True, True, True, False, False])
        self.assertEqual(charts[0]["title"], "BAS 2026 för aktiebolag (K2)")
        self.assertIn("description", charts[0])
        english = self.call("GET", "/chart-templates?language=en", key="bob").json["items"]
        self.assertEqual(english[0]["title"], "BAS 2026 for limited companies (K2)")
        layouts = self.call("GET", "/report-layouts?language=en", key="bob").json["items"]
        self.assertEqual({layout["id"] for layout in layouts}, {"bas-2026", "by-type"})
        self.assertEqual(set(layouts[0]), {"id", "title"})
        self.assertEqual(self.call("GET", "/chart-templates?language=de", key="bob").status, 400)


class PassedOn(Served):
    def test_a_request_reaches_the_book_host_with_who_asks_and_as_what(self):
        account = self.call("POST", "/accounts", {"number": "1930", "name": "Företagskonto", "type": "bank"},
                            company=self.a, headers={"Idempotency-Key": "konto-1930-a"})
        self.assertEqual(account.status, 201, account)
        # What the book host says of the new resource comes through.
        self.assertTrue(account.headers["location"].startswith(f"/api/v1/companies/{self.a['id']}/accounts/"))
        self.assertIn("etag", account.headers)
        self.assertEqual(account.headers["cache-control"], "no-store")
        self.assertEqual(account.headers["x-content-type-options"], "nosniff")
        self.assertRegex(account.headers["x-request-id"], r"^[0-9a-f]{16}$")
        # How long it waited and took, there and here.
        self.assertRegex(account.headers["server-timing"], r"^queue;dur=[\d.]+, engine;dur=[\d.]+, gateway;dur=[\d.]+$")
        self.assertNotIn("set-cookie", account.headers)
        # The same request again is answered as it was, and said to be so.
        again = self.call("POST", "/accounts", {"number": "1930", "name": "Företagskonto", "type": "bank"},
                          company=self.a, headers={"Idempotency-Key": "konto-1930-a"})
        self.assertEqual((again.status, again.headers.get("idempotent-replay")), (201, "true"))

        # Bob reads what Anna entered, and may do no more than read.
        seen = self.call("GET", "/accounts", key="bob", company=self.a)
        self.assertEqual([one["number"] for one in seen.json["items"]], ["1930"])
        refused = self.call("POST", "/accounts", {"number": "1940", "name": "X", "type": "bank"}, key="bob",
                            company=self.a, headers={"Idempotency-Key": "konto-1940-a"})
        self.assertEqual((refused.status, refused.code), (403, "auth.forbidden"))
        # Anna's own key, where it is cut down to reading.
        refused = self.call("POST", "/accounts", {"number": "1940", "name": "X", "type": "bank"}, key="narrow",
                            company=self.a, headers={"Idempotency-Key": "konto-1940-b"})
        self.assertEqual((refused.status, refused.code), (403, "auth.forbidden"))
        # The book of one company is not the book of the other.
        self.assertEqual(self.call("GET", "/accounts", company=self.b).json["items"], [])

        # What is done is signed with the name of who did it.
        history = self.call("GET", "/history?limit=1000", company=self.a).json["items"]
        self.assertEqual(history[-1]["signature"], "anna")
        # And the book host logged the request as the gateway's, with the same id.
        number, logged = self.gateway.wait_for(
            lambda entry: entry.get("event") == "request" and entry.get("company") == self.a["id"]
            and entry.get("request_id") == account.headers["x-request-id"])
        self.assertEqual((logged["user"], logged["status"]), ("anna", 201))

    def test_preconditions_and_the_answer_to_head_come_through(self):
        company = self.call("GET", "", company=self.b)
        self.assertEqual(company.status, 200)
        etag = company.headers["etag"]
        # What the caller has already is not sent again.
        made = self.call("POST", "/accounts", {"number": "1910", "name": "Kassa", "type": "cash"}, company=self.b,
                         headers={"Idempotency-Key": "konto-1910-b"})
        account = made.headers["location"][len(f"/api/v1/companies/{self.b['id']}"):]
        kept = self.call("GET", account, company=self.b, headers={"If-None-Match": made.headers["etag"]})
        self.assertEqual((kept.status, kept.body), (304, b""))
        self.assertEqual(self.call("GET", account, company=self.b, headers={"If-None-Match": '"other"'}).status, 200)
        stale = self.call("PATCH", "", {"name": "Beta Nya AB"}, company=self.b, headers={"If-Match": '"stale"'})
        self.assertEqual((stale.status, stale.code), (412, "conflict"))
        self.assertEqual(self.call("PATCH", "", {"name": "Beta Nya AB"}, company=self.b).status, 428)
        changed = self.call("PATCH", "", {"name": "Beta AB"}, company=self.b, headers={"If-Match": etag})
        self.assertEqual(changed.status, 200, changed)
        head = self.call("HEAD", "/accounts", company=self.b)
        self.assertEqual((head.status, head.body), (200, b""))
        self.assertEqual(int(head.headers["content-length"]),
                         len(self.call("GET", "/accounts", company=self.b).body))

    def test_a_company_that_the_caller_has_no_role_in_is_not_there(self):
        there = self.call("GET", "", key="bob", company=self.a)
        self.assertEqual(there.status, 200)
        for key, company in (("bob", self.b), ("cia", self.a), ("narrow", self.b)):
            for method, path in (("GET", ""), ("GET", "/accounts"), ("POST", "/accounts"), ("GET", "/events")):
                refused = self.call(method, path, {} if method == "POST" else None, key=key, company=company)
                self.assertEqual((refused.status, refused.code), (404, "company.not-found"), (key, method, path))
        # A company that does not exist is refused in the very same way.
        missing = self.call("GET", "//api/v1/companies/" + "0" * 32, key="bob")
        self.assertEqual((missing.status, missing.code), (404, "company.not-found"))
        self.assertEqual(missing.json["detail"], self.call("GET", "", key="bob", company=self.b).json["detail"])

    def upload(self, content, key="anna", company=None, name="a.pdf", headers=None):
        company = company or self.a
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=60)
        try:
            connection.request("POST", f"/api/v1/companies/{company['id']}/documents?name={name}", body=content,
                               headers={"Authorization": "Bearer " + self.keys[key], **(headers or {})})
            response = connection.getresponse()
            return Answer(response.status, response.getheaders(), response.read())
        finally:
            connection.close()

    def test_a_file_goes_through_and_comes_back(self):
        content = b"%PDF-1 " + os.urandom(20 * 1024 * 1024)
        self.assertEqual(self.call("GET", "/server", key=None).json["max_document_size"], 25 * 1024 * 1024)
        made = self.upload(content)
        self.assertEqual(made.status, 201, made)
        self.assertEqual(made.json["added_by"], "anna")
        self.assertEqual(made.headers["location"], f"/api/v1/companies/{self.a['id']}/documents/{made.json['id']}")
        path = f"/documents/{made.json['id']}/content"
        back = self.call("GET", path, company=self.a, key="bob")
        self.assertEqual(back.body, content)
        self.assertEqual(back.headers["content-type"], "application/pdf")
        self.assertEqual(back.headers["content-disposition"], "inline; filename*=UTF-8''a.pdf")
        self.assertIn("default-src 'none'", back.headers["content-security-policy"])
        self.assertEqual(back.headers["x-content-type-options"], "nosniff")
        head = self.call("HEAD", path, company=self.a)
        self.assertEqual(head.headers["content-length"], str(len(content)))
        self.assertEqual(self.call("GET", path, company=self.a, headers={"If-None-Match": back.headers["etag"]}).status,
                         304)
        # It is kept with the company, also where the books are in a database.
        self.assertTrue(os.path.exists(os.path.join(
            self.gateway.data, "companies", self.a["directory"], "documents", made.json["sha256"][:2],
            made.json["sha256"])))
        # Nobody of another company gets at it, nor by its name in their own.
        self.assertEqual(self.call("GET", path, company=self.a, key="cia").status, 404)
        self.assertEqual(self.call("GET", path, company=self.b, key="cia").status, 404)

    def test_a_report_as_a_pdf_comes_through(self):
        made = self.call("GET", "/server", key=None).json["pdf"]
        if not made and os.environ.get("GCSE_REQUIRE_PDF"):
            self.fail("the book hosts make no PDFs, and here they have to (GCSE_REQUIRE_PDF)")
        target = "/reports/trial-balance?from=2026-01-01&to=2026-12-31&format=pdf&language=en"
        answer = self.call("GET", target, key="bob", company=self.a)
        if made:
            self.assertEqual(answer.status, 200, answer)
            self.assertEqual(answer.headers["content-type"], "application/pdf")
            self.assertEqual(answer.headers["content-disposition"],
                             "inline; filename*=UTF-8''Trial%20balance%20Alfa%20AB%202026-01-01_2026-12-31.pdf")
            self.assertIn("default-src 'none'", answer.headers["content-security-policy"])
            self.assertEqual(answer.headers["cache-control"], "private, no-store")
            self.assertEqual(answer.headers["x-content-type-options"], "nosniff")
            self.assertTrue(answer.body.startswith(b"%PDF-"), answer.body[:20])
        else:
            self.assertEqual((answer.status, answer.json["code"]), (501, "pdf.unavailable"), answer)
        # Only for who reaches the company, as its books are.
        self.assertEqual(self.call("GET", target, key="cia", company=self.a).status, 404)
        self.assertEqual(self.call("GET", target, key=None, company=self.a).status, 401)
        # What is wrong with the request is said by the book host, as it is.
        wrong = self.call("GET", target + "&limit=5", key="bob", company=self.a)
        self.assertEqual((wrong.status, wrong.json["field"]), (400, "limit"), wrong)

    def test_who_may_not_send_a_file_is_told_before_it_is_sent(self):
        def head(key, company, length=20 * 1024 * 1024, more=""):
            authorization = f"Authorization: Bearer {self.keys.get(key, key)}\r\n" if key else ""
            return self.raw(f"POST /api/v1/companies/{company['id']}/documents?name=a.pdf HTTP/1.1\r\n"
                            f"Host: 127.0.0.1:{self.port}\r\n{authorization}{more}"
                            f"Content-Length: {length}\r\n\r\n".encode()).split(b"\r\n")[0]

        # Not a byte of the file has been sent in any of these.
        self.assertIn(b" 401 ", head(None, self.a))
        self.assertIn(b" 401 ", head("gcse_0_none", self.a))
        self.assertIn(b" 403 ", head("bob", self.a))     # A reader.
        self.assertIn(b" 403 ", head("narrow", self.a))  # A key that only reads.
        self.assertIn(b" 404 ", head("cia", self.a))     # No role in the company.
        self.assertIn(b" 404 ", head("narrow", self.b))  # A key for another company.
        self.assertIn(b" 413 ", head("anna", self.a, length=25 * 1024 * 1024 + 1))
        self.assertIn(b" 403 ", head("anna", self.a, more="Origin: https://example.com\r\n"))
        # And one that may, who asks first, is told to go on.
        sock = socket.create_connection(("127.0.0.1", self.port), timeout=10)
        with sock:
            sock.sendall(f"POST /api/v1/companies/{self.b['id']}/documents?name=a.txt HTTP/1.1\r\n"
                         f"Host: 127.0.0.1:{self.port}\r\nAuthorization: Bearer {self.keys['cia']}\r\n"
                         "Expect: 100-continue\r\nContent-Length: 5\r\n\r\n".encode())
            self.assertTrue(sock.recv(1000).startswith(b"HTTP/1.1 100 "))
            sock.sendall(b"hello")
            self.assertTrue(sock.recv(1000).startswith(b"HTTP/1.1 201 "))
        # Other requests take no more than they did.
        self.assertEqual(self.call("POST", "/vouchers", {"text": "x" * (2 * 1024 * 1024)}, company=self.a).status, 413)

    def test_who_lost_their_access_while_the_file_was_sent_is_refused(self):
        made = self.gateway.json("key", "add", "anna", "--name", "short")
        before = self.call("GET", "/documents?limit=1000", company=self.a).json["items"]
        content = b"sent by one who was let in when it began"
        with socket.create_connection(("127.0.0.1", self.port), timeout=10) as sock:
            sock.sendall(f"POST /api/v1/companies/{self.a['id']}/documents?name=a.txt HTTP/1.1\r\n"
                         f"Host: 127.0.0.1:{self.port}\r\nAuthorization: Bearer {made['token']}\r\n"
                         f"Expect: 100-continue\r\nContent-Length: {len(content)}\r\n\r\n".encode())
            self.assertTrue(sock.recv(1000).startswith(b"HTTP/1.1 100 "))
            sock.sendall(content[:10])
            self.gateway.json("key", "revoke", "anna", made["id"])
            sock.sendall(content[10:])
            self.assertTrue(sock.recv(1000).startswith(b"HTTP/1.1 401 "))
        self.assertEqual(self.call("GET", "/documents?limit=1000", company=self.a).json["items"], before)

    def test_an_address_that_can_be_read_in_two_ways_is_not_passed_on(self):
        a, b = self.a["id"], self.b["id"]
        for path in (f"/api/v1/companies/{a.upper()}/accounts", f"/api/v1/companies/{a}0/accounts",
                     f"/api/v1/companies/{a[:-1]}/accounts", f"/api/v1/companies/{a}/../{b}/accounts",
                     f"/api/v1/companies/{a}/%2e%2e/{b}/accounts", f"/api/v1/companies/{a}%2faccounts",
                     f"/api/v1/companies/{a}/accounts/..", f"/api/v1/companies/{a}//accounts",
                     f"/api/v1/companies/{a}/accounts%00", "/api/v1/companies/../health",
                     f"/api/v1/companies/{a}\\accounts"):
            refused = self.call("GET", "/" + path, key="bob")
            self.assertIn(refused.status, (400, 404), path)
            self.assertNotEqual(refused.status, 200, path)
        self.assertEqual(self.call("GET", "//api/v2/companies", key="bob").status, 404)
        self.assertEqual(self.call("GET", "//api", key="bob").status, 404)

    def test_who_the_caller_is_is_not_for_the_caller_to_say(self):
        for header in ({"X-GCSE-User": "anna"}, {"X-GCSE-Role": "administrator"}, {"X-GCSE-Request-Id": "mine"},
                       {"x-gcse-anything": "1"}):
            refused = self.call("GET", "/accounts", key="bob", company=self.a, headers=header)
            self.assertEqual((refused.status, refused.code), (400, "request.invalid"), header)
        # Nor is what the caller showed the gateway for the book host to see.
        self.call("GET", "/accounts", key="bob", company=self.a, headers={"Cookie": "kaka=hemlig-kaka"})
        time.sleep(0.2)
        log = json.dumps(self.gateway.log)
        self.assertNotIn("hemlig-kaka", log)
        for key in self.keys.values():
            self.assertNotIn(key, log)
            self.assertNotIn(key.rsplit("_", 1)[1], log)

    def test_requests_are_addressed_to_this_server_from_its_own_pages(self):
        self.assertEqual(self.call("GET", "/health", key=None, headers={"Host": "evil.example"}).code, "request.host")
        self.assertEqual(self.call("GET", "//", key=None, headers={"Host": "evil.example"}).status, 400)
        self.assertEqual(self.call("GET", "/health", key=None, headers={"Host": f"localhost:{self.port}"}).status, 200)
        for origin in ("http://evil.example", f"https://127.0.0.1:{self.port}", "null"):
            refused = self.call("GET", "/session", headers={"Origin": origin})
            self.assertEqual((refused.status, refused.code), (403, "request.origin"), origin)
        self.assertEqual(self.call("GET", "/session", headers={"Origin": self.url}).status, 200)
        self.assertEqual(self.call("GET", "/session", headers={"Sec-Fetch-Site": "cross-site"}).status, 403)
        self.assertEqual(self.call("GET", "/session", headers={"Sec-Fetch-Site": "same-origin"}).status, 200)

    def test_what_the_transport_refuses_it_refuses_here_too(self):
        key = self.keys["bob"]
        path = f"/api/v1/companies/{self.a['id']}/accounts"
        host = f"Host: 127.0.0.1:{self.port}\r\nAuthorization: Bearer {key}\r\n"
        both = self.raw(f"POST {path} HTTP/1.1\r\n{host}Content-Length: 4\r\nTransfer-Encoding: chunked\r\n\r\n"
                        "0\r\n\r\n".encode())
        self.assertIn(b" 400 ", both.split(b"\r\n")[0])
        two = self.raw(f"GET {path} HTTP/1.1\r\n{host}\r\nGET /api/v1/health HTTP/1.1\r\n{host}\r\n".encode())
        self.assertIn(b" 400 ", two.split(b"\r\n")[0])
        self.assertEqual(two.count(b"HTTP/1.1 "), 1)
        twice = self.raw(f"GET {path} HTTP/1.1\r\n{host}Host: other\r\n\r\n".encode())
        self.assertIn(b" 400 ", twice.split(b"\r\n")[0])
        large = self.raw(f"GET {path} HTTP/1.1\r\n{host}X-Padding: {'a' * 20000}\r\n\r\n".encode())
        self.assertIn(b" 431 ", large.split(b"\r\n")[0])
        body = self.raw(f"POST {path} HTTP/1.1\r\n{host}Content-Type: application/json\r\n"
                        f"Content-Length: {2 * 1024 * 1024}\r\n\r\n".encode() + b"x" * 65536)
        self.assertIn(b" 413 ", body.split(b"\r\n")[0])
        self.assertEqual(self.call("POST", "/accounts", {}, key="bob", company=self.a,
                                   headers={"Expect": "100-continue"}).status, 417)
        self.assertEqual(self.raw(b"not http at all\r\n\r\n").split(b" ")[1], b"400")

    def test_the_web_client_is_served_to_anyone(self):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=30)
        self.addCleanup(connection.close)

        def get(path, headers=None):
            connection.request("GET", path, headers=headers or {})
            response = connection.getresponse()
            return response.status, {name.lower(): value for name, value in response.getheaders()}, response.read()

        status, headers, body = get("/")
        self.assertEqual(status, 200)
        self.assertIn(b"<title>GnuCash SE</title>", body)
        self.assertIn("default-src 'self'", headers["content-security-policy"])
        self.assertEqual(headers["x-frame-options"], "DENY")
        self.assertEqual(headers["cache-control"], "no-cache")
        # An address of the client's own gets the client.
        self.assertEqual(get(f"/c/{self.a['id']}/vouchers")[2], body)
        status, headers, _ = get("/_app/immutable/chunk.abc123.js")
        self.assertEqual((status, headers["cache-control"]), (200, "public, max-age=31536000, immutable"))
        self.assertEqual(get("/", {"If-None-Match": get("/")[1]["etag"]})[0], 304)
        self.assertEqual(get("/missing.js")[0], 404)
        self.assertEqual(get("/../etc/passwd")[0], 404)
        # What is under /api is the API and never the client.
        status, headers, body = get("/api/v1/nothing", {"Authorization": "Bearer " + self.keys["bob"]})
        self.assertEqual((status, headers["content-type"]), (404, "application/problem+json"))
        self.assertEqual(self.call("POST", "//", {}, key=None).status, 404)


class WhileItChanges(Served):
    def events(self, company, key="anna", last=None, client=None):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=20)
        headers = {"Authorization": "Bearer " + self.keys[key], "Accept": "text/event-stream"}
        if last:
            headers["Last-Event-ID"] = last
        connection.request("GET", f"/api/v1/companies/{company['id']}/events" +
                           ("?client=" + client if client else ""), headers=headers)
        return EventStream(connection, connection.getresponse())

    def test_who_is_here_and_whose_change_it_was(self):
        def present(stream):
            event = stream.next_event()
            self.assertEqual(event["event"], "presence", event)
            return json.loads(event["data"])["present"]

        # What a user is called is told as it is, whatever letters it has.
        self.gateway.json("user", "set", "bob", "--display-name", "Björn Ek, 100 %")
        self.addCleanup(self.gateway.json, "user", "set", "bob", "--display-name", "bob")
        anna = self.events(self.a, client="annas-window")
        self.addCleanup(anna.close)
        self.assertIn("id", anna.next())
        me = {"client": "annas-window", "user": "anna", "name": "Anna Berg"}
        self.assertEqual(present(anna), [me])
        bob = self.events(self.a, key="bob", client="bobs-window")
        self.addCleanup(bob.close)
        self.assertIn("id", bob.next())
        him = {"client": "bobs-window", "user": "bob", "name": "Björn Ek, 100 %"}
        self.assertEqual(present(bob), [me, him])
        self.assertEqual(present(anna), [me, him])

        # Where a window is, is said by the one whose window it is.
        said = self.call("PUT", "/presence/bobs-window", {"resource": "accounts/1930", "editing": True},
                         key="bob", company=self.a)
        self.assertEqual(said.status, 204, said)
        self.assertEqual(present(anna), [me, {**him, "resource": "accounts/1930", "editing": True}])
        present(bob)
        other = self.call("PUT", "/presence/annas-window", {"resource": "accounts"}, key="bob", company=self.a)
        self.assertEqual((other.status, other.code), (404, "presence.not-found"))

        # A change says whose it was, and which window it came from.
        made = self.call("POST", "/accounts", {"number": "2442", "name": "Skuld 3", "type": "payable"},
                         company=self.a, headers={"Idempotency-Key": "konto-2442-a",
                                                  "X-GCSE-Client": "annas-window"})
        self.assertEqual(made.status, 201, made)
        change = json.loads(bob.next_event()["data"])
        self.assertEqual((change["by"], change["client"]), ("anna", "annas-window"))
        # The window that it came from is told too, and knows it for its own.
        self.assertEqual(json.loads(anna.next_event()["data"])["client"], "annas-window")
        # Who the caller is, and what they are called, is still not for
        # the caller to say.
        for name in ("X-GCSE-User", "X-GCSE-User-Name"):
            refused = self.call("GET", "/accounts", company=self.a, headers={name: "eve"})
            self.assertEqual((refused.status, refused.code), (400, "request.invalid"), name)

        # Those who are in one company are not told about in another.
        elsewhere = self.events(self.b, client="annas-other-window")
        self.addCleanup(elsewhere.close)
        self.assertIn("id", elsewhere.next())
        self.assertEqual(present(elsewhere), [{"client": "annas-other-window", "user": "anna",
                                               "name": "Anna Berg"}])
        # And one who leaves is gone.
        bob.close()
        self.assertEqual(present(anna), [me])

    def test_what_changes_is_told_as_it_changes_and_a_book_host_comes_back(self):
        gateway = self.gateway
        stream = self.events(self.a, key="bob")
        self.addCleanup(stream.connection.close)
        self.assertEqual((stream.status, stream.headers["content-type"]), (200, "text/event-stream"))
        self.assertEqual(stream.headers["x-accel-buffering"], "no")
        first = stream.next()
        self.assertIn("id", first)
        made = self.call("POST", "/accounts", {"number": "2440", "name": "Leverantörsskulder", "type": "payable"},
                         company=self.a, headers={"Idempotency-Key": "konto-2440-a"})
        self.assertEqual(made.status, 201, made)
        change = stream.next()
        self.assertEqual(change["event"], "change")
        self.assertIn("accounts", json.dumps(change["data"]))
        # What was missed is told to one who comes back and says where they were.
        self.call("POST", "/accounts", {"number": "2441", "name": "Skuld 2", "type": "payable"}, company=self.a,
                  headers={"Idempotency-Key": "konto-2441-a"})
        later = self.events(self.a, key="bob", last=first["id"])
        self.addCleanup(later.connection.close)
        self.assertEqual([later.next()["event"], later.next()["event"]], ["change", "change"])
        # A stream is for one who has a role in the company.
        refused = self.events(self.b, key="bob")
        self.addCleanup(refused.connection.close)
        self.assertEqual(refused.status, 404)

        # The book host is killed. Those who listen are told by the end of
        # the stream; one who asks meanwhile is told to wait; and then it
        # is there again with what was entered.
        mark = len(gateway.log)
        self.assertEqual(stream.next()["event"], "change")
        os.kill(self.host_pid(self.a), signal.SIGKILL)
        self.assertIsNone(stream.next())
        gateway.wait_state(self.a["id"], "backoff", after=mark)
        seen = set()
        deadline = time.monotonic() + 120
        while time.monotonic() < deadline:
            answer = self.call("GET", "/accounts", key="bob", company=self.a)
            seen.add((answer.status, answer.code))
            if answer.status == 200:
                break
            self.assertEqual((answer.status, answer.code), (503, "company.loading"))
            self.assertEqual(answer.headers["retry-after"], "1")
            listed = self.call("GET", "/companies", key="bob").json["items"][0]
            self.assertIn(listed["state"], ("loading", "ready"))
            time.sleep(0.1)
        self.assertIn((200, None), seen)
        self.assertEqual([one["number"] for one in answer.json["items"]], ["2440", "2441"])
        # The other company never noticed.
        self.assertEqual(self.call("GET", "/accounts", company=self.b).status, 200)


class Stopping(unittest.TestCase):
    def test_the_gateway_stops_with_its_book_hosts_and_what_is_listened_to(self):
        gateway = Gateway(BINARY)
        self.addCleanup(gateway.close)
        gateway.settings.update({"server-binary": BOOK_HOST, "listen": "127.0.0.1:0"})
        gateway.write_config()
        gateway.init()
        gateway.json("user", "add", "anna")
        company = gateway.json("company", "add", "--name", "Alfa AB", "--administrator", "anna", "--language", LANGUAGE)
        key = gateway.json("key", "add", "anna")["token"]
        port = int(gateway.start()["url"].rsplit(":", 1)[1])
        gateway.wait_state(company["id"], "ready", timeout=120)
        connection = http.client.HTTPConnection("127.0.0.1", port, timeout=20)
        self.addCleanup(connection.close)
        connection.request("GET", f"/api/v1/companies/{company['id']}/events", headers={"Authorization": "Bearer " + key})
        stream = EventStream(connection, connection.getresponse())
        self.assertEqual(stream.status, 200)
        self.assertIn("id", stream.next())
        # No web client was given: there is nothing outside the API.
        other = http.client.HTTPConnection("127.0.0.1", port, timeout=20)
        self.addCleanup(other.close)
        other.request("GET", "/")
        self.assertEqual(other.getresponse().status, 404)
        other.close()

        began = time.monotonic()
        self.assertEqual(gateway.stop(), 0)
        self.assertLess(time.monotonic() - began, 20)
        self.assertIsNone(stream.next())
        self.assertEqual(gateway.states(company["id"])[-2:], ["stopping", "stopped"])
        with self.assertRaises(OSError):
            socket.create_connection(("127.0.0.1", port), timeout=2).close()
        # The address it listens on has to be this machine's.
        gateway.settings["listen"] = "0.0.0.0:8743"
        gateway.write_config()
        code, out, error = gateway.run("serve")
        self.assertEqual((code, out), (2, ""))
        self.assertIn("listen.invalid", error)
        self.assertIn("listen-on-network", error)
        # Unless it is said that a network is what reaches it, as in a
        # container: then it is there on every address of the machine.
        gateway.settings.update({"listen": "0.0.0.0:0", "listen-on-network": "yes"})
        gateway.write_config()
        port = int(gateway.start()["url"].rsplit(":", 1)[1])
        here = ["127.0.0.1"]
        try:
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
                probe.connect(("192.0.2.1", 9))
                if not probe.getsockname()[0].startswith("127."):
                    here.append(probe.getsockname()[0])
        except OSError:
            pass
        for address in here:
            one = http.client.HTTPConnection(address, port, timeout=20)
            self.addCleanup(one.close)
            # The name of the server is still the one that it was given.
            one.request("GET", "/api/v1/server", headers={"Host": f"127.0.0.1:{port}"})
            self.assertEqual(one.getresponse().status, 200, address)
            one.close()
        self.assertEqual(gateway.stop(), 0)


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit("usage: test-proxy.py PATH/TO/gcse-gateway PATH/TO/gcse-server")
    BINARY = sys.argv.pop(1)
    BOOK_HOST = sys.argv.pop(1)
    unittest.main(verbosity=2)
