# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""A sign-in service for the tests (sign-in-service.py), running, and what
a test tells it and asks it."""

import http.client
import json
import os
import re
import ssl
import subprocess
import sys
import tempfile
import urllib.parse

from mailsink import certificate

HERE = os.path.dirname(os.path.abspath(__file__))
SERVICE = os.path.join(HERE, "sign-in-service.py")


class Service:
    """sign-in-service.py with a certificate of its own, which is also the
    file of authorities that a gateway is to trust it with."""

    def __init__(self, directory, name="127.0.0.1"):
        self.out = tempfile.mkdtemp(dir=directory)
        self.name = name
        self.cert, key = certificate(self.out, "service")
        self.process = subprocess.Popen(
            [sys.executable, "-I", SERVICE, "--out", self.out, "--cert", self.cert, "--key", key, "--name", name],
            stdout=subprocess.PIPE, text=True)
        self.port = json.loads(self.process.stdout.readline())["port"]
        self.context = ssl.create_default_context(cafile=self.cert)
        self.realms = {}

    def close(self):
        self.process.kill()
        self.process.wait()
        self.process.stdout.close()

    def issuer(self, realm):
        return f"https://{self.name}:{self.port}/{realm}"

    def tell(self, realm, **told):
        """Change what the realm is told to be; None takes a member away."""
        now = self.realms.setdefault(realm, {})
        for name, value in told.items():
            if value is None:
                now.pop(name, None)
            else:
                now[name] = value
        path = os.path.join(self.out, realm + ".json")
        with open(path + ".new", "w", encoding="utf-8") as file:
            json.dump(now, file)
        os.replace(path + ".new", path)

    def get(self, address):
        """Open an address of the service's as a browser does, without
        following where it sends: (status, headers, body)."""
        split = urllib.parse.urlsplit(address)
        assert (split.scheme, split.netloc) == ("https", f"{self.name}:{self.port}"), address
        connection = http.client.HTTPSConnection("127.0.0.1", self.port, timeout=60, context=self.context)
        try:
            connection.request("GET", split.path + ("?" + split.query if split.query else ""),
                               headers={"Host": split.netloc})
            response = connection.getresponse()
            return response.status, dict((name.lower(), value) for name, value in response.getheaders()), \
                response.read().decode()
        finally:
            connection.close()

    def requests(self, realm=None, what=None):
        """What the service has been asked, oldest first."""
        path = os.path.join(self.out, "requests.jsonl")
        if not os.path.exists(path):
            return []
        with open(path, encoding="utf-8") as file:
            entries = [json.loads(line) for line in file]
        return [entry for entry in entries
                if (realm is None or entry["realm"] == realm) and (what is None or entry["what"] == what)]


def sign_in_through(port, service, service_id, who):
    """What a browser does to sign in at the gateway on @a port through a
    service: it is sent there, says who it is and comes back. Where it ends
    up: (status, where the gateway sends it, the cookies that were set)."""
    def opened(path, cookie=None):
        connection = http.client.HTTPConnection("127.0.0.1", port, timeout=120)
        try:
            connection.request("GET", path, headers={"Cookie": cookie} if cookie else {})
            response = connection.getresponse()
            response.read()
            cookies = [value.partition(";")[0] for name, value in response.getheaders()
                       if name.lower() == "set-cookie"]
            return response.status, response.getheader("Location"), cookies
        finally:
            connection.close()

    status, location, cookies = opened(f"/sign-in/{service_id}")
    assert status == 303, status
    status, _, body = service.get(location)
    assert status == 200, (status, body)
    asked = re.search(r'data-request="([0-9a-f]+)"', body).group(1)
    realm = urllib.parse.urlsplit(location).path.split("/")[1]
    status, headers, body = service.get(f"{service.issuer(realm)}/continue?request={asked}&as={who}")
    assert status == 303, (status, body)
    back = urllib.parse.urlsplit(headers["location"])
    return opened(back.path + "?" + back.query, "; ".join(cookies))
