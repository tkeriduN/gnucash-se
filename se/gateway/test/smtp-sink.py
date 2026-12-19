#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""An SMTP server for the tests: it takes messages and keeps them as files,
or refuses, hangs or drops the connection as it is told.

    smtp-sink.py --out DIR [--port N] [--tls CERT KEY | --starttls CERT KEY]
                 [--login USER PASSWORD] [--refuse ADDRESS ...]
                 [--behave normal|refuse-sender|hang-greeting|hang-data|drop-data]

It listens on 127.0.0.1, on a port of its own unless one is given (the
preview of util/se/web-preview has a fixed one), and says which on its first
line of output: {"port": N}. Each message that it takes is DIR/N.eml, as it
came, and DIR/N.json: the envelope, the user that logged in and whether
the connection was encrypted. Every command that it is given is a line of
DIR/commands.log, with whether TLS was on; what follows AUTH is not
written. Only Python's standard library is needed.
"""

import argparse
import base64
import json
import os
import socketserver
import ssl
import sys
import threading
import time


class Sink(socketserver.ThreadingTCPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, settings):
        super().__init__(("127.0.0.1", settings.port), Handler)
        self.settings = settings
        self.lock = threading.Lock()
        self.count = 0
        self.context = None
        if settings.tls or settings.starttls:
            cert, key = settings.tls or settings.starttls
            self.context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            self.context.load_cert_chain(cert, key)

    def handle_error(self, request, client_address):
        # A client that goes away, or that does not trust the certificate,
        # is what some of the tests are about.
        if not isinstance(sys.exc_info()[1], (ConnectionError, ssl.SSLError, OSError)):
            super().handle_error(request, client_address)

    def note(self, line, tls):
        with self.lock:
            with open(os.path.join(self.settings.out, "commands.log"), "a", encoding="utf-8") as file:
                file.write(("tls " if tls else "plain ") + line + "\n")

    def keep(self, envelope, data):
        with self.lock:
            self.count += 1
            number = self.count
        with open(os.path.join(self.settings.out, f"{number}.eml"), "wb") as file:
            file.write(data)
        with open(os.path.join(self.settings.out, f"{number}.json"), "w", encoding="utf-8") as file:
            json.dump(envelope, file)
        return number


def between(text):
    start, end = text.find("<"), text.rfind(">")
    return text[start + 1:end] if 0 <= start < end else text.split(":", 1)[-1].strip()


class Handler(socketserver.BaseRequestHandler):
    def handle(self):
        server, settings = self.server, self.server.settings
        connection = self.request
        tls = False
        if settings.tls:
            try:
                connection = server.context.wrap_socket(connection, server_side=True)
            except (ssl.SSLError, OSError):
                return
            tls = True
        reader = connection.makefile("rb")

        def say(line):
            connection.sendall(line.encode("ascii") + b"\r\n")

        if settings.behave == "hang-greeting":
            time.sleep(3600)
            return
        say("220 sink.test ESMTP")
        user = None
        sender, recipients = None, []
        while True:
            line = reader.readline()
            if not line:
                return
            command = line.decode("utf-8", "replace").rstrip("\r\n")
            verb = command.split(" ", 1)[0].upper()
            server.note(command if verb != "AUTH" else " ".join(command.split()[:2]), tls)
            if verb in ("EHLO", "HELO"):
                lines = ["sink.test", "8BITMIME", "SIZE 52428800"]
                if settings.starttls and not tls:
                    lines.append("STARTTLS")
                if settings.login and tls:
                    lines.append("AUTH PLAIN LOGIN")
                for index, text in enumerate(lines):
                    say(("250 " if index == len(lines) - 1 else "250-") + text)
            elif verb == "STARTTLS" and settings.starttls and not tls:
                say("220 2.0.0 Ready to start TLS")
                try:
                    connection = server.context.wrap_socket(connection, server_side=True)
                except (ssl.SSLError, OSError):
                    return
                reader = connection.makefile("rb")
                tls = True
                user, sender, recipients = None, None, []
            elif verb == "AUTH" and settings.login:
                parts = command.split()
                mechanism = parts[1].upper() if len(parts) > 1 else ""
                if mechanism == "PLAIN":
                    if len(parts) > 2:
                        data = parts[2]
                    else:
                        say("334 ")
                        data = reader.readline().strip().decode("ascii")
                    pieces = base64.b64decode(data).split(b"\0")
                    given = (pieces[1].decode(), pieces[2].decode()) if len(pieces) == 3 else (None, None)
                elif mechanism == "LOGIN":
                    if len(parts) > 2:
                        name = base64.b64decode(parts[2]).decode()
                    else:
                        say("334 VXNlcm5hbWU6")
                        name = base64.b64decode(reader.readline().strip()).decode()
                    say("334 UGFzc3dvcmQ6")
                    given = (name, base64.b64decode(reader.readline().strip()).decode())
                else:
                    say("504 5.5.4 Unrecognized authentication type")
                    continue
                if list(given) == settings.login:
                    user = given[0]
                    say("235 2.7.0 Authentication successful")
                else:
                    say("535 5.7.8 Error: authentication failed: bad credentials")
            elif verb == "MAIL":
                if settings.login and not user:
                    say("530 5.7.0 Authentication required")
                elif settings.behave == "refuse-sender":
                    say("550 5.7.1 Sender address rejected: not owned by user")
                else:
                    sender, recipients = between(command), []
                    say("250 2.1.0 Ok")
            elif verb == "RCPT":
                address = between(command)
                if address in settings.refuse:
                    say(f"550 5.1.1 <{address}>: Recipient address rejected: User unknown")
                else:
                    recipients.append(address)
                    say("250 2.1.5 Ok")
            elif verb == "DATA":
                if settings.behave == "hang-data":
                    time.sleep(3600)
                    return
                say("354 End data with <CR><LF>.<CR><LF>")
                lines = []
                while True:
                    part = reader.readline()
                    if not part:
                        return
                    if settings.behave == "drop-data":
                        connection.close()
                        return
                    if part == b".\r\n":
                        break
                    lines.append(part[1:] if part.startswith(b"..") else part)
                number = server.keep({"from": sender, "to": recipients, "user": user, "tls": tls},
                                     b"".join(lines))
                say(f"250 2.0.0 Ok: queued as {number}")
            elif verb == "RSET":
                sender, recipients = None, []
                say("250 2.0.0 Ok")
            elif verb == "NOOP":
                say("250 2.0.0 Ok")
            elif verb == "QUIT":
                say("221 2.0.0 Bye")
                return
            else:
                say("502 5.5.2 Error: command not recognized")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", required=True)
    parser.add_argument("--port", type=int, default=0)
    parser.add_argument("--tls", nargs=2, metavar=("CERT", "KEY"))
    parser.add_argument("--starttls", nargs=2, metavar=("CERT", "KEY"))
    parser.add_argument("--login", nargs=2, metavar=("USER", "PASSWORD"))
    parser.add_argument("--refuse", nargs="*", default=[])
    parser.add_argument("--behave", default="normal",
                        choices=("normal", "refuse-sender", "hang-greeting", "hang-data", "drop-data"))
    settings = parser.parse_args()
    os.makedirs(settings.out, exist_ok=True)
    sink = Sink(settings)
    print(json.dumps({"port": sink.server_address[1]}), flush=True)
    try:
        sink.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
