#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""Users at work on one company, through the API: how long they wait.

    gcse-load.py --url http://127.0.0.1:8743 --company ID --keys FILE
                 [--users 20] [--seconds 120] [--think 2.0] [--heavy]
                 [--uploads 0] [--upload-mb 25] [--invoices] [--listen]
                 [--json FILE]

Every simulated user is a process of its own, with a key of its own (one
on each line of FILE), so that what is measured is the server and not this
program. A user reads most of the time, writes now and then and asks for a
report once in a while, with a pause between as a person has; --think 0 is
no pause at all. With --heavy somebody else has the whole of the books
verified and a month posted meanwhile. With --uploads that many more send
supporting documents of --upload-mb megabytes meanwhile, one after another
with the same pause between: each is sent, fetched again, and deleted.
With --invoices half of what the users do is with invoices: the company has to
have customers, and an account 1930 to be paid to.
With --listen every user has the stream of events open as well, as a window
of the web client has, and reads the list of vouchers again when somebody
else has changed a voucher: one reading at a time, and one more if something
changed meanwhile.

What is reported for each kind of request, and for all of them: how many,
how many were refused, and the 50th, 95th and 99th percentile of

  wait    from the request was sent until the answer had come, here;
  queue   how long it waited for the engine (Server-Timing: queue);
  engine  how long the engine took (Server-Timing: engine);
  gateway all of the time in the gateway, the book host included.

First a calibration: requests that never reach an engine (GET /health),
which is what this machine and this program cost by themselves.

Only Python's standard library. Design: docs/design/11-gateway.md,
section 12, and docs/design/05-server-architecture.md, section 7.
"""

import argparse
import http.client
import json
import multiprocessing
import random
import re
import sys
import threading
import time
import urllib.parse
import uuid

# What a user does, and how often (of 100): 70 reads, 20 writes, 8 reports
# and 2 looks at what posting a month would post.
MIX = (
    ("read: voucher list", 30),
    ("read: one voucher", 30),
    ("read: accounts", 10),
    ("write: new voucher", 20),
    ("report: trial balance", 4),
    ("report: ledger of an account", 4),
    ("plan: what posting would post", 2),
)

# With --invoices: half of the reads and of the writes, and the list of what
# the customers owe.
INVOICE_MIX = (
    ("read: voucher list", 15),
    ("read: one voucher", 15),
    ("read: accounts", 5),
    ("read: invoice list", 15),
    ("read: one invoice", 15),
    ("read: customers", 5),
    ("write: new voucher", 10),
    ("write: an invoice, issued", 6),
    ("write: a payment", 4),
    ("report: trial balance", 3),
    ("report: ledger of an account", 3),
    ("report: what customers owe", 2),
    ("plan: what posting would post", 2),
)
TIMING = re.compile(r"(\w+);dur=([\d.]+)")


class Caller:
    """One user's connection to the server; opened anew when it is lost."""

    def __init__(self, url, key):
        parts = urllib.parse.urlsplit(url)
        self.host, self.port = parts.hostname, parts.port
        self.key = key
        self.connection = None

    def call(self, method, path, body=None, headers=None):
        """(status, JSON or None, seconds, {name: milliseconds})."""
        sent = {"Authorization": "Bearer " + self.key} if self.key else {}
        data = None
        if isinstance(body, bytes):
            data = body
            sent["Content-Type"] = "application/octet-stream"
        elif body is not None:
            data = json.dumps(body).encode()
            sent["Content-Type"] = "application/json"
        sent.update(headers or {})
        for attempt in (1, 2):
            if self.connection is None:
                self.connection = http.client.HTTPConnection(self.host, self.port, timeout=300)
            began = time.perf_counter()
            try:
                self.connection.request(method, "/api/v1" + path, body=data, headers=sent)
                response = self.connection.getresponse()
                raw = response.read()
                spent = time.perf_counter() - began
            except (OSError, http.client.HTTPException):
                self.connection.close()
                self.connection = None
                if attempt == 2:
                    return 0, None, time.perf_counter() - began, {}
                continue
            timing = {name: float(value) for name, value in TIMING.findall(response.getheader("Server-Timing", ""))}
            if response.getheader("Connection", "").lower() == "close":
                self.connection.close()
                self.connection = None
            parsed = None
            if raw and "json" in response.getheader("Content-Type", ""):
                parsed = json.loads(raw)
            return response.status, parsed, spent, timing


class Listener(threading.Thread):
    """A window's stream of events, and what the window does about them: the
    list of vouchers is read again when somebody else changed a voucher."""

    def __init__(self, arguments, key, number, measured):
        super().__init__(daemon=True)
        self.url = urllib.parse.urlsplit(arguments.url)
        self.path = f"/companies/{arguments.company}"
        self.key = key
        self.window = f"load{number:02}-{uuid.uuid4().hex[:8]}"
        self.caller = Caller(arguments.url, key)
        self.measured = measured
        self.events = 0          # changes that came, whoever made them
        self.problem = ""
        self.changed = threading.Event()
        self.over = False
        self.reader = threading.Thread(target=self.read_again, daemon=True)

    def run(self):
        self.reader.start()
        try:
            connection = http.client.HTTPConnection(self.url.hostname, self.url.port, timeout=600)
            connection.request("GET", f"/api/v1{self.path}/events?client={self.window}",
                               headers={"Authorization": "Bearer " + self.key, "Accept": "text/event-stream"})
            response = connection.getresponse()
            if response.status != 200:
                self.problem = f"the stream of events was answered {response.status}"
                return
            event, data = "", ""
            while not self.over:
                line = response.readline()
                if not line:
                    if not self.over:
                        self.problem = "the stream of events ended"
                    return
                line = line.decode().rstrip("\n")
                if line.startswith("event:"):
                    event = line[6:].strip()
                elif line.startswith("data:"):
                    data = line[5:].strip()
                elif line == "":
                    if event == "change":
                        self.events += 1
                        said = json.loads(data)
                        # Not what this window did itself: it knows that already.
                        if said.get("client") != self.window and any(
                                name == "vouchers" or name.startswith("vouchers/")
                                for name in said.get("resources", [])):
                            self.changed.set()
                    event, data = "", ""
        except (OSError, http.client.HTTPException) as error:
            if not self.over:
                self.problem = f"the stream of events: {error}"

    def read_again(self):
        while not self.over:
            if not self.changed.wait(0.5):
                continue
            self.changed.clear()
            status, _, spent, timing = self.caller.call("GET", self.path + "/vouchers?limit=50&order=desc")
            self.measured.append(("live: voucher list read again", status, spent, timing.get("queue"),
                                  timing.get("engine"), timing.get("gateway")))


def user(number, arguments, results):
    """One user at work until the time is up; the measurements go to @a results."""
    caller = Caller(arguments.url, arguments.keys[number % len(arguments.keys)])
    chance = random.Random(arguments.seed + number)
    company = f"/companies/{arguments.company}"
    measured = []
    listener = None
    if arguments.listen:
        listener = Listener(arguments, arguments.keys[number % len(arguments.keys)], number, measured)
        listener.start()

    def call(kind, method, path, body=None, headers=None):
        if listener:
            # As the web client says which window a request comes from.
            headers = {**(headers or {}), "X-GCSE-Client": listener.window}
        status, parsed, spent, timing = caller.call(method, company + path, body, headers)
        if kind:
            measured.append((kind, status, spent, timing.get("queue"), timing.get("engine"), timing.get("gateway")))
        return status, parsed

    # What a user has in front of them: the accounts, and where the books
    # are open for new vouchers.
    _, accounts = call(None, "GET", "/accounts")
    _, lock = call(None, "GET", "/lock")
    if not accounts or not lock:
        results.put((number, measured, "the company could not be read"))
        return
    postable = [account["id"] for account in accounts["items"] if not account.get("placeholder")]
    # The account that stands for the bank account in a book that gcse-bench
    # made with --bank-share: the first one from 1930 on.
    bank = next((account["id"] for account in accounts["items"]
                 if not account.get("placeholder") and account.get("number", "").isdigit()
                 and int(account["number"]) >= 1930), postable[0])

    def on_bank():
        return chance.uniform(0, 100) < arguments.bank_share
    year, month, _ = (int(part) for part in lock["lock_date"].split("-"))
    # The first month that is open; the one after it if somebody is about
    # to post that month while the others work.
    for _ in range(2 if arguments.heavy else 1):
        month, year = (1, year + 1) if month == 12 else (month + 1, year)
    seen = []

    # What the invoicing needs.
    customers, invoices = [], []
    if arguments.invoices:
        _, page = call(None, "GET", "/customers?limit=100")
        customers = [customer["id"] for customer in (page or {}).get("items", [])]
        paid_to = next((account["id"] for account in accounts["items"] if account.get("number") == "1930"), None)
        if not customers or not paid_to:
            results.put((number, measured, "the company has no customers, or no account 1930"))
            return
    mix = INVOICE_MIX if arguments.invoices else MIX
    kinds, weights = [kind for kind, _ in mix], [weight for _, weight in mix]

    deadline = time.monotonic() + arguments.seconds
    # The users do not all begin at once.
    if arguments.think:
        time.sleep(chance.uniform(0, arguments.think))
    while time.monotonic() < deadline:
        kind = chance.choices(kinds, weights=weights)[0]
        if kind == "read: voucher list":
            status, page = call(kind, "GET", "/vouchers?limit=50&order=desc")
            if status == 200:
                seen = [voucher["id"] for voucher in page["items"]] or seen
        elif kind == "read: one voucher":
            if not seen:
                continue
            call(kind, "GET", f"/vouchers/{chance.choice(seen)}")
        elif kind == "read: accounts":
            call(kind, "GET", "/accounts")
        elif kind == "write: new voucher":
            debit, credit = chance.sample(postable, 2)
            if on_bank() and debit != bank:
                credit = bank
            amount = f"{chance.randint(100, 5000000) / 100:.2f}"
            call(kind, "POST", "/vouchers",
                 {"date": f"{year}-{month:02}-{chance.randint(1, 28):02}", "text": f"Mätning {number}",
                  "lines": [{"account": debit, "amount": amount}, {"account": credit, "amount": "-" + amount}]},
                 {"Idempotency-Key": uuid.uuid4().hex})
        elif kind == "report: trial balance":
            call(kind, "GET", f"/reports/trial-balance?from={year}-01-01&to={year}-12-31")
        elif kind == "report: ledger of an account":
            account = bank if on_bank() else chance.choice(postable)
            call(kind, "GET", f"/reports/ledger?account={account}&from={year}-01-01&to={year}-12-31")
        elif kind == "read: invoice list":
            status, page = call(kind, "GET", "/invoices?limit=50" + chance.choice(["", "&open=true", "&overdue=true"]))
            if status == 200:
                invoices = page["items"] or invoices
        elif kind == "read: one invoice":
            if not invoices:
                continue
            call(kind, "GET", f"/invoices/{chance.choice(invoices)['id']}")
        elif kind == "read: customers":
            call(kind, "GET", "/customers?limit=50")
        elif kind == "write: an invoice, issued":
            status, draft = call("write: a draft of an invoice", "POST", "/invoices",
                                 {"customer": chance.choice(customers), "date": f"{year}-{month:02}-28",
                                  "lines": [{"text": f"Mätning {number}", "quantity": str(chance.randint(1, 20)),
                                             "price": "850", "vat": "25"}]},
                                 {"Idempotency-Key": uuid.uuid4().hex})
            if status == 201:
                call(kind, "POST", f"/invoices/{draft['id']}/issue", None,
                     {"Idempotency-Key": uuid.uuid4().hex, "If-Match": draft["etag"]})
        elif kind == "write: a payment":
            # Two may pick the same one, as people do; the later is refused.
            unpaid = [invoice["id"] for invoice in invoices if invoice.get("open", "0.00") != "0.00"]
            if not unpaid:
                continue
            call(kind, "POST", "/payments",
                 {"date": f"{year}-{month:02}-28", "account": paid_to, "parts": [{"invoice": chance.choice(unpaid)}]},
                 {"Idempotency-Key": uuid.uuid4().hex})
        elif kind == "report: what customers owe":
            call(kind, "GET", f"/reports/receivables?date={year}-{month:02}-28")
        else:
            call(kind, "GET", f"/lock/plan?date={year}-{month:02}-28")
        if arguments.think:
            time.sleep(chance.expovariate(1 / arguments.think))
    problem = ""
    if listener:
        listener.over = True
        listener.reader.join(timeout=30)
        problem = listener.problem
        measured.append(("live: events that came", 200, None, None, None, float(listener.events)))
    results.put((number, list(measured), problem))


def heavy(arguments, results):
    """Somebody has the books verified and a month posted while the others
    work."""
    caller = Caller(arguments.url, arguments.keys[-1])
    company = f"/companies/{arguments.company}"
    measured = []
    time.sleep(min(10, arguments.seconds / 4))
    for kind, method, path in (("heavy: verify the books", "POST", "/verify"),
                               ("heavy: post a month", None, None),
                               ("heavy: verify the books", "POST", "/verify")):
        body = None
        if method is None:
            _, lock, _, _ = caller.call("GET", company + "/lock")
            year, month, _ = (int(part) for part in lock["lock_date"].split("-"))
            month, year = (1, year + 1) if month == 12 else (month + 1, year)
            date = f"{year}-{month:02}-28"
            _, plan, _, _ = caller.call("GET", company + f"/lock/plan?date={date}")
            method, path, body = "POST", "/lock", {"date": date, "plan_etag": plan["etag"]}
        status, _, spent, timing = caller.call(method, company + path, body)
        measured.append((kind, status, spent, timing.get("queue"), timing.get("engine"), timing.get("gateway")))
    results.put((-1, measured, ""))


def uploader(number, arguments, results):
    """Somebody sends large supporting documents while the others work."""
    caller = Caller(arguments.url, arguments.keys[number % len(arguments.keys)])
    chance = random.Random(arguments.seed - 1 - number)
    documents = f"/companies/{arguments.company}/documents"
    measured = []

    def call(kind, method, path, body=None, headers=None):
        status, parsed, spent, timing = caller.call(method, path, body, headers)
        measured.append((kind, status, spent, timing.get("queue"), timing.get("engine"), timing.get("gateway")))
        return status, parsed

    # Every file is another one, so that each is written to the disk.
    file = bytearray(chance.randbytes(int(arguments.upload_mb * 1024 * 1024)))
    deadline = time.monotonic() + arguments.seconds
    count = 0
    problem = ""
    while time.monotonic() < deadline:
        count += 1
        file[:16] = uuid.uuid4().bytes
        status, made = call("document: send", "POST", f"{documents}?name=load-{number}-{count}.bin", bytes(file),
                            {"Idempotency-Key": uuid.uuid4().hex})
        if status == 201:
            call("document: fetch", "GET", f"{documents}/{made['id']}/content")
            call("document: delete", "DELETE", f"{documents}/{made['id']}", headers={"If-Match": made["etag"]})
        else:
            problem = f"a document was answered with {status}"
        if arguments.think:
            time.sleep(chance.expovariate(1 / arguments.think))
    results.put((-2, measured, problem))


def percentile(values, percent):
    if not values:
        return None
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, int(round(percent / 100 * (len(ordered) - 1))))]


def summary(rows):
    """What is said of a set of measurements: counts and percentiles, in ms."""
    said = {"requests": len(rows), "refused": sum(1 for row in rows if not 200 <= row[1] < 300)}
    for name, column, scale in (("wait", 2, 1000), ("queue", 3, 1), ("engine", 4, 1), ("gateway", 5, 1)):
        values = [row[column] * scale for row in rows if row[column] is not None]
        said[name] = {f"p{percent}": (round(percentile(values, percent), 2) if values else None)
                      for percent in (50, 95, 99)}
        said[name]["max"] = round(max(values), 2) if values else None
    return said


def calibrate(arguments):
    caller = Caller(arguments.url, "")
    rows = []
    for _ in range(300):
        status, _, spent, _ = caller.call("GET", "/health")
        rows.append(("calibration", status, spent, None, None, None))
    return summary(rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--url", required=True)
    parser.add_argument("--company", required=True)
    parser.add_argument("--keys", required=True, help="a file with a key to the API on each line")
    parser.add_argument("--users", type=int, default=20)
    parser.add_argument("--seconds", type=float, default=120)
    parser.add_argument("--think", type=float, default=2.0, help="the mean pause between requests, in seconds")
    parser.add_argument("--heavy", action="store_true")
    parser.add_argument("--uploads", type=int, default=0, help="how many send supporting documents meanwhile")
    parser.add_argument("--upload-mb", type=float, default=25, help="how large each of them is")
    parser.add_argument("--invoices", action="store_true", help="half of what the users do is with invoices")
    parser.add_argument("--bank-share", type=float, default=0,
                        help="per cent of the new vouchers, and of the ledgers asked for, that are on the bank account")
    parser.add_argument("--listen", action="store_true",
                        help="every user has the stream of events open and reads again what changed")
    parser.add_argument("--seed", type=int, default=20261209)
    parser.add_argument("--json", help="write the result here as JSON too")
    arguments = parser.parse_args()
    with open(arguments.keys, encoding="utf-8") as file:
        arguments.keys = [line.strip() for line in file if line.strip()]
    if not arguments.keys:
        parser.error("the file has no keys")

    result = {"users": arguments.users, "seconds": arguments.seconds, "think": arguments.think,
              "heavy": arguments.heavy, "uploads": arguments.uploads,
              "invoices": arguments.invoices, "listen": arguments.listen, "calibration": calibrate(arguments)}
    results = multiprocessing.Queue()
    workers = [multiprocessing.Process(target=user, args=(number, arguments, results))
               for number in range(arguments.users)]
    if arguments.heavy:
        workers.append(multiprocessing.Process(target=heavy, args=(arguments, results)))
    workers += [multiprocessing.Process(target=uploader, args=(number, arguments, results))
                for number in range(arguments.uploads)]
    began = time.monotonic()
    for worker in workers:
        worker.start()
    rows, problems = [], []
    for _ in workers:
        _, measured, problem = results.get()
        rows += measured
        if problem:
            problems.append(problem)
    for worker in workers:
        worker.join()
    lasted = time.monotonic() - began
    # How many changes each window was told of: not a request.
    told = [row[5] for row in rows if row[0] == "live: events that came"]
    rows = [row for row in rows if row[0] != "live: events that came"]

    result["lasted"] = round(lasted, 1)
    result["per_second"] = round(len(rows) / lasted, 1)
    result["problems"] = problems
    if arguments.listen:
        result["events"] = {"windows": len(told), "fewest": min(told, default=0), "most": max(told, default=0)}
    result["all"] = summary([row for row in rows if not row[0].startswith(("heavy", "document"))])
    result["kinds"] = {kind: summary([row for row in rows if row[0] == kind])
                       for kind in sorted({row[0] for row in rows})}
    if arguments.json:
        with open(arguments.json, "w", encoding="utf-8") as file:
            json.dump(result, file, indent=1, ensure_ascii=False)

    def line(name, said):
        def three(what):
            return "/".join("-" if said[what][key] is None else f"{said[what][key]:.1f}"
                            for key in ("p50", "p95", "p99"))
        print(f"{name:34} {said['requests']:6} {said['refused']:4}   {three('wait'):>22} {three('queue'):>20} "
              f"{three('engine'):>20}")

    print(f"{arguments.users} users, {arguments.think} s mean pause, {lasted:.0f} s, "
          f"{result['per_second']} requests a second" + (", with verification and posting meanwhile"
                                                         if arguments.heavy else "")
          + (f", with {arguments.uploads} who send files of {arguments.upload_mb:g} MB" if arguments.uploads else ""))
    print(f"{'':34} {'number':>6} {'ref.':>4}   {'wait p50/95/99 ms':>22} {'queue p50/95/99 ms':>20} "
          f"{'engine p50/95/99 ms':>20}")
    line("calibration (no engine)", result["calibration"])
    for kind, said in result["kinds"].items():
        line(kind, said)
    line("all the users", result["all"])
    if arguments.listen:
        print(f"{result['events']['windows']} windows listened; each was told of between "
              f"{result['events']['fewest']:.0f} and {result['events']['most']:.0f} changes")
    for problem in problems:
        print("problem:", problem, file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
