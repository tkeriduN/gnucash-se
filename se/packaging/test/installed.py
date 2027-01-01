#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""The package of GnuCash SE as somebody who has just installed it meets it:
the program of the menu is started, a company is made with a chart of
accounts, a voucher is entered, a report comes out as a PDF, the company is
backed up, and the program is ended. Run as an ordinary user on a system
where the package is installed (se/packaging/test/in-clean-system.sh does
that in a container). It uses nothing but what the package installed and
Python's own library."""

import http.client
import json
import locale
import os
import subprocess
import sys
import time

DESKTOP = "/usr/bin/gcse-desktop"
PREFIX = "/opt/gnucash-se"


def check(what, said):
    if not what:
        print(f"FAILED: {said}", file=sys.stderr)
        subprocess.run([DESKTOP, "--quit"], capture_output=True, timeout=120)
        sys.exit(1)
    print(f"ok: {said}")


class Browser:
    """What a browser keeps and sends."""

    def __init__(self, port):
        self.port = port
        self.cookie = None
        self.csrf = None

    def call(self, method, path, body=None, headers=None, api=True):
        sent = {"Origin": f"http://127.0.0.1:{self.port}"}
        if self.cookie:
            sent["Cookie"] = self.cookie
        if self.csrf and method not in ("GET", "HEAD"):
            sent["X-GCSE-CSRF"] = self.csrf
        data = None
        if body is not None:
            data = json.dumps(body).encode()
            sent["Content-Type"] = "application/json"
        sent.update(headers or {})
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=180)
        try:
            connection.request(method, ("/api/v1" if api else "") + path, body=data, headers=sent)
            response = connection.getresponse()
            content = response.read()
            kind = response.getheader("content-type", "")
            parsed = json.loads(content) if "json" in kind and content else None
            return response.status, dict(response.getheaders()), content, parsed
        finally:
            connection.close()

    def patiently(self, method, path, **more):
        """Ask until the company's books have been read in."""
        deadline = time.monotonic() + 180
        while True:
            answer = self.call(method, path, **more)
            loading = answer[0] == 503 and (answer[3] or {}).get("code") == "company.loading"
            if not loading or time.monotonic() > deadline:
                return answer
            time.sleep(0.2)


def language():
    """Swedish where the system has it; the engine's texts follow the
    company's language, and need the locale."""
    try:
        locale.setlocale(locale.LC_MESSAGES, "sv_SE.UTF-8")
        locale.setlocale(locale.LC_MESSAGES, "C")
        return "sv"
    except locale.Error:
        return "en"


def main():
    check(os.geteuid() != 0, "run as an ordinary user, as the program is")
    where = subprocess.run([DESKTOP, "--where"], capture_output=True, text=True, timeout=60)
    check(where.returncode == 0 and "/.config/gnucash-se/" in where.stdout
          and "/.local/share/gnucash-se" in where.stdout, "gcse-desktop says where its files are")

    started = subprocess.run([DESKTOP, "--print-url"], capture_output=True, text=True, timeout=180)
    check(started.returncode == 0, f"gcse-desktop starts the program ({started.stderr.strip()})")
    address = started.stdout.strip()
    check(address.startswith("http://127.0.0.1:") and "/#code=" in address, "it gives an address with a code")
    port = int(address.split(":")[2].split("/")[0])
    browser = Browser(port)

    # The web client came with the package and is what the address serves.
    status, headers, content, _ = browser.call("GET", "/", api=False)
    check(status == 200 and b"<html" in content.lower() and "text/html" in headers.get("Content-Type", ""),
          "the web client is served")
    status, _, content, _ = browser.call("GET", "/openapi.yaml")
    check(status == 200 and b"\nopenapi:" in b"\n" + content, "the description of the API is served")

    status, headers, _, session = browser.call("POST", "/session", {"code": address.rsplit("=", 1)[1]})
    check(status == 201 and session["via"] == "local", "the code lets a browser in")
    browser.cookie = headers["Set-Cookie"].split(";")[0]
    browser.csrf = session["csrf_token"]
    _, _, _, server = browser.call("GET", "/server")
    check(server["profile"] == "local", "the program runs in the local profile")
    check(server.get("pdf") is True, "it has Typst to make PDFs with")
    print(f"    version {server.get('version')}, signed in as {session.get('user')}")

    # A company with the chart of accounts of BAS.
    _, _, _, charts = browser.call("GET", "/chart-templates")
    check(any(chart["id"] == "bas-2026-ab-k2" for chart in charts["items"]), "the charts of accounts are there")
    status, _, content, company = browser.call(
        "POST", "/companies",
        {"name": "Provbolaget AB", "organisation_number": "556000-0100", "chart": "bas-2026-ab-k2",
         "language": language()},
        headers={"Idempotency-Key": "package-test-company"})
    check(status == 201, f"a company is made ({content[:300]!r})")
    base = f"/companies/{company['id']}"
    status, _, content, accounts = browser.patiently("GET", base + "/accounts")
    check(status == 200 and len(accounts["items"]) > 1000, f"its books are read in, with the chart ({status})")
    numbered = {account["number"]: account["id"] for account in accounts["items"] if account.get("number")}

    status, _, content, _ = browser.call(
        "POST", base + "/fiscal-years", {"start": "2026-01-01", "end": "2026-12-31"},
        headers={"Idempotency-Key": "package-test-year"})
    check(status == 201, f"a fiscal year is set up ({content[:300]!r})")
    status, _, content, voucher = browser.call(
        "POST", base + "/vouchers",
        {"date": "2026-03-02", "text": "Insättning av aktiekapital",
         "lines": [{"account": numbered["1930"], "amount": "25000.00"},
                   {"account": numbered["2081"], "amount": "-25000.00"}]},
        headers={"Idempotency-Key": "package-test-voucher"})
    check(status == 201, f"a voucher is entered ({content[:300]!r})")

    status, headers, content, _ = browser.call(
        "GET", base + "/reports/trial-balance?from=2026-01-01&to=2026-12-31&posted=false&format=pdf")
    check(status == 200 and headers.get("Content-Type") == "application/pdf" and content.startswith(b"%PDF-")
          and len(content) > 5000, f"the trial balance comes out as a PDF ({status}, {len(content)} bytes)")

    status, _, content, backup = browser.call("POST", "/local/backups", {"company": company["id"]})
    check(status == 201 and os.path.isfile(os.path.join(
        os.path.expanduser("~/.local/share/gnucash-se/backups"), backup["file"])),
        f"the company is backed up to a file ({content[:300]!r})")

    ended = subprocess.run([DESKTOP, "--quit"], capture_output=True, text=True, timeout=120)
    check(ended.returncode == 0 and "has ended" in ended.stdout, "the program is ended")
    try:
        browser.call("GET", "/server")
        check(False, "nothing listens when it has ended")
    except OSError:
        print("ok: nothing listens when it has ended")
    print("The package works.")


if __name__ == "__main__":
    main()
