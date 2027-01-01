#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2027 Isak Adamssvärd
"""Several organisations on one server: what is one's is not reached from
another, a guest is nobody until they have said yes, the owner of the
server looks after the organisations and reads nothing in them, and one
that is shut lets nobody in.

    test-organisations.py PATH/TO/gcse-gateway PATH/TO/gcse-server PATH/TO/gcse

Only Python's standard library.
"""

import json
import os
import subprocess
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "server", "test"))
from gateway import Browser, Gateway, audit_rows, token_of  # noqa: E402
from bookhost import LANGUAGE  # noqa: E402

BINARY = ""
BOOK_HOST = ""
CLI = ""

PASSWORDS = {
    "anna": "anna-är-byråns-administratör",
    "bob": "bob-läser-bara-hos-byrån",
    "cia": "cia-sköter-kundens-bolag",
    "dan": "dan-är-kundens-egen-läsare",
    "eva": "eva-hör-hemma-hos-kunden",
}
SECRETS = set(PASSWORDS.values())

GATEWAY = None
PORT = 0
A = None  # A company of the first organisation.
B = None  # One of the second.
KEYS = {}

FIRST = "alfa-byra"
SECOND = "beta"


def browser():
    return Browser(PORT, SECRETS)


def signed_in(username, password=None):
    one = browser()
    answer = one.sign_in(username, password or PASSWORDS[username])
    assert answer.status == 201, answer
    return one


def with_key(method, path, key, body=None, organisation=None):
    headers = {"Authorization": "Bearer " + KEYS.get(key, key)}
    if organisation:
        headers["X-GCSE-Organisation"] = organisation
    return Browser(PORT, SECRETS).call(method, path, body, origin=False, headers=headers)


def inside(organisation):
    """The header that says which organisation a request is in."""
    return {"X-GCSE-Organisation": organisation}


def setUpModule():
    global GATEWAY, PORT, A, B
    gateway = GATEWAY = Gateway(BINARY)
    gateway.settings.update({"server-binary": BOOK_HOST, "listen": "127.0.0.1:0"})
    gateway.book_hosts = {"first-backoff-ms": 100}
    gateway.write_config()
    made = gateway.init("Alfa Byrå")
    assert made["short_name"] == FIRST, made
    # With one organisation nothing has to say which.
    links = {"anna": gateway.json("user", "add", "anna", "--display-name", "Anna Berg", "--admin")["link"],
             "bob": gateway.json("user", "add", "bob")["link"]}
    A = gateway.json("company", "add", "--name", "Alfa AB", "--administrator", "anna", "--language", LANGUAGE)
    gateway.json("member", "set", A["id"], "bob", "reader")
    KEYS["anna"] = gateway.json("key", "add", "anna")["token"]

    second = gateway.json("organisation", "add", "--name", "Beta Kund AB", "--short-name", SECOND)
    assert (second["short_name"], second["users"], second["companies"]) == (SECOND, 0, 0), second
    links["cia"] = gateway.json("user", "add", "cia", "--display-name", "Cia Ek", "--admin",
                                "--organisation", SECOND)["link"]
    for name in ("dan", "eva"):
        links[name] = gateway.json("user", "add", name, "--organisation", SECOND)["link"]
    B = gateway.json("company", "add", "--name", "Beta AB", "--administrator", "cia", "--language", LANGUAGE,
                     "--organisation", SECOND)
    # A company says by itself which organisation it belongs to.
    gateway.json("member", "set", B["id"], "dan", "reader")
    KEYS["cia"] = gateway.json("key", "add", "cia", "--organisation", SECOND)["token"]
    gateway.json("user", "set", "anna", "--server-owner", "yes")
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


class OnTheServerItself(unittest.TestCase):
    def test_with_several_organisations_a_command_says_which(self):
        listed = GATEWAY.json("organisation", "list")["items"]
        self.assertEqual([(one["short_name"], one["name"], one["suspended"]) for one in listed][:2],
                         [(FIRST, "Alfa Byrå", False), (SECOND, "Beta Kund AB", False)])
        self.assertEqual(set(listed[0]),
                         {"id", "short_name", "name", "suspended", "created_at", "companies", "users", "quotas",
                          "usage"})
        unsaid = GATEWAY.run("user", "list")
        self.assertEqual(unsaid[0], 1, unsaid)
        self.assertIn("organisation.unsaid", unsaid[2])
        self.assertEqual(sorted(one["username"] for one in GATEWAY.json("user", "list", "--organisation", FIRST)["items"])[:2],
                         ["anna", "bob"])
        theirs = [one["username"] for one in GATEWAY.json("user", "list", "--organisation", SECOND)["items"]]
        self.assertIn("cia", theirs)
        self.assertNotIn("anna", theirs)
        # By its id as well as by its short name.
        self.assertEqual(GATEWAY.json("user", "list", "--organisation", listed[1]["id"])["items"][0]["username"], "cia")
        missing = GATEWAY.run("user", "list", "--organisation", "gamma-som-inte-finns")
        self.assertEqual(missing[0], 1)
        self.assertIn("organisation.not-found", missing[2])
        # A company of one organisation is no company of another.
        wrong = GATEWAY.run("member", "list", B["id"], "--organisation", FIRST)
        self.assertEqual(wrong[0], 1)
        self.assertIn("company.not-found", wrong[2])
        self.assertEqual([one["username"] for one in GATEWAY.json("member", "list", B["id"])["items"]], ["cia", "dan"])
        self.assertEqual([one["name"] for one in GATEWAY.json("company", "list", "--organisation", SECOND)["items"]],
                         ["Beta AB"])

    def test_a_user_name_is_one_users_on_the_whole_server(self):
        taken = GATEWAY.run("user", "add", "cia", "--organisation", FIRST)
        self.assertEqual(taken[0], 1)
        self.assertIn("user.exists", taken[2])

    def test_a_short_name_is_one_organisations(self):
        taken = GATEWAY.run("organisation", "add", "--name", "En annan", "--short-name", SECOND)
        self.assertEqual(taken[0], 1)
        self.assertIn("organisation.slug-taken", taken[2])
        for wrong in ("B", "Beta", "-beta", "beta kund", "0123456789abcdef0123456789abcdef"):
            refused = GATEWAY.run("organisation", "add", "--name", "En annan", "--short-name", wrong)
            self.assertEqual(refused[0], 1, wrong)


class ApartFromEachOther(unittest.TestCase):
    def test_a_session_is_in_the_home_organisation(self):
        anna = signed_in("anna").call("GET", "/session").json
        self.assertEqual((anna["organisation"]["short_name"], anna["organisation"]["administrator"]), (FIRST, True))
        cia = signed_in("cia").call("GET", "/session").json
        self.assertEqual((cia["organisation"]["short_name"], cia["organisation"]["name"],
                          cia["organisation"]["administrator"]), (SECOND, "Beta Kund AB", True))
        dan = signed_in("dan").call("GET", "/session").json
        self.assertEqual((dan["organisation"]["short_name"], dan["organisation"]["administrator"], dan["permissions"]),
                         (SECOND, False, []))

    def test_the_users_of_one_are_not_the_others(self):
        anna, cia = signed_in("anna"), signed_in("cia")
        hers = [one["username"] for one in anna.call("GET", "/users").json["items"]]
        theirs = [one["username"] for one in cia.call("GET", "/users").json["items"]]
        self.assertEqual((("anna" in hers), ("bob" in hers), ("cia" in hers), ("dan" in hers)),
                         (True, True, False, False))
        self.assertEqual((("cia" in theirs), ("dan" in theirs), ("anna" in theirs), ("bob" in theirs)),
                         (True, True, False, False))
        for method, path, body in (("GET", "/users/dan", None),
                                   ("PATCH", "/users/dan", {"disabled": True}),
                                   ("PATCH", "/users/dan", {"administrator": True}),
                                   ("POST", "/users/dan/password-link", None),
                                   ("DELETE", "/users/dan/two-factor", None),
                                   ("DELETE", "/users/dan", None)):
            refused = anna.call(method, path, body)
            self.assertEqual((refused.status, refused.code), (404, "user.not-found"), (method, path))
        self.assertEqual(signed_in("dan").call("GET", "/session").status, 200)
        # A name that is taken is taken, whoever has it.
        taken = anna.call("POST", "/users", {"username": "dan"})
        self.assertEqual((taken.status, taken.code), (409, "user.exists"))

    def test_the_companies_of_one_are_not_the_others(self):
        anna, cia = signed_in("anna"), signed_in("cia")
        self.assertEqual([one["name"] for one in anna.call("GET", "/companies?all=true").json["items"]], ["Alfa AB"])
        self.assertEqual([one["name"] for one in cia.call("GET", "/companies?all=true").json["items"]], ["Beta AB"])
        mine = anna.call("GET", "/companies").json["items"][0]
        self.assertEqual((mine["organisation"]["short_name"], mine["organisation"]["name"]), (FIRST, "Alfa Byrå"))
        for path in ("", "/accounts", "/members", "/events"):
            refused = anna.call("GET", f"/companies/{B['id']}{path}")
            self.assertEqual((refused.status, refused.code), (404, "company.not-found"), path)
        # Not with the organisation named either: she is no member of it.
        refused = anna.call("GET", f"/companies/{B['id']}", headers=inside(SECOND))
        self.assertEqual((refused.status, refused.code), (404, "company.not-found"))
        refused = anna.call("PUT", f"/companies/{B['id']}/members/anna", {"role": "reader"})
        self.assertEqual(refused.status, 404, refused)
        refused = anna.call("PUT", f"/companies/{A['id']}/members/dan", {"role": "reader"})
        self.assertEqual((refused.status, refused.code), (404, "user.not-found"))
        self.assertEqual(cia.call("GET", f"/companies/{B['id']}/accounts").status, 200)

    def test_an_organisation_that_is_not_the_callers_is_not_there(self):
        anna = signed_in("anna")
        for path in ("/session", "/users", "/companies", "/audit-log", "/organisation"):
            for named in (SECOND, "gamma-som-inte-finns", "Beta", "x" * 70):
                refused = anna.call("GET", path, headers=inside(named))
                self.assertEqual((refused.status, refused.code), (404, "organisation.not-found"), (path, named))
        self.assertEqual(anna.call("GET", "/users", headers=inside(FIRST)).status, 200)
        # A key is of the organisation that it was made in.
        self.assertEqual(with_key("GET", "/session", "cia").json["organisation"]["short_name"], SECOND)
        self.assertEqual(with_key("GET", "/session", "cia", organisation=SECOND).status, 200)
        refused = with_key("GET", "/session", "cia", organisation=FIRST)
        self.assertEqual((refused.status, refused.code), (404, "organisation.not-found"))
        refused = with_key("GET", f"/companies/{A['id']}", "cia")
        self.assertEqual((refused.status, refused.code), (404, "company.not-found"))

    def test_the_log_of_one_says_nothing_of_the_other(self):
        anna, cia = signed_in("anna"), signed_in("cia")
        hers = anna.call("GET", "/audit-log?limit=1000").body.decode()
        theirs = cia.call("GET", "/audit-log?limit=1000").body.decode()
        self.assertIn(A["id"], hers)
        self.assertNotIn(B["id"], hers)
        self.assertNotIn('"dan"', hers)
        self.assertIn(B["id"], theirs)
        self.assertNotIn(A["id"], theirs)
        self.assertNotIn('"bob"', theirs)
        # Asked about the other's company, hers says nothing.
        asked = anna.call("GET", f"/audit-log?company={B['id']}")
        self.assertTrue(asked.status in (403, 404) or asked.json == {"items": []}, asked)

    def test_an_organisation_has_a_sign_in_page_of_its_own(self):
        about = browser().call("GET", "/server?organisation=" + SECOND)
        self.assertEqual(about.status, 200, about)
        self.assertEqual(about.json["organisation"], {"short_name": SECOND, "name": "Beta Kund AB"})
        self.assertNotIn("organisation", browser().call("GET", "/server").json)
        refused = browser().call("GET", "/server?organisation=gamma-som-inte-finns")
        self.assertEqual((refused.status, refused.code), (404, "organisation.not-found"))

    def test_its_administrator_gives_it_another_name(self):
        cia = signed_in("cia")
        shown = cia.call("GET", "/organisation")
        self.assertEqual(shown.status, 200, shown)
        self.assertEqual((shown.json["short_name"], shown.json["name"], shown.json["companies"]),
                         (SECOND, "Beta Kund AB", 1))
        self.assertEqual(signed_in("dan").call("GET", "/organisation").status, 403)
        for body in ({}, {"name": ""}, {"name": 1}, {"name": "X", "short_name": "y-y"}, {"name": "X", "suspended": True}):
            self.assertEqual(cia.call("PATCH", "/organisation", body).status, 400, body)
        self.assertEqual(cia.call("PATCH", "/organisation", {"name": "Beta Kunden AB"}, csrf=False).status, 403)
        changed = cia.call("PATCH", "/organisation", {"name": "Beta Kunden AB"})
        self.assertEqual((changed.status, changed.json["name"], changed.json["short_name"]),
                         (200, "Beta Kunden AB", SECOND))
        self.assertEqual(cia.call("PATCH", "/organisation", {"name": "Beta Kund AB"}).status, 200)
        self.assertEqual(signed_in("anna").call("GET", "/organisation").json["name"], "Alfa Byrå")


class Guests(unittest.TestCase):
    def test_a_guest_is_nobody_until_they_have_said_yes(self):
        anna, eva = signed_in("anna"), signed_in("eva")
        # Only a name is said of one who is asked in.
        for body in ({"username": "eva", "guest": True, "display_name": "Eva"},
                     {"username": "eva", "guest": True, "email": "eva@example.org"},
                     {"username": "eva", "guest": True, "send_link": True}):
            self.assertEqual(anna.call("POST", "/users", body).status, 400, body)
        missing = anna.call("POST", "/users", {"username": "ingen-sådan", "guest": True})
        self.assertEqual((missing.status, missing.code), (404, "user.not-found"))
        own = anna.call("POST", "/users", {"username": "bob", "guest": True})
        self.assertEqual((own.status, own.code), (409, "user.exists"))
        self.assertEqual(signed_in("bob").call("POST", "/users", {"username": "eva", "guest": True}).status, 403)

        asked = anna.call("POST", "/users", {"username": "eva", "guest": True})
        self.assertEqual(asked.status, 201, asked)
        self.assertEqual(set(asked.json), {"user"})
        shown = asked.json["user"]
        # Nothing of the account: not her name, her address or her state.
        self.assertEqual((shown["username"], shown["display_name"], shown["guest"], shown["pending"]),
                         ("eva", "eva", True, True))
        self.assertNotIn("email", shown)
        self.assertNotIn("last_login_at", shown)
        again = anna.call("POST", "/users", {"username": "eva", "guest": True})
        self.assertEqual((again.status, again.code), (409, "user.exists"))
        listed = {one["username"]: one for one in anna.call("GET", "/users").json["items"]}
        self.assertEqual((listed["eva"]["pending"], listed["eva"]["guest"], listed["bob"]["guest"]), (True, True, False))
        self.assertNotIn("pending", listed["bob"])

        # Until she has said yes she is no member: no role, no way in.
        refused = anna.call("PUT", f"/companies/{A['id']}/members/eva", {"role": "reader"})
        self.assertEqual((refused.status, refused.code), (404, "user.not-found"))
        refused = eva.call("GET", "/session", headers=inside(FIRST))
        self.assertEqual((refused.status, refused.code), (404, "organisation.not-found"))
        mine = eva.call("GET", "/account/organisations")
        self.assertEqual(mine.status, 200, mine)
        self.assertEqual([(one["short_name"], one["home"], one["pending"], one["current"], one.get("asked_by"))
                          for one in mine.json["items"]],
                         [(SECOND, True, False, True, None), (FIRST, False, True, False, "anna")])

        # Saying yes is for her, as a person, from the server's own page.
        self.assertEqual(eva.call("POST", f"/account/organisations/{FIRST}", csrf=False).status, 403)
        self.assertEqual(eva.call("POST", f"/account/organisations/{FIRST}", origin=False).status, 403)
        refused = eva.call("POST", "/account/organisations/gamma-som-inte-finns")
        self.assertEqual((refused.status, refused.code), (404, "organisation.not-found"))
        refused = signed_in("dan").call("POST", f"/account/organisations/{FIRST}")
        self.assertEqual((refused.status, refused.code), (404, "organisation.not-found"))
        self.assertEqual(eva.call("POST", f"/account/organisations/{FIRST}").status, 204)
        again = eva.call("POST", f"/account/organisations/{FIRST}")
        self.assertEqual((again.status, again.code), (409, "organisation.member"))

        there = eva.call("GET", "/session", headers=inside(FIRST))
        self.assertEqual(there.status, 200, there)
        self.assertEqual((there.json["organisation"]["short_name"], there.json["organisation"]["administrator"],
                          there.json["permissions"]), (FIRST, False, []))
        # Where nothing is said she is at home.
        self.assertEqual(eva.call("GET", "/session").json["organisation"]["short_name"], SECOND)
        self.assertEqual(eva.call("GET", "/users", headers=inside(FIRST)).status, 403)
        self.assertEqual(eva.call("GET", f"/companies/{A['id']}/accounts").status, 404)

        # Now the organisation sees who she is, and gives her a role.
        listed = {one["username"]: one for one in anna.call("GET", "/users").json["items"]}
        self.assertEqual((listed["eva"]["guest"], listed["eva"].get("pending")), (True, None))
        given = anna.call("PUT", f"/companies/{A['id']}/members/eva", {"role": "clerk"})
        self.assertEqual(given.status, 200, given)
        self.assertEqual(eva.call("GET", f"/companies/{A['id']}/accounts").status, 200)
        companies = {one["name"]: one["organisation"]["short_name"] for one in eva.call("GET", "/companies").json["items"]}
        self.assertEqual(companies, {"Alfa AB": FIRST})

        # Her account is her home's to look after.
        for body, field in (({"disabled": True}, "disabled"), ({"display_name": "Eva Gäst"}, "display_name"),
                            ({"email": "eva@example.org"}, "email")):
            refused = anna.call("PATCH", "/users/eva", body)
            self.assertEqual((refused.status, refused.code), (403, "user.guest"), body)
        refused = anna.call("POST", "/users/eva/password-link")
        self.assertEqual((refused.status, refused.code), (403, "user.guest"))
        refused = anna.call("DELETE", "/users/eva/two-factor")
        self.assertEqual((refused.status, refused.code), (403, "user.guest"))
        self.assertEqual(eva.call("GET", "/session").status, 200)
        # Whether she is an administrator here is this organisation's to say.
        self.assertEqual(anna.call("PATCH", "/users/eva", {"administrator": True}).status, 200)
        self.assertTrue(eva.call("GET", "/session", headers=inside(FIRST)).json["organisation"]["administrator"])
        self.assertFalse(eva.call("GET", "/session").json["organisation"]["administrator"])
        self.assertEqual(eva.call("GET", "/users", headers=inside(FIRST)).status, 200)
        self.assertEqual(anna.call("PATCH", "/users/eva", {"administrator": False}).status, 200)

        # The home is not left, and one's own is not taken away.
        refused = eva.call("DELETE", f"/account/organisations/{SECOND}")
        self.assertEqual((refused.status, refused.code), (409, "user.home"))
        refused = anna.call("DELETE", "/users/bob")
        self.assertEqual((refused.status, refused.code), (409, "user.home"))
        # She leaves: her role is gone with her.
        self.assertEqual(eva.call("DELETE", f"/account/organisations/{FIRST}").status, 204)
        self.assertEqual(eva.call("GET", f"/companies/{A['id']}/accounts").status, 404)
        self.assertEqual(eva.call("GET", "/session", headers=inside(FIRST)).status, 404)
        self.assertEqual(eva.call("GET", "/companies").json["items"], [])
        self.assertNotIn("eva", [one["username"] for one in anna.call("GET", "/users").json["items"]])
        self.assertNotIn("eva", [one["username"] for one in anna.call("GET", f"/companies/{A['id']}/members").json["items"]])
        actions = [row[0] for row in audit_rows(GATEWAY) if row[2] == "eva" and row[0].startswith("guest.")]
        self.assertEqual(actions, ["guest.asked", "guest.accepted", "guest.left"])

    def test_a_guest_says_no_or_is_asked_no_more_or_is_taken_out(self):
        anna, dan = signed_in("anna"), signed_in("dan")
        self.assertEqual(anna.call("POST", "/users", {"username": "dan", "guest": True}).status, 201)
        self.assertEqual(dan.call("DELETE", f"/account/organisations/{FIRST}").status, 204)
        self.assertEqual(len(dan.call("GET", "/account/organisations").json["items"]), 1)
        self.assertNotIn("dan", [one["username"] for one in anna.call("GET", "/users").json["items"]])

        self.assertEqual(anna.call("POST", "/users", {"username": "dan", "guest": True}).status, 201)
        self.assertEqual(anna.call("DELETE", "/users/dan").status, 204)
        self.assertEqual(len(dan.call("GET", "/account/organisations").json["items"]), 1)
        refused = dan.call("POST", f"/account/organisations/{FIRST}")
        self.assertEqual((refused.status, refused.code), (404, "organisation.not-found"))

        self.assertEqual(anna.call("POST", "/users", {"username": "dan", "guest": True, "administrator": True}).status, 201)
        self.assertEqual(dan.call("POST", f"/account/organisations/{FIRST}").status, 204)
        self.assertTrue(dan.call("GET", "/session", headers=inside(FIRST)).json["organisation"]["administrator"])
        self.assertEqual(signed_in("bob").call("DELETE", "/users/dan").status, 403)
        self.assertEqual(anna.call("DELETE", "/users/dan").status, 204)
        self.assertEqual(dan.call("GET", "/session", headers=inside(FIRST)).status, 404)
        # His account, and what he has at home, are as they were.
        self.assertEqual(dan.call("GET", f"/companies/{B['id']}/accounts").status, 200)

    def test_a_key_takes_nobody_into_an_organisation_or_out_of_one(self):
        anna = signed_in("anna")
        self.assertEqual(anna.call("POST", "/users", {"username": "cia", "guest": True}).status, 201)
        self.addCleanup(lambda: anna.call("DELETE", "/users/cia"))
        listed = with_key("GET", "/account/organisations", "cia")
        self.assertEqual([(one["short_name"], one["pending"]) for one in listed.json["items"]],
                         [(SECOND, False), (FIRST, True)])
        self.assertEqual(with_key("POST", f"/account/organisations/{FIRST}", "cia").status, 403)
        self.assertEqual(with_key("DELETE", f"/account/organisations/{FIRST}", "cia").status, 403)
        self.assertTrue(with_key("GET", "/account/organisations", "cia").json["items"][1]["pending"])


class TheOwnerOfTheServer(unittest.TestCase):
    def test_the_owner_looks_after_the_organisations_and_reads_nothing_in_them(self):
        anna = signed_in("anna")
        self.assertIn("organisations.manage", anna.call("GET", "/session").json["permissions"])
        listed = anna.call("GET", "/organisations")
        self.assertEqual(listed.status, 200, listed)
        both = {one["short_name"]: one for one in listed.json["items"]}
        self.assertEqual((both[FIRST]["companies"], both[SECOND]["companies"], both[SECOND]["suspended"]),
                         (1, 1, False))
        self.assertGreaterEqual(both[SECOND]["users"], 3)
        one = anna.call("GET", f"/organisations/{SECOND}")
        self.assertEqual((one.status, one.json["name"]), (200, "Beta Kund AB"))
        self.assertEqual(anna.call("GET", "/organisations/" + both[SECOND]["id"]).json["short_name"], SECOND)
        missing = anna.call("GET", "/organisations/gamma-som-inte-finns")
        self.assertEqual((missing.status, missing.code), (404, "organisation.not-found"))
        # Nothing in it: she is no member, whatever she is to the server.
        self.assertEqual(anna.call("GET", "/users", headers=inside(SECOND)).status, 404)
        self.assertEqual(anna.call("GET", f"/companies/{B['id']}").status, 404)
        self.assertEqual(anna.call("GET", "/audit-log", headers=inside(SECOND)).status, 404)

    def test_nobody_else_does_and_no_key(self):
        for who in ("cia", "bob", "dan"):
            one = signed_in(who)
            self.assertNotIn("organisations.manage", one.call("GET", "/session").json["permissions"])
            for method, path, body in (("GET", "/organisations", None),
                                       ("GET", f"/organisations/{SECOND}", None),
                                       ("PATCH", f"/organisations/{FIRST}", {"suspended": True}),
                                       ("POST", "/organisations", {"name": "Min", "administrator": {"username": who}}),
                                       ("GET", "/server/audit-log", None)):
                refused = one.call(method, path, body)
                self.assertEqual((refused.status, refused.code), (403, "auth.forbidden"), (who, method, path))
        # The owner's key is a key: what the owner does, a person does.
        self.assertNotIn("organisations.manage", with_key("GET", "/session", "anna").json["permissions"])
        for method, path, body in (("GET", "/organisations", None),
                                   ("PATCH", f"/organisations/{SECOND}", {"suspended": True}),
                                   ("GET", "/server/audit-log", None)):
            self.assertEqual(with_key(method, path, "anna", body).status, 403, (method, path))
        self.assertEqual(browser().call("GET", "/organisations").status, 401)
        self.assertFalse(signed_in("anna").call("GET", f"/organisations/{SECOND}").json["suspended"])

    def test_the_owners_account_is_the_owners_and_the_servers(self):
        # Another administrator of the organisation that the owner is at
        # home in: she looks after its users, and not after the owner.
        password = "frida-har-ett-eget-ord"
        token = token_of(GATEWAY.json("user", "add", "frida", "--display-name", "Frida Ek", "--admin",
                                      "--organisation", FIRST)["link"])
        SECRETS.add(token)
        self.assertEqual(browser().call("POST", "/password-link", {"token": token, "password": password}).status, 204)
        frida = signed_in("frida", password)
        self.assertEqual(frida.call("GET", "/users/anna").status, 200)
        self.assertEqual(frida.call("POST", "/users/bob/password-link").status, 201)
        for method, path, body in (("POST", "/users/anna/password-link", None),
                                   ("DELETE", "/users/anna/two-factor", None),
                                   ("PATCH", "/users/anna", {"email": "frida@exempel.se"}),
                                   ("PATCH", "/users/anna", {"display_name": "Inte Anna"}),
                                   ("PATCH", "/users/anna", {"disabled": True})):
            refused = frida.call(method, path, body)
            self.assertEqual((refused.status, refused.code), (403, "user.server-owner"), (method, path, body))
        # She is who she was, and signs in as before.
        anna = signed_in("anna")
        mine = anna.call("GET", "/users/anna").json
        self.assertEqual((mine["display_name"], mine["state"]), ("Anna Berg", "active"))
        # The owner's account is the owner's own to change, and the server's.
        self.assertEqual(anna.call("PATCH", "/users/anna", {"display_name": "Anna B. Berg"}).status, 200)
        self.assertEqual(GATEWAY.json("user", "set", "anna", "--display-name", "Anna Berg",
                                      "--organisation", FIRST)["display_name"], "Anna Berg")
        GATEWAY.json("user", "set", "frida", "--disabled", "yes", "--organisation", FIRST)

    def test_a_program_makes_no_administrator(self):
        # A key could choose the password of the one that it made, and so
        # sign in as an administrator in a browser.
        made = with_key("POST", "/users", "anna", {"username": "gerd", "administrator": True})
        self.assertEqual((made.status, made.code), (403, "auth.forbidden"))
        self.assertEqual(with_key("POST", "/users", "anna", {"username": "gerd"}).status, 201)
        raised = with_key("PATCH", "/users/gerd", "anna", {"administrator": True})
        self.assertEqual((raised.status, raised.code), (403, "auth.forbidden"))
        self.assertFalse(with_key("GET", "/users/gerd", "anna").json["administrator"])
        anna = signed_in("anna")
        self.assertTrue(anna.call("PATCH", "/users/gerd", {"administrator": True}).json["administrator"])
        self.assertFalse(anna.call("PATCH", "/users/gerd", {"administrator": False}).json["administrator"])
        # A text with a byte of zero in it is no text.
        self.assertEqual(anna.call("PATCH", "/users/gerd", {"display_name": "Gerd\u0000 Ek"}).status, 400)
        # And the organisation is named by its short name where nobody is
        # signed in: its id opens nothing there.
        both = {one["short_name"]: one["id"] for one in anna.call("GET", "/organisations").json["items"]}
        self.assertEqual(browser().call("GET", f"/server?organisation={SECOND}").status, 200)
        self.assertEqual(browser().call("GET", f"/server?organisation={both[SECOND]}").status, 404)

    def test_an_organisation_is_added_with_its_first_administrator(self):
        anna = signed_in("anna")
        good = {"name": "Gamma Handel", "administrator": {"username": "gus", "display_name": "Gus Ny"}}
        for body in ({}, {"name": "Gamma"}, {"name": "", "administrator": {"username": "gus"}},
                     {"name": "Gamma", "administrator": {}}, {"name": "Gamma", "administrator": "gus"},
                     {**good, "suspended": True}, {"name": "Gamma", "administrator": {"username": "gus", "admin": True}}):
            self.assertEqual(anna.call("POST", "/organisations", body).status, 400, body)
        self.assertEqual(anna.call("POST", "/organisations", good, csrf=False).status, 403)
        refused = anna.call("POST", "/organisations", {**good, "short_name": SECOND})
        self.assertEqual((refused.status, refused.code), (409, "organisation.slug-taken"))
        refused = anna.call("POST", "/organisations", {"name": "Gamma", "administrator": {"username": "Inte Ett Namn"}})
        self.assertEqual((refused.status, refused.code), (400, "user.name-invalid"))
        # None of that made anything.
        self.assertNotIn("gamma-handel", [one["short_name"] for one in anna.call("GET", "/organisations").json["items"]])

        made = anna.call("POST", "/organisations", good)
        self.assertEqual(made.status, 201, made)
        self.assertEqual(set(made.json), {"organisation", "administrator", "link"})
        self.assertEqual((made.json["organisation"]["short_name"], made.json["organisation"]["users"],
                          made.json["administrator"]), ("gamma-handel", 1, {"username": "gus", "pending": False}))
        token = token_of(made.json["link"]["url"])
        SECRETS.add(token)
        password = "gus-sköter-gamma-handel-nu"
        SECRETS.add(password)
        self.assertEqual(browser().call("POST", "/password-link", {"token": token, "password": password}).status, 204)
        gus = signed_in("gus", password)
        session = gus.call("GET", "/session").json
        self.assertEqual((session["organisation"]["short_name"], session["organisation"]["administrator"]),
                         ("gamma-handel", True))
        self.assertEqual([one["username"] for one in gus.call("GET", "/users").json["items"]], ["gus"])
        self.assertEqual(gus.call("GET", "/companies?all=true").json["items"], [])

        # One who has an account is asked in, and has a say first.
        other = anna.call("POST", "/organisations", {"name": "Delta", "administrator": {"username": "bob"}})
        self.assertEqual(other.status, 201, other)
        self.assertEqual(set(other.json), {"organisation", "administrator"})
        self.assertEqual((other.json["administrator"], other.json["organisation"]["users"]),
                         ({"username": "bob", "pending": True}, 0))
        refused = anna.call("POST", "/organisations",
                            {"name": "Epsilon", "administrator": {"username": "bob", "display_name": "Bob"}})
        self.assertEqual((refused.status, refused.code), (400, "user.exists"))
        bob = signed_in("bob")
        self.assertEqual(bob.call("POST", "/account/organisations/delta").status, 204)
        self.assertTrue(bob.call("GET", "/session", headers=inside("delta")).json["organisation"]["administrator"])

        log = anna.call("GET", "/server/audit-log?limit=100")
        self.assertEqual(log.status, 200, log)
        actions = [entry["action"] for entry in log.json["items"]]
        self.assertGreaterEqual(actions.count("organisation.created"), 3)
        self.assertIn("owner.set", actions)
        # What is done in an organisation is in its own log and not here.
        self.assertEqual({action for action in actions if not action.startswith(("organisation.", "owner."))}, set())

    def test_one_that_is_shut_lets_nobody_in_and_is_opened_again(self):
        anna, cia = signed_in("anna"), signed_in("cia")
        self.assertEqual(cia.call("GET", f"/companies/{B['id']}/accounts").status, 200)
        for body in ({"suspended": "yes"}, {"closed": True}, {"short_name": "B"}):
            self.assertIn(anna.call("PATCH", f"/organisations/{SECOND}", body).status, (400, 422), body)
        with GATEWAY.log_lock:
            before = len(GATEWAY.log)
        shut = anna.call("PATCH", f"/organisations/{SECOND}", {"suspended": True})
        self.assertEqual((shut.status, shut.json["suspended"]), (200, True))
        self.addCleanup(lambda: anna.call("PATCH", f"/organisations/{SECOND}", {"suspended": False}))

        for path in ("/users", "/companies", f"/companies/{B['id']}/accounts", "/account/sessions", "/organisation"):
            refused = cia.call("GET", path)
            self.assertEqual((refused.status, refused.code), (403, "organisation.suspended"), path)
        refused = with_key("GET", f"/companies/{B['id']}/accounts", "cia")
        self.assertEqual((refused.status, refused.code), (403, "organisation.suspended"))
        # Who they are, and which organisations they are in, they are told.
        session = cia.call("GET", "/session")
        self.assertEqual(session.status, 200, session)
        mine = cia.call("GET", "/account/organisations").json["items"]
        self.assertEqual([(one["short_name"], one["suspended"]) for one in mine if one["home"]], [(SECOND, True)])
        # The other organisation is as it was.
        self.assertEqual(anna.call("GET", f"/companies/{A['id']}/accounts").status, 200)
        # Its company is not run.
        stopped = [entry for entry in GATEWAY.log[before:]
                   if entry.get("event") == "company" and entry.get("company") == B["id"]]
        self.assertTrue(stopped or GATEWAY.states(B["id"]), "the book host was told nothing")

        with GATEWAY.log_lock:
            before = len(GATEWAY.log)
        opened = anna.call("PATCH", f"/organisations/{SECOND}", {"suspended": False})
        self.assertEqual((opened.status, opened.json["suspended"]), (200, False))
        GATEWAY.wait_state(B["id"], "ready", timeout=120, after=before)
        self.assertEqual(cia.call("GET", f"/companies/{B['id']}/accounts").status, 200)
        log = [entry["action"] for entry in anna.call("GET", "/server/audit-log?limit=100").json["items"]]
        self.assertGreaterEqual(log.count("organisation.changed"), 2)


class WithGcse(unittest.TestCase):
    def gcse(self, *arguments, key="cia", organisation=None):
        environment = {name: value for name, value in os.environ.items() if not name.startswith("GCSE_")}
        environment.update({"GCSE_SERVER": f"http://127.0.0.1:{PORT}", "GCSE_TOKEN": KEYS[key]})
        if organisation:
            environment["GCSE_ORGANISATION"] = organisation
        done = subprocess.run([CLI, *arguments], env=environment, capture_output=True, text=True, timeout=120)
        return done.returncode, done.stdout, done.stderr

    def test_gcse_lists_the_organisations_and_names_one(self):
        code, out, error = self.gcse("organisation", "list", "--json")
        self.assertEqual(code, 0, error)
        self.assertEqual(json.loads(out)["items"][0]["short_name"], SECOND)
        code, out, error = self.gcse("organisation", "list")
        self.assertEqual(code, 0, error)
        self.assertIn("home, administrator", out)
        # A key asks in its own organisation and no other.
        code, out, error = self.gcse("organisation", "list", "--organisation", FIRST)
        self.assertNotEqual(code, 0)
        self.assertIn("organisation.not-found", out + error)
        code, out, error = self.gcse("organisation", "list", organisation=SECOND)
        self.assertEqual(code, 0, error)
        code, out, error = self.gcse("organisation", "list", "--organisation", "Inte ett kortnamn")
        self.assertEqual(code, 2, out + error)
        code, out, error = self.gcse("organisation", "accept", FIRST)
        self.assertNotEqual(code, 0)


class ZzNothingSecretIsLogged(unittest.TestCase):
    def test_no_password_cookie_key_or_link_is_in_any_log(self):
        with GATEWAY.log_lock:
            written = "\n".join(json.dumps(entry, ensure_ascii=False) for entry in GATEWAY.log)
        audit = json.dumps(audit_rows(GATEWAY), ensure_ascii=False)
        self.assertIn("organisation.created", audit)
        for secret in SECRETS:
            self.assertNotIn(secret, written)
            self.assertNotIn(secret, audit)


if __name__ == "__main__":
    BINARY, BOOK_HOST, CLI = sys.argv[1], sys.argv[2], sys.argv[3]
    del sys.argv[1:4]
    unittest.main()
