#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""Mail through the gateway: the accounts of the companies and of the
server, a test message, a message with reports as PDFs, the log of what was
sent, the limit per hour, and invitations; with an SMTP server of the test's
own (smtp-sink.py) that it trusts with a certificate of its own.

    test-mail-api.py PATH/TO/gcse-gateway PATH/TO/gcse-server PATH/TO/gcse

The certificate is made with openssl; without it the test is skipped (77).
Where the book hosts make no PDFs (no Typst), the attachments are not tried.
Design: docs/design/15-pdf-and-mail.md, sections 7 to 10.
"""

import email
import email.policy
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "server", "test"))
from gateway import Browser, Gateway, audit_rows, token_of  # noqa: E402
from bookhost import LANGUAGE  # noqa: E402
from mailsink import Sink, certificate, have_openssl  # noqa: E402

BINARY = ""
BOOK_HOST = ""
CLI = ""

PASSWORDS = {
    "anna": "anna-sköter-posten-här",
    "bob": "bob-skickar-rapporterna",
    "cia": "cia-läser-bara-i-alfa",
}
MAIL_PASSWORD = "Postens hemliga lösenord 9"
SECRETS = set(PASSWORDS.values()) | {MAIL_PASSWORD}

GATEWAY = None
PORT = 0
A = None
B = None
C = None
KEYS = {}
DIRECTORY = None
CERT = None
SINK = None
PDF = False
PER_HOUR = 12
REPORT = "/reports/trial-balance?from=2026-01-01&to=2026-12-31&format=pdf"


def browser():
    return Browser(PORT, SECRETS)


def signed_in(username):
    one = browser()
    answer = one.sign_in(username, PASSWORDS[username])
    assert answer.status == 201, answer
    return one


def with_key(method, path, key, body=None, headers=None):
    """A request as a program with a key sends it."""
    return Browser(PORT, SECRETS).call(method, path, body, origin=False,
                                       headers={"Authorization": "Bearer " + KEYS[key], **(headers or {})})


def account(port=None, **changes):
    wanted = {"host": "127.0.0.1", "port": SINK.port if port is None else port, "security": "starttls", "username": "bolaget",
              "password": MAIL_PASSWORD, "from_name": "Alfa AB", "from_address": "info@alfa.se",
              "reply_to": "ekonomi@alfa.se", "signature": "Alfa AB\nStorgatan 1"}
    wanted.update(changes)
    return wanted


def parsed(envelope):
    return email.message_from_bytes(envelope["data"], policy=email.policy.default)


def setUpModule():
    global GATEWAY, PORT, A, B, C, DIRECTORY, CERT, SINK, PDF
    DIRECTORY = tempfile.mkdtemp(prefix="gcse-mail-api-")
    CERT, key = certificate(DIRECTORY, "sink")
    SINK = Sink(DIRECTORY, "--starttls", CERT, key, "--login", "bolaget", MAIL_PASSWORD,
                "--refuse", "nej@exempel.se")
    gateway = GATEWAY = Gateway(BINARY)
    gateway.settings.update({"server-binary": BOOK_HOST, "listen": "127.0.0.1:0"})
    gateway.book_hosts = {"first-backoff-ms": 100}
    # The sink is on this machine: on a private network, as the settings
    # have to allow.
    gateway.mail = {"allow-private-hosts": "yes", "ca-file": CERT, "timeout": 10, "per-hour": PER_HOUR}
    gateway.write_config()
    gateway.init()
    links = {"anna": gateway.json("user", "add", "anna", "--admin", "--email", "anna@exempel.se")["link"]}
    for name in ("bob", "cia"):
        links[name] = gateway.json("user", "add", name)["link"]
    A = gateway.json("company", "add", "--name", "Alfa AB", "--administrator", "anna", "--language", LANGUAGE)
    B = gateway.json("company", "add", "--name", "Beta AB", "--administrator", "bob", "--language", LANGUAGE)
    C = gateway.json("company", "add", "--name", "Gamma AB", "--administrator", "anna", "--language", LANGUAGE)
    gateway.json("member", "set", A["id"], "bob", "accountant")
    gateway.json("member", "set", A["id"], "cia", "reader")
    KEYS.update({
        "anna": gateway.json("key", "add", "anna")["token"],
        "bob": gateway.json("key", "add", "bob")["token"],
    })
    SECRETS.update(KEYS.values())
    ready = gateway.start()
    PORT = int(ready["url"].rsplit(":", 1)[1])
    for company in (A, B, C):
        gateway.wait_state(company["id"], "ready", timeout=120)
    for name, link in links.items():
        token = token_of(link)
        SECRETS.add(token)
        chosen = browser().call("POST", "/password-link", {"token": token, "password": PASSWORDS[name]})
        assert chosen.status == 204, chosen
    PDF = browser().call("GET", "/server").json["pdf"]


def tearDownModule():
    GATEWAY.close()
    SINK.close()
    shutil.rmtree(DIRECTORY, ignore_errors=True)


def base(company):
    return f"/companies/{company['id']}"


class AnAccount(unittest.TestCase):
    """The order of the tests in this module matters: the accounts are set
    here and used after."""

    def test_1_a_company_account_is_set_by_its_administrator_and_keeps_its_password(self):
        anna, bob, cia = signed_in("anna"), signed_in("bob"), signed_in("cia")
        path = base(A) + "/mail-account"
        refused = anna.call("GET", path)
        self.assertEqual((refused.status, refused.code), (404, "mail.no-account"))
        # Who may send is told what it is sent with; who may only read is
        # told nothing; one who sees to it is the administrator.
        self.assertEqual(cia.call("GET", path).status, 403)
        self.assertEqual(bob.call("PUT", path, account()).status, 403)
        self.assertEqual(cia.call("PUT", path, account()).status, 403)

        for wrong, field in ((account(host="smtp.alfa.se\r\nRCPT TO:<x@y.se>"), "host"),
                             (account(port=0), "port"), (account(security="none"), "security"),
                             (account(from_address="Alfa <info@alfa.se>"), "from_address"),
                             (account(reply_to="inte en adress"), "reply_to"),
                             (account(from_name="Alfa\r\nBcc: x@y.se"), "from_name"),
                             (account(password="rad\nbrytning"), "password")):
            refused = anna.call("PUT", path, wrong)
            self.assertEqual((refused.status, refused.json.get("field")), (400, field), refused)
        refused = anna.call("PUT", path, {"host": "smtp.alfa.se"})
        self.assertEqual((refused.status, refused.code), (400, "request.invalid"))
        refused = anna.call("PUT", path, {**account(), "spare": 1})
        self.assertEqual((refused.status, refused.code), (400, "request.invalid"))

        set_ = anna.call("PUT", path, account())
        self.assertEqual(set_.status, 200, set_)
        self.assertEqual(set_.json["password_set"], True)
        self.assertNotIn("password", set_.json)
        self.assertEqual((set_.json["host"], set_.json["port"], set_.json["updated_by"]),
                         ("127.0.0.1", SINK.port, "anna"))
        read = bob.call("GET", path)
        self.assertEqual((read.status, read.json["from_address"], read.json["password_set"]),
                         (200, "info@alfa.se", True))
        # Without a password the one that is set stays.
        kept = anna.call("PUT", path, {key: value for key, value in account().items() if key != "password"})
        self.assertEqual(kept.json["password_set"], True)
        self.assertNotIn(MAIL_PASSWORD.encode(), GATEWAY.stored())
        logged = [json.loads(row[3]) for row in audit_rows(GATEWAY, "mail.account-set")]
        self.assertEqual([entry["password"] for entry in logged[-2:]], ["set", "kept"])
        # The password is kept only for the server and the account that it
        # was given for: elsewhere it would be told to someone else's server.
        without = {key: value for key, value in account().items() if key != "password"}
        for moved in ({"host": "smtp.annan.se"}, {"port": 2525}, {"security": "tls"},
                      {"username": "någon-annan"}):
            refused = anna.call("PUT", path, {**without, **moved})
            self.assertEqual((refused.status, refused.code, refused.json.get("field")),
                             (422, "mail.password-required", "password"), refused)
        self.assertEqual(anna.call("GET", path).json["host"], "127.0.0.1")
        self.assertEqual(anna.call("PUT", path, {**without, "from_name": "Alfa Aktiebolag"}).status, 200)
        self.assertEqual(anna.call("PUT", path, account()).status, 200)
        # A key of the company's administrator sees to it as well.
        self.assertEqual(with_key("GET", path, "anna").status, 200)

    def test_2_who_may_send_and_see_to_mail_is_told_with_the_companies(self):
        permissions = {name: {one["id"]: one["permissions"] for one in
                              signed_in(name).call("GET", "/companies").json["items"]}
                       for name in ("anna", "bob", "cia")}
        self.assertLessEqual({"mail.send", "mail.manage"}, set(permissions["anna"][A["id"]]))
        self.assertIn("mail.send", permissions["bob"][A["id"]])
        self.assertNotIn("mail.manage", permissions["bob"][A["id"]])
        self.assertFalse({"mail.send", "mail.manage"} & set(permissions["cia"][A["id"]]))
        self.assertIn("mail.manage", signed_in("anna").call("GET", "/session").json["permissions"])
        self.assertNotIn("mail.manage", signed_in("bob").call("GET", "/session").json["permissions"])

    def test_3_a_test_message_is_handed_in_and_says_so(self):
        anna = signed_in("anna")
        before = len(SINK.messages())
        sent = anna.call("POST", base(A) + "/mail-account/test", {"to": "prov@exempel.se"})
        self.assertEqual(sent.status, 200, sent)
        self.assertEqual((sent.json["kind"], sent.json["sent"], sent.json["to"]), ("test", True, ["prov@exempel.se"]))
        envelope = SINK.messages()[before]
        self.assertEqual((envelope["user"], envelope["tls"], envelope["to"]), ("bolaget", True, ["prov@exempel.se"]))
        message = parsed(envelope)
        self.assertIn("GnuCash SE", message["Subject"])
        self.assertIn("Alfa AB", message.get_body().get_content())
        self.assertEqual(message["Message-ID"], "<" + sent.json["message_id"] + ">")
        # Only who sees to the account tries it.
        self.assertEqual(signed_in("bob").call("POST", base(A) + "/mail-account/test",
                                               {"to": "prov@exempel.se"}).status, 403)
        refused = anna.call("POST", base(A) + "/mail-account/test", {"to": "prov@exempel.se\r\nBcc: x@y.se"})
        self.assertEqual((refused.status, refused.code), (400, "mail.address-invalid"))


class Sending(unittest.TestCase):
    def send(self, who, body, key, expect=None):
        answer = who.call("POST", base(A) + "/mail", body, headers={"Idempotency-Key": key})
        if expect is not None:
            self.assertEqual(answer.status, expect, answer)
        return answer

    def test_a_report_is_sent_as_a_pdf_and_once_for_a_key(self):
        if not PDF:
            self.skipTest("the book hosts make no PDFs here")
        bob = signed_in("bob")
        before = len(SINK.messages())
        body = {"to": ["kund@exempel.se", "revisor@exempel.se"], "subject": "Saldobalans 2026 – Alfa AB",
                "text": "Hej!\n\nHär är saldobalansen.", "attachments": [REPORT]}
        sent = self.send(bob, body, "saldobalans-0001", 201)
        self.assertEqual((sent.json["sender"], sent.json["kind"], sent.json["sent"]), ("bob", "message", True))
        (envelope,) = SINK.messages()[before:]
        self.assertEqual(sorted(envelope["to"]), ["kund@exempel.se", "revisor@exempel.se"])
        message = parsed(envelope)
        self.assertEqual(message["Subject"], "Saldobalans 2026 – Alfa AB")
        self.assertEqual(message["From"].addresses[0].addr_spec, "info@alfa.se")
        (attachment,) = list(message.iter_attachments())
        content = attachment.get_content()
        self.assertTrue(content.startswith(b"%PDF-"))
        self.assertEqual(attachment.get_content_type(), "application/pdf")
        # What the log has of the attachment is what was sent.
        (logged,) = sent.json["attachments"]
        self.assertEqual((logged["name"], logged["size"], logged["sha256"]),
                         (attachment.get_filename(), len(content), hashlib.sha256(content).hexdigest()))
        self.assertTrue(logged["name"].endswith(".pdf"), logged)

        # Asked again with the key, it is the same message, and nothing is sent.
        again = self.send(bob, body, "saldobalans-0001", 201)
        self.assertEqual(again.headers.get("idempotent-replay"), "true")
        self.assertEqual(again.json["id"], sent.json["id"])
        self.assertEqual(len(SINK.messages()), before + 1)
        # Another user's key is another key.
        self.send(signed_in("anna"), body, "saldobalans-0001", 201)
        self.assertEqual(len(SINK.messages()), before + 2)

    def test_an_attachment_is_a_report_of_the_same_company_as_the_caller_may_read_it(self):
        bob = signed_in("bob")
        body = {"to": ["kund@exempel.se"], "subject": "Rapport"}
        before = len(SINK.messages())
        for address in ("/../members?format=pdf", "/reports/./balance?format=pdf", "/reports/balance",
                        "/reports/balance?format=json", "/reports/balance?format=pdf&format=pdf",
                        "/reports/%2e%2e/x?format=pdf", "reports/balance?format=pdf",
                        f"/../../companies/{C['id']}/reports/balance?format=pdf", "/reports/balance?format=pdf#x",
                        "/reports/balance?format=pdf&form%61t=json", "/invoices//pdf", "/invoices/../pdf",
                        "/invoices/%2e/pdf", "/invoices/a/b/pdf", "/invoices/x/pdf?download=true", "/customers/x/pdf",
                        "/reminders/x/pdf/", "/reminders/x"):
            refused = self.send(bob, {**body, "attachments": [address]}, "fel-bilaga-0001")
            self.assertEqual((refused.status, refused.code, refused.json.get("field")),
                             (400, "mail.attachment-invalid", "attachments[0]"), address)
        refused = self.send(bob, {**body, "attachments": [REPORT] * 11}, "fel-bilaga-0002")
        self.assertEqual((refused.status, refused.code), (400, "mail.attachment-invalid"))
        if PDF:
            # What the book host refuses the report with is what the
            # message is refused with, at the attachment.
            refused = self.send(bob, {**body, "attachments": [REPORT, "/reports/trial-balance?from=2026-02-30&"
                                                                      "to=2026-12-31&format=pdf"]},
                                "fel-bilaga-0003")
            self.assertEqual((refused.status, refused.code, refused.json.get("field")),
                             (422, "date.invalid", "attachments[1]"), refused)
            refused = self.send(bob, {**body, "attachments": ["/nothing/here?format=pdf"]}, "fel-bilaga-0004")
            self.assertEqual((refused.status, refused.json.get("field")), (404, "attachments[0]"), refused)
        self.assertEqual(len(SINK.messages()), before)

    def test_a_message_is_refused_before_anything_is_sent(self):
        bob = signed_in("bob")
        body = {"to": ["kund@exempel.se"], "subject": "Rapport", "text": "Hej"}
        before = len(SINK.messages())
        refused = bob.call("POST", base(A) + "/mail", body)
        self.assertEqual((refused.status, refused.code), (400, "idempotency.key-missing"))
        for wrong, code in (({**body, "to": ["kund@exempel.se\r\nBcc: x@y.se"]}, "mail.address-invalid"),
                            ({**body, "to": ["Kund <kund@exempel.se>"]}, "mail.address-invalid"),
                            ({**body, "to": []}, "mail.recipients-missing"),
                            ({**body, "to": [f"k{n}@exempel.se" for n in range(21)]}, "mail.too-many-recipients"),
                            ({**body, "subject": "Rapport\r\nBcc: x@y.se"}, "mail.subject-invalid"),
                            ({**body, "subject": ""}, "mail.subject-invalid"),
                            ({**body, "text": "x" * 100001}, "mail.text-invalid"),
                            ({**body, "to": "kund@exempel.se"}, "request.invalid"),
                            ({**body, "bcc": ["x@y.se"]}, "request.invalid")):
            refused = self.send(bob, wrong, "fel-meddelande-1")
            self.assertEqual((refused.status, refused.code), (400, code), wrong)
        # Who may only read sends nothing, nor does one who is no member.
        cia = signed_in("cia")
        self.assertEqual(self.send(cia, body, "cia-skickar-01").status, 403)
        self.assertEqual(cia.call("GET", base(A) + "/mail").status, 403)
        refused = bob.call("POST", base(C) + "/mail", body, headers={"Idempotency-Key": "bob-i-gamma-1"})
        self.assertEqual((refused.status, refused.code), (404, "company.not-found"))
        # A browser's change comes from the server's own page.
        self.assertEqual(bob.call("POST", base(A) + "/mail", body, csrf=False,
                                  headers={"Idempotency-Key": "utan-csrf-01"}).code, "session.csrf")
        self.assertEqual(len(SINK.messages()), before)

    def test_what_the_mail_server_refuses_is_said_and_written_down(self):
        bob = signed_in("bob")
        refused = self.send(bob, {"to": ["nej@exempel.se"], "subject": "Till en som säger nej"}, "nej-tack-0001")
        self.assertEqual((refused.status, refused.code), (502, "mail.refused"), refused)
        self.assertIn("550", refused.json["detail"])
        listed = bob.call("GET", base(A) + "/mail").json["items"]
        latest = listed[0]
        self.assertEqual((latest["to"], latest["sent"], latest["code"]), (["nej@exempel.se"], False, "mail.refused"))
        # One that was not sent can be tried again with the key.
        again = self.send(bob, {"to": ["nej@exempel.se"], "subject": "Till en som säger nej"}, "nej-tack-0001")
        self.assertEqual(again.status, 502)

    def test_a_wrong_password_is_told_and_never_shown(self):
        anna = signed_in("anna")
        path = base(C) + "/mail-account"
        self.assertEqual(anna.call("PUT", path, account(password="inte rätt lösenord", from_address="info@gamma.se"))
                         .status, 200)
        refused = anna.call("POST", path + "/test", {"to": "prov@exempel.se"})
        self.assertEqual((refused.status, refused.code), (502, "mail.login-failed"), refused)
        self.assertNotIn("inte rätt lösenord", refused.body.decode())
        self.assertEqual(anna.call("PUT", path, account(from_address="info@gamma.se")).status, 200)

    def test_the_log_is_read_a_page_at_a_time(self):
        anna = signed_in("anna")
        everything = anna.call("GET", base(A) + "/mail?limit=1000").json["items"]
        self.assertGreaterEqual(len(everything), 2)
        first = anna.call("GET", base(A) + "/mail?limit=1")
        self.assertEqual(len(first.json["items"]), 1)
        second = anna.call("GET", base(A) + f"/mail?limit=1&after={first.json['next']}")
        self.assertEqual([one["id"] for one in first.json["items"] + second.json["items"]],
                         [one["id"] for one in everything[:2]])
        self.assertEqual(anna.call("GET", base(A) + "/mail?limit=0").status, 400)
        self.assertEqual(anna.call("GET", base(A) + "/mail?after=x").code, "cursor.invalid")


class TheLimit(unittest.TestCase):
    def test_a_company_sends_at_most_so_many_in_an_hour(self):
        anna = signed_in("anna")
        path = base(C) + "/mail-account"
        anna.call("PUT", path, account(from_address="info@gamma.se"))
        tried = anna.call("GET", base(C) + "/mail?limit=1000").json["items"]
        for _ in range(PER_HOUR - len(tried)):
            self.assertIn(anna.call("POST", path + "/test", {"to": "prov@exempel.se"}).status, (200, 502))
        refused = anna.call("POST", path + "/test", {"to": "prov@exempel.se"})
        self.assertEqual((refused.status, refused.code), (429, "mail.limit"), refused)
        self.assertTrue(refused.headers.get("retry-after"))
        # Another company has a limit of its own.
        self.assertEqual(anna.call("GET", base(A) + "/mail-account").status, 200)


class Invitations(unittest.TestCase):
    def test_1_without_an_account_of_the_server_no_link_is_sent_and_no_user_made(self):
        anna = signed_in("anna")
        refused = anna.call("POST", "/users", {"username": "dora", "email": "dora@exempel.se", "send_link": True})
        self.assertEqual((refused.status, refused.code), (409, "mail.no-account"))
        self.assertEqual(anna.call("GET", "/users/dora").status, 404)
        refused = anna.call("POST", "/users", {"username": "dora", "send_link": True})
        self.assertEqual((refused.status, refused.code), (400, "user.email-missing"))

    def test_2_the_servers_account_is_set_in_a_browser_and_by_an_administrator(self):
        anna = signed_in("anna")
        wanted = account(from_name="GnuCash SE", from_address="server@exempel.se")
        self.assertEqual(with_key("PUT", "/mail-account", "anna", wanted).status, 403)
        self.assertEqual(signed_in("bob").call("PUT", "/mail-account", wanted).status, 403)
        self.assertEqual(signed_in("bob").call("GET", "/mail-account").status, 403)
        set_ = anna.call("PUT", "/mail-account", wanted)
        self.assertEqual(set_.status, 200, set_)
        self.assertEqual(with_key("GET", "/mail-account", "anna").json["from_address"], "server@exempel.se")
        tried = anna.call("POST", "/mail-account/test", {"to": "anna@exempel.se"})
        self.assertEqual(tried.status, 200, tried)
        self.assertIn("/", parsed(SINK.messages()[-1])["Subject"])

    def test_3_a_new_user_gets_the_link_by_mail_and_whoever_made_them_never_sees_it(self):
        anna = signed_in("anna")
        before = len(SINK.messages())
        made = anna.call("POST", "/users", {"username": "dora", "display_name": "Dora Ek",
                                            "email": "dora@exempel.se", "send_link": True})
        self.assertEqual(made.status, 201, made)
        self.assertEqual(made.json["user"]["email"], "dora@exempel.se")
        link = made.json["link"]
        self.assertNotIn("url", link)
        self.assertEqual((link["invitation"]["to"], link["invitation"]["sent"]), ("dora@exempel.se", True))
        self.assertNotIn("code", link["invitation"])
        (envelope,) = SINK.messages()[before:]
        self.assertEqual(envelope["to"], ["dora@exempel.se"])
        text = parsed(envelope).get_body().get_content()
        self.assertIn("Dora Ek", text)
        url = next(word for word in text.split() if "#set-password=" in word)
        token = token_of(url)
        SECRETS.add(token)
        chosen = browser().call("POST", "/password-link", {"token": token, "password": "doras-eget-lösenord"})
        self.assertEqual(chosen.status, 204, chosen)
        # The token is in no log of the gateway's.
        self.assertNotIn(token, json.dumps(GATEWAY.log))
        self.assertNotIn(token.encode(), GATEWAY.stored())
        logged = anna.call("GET", "/mail").json["items"][0]
        self.assertEqual((logged["kind"], logged["to"], logged["sender"]), ("invitation", ["dora@exempel.se"], "anna"))

    def test_4_a_new_link_is_sent_too_and_one_that_could_not_be_is_given(self):
        anna = signed_in("anna")
        sent = anna.call("POST", "/users/dora/password-link", {"send": True})
        self.assertEqual(sent.status, 201, sent)
        self.assertNotIn("url", sent.json)
        self.assertTrue(sent.json["invitation"]["sent"])
        # A key makes no link, sent or not.
        self.assertEqual(with_key("POST", "/users/dora/password-link", "anna", {"send": True}).status, 403)
        self.assertEqual(anna.call("POST", "/users/bob/password-link", {"send": True}).code, "user.email-missing")
        self.assertEqual(anna.call("POST", "/users/dora/password-link", {"send": "yes"}).status, 400)
        # The mail server says no: the link is given, to be handed over.
        made = anna.call("POST", "/users", {"username": "nils", "email": "nej@exempel.se", "send_link": True})
        self.assertEqual(made.status, 201, made)
        self.assertIn("#set-password=", made.json["link"]["url"])
        SECRETS.add(token_of(made.json["link"]["url"]))
        invitation = made.json["link"]["invitation"]
        self.assertEqual((invitation["sent"], invitation["code"]), (False, "mail.refused"))
        # An address is changed, and taken away.
        # A key changes no address that a link is sent to.
        self.assertEqual(with_key("PATCH", "/users/nils", "anna", {"email": "x@annan.se"}).status, 403)
        changed = anna.call("PATCH", "/users/nils", {"email": "nils@exempel.se"})
        self.assertEqual(changed.json["email"], "nils@exempel.se")
        self.assertEqual(anna.call("PATCH", "/users/nils", {"email": "inte en adress"}).code, "user.email-invalid")
        self.assertNotIn("email", anna.call("PATCH", "/users/nils", {"email": ""}).json)
        self.assertEqual(signed_in("bob").call("GET", "/mail").status, 403)


class WhatWasSentIsNoted(unittest.TestCase):
    """An invoice and a reminder that are mailed are sent, without anybody
    having to say so."""

    def setUp(self):
        if not PDF:
            self.skipTest("the book hosts make no PDFs here")

    def test_an_invoice_and_its_reminder(self):
        bob = signed_in("bob")

        def call(method, path, body=None, expect=201, headers=None):
            if method == "POST":
                headers = {"Idempotency-Key": os.urandom(8).hex(), **(headers or {})}
            answer = bob.call(method, base(B) + path, body, headers=headers)
            self.assertEqual(answer.status, expect, answer)
            return answer

        call("PUT", "/mail-account", account(from_address="info@beta.se"), 200)
        for number, name, kind in (("1510", "Kundfordringar", "receivable"), ("3001", "Försäljning", "income"),
                                   ("2611", "Utgående moms", "liability")):
            call("POST", "/accounts", {"number": number, "name": name, "type": kind})
        now = call("GET", "/invoice-settings", expect=200)
        call("PUT", "/invoice-settings", {
            "address": {"street": "Storgatan 1", "postal_code": "111 22", "city": "Stockholm"},
            "vat_number": "SE556000017501", "seat": "Stockholm", "pay_to": {"bankgiro": "5555-5551"},
            "invoice_numbers": {"format": "F-{nr:3}", "first": 1}}, 200, {"If-Match": now.headers["etag"]})
        who = call("GET", "", expect=200)
        call("PATCH", "", {"organisation_number": "556000-0175"}, 200, {"If-Match": who.headers["etag"]})
        customer = call("POST", "/customers", {"name": "Köparen AB", "address": {
            "street": "Gatan 1", "postal_code": "222 22", "city": "Lund"}}).json["id"]
        draft = call("POST", "/invoices", {"customer": customer, "date": "2026-05-04", "lines": [
            {"text": "Rådgivning", "quantity": "1", "price": "1000", "vat": "25"}]})
        path = f"/invoices/{draft.json['id']}"

        def send(address, to="kund@exempel.se", expect=201):
            before = len(SINK.messages())
            sent = call("POST", "/mail", {"to": [to], "subject": "Faktura", "attachments": [address]}, expect)
            for envelope in SINK.messages()[before:]:
                (attachment,) = list(parsed(envelope).iter_attachments())
                return sent.json, attachment.get_content()
            return sent.json, None

        # A draft can be shown to somebody, and has not been sent for that.
        send(path + "/pdf")
        self.assertEqual(call("GET", path, expect=200).json["deliveries"], [])
        issued = call("POST", path + "/issue", None, 200, {"If-Match": draft.headers["etag"]}).json
        # What the mail server refuses has not been sent.
        self.assertIsNone(send(path + "/pdf", "nej@exempel.se", 502)[1])
        self.assertEqual(call("GET", path, expect=200).json["deliveries"], [])
        sent, content = send(path + "/pdf")
        # It is the file that was made when the invoice was issued.
        self.assertEqual(hashlib.sha256(content).hexdigest(), issued["file"]["sha256"])
        (noted,) = call("GET", path, expect=200).json["deliveries"]
        self.assertEqual((noted["way"], noted["to"], noted["made_by"], noted.get("reminder")),
                         ("mail", ["kund@exempel.se"], "bob", None))
        self.assertTrue(noted["message_id"])
        reminder = call("POST", path + "/reminders", {"date": "2026-07-03"}).json
        self.assertFalse(reminder["sent"])
        sent, content = send(f"/reminders/{reminder['id']}/pdf")
        self.assertTrue(content.startswith(b"%PDF-"))
        now = call("GET", path, expect=200).json
        self.assertEqual([one.get("reminder") for one in now["deliveries"]], [None, reminder["id"]])
        self.assertTrue(now["reminders"][0]["sent"])
        send(f"/reminders/{issued['id']}/pdf", expect=404)
        self.assertNotIn("not noted as sent", json.dumps(GATEWAY.log))


class WithoutSecrets(unittest.TestCase):
    def test_no_secret_is_in_the_log_nor_in_the_database(self):
        log = json.dumps(GATEWAY.log)
        for secret in SECRETS:
            self.assertNotIn(secret, log)
        self.assertNotIn(MAIL_PASSWORD.encode(), GATEWAY.stored())


class TheCommandLine(unittest.TestCase):
    def gcse(self, *arguments, stdin=None, key="anna"):
        done = subprocess.run([CLI, "--server", f"http://127.0.0.1:{PORT}", "--company", A["id"], *arguments],
                              env={**os.environ, "GCSE_TOKEN": KEYS[key]}, input=stdin, capture_output=True,
                              text=True, timeout=120)
        return done.returncode, done.stdout, done.stderr

    def test_the_account_is_shown_set_and_tried(self):
        code, out, error = self.gcse("mail", "show")
        self.assertEqual(code, 0, error)
        self.assertIn("127.0.0.1", out)
        self.assertRegex(out, r"Password: +set")
        code, out, error = self.gcse("mail", "set", "--host", "127.0.0.1", "--port", str(SINK.port),
                                     "--username", "bolaget", "--from-address", "info@alfa.se",
                                     "--password-stdin", stdin=MAIL_PASSWORD + "\n")
        self.assertEqual(code, 0, error)
        self.assertNotIn(MAIL_PASSWORD, out + error)
        code, out, error = self.gcse("mail", "test", "prov@exempel.se")
        self.assertEqual(code, 0, error)
        code, out, error = self.gcse("mail", "send", "--to", "kund@exempel.se", "--subject", "Hej", key="bob")
        self.assertEqual(code, 0, error)
        self.assertIn("kund@exempel.se", out)
        code, out, error = self.gcse("mail", "list", "--limit", "2")
        self.assertEqual(code, 0, error)
        self.assertIn("Hej", out)
        code, out, error = self.gcse("mail", "set", "--host", "127.0.0.1", "--from-address", "info@alfa.se",
                                     "--server-account")
        self.assertEqual(code, 4, out + error)


def main():
    global BINARY, BOOK_HOST, CLI
    if len(sys.argv) != 4:
        print(__doc__, file=sys.stderr)
        return 2
    if not have_openssl():
        print("test-mail-api: openssl is not there to make a certificate with", file=sys.stderr)
        return 77
    BINARY, BOOK_HOST, CLI = (os.path.abspath(argument) for argument in sys.argv[1:4])
    del sys.argv[1:4]
    result = unittest.main(exit=False, verbosity=2).result
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
