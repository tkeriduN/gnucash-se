#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""A program that stands in for gcse-server where the gateway is tested:
it ends with whatever code the test asks for, at the moment the test asks
for it, which the real book host cannot be made to do on demand.

A request for ".../events" is answered with a stream that stays open until
the caller closes it or the program is told to stop; nothing else is
answered meanwhile.

It is run as the gateway runs a book host:

    fake-book-host.py serve --listen unix:PATH --trust-headers ...
    fake-book-host.py create --name NAME ...
    fake-book-host.py info ...
    fake-book-host.py catalog --json

Where its "books" are is said in GCSE_STORAGE_URI, as for the real one: a
file in a directory. Beside that file the test puts "plan.json", a list
with one entry for each time the program is started with "serve" (the
last entry is used again when the list is out):

    {"exit": 4}                        end at once with this code
    {"ready": true}                    listen, say "ready", answer requests,
                                       end with 0 when told to stop
    {"ready": true, "then_exit": 3}    the same, but end with this code
                                       after "after" seconds (default 0.3)
    {"ready": true, "company": "..."}  say that it is another company
    {"ready": true, "deaf": true}      do not stop when told to
    {"ready": true, "delay": 0.5}      take this long to get ready
    {"ready": true, "slow": 2}         take this long to answer a request
                                       whose address has "slow" in it
    {"ready": true, "linger": 1}       take this long to end when told to
    {"hang": true}                     never get ready

Every start is written to "starts.jsonl" in the same directory: the
arguments, the environment, whether descriptor 3 was open, and what the
gateway's control database said at that moment of how the company was last
stopped (1: in good order).
"""

import json
import os
import signal
import socket
import sqlite3
import sys
import time
import uuid


def storage_directory():
    uri = os.environ.get("GCSE_STORAGE_URI", "")
    if not uri.startswith("sqlite3://"):
        sys.exit(5)
    return os.path.dirname(uri[len("sqlite3://"):])


def option(name, default=""):
    arguments = sys.argv[2:]
    return arguments[arguments.index(name) + 1] if name in arguments else default


def read(path, default):
    try:
        with open(path) as file:
            return json.load(file)
    except (OSError, ValueError):
        return default


def fail(code, error, detail):
    print(json.dumps({"event": "error", "code": error, "detail": detail}), file=sys.stderr, flush=True)
    sys.exit(code)


def remembered(directory):
    """What a gateway that is started after this moment would go by."""
    path = os.path.join(directory, "..", "..", "control.sqlite")
    try:
        control = sqlite3.connect(f"file:{path}?mode=ro", uri=True, timeout=5)
        try:
            row = control.execute("SELECT clean_stop FROM companies WHERE slug = ?",
                                  (os.path.basename(directory),)).fetchone()
        finally:
            control.close()
    except sqlite3.Error:
        return None
    return row[0] if row else None


def record(directory):
    try:
        os.fstat(3)
        has_lock = True
    except OSError:
        has_lock = False
    with open(os.path.join(directory, "starts.jsonl"), "a") as file:
        file.write(json.dumps({
            "pid": os.getpid(),
            "arguments": sys.argv[1:],
            "environment": dict(os.environ),
            "descriptor_3": has_lock,
            "clean_stop": remembered(directory),
            "descriptors": sorted(int(name) for name in os.listdir("/proc/self/fd")),
        }) + "\n")


def create():
    directory = storage_directory()
    name = option("--name")
    if name.startswith("FAIL"):
        fail(5, "storage.failed", "The books could not be made.")
    company = {"id": uuid.uuid4().hex, "name": name, "organisation_number": option("--organisation-number"),
               "language": option("--language", "sv"), "chart": option("--chart")}
    if os.path.exists(os.path.join(directory, "company.json")):
        fail(5, "storage.exists", "There are books there already.")
    with open(os.path.join(directory, "company.json"), "w") as file:
        json.dump(company, file)
    # The books themselves: a file where the real ones would be.
    with open(os.environ["GCSE_STORAGE_URI"][len("sqlite3://"):], "w") as file:
        file.write("books\n")
    record(directory)
    print(json.dumps(company), flush=True)


def info():
    directory = storage_directory()
    company = read(os.path.join(directory, "company.json"), None)
    if company is None:
        fail(5, "storage.missing", "There are no books there.")
    record(directory)
    print(json.dumps(company), flush=True)


def serve():
    directory = storage_directory()
    company = read(os.path.join(directory, "company.json"), {"id": "0" * 32})
    plan = read(os.path.join(directory, "plan.json"), [{"ready": True}])
    # The times it was started with "serve" before this one.
    started = 0
    try:
        with open(os.path.join(directory, "starts.jsonl")) as file:
            started = sum(1 for line in file if json.loads(line)["arguments"][0] == "serve")
    except OSError:
        pass
    record(directory)
    step = plan[min(started, len(plan) - 1)]

    if "exit" in step:
        if step["exit"] == 4:
            fail(4, "storage.locked", "Another process has the company.")
        sys.exit(step["exit"])
    if step.get("hang"):
        while True:
            time.sleep(3600)

    time.sleep(step.get("delay", 0))
    path = option("--listen")[len("unix:"):]
    if os.path.exists(path):
        os.remove(path)
    listener = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    old = os.umask(0o177)
    listener.bind(path)
    os.umask(old)
    listener.listen(16)

    stopping = []
    if step.get("deaf"):
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
    else:
        signal.signal(signal.SIGTERM, lambda *_: stopping.append(True))
    print(json.dumps({"event": "ready", "url": "unix:" + path, "company": step.get("company", company["id"]),
                      "epoch": "fake"}), flush=True)
    print(json.dumps({"event": "listening", "url": "unix:" + path}), file=sys.stderr, flush=True)

    leave_at = time.monotonic() + step.get("after", 0.3) if "then_exit" in step else None
    listener.settimeout(0.05)
    while not stopping:
        if leave_at and time.monotonic() >= leave_at:
            os._exit(step["then_exit"])
        try:
            connection, _ = listener.accept()
        except (socket.timeout, InterruptedError):
            continue
        with connection:
            connection.settimeout(2)
            try:
                head = b""
                while b"\r\n\r\n" not in head:
                    more = connection.recv(65536)
                    if not more:
                        break
                    head += more
                lines = head.decode("latin-1").split("\r\n")
                headers = dict(line.split(": ", 1) for line in lines[1:] if ": " in line)
                address = lines[0].split(" ")[1] if lines[0].count(" ") == 2 else ""
                if address.split("?")[0].endswith("/events"):
                    connection.sendall(b"HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                                       b"Cache-Control: no-store\r\nConnection: close\r\n\r\nid: fake-1\ndata: {}\n\n")
                    connection.settimeout(0.05)
                    while not stopping:
                        try:
                            if not connection.recv(4096):
                                break
                        except socket.timeout:
                            continue
                    continue
                if "slow" in address:
                    until = time.monotonic() + step.get("slow", 0)
                    while time.monotonic() < until:
                        if leave_at and time.monotonic() >= leave_at:
                            os._exit(step["then_exit"])
                        time.sleep(0.02)
                body = json.dumps({"company": company["id"], "request": lines[0], "headers": headers}).encode()
                connection.sendall(
                    b"HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\n"
                    + f"Content-Length: {len(body)}\r\n\r\n".encode() + body)
            except OSError:
                pass
    time.sleep(step.get("linger", 0))
    os.remove(path)
    sys.exit(0)


def catalog():
    print(json.dumps({
        "charts": [{"id": "bas-2026-ab-k2", "title": {"sv": "BAS 2026 för aktiebolag (K2)",
                                                       "en": "BAS 2026 for limited companies (K2)"},
                    "description": {"sv": "", "en": ""}, "report_layout": "bas-2026"}],
        "layouts": [{"id": "bas-2026", "title": {"sv": "BAS", "en": "BAS"}},
                    {"id": "by-type", "title": {"sv": "Efter kontotyp", "en": "By account type"}}],
        # It has the Typst that it is told of, and none of its own.
        "pdf": {"available": True, "typst": "0.15.1"} if "--typst" in sys.argv
        else {"available": False, "detail": "typst is not there."},
    }), flush=True)


if __name__ == "__main__":
    command = sys.argv[1] if len(sys.argv) > 1 else ""
    {"serve": serve, "create": create, "info": info, "catalog": catalog}.get(command, lambda: sys.exit(2))()
