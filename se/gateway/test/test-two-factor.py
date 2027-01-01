#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""The second factor at the gateway: turning it on with a secret that is
proved, signing in with a code or a recovery code, what a guesser of codes
meets, what an organisation that asks for the factor does to a session
without one, and how a user who has lost their phone gets in again.

    test-two-factor.py PATH/TO/gcse-gateway PATH/TO/gcse-server

Only Python's standard library. The codes are computed here as an
authenticator app does it (RFC 6238), from the secret that the gateway
shows.
"""

import base64
import hashlib
import hmac
import json
import os
import pwd
import struct
import sys
import time
import unittest
import urllib.parse

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "server", "test"))
import gateway  # noqa: E402
from gateway import Gateway, token_of  # noqa: E402
from bookhost import LANGUAGE  # noqa: E402

BINARY = ""
BOOK_HOST = ""

USERS = ("anna", "bob", "cia", "dan", "eve", "frank", "gun", "hans", "ida", "jon", "kim", "lea", "moa")
PASSWORDS = {name: f"{name}-har-ett-eget-långt-lösenord" for name in USERS}

# Every secret that a test has used: none of them may be in the log.
SECRETS = set(PASSWORDS.values())

GATEWAY = None
PORT = 0
COMPANY = None
ANNA = None
# The secret of each user's app, as base32, and the step of the last code
# that the test has used for them: a code is taken once.
APPS = {}
STEPS = {}


class Browser(gateway.Browser):
    """A browser at the gateway of this test."""

    def __init__(self):
        super().__init__(PORT, SECRETS)

    def sign_in(self, username, password=None, code=None, **how):
        body = {"username": username, "password": password or PASSWORDS[username]}
        if code is not None:
            body["code"] = code
        answer = self.call("POST", "/session", body, **how)
        if answer.status == 201:
            self.cookie = answer.headers["set-cookie"].split(";")[0]
            self.csrf = answer.json["csrf_token"]
            self.secrets.update((self.cookie.split("=", 1)[1], self.csrf))
        return answer


def totp(secret, step):
    """The code of a step, as an app computes it from the secret."""
    key = base64.b32decode(secret + "=" * (-len(secret) % 8))
    digest = hmac.new(key, struct.pack(">Q", step), hashlib.sha1).digest()
    offset = digest[-1] & 15
    number = struct.unpack(">I", digest[offset:offset + 4])[0] & 0x7FFFFFFF
    return f"{number % 1000000:06d}"


def code_of(user):
    """A code of the user's app that has not been used: for the step that
    is now or the next one, which the gateway takes too. Waits for a new
    step when both are used."""
    while True:
        now = int(time.time()) // 30
        for step in (now, now + 1):
            if step > STEPS.get(user, 0):
                STEPS[user] = step
                return totp(APPS[user], step)
        time.sleep(1)


def wrong_code(user):
    """Six digits that are no code of the user's now."""
    now = int(time.time()) // 30
    good = {totp(APPS[user], step) for step in range(now - 2, now + 3)}
    return next(code for code in ("000000", "111111", "222222", "333333", "444444", "555555")
                if code not in good)


def signed_in(username):
    browser = Browser()
    answer = browser.sign_in(username, code=code_of(username) if username in APPS else None)
    assert answer.status == 201, answer
    return browser


def enrol(browser, username):
    """Turn the factor on, as the page of the account does it; gives the
    recovery codes."""
    setup = browser.call("POST", "/account/two-factor/setup", {"password": PASSWORDS[username]})
    assert setup.status == 200, setup
    APPS[username] = setup.json["secret"]
    SECRETS.add(setup.json["secret"])
    on = browser.call("POST", "/account/two-factor", {"code": code_of(username)})
    assert on.status == 200, on
    SECRETS.update(on.json["recovery_codes"])
    return on.json["recovery_codes"]


def with_factor(username):
    """A browser of the user's, signed in, with the factor on."""
    browser = signed_in(username)
    codes = enrol(browser, username)
    return browser, codes


def with_key(method, path, token, body=None):
    return Browser().call(method, path, body, origin=False, headers={"Authorization": "Bearer " + token})


def log_rows(action=None):
    return gateway.audit_rows(GATEWAY, action)


def setUpModule():
    global GATEWAY, PORT, COMPANY, ANNA
    served = GATEWAY = Gateway(BINARY)
    served.settings.update({"server-binary": BOOK_HOST, "listen": "127.0.0.1:0"})
    served.book_hosts = {"first-backoff-ms": 100}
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
    served.wait_state(COMPANY["id"], "ready", timeout=120)
    for name in USERS:
        token = token_of(links[name])
        SECRETS.add(token)
        chosen = Browser().call("POST", "/password-link", {"token": token, "password": PASSWORDS[name]})
        assert chosen.status == 204, chosen
    ANNA = signed_in("anna")


def tearDownModule():
    GATEWAY.close()


class TurningItOn(unittest.TestCase):
    def test_a_secret_is_shown_proved_and_then_asked_for(self):
        browser = signed_in("bob")
        elsewhere = signed_in("bob")
        self.assertEqual(browser.call("GET", "/account/two-factor").json, {"enabled": False, "required": False})
        # The password is asked for again, and a wrong one shows nothing.
        refused = browser.call("POST", "/account/two-factor/setup", {"password": "inte-bobs-lösenord-alls"})
        self.assertEqual((refused.status, refused.code, refused.json["field"]), (400, "password.incorrect", "password"))
        self.assertEqual(browser.call("POST", "/account/two-factor/setup", {}).status, 400)
        setup = browser.call("POST", "/account/two-factor/setup", {"password": PASSWORDS["bob"]})
        self.assertEqual(setup.status, 200, setup)
        self.assertEqual(set(setup.json), {"secret", "address", "qr_svg", "expires_at"})
        secret = setup.json["secret"]
        SECRETS.add(secret)
        self.assertRegex(secret, r"^[A-Z2-7]{32}$")
        address = urllib.parse.urlsplit(setup.json["address"])
        self.assertEqual((address.scheme, address.netloc), ("otpauth", "totp"))
        self.assertEqual(urllib.parse.unquote(address.path), "/GnuCash SE:bob@127.0.0.1:8743")
        self.assertEqual(urllib.parse.parse_qs(address.query), {"secret": [secret], "issuer": ["GnuCash SE"], "algorithm": ["SHA1"], "digits": ["6"],
                          "period": ["30"]})
        self.assertTrue(setup.json["qr_svg"].startswith("<svg"), setup.json["qr_svg"][:40])
        self.assertEqual(setup.headers["cache-control"], "no-store")
        # Nothing is on until the app has shown that it has the secret.
        self.assertFalse(browser.call("GET", "/account/two-factor").json["enabled"])
        self.assertEqual(Browser().sign_in("bob").status, 201)
        APPS["bob"] = secret
        wrong = browser.call("POST", "/account/two-factor", {"code": wrong_code("bob")})
        self.assertEqual((wrong.status, wrong.code, wrong.json["field"]), (400, "two-factor.code-incorrect", "code"))
        # A recovery code proves nothing, and neither does a text.
        self.assertEqual(browser.call("POST", "/account/two-factor", {"code": "abcd-efgh-jkmn"}).code,
                         "two-factor.code-incorrect")
        on = browser.call("POST", "/account/two-factor", {"code": code_of("bob")})
        self.assertEqual(on.status, 200, on)
        self.assertEqual(set(on.json), {"enabled", "required", "since", "recovery_codes_left", "recovery_codes"})
        self.assertEqual((on.json["enabled"], on.json["recovery_codes_left"]), (True, 10))
        codes = on.json["recovery_codes"]
        SECRETS.update(codes)
        self.assertEqual(len(set(codes)), 10)
        for code in codes:
            self.assertRegex(code, r"^[a-z2-9]{4}-[a-z2-9]{4}-[a-z2-9]{4}$")
        # The browser that turned it on stays; the other one is signed out.
        self.assertEqual(browser.call("GET", "/session").status, 200)
        self.assertEqual(elsewhere.call("GET", "/session").code, "session.ended")
        now = browser.call("GET", "/account/two-factor").json
        self.assertEqual((now["enabled"], now["recovery_codes_left"]), (True, 10))
        self.assertNotIn("recovery_codes", now)
        # Neither the secret nor a recovery code is in the database.
        stored = GATEWAY.stored()
        self.assertNotIn(secret.encode(), stored)
        self.assertNotIn(base64.b32decode(secret), stored)
        for code in codes:
            self.assertNotIn(code.encode(), stored)
            self.assertNotIn(code.replace("-", "").encode(), stored)
        mine = [row for row in log_rows("two-factor.enabled") if row[2] == "bob"]
        self.assertEqual([(row[1], row[3], row[4]) for row in mine], [("bob", "{}", "browser")])
        # What is on is not begun again.
        again = browser.call("POST", "/account/two-factor/setup", {"password": PASSWORDS["bob"]})
        self.assertEqual((again.status, again.code), (409, "two-factor.already-on"))
        self.assertEqual(browser.call("POST", "/account/two-factor", {"code": code_of("bob")}).code,
                         "two-factor.already-on")

    def test_it_is_for_a_browser_and_never_for_a_key(self):
        token = GATEWAY.json("key", "add", "cia")["token"]
        SECRETS.add(token)
        for method, path, body in (("GET", "/account/two-factor", None),
                                   ("POST", "/account/two-factor/setup", {"password": PASSWORDS["cia"]}),
                                   ("POST", "/account/two-factor", {"code": "123456"}),
                                   ("POST", "/account/two-factor/recovery-codes",
                                    {"password": PASSWORDS["cia"], "code": "123456"}),
                                   ("POST", "/account/two-factor/removal",
                                    {"password": PASSWORDS["cia"], "code": "123456"})):
            refused = with_key(method, path, token, body)
            self.assertEqual((refused.status, refused.code), (403, "auth.forbidden"), (path, refused))
        browser = signed_in("cia")
        # A change comes from the server's own page, with the session's value.
        self.assertEqual(browser.call("POST", "/account/two-factor/setup", {"password": PASSWORDS["cia"]},
                                      csrf=False).code, "session.csrf")
        self.assertEqual(browser.call("POST", "/account/two-factor/setup", {"password": PASSWORDS["cia"]},
                                      origin=False).code, "request.origin")
        self.assertEqual(browser.call("PUT", "/account/two-factor", {"code": "123456"}).status, 405)
        self.assertEqual(browser.call("DELETE", "/account/two-factor").status, 405)
        self.assertEqual(browser.call("GET", "/account/two-factor/other").status, 404)
        self.assertEqual(Browser().call("GET", "/account/two-factor").status, 401)
        # With the factor on, the key gets in as before: it is not asked for
        # a code, and it was made by one who was signed in.
        enrol(browser, "cia")
        self.assertEqual(with_key("GET", "/session", token).json["user"], "cia")
        self.assertEqual(with_key("GET", f"/companies/{COMPANY['id']}", token).status, 200)

    def test_a_secret_that_is_asked_for_again_voids_the_one_before(self):
        browser = signed_in("moa")
        first = browser.call("POST", "/account/two-factor/setup", {"password": PASSWORDS["moa"]}).json["secret"]
        second = browser.call("POST", "/account/two-factor/setup", {"password": PASSWORDS["moa"]}).json["secret"]
        SECRETS.update((first, second))
        self.assertNotEqual(first, second)
        now = int(time.time()) // 30
        refused = browser.call("POST", "/account/two-factor", {"code": totp(first, now)})
        self.assertEqual(refused.code, "two-factor.code-incorrect")
        APPS["moa"] = second
        self.assertEqual(browser.call("POST", "/account/two-factor", {"code": code_of("moa")}).status, 200)


class SigningIn(unittest.TestCase):
    def test_the_password_alone_lets_nobody_in_and_a_code_is_taken_once(self):
        with_factor("dan")
        alone = Browser().sign_in("dan")
        self.assertEqual((alone.status, alone.code), (401, "auth.second-factor-required"))
        self.assertNotIn("set-cookie", alone.headers)
        # A wrong password is answered as for anyone, with or without a
        # code: only a right one is told that a code is needed.
        for code in (None, "123456"):
            wrong = Browser().sign_in("dan", "inte-dans-lösenord-alls", code)
            self.assertEqual((wrong.status, wrong.code), (401, "auth.credentials-invalid"))
        bad = Browser().sign_in("dan", code=wrong_code("dan"))
        self.assertEqual((bad.status, bad.code), (401, "auth.second-factor-invalid"))
        self.assertNotIn("set-cookie", bad.headers)
        failed = [row for row in log_rows("login.failed") if row[5] == bad.headers["x-request-id"]]
        self.assertEqual([(row[2], json.loads(row[3])) for row in failed], [("dan", {"second_factor": True})])
        # Neither text nor a code that is too long is one.
        self.assertEqual(Browser().sign_in("dan", code="not a code").code, "auth.second-factor-invalid")
        self.assertEqual(Browser().sign_in("dan", code="1" * 65).status, 400)
        code = code_of("dan")
        browser = Browser()
        right = browser.sign_in("dan", code=code)
        self.assertEqual(right.status, 201, right)
        self.assertNotIn("enrolment_required", right.json)
        self.assertEqual(browser.call("GET", f"/companies/{COMPANY['id']}").status, 200)
        # What was read over a shoulder is of no use.
        again = Browser().sign_in("dan", code=code)
        self.assertEqual((again.status, again.code), (401, "auth.second-factor-invalid"))
        # Spaces as an app shows them are not held against the code.
        spaced = code_of("dan")
        self.assertEqual(Browser().sign_in("dan", code=spaced[:3] + " " + spaced[3:]).status, 201)

    def test_a_code_for_a_user_without_the_factor_is_not_looked_at(self):
        answer = Browser().sign_in("eve", code="123456")
        self.assertEqual(answer.status, 201, answer)

    def test_a_recovery_code_signs_in_once(self):
        _, codes = with_factor("frank")
        first = Browser().sign_in("frank", code=codes[3])
        self.assertEqual(first.status, 201, first)
        used = [row for row in log_rows("two-factor.recovery-used") if row[2] == "frank"]
        self.assertEqual([(row[1], json.loads(row[3])) for row in used], [("frank", {"left": 9})])
        again = Browser().sign_in("frank", code=codes[3])
        self.assertEqual((again.status, again.code), (401, "auth.second-factor-invalid"))
        # In capitals and without the hyphens it is the same code.
        typed = codes[4].replace("-", "").upper()
        browser = Browser()
        self.assertEqual(browser.sign_in("frank", code=typed).status, 201)
        self.assertEqual(browser.call("GET", "/account/two-factor").json["recovery_codes_left"], 8)
        # Another user's code is none of Frank's.
        _, others = with_factor("gun")
        self.assertEqual(Browser().sign_in("frank", code=others[0]).code, "auth.second-factor-invalid")
        self.assertEqual(Browser().sign_in("gun", code=others[0]).status, 201)

    def test_codes_are_guessed_at_no_more_often_than_passwords(self):
        with_factor("hans")
        wrong = wrong_code("hans")
        for attempt in range(10):
            guessed = Browser().sign_in("hans", code=wrong)
            self.assertEqual((guessed.status, guessed.code), (401, "auth.second-factor-invalid"), attempt)
            # The right password without a code costs nothing, and forgets
            # nothing either: it is no way to more guesses.
            alone = Browser().sign_in("hans")
            self.assertEqual((alone.status, alone.code), (401, "auth.second-factor-required"), attempt)
        # Also the right code has to wait now.
        shut = Browser().sign_in("hans", code=code_of("hans"))
        self.assertEqual((shut.status, shut.code), (429, "auth.throttled"))
        self.assertGreater(int(shut.headers["retry-after"]), 0)
        failures = [row for row in log_rows("login.failed") if row[2] == "hans"]
        self.assertEqual(len(failures), 10)
        self.assertEqual(json.loads(failures[-1][3]), {"shut_out_for": 30, "second_factor": True})
        # The password is not what was wrong, and is not shut out: without
        # a code it is answered as before.
        self.assertEqual(Browser().sign_in("hans").code, "auth.second-factor-required")
        # Others sign in as before.
        self.assertEqual(Browser().sign_in("eve").status, 201)


class ChangingIt(unittest.TestCase):
    def test_new_recovery_codes_void_the_old_ones(self):
        browser, old = with_factor("ida")
        for body in ({"password": PASSWORDS["ida"]}, {"code": "123456"}, {}):
            self.assertEqual(browser.call("POST", "/account/two-factor/recovery-codes", body).status, 400)
        refused = browser.call("POST", "/account/two-factor/recovery-codes",
                               {"password": "inte-idas-lösenord-alls", "code": code_of("ida")})
        self.assertEqual((refused.status, refused.code), (400, "password.incorrect"))
        wrong = browser.call("POST", "/account/two-factor/recovery-codes",
                             {"password": PASSWORDS["ida"], "code": wrong_code("ida")})
        self.assertEqual((wrong.status, wrong.code, wrong.json["field"]), (400, "two-factor.code-incorrect", "code"))
        renewed = browser.call("POST", "/account/two-factor/recovery-codes",
                               {"password": PASSWORDS["ida"], "code": code_of("ida")})
        self.assertEqual(renewed.status, 200, renewed)
        new = renewed.json["recovery_codes"]
        SECRETS.update(new)
        self.assertEqual((len(new), renewed.json["recovery_codes_left"]), (10, 10))
        self.assertFalse(set(new) & set(old))
        self.assertEqual(Browser().sign_in("ida", code=old[0]).code, "auth.second-factor-invalid")
        self.assertEqual(Browser().sign_in("ida", code=new[0]).status, 201)
        self.assertEqual([row[1] for row in log_rows("two-factor.recovery-codes") if row[2] == "ida"], ["ida"])
        # A recovery code is a code here too, and is used up by it.
        self.assertEqual(browser.call("POST", "/account/two-factor/recovery-codes",
                                      {"password": PASSWORDS["ida"], "code": new[1]}).status, 200)

    def test_it_is_turned_off_with_the_password_and_a_code(self):
        browser, _ = with_factor("jon")
        refused = browser.call("POST", "/account/two-factor/removal",
                               {"password": PASSWORDS["jon"], "code": wrong_code("jon")})
        self.assertEqual((refused.status, refused.code), (400, "two-factor.code-incorrect"))
        self.assertTrue(browser.call("GET", "/account/two-factor").json["enabled"])
        off = browser.call("POST", "/account/two-factor/removal",
                           {"password": PASSWORDS["jon"], "code": code_of("jon")})
        self.assertEqual((off.status, off.body), (204, b""))
        self.assertEqual(browser.call("GET", "/account/two-factor").json, {"enabled": False, "required": False})
        # The browser stays signed in, and the password alone signs in.
        self.assertEqual(browser.call("GET", "/session").status, 200)
        del APPS["jon"]
        self.assertEqual(Browser().sign_in("jon").status, 201)
        self.assertEqual([row[1] for row in log_rows("two-factor.disabled") if row[2] == "jon"], ["jon"])
        again = browser.call("POST", "/account/two-factor/removal", {"password": PASSWORDS["jon"], "code": "123456"})
        self.assertEqual((again.status, again.code), (409, "two-factor.not-on"))
        again = browser.call("POST", "/account/two-factor/recovery-codes",
                             {"password": PASSWORDS["jon"], "code": "123456"})
        self.assertEqual((again.status, again.code), (409, "two-factor.not-on"))


class LostPhone(unittest.TestCase):
    def test_an_administrator_resets_the_factor_of_a_user(self):
        browser, _ = with_factor("kim")
        users = {user["username"]: user for user in ANNA.call("GET", "/users").json["items"]}
        self.assertTrue(users["kim"]["two_factor"])
        self.assertFalse(users["eve"]["two_factor"])
        # Not by anyone else, not with a key, and not from another site.
        self.assertEqual(signed_in("eve").call("DELETE", "/users/kim/two-factor").code, "auth.forbidden")
        token = GATEWAY.json("key", "add", "anna")["token"]
        SECRETS.add(token)
        self.assertEqual(with_key("DELETE", "/users/kim/two-factor", token).code, "auth.forbidden")
        self.assertEqual(ANNA.call("DELETE", "/users/kim/two-factor", csrf=False).code, "session.csrf")
        self.assertEqual(ANNA.call("GET", "/users/kim/two-factor").status, 405)
        self.assertTrue(browser.call("GET", "/account/two-factor").json["enabled"])
        reset = ANNA.call("DELETE", "/users/kim/two-factor")
        self.assertEqual(reset.status, 204, reset)
        # Whatever was signed in as Kim is signed out, and the password
        # alone signs in again.
        self.assertEqual(browser.call("GET", "/session").code, "session.ended")
        del APPS["kim"]
        again = signed_in("kim")
        self.assertEqual(again.call("GET", "/account/two-factor").json, {"enabled": False, "required": False})
        mine = [row for row in log_rows("two-factor.reset") if row[2] == "kim"]
        self.assertEqual([(row[1], row[4]) for row in mine], [("anna", "browser")])
        none = ANNA.call("DELETE", "/users/kim/two-factor")
        self.assertEqual((none.status, none.code), (409, "two-factor.not-on"))
        self.assertEqual(ANNA.call("DELETE", "/users/nobody-here/two-factor").status, 404)

    def test_the_operator_of_the_server_resets_it_too(self):
        with_factor("kim")
        code, out, error = GATEWAY.run("user", "reset-two-factor", "kim")
        self.assertEqual(code, 0, error)
        self.assertIn("kim signs in without a second factor now.", out)
        del APPS["kim"]
        self.assertEqual(Browser().sign_in("kim").status, 201)
        self.assertEqual([row[1] for row in log_rows("two-factor.reset") if row[2] == "kim"][-1], "cli:" + pwd.getpwuid(os.geteuid()).pw_name)
        code, out, error = GATEWAY.run("user", "reset-two-factor", "kim")
        self.assertNotEqual(code, 0)
        self.assertIn("two-factor.not-on", error)

    def test_a_link_to_choose_a_password_is_no_way_around_the_factor(self):
        with_factor("lea") if "lea" not in APPS else None
        link = GATEWAY.json("user", "link", "lea")["link"]
        token = token_of(link)
        new = "lea-har-valt-ett-nytt-långt-lösenord"
        SECRETS.update((token, new))
        chosen = Browser().call("POST", "/password-link", {"token": token, "password": new})
        self.assertEqual(chosen.status, 204, chosen)
        PASSWORDS["lea"] = new
        alone = Browser().sign_in("lea")
        self.assertEqual((alone.status, alone.code), (401, "auth.second-factor-required"))
        self.assertEqual(Browser().sign_in("lea", code=code_of("lea")).status, 201)


class ZRequired(unittest.TestCase):
    """An organisation that asks for the factor. After the others: while
    it is asked for, every user without one is limited."""

    @classmethod
    def setUpClass(cls):
        # The administrator who asks for it has one already; otherwise
        # they are the first to be limited.
        if "anna" not in APPS:
            enrol(ANNA, "anna")

    def tearDown(self):
        ANNA.call("PUT", "/sign-in-settings", {"two_factor_required": False})

    def test_it_is_the_administrators_to_ask_for(self):
        self.assertEqual(ANNA.call("GET", "/sign-in-settings").json, {"two_factor_required": False})
        eve = signed_in("eve")
        self.assertEqual(eve.call("GET", "/sign-in-settings").code, "auth.forbidden")
        self.assertEqual(eve.call("PUT", "/sign-in-settings", {"two_factor_required": True}).code, "auth.forbidden")
        token = GATEWAY.json("key", "add", "anna")["token"]
        SECRETS.add(token)
        # A key reads it and does not change it.
        self.assertEqual(with_key("GET", "/sign-in-settings", token).status, 200)
        self.assertEqual(with_key("PUT", "/sign-in-settings", token, {"two_factor_required": True}).code,
                         "auth.forbidden")
        for body in ({}, {"two_factor_required": "yes"}, {"two_factor_required": True, "more": 1}):
            self.assertEqual(ANNA.call("PUT", "/sign-in-settings", body).status, 400, body)
        self.assertEqual(ANNA.call("POST", "/sign-in-settings", {"two_factor_required": True}).status, 405)
        self.assertEqual(ANNA.call("GET", "/sign-in-settings").json, {"two_factor_required": False})
        on = ANNA.call("PUT", "/sign-in-settings", {"two_factor_required": True})
        self.assertEqual((on.status, on.json), (200, {"two_factor_required": True}))
        changed = log_rows("sign-in.settings-changed")
        self.assertEqual((changed[-1][1], json.loads(changed[-1][3])), ("anna", {"two_factor_required": True}))

    def test_a_session_without_the_factor_reaches_only_where_it_is_turned_on(self):
        before = signed_in("eve")
        token = GATEWAY.json("key", "add", "eve")["token"]
        SECRETS.add(token)
        stream = before.events(COMPANY)
        self.assertEqual(stream.status, 200)
        self.assertEqual(ANNA.call("PUT", "/sign-in-settings", {"two_factor_required": True}).status, 200)
        # It holds for the session that was there already,
        limited = before.call("GET", f"/companies/{COMPANY['id']}")
        self.assertEqual((limited.status, limited.code), (403, "two-factor.enrolment-required"))
        # and what it listened to, it listens to no more.
        began = time.monotonic()
        while stream.next() is not None:
            self.assertLess(time.monotonic() - began, 20)
        stream.close()
        # and for one that is begun now.
        browser = Browser()
        answer = browser.sign_in("eve")
        self.assertEqual(answer.status, 201, answer)
        self.assertIs(answer.json["enrolment_required"], True)
        self.assertIs(browser.call("GET", "/session").json["enrolment_required"], True)
        for method, path, body in (("GET", "/companies", None),
                                   ("GET", f"/companies/{COMPANY['id']}/accounts", None),
                                   ("GET", f"/companies/{COMPANY['id']}/events", None),
                                   ("GET", "/account/sessions", None),
                                   ("GET", "/account/api-keys", None),
                                   ("POST", "/account/api-keys", {"name": "Ett skript"}),
                                   ("PUT", "/account/password",
                                    {"current_password": PASSWORDS["eve"], "new_password": PASSWORDS["eve"] + "!"}),
                                   # It lets no program in either: that would be a way around.
                                   ("GET", "/device-codes/BCDF-GHJK", None),
                                   ("POST", "/device-codes/BCDF-GHJK/approval", {"approved": True}),
                                   ("GET", "/users", None)):
            refused = browser.call(method, path, body)
            self.assertEqual((refused.status, refused.code), (403, "two-factor.enrolment-required"), (path, refused))
        self.assertEqual(browser.call("GET", "/server").status, 200)
        self.assertEqual(browser.call("GET", "/account/two-factor").json, {"enabled": False, "required": True})
        # A key is not a person at a keyboard: it goes on as before.
        self.assertEqual(with_key("GET", f"/companies/{COMPANY['id']}", token).status, 200)
        # One who has the factor is not limited.
        self.assertNotIn("enrolment_required", ANNA.call("GET", "/session").json)
        self.assertEqual(ANNA.call("GET", "/companies").status, 200)
        # With the factor on, the session is one like any other,
        enrol(browser, "eve")
        self.assertNotIn("enrolment_required", browser.call("GET", "/session").json)
        self.assertEqual(browser.call("GET", f"/companies/{COMPANY['id']}/accounts").status, 200)
        # and it cannot be turned off while it is asked for. A recovery
        # code that came with the request is not used up by the refusal.
        left = browser.call("GET", "/account/two-factor").json["recovery_codes_left"]
        refused = browser.call("POST", "/account/two-factor/removal",
                               {"password": PASSWORDS["eve"], "code": code_of("eve")})
        self.assertEqual((refused.status, refused.code), (403, "two-factor.required"))
        self.assertEqual(browser.call("GET", "/account/two-factor").json["recovery_codes_left"], left)
        self.assertTrue(browser.call("GET", "/account/two-factor").json["enabled"])
        # Signing out is always there.
        other = Browser()
        self.assertIs(other.sign_in("jon").json["enrolment_required"], True)
        self.assertEqual(other.call("DELETE", "/session").status, 204)
        # When it is asked for no more, nobody is limited.
        third = Browser()
        third.sign_in("jon")
        self.assertEqual(third.call("GET", "/companies").code, "two-factor.enrolment-required")
        self.assertEqual(ANNA.call("PUT", "/sign-in-settings", {"two_factor_required": False}).status, 200)
        self.assertEqual(third.call("GET", "/companies").status, 200)
        self.assertNotIn("enrolment_required", third.call("GET", "/session").json)


class ZzNothingSecretIsLogged(unittest.TestCase):
    """Run last: by then the others have used their secrets."""

    def test_no_secret_code_or_recovery_code_is_in_any_log(self):
        self.assertGreater(len(SECRETS), 60)
        with GATEWAY.log_lock:
            written = "\n".join(json.dumps(entry, ensure_ascii=False) for entry in GATEWAY.log)
        self.assertIn("/api/v1/account/two-factor", written)
        audit = json.dumps(log_rows(), ensure_ascii=False)
        self.assertIn("two-factor.enabled", audit)
        stored = GATEWAY.stored()
        for secret in SECRETS:
            self.assertNotIn(secret, written)
            self.assertNotIn(secret, audit)
        for secret in APPS.values():
            self.assertNotIn(secret.encode(), stored)
            self.assertNotIn(base64.b32decode(secret + "=" * (-len(secret) % 8)), stored)


if __name__ == "__main__":
    BINARY, BOOK_HOST = sys.argv[1], sys.argv[2]
    del sys.argv[1:3]
    unittest.main()
