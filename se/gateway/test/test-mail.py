#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""The gateway's e-mail: a message as it is put together, and handed to an
SMTP server (smtp-sink.py) that takes it, refuses it, hangs or drops the
connection; and what is refused before anything is sent.

    test-mail.py PROBE SINK

PROBE is gcse-mail-probe, which runs the mail module on what it is given;
SINK is smtp-sink.py. The certificates are made with openssl; without it
the test is skipped (77). Design: docs/design/15-pdf-and-mail.md, section 8.
"""

import base64
import email
import email.policy
import hashlib
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import unittest

PROBE, SINK = sys.argv[1], sys.argv[2]
PASSWORD = "Ett hemligt lösenord 7"


def certificate(directory, name):
    """A certificate for 127.0.0.1 and localhost, and its key."""
    cert, key = os.path.join(directory, name + ".pem"), os.path.join(directory, name + ".key")
    subprocess.run(["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256", "-nodes",
                    "-keyout", key, "-out", cert, "-days", "2", "-subj", "/CN=localhost",
                    "-addext", "subjectAltName=DNS:localhost,IP:127.0.0.1"],
                   check=True, capture_output=True)
    return cert, key


class Sink:
    """smtp-sink.py, running as it was told."""

    def __init__(self, directory, *arguments):
        self.out = tempfile.mkdtemp(dir=directory)
        self.process = subprocess.Popen([sys.executable, "-I", SINK, "--out", self.out, *arguments],
                                         stdout=subprocess.PIPE, text=True)
        self.port = json.loads(self.process.stdout.readline())["port"]

    def close(self):
        self.process.kill()
        self.process.wait()
        self.process.stdout.close()

    def messages(self):
        found = []
        for name in sorted(os.listdir(self.out)):
            if name.endswith(".json"):
                with open(os.path.join(self.out, name), encoding="utf-8") as file:
                    envelope = json.load(file)
                with open(os.path.join(self.out, name[:-5] + ".eml"), "rb") as file:
                    envelope["data"] = file.read()
                found.append(envelope)
        return found

    def commands(self):
        path = os.path.join(self.out, "commands.log")
        if not os.path.exists(path):
            return []
        with open(path, encoding="utf-8") as file:
            return file.read().splitlines()


class TheMail(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.directory = tempfile.mkdtemp(prefix="gcse-mail-")
        cls.cert, cls.key = certificate(cls.directory, "sink")
        cls.other, _ = certificate(cls.directory, "other")

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.directory, ignore_errors=True)

    def sink(self, *arguments):
        sink = Sink(self.directory, *arguments)
        self.addCleanup(sink.close)
        return sink

    def account(self, at, **changes):
        account = {"host": "127.0.0.1", "port": at, "security": "starttls", "username": "bolaget",
                   "password": PASSWORD, "from_name": "Provbolaget AB", "from_address": "info@provbolaget.se",
                   "reply_to": "ekonomi@provbolaget.se", "signature": "Provbolaget AB\nStorgatan 1"}
        account.update(changes)
        return account

    def probe(self, account, message, compose=False, **options):
        settings = {"allow_private_hosts": True, "ca_file": self.cert, "timeout": 10}
        settings.update(options)
        given = {"account": account, "message": message, "options": settings, "now": 1797620000,
                 "id": "0123456789abcdef0123456789abcdef", "compose": compose}
        done = subprocess.run([PROBE], input=json.dumps(given).encode(), capture_output=True,
                              timeout=settings["timeout"] + 60)
        self.assertEqual(done.returncode, 0, done.stderr)
        # The password is never said: not in an answer, not in an error.
        self.assertNotIn(PASSWORD.encode(), done.stdout + done.stderr)
        self.assertNotIn(base64.b64encode(PASSWORD.encode()), done.stdout + done.stderr)
        return json.loads(done.stdout)

    def message(self, **changes):
        message = {"to": ["anna@kund.se", "bertil.berg@exempel.com"],
                   "subject": "Balansrapport för 2026 – Provbolaget AB",
                   "text": "Hej!\n\nHär är balansrapporten för året.\nÅ, Ä och Ö: 100 % klart.\n.punkt först",
                   "attachments": [{"name": "Balansrapport Provbolaget AB 2026-01-01_2026-12-31.pdf",
                                    "content": "%PDF-1.7\nnågot\n"}]}
        message.update(changes)
        return message

    def test_a_message_as_it_is_put_together(self):
        text = self.probe(self.account(25), self.message(), compose=True)["text"]
        raw = text.encode()
        # Lines end with CRLF and none is longer than 78 characters.
        self.assertNotIn(b"\n", raw.replace(b"\r\n", b""))
        self.assertTrue(all(len(line) <= 78 for line in raw.split(b"\r\n")), raw)
        self.assertTrue(raw.isascii())
        parsed = email.message_from_bytes(raw, policy=email.policy.default)
        self.assertEqual(parsed["Subject"], "Balansrapport för 2026 – Provbolaget AB")
        self.assertEqual(parsed["From"].addresses[0].display_name, "Provbolaget AB")
        self.assertEqual(parsed["From"].addresses[0].addr_spec, "info@provbolaget.se")
        self.assertEqual([address.addr_spec for address in parsed["To"].addresses],
                         ["anna@kund.se", "bertil.berg@exempel.com"])
        self.assertEqual(parsed["Reply-To"].addresses[0].addr_spec, "ekonomi@provbolaget.se")
        self.assertEqual(parsed["Message-ID"], "<0123456789abcdef0123456789abcdef@provbolaget.se>")
        self.assertEqual(parsed["Date"], "Fri, 18 Dec 2026 18:53:20 +0000")
        self.assertEqual(parsed["MIME-Version"], "1.0")
        body, attachment = list(parsed.iter_parts())
        self.assertEqual(body.get_content().replace("\r\n", "\n"),
                         "Hej!\n\nHär är balansrapporten för året.\nÅ, Ä och Ö: 100 % klart.\n.punkt först"
                         "\n\n-- \nProvbolaget AB\nStorgatan 1")
        self.assertEqual(attachment.get_filename(), "Balansrapport Provbolaget AB 2026-01-01_2026-12-31.pdf")
        self.assertEqual(attachment.get_content_type(), "application/pdf")
        self.assertEqual(attachment.get_content(), "%PDF-1.7\nnågot\n".encode())

        # A name that is not ASCII, and one with quotation marks.
        text = self.probe(self.account(25, from_name='Åkessons "Bygg" AB', signature=""),
                          self.message(attachments=[{"name": "Momsrapport Åkesson 2026.pdf", "content": "x"}],
                                       subject=("Ett mycket långt ämne " * 9).strip()), compose=True)["text"]
        parsed = email.message_from_bytes(text.encode(), policy=email.policy.default)
        self.assertEqual(parsed["From"].addresses[0].display_name, 'Åkessons "Bygg" AB')
        self.assertEqual(parsed["Subject"], ("Ett mycket långt ämne " * 9).strip())
        self.assertEqual(list(parsed.iter_attachments())[0].get_filename(), "Momsrapport Åkesson 2026.pdf")
        # A long name, in ASCII and not, is cut in pieces and read whole.
        for name in ("Huvudbok Provbolaget Aktiebolag med ett långt namn 2026-01-01_2026-12-31.pdf",
                     "Huvudbok Provbolaget Aktiebolag med ett mycket mycket langt namn 2026-01-01_2026-12-31.pdf",
                     "ÅÄÖ" * 30 + ".pdf"):
            text = self.probe(self.account(25), self.message(attachments=[{"name": name, "content": "x"}]),
                              compose=True)["text"]
            self.assertTrue(all(len(line) <= 78 for line in text.split("\r\n")), text)
            parsed = email.message_from_bytes(text.encode(), policy=email.policy.default)
            self.assertEqual(list(parsed.iter_attachments())[0].get_filename(), name)
        self.assertTrue(all(len(line) <= 78 for line in text.split("\r\n")))
        # Without attachments it is one part, and without a signature it
        # has none.
        text = self.probe(self.account(25, signature="", reply_to=""), self.message(attachments=[]),
                          compose=True)["text"]
        parsed = email.message_from_bytes(text.encode(), policy=email.policy.default)
        self.assertFalse(parsed.is_multipart())
        self.assertNotIn("-- ", parsed.get_content())
        self.assertIsNone(parsed["Reply-To"])
        # A text that looks like a header or a boundary is text.
        text = self.probe(self.account(25), self.message(text="Bcc: someone@else.se\r\n--=_gcse_x\n=?UTF-8?B?eA==?="),
                          compose=True)["text"]
        parsed = email.message_from_bytes(text.encode(), policy=email.policy.default)
        self.assertIsNone(parsed["Bcc"])
        self.assertEqual(len(list(parsed.iter_parts())), 2)
        self.assertIn("Bcc: someone@else.se\n--=_gcse_x\n=?UTF-8?B?eA==?=",
                      list(parsed.iter_parts())[0].get_content().replace("\r\n", "\n"))

    def test_what_cannot_be_put_in_a_message_is_refused_before_anything_is_sent(self):
        sink = self.sink("--starttls", self.cert, self.key)
        account = self.account(sink.port)
        for changes, code, field in (
                ({"subject": "Rapport\r\nBcc: tjuv@example.se"}, "mail.subject-invalid", "subject"),
                ({"subject": "Rapport\nX-Hej: ja"}, "mail.subject-invalid", "subject"),
                ({"subject": ""}, "mail.subject-invalid", "subject"),
                ({"subject": "x" * 201}, "mail.subject-invalid", "subject"),
                ({"subject": "å" * 201}, "mail.subject-invalid", "subject"),
                ({"to": ["anna@kund.se\r\nBcc: tjuv@example.se"]}, "mail.address-invalid", "to"),
                ({"to": ["Anna <anna@kund.se>"]}, "mail.address-invalid", "to"),
                ({"to": ["anna@kund.se,tjuv@example.se"]}, "mail.address-invalid", "to"),
                ({"to": ["anna@localhost"]}, "mail.address-invalid", "to"),
                ({"to": ["anna@kund.se>"]}, "mail.address-invalid", "to"),
                ({"to": ["åsa@kund.se"]}, "mail.address-invalid", "to"),
                ({"to": []}, "mail.recipients-missing", "to"),
                ({"to": [f"kund{n}@kund.se" for n in range(21)]}, "mail.too-many-recipients", "to"),
                ({"text": "Hej\x00då"}, "mail.text-invalid", "text"),
                ({"attachments": [{"name": "a\r\nb.pdf", "content": "x"}]}, "mail.attachment-invalid", "attachments"),
                ({"attachments": [{"name": "a.pdf", "content_type": "application/pdf\r\nX: y", "content": "x"}]},
                 "mail.attachment-invalid", "attachments"),
                ({"attachments": [{"name": "a.pdf", "size": 12 * 1024 * 1024},
                                  {"name": "b.pdf", "size": 9 * 1024 * 1024}]}, "mail.too-large", "attachments")):
            answer = self.probe(account, self.message(**changes))
            self.assertEqual(answer, {"problem": {"code": code, "field": field}}, changes)
        for changes, code, field in (
                ({"host": "smtp.example.se/x"}, "mail.host-invalid", "host"),
                ({"host": "smtp.example.se:25"}, "mail.host-invalid", "host"),
                ({"host": "user@smtp.example.se"}, "mail.host-invalid", "host"),
                ({"host": ""}, "mail.host-invalid", "host"),
                ({"port": 0}, "mail.port-invalid", "port"),
                ({"port": 65536}, "mail.port-invalid", "port"),
                ({"security": "none"}, "mail.security-invalid", "security"),
                ({"from_address": "info@provbolaget.se\r\nBcc: tjuv@example.se"}, "mail.address-invalid", "from_address"),
                ({"from_name": "Provbolaget\r\nBcc: tjuv@example.se"}, "mail.name-invalid", "from_name"),
                ({"reply_to": "inte en adress"}, "mail.address-invalid", "reply_to"),
                ({"password": "rad\nbrytning"}, "mail.password-invalid", "password"),
                ({"signature": "x" * 2001}, "mail.signature-invalid", "signature")):
            answer = self.probe(self.account(sink.port, **changes), self.message())
            self.assertEqual(answer, {"problem": {"code": code, "field": field}}, changes)
        self.assertEqual(sink.commands(), [])
        # Twenty recipients is not too many, nor 20 MB of attachments.
        answer = self.probe(account, self.message(to=[f"kund{n}@kund.se" for n in range(20)],
                                                  attachments=[{"name": "a.pdf", "size": 20 * 1024 * 1024}]),
                            timeout=300)
        self.assertTrue(answer["sent"], answer)
        self.assertEqual(len(sink.messages()[0]["to"]), 20)

    def test_a_message_is_handed_in_with_starttls_and_a_login(self):
        sink = self.sink("--starttls", self.cert, self.key, "--login", "bolaget", PASSWORD)
        answer = self.probe(self.account(sink.port), self.message())
        self.assertTrue(answer["sent"], answer)
        self.assertEqual(answer["code"], "")
        self.assertTrue(answer["reply"].startswith("250 2.0.0 Ok: queued as 1"), answer)
        self.assertEqual(answer["message_id"], "0123456789abcdef0123456789abcdef@provbolaget.se")
        (taken,) = sink.messages()
        self.assertEqual(taken["from"], "info@provbolaget.se")
        self.assertEqual(taken["to"], ["anna@kund.se", "bertil.berg@exempel.com"])
        self.assertEqual(taken["user"], "bolaget")
        self.assertTrue(taken["tls"])
        # What was taken is what was put together, and the attachment is
        # the bytes that were given.
        composed = self.probe(self.account(sink.port), self.message(), compose=True)["text"].encode()
        self.assertEqual(taken["data"], composed)
        attachment = list(email.message_from_bytes(taken["data"], policy=email.policy.default).iter_attachments())[0]
        self.assertEqual(hashlib.sha256(attachment.get_content()).hexdigest(),
                         hashlib.sha256("%PDF-1.7\nnågot\n".encode()).hexdigest())
        # Nothing was said before TLS but the greeting and STARTTLS.
        commands = sink.commands()
        self.assertEqual([line.split()[1] for line in commands if line.startswith("plain ")], ["EHLO", "STARTTLS"])
        self.assertIn("tls AUTH PLAIN", commands)

    def test_with_tls_from_the_start(self):
        sink = self.sink("--tls", self.cert, self.key, "--login", "bolaget", PASSWORD)
        answer = self.probe(self.account(sink.port, security="tls"), self.message())
        self.assertTrue(answer["sent"], answer)
        self.assertTrue(sink.messages()[0]["tls"])
        self.assertFalse([line for line in sink.commands() if line.startswith("plain ")])
        # A server that asks for no login is handed it without one.
        sink = self.sink("--tls", self.cert, self.key)
        answer = self.probe(self.account(sink.port, security="tls", username="", password=""), self.message())
        self.assertTrue(answer["sent"], answer)
        self.assertIsNone(sink.messages()[0]["user"])

    def test_tls_is_needed_and_the_certificate_has_to_hold(self):
        # A server that does not offer STARTTLS is not given the login, nor
        # anything else.
        sink = self.sink("--login", "bolaget", PASSWORD)
        answer = self.probe(self.account(sink.port), self.message())
        self.assertEqual(answer["code"], "mail.tls-failed", answer)
        self.assertFalse(answer["sent"])
        self.assertFalse([line for line in sink.commands() if "AUTH" in line or "MAIL" in line])
        self.assertEqual(sink.messages(), [])
        # A certificate that nothing trusts, or that is for another host.
        sink = self.sink("--starttls", self.cert, self.key, "--login", "bolaget", PASSWORD)
        for options in ({"ca_file": self.other}, {"ca_file": ""}):
            answer = self.probe(self.account(sink.port), self.message(), **options)
            self.assertEqual(answer["code"], "mail.tls-failed", (options, answer))
        sink = self.sink("--tls", self.cert, self.key)
        answer = self.probe(self.account(sink.port, security="tls", username="", password=""), self.message(),
                            ca_file=self.other)
        self.assertEqual(answer["code"], "mail.tls-failed", answer)
        self.assertFalse([line for line in sink.commands() if "AUTH" in line or "MAIL" in line])
        self.assertEqual(sink.messages(), [])

    def test_a_server_on_a_private_network_is_refused_unless_allowed(self):
        sink = self.sink("--starttls", self.cert, self.key)
        for host in ("127.0.0.1", "localhost", "127.1.2.3"):
            answer = self.probe(self.account(sink.port, host=host, username="", password=""), self.message(),
                                allow_private_hosts=False)
            self.assertEqual(answer["code"], "mail.private-host", (host, answer))
            self.assertIn("private network", answer["reply"])
        self.assertEqual(sink.commands(), [])
        answer = self.probe(self.account(sink.port, host="localhost", username="", password=""), self.message())
        self.assertTrue(answer["sent"], answer)

    def test_what_the_server_refuses_is_said(self):
        sink = self.sink("--starttls", self.cert, self.key, "--login", "bolaget", PASSWORD,
                         "--refuse", "bertil.berg@exempel.com")
        # A wrong password: what the server said, and not the password.
        answer = self.probe(self.account(sink.port, password="fel lösenord"), self.message())
        self.assertEqual(answer["code"], "mail.login-failed", answer)
        self.assertIn("535", answer["reply"])
        # A recipient that is refused: nothing is sent to the others.
        answer = self.probe(self.account(sink.port), self.message())
        self.assertEqual(answer["code"], "mail.refused", answer)
        self.assertIn("550 5.1.1", answer["reply"])
        self.assertIn("bertil.berg@exempel.com", answer["reply"])
        self.assertEqual(sink.messages(), [])
        sink = self.sink("--starttls", self.cert, self.key, "--behave", "refuse-sender")
        answer = self.probe(self.account(sink.port, username="", password=""), self.message())
        self.assertEqual(answer["code"], "mail.refused", answer)
        self.assertIn("Sender address rejected", answer["reply"])

    def test_a_server_that_hangs_or_drops_the_connection(self):
        for behave in ("hang-greeting", "hang-data"):
            sink = self.sink("--starttls", self.cert, self.key, "--behave", behave)
            answer = self.probe(self.account(sink.port, username="", password=""), self.message(), timeout=2)
            self.assertEqual(answer["code"], "mail.no-answer", (behave, answer))
            self.assertLess(answer["seconds"], 6)
        sink = self.sink("--starttls", self.cert, self.key, "--behave", "drop-data")
        answer = self.probe(self.account(sink.port, username="", password=""), self.message())
        self.assertFalse(answer["sent"], answer)
        self.assertIn(answer["code"], ("mail.failed", "mail.unreachable"), answer)
        self.assertEqual(sink.messages(), [])
        # A port that nobody listens on.
        with socket.socket() as unused:
            unused.bind(("127.0.0.1", 0))
            port = unused.getsockname()[1]
        answer = self.probe(self.account(port, username="", password=""), self.message())
        self.assertEqual(answer["code"], "mail.unreachable", answer)
        # A name that is not there.
        answer = self.probe(self.account(25, host="ingen.invalid", username="", password=""), self.message())
        self.assertEqual(answer["code"], "mail.unreachable", answer)


if __name__ == "__main__":
    if not shutil.which("openssl"):
        print("test-mail: openssl is needed for the certificates; skipped")
        sys.exit(77)
    unittest.main(argv=sys.argv[:1], verbosity=2)
