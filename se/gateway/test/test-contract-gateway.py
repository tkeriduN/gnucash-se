#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""The gateway against the description of the API.

    test-contract-gateway.py PATH/TO/gcse-gateway PATH/TO/gcse-server PATH/TO/openapi.yaml

Every operation that the description says the gateway answers is carried
out through it, and every request and answer is held against
se/api/openapi.yaml: what is a company's books by the same scenario as the
book host's own test, passed on by the gateway, and what is the gateway's
own (signing in, the account, users, members, companies, the log) here.

The companies are kept where the gateway keeps them: in SQLite, and once
more in PostgreSQL where GCSE_PG_HOST says that util/se/pg-env runs one.

Exits with 77 (skipped) where PyYAML or jsonschema is missing, unless
GCSE_REQUIRE_CONTRACT is set.
"""

import http.client
import importlib.util
import json
import os
import sys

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

    def events(self):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=30)
        connection.request("GET", self.base + "/events", headers=self.headers())
        return EventStream(connection, connection.getresponse())


def own(host, client, gateway, other_company):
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
    call("PATCH", "/api/v1/users/berit", {"display_name": "Berit Ek-Lind", "administrator": True, "disabled": False},
         expect=200)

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

    # The log, a page at a time.
    page = get("/api/v1/audit-log?limit=5")
    assert len(page.json["items"]) == 5 and "next" in page.json
    get(f"/api/v1/audit-log?limit=5&after={page.json['next']}")
    about = get(f"/api/v1/audit-log?company={host.company}").json["items"]
    assert about and {entry["company"] for entry in about} == {host.company}
    get("/api/v1/audit-log?limit=0", expect=400)

    # Shut out, she is signed out; and signing out is the end of a session.
    third = post("/api/v1/session", {"username": "berit", "password": PASSWORD + "-2"}, headers=origin, login=False)
    leaving = {**origin, "Cookie": third.headers["set-cookie"].split(";")[0], "X-GCSE-CSRF": third.json["csrf_token"]}
    call("DELETE", "/api/v1/session", headers=leaving, expect=204, login=False)
    get("/api/v1/session", headers=leaving, expect=401, login=False)
    call("PATCH", "/api/v1/users/berit", {"disabled": True}, expect=200)
    get("/api/v1/session", headers=browser, expect=401, login=False)
    call("PATCH", "/api/v1/users/anna", {"disabled": True}, expect=409)


def main():
    if len(sys.argv) != 4:
        print(__doc__, file=sys.stderr)
        return 2
    binary, book_host, description = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]), sys.argv[3]
    with open(description, encoding="utf-8") as file:
        contract = server_contract.Contract(yaml.safe_load(file), "gateway")

    storages = ["sqlite"] + (["postgres"] if os.environ.get("GCSE_PG_HOST") else [])
    problems = []
    log = []
    for storage in storages:
        gateway = Gateway(binary)
        try:
            gateway.settings.update({"server-binary": book_host, "listen": "127.0.0.1:0"})
            gateway.book_hosts = {"first-backoff-ms": 100}
            if storage == "postgres":
                gateway.postgres = {"host": os.environ["GCSE_PG_HOST"], "port": os.environ.get("GCSE_PG_PORT", "5432"),
                                    "user": os.environ["GCSE_PG_USER"], "password": os.environ["GCSE_PG_PASSWORD"]}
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
            own(host, client, gateway, second["id"])
            # One who may only read: the refusal is as described too.
            gateway.json("user", "add", "rut")
            gateway.json("member", "set", first["id"], "rut", "reader")
            reader = Through(gateway, port, first["id"], gateway.json("key", "add", "rut")["token"])
            reading = server_contract.Client(reader, contract)
            reading.get("/accounts")
            reading.post("/accounts", {"name": "Kassa", "type": "cash"}, expect=403)
            reading.get("/api/v1/users", expect=403)
            assert gateway.stop() == 0
        finally:
            with gateway.log_lock:
                log = list(gateway.log)
            gateway.close()

    problems += contract.problems
    every = {operation["operationId"] for _, _, _, operation, _ in contract.operations}
    for missing in sorted(every - contract.carried_out):
        problems.append(f"{missing}: never carried out by this test")
    for _, _, _, operation, parameters in contract.operations:
        for parameter in parameters:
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
