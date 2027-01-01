#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""What the gateway answers out of its own database: the caller's own
account (password, sessions, keys), the users, the members of a company,
new companies and the log.

    test-admin.py PATH/TO/gcse-gateway PATH/TO/gcse-server PATH/TO/gcse

Only Python's standard library.
"""

import http.client
import json
import os
import re
import subprocess
import sys
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "server", "test"))
from gateway import Browser, Gateway, audit_rows, token_of  # noqa: E402
from bookhost import LANGUAGE, EventStream  # noqa: E402

BINARY = ""
BOOK_HOST = ""
CLI = ""

PASSWORDS = {
    "anna": "anna-är-administratör-här",
    "bob": "bobs-egna-långa-lösenord",
    "cia": "cia-sköter-beta-ab-själv",
    "dan": "dan-byter-snart-lösenord",
    "eli": "eli-blir-avstängd-senare",
}
SECRETS = set(PASSWORDS.values())

GATEWAY = None
PORT = 0
A = None
B = None
KEYS = {}

ADMINISTRATOR = 26  # Those of its administrator: all, its members and its mail.


def browser():
    return Browser(PORT, SECRETS)


def signed_in(username, password=None):
    one = browser()
    answer = one.sign_in(username, password or PASSWORDS[username])
    assert answer.status == 201, answer
    return one


def with_key(method, path, key, body=None):
    """A request as a program with a key sends it."""
    return Browser(PORT, SECRETS).call(method, path, body, origin=False,
                                       headers={"Authorization": "Bearer " + KEYS.get(key, key)})


def ended(stream, within=1.0):
    """Whether the stream ends within so long."""
    began = time.monotonic()
    while stream.next() is not None:
        if time.monotonic() - began > within:
            return False
    return time.monotonic() - began <= within


def setUpModule():
    global GATEWAY, PORT, A, B
    gateway = GATEWAY = Gateway(BINARY)
    gateway.settings.update({"server-binary": BOOK_HOST, "listen": "127.0.0.1:0"})
    gateway.book_hosts = {"first-backoff-ms": 100}
    gateway.write_config()
    gateway.init()
    links = {"anna": gateway.json("user", "add", "anna", "--display-name", "Anna Berg", "--admin")["link"]}
    for name in ("bob", "cia", "dan", "eli"):
        links[name] = gateway.json("user", "add", name)["link"]
    A = gateway.json("company", "add", "--name", "Alfa AB", "--administrator", "anna", "--language", LANGUAGE)
    B = gateway.json("company", "add", "--name", "Beta AB", "--administrator", "cia", "--language", LANGUAGE)
    for name in ("bob", "dan", "eli"):
        gateway.json("member", "set", A["id"], name, "reader")
    KEYS.update({
        "anna": gateway.json("key", "add", "anna")["token"],
        # A key of Anna's that reaches one company, and only to read.
        "narrow": gateway.json("key", "add", "anna", "--company", A["id"], "--role", "reader")["token"],
        "bob": gateway.json("key", "add", "bob")["token"],
    })
    SECRETS.update(KEYS.values())
    ready = gateway.start()
    PORT = int(ready["url"].rsplit(":", 1)[1])
    for company in (A, B):
        gateway.wait_state(company["id"], "ready", timeout=120)
    for name, link in links.items():
        token = token_of(link)
        SECRETS.add(token)
        chosen = browser().call("POST", "/password-link", {"token": token, "password": PASSWORDS[name]})
        assert chosen.status == 204, chosen


def tearDownModule():
    GATEWAY.close()


class OwnPassword(unittest.TestCase):
    def test_a_new_password_is_chosen_with_the_old_one_and_begins_the_session_anew(self):
        one = signed_in("dan")
        other = signed_in("dan")
        stream = other.events(A)
        self.addCleanup(stream.close)
        self.assertIn("id", stream.next())
        new = "dan-har-bytt-till-det-här"
        SECRETS.add(new)
        good = {"current_password": PASSWORDS["dan"], "new_password": new}

        refused = one.call("PUT", "/account/password", {**good, "current_password": "inte-dans-lösenord"})
        self.assertEqual((refused.status, refused.code, refused.json.get("field")),
                         (400, "password.incorrect", "current_password"))
        refused = one.call("PUT", "/account/password", {**good, "new_password": "för kort"})
        self.assertEqual((refused.status, refused.code, refused.json.get("field")),
                         (400, "password.unacceptable", "new_password"))
        for body in ({"new_password": new}, {"current_password": PASSWORDS["dan"]}, {**good, "username": "anna"}, []):
            self.assertEqual(one.call("PUT", "/account/password", body).status, 400, body)
        self.assertEqual(one.call("PUT", "/account/password", good, csrf=False).code, "session.csrf")
        self.assertEqual(one.call("PUT", "/account/password", good, origin=False).code, "request.origin")
        self.assertEqual(one.call("GET", "/account/password").status, 405)
        # None of that changed anything.
        self.assertEqual(one.call("GET", "/session").status, 200)
        self.assertEqual(other.call("GET", "/session").status, 200)

        before = (one.cookie, one.csrf)
        changed = one.call("PUT", "/account/password", good)
        self.assertEqual(changed.status, 200, changed)
        self.assertEqual((changed.json["user"], changed.json["login"]), ("dan", "browser"))
        # The session goes on under another id, with another value to
        # send; the old cookie is nobody's.
        cookie = changed.headers["set-cookie"].split(";")[0]
        self.assertRegex(cookie, rf"^gcse_session_{PORT}=[0-9a-f]{{64}}$")
        self.assertNotEqual(cookie, before[0])
        self.assertNotEqual(changed.json["csrf_token"], before[1])
        SECRETS.update((cookie.split("=")[1], changed.json["csrf_token"]))
        refused = one.call("GET", "/session")
        self.assertEqual((refused.status, refused.code), (401, "session.ended"))
        one.cookie, one.csrf = cookie, changed.json["csrf_token"]
        self.assertEqual(one.call("GET", "/session").json["csrf_token"], one.csrf)
        # What else the old password had let in is let in no more.
        self.assertEqual(other.call("GET", "/session").status, 401)
        self.assertTrue(ended(stream))
        self.assertEqual(browser().sign_in("dan", PASSWORDS["dan"]).status, 401)
        self.assertEqual(browser().sign_in("dan", new).status, 201)
        rows = [row for row in audit_rows(GATEWAY, "password.changed") if row[5] == changed.headers["x-request-id"]]
        self.assertEqual([(row[1], row[2], row[4]) for row in rows], [("dan", "dan", "browser")])
        self.assertNotIn(new.encode(), GATEWAY.stored())

    def test_a_key_changes_no_password(self):
        refused = with_key("PUT", "/account/password", "bob",
                           {"current_password": PASSWORDS["bob"], "new_password": "ett-nytt-långt-lösenord"})
        self.assertEqual((refused.status, refused.code), (403, "auth.forbidden"))
        self.assertEqual(browser().sign_in("bob", PASSWORDS["bob"]).status, 201)


class OwnSessions(unittest.TestCase):
    def test_the_sessions_are_listed_and_ended_one_by_one(self):
        one = signed_in("cia")
        other = signed_in("cia")
        listed = one.call("GET", "/account/sessions")
        self.assertEqual(listed.status, 200, listed)
        mine = listed.json["items"]
        self.assertGreaterEqual(len(mine), 2)
        self.assertEqual([session["current"] for session in mine].count(True), 1)
        for session in mine:
            self.assertLessEqual({"id", "created_at", "last_seen_at", "expires_at", "current"}, set(session))
            self.assertRegex(session["id"], r"^[0-9a-f]{16}$")
            # The name of a session is not what opens it.
            self.assertNotIn(session["id"], one.cookie + other.cookie)
        own = next(session for session in mine if session["current"])
        others = next(session for session in other.call("GET", "/account/sessions").json["items"] if session["current"])
        self.assertNotEqual(own["id"], others["id"])

        stream = other.events(B)
        self.addCleanup(stream.close)
        self.assertIn("id", stream.next())
        # Somebody else's session is not there to end,
        bobs = signed_in("bob")
        bobs_own = next(s for s in bobs.call("GET", "/account/sessions").json["items"] if s["current"])
        refused = one.call("DELETE", f"/account/sessions/{bobs_own['id']}")
        self.assertEqual((refused.status, refused.code), (404, "session.not-found"))
        self.assertEqual(bobs.call("GET", "/session").status, 200)
        self.assertEqual(one.call("DELETE", "/account/sessions/0000000000000000").status, 404)
        self.assertEqual(one.call("DELETE", f"/account/sessions/{others['id']}", csrf=False).status, 403)
        # but one's own other session is.
        gone = one.call("DELETE", f"/account/sessions/{others['id']}")
        self.assertEqual(gone.status, 204, gone)
        self.assertNotIn("set-cookie", gone.headers)
        self.assertEqual(other.call("GET", "/session").status, 401)
        self.assertTrue(ended(stream))
        self.assertEqual(one.call("GET", "/session").status, 200)
        # Ending the session one is in is signing out.
        gone = one.call("DELETE", f"/account/sessions/{own['id']}")
        self.assertEqual(gone.status, 204)
        self.assertIn("Max-Age=0", gone.headers["set-cookie"])
        self.assertEqual(one.call("GET", "/session").status, 401)

    def test_a_key_is_no_session(self):
        for method, path in (("GET", "/account/sessions"), ("DELETE", "/account/sessions/0000000000000000")):
            refused = with_key(method, path, "bob")
            self.assertEqual((refused.status, refused.code), (403, "auth.forbidden"), path)


class OwnKeys(unittest.TestCase):
    def test_a_key_is_made_shown_once_and_revoked(self):
        bob = signed_in("bob")
        made = bob.call("POST", "/account/api-keys", {"name": "Löneprogrammet", "company": A["id"], "role": "reader",
                                                       "expires_at": "2099-01-31T00:00:00Z"})
        self.assertEqual(made.status, 201, made)
        key = made.json
        SECRETS.add(key["token"])
        self.assertRegex(key["token"], r"^gcse_[0-9a-f]{16}_[0-9a-f]{64}$")
        self.assertEqual((key["name"], key["company"], key["role"], key["expires_at"], key["revoked"]),
                         ("Löneprogrammet", A["id"], "reader", "2099-01-31T00:00:00Z", False))
        self.assertNotIn(key["token"].encode(), GATEWAY.stored())
        listed = bob.call("GET", "/account/api-keys").json["items"]
        mine = next(one for one in listed if one["id"] == key["id"])
        self.assertNotIn("token", mine)
        self.assertNotIn("last_used_at", mine)
        # The key is Bob, in that company, to read.
        seen = with_key("GET", "/companies", key["token"]).json["items"]
        self.assertEqual([(one["id"], one["role"]) for one in seen], [(A["id"], "reader")])
        self.assertIn("last_used_at", next(one for one in bob.call("GET", "/account/api-keys").json["items"]
                                           if one["id"] == key["id"]))
        # With a key that is its owner whole the keys are read, and that is
        # all; one that is for a company or a role is not told of the others.
        self.assertEqual(with_key("GET", "/account/api-keys", "bob").status, 200)
        self.assertEqual(with_key("GET", "/account/api-keys", key["token"]).status, 403)
        for method, path, body in (("POST", "/account/api-keys", {"name": "En till"}),
                                   ("DELETE", f"/account/api-keys/{key['id']}", None)):
            refused = with_key(method, path, key["token"], body)
            self.assertEqual((refused.status, refused.code), (403, "auth.forbidden"), path)
        # Another user's key is not there to revoke.
        cia = signed_in("cia")
        refused = cia.call("DELETE", f"/account/api-keys/{key['id']}")
        self.assertEqual((refused.status, refused.code), (404, "key.not-found"))
        self.assertEqual(bob.call("DELETE", f"/account/api-keys/{key['id']}", csrf=False).status, 403)
        self.assertEqual(with_key("GET", "/session", key["token"]).status, 200)
        self.assertEqual(bob.call("DELETE", f"/account/api-keys/{key['id']}").status, 204)
        self.assertEqual(with_key("GET", "/session", key["token"]).status, 401)
        self.assertEqual(bob.call("DELETE", f"/account/api-keys/{key['id']}").status, 404)
        self.assertTrue(next(one for one in bob.call("GET", "/account/api-keys").json["items"]
                             if one["id"] == key["id"])["revoked"])
        actions = [row[0] for row in audit_rows(GATEWAY) if row[2] == key["id"]]
        self.assertEqual(actions, ["key.created", "key.revoked"])

    def test_a_key_is_for_what_its_owner_reaches(self):
        bob = signed_in("bob")
        refused = bob.call("POST", "/account/api-keys", {"name": "Fel företag", "company": B["id"]})
        self.assertEqual((refused.status, refused.code), (404, "company.not-found"))
        refused = bob.call("POST", "/account/api-keys", {"name": "Fel roll", "role": "owner"})
        self.assertEqual((refused.status, refused.code), (400, "member.role-unknown"))
        for when in ("i morgon", "2099-02-31T00:00:00Z", "2099-01-31", "2000-01-01T00:00:00Z"):
            refused = bob.call("POST", "/account/api-keys", {"name": "Fel tid", "expires_at": when})
            self.assertEqual((refused.status, refused.code), (400, "key.expiry-invalid"), when)
        for body in ({}, {"name": ""}, {"name": "x" * 101}, {"name": "A", "token": "gcse_x"}, {"name": 7}):
            self.assertEqual(bob.call("POST", "/account/api-keys", body).status, 400, body)
        # A key that may do more than its owner may do no more than they.
        made = bob.call("POST", "/account/api-keys", {"name": "Högt tak", "role": "administrator"})
        self.assertEqual(made.status, 201, made)
        SECRETS.add(made.json["token"])
        seen = with_key("GET", "/companies", made.json["token"]).json["items"]
        self.assertEqual([(one["id"], one["role"]) for one in seen], [(A["id"], "reader")])
        self.assertNotIn("vouchers.write", seen[0]["permissions"])
        self.assertNotIn("members.manage", seen[0]["permissions"])


class Users(unittest.TestCase):
    def test_only_an_administrator_of_the_organisation_sees_to_the_users(self):
        bob = signed_in("bob")
        cia = signed_in("cia")  # The administrator of a company is not one of the organisation.
        for who in (bob, cia):
            for method, path, body in (("GET", "/users", None), ("POST", "/users", {"username": "mallory"}),
                                       ("GET", "/users/anna", None), ("PATCH", "/users/anna", {"disabled": True}),
                                       ("POST", "/users/anna/password-link", None)):
                refused = who.call(method, path, body)
                self.assertEqual((refused.status, refused.code), (403, "auth.forbidden"), path)
        self.assertEqual(with_key("GET", "/users", "bob").status, 403)
        # A key of an administrator's that is for one company is for that
        # company, and for nothing that belongs to none.
        self.assertEqual(with_key("GET", "/users", "narrow").status, 403)
        self.assertEqual(with_key("GET", "/session", "narrow").json["permissions"], [])
        self.assertEqual(with_key("GET", "/session", "anna").json["permissions"],
                         ["users.manage", "companies.create", "audit.read", "mail.manage"])
        self.assertEqual(with_key("GET", "/users", "anna").status, 200)
        self.assertIsNone(GATEWAY.json("user", "list")["items"][-1].get("mallory"))
        self.assertNotIn("mallory", [user["username"] for user in GATEWAY.json("user", "list")["items"]])

    def test_a_user_is_added_with_a_link_that_only_they_use(self):
        anna = signed_in("anna")
        made = anna.call("POST", "/users", {"username": "fia", "display_name": "Fia Falk"})
        self.assertEqual(made.status, 201, made)
        self.assertEqual(set(made.json), {"user", "link"})
        user, link = made.json["user"], made.json["link"]
        self.assertEqual((user["username"], user["display_name"], user["state"], user["administrator"]),
                         ("fia", "Fia Falk", "invited", False))
        self.assertTrue(link["url"].startswith(GATEWAY.public_url + "/#set-password="), link)
        self.assertRegex(link["expires_at"], r"^20\d\d-\d\d-\d\dT\d\d:\d\d:\d\dZ$")
        token = token_of(link["url"])
        password = "fia-väljer-sitt-eget-lösenord"
        SECRETS.update((token, password))
        self.assertNotIn(token.encode(), GATEWAY.stored())
        self.assertEqual(browser().call("POST", "/password-link", {"token": token, "password": password}).status, 204)
        self.assertEqual(browser().sign_in("fia", password).status, 201)
        listed = {one["username"]: one for one in anna.call("GET", "/users").json["items"]}
        self.assertEqual(listed["fia"]["state"], "active")
        self.assertIn("last_login_at", listed["fia"])
        self.assertNotIn("link", listed["fia"])
        self.assertEqual(anna.call("GET", "/users/fia").json["display_name"], "Fia Falk")

        refused = anna.call("POST", "/users", {"username": "fia"})
        self.assertEqual((refused.status, refused.code), (409, "user.exists"))
        for name in ("Fia", "x", "fia falk", "../fia", "a" * 65):
            refused = anna.call("POST", "/users", {"username": name})
            self.assertEqual((refused.status, refused.code), (400, "user.name-invalid"), name)
        for body in ({}, {"username": 7}, {"username": "gun", "password": "x" * 12}, {"username": "gun", "administrator": "yes"}):
            self.assertEqual(anna.call("POST", "/users", body).status, 400, body)
        self.assertEqual(anna.call("POST", "/users", {"username": "gun"}, csrf=False).status, 403)
        self.assertEqual(anna.call("GET", "/users/nobody").status, 404)
        # A user of the organisation's own is never taken away.
        refused = anna.call("DELETE", "/users/fia")
        self.assertEqual((refused.status, refused.code), (409, "user.home"))
        self.assertEqual(anna.call("GET", "/users/fia").status, 200)

        # A new link for one who has forgotten: the password holds until
        # the link is used, and the link before it is good no more.
        first = anna.call("POST", "/users/fia/password-link")
        self.assertEqual(first.status, 201, first)
        second = anna.call("POST", "/users/fia/password-link").json
        SECRETS.update((token_of(first.json["url"]), token_of(second["url"])))
        self.assertEqual(browser().sign_in("fia", password).status, 201)
        again = "fia-har-valt-ett-nytt-lösenord"
        SECRETS.add(again)
        refused = browser().call("POST", "/password-link", {"token": token_of(first.json["url"]), "password": again})
        self.assertEqual(refused.code, "link.invalid")
        self.assertEqual(browser().call("POST", "/password-link",
                                        {"token": token_of(second["url"]), "password": again}).status, 204)
        self.assertEqual(browser().sign_in("fia", again).status, 201)
        self.assertEqual(anna.call("POST", "/users/nobody/password-link").status, 404)
        # A key changes no password: not by a link either, for its owner or
        # for anyone else. A new user it may add.
        for name in ("fia", "anna"):
            refused = with_key("POST", f"/users/{name}/password-link", "anna")
            self.assertEqual((refused.status, refused.code), (403, "auth.forbidden"), name)
        self.assertEqual(browser().sign_in("fia", again).status, 201)
        added = with_key("POST", "/users", "anna", {"username": "greta"})
        self.assertEqual(added.status, 201, added)
        SECRETS.add(token_of(added.json["link"]["url"]))
        actions = [row[0] for row in audit_rows(GATEWAY) if row[2] == "fia" and row[1] == "anna"]
        self.assertEqual(actions, ["user.created", "link.created", "link.created", "link.created"])

    def test_a_user_is_shut_out_at_once_and_the_last_administrator_stays(self):
        anna = signed_in("anna")
        eli = signed_in("eli")
        stream = eli.events(A)
        self.addCleanup(stream.close)
        self.assertIn("id", stream.next())
        changed = anna.call("PATCH", "/users/eli", {"display_name": "Eli Ek", "disabled": True})
        self.assertEqual(changed.status, 200, changed)
        self.assertEqual((changed.json["display_name"], changed.json["state"]), ("Eli Ek", "disabled"))
        self.assertTrue(ended(stream))
        self.assertEqual(eli.call("GET", "/session").status, 401)
        self.assertEqual(browser().sign_in("eli", PASSWORDS["eli"]).status, 401)
        refused = anna.call("POST", "/users/eli/password-link")
        self.assertEqual((refused.status, refused.code), (409, "user.disabled"))
        # Let in again, with the password they had.
        self.assertEqual(anna.call("PATCH", "/users/eli", {"disabled": False}).json["state"], "active")
        self.assertEqual(browser().sign_in("eli", PASSWORDS["eli"]).status, 201)

        for change in ({"disabled": True}, {"administrator": False}):
            refused = anna.call("PATCH", "/users/anna", change)
            self.assertEqual((refused.status, refused.code), (409, "user.last-administrator"), change)
        self.assertEqual(anna.call("PATCH", "/users/eli", {"administrator": True}).json["administrator"], True)
        self.assertEqual(signed_in("eli").call("GET", "/users").status, 200)
        self.assertEqual(anna.call("PATCH", "/users/eli", {"administrator": False}).json["administrator"], False)
        for body in ({"username": "eli2"}, {"disabled": "yes"}, {"display_name": "x" * 201}, []):
            self.assertEqual(anna.call("PATCH", "/users/eli", body).status, 400, body)
        self.assertEqual(anna.call("PATCH", "/users/nobody", {"disabled": True}).status, 404)


class Members(unittest.TestCase):
    def test_the_administrator_of_a_company_sees_to_its_members(self):
        cia = signed_in("cia")
        listed = cia.call("GET", f"/companies/{B['id']}/members")
        self.assertEqual(listed.status, 200, listed)
        self.assertEqual([(one["username"], one["role"]) for one in listed.json["items"]], [("cia", "administrator")])
        self.assertEqual(set(listed.json["items"][0]), {"username", "display_name", "role", "created_at"})
        # What she may do in her company says so.
        mine = cia.call("GET", "/companies").json["items"]
        self.assertEqual([(one["name"], len(one["permissions"])) for one in mine], [("Beta AB", ADMINISTRATOR)])
        self.assertIn("members.manage", mine[0]["permissions"])

        bob = signed_in("bob")
        self.assertEqual(bob.call("GET", "/companies").json["items"][0]["name"], "Alfa AB")
        self.assertEqual(len(bob.call("GET", "/companies").json["items"]), 1)
        set_ = cia.call("PUT", f"/companies/{B['id']}/members/bob", {"role": "clerk"})
        self.assertEqual(set_.status, 200, set_)
        self.assertEqual((set_.json["username"], set_.json["role"]), ("bob", "clerk"))
        self.assertEqual({one["name"]: one["role"] for one in bob.call("GET", "/companies").json["items"]},
                         {"Alfa AB": "reader", "Beta AB": "clerk"})
        stream = bob.events(B)
        self.addCleanup(stream.close)
        self.assertIn("id", stream.next())
        self.assertEqual(cia.call("PUT", f"/companies/{B['id']}/members/bob", {"role": "reader"}).json["role"], "reader")

        refused = cia.call("PUT", f"/companies/{B['id']}/members/bob", {"role": "owner"})
        self.assertEqual((refused.status, refused.code), (400, "member.role-unknown"))
        refused = cia.call("PUT", f"/companies/{B['id']}/members/nobody", {"role": "reader"})
        self.assertEqual((refused.status, refused.code), (404, "user.not-found"))
        for body in ({}, {"role": 1}, {"role": "reader", "username": "anna"}):
            self.assertEqual(cia.call("PUT", f"/companies/{B['id']}/members/bob", body).status, 400, body)
        self.assertEqual(cia.call("PUT", f"/companies/{B['id']}/members/bob", {"role": "clerk"}, csrf=False).status, 403)
        self.assertEqual(cia.call("POST", f"/companies/{B['id']}/members", {"role": "clerk"}).status, 405)

        # Taken out, Bob is out at once.
        gone = cia.call("DELETE", f"/companies/{B['id']}/members/bob")
        self.assertEqual(gone.status, 204, gone)
        self.assertTrue(ended(stream))
        self.assertEqual(bob.call("GET", f"/companies/{B['id']}/accounts").status, 404)
        refused = cia.call("DELETE", f"/companies/{B['id']}/members/bob")
        self.assertEqual((refused.status, refused.code), (404, "member.not-found"))
        actions = [(row[0], row[1]) for row in audit_rows(GATEWAY) if row[2] == "bob" and row[6] == B["id"]]
        self.assertEqual(actions, [("member.set", "cia"), ("member.set", "cia"), ("member.removed", "cia")])

    def test_who_is_no_administrator_of_the_company_does_not(self):
        cia = signed_in("cia")
        bob = signed_in("bob")
        # A company that one has no role in does not exist, also here.
        for method, path, body in (("GET", "/members", None), ("PUT", "/members/cia", {"role": "administrator"}),
                                   ("DELETE", "/members/anna", None)):
            refused = cia.call(method, f"/companies/{A['id']}{path}", body)
            self.assertEqual((refused.status, refused.code), (404, "company.not-found"), path)
            refused = cia.call(method, f"/companies/{'0' * 32}{path}", body)
            self.assertEqual((refused.status, refused.code), (404, "company.not-found"), path)
            # One who reads in the company is told that it is not for them.
            refused = bob.call(method, f"/companies/{A['id']}{path}", body)
            self.assertEqual((refused.status, refused.code), (403, "auth.forbidden"), path)
            refused = with_key(method, f"/companies/{A['id']}{path}", "narrow", body)
            self.assertEqual((refused.status, refused.code), (403, "auth.forbidden"), path)
        self.assertEqual([one["username"] for one in GATEWAY.json("member", "list", A["id"])["items"]].count("cia"), 0)

    def test_an_administrator_of_the_organisation_sees_to_every_company_and_is_in_none_unasked(self):
        anna = signed_in("anna")
        self.assertEqual([one["name"] for one in anna.call("GET", "/companies").json["items"]], ["Alfa AB"])
        # The books of a company that she has no role in are not hers to read,
        self.assertEqual(anna.call("GET", f"/companies/{B['id']}/accounts").status, 404)
        # but its members are hers to see to, herself among them; that she
        # did is in the log.
        self.assertEqual(anna.call("GET", f"/companies/{B['id']}/members").status, 200)
        given = anna.call("PUT", f"/companies/{B['id']}/members/anna", {"role": "reader"})
        self.assertEqual(given.status, 200, given)
        self.assertEqual(anna.call("GET", f"/companies/{B['id']}/accounts").status, 200)
        rows = [row for row in audit_rows(GATEWAY, "member.set") if row[5] == given.headers["x-request-id"]]
        self.assertEqual([(row[1], row[2], row[6]) for row in rows], [("anna", "anna", B["id"])])
        self.assertEqual(anna.call("DELETE", f"/companies/{B['id']}/members/anna").status, 204)
        self.assertEqual(anna.call("GET", f"/companies/{B['id']}/accounts").status, 404)
        self.assertEqual(anna.call("GET", f"/companies/{'0' * 32}/members").status, 404)

    def test_an_administrator_of_the_organisation_is_told_of_every_company(self):
        anna = signed_in("anna")
        mine = anna.call("GET", "/companies").json["items"]
        every = anna.call("GET", "/companies?all=true")
        self.assertEqual(every.status, 200, every)
        names = [one["name"] for one in every.json["items"]]
        self.assertEqual(names, sorted(names))
        self.assertLessEqual({"Alfa AB", "Beta AB"}, set(names))
        by_name = {one["name"]: one for one in every.json["items"]}
        # Her own as she reaches it; the other without a role, and with
        # nothing but its members for her to see to.
        self.assertEqual(by_name["Alfa AB"], next(one for one in mine if one["name"] == "Alfa AB"))
        self.assertNotIn("role", by_name["Beta AB"])
        self.assertEqual(by_name["Beta AB"]["permissions"], ["members.manage"])
        self.assertEqual(anna.call("GET", "/companies?all=false").json["items"], mine)
        self.assertEqual(anna.call("GET", "/companies?all=yes").status, 400)
        # Nobody else is told of a company that they have no role in.
        for who in (signed_in("cia"), signed_in("bob")):
            refused = who.call("GET", "/companies?all=true")
            self.assertEqual((refused.status, refused.code), (403, "auth.forbidden"))
        self.assertEqual(with_key("GET", "/companies?all=true", "narrow").status, 403)
        self.assertEqual(with_key("GET", "/companies?all=true", "anna").status, 200)

    def test_the_members_are_the_gateways_and_never_the_book_hosts(self):
        routes = subprocess.run([BOOK_HOST, "routes"], capture_output=True, text=True, timeout=60)
        self.assertEqual(routes.returncode, 0, routes.stderr)
        self.assertIn("/companies/{company}/accounts", routes.stdout)
        self.assertNotIn("/members", routes.stdout)


class NewCompanies(unittest.TestCase):
    def test_a_company_is_made_with_its_chart_and_is_its_makers(self):
        anna = signed_in("anna")
        wanted = {"name": "Gamma Handel", "organisation_number": "556000-0003", "chart": "bas-2026-ef",
                  "language": LANGUAGE}
        made = anna.call("POST", "/companies", wanted, headers={"Idempotency-Key": "gamma-handel-1"})
        self.assertEqual(made.status, 201, made)
        company = made.json
        self.assertEqual(set(company), {"id", "name", "organisation_number", "state", "role", "permissions"})
        self.assertRegex(company["id"], r"^[0-9a-f]{32}$")
        self.assertEqual((company["name"], company["role"], len(company["permissions"])),
                         ("Gamma Handel", "administrator", ADMINISTRATOR))
        self.assertIn(company["state"], ("loading", "ready"))
        self.assertEqual(made.headers["location"], f"/api/v1/companies/{company['id']}")
        # Its book host is started at once.
        GATEWAY.wait_state(company["id"], "ready", timeout=120)
        accounts = anna.call("GET", f"/companies/{company['id']}/accounts")
        self.assertEqual(accounts.status, 200, accounts)
        self.assertGreater(len(accounts.json["items"]), 100)
        self.assertIn(company["id"], [one["id"] for one in anna.call("GET", "/companies").json["items"]])
        # Asked again with the same key, it is the same company.
        again = anna.call("POST", "/companies", wanted, headers={"Idempotency-Key": "gamma-handel-1"})
        self.assertEqual((again.status, again.json["id"]), (201, company["id"]))
        self.assertEqual(again.headers.get("idempotent-replay"), "true")
        self.assertEqual([one["name"] for one in GATEWAY.json("company", "list")["items"]].count("Gamma Handel"), 1)
        rows = [row for row in audit_rows(GATEWAY, "company.created") if row[2] == company["id"]]
        self.assertEqual([(row[1], row[4]) for row in rows], [("anna", "browser")])

    def test_what_cannot_be_made_leaves_nothing_behind(self):
        anna = signed_in("anna")
        before = sorted(os.listdir(os.path.join(GATEWAY.data, "companies")))
        key = {"Idempotency-Key": "delta-ab-nr-1"}
        refused = anna.call("POST", "/companies", {"name": "Delta AB"})
        self.assertEqual((refused.status, refused.code), (400, "idempotency.key-missing"))
        for wrong in ("kort", "med mellanslag", "x" * 129):
            refused = anna.call("POST", "/companies", {"name": "Delta AB"}, headers={"Idempotency-Key": wrong})
            self.assertEqual((refused.status, refused.code), (400, "request.invalid"), wrong)
        refused = anna.call("POST", "/companies", {"organisation_number": "556000-0004"}, headers=key)
        self.assertEqual((refused.status, refused.code), (400, "company.name-missing"))
        refused = anna.call("POST", "/companies", {"name": "Delta AB", "chart": "no-such-chart"},
                            headers={"Idempotency-Key": "delta-ab-nr-2"})
        self.assertEqual((refused.status, refused.code, refused.json.get("field")),
                         (400, "chart.template-unknown", "chart"))
        refused = anna.call("POST", "/companies", {"name": "Delta AB", "language": "de"},
                            headers={"Idempotency-Key": "delta-ab-nr-3"})
        self.assertEqual((refused.status, refused.code), (400, "company.language-unknown"))
        for body in ({"name": 7}, {"name": "Delta AB", "storage": "postgres"}, []):
            self.assertEqual(anna.call("POST", "/companies", body, headers={"Idempotency-Key": "delta-ab-nr-4"}).status, 400, body)
        self.assertEqual(anna.call("POST", "/companies", {"name": "Delta AB"}, headers=key, csrf=False).status, 403)
        # Only an administrator of the organisation makes companies.
        for who in (signed_in("cia"), signed_in("bob")):
            refused = who.call("POST", "/companies", {"name": "Delta AB"}, headers=key)
            self.assertEqual((refused.status, refused.code), (403, "auth.forbidden"))
        self.assertEqual(with_key("POST", "/companies", "narrow", {"name": "Delta AB"}).status, 403)
        self.assertEqual(sorted(os.listdir(os.path.join(GATEWAY.data, "companies"))), before)
        self.assertNotIn("Delta AB", [one["name"] for one in GATEWAY.json("company", "list")["items"]])


class RemovedCompanies(unittest.TestCase):
    def test_a_company_is_removed_by_name_and_its_books_are_in_the_trash(self):
        anna = signed_in("anna")
        made = anna.call("POST", "/companies", {"name": "Provet AB", "language": LANGUAGE},
                         headers={"Idempotency-Key": "provet-ab-nr-1"})
        self.assertEqual(made.status, 201, made)
        company = made.json
        path = f"/companies/{company['id']}"
        GATEWAY.wait_state(company["id"], "ready", timeout=120)
        self.assertEqual(anna.call("PUT", f"{path}/members/bob", {"role": "administrator"}).status, 200)
        bob = signed_in("bob")
        bound = bob.call("POST", "/account/api-keys", {"name": "Provet", "company": company["id"]}).json
        SECRETS.add(bound["token"])
        directory = next(one["directory"] for one in GATEWAY.json("company", "list")["items"]
                         if one["id"] == company["id"])
        books = os.path.join(GATEWAY.data, "companies", directory)
        self.assertTrue(os.path.exists(os.path.join(books, "book.gnucash")))

        # By an administrator of the organisation, not the company's; at a
        # browser, not with a key; from the server's own page.
        name = {"name": "Provet AB"}
        for refused in (bob.call("POST", f"{path}/removal", name), with_key("POST", f"{path}/removal", "anna", name),
                        with_key("POST", f"{path}/removal", "narrow", name),
                        anna.call("POST", f"{path}/removal", name, csrf=False),
                        anna.call("POST", f"{path}/removal", name, origin="https://annan.example")):
            self.assertEqual(refused.status, 403, refused)
        self.assertEqual(browser().call("POST", f"{path}/removal", name).status, 401)
        # The name is typed as it is.
        for wrong in ("provet ab", "Provet", "Alfa AB", " Provet AB"):
            refused = anna.call("POST", f"{path}/removal", {"name": wrong})
            self.assertEqual((refused.status, refused.code, refused.json.get("field")),
                             (409, "company.name-differs", "name"), wrong)
        for body in ({}, {"name": ""}, {"name": 7}, {**name, "delete": True}, []):
            self.assertEqual(anna.call("POST", f"{path}/removal", body).status, 400, body)
        self.assertEqual(anna.call("GET", f"{path}/removal").status, 405)
        self.assertEqual(anna.call("DELETE", path).status, 405)
        refused = anna.call("POST", f"/companies/{'0' * 32}/removal", name)
        self.assertEqual((refused.status, refused.code), (404, "company.not-found"))
        # The command does not take books that the gateway has open.
        code, _, error = GATEWAY.run("company", "remove", company["id"], "--confirm", "Provet AB")
        self.assertEqual(code, 1)
        self.assertIn("company.lock-held", error)
        # Nothing of this stopped its book host.
        self.assertEqual(GATEWAY.states(company["id"])[-1], "ready")
        self.assertEqual(anna.call("GET", path).status, 200)

        stream = bob.events(company)
        self.addCleanup(stream.close)
        self.assertIn("id", stream.next())
        removed = anna.call("POST", f"{path}/removal", name)
        self.assertEqual((removed.status, removed.body), (204, b""), removed)
        self.assertTrue(ended(stream, within=5))
        self.assertEqual(GATEWAY.states(company["id"])[-2:], ["stopping", "stopped"])
        # It is no longer there, for anyone.
        for who in (anna, bob):
            self.assertEqual((who.call("GET", path).status, who.call("GET", path).code), (404, "company.not-found"))
            self.assertNotIn(company["id"], [one["id"] for one in who.call("GET", "/companies").json["items"]])
        self.assertNotIn(company["id"], [one["id"] for one in anna.call("GET", "/companies?all=true").json["items"]])
        self.assertEqual(anna.call("GET", f"{path}/members").status, 404)
        self.assertEqual(anna.call("PUT", f"{path}/members/bob", {"role": "reader"}).status, 404)
        self.assertEqual(anna.call("POST", f"{path}/removal", name).status, 404)
        self.assertEqual(with_key("GET", "/session", bound["token"]).status, 401)
        # The other companies are as they were.
        self.assertEqual(bob.call("GET", f"/companies/{A['id']}").status, 200)

        # Its books are whole, in the trash, for the server's owner alone.
        self.assertFalse(os.path.exists(books))
        trash = os.path.join(GATEWAY.data, "trash")
        kept = [one for one in os.listdir(trash) if one.startswith(company["id"])]
        self.assertEqual(len(kept), 1)
        self.assertRegex(kept[0], r"^[0-9a-f]{32}-20\d{6}T\d{6}Z$")
        self.assertEqual(os.stat(trash).st_mode & 0o777, 0o700)
        kept = os.path.join(trash, kept[0])
        with open(os.path.join(kept, "company.json")) as file:
            label = json.load(file)
        self.assertEqual((label["id"], label["name"], label["file"], label["removed_by"], label["clean_stop"]),
                         (company["id"], "Provet AB", "book.gnucash", "anna", True))
        rows = audit_rows(GATEWAY, "company.removed")
        self.assertEqual([(row[1], row[2], row[4]) for row in rows], [("anna", company["id"], "browser")])
        self.assertEqual(json.loads(rows[0][3])["members"], {"anna": "administrator", "bob": "administrator"})

        # Whoever runs the server takes them in again.
        back = GATEWAY.json("company", "adopt", "--file", os.path.join(kept, "book.gnucash"),
                            "--documents", os.path.join(kept, "documents"),
                            "--administrator", "anna", "--language", LANGUAGE) \
            if os.path.isdir(os.path.join(kept, "documents")) else \
            GATEWAY.json("company", "adopt", "--file", os.path.join(kept, "book.gnucash"),
                         "--administrator", "anna", "--language", LANGUAGE)
        self.assertEqual((back["id"], back["name"]), (company["id"], "Provet AB"))
        # The gateway does not run it yet, so the command can take it away.
        code, _, error = GATEWAY.run("company", "remove", company["id"], "--confirm", "Provet")
        self.assertEqual(code, 1)
        self.assertIn("company.name-differs", error)
        gone = GATEWAY.json("company", "remove", company["id"], "--confirm", "Provet AB")
        self.assertTrue(os.path.isfile(os.path.join(gone["trash"], "book.gnucash")))


class TheLog(unittest.TestCase):
    def test_all_of_it_is_for_the_organisation_and_a_companys_for_its_administrator(self):
        anna = signed_in("anna")
        cia = signed_in("cia")
        bob = signed_in("bob")
        # Something to find in it.
        cia.call("PUT", f"/companies/{B['id']}/members/eli", {"role": "reader"})
        cia.call("DELETE", f"/companies/{B['id']}/members/eli")
        whole = anna.call("GET", "/audit-log?limit=1000")
        self.assertEqual(whole.status, 200, whole)
        items = whole.json["items"]
        self.assertGreater(len(items), 20)
        self.assertEqual([one["id"] for one in items], sorted((one["id"] for one in items), reverse=True))
        for one in items:
            self.assertLessEqual({"id", "at", "actor", "action"}, set(one))
            self.assertLessEqual(set(one), {"id", "at", "actor", "action", "target_type", "target", "company",
                                            "detail", "request_id", "login"})
        self.assertLessEqual({"login.succeeded", "member.set", "member.removed", "password.chosen", "user.created"},
                             {one["action"] for one in items})
        # A page at a time, the latest first, without a gap.
        paged, after = [], None
        while True:
            page = anna.call("GET", "/audit-log?limit=7" + (f"&after={after}" if after else "")).json
            paged += page["items"]
            self.assertLessEqual(len(page["items"]), 7)
            after = page.get("next")
            if not after:
                break
        self.assertEqual([one["id"] for one in paged][:len(items)][-5:], [one["id"] for one in items][-5:])
        self.assertGreaterEqual(len(paged), len(items))

        # What is about Beta is for Cia; the rest is not.
        betas = cia.call("GET", f"/audit-log?company={B['id']}")
        self.assertEqual(betas.status, 200, betas)
        self.assertGreaterEqual(len(betas.json["items"]), 2)
        self.assertEqual({one["company"] for one in betas.json["items"]}, {B["id"]})
        self.assertEqual(anna.call("GET", f"/audit-log?company={B['id']}").json["items"][0]["id"],
                         betas.json["items"][0]["id"])
        refused = cia.call("GET", "/audit-log")
        self.assertEqual((refused.status, refused.code), (403, "auth.forbidden"))
        refused = cia.call("GET", f"/audit-log?company={A['id']}")
        self.assertEqual((refused.status, refused.code), (404, "company.not-found"))
        refused = bob.call("GET", f"/audit-log?company={A['id']}")
        self.assertEqual((refused.status, refused.code), (403, "auth.forbidden"))
        self.assertEqual(with_key("GET", "/audit-log", "narrow").status, 403)
        self.assertEqual(with_key("GET", "/audit-log", "anna").status, 200)
        for query in ("limit=0", "limit=1001", "limit=x", "after=x", "after=-1"):
            self.assertEqual(anna.call("GET", "/audit-log?" + query).status, 400, query)
        self.assertEqual(anna.call("POST", "/audit-log", {}).status, 405)


class TheCommandLine(unittest.TestCase):
    """gcse talks to the gateway as it talks to a book host, with a key
    where it had the book host's token."""

    def gcse(self, *arguments, key="bob", company=None):
        command = [CLI, "--server", f"http://127.0.0.1:{PORT}", "--json"]
        if company:
            command += ["--company", company["id"]]
        environment = {name: value for name, value in os.environ.items()
                       if name not in ("GCSE_SERVER", "GCSE_CONNECTION_FILE", "XDG_RUNTIME_DIR")}
        environment["GCSE_TOKEN"] = KEYS.get(key, key)
        done = subprocess.run([*command, *arguments], env=environment, capture_output=True, text=True, timeout=60)
        return done.returncode, done.stdout, done.stderr

    def test_a_key_is_all_that_gcse_needs(self):
        code, out, error = self.gcse("server", "info")
        self.assertEqual(code, 0, error)
        self.assertEqual(json.loads(out)["server"]["sign_in"], ["password"])
        # Bob has one company: it need not be named.
        code, out, error = self.gcse("company", "show")
        self.assertEqual(code, 0, error)
        self.assertEqual(json.loads(out)["name"], "Alfa AB")
        code, out, error = self.gcse("chart", "list")
        self.assertEqual(code, 0, error)
        self.assertIn("bas-2026-ab-k2", out)
        # Anna has two, and says which; what she adds is signed by her.
        code, out, error = self.gcse("account", "add", "--name", "Kassa", "--type", "cash", "--number", "1910",
                                     key="anna", company=A)
        self.assertEqual(code, 0, error)
        code, out, error = self.gcse("history", "--limit", "1000", key="anna", company=A)
        self.assertEqual(code, 0, error)
        self.assertIn("anna", {event.get("signature") for event in json.loads(out)["items"]})
        code, out, error = self.gcse("account", "list", company=A)
        self.assertEqual(code, 0, error)
        self.assertIn("1910", [account.get("number") for account in json.loads(out)["items"]])
        # Bob reads there and no more, and Beta is not his to know of.
        code, out, error = self.gcse("account", "add", "--name", "Bank", "--type", "bank", company=A)
        self.assertNotEqual(code, 0)
        self.assertIn("auth.forbidden", out + error)
        code, out, error = self.gcse("account", "list", company=B)
        self.assertNotEqual(code, 0)
        self.assertIn("company.not-found", out + error)
        code, out, error = self.gcse("company", "show", key="gcse_0000000000000000_" + "0" * 64)
        self.assertNotEqual(code, 0)
        self.assertIn("auth.required", out + error)


class ZzNothingSecretIsLogged(unittest.TestCase):
    """Run last: by then the others have used their secrets."""

    def test_no_password_cookie_key_or_link_is_in_any_log(self):
        self.assertGreater(len(SECRETS), 30)
        with GATEWAY.log_lock:
            written = "\n".join(json.dumps(entry, ensure_ascii=False) for entry in GATEWAY.log)
        self.assertIn("/api/v1/users", written)
        audit = json.dumps(audit_rows(GATEWAY), ensure_ascii=False)
        self.assertIn("user.created", audit)
        whole = signed_in("anna").call("GET", "/audit-log?limit=1000").body.decode()
        for secret in SECRETS:
            self.assertNotIn(secret, written)
            self.assertNotIn(secret, audit)
            self.assertNotIn(secret, whole)


if __name__ == "__main__":
    BINARY, BOOK_HOST, CLI = sys.argv[1], sys.argv[2], sys.argv[3]
    del sys.argv[1:4]
    unittest.main()
