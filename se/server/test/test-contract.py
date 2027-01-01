#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""The book host against the description of its API.

    test-contract.py PATH/TO/gcse-server PATH/TO/openapi.yaml

Every request that the test sends and every answer that it gets is held
against se/api/openapi.yaml: the address, the parameters, the body, the
status, the headers and the JSON. The routes that the server has are
compared with the operations that the description has, both ways, and the
test fails if an operation of the description was never carried out.

It is done with the books in SQLite, and once more with them in PostgreSQL
where GCSE_PG_URL says that util/se/pg-env runs one.

Exits with 77 (skipped) where PyYAML or jsonschema is missing, unless
GCSE_REQUIRE_CONTRACT is set.
"""

import decimal
import hashlib
import json
import os
import re
import sys
import time

try:
    import yaml
    from jsonschema import Draft202012Validator
except ImportError as error:
    print(f"test-contract: {error}", file=sys.stderr)
    sys.exit(1 if os.environ.get("GCSE_REQUIRE_CONTRACT") else 77)

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bookhost import BookHost, test_language  # noqa: E402

METHODS = ("get", "put", "post", "delete", "patch")
ROOT = "/api/v1"


class Contract:
    """The description, and what has been held against it so far."""

    def __init__(self, document, program="book-host"):
        """@a program is the one that is tested: what the description says
        that only the other one answers is left out."""
        self.document = document
        self.program = program
        self.operations = []
        self.problems = []
        self.carried_out = set()   # operationIds answered as described, not refused.
        self.refusals = set()      # Statuses of the refusals that were validated.
        self.queries_used = set()  # (operationId, name).
        for template, item in document["paths"].items():
            pattern = re.compile(
                "^" + re.sub(r"\\\{[^}]+\\\}", "([^/]+)", re.escape(template)) + "$"
            )
            for method in METHODS:
                if method in item and self.serves(item[method]):
                    parameters = [
                        parameter
                        for parameter in (
                            self.resolve(one)
                            for one in item.get("parameters", []) + item[method].get("parameters", [])
                        )
                        if self.serves(parameter)
                    ]
                    self.operations.append((method.upper(), template, pattern, item[method], parameters))

    def serves(self, node):
        return self.program in node.get("x-gcse-served-by", [self.program])

    def resolve(self, node):
        while isinstance(node, dict) and "$ref" in node:
            target = self.document
            for part in node["$ref"][2:].split("/"):
                target = target[part]
            node = target
        return node

    def errors(self, schema, value):
        """Why the value does not fit the schema; empty if it does."""
        # The references of the schema are read from the description.
        whole = {"components": self.document["components"], **schema}
        return [
            f"{'/'.join(str(part) for part in error.absolute_path) or '(the whole)'}: {error.message}"
            for error in Draft202012Validator(whole).iter_errors(value)
        ]

    def find(self, method, path):
        for candidate_method, template, pattern, operation, parameters in self.operations:
            if candidate_method == method and pattern.match(path):
                return template, operation, parameters
        return None

    def check(self, method, target, headers, body, answer):
        """Hold one request and its answer against the description."""
        path, _, query = target.partition("?")
        where = f"{method} {path} -> {answer.status}"
        assert path.startswith(ROOT), path
        found = self.find(method, path[len(ROOT):])
        if not found:
            self.problems.append(f"{where}: the description has no such operation")
            return
        template, operation, parameters = found
        operation_id = operation["operationId"]
        where = f"{operation_id} ({where})"
        problem = lambda what: self.problems.append(f"{where}: {what}")  # noqa: E731
        accepted = answer.status < 400

        # The request, when the server took it: it is as described.
        sent = {name.lower() for name in headers}
        declared_queries = {p["name"]: p for p in parameters if p["in"] == "query"}
        given = dict(pair.partition("=")[::2] for pair in query.split("&") if pair)
        for name in given:
            if name not in declared_queries:
                problem(f"the query parameter {name} is not described")
            self.queries_used.add((operation_id, name))
        if accepted:
            for parameter in parameters:
                if not parameter.get("required"):
                    continue
                if parameter["in"] == "header" and parameter["name"].lower() not in sent:
                    problem(f"taken without the required header {parameter['name']}")
                if parameter["in"] == "query" and parameter["name"] not in given:
                    problem(f"taken without the required parameter {parameter['name']}")
            described = operation.get("requestBody")
            if described and (body is not None or described.get("required")):
                if "application/json" in described["content"]:
                    schema = described["content"]["application/json"]["schema"]
                    for error in self.errors(schema, body):
                        problem(f"the server took a body that is not as described: {error}")
                elif not isinstance(body, bytes):
                    problem("the server took a body that is not a file")
            elif body not in (None, {}):
                problem("the server took a body where none is described")

        # The answer.
        responses = operation["responses"]
        response = responses.get(str(answer.status))
        refusal = response is None
        if refusal:
            response = responses.get("default")
            if response is None:
                problem("the status is not described")
                return
        response = self.resolve(response)
        for name in response.get("headers", {}):
            if name.lower() not in answer.headers:
                problem(f"the header {name} is missing")
        content = response.get("content")
        media_type = answer.headers.get("content-type", "").split(";")[0]
        if not content:
            if answer.body:
                problem("a body where none is described")
        elif media_type not in content:
            problem(f"the content type {media_type!r} is not described")
        elif "json" in media_type:
            for error in self.errors(content[media_type]["schema"], answer.json):
                problem(f"the body is not as described: {error}")
            if refusal and answer.json.get("status") != answer.status:
                problem("the status in the body is not the status of the answer")
        for name in ("cache-control", "x-content-type-options"):
            if name not in answer.headers:
                problem(f"the header {name} is missing")
        if refusal:
            self.refusals.add(answer.status)
        else:
            self.carried_out.add(operation_id)


class Client:
    """Calls the book host, and holds every call against the contract."""

    def __init__(self, host, contract):
        self.host = host
        self.contract = contract

    def call(self, method, path, body=None, headers=None, expect=None, login=True):
        if not path.startswith("/api"):
            path = self.host.base + path
        headers = dict(headers or {})
        answer = self.host.request(method, path, body=body, headers=headers, login=login)
        self.contract.check(method, path, self.host.headers(headers, login), body, answer)
        if expect is not None and answer.status != expect:
            raise AssertionError(f"{method} {path}: expected {expect}, got {answer}")
        return answer

    def get(self, path, expect=200, **arguments):
        return self.call("GET", path, expect=expect, **arguments)

    def post(self, path, body=None, expect=201, **arguments):
        return self.call("POST", path, body=body, expect=expect, **arguments)


def compare_routes(host, contract):
    """What the server routes and what the description has: the same."""
    code, out, error = host.run("routes", "--json")
    assert code == 0, error
    served = {(route["method"], route["path"]): route for route in json.loads(out)}
    described = {(method, template): (operation, parameters)
                 for method, template, _, operation, parameters in contract.operations}
    problems = []
    for key in sorted(set(served) - set(described)):
        problems.append(f"{key[0]} {key[1]}: the server has it, the description does not")
    for key in sorted(set(described) - set(served)):
        problems.append(f"{key[0]} {key[1]}: the description has it, the server does not")
    for key in sorted(set(served) & set(described)):
        route = served[key]
        operation, parameters = described[key]
        where = f"{key[0]} {key[1]}"
        if route["operation"] != operation["operationId"]:
            problems.append(f"{where}: {route['operation']} in the server, "
                            f"{operation['operationId']} in the description")
        headers = {p["name"]: p for p in parameters if p["in"] == "header"}
        if route["if_match"] != bool(headers.get("If-Match", {}).get("required")):
            problems.append(f"{where}: the server and the description differ on If-Match")
        if route["idempotency_key"] != ("Idempotency-Key" in headers):
            problems.append(f"{where}: the server and the description differ on Idempotency-Key")
        secured = operation.get("security", contract.document.get("security")) != []
        if secured != bool(route["permission"]):
            problems.append(f"{where}: the server and the description differ on whether a login is needed")
    return problems


def charts(host, client, storage):
    """The chart of accounts of a new company, read from a template."""
    get, post = client.get, client.post
    templates = get("/api/v1/chart-templates").json["items"]
    assert [one["id"] for one in templates] == [
        "bas-2026-ab-k2", "bas-2026-ef", "bas-2026", "bas-2019-k2", "bas-2019-k1"], templates
    # The older editions are there for companies that have them, not to begin with.
    assert [one["begin_with"] for one in templates] == [True, True, True, False, False], templates
    post("/chart", {"template": "bas-1976"}, expect=422)
    assert get("/accounts").json["items"] == []
    started = time.monotonic()
    loaded = post("/chart", {"template": "bas-2026-ab-k2"}, headers={"Idempotency-Key": "chart-0001"})
    print(f"test-contract: bas-2026-ab-k2 read in {time.monotonic() - started:.1f} s, the books in {storage}")
    assert loaded.json == {"template": "bas-2026-ab-k2", "accounts": 1280, "skipped": []}, loaded.json
    accounts = get("/accounts").json["items"]
    assert len(accounts) == 1280
    assert {account["currency"] for account in accounts} == {"SEK"}
    # The company is a limited company by its number: the accounts have the fields of INK2R.
    codes = {account["number"]: account.get("reporting_code", "") for account in accounts}
    assert (codes["1930"], codes["3001"], codes["8999"]) == ("7281", "7410", "7450/7550"), codes
    # The same request again is the same answer; another one is refused.
    assert post("/chart", {"template": "bas-2026-ab-k2"},
                headers={"Idempotency-Key": "chart-0001"}).json == loaded.json
    post("/chart", {"template": "bas-2026-ef"}, expect=409)
    # One entry in the history for the whole chart.
    history = get("/history?limit=1000").json["items"]
    assert len([event for event in history if event["type"] == "account"]) == 1, history
    # And it is a chart to keep books on.
    number = {account["number"]: account["id"] for account in accounts}
    post("/vouchers", {"date": "2026-01-15", "text": "Hyra",
                       "lines": [{"account": number["5010"], "amount": "12000.00"},
                                 {"account": number["1930"], "amount": "-12000.00"}]})
    # The chart brought its layout of the reports with it.
    company = get("").json
    assert (company["chart_template"], company["report_layout"]) == ("bas-2026-ab-k2", "bas-2026"), company
    balance = get("/reports/balance?from=2026-01-01&to=2026-12-31").json
    assert balance["layout"] == "bas-2026"
    swedish = test_language() == "sv"
    labels = [row["label"] for row in balance["rows"]]
    assert ("Kassa och bank" if swedish else "Cash and bank") in labels, labels
    assert ("Beräknat resultat" if swedish else "Calculated result") in labels, labels
    assert set(balance["difference"]) == {"0.00"}
    result = get("/reports/result?from=2026-01-01&to=2026-12-31").json
    assert [row["id"] for row in result["rows"] if row["kind"] == "total"] == [
        "operating-result", "after-financial", "result"]
    assert result["rows"][-1]["label"] == ("Beräknat resultat" if swedish else "Calculated result")
    assert result["rows"][-1]["amounts"] == ["-12000.00", "-12000.00"]
    vat_codes(client, number)
    voided(client)
    chart_edition(client, number)


def chart_edition(client, number):
    """The chart is changed to another edition: here to the whole BAS chart, which has every
    account that the company has and some more."""
    get, post = client.get, client.post
    get("/chart-edition?template=bas-2026", expect=400)
    get("/chart-edition?template=bas-2026&from=2027-02-01", expect=422)
    get("/chart-edition?template=bas-2019-k2&from=2027-01-01", expect=422)
    plan = get("/chart-edition?template=bas-2026&from=2027-01-01").json
    assert (plan["template"], plan["from"], plan["from_known"], plan["balances_movable"]) == (
        "bas-2026", "2027-01-01", True, True), plan
    assert len(plan["added"]) > 50 and plan["gone"] == [] and plan["own"] == [], (
        len(plan["added"]), plan["gone"], plan["own"])
    wanted = {"template": "bas-2026", "from": "2027-01-01", "plan_etag": plan["etag"], "all_names": True}
    post("/chart-edition", dict(wanted, plan_etag="0" * 64), expect=412)
    post("/chart-edition", dict(wanted, names=["1234"]), expect=422)
    accounts = len(get("/accounts").json["items"])
    events = len(get("/history?limit=1000").json["items"])
    done = post("/chart-edition", wanted, expect=200, headers={"Idempotency-Key": "edition-0001"}).json
    assert (done["template"], done["from"], done["added"], done["left"], done["back"]) == (
        "bas-2026", "2027-01-01", len(plan["added"]), 0, 0), done
    assert "voucher" not in done, done
    assert len(get("/accounts").json["items"]) == accounts + done["added"]
    # The same request again is the same answer, and nothing is done twice.
    assert post("/chart-edition", wanted, expect=200,
                headers={"Idempotency-Key": "edition-0001"}).json == done
    post("/chart-edition", wanted, expect=409)
    company = get("").json
    assert company["chart_template"] == "bas-2026-ab-k2", company
    assert company["chart_editions"] == [{"from": "2027-01-01", "chart_template": "bas-2026"}], company
    # One entry in the history for all the accounts, and one for the setting; the layout of the
    # reports is what it was.
    assert len(get("/history?limit=1000").json["items"]) == events + 2
    assert client.call("POST", "/verify", expect=200).json == {"issues": []}


def older_chart(client):
    """A company with an older BAS chart and books on it gets the chart of this year: what was
    said of the year before is said as before."""
    get, post = client.get, client.post
    loaded = post("/chart", {"template": "bas-2019-k2"}).json
    assert loaded["template"] == "bas-2019-k2" and loaded["accounts"] > 300, loaded
    number = {account["number"]: account["id"] for account in get("/accounts").json["items"]
              if account.get("number")}

    def voucher(date, amount, debit, credit):
        post("/vouchers", {"date": date, "text": "Bokfört", "lines": [
            {"account": number[debit], "amount": amount},
            {"account": number[credit], "amount": "-" + amount}]})

    voucher("2026-02-01", "5000.00", "1930", "2081")
    voucher("2026-03-01", "250.00", "1580", "1930")
    voucher("2026-04-01", "100.00", "6410", "1930")
    voucher("2026-05-01", "400.00", "5010", "1930")
    reports = ["/reports/trial-balance?from=2026-01-01&to=2026-12-31",
               "/reports/general-ledger?from=2026-01-01&to=2026-12-31",
               "/vouchers?from=2026-01-01&to=2026-12-31"]
    before = [get(report).json for report in reports]

    plan = get("/chart-edition?template=bas-2026-ab-k2&from=2027-01-01").json
    assert plan["from_known"] and plan["balances_movable"], plan
    assert len(plan["added"]) > 100 and len(plan["names"]) > 50, (len(plan["added"]), len(plan["names"]))
    gone = {one["key"]: one for one in plan["gone"]}
    # The two that were used and are gone, with what the server suggests instead and what stands on one.
    assert gone["1580"]["used"] and gone["1580"]["balance"] == "250.00", gone["1580"]
    assert gone["1580"]["suggested"] == {"by": "1686", "because": "same-name", "look": False}, gone["1580"]
    assert gone["6410"]["used"] and "balance" not in gone["6410"], gone["6410"]
    assert gone["6410"]["suggested"]["by"] == "7240", gone["6410"]
    assert not gone["1249"]["used"] and "suggested" not in gone["1249"], gone["1249"]

    wanted = {"template": "bas-2026-ab-k2", "from": "2027-01-01", "plan_etag": plan["etag"],
              "all_names": True, "hide_own_unused": True,
              "replacements": [{"account": "1580", "by": "1686"}, {"account": "6410", "by": "7240"}]}
    post("/chart-edition", dict(wanted, replacements=[{"account": "1580", "by": "7240"}]), expect=422)
    done = post("/chart-edition", wanted, expect=200).json
    assert done["added"] == len(plan["added"]) and done["left"] == 2 and done["voucher"], done
    moved = get("/vouchers/" + done["voucher"]).json
    assert moved["date"] == "2027-01-01", moved
    assert sorted((line["account_number"], line["amount"]) for line in moved["lines"]) == [
        ("1580", "-250.00"), ("1686", "250.00")], moved

    accounts = {account["number"]: account for account in get("/accounts").json["items"]
                if account.get("number")}
    assert accounts["1580"]["left_chart"] == "2027-01-01", accounts["1580"]
    assert accounts["1580"]["replaced_by"] == accounts["1686"]["id"], accounts["1580"]
    assert not accounts["1580"]["hidden"] and accounts["1249"]["hidden"]
    assert "left_chart" not in accounts["1249"] and "left_chart" not in accounts["1930"]
    # An account that got another name remembers the one it had.
    renamed = [account for account in accounts.values() if account.get("earlier_names")]
    assert len(renamed) > 50 and all(
        one["earlier_names"][-1]["until"] == "2027-01-01" for one in renamed), len(renamed)

    # What was said of the year before is said as it was, to the letter, but for what an account
    # says of itself today.
    def of_then(said):
        if isinstance(said, dict):
            return {key: of_then(value) for key, value in said.items()
                    if key not in ("etag", "earlier_names", "left_chart", "replaced_by")}
        return [of_then(one) for one in said] if isinstance(said, list) else said

    before = [of_then(one) for one in before]
    after = [of_then(get(report).json) for report in reports]
    for report, was, now in zip(reports, before, after):
        assert was == now, (report, was, now)
    company = get("").json
    assert (company["chart_template"], company["report_layout"]) == ("bas-2019-k2", "bas-2026"), company
    assert company["chart_editions"] == [{"from": "2027-01-01", "chart_template": "bas-2026-ab-k2"}], company
    # The books are whole, and the next year has the accounts of the new chart.
    assert get("/reports/balance?from=2027-01-01&to=2027-12-31").json["layout"] == "bas-2026"
    voucher("2027-02-01", "100.00", "7240", "1930")
    assert client.call("POST", "/verify", expect=200).json == {"issues": []}


SIE_YEAR_BEFORE = """#FLAGGA 0
#PROGRAM "Gamla programmet" 2
#FORMAT PC8
#SIETYP 4
#RAR 0 20250101 20251231
#VER A 1 20250425 Hyra
{
#TRANS 5010 {} 50
#TRANS 1930 {} -50
}
#VER A 2 20250426 Dubblett 20250427 eva
{
}
""".encode("cp437")


def vat_codes(client, number):
    """An invoice with every VAT code there is, and where each of them ends up
    in the VAT return."""
    get, post, call = client.get, client.post, client.call
    settings = get("/invoice-settings")
    call("PUT", "/invoice-settings", {"address": {"street": "Gatan 1", "city": "Lund"}, "seat": "Lund",
                                      "vat_number": "SE556036079301"},
         headers={"If-Match": settings.headers["etag"]}, expect=200)
    company = get("")
    call("PATCH", "", {"vat_period": "month", "vat_start": "2026-01-01", "organisation_number": "556036-0793"},
         headers={"If-Match": company.json["etag"]}, expect=200)
    suggested = get("/vat/suggestions").json
    if suggested["items"]:
        post("/vat/suggestions", {"accounts": [item["account"] for item in suggested["items"]],
                                  "etag": suggested["etag"]}, expect=200)
    sales = get("/invoice-rules").json["sales"]
    amount = 1000
    expected = {}
    for taxed, country, vat_number in (("domestic", "", ""), ("construction", "", "SE556000017501"),
                                       ("eu", "DE", "DE123456789"), ("export", "NO", "")):
        buyer = post("/customers", {"name": f"Kund {taxed}", "vat": taxed, "vat_number": vat_number,
                                    "address": {"street": "Gatan 2", "city": "Orten"} | ({"country": country} if country else {})
                                    }).json["id"]
        lines = []
        for sale in sales:
            if sale["taxed"] != taxed:
                continue
            amount += 100
            expected[sale["code"]] = amount
            lines.append({"text": sale["title"], "quantity": "1", "price": str(amount), "vat": sale["code"]})
        assert lines, taxed
        draft = post("/invoices", {"customer": buyer, "date": "2026-03-10", "lines": lines})
        issued = call("POST", f"/invoices/{draft.json['id']}/issue",
                      headers={"If-Match": draft.headers["etag"]}, expect=200).json
        notes = [one.get("note", "") for one in issued["worked_out"]["amounts"]["vat"]]
        assert taxed == "domestic" or all(notes), issued["worked_out"]
        voucher = get(f"/vouchers/{issued['voucher']}").json
        receivable = [line["amount"] for line in voucher["lines"] if line["account"] == number["1510"]]
        assert receivable == [issued["worked_out"]["amounts"]["total"]], voucher
    boxes = {box["number"]: box["amount"] for box in get("/vat/periods/202603").json["boxes"]
             if box["amount"] != "0.00" and box["number"] != "49"}
    assert boxes == {
        "05": f"{expected['25'] + expected['12'] + expected['6']}.00",
        "10": f"{expected['25'] * 0.25:.2f}", "11": f"{expected['12'] * 0.12:.2f}", "12": f"{expected['6'] * 0.06:.2f}",
        "42": f"{expected['exempt']}.00", "41": f"{expected['construction']}.00",
        "35": f"{expected['eu-goods']}.00", "39": f"{expected['eu-services']}.00",
        "36": f"{expected['export-goods']}.00", "40": f"{expected['export-services']}.00"}, boxes


def voided(client):
    """A voucher that was voided in the program that the books come from."""
    get, post = client.get, client.post
    sends = {"Content-Type": "application/octet-stream"}
    checked = post("/sie/check?kind=books", SIE_YEAR_BEFORE, headers=sends, expect=200).json
    assert not checked["stopped"] and checked["series"][0]["voided"] == "2", checked
    post(f"/sie/imports?name=bok.se&kind=books&confirmed=true&plan_etag={checked['etag']}", SIE_YEAR_BEFORE, headers=sends)
    listed = get("/vouchers?to=2025-12-31").json["items"]
    assert [(one["voucher"], one["voided"]) for one in listed] == [("A 1", False), ("A 2", True)], listed
    one = listed[1]
    assert (one["posted"], one["text"], one["lines"]) == (True, "Dubblett", []), one
    assert one["origin"] == {"import": 1, "program": "Gamla programmet 2", "voucher": "A 2", "entered": "2025-04-27",
                             "signature": "eva"}, one
    assert get(f"/vouchers/{one['id']}").json == one
    refused = client.call("DELETE", f"/vouchers/{one['id']}", headers={"If-Match": one["etag"]}, expect=409).json
    assert refused["code"] == "voucher.voided", refused
    assert client.call("POST", "/verify", expect=200).json == {"issues": []}


def scenario(host, client):
    """Every operation of the API, carried out at least once."""
    get, post, call = client.get, client.post, client.call

    # The server itself; no login.
    get("/api/v1/health", login=False)
    get("/api/v1/server", login=False)
    description = get("/api/v1/openapi.yaml", login=False)
    assert yaml.safe_load(description.body)["openapi"].startswith("3.1")

    # Who the caller is; and a browser, logged in with a one-time code.
    assert get("/api/v1/session").json["login"] == "token"
    code = post("/api/v1/session/codes", {"expires_in": 120}).json["code"]
    post("/api/v1/session/codes")
    browser = {"Origin": host.url}
    opened = post("/api/v1/session", {"code": code}, headers=browser, login=False)
    browser["Cookie"] = opened.headers["set-cookie"].split(";")[0]
    browser["X-GCSE-CSRF"] = opened.json["csrf_token"]
    assert get("/api/v1/session", headers=browser, login=False).json["login"] == "browser"
    get("/accounts", headers=browser, login=False)
    post("/series", {"code": "W"}, expect=403, headers={k: v for k, v in browser.items() if k != "X-GCSE-CSRF"},
         login=False)
    call("DELETE", "/api/v1/session", headers=browser, expect=204, login=False)
    get("/accounts", headers=browser, expect=401, login=False)
    post("/api/v1/session", {"code": code}, expect=401, headers={"Origin": host.url}, login=False)
    # With a password one signs in at the gateway; a book host has no users.
    post("/api/v1/session", {"username": "anna", "password": "ett-langt-losenord"}, expect=404,
         headers={"Origin": host.url}, login=False)

    books(host, client)


def books(host, client):
    """Every operation on a company's books, carried out at least once.
    The same through the gateway as on a book host that is run on its own:
    @a host is whichever of them is asked."""
    get, post, call = client.get, client.post, client.call

    # The company and its series.
    companies = get("/api/v1/companies")
    # A book host has the one; behind the gateway there may be others.
    mine = {company["id"]: company for company in companies.json["items"]}
    assert host.company in mine, mine
    assert mine[host.company]["role"] == "administrator"
    company = get("")
    call("PATCH", "", {"name": "Kontraktsbolaget AB", "organisation_number": "556111-1112",
                       "deferral": "quarter"},
         headers={"If-Match": company.headers["etag"]}, expect=200)
    post("/series", {"code": "B", "description": "Bank", "period_type": "continuous"},
         headers={"Idempotency-Key": "series-B-0001"})
    post("/series", {"code": "K"})
    assert len(get("/series").json["items"]) == 3
    company = get("")
    call("PATCH", "", {"default_series": "A"}, headers={"If-Match": company.json["etag"]}, expect=200)

    # The chart of accounts.
    accounts = {}
    for number, name, kind in (("1930", "Företagskonto", "bank"), ("2099", "Årets resultat", "equity"),
                               ("3001", "Försäljning", "income"), ("5010", "Lokalhyra", "expense"),
                               ("8999", "Årets resultat", "expense")):
        accounts[number] = post("/accounts", {"number": number, "name": name, "type": kind}).json["id"]
    heading = post("/accounts", {"number": "19", "name": "Kassa och bank", "type": "asset",
                                 "placeholder": True, "description": "Rubrik"})
    euro = post("/accounts", {"number": "1940", "name": "Eurokonto", "type": "bank", "currency": "EUR",
                              "parent": heading.json["id"]},
                headers={"Idempotency-Key": "account-1940-0001"})
    assert euro.json["parent"] == heading.json["id"]
    assert len(get("/accounts").json["items"]) == 7
    one = get(f"/accounts/{euro.json['id']}")
    get(f"/accounts/{euro.json['id']}", expect=304, headers={"If-None-Match": one.headers["etag"]})
    changed = call("PATCH", f"/accounts/{euro.json['id']}",
                   {"name": "Valutakonto EUR", "description": "Euro", "hidden": False, "number": "1941",
                    "type": "bank", "placeholder": False, "parent": heading.json["id"]},
                   headers={"If-Match": one.headers["etag"]}, expect=200)
    spare = post("/accounts", {"name": "Tillfälligt", "type": "asset"})
    call("DELETE", f"/accounts/{spare.json['id']}", headers={"If-Match": spare.headers["etag"]}, expect=204)

    # Vouchers, in a year that has ended so that it can be closed.
    def voucher(date, amount, debit="5010", credit="1930", **more):
        return {"date": date, "text": "Hyra",
                "lines": [{"account": accounts[debit], "amount": amount, "text": "Lokal"},
                          {"account": accounts[credit], "amount": "-" + amount}], **more}

    first = post("/vouchers", voucher("2025-01-15", "12000.00"), headers={"Idempotency-Key": "voucher-0001"})
    post("/vouchers", voucher("2025-01-15", "12000.00"), headers={"Idempotency-Key": "voucher-0001"})
    post("/vouchers", voucher("2025-01-20", "25000.00", "1930", "3001", series="B"))
    # In another currency: the amount in the books and the amount on the account.
    foreign = post("/vouchers", {"date": "2025-01-25", "text": "Växling",
                                 "lines": [{"account": changed.json["id"], "amount": "1150.00",
                                            "foreign_amount": "100.00"},
                                           {"account": accounts["1930"], "amount": "-1150.00"}]})
    assert foreign.json["lines"][0]["foreign_amount"] == "100.00"
    draft = post("/vouchers", voucher("2025-02-10", "300.00"))
    replaced = call("PUT", f"/vouchers/{draft.json['id']}", voucher("2025-02-11", "350.00"),
                    headers={"If-Match": draft.headers["etag"]}, expect=200)
    read = get(f"/vouchers/{draft.json['id']}")
    assert read.json["etag"] == replaced.json["etag"]
    get(f"/vouchers/{draft.json['id']}", expect=304, headers={"If-None-Match": read.headers["etag"]})
    removed = post("/vouchers", voucher("2025-02-12", "1.00"))
    call("DELETE", f"/vouchers/{removed.json['id']}", headers={"If-Match": removed.json["etag"]}, expect=204)

    page = get("/vouchers?limit=2")
    assert len(page.json["items"]) == 2
    get(f"/vouchers?limit=2&after={page.json['next']}")
    latest = get("/vouchers?order=desc&limit=1")
    assert latest.json["items"][0]["date"] >= page.json["items"][0]["date"]
    get("/vouchers?order=upwards", expect=400)
    get(f"/vouchers?from=2025-01-01&to=2025-01-31&series=A&posted=false&account={accounts['1930']}")

    # Voucher templates: kept by the server, worked out by the client.
    def template(name, **more):
        return {"name": name, "text": "Hyra",
                "lines": [{"account": accounts["5010"], "share": "percent", "side": "debit", "value": "100",
                           "text": "Lokal"},
                          {"account": accounts["1930"], "share": "rest"}], **more}

    rent = post("/voucher-templates", template("Hyra"), headers={"Idempotency-Key": "template-0001"})
    again = post("/voucher-templates", template("Hyra"), headers={"Idempotency-Key": "template-0001"})
    assert again.json["id"] == rent.json["id"]
    post("/voucher-templates", template("hyra"), expect=409)
    assert rent.json["lines"][0]["account_number"] == "5010"
    assert "side" not in rent.json["lines"][1]
    kept = get(f"/voucher-templates/{rent.json['id']}")
    get(f"/voucher-templates/{rent.json['id']}", expect=304, headers={"If-None-Match": kept.headers["etag"]})
    fixed = template("Hyra och el", series="B")
    fixed["lines"].insert(1, {"account": accounts["5010"], "share": "amount", "side": "debit", "value": "250"})
    replaced = call("PUT", f"/voucher-templates/{rent.json['id']}", fixed,
                    headers={"If-Match": kept.headers["etag"]}, expect=200)
    assert replaced.json["lines"][1]["value"] == "250.00"
    assert [one["name"] for one in get("/voucher-templates").json["items"]] == ["Hyra och el"]
    spare = post("/voucher-templates", template("Tillfällig"))
    call("DELETE", f"/voucher-templates/{spare.json['id']}", headers={"If-Match": spare.json["etag"]},
         expect=204)

    # Supporting documents: in the inbox, and on a voucher that is not
    # posted yet.
    def upload(name, content, more="", **arguments):
        return post(f"/documents?name={name}{more}", content,
                    **{"headers": {"Content-Type": "application/octet-stream"}, **arguments})

    pdf = b"%PDF-1.7 kvitto"
    receipt = upload("Kvitto%20%C3%A5.pdf", pdf, "&note=Hyran",
                     headers={"Content-Type": "application/pdf", "Idempotency-Key": "document-0001"})
    again = upload("Kvitto%20%C3%A5.pdf", pdf, "&note=Hyran",
                   headers={"Content-Type": "application/pdf", "Idempotency-Key": "document-0001"})
    assert again.json["id"] == receipt.json["id"]
    upload("Kvitto%20%C3%A5.pdf", pdf + b" 2", "&note=Hyran", expect=422,
           headers={"Content-Type": "application/pdf", "Idempotency-Key": "document-0001"})
    assert (receipt.json["name"], receipt.json["kind"], receipt.json["shown"]) == (
        "Kvitto å.pdf", "application/pdf", True), receipt.json
    page_one = upload("sida.html", b"<script>alert(1)</script>", f"&voucher={first.json['id']}")
    assert page_one.json["vouchers"][0]["id"] == first.json["id"]
    twice = upload("samma.pdf", pdf)
    assert twice.json["same_file"] == [receipt.json["id"]]
    upload("tom.pdf", b"", expect=400)
    upload("", pdf, expect=422)
    assert len(get("/documents").json["items"]) == 3
    inbox = get("/documents?inbox=true&limit=1")
    assert inbox.json["items"][0]["number"] == 1
    assert get(f"/documents?inbox=true&limit=1&after={inbox.json['next']}").json["items"][0]["id"] == twice.json["id"]
    assert get("/documents?order=desc&text=SAMMA").json["items"][0]["id"] == twice.json["id"]
    get("/documents?inbox=perhaps", expect=400)
    document = get(f"/documents/{receipt.json['id']}")
    get(f"/documents/{receipt.json['id']}", expect=304, headers={"If-None-Match": document.headers["etag"]})
    call("PATCH", f"/documents/{receipt.json['id']}", {"name": "Hyra januari.pdf", "note": ""},
         headers={"If-Match": document.headers["etag"]}, expect=200)
    call("DELETE", f"/documents/{twice.json['id']}",
         headers={"If-Match": get(f"/documents/{twice.json['id']}").headers["etag"]}, expect=204)
    # What can be shown comes as what it is, the rest to be saved.
    content = get(f"/documents/{receipt.json['id']}/content")
    assert content.body == pdf
    assert content.headers["content-type"] == "application/pdf"
    assert content.headers["content-disposition"] == "inline; filename*=UTF-8''Hyra%20januari.pdf"
    get(f"/documents/{receipt.json['id']}/content", expect=304, headers={"If-None-Match": content.headers["etag"]})
    saved = get(f"/documents/{receipt.json['id']}/content?download=true")
    assert saved.headers["content-disposition"].startswith("attachment; ")
    page = get(f"/documents/{page_one.json['id']}/content")
    assert page.headers["content-type"] == "application/octet-stream"
    assert page.headers["content-disposition"].startswith("attachment; ")
    on_voucher = f"/vouchers/{first.json['id']}/documents/{receipt.json['id']}"
    linked = call("PUT", on_voucher, expect=200)
    assert [one["name"] for one in linked.json["documents"]] == ["sida.html", "Hyra januari.pdf"]
    call("PUT", on_voucher, expect=409)
    call("POST", on_voucher + "/strike", {"reason": "Fel"}, expect=409)
    call("DELETE", on_voucher, expect=200)
    call("DELETE", on_voucher, expect=404)
    call("PUT", on_voucher, expect=200)
    assert [one["id"] for one in get("/vouchers?documents=true").json["items"]] == [first.json["id"]]

    # Posting, and correcting what is posted.
    get("/lock")
    plan = get("/lock/plan?date=2025-01-31")
    assert plan.json["total"] == 3
    post("/lock", {"date": "2025-01-31", "plan_etag": plan.json["etag"]}, expect=200)
    assert get("/lock").json["lock_date"] == "2025-01-31"
    assert get(f"/vouchers/{first.json['id']}").json["voucher"] == "A 1"
    assert len(get("/vouchers?posted=true").json["items"]) == 3
    # A document stays on a posted voucher, and is struck out there.
    call("DELETE", on_voucher, expect=409)
    call("DELETE", f"/documents/{receipt.json['id']}",
         headers={"If-Match": get(f"/documents/{receipt.json['id']}").headers["etag"]}, expect=409)
    struck = call("POST", on_voucher + "/strike", {"reason": "Annan månad"}, expect=200)
    assert struck.json["documents"][1]["reason"] == "Annan månad", struck.json
    assert get(f"/documents/{receipt.json['id']}").json["vouchers"][0]["struck"]
    checked = call("POST", "/documents/check", expect=200)
    assert checked.json == {"files": 2, "faults": [], "unknown": 0}, checked.json
    corrected = post(f"/vouchers/{first.json['id']}/correction",
                     {"date": "2025-02-01", "reason": "Fel belopp", "with_replacement": True},
                     headers={"Idempotency-Key": "correction-0001"})
    assert corrected.json["replacement"]["replaces"] == first.json["id"]
    post(f"/vouchers/{foreign.json['id']}/correction", {"date": "2025-02-01", "reason": "Fel dag"})

    # The fiscal year: defined, its result entered, closed.
    get("/fiscal-years")
    year = post("/fiscal-years", {"start": "2025-01-01", "end": "2025-12-31"})
    assert year.json["key"] == "2025"
    post("/fiscal-years/2025/result-voucher",
         {"result_account": accounts["8999"], "equity_account": accounts["2099"], "text": "Årets resultat"},
         headers={"Idempotency-Key": "result-2025-0001"})
    call("POST", "/fiscal-years/2025/close", expect=200)
    assert [y["closed"] for y in get("/fiscal-years").json["items"] if y["key"] == "2025"] == [True]

    # The history, the check and the reports.
    history = get("/history?limit=3")
    assert len(history.json["items"]) == 3
    get(f"/history?limit=3&after={history.json['next']}")
    latest = get("/history?limit=3&order=desc")
    assert latest.json["items"][0]["number"] > history.json["items"][0]["number"]
    get(f"/history?limit=3&order=desc&after={latest.json['next']}")
    assert call("POST", "/verify", expect=200).json == {"issues": []}
    balance = get("/reports/trial-balance?from=2025-01-01&to=2025-12-31")
    assert balance.json["debit"] == balance.json["credit"]
    posted = get("/reports/trial-balance?from=2025-01-01&to=2025-12-31&posted=true")
    assert posted.json["debit"] == posted.json["credit"]
    get("/reports/trial-balance?from=2025-01-01&to=2025-12-31&posted=perhaps", expect=400)
    ledger = get(f"/reports/ledger?account={accounts['1930']}&from=2025-01-01&to=2025-12-31&limit=2")
    get(f"/reports/ledger?account={accounts['1930']}&from=2025-01-01&to=2025-12-31&limit=2"
        f"&after={ledger.json['next']}")
    foreign_ledger = get(f"/reports/ledger?account={changed.json['id']}&from=2025-01-01&to=2025-12-31"
                         "&posted=true")
    assert foreign_ledger.json["lines"][0]["foreign_amount"] == "100.00"
    assert foreign_ledger.json["lines"][0]["counter_accounts"] == ["1930"]
    assert ledger.json["lines"][0]["voucher"] == "A 1"
    # The whole ledger, a page at a time, to what the trial balance says.
    closing, after = {}, ""
    for _ in range(50):
        page = get("/reports/general-ledger?from=2025-01-01&to=2025-12-31&limit=3&posted=false" + after)
        for section in page.json["accounts"]:
            closing[section["account"]["number"]] = section["closing"]
        if "next" not in page.json:
            break
        after = f"&after={page.json['next']}"
    assert closing == {row["number"]: row["closing"] for row in balance.json["rows"]}, closing
    # The balance report and the result report, with a layout of the reports.
    layouts = [layout["id"] for layout in get("/api/v1/report-layouts").json["items"]]
    assert layouts == ["bas-2026", "by-type"], layouts
    statement = get("/reports/balance?from=2025-01-01&to=2025-12-31&posted=true&compare=previous-year"
                    "&layout=by-type")
    assert statement.json["layout"] == "by-type"
    assert set(statement.json["difference"]) == {"0.00"}, statement.json["difference"]
    income = get("/reports/result?from=2025-01-01&to=2025-12-31&posted=false&compare=previous-year"
                 "&layout=bas-2026")
    assert [column["id"] for column in income.json["columns"]] == [
        "period", "year", "previous-period", "previous-year"]
    get("/reports/result?from=2025-01-01&to=2025-12-31&layout=none", expect=422)
    company = get("")
    chosen = call("PATCH", "", {"report_layout": "bas-2026"}, headers={"If-Match": company.json["etag"]},
                  expect=200)
    assert chosen.json["report_layout"] == "bas-2026"
    assert get("/reports/balance?from=2025-01-01&to=2025-12-31").json["layout"] == "bas-2026"
    # What the company is: said, taken back and said again.
    said = chosen
    for form in ("sole-trader", "", "limited-company"):
        said = call("PATCH", "", {"legal_form": form}, headers={"If-Match": said.json["etag"]}, expect=200)
        assert said.json.get("legal_form", "") == form, said.json
    call("PATCH", "", {"legal_form": "partnership"}, headers={"If-Match": said.json["etag"]}, expect=422)
    # The journal: the vouchers in the order they were entered.
    journal = get("/vouchers?sort=entered&limit=1000").json["items"]
    assert [voucher["sequence"] for voucher in journal] == sorted(voucher["sequence"] for voucher in journal)
    get("/vouchers?sort=backwards", expect=400)
    # Searching: a word, a number, an amount.
    found = [voucher["text"] for voucher in get("/vouchers?text=v%C3%A4xling").json["items"]]
    assert "Växling" in found and all("växling" in text.lower() for text in found), found
    assert get("/vouchers?text=finns%20inte").json["items"] == []
    assert get("/vouchers?voucher=A%201").json["items"][0]["voucher"] == "A 1"
    assert len(get("/vouchers?amount=1150.00").json["items"]) >= 1
    get("/vouchers?amount=mycket", expect=422)

    # The stream of events.
    stream = host.events()
    try:
        client.contract.check("GET", host.base + "/events", host.headers(), None,
                              type("Stream", (), {"status": stream.status, "headers": stream.headers,
                                                  "body": b"", "json": None})())
        assert "id" in stream.next()
    finally:
        stream.close()
    # A window that listens is here, and says where it is.
    window = host.events(client="contract-window")
    try:
        client.contract.check("GET", host.base + "/events?client=contract-window", host.headers(), None,
                              type("Stream", (), {"status": window.status, "headers": window.headers,
                                                  "body": b"", "json": None})())
        assert "id" in window.next()
        here = json.loads(window.next_event()["data"])["present"]
        assert [one["client"] for one in here] == ["contract-window"] and here[0]["user"], here
        client.call("PUT", "/presence/contract-window", {"resource": "vouchers", "editing": True}, expect=204)
        there = json.loads(window.next_event()["data"])["present"]
        assert (there[0]["resource"], there[0]["editing"]) == ("vouchers", True), there
        client.call("PUT", "/presence/another-window", {"resource": "vouchers"}, expect=404)
        client.call("PUT", "/presence/contract-window", {"resource": "a b"}, expect=400)
    finally:
        window.close()

    # Refusals, each in the form that the description gives them.
    get("/accounts", expect=401, login=False)
    get("/vouchers/none", expect=404)
    get("/vouchers?limit=0", expect=400)
    get("/reports/trial-balance", expect=400)
    post("/vouchers", {"date": "2026-01-15", "lines": [], "colour": "red"}, expect=400)
    post("/vouchers", voucher("2026-01-15", "100.00") | {"date": "2026-02-30"}, expect=422)
    post("/vouchers", voucher("2025-06-01", "100.00"), expect=409)
    post("/series", {"code": "B"}, expect=409)
    post("/accounts", b"<account/>", expect=415, headers={"Content-Type": "application/xml"})
    call("PATCH", f"/accounts/{accounts['1930']}", {"name": "Bank"}, expect=428)
    call("PATCH", f"/accounts/{accounts['1930']}", {"name": "Bank"}, headers={"If-Match": '"stale"'},
         expect=412)
    call("DELETE", f"/accounts/{accounts['1930']}", expect=409,
         headers={"If-Match": get(f"/accounts/{accounts['1930']}").headers["etag"]})
    post("/lock", {"date": "2026-01-31", "plan_etag": "stale"}, expect=412)
    post("/vouchers", voucher("2026-03-01", "5.00"), expect=422, headers={"Idempotency-Key": "voucher-0001"})

    vat(client, accounts)
    pdfs(client, accounts)
    tax_forms(client, accounts)
    invoicing(client, accounts)
    sie(client)
    bank(client, accounts)
    cash_method(client, accounts["1930"])
    system_documentation(client)


def system_documentation(client):
    """The system documentation: the document as it is now, the company's
    own words in it, and the versions that are kept."""
    get, post, call = client.get, client.post, client.call
    now = get("/system-documentation").json
    assert [section["id"] for section in now["document"]["sections"]] == [
        "system", "chart", "use", "parts", "vouchers", "trail", "rules", "archive", "paper", "history",
        "other"], now["document"]["sections"]
    assert now["document"]["company"]["name"] == get("").json["name"], now["document"]["company"]
    assert len(now["fingerprint"]) == 64 and len(now["rules"]) == 12, now
    # Vouchers have been posted in these books: a version was kept then.
    versions = get("/system-documentation/versions").json["items"]
    assert versions and versions[-1]["number"] == 1 and versions[-1]["reason"] == "posting", versions
    assert [version["number"] for version in versions] == list(range(len(versions), 0, -1)), versions
    assert now["kept"] == versions[0], (now["kept"], versions[0])

    # The company's own words, on the version of them that was looked at.
    words = {"bookkeeping": "Anna bokför varje vecka.", "archive": "Kopior i kassaskåpet.\nPapper i pärm 3.",
             "other_systems": "", "other": ""}
    call("PUT", "/system-documentation/notes", words, expect=428)
    call("PUT", "/system-documentation/notes", words, headers={"If-Match": '"stale"'}, expect=412)
    looked_at = {"If-Match": f'"{now["notes"]["etag"]}"'}
    call("PUT", "/system-documentation/notes", words | {"other": "x" * 4001}, headers=looked_at, expect=422)
    noted = call("PUT", "/system-documentation/notes", words, headers=looked_at, expect=200)
    assert noted.json["etag"] == noted.headers["etag"].strip('"') != now["notes"]["etag"], noted.headers
    # What is empty is left out.
    assert {name: noted.json.get(name, "") for name in words} == words and "other" not in noted.json, noted.json
    with_words = get("/system-documentation").json
    assert with_words["changed"] and with_words["fingerprint"] != now["fingerprint"], with_words["fingerprint"]
    assert with_words["notes"] == noted.json, with_words["notes"]

    # What is kept is what was looked at, once.
    post("/system-documentation/versions", {}, expect=400)
    post("/system-documentation/versions", {"fingerprint": now["fingerprint"]}, expect=409)
    key = {"Idempotency-Key": "documentation-0001"}
    kept = post("/system-documentation/versions", {"fingerprint": with_words["fingerprint"]}, headers=key)
    assert (kept.json["number"], kept.json["reason"], kept.json["fingerprint"]) == (
        len(versions) + 1, "request", with_words["fingerprint"]), kept.json
    assert kept.headers["location"].endswith(f"/system-documentation/versions/{kept.json['number']}"), kept.headers
    assert post("/system-documentation/versions", {"fingerprint": with_words["fingerprint"]},
                headers=key).json == kept.json
    post("/system-documentation/versions", {"fingerprint": with_words["fingerprint"]}, expect=409)
    same = get("/system-documentation").json
    assert not same["changed"] and same["kept"] == kept.json, same["kept"]

    # A version says what it said, whatever the books say now.
    version = get(f"/system-documentation/versions/{kept.json['number']}").json
    assert version["document"] == with_words["document"], version["document"]["title"]
    first = get("/system-documentation/versions/1").json
    assert first["reason"] == "posting" and "Anna bokför varje vecka." not in json.dumps(
        first["document"], ensure_ascii=False), first["number"]
    get("/system-documentation/versions/0", expect=404)
    get(f"/system-documentation/versions/{kept.json['number'] + 1}", expect=404)
    get("/system-documentation?language=en", expect=400)
    made_pdfs = get("/api/v1/server", login=False).json["pdf"]
    for address in ("/system-documentation", "/system-documentation/versions/1"):
        paper = get(f"{address}?format=pdf&language=en&download=true", expect=200 if made_pdfs else 501)
        if made_pdfs:
            assert paper.headers["content-type"] == "application/pdf" and paper.body.startswith(b"%PDF-"), paper
            named = paper.headers["content-disposition"]
            assert named.startswith("attachment; filename*=UTF-8''System%20documentation%20"), named


PNG = (b"\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR\x00\x00\x00\x40\x00\x00\x00\x20\x08\x02\x00\x00\x00" + b"\x00" * 40)


def invoicing(client, accounts):
    """The registers that invoices are made from, and what is on every one."""
    get, post, call = client.get, client.post, client.call

    def match(answer):
        return {"If-Match": answer.headers["etag"]}

    rules = get("/invoice-rules").json
    assert {one["code"] for one in rules["sales"]} >= {"25", "exempt", "eu-services"}, rules
    settings = get("/invoice-settings")
    content = {name: value for name, value in settings.json.items()
               if name not in ("etag", "logo", "remarks", "numbers_begun")}
    content |= {"address": {"street": "Storgatan 1", "postal_code": "222 22", "city": "Lund"}, "seat": "Lund",
                "vat_number": "SE556036079301", "f_tax": True, "pay_to": {"bankgiro": "991-2346"},
                "accounts": {"receivable": accounts["1930"]},
                "customer_numbers": {"format": "K{nr:3}", "first": 1}}
    settings = call("PUT", "/invoice-settings", content, headers=match(settings), expect=200)
    assert settings.json["pay_to"]["bankgiro"] == "991-2346", settings.json
    get("/invoice-settings", expect=304, headers={"If-None-Match": settings.headers["etag"]})
    call("PUT", "/invoice-settings", content | {"pay_to": {"bankgiro": "991-2345"}},
         headers=match(settings), expect=422)
    get("/invoice-settings/logo", expect=404)
    logo = call("PUT", "/invoice-settings/logo", PNG, expect=200,
                headers={"Content-Type": "application/octet-stream"})
    assert logo.json["logo"], logo.json
    assert get("/invoice-settings/logo").body == PNG
    call("PUT", "/invoice-settings/logo", b"GIF89a", expect=422,
         headers={"Content-Type": "application/octet-stream"})
    assert "logo" not in call("DELETE", "/invoice-settings/logo", expect=200).json
    assert get("/number-example?format=F-%7Bnr%3A3%7D&number=7&use=invoice").json["example"] == "F-007"
    get("/number-example?format=F&number=7&use=register", expect=422)

    for kind, one in (
        ("customers", {"name": "Kund AB", "organisation_number": "556036-0793", "vat": "domestic",
                       "address": {"street": "Lilla gatan 2", "city": "Malmö"}, "payment_days": 10,
                       "email": "kund@example.se", "language": "en"}),
        ("suppliers", {"name": "Leverantören", "pay_to": {"iban": "SE45 5000 0000 0583 9825 7466", "bic": "ESSESESS"},
                       "account": accounts["5010"], "note": "Avtal"}),
        ("articles", {"name": "Konsulttimme", "unit": "tim", "price": "950.50", "vat": "25", "kind": "service"}),
    ):
        made = post(f"/{kind}", one, headers={"Idempotency-Key": f"{kind}-0001"})
        other = post(f"/{kind}", {"name": "En till"})
        post(f"/{kind}", {"name": "Samma nummer", "number": made.json["number"]}, expect=409)
        path = f"/{kind}/{made.json['id']}"
        got = get(path)
        assert {name: got.json[name] for name in ("name",)} == {"name": one["name"]}
        call("PUT", path, one | {"number": made.json["number"], "hidden": True}, headers=match(got), expect=200)
        assert [item["id"] for item in get(f"/{kind}?text=till").json["items"]] == [other.json["id"]]
        listed = get(f"/{kind}?hidden=true&limit=1")
        assert get(f"/{kind}?hidden=true&limit=1&after={listed.json['next']}").json["items"], kind
        call("DELETE", path, headers=match(got), expect=412)
        call("DELETE", path, headers=match(get(path)), expect=204)
        get(path, expect=404)
    invoices(client, accounts)


def invoices(client, accounts):
    """An invoice from draft to credited, and one from another program."""
    get, post, call = client.get, client.post, client.call

    def match(answer):
        return {"If-Match": answer.headers["etag"]}

    settings = get("/invoice-settings")
    content = {name: value for name, value in settings.json.items()
               if name not in ("etag", "logo", "remarks", "numbers_begun")}
    sales = post("/accounts", {"number": "3051", "name": "Försäljning", "type": "income"}).json["id"]
    vat = post("/accounts", {"number": "2612", "name": "Utgående moms", "type": "liability"}).json["id"]
    owed = post("/accounts", {"number": "1515", "name": "Kundfordringar", "type": "receivable"}).json["id"]
    call("PUT", "/invoice-settings", content | {
        "invoice_numbers": {"format": "F-{nr:3}", "first": 1},
        "accounts": {"receivable": owed, "sales-25": sales, "vat-25": vat}},
         headers=match(settings), expect=200)
    customer = post("/customers", {"name": "Köparen AB", "address": {"street": "Gatan 1", "city": "Lund"}}).json["id"]
    line = {"text": "Rådgivning", "quantity": "2", "unit": "tim", "price": "500", "vat": "25"}
    empty = post("/invoice-calculation", {}, expect=200).json
    assert empty["hindrances"][0]["code"] == "invoice.customer-missing", empty
    wanted = {"customer": customer, "date": "2026-05-04", "lines": [line, {"text": "Tack!"}], "text": "Enligt avtal",
              "our_reference": "Anna", "order": "77", "delivered": "2026-05-02", "payment_days": 20}
    told = post("/invoice-calculation", wanted, expect=200).json
    assert (told["amounts"]["total"], told["due"], told["hindrances"]) == ("1250.00", "2026-05-24", []), told
    draft = post("/invoices", wanted, headers={"Idempotency-Key": "invoice-0001"})
    path = f"/invoices/{draft.json['id']}"
    get(path, expect=304, headers={"If-None-Match": draft.headers["etag"]})
    call("PUT", path, wanted | {"lines": [line | {"price": "1,5"}]}, headers=match(draft), expect=422)
    changed = call("PUT", path, wanted | {"order": "78"}, headers=match(draft), expect=200)
    call("POST", f"{path}/issue", headers=match(draft), expect=412)
    issued = call("POST", f"{path}/issue", headers=match(changed), expect=200)
    assert (issued.json["number"], issued.json["state"]) == ("F-001", "issued"), issued.json
    call("POST", f"{path}/issue", headers=match(issued), expect=409)
    call("DELETE", path, headers=match(issued), expect=409)
    voucher = get(f"/vouchers/{issued.json['voucher']}")
    assert voucher.json["of"] == {"kind": "invoice", "id": issued.json["id"], "number": "F-001"}, voucher.json
    call("DELETE", f"/vouchers/{issued.json['voucher']}", headers=match(voucher), expect=409)

    made = get("/api/v1/server", login=False).json["pdf"]
    assert ("file" in issued.json) == made, issued.json
    pdf = get(f"{path}/pdf?download=true", expect=200 if made else 501)
    if made:
        get(f"{path}/pdf", expect=304, headers={"If-None-Match": pdf.headers["etag"]})
        assert get(f"/documents/{issued.json['file']['document']}").json["invoice"] == issued.json["id"]
    else:
        client.contract.carried_out.add("getInvoicePdf")
    get(f"{path}/pdf?download=perhaps", expect=400)

    note = post(f"{path}/credit-note", None, headers={"Idempotency-Key": "credit-0001"})
    noted = f"/invoices/{note.json['id']}"
    given = {"customer": customer, "credit": True, "credits": issued.json["id"], "date": "2026-05-05",
             "lines": [{"credits": 1, "amount": "400"}]}
    note = call("PUT", noted, given, headers=match(note), expect=200)
    note = call("POST", f"{noted}/issue", headers=match(note), expect=200)
    assert note.json["worked_out"]["amounts"]["total"] == "500.00", note.json
    assert get(path).json["credit_notes"][0]["number"] == "F-002"

    old = post("/existing-invoices", {"customer": customer, "number": "4711", "date": "2025-12-20",
                                      "due": "2026-01-20", "total": "900", "open": "300"},
               headers={"Idempotency-Key": "existing-0001"})
    post("/existing-invoices", {"customer": customer, "number": "4711", "date": "2025-12-20", "total": "1"}, expect=409)
    assert [one["number"] for one in get("/invoices?state=issued&limit=2").json["items"]] == ["F-002", "F-001"]
    page = get("/invoices?limit=1")
    assert get(f"/invoices?limit=5&after={page.json['next']}").json["items"], page.json
    get(f"/invoices/{old.json['id']}/pdf", expect=409)
    found = get(f"/invoices?text=f-&customer={customer}&from=2026-05-01&to=2026-05-04").json["items"]
    assert [one["number"] for one in found] == ["F-001"], found
    call("DELETE", f"/invoices/{old.json['id']}", headers=match(old), expect=204)
    payments(client, customer, line, issued.json["id"], accounts["1930"])


def payments(client, customer, line, first, bank):
    """What settles invoices, and what is left of them."""
    get, post, call = client.get, client.post, client.call

    def match(answer):
        return {"If-Match": answer.headers["etag"]}

    # The credit note settled 500 of the invoice.
    assert (get(f"/invoices/{first}").json["open"], len(get(f"/invoices/{first}").json["settled"])) == ("750.00", 1)
    draft = post("/invoices", {"customer": customer, "date": "2026-05-06", "lines": [line]})
    second = call("POST", f"/invoices/{draft.json['id']}/issue", headers=match(draft), expect=200).json["id"]
    income = post("/accounts", {"number": "8314", "name": "Ränta", "type": "income"}).json["id"]
    cost = post("/accounts", {"number": "6571", "name": "Bankavgifter", "type": "expense"}).json["id"]
    settings = get("/invoice-settings")
    content = {name: value for name, value in settings.json.items()
               if name not in ("etag", "logo", "remarks", "numbers_begun")}
    call("PUT", "/invoice-settings", content | {"accounts": content["accounts"] | {
        "bank-charge": cost, "interest-income": income}}, headers=match(settings), expect=200)

    wanted = {"date": "2026-05-20", "account": bank, "amount": "2010", "interest": "25", "charge": "15",
              "note": "Två på en gång", "parts": [{"invoice": first}, {"invoice": second, "amount": "1250"}]}
    told = post("/payment-calculation", wanted, expect=200).json
    assert [part["open"] for part in told["parts"]] == ["0.00", "0.00"], told
    post("/payment-calculation", wanted | {"amount": "1"}, expect=422)
    paid = post("/payments", wanted, headers={"Idempotency-Key": "payment-0001"})
    path = f"/payments/{paid.json['id']}"
    get(path, expect=304, headers={"If-None-Match": paid.headers["etag"]})
    assert get(f"/vouchers/{paid.json['voucher']}").json["of"] == {"kind": "payment", "id": paid.json["id"]}
    assert len(get(f"/payments?customer={customer}&invoice={second}&from=2026-05-01&to=2026-05-31").json["items"]) == 1
    page = get("/payments?limit=1")
    get(f"/payments?limit=1&after={page.json['next']}")
    assert get("/invoices?open=true").json["items"] == []
    call("POST", f"{path}/undo", {}, headers={"If-Match": '"old"'}, expect=412)
    undone = call("POST", f"{path}/undo", {"reason": "Fel dag"}, headers=match(paid), expect=200)
    assert undone.json == {}, undone.json
    get(path, expect=404)
    assert [one["number"] for one in get("/invoices?overdue=true").json["items"]] in ([], ["F-003", "F-001"])
    reminders(client, second)

    report = get("/reports/receivables?date=2026-07-31").json
    assert (report["total"], report["parties"][0]["ages"][2]) == ("2000.00", "1250.00"), report
    assert "ledger" not in get(f"/reports/receivables?customer={customer}").json
    get("/reports/receivables?date=2026-02-30", expect=422)
    assert get("/reports/eu-sales?from=2026-01-01&to=2026-12-31").json["buyers"] == []
    get("/reports/eu-sales?from=2026-01-01", expect=422)
    house_work(client, bank)
    supplier_invoices(client, bank)


def reminders(client, invoice):
    """An invoice that is sent, and asked for again when it is not paid."""
    get, post, call = client.get, client.post, client.call
    path = f"/invoices/{invoice}"
    mailed = {"way": "mail", "date": "2026-05-06", "to": ["kund@example.com"], "message_id": "<1@example.com>"}
    first = post(f"{path}/deliveries", mailed, headers={"Idempotency-Key": "delivery-0001"}).json
    assert post(f"{path}/deliveries", mailed).json == first
    post(f"{path}/deliveries", {"way": "pigeon"}, expect=400)
    told = post(f"{path}/reminder-calculation", {"date": "2026-07-05", "fee": "50"}, expect=200).json
    assert (told["ordinal"], told["interest"], told["total"]) == (1, "10.27", "1310.27"), told
    assert told["remarks"] == ["reminder.fee-not-agreed"], told
    post(f"{path}/reminder-calculation", {"date": "2026-05-07"}, expect=422)
    # What the law gives of a business that pays late, in the place of a fee.
    asked = post(f"{path}/reminder-calculation", {"date": "2026-07-05", "compensation": True}, expect=200).json
    assert (asked["compensation"], asked["total"]) == ("450.00", "1710.27"), asked
    assert "fee" not in asked and "earlier_compensation" not in asked, asked
    post(f"{path}/reminder-calculation", {"date": "2026-07-05", "compensation": True, "fee": "50"}, expect=422)
    made = post(f"{path}/reminders", {"date": "2026-07-05", "fee": "50", "text": "Hej!"},
                headers={"Idempotency-Key": "reminder-0001"})
    at = f"/reminders/{made.json['id']}"
    get(at, expect=304, headers={"If-None-Match": made.headers["etag"]})
    now = get(path).json
    assert (now["claimed"], len(now["reminders"])) == ({"interest": "10.27", "fee": "50.00"}, 1), now
    assert get("/invoices?text=F-003").json["items"][0]["reminded"] == "2026-07-05"
    can = get("/api/v1/server", login=False).json["pdf"]
    get(f"{at}/pdf?download=true", expect=200 if can else 501)
    if not can:
        client.contract.carried_out.add("getReminderPdf")
    second = post(f"{path}/reminders", {"date": "2026-08-05", "interest": False})
    call("DELETE", at, headers={"If-Match": made.headers["etag"]}, expect=409)
    call("DELETE", f"/reminders/{second.json['id']}", headers={"If-Match": '"old"'}, expect=412)
    call("DELETE", f"/reminders/{second.json['id']}", headers={"If-Match": second.headers["etag"]}, expect=204)
    post(f"{path}/deliveries", {"way": "post", "reminder": made.json["id"]})
    assert get(at).json["sent"] is True
    get("/reminders/x", expect=404)


def house_work(client, bank):
    """ROT: the customer pays a part, and the tax agency is asked for the rest."""
    get, post, call = client.get, client.post, client.call

    def match(answer):
        return {"If-Match": answer.headers["etag"]}

    state = post("/accounts", {"number": "1516", "name": "Skatteverkets del", "type": "receivable"}).json["id"]
    settings = get("/invoice-settings")
    content = {name: value for name, value in settings.json.items()
               if name not in ("etag", "logo", "remarks", "numbers_begun")}
    call("PUT", "/invoice-settings", content | {"accounts": content["accounts"] | {"house-work": state}},
         headers=match(settings), expect=200)
    rules = get("/invoice-rules").json
    assert rules["house_work_rates"][0]["rot"] == 30 and any(one["flat"] for one in rules["house_works"])
    person = post("/customers", {"name": "Anna Berg", "person": True, "organisation_number": "811218-9876",
                                 "address": {"street": "Villagatan 3", "city": "Lund"}}).json["id"]
    wanted = {"customer": person, "date": "2026-05-04",
              "house_work": {"kind": "rot", "property": "NYBY 1:1",
                             "buyers": [{"name": "Anna Berg", "personal_number": "811218-9876", "amount": "1000"},
                                        {"name": "Bo Berg", "personal_number": "640823-3234"}]},
              "lines": [{"text": "Golv", "quantity": "10", "unit": "tim", "price": "1000", "vat": "25",
                         "cost": "labour", "work": "BYGG"},
                        {"text": "Trall", "quantity": "1", "price": "2000", "vat": "25", "cost": "material",
                         "work": "BYGG"}]}
    told = post("/invoice-calculation", wanted, expect=200).json
    assert (told["amounts"]["house_work"]["to_pay"], told["hindrances"]) == ("11250.00", []), told
    wrong = post("/invoice-calculation", wanted | {"house_work": {"kind": "rot"}}, expect=200).json
    assert "house-work.property-missing" in [one["code"] for one in wrong["hindrances"]], wrong
    draft = post("/invoices", wanted)
    issued = call("POST", f"/invoices/{draft.json['id']}/issue", headers=match(draft), expect=200).json
    path = f"/invoices/{issued['id']}"
    assert get("/reports/receivables").json["parties"][-1]["name"] == "Skatteverket"
    assert get("/house-work").json == {"invoices": [], "total": "0.00"}
    ask = {"kind": "rot", "year": 2026, "invoices": [{"invoice": issued["id"], "subcontractor": True}]}
    post("/house-work/claims", ask, expect=409)
    post("/payments", {"date": "2026-05-20", "account": bank, "parts": [{"invoice": issued["id"]}]})
    assert get("/house-work").json["total"] == "3750.00"
    post("/house-work/claims", ask | {"name": "Sjutton tecken är"}, expect=422)
    first = post("/house-work/claims", ask, headers={"Idempotency-Key": "claim-00001"})
    at = f"/house-work/claims/{first.json['id']}"
    get(at, expect=304, headers={"If-None-Match": first.headers["etag"]})
    file = get(f"{at}/file")
    assert b"<p:TypAvBegaran>ROT</p:TypAvBegaran>" in file.body, file.body
    assert file.headers["content-type"] == "application/xml"
    call("DELETE", at, headers={"If-Match": '"old"'}, expect=412)
    call("DELETE", at, headers=match(first), expect=204)
    get(at, expect=404)
    claim = post("/house-work/claims", ask | {"name": "Maj"}).json
    assert [one["name"] for one in get("/house-work/claims").json["claims"]] == ["Maj"]
    decided = {"type": "claim", "date": "2026-06-01", "account": bank, "claim": claim["id"],
               "parts": [{"invoice": issued["id"], "amount": "3000"}]}
    assert post("/payment-calculation", decided, expect=200).json["remarks"] == ["house-work.refused"]
    paid = post("/payments", decided).json
    assert (paid["name"], paid["claim"], paid["parts"][0]["state"]) == ("Skatteverket", claim["id"], "3750.00"), paid
    now = get(path).json
    assert (now["open"], now["house_work_status"]["refused"]) == ("750.00", "750.00"), now
    post("/payments", {"type": "claim", "claim": claim["id"]}, expect=409)
    post("/payments", {"date": "2026-06-20", "account": bank, "parts": [{"invoice": issued["id"]}]})
    back = {"type": "repaid", "date": "2026-07-01", "account": bank, "parts": [{"invoice": issued["id"], "amount": "10"}]}
    assert post("/payments", back).json["type"] == "repaid"
    post("/payments", {"date": "2026-07-20", "account": bank, "parts": [{"invoice": issued["id"]}]})


def supplier_invoices(client, bank):
    """What the company buys, and what it owes for it."""
    get, post, call = client.get, client.post, client.call

    def match(answer):
        return {"If-Match": answer.headers["etag"]}

    owed = post("/accounts", {"number": "2445", "name": "Leverantörsskulder", "type": "payable"}).json["id"]
    vat = post("/accounts", {"number": "2642", "name": "Ingående moms", "type": "asset"}).json["id"]
    cost = post("/accounts", {"number": "4011", "name": "Inköp", "type": "expense"}).json["id"]
    settings = get("/invoice-settings")
    content = {name: value for name, value in settings.json.items()
               if name not in ("etag", "logo", "remarks", "numbers_begun")}
    call("PUT", "/invoice-settings", content | {
        "supplier_invoice_series": "A",
        "accounts": content["accounts"] | {"payable": owed, "input-vat": vat}}, headers=match(settings), expect=200)
    supplier = post("/suppliers", {"name": "Säljaren AB", "pay_to": {"bankgiro": "991-2346"}}).json["id"]
    document = post("/documents?name=A-17.pdf", b"%PDF-1.7 A-17",
                    headers={"Content-Type": "application/octet-stream"}).json["id"]
    wanted = {"supplier": supplier, "number": "A-17", "date": "2026-05-10", "reference": "12344", "total": "1250",
              "lines": [{"account": cost, "text": "Papper", "vat": "25"}]}
    told = post("/supplier-invoice-calculation", wanted, expect=200).json
    assert [line["amount"] for line in told["posting"]] == ["-1250.00", "1000.00", "250.00"], told
    assert post("/supplier-invoice-calculation", {"lines": [{}]}, expect=200).json["hindrances"]
    post("/supplier-invoices", {"supplier": supplier, "lines": []}, expect=422)
    made = post("/supplier-invoices", wanted | {"documents": [document]},
                headers={"Idempotency-Key": "supplier-invoice-0001"})
    path = f"/supplier-invoices/{made.json['id']}"
    get(path, expect=304, headers={"If-None-Match": made.headers["etag"]})
    voucher = get(f"/vouchers/{made.json['voucher']}")
    assert voucher.json["of"] == {"kind": "supplier-invoice", "id": made.json["id"], "number": "A-17"}
    assert call("DELETE", f"/vouchers/{voucher.json['id']}", headers=match(voucher),
                expect=409).json["code"] == "voucher.of-supplier-invoice"
    again = post(f"/supplier-invoice-calculation?replaces={made.json['id']}", wanted, expect=200).json
    assert again["remarks"] == [], again
    call("POST", f"{path}/replacement", wanted, headers={"If-Match": '"old"'}, expect=412)
    right = call("POST", f"{path}/replacement", wanted | {"total": "2500"}, headers=match(made), expect=200)
    assert (right.json["serial"], right.json["open"]) == (1, "2500.00"), right.json
    get(path, expect=404)
    path = f"/supplier-invoices/{right.json['id']}"
    note = post("/supplier-invoices", wanted | {"credit": True, "credits": right.json["id"], "number": "K-1",
                                                "total": "500", "date": "2026-05-11"})
    paid = post("/payments", {"date": "2026-05-20", "account": bank, "parts": [{"invoice": right.json["id"]}]}).json
    assert (paid["supplier"], paid["amount"]) == (True, "2000.00"), paid
    now = get(path)
    assert (now.json["open"], [one["type"] for one in now.json["settled"]]) == ("0.00", ["offset", "payment"])
    assert now.json["credit_notes"][0]["id"] == note.json["id"]
    call("POST", f"{path}/withdrawal", {}, headers=match(now), expect=409)
    assert len(get(f"/payments?of=suppliers&supplier={supplier}").json["items"]) == 2
    assert all(not one["supplier"] for one in get("/payments?of=customers").json["items"])

    old = post("/existing-supplier-invoices", {"supplier": supplier, "number": "88", "date": "2026-01-20",
                                               "due": "2026-02-10", "total": "1000", "open": "400"})
    listed = get(f"/supplier-invoices?supplier={supplier}&text=8&from=2026-01-01&to=2026-01-31&open=true&overdue=true")
    assert [one["number"] for one in listed.json["items"]] == ["88"], listed.json
    page = get("/supplier-invoices?order=due&limit=1").json
    assert page["items"][0]["number"] == "88", page
    get(f"/supplier-invoices?order=due&after={page['next']}")
    report = get("/reports/payables?date=2026-07-31").json
    assert (report["total"], report["ledger"], report["difference"]) == ("400.00", "0.00", "-400.00"), report
    assert "ledger" not in get(f"/reports/payables?supplier={supplier}").json
    get("/reports/payables?date=2026-02-30", expect=422)
    gone = call("POST", f"/supplier-invoices/{old.json['id']}/withdrawal", {"reason": "Betald"}, headers=match(old),
                expect=200)
    assert gone.json == {}, gone.json


def cash_method(client, bank):
    """Two short fiscal years, the first of them with the cash method."""
    get, post, call = client.get, client.post, client.call

    def match(answer):
        return {"If-Match": answer.headers["etag"]}

    def methods(wanted, expect=200):
        settings = get("/invoice-settings")
        content = {name: value for name, value in settings.json.items()
                   if name not in ("etag", "logo", "remarks", "numbers_begun")}
        return call("PUT", "/invoice-settings", content | {"methods": wanted}, headers=match(settings), expect=expect)

    post("/fiscal-years", {"start": "2026-01-01", "end": "2026-08-31"})
    post("/fiscal-years", {"start": "2026-09-01", "end": "2026-10-31"})
    methods([{"from": "2026-09-15", "method": "cash"}], expect=422)
    chosen = methods([{"from": "2026-09-01", "method": "cash"}, {"from": "2026-11-01", "method": "invoice"}]).json
    assert chosen["methods"][0] == {"from": "2026-09-01", "method": "cash"}, chosen
    customer = post("/customers", {"name": "Betalar sent AB", "address": {"city": "Lund"}}).json["id"]
    line = {"text": "Arbete", "quantity": "1", "price": "1000", "vat": "25"}
    draft = post("/invoices", {"customer": customer, "date": "2026-09-10", "lines": [line]})
    issued = call("POST", f"/invoices/{draft.json['id']}/issue", headers=match(draft), expect=200).json
    assert issued["worked_out"]["cash"] and "voucher" not in issued, issued
    methods([], expect=409)
    paper = post("/documents?name=B-1.pdf", b"%PDF-1.7 B-1",
                 headers={"Content-Type": "application/octet-stream"}).json["id"]
    supplier = post("/suppliers", {"name": "Hyresvärden"}).json["id"]
    cost = next(one["id"] for one in get("/accounts").json["items"] if one.get("number") == "4011")
    owed = post("/supplier-invoices", {"supplier": supplier, "number": "B-1", "date": "2026-10-20", "total": "125",
                                       "lines": [{"account": cost, "vat": "25"}], "documents": [paper]}).json
    assert owed["worked_out"]["cash"] and owed["documents"] == [paper] and "voucher" not in owed, owed
    assert call("DELETE", f"/documents/{paper}", headers=match(get(f"/documents/{paper}")),
                expect=409).json["code"] == "document.of-supplier-invoice"
    assert get(f"/reports/payables?date=2026-10-31").json["not_in_books"] == "125.00"
    late = {"date": "2026-11-20", "account": bank, "parts": [{"invoice": issued["id"]}]}
    assert post("/payments", late, expect=409).json["code"] == "payment.year-not-closed"
    part = {"date": "2026-10-01", "account": bank, "amount": "250", "parts": [{"invoice": issued["id"]}]}
    paid = post("/payments", part).json
    assert [one["amount"] for one in get(f"/vouchers/{paid['voucher']}").json["lines"]] == [
        "250.00", "-200.00", "-50.00"], paid

    assert get("/lock/plan?date=2026-10-31").json["cash_closings"] == ["2026-10-31"]
    get("/cash-closing?date=2026-02-30", expect=422)
    plan = get("/cash-closing").json
    assert (plan["date"], plan["cash"], plan["posted"], plan["due"]) == ("2026-10-31", True, False, ["2026-10-31"]), plan
    assert (plan["customers"]["total"], plan["suppliers"]["total"]) == ("1000.00", "125.00"), plan
    post("/cash-closing", {"date": "2026-10-31", "etag": "old"}, expect=412)
    made = post("/cash-closing", {"date": "2026-10-31", "etag": plan["etag"]},
                headers={"Idempotency-Key": "cash-closing-0001"}).json["closings"]
    assert [one["of"] for one in made] == ["customers", "suppliers"], made
    voucher = get(f"/vouchers/{made[0]['voucher']}")
    assert voucher.json["of"] == {"kind": "cash-closing", "id": made[0]["id"]}, voucher.json
    assert call("DELETE", f"/vouchers/{voucher.json['id']}", headers=match(voucher),
                expect=409).json["code"] == "voucher.of-cash-closing"
    post("/cash-closing", {"date": "2026-10-31", "etag": get("/cash-closing?date=2026-10-31").json["etag"]}, expect=409)
    paid = post("/payments", late).json
    assert paid["amount"] == "1000.00", paid
    call("DELETE", f"/cash-closing/{made[0]['id']}", headers={"If-Match": f'"{made[0]["etag"]}"'}, expect=409)
    call("DELETE", f"/cash-closing/{made[1]['id']}", headers={"If-Match": '"old"'}, expect=412)
    call("DELETE", f"/cash-closing/{made[1]['id']}", headers={"If-Match": f'"{made[1]["etag"]}"'}, expect=204)
    call("DELETE", f"/cash-closing/{made[1]['id']}", headers={"If-Match": f'"{made[1]["etag"]}"'}, expect=404)
    assert call("POST", "/verify", expect=200).json == {"issues": []}


def pdfs(client, accounts):
    """Every report as a PDF, where the server has Typst to make them with;
    and that it says so, where it has not."""
    get = client.get
    made = get("/api/v1/server", login=False).json["pdf"]
    if not made and os.environ.get("GCSE_REQUIRE_PDF"):
        raise AssertionError("the server makes no PDFs, and here it has to (GCSE_REQUIRE_PDF)")
    year = "from=2025-01-01&to=2025-12-31"
    how = "format=pdf&language=en&download=true"
    for target, name in (
        (f"/reports/balance?{year}&accounts=false&{how}", "Balance report"),
        (f"/reports/result?{year}&accounts=false&{how}", "Result report"),
        (f"/reports/trial-balance?{year}&{how}", "Trial balance"),
        (f"/reports/ledger?account={accounts['1930']}&{year}&{how}", "General ledger 1930"),
        (f"/reports/general-ledger?{year}&{how}", "General ledger"),
        (f"/vouchers?sort=entered&{how}", "Journal"),
        (f"/vat/periods/202601?accounts=false&{how}", "VAT report"),
        (f"/reports/receivables?{how}", "Accounts receivable"),
        (f"/reports/payables?{how}", "Accounts payable"),
    ):
        answer = get(target, expect=200 if made else 501)
        if not made:
            assert answer.json["code"] == "pdf.unavailable", answer
            continue
        assert answer.headers["content-type"] == "application/pdf", answer
        named = answer.headers["content-disposition"]
        assert named.startswith("attachment; filename*=UTF-8''" + name.replace(" ", "%20") + "%20"), named
        assert answer.headers["cache-control"] == "private, no-store", answer.headers
        assert answer.body.startswith(b"%PDF-"), answer.body[:20]
    # A PDF is the whole report, and what says how it is to be goes with it
    # alone; that is so whether the server makes any or not.
    get(f"/reports/general-ledger?{year}&format=pdf&limit=3", expect=400)
    get(f"/reports/trial-balance?{year}&format=docx", expect=400)
    get(f"/reports/trial-balance?{year}&language=en", expect=400)
    get(f"/reports/balance?{year}&accounts=false&download=true", expect=400)


def vat(client, accounts):
    """VAT: the boxes of the accounts, a period reported, and put right."""
    get, post, call = client.get, client.post, client.call
    boxes = get("/vat/boxes").json["items"]
    assert len(boxes) == 29, boxes
    assert [box["number"] for box in boxes if not box["for_accounts"]] == ["49"]
    for number, name, kind in (("2611", "Utgående moms på försäljning, 25 %", "liability"),
                               ("2641", "Debiterad ingående moms", "asset"),
                               ("2650", "Redovisningskonto för moms", "liability"),
                               ("3740", "Öres- och kronutjämning", "income")):
        accounts[number] = post("/accounts", {"number": number, "name": name, "type": kind}).json["id"]
    # One with its codes from the start, and changed.
    goods = post("/accounts", {"number": "3002", "name": "Försäljning varor", "type": "income", "vat_box": "05",
                               "reporting_code": "7410"})
    assert (goods.json["vat_box"], goods.json["reporting_code"]) == ("05", "7410"), goods.json
    bare = call("PATCH", f"/accounts/{goods.json['id']}", {"vat_box": "", "reporting_code": "7410 R1"},
                headers={"If-Match": goods.headers["etag"]}, expect=200)
    assert "vat_box" not in bare.json and bare.json["reporting_code"] == "7410 R1", bare.json
    call("PATCH", f"/accounts/{goods.json['id']}", {"vat_box": "49"}, headers={"If-Match": bare.headers["etag"]},
         expect=422)
    # What the numbers suggest, and the choice of some of them.
    suggested = get("/vat/suggestions").json
    offered = {item["number"]: item["suggested"] for item in suggested["items"]}
    assert (offered["3001"], offered["2611"], offered["2641"]) == ("05", "10", "48"), offered
    assert suggested["left_out"]
    wanted = {"accounts": [accounts["3001"], accounts["2611"], accounts["2641"]], "etag": suggested["etag"]}
    assert post("/vat/suggestions", wanted, expect=200).json == {"changed": 3}
    post("/vat/suggestions", wanted, expect=412)
    post("/vat/suggestions", {"accounts": [], "etag": "x"}, expect=400)

    # Nothing is reported until the company has said how.
    assert get("/vat/periods").json["items"] == []
    company = get("")
    chosen = call("PATCH", "", {"vat_period": "month", "vat_start": "2026-01-01", "vat_above_40_million": True,
                                "vat_settlement_account": accounts["2650"], "vat_rounding_account": ""},
                  headers={"If-Match": company.json["etag"]}, expect=200)
    assert (chosen.json["vat_period"], chosen.json["vat_start"]) == ("month", "2026-01-01"), chosen.json
    call("PATCH", "", {"vat_start": "2026-01-02"}, headers={"If-Match": chosen.json["etag"]}, expect=422)

    def sale(date, amount, tax, **more):
        return {"date": date, "text": "Försäljning",
                "lines": [{"account": accounts["1930"], "amount": f"{amount + tax:.2f}"},
                          {"account": accounts["3001"], "amount": f"-{amount:.2f}"},
                          {"account": accounts["2611"], "amount": f"-{tax:.2f}"}], **more}

    post("/vouchers", sale("2026-01-20", 1000.50, 250.13))
    first = get("/vat/periods").json["items"][0]
    assert (first["key"], first["state"], first["to_pay"], first["returns"]) == ("202601", "open", "250", []), first
    posted = get("/vat/periods/202601?posted=true").json
    assert "filing" not in posted and posted["posted_only"]
    report = get("/vat/periods/202601?posted=false").json
    amounts = {box["number"]: (box["amount"], box["declared"]) for box in report["boxes"]}
    assert (amounts["05"], amounts["10"]) == (("1000.50", "1000"), ("250.13", "250")), amounts
    assert amounts["49"][1] == "250", amounts
    assert report["filing"]["hindrances"] == [], report["filing"]
    assert [(line["number"], line["amount"]) for line in report["filing"]["transfer"]] == [
        ("2611", "250.13"), ("2650", "-250.00"), ("3740", "-0.13")], report["filing"]
    draft = get("/vat/periods/202601/file")
    assert draft.headers["content-disposition"] == "attachment; filename*=UTF-8''moms-202601-draft.xml"
    assert b"<MomsUtgHog>250</MomsUtgHog>" in draft.body, draft.body
    returns = "/vat/periods/202601/returns"
    post("/vouchers", sale("2026-02-02", 1.00, 0.25, vat_period="202601"), expect=422)
    post(returns, {"plan_etag": "stale"}, expect=412)
    post(returns, {}, expect=400)
    filed = post(returns, {"plan_etag": report["filing"]["etag"]}, headers={"Idempotency-Key": "vat-202601-0001"})
    assert (filed.json["return"]["number"], filed.json["posted"]) == (1, 2), filed.json
    assert filed.json["transfer"]["vat_transfer"] == "202601", filed.json
    assert filed.json["return"]["voucher"] == filed.json["transfer"]["id"], filed.json
    assert post(returns, {"plan_etag": report["filing"]["etag"]},
                headers={"Idempotency-Key": "vat-202601-0001"}).json == filed.json
    kept = get("/vat/periods/202601/file?return=1")
    assert kept.body == draft.body
    assert hashlib.sha256(kept.body).hexdigest() == filed.json["return"]["sha256"]
    get("/vat/periods/202601/file?return=2", expect=404)
    get("/vat/periods/202601/file?return=first", expect=400)
    get("/vat/periods/209901", expect=404)
    again = get("/vat/periods/202601").json["filing"]
    assert [one["code"] for one in again["hindrances"]] == ["vat.unchanged"], again
    post(returns, {"plan_etag": again["etag"]}, expect=409)

    # Found afterwards: a later voucher that belongs to the period.
    late = post("/vouchers", sale("2026-02-02", 400.00, 100.00, vat_period="202601"))
    assert late.json["vat_period"] == "202601", late.json
    changed = get("/vat/periods").json["items"][0]
    assert (changed["state"], changed["to_pay"]) == ("changed", "350"), changed
    report = get("/vat/periods/202601").json
    assert [one["id"] for one in report["moved"]] == [late.json["id"]], report["moved"]
    assert "vat.moved-not-posted" in [one["code"] for one in report["filing"]["hindrances"]]
    plan = get("/lock/plan?date=2026-02-02").json
    post("/lock", {"date": "2026-02-02", "plan_etag": plan["etag"]}, expect=200)
    report = get("/vat/periods/202601").json
    second = post(returns, {"plan_etag": report["filing"]["etag"], "without_transfer": True})
    assert second.json["return"]["number"] == 2 and "transfer" not in second.json, second.json
    # A correction can belong to it too.
    fixed = post(f"/vouchers/{late.json['id']}/correction",
                 {"date": "2026-02-10", "reason": "Dubbelt", "vat_period": "202601"})
    assert fixed.json["correction"]["vat_period"] == "202601", fixed.json
    assert call("POST", "/verify", expect=200).json == {"issues": []}


def tax_forms(client, accounts):
    """The rows of a year in the tax form: the codes of the accounts, the
    rows, and the files that are made of them."""
    get, post, call = client.get, client.post, client.call
    # The company is a limited company, and the files need its address.
    assert get("").json["legal_form"] == "limited-company"
    settings = get("/invoice-settings")
    content = {key: value for key, value in settings.json.items()
               if key not in ("etag", "logo", "remarks", "numbers_begun")}
    content["address"] = {"street": "Storgatan 1", "postal_code": "111 22", "city": "Stockholm"}
    call("PUT", "/invoice-settings", content, headers={"If-Match": settings.headers["etag"]}, expect=200)

    # The codes that the numbers of the accounts suggest.
    suggested = get("/sru/suggestions").json
    offered = {item["number"]: item for item in suggested["items"]}
    assert (suggested["form"], offered["1930"]["suggested"], offered["8999"]["suggested"]) == (
        "INK2R", "7281", "7450/7550"), suggested
    # One that had another code says which.
    assert offered["3002"]["current"] == "7410 R1", offered["3002"]
    wanted = {"accounts": [item["account"] for item in suggested["items"]], "etag": suggested["etag"]}
    post("/sru/suggestions", wanted | {"etag": "stale"}, expect=412)
    post("/sru/suggestions", {"accounts": [], "etag": suggested["etag"]}, expect=400)
    post("/sru/suggestions", {"accounts": ["none"], "etag": suggested["etag"]}, expect=422)
    assert post("/sru/suggestions", wanted, expect=200).json == {"changed": len(suggested["items"])}
    assert get("/sru/suggestions").json["items"] == []
    assert get(f"/accounts/{accounts['1930']}").json["reporting_code"] == "7281"

    # The years, the latest first, and the rows of one that is posted.
    years = get("/sru/years").json
    assert years["legal_form"] == "limited-company", years
    listed = {year["year"]: year for year in years["items"]}
    assert [year["year"] for year in years["items"]] == sorted(listed, reverse=True), years
    assert (listed["2025"]["form"], listed["2025"]["period"], listed["2025"]["state"], listed["2025"]["filings"]) == (
        "INK2R", "2025P4", "open", 0), listed["2025"]
    rows = get("/sru/years/2025")
    assert rows.json["etag"] == rows.headers["etag"].strip('"'), rows.headers
    assert (rows.json["form"], rows.json["period"], rows.json["state"], rows.json["filings"]) == (
        "INK2R", "2025P4", "open", []), rows.json
    by_code = {row["code"]: row for row in rows.json["rows"]}
    balance = {row["number"]: row["closing"] for row in
               get("/reports/trial-balance?from=2025-01-01&to=2025-12-31").json["rows"]}
    # What is at the bank is in its field, which is filed in whole kronor,
    # towards zero.
    bank = by_code["7281"]
    behind = {account["number"]: account["amount"] for account in bank["accounts"]}
    assert behind["1930"] == balance["1930"], (bank, balance)
    assert decimal.Decimal(bank["exact"]) == sum(map(decimal.Decimal, behind.values())), bank
    assert bank["amount"] == int(decimal.Decimal(bank["exact"])), bank
    assert "sign" not in bank and by_code["7410"]["sign"] == "+" and by_code["7513"]["sign"] == "-", by_code
    get("/sru/years/2031", expect=404)
    get("/sru/years/2025?language=en", expect=400)
    made_pdfs = get("/api/v1/server", login=False).json["pdf"]
    paper = get("/sru/years/2025?format=pdf&language=en&download=true&accounts=false",
                expect=200 if made_pdfs else 501)
    if made_pdfs:
        assert paper.headers["content-type"] == "application/pdf" and paper.body.startswith(b"%PDF-"), paper
        named = paper.headers["content-disposition"]
        assert named.startswith("attachment; filename*=UTF-8''Tax%20form%20rows%20"), named

    # The files, of the rows that were looked at and of no others.
    filings = "/sru/years/2025/filings"
    stopping = [finding for finding in rows.json["findings"] if finding["stops"]]
    assert not rows.json["stopped"] and not stopping, rows.json["findings"]
    looked_at = {"statement_etag": rows.json["etag"]}
    post(filings, {}, expect=400)
    post(filings, {"statement_etag": "stale"}, expect=412)
    post("/sru/years/2031/filings", looked_at, expect=404)
    once = {"Idempotency-Key": "sru-2025-0001"}
    made = post(filings, looked_at, headers=once)
    assert (made.json["number"], made.json["year"], made.json["form"], made.json["period"]) == (
        1, "2025", "INK2R", "2025P4"), made.json
    assert made.headers["location"].endswith("/sru/filings/1"), made.headers
    assert {row["code"]: row["amount"] for row in made.json["rows"]} == {
        code: row["amount"] for code, row in by_code.items() if row["amount"]}, made.json
    assert post(filings, looked_at, headers=once).json == made.json
    after = get("/sru/years/2025")
    assert (after.json["state"], [one["number"] for one in after.json["filings"]]) == ("filed", [1]), after.json
    again = post(filings, {"statement_etag": after.json["etag"]}, expect=409)
    assert again.json["code"] == "sru.unchanged", again.json
    assert get("/sru/filings/1").json == made.json
    get("/sru/filings/2", expect=404)
    get("/sru/filings/first", expect=404)
    for file in made.json["files"]:
        content = get(f"/sru/filings/1/files/{file['name']}")
        assert content.headers["content-type"] == "text/plain; charset=iso-8859-1", content.headers
        assert content.headers["content-disposition"] == f"attachment; filename*=UTF-8''{file['name']}", content.headers
        assert (len(content.body), hashlib.sha256(content.body).hexdigest()) == (file["size"], file["sha256"]), file
    blocks = get("/sru/filings/1/files/BLANKETTER.SRU").body.decode("iso-8859-1")
    assert blocks.startswith("#BLANKETT INK2R-2025P4\r\n#IDENTITET 165561111112 "), blocks
    assert f"\r\n#UPPGIFT 7281 {bank['amount']}\r\n" in blocks and blocks.endswith("#BLANKETTSLUT\r\n#FIL_SLUT\r\n"), blocks
    information = get("/sru/filings/1/files/INFO.SRU").body.decode("iso-8859-1")
    assert "\r\n#ORGNR 165561111112\r\n" in information and "\r\n#POSTNR 11122\r\n" in information, information
    get("/sru/filings/1/files/ANNAN.SRU", expect=404)
    get("/sru/filings/2/files/INFO.SRU", expect=404)

    # The books say something else afterwards: new files, and the first ones stay.
    rent = get(f"/accounts/{accounts['5010']}")
    call("PATCH", f"/accounts/{accounts['5010']}", {"reporting_code": "7514"},
         headers={"If-Match": rent.headers["etag"]}, expect=200)
    changed = get("/sru/years/2025")
    assert changed.json["state"] == "changed", changed.json
    assert "sru.changed" in [finding["id"] for finding in changed.json["findings"]], changed.json["findings"]
    second = post(filings, {"statement_etag": changed.json["etag"]})
    assert second.json["number"] == 2, second.json
    assert get("/sru/filings/1").json == made.json
    listed = {year["year"]: year for year in get("/sru/years").json["items"]}
    assert (listed["2025"]["state"], listed["2025"]["filings"]) == ("filed", 2), listed["2025"]
    assert "filed_at" in listed["2025"], listed["2025"]

    # A company that nobody has said what it is has no form.
    company = get("")
    nobody = call("PATCH", "", {"legal_form": ""}, headers={"If-Match": company.json["etag"]}, expect=200)
    get("/sru/suggestions", expect=409)
    without = get("/sru/years").json
    assert "legal_form" not in without and without["suggested_legal_form"] == "limited-company", without
    assert {year["state"] for year in without["items"]} == {"none"}, without
    none = get("/sru/years/2025").json
    assert (none["rows"], none["state"], none["stopped"]) == ([], "none", True) and "form" not in none, none
    call("PATCH", "", {"legal_form": "limited-company"}, headers={"If-Match": nobody.json["etag"]}, expect=200)
    assert call("POST", "/verify", expect=200).json == {"issues": []}


SIE_VOUCHERS = """#FLAGGA 0
#PROGRAM "Löneprogrammet" 2.1
#FORMAT PC8
#GEN 20260430
#SIETYP 4
#DIM 6 Projekt
#OBJEKT 6 P1 "Projekt ett"
#VER L 7 20260425 "Löner april" 20260426 bo
{
#TRANS 5010 {6 P1} 100.00 "" "Anna Öberg"
#TRANS 1930 {} -100.00
}
""".encode("cp437")

SIE_BOOKS = """#FLAGGA 0
#FORMAT PC8
#SIETYP 4
#FNAMN "Provbolaget"
#RAR 0 20260101 20261231
#KONTO 1930 Bank
#IB 0 1930 100.00
#VER A 1 20260425 Hyra
{
#TRANS 5010 {} 50
#TRANS 1930 {} -50
}
""".encode("cp437")


def sie(client):
    """SIE: vouchers from another system; and what is said of a file that
    has the books of a company, which this one has already."""
    get, post = client.get, client.post
    sends = {"Content-Type": "application/octet-stream"}
    checked = post("/sie/check", SIE_VOUCHERS, headers=sends, expect=200).json
    assert (checked["kind"], checked["encoding"], checked["program"]) == ("vouchers", "cp437", "Löneprogrammet")
    assert (checked["stopped"], checked["to_confirm"], checked["vouchers"]) == (False, False, 1), checked
    assert "Anna Öberg" in checked["samples"] or "Löneprogrammet" in checked["samples"], checked["samples"]
    chosen = "&".join(("kind=vouchers", "encoding=cp437", "series=%7B%22L%22%3A%22A%22%7D", "difference_account=2099",
                       "lock_date=2026-04-30", "redate=true"))
    assert post(f"/sie/check?{chosen}", SIE_VOUCHERS, headers=sends, expect=200).json["series"][0]["code"] == "A"
    post("/sie/check?redate=perhaps", SIE_VOUCHERS, headers=sends, expect=400)
    post("/sie/check?series=A", SIE_VOUCHERS, headers=sends, expect=400)

    books_file = post("/sie/check?kind=books", SIE_BOOKS, headers=sends, expect=200).json
    assert books_file["stopped"] and books_file["kind"] == "books", books_file
    assert "sie.year-has-vouchers" in [one["code"] for one in books_file["findings"]], books_file
    # What the balances of a file are against its vouchers, and what it has that is not read in.
    whole = SIE_BOOKS.replace(b"20260101 20261231", b"20270101 20271231").replace(b"20260425", b"20270425")
    whole = whole.replace(b"#VER", b"#UB 0 1930 40\n#RES 0 5010 50\n#PBUDGET 0 202701 5010 {} 1\n#ADRESS a b c d\n#VER")
    whole += b"#VER A 2 20270426 Tom\n{\n#BTRANS 5010 {} 5\n}\n"
    told = post("/sie/check?kind=books", whole, headers=sends, expect=200).json
    against = told["reconciliation"]
    assert (against["closing"], against["differing"], against["opening"]) == ("differs", 1, "differs"), told
    assert against["differences"] == [{"account": "1930", "in_file": "40.00", "here": "50.00"}], told
    assert told["has_vouchers"] and told["kind_reason"] == "chosen" and told["series"][0]["voided"] == "2", told
    assert told["changed_rows"] == {"added": 0, "removed": 1}, told
    assert {"what": "budget", "count": 1} in told["not_read"], told
    assert {"what": "record", "record": "#ADRESS", "count": 1} in told["not_read"], told
    assert sum(one["count"] for one in told["finding_counts"]) == len(told["findings"]) + told["more_findings"], told
    not_one = post("/sie/check", b"<html>", headers=sends, expect=200).json
    assert not_one["stopped"] and not_one["findings"][0]["code"] == "sie.not-a-sie-file", not_one

    def wanted(check, more=""):
        return f"/sie/imports?name=l%C3%B6n.si&plan_etag={check['etag']}{more}"

    assert get("/sie/imports").json == {"items": []}
    everything = f"&{chosen}&confirmed=false"
    post(wanted({"etag": "stale"}, everything), SIE_VOUCHERS, headers=sends, expect=412)
    post("/sie/imports?name=x", SIE_VOUCHERS, headers=sends, expect=400)
    checked = post(f"/sie/check?{chosen}", SIE_VOUCHERS, headers=sends, expect=200).json
    keyed = sends | {"Idempotency-Key": "sie-0001"}
    made = post(wanted(checked, everything), SIE_VOUCHERS, headers=keyed)
    assert (made.json["number"], made.json["vouchers"], made.json["file_name"]) == (1, 1, "lön.si"), made.json
    assert post(wanted(checked, everything), SIE_VOUCHERS, headers=keyed).json == made.json
    assert get("/sie/imports").json["items"] == [made.json]
    again = post("/sie/check", SIE_VOUCHERS, headers=sends, expect=200).json
    assert again["to_confirm"], again
    post(wanted(again), SIE_VOUCHERS, headers=sends, expect=409)
    post(wanted(again).replace("l%C3%B6n.si", ""), SIE_VOUCHERS, headers=sends, expect=422)

    voucher = next(one for one in get("/vouchers?limit=1000").json["items"] if "origin" in one)
    assert voucher["origin"] == {"import": 1, "program": "Löneprogrammet 2.1", "voucher": "L 7",
                                 "entered": "2026-04-26", "signature": "bo"}, voucher
    pay = next(line for line in voucher["lines"] if "objects" in line)
    assert pay["objects"] == [{"dimension": "6", "code": "P1", "name": "Projekt ett", "dimension_name": "Projekt"}]
    # They are written as they were read.
    lines = [{name: line[name] for name in ("account", "amount", "text", "objects") if name in line}
             for line in voucher["lines"]]
    changed = client.call("PUT", f"/vouchers/{voucher['id']}", {"date": voucher["date"], "text": "Löner", "lines": lines},
                          headers={"If-Match": voucher["etag"]}, expect=200).json
    assert [line.get("objects") for line in changed["lines"]] == [line.get("objects") for line in voucher["lines"]]
    assert client.call("POST", "/verify", expect=200).json == {"issues": []}

    # The books of a year as a file (design 20): what it would hold, and the file itself.
    told = get("/sie/export?year=2026").json
    assert (told["type"], told["posted_only"], told["year"]["start"][:4]) == (4, True, "2026"), told
    file = get("/sie/export/file?year=2026")
    assert file.body.startswith(b'#FLAGGA 0\r\n#KSUMMA\r\n#PROGRAM "GnuCash SE" '), file.body[:80]
    assert len(file.body) == told["size"] and b"\r\n#KSUMMA " in file.body, told
    assert told["file_name"].endswith(" SIE4.se") and "SIE4.se" in file.headers["content-disposition"], told
    # The voucher that was imported is preliminary, and its line belongs to a project.
    whole = get("/sie/export?year=2026-04-30&type=3&preliminary=true").json
    assert (whole["type"], whole["posted_only"], whole["objects"], whole["vouchers"]) == (3, False, 1, 0), whole
    assert whole["preliminary"] >= 1 and told["preliminary"] == whole["preliminary"], (told, whole)
    periods = get("/sie/export/file?year=2026&type=2&preliminary=false").body
    assert b"\r\n#SIETYP 2\r\n" in periods and b"#VER" not in periods and b"#OBJEKT" not in periods
    get("/sie/export?year=2026&type=7", expect=400)
    get("/sie/export/file", expect=400)
    get("/sie/export/file?year=1899", expect=404)


BANK_MAY = """Datum;Text;Belopp;Saldo
2026-05-04;Hyra maj;-8 000,00;42 000,00
2026-05-06;Kund AB faktura 12;12 500,00;54 500,00
2026-05-06;Kortköp Biltema;-99,00;54 401,00
""".encode()

# Rows copied out of the internet bank: nothing says which column is which.
BANK_ROWS = "Swish;2026-05-11;2026-05-11;250,00;54 651,00\nSwish;2026-05-11;2026-05-11;250,00;54 901,00\n".encode()


def bank(client, accounts):
    """The accounts at banks, and the statements that are read in for them."""
    get, post, call = client.get, client.post, client.call
    sends = {"Content-Type": "application/octet-stream"}
    assert get("/bank-accounts").json == {"items": []}
    wanted = {"name": "Företagskonto", "account": accounts["1930"], "bank": "Nordea",
              "number": "SE45 5000 0000 0583 9825 7466"}
    made = post("/bank-accounts", wanted, headers={"Idempotency-Key": "bank-account-0001"})
    assert post("/bank-accounts", wanted, headers={"Idempotency-Key": "bank-account-0001"}).json == made.json
    account = made.json
    assert (account["account_number"], account["statements"], account["lines"]) == ("1930", 0, 0), account
    assert made.headers["location"].endswith(f"/bank-accounts/{account['id']}")
    post("/bank-accounts", wanted | {"name": "En gång till", "number": ""}, expect=409)
    post("/bank-accounts", {"name": "Utan konto", "account": "none"}, expect=422)
    post("/bank-accounts", {"name": "Utan konto", "colour": "red"}, expect=400)
    one = f"/bank-accounts/{account['id']}"
    assert get(one).json == account
    get("/bank-accounts/none", expect=404)
    call("PUT", one, wanted, expect=428)
    call("PUT", one, wanted, headers={"If-Match": '"stale"'}, expect=412)
    account = call("PUT", one, wanted | {"name": "Företagskontot"}, headers={"If-Match": made.headers["etag"]},
                   expect=200).json
    assert account["name"] == "Företagskontot", account

    # Another one, that nothing is read in for, can be removed; and the
    # account of the books that it was is free again.
    giro = post("/accounts", {"number": "1920", "name": "Plusgiro", "type": "bank"})
    spare = post("/bank-accounts", {"name": "Plusgirot", "account": giro.json["id"], "hidden": True})
    assert [each["name"] for each in get("/bank-accounts").json["items"]] == ["Företagskontot", "Plusgirot"]
    call("DELETE", f"/accounts/{giro.json['id']}", headers={"If-Match": giro.headers["etag"]}, expect=409)
    call("DELETE", f"/bank-accounts/{spare.json['id']}", headers={"If-Match": spare.headers["etag"]}, expect=204)
    call("DELETE", f"/accounts/{giro.json['id']}", headers={"If-Match": giro.headers["etag"]}, expect=204)

    # A statement is looked at, and then that is read in.
    checked = post(f"{one}/statement-check", BANK_MAY, headers=sends, expect=200).json
    assert (checked["kind"], checked["stopped"], checked["lines"], checked["new_lines"]) == ("table", False, 3, 3), checked
    assert (checked["from"], checked["to"], checked["money_in"], checked["money_out"]) == (
        "2026-05-04", "2026-05-06", "12500.00", "8099.00"), checked
    assert (checked["opening"], checked["closing"]) == ("50000.00", "54401.00"), checked
    assert [line["amount"] for line in checked["first_lines"]] == ["-8000.00", "12500.00", "-99.00"], checked
    not_one = post(f"{one}/statement-check", b"%PDF-1.7 kontoutdrag", headers=sends, expect=200).json
    assert not_one["stopped"] and not_one["findings"][0]["code"] == "bank.is-pdf", not_one
    post(f"{one}/statement-check?layout=columns", BANK_MAY, headers=sends, expect=400)
    post(f"{one}/statement-check?layout=%7B%22date%22%3A99%7D", BANK_MAY, headers=sends, expect=422)
    post(f"/bank-accounts/none/statement-check", BANK_MAY, headers=sends, expect=404)

    def reading(check, name="maj.csv", more=""):
        return f"{one}/statements?name={name}&plan_etag={check['etag']}{more}"

    post(reading({"etag": "stale"}), BANK_MAY, headers=sends, expect=412)
    post(f"{one}/statements?name=maj.csv", BANK_MAY, headers=sends, expect=400)
    post(reading(checked, ""), BANK_MAY, headers=sends, expect=422)
    keyed = sends | {"Idempotency-Key": "bank-statement-0001"}
    read_in = post(reading(checked, more="&confirmed=false"), BANK_MAY, headers=keyed)
    statement = read_in.json
    assert post(reading(checked, more="&confirmed=false"), BANK_MAY, headers=keyed).json == statement
    assert (statement["number"], statement["lines"], statement["known_lines"], statement["file_name"]) == (
        1, 3, 0, "maj.csv"), statement
    assert read_in.headers["location"].endswith(f"/bank-statements/{statement['id']}")
    again = post(f"{one}/statement-check", BANK_MAY, headers=sends, expect=200).json
    assert again["stopped"] and (again["new_lines"], again["known_lines"]) == (0, 3), again
    assert "bank.nothing-new" in [each["code"] for each in again["findings"]], again
    post(reading(again), BANK_MAY, headers=sends, expect=409)

    # Rows without headings: the columns are told from what is in them,
    # which somebody has to confirm, or they are pointed out.
    guessed = post(f"{one}/statement-check", BANK_ROWS, headers=sends, expect=200).json
    assert guessed["to_confirm"] and not guessed["stopped"] and guessed["preview"], guessed
    post(reading(guessed, "rader.txt"), BANK_ROWS, headers=sends, expect=409)
    columns = "layout=%7B%22date%22%3A2%2C%22text%22%3A%5B1%5D%2C%22amount%22%3A4%2C%22balance%22%3A5%7D"
    pointed = post(f"{one}/statement-check?{columns}", BANK_ROWS, headers=sends, expect=200).json
    assert (pointed["to_confirm"], pointed["new_lines"], pointed["layout"]["date"]) == (False, 2, 2), pointed
    second = post(reading(pointed, "rader.txt", f"&{columns}"), BANK_ROWS, headers=sends).json
    assert (second["number"], second["lines"]) == (2, 2), second

    account = get(one).json
    assert (account["statements"], account["lines"], account["last_date"], account["last_balance"]) == (
        2, 5, "2026-05-11", "54901.00"), account
    assert account["layout"]["amount"] == 4, account

    # The statements, the last one first, and their lines.
    page = get(f"/bank-statements?bank_account={account['id']}&limit=1").json
    assert page["items"] == [second] and page["next"], page
    assert get(f"/bank-statements?limit=1&after={page['next']}").json == {"items": [statement]}
    assert get(f"/bank-statements/{statement['id']}").json == statement
    get("/bank-statements/none", expect=404)
    get("/bank-statements?after=nowhere", expect=400)
    lines = get("/bank-lines").json["items"]
    assert [line["amount"] for line in lines] == ["-8000.00", "12500.00", "-99.00", "250.00", "250.00"], lines
    assert [line["balance"] for line in lines][-2:] == ["54651.00", "54901.00"], lines
    assert {line["state"] for line in lines} == {"todo"} and lines[3]["id"] != lines[4]["id"], lines
    of_one = get(f"/bank-lines?bank_account={account['id']}&statement={statement['id']}&from=2026-05-05"
                 f"&to=2026-05-06&state=todo&text=biltema&order=desc&limit=1").json
    assert [line["text"] for line in of_one["items"]] == ["Kortköp Biltema"] and "next" not in of_one, of_one
    first = get("/bank-lines?order=desc&limit=2").json
    assert [line["id"] for line in first["items"]] == [lines[4]["id"], lines[3]["id"]], first
    rest = get(f"/bank-lines?order=desc&limit=2&after={first['next']}").json
    assert [line["id"] for line in rest["items"]] == [lines[2]["id"], lines[1]["id"]], rest
    assert get(f"/bank-lines/{lines[0]['id']}").json == lines[0]
    get("/bank-lines/none", expect=404)
    get("/bank-lines?state=perhaps", expect=400)

    # The file is among the documents, with its statement, and not in the inbox.
    kept = get(f"/documents/{statement['document']}")
    assert (kept.json["bank_statement"], kept.json["name"]) == (statement["id"], "maj.csv"), kept.json
    assert statement["document"] not in [each["id"] for each in get("/documents?inbox=true").json["items"]]
    call("DELETE", f"/documents/{statement['document']}", headers={"If-Match": kept.headers["etag"]}, expect=409)
    # An account with statements stays, and so does its account of the books.
    call("DELETE", one, headers={"If-Match": get(one).headers["etag"]}, expect=409)
    assert client.call("POST", "/verify", expect=200).json == {"issues": []}
    bank_matches(client, accounts, account, lines)


def bank_matches(client, accounts, account, lines):
    """What the lines are in the books, and how the bank and the books differ."""
    get, post, call = client.get, client.post, client.call
    one = f"/bank-accounts/{account['id']}"
    rent, paid, card, swish, other_swish = lines

    def match(answer):
        return {"If-Match": answer.headers["etag"]}

    def line(which):
        return get(f"/bank-lines/{which['id']}").json

    assert get(one).json["todo"] == 5
    assert all(each["left"] == each["amount"] and each["matches"] == [] for each in lines), lines

    # A voucher is entered for a line, on the line's day.
    entry = {"text": "Hyra maj", "lines": [{"account": accounts["1930"], "amount": "-8000.00"},
                                          {"account": accounts["5010"], "amount": "8000.00"}]}
    wanted = {"how": "entered", "lines": [{"line": rent["id"]}], "entry": entry}
    keyed = {"Idempotency-Key": "bank-match-0001"}
    made = post("/bank-matches", wanted, headers=keyed)
    assert post("/bank-matches", wanted, headers=keyed).json == made.json
    entered = made.json
    assert made.headers["location"].endswith(f"/bank-matches/{entered['id']}")
    assert (entered["how"], entered["lines"], entered["voucher_date"]) == (
        "entered", [{"line": rent["id"], "amount": "-8000.00"}], "2026-05-04"), entered
    kept = get(f"/bank-matches/{entered['id']}")
    assert kept.json == entered and kept.headers["etag"] == made.headers["etag"]
    get("/bank-matches/none", expect=404)
    done = line(rent)
    assert (done["state"], done.get("left"), [each["id"] for each in done["matches"]]) == (
        "done", None, [entered["id"]]), done
    voucher = get(f"/vouchers/{entered['voucher']}")
    assert voucher.json["bank_lines"] == [rent["id"]], voucher.json
    # The voucher stays while it is what the line is.
    call("DELETE", f"/vouchers/{entered['voucher']}", headers=match(voucher), expect=409)
    post("/bank-matches", wanted, expect=409)
    post("/bank-matches", wanted | {"lines": [{"line": card["id"]}]}, expect=422)  # 99 is not 8 000.
    post("/bank-matches", {"how": "entered", "lines": [{"line": "none"}], "entry": entry}, expect=422)
    post("/bank-matches", {"how": "perhaps", "lines": [{"line": card["id"]}]}, expect=400)
    post("/bank-matches", {"how": "struck", "lines": [{"line": card["id"]}], "colour": "red"}, expect=400)

    # Nothing is to be entered for a line: somebody says why.
    post("/bank-matches", {"how": "struck", "lines": [{"line": card["id"]}]}, expect=422)
    struck = post("/bank-matches", {"how": "struck", "lines": [{"line": card["id"]}],
                                    "reason": "Privat köp, återbetalt samma dag"})
    assert (line(card)["state"], struck.json.get("voucher")) == ("struck", None), struck.json

    # A voucher that is there is suggested for the line that it is, and what
    # is suggested is what is sent.
    there = post("/vouchers", {"date": "2026-05-12", "text": "Swish",
                               "lines": [{"account": accounts["1930"], "amount": "250.00"},
                                         {"account": accounts["3001"], "amount": "-250.00"}]}).json
    asked = get(f"/bank-lines?bank_account={account['id']}&state=todo&suggestions=true").json["items"]
    assert [each["id"] for each in asked] == [paid["id"], swish["id"], other_swish["id"]], asked
    found = [each for each in asked[1]["suggestions"] if each["kind"] == "voucher"]
    assert [each["match"]["voucher"] for each in found] == [there["id"]], asked[1]
    assert get("/bank-lines").json["items"][3]["suggestions"] == []  # Only when they are asked for.
    get("/bank-lines?suggestions=perhaps", expect=400)
    ticked = post("/bank-matches", found[0]["match"])
    assert (ticked.json["how"], ticked.json["voucher"]) == ("voucher", there["id"]), ticked.json
    # The other line of the same day and amount is another payment.
    post("/bank-matches", {"how": "voucher", "lines": [{"line": other_swish["id"]}], "voucher": there["id"]},
         expect=409)

    # A payment of an invoice takes a part of a line.
    owed = get("/invoices?open=true").json["items"][-1]
    settles = {"parts": [{"invoice": owed["id"], "amount": owed["open"]}], "note": "Ur kontoutdraget"}
    part = post("/bank-matches", {"how": "payment", "lines": [{"line": paid["id"], "amount": owed["open"]}],
                                  "settles": settles})
    assert (part.json["how"], part.json["lines"][0]["amount"]) == ("payment", owed["open"]), part.json
    half = line(paid)
    assert half["state"] == "todo" and float(half["left"]) == 12500 - float(owed["open"]), half
    payment = get(f"/payments/{part.json['payment']}")
    assert payment.json["voucher"] == part.json["voucher"], payment.json
    call("POST", f"/payments/{part.json['payment']}/undo", {"reason": "Fel"}, headers=match(payment), expect=409)

    # Taken back, the line is to do again; the payment is as it was, and can
    # be undone like any other.
    call("DELETE", f"/bank-matches/{part.json['id']}", expect=428)
    call("DELETE", f"/bank-matches/{part.json['id']}", headers={"If-Match": '"stale"'}, expect=412)
    call("DELETE", f"/bank-matches/{part.json['id']}", headers=match(part), expect=204)
    get(f"/bank-matches/{part.json['id']}", expect=404)
    assert line(paid)["left"] == "12500.00"
    call("POST", f"/payments/{part.json['payment']}/undo", {"reason": "Bara ett prov"},
         headers=match(get(f"/payments/{part.json['payment']}")), expect=200)

    # The bank and the books on a day, and what explains the difference.
    told = get(f"{one}/reconciliation").json
    assert (told["date"], told["bank_balance"], told["first_date"]) == ("2026-05-11", "54901.00", "2026-05-04"), told
    # The voucher of the day after is not in the books on the day: its line
    # is still the bank's alone then.
    assert [each["line"] for each in told["bank_only"]] == [
        paid["id"], card["id"], swish["id"], other_swish["id"]], told
    assert [each["state"] for each in told["bank_only"]] == ["todo", "struck", "later", "todo"], told
    assert (told["unexplained"], told["bank_only_sum"], told["book_only"]) == ("0.00", "12901.00", []), told
    later = get(f"{one}/reconciliation?date=2026-05-31").json
    assert (later["unexplained"], later["bank_date"], later["bank_only_sum"]) == (
        "0.00", "2026-05-11", "12651.00"), later
    assert [each["line"] for each in later["bank_only"]] == [paid["id"], card["id"], other_swish["id"]], later
    before = get(f"{one}/reconciliation?date=2026-04-30").json
    assert "bank_balance" not in before and before["bank_only"] == [], before
    get(f"{one}/reconciliation?date=2026-02-30", expect=400)
    get("/bank-accounts/none/reconciliation", expect=404)
    made_pdfs = get("/api/v1/server", login=False).json["pdf"]
    paper = get(f"{one}/reconciliation?date=2026-05-11&format=pdf&language=en&download=true",
                expect=200 if made_pdfs else 501)
    if made_pdfs:
        assert paper.headers["content-type"] == "application/pdf" and paper.body.startswith(b"%PDF-"), paper
        named = paper.headers["content-disposition"]
        assert named.startswith("attachment; filename*=UTF-8''Bank%20reconciliation%20"), named
    get(f"{one}/reconciliation?language=en", expect=400)
    assert client.call("POST", "/verify", expect=200).json == {"issues": []}


def main():
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    binary, description = os.path.abspath(sys.argv[1]), sys.argv[2]
    with open(description, encoding="utf-8") as file:
        contract = Contract(yaml.safe_load(file))

    # The books in SQLite, and in PostgreSQL where util/se/pg-env runs one.
    storages = ["sqlite3"] + (["postgres"] if os.environ.get("GCSE_PG_URL") else [])
    problems = []
    log = ""
    for storage in storages:
        host = BookHost(binary, postgres=storage == "postgres")
        try:
            if storage == "sqlite3":
                problems += compare_routes(host, contract)
            host.create()
            host.make_web_root()
            host.start()
            client = Client(host, contract)
            scenario(host, client)
            assert host.stop() == 0

            # One who may only read: the refusal is as described too.
            host.start("--role", "reader")
            client.get("/accounts")
            client.post("/accounts", {"name": "Kassa", "type": "cash"}, expect=403)
            client.post("/documents?name=a.pdf", b"%PDF-1", expect=403)
            client.post("/customers", {"name": "Kund"}, expect=403)
            assert host.stop() == 0
        finally:
            log = host.read_log() if os.path.exists(host.log_file) else ""
            host.close()

        # A company without accounts gets its chart from a template.
        host = BookHost(binary, postgres=storage == "postgres")
        try:
            host.create("Mallbolaget AB")
            host.start()
            charts(host, Client(host, contract), storage)
            assert host.stop() == 0
        finally:
            log = host.read_log() if os.path.exists(host.log_file) else log
            host.close()

        # A company with the chart of an earlier year gets the one of this year.
        host = BookHost(binary, postgres=storage == "postgres")
        try:
            host.create("Äldre bolaget AB")
            host.start()
            older_chart(Client(host, contract))
            assert host.stop() == 0
        finally:
            log = host.read_log() if os.path.exists(host.log_file) else log
            host.close()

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
        print(f"test-contract: {problem}", file=sys.stderr)
    if problems:
        print(log[-3000:], file=sys.stderr)
        return 1
    print(f"test-contract: {len(every)} operations carried out and held against the description, "
          f"refusals with {len(contract.refusals)} statuses, the books in {' and '.join(storages)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
