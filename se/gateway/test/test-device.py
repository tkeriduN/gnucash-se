#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""A program that is let in with a code: it asks, shows its user a short
code, and the user says yes or no in a browser where they are signed in.
What the program gets is a session of its own kind. And gcse, which is such
a program: "gcse login" and "gcse logout", also over TLS.

    test-device.py PATH/TO/gcse-gateway PATH/TO/gcse-server PATH/TO/gcse

Only Python's standard library, and the openssl program for the
certificates of the part that is about TLS, which is skipped without it.
"""

import http.client
import json
import os
import re
import shutil
import socket
import sqlite3
import ssl
import stat
import subprocess
import sys
import tempfile
import threading
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "server", "test"))
import gateway  # noqa: E402
from gateway import Gateway, token_of  # noqa: E402
from bookhost import LANGUAGE, Answer, EventStream  # noqa: E402
from mailsink import have_openssl  # noqa: E402

BINARY = ""
BOOK_HOST = ""
CLI = ""

PROXY = "127.0.0.2"  # Where the go-between of the test calls from.
USERS = ("anna", "bob", "dan", "gun")
PASSWORDS = {name: f"korrekt häst batteri {name}" for name in USERS}
USER_CODE = r"^[BCDFGHJKLMNPQRSTVWXZ]{4}-[BCDFGHJKLMNPQRSTVWXZ]{4}$"

# Every secret that a test has come by: none of them may be in a log, or
# in what gcse says.
SECRETS = set(PASSWORDS.values())
SAID = []  # What gcse has written, to anybody.

GATEWAY = None
PORT = 0
PUBLIC = ""
COMPANY = None
WORK = ""
TLS = None        # TLS in front of the gateway, with a certificate for localhost.
OTHER_TLS = None  # The same with a certificate for another name.


class Terminator:
    """TLS in front of the gateway, as a reverse proxy is: what comes in
    is passed on as it is."""

    def __init__(self, cert, key):
        self.cert = cert
        self.context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.context.load_cert_chain(cert, key)
        self.listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.listener.bind(("127.0.0.1", 0))
        self.listener.listen(16)
        self.port = self.listener.getsockname()[1]
        self.to = 0  # The gateway's port, when it is known.
        self.handshakes = 0
        threading.Thread(target=self._accept, daemon=True).start()

    def _accept(self):
        while True:
            try:
                connection, _ = self.listener.accept()
            except OSError:
                return
            threading.Thread(target=self._serve, args=(connection,), daemon=True).start()

    def _serve(self, connection):
        connection.settimeout(60)
        try:
            secured = self.context.wrap_socket(connection, server_side=True)
        except (OSError, ssl.SSLError):
            connection.close()
            return
        self.handshakes += 1
        try:
            inner = socket.create_connection(("127.0.0.1", self.to), timeout=60)
        except OSError:
            secured.close()
            return

        def onward():
            try:
                while True:
                    data = secured.recv(65536)
                    if not data:
                        break
                    inner.sendall(data)
            except (OSError, ssl.SSLError):
                pass
            try:
                inner.shutdown(socket.SHUT_WR)
            except OSError:
                pass

        other = threading.Thread(target=onward, daemon=True)
        other.start()
        try:
            while True:
                data = inner.recv(65536)
                if not data:
                    break
                secured.sendall(data)
        except (OSError, ssl.SSLError):
            pass
        # Both are ended first and closed when nobody reads them any more: the
        # number of a socket that is closed goes to the next one that is
        # opened, and the other thread would read from that.
        for one in (secured, inner):
            try:
                one.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
        other.join()
        for one in (secured, inner):
            try:
                one.close()
            except OSError:
                pass

    def close(self):
        self.listener.close()


def certificate(directory, name, host):
    """A certificate for one name, and its key."""
    cert, key = os.path.join(directory, name + ".pem"), os.path.join(directory, name + ".key")
    subprocess.run(["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256", "-nodes",
                    "-keyout", key, "-out", cert, "-days", "2", "-subj", f"/CN={host}",
                    "-addext", f"subjectAltName=DNS:{host}"],
                   check=True, capture_output=True)
    return cert, key


def call(method, path, body=None, token=None, source="127.0.0.1", forwarded=None, cookie=None, headers=None):
    """A request as a program makes it: nothing of a browser's with it."""
    sent = {}
    if token:
        sent["Authorization"] = "Bearer " + token
    if cookie:
        sent["Cookie"] = cookie
    if forwarded:
        sent["X-Forwarded-For"] = forwarded
    data = None
    if body is not None:
        data = body if isinstance(body, bytes) else json.dumps(body).encode()
        sent["Content-Type"] = "application/json"
    sent.update(headers or {})
    sent = {name: value for name, value in sent.items() if value is not None}
    connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=120, source_address=(source, 0))
    try:
        connection.request(method, "/api/v1" + path, body=data, headers=sent)
        response = connection.getresponse()
        return Answer(response.status, response.getheaders(), response.read())
    finally:
        connection.close()


def ask(name="gcse on testet", **how):
    """A program asks to be let in; the answer, with its two codes."""
    answer = call("POST", "/device-codes", {"name": name}, **how)
    if answer.status == 201:
        SECRETS.add(answer.json["device_code"])
    return answer


def fetch(asked):
    """The program asks how its request has gone."""
    answer = call("POST", "/device-codes/token", {"device_code": asked.json["device_code"]})
    if answer.status == 200 and "token" in answer.json:
        SECRETS.add(answer.json["token"])
    return answer


def signed_in(name, password=None):
    browser = gateway.Browser(PORT, SECRETS)
    answer = browser.sign_in(name, password or PASSWORDS[name])
    assert answer.status == 201, answer
    return browser


def settle(browser, asked, approved=True, **how):
    return browser.call("POST", f"/device-codes/{asked.json['user_code']}/approval", {"approved": approved}, **how)


def let_in(browser, name="gcse on testet"):
    """The whole way; the token that the program got."""
    asked = ask(name)
    assert asked.status == 201, asked
    said = settle(browser, asked)
    assert said.status == 204, said
    got = fetch(asked)
    assert got.status == 200 and got.json["status"] == "approved", got
    return got.json["token"]


def log_rows(action=None):
    """(action, actor, login, ip, target, detail) of the gateway's log."""
    database = sqlite3.connect(f"file:{GATEWAY.data}/control.sqlite?mode=ro", uri=True)
    try:
        rows = database.execute("SELECT action, actor, login, ip, target, detail FROM audit_log ORDER BY id").fetchall()
    finally:
        database.close()
    return [row for row in rows if action is None or row[0] == action]


def request_line(answer):
    """The line that the gateway wrote about the request that this is the
    answer to."""
    wanted = answer.headers["x-request-id"]
    return GATEWAY.wait_for(lambda entry: entry.get("event") == "request" and entry.get("request_id") == wanted,
                            after=0)[1]


def setUpModule():
    global GATEWAY, PORT, PUBLIC, COMPANY, WORK, TLS, OTHER_TLS
    WORK = tempfile.mkdtemp(prefix="gcse-device-")
    public = "http://127.0.0.1:8743"
    if have_openssl():
        # The gateway is told that users open it through the TLS in front
        # of it, which therefore is there first.
        TLS = Terminator(*certificate(WORK, "good", "localhost"))
        OTHER_TLS = Terminator(*certificate(WORK, "other", "elsewhere.example.test"))
        public = f"https://localhost:{TLS.port}"
    PUBLIC = public
    served = GATEWAY = Gateway(BINARY, public)
    served.settings.update({"server-binary": BOOK_HOST, "listen": "127.0.0.1:0"})
    served.book_hosts = {"first-backoff-ms": 100}
    # A go-between that says where a request first came from, and nothing
    # about who the user is.
    served.trusted_proxy = {"addresses": PROXY, "client-address-header": "X-Forwarded-For"}
    served.write_config()
    served.init()
    links = {"anna": served.json("user", "add", "anna", "--display-name", "Anna Berg", "--admin")["link"]}
    for name in USERS[1:]:
        links[name] = served.json("user", "add", name)["link"]
    COMPANY = served.json("company", "add", "--name", "Alfa AB", "--administrator", "anna", "--language", LANGUAGE)
    for name in USERS[1:]:
        served.json("member", "set", COMPANY["id"], name, "reader")
    ready = served.start()
    PORT = int(ready["url"].rsplit(":", 1)[1])
    for one in (TLS, OTHER_TLS):
        if one:
            one.to = PORT
    served.wait_state(COMPANY["id"], "ready", timeout=120)
    for name in USERS:
        token = token_of(links[name])
        SECRETS.add(token)
        chosen = gateway.Browser(PORT, SECRETS).call("POST", "/password-link",
                                                     {"token": token, "password": PASSWORDS[name]})
        assert chosen.status == 204, chosen


def tearDownModule():
    for one in (TLS, OTHER_TLS):
        if one:
            one.close()
    if GATEWAY:
        GATEWAY.close()
    shutil.rmtree(WORK, ignore_errors=True)


class AProgramIsLetIn(unittest.TestCase):
    def test_it_asks_shows_a_code_and_is_told_when_the_user_has_said_yes(self):
        anna = signed_in("anna")
        asked = ask("gcse on kontoret")
        self.assertEqual(asked.status, 201, asked)
        self.assertEqual(set(asked.json), {"device_code", "user_code", "verification_uri", "expires_in", "interval"})
        self.assertRegex(asked.json["device_code"], r"^[0-9a-f]{64}$")
        self.assertRegex(asked.json["user_code"], USER_CODE)
        # Where the user goes is the address that users open, and it does
        # not carry the code: a link that is passed on asks for it.
        self.assertEqual(asked.json["verification_uri"], PUBLIC + "/device")
        self.assertEqual((asked.json["expires_in"], asked.json["interval"]), (600, 5))
        self.assertEqual(asked.headers["cache-control"], "no-store")

        # Nothing yet; and one that asks again at once is told to wait.
        waiting = fetch(asked)
        self.assertEqual((waiting.status, waiting.json), (200, {"status": "pending", "interval": 5}))
        hasty = fetch(asked)
        self.assertEqual((hasty.status, hasty.code, hasty.headers["retry-after"]), (429, "device.slow-down", "5"))

        # The user sees what asks, however they type the code.
        code = asked.json["user_code"]
        for typed in (code, code.replace("-", ""), code.lower()):
            seen = anna.call("GET", f"/device-codes/{typed}")
            self.assertEqual(seen.status, 200, (typed, seen))
            self.assertEqual(set(seen.json), {"user_code", "name", "created_at", "expires_at"})
            self.assertEqual((seen.json["user_code"], seen.json["name"]), (code, "gcse on kontoret"))
        said = settle(anna, asked)
        self.assertEqual((said.status, said.body), (204, b""), said)

        # The program is told, with what lets it in, once.
        got = fetch(asked)
        self.assertEqual(got.status, 200, got)
        self.assertEqual(set(got.json), {"status", "token", "user", "display_name", "expires_at"})
        self.assertEqual((got.json["status"], got.json["user"], got.json["display_name"]),
                         ("approved", "anna", "Anna Berg"))
        self.assertRegex(got.json["token"], r"^gcsd_[0-9a-f]{64}$")
        self.assertEqual(got.headers["cache-control"], "no-store")
        self.assertEqual(request_line(got)["user"], "anna")
        again = fetch(asked)
        self.assertEqual((again.status, again.code), (404, "device.unknown"), again)
        gone = anna.call("GET", f"/device-codes/{code}")
        self.assertEqual((gone.status, gone.code), (404, "device.unknown"), gone)
        twice = settle(anna, asked)
        self.assertEqual((twice.status, twice.code), (404, "device.unknown"), twice)

        # It is Anna, as far as a program is.
        token = got.json["token"]
        who = call("GET", "/session", token=token)
        self.assertEqual(who.status, 200, who)
        self.assertEqual(set(who.json), {"user", "display_name", "login", "permissions", "organisation"})
        self.assertEqual((who.json["user"], who.json["login"]), ("anna", "device"))
        listed = call("GET", "/companies", token=token)
        self.assertEqual([one["name"] for one in listed.json["items"]], ["Alfa AB"])
        self.assertEqual(call("GET", f"/companies/{COMPANY['id']}/accounts", token=token).status, 200)
        # A change needs nothing that a browser's needs.
        named = call("PATCH", "/users/dan", {"display_name": "Dan Ek"}, token=token)
        self.assertEqual(named.status, 200, named)
        self.assertEqual(request_line(named)["user"], "anna")

        # The user sees it among their sessions, by the name that it gave,
        own = [session for session in anna.call("GET", "/account/sessions").json["items"]
               if session["via"] == "device" and session.get("user_agent") == "gcse on kontoret"]
        self.assertEqual(len(own), 1)
        self.assertIs(own[0]["current"], False)
        # and the log says who let what in, and that it came in.
        yes = [row for row in log_rows("device.approved") if "gcse on kontoret" in row[5]]
        self.assertEqual([(row[1], row[2], row[4]) for row in yes], [("anna", "browser", "anna")])
        self.assertEqual(json.loads(yes[0][5]), {"name": "gcse on kontoret"})
        self.assertIn(("login.succeeded", "anna", "device"), [row[:3] for row in log_rows()])
        self.assertIn(("user.changed", "anna", "device"), [row[:3] for row in log_rows()])

    def test_the_user_is_shown_where_the_program_asked_from(self):
        anna = signed_in("anna")
        asked = ask("gcse on servern", source=PROXY, forwarded="203.0.113.9")
        self.assertEqual(asked.status, 201, asked)
        seen = anna.call("GET", f"/device-codes/{asked.json['user_code']}")
        self.assertEqual((seen.status, seen.json.get("address")), (200, "203.0.113.9"), seen)
        self.assertEqual(settle(anna, asked).status, 204)
        yes = [row for row in log_rows("device.approved") if "gcse on servern" in row[5]]
        self.assertEqual(json.loads(yes[0][5]), {"name": "gcse on servern", "address": "203.0.113.9"})
        # What anybody else says about where they call from is not read.
        plain = ask("gcse of somebody", forwarded="203.0.113.10")
        self.assertEqual(plain.status, 201, plain)
        self.assertNotIn("address", anna.call("GET", f"/device-codes/{plain.json['user_code']}").json)

    def test_a_no_is_a_no(self):
        bob = signed_in("bob")
        before = len(bob.call("GET", "/account/sessions").json["items"])
        asked = ask("gcse that bob did not start")
        self.assertEqual(asked.status, 201, asked)
        said = settle(bob, asked, approved=False)
        self.assertEqual(said.status, 204, said)
        refused = fetch(asked)
        self.assertEqual((refused.status, refused.code), (403, "device.denied"), refused)
        self.assertNotIn("token", refused.json)
        again = fetch(asked)
        self.assertEqual((again.status, again.code), (404, "device.unknown"), again)
        # A yes after the no is too late.
        late = settle(bob, asked)
        self.assertEqual((late.status, late.code), (404, "device.unknown"), late)
        self.assertEqual(len(bob.call("GET", "/account/sessions").json["items"]), before)
        self.assertEqual([row[1] for row in log_rows("device.denied")][-1], "bob")

    def test_it_signs_out_and_is_out(self):
        bob = signed_in("bob")
        token = let_in(bob)
        connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=30)
        connection.request("GET", f"/api/v1/companies/{COMPANY['id']}/events",
                           headers={"Authorization": "Bearer " + token, "Accept": "text/event-stream"})
        stream = EventStream(connection, connection.getresponse())
        self.assertEqual(stream.status, 200)
        ended = call("DELETE", "/session", token=token)
        self.assertEqual((ended.status, ended.body), (204, b""), ended)
        self.assertNotIn("set-cookie", ended.headers)
        gone = call("GET", "/session", token=token)
        self.assertEqual((gone.status, gone.code), (401, "auth.required"), gone)
        # What it listened to, it listens to no more.
        began = time.monotonic()
        while stream.next() is not None:
            self.assertLess(time.monotonic() - began, 20)
        stream.close()
        # Bob is where he was.
        self.assertEqual(bob.call("GET", "/session").status, 200)
        self.assertIn(("logout", "bob", "device"), [row[:3] for row in log_rows()])

    def test_the_user_ends_it_under_their_account(self):
        bob = signed_in("bob")
        token = let_in(bob, "gcse som ska bort")
        own = [session for session in bob.call("GET", "/account/sessions").json["items"]
               if session.get("user_agent") == "gcse som ska bort"]
        self.assertEqual(len(own), 1)
        self.assertEqual(bob.call("DELETE", f"/account/sessions/{own[0]['id']}").status, 204)
        gone = call("GET", "/companies", token=token)
        self.assertEqual((gone.status, gone.code), (401, "auth.required"), gone)
        self.assertEqual(bob.call("GET", "/session").status, 200)


class NothingElseOpens(unittest.TestCase):
    def test_a_code_is_not_guessed_at(self):
        dan = signed_in("dan")
        asked = ask()
        code = asked.json["user_code"]
        wrong = ("BBBB-BBBB" if code != "BBBB-BBBB" else "CCCC-CCCC")
        # Ten wrong ones, by whatever way, and Dan waits, also with the
        # right one.
        for number in range(10):
            if number % 2:
                answer = dan.call("GET", f"/device-codes/{wrong}")
            else:
                answer = dan.call("POST", f"/device-codes/{wrong}/approval", {"approved": True})
            self.assertEqual((answer.status, answer.code), (404, "device.unknown"), (number, answer))
        for path in (f"/device-codes/{wrong}", f"/device-codes/{code}"):
            shut = dan.call("GET", path)
            self.assertEqual((shut.status, shut.code), (429, "auth.throttled"), shut)
            self.assertGreater(int(shut.headers["retry-after"]), 0)
        shut = settle(dan, asked)
        self.assertEqual((shut.status, shut.code), (429, "auth.throttled"), shut)
        # Nobody else waits for that, and the program waits still.
        bob = signed_in("bob")
        self.assertEqual(bob.call("GET", f"/device-codes/{code}").status, 200)
        self.assertEqual(fetch(asked).json, {"status": "pending", "interval": 5})

    def test_what_is_no_code_is_nothing(self):
        bob = signed_in("anna")
        for typed in ("x", "ABCD-EFGH", "BCDF-GHJK-L"):
            answer = bob.call("GET", f"/device-codes/{typed}")
            self.assertEqual((answer.status, answer.code), (404, "device.unknown"), (typed, answer))
        for path in ("/device-codes/" + "B" * 33, "/device-codes/BCDF-GHJK/approval/more",
                     "/device-codes/BCDF/GHJK"):
            self.assertEqual(bob.call("GET", path).status, 404, path)
        self.assertEqual(bob.call("POST", "/device-codes/BCDF-GHJK", {"approved": True}).status, 405)
        self.assertEqual(bob.call("GET", "/device-codes/BCDF-GHJK/approval").status, 405)
        self.assertEqual(bob.call("DELETE", "/device-codes/BCDF-GHJK").status, 405)
        asked = ask()
        for body in ({}, {"approved": "yes"}, {"approved": 1}, {"approved": True, "more": 1}, [True]):
            refused = bob.call("POST", f"/device-codes/{asked.json['user_code']}/approval", body)
            self.assertEqual((refused.status, refused.code), (400, "request.invalid"), (body, refused))
        untyped = bob.call("POST", f"/device-codes/{asked.json['user_code']}/approval", raw=b'{"approved": true}',
                           headers={"Content-Type": "text/plain"})
        self.assertEqual(untyped.status, 415, untyped)
        # None of that was an answer.
        self.assertEqual(fetch(asked).json["status"], "pending")

        # And of what a program sends.
        self.assertEqual(call("GET", "/device-codes").status, 405)
        self.assertEqual(call("GET", "/device-codes/token").status, 405)
        for body in ({}, {"name": ""}, {"name": "a" * 65}, {"name": 7}, {"name": "gcse", "user": "anna"}, []):
            self.assertEqual(call("POST", "/device-codes", body).status, 400, body)
        for name in ("gcse p\u00e5 kontoret", "gcse\u202eexe", "gcse\u007f"):
            unreadable = call("POST", "/device-codes", {"name": name})
            self.assertEqual((unreadable.status, unreadable.code), (400, "device.name-invalid"), (name, unreadable))
        self.assertEqual(call("POST", "/device-codes", b'{"name": "gcse"}',
                              headers={"Content-Type": "text/plain"}).status, 415)
        for device_code in ("x", "a" * 64, "gcsd_" + "a" * 59):
            unknown = call("POST", "/device-codes/token", {"device_code": device_code})
            self.assertEqual((unknown.status, unknown.code), (404, "device.unknown"), (device_code, unknown))
        for body in ({}, {"device_code": ""}, {"device_code": "a" * 65}, {"user_code": asked.json["user_code"]}):
            self.assertEqual(call("POST", "/device-codes/token", body).status, 400, body)
        # The short code is the user's to type, and gets the program nothing.
        short = call("POST", "/device-codes/token", {"device_code": asked.json["user_code"]})
        self.assertEqual((short.status, short.code), (404, "device.unknown"), short)

    def test_only_one_who_is_signed_in_at_a_browser_lets_a_program_in(self):
        anna = signed_in("anna")
        key = GATEWAY.json("key", "add", "anna")["token"]
        SECRETS.add(key)
        program = let_in(anna)
        asked = ask()
        read, approval = f"/device-codes/{asked.json['user_code']}", f"/device-codes/{asked.json['user_code']}/approval"
        # Nobody at all, a key, and a program that was let in itself.
        for method, path, body in (("GET", read, None), ("POST", approval, {"approved": True})):
            nobody = call(method, path, body)
            self.assertEqual((nobody.status, nobody.code), (401, "auth.required"), nobody)
            for token in (key, program):
                refused = call(method, path, body, token=token)
                self.assertEqual((refused.status, refused.code), (403, "auth.forbidden"), (path, refused))
        # A page of another site, with the cookie that the browser sends
        # along; and the server's own without the session's value.
        elsewhere = settle(anna, asked, origin="https://evil.example.test")
        self.assertEqual((elsewhere.status, elsewhere.code), (403, "request.origin"), elsewhere)
        without = settle(anna, asked, csrf=False)
        self.assertEqual((without.status, without.code), (403, "session.csrf"), without)
        unsaid = settle(anna, asked, origin=False)
        self.assertEqual((unsaid.status, unsaid.code), (403, "request.origin"), unsaid)
        # One whose session has ended.
        left = signed_in("bob")
        self.assertEqual(left.call("DELETE", "/session").status, 204)
        ended = settle(left, asked)
        self.assertEqual((ended.status, ended.code), (401, "session.ended"), ended)
        # After all of which the program waits still, and nothing is logged.
        self.assertEqual(fetch(asked).json["status"], "pending")
        self.assertEqual(anna.call("GET", read).status, 200)

    def test_a_programs_token_is_no_cookie_and_a_cookie_is_no_token(self):
        bob = signed_in("bob")
        token = let_in(bob)
        name, value = bob.cookie.split("=", 1)
        for cookie in (f"{name}={token}", f"{name}={token[len('gcsd_'):]}"):
            answer = call("GET", "/session", cookie=cookie)
            self.assertEqual((answer.status, answer.code), (401, "session.ended"), (cookie, answer))
        for bearer in (value, "gcsd_" + value, token[len("gcsd_"):], "gcse_" + token[len("gcsd_"):],
                       token.upper(), token + "0", token[:-1]):
            answer = call("GET", "/session", token=bearer)
            self.assertEqual((answer.status, answer.code), (401, "auth.required"), answer)
        both = call("GET", "/session", token=token, cookie=bob.cookie)
        self.assertEqual((both.status, both.code), (400, "request.invalid"), both)
        self.assertEqual(call("GET", "/session", token=token).status, 200)
        # Signing out at the browser leaves the program in.
        self.assertEqual(bob.call("DELETE", "/session").status, 204)
        self.assertEqual(call("GET", "/session", token=token).json["user"], "bob")

    def test_what_is_for_a_person_at_a_browser_is_not_for_a_program(self):
        anna = signed_in("anna")
        token = let_in(anna)
        asked = ask()
        for method, path, body in (
                ("PUT", "/account/password",
                 {"current_password": PASSWORDS["anna"], "new_password": PASSWORDS["anna"] + "!"}),
                ("GET", "/account/sessions", None),
                ("POST", "/account/api-keys", {"name": "En nyckel till"}),
                ("GET", "/account/two-factor", None),
                ("POST", "/account/two-factor/setup", {"password": PASSWORDS["anna"]}),
                ("PUT", "/sign-in-settings", {"two_factor_required": True}),
                ("POST", "/users/bob/password-link", None),
                ("POST", f"/companies/{COMPANY['id']}/removal", {"name": "Alfa AB"}),
                ("POST", f"/device-codes/{asked.json['user_code']}/approval", {"approved": True})):
            refused = call(method, path, body, token=token)
            self.assertEqual(refused.status, 403, (path, refused))
            self.assertEqual(refused.code, "auth.forbidden", (path, refused))
        # Like a key that is for everything, it does the rest of what its
        # user does, but takes no company away.
        permissions = call("GET", "/session", token=token).json["permissions"]
        self.assertEqual(sorted(permissions + ["companies.remove"]),
                         sorted(anna.call("GET", "/session").json["permissions"]))
        self.assertEqual(call("GET", "/users", token=token).status, 200)
        self.assertEqual(call("GET", "/account/api-keys", token=token).status, 200)
        self.assertEqual(signed_in("anna").call("GET", "/session").status, 200)
        self.assertEqual(call("GET", f"/companies/{COMPANY['id']}", token=token).status, 200)

    def test_a_yes_and_a_session_are_of_the_password_that_was(self):
        gun = signed_in("gun")
        asked = ask()
        self.assertEqual(settle(gun, asked).status, 204)
        # Another password before the program has asked: what the yes was
        # worth is gone.
        new = PASSWORDS["gun"] + " och mer"
        SECRETS.add(new)
        changed = gun.call("PUT", "/account/password", {"current_password": PASSWORDS["gun"], "new_password": new})
        self.assertEqual(changed.status, 200, changed)
        refused = fetch(asked)
        self.assertEqual((refused.status, refused.code), (403, "device.denied"), refused)
        # And a program that is in, is out when the password is changed.
        gun = signed_in("gun", new)
        token = let_in(gun)
        self.assertEqual(call("GET", "/session", token=token).status, 200)
        newer = new + " igen"
        SECRETS.add(newer)
        changed = gun.call("PUT", "/account/password", {"current_password": new, "new_password": newer})
        self.assertEqual(changed.status, 200, changed)
        gone = call("GET", "/session", token=token)
        self.assertEqual((gone.status, gone.code), (401, "auth.required"), gone)
        PASSWORDS["gun"] = newer

    def test_a_user_who_is_shut_out_has_no_program_in(self):
        dan = signed_in("dan")
        token = let_in(signed_in("bob"))
        asked = ask()
        try:
            GATEWAY.json("user", "set", "dan", "--disabled", "yes")
            GATEWAY.json("user", "set", "bob", "--disabled", "yes")
            late = settle(dan, asked)
            self.assertEqual((late.status, late.code), (401, "session.ended"), late)
            out = call("GET", "/session", token=token)
            self.assertEqual((out.status, out.code), (401, "auth.required"), out)
        finally:
            GATEWAY.json("user", "set", "dan", "--disabled", "no")
            GATEWAY.json("user", "set", "bob", "--disabled", "no")
        self.assertEqual(fetch(asked).json["status"], "pending")

    def test_only_so_many_wait_from_one_address(self):
        for number in range(5):
            self.assertEqual(ask(source=PROXY, forwarded="203.0.113.50").status, 201, number)
        more = ask(source=PROXY, forwarded="203.0.113.50")
        self.assertEqual((more.status, more.code, more.headers["retry-after"]), (429, "device.too-many", "60"), more)
        self.assertNotIn("device_code", more.json)
        self.assertEqual(ask(source=PROXY, forwarded="203.0.113.51").status, 201)


class TheCommandLine(unittest.TestCase):
    """gcse is such a program."""

    @classmethod
    def setUpClass(cls):
        cls.home = tempfile.mkdtemp(prefix="home-", dir=WORK)
        cls.kept = os.path.join(cls.home, "gnucash-se", "gcse-sessions.json")
        cls.address = f"http://127.0.0.1:{PORT}"

    def environment(self, more=None):
        environment = {name: value for name, value in os.environ.items() if not name.startswith("GCSE_")}
        environment.pop("XDG_RUNTIME_DIR", None)
        environment["XDG_CONFIG_HOME"] = self.home
        environment.update(more or {})
        return environment

    def gcse(self, *arguments, environment=None):
        done = subprocess.run([CLI, *arguments], env=self.environment(environment), capture_output=True, text=True,
                              timeout=120)
        SAID.extend((done.stdout, done.stderr))
        return done.returncode, done.stdout, done.stderr

    def login(self, browser, *arguments, approved=True, address=None):
        """"gcse login", with the user answering at the browser; (code,
        what it first said, what it said then, standard error)."""
        process = subprocess.Popen([CLI, "login", address or self.address, "--json", *arguments],
                                   env=self.environment(), stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        try:
            first = process.stdout.readline()
            if first:
                shown = json.loads(first)
                said = browser.call("POST", f"/device-codes/{shown['user_code']}/approval", {"approved": approved})
                self.assertEqual(said.status, 204, said)
            out, error = process.communicate(timeout=60)
        finally:
            if process.poll() is None:
                process.kill()
                process.communicate()
        SAID.extend((first, out, error))
        return process.returncode, json.loads(first) if first else None, out, error

    def stored(self):
        with open(self.kept, encoding="utf-8") as file:
            return json.load(file)

    def test_login_shows_a_code_waits_and_keeps_what_it_gets(self):
        anna = signed_in("anna")
        code, shown, out, error = self.login(anna, "--name", "gcse i testet")
        self.assertEqual(code, 0, error)
        self.assertEqual(set(shown), {"user_code", "verification_uri", "expires_in"})
        self.assertRegex(shown["user_code"], USER_CODE)
        self.assertEqual((shown["verification_uri"], shown["expires_in"]), (PUBLIC + "/device", 600))
        self.assertEqual(json.loads(out), {"status": "approved", "user": "anna", "server": self.address})
        # What it got is in a file that its owner alone reads, in a
        # directory that is theirs alone.
        self.assertEqual(stat.S_IMODE(os.stat(self.kept).st_mode), 0o600)
        self.assertEqual(stat.S_IMODE(os.stat(os.path.dirname(self.kept)).st_mode), 0o700)
        kept = self.stored()
        self.assertEqual(kept["default"], self.address)
        session = kept["servers"][self.address]
        self.assertEqual(session["user"], "anna")
        self.assertRegex(session["token"], r"^gcsd_[0-9a-f]{64}$")
        SECRETS.add(session["token"])
        # From now it needs to be told nothing: neither which server nor who.
        code, out, error = self.gcse("--json", "company", "show")
        self.assertEqual(code, 0, error)
        self.assertIn("Alfa AB", out)
        code, out, error = self.gcse("--json", "--server", self.address, "company", "show")
        self.assertEqual(code, 0, error)
        # The user sees it under their account, by its name.
        own = [one for one in anna.call("GET", "/account/sessions").json["items"]
               if one.get("user_agent") == "gcse i testet"]
        self.assertEqual([one["via"] for one in own], ["device"])
        # A key in the environment says who it is before the file does.
        code, out, error = self.gcse("--json", "company", "show", environment={"GCSE_TOKEN": "gcse_" + "0" * 64})
        self.assertEqual(code, 4, (out, error))
        self.assertNotIn("gcse login", error)

        # Out: the server is told, and nothing is kept.
        code, out, error = self.gcse("--json", "logout")
        self.assertEqual(code, 0, error)
        self.assertEqual(json.loads(out), {"status": "signed-out", "server": self.address})
        kept = self.stored()
        self.assertNotIn(self.address, kept.get("servers", {}))
        self.assertNotEqual(kept.get("default"), self.address)
        gone = call("GET", "/session", token=session["token"])
        self.assertEqual((gone.status, gone.code), (401, "auth.required"), gone)
        code, out, error = self.gcse("--json", "company", "show")
        self.assertEqual(code, 2, (out, error))
        code, out, error = self.gcse("logout", self.address)
        self.assertEqual(code, 1, (out, error))
        self.assertIn("Not signed in", error)

    def test_a_no_at_the_browser_signs_nobody_in(self):
        bob = signed_in("bob")
        code, shown, out, error = self.login(bob, approved=False)
        self.assertEqual(code, 4, (out, error))
        self.assertEqual(out, "")
        self.assertIn("not signed in", error)
        self.assertFalse(os.path.exists(self.kept) and self.address in self.stored().get("servers", {}))

    def test_a_session_that_has_ended_says_so(self):
        bob = signed_in("bob")
        code, shown, out, error = self.login(bob, "--name", "gcse som loggas ut")
        self.assertEqual(code, 0, error)
        SECRETS.add(self.stored()["servers"][self.address]["token"])
        own = [one for one in bob.call("GET", "/account/sessions").json["items"]
               if one.get("user_agent") == "gcse som loggas ut"]
        self.assertEqual(bob.call("DELETE", f"/account/sessions/{own[0]['id']}").status, 204)
        code, out, error = self.gcse("--json", "company", "show")
        self.assertEqual(code, 4, (out, error))
        self.assertIn(f"gcse login {self.address}", error)
        # Signing out of what the server has ended already forgets it here.
        code, out, error = self.gcse("--json", "logout")
        self.assertEqual(code, 0, (out, error))
        self.assertNotIn(self.address, self.stored().get("servers", {}))

    def test_a_file_that_others_can_read_or_put_there_is_not_used(self):
        bob = signed_in("bob")
        code, shown, out, error = self.login(bob)
        self.assertEqual(code, 0, error)
        SECRETS.add(self.stored()["servers"][self.address]["token"])
        self.assertEqual(self.gcse("--json", "company", "show")[0], 0)
        try:
            for mode in (0o640, 0o604, 0o660):
                os.chmod(self.kept, mode)
                code, out, error = self.gcse("--json", "company", "show")
                self.assertEqual(code, 2, (oct(mode), out, error))
                self.assertIn("gcse-sessions.json", error)
            os.chmod(self.kept, 0o600)
            # A link to a file is not the file.
            aside = self.kept + ".aside"
            os.rename(self.kept, aside)
            os.symlink(aside, self.kept)
            code, out, error = self.gcse("--json", "company", "show")
            self.assertEqual(code, 2, (out, error))
            os.remove(self.kept)
            os.rename(aside, self.kept)
        finally:
            os.chmod(self.kept, 0o600)
        self.assertEqual(self.gcse("--json", "company", "show")[0], 0)
        self.assertEqual(self.gcse("logout")[0], 0)

    def test_the_server_is_named_and_over_the_network_only_with_https(self):
        for arguments in (("login",), ("login", self.address, "more"),
                          ("--server", self.address, "login", self.address),
                          ("--server", self.address, "logout"),
                          ("login", "http://192.0.2.1:8743"), ("login", "http://example.test"),
                          ("login", "ftp://127.0.0.1"), ("login", "https://anna@example.test"),
                          ("login", "https://example.test/path"), ("login", "https://example.test:0x50"),
                          ("--server", "http://192.0.2.1:8743", "company", "show")):
            code, out, error = self.gcse(*arguments)
            self.assertEqual((code, out), (2, ""), (arguments, error))
        # What the program calls itself is plain, whatever it is told.
        anna = signed_in("anna")
        code, shown, out, error = self.login(anna, "--name", "gcse p\u00e5 \u202ekontoret\x1b[2J")
        self.assertEqual(code, 0, error)
        SECRETS.add(self.stored()["servers"][self.address]["token"])
        names = [one.get("user_agent") for one in anna.call("GET", "/account/sessions").json["items"]]
        self.assertIn("gcse p?? ???kontoret?[2J", names)
        self.assertEqual(self.gcse("logout")[0], 0)

    def with_tls(self):
        if TLS is None:
            self.skipTest("openssl is not there to make certificates with")
        code, out, error = self.gcse("login", "https://localhost:1")
        if "without TLS" in error:
            self.skipTest("this gcse was built without TLS")
        return f"https://localhost:{TLS.port}"

    def test_over_tls_the_certificate_is_one_for_the_server(self):
        address = self.with_tls()
        anna = signed_in("anna")
        # An authority that nobody has heard of: nothing is said to it.
        before = TLS.handshakes
        code, out, error = self.gcse("login", address)
        self.assertEqual((code, out), (3, ""), error)
        # A certificate for another name, by an authority that is believed.
        elsewhere = f"https://localhost:{OTHER_TLS.port}"
        code, out, error = self.gcse("login", elsewhere, "--ca-file", OTHER_TLS.cert)
        self.assertEqual((code, out), (3, ""), error)
        code, out, error = self.gcse("login", address, "--ca-file", OTHER_TLS.cert)
        self.assertEqual((code, out), (3, ""), error)
        code, out, error = self.gcse("login", address, "--ca-file", os.path.join(WORK, "none.pem"))
        self.assertEqual((code, out), (3, ""), error)
        self.assertEqual((TLS.handshakes, OTHER_TLS.handshakes), (before, 0))

        # With the authority named, all the way.
        code, shown, out, error = self.login(anna, "--ca-file", TLS.cert, address=address)
        self.assertEqual(code, 0, error)
        self.assertEqual(shown["verification_uri"], address + "/device")
        self.assertEqual(json.loads(out), {"status": "approved", "user": "anna", "server": address})
        kept = self.stored()
        self.assertEqual((kept["default"], kept["servers"][address]["ca_file"]), (address, TLS.cert))
        SECRETS.add(kept["servers"][address]["token"])
        self.assertGreater(TLS.handshakes, before)
        # The authority is remembered with the session.
        code, out, error = self.gcse("--json", "company", "show")
        self.assertEqual(code, 0, error)
        self.assertIn("Alfa AB", out)
        code, out, error = self.gcse("--json", "--server", address, "server", "info")
        self.assertEqual(code, 0, error)
        # An environment that names another is believed before the file.
        code, out, error = self.gcse("--json", "company", "show", environment={"GCSE_CA_FILE": OTHER_TLS.cert})
        self.assertEqual(code, 3, (out, error))
        code, out, error = self.gcse("--json", "logout")
        self.assertEqual(code, 0, error)
        self.assertEqual(json.loads(out), {"status": "signed-out", "server": address})
        self.assertNotIn(address, self.stored().get("servers", {}))


class NothingSecretIsWritten(unittest.TestCase):
    def test_zz_no_code_token_or_password_is_in_any_log_or_in_what_gcse_says(self):
        with GATEWAY.log_lock:
            written = json.dumps(GATEWAY.log)
        rows = json.dumps(log_rows())
        stored = GATEWAY.stored()
        said = "\n".join(SAID)
        self.assertGreater(len(SECRETS), 20)
        for secret in SECRETS:
            self.assertNotIn(secret, written)
            self.assertNotIn(secret, rows)
            self.assertNotIn(secret.encode(), stored)
            self.assertNotIn(secret, said)
            # Nor without what a program's token begins with.
            if secret.startswith("gcsd_"):
                self.assertNotIn(secret[5:], written)
                self.assertNotIn(secret[5:].encode(), stored)


def main():
    global BINARY, BOOK_HOST, CLI
    if len(sys.argv) < 4:
        print(__doc__, file=sys.stderr)
        return 2
    BINARY, BOOK_HOST, CLI = (os.path.abspath(argument) for argument in sys.argv[1:4])
    del sys.argv[1:4]
    result = unittest.main(exit=False, verbosity=2).result
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
