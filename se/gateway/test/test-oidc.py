#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""Signing in through a sign-in service (OpenID Connect) at the gateway:
the services that an administrator enters, the way of a browser there and
back, who the service's word makes a user here, and a refusal for each
thing that can be wrong with what comes back (design 22, section 3).

    test-oidc.py PATH/TO/gcse-gateway PATH/TO/gcse-server

The service is sign-in-service.py, which this test tells what to get
wrong. The test is the browser: it opens the addresses that it is sent to
and keeps the cookies. Only Python's standard library, and the openssl
program for the service's certificate and keys; skipped without it.
"""

import base64
import collections
import hashlib
import hmac
import http.client
import json
import os
import re
import struct
import sys
import tempfile
import time
import unittest
import urllib.parse

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "server", "test"))
import gateway  # noqa: E402
from gateway import Gateway, token_of  # noqa: E402
from mailsink import have_openssl  # noqa: E402
from signinservice import Service  # noqa: E402

BINARY = ""
BOOK_HOST = ""

USERS = ("anna", "bob", "dan", "eve", "fia", "gun", "hans", "ida", "jon", "kim", "lea", "moa")
PASSWORDS = {name: f"{name}-har-ett-eget-långt-lösenord" for name in USERS}
# The address that each user has here; eve has none, and fia and gun have
# the same one.
ADDRESSES = {name: f"{name}@example.test" for name in USERS if name not in ("anna", "eve")}
ADDRESSES.update(fia="shared@example.test", gun="shared@example.test", cia="cia@example.test")

# The services as the gateway knows them: id -> (realm of the service, what
# is asked of it).
SERVICES = {
    "main": ("main", {"trust_email": True}),
    "second": ("second", {"trust_email": True}),
    "strict": ("strict", {}),
    "open": ("open", {"create_users": True}),
    "faulty": ("faulty", {"trust_email": True}),
}
# The secret of the client at each realm: with what has to be written
# another way in a header and in a form.
CLIENT_SECRETS = {realm: f"hemlighet för {realm} & mer: 100% + å/ä=ö" for realm in
                  ("main", "second", "strict", "open", "faulty", "temp", "late", "rotating")}

# Every secret that a test has come by: none of them may be in a log.
SECRETS = set(PASSWORDS.values()) | set(CLIENT_SECRETS.values())

GATEWAY = None
SERVICE = None
DIRECTORY = None
PORT = 0
PUBLIC = ""
SESSION_COOKIE = ""
SIGN_IN_COOKIE = ""
ANNA = None

Page = collections.namedtuple("Page", "status location cookies body")


def opened(path, cookie=None, method="GET", headers=None):
    """An address of the gateway's outside the API, as a browser opens it,
    without going where it sends."""
    connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=120)
    try:
        sent = dict(headers or {})
        if cookie:
            sent["Cookie"] = cookie
        connection.request(method, path, headers=sent)
        response = connection.getresponse()
        body = response.read()
        cookies = {}
        for name, value in response.getheaders():
            if name.lower() == "set-cookie":
                pair, _, attributes = value.partition(";")
                cookie_name, _, cookie_value = pair.partition("=")
                cookies[cookie_name] = (cookie_value, [part.strip() for part in attributes.split(";")])
        return Page(response.status, response.getheader("Location"), cookies, body.decode())
    finally:
        connection.close()


def person(realm, name, **claims):
    """What the realm says about one of its people."""
    return {"sub": f"{realm}-{name}", "name": name.capitalize() + " Efternamn", **claims}


class Browser(gateway.Browser):
    """A browser at the gateway of this test, which can also go to the
    sign-in service and back."""

    def __init__(self):
        super().__init__(PORT, SECRETS)
        self.sign_in_cookie = None

    def begin(self, service):
        """Ask to sign in through the service; where the browser is sent."""
        page = opened(f"/sign-in/{service}")
        assert page.status == 303 and SIGN_IN_COOKIE in page.cookies, page
        value = page.cookies[SIGN_IN_COOKIE][0]
        self.sign_in_cookie = f"{SIGN_IN_COOKIE}={value}"
        SECRETS.add(value)
        query = urllib.parse.parse_qs(urllib.parse.urlsplit(page.location).query)
        SECRETS.update(query[name][0] for name in ("state", "nonce", "code_challenge"))
        return page.location

    def at_service(self, location, who):
        """What a person does at the service: say who they are. Where the
        service sends the browser back."""
        status, _, body = SERVICE.get(location)
        assert status == 200, (status, body)
        asked = re.search(r'data-request="([0-9a-f]+)"', body).group(1)
        realm = urllib.parse.urlsplit(location).path.split("/")[1]
        status, headers, body = SERVICE.get(f"{SERVICE.issuer(realm)}/continue?request={asked}&as={who}")
        assert status == 303, (status, body)
        back = headers["location"]
        SECRETS.update(urllib.parse.parse_qs(urllib.parse.urlsplit(back).query).get("code", []))
        return back

    def back(self, location, cookie=True):
        """Come back from the service, to where it sent the browser."""
        assert location.startswith(PUBLIC + "/sign-in/"), location
        page = opened(location[len(PUBLIC):], cookie=self.sign_in_cookie if cookie is True else cookie)
        if page.cookies.get(SESSION_COOKIE, ("",))[0]:
            value = page.cookies[SESSION_COOKIE][0]
            self.cookie = f"{SESSION_COOKIE}={value}"
            session = self.call("GET", "/session")
            assert session.status == 200, session
            self.csrf = session.json["csrf_token"]
            SECRETS.update((value, self.csrf))
        return page

    def through(self, service, who):
        return self.back(self.at_service(self.begin(service), who))

    def user(self):
        """Who the browser is signed in as; nothing if it is not."""
        if not self.cookie:
            return None
        answer = self.call("GET", "/session")
        return answer.json["user"] if answer.status == 200 else None


def totp(secret, step):
    """The code of an authenticator app at a step of thirty seconds."""
    digest = hmac.new(base64.b32decode(secret), struct.pack(">Q", step), hashlib.sha1).digest()
    at = digest[-1] & 15
    return f"{(struct.unpack('>I', digest[at:at + 4])[0] & 0x7fffffff) % 1000000:06d}"


def signed_in(username):
    browser = Browser()
    answer = browser.sign_in(username, PASSWORDS[username])
    assert answer.status == 201, answer
    return browser


def add_service(service, realm, anna=None, **asked):
    return (anna or ANNA).call("POST", "/sign-in-services", {
        "id": service, "name": f"Tjänsten {service}", "issuer": SERVICE.issuer(realm), "client_id": "gcse",
        "client_secret": CLIENT_SECRETS[realm], **asked})


def log_rows(action=None):
    return gateway.audit_rows(GATEWAY, action)


def mark():
    with GATEWAY.log_lock:
        return len(GATEWAY.log)


def reason(after):
    """What the gateway wrote in its own log about the sign-in that came
    to nothing."""
    return GATEWAY.wait_for(lambda entry: entry.get("event") == "sign-in", timeout=20, after=after)[1]


def setUpModule():
    global GATEWAY, SERVICE, DIRECTORY, PORT, PUBLIC, SESSION_COOKIE, SIGN_IN_COOKIE, ANNA
    DIRECTORY = tempfile.TemporaryDirectory(prefix="gcse-oidc-")
    SERVICE = Service(DIRECTORY.name)
    for realm, secret in CLIENT_SECRETS.items():
        SERVICE.tell(realm, client_secret=secret, people={})
    SERVICE.tell("second", auth="post", sign_with="ec1")

    served = GATEWAY = Gateway(BINARY)
    served.settings.update({"server-binary": BOOK_HOST, "listen": "127.0.0.1:0"})
    served.sign_in = {"allow-private-hosts": "yes", "ca-file": SERVICE.cert}
    served.write_config()
    served.init()
    PUBLIC = served.public_url
    links = {"anna": served.json("user", "add", "anna", "--display-name", "Anna Berg", "--admin")["link"]}
    for name in USERS[1:]:
        arguments = ["--email", ADDRESSES[name]] if name in ADDRESSES else []
        links[name] = served.json("user", "add", name, *arguments)["link"]
    # One who was invited and has chosen no password.
    served.json("user", "add", "cia", "--email", ADDRESSES["cia"])
    ready = served.start()
    PORT = int(ready["url"].rsplit(":", 1)[1])
    SESSION_COOKIE, SIGN_IN_COOKIE = f"gcse_session_{PORT}", f"gcse_sign_in_{PORT}"
    for name in USERS:
        token = token_of(links[name])
        SECRETS.add(token)
        chosen = Browser().call("POST", "/password-link", {"token": token, "password": PASSWORDS[name]})
        assert chosen.status == 204, chosen
    ANNA = signed_in("anna")
    for service, (realm, asked) in SERVICES.items():
        added = add_service(service, realm, **asked)
        assert added.status == 201, added


def tearDownModule():
    GATEWAY.close()
    SERVICE.close()
    DIRECTORY.cleanup()


class TheServices(unittest.TestCase):
    def test_a_service_is_entered_shown_changed_and_taken_away(self):
        SERVICE.tell("temp", people={"ida": person("temp", "ida", email=ADDRESSES["ida"], email_verified=True)})
        added = add_service("temp", "temp", trust_email=True)
        self.assertEqual(added.status, 201, added)
        self.assertEqual(added.json, {
            "id": "temp", "name": "Tjänsten temp", "issuer": SERVICE.issuer("temp"), "client_id": "gcse",
            "trust_email": True, "create_users": False, "enabled": True, "users": 0,
            "created_at": added.json["created_at"]})
        # The secret goes in and never comes out.
        for answer in (added, ANNA.call("GET", "/sign-in-services/temp"), ANNA.call("GET", "/sign-in-services")):
            self.assertEqual(answer.status in (200, 201), True, answer)
            self.assertNotIn("secret", answer.body.decode())
        self.assertNotIn(CLIENT_SECRETS["temp"].encode(), GATEWAY.stored())
        self.assertIn("temp", [item["id"] for item in ANNA.call("GET", "/sign-in-services").json["items"]])
        self.assertEqual(add_service("temp", "temp").code, "sign-in-service.exists")

        ida = Browser()
        self.assertEqual(ida.through("temp", "ida").location, "/")
        self.assertEqual(ida.user(), "ida")
        self.assertEqual(ANNA.call("GET", "/sign-in-services/temp").json["users"], 1)
        with_password = signed_in("ida")

        changed = ANNA.call("PATCH", "/sign-in-services/temp", {"name": "Byråns inloggning", "trust_email": False})
        self.assertEqual(changed.status, 200, changed)
        self.assertEqual((changed.json["name"], changed.json["trust_email"]), ("Byråns inloggning", False))
        server = Browser().call("GET", "/server").json
        self.assertIn({"id": "temp", "name": "Byråns inloggning"}, server["sign_in_services"])
        # Another issuer is not told the secret of the first one.
        moved = ANNA.call("PATCH", "/sign-in-services/temp", {"issuer": SERVICE.issuer("late")})
        self.assertEqual((moved.status, moved.code, moved.json["field"]),
                         (422, "sign-in-service.secret-required", "client_secret"))
        self.assertEqual(ida.user(), "ida")
        # One that is off has no button and no address, and those who came
        # in through it are out; who they are at it is kept.
        self.assertEqual(ANNA.call("PATCH", "/sign-in-services/temp", {"enabled": False}).status, 200)
        self.assertNotIn("temp", [s["id"] for s in Browser().call("GET", "/server").json["sign_in_services"]])
        self.assertEqual(opened("/sign-in/temp").status, 404)
        self.assertIsNone(ida.user())
        self.assertEqual(with_password.user(), "ida")
        self.assertEqual(ANNA.call("PATCH", "/sign-in-services/temp", {"enabled": True}).status, 200)
        self.assertEqual(ida.through("temp", "ida").location, "/")
        self.assertEqual(ida.user(), "ida")

        # Taken away, those who came in through it are out, and nobody
        # else.
        self.assertEqual(ANNA.call("DELETE", "/sign-in-services/temp").status, 204)
        self.assertEqual(ANNA.call("GET", "/sign-in-services/temp").status, 404)
        self.assertEqual(ANNA.call("DELETE", "/sign-in-services/temp").code, "sign-in-service.not-found")
        self.assertIsNone(ida.user())
        self.assertEqual(with_password.user(), "ida")
        self.assertEqual(opened("/sign-in/temp").status, 404)
        self.assertEqual(ANNA.call("GET", "/users/ida").json["sign_in_services"], [])
        # One of the same id that comes later knows nobody.
        self.assertEqual(add_service("temp", "temp").status, 201)
        self.assertEqual(Browser().through("temp", "ida").location, "/#sign-in-error=no-user")
        self.assertEqual(ANNA.call("DELETE", "/sign-in-services/temp").status, 204)
        actions = [row[0] for row in log_rows() if row[2] == "temp"]
        for action in ("sign-in-service.added", "sign-in-service.changed", "sign-in-service.removed"):
            self.assertIn(action, actions)

    def test_what_is_entered_has_to_be_a_service_that_can_be_read(self):
        count = len(ANNA.call("GET", "/sign-in-services").json["items"])
        for body, status, code, field in (
                ({"id": "X"}, 422, "sign-in-service.invalid", "id"),
                ({"id": "a"}, 422, "sign-in-service.invalid", "id"),
                ({"id": "with space"}, 422, "sign-in-service.invalid", "id"),
                ({"issuer": "http://127.0.0.1/main"}, 422, "sign-in-service.invalid", "issuer"),
                ({"issuer": SERVICE.issuer("late") + "?a=b"}, 422, "sign-in-service.invalid", "issuer"),
                ({"issuer": "https://user@example.test/"}, 422, "sign-in-service.invalid", "issuer"),
                ({"client_secret": ""}, 422, "sign-in-service.invalid", "client_secret"),
                ({"name": ""}, 422, "sign-in-service.invalid", "name"),
                # Nobody answers there, and what answers is not that issuer.
                ({"issuer": SERVICE.issuer("nobody")}, 422, "sign-in-service.unreachable", "issuer"),
                ({"issuer": SERVICE.issuer("late") + "/"}, 422, "sign-in-service.unreachable", "issuer"),
                ({"issuer": f"https://127.0.0.1:{PORT}"}, 422, "sign-in-service.unreachable", "issuer")):
            whole = {"id": "late", "name": "Sen", "issuer": SERVICE.issuer("late"), "client_id": "gcse",
                     "client_secret": CLIENT_SECRETS["late"], **body}
            refused = ANNA.call("POST", "/sign-in-services", whole)
            self.assertEqual((refused.status, refused.code, refused.json.get("field")), (status, code, field), body)
        for missing in ("id", "name", "issuer", "client_id", "client_secret"):
            whole = {"id": "late", "name": "Sen", "issuer": SERVICE.issuer("late"), "client_id": "gcse",
                     "client_secret": CLIENT_SECRETS["late"]}
            del whole[missing]
            self.assertEqual(ANNA.call("POST", "/sign-in-services", whole).status, 400, missing)
        self.assertEqual(ANNA.call("POST", "/sign-in-services", {
            "id": "late", "name": "Sen", "issuer": SERVICE.issuer("late"), "client_id": "gcse",
            "client_secret": CLIENT_SECRETS["late"], "more": 1}).status, 400)
        # A description that says it is another issuer's, or sends the
        # browser somewhere that is not https, is none.
        for description in ({"issuer": SERVICE.issuer("main")},
                            {"authorization_endpoint": f"http://127.0.0.1:{SERVICE.port}/late/auth"},
                            {"token_endpoint_auth_methods_supported": ["private_key_jwt"]}):
            SERVICE.tell("late", description=description)
            refused = add_service("late", "late")
            self.assertEqual((refused.status, refused.code), (422, "sign-in-service.unreachable"), description)
        SERVICE.tell("late", description={})
        self.assertEqual(len(ANNA.call("GET", "/sign-in-services").json["items"]), count)
        for address in ("/sign-in-services/UPPER", "/sign-in-services/nobody"):
            self.assertEqual(ANNA.call("GET", address).status, 404)
            self.assertEqual(ANNA.call("PATCH", address, {"name": "x"}).status, 404)

    def test_only_an_administrator_who_is_signed_in_changes_them(self):
        bob = signed_in("bob")
        for method, path, body in (("GET", "/sign-in-services", None), ("GET", "/sign-in-services/main", None),
                                   ("POST", "/sign-in-services", {"id": "bobs", "name": "B",
                                                                  "issuer": SERVICE.issuer("late"),
                                                                  "client_id": "gcse", "client_secret": "x"}),
                                   ("PATCH", "/sign-in-services/main", {"create_users": True}),
                                   ("DELETE", "/sign-in-services/main", None),
                                   ("DELETE", "/users/bob/identities/main", None)):
            self.assertEqual(bob.call(method, path, body).status, 403, (method, path))
            self.assertEqual(Browser().call(method, path, body).status, 401, (method, path))
        # A key reads them, also an administrator's, and changes nothing:
        # whoever comes by a key does not get to say who the users are.
        token = GATEWAY.json("key", "add", "anna")["token"]
        SECRETS.add(token)

        def with_key(method, path, body=None):
            return Browser().call(method, path, body, origin=False, headers={"Authorization": "Bearer " + token})

        self.assertEqual(with_key("GET", "/sign-in-services").status, 200)
        self.assertEqual(with_key("PATCH", "/sign-in-services/main", {"create_users": True}).status, 403)
        self.assertEqual(with_key("POST", "/sign-in-services", {
            "id": "keys", "name": "K", "issuer": SERVICE.issuer("late"), "client_id": "gcse",
            "client_secret": CLIENT_SECRETS["late"]}).status, 403)
        self.assertEqual(with_key("DELETE", "/sign-in-services/main").status, 403)
        self.assertEqual(with_key("DELETE", "/users/bob/identities/main").status, 403)
        self.assertIs(ANNA.call("GET", "/sign-in-services/main").json["create_users"], False)
        # A page of another site changes nothing either.
        elsewhere = ANNA.call("PATCH", "/sign-in-services/main", {"create_users": True},
                              origin="https://elsewhere.example")
        self.assertEqual(elsewhere.status, 403)
        self.assertEqual(ANNA.call("PATCH", "/sign-in-services/main", {"create_users": True}, csrf=False).status, 403)

    def test_everybody_is_told_which_services_there_are_and_nothing_else_of_them(self):
        server = Browser().call("GET", "/server", cookie=False)
        self.assertEqual(server.status, 200, server)
        self.assertEqual(server.json["sign_in"], ["password", "oidc"])
        for service in SERVICES:
            self.assertIn({"id": service, "name": f"Tjänsten {service}"}, server.json["sign_in_services"])
        for item in server.json["sign_in_services"]:
            self.assertEqual(set(item), {"id", "name"})


class TheWayThereAndBack(unittest.TestCase):
    def test_the_browser_is_sent_to_the_service_with_what_ties_the_answer_to_it(self):
        page = opened("/sign-in/main")
        self.assertEqual(page.status, 303, page)
        address = urllib.parse.urlsplit(page.location)
        self.assertEqual(f"{address.scheme}://{address.netloc}{address.path}", SERVICE.issuer("main") + "/auth")
        query = urllib.parse.parse_qs(address.query)
        self.assertEqual(set(query), {"response_type", "scope", "client_id", "redirect_uri", "state", "nonce",
                                      "code_challenge", "code_challenge_method"})
        self.assertEqual({name: query[name][0] for name in ("response_type", "scope", "client_id", "redirect_uri",
                                                              "code_challenge_method")},
                         {"response_type": "code", "scope": "openid email profile", "client_id": "gcse",
                          "redirect_uri": PUBLIC + "/sign-in/main/callback", "code_challenge_method": "S256"})
        # Each is long enough not to be guessed, and no two are alike.
        self.assertRegex(query["state"][0], r"^[0-9a-f]{64}$")
        self.assertRegex(query["nonce"][0], r"^[0-9a-f]{64}$")
        self.assertRegex(query["code_challenge"][0], r"^[A-Za-z0-9_-]{43}$")
        value, attributes = page.cookies[SIGN_IN_COOKIE]
        self.assertRegex(value, r"^[0-9a-f]{64}$")
        self.assertEqual(sorted(attributes), ["HttpOnly", "Max-Age=600", "Path=/", "SameSite=Lax"])
        self.assertEqual(len({value, query["state"][0], query["nonce"][0]}), 3)
        again = opened("/sign-in/main")
        other = urllib.parse.parse_qs(urllib.parse.urlsplit(again.location).query)
        for name in ("state", "nonce", "code_challenge"):
            self.assertNotEqual(other[name], query[name], name)
        self.assertNotEqual(again.cookies[SIGN_IN_COOKIE][0], value)
        # Nothing but a browser that opens the address.
        self.assertEqual(opened("/sign-in/main", method="POST").status, 405)
        for address in ("/sign-in/", "/sign-in/nobody", "/sign-in/MAIN", "/sign-in/main/", "/sign-in/main/other",
                        "/sign-in/main/callback/more", "/sign-in/NOBODY/callback"):
            self.assertEqual(opened(address).status, 404, address)

    def test_a_user_with_the_address_that_the_service_vouches_for_is_signed_in(self):
        SERVICE.tell("main", people={
            "bob": person("main", "bob", email=ADDRESSES["bob"].upper(), email_verified=True)})
        before = len(log_rows())
        bob = Browser()
        page = bob.through("main", "bob")
        self.assertEqual((page.status, page.location), (303, "/"), page)
        # The session's cookie is as that of a password; the one for the
        # way back is done with.
        value, attributes = page.cookies[SESSION_COOKIE]
        self.assertRegex(value, r"^[0-9a-f]{64}$")
        self.assertEqual(sorted(attributes), ["HttpOnly", "Path=/", "SameSite=Strict"])
        self.assertEqual(page.cookies[SIGN_IN_COOKIE][0], "")
        self.assertIn("Max-Age=0", page.cookies[SIGN_IN_COOKIE][1])
        session = bob.call("GET", "/session")
        self.assertEqual((session.json["user"], session.json["login"]), ("bob", "browser"))
        self.assertNotIn("enrolment_required", session.json)
        mine = [item for item in bob.call("GET", "/account/sessions").json["items"] if item["current"]]
        self.assertEqual([item["via"] for item in mine], ["oidc"])
        self.assertEqual(ANNA.call("GET", "/users/bob").json["sign_in_services"], ["main"])
        # It can do what bob can, and that takes the value against other
        # sites as ever.
        self.assertEqual(bob.call("GET", "/companies").status, 200)
        self.assertEqual(bob.call("DELETE", "/session", csrf=False).status, 403)
        rows = log_rows()[before:]
        self.assertEqual([(row[0], row[1], row[2], json.loads(row[3]), row[4]) for row in rows], [
            ("sign-in.linked", "bob", "bob", {"service": "main"}, "oidc"),
            ("login.succeeded", "bob", "bob", {"service": "main"}, "oidc")])
        # What the service was asked, and how: with the code once, the
        # secret in the header, and a verifier.
        asked = SERVICE.requests("main", "token")[-1]
        self.assertEqual({name: asked[name] for name in ("client", "how", "grant_type", "redirect_uri", "verifier",
                                                         "answer")},
                         {"client": True, "how": "basic", "grant_type": "authorization_code",
                          "redirect_uri": PUBLIC + "/sign-in/main/callback", "verifier": True, "answer": "token"})

        # From now it is who the service says that is bob, whatever the
        # address: also one that is somebody else's here.
        SERVICE.tell("main", people={"bob": person("main", "bob", email=ADDRESSES["dan"], email_verified=True)})
        again = Browser()
        self.assertEqual(again.through("main", "bob").location, "/")
        self.assertEqual(again.user(), "bob")
        self.assertEqual(log_rows()[-1][0], "login.succeeded")
        self.assertEqual(bob.call("DELETE", "/session").status, 204)
        self.assertIsNone(bob.user())
        self.assertEqual(again.user(), "bob")

    def test_a_service_that_signs_with_another_kind_of_key_and_takes_the_secret_in_the_form(self):
        SERVICE.tell("second", people={"lea": person("second", "lea", email=ADDRESSES["lea"], email_verified=True)})
        lea = Browser()
        self.assertEqual(lea.through("second", "lea").location, "/")
        self.assertEqual(lea.user(), "lea")
        asked = SERVICE.requests("second", "token")[-1]
        self.assertEqual((asked["client"], asked["how"], asked["algorithm"], asked["kid"]),
                         (True, "post", "ES256", "ec1"))

    def test_one_who_was_invited_signs_in_without_ever_choosing_a_password(self):
        SERVICE.tell("main", people={"cia": person("main", "cia", email=ADDRESSES["cia"], email_verified=True)})
        self.assertEqual(ANNA.call("GET", "/users/cia").json["state"], "invited")
        cia = Browser()
        self.assertEqual(cia.through("main", "cia").location, "/")
        self.assertEqual(cia.user(), "cia")
        self.assertEqual(ANNA.call("GET", "/users/cia").json["state"], "active")
        # There is still no password to sign in with.
        self.assertEqual(Browser().sign_in("cia", "ett-lösenord-som-ingen-valt").status, 401)

    def test_an_organisation_that_asks_for_a_second_factor_leaves_that_to_the_service(self):
        SERVICE.tell("main", people={"jon": person("main", "jon", email=ADDRESSES["jon"], email_verified=True)})
        # The administrator who asks for it has a factor already; otherwise
        # they are the first to be limited, and cannot take it back.
        setup = ANNA.call("POST", "/account/two-factor/setup", {"password": PASSWORDS["anna"]})
        self.assertEqual(setup.status, 200, setup)
        SECRETS.add(setup.json["secret"])
        on = ANNA.call("POST", "/account/two-factor", {"code": totp(setup.json["secret"], int(time.time()) // 30)})
        self.assertEqual(on.status, 200, on)
        SECRETS.update(on.json["recovery_codes"])
        self.assertEqual(ANNA.call("PUT", "/sign-in-settings", {"two_factor_required": True}).status, 200)
        try:
            with_password = Browser()
            self.assertIs(with_password.sign_in("jon", PASSWORDS["jon"]).json["enrolment_required"], True)
            self.assertEqual(with_password.call("GET", "/companies").code, "two-factor.enrolment-required")
            jon = Browser()
            self.assertEqual(jon.through("main", "jon").location, "/")
            self.assertNotIn("enrolment_required", jon.call("GET", "/session").json)
            self.assertEqual(jon.call("GET", "/companies").status, 200)
        finally:
            self.assertEqual(ANNA.call("PUT", "/sign-in-settings", {"two_factor_required": False}).status, 200)


class WhoItIs(unittest.TestCase):
    def test_nobody_is_a_user_because_a_service_says_an_address(self):
        SERVICE.tell("main", people={
            # The service does not vouch for the address, or does it with
            # a word that only looks like yes.
            "unsure": person("main", "unsure", email=ADDRESSES["dan"]),
            "unsure-no": person("main", "unsure-no", email=ADDRESSES["dan"], email_verified=False),
            "unsure-text": person("main", "unsure-text", email=ADDRESSES["dan"], email_verified="true"),
            "unsure-one": person("main", "unsure-one", email=ADDRESSES["dan"], email_verified=1),
            # Nobody here has the address, or two have, or the user has
            # none.
            "stranger": person("main", "stranger", email="stranger@example.test", email_verified=True),
            "shared": person("main", "shared", email="shared@example.test", email_verified=True),
            "nameless": person("main", "nameless", email_verified=True),
            "empty": person("main", "empty", email="", email_verified=True),
            # The name of a user is not their address.
            "by-name": person("main", "by-name", email="eve", email_verified=True,
                              preferred_username="eve"),
        })
        for who in ("unsure", "unsure-no", "unsure-text", "unsure-one", "stranger", "shared", "nameless", "empty",
                    "by-name"):
            before = mark()
            browser = Browser()
            page = browser.through("main", who)
            self.assertEqual((page.status, page.location), (303, "/#sign-in-error=no-user"), who)
            self.assertNotIn(SESSION_COOKIE, page.cookies)
            self.assertEqual(page.cookies[SIGN_IN_COOKIE][0], "")
            self.assertEqual(reason(before)["code"], "no-user")
        self.assertEqual(ANNA.call("GET", "/users/dan").json["sign_in_services"], [])
        self.assertEqual(log_rows("sign-in.failed")[-1][3], '{"code":"no-user"}')
        # A service whose addresses the organisation has not said to
        # believe links nobody, however sure it is.
        SERVICE.tell("strict", people={"dan": person("strict", "dan", email=ADDRESSES["dan"], email_verified=True)})
        self.assertEqual(Browser().through("strict", "dan").location, "/#sign-in-error=no-user")
        # The same person at another service is somebody else.
        SERVICE.tell("strict", people={"bob": {**person("main", "bob"), "email": ADDRESSES["hans"]}})
        self.assertEqual(Browser().through("strict", "bob").location, "/#sign-in-error=no-user")

    def test_one_who_is_shut_out_stays_out(self):
        SERVICE.tell("main", people={"dan": person("main", "dan", email=ADDRESSES["dan"], email_verified=True)})
        dan = Browser()
        self.assertEqual(dan.through("main", "dan").location, "/")
        self.assertEqual(ANNA.call("PATCH", "/users/dan", {"disabled": True}).status, 200)
        try:
            self.assertIsNone(dan.user())
            before = mark()
            page = Browser().through("main", "dan")
            self.assertEqual(page.location, "/#sign-in-error=disabled")
            self.assertNotIn(SESSION_COOKIE, page.cookies)
            self.assertEqual(reason(before)["code"], "disabled")
        finally:
            self.assertEqual(ANNA.call("PATCH", "/users/dan", {"disabled": False}).status, 200)
        self.assertEqual(Browser().through("main", "dan").location, "/")

    def test_a_service_that_makes_users_makes_them_without_roles(self):
        SERVICE.tell("open", people={
            "new": person("open", "new", email="Ny.Person@Example.Test", email_verified=True),
            "unsure": person("open", "unsure", email=ADDRESSES["bob"]),
            "bobs": person("open", "bobs", email=ADDRESSES["bob"], email_verified=True)})
        before = len(log_rows())
        new = Browser()
        self.assertEqual(new.through("open", "new").location, "/")
        self.assertEqual(new.user(), "ny.person@example.test")
        made = ANNA.call("GET", "/users/ny.person@example.test").json
        self.assertEqual((made["display_name"], made["state"], made["administrator"], made["email"],
                          made["sign_in_services"]),
                         ("New Efternamn", "active", False, "Ny.Person@Example.Test", ["open"]))
        # Nothing is theirs until somebody gives it to them.
        self.assertEqual(new.call("GET", "/companies").json["items"], [])
        self.assertEqual(new.call("GET", "/users").status, 403)
        self.assertEqual(new.call("GET", "/session").json["permissions"], [])
        self.assertEqual([row[0] for row in log_rows()[before:]], ["sign-in.user-created", "login.succeeded"])
        # The same person again is the same user.
        self.assertEqual(Browser().through("open", "new").location, "/")
        self.assertEqual(len([user for user in ANNA.call("GET", "/users").json["items"]
                              if user["username"].startswith("ny.person")]), 1)
        # An address that the service does not vouch for is not kept: it
        # is bob's, and a service that is believed would take this user
        # for him.
        count = len(ANNA.call("GET", "/users").json["items"])
        unsure = Browser()
        self.assertEqual(unsure.through("open", "unsure").location, "/")
        self.assertRegex(unsure.user(), r"^user-[0-9a-f]{8}$")
        self.assertNotIn("email", {name for name, value in ANNA.call("GET", f"/users/{unsure.user()}").json.items()
                                   if value})
        # This service is not one that links by the address: bob stays
        # bob, and the one who has his address at the service is new.
        bobs = Browser()
        self.assertEqual(bobs.through("open", "bobs").location, "/")
        self.assertRegex(bobs.user(), r"^user-[0-9a-f]{8}$")
        self.assertEqual(len(ANNA.call("GET", "/users").json["items"]), count + 2)
        self.assertNotIn("open", ANNA.call("GET", "/users/bob").json["sign_in_services"])

    def test_a_link_that_is_taken_away_ends_what_came_through_it(self):
        SERVICE.tell("main", people={"hans": person("main", "hans", email=ADDRESSES["hans"], email_verified=True)})
        SERVICE.tell("second", people={"hans": person("second", "hans", email=ADDRESSES["hans"],
                                                      email_verified=True)})
        through_main, through_second = Browser(), Browser()
        self.assertEqual(through_main.through("main", "hans").location, "/")
        self.assertEqual(through_second.through("second", "hans").location, "/")
        with_password = signed_in("hans")
        self.assertEqual(ANNA.call("GET", "/users/hans").json["sign_in_services"], ["main", "second"])
        for address in ("/users/hans/identities/strict", "/users/nobody/identities/main"):
            self.assertEqual(ANNA.call("DELETE", address).status, 404, address)
        self.assertEqual(ANNA.call("GET", "/users/hans/identities/main").status, 405)
        self.assertEqual(ANNA.call("DELETE", "/users/hans/identities/main").status, 204)
        self.assertIsNone(through_main.user())
        self.assertEqual(through_second.user(), "hans")
        self.assertEqual(with_password.user(), "hans")
        self.assertEqual(ANNA.call("GET", "/users/hans").json["sign_in_services"], ["second"])
        row = log_rows("sign-in.unlinked")[-1]
        self.assertEqual((row[1], row[2], json.loads(row[3])), ("anna", "hans", {"service": "main"}))
        # The address links again, since the organisation believes it.
        self.assertEqual(Browser().through("main", "hans").location, "/")


class WhatComesBack(unittest.TestCase):
    """A refusal for each thing that can be wrong with what the service,
    or somebody who says they are it, sends back."""

    @classmethod
    def setUpClass(cls):
        SERVICE.tell("faulty", people={
            "kim": person("faulty", "kim", email=ADDRESSES["kim"], email_verified=True),
            "moa": person("faulty", "moa", email=ADDRESSES["moa"], email_verified=True),
            "no": {"deny": True}})
        SERVICE.tell("main", people={"moa": person("main", "moa", email=ADDRESSES["moa"], email_verified=True)})

    def tearDown(self):
        SERVICE.tell("faulty", fault=None)

    def refused(self, page, why, before, said=None):
        self.assertEqual((page.status, page.location), (303, "/#sign-in-error=" + why), page)
        self.assertNotIn(SESSION_COOKIE, page.cookies)
        self.assertEqual(page.cookies[SIGN_IN_COOKIE][0], "")
        entry = reason(before)
        self.assertEqual((entry["code"], entry["service"]), (why, "faulty"), entry)
        if said:
            self.assertIn(said, entry["detail"])
        row = log_rows("sign-in.failed")[-1]
        self.assertEqual((row[1], row[2], json.loads(row[3]), row[4]), ("", "faulty", {"code": why}, "oidc"))

    def test_a_token_that_is_not_the_services_about_this_sign_in_lets_nobody_in(self):
        self.assertEqual(Browser().through("faulty", "kim").location, "/")
        sessions = len(log_rows("login.succeeded"))
        for fault, said in (("signature", "token.signature"), ("unknown-key", "token.key"),
                            ("none", "token.algorithm"), ("hmac", "token.algorithm"),
                            ("issuer", "token.issuer"), ("audience", "token.audience"),
                            ("expired", "token.expired"), ("future", "token.future"),
                            ("nonce", "token.nonce"), ("no-nonce", "token.nonce"),
                            ("garbage", "token.shape")):
            SERVICE.tell("faulty", fault=fault)
            before = mark()
            browser = Browser()
            page = browser.through("faulty", "kim")
            self.assertEqual(SERVICE.requests("faulty", "token")[-1]["answer"], "token", fault)
            self.refused(page, "invalid", before, said)
            self.assertIsNone(browser.user(), fault)
        SERVICE.tell("faulty", fault="no-token")
        before = mark()
        self.refused(Browser().through("faulty", "kim"), "unavailable", before, "no ID token")
        self.assertEqual(len(log_rows("login.succeeded")), sessions)
        # With nothing wrong, the same person is let in again.
        SERVICE.tell("faulty", fault=None)
        self.assertEqual(Browser().through("faulty", "kim").location, "/")

    def test_a_service_that_refuses_or_fails_lets_nobody_in(self):
        for fault, why, said in (("refuse", "denied", "status 400 (invalid_grant)"),
                                 ("server-error", "unavailable", "status 500")):
            SERVICE.tell("faulty", fault=fault)
            before = mark()
            self.refused(Browser().through("faulty", "kim"), why, before, said)
        SERVICE.tell("faulty", fault=None)
        # The person said no at the service.
        before = mark()
        browser = Browser()
        back = browser.at_service(browser.begin("faulty"), "no")
        self.assertIn("error=access_denied", back)
        tokens = len(SERVICE.requests("faulty", "token"))
        self.refused(browser.back(back), "denied", before)
        # Nothing came back to ask the service about.
        before = mark()
        browser = Browser()
        back = browser.at_service(browser.begin("faulty"), "kim")
        self.refused(browser.back(re.sub(r"[?&]code=[^&]*", "", back).replace("callback&", "callback?")),
                     "invalid", before)
        self.assertEqual(len(SERVICE.requests("faulty", "token")), tokens)
        # A secret that is not the client's any more.
        SERVICE.tell("faulty", client_secret="en annan hemlighet")
        try:
            before = mark()
            self.refused(Browser().through("faulty", "kim"), "denied", before, "status 401 (invalid_client)")
        finally:
            SERVICE.tell("faulty", client_secret=CLIENT_SECRETS["faulty"])

    def test_what_comes_back_is_taken_once_by_the_browser_that_began(self):
        # Without the cookie of the browser that began: a link to this
        # address that somebody else made signs nobody in.
        tokens = len(SERVICE.requests("faulty", "token"))
        browser = Browser()
        back = browser.at_service(browser.begin("faulty"), "kim")
        before = mark()
        self.refused(browser.back(back, cookie=None), "expired", before)
        # It was used up by that, also for the browser that began.
        before = mark()
        self.refused(browser.back(back), "expired", before)

        # With another browser's cookie.
        browser, other = Browser(), Browser()
        back = browser.at_service(browser.begin("faulty"), "kim")
        other.begin("faulty")
        before = mark()
        self.refused(browser.back(back, cookie=other.sign_in_cookie), "expired", before)

        # A state that nobody was given, or none.
        browser = Browser()
        back = browser.at_service(browser.begin("faulty"), "kim")
        state = urllib.parse.parse_qs(urllib.parse.urlsplit(back).query)["state"][0]
        for other_state in ("0" * 64, state[:-1], state + "0", "", "a" * 200):
            before = mark()
            self.refused(browser.back(back.replace(state, other_state)), "expired", before)
        # The service never heard of any of it.
        self.assertEqual(len(SERVICE.requests("faulty", "token")), tokens)
        # And then the true one, which was not used up by the guesses.
        self.assertEqual(browser.back(back).location, "/")
        self.assertEqual(browser.user(), "kim")
        # The same address again signs nobody in.
        before = mark()
        again = Browser()
        again.sign_in_cookie = browser.sign_in_cookie
        self.refused(again.back(back), "expired", before)

    def test_what_was_begun_at_one_service_does_not_come_back_at_another(self):
        browser = Browser()
        back = browser.at_service(browser.begin("faulty"), "moa")
        before = mark()
        page = browser.back(back.replace("/sign-in/faulty/callback", "/sign-in/main/callback"))
        self.assertEqual(page.location, "/#sign-in-error=expired")
        self.assertEqual(reason(before)["service"], "main")
        self.assertNotIn(SESSION_COOKIE, page.cookies)

    def test_a_code_is_for_the_sign_in_that_it_was_given_to(self):
        # Somebody who has got hold of another person's code (moa's) tries
        # it in a sign-in of their own.
        victim, thief = Browser(), Browser()
        moas = victim.at_service(victim.begin("faulty"), "moa")
        code = urllib.parse.parse_qs(urllib.parse.urlsplit(moas).query)["code"][0]
        own = thief.at_service(thief.begin("faulty"), "kim")
        own_code = urllib.parse.parse_qs(urllib.parse.urlsplit(own).query)["code"][0]
        before = mark()
        self.refused(thief.back(own.replace(own_code, code)), "denied", before, "invalid_grant")
        self.assertIsNone(thief.user())
        # A service that does not look as closely is not enough either:
        # the token says which sign-in it is for.
        SERVICE.tell("faulty", fault="lenient")
        victim, thief = Browser(), Browser()
        moas = victim.at_service(victim.begin("faulty"), "moa")
        code = urllib.parse.parse_qs(urllib.parse.urlsplit(moas).query)["code"][0]
        own = thief.at_service(thief.begin("faulty"), "kim")
        own_code = urllib.parse.parse_qs(urllib.parse.urlsplit(own).query)["code"][0]
        before = mark()
        self.refused(thief.back(own.replace(own_code, code)), "invalid", before, "token.nonce")
        self.assertIsNone(thief.user())
        # A code that has been used: the same one in a second sign-in.
        self.assertEqual(victim.back(moas).location, "/")
        SERVICE.tell("faulty", fault=None)
        second = Browser()
        own = second.at_service(second.begin("faulty"), "kim")
        own_code = urllib.parse.parse_qs(urllib.parse.urlsplit(own).query)["code"][0]
        before = mark()
        self.refused(second.back(own.replace(own_code, code)), "denied", before, "invalid_grant")

    def test_a_service_that_is_changed_on_the_way_is_not_the_one_that_was_asked(self):
        browser = Browser()
        back = browser.at_service(browser.begin("faulty"), "kim")
        self.assertEqual(ANNA.call("PATCH", "/sign-in-services/faulty", {"enabled": False}).status, 200)
        try:
            before = mark()
            self.refused(browser.back(back), "unavailable", before)
        finally:
            self.assertEqual(ANNA.call("PATCH", "/sign-in-services/faulty", {"enabled": True}).status, 200)


class ZNewKeys(unittest.TestCase):
    def test_a_service_that_has_new_keys_is_asked_for_them_but_not_at_every_token(self):
        # A service of this test's own, so that its keys are first read
        # here. Nobody is a user through it: a token that is taken shows
        # as "no-user", one that is not as "invalid".
        SERVICE.tell("rotating", people={"eve": person("rotating", "eve")})
        self.assertEqual(add_service("rotating", "rotating").status, 201)
        taken, not_taken = "/#sign-in-error=no-user", "/#sign-in-error=invalid"
        self.assertEqual(Browser().through("rotating", "eve").location, taken)
        asked = SERVICE.requests("rotating", "keys")
        self.assertEqual(len(asked), 1)
        first = asked[0]["at"]
        # The keys are kept: the next token asks for none.
        self.assertEqual(Browser().through("rotating", "eve").location, taken)
        self.assertEqual(len(SERVICE.requests("rotating", "keys")), 1)
        # New keys right after the old ones were read: the gateway does
        # not ask again for every key that it does not know, which anybody
        # can make up.
        SERVICE.tell("rotating", published=["rsa2"], sign_with="rsa2")
        before = mark()
        self.assertEqual(Browser().through("rotating", "eve").location, not_taken)
        self.assertIn("token.key", reason(before)["detail"])
        self.assertEqual(len(SERVICE.requests("rotating", "keys")), 1)
        # A minute later it does, and the token is the service's.
        time.sleep(max(0.0, first + 62 - time.time()))
        self.assertEqual(Browser().through("rotating", "eve").location, taken)
        self.assertEqual(len(SERVICE.requests("rotating", "keys")), 2)
        # And the old key is no key of the service's any more.
        SERVICE.tell("rotating", sign_with="rsa1")
        self.assertEqual(Browser().through("rotating", "eve").location, not_taken)


class ZzNothingSecretIsLogged(unittest.TestCase):
    """Run last: by then the others have used their secrets."""

    def test_no_secret_code_state_or_token_is_in_any_log(self):
        self.assertGreater(len(SECRETS), 100)
        with GATEWAY.log_lock:
            written = "\n".join(json.dumps(entry, ensure_ascii=False) for entry in GATEWAY.log)
        self.assertIn("/sign-in/main/callback", written)
        self.assertIn('"event": "sign-in"', written)
        audit = json.dumps(log_rows(), ensure_ascii=False)
        self.assertIn("sign-in.failed", audit)
        stored = GATEWAY.stored()
        for secret in SECRETS:
            self.assertNotIn(secret, written)
            self.assertNotIn(secret, audit)
        for secret in CLIENT_SECRETS.values():
            self.assertNotIn(secret.encode(), stored)
        # Who somebody is at a service is not for the logs either: it may
        # be an address.
        for text in (written, audit):
            self.assertNotIn("main-bob", text)
            self.assertNotIn("id_token", text)
            self.assertNotIn("eyJ", text)


class AServerThatIsNotToldToMayNotAskInside(unittest.TestCase):
    """Without the setting, a sign-in service on this machine or the
    network around it is not asked: an administrator of an organisation
    is not to reach what only the server can."""

    def test_an_issuer_at_a_private_address_is_not_read(self):
        served = Gateway(BINARY)
        try:
            served.settings.update({"server-binary": BOOK_HOST, "listen": "127.0.0.1:0"})
            served.sign_in = {"ca-file": SERVICE.cert}
            served.write_config()
            served.init()
            link = served.json("user", "add", "anna", "--admin")["link"]
            port = int(served.start()["url"].rsplit(":", 1)[1])
            anna = gateway.Browser(port, SECRETS)
            chosen = anna.call("POST", "/password-link", {"token": token_of(link), "password": PASSWORDS["anna"]})
            self.assertEqual(chosen.status, 204, chosen)
            self.assertEqual(anna.sign_in("anna", PASSWORDS["anna"]).status, 201)
            asked = len(SERVICE.requests("late"))
            refused = anna.call("POST", "/sign-in-services", {
                "id": "late", "name": "Sen", "issuer": SERVICE.issuer("late"), "client_id": "gcse",
                "client_secret": CLIENT_SECRETS["late"]})
            self.assertEqual((refused.status, refused.code, refused.json["field"]),
                             (422, "sign-in-service.unreachable", "issuer"))
            self.assertIn("private-host", refused.json["detail"])
            self.assertEqual(len(SERVICE.requests("late")), asked)
            self.assertEqual(anna.call("GET", "/sign-in-services").json["items"], [])
            self.assertEqual(anna.call("GET", "/server").json["sign_in"], ["password"])
        finally:
            served.close()


def main():
    global BINARY, BOOK_HOST
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    if not have_openssl():
        print("test-oidc: openssl is not there to make certificates and keys with", file=sys.stderr)
        return 77
    BINARY, BOOK_HOST = (os.path.abspath(argument) for argument in sys.argv[1:3])
    del sys.argv[1:3]
    result = unittest.main(exit=False, verbosity=2).result
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
