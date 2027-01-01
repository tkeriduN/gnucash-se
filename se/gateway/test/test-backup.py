#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2027 Isak Adamssvärd
"""The backup of a whole server, and the role that each company's database
has on a PostgreSQL server.

    test-backup.py PATH/TO/gcse-gateway PATH/TO/gcse-server

"gcse-gateway backup" writes the control database and every company into a
directory while the server runs, and "gcse-gateway restore" reads such a
directory into a server that has nothing: all of it or nothing. What needs a
database server is run where GCSE_PG_URL says that util/se/pg-env runs one;
there every role but the server's own has to give its password, so a book
host that gets its books has the password of its company's role. Design:
docs/design/24-organisations-and-operation.md, section 5. Only Python's
standard library.
"""

import hashlib
import json
import os
import re
import shutil
import sqlite3
import subprocess
import sys
import tarfile
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "server", "test"))
from gateway import Browser, Gateway, audit_rows, control_rows, token_of  # noqa: E402
from bookhost import LANGUAGE, psql  # noqa: E402

BINARY = ""
BOOK_HOST = ""

PASSWORD = "anna-tar-en-kopia-av-allt"
# util/se/pg-env: the role gnc may make databases and roles; its password is
# no secret there, but it is one as far as the gateway knows.
SERVER = {"host": "127.0.0.1", "user": "gnc", "password": "gnc"}
HAS_SERVER = bool(os.environ.get("GCSE_PG_URL"))
KEY = "0123456789abcdef" * 4 + "\n"


def members_of(path):
    """What Python's tarfile finds in the backup of a company: (name, bytes)."""
    with tarfile.open(path, "r:") as archive:
        return [(member.name, archive.extractfile(member).read() if member.isfile() else b"")
                for member in archive]


def ask(statement, database="postgres", user="postgres", password=None):
    """What the database server of the tests answers, as rows of strings."""
    environment = dict(os.environ)
    if password is not None:
        environment["PGPASSWORD"] = password
    done = subprocess.run(
        ["psql", "-q", "-w", "-h", "127.0.0.1", "-U", user, "-d", database, "-v", "ON_ERROR_STOP=1", "-At",
         "-F", "|", "-c", statement],
        capture_output=True, text=True, timeout=60, env=environment)
    if done.returncode != 0:
        raise RuntimeError(done.stderr)
    return [tuple(line.split("|")) for line in done.stdout.splitlines()]


def database_of(company):
    """The database of a company that was made here, and the role of the same
    name: by the random end of its directory's name."""
    return "gcse_" + company["directory"][-12:]


class Servers(unittest.TestCase):
    """Gateways in temporary directories, and what they leave on the
    database server taken away afterwards."""

    def a_gateway(self, postgres=None):
        gateway = Gateway(BINARY)
        self.addCleanup(gateway.close)
        gateway.settings["server-binary"] = BOOK_HOST
        gateway.book_hosts = {"first-backoff-ms": 100}
        if postgres:
            gateway.postgres = dict(postgres)
        gateway.write_config()
        return gateway

    def forget(self, name):
        """A database of the tests and the role of its name, now and when
        the test is over."""
        def drop():
            psql(f"DROP DATABASE IF EXISTS {name} WITH (FORCE)")
            psql(f"DROP ROLE IF EXISTS {name}")
        self.addCleanup(drop)
        return drop

    def with_anna(self, gateway):
        gateway.init()
        self.link = gateway.json("user", "add", "anna", "--display-name", "Anna Berg", "--admin")["link"]

    def a_company(self, gateway, name="Alfa AB"):
        company = gateway.json("company", "add", "--name", name, "--administrator", "anna", "--language", LANGUAGE)
        if company["storage"] == "postgres":
            self.forget(database_of(company))
        return company

    def start(self, gateway, *companies):
        port = int(gateway.start()["url"].rsplit(":", 1)[1])
        for company in companies:
            gateway.wait_state(company["id"], "ready", timeout=180)
        return port

    def with_key(self, port, key, method, path, body=None, idempotency=None):
        headers = {"Authorization": f"Bearer {key}"}
        if idempotency:
            headers["Idempotency-Key"] = idempotency
        return Browser(port).call(method, path, body, headers=headers, origin=False)

    def an_account(self, port, key, company, number):
        made = self.with_key(port, key, "POST", f"/companies/{company['id']}/accounts",
                             {"number": number, "name": f"Konto {number}", "type": "cash"}, f"konto-{number}")
        self.assertEqual(made.status, 201, made.body)

    def numbers(self, port, key, company):
        listed = self.with_key(port, key, "GET", f"/companies/{company['id']}/accounts?limit=1000")
        self.assertEqual(listed.status, 200, listed.body)
        return [one["number"] for one in listed.json["items"]]

    def sound(self, port, key, company):
        checked = self.with_key(port, key, "POST", f"/companies/{company['id']}/verify", idempotency="kontroll")
        self.assertEqual((checked.status, checked.json), (200, {"issues": []}), checked.body)

    def a_document(self, gateway, company, content):
        """A supporting document, put where the book host keeps them."""
        name = hashlib.sha256(content).hexdigest()
        shelf = os.path.join(gateway.company_directory(company), "documents", name[:2])
        os.makedirs(shelf, mode=0o700, exist_ok=True)
        with open(os.path.join(shelf, name), "wb") as file:
            file.write(content)
        return os.path.join("documents", name[:2], name)

    def has_nothing(self, gateway):
        """Nothing of a server that is set up: what a refused restore leaves."""
        data = gateway.data
        if not os.path.isdir(data):
            return
        self.assertEqual([name for name in os.listdir(data) if name.startswith("control.sqlite")], [])
        self.assertFalse(os.path.exists(os.path.join(data, "mail.key")))
        for inside in ("companies", "tmp"):
            path = os.path.join(data, inside)
            self.assertEqual(os.listdir(path) if os.path.isdir(path) else [], [], inside)

    def refused(self, gateway, directory, code, status=1):
        done, out, error = gateway.run("restore", directory)
        self.assertEqual((done, out), (status, ""), error)
        self.assertIn(code, error)
        return error


class Files(Servers):
    """A server whose companies keep their books in files."""

    def test_a_server_is_backed_up_while_it_runs_and_read_in_elsewhere(self):
        first = self.a_gateway()
        self.with_anna(first)
        alfa = self.a_company(first)
        beta = self.a_company(first, "Beta & Söner HB")
        document = self.a_document(first, alfa, b"Ett kvitto\n")
        key = first.json("key", "add", "anna")["token"]
        port = self.start(first, alfa, beta)
        chosen = Browser(port).call("POST", "/password-link", {"token": token_of(self.link), "password": PASSWORD})
        self.assertEqual(chosen.status, 204, chosen.body)
        self.an_account(port, key, alfa, "3001")
        self.an_account(port, key, beta, "3002")

        out = os.path.join(first.directory, "kopior")
        os.mkdir(out)
        made = first.json("backup", "--to", out)
        self.assertRegex(made["directory"], "^" + re.escape(out) + r"/gcse-backup-\d{8}T\d{6}Z$")
        self.assertEqual(os.listdir(out), [os.path.basename(made["directory"])], "nothing half-made is left")
        self.assertEqual(sorted((one["id"], one["name"]) for one in made["companies"]),
                         sorted((one["id"], one["name"]) for one in (alfa, beta)))
        self.assertFalse(made["key"])
        self.assertGreater(made["rows"], 5)
        # That it was done is in the log of the server that goes on running.
        entry = audit_rows(first, "gateway.backed-up")
        self.assertEqual(len(entry), 1)
        self.assertEqual(json.loads(entry[0][3]), {"companies": 2, "key": False})
        self.an_account(port, key, alfa, "3003")

        # What is there: the gateway's own database as a file, a backup of
        # each company, and a manifest that says what every file is.
        directory = made["directory"]
        self.assertEqual(sorted(os.listdir(directory)), ["companies", "control.sqlite", "manifest.json"])
        self.assertEqual(sorted(os.listdir(os.path.join(directory, "companies"))),
                         sorted(one["id"] + ".gcse-backup" for one in (alfa, beta)))
        for path, mode in ((directory, 0o700), (os.path.join(directory, "companies"), 0o700),
                           (os.path.join(directory, "control.sqlite"), 0o600),
                           (os.path.join(directory, "manifest.json"), 0o600),
                           (os.path.join(directory, "companies", alfa["id"] + ".gcse-backup"), 0o600)):
            self.assertEqual(os.stat(path).st_mode & 0o777, mode, path)
        with open(os.path.join(directory, "manifest.json")) as file:
            manifest = json.load(file)
        self.assertEqual((manifest["kind"], manifest["format"]), ("gnucash-se-server-backup", 1))
        self.assertEqual(made["made_at"], manifest["made_at"])
        self.assertEqual(sorted(one["name"] for one in manifest["files"]),
                         sorted(["control.sqlite"] + [f"companies/{one['id']}.gcse-backup" for one in (alfa, beta)]))
        size = 0
        for listed in manifest["files"]:
            with open(os.path.join(directory, listed["name"]), "rb") as file:
                content = file.read()
            self.assertEqual((len(content), hashlib.sha256(content).hexdigest()), (listed["size"], listed["sha256"]))
            size += len(content)
        self.assertEqual(made["size"], size)
        self.assertEqual(sorted((one["id"], one["storage"]) for one in manifest["companies"]),
                         sorted((one["id"], "sqlite") for one in (alfa, beta)))
        names = [name for name, _ in members_of(os.path.join(directory, "companies", alfa["id"] + ".gcse-backup"))]
        self.assertEqual(names, ["manifest.json", "book.sqlite", document])
        database = sqlite3.connect(os.path.join(directory, "control.sqlite"))
        try:
            self.assertEqual(database.execute("PRAGMA integrity_check").fetchall(), [("ok",)])
            self.assertEqual(database.execute("SELECT username FROM users").fetchall(), [("anna",)])
        finally:
            database.close()
        self.assertEqual(sorted(os.listdir(directory)), ["companies", "control.sqlite", "manifest.json"])

        # Not into the server that it came from, nor under one that runs.
        self.refused(first, directory, "gateway.running", 4)
        self.assertEqual(first.stop(), 0)
        self.refused(first, directory, "store.exists")

        # Another machine: settings, and nothing else.
        second = self.a_gateway()
        back = second.json("restore", directory)
        self.assertEqual(sorted((one["id"], one["name"]) for one in back["companies"]),
                         sorted((one["id"], one["name"]) for one in (alfa, beta)))
        self.assertEqual((back["made_at"], back["rows"], back["roles"], back["key"], back["key_missing"]),
                         (made["made_at"], made["rows"], 0, False, True))
        self.assertEqual(os.stat(os.path.join(second.data, "control.sqlite")).st_mode & 0o777, 0o600)
        self.assertEqual(os.listdir(os.path.join(second.data, "tmp")), [])
        self.assertEqual(audit_rows(second)[-1][0], "gateway.restored")
        self.assertEqual(json.loads(audit_rows(second)[-1][3]), {"companies": 2, "made_at": made["made_at"]})
        self.assertEqual(sorted(os.listdir(os.path.join(second.data, "companies"))),
                         sorted(one["directory"] for one in (alfa, beta)))
        with open(os.path.join(second.company_directory(alfa), document), "rb") as file:
            self.assertEqual(file.read(), b"Ett kvitto\n")
        # The backup is as it was: it can be read in once more, elsewhere.
        for listed in manifest["files"]:
            with open(os.path.join(directory, listed["name"]), "rb") as file:
                self.assertEqual(hashlib.sha256(file.read()).hexdigest(), listed["sha256"])
        # Twice is once too many.
        self.refused(second, directory, "store.exists")

        # It is the server that was: the same password, the same key, the
        # same companies with what was in their books when the copy was taken.
        port = self.start(second, alfa, beta)
        browser = Browser(port)
        self.assertEqual(browser.sign_in("anna", PASSWORD).status, 201)
        listed = browser.call("GET", "/companies").json["items"]
        self.assertEqual(sorted(one["name"] for one in listed), ["Alfa AB", "Beta & Söner HB"])
        in_alfa = self.numbers(port, key, alfa)
        self.assertIn("3001", in_alfa)
        self.assertNotIn("3003", in_alfa, "what was entered after the backup is not in it")
        self.assertIn("3002", self.numbers(port, key, beta))
        self.sound(port, key, alfa)
        self.sound(port, key, beta)
        self.assertEqual(second.stop(), 0)

    def test_what_is_not_the_backup_it_says_is_not_read_in(self):
        first = self.a_gateway()
        self.with_anna(first)
        alfa = self.a_company(first)
        out = os.path.join(first.directory, "kopior")
        os.mkdir(out)
        # What is asked wrong is said, and writes nothing.
        self.assertEqual(first.run("backup")[0], 2)
        self.assertEqual(first.run("backup", "--to")[0], 2)
        self.assertEqual(first.run("restore")[0], 2)
        code, _, error = first.run("backup", "--to", os.path.join(out, "saknas"))
        self.assertEqual(code, 1)
        self.assertIn("backup.directory", error)
        self.assertEqual(os.listdir(out), [])
        # A server that is not set up has nothing to back up.
        nothing = self.a_gateway()
        code, _, error = nothing.run("backup", "--to", out)
        self.assertEqual(code, 1)
        self.assertIn("store.missing", error)
        self.assertEqual(os.listdir(out), [])

        directory = first.json("backup", "--to", out)["directory"]
        company = os.path.join("companies", alfa["id"] + ".gcse-backup")
        with open(os.path.join(directory, "manifest.json")) as file:
            manifest = json.load(file)
        second = self.a_gateway()
        count = [0]

        def variant(change):
            count[0] += 1
            copy = os.path.join(out, f"variant-{count[0]}")
            shutil.copytree(directory, copy)
            change(copy)
            return copy

        def written(**changed):
            def change(copy):
                with open(os.path.join(copy, "manifest.json"), "w") as file:
                    json.dump({**manifest, **changed}, file)
            return change

        def flipped(name):
            def change(copy):
                with open(os.path.join(copy, name), "r+b") as file:
                    file.seek(100)
                    byte = file.read(1)
                    file.seek(100)
                    file.write(bytes([byte[0] ^ 0xFF]))
            return change

        def without(name):
            return lambda copy: os.remove(os.path.join(copy, name))

        def rewritten(statement):
            """The control database of the backup says something else, and
            the list of files says that this is how it was."""
            def change(copy):
                path = os.path.join(copy, "control.sqlite")
                database = sqlite3.connect(path)
                database.execute(statement)
                database.commit()
                database.close()
                with open(path, "rb") as file:
                    content = file.read()
                written(files=[{**one, "size": len(content), "sha256": hashlib.sha256(content).hexdigest()}
                               if one["name"] == "control.sqlite" else one for one in files])(copy)
            return change

        def not_json(copy):
            with open(os.path.join(copy, "manifest.json"), "w") as file:
                file.write("inte JSON")

        files = manifest["files"]
        elsewhere = [{**one, "name": "../" + one["name"]} if one["name"] == "control.sqlite" else one
                     for one in files]
        for change, code in (
                (without("manifest.json"), "backup.missing"),
                (written(kind="gnucash-se-company-backup"), "backup.invalid"),
                (written(format=2), "backup.newer"),
                (written(files=[]), "backup.invalid"),
                (written(files=[one for one in files if one["name"] != "control.sqlite"]), "backup.invalid"),
                (written(files=files + [files[0]]), "backup.invalid"),
                (written(files=elsewhere), "backup.invalid"),
                (written(files=files + [{"name": "/etc/passwd", "size": 1, "sha256": "0" * 64}]), "backup.invalid"),
                (not_json, "backup.invalid"),
                (flipped("control.sqlite"), "backup.invalid"),
                (flipped(company), "backup.invalid"),
                (without(company), "backup.invalid"),
                (without("control.sqlite"), "backup.invalid"),
                # A company that says it is kept somewhere else than below
                # the directory of the server: nothing is put there.
                (rewritten("UPDATE companies SET slug = '../../../utanfor'"), "backup.invalid"),
                (rewritten("UPDATE companies SET slug = '.dold'"), "backup.invalid"),
                (rewritten("UPDATE companies SET storage_name = '../book.sqlite'"), "backup.invalid"),
                (rewritten("UPDATE companies SET storage_name = '/tmp/book.sqlite'"), "backup.invalid"),
                # The books of a company that the control database knows of
                # are not in it, though every file that is listed is there.
                (lambda copy: (os.remove(os.path.join(copy, company)),
                               written(files=[one for one in files if one["name"] != company])(copy)),
                 "backup.invalid")):
            error = self.refused(second, variant(change), code)
            self.has_nothing(second)
            self.assertNotIn("Traceback", error)
        self.refused(second, os.path.join(out, "finns-inte"), "backup.missing")
        self.refused(second, first.directory, "backup.missing")
        self.has_nothing(second)

        # Where there are companies already, none is put beside them.
        os.makedirs(os.path.join(second.data, "companies", "ett-annat-bolag"), mode=0o700)
        self.refused(second, directory, "store.exists")
        self.assertEqual(os.listdir(os.path.join(second.data, "companies")), ["ett-annat-bolag"])
        os.rmdir(os.path.join(second.data, "companies", "ett-annat-bolag"))
        self.has_nothing(second)
        # And after all that was refused, the backup itself is read in.
        self.assertEqual([one["id"] for one in second.json("restore", directory)["companies"]], [alfa["id"]])

    def test_the_key_of_the_server_comes_along_only_when_asked_for(self):
        first = self.a_gateway()
        self.with_anna(first)
        with open(os.open(os.path.join(first.data, "mail.key"), os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600),
                  "w") as file:
            file.write(KEY)
        out = os.path.join(first.directory, "kopior")
        os.mkdir(out)
        plain = first.json("backup", "--to", out)
        self.assertFalse(plain["key"])
        self.assertNotIn("mail.key", os.listdir(plain["directory"]))
        for name in os.listdir(plain["directory"]):
            path = os.path.join(plain["directory"], name)
            if os.path.isfile(path):
                with open(path, "rb") as file:
                    self.assertNotIn(KEY.strip().encode(), file.read(), name)
        # (A backup has the name of its second: the next one waits for the next.)
        time.sleep(1.1)
        with_key = first.json("backup", "--to", out, "--with-key")
        self.assertTrue(with_key["key"])
        kept = os.path.join(with_key["directory"], "mail.key")
        self.assertEqual(os.stat(kept).st_mode & 0o777, 0o600)
        with open(kept) as file:
            self.assertEqual(file.read(), KEY)
        with open(os.path.join(with_key["directory"], "manifest.json")) as file:
            self.assertIn("mail.key", [one["name"] for one in json.load(file)["files"]])
        self.assertEqual(json.loads(audit_rows(first, "gateway.backed-up")[-1][3]), {"companies": 0, "key": True})

        # Without it, the server that is read in says that it has none.
        second = self.a_gateway()
        back = second.json("restore", plain["directory"])
        self.assertEqual((back["key"], back["key_missing"]), (False, True))
        self.assertFalse(os.path.exists(os.path.join(second.data, "mail.key")))
        # With it, it is put where the server looks for it.
        third = self.a_gateway()
        back = third.json("restore", with_key["directory"])
        self.assertEqual((back["key"], back["key_missing"]), (True, False))
        placed = os.path.join(third.data, "mail.key")
        self.assertEqual(os.stat(placed).st_mode & 0o777, 0o600)
        with open(placed) as file:
            self.assertEqual(file.read(), KEY)
        # A key that is here already is not written over by the backup's.
        fourth = self.a_gateway()
        os.makedirs(fourth.data, mode=0o700)
        with open(os.open(os.path.join(fourth.data, "mail.key"), os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600),
                  "w") as file:
            file.write("f" * 64 + "\n")
        back = fourth.json("restore", with_key["directory"])
        self.assertEqual((back["key"], back["key_missing"]), (False, False))
        with open(os.path.join(fourth.data, "mail.key")) as file:
            self.assertEqual(file.read(), "f" * 64 + "\n")
        # A key that does not go with what the manifest says is refused with the rest.
        with open(kept, "w") as file:
            file.write("e" * 64 + "\n")
        fifth = self.a_gateway()
        self.refused(fifth, with_key["directory"], "backup.invalid")
        self.has_nothing(fifth)


@unittest.skipUnless(HAS_SERVER, "only where a PostgreSQL server is at hand")
class Databases(Servers):
    """A server whose companies keep their books in databases."""

    def role_of(self, gateway, company):
        return control_rows(gateway, f"SELECT storage_role FROM companies WHERE id = '{company['id']}'")[0][0]

    def test_each_company_has_a_role_of_its_own(self):
        gateway = self.a_gateway(SERVER)
        self.with_anna(gateway)
        alfa = self.a_company(gateway)
        beta = self.a_company(gateway, "Beta AB")
        a, b = database_of(alfa), database_of(beta)
        self.assertEqual((self.role_of(gateway, alfa), self.role_of(gateway, beta)), (a, b))
        for name in (a, b):
            # It may log in and nothing more, and the database is its own.
            self.assertEqual(ask("SELECT rolcanlogin, rolsuper, rolcreatedb, rolcreaterole, rolreplication"
                                 f" FROM pg_roles WHERE rolname = '{name}'"), [("t", "f", "f", "f", "f")])
            self.assertEqual(ask("SELECT pg_get_userbyid(datdba) FROM pg_database"
                                 f" WHERE datname = '{name}'"), [(name,)])
        # The one is not let into the other's, and nobody else into either.
        probe = f"gcse_probe_{os.getpid()}"
        psql(f"DROP ROLE IF EXISTS {probe}")
        psql(f"CREATE ROLE {probe} LOGIN PASSWORD 'ett-helt-annat-ord'")
        self.addCleanup(psql, f"DROP ROLE IF EXISTS {probe}")
        for role, database, let_in in ((a, a, "t"), (b, b, "t"), (a, b, "f"), (b, a, "f"), (probe, a, "f"),
                                       (probe, b, "f")):
            self.assertEqual(ask(f"SELECT has_database_privilege('{role}', '{database}', 'CONNECT')"),
                             [(let_in,)], (role, database))
        with self.assertRaisesRegex(RuntimeError, "permission denied for database"):
            ask("SELECT 1", database=a, user=probe, password="ett-helt-annat-ord")
        # The password is not the name, not the server's, and not none.
        for wrong in (a, "gnc", ""):
            with self.assertRaisesRegex(RuntimeError, "password|fe_sendauth"):
                ask("SELECT 1", database=a, user=a, password=wrong)

        # The book hosts get their books: each has the password of its role,
        # and is on the server as that role and no other.
        key = gateway.json("key", "add", "anna")["token"]
        port = self.start(gateway, alfa, beta)
        self.an_account(port, key, alfa, "3001")
        for name in (a, b):
            users = ask(f"SELECT DISTINCT usename FROM pg_stat_activity WHERE datname = '{name}'")
            self.assertEqual(users, [(name,)])
        self.assertEqual(gateway.stop(), 0)
        logged = json.dumps(gateway.log)
        self.assertNotIn("postgres://", logged)
        self.assertNotIn("password=", logged)

        # The key that the passwords are made from is lost: the roles get the
        # passwords of the new one, and the companies are reached again.
        os.remove(os.path.join(gateway.data, "mail.key"))
        self.assertEqual(gateway.json("database", "roles"), {"roles": 2})
        port = self.start(gateway, alfa, beta)
        self.assertIn("3001", self.numbers(port, key, alfa))
        self.assertEqual(gateway.stop(), 0)

        # A database that another server takes in keeps its role, which gets
        # that server's password: its book host gets the books there.
        other = self.a_gateway(SERVER)
        other.init()
        other.json("user", "add", "anna", "--admin")
        taken = other.json("company", "adopt", "--database", a, "--language", LANGUAGE)
        self.assertEqual((taken["id"], self.role_of(other, taken)), (alfa["id"], a))
        their_key = other.json("key", "add", "anna")["token"]
        other.json("member", "set", taken["id"], "anna", "administrator")
        port = self.start(other, taken)
        self.assertIn("3001", self.numbers(port, their_key, taken))
        self.assertEqual(ask(f"SELECT DISTINCT usename FROM pg_stat_activity WHERE datname = '{a}'"), [(a,)])
        self.assertEqual(other.stop(), 0)
        # (The first server is let in again when it says so.)
        self.assertEqual(gateway.json("database", "roles"), {"roles": 2})

        # Without roles, as the settings may say: the server's own role owns
        # the database, as before there were any.
        gateway.postgres["company-roles"] = "no"
        gateway.write_config()
        gamma = self.a_company(gateway, "Gamma AB")
        self.assertEqual(self.role_of(gateway, gamma), "")
        self.assertEqual(ask("SELECT pg_get_userbyid(datdba) FROM pg_database"
                             f" WHERE datname = '{database_of(gamma)}'"), [("gnc",)])
        self.assertEqual(ask(f"SELECT COUNT(*) FROM pg_roles WHERE rolname = '{database_of(gamma)}'"), [("0",)])
        self.assertEqual(gateway.json("database", "roles"), {"roles": 2})
        port = self.start(gateway, alfa, beta, gamma)
        self.assertEqual(gateway.stop(), 0)

    def test_a_server_with_databases_is_backed_up_and_read_in(self):
        control = f"gcse_control_{os.getpid()}"
        for name in (control, control + "_b"):
            psql(f"DROP DATABASE IF EXISTS {name} WITH (FORCE)")
            self.addCleanup(psql, f"DROP DATABASE IF EXISTS {name} WITH (FORCE)")
        first = self.a_gateway({**SERVER, "control-database": control})
        self.with_anna(first)
        alfa = self.a_company(first)
        name = database_of(alfa)
        document = self.a_document(first, alfa, b"Ett avtal\n")
        key = first.json("key", "add", "anna")["token"]
        port = self.start(first, alfa)
        self.an_account(port, key, alfa, "3001")
        out = os.path.join(first.directory, "kopior")
        os.mkdir(out)
        made = first.json("backup", "--to", out)
        self.an_account(port, key, alfa, "3003")
        self.assertEqual(first.stop(), 0)
        directory = made["directory"]
        # The gateway's own database is a file in the backup, wherever it
        # was; the books of the company are as the database server dumps them.
        with open(os.path.join(directory, "control.sqlite"), "rb") as file:
            self.assertTrue(file.read(16).startswith(b"SQLite format 3"))
        members = members_of(os.path.join(directory, "companies", alfa["id"] + ".gcse-backup"))
        self.assertEqual([member for member, _ in members], ["manifest.json", "book.pgdump", document])
        self.assertTrue(members[1][1].startswith(b"PGDMP"))
        leftovers = os.path.join(first.data, "tmp")
        self.assertEqual(os.listdir(leftovers) if os.path.isdir(leftovers) else [], [])
        # How the server is connected to is nowhere in it.
        for path, _, files in os.walk(directory):
            for one in files:
                with open(os.path.join(path, one), "rb") as file:
                    content = file.read()
                self.assertNotIn(b"postgres://", content, one)
        with open(os.path.join(directory, "manifest.json")) as file:
            self.assertEqual([one["storage"] for one in json.load(file)["companies"]], ["postgres"])

        # Not into a server that has no database server to put the books on.
        without = self.a_gateway()
        self.refused(without, directory, "backup.needs-postgres")
        self.has_nothing(without)
        # Nor over the database that is there: it is left as it is.
        second = self.a_gateway({**SERVER, "control-database": control + "_b"})
        error = self.refused(second, directory, "storage.")
        self.assertNotIn("gnc:gnc", error)
        self.has_nothing(second)
        self.assertEqual(ask(f"SELECT COUNT(*) FROM pg_database WHERE datname IN ('{name}', '{control}_b')"),
                         [("1",)])
        self.assertEqual(ask(f"SELECT COUNT(*) FROM accounts WHERE code = '3003'", database=name), [("1",)])

        # Another database server, then: one that has neither the database
        # nor its role.
        self.forget(name)()
        back = second.json("restore", directory)
        self.assertEqual((back["companies"], back["roles"], back["key"], back["key_missing"]),
                         ([{"id": alfa["id"], "name": "Alfa AB"}], 1, False, True))
        self.assertEqual(ask(f"SELECT pg_get_userbyid(datdba) FROM pg_database WHERE datname = '{name}'"),
                         [(name,)])
        self.assertEqual(ask(f"SELECT has_database_privilege('gcse_probe_none', '{name}', 'CONNECT')")
                         if ask("SELECT COUNT(*) FROM pg_roles WHERE rolname = 'gcse_probe_none'") == [("1",)]
                         else [("f",)], [("f",)])
        # Everything in it is the role's own, so that the book host may
        # write where it read.
        owners = ask("SELECT DISTINCT tableowner FROM pg_tables WHERE schemaname = 'public'", database=name)
        self.assertEqual(owners, [(name,)])
        self.assertEqual(ask("SELECT COUNT(*) FROM gnclock", database=name), [("0",)])
        self.assertFalse(os.path.exists(os.path.join(second.company_directory(alfa), "book.pgdump")))
        self.assertEqual(control_rows(second, "SELECT username FROM users"), [("anna",)])
        self.assertEqual(audit_rows(second)[-1][0], "gateway.restored")

        port = self.start(second, alfa)
        in_alfa = self.numbers(port, key, alfa)
        self.assertIn("3001", in_alfa)
        self.assertNotIn("3003", in_alfa)
        self.an_account(port, key, alfa, "3004")
        self.sound(port, key, alfa)
        with open(os.path.join(second.company_directory(alfa), document), "rb") as file:
            self.assertEqual(file.read(), b"Ett avtal\n")
        self.assertEqual(second.stop(), 0)
        logged = json.dumps(second.log)
        self.assertNotIn("postgres://", logged)
        self.assertNotIn("password=", logged)

    def test_one_company_moves_between_servers_with_its_database(self):
        first = self.a_gateway(SERVER)
        self.with_anna(first)
        alfa = self.a_company(first)
        key = first.json("key", "add", "anna")["token"]
        port = self.start(first, alfa)
        self.an_account(port, key, alfa, "3001")
        out = os.path.join(first.directory, "ut")
        os.mkdir(out)
        # While it runs, as the backup of the server is.
        made = first.json("company", "backup", alfa["id"], "--to", out)
        self.assertEqual(first.stop(), 0)
        self.assertEqual([name for name, _ in members_of(made["file"])], ["manifest.json", "book.pgdump"])
        self.assertEqual(os.stat(made["file"]).st_mode & 0o777, 0o600)

        # A server with files only has nowhere to put it.
        plain = self.a_gateway()
        plain.init()
        plain.json("user", "add", "anna", "--admin")
        code, _, error = plain.run("company", "restore", made["file"], "--administrator", "anna")
        self.assertEqual(code, 1)
        self.assertIn("backup.needs-postgres", error)
        self.assertEqual(os.listdir(os.path.join(plain.data, "companies")), [])

        # One with a database server gives it a database and a role of its
        # own there, beside the one it came from.
        second = self.a_gateway(SERVER)
        second.init()
        second.json("user", "add", "anna", "--admin")
        before = {row[0] for row in ask("SELECT datname FROM pg_database WHERE datname LIKE 'gcse\\_%'")}
        taken = second.json("company", "restore", made["file"], "--administrator", "anna")
        after = {row[0] for row in ask("SELECT datname FROM pg_database WHERE datname LIKE 'gcse\\_%'")}
        (name,) = after - before
        self.forget(name)
        self.assertRegex(name, r"^gcse_[0-9a-f]{12}$")
        self.assertNotEqual(name, database_of(alfa))
        self.assertEqual((taken["id"], taken["name"]), (alfa["id"], "Alfa AB"))
        self.assertEqual(self.role_of(second, alfa), name)
        self.assertEqual(ask(f"SELECT pg_get_userbyid(datdba) FROM pg_database WHERE datname = '{name}'"),
                         [(name,)])
        their_key = second.json("key", "add", "anna")["token"]
        port = self.start(second, taken)
        self.assertIn("3001", self.numbers(port, their_key, alfa))
        self.sound(port, their_key, alfa)
        self.assertEqual(second.stop(), 0)
        # What it came from is as it was.
        self.assertEqual(ask("SELECT COUNT(*) FROM accounts WHERE code = '3001'", database=database_of(alfa)),
                         [("1",)])


if __name__ == "__main__":
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        sys.exit(2)
    BINARY = os.path.abspath(sys.argv[1])
    BOOK_HOST = os.path.abspath(sys.argv[2])
    unittest.main(argv=sys.argv[:1])
