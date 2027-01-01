#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2027 Isak Adamssvärd
"""What an organisation may have, and how one comes to be by registration:
the limits refuse what is over them and never the bookkeeping, the first
organisation has none, and whoever registers is nobody until the address
has been shown to be theirs and, where the owner decides, until the owner
has said yes.

    test-quotas.py PATH/TO/gcse-gateway PATH/TO/gcse-server PATH/TO/gcse

Only Python's standard library, and openssl for the certificate of the
mail server of the test.
"""

import email
import email.policy
import http.client
import json
import os
import re
import shutil
import sys
import tempfile
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "server", "test"))
from gateway import Browser, Gateway, audit_rows, token_of  # noqa: E402
from bookhost import LANGUAGE, Answer  # noqa: E402
from mailsink import Sink, certificate, have_openssl  # noqa: E402

BINARY = ""
BOOK_HOST = ""
CLI = ""

PASSWORDS = {
    "anna": "anna-sköter-hela-servern-själv",
    "cia": "cia-sköter-kundens-bolag",
}
SECRETS = set(PASSWORDS.values())

GATEWAY = None
PORT = 0
DIRECTORY = ""
CERT = ""
KEY = ""
SINK = None
A = None  # A company of the first organisation, which has no limits.
B = None  # One of the second, which has the server's.
KEYS = {}

FIRST = "alfa-byra"
SECOND = "beta"
DEFAULTS = {"companies": 2, "users": 3, "storage": None, "mail_per_hour": 2}
NONE = {"companies": None, "users": None, "storage": None, "mail_per_hour": None}


def browser(port=None):
    return Browser(port or PORT, SECRETS)


def signed_in(username, password=None, port=None):
    one = browser(port)
    answer = one.sign_in(username, password or PASSWORDS[username])
    assert answer.status == 201, answer
    return one


def with_key(method, path, key, body=None, headers=None):
    sent = {"Authorization": "Bearer " + KEYS.get(key, key), **(headers or {})}
    return Browser(PORT, SECRETS).call(method, path, body, origin=False, headers=sent)


def upload(company, content, key="cia", name="a.txt"):
    connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=60)
    try:
        connection.request("POST", f"/api/v1/companies/{company['id']}/documents?name={name}", body=content,
                           headers={"Authorization": "Bearer " + KEYS[key]})
        response = connection.getresponse()
        return Answer(response.status, response.getheaders(), response.read())
    finally:
        connection.close()


def until(what, seconds=30):
    """What @a what gives, once it gives something."""
    end = time.monotonic() + seconds
    while True:
        found = what()
        if found or time.monotonic() > end:
            return found
        time.sleep(0.1)


def letters(sink, to):
    """The messages that @a sink took for the address, as text."""
    found = []
    for envelope in sink.messages():
        if envelope["to"] == [to]:
            message = email.message_from_bytes(envelope["data"], policy=email.policy.default)
            found.append((message["Subject"], message.get_body().get_content()))
    return found


def confirmation_of(sink, to):
    """The token of the link that the last message to the address has."""
    found = until(lambda: letters(sink, to))
    assert found, f"no message to {to}"
    token = re.search(r"/register#confirm=([0-9a-f]{64})", found[-1][1]).group(1)
    SECRETS.add(token)
    return token


def password_link_of(sink, to):
    found = until(lambda: [text for _, text in letters(sink, to) if "#set-password=" in text])
    assert found, f"no link to {to}"
    token = re.search(r"/#set-password=([0-9a-f]{64})", found[-1]).group(1)
    SECRETS.add(token)
    return token


def server_mail(sink):
    return {"host": "127.0.0.1", "port": sink.port, "security": "starttls", "from-name": "Servern",
            "from-address": "server@exempel.se"}


def wanted(username, organisation="Nya Byrån AB", **more):
    return {"organisation": organisation, "username": username, "display_name": username.capitalize() + " Ny",
            "email": f"{username}@exempel.se", **more}


def a_gateway(sink, mode, **registration):
    """A gateway without companies, for what is about registration only."""
    gateway = Gateway(BINARY)
    gateway.settings.update({"server-binary": BOOK_HOST, "listen": "127.0.0.1:0"})
    gateway.mail = {"allow-private-hosts": "yes", "ca-file": CERT, "timeout": 10}
    if mode != "closed":
        gateway.registration = {"mode": mode, **registration}
        gateway.server_mail = server_mail(sink)
    gateway.quotas = {"companies": 2, "users": 3, "mail-per-hour": 2}
    gateway.write_config()
    gateway.init("Alfa Byrå")
    link = gateway.json("user", "add", "anna", "--admin")["link"]
    gateway.json("user", "set", "anna", "--server-owner", "yes")
    port = int(gateway.start()["url"].rsplit(":", 1)[1])
    token = token_of(link)
    SECRETS.add(token)
    chosen = browser(port).call("POST", "/password-link", {"token": token, "password": PASSWORDS["anna"]})
    assert chosen.status == 204, chosen
    return gateway, port


def setUpModule():
    global GATEWAY, PORT, A, B, DIRECTORY, CERT, KEY, SINK
    DIRECTORY = tempfile.mkdtemp(prefix="gcse-quotas-")
    CERT, KEY = certificate(DIRECTORY, "sink")
    SINK = Sink(DIRECTORY, "--starttls", CERT, KEY, "--refuse", "nej@exempel.se")
    gateway = GATEWAY = Gateway(BINARY)
    gateway.settings.update({"server-binary": BOOK_HOST, "listen": "127.0.0.1:0"})
    gateway.book_hosts = {"first-backoff-ms": 100}
    gateway.mail = {"allow-private-hosts": "yes", "ca-file": CERT, "timeout": 10}
    gateway.quotas = {"companies": 2, "users": 3, "mail-per-hour": 2}
    gateway.registration = {"mode": "approval"}
    gateway.server_mail = server_mail(SINK)
    gateway.write_config()
    made = gateway.init("Alfa Byrå")
    assert made["short_name"] == FIRST, made
    links = {"anna": gateway.json("user", "add", "anna", "--display-name", "Anna Berg", "--admin")["link"]}
    A = gateway.json("company", "add", "--name", "Alfa AB", "--administrator", "anna", "--language", LANGUAGE)
    second = gateway.json("organisation", "add", "--name", "Beta Kund AB", "--short-name", SECOND)
    assert second["quotas"] == DEFAULTS, second
    links["cia"] = gateway.json("user", "add", "cia", "--display-name", "Cia Ek", "--admin",
                                "--organisation", SECOND)["link"]
    gateway.json("user", "add", "dan", "--organisation", SECOND)
    B = gateway.json("company", "add", "--name", "Beta AB", "--administrator", "cia", "--language", LANGUAGE,
                     "--organisation", SECOND)
    KEYS["anna"] = gateway.json("key", "add", "anna", "--organisation", FIRST)["token"]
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
    SINK.close()
    shutil.rmtree(DIRECTORY, ignore_errors=True)


class WhatAnOrganisationMayHave(unittest.TestCase):
    def test_the_first_has_no_limits_and_one_that_is_added_has_the_servers(self):
        first, second = GATEWAY.json("organisation", "list")["items"][:2]
        self.assertEqual((first["short_name"], first["quotas"]), (FIRST, NONE))
        self.assertEqual((second["short_name"], second["quotas"]), (SECOND, DEFAULTS))
        # Its administrators see what it has of what it may have; nobody
        # else in it does.
        hers = signed_in("cia").call("GET", "/organisation").json
        self.assertEqual(hers["quotas"], DEFAULTS)
        self.assertEqual(set(hers["usage"]) - {"storage_measured_at"}, {"companies", "users", "storage", "mail_last_hour"})
        self.assertEqual(hers["usage"]["companies"], hers["companies"])
        self.assertGreaterEqual(hers["usage"]["users"], 2)
        self.assertEqual(with_key("GET", "/organisation", "cia").json["quotas"], DEFAULTS)
        # And the owner of the server, of every one.
        anna = signed_in("anna")
        listed = {one["short_name"]: one for one in anna.call("GET", "/organisations").json["items"]}
        self.assertEqual(listed[SECOND]["quotas"], DEFAULTS)
        self.assertEqual(listed[FIRST]["quotas"], NONE)
        self.assertEqual(anna.call("GET", "/organisations/" + SECOND).json["usage"]["companies"],
                         hers["usage"]["companies"])

    def test_what_is_stored_is_measured(self):
        found = until(lambda: signed_in("cia").call("GET", "/organisation").json["usage"].get("storage_measured_at"))
        self.assertTrue(found)
        self.assertGreater(signed_in("cia").call("GET", "/organisation").json["usage"]["storage"], 10000)

    def test_only_the_owner_sets_the_limits_and_as_a_person(self):
        path = "/organisations/" + SECOND
        change = {"quotas": {"users": 4}}
        self.assertEqual(signed_in("cia").call("PATCH", path, change).status, 403)
        self.assertEqual(signed_in("cia").call("PATCH", "/organisation", change).status, 400)
        self.assertEqual(with_key("PATCH", path, "anna", change).status, 403)
        anna = signed_in("anna")
        self.assertEqual(anna.call("PATCH", path, change, csrf=False).status, 403)
        for wrong in ({"users": -1}, {"users": "many"}, {"users": 1.5}, {"people": 3}, 7, {"storage": True}):
            self.assertEqual(anna.call("PATCH", path, {"quotas": wrong}).status, 400, wrong)
        self.assertEqual(anna.call("GET", path).json["quotas"], DEFAULTS)
        # One is set, and the others are left as they were; null is no limit.
        changed = anna.call("PATCH", path, {"quotas": {"mail_per_hour": None, "users": 4}})
        self.assertEqual(changed.status, 200, changed)
        self.assertEqual(changed.json["quotas"], {**DEFAULTS, "users": 4, "mail_per_hour": None})
        back = anna.call("PATCH", path, {"quotas": {"mail_per_hour": 2, "users": 3}})
        self.assertEqual(back.json["quotas"], DEFAULTS)
        self.assertEqual(audit_rows(GATEWAY, "organisation.changed")[-1][1], "anna")


class TheLimitOfUsers(unittest.TestCase):
    def test_no_more_are_added_or_asked_in_than_may_be(self):
        cia = signed_in("cia")
        self.assertEqual(cia.call("GET", "/organisation").json["usage"]["users"], 2)
        made = cia.call("POST", "/users", {"username": "eva"})
        self.assertEqual(made.status, 201, made)
        SECRETS.add(token_of(made.json["link"]["url"]))
        refused = cia.call("POST", "/users", {"username": "fia"})
        self.assertEqual((refused.status, refused.code), (403, "quota.users"), refused)
        # One who is asked in counts, as soon as they are asked.
        refused = cia.call("POST", "/users", {"username": "anna", "guest": True})
        self.assertEqual((refused.status, refused.code), (403, "quota.users"), refused)
        told = GATEWAY.run("user", "add", "fia", "--organisation", SECOND)
        self.assertEqual(told[0], 1, told)
        self.assertIn("quota.users", told[2])
        self.assertNotIn("fia", [one["username"] for one in cia.call("GET", "/users").json["items"]])
        # The first organisation has no limit.
        for name in ("gun", "hed", "ida", "jon"):
            GATEWAY.json("user", "add", name, "--organisation", FIRST)
        # The owner lets one more in, and then she is asked in.
        anna = signed_in("anna")
        self.assertEqual(anna.call("PATCH", "/organisations/" + SECOND, {"quotas": {"users": 4}}).status, 200)
        asked = cia.call("POST", "/users", {"username": "anna", "guest": True})
        self.assertEqual(asked.status, 201, asked)
        self.assertEqual(cia.call("GET", "/organisation").json["usage"]["users"], 4)
        refused = cia.call("POST", "/users", {"username": "fia"})
        self.assertEqual((refused.status, refused.code), (403, "quota.users"))
        # A lower limit takes nobody away.
        self.assertEqual(anna.call("PATCH", "/organisations/" + SECOND, {"quotas": {"users": 1}}).status, 200)
        self.assertEqual(len(cia.call("GET", "/users").json["items"]), 4)
        self.assertEqual(cia.call("GET", "/session").status, 200)
        self.assertEqual(anna.call("PATCH", "/organisations/" + SECOND, {"quotas": {"users": 3}}).status, 200)


class TheLimitOfCompanies(unittest.TestCase):
    def test_no_more_are_made_than_may_be(self):
        cia = signed_in("cia")
        self.assertEqual(cia.call("GET", "/organisation").json["usage"]["companies"], 1)
        made = cia.call("POST", "/companies", {"name": "Beta Två AB", "language": LANGUAGE},
                        headers={"Idempotency-Key": "beta-tva-nr-1"})
        self.assertEqual(made.status, 201, made)
        before = sorted(os.listdir(os.path.join(GATEWAY.data, "companies")))
        refused = cia.call("POST", "/companies", {"name": "Beta Tre AB", "language": LANGUAGE},
                           headers={"Idempotency-Key": "beta-tre-nr-1"})
        self.assertEqual((refused.status, refused.code), (403, "quota.companies"), refused)
        told = GATEWAY.run("company", "add", "--name", "Beta Tre AB", "--administrator", "cia", "--language", LANGUAGE,
                           "--organisation", SECOND)
        self.assertEqual(told[0], 1, told)
        self.assertIn("quota.companies", told[2])
        # Nothing of them was put on the disk.
        self.assertEqual(sorted(os.listdir(os.path.join(GATEWAY.data, "companies"))), before)
        self.assertEqual(cia.call("GET", "/organisation").json["usage"]["companies"], 2)
        # What there is goes on as before: the limit is on what is new.
        self.assertEqual(with_key("GET", f"/companies/{B['id']}/accounts", "cia").status, 200)


class TheLimitOfStorage(unittest.TestCase):
    def test_a_full_organisation_takes_no_file_and_keeps_its_books(self):
        anna, cia = signed_in("anna"), signed_in("cia")
        path = "/organisations/" + SECOND
        used = until(lambda: anna.call("GET", path).json["usage"]["storage"])
        self.assertGreater(used, 0)
        try:
            limit = used + 200_000
            self.assertEqual(anna.call("PATCH", path, {"quotas": {"storage": limit}}).status, 200)
            taken = upload(B, b"a" * 300_000)
            self.assertEqual(taken.status, 201, taken)
            # The company is measured when it has taken a file.
            self.assertTrue(until(lambda: cia.call("GET", "/organisation").json["usage"]["storage"] >= limit))
            refused = until(lambda: (lambda answer: answer if answer.status == 403 else None)(upload(B, b"b" * 1000)))
            self.assertTrue(refused)
            self.assertEqual(refused.code, "quota.storage")
            # Nor is a company added.
            refused = cia.call("POST", "/companies", {"name": "Beta Fyra AB", "language": LANGUAGE},
                               headers={"Idempotency-Key": "beta-fyra-nr-1"})
            self.assertEqual(refused.status, 403, refused)
            self.assertIn(refused.code, ("quota.storage", "quota.companies"))
            # The books are kept: an account is added, and everything is read.
            added = with_key("POST", f"/companies/{B['id']}/accounts", "cia",
                             {"number": "1910", "name": "Kassa", "type": "cash"})
            self.assertEqual(added.status, 201, added)
            self.assertEqual(with_key("GET", f"/companies/{B['id']}/documents", "cia").status, 200)
            # Another organisation is not full.
            self.assertEqual(upload(A, b"c" * 1000, key="anna").status, 201)
        finally:
            lifted = anna.call("PATCH", path, {"quotas": {"storage": None}})
        self.assertEqual(lifted.status, 200, lifted)
        again = until(lambda: (lambda answer: answer if answer.status == 201 else None)(upload(B, b"d" * 1000)))
        self.assertTrue(again)


class TheLimitOfMail(unittest.TestCase):
    def test_an_organisation_sends_at_most_so_many_in_an_hour(self):
        anna, cia = signed_in("anna"), signed_in("cia")
        account = {"host": "127.0.0.1", "port": SINK.port, "security": "starttls", "from_name": "Beta AB",
                   "from_address": "info@beta.se"}
        for who, company in ((cia, B), (anna, A)):
            self.assertEqual(who.call("PUT", f"/companies/{company['id']}/mail-account", account).status, 200)
        path = f"/companies/{B['id']}/mail-account/test"
        for _ in range(2):
            self.assertEqual(cia.call("POST", path, {"to": "prov@exempel.se"}).status, 200)
        self.assertEqual(cia.call("GET", "/organisation").json["usage"]["mail_last_hour"], 2)
        refused = cia.call("POST", path, {"to": "prov@exempel.se"})
        self.assertEqual((refused.status, refused.code), (429, "quota.mail"), refused)
        self.assertTrue(refused.headers.get("retry-after"))
        # One without a limit sends on.
        for _ in range(3):
            self.assertEqual(anna.call("POST", f"/companies/{A['id']}/mail-account/test",
                                       {"to": "prov@exempel.se"}).status, 200)


class WithTheCommands(unittest.TestCase):
    def test_an_organisation_is_added_and_set_with_limits_of_its_own(self):
        made = GATEWAY.json("organisation", "add", "--name", "Gamma Handel", "--short-name", "gamma", "--users", "1",
                            "--storage-mb", "5", "--mail-per-hour", "none")
        self.assertEqual(made["quotas"], {"companies": 2, "users": 1, "storage": 5 * 1024 * 1024,
                                          "mail_per_hour": None})
        GATEWAY.json("user", "add", "gus", "--admin", "--organisation", "gamma")
        told = GATEWAY.run("user", "add", "hal", "--organisation", "gamma")
        self.assertEqual(told[0], 1, told)
        self.assertIn("quota.users", told[2])
        changed = GATEWAY.json("organisation", "set", "gamma", "--users", "none", "--companies", "0")
        self.assertEqual(changed["quotas"], {"companies": 0, "users": None, "storage": 5 * 1024 * 1024,
                                             "mail_per_hour": None})
        GATEWAY.json("user", "add", "hal", "--organisation", "gamma")
        told = GATEWAY.run("company", "add", "--name", "Gamma AB", "--administrator", "gus", "--language", LANGUAGE,
                           "--organisation", "gamma")
        self.assertEqual(told[0], 1, told)
        self.assertIn("quota.companies", told[2])
        listed = {one["short_name"]: one for one in GATEWAY.json("organisation", "list")["items"]}
        self.assertEqual((listed["gamma"]["usage"]["users"], listed["gamma"]["usage"]["companies"]), (2, 0))
        for wrong in ("many", "-1", "1.5", ""):
            self.assertNotEqual(GATEWAY.run("organisation", "set", "gamma", "--users", wrong)[0], 0, wrong)
        # As it is written for a person.
        code, out, _ = GATEWAY.run("organisation", "list")
        self.assertEqual(code, 0)
        self.assertIn("gamma", out)


class Registration(unittest.TestCase):
    """Where the owner of the server says yes or no."""

    def register(self, body, **how):
        return browser().call("POST", "/registrations", body, **how)

    def confirm(self, token, **how):
        return browser().call("POST", "/registrations/confirmation", {"token": token}, **how)

    def test_1_the_server_says_that_one_may_register(self):
        self.assertEqual(browser().call("GET", "/server").json["registration"], "approval")

    def test_2_what_is_not_a_registration_is_refused_and_keeps_nothing(self):
        before = len(SINK.messages())
        good = wanted("kim")
        self.assertEqual(self.register(good, origin=False).status, 403)
        self.assertEqual(self.register(good, origin="https://annan.exempel.se").status, 403)
        self.assertEqual(browser().call("POST", "/registrations", raw=b"organisation=x",
                                        headers={"Content-Type": "application/x-www-form-urlencoded"}).status, 415)
        for body in ({}, [], {"organisation": "Nya"}, {**good, "admin": True}, {**good, "username": 7},
                     {**good, "email": ""}, {**good, "organisation": "x" * 1001}):
            self.assertEqual(self.register(body).status, 400, body)
        for body, code, field in (({**good, "username": "Inte Ett Namn"}, "user.name-invalid", "username"),
                                  ({**good, "email": "ingen adress"}, "user.email-invalid", "email"),
                                  ({**good, "organisation": "x" * 201}, "organisation.name-invalid", "organisation"),
                                  ({**good, "username": "anna"}, "user.exists", "username"),
                                  ({**good, "username": "CIA"}, "user.exists", "username")):
            refused = self.register(body)
            self.assertEqual((refused.code, refused.json.get("field")), (code, field), body)
            self.assertIn(refused.status, (400, 409, 422), body)
        self.assertEqual(self.register(good, headers={"X-Anything": "x"}).status, 202)
        self.assertEqual(browser().call("GET", "/registrations").status, 401)
        self.assertEqual(browser().call("DELETE", "/registrations/confirmation").status, 405)
        self.assertEqual(len(SINK.messages()), before + 1)

    def test_3_one_who_registers_is_nobody_until_the_owner_has_said_yes(self):
        anna = signed_in("anna")
        organisations = len(anna.call("GET", "/organisations").json["items"])
        asked = self.register(wanted("lena", "Lenas Redovisning AB"))
        self.assertEqual(asked.status, 202, asked)
        self.assertEqual(set(asked.json), {"expires_at"})
        # Nothing has been made, and the owner has nothing to answer yet.
        self.assertEqual(len(anna.call("GET", "/organisations").json["items"]), organisations)
        self.assertEqual([one for one in anna.call("GET", "/registrations?all=true").json["items"]
                          if one["username"] == "lena"], [])
        self.assertEqual(browser().sign_in("lena", "ett-lösenord-som-ingen-har-valt").status, 401)
        sent = until(lambda: letters(SINK, "lena@exempel.se"))
        self.assertTrue(sent)
        subject, text = sent[-1]
        self.assertIn("Confirm", subject)
        self.assertIn("Lenas Redovisning AB", text)
        self.assertIn(GATEWAY.public_url + "/register#confirm=", text)
        token = confirmation_of(SINK, "lena@exempel.se")

        # A link that is none, and the right one from somewhere else.
        for wrong in ("0" * 64, token[:-1] + ("0" if token[-1] != "0" else "1"), ""):
            refused = self.confirm(wrong)
            self.assertIn((refused.status, refused.code), ((404, "registration.invalid"), (400, "request.invalid")), wrong)
        self.assertEqual(self.confirm(token, origin=False).status, 403)
        confirmed = self.confirm(token)
        self.assertEqual(confirmed.status, 200, confirmed)
        self.assertEqual(confirmed.json, {"state": "waiting", "organisation": "Lenas Redovisning AB", "username": "lena"})
        # The link is used once.
        again = self.confirm(token)
        self.assertEqual((again.status, again.code), (404, "registration.invalid"))
        self.assertEqual(len(anna.call("GET", "/organisations").json["items"]), organisations)
        # The name is hers while she waits.
        taken = self.register(wanted("lena", email="en.annan@exempel.se"))
        self.assertEqual((taken.status, taken.code), (409, "user.exists"), taken)

        # The owner is the only one who sees who waits, and answers as a person.
        waiting = [one for one in anna.call("GET", "/registrations").json["items"] if one["username"] == "lena"]
        self.assertEqual(len(waiting), 1)
        one = waiting[0]
        self.assertEqual((one["state"], one["organisation"], one["email"], one["display_name"]),
                         ("waiting", "Lenas Redovisning AB", "lena@exempel.se", "Lena Ny"))
        self.assertIn("confirmed_at", one)
        path = "/registrations/" + one["id"]
        self.assertEqual(anna.call("GET", path).json, one)
        for nobody in (signed_in("cia"), browser()):
            self.assertIn(nobody.call("GET", "/registrations").status, (401, 403))
            self.assertIn(nobody.call("GET", path).status, (401, 403))
            self.assertIn(nobody.call("POST", path + "/decision", {"approve": True}).status, (401, 403))
        self.assertEqual(with_key("GET", "/registrations", "anna").status, 403)
        self.assertEqual(with_key("POST", path + "/decision", "anna", {"approve": True}).status, 403)
        self.assertEqual(anna.call("POST", path + "/decision", {"approve": True}, csrf=False).status, 403)
        for body in ({}, {"approve": "yes"}, {"approve": True, "quotas": {}}):
            self.assertEqual(anna.call("POST", path + "/decision", body).status, 400, body)
        self.assertEqual(anna.call("GET", "/registrations?all=maybe").status, 400)
        self.assertEqual(anna.call("GET", "/registrations/" + "0" * 32).status, 404)
        self.assertEqual(anna.call("POST", "/registrations/" + "0" * 32 + "/decision", {"approve": True}).status, 404)

        decided = anna.call("POST", path + "/decision", {"approve": True})
        self.assertEqual(decided.status, 200, decided)
        self.assertEqual(set(decided.json), {"registration", "told"})
        self.assertIs(decided.json["told"], True)
        registration = decided.json["registration"]
        self.assertEqual((registration["state"], registration["decided_by"]), ("approved", "anna"))
        again = anna.call("POST", path + "/decision", {"approve": False})
        self.assertEqual((again.status, again.code), (409, "registration.decided"))
        # Decided, it is listed only when all are asked for.
        self.assertNotIn(one["id"], [each["id"] for each in anna.call("GET", "/registrations").json["items"]])
        self.assertIn(one["id"], [each["id"] for each in anna.call("GET", "/registrations?all=true").json["items"]])

        # The organisation is there, with the server's limits, and she is
        # its administrator once she has chosen a password with the link
        # that only she was sent.
        made = anna.call("GET", "/organisations/" + registration["organisation_id"]).json
        self.assertEqual((made["name"], made["quotas"], made["users"], made["companies"]),
                         ("Lenas Redovisning AB", DEFAULTS, 1, 0))
        link = password_link_of(SINK, "lena@exempel.se")
        password = "lena-sköter-sin-egen-byrå"
        SECRETS.add(password)
        self.assertEqual(browser().call("POST", "/password-link", {"token": link, "password": password}).status, 204)
        session = signed_in("lena", password).call("GET", "/session").json
        self.assertEqual((session["organisation"]["short_name"], session["organisation"]["administrator"]),
                         (made["short_name"], True))
        actions = [row[0] for row in audit_rows(GATEWAY) if row[0].startswith("registration.")]
        for action in ("registration.asked", "registration.confirmed", "registration.approved"):
            self.assertIn(action, actions)

    def test_4_a_no_makes_nothing_and_gives_the_name_back(self):
        anna = signed_in("anna")
        organisations = len(anna.call("GET", "/organisations").json["items"])
        self.assertEqual(self.register(wanted("mia", "Mias Måleri")).status, 202)
        self.assertEqual(self.confirm(confirmation_of(SINK, "mia@exempel.se")).json["state"], "waiting")
        one = [each for each in anna.call("GET", "/registrations").json["items"] if each["username"] == "mia"][0]
        before = len(letters(SINK, "mia@exempel.se"))
        refused = anna.call("POST", f"/registrations/{one['id']}/decision", {"approve": False})
        self.assertEqual(refused.status, 200, refused)
        self.assertEqual((refused.json["told"], refused.json["registration"]["state"]), (True, "refused"))
        self.assertNotIn("link", refused.json)
        self.assertNotIn("organisation_id", refused.json["registration"])
        told = letters(SINK, "mia@exempel.se")
        self.assertEqual(len(told), before + 1)
        self.assertNotIn("#set-password=", told[-1][1])
        self.assertEqual(len(anna.call("GET", "/organisations").json["items"]), organisations)
        self.assertEqual(browser().sign_in("mia", "ett-lösenord-som-ingen-har-valt").status, 401)
        # Somebody else may have the name now.
        self.assertEqual(self.register(wanted("mia", "En Annan Mia", email="mia.tva@exempel.se")).status, 202)

    def test_5_without_the_message_nothing_is_kept_waiting_for_an_answer(self):
        refused = self.register(wanted("nej"))
        self.assertEqual((refused.status, refused.code), (503, "registration.mail-failed"), refused)
        self.assertTrue(refused.headers.get("retry-after"))

    def test_6_the_commands_list_and_answer(self):
        listed = GATEWAY.json("registration", "list")["items"]
        self.assertTrue(all(one["state"] == "waiting" for one in listed))
        everything = GATEWAY.json("registration", "list", "--all")["items"]
        self.assertGreaterEqual(len(everything), len(listed))
        self.assertNotEqual(GATEWAY.run("registration", "approve")[0], 0)
        missing = GATEWAY.run("registration", "approve", "0" * 32)
        self.assertEqual(missing[0], 1, missing)
        self.assertIn("registration.not-found", missing[2])
        code, out, _ = GATEWAY.run("registration", "list", "--all")
        self.assertEqual(code, 0)
        self.assertIn("lena", out)


class RegistrationByCommand(unittest.TestCase):
    """The owner answers on the server itself; and a message that cannot
    be sent leaves the link with the owner."""

    def test_the_answer_is_given_on_the_server_and_the_link_is_the_owners_to_hand_over(self):
        sink = Sink(DIRECTORY, "--starttls", CERT, KEY)
        gateway, port = a_gateway(sink, "approval", **{"per-hour": 3})
        try:
            one = browser(port)
            tokens = {}
            for name in ("olle", "pia", "rut"):
                self.assertEqual(one.call("POST", "/registrations", wanted(name, name.capitalize() + " AB")).status, 202)
                tokens[name] = confirmation_of(sink, f"{name}@exempel.se")
            # So many in an hour, and no more, whoever asks.
            refused = one.call("POST", "/registrations", wanted("sam"))
            self.assertEqual((refused.status, refused.code), (429, "registration.limit"), refused)
            self.assertTrue(refused.headers.get("retry-after"))
            for name, token in tokens.items():
                self.assertEqual(one.call("POST", "/registrations/confirmation", {"token": token}).json["state"],
                                 "waiting")
            ids = {each["username"]: each["id"] for each in gateway.json("registration", "list")["items"]}
            self.assertEqual(sorted(ids), ["olle", "pia", "rut"])

            # With the command, and told by mail.
            approved = gateway.json("registration", "approve", ids["olle"])
            self.assertEqual((approved["registration"]["state"], approved["told"]), ("approved", True))
            self.assertNotIn("link", approved)
            self.assertTrue(password_link_of(sink, "olle@exempel.se"))
            refused = gateway.json("registration", "refuse", ids["pia"])
            self.assertEqual((refused["registration"]["state"], refused["told"]), ("refused", True))
            again = gateway.run("registration", "refuse", ids["pia"])
            self.assertEqual(again[0], 1)
            self.assertIn("registration.decided", again[2])

            # The mail server is gone: the owner is given the link.
            sink.close()
            anna = signed_in("anna", port=port)
            decided = anna.call("POST", f"/registrations/{ids['rut']}/decision", {"approve": True})
            self.assertEqual(decided.status, 200, decided)
            self.assertIs(decided.json["told"], False)
            token = token_of(decided.json["link"]["url"])
            SECRETS.add(token)
            password = "rut-fick-länken-av-anna"
            SECRETS.add(password)
            self.assertEqual(one.call("POST", "/password-link", {"token": token, "password": password}).status, 204)
            self.assertEqual(signed_in("rut", password, port=port).call("GET", "/session").json["organisation"]["administrator"],
                             True)
            # And nobody registers while no link can be sent.
            refused = one.call("POST", "/registrations", wanted("tor"))
            self.assertIn((refused.status, refused.code), ((503, "registration.mail-failed"), (429, "registration.limit")))
            with gateway.log_lock:
                written = "\n".join(json.dumps(entry, ensure_ascii=False) for entry in gateway.log)
            for secret in list(tokens.values()) + [token, password]:
                self.assertNotIn(secret, written)
        finally:
            gateway.close()
            try:
                sink.close()
            except Exception:
                pass


class WhereAnyoneMayRegister(unittest.TestCase):
    def test_the_organisation_is_made_when_the_address_is_confirmed(self):
        sink = Sink(DIRECTORY, "--starttls", CERT, KEY)
        gateway, port = a_gateway(sink, "open")
        try:
            one = browser(port)
            self.assertEqual(one.call("GET", "/server").json["registration"], "open")
            self.assertEqual(one.call("POST", "/registrations", wanted("ulla", "Ullas Bokföring")).status, 202)
            self.assertEqual(len(gateway.json("organisation", "list")["items"]), 1)
            confirmed = one.call("POST", "/registrations/confirmation",
                                 {"token": confirmation_of(sink, "ulla@exempel.se")})
            self.assertEqual(confirmed.status, 200, confirmed)
            self.assertEqual((confirmed.json["state"], confirmed.json["organisation"], confirmed.json["username"]),
                             ("approved", "Ullas Bokföring", "ulla"))
            token = token_of(confirmed.json["link"]["url"])
            SECRETS.add(token)
            password = "ulla-registrerade-sig-själv"
            SECRETS.add(password)
            self.assertEqual(one.call("POST", "/password-link", {"token": token, "password": password}).status, 204)
            session = signed_in("ulla", password, port=port).call("GET", "/session").json
            self.assertEqual(session["organisation"]["administrator"], True)
            made = [each for each in gateway.json("organisation", "list")["items"] if each["name"] == "Ullas Bokföring"]
            self.assertEqual(len(made), 1)
            self.assertEqual(made[0]["quotas"], DEFAULTS)
            # Nobody waits for the owner, who sees who registered.
            anna = signed_in("anna", port=port)
            self.assertEqual(anna.call("GET", "/registrations").json["items"], [])
            everyone = anna.call("GET", "/registrations?all=true").json["items"]
            self.assertEqual([(each["username"], each["state"], each["decided_by"]) for each in everyone],
                             [("ulla", "approved", "ulla")])
            # She is no owner of the server, and sees nothing of the others.
            ulla = signed_in("ulla", password, port=port)
            self.assertEqual(ulla.call("GET", "/organisations").status, 403)
            self.assertEqual(ulla.call("GET", "/registrations").status, 403)
            self.assertEqual([each["username"] for each in ulla.call("GET", "/users").json["items"]], ["ulla"])
        finally:
            gateway.close()
            sink.close()


class WhereNobodyRegisters(unittest.TestCase):
    def test_there_is_nothing_to_register_at(self):
        gateway, port = a_gateway(None, "closed")
        try:
            one = browser(port)
            self.assertEqual(one.call("GET", "/server").json["registration"], "closed")
            for path, body in (("/registrations", wanted("vera")), ("/registrations/confirmation", {"token": "0" * 64})):
                self.assertEqual(one.call("POST", path, body).status, 401, path)
            # The owner has an empty list, and nothing to answer.
            anna = signed_in("anna", port=port)
            self.assertEqual(anna.call("GET", "/registrations?all=true").json["items"], [])
            self.assertEqual(gateway.json("registration", "list", "--all")["items"], [])
        finally:
            gateway.close()

    def test_registration_needs_an_account_to_send_the_links_with(self):
        gateway = Gateway(BINARY)
        try:
            gateway.registration = {"mode": "open"}
            gateway.write_config()
            refused = gateway.run("init", "--organisation", "Alfa Byrå")
            self.assertNotEqual(refused[0], 0, refused)
            self.assertIn("server-mail", refused[2])
            for section, settings in (("registration", {"mode": "sometimes"}), ("quotas", {"users": "0"}),
                                      ("quotas", {"companies": "many"})):
                gateway.registration, gateway.quotas = {}, {}
                setattr(gateway, section, settings)
                gateway.write_config()
                self.assertNotEqual(gateway.run("init", "--organisation", "Alfa Byrå")[0], 0, settings)
        finally:
            gateway.close()


class ZzNothingSecretIsLogged(unittest.TestCase):
    def test_no_password_key_or_link_is_in_any_log(self):
        with GATEWAY.log_lock:
            written = "\n".join(json.dumps(entry, ensure_ascii=False) for entry in GATEWAY.log)
        audit = json.dumps(audit_rows(GATEWAY), ensure_ascii=False)
        self.assertIn("registration.asked", audit)
        for secret in SECRETS:
            self.assertNotIn(secret, written)
            self.assertNotIn(secret, audit)
        # An address that nobody has confirmed is in no log.
        self.assertNotIn("nej@exempel.se", audit)


def main():
    global BINARY, BOOK_HOST, CLI
    if len(sys.argv) != 4:
        print(__doc__, file=sys.stderr)
        return 2
    if not have_openssl():
        print("test-quotas: openssl is not there to make a certificate with", file=sys.stderr)
        return 77
    BINARY, BOOK_HOST, CLI = (os.path.abspath(argument) for argument in sys.argv[1:4])
    del sys.argv[1:4]
    result = unittest.main(exit=False, verbosity=2).result
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
