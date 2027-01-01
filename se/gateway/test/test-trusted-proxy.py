#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""The gateway behind a reverse proxy that is believed: a proxy that signs
users in and names them in a header, and that says which address a request
first came from. And what is not believed: the same headers from anybody
else.

    test-trusted-proxy.py PATH/TO/gcse-gateway PATH/TO/gcse-server

The gateway listens on 127.0.0.1. The proxy of the test calls from
127.0.0.2, which the settings name; everybody else calls from 127.0.0.1.
Only Python's standard library.
"""

import http.client
import json
import os
import sqlite3
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "server", "test"))
import gateway  # noqa: E402
from gateway import Gateway, token_of  # noqa: E402
from bookhost import LANGUAGE, Answer, EventStream  # noqa: E402

BINARY = ""
BOOK_HOST = ""

PROXY = "127.0.0.2"       # Where the proxy calls from.
INNER_PROXY = "127.0.0.3"  # Another go-between of ours, in front of it.
SECRET = "proxyns-egen-hemlighet-som-ingen-annan-har"
PASSWORD = "korrekt häst batteri häftklammer"
SIGN_OUT = "https://auth.example.test/logout?rd=https://bok.example.test/"

# Every secret that a test has used: none of them may be in the log.
SECRETS = {SECRET, PASSWORD}

GATEWAY = None
PORT = 0
COMPANY = None
MAKER = None       # A gateway whose proxy makes users.
MAKER_PORT = 0


class Caller:
    """Somebody who calls the gateway from an address of this machine: the
    proxy, with what a proxy adds, or anybody else."""

    def __init__(self, source=PROXY, user=None, secret=SECRET, port=None, forwarded=None, **said):
        self.source = source
        self.port = port or PORT
        self.user = user
        self.secret = secret
        self.forwarded = forwarded
        self.said = said
        self.cookie = None
        self.csrf = None

    def headers(self, method, cookie, csrf, more):
        sent = {"Origin": f"http://127.0.0.1:{self.port}"}
        if self.secret is not None:
            sent["X-Proxy-Secret"] = self.secret
        if self.user is not None:
            sent["Remote-User"] = self.user
        if self.forwarded is not None:
            sent["X-Forwarded-For"] = self.forwarded
        for name, value in self.said.items():
            sent[name.replace("_", "-")] = value
        if cookie is True:
            cookie = self.cookie
        if cookie:
            sent["Cookie"] = cookie
        if csrf and self.csrf and method not in ("GET", "HEAD"):
            sent["X-GCSE-CSRF"] = self.csrf
        sent.update(more or {})
        return {name: value for name, value in sent.items() if value is not None}

    def call(self, method, path, body=None, headers=None, cookie=True, csrf=True):
        sent = self.headers(method, cookie, csrf, headers)
        data = None
        if body is not None:
            data = json.dumps(body).encode()
            sent["Content-Type"] = "application/json"
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=120,
                                                source_address=(self.source, 0))
        try:
            connection.request(method, "/api/v1" + path, body=data, headers=sent)
            response = connection.getresponse()
            return Answer(response.status, response.getheaders(), response.read())
        finally:
            connection.close()

    def begin(self):
        """Ask who one is, as the web client does first of all."""
        answer = self.call("GET", "/session", cookie=False)
        if answer.status == 200:
            self.cookie = answer.headers["set-cookie"].split(";")[0]
            self.csrf = answer.json["csrf_token"]
            SECRETS.update((self.cookie.split("=", 1)[1], self.csrf))
        return answer

    def events(self, company):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=30,
                                                source_address=(self.source, 0))
        sent = self.headers("GET", True, False, {"Accept": "text/event-stream"})
        connection.request("GET", f"/api/v1/companies/{company['id']}/events", headers=sent)
        return EventStream(connection, connection.getresponse())


def proxy(user=None, **how):
    return Caller(PROXY, user, **how)


def stranger(user=None, **how):
    """Somebody on this machine who is not the proxy, and says what the
    proxy would."""
    return Caller("127.0.0.1", user, **how)


def log_rows(served, action=None):
    """(action, actor, login, ip, target, detail) of the gateway's log."""
    database = sqlite3.connect(f"file:{served.data}/control.sqlite?mode=ro", uri=True)
    try:
        rows = database.execute("SELECT action, actor, login, ip, target, detail FROM audit_log ORDER BY id").fetchall()
    finally:
        database.close()
    return [row for row in rows if action is None or row[0] == action]


def request_line(served, answer):
    """The line that the gateway wrote about the request that this is the
    answer to."""
    wanted = answer.headers["x-request-id"]
    return served.wait_for(lambda entry: entry.get("event") == "request" and entry.get("request_id") == wanted,
                           after=0)[1]


def a_gateway(proxy_settings, secret=None):
    served = Gateway(BINARY)
    served.settings.update({"server-binary": BOOK_HOST, "listen": "127.0.0.1:0"})
    served.book_hosts = {"first-backoff-ms": 100}
    served.trusted_proxy = dict(proxy_settings)
    if secret:
        path = os.path.join(served.directory, "proxy.secret")
        with open(os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "w") as file:
            file.write(secret + "\n")
        served.trusted_proxy.update({"secret-header": "X-Proxy-Secret", "secret-file": path})
    served.write_config()
    served.init()
    return served


def setUpModule():
    global GATEWAY, PORT, COMPANY, MAKER, MAKER_PORT
    served = GATEWAY = a_gateway({
        "addresses": f"{PROXY}, {INNER_PROXY}",
        "user-header": "Remote-User",
        "name-header": "Remote-Name",
        "email-header": "Remote-Email",
        "client-address-header": "X-Forwarded-For",
        "sign-out-url": SIGN_OUT,
    }, SECRET)
    link = served.json("user", "add", "anna", "--display-name", "Anna Berg", "--admin")["link"]
    for name in ("bob", "dan", "eve", "gun"):
        served.json("user", "add", name)
    COMPANY = served.json("company", "add", "--name", "Alfa AB", "--administrator", "anna", "--language", LANGUAGE)
    for name in ("bob", "gun"):
        served.json("member", "set", COMPANY["id"], name, "reader")
    served.json("user", "set", "eve", "--disabled", "yes")
    ready = served.start()
    PORT = int(ready["url"].rsplit(":", 1)[1])
    served.wait_state(COMPANY["id"], "ready", timeout=120)
    # Anna has a password too: the proxy is one way in, not the only one.
    token = token_of(link)
    SECRETS.add(token)
    chosen = gateway.Browser(PORT, SECRETS).call("POST", "/password-link", {"token": token, "password": PASSWORD})
    assert chosen.status == 204, chosen

    MAKER = a_gateway({"addresses": PROXY, "user-header": "X-Authentik-Username", "name-header": "X-Authentik-Name",
                       "email-header": "X-Authentik-Email", "create-users": "yes"}, SECRET)
    MAKER.json("user", "add", "anna", "--admin")
    MAKER_PORT = int(MAKER.start()["url"].rsplit(":", 1)[1])


def tearDownModule():
    for served in (GATEWAY, MAKER):
        if served:
            served.close()


class TheProxySignsIn(unittest.TestCase):
    def test_the_user_that_the_proxy_names_gets_a_session(self):
        self.assertEqual(proxy().call("GET", "/server").json["sign_in"], ["password", "proxy"])
        # Bob was invited and never chose a password.
        bob = proxy("bob", Remote_Name="Somebody Else", Remote_Email="else@example.test")
        answer = bob.begin()
        self.assertEqual(answer.status, 200, answer)
        self.assertEqual(set(answer.json),
                         {"user", "display_name", "login", "permissions", "csrf_token", "via", "sign_out_url", "organisation"})
        self.assertEqual((answer.json["user"], answer.json["login"], answer.json["via"]), ("bob", "browser", "proxy"))
        self.assertEqual(answer.json["sign_out_url"], SIGN_OUT)
        # What the proxy says of one who is here already changes nothing.
        self.assertEqual(answer.json["display_name"], "bob")
        cookie = answer.headers["set-cookie"]
        self.assertIn("HttpOnly", cookie)
        self.assertIn("SameSite=Strict", cookie)
        # From here on it is a session as any other, for as long as the
        # proxy goes on saying who it is.
        again = bob.call("GET", "/session")
        self.assertEqual(again.status, 200, again)
        self.assertNotIn("set-cookie", again.headers)
        self.assertEqual(again.json["csrf_token"], bob.csrf)
        listed = bob.call("GET", "/companies")
        self.assertEqual([one["name"] for one in listed.json["items"]], ["Alfa AB"])
        own = [session for session in bob.call("GET", "/account/sessions").json["items"] if session["current"]]
        self.assertEqual([session["via"] for session in own], ["proxy"])
        self.assertEqual(GATEWAY.json("user", "list")["items"][1]["state"], "active")
        self.assertIn(("login.succeeded", "bob", "proxy"), [row[:3] for row in log_rows(GATEWAY)])
        self.assertEqual(request_line(GATEWAY, answer)["user"], "bob")

    def test_the_name_is_read_as_people_write_it(self):
        for said in ("Gun", " gun ", "GUN"):
            answer = proxy(said).begin()
            self.assertEqual((answer.status, answer.json.get("user")), (200, "gun"), said)

    def test_a_change_needs_what_every_session_in_a_browser_needs(self):
        anna = proxy("anna")
        self.assertEqual(anna.begin().status, 200)
        body = {"display_name": "Dan Ek"}
        without = anna.call("PATCH", "/users/dan", body, csrf=False)
        self.assertEqual((without.status, without.code), (403, "session.csrf"), without)
        elsewhere = anna.call("PATCH", "/users/dan", body, headers={"Origin": "https://evil.example.test"})
        self.assertEqual((elsewhere.status, elsewhere.code), (403, "request.origin"), elsewhere)
        self.assertEqual(anna.call("PATCH", "/users/dan", body).status, 200)

    def test_signing_out_ends_the_session_here(self):
        gun = proxy("gun")
        self.assertEqual(gun.begin().status, 200)
        ended = gun.call("DELETE", "/session")
        self.assertEqual(ended.status, 204, ended)
        self.assertIn("Max-Age=0", ended.headers["set-cookie"])
        gone = gun.call("GET", "/companies")
        self.assertEqual((gone.status, gone.code), (401, "session.ended"), gone)


class NobodyElseIsBelieved(unittest.TestCase):
    def nobody(self, caller, path="/session"):
        answer = caller.call("GET", path, cookie=False)
        self.assertEqual((answer.status, answer.code), (401, "auth.required"), answer)
        self.assertNotIn("set-cookie", answer.headers)

    def test_the_header_from_another_address_is_not_read(self):
        before = len(log_rows(GATEWAY, "login.succeeded"))
        # With everything that the proxy sends, the secret too.
        self.nobody(stranger("anna"))
        self.nobody(stranger("anna"), "/companies")
        self.nobody(Caller("127.0.0.4", "anna"))
        # Saying where one comes from does not make it so.
        self.nobody(stranger("anna", forwarded=PROXY))
        self.nobody(stranger("anna", X_Real_IP=PROXY, Forwarded=f"for={PROXY}"))
        self.assertEqual(len(log_rows(GATEWAY, "login.succeeded")), before)

    def test_the_proxys_address_without_its_secret_is_not_the_proxy(self):
        self.nobody(proxy("anna", secret=None))
        self.nobody(proxy("anna", secret=SECRET[:-1]))
        self.nobody(proxy("anna", secret=SECRET + "x"))
        self.nobody(proxy("anna", secret=""))
        # Sent twice it is not the secret either.
        self.nobody(proxy("anna", secret=f"{SECRET}, {SECRET}"))
        self.assertEqual(proxy("anna").begin().status, 200)

    def test_a_proxy_that_names_nobody_signs_nobody_in(self):
        self.nobody(proxy())
        self.nobody(proxy(""))
        self.nobody(proxy("   "))
        # Other things that the proxy says are not who it is.
        self.nobody(proxy(Remote_Name="anna", Remote_Email="anna@example.test"))
        # A session begins where one asks who one is, and nowhere else.
        self.nobody(proxy("anna"), "/companies")
        answer = proxy("anna").call("POST", "/companies", {"name": "X"}, cookie=False)
        self.assertEqual((answer.status, answer.code), (401, "auth.required"), answer)

    def test_one_who_is_no_user_here_is_not_let_in(self):
        users = len(GATEWAY.json("user", "list")["items"])
        for said in ("carl", "anna berg", "an", "anna, bob", "../anna", "x" * 65):
            answer = proxy(said).begin()
            if said == "x" * 65:
                # Too long to be a name at all: as if nothing were said.
                self.assertEqual((answer.status, answer.code), (401, "auth.required"), answer)
                continue
            self.assertEqual((answer.status, answer.code), (403, "auth.proxy-no-user"), (said, answer))
            self.assertIn("Max-Age=0", answer.headers["set-cookie"])
        # Two headers are two names, and so none.
        connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=30, source_address=(PROXY, 0))
        connection.putrequest("GET", "/api/v1/session")
        connection.putheader("X-Proxy-Secret", SECRET)
        connection.putheader("Remote-User", "anna")
        connection.putheader("Remote-User", "bob")
        connection.endheaders()
        response = connection.getresponse()
        twice = Answer(response.status, response.getheaders(), response.read())
        connection.close()
        self.assertEqual((twice.status, twice.code), (403, "auth.proxy-no-user"), twice)
        self.assertEqual(len(GATEWAY.json("user", "list")["items"]), users)

    def test_one_who_is_shut_out_stays_out(self):
        answer = proxy("eve").begin()
        self.assertEqual((answer.status, answer.code), (403, "auth.proxy-disabled"), answer)
        self.assertNotIn("csrf_token", answer.json)
        # And one who is shut out while signed in is out at once.
        dan = proxy("dan")
        self.assertEqual(dan.begin().status, 200)
        GATEWAY.json("user", "set", "dan", "--disabled", "yes")
        try:
            gone = dan.call("GET", "/session")
            self.assertEqual(gone.status, 403, gone)
            self.assertEqual(gone.code, "auth.proxy-disabled")
        finally:
            GATEWAY.json("user", "set", "dan", "--disabled", "no")


class TheSessionIsTheProxys(unittest.TestCase):
    def test_the_cookie_alone_lets_nobody_in(self):
        bob = proxy("bob")
        self.assertEqual(bob.begin().status, 200)
        # Somebody on this machine who came by the cookie, and says what
        # the proxy would.
        thief = stranger("bob")
        thief.cookie, thief.csrf = bob.cookie, bob.csrf
        answer = thief.call("GET", "/companies")
        self.assertEqual((answer.status, answer.code), (401, "session.ended"), answer)
        self.assertIn("Max-Age=0", answer.headers["set-cookie"])
        # It is over for good: the proxy's own request with it is too.
        after = bob.call("GET", "/companies")
        self.assertEqual((after.status, after.code), (401, "session.ended"), after)
        self.assertIn(("logout", "bob", "proxy"), [row[:3] for row in log_rows(GATEWAY)])

    def test_when_the_proxy_names_nobody_the_session_is_over(self):
        bob = proxy("bob")
        self.assertEqual(bob.begin().status, 200)
        bob.user = None
        answer = bob.call("GET", "/session")
        self.assertEqual((answer.status, answer.code), (401, "session.ended"), answer)
        bob.user = "bob"
        self.assertEqual(bob.call("GET", "/companies").status, 401)

    def test_when_the_proxy_names_another_the_session_is_theirs_anew(self):
        bob = proxy("bob")
        self.assertEqual(bob.begin().status, 200)
        old = bob.cookie
        # The same browser, and now the proxy says Anna: nothing of Bob's
        # session is hers, and nothing is done with it for her.
        bob.user = "anna"
        refused = bob.call("PATCH", "/users/dan", {"display_name": "Changed"})
        self.assertEqual((refused.status, refused.code), (401, "session.ended"), refused)
        self.assertIn("Max-Age=0", refused.headers["set-cookie"])
        self.assertNotEqual(GATEWAY.json("user", "list")["items"][2]["display_name"], "Changed")
        # Asking who one is begins anew, as Anna: with the cookie that is
        # no session any more,
        anew = bob.call("GET", "/session")
        self.assertEqual((anew.status, anew.json.get("user")), (200, "anna"), anew)
        self.assertNotEqual(anew.headers["set-cookie"].split(";")[0], old)
        self.assertNotEqual(anew.json["csrf_token"], bob.csrf)
        SECRETS.update((anew.headers["set-cookie"].split(";")[0].split("=", 1)[1], anew.json["csrf_token"]))
        # and with one that still is Bob's, which is then over.
        bob = proxy("bob")
        self.assertEqual(bob.begin().status, 200)
        old = bob.cookie
        bob.user = "anna"
        anew = bob.call("GET", "/session")
        self.assertEqual((anew.status, anew.json.get("user")), (200, "anna"), anew)
        SECRETS.update((anew.headers["set-cookie"].split(";")[0].split("=", 1)[1], anew.json["csrf_token"]))
        bob.user = "bob"
        bob.cookie = old
        over = bob.call("GET", "/companies")
        self.assertEqual((over.status, over.code), (401, "session.ended"), over)

    def test_what_the_session_listened_to_ends_with_it(self):
        gun = proxy("gun")
        self.assertEqual(gun.begin().status, 200)
        stream = gun.events(COMPANY)
        self.assertEqual(stream.status, 200)
        gun.user = "bob"
        self.assertEqual(gun.call("GET", "/companies").status, 401)
        # The stream is closed: nothing more is read from it.
        while True:
            block = stream.next()
            if block is None:
                break
        stream.connection.close()

    def test_a_stream_is_not_opened_with_the_cookie_alone(self):
        gun = proxy("gun")
        self.assertEqual(gun.begin().status, 200)
        thief = stranger("gun")
        thief.cookie = gun.cookie
        stream = thief.events(COMPANY)
        self.assertEqual(stream.status, 401)
        stream.connection.close()

    def test_a_key_says_who_it_is_whatever_the_proxy_says(self):
        key = GATEWAY.json("key", "add", "anna")["token"]
        SECRETS.add(key)
        answer = proxy("bob").call("GET", "/session", headers={"Authorization": f"Bearer {key}"}, cookie=False)
        self.assertEqual((answer.status, answer.json["user"], answer.json["login"]), (200, "anna", "token"), answer)
        self.assertNotIn("set-cookie", answer.headers)
        # A key that is none is nobody, also through the proxy.
        wrong = proxy("bob").call("GET", "/session", headers={"Authorization": "Bearer gcse_nothing"}, cookie=False)
        self.assertEqual((wrong.status, wrong.code), (401, "auth.required"), wrong)

    def test_a_password_still_lets_in_and_that_session_is_not_the_proxys(self):
        browser = gateway.Browser(PORT, SECRETS)
        answer = browser.sign_in("anna", PASSWORD)
        self.assertEqual((answer.status, answer.json.get("via")), (201, "password"), answer)
        self.assertNotIn("sign_out_url", answer.json)
        # It does not depend on what a proxy says.
        self.assertEqual(browser.call("GET", "/companies").status, 200)


class WhereARequestCameFrom(unittest.TestCase):
    def test_the_proxy_says_it_and_it_is_in_the_logs(self):
        answer = proxy("gun", forwarded="203.0.113.7").begin()
        self.assertEqual(answer.status, 200)
        self.assertEqual(request_line(GATEWAY, answer)["client"], "203.0.113.7")
        self.assertIn(("login.succeeded", "gun", "proxy", "203.0.113.7"), [row[:4] for row in log_rows(GATEWAY)])
        # What the caller sent along itself stands first, and is not it;
        # our own go-betweens are passed by.
        for forwarded, client in (("10.0.0.1, 203.0.113.9", "203.0.113.9"),
                                  (f"127.0.0.1, 198.51.100.4, 203.0.113.9, {INNER_PROXY}", "203.0.113.9"),
                                  ("[2001:db8::7]:4711", "2001:db8::7")):
            line = request_line(GATEWAY, proxy(forwarded=forwarded).call("GET", "/server"))
            self.assertEqual(line.get("client"), client, forwarded)
        # Nothing that can be read: no address, rather than a wrong one.
        for forwarded in ("unknown", f"{INNER_PROXY}", "203.0.113.9, unknown", ""):
            line = request_line(GATEWAY, proxy(forwarded=forwarded).call("GET", "/server"))
            self.assertNotIn("client", line, forwarded)

    def test_nobody_else_is_asked_where_they_come_from(self):
        line = request_line(GATEWAY, stranger(forwarded="203.0.113.7").call("GET", "/server"))
        self.assertNotIn("client", line)
        line = request_line(GATEWAY, proxy(forwarded="203.0.113.7", secret=None).call("GET", "/server"))
        self.assertNotIn("client", line)

    def test_what_an_administrator_does_is_logged_with_the_address(self):
        anna = proxy("anna", forwarded="198.51.100.20")
        self.assertEqual(anna.begin().status, 200)
        self.assertEqual(anna.call("PATCH", "/users/dan", {"display_name": "Dan Dahl"}).status, 200)
        changed = [row for row in log_rows(GATEWAY, "user.changed") if row[4] == "dan"]
        self.assertEqual(changed[-1][3], "198.51.100.20")

    def test_guesses_are_counted_by_the_address_across_names(self):
        guesser = "198.51.100.66"
        other = "198.51.100.67"

        def guess(address, name, password="fel-lösenord-varje-gång"):
            caller = proxy(forwarded=address)
            return caller.call("POST", "/session", {"username": name, "password": password}, cookie=False)

        # Thirty names, one guess at each: no name is near being shut out.
        for number in range(30):
            answer = guess(guesser, f"name{number:02}")
            self.assertEqual((answer.status, answer.code), (401, "auth.credentials-invalid"), (number, answer))
        shut = guess(guesser, "name30")
        self.assertEqual((shut.status, shut.code), (429, "auth.throttled"), shut)
        self.assertGreater(int(shut.headers["retry-after"]), 60)
        # The right password does not get through either: it would say
        # that it is right.
        right = guess(guesser, "anna", PASSWORD)
        self.assertEqual((right.status, right.code), (429, "auth.throttled"), right)
        # Another address is not held up, and nor is one that says nothing
        # of where it comes from.
        let_in = guess(other, "anna", PASSWORD)
        self.assertEqual(let_in.status, 201, let_in)
        SECRETS.update((let_in.headers["set-cookie"].split(";")[0].split("=", 1)[1], let_in.json["csrf_token"]))
        failed = [row for row in log_rows(GATEWAY, "login.failed") if row[3] == guesser]
        self.assertEqual(len(failed), 30)
        # One who is signed in by the proxy does not guess, and is let in
        # from the same address.
        self.assertEqual(proxy("bob", forwarded=guesser).begin().status, 200)


class TheProxyMakesUsers(unittest.TestCase):
    def call(self, user, **said):
        return Caller(PROXY, None, port=MAKER_PORT, X_Authentik_Username=user, **said)

    def test_one_whom_the_proxy_names_is_made_without_roles(self):
        carl = self.call("carl", X_Authentik_Name="Carl Åkesson".encode().decode("latin-1"),
                         X_Authentik_Email="Carl@Example.Test")
        answer = carl.begin()
        self.assertEqual(answer.status, 200, answer)
        self.assertEqual((answer.json["user"], answer.json["display_name"], answer.json["via"]),
                         ("carl", "Carl Åkesson", "proxy"))
        self.assertNotIn("sign_out_url", answer.json)
        self.assertEqual(answer.json["permissions"], [])
        self.assertEqual(carl.call("GET", "/companies").json["items"], [])
        users = {user["username"]: user for user in MAKER.json("user", "list")["items"]}
        self.assertEqual((users["carl"]["state"], users["carl"]["administrator"], users["carl"]["email"]),
                         ("active", False, "Carl@Example.Test"))
        created = [row for row in log_rows(MAKER, "sign-in.user-created")]
        self.assertEqual([(row[1], row[2], row[4]) for row in created], [("carl", "proxy", "carl")])
        # Again, the same user; what the proxy says now changes nothing.
        again = self.call("carl", X_Authentik_Name="Somebody Else").begin()
        self.assertEqual((again.status, again.json["display_name"]), (200, "Carl Åkesson"))
        self.assertEqual(len(MAKER.json("user", "list")["items"]), len(users))

    def test_a_name_that_is_none_makes_nobody(self):
        before = len(MAKER.json("user", "list")["items"])
        for said in ("Carl Åkesson".encode().decode("latin-1"), "ab", "carl/../anna", "carl;drop"):
            answer = self.call(said).begin()
            self.assertEqual((answer.status, answer.code), (403, "auth.proxy-no-user"), (said, answer))
        self.assertEqual(len(MAKER.json("user", "list")["items"]), before)

    def test_only_the_proxy_makes_anybody(self):
        before = len(MAKER.json("user", "list")["items"])
        for somebody in (Caller("127.0.0.1", None, port=MAKER_PORT, X_Authentik_Username="mallory"),
                         Caller(PROXY, None, secret=None, port=MAKER_PORT, X_Authentik_Username="mallory")):
            answer = somebody.begin()
            self.assertEqual((answer.status, answer.code), (401, "auth.required"), answer)
        self.assertEqual(len(MAKER.json("user", "list")["items"]), before)


class NothingSecretIsWritten(unittest.TestCase):
    def test_zz_no_secret_cookie_or_key_is_in_any_log(self):
        for served in (GATEWAY, MAKER):
            with served.log_lock:
                written = json.dumps(served.log)
            rows = json.dumps(log_rows(served))
            for secret in SECRETS:
                self.assertNotIn(secret, written)
                self.assertNotIn(secret, rows)
            self.assertNotIn(SECRET.encode(), served.stored())


if __name__ == "__main__":
    BINARY, BOOK_HOST = sys.argv[1], sys.argv[2]
    del sys.argv[1:3]
    unittest.main(verbosity=2)
