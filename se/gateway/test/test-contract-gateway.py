#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""The gateway against the description of the API.

    test-contract-gateway.py PATH/TO/gcse-gateway PATH/TO/gcse-server PATH/TO/openapi.yaml

Every operation that the description says the gateway answers is carried
out through it, and every request and answer is held against
se/api/openapi.yaml: what is a company's books by the same scenario as the
book host's own test, passed on by the gateway, and what is the gateway's
own (signing in, the account, users, members, companies, the log, the
sign-in services) here.

The companies are kept where the gateway keeps them: in SQLite, and once
more in PostgreSQL, with the control database there too, where GCSE_PG_URL
says that util/se/pg-env runs a server.

Exits with 77 (skipped) where PyYAML or jsonschema is missing, unless
GCSE_REQUIRE_CONTRACT is set.
"""

import atexit
import base64
import email
import email.policy
import hashlib
import hmac
import http.client
import importlib.util
import json
import os
import re
import shutil
import struct
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
SERVER_TESTS = os.path.join(HERE, "..", "..", "server", "test")
sys.path.insert(0, HERE)
sys.path.insert(0, SERVER_TESTS)

try:
    import yaml
    import jsonschema  # noqa: F401
except ImportError as error:
    print(f"test-contract-gateway: {error}", file=sys.stderr)
    sys.exit(1 if os.environ.get("GCSE_REQUIRE_CONTRACT") else 77)

from gateway import Gateway, token_of  # noqa: E402
from mailsink import Sink, certificate, have_openssl  # noqa: E402
from signinservice import Service, sign_in_through  # noqa: E402
from bookhost import Answer, EventStream, test_language  # noqa: E402

# The book host's own test of the contract: the description read, and the
# scenario over a company's books.
_spec = importlib.util.spec_from_file_location("server_contract", os.path.join(SERVER_TESTS, "test-contract.py"))
server_contract = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(server_contract)

PASSWORD = "kontraktets-långa-lösenord"


class Through:
    """A company as it is reached through the gateway by one caller: what
    the scenario of the book host's test asks of a book host."""

    def __init__(self, gateway, port, company, key):
        self.gateway = gateway
        self.port = port
        self.url = f"http://127.0.0.1:{port}"
        self.company = company
        self.key = key

    @property
    def base(self):
        return f"/api/v1/companies/{self.company}"

    def headers(self, extra=None, login=True):
        headers = dict(extra or {})
        if login:
            headers.setdefault("Authorization", "Bearer " + self.key)
        return headers

    def request(self, method, path, body=None, headers=None, login=True):
        headers = self.headers(headers, login)
        data = body
        if body is not None and not isinstance(body, bytes):
            data = json.dumps(body).encode()
            headers.setdefault("Content-Type", "application/json")
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=120)
        try:
            connection.request(method, path, body=data, headers=headers)
            response = connection.getresponse()
            return Answer(response.status, response.getheaders(), response.read())
        finally:
            connection.close()

    def events(self, client=None):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=30)
        connection.request("GET", self.base + "/events" + ("?client=" + client if client else ""),
                           headers=self.headers())
        return EventStream(connection, connection.getresponse())


# The operations of mail, which need an SMTP server that is trusted: not
# carried out where openssl is not there to make its certificate.
MAIL_OPERATIONS = {"getServerMailAccount", "setServerMailAccount", "removeServerMailAccount",
                   "testServerMailAccount", "listServerMail", "getMailAccount", "setMailAccount",
                   "removeMailAccount", "testMailAccount", "listSentMail", "sendMail"}


def mail(host, client, sink, browser):
    """The mail accounts, a message with a report, the logs, an invitation."""
    get, post, call = client.get, client.post, client.call
    company = f"/api/v1/companies/{host.company}"
    account = {"host": "127.0.0.1", "port": sink.port, "security": "starttls", "from_name": "Kontraktsbolaget",
               "from_address": "info@kontrakt.se", "reply_to": "svar@kontrakt.se", "signature": "Hälsningar"}
    get(company + "/mail-account", expect=404)
    call("PUT", company + "/mail-account", {**account, "port": 0}, expect=400)
    call("PUT", company + "/mail-account", account, expect=200)
    assert get(company + "/mail-account").json["password_set"] is False
    post(company + "/mail-account/test", {"to": "prov@kontrakt.se"}, expect=200)
    report = "/reports/trial-balance?from=2026-01-01&to=2026-12-31&format=pdf"
    pdf = get("/api/v1/server", login=False).json["pdf"]
    message = {"to": ["kund@kontrakt.se"], "subject": "Saldobalans", "text": "Hej!",
               "attachments": [report] if pdf else []}
    sent = post(company + "/mail", message, headers={"Idempotency-Key": "kontraktet-0001"})
    again = post(company + "/mail", message, headers={"Idempotency-Key": "kontraktet-0001"})
    assert again.json["id"] == sent.json["id"]
    post(company + "/mail", message, expect=400)
    page = get(company + "/mail?limit=1")
    get(company + f"/mail?limit=1&after={page.json['next']}")
    # The server's account is set in a browser, and sends invitations.
    call("PUT", "/api/v1/mail-account", account, expect=403)
    call("PUT", "/api/v1/mail-account", account, headers=browser, login=False, expect=200)
    get("/api/v1/mail-account")
    post("/api/v1/mail-account/test", {"to": "prov@kontrakt.se"}, expect=200)
    made = post("/api/v1/users", {"username": "gun", "email": "gun@kontrakt.se", "send_link": True})
    assert "url" not in made.json["link"] and made.json["link"]["invitation"]["sent"], made
    linked = post("/api/v1/users/gun/password-link", {"send": True}, headers=browser, login=False)
    assert linked.json["invitation"]["sent"], linked
    call("PATCH", "/api/v1/users/gun", {"email": "gun.ek@kontrakt.se"}, headers=browser, login=False, expect=200)
    page = get("/api/v1/mail?limit=1")
    get(f"/api/v1/mail?limit=1&after={page.json['next']}")
    call("DELETE", "/api/v1/mail-account", headers=browser, login=False, expect=204)
    call("DELETE", company + "/mail-account", expect=204)
    get(company + "/mail-account", expect=404)


# The operations of the sign-in services, which need a service that is
# trusted: not carried out where openssl is not there either.
SIGN_IN_OPERATIONS = {"listSignInServices", "addSignInService", "getSignInService", "changeSignInService",
                      "removeSignInService", "unlinkUserIdentity"}


def sign_in_services(client, service, browser):
    """A sign-in service of the organisation's: added, changed and taken
    away by an administrator in a browser. Signing in through one is the
    browser's own way (test-oidc.py), outside the API."""
    get, post, call = client.get, client.post, client.call
    services = "/api/v1/sign-in-services"
    service.tell("main", client_id="gcse", client_secret="kontraktets-hemlighet", people={})
    service.tell("other", client_id="gcse", client_secret="kontraktets-hemlighet", people={})
    wanted = {"id": "main", "name": "Byråns konto", "issuer": service.issuer("main"), "client_id": "gcse",
              "client_secret": "kontraktets-hemlighet"}
    assert get(services).json == {"items": []}
    # A key reads and changes nothing; what is not a service is not added.
    post(services, wanted, expect=403)
    post(services, {**wanted, "issuer": "http://127.0.0.1/main"}, headers=browser, expect=422, login=False)
    post(services, {**wanted, "id": "Main!"}, headers=browser, expect=422, login=False)
    made = post(services, wanted, headers=browser, login=False)
    assert made.json["id"] == "main" and made.json["enabled"] and made.json["users"] == 0, made
    assert "client_secret" not in made.json, made
    post(services, wanted, headers=browser, expect=409, login=False)
    assert [one["id"] for one in get(services).json["items"]] == ["main"]
    assert get(services + "/main").json["issuer"] == service.issuer("main")
    get(services + "/nowhere", expect=404)
    # It is on the page where one signs in.
    server = get("/api/v1/server", login=False).json
    assert server["sign_in"] == ["password", "oidc"], server
    assert server["sign_in_services"] == [{"id": "main", "name": "Byråns konto"}], server

    changed = call("PATCH", services + "/main", {"name": "Byrån", "trust_email": True}, headers=browser, expect=200,
                   login=False)
    assert changed.json["name"] == "Byrån" and changed.json["trust_email"] is True, changed
    call("PATCH", services + "/main", {"name": "Med nyckel"}, expect=403)
    # Somebody whom the service knows becomes a user here, linked to it;
    # the link is an administrator's to take away.
    service.tell("main", people={"nils": {"sub": "main-nils", "name": "Nils Ny"}})
    call("PATCH", services + "/main", {"create_users": True}, headers=browser, expect=200, login=False)
    status, location, _ = sign_in_through(client.host.port, service, "main", "nils")
    assert (status, location) == (303, "/"), (status, location)
    linked = [one["username"] for one in get("/api/v1/users").json["items"]
              if one["sign_in_services"] == ["main"]]
    assert len(linked) == 1, linked
    call("DELETE", f"/api/v1/users/{linked[0]}/identities/main", expect=403)
    call("DELETE", f"/api/v1/users/{linked[0]}/identities/main", headers=browser, expect=204, login=False)
    call("PATCH", services + "/main", {"create_users": False}, headers=browser, expect=200, login=False)
    # With another issuer the secret is given again.
    call("PATCH", services + "/main", {"issuer": service.issuer("other")}, headers=browser, expect=422, login=False)
    call("PATCH", services + "/main", {"issuer": service.issuer("other"), "client_secret": "kontraktets-hemlighet"},
         headers=browser, expect=200, login=False)
    call("PATCH", services + "/main", {"enabled": False}, headers=browser, expect=200, login=False)
    assert get("/api/v1/server", login=False).json["sign_in"] == ["password"]

    # Nobody is linked to it, so there is no link to take away.
    call("DELETE", "/api/v1/users/berit/identities/main", headers=browser, expect=404, login=False)
    call("DELETE", "/api/v1/users/berit/identities/main", expect=403)
    call("DELETE", services + "/main", expect=403)
    call("DELETE", services + "/main", headers=browser, expect=204, login=False)
    call("DELETE", services + "/main", headers=browser, expect=404, login=False)
    assert get(services).json == {"items": []}


def totp(secret, ahead=0):
    """The code that an authenticator app shows for the secret now, or
    for a step ahead, which the gateway takes too."""
    key = base64.b32decode(secret + "=" * (-len(secret) % 8))
    digest = hmac.new(key, struct.pack(">Q", int(time.time()) // 30 + ahead), hashlib.sha1).digest()
    offset = digest[-1] & 15
    number = struct.unpack(">I", digest[offset:offset + 4])[0] & 0x7FFFFFFF
    return f"{number % 1000000:06d}"


def two_factor(client, browser, origin, username, password):
    """A second factor on the account of the browser's user, who is an
    administrator: on, new recovery codes, off, and taken away by an
    administrator; and the organisation's rule about it. The browser is
    signed in when it is over, as it was."""
    get, post, call = client.get, client.post, client.call
    factor = "/api/v1/account/two-factor"
    assert get(factor, headers=browser, login=False).json == {"enabled": False, "required": False}
    post(factor + "/setup", {"password": "inte-det-rätta-lösenordet"}, headers=browser, expect=400, login=False)
    setup = post(factor + "/setup", {"password": password}, headers=browser, expect=200, login=False)
    on = post(factor, {"code": totp(setup.json["secret"])}, headers=browser, expect=200, login=False)
    codes = on.json["recovery_codes"]
    post(factor + "/setup", {"password": password}, headers=browser, expect=409, login=False)
    assert get(factor, headers=browser, login=False).json["recovery_codes_left"] == len(codes) == 10
    # A recovery code is a code where the password is asked for again.
    renewed = post(factor + "/recovery-codes", {"password": password, "code": codes[0]}, headers=browser, expect=200,
                   login=False)
    call("POST", factor + "/removal", {"password": password, "code": renewed.json["recovery_codes"][0]},
         headers=browser, expect=204, login=False)
    call("POST", factor + "/removal", {"password": password, "code": "123456"}, headers=browser, expect=409,
         login=False)

    # On again, and taken away as for one who has lost their phone: by an
    # administrator in a browser, never with a key. Whoever was signed in
    # as the user is not any more.
    setup = post(factor + "/setup", {"password": password}, headers=browser, expect=200, login=False)
    post(factor, {"code": totp(setup.json["secret"], ahead=1)}, headers=browser, expect=200, login=False)
    assert get(f"/api/v1/users/{username}").json["two_factor"] is True
    call("DELETE", f"/api/v1/users/{username}/two-factor", expect=403)
    call("DELETE", f"/api/v1/users/{username}/two-factor", headers=browser, expect=204, login=False)
    get("/api/v1/session", headers=browser, expect=401, login=False)
    opened = post("/api/v1/session", {"username": username, "password": password}, headers=origin, login=False)
    browser.update({"Cookie": opened.headers["set-cookie"].split(";")[0], "X-GCSE-CSRF": opened.json["csrf_token"]})

    # Whether everybody needs one is the organisation's to say, in a browser.
    assert get("/api/v1/sign-in-settings").json == {"two_factor_required": False}
    call("PUT", "/api/v1/sign-in-settings", {"two_factor_required": True}, expect=403)
    call("PUT", "/api/v1/sign-in-settings", {"two_factor_required": "yes"}, headers=browser, expect=400, login=False)
    assert call("PUT", "/api/v1/sign-in-settings", {"two_factor_required": False}, headers=browser, expect=200,
                login=False).json == {"two_factor_required": False}


def programs(client, browser):
    """A program that is let in with a code: it asks, the user who is
    signed in at the browser looks at what asks and says yes or no, and
    the program is told. What it gets is a session of its own kind."""
    get, post, call = client.get, client.post, client.call
    post("/api/v1/device-codes", {"name": "gcse p\u00e5 kontoret"}, expect=400, login=False)
    asked = post("/api/v1/device-codes", {"name": "gcse on kontoret"}, login=False)
    token = "/api/v1/device-codes/token"
    code = {"device_code": asked.json["device_code"]}
    assert post(token, code, expect=200, login=False).json["status"] == "pending"
    post(token, code, expect=429, login=False)
    post(token, {"device_code": "0" * 64}, expect=404, login=False)
    request = f"/api/v1/device-codes/{asked.json['user_code']}"
    # A key lets no program in.
    get(request, expect=403)
    assert get(request, headers=browser, login=False).json["name"] == "gcse on kontoret"
    get("/api/v1/device-codes/BBBB-BBBB", headers=browser, expect=404, login=False)
    call("POST", request + "/approval", {"approved": True}, expect=403)
    call("POST", request + "/approval", {"approved": "yes"}, headers=browser, expect=400, login=False)
    call("POST", request + "/approval", {"approved": True}, headers=browser, expect=204, login=False)
    call("POST", request + "/approval", {"approved": True}, headers=browser, expect=404, login=False)
    let_in = post(token, code, expect=200, login=False)
    assert let_in.json["status"] == "approved"
    program = {"Authorization": "Bearer " + let_in.json["token"]}
    assert get("/api/v1/session", headers=program, login=False).json["login"] == "device"
    listed = get("/api/v1/account/sessions", headers=browser, login=False).json["items"]
    assert [one["user_agent"] for one in listed if one["via"] == "device"] == ["gcse on kontoret"]
    call("DELETE", "/api/v1/session", headers=program, expect=204, login=False)
    get("/api/v1/session", headers=program, expect=401, login=False)
    # And a no.
    other = post("/api/v1/device-codes", {"name": "gcse"}, login=False)
    call("POST", f"/api/v1/device-codes/{other.json['user_code']}/approval", {"approved": False}, headers=browser,
         expect=204, login=False)
    post(token, {"device_code": other.json["device_code"]}, expect=403, login=False)


def organisations(client, gateway, browser, origin):
    """The organisations. The one of the request, for its administrators;
    all of them, for the owner of the server, who is named on the server
    itself and acts as a person; and a guest, who is asked in, says yes,
    leaves, and is taken away. The browser is berit's, whose home is the
    first organisation and who is an administrator of it."""
    get, post, call = client.get, client.post, client.call
    one, all_of_them = "/api/v1/organisation", "/api/v1/organisations"

    # The one that the request is in.
    mine = get(one).json
    assert mine["short_name"] == "testbyran-ab" and mine["suspended"] is False, mine
    renamed = call("PATCH", one, {"name": "Testbyrån i Ekshärad AB"}, expect=200)
    assert renamed.json["name"] == "Testbyrån i Ekshärad AB" and renamed.json["short_name"] == "testbyran-ab"
    call("PATCH", one, {"short_name": "annat"}, expect=400)
    # Its page to sign in at is asked for by its short name.
    page = get("/api/v1/server?organisation=testbyran-ab", login=False).json
    assert page["organisation"]["short_name"] == "testbyran-ab", page
    get("/api/v1/server?organisation=nowhere", expect=404, login=False)
    get("/api/v1/server?organisation=Not%20One", expect=400, login=False)

    # Nobody looks after the server through the API until somebody is
    # named on the server itself; and then as a person, never with a key.
    get(all_of_them, headers=browser, expect=403, login=False)
    get("/api/v1/server/audit-log", headers=browser, expect=403, login=False)
    gateway.json("user", "set", "berit", "--server-owner", "yes")
    assert "organisations.manage" in get("/api/v1/session", headers=browser, login=False).json["permissions"]
    get(all_of_them, expect=403)
    assert [each["short_name"] for each in get(all_of_them, headers=browser, login=False).json["items"]] == [
        "testbyran-ab"]

    # Another organisation, with a new user as its first administrator.
    wanted = {"name": "Andra Byrån AB", "short_name": "andra",
              "administrator": {"username": "carl", "display_name": "Carl Ek"}}
    post(all_of_them, wanted, expect=403)
    post(all_of_them, {**wanted, "administrator": {"username": "berit", "display_name": "Berit"}}, headers=browser,
         expect=400, login=False)
    made = post(all_of_them, wanted, headers=browser, login=False)
    assert made.json["organisation"]["short_name"] == "andra", made
    assert made.json["administrator"] == {"username": "carl", "pending": False}, made
    post(all_of_them, {**wanted, "administrator": {"username": "carl"}}, headers=browser, expect=409, login=False)
    # And one whose first administrator has an account already: asked in.
    third = post(all_of_them, {"name": "Tredje Byrån", "administrator": {"username": "anna"}}, headers=browser,
                 login=False)
    assert third.json["administrator"] == {"username": "anna", "pending": True} and "link" not in third.json, third
    assert third.json["organisation"]["short_name"] == "tredje-byran", third
    assert len(get(all_of_them, headers=browser, login=False).json["items"]) == 3
    assert get(all_of_them + "/andra", headers=browser, login=False).json["name"] == "Andra Byrån AB"
    get(all_of_them + "/nowhere", headers=browser, expect=404, login=False)
    changed = call("PATCH", all_of_them + "/andra", {"name": "Andra Byrån", "short_name": "andra-byran"},
                   headers=browser, expect=200, login=False)
    assert changed.json["short_name"] == "andra-byran", changed
    call("PATCH", all_of_them + "/andra-byran", {"short_name": "testbyran-ab"}, headers=browser, expect=409,
         login=False)
    call("PATCH", all_of_them + "/andra-byran", {"suspended": False}, expect=403)

    # Its administrator chooses a password and signs in: what he asks is
    # asked in his own organisation, where nothing of the first one is.
    call("POST", "/api/v1/password-link", {"token": token_of(made.json["link"]["url"]), "password": PASSWORD},
         headers=origin, expect=204, login=False)
    opened = post("/api/v1/session", {"username": "carl", "password": PASSWORD}, headers=origin, login=False)
    assert opened.json["organisation"]["short_name"] == "andra-byran", opened
    carl = {**origin, "Cookie": opened.headers["set-cookie"].split(";")[0], "X-GCSE-CSRF": opened.json["csrf_token"]}
    assert [user["username"] for user in get("/api/v1/users", headers=carl, login=False).json["items"]] == ["carl"]
    assert get("/api/v1/companies?all=true", headers=carl, login=False).json["items"] == []
    get("/api/v1/users/anna", headers=carl, expect=404, login=False)
    get(all_of_them, headers=carl, expect=403, login=False)

    # He asks berit in as a guest. Until she has said yes she has nothing
    # there, and the organisation is none of hers to ask in.
    there = {**browser, "X-GCSE-Organisation": "andra-byran"}
    get("/api/v1/session", headers=there, expect=404, login=False)
    asked = post("/api/v1/users", {"username": "berit", "guest": True}, headers=carl, login=False)
    assert asked.json["user"]["guest"] is True and asked.json["user"]["pending"] is True, asked
    assert "link" not in asked.json, asked
    own = get("/api/v1/account/organisations", headers=browser, login=False).json["items"]
    assert [(each["short_name"], each["home"], each["pending"], each["current"]) for each in own] == [
        ("testbyran-ab", True, False, True), ("andra-byran", False, True, False)], own
    assert own[1]["asked_by"] == "carl", own
    get("/api/v1/session", headers=there, expect=404, login=False)
    # A key says neither yes nor no.
    call("POST", "/api/v1/account/organisations/tredje-byran", expect=403)
    call("POST", "/api/v1/account/organisations/andra-byran", headers=browser, expect=204, login=False)
    call("POST", "/api/v1/account/organisations/andra-byran", headers=browser, expect=409, login=False)
    call("POST", "/api/v1/account/organisations/tredje-byran", headers=browser, expect=404, login=False)
    # A guest there, she is seen as that organisation sees her.
    session = get("/api/v1/session", headers=there, login=False).json
    assert session["organisation"]["short_name"] == "andra-byran", session
    assert session["organisation"]["administrator"] is False, session
    get("/api/v1/users", headers=there, expect=403, login=False)
    # Her account is her home's to change.
    call("PATCH", "/api/v1/users/berit", {"display_name": "Berit hos Carl"}, headers=carl, expect=403, login=False)

    # Shut, the organisation lets nobody do anything in it; its members
    # are still told who they are and which organisations they have.
    shut = call("PATCH", all_of_them + "/andra-byran", {"suspended": True}, headers=browser, expect=200, login=False)
    assert shut.json["suspended"] is True, shut
    get("/api/v1/users", headers=carl, expect=403, login=False)
    assert get("/api/v1/session", headers=carl, login=False).json["organisation"]["short_name"] == "andra-byran"
    assert [each["suspended"] for each in get("/api/v1/account/organisations", headers=carl,
                                                login=False).json["items"]] == [True]
    call("PATCH", all_of_them + "/andra-byran", {"suspended": False}, headers=browser, expect=200, login=False)
    get("/api/v1/users", headers=carl, login=False)

    # She leaves, is asked in again, and is taken away. Her home is not
    # left, and nobody is taken away from their home.
    call("DELETE", "/api/v1/account/organisations/testbyran-ab", headers=browser, expect=409, login=False)
    call("DELETE", "/api/v1/account/organisations/andra-byran", headers=browser, expect=204, login=False)
    get("/api/v1/session", headers=there, expect=404, login=False)
    post("/api/v1/users", {"username": "berit", "guest": True}, headers=carl, login=False)
    call("DELETE", "/api/v1/users/berit", headers=carl, expect=204, login=False)
    call("DELETE", "/api/v1/users/berit", headers=carl, expect=404, login=False)
    call("DELETE", "/api/v1/users/carl", headers=carl, expect=409, login=False)
    call("DELETE", "/api/v1/users/berit", expect=409)
    assert len(get("/api/v1/account/organisations", headers=browser, login=False).json["items"]) == 1

    # What was done to the server as a whole, a page at a time; what was
    # done in an organisation is not there.
    page = get("/api/v1/server/audit-log?limit=2", headers=browser, login=False)
    assert len(page.json["items"]) == 2 and "next" in page.json, page
    rest = get(f"/api/v1/server/audit-log?limit=100&after={page.json['next']}", headers=browser, login=False)
    actions = {entry["action"] for entry in page.json["items"] + rest.json["items"]}
    assert {"owner.set", "organisation.created", "organisation.changed"} <= actions, actions
    assert not {"user.created", "guest.asked", "session.opened"} & actions, actions
    get("/api/v1/server/audit-log", expect=403)
    call("DELETE", "/api/v1/session", headers=carl, expect=204, login=False)


# Registration, which sends its links with an account of the server's own.
REGISTRATION_OPERATIONS = {"register", "confirmRegistration", "listRegistrations", "getRegistration",
                           "decideRegistration"}


def registrations(client, browser, origin, sink):
    """One who asks for an organisation of their own: the address is shown
    to be theirs with the link that was sent to it, and the owner of the
    server, whose browser this is, says yes."""
    get, post = client.get, client.post
    path = "/api/v1/registrations"
    assert get("/api/v1/server", login=False).json["registration"] == "approval"
    asked = {"organisation": "Fjärde Byrån AB", "username": "doris", "display_name": "Doris Dal",
             "email": "doris@kontrakt.se"}
    # From a page of the server's own, and with a name that is nobody's.
    post(path, asked, expect=403, login=False)
    post(path, {**asked, "username": "anna"}, headers=origin, expect=409, login=False)
    post(path, {"organisation": "Fjärde Byrån AB"}, headers=origin, expect=400, login=False)
    before = len(sink.messages())
    sent = post(path, asked, headers=origin, expect=202, login=False)
    assert set(sent.json) == {"expires_at"}, sent
    letter = sink.messages()[before]
    assert letter["to"] == ["doris@kontrakt.se"], letter
    text = email.message_from_bytes(letter["data"], policy=email.policy.default).get_body().get_content()
    token = re.search(r"/register#confirm=([0-9a-f]{64})", text).group(1)
    # Not listed until the link has been followed.
    assert get(path + "?all=true", headers=browser, login=False).json["items"] == []
    post(path + "/confirmation", {"token": "0" * 64}, headers=origin, expect=404, login=False)
    confirmed = post(path + "/confirmation", {"token": token}, headers=origin, expect=200, login=False)
    assert confirmed.json == {"state": "waiting", "organisation": "Fjärde Byrån AB", "username": "doris"}, confirmed
    post(path + "/confirmation", {"token": token}, headers=origin, expect=404, login=False)

    # The owner of the server answers, as a person.
    get(path, expect=403)
    waiting = get(path, headers=browser, login=False).json["items"]
    assert [(one["username"], one["state"]) for one in waiting] == [("doris", "waiting")], waiting
    one = f"{path}/{waiting[0]['id']}"
    assert get(one, headers=browser, login=False).json == waiting[0]
    get(f"{path}/{'0' * 32}", headers=browser, expect=404, login=False)
    post(one + "/decision", {"approve": True}, expect=403)
    post(one + "/decision", {"approve": "yes"}, headers=browser, expect=400, login=False)
    decided = post(one + "/decision", {"approve": True}, headers=browser, expect=200, login=False)
    assert decided.json["told"] is True and "link" not in decided.json, decided
    assert decided.json["registration"]["state"] == "approved", decided
    post(one + "/decision", {"approve": False}, headers=browser, expect=409, login=False)
    assert get(path + "?all=false", headers=browser, login=False).json["items"] == []
    listed = get(path + "?all=true", headers=browser, login=False).json["items"]
    assert [each["state"] for each in listed] == ["approved"], listed
    made = get("/api/v1/organisations/" + listed[0]["organisation_id"], headers=browser, login=False).json
    assert made["name"] == "Fjärde Byrån AB" and made["usage"]["users"] == 1, made


def own(host, client, gateway, other_company, sink=None, service=None):
    """What the gateway answers itself, each operation at least once."""
    get, post, call = client.get, client.post, client.call

    # The server itself; no login.
    get("/api/v1/health", login=False)
    assert get("/api/v1/server", login=False).json["sign_in"] == ["password"]
    description = get("/api/v1/openapi.yaml", login=False)
    assert yaml.safe_load(description.body)["openapi"].startswith("3.1")
    assert get("/api/v1/session").json["login"] == "token"
    get("/api/v1/chart-templates?language=en")
    get("/api/v1/report-layouts?language=sv")

    # A user is added and chooses a password with the link.
    origin = {"Origin": host.url}
    made = post("/api/v1/users", {"username": "berit", "display_name": "Berit Ek"})
    post("/api/v1/users", {"username": "berit"}, expect=409)
    call("POST", "/api/v1/password-link", {"token": token_of(made.json["link"]["url"]), "password": PASSWORD},
         headers=origin, expect=204, login=False)
    # A key changes no password: a link for a user who is there is made
    # in a browser.
    post("/api/v1/users/berit/password-link", expect=403)
    assert len(get("/api/v1/users").json["items"]) == 2
    get("/api/v1/users/berit")
    # Nor does a key make an administrator: it could sign in as her then.
    call("PATCH", "/api/v1/users/berit", {"administrator": True}, expect=403)
    post("/api/v1/users", {"username": "ingen", "administrator": True}, expect=403)
    call("PATCH", "/api/v1/users/berit", {"display_name": "Berit Ek-Lind", "administrator": False, "disabled": False},
         expect=200)
    gateway.json("user", "set", "berit", "--administrator", "yes")

    # She signs in with a browser.
    post("/api/v1/session", {"username": "berit", "password": "inte-hennes-lösenord"}, headers=origin, expect=401,
         login=False)
    opened = post("/api/v1/session", {"username": "berit", "password": PASSWORD}, headers=origin, login=False)
    browser = {**origin, "Cookie": opened.headers["set-cookie"].split(";")[0],
               "X-GCSE-CSRF": opened.json["csrf_token"]}
    assert get("/api/v1/session", headers=browser, login=False).json["login"] == "browser"
    post("/api/v1/users", {"username": "utan-csrf"}, expect=403,
         headers={name: value for name, value in browser.items() if name != "X-GCSE-CSRF"}, login=False)
    # A new link, for one who has forgotten: the administrator hands it over.
    link = post("/api/v1/users/anna/password-link", headers=browser, login=False)
    call("POST", "/api/v1/password-link", {"token": token_of(link.json["url"]), "password": "för kort"},
         headers=origin, expect=400, login=False)

    # Her own account: the password, the sessions, the keys.
    changed = call("PUT", "/api/v1/account/password", {"current_password": PASSWORD, "new_password": PASSWORD + "-2"},
                   headers=browser, expect=200, login=False)
    browser.update({"Cookie": changed.headers["set-cookie"].split(";")[0], "X-GCSE-CSRF": changed.json["csrf_token"]})
    second = post("/api/v1/session", {"username": "berit", "password": PASSWORD + "-2"}, headers=origin, login=False)
    sessions = get("/api/v1/account/sessions", headers=browser, login=False).json["items"]
    assert [session["current"] for session in sessions] == [True, False], sessions
    call("DELETE", f"/api/v1/account/sessions/{sessions[1]['id']}", headers=browser, expect=204, login=False)
    get("/api/v1/session", headers={"Cookie": second.headers["set-cookie"].split(";")[0]}, expect=401, login=False)
    get("/api/v1/account/sessions", expect=403)
    key = post("/api/v1/account/api-keys", {"name": "Kontraktet", "expires_at": "2099-01-01T00:00:00Z"},
               headers=browser, login=False)
    post("/api/v1/account/api-keys", {"name": "Med nyckel"}, expect=403)
    assert [one["id"] for one in get("/api/v1/account/api-keys", headers=browser, login=False).json["items"]] == [
        key.json["id"]]
    get("/api/v1/account/api-keys")
    call("DELETE", f"/api/v1/account/api-keys/{key.json['id']}", headers=browser, expect=204, login=False)
    call("DELETE", f"/api/v1/account/api-keys/{key.json['id']}", headers=browser, expect=404, login=False)

    # A program that she lets in with a code.
    programs(client, browser)

    # A second factor.
    two_factor(client, browser, origin, "berit", PASSWORD + "-2")

    # The members of a company.
    members = f"/api/v1/companies/{host.company}/members"
    assert [member["role"] for member in get(members).json["items"]] == ["administrator"]
    call("PUT", members + "/berit", {"role": "clerk"}, expect=200)
    call("PUT", members + "/berit", {"role": "owner"}, expect=400)
    call("PUT", members + "/nobody", {"role": "reader"}, expect=404)
    assert len(get(members).json["items"]) == 2
    call("DELETE", members + "/berit", expect=204)
    get(f"/api/v1/companies/{'0' * 32}/members", expect=404)

    # A new company, with its chart; and the same request again.
    wanted = {"name": "Nya Bolaget AB", "organisation_number": "556222-2222", "chart": "bas-2026-ef",
              "language": test_language()}
    company = post("/api/v1/companies", wanted, headers={"Idempotency-Key": "nya-bolaget-0001"})
    assert company.headers["location"] == f"/api/v1/companies/{company.json['id']}"
    again = post("/api/v1/companies", wanted, headers={"Idempotency-Key": "nya-bolaget-0001"})
    assert again.json["id"] == company.json["id"]
    post("/api/v1/companies", {"name": "Utan nyckel AB"}, expect=400)
    gateway.wait_state(company.json["id"], "ready", timeout=120)
    listed = {one["id"]: one for one in get("/api/v1/companies").json["items"]}
    assert listed[company.json["id"]]["state"] == "ready", listed
    assert set(listed) == {host.company, other_company, company.json["id"]}, listed
    assert len(get(f"/api/v1/companies/{company.json['id']}/accounts").json["items"]) > 100

    # Every company there is, for the administrator of the organisation.
    assert len(get("/api/v1/companies?all=true").json["items"]) == 3
    get("/api/v1/companies?all=perhaps", expect=400)

    # Taken away again, by its name and with a browser.
    removal = f"/api/v1/companies/{company.json['id']}/removal"
    call("POST", removal, {"name": "Nya Bolaget"}, headers=browser, expect=409, login=False)
    call("POST", removal, {"name": "Nya Bolaget AB"}, expect=403)
    call("POST", removal, {"name": "Nya Bolaget AB"}, headers=browser, expect=204, login=False)
    call("POST", removal, {"name": "Nya Bolaget AB"}, headers=browser, expect=404, login=False)
    assert len(get("/api/v1/companies?all=true").json["items"]) == 2

    # The log, a page at a time.
    page = get("/api/v1/audit-log?limit=5")
    assert len(page.json["items"]) == 5 and "next" in page.json
    get(f"/api/v1/audit-log?limit=5&after={page.json['next']}")
    about = get(f"/api/v1/audit-log?company={host.company}").json["items"]
    assert about and {entry["company"] for entry in about} == {host.company}
    get("/api/v1/audit-log?limit=0", expect=400)

    # Mail, with the browser of an administrator.
    if sink:
        mail(host, client, sink, browser)

    # The sign-in services, with the same browser.
    if service:
        sign_in_services(client, service, browser)

    # The organisations of the server; from here on it has three.
    organisations(client, gateway, browser, origin)

    # One that is asked for by somebody who is nobody here yet.
    if sink:
        registrations(client, browser, origin, sink)

    # Shut out, she is signed out; and signing out is the end of a session.
    third = post("/api/v1/session", {"username": "berit", "password": PASSWORD + "-2"}, headers=origin, login=False)
    leaving = {**origin, "Cookie": third.headers["set-cookie"].split(";")[0], "X-GCSE-CSRF": third.json["csrf_token"]}
    call("DELETE", "/api/v1/session", headers=leaving, expect=204, login=False)
    get("/api/v1/session", headers=leaving, expect=401, login=False)
    # She looks after the server by now, and such an account is not another
    # administrator's to shut out.
    call("PATCH", "/api/v1/users/berit", {"disabled": True}, expect=403)
    gateway.json("user", "set", "berit", "--server-owner", "no")
    call("PATCH", "/api/v1/users/berit", {"disabled": True}, expect=200)
    get("/api/v1/session", headers=browser, expect=401, login=False)
    call("PATCH", "/api/v1/users/anna", {"disabled": True}, expect=409)


def local(binary, book_host, contract):
    """The gateway on a person's own machine: what only that profile
    answers. The program that started it asks for a code, a browser is let
    in with it, and a company goes out to a file and comes back."""
    gateway = Gateway(binary)
    try:
        del gateway.settings["public-url"]
        gateway.settings.update({"profile": "local", "server-binary": book_host})
        gateway.book_hosts = {"first-backoff-ms": 100}
        gateway.local = {"quit-after-ms": 0}
        gateway.write_config()
        gateway.json("init")
        company = gateway.json("company", "add", "--name", "Lokalbolaget AB", "--administrator", "local",
                               "--language", test_language())
        key = gateway.json("key", "add", "local")["token"]
        port = int(gateway.start()["url"].rsplit(":", 1)[1])
        with open(os.path.join(gateway.data, "run", "local.json")) as file:
            program = {"Authorization": "Bearer " + json.load(file)["secret"]}
        host = Through(gateway, port, company["id"], key)
        client = server_contract.Client(host, contract)
        get, post, call = client.get, client.post, client.call

        about = get("/api/v1/server", login=False).json
        assert (about["profile"], about["sign_in"]) == ("local", ["code"]), about
        # A code is for the program that has the secret, and good once.
        post("/api/v1/local/codes", expect=401, login=False)
        code = post("/api/v1/local/codes", headers=program, login=False).json["code"]
        origin = {"Origin": host.url}
        opened = post("/api/v1/session", {"code": code}, headers=origin, login=False)
        assert opened.json["via"] == "local", opened
        post("/api/v1/session", {"code": code}, headers=origin, expect=401, login=False)
        browser = {**origin, "Cookie": opened.headers["set-cookie"].split(";")[0],
                   "X-GCSE-CSRF": opened.json["csrf_token"]}

        # What is the machine's own is for its user in a browser.
        get("/api/v1/local", expect=403)
        assert get("/api/v1/local", headers=browser, login=False).json["data_dir"] == gateway.data
        assert get("/api/v1/local/backups", headers=browser, login=False).json["items"] == []
        backups = "/api/v1/local/backups"
        post(backups, {"company": company["id"], "to": "/tmp"}, headers=browser, expect=400, login=False)
        post(backups, {"company": "0" * 32}, headers=browser, expect=404, login=False)
        made = post(backups, {"company": company["id"]}, headers=browser, login=False).json
        assert [one["file"] for one in get(backups, headers=browser, login=False).json["items"]] == [made["file"]]
        # Not over the company that is here; when it has been taken away, it comes back.
        post(backups + "/restore", {"file": "../" + made["file"]}, headers=browser, expect=400, login=False)
        post(backups + "/restore", {"file": made["file"]}, headers=browser, expect=409, login=False)
        call("POST", f"/api/v1/companies/{company['id']}/removal", {"name": "Lokalbolaget AB"}, headers=browser,
             expect=204, login=False)
        back = post(backups + "/restore", {"file": made["file"]}, headers=browser, login=False).json
        assert back["company"]["id"] == company["id"], back
        with open(os.path.join(gateway.data, "kopia-som-inte-är-en.gcse-backup"), "wb") as file:
            file.write(b"inte ett arkiv")
        os.rename(file.name, os.path.join(gateway.data, "backups", "trasig.gcse-backup"))
        post(backups + "/restore", {"file": "trasig.gcse-backup"}, headers=browser, expect=422, login=False)
        call("POST", "/api/v1/local/quit", headers=browser, expect=202, login=False)
        assert gateway.process.wait(timeout=120) == 0
    finally:
        gateway.close()


def main():
    if len(sys.argv) != 4:
        print(__doc__, file=sys.stderr)
        return 2
    binary, book_host, description = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]), sys.argv[3]
    with open(description, encoding="utf-8") as file:
        contract = server_contract.Contract(yaml.safe_load(file), "gateway")

    storages = ["sqlite"] + (["postgres"] if os.environ.get("GCSE_PG_URL") else [])
    problems = []
    log = []
    # Also when the test fails: ctest waits for as long as somebody holds its output.
    directory = tempfile.mkdtemp(prefix="gcse-contract-mail-")
    atexit.register(shutil.rmtree, directory, ignore_errors=True)
    sink = None
    if have_openssl():
        cert, key = certificate(directory, "sink")
        sink = Sink(directory, "--starttls", cert, key)
        atexit.register(sink.close)
    service = None
    if have_openssl():
        service = Service(directory)
        atexit.register(service.close)
    for storage in storages:
        gateway = Gateway(binary)
        try:
            gateway.settings.update({"server-binary": book_host, "listen": "127.0.0.1:0"})
            if sink:
                gateway.mail = {"allow-private-hosts": "yes", "ca-file": cert}
                gateway.registration = {"mode": "approval"}
                gateway.server_mail = {"host": "127.0.0.1", "port": sink.port, "from-address": "server@kontrakt.se"}
            if service:
                gateway.sign_in = {"allow-private-hosts": "yes", "ca-file": service.cert}
            gateway.book_hosts = {"first-backoff-ms": 100}
            if storage == "postgres":
                # util/se/pg-env: the role gnc with the password gnc may make
                # databases. What the gateway keeps of its own is on the
                # server too, so that everything it answers is asked for
                # there as well.
                gateway.postgres = {"host": "127.0.0.1", "user": "gnc", "password": "gnc",
                                    "control-database": f"gcse_control_{os.getpid()}"}
            gateway.write_config()
            gateway.init()
            gateway.json("user", "add", "anna", "--admin")
            first = gateway.json("company", "add", "--name", "Kontraktsbolaget", "--administrator", "anna",
                                 "--language", test_language())
            second = gateway.json("company", "add", "--name", "Mallbolaget AB", "--administrator", "anna",
                                  "--language", test_language())
            key = gateway.json("key", "add", "anna")["token"]
            port = int(gateway.start()["url"].rsplit(":", 1)[1])
            for company in (first, second):
                gateway.wait_state(company["id"], "ready", timeout=120)

            # A company's books, passed on: the scenario of the book host's test.
            host = Through(gateway, port, first["id"], key)
            client = server_contract.Client(host, contract)
            server_contract.books(host, client)
            # A company without accounts gets its chart from a template.
            empty = Through(gateway, port, second["id"], key)
            server_contract.charts(empty, server_contract.Client(empty, contract), storage)
            # What the gateway answers itself.
            own(host, client, gateway, second["id"], sink, service)
            # One who may only read: the refusal is as described too.
            gateway.json("user", "add", "rut", "--organisation", "testbyran-ab")
            gateway.json("member", "set", first["id"], "rut", "reader")
            reader = Through(gateway, port, first["id"],
                             gateway.json("key", "add", "rut", "--organisation", "testbyran-ab")["token"])
            reading = server_contract.Client(reader, contract)
            reading.get("/accounts")
            reading.post("/accounts", {"name": "Kassa", "type": "cash"}, expect=403)
            reading.get("/api/v1/users", expect=403)
            assert gateway.stop() == 0
        finally:
            with gateway.log_lock:
                log = list(gateway.log)
            gateway.close()

    local(binary, book_host, contract)
    problems += contract.problems
    every = {operation["operationId"] for _, _, _, operation, _ in contract.operations}
    if not sink:
        print("test-contract-gateway: without openssl, mail and the sign-in services are not carried out",
              file=sys.stderr)
        every -= MAIL_OPERATIONS | SIGN_IN_OPERATIONS | REGISTRATION_OPERATIONS
    for missing in sorted(every - contract.carried_out):
        problems.append(f"{missing}: never carried out by this test")
    for _, _, _, operation, parameters in contract.operations:
        for parameter in parameters:
            if operation["operationId"] not in every:
                continue
            if parameter["in"] == "query" and (operation["operationId"], parameter["name"]) not in contract.queries_used:
                problems.append(f"{operation['operationId']}: the parameter {parameter['name']} was never used")
    for status in (400, 401, 403, 404, 409, 412, 415, 422, 428):
        if status not in contract.refusals:
            problems.append(f"no refusal with the status {status} was held against the description")

    for problem in problems:
        print(f"test-contract-gateway: {problem}", file=sys.stderr)
    if problems:
        print("\n".join(json.dumps(entry) for entry in log[-40:]), file=sys.stderr)
        return 1
    print(f"test-contract-gateway: {len(every)} operations carried out through the gateway and held against the "
          f"description, refusals with {len(contract.refusals)} statuses, the companies in {' and '.join(storages)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
