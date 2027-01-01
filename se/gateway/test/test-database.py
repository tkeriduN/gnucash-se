#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2027 Isak Adamssvärd
"""Where the gateway keeps what is its own: the file in the data directory
or a database on the PostgreSQL server of the settings, and the command that
moves it from the one to the other.

    test-database.py PATH/TO/gcse-gateway PATH/TO/gcse-server

What needs a server is run where GCSE_PG_URL says that util/se/pg-env runs
one. Only Python's standard library.
"""

import json
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "server", "test"))
from gateway import Browser, Gateway, audit_rows, control_rows, token_of  # noqa: E402
from bookhost import LANGUAGE, psql  # noqa: E402

BINARY = ""
BOOK_HOST = ""

PASSWORD = "anna-flyttar-hela-registret"
# util/se/pg-env: the role gnc may make databases; its password is no secret
# there, but it is one as far as the gateway knows.
SERVER = {"host": "127.0.0.1", "user": "gnc", "password": "gnc"}
HAS_SERVER = bool(os.environ.get("GCSE_PG_URL"))


class DatabaseTest(unittest.TestCase):
    def setUp(self):
        self.gateway = Gateway(BINARY)
        self.addCleanup(self.gateway.close)
        self.gateway.settings["server-binary"] = BOOK_HOST
        self.gateway.book_hosts = {"first-backoff-ms": 100}
        self.gateway.write_config()
        self.name = f"gcse_control_{os.getpid()}"
        if HAS_SERVER:
            psql(f"DROP DATABASE IF EXISTS {self.name} WITH (FORCE)")
            self.addCleanup(psql, f"DROP DATABASE IF EXISTS {self.name} WITH (FORCE)")

    def file(self, suffix=""):
        return os.path.join(self.gateway.data, "control.sqlite" + suffix)

    def on_the_server(self, yes=True):
        self.gateway.postgres = dict(SERVER)
        if yes:
            self.gateway.postgres["control-database"] = self.name
        self.gateway.write_config()

    def sign_in(self, port):
        browser = Browser(port)
        return browser, browser.sign_in("anna", PASSWORD)

    def with_anna(self):
        """A gateway with one administrator, who has chosen a password."""
        gateway = self.gateway
        gateway.init()
        link = gateway.json("user", "add", "anna", "--display-name", "Anna Berg", "--admin")["link"]
        port = int(gateway.start()["url"].rsplit(":", 1)[1])
        chosen = Browser(port).call("POST", "/password-link", {"token": token_of(link), "password": PASSWORD})
        self.assertEqual(chosen.status, 204, chosen.body)
        return port

    # --- Without a server ---------------------------------------------------

    def test_where_it_is_is_said(self):
        gateway = self.gateway
        # Before anything is set up there is a place, and nothing in it.
        os.makedirs(gateway.data, mode=0o700)
        shown = gateway.json("database", "show")
        self.assertEqual(shown, {"kind": "sqlite", "set_up": False, "file": self.file()})
        self.assertFalse(os.path.exists(self.file()), "asking where it is makes nothing")
        gateway.init()
        self.assertEqual(gateway.json("database", "show"),
                         {"kind": "sqlite", "set_up": True, "file": self.file()})
        code, out, error = gateway.run("database", "show")
        self.assertEqual((code, error), (0, ""))
        self.assertIn(self.file(), out)

        # What is not a thing to do is said to be none.
        for arguments in (("database",), ("database", "drop"), ("database", "show", "--from-postgres", "x_y")):
            code, out, error = gateway.run(*arguments)
            self.assertEqual((code, out), (2, ""), arguments)

    def test_a_move_says_from_where_and_to_where(self):
        gateway = self.gateway
        gateway.init()
        before = gateway.stored()
        # To the file, the settings say, and it is there: from where is not said.
        code, out, error = gateway.run("database", "move")
        self.assertEqual((code, out), (2, ""))
        self.assertIn("--from-postgres", error)
        # From a database, then; but there is no server in the settings.
        code, out, error = gateway.run("database", "move", "--from-postgres", "gcse_control")
        self.assertEqual((code, out), (1, ""))
        self.assertIn("storage.not-configured", error)
        # A name that is none, or is a company's, is not looked for on any server.
        gateway.postgres = {"host": "127.0.0.1", "port": "1", "user": "gnc", "password": "ett-hemligt-ord"}
        gateway.write_config()
        for wrong in ("Robert'); DROP TABLE users;--", "gcse_0123456789ab", "postgres", ""):
            code, out, error = gateway.run("database", "move", "--from-postgres", wrong)
            self.assertEqual((code, out), (2, ""), wrong)
        # Nothing is moved onto the file that is there, whatever the server has.
        code, out, error = gateway.run("database", "move", "--from-postgres", "gcse_control")
        self.assertEqual((code, out), (1, ""))
        self.assertIn("store.exists", error)
        self.assertNotIn("ett-hemligt-ord", error)
        # A server that is not there is said to be so, without the password.
        gateway.postgres["control-database"] = "gcse_control"
        gateway.write_config()
        for arguments in (("database", "move"), ("database", "show"), ("user", "list")):
            code, out, error = gateway.run(*arguments)
            self.assertEqual((code, out), (1, ""), arguments)
            self.assertNotIn("ett-hemligt-ord", error)
        # Nothing of this touched what there was: the files, since the server
        # that was named is not there to be asked.
        del gateway.postgres["control-database"]
        self.assertEqual(gateway.stored(), before)
        self.assertFalse(os.path.exists(self.file(".moved")))

    def test_the_name_of_the_database_is_one_of_the_gateways_own(self):
        gateway = self.gateway
        for wrong in ("Kontroll", "gcse-control", "gcse_0123456789ab", "postgres", "template1", "a" * 64, "a b"):
            gateway.postgres = {"host": "db", "user": "gcse", "control-database": wrong}
            gateway.write_config()
            code, out, error = gateway.run("init", "--organisation", "Testbyrån AB")
            self.assertEqual((code, out), (1, ""), wrong)
            self.assertIn("control-database", error)
        self.assertFalse(os.path.exists(gateway.data))

    # --- With one -----------------------------------------------------------

    @unittest.skipUnless(HAS_SERVER, "only where a PostgreSQL server is at hand")
    def test_a_gateway_is_set_up_in_a_database(self):
        gateway = self.gateway
        self.on_the_server()
        shown = gateway.json("database", "show")
        self.assertEqual(shown, {"kind": "postgres", "set_up": False, "database": self.name,
                                 "host": "127.0.0.1", "port": 5432})
        made = gateway.init()
        self.assertEqual(made["name"], "Testbyrån AB")
        self.assertFalse(os.path.exists(self.file()), "no file beside the database")
        self.assertEqual(gateway.json("database", "show")["set_up"], True)
        # Once: what is there is not written over.
        code, out, error = gateway.run("init", "--organisation", "En annan")
        self.assertEqual((code, out), (1, ""))
        self.assertIn("store.exists", error)
        self.assertNotIn("gnc", error.replace(self.name, ""))

        port = self.with_users_and_a_company()
        browser, answer = self.sign_in(port)
        self.assertEqual(answer.status, 201, answer.body)
        listed = browser.call("GET", "/companies").json["items"]
        self.assertEqual([one["name"] for one in listed], ["Alfa AB"])
        # The company's own database is another one on the same server, and
        # the gateway's is not taken for a company's.
        self.assertEqual(self.company["storage"], "postgres")
        self.assertEqual(gateway.stop(), 0)
        code, out, error = gateway.run("company", "adopt", "--database", self.name, "--language", LANGUAGE)
        self.assertEqual((code, out), (1, ""))
        self.assertIn("company.storage-unknown", error)
        actions = [row[0] for row in audit_rows(gateway)]
        self.assertEqual(actions[0], "gateway.initialised")
        self.assertIn("login.succeeded", actions)
        # How the server is connected to is in no log and in nothing said.
        self.assertNotIn("postgres://", json.dumps(gateway.log))
        self.assertNotIn("password=", json.dumps(gateway.log))
        self.assertNotIn(PASSWORD.encode(), gateway.stored())

    def with_users_and_a_company(self):
        gateway = self.gateway
        link = gateway.json("user", "add", "anna", "--display-name", "Anna Berg", "--admin")["link"]
        self.company = gateway.json("company", "add", "--name", "Alfa AB", "--administrator", "anna",
                                    "--language", LANGUAGE)
        self.addCleanup(psql, f"DROP DATABASE IF EXISTS gcse_{self.company['directory'][-12:]} WITH (FORCE)")
        port = int(gateway.start()["url"].rsplit(":", 1)[1])
        gateway.wait_state(self.company["id"], "ready", timeout=120)
        chosen = Browser(port).call("POST", "/password-link", {"token": token_of(link), "password": PASSWORD})
        self.assertEqual(chosen.status, 204, chosen.body)
        return port

    @unittest.skipUnless(HAS_SERVER, "only where a PostgreSQL server is at hand")
    def test_it_is_moved_to_a_database_and_back(self):
        gateway = self.gateway
        port = self.with_anna()
        browser, answer = self.sign_in(port)
        self.assertEqual(answer.status, 201, answer.body)
        key = gateway.json("key", "add", "anna")["token"]
        users = control_rows(gateway, "SELECT username, display_name, state FROM users ORDER BY username")
        entries = len(audit_rows(gateway))

        # Not under a gateway that runs: it would go on writing to what is left.
        self.on_the_server()
        code, out, error = gateway.run("database", "move")
        self.assertEqual((code, out), (4, ""))
        self.assertIn("gateway.running", error)
        self.assertTrue(os.path.exists(self.file()))
        self.assertEqual(gateway.stop(), 0)

        moved = gateway.json("database", "move")
        self.assertEqual((moved["kind"], moved["left"]), ("postgres", self.file(".moved")))
        self.assertGreater(moved["rows"], 5)
        # The file has another name, so that nothing starts on it by mistake.
        self.assertFalse(os.path.exists(self.file()))
        self.assertTrue(os.path.exists(self.file(".moved")))
        self.assertEqual([name for name in os.listdir(gateway.data) if name.startswith("control.sqlite")],
                         ["control.sqlite.moved"])
        self.assertEqual(control_rows(gateway, "SELECT username, display_name, state FROM users ORDER BY username"),
                         [tuple(str(value) for value in row) for row in users])
        rows = audit_rows(gateway)
        self.assertEqual(len(rows), entries + 1)
        self.assertEqual(rows[-1][0], "gateway.database-moved")
        self.assertEqual(json.loads(rows[-1][3]), {"to": "postgres", "rows": moved["rows"]})
        # Twice is once too many.
        code, out, error = gateway.run("database", "move")
        self.assertEqual((code, out), (1, ""))
        self.assertIn("store.exists", error)

        # The gateway runs on the database as it did on the file: the same
        # password, the same key, and a browser that was signed in still is.
        port = int(gateway.start()["url"].rsplit(":", 1)[1])
        again, answer = self.sign_in(port)
        self.assertEqual(answer.status, 201, answer.body)
        kept = Browser(port)
        # (The cookie is named by the port, which is another one now.)
        kept.cookie = again.cookie.split("=")[0] + "=" + browser.cookie.split("=", 1)[1]
        self.assertEqual(kept.call("GET", "/session").status, 200)
        with_key = Browser(port).call("GET", "/session", headers={"Authorization": f"Bearer {key}"}, origin=False)
        self.assertEqual(with_key.status, 200, with_key.body)
        made = again.call("POST", "/users", {"username": "bob", "display_name": "Bob"})
        self.assertEqual(made.status, 201, made.body)
        self.assertEqual(gateway.stop(), 0)
        self.assertFalse(os.path.exists(self.file()), "the gateway made no file beside the database")
        self.assertNotIn("postgres://", json.dumps(gateway.log))
        self.assertNotIn("password=", json.dumps(gateway.log))

        # And back: the settings say the file again, and from where is said.
        self.on_the_server(False)
        os.remove(self.file(".moved"))
        back = gateway.json("database", "move", "--from-postgres", self.name)
        self.assertEqual(back["kind"], "sqlite")
        self.assertNotIn("left", back)
        self.assertGreater(back["rows"], moved["rows"])
        self.assertEqual(os.stat(self.file()).st_mode & 0o777, 0o600)
        names = [row[0] for row in control_rows(gateway, "SELECT username FROM users ORDER BY username")]
        self.assertEqual(names, ["anna", "bob"])
        self.assertEqual([row[0] for row in audit_rows(gateway)][-1], "gateway.database-moved")
        code, out, error = gateway.run("database", "move", "--from-postgres", self.name)
        self.assertEqual((code, out), (1, ""))
        self.assertIn("store.exists", error)
        port = int(gateway.start()["url"].rsplit(":", 1)[1])
        self.assertEqual(self.sign_in(port)[1].status, 201)
        self.assertEqual(gateway.stop(), 0)

        # What was left on the server is as it was, and is not moved onto:
        # there is a control database in it.
        self.on_the_server()
        code, out, error = gateway.run("database", "move")
        self.assertEqual((code, out), (1, ""))
        self.assertIn("store.exists", error)
        self.assertTrue(os.path.exists(self.file()))
        self.assertFalse(os.path.exists(self.file(".moved")))

    @unittest.skipUnless(HAS_SERVER, "only where a PostgreSQL server is at hand")
    def test_two_gateways_do_not_share_a_database(self):
        gateway = self.gateway
        self.on_the_server()
        gateway.init()
        other = Gateway(BINARY)
        self.addCleanup(other.close)
        other.postgres = dict(gateway.postgres)
        other.write_config()
        code, out, error = other.run("init", "--organisation", "En annan byrå")
        self.assertEqual((code, out), (1, ""))
        self.assertIn("store.exists", error)
        # Nor is a file moved onto what the first one has.
        other.postgres = {}
        other.write_config()
        other.init("En annan byrå")
        other.postgres = dict(gateway.postgres)
        other.write_config()
        code, out, error = other.run("database", "move")
        self.assertEqual((code, out), (1, ""))
        self.assertIn("store.exists", error)
        self.assertTrue(os.path.exists(os.path.join(other.data, "control.sqlite")))
        names = [row[0] for row in control_rows(gateway, "SELECT name FROM organisations")]
        self.assertEqual(names, ["Testbyrån AB"])


if __name__ == "__main__":
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        sys.exit(2)
    BINARY = os.path.abspath(sys.argv[1])
    BOOK_HOST = os.path.abspath(sys.argv[2])
    unittest.main(argv=sys.argv[:1])
