# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""An SMTP server for the tests (smtp-sink.py) and the certificate it is
trusted with: what the tests of the gateway's mail share."""

import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SINK = os.path.join(HERE, "smtp-sink.py")


def have_openssl():
    return shutil.which("openssl") is not None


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

    def __init__(self, directory, *arguments, sink=SINK):
        self.out = tempfile.mkdtemp(dir=directory)
        self.process = subprocess.Popen([sys.executable, "-I", sink, "--out", self.out, *arguments],
                                         stdout=subprocess.PIPE, text=True)
        self.port = json.loads(self.process.stdout.readline())["port"]

    def close(self):
        self.process.kill()
        self.process.wait()
        self.process.stdout.close()

    def messages(self):
        found = []
        for name in sorted(os.listdir(self.out), key=lambda name: (len(name), name)):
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
