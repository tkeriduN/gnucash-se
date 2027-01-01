#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""A sign-in service (OpenID Connect) for the tests: it says who somebody
is the way a real one does, or gets it wrong the way it is told to.

    sign-in-service.py --out DIR --cert CERT --key KEY [--port N] [--name HOST]

It listens with TLS on 127.0.0.1, on a port of its own unless one is
given, and says which on its first line of output: {"port": N}. It is any
number of services at once, one for each first part of the path (a
"realm"): the issuer of the realm main is https://HOST:PORT/main.

What a realm does is in DIR/REALM.json, read again at every request, so
that a test changes it by writing the file:

    client_id, client_secret  what the client has to show at /token
    auth          "basic" (the default) or "post": how it has to show it
    people        NAME -> the claims about that person (sub, email,
                  email_verified, name); "deny": true makes the service
                  send an error back in place of a code
    published     the names of the keys in its set (the default is
                  ["rsa1", "ec1"]); a name that begins with "ec" is a key
                  on P-256, any other is RSA of 2 048 bits
    sign_with     the key that tokens are signed with (the default "rsa1")
    description   members that replace those of its description
    fault         what it gets wrong, one of FAULTS below

GET /REALM/auth shows a page with a link for each person, as the page
where one signs in; following a link sends the browser back with a code.
Every request is a line of DIR/requests.jsonl; the client's secret is not
written, only whether it was right. The keys are made with the openssl
program, which also signs. Only Python's standard library is needed.
"""

import argparse
import base64
import hashlib
import hmac
import html
import http.server
import json
import os
import secrets
import ssl
import subprocess
import sys
import threading
import time
import urllib.parse

FAULTS = (
    "signature",     # signed with a key that is not the service's, under the name of one that is
    "unknown-key",   # signed with a key that is not in the set, under its own name
    "none",          # not signed at all: the header says that no signature is needed
    "hmac",          # "signed" with the public key as the key of a symmetric algorithm
    "issuer",        # a token of another issuer
    "audience",      # a token for another client
    "expired",       # a token that was good an hour ago
    "future",        # a token from an hour ahead
    "nonce",         # a token for another sign-in
    "no-nonce",      # a token for no sign-in in particular
    "no-token",      # an answer to the code without an ID token
    "garbage",       # an ID token that is none
    "refuse",        # the code is refused, whatever it is
    "server-error",  # the service fails
    "lenient",       # codes are taken twice, and for whoever asks
)


def b64(data):
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode()


def openssl(*arguments, data=None):
    return subprocess.run(["openssl", *arguments], input=data, check=True, capture_output=True).stdout


class Keys:
    """The keys, each a file of DIR/keys, made when first named."""

    def __init__(self, directory):
        self.directory = os.path.join(directory, "keys")
        os.makedirs(self.directory, exist_ok=True)
        self.lock = threading.Lock()
        self.jwks = {}

    def path(self, name):
        if not name.replace("-", "").isalnum():
            raise ValueError(name)
        path = os.path.join(self.directory, name + ".pem")
        with self.lock:
            if not os.path.exists(path):
                if name.startswith("ec"):
                    how = ["-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256"]
                else:
                    how = ["-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:2048"]
                openssl("genpkey", *how, "-out", path + ".new")
                os.replace(path + ".new", path)
        return path

    def algorithm(self, name):
        return "ES256" if name.startswith("ec") else "RS256"

    def jwk(self, name):
        path = self.path(name)
        with self.lock:
            if name not in self.jwks:
                if name.startswith("ec"):
                    point = openssl("pkey", "-in", path, "-pubout", "-outform", "DER")[-65:]
                    assert point[0] == 4, point
                    self.jwks[name] = {"kty": "EC", "crv": "P-256", "x": b64(point[1:33]), "y": b64(point[33:])}
                else:
                    modulus = openssl("rsa", "-in", path, "-noout", "-modulus").decode().strip()
                    self.jwks[name] = {"kty": "RSA", "e": "AQAB",
                                       "n": b64(bytes.fromhex(modulus.split("=", 1)[1]))}
            return {**self.jwks[name], "kid": name, "use": "sig", "alg": self.algorithm(name)}

    def public_pem(self, name):
        return openssl("pkey", "-in", self.path(name), "-pubout")

    def sign(self, name, text):
        signature = openssl("dgst", "-sha256", "-sign", self.path(name), data=text)
        if not name.startswith("ec"):
            return signature
        # ECDSA comes out as DER; a token has the two numbers one after
        # the other, 32 bytes each.
        assert signature[0] == 0x30, signature
        at = 2 if signature[1] < 0x80 else 2 + (signature[1] & 0x7F)
        numbers = []
        for _ in range(2):
            assert signature[at] == 0x02, signature
            length = signature[at + 1]
            numbers.append(int.from_bytes(signature[at + 2:at + 2 + length], "big"))
            at += 2 + length
        return b"".join(number.to_bytes(32, "big") for number in numbers)


class Service(http.server.ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, settings):
        super().__init__(("127.0.0.1", settings.port), Handler)
        self.settings = settings
        self.keys = Keys(settings.out)
        self.lock = threading.Lock()
        self.asked = {}   # The id of a request to sign in -> what it asked for.
        self.codes = {}   # A code -> who it is about and what it was asked with.
        self.context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.context.load_cert_chain(settings.cert, settings.key)

    def get_request(self):
        connection, address = super().get_request()
        # The handshake is the handler's thread's to wait for.
        return self.context.wrap_socket(connection, server_side=True, do_handshake_on_connect=False), address

    def handle_error(self, request, client_address):
        # A caller that hangs up, or does not trust the certificate, is its
        # own business.
        pass

    def issuer(self, realm):
        return f"https://{self.settings.name}:{self.server_address[1]}/{realm}"

    def realm(self, realm):
        """What the realm is told to be; nothing if there is no such file."""
        if not realm.replace("-", "").isalnum():
            return None
        try:
            with open(os.path.join(self.settings.out, realm + ".json"), encoding="utf-8") as file:
                told = json.load(file)
        except FileNotFoundError:
            return None
        return {"client_id": "gcse", "client_secret": "", "auth": "basic", "people": {},
                "published": ["rsa1", "ec1"], "sign_with": "rsa1", "description": {}, "fault": None, **told}

    def note(self, **entry):
        with self.lock:
            with open(os.path.join(self.settings.out, "requests.jsonl"), "a", encoding="utf-8") as file:
                file.write(json.dumps({"at": time.time(), **entry}, ensure_ascii=False) + "\n")


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, format, *arguments):
        pass

    def setup(self):
        super().setup()
        self.request.settimeout(30)

    def give(self, status, body, content_type="application/json", headers=()):
        data = body if isinstance(body, bytes) else (
            json.dumps(body).encode() if content_type == "application/json" else body.encode())
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        for name, value in headers:
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(data)

    def split(self):
        address = urllib.parse.urlsplit(self.path)
        parts = address.path.strip("/").split("/", 1)
        query = {name: values[-1] for name, values in urllib.parse.parse_qs(address.query, True).items()}
        return parts[0], parts[1] if len(parts) > 1 else "", query

    def do_GET(self):
        realm, rest, query = self.split()
        told = self.server.realm(realm)
        if told is None:
            return self.give(404, {"error": "not_found"})
        issuer = self.server.issuer(realm)
        if rest == ".well-known/openid-configuration":
            self.server.note(realm=realm, what="description")
            methods = ["client_secret_post"] if told["auth"] == "post" else ["client_secret_basic"]
            return self.give(200, {
                "issuer": issuer,
                "authorization_endpoint": issuer + "/auth",
                "token_endpoint": issuer + "/token",
                "jwks_uri": issuer + "/keys",
                "response_types_supported": ["code"],
                "subject_types_supported": ["public"],
                "id_token_signing_alg_values_supported": ["RS256", "ES256"],
                "token_endpoint_auth_methods_supported": methods,
                **told["description"],
            })
        if rest == "keys":
            self.server.note(realm=realm, what="keys", published=told["published"])
            return self.give(200, {"keys": [self.server.keys.jwk(name) for name in told["published"]]})
        if rest == "auth":
            return self.sign_in_page(realm, told, query)
        if rest == "continue":
            return self.send_back(realm, told, query)
        return self.give(404, {"error": "not_found"})

    def sign_in_page(self, realm, told, query):
        self.server.note(realm=realm, what="auth", query=query)
        wrong = None
        if query.get("response_type") != "code":
            wrong = "response_type"
        elif query.get("client_id") != told["client_id"]:
            wrong = "client_id"
        elif "openid" not in query.get("scope", "").split():
            wrong = "scope"
        elif not query.get("redirect_uri") or not query.get("state"):
            wrong = "redirect_uri or state"
        elif query.get("code_challenge_method") != "S256" or not query.get("code_challenge"):
            wrong = "code_challenge"
        if wrong:
            return self.give(400, f"<!doctype html><title>Sign in</title><p>The request is not right: {wrong}.",
                             "text/html; charset=utf-8")
        asked = secrets.token_hex(8)
        with self.server.lock:
            self.server.asked[asked] = query
        links = "".join(
            f'<li><a href="/{realm}/continue?request={asked}&amp;as={urllib.parse.quote(name)}">'
            f"{html.escape(name)}</a></li>"
            for name in told["people"])
        self.give(200, f'<!doctype html><html lang="en"><meta charset="utf-8"><title>Sign in</title>'
                       f'<h1>Sign in at {html.escape(realm)}</h1><p>Who are you?</p>'
                       f'<ul data-request="{asked}">{links}</ul></html>',
                  "text/html; charset=utf-8")

    def send_back(self, realm, told, query):
        with self.server.lock:
            asked = self.server.asked.pop(query.get("request", ""), None)
        person = told["people"].get(query.get("as", ""))
        if asked is None or person is None:
            return self.give(400, "<!doctype html><title>Sign in</title><p>There is no such request or person.",
                             "text/html; charset=utf-8")
        back = {"state": asked["state"]}
        if person.get("deny"):
            back["error"] = "access_denied"
        else:
            code = secrets.token_urlsafe(24)
            with self.server.lock:
                self.server.codes[code] = {"realm": realm, "asked": asked, "person": person, "used": False}
            back["code"] = code
        joint = "&" if "?" in asked["redirect_uri"] else "?"
        self.server.note(realm=realm, what="back", person=query.get("as"), denied="error" in back)
        self.give(303, "", "text/plain",
                  [("Location", asked["redirect_uri"] + joint + urllib.parse.urlencode(back))])

    def do_POST(self):
        realm, rest, _ = self.split()
        told = self.server.realm(realm)
        if told is None or rest != "token":
            return self.give(404, {"error": "not_found"})
        length = int(self.headers.get("Content-Length", "0"))
        form = {name: values[-1]
                for name, values in urllib.parse.parse_qs(self.rfile.read(length).decode(), True).items()}

        # Who the client is, the way the realm takes it and no other.
        shown = None
        how = None
        header = self.headers.get("Authorization", "")
        if header.startswith("Basic "):
            how = "basic"
            name, _, secret = base64.b64decode(header[6:]).decode().partition(":")
            shown = (urllib.parse.unquote_plus(name), urllib.parse.unquote_plus(secret))
        elif "client_secret" in form:
            how = "post"
            shown = (form.get("client_id", ""), form["client_secret"])
        client = how == told["auth"] and shown == (told["client_id"], told["client_secret"])
        fault = told["fault"]
        entry = {"realm": realm, "what": "token", "client": client, "how": how, "fault": fault,
                 "grant_type": form.get("grant_type"), "redirect_uri": form.get("redirect_uri"),
                 "verifier": bool(form.get("code_verifier"))}
        if not client:
            self.server.note(**entry, answer="invalid_client")
            return self.give(401, {"error": "invalid_client"})
        if fault == "server-error":
            self.server.note(**entry, answer="server_error")
            return self.give(500, {"error": "server_error"})
        if fault == "refuse" or form.get("grant_type") != "authorization_code":
            self.server.note(**entry, answer="invalid_grant")
            return self.give(400, {"error": "invalid_grant", "error_description": "The code is not taken."})

        lenient = fault == "lenient"
        with self.server.lock:
            code = self.server.codes.get(form.get("code", ""))
            good = code is not None and code["realm"] == realm and (lenient or not code["used"])
            if good:
                code["used"] = True
        if good and not lenient:
            challenge = b64(hashlib.sha256(form.get("code_verifier", "").encode()).digest())
            good = (form.get("redirect_uri") == code["asked"]["redirect_uri"]
                    and hmac.compare_digest(challenge, code["asked"]["code_challenge"]))
        if not good:
            self.server.note(**entry, answer="invalid_grant")
            return self.give(400, {"error": "invalid_grant", "error_description": "The code is not taken."})

        now = int(time.time())
        person = {name: value for name, value in code["person"].items() if name != "deny"}
        claims = {"iss": self.server.issuer(realm), "aud": told["client_id"], "exp": now + 300, "iat": now,
                  "nonce": code["asked"].get("nonce"), **person}
        if fault == "issuer":
            claims["iss"] += "/other"
        elif fault == "audience":
            claims["aud"] = "another-client"
        elif fault == "expired":
            claims.update(exp=now - 3600, iat=now - 7200)
        elif fault == "future":
            claims.update(iat=now + 3600, nbf=now + 3600, exp=now + 7200)
        elif fault == "nonce":
            claims["nonce"] = "0" * 64
        elif fault == "no-nonce":
            del claims["nonce"]

        key = told["sign_with"]
        header = {"alg": self.server.keys.algorithm(key), "kid": key, "typ": "JWT"}
        signer = key
        if fault == "signature":
            signer = "ec-stranger" if key.startswith("ec") else "stranger"
        elif fault == "unknown-key":
            signer = header["kid"] = "ec-stranger" if key.startswith("ec") else "stranger"
        elif fault == "none":
            header = {"alg": "none", "typ": "JWT"}
        elif fault == "hmac":
            header["alg"] = "HS256"
        text = (b64(json.dumps(header).encode()) + "." + b64(json.dumps(claims).encode())).encode()
        if fault == "none":
            signature = b""
        elif fault == "hmac":
            signature = hmac.new(self.server.keys.public_pem(key), text, hashlib.sha256).digest()
        else:
            signature = self.server.keys.sign(signer, text)
        answer = {"access_token": secrets.token_urlsafe(16), "token_type": "Bearer", "expires_in": 300,
                  "id_token": text.decode() + "." + b64(signature)}
        if fault == "no-token":
            del answer["id_token"]
        elif fault == "garbage":
            answer["id_token"] = "this.is.no-token"
        self.server.note(**entry, answer="token", kid=header.get("kid"), algorithm=header["alg"])
        self.give(200, answer)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", required=True)
    parser.add_argument("--cert", required=True)
    parser.add_argument("--key", required=True)
    parser.add_argument("--port", type=int, default=0)
    parser.add_argument("--name", default="127.0.0.1")
    settings = parser.parse_args()
    service = Service(settings)
    print(json.dumps({"port": service.server_address[1]}), flush=True)
    try:
        service.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
