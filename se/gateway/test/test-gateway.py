#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""gcse-gateway as whoever runs the server uses it: its settings and the
commands that set a gateway up and let people into it.

    test-gateway.py PATH/TO/gcse-gateway

Only Python's standard library.
"""

import os
import re
import stat
import sys
import unittest
from datetime import datetime, timedelta, timezone

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gateway import Gateway  # noqa: E402

BINARY = ""


def mode(path):
    return stat.S_IMODE(os.stat(path).st_mode)


class Commands(unittest.TestCase):
    def setUp(self):
        self.gateway = Gateway(BINARY)
        self.addCleanup(self.gateway.close)


class TheSettings(Commands):
    def refused(self, why, **arguments):
        code, out, error = self.gateway.run("init", "--organisation", "X", **arguments)
        self.assertEqual((code, out), (1, ""), error)
        self.assertIn(why, error)
        self.assertFalse(os.path.exists(self.gateway.data), "nothing is made when the settings are refused")

    def test_the_file_is_for_its_owner_alone(self):
        # It may hold the password of a database.
        for others in (0o644, 0o640, 0o604):
            self.gateway.write_config(mode=others)
            self.refused("chmod 600")
        self.gateway.write_config()
        self.assertEqual(self.gateway.run("init", "--organisation", "X")[0], 0)

    def test_where_the_settings_are_has_to_be_said(self):
        self.refused("config.missing", config=False)
        code, _, error = self.gateway.run(
            "init", "--organisation", "X", config=False,
            environment={"GCSE_GATEWAY_CONFIG": os.path.join(self.gateway.directory, "none.conf")})
        self.assertEqual(code, 1)
        self.assertIn("cannot be read", error)
        # The environment says it as well as the option does.
        code, _, error = self.gateway.run(
            "init", "--organisation", "X", config=False,
            environment={"GCSE_GATEWAY_CONFIG": self.gateway.config})
        self.assertEqual(code, 0, error)

    def test_what_is_needed_and_what_is_not_known(self):
        gateway = self.gateway
        for missing in ("data-dir", "public-url"):
            kept = gateway.settings.pop(missing)
            gateway.write_config()
            self.refused(missing)
            gateway.settings[missing] = kept
        gateway.settings["colour"] = "blue"
        gateway.write_config()
        self.refused("there is no setting colour")
        del gateway.settings["colour"]
        gateway.settings["data-dir"] = "relative/path"
        gateway.write_config()
        code, _, error = gateway.run("init", "--organisation", "X")
        self.assertEqual(code, 1)
        self.assertIn("whole path", error)

    def test_the_public_address_is_one_that_keeps_passwords_safe(self):
        gateway = self.gateway
        for address in ("http://bok.example.se", "http://192.168.1.10:8743", "ftp://bok.example.se",
                        "https://bok.example.se/gcse", "https://bok.example.se/", "https://user@bok.example.se",
                        "bok.example.se", "https://", "https://bok.example.se:99999"):
            gateway.settings["public-url"] = address
            gateway.write_config()
            self.refused("public-url")
        # Said outright, an address in the clear is taken: on a closed network.
        gateway.settings["public-url"] = "http://192.168.1.10:8743"
        gateway.settings["allow-insecure-public-url"] = "yes"
        gateway.write_config()
        self.assertEqual(gateway.run("init", "--organisation", "X")[0], 0)
        for address in ("https://bok.example.se", "https://bok.example.se:8443", "http://localhost:8743"):
            other = Gateway(BINARY, public_url=address)
            self.addCleanup(other.close)
            self.assertEqual(other.run("init", "--organisation", "X")[0], 0, address)

    def test_the_example_of_the_settings_is_one_that_is_taken(self):
        gateway = self.gateway
        with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "examples", "gateway.conf"), encoding="utf-8") as file:
            example = file.read()
        self.assertIn("data-dir = /var/lib/gcse", example)
        # As it is, and with everything that is commented out put in.
        for text in (example, re.sub(r"(?m)^#(\[[a-z-]+\]|[a-z-]+ = )", r"\1", example)):
            other = Gateway(BINARY)
            self.addCleanup(other.close)
            # The secret of the proxy is in a file of its own.
            secret = os.path.join(other.directory, "proxy.secret")
            with open(os.open(secret, os.O_WRONLY | os.O_CREAT, 0o600), "w") as file:
                file.write("en-hemlighet-som-bara-proxyn-har\n")
            with open(other.config, "w", encoding="utf-8") as file:
                file.write(text.replace("data-dir = /var/lib/gcse", "data-dir = " + other.data)
                           .replace("secret-file = /etc/gcse/proxy.secret", "secret-file = " + secret))
            os.chmod(other.config, 0o600)
            code, _, error = other.run("init", "--organisation", "Byrån AB")
            self.assertEqual(code, 0, error)
            self.assertEqual(other.json("user", "list"), {"items": []})
        self.assertIn("[postgres]\nhost = 127.0.0.1", text)
        # Where the gateway's own database is is said, and not put in by
        # taking the signs away: it would need a server.
        self.assertIn("\n# control-database = gcse_control\n", text)
        self.assertIn("[book-hosts]\nloading-at-once = 2", text)
        self.assertIn("[documents]\nmax-size = 25", text)
        # What an organisation may have, and who registers.
        self.assertIn("[quotas]\ncompanies = 5\nusers = 10\nstorage-mb = 2000\nmail-per-hour = 50", text)
        self.assertIn("[registration]\nmode = closed\nper-hour = 20", text)
        self.assertIn("[server-mail]\nhost = smtp.example.se\nport = 587\nsecurity = starttls", text)
        # A size that is none is refused, with the line it is on.
        for size in ("0", "2000", "25 MB", "-1"):
            with open(other.config, "w", encoding="utf-8") as file:
                file.write(f"data-dir = {other.data}\npublic-url = http://127.0.0.1:8743\n[documents]\nmax-size = {size}\n")
            code, _, error = other.run("user", "list")
            self.assertNotEqual(code, 0, size)
            self.assertIn("megabytes", error)
        # How the PDFs are made, likewise.
        self.assertIn("[pdf]\ntypst = /usr/local/bin/typst\njobs = 1\nlines = 10000", text)
        for setting, most in (("jobs = 0", 16), ("jobs = 17", 16), ("jobs = two", 16), ("lines = 0", 1000000),
                              ("lines = 1000001", 1000000), ("lines = -5", 1000000), ("lines = 99999999999", 1000000)):
            with open(other.config, "w", encoding="utf-8") as file:
                file.write(f"data-dir = {other.data}\npublic-url = http://127.0.0.1:8743\n[pdf]\n{setting}\n")
            code, _, error = other.run("user", "list")
            self.assertNotEqual(code, 0, setting)
            self.assertIn(f"a number from 1 to {most}", error)
            self.assertIn(":4", error)
        with open(other.config, "w", encoding="utf-8") as file:
            file.write(f"data-dir = {other.data}\npublic-url = http://127.0.0.1:8743\n[pdf]\nfonts = /usr/share\n")
        self.assertNotEqual(other.run("user", "list")[0], 0)
        # How e-mail is sent, likewise.
        self.assertIn("[mail]\nallow-private-hosts = no\nca-file = /etc/ssl/certs/my-relay.pem\ntimeout = 60\n"
                      "per-hour = 100", text)
        for setting, why in (("allow-private-hosts = maybe", "yes or no"), ("ca-file = relay.pem", "a whole path"),
                             ("timeout = 0", "a number from 1 to 600"), ("timeout = 601", "a number from 1 to 600"),
                             ("per-hour = 0", "a number from 1 to 100000"),
                             ("per-hour = 1000000", "a number from 1 to 100000"), ("host = smtp.example.se", "no setting")):
            with open(other.config, "w", encoding="utf-8") as file:
                file.write(f"data-dir = {other.data}\npublic-url = http://127.0.0.1:8743\n[mail]\n{setting}\n")
            code, _, error = other.run("user", "list")
            self.assertNotEqual(code, 0, setting)
            self.assertIn(why, error)
            self.assertIn(":4", error)

    def test_what_a_proxy_is_believed_about_is_said_whole(self):
        gateway = self.gateway
        secret = os.path.join(gateway.directory, "proxy.secret")

        def write_secret(text="en-hemlighet-som-bara-proxyn-har\n", mode=0o600):
            if os.path.exists(secret):
                os.remove(secret)
            with open(os.open(secret, os.O_WRONLY | os.O_CREAT, 0o600), "w") as file:
                file.write(text)
            os.chmod(secret, mode)

        def outcome(**settings):
            gateway.trusted_proxy = {name.replace("_", "-"): value for name, value in settings.items()}
            gateway.write_config()
            code, _, error = gateway.run("user", "list")
            return code, error

        def refused(why, **settings):
            code, error = outcome(**settings)
            self.assertEqual(code, 1, settings)
            self.assertIn(why, error, settings)
            self.assertNotIn("en-hemlighet", error)

        write_secret()
        self.assertEqual(gateway.run("init", "--organisation", "X")[0], 0)
        whole = {"addresses": "127.0.0.1, ::1, 10.0.0.0/8, unix", "client_address_header": "X-Forwarded-For",
                 "user_header": "Remote-User", "name_header": "Remote-Name", "email_header": "Remote-Email",
                 "create_users": "yes", "sign_out_url": "https://auth.example.test/logout?rd=https://bok.example.test/",
                 "secret_header": "X-Proxy-Secret", "secret_file": secret}
        self.assertEqual(outcome(**whole)[0], 0, outcome(**whole))
        # Where a request first came from can be asked of a proxy that
        # signs nobody in, and then without a secret.
        self.assertEqual(outcome(addresses="127.0.0.1", client_address_header="X-Real-IP")[0], 0)
        # A proxy that is the gateway's own user needs none either.
        self.assertEqual(outcome(addresses="unix", user_header="Remote-User")[0], 0)
        self.assertEqual(outcome(addresses="192.0.2.10", user_header="Remote-User")[0], 0)

        # Where the proxy calls from has to be said, and be somewhere.
        refused("needs addresses", user_header="Remote-User")
        for addresses in ("proxy.example.test", "127.0.0.1/33", "10.1.0.0/8", "127.0.0.1 127.0.0.2", "localhost",
                          "127.0.0.1;127.0.0.2", "[::1]:8080"):
            refused("is neither", addresses=addresses, client_address_header="X-Forwarded-For")
        for everybody in ("0.0.0.0/0", "::/0", "127.0.0.1, 0.0.0.0/0"):
            refused("cannot be every address", addresses=everybody, client_address_header="X-Forwarded-For")
        # A section that asks nothing of the proxy is a slip.
        refused("needs user-header or client-address-header", addresses="127.0.0.1")
        # On this machine, the header that names the user needs the secret.
        for addresses in ("127.0.0.1", "::1", "127.0.0.0/8", "10.0.0.0/8, 127.0.0.2", "0.0.0.0/1", "::/1"):
            refused("secret-header and secret-file are needed", addresses=addresses, user_header="Remote-User")
        refused("come together", addresses="127.0.0.1", user_header="Remote-User", secret_header="X-Proxy-Secret")
        # And so it does wherever the proxy is when the gateway listens on
        # a network: whatever else is there could say that it is the proxy.
        gateway.settings.update({"listen": "0.0.0.0:0", "listen-on-network": "yes"})
        refused("with listen-on-network", addresses="192.0.2.10", user_header="Remote-User")
        self.assertEqual(outcome(addresses="192.0.2.0/24", client_address_header="X-Forwarded-For")[0], 0)
        self.assertEqual(outcome(**whole)[0], 0)
        gateway.settings["listen-on-network"] = "maybe"
        refused("listen-on-network is yes or no", addresses="192.0.2.10", client_address_header="X-Real-IP")
        del gateway.settings["listen-on-network"]
        gateway.settings["listen"] = "127.0.0.1:0"
        refused("come together", addresses="127.0.0.1", client_address_header="X-Real-IP", secret_file=secret)
        # What belongs to signing in needs the header that names the user.
        for extra in ({"name_header": "Remote-Name"}, {"email_header": "Remote-Email"}, {"create_users": "yes"},
                      {"sign_out_url": "https://auth.example.test/logout"}):
            refused("need user-header", addresses="127.0.0.1", client_address_header="X-Real-IP", **extra)
        # A header of the proxy's own: not one that means something else.
        for header in ("Authorization", "Cookie", "Host", "X-GCSE-User", "Remote User", "Remote_User", "Origin",
                       "Content-Length"):
            for setting in ("user_header", "client_address_header", "secret_header", "name_header"):
                refused("is the name of a header", **{**whole, setting: header})
        refused("is named twice", **{**whole, "name_header": "remote-user"})
        refused("is named twice", **{**whole, "secret_header": "X-Forwarded-For"})
        refused("yes or no", **{**whole, "create_users": "maybe"})
        for address in ("auth.example.test/logout", "javascript:alert(1)", "https://", "/logout",
                        "https://auth.example.test/log out", 'https://auth.example.test/"><script>'):
            refused("is the address of a page", **{**whole, "sign_out_url": address})
        refused("no setting", **{**whole, "password": "x"})
        # The secret is in a file that nobody else reads, and is one.
        refused("a whole path", **{**whole, "secret_file": "proxy.secret"})
        refused("cannot be read", **{**whole, "secret_file": secret + ".none"})
        for others in (0o644, 0o640, 0o604):
            write_secret(mode=others)
            refused("chmod 600", **whole)
        for text in ("", "\n", "kort\n", "en hemlighet med mellanslag i sig\n", "två-rader-är-inte-en-hemlighet\nrad-två\n",
                     "x" * 513 + "\n"):
            write_secret(text)
            refused("holds the secret that the proxy sends", **whole)
        write_secret("x" * 24)
        self.assertEqual(outcome(**whole)[0], 0)
        # It is in its file and in no database.
        write_secret()
        self.assertEqual(outcome(**whole)[0], 0)
        self.assertNotIn(b"en-hemlighet-som-bara-proxyn-har", gateway.stored())

    def test_the_database_of_the_companies_is_described_whole(self):
        gateway = self.gateway
        gateway.postgres = {"host": "127.0.0.1", "port": "5432", "user": "gcse", "password": "hemligt"}
        gateway.write_config()
        self.assertEqual(gateway.run("init", "--organisation", "X")[0], 0)
        # The password is in the file of settings and nowhere else.
        self.assertNotIn(b"hemligt", gateway.stored())
        other = Gateway(BINARY)
        self.addCleanup(other.close)
        other.postgres = {"port": "5432"}
        other.write_config()
        code, _, error = other.run("init", "--organisation", "X")
        self.assertEqual(code, 1)
        self.assertIn("[postgres] needs host and user", error)
        other.postgres = {"host": "db", "user": "gcse", "port": "0"}
        other.write_config()
        self.assertIn("port", other.run("init", "--organisation", "X")[2])

    def test_how_the_book_hosts_are_run_can_be_said(self):
        gateway = self.gateway
        gateway.book_hosts = {"loading-at-once": 4, "start-timeout-ms": 60000, "stop-timeout-ms": 5000,
                              "first-backoff-ms": 500}
        gateway.write_config()
        self.assertEqual(gateway.run("init", "--organisation", "X")[0], 0)
        for name, value in (("loading-at-once", "0"), ("start-timeout-ms", "soon"), ("colour", "blue")):
            other = Gateway(BINARY)
            self.addCleanup(other.close)
            other.book_hosts = {name: value}
            other.write_config()
            code, _, error = other.run("init", "--organisation", "X")
            self.assertEqual(code, 1, name)
            self.assertIn(name, error)
        with open(gateway.config, "a") as file:
            file.write("[colours]\n")
        self.assertIn("there is no section [colours]", gateway.run("user", "list")[2])


class Init(Commands):
    def test_it_makes_what_the_gateway_keeps_for_this_user_alone(self):
        gateway = self.gateway
        made = gateway.init("Byrån AB")
        self.assertEqual(made["name"], "Byrån AB")
        self.assertRegex(made["organisation"], r"^[0-9a-f]{32}$")
        for directory in ("", "companies", "run"):
            self.assertEqual(mode(os.path.join(gateway.data, directory)), 0o700, directory)
        self.assertEqual(mode(os.path.join(gateway.data, "control.sqlite")), 0o600)
        # Once: what is there is not written over.
        code, out, error = gateway.run("init", "--organisation", "En annan")
        self.assertEqual((code, out), (1, ""))
        self.assertIn("store.exists", error)
        self.assertEqual(gateway.json("user", "list"), {"items": []})

    def test_a_directory_that_others_can_get_into_is_not_taken(self):
        gateway = self.gateway
        os.mkdir(gateway.data, 0o755)
        code, _, error = gateway.run("init", "--organisation", "X")
        self.assertEqual(code, 1)
        self.assertIn("data-dir.open", error)
        self.assertEqual(os.listdir(gateway.data), [])
        os.chmod(gateway.data, 0o700)
        self.assertEqual(gateway.run("init", "--organisation", "X")[0], 0)

    def test_wrong_use(self):
        gateway = self.gateway
        for arguments in (("init",), ("init", "--organisation"), ("init", "--colour", "blue"),
                          ("user",), ("user", "add"), ("user", "fly", "anna"), ("user", "list", "anna"),
                          ("user", "set", "anna"), ("user", "set", "anna", "--disabled", "maybe")):
            code, out, error = gateway.run(*arguments)
            # Without a gateway set up, some of these fail before they are
            # found to be wrong; what matters is that none of them works.
            self.assertIn(code, (1, 2), arguments)
            self.assertEqual(out, "", arguments)
        gateway.init()
        for arguments in (("user",), ("user", "add"), ("user", "fly", "anna"), ("user", "list", "anna"),
                          ("user", "set", "anna"), ("user", "set", "anna", "--disabled", "maybe")):
            code, out, error = gateway.run(*arguments)
            self.assertEqual((code, out), (2, ""), (arguments, error))

    @unittest.skipUnless(os.geteuid() == 0, "only where the tests are run as root")
    def test_it_is_not_run_as_root_unless_that_is_said(self):
        code, out, error = self.gateway.run("init", "--organisation", "X", allow_root=False)
        self.assertEqual((code, out), (1, ""))
        self.assertIn("root", error)
        self.assertFalse(os.path.exists(self.gateway.data))
        # What it is, it says to anyone.
        self.assertEqual(self.gateway.run("--version", config=False, allow_root=False)[0], 0)


class Users(Commands):
    def setUp(self):
        super().setUp()
        self.gateway.init()

    def test_the_first_administrator_gets_a_link_to_choose_a_password_with(self):
        gateway = self.gateway
        anna = gateway.json("user", "add", "anna", "--display-name", "Anna Berg", "--admin")
        self.assertEqual(
            (anna["username"], anna["display_name"], anna["state"], anna["administrator"]),
            ("anna", "Anna Berg", "invited", True),
        )
        # The address is the public one, with the token where no server sees it.
        match = re.fullmatch(re.escape(gateway.public_url) + r"/#set-password=([0-9a-f]{64})", anna["link"])
        self.assertTrue(match, anna["link"])
        expires = datetime.strptime(anna["link_expires_at"], "%Y-%m-%dT%H:%M:%SZ").replace(tzinfo=timezone.utc)
        left = expires - datetime.now(timezone.utc)
        self.assertTrue(timedelta(hours=71, minutes=59) < left <= timedelta(hours=72), left)
        # What is stored of the link is not what lets one in.
        self.assertNotIn(match.group(1).encode(), gateway.stored())

        # For a person, the same in words.
        code, out, error = gateway.run("user", "add", "bob")
        self.assertEqual(code, 0, error)
        self.assertIn("Added the user bob.", out)
        self.assertRegex(out, r"\n  http://127\.0\.0\.1:8743/#set-password=[0-9a-f]{64}\n")
        self.assertIn("good once", out)

        users = gateway.json("user", "list")["items"]
        self.assertEqual([(user["username"], user["administrator"]) for user in users], [("anna", True), ("bob", False)])
        self.assertNotIn("link", users[0])
        self.assertNotIn("password", str(users))
        code, out, _ = gateway.run("user", "list")
        self.assertEqual(code, 0)
        self.assertRegex(out, r"anna\s+invited\s+administrator\s+Anna Berg")

    def test_a_name_is_plain_and_taken_once(self):
        gateway = self.gateway
        gateway.json("user", "add", "anna")
        code, out, error = gateway.run("user", "add", "anna", "--admin")
        self.assertEqual((code, out), (1, ""))
        self.assertIn("user.exists", error)
        self.assertFalse(gateway.json("user", "list")["items"][0]["administrator"])
        for name in ("Anna", "an", "anna berg", "../anna", "ånna"):
            code, out, error = gateway.run("user", "add", name)
            self.assertEqual((code, out), (1, ""), name)
            self.assertIn("user.name-invalid", error)
        self.assertEqual(len(gateway.json("user", "list")["items"]), 1)

    def test_a_new_link_for_one_who_lost_theirs(self):
        gateway = self.gateway
        first = gateway.json("user", "add", "anna")["link"]
        second = gateway.json("user", "link", "anna")
        self.assertNotEqual(second["link"], first)
        self.assertEqual(second["username"], "anna")
        code, out, error = gateway.run("user", "link", "nobody")
        self.assertEqual((code, out), (1, ""))
        self.assertIn("user.not-found", error)

    def test_one_who_is_locked_out_is_let_in_from_the_server(self):
        gateway = self.gateway
        gateway.json("user", "add", "anna", "--admin")
        gateway.json("user", "add", "bob")
        # The last administrator stays one, also when the server's own
        # user asks.
        for change in (("--administrator", "no"), ("--disabled", "yes")):
            code, out, error = gateway.run("user", "set", "anna", *change)
            self.assertEqual((code, out), (1, ""))
            self.assertIn("user.last-administrator", error)
        bob = gateway.json("user", "set", "bob", "--administrator", "yes", "--display-name", "Bo B")
        self.assertEqual((bob["administrator"], bob["display_name"]), (True, "Bo B"))
        self.assertEqual(gateway.json("user", "set", "anna", "--disabled", "yes")["state"], "disabled")
        code, _, error = gateway.run("user", "link", "anna")
        self.assertEqual(code, 1)
        self.assertIn("user.disabled", error)
        self.assertEqual(gateway.json("user", "set", "anna", "--disabled", "no")["state"], "invited")
        code, out, _ = gateway.run("user", "set", "bob", "--administrator", "no")
        self.assertEqual(code, 0)
        self.assertIn("bob is invited.", out)
        self.assertEqual(gateway.run("user", "set", "nobody", "--disabled", "yes")[0], 1)


class MembersAndKeys(Commands):
    def setUp(self):
        super().setUp()
        self.gateway.settings["server-binary"] = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                                              "fake-book-host.py")
        self.gateway.write_config()
        self.gateway.init()
        self.gateway.json("user", "add", "anna")
        self.company = self.gateway.json("company", "add", "--name", "Alfa AB")

    def test_a_role_is_given_listed_and_taken_away(self):
        gateway, company = self.gateway, self.company["id"]
        self.assertEqual(gateway.json("member", "list", company), {"items": []})
        self.assertEqual(gateway.json("member", "set", company, "anna", "accountant")["role"], "accountant")
        self.assertEqual(gateway.json("member", "set", company, "anna", "reader")["role"], "reader")
        self.assertEqual([(one["username"], one["role"]) for one in gateway.json("member", "list", company)["items"]],
                         [("anna", "reader")])
        code, out, _ = gateway.run("member", "list", company)
        self.assertEqual(code, 0)
        self.assertRegex(out, r"anna\s+reader")
        for arguments, error in ((("set", company, "anna", "owner"), "member.role-unknown"),
                                 (("set", company, "nobody", "reader"), "user.not-found"),
                                 (("set", "0" * 32, "anna", "reader"), "company.not-found"),
                                 (("list", "0" * 32), "company.not-found")):
            code, out, said = gateway.run("member", *arguments)
            self.assertEqual((code, out), (1, ""), arguments)
            self.assertIn(error, said)
        self.assertEqual(gateway.json("member", "remove", company, "anna"), {"username": "anna", "removed": True})
        self.assertIn("member.not-found", gateway.run("member", "remove", company, "anna")[2])
        for arguments in ((), ("set", company, "anna"), ("remove", company), ("list",), ("fly", company)):
            self.assertEqual(gateway.run("member", *arguments)[0], 2, arguments)

    def test_a_key_is_written_out_once(self):
        gateway = self.gateway
        made = gateway.json("key", "add", "anna", "--name", "Löneprogrammet", "--company", self.company["id"],
                            "--role", "clerk")
        self.assertRegex(made["token"], r"^gcse_[0-9a-f]{16}_[0-9a-f]{64}$")
        self.assertEqual((made["name"], made["company"], made["role"], made["revoked"]),
                         ("Löneprogrammet", self.company["id"], "clerk", False))
        code, out, _ = gateway.run("key", "add", "anna")
        self.assertEqual(code, 0)
        self.assertIn("shown this once", out)
        listed = gateway.json("key", "list", "anna")["items"]
        self.assertEqual([key["name"] for key in listed], ["Löneprogrammet", "key"])
        # What is listed, and what is stored, is not the key.
        self.assertNotIn("token", listed[0])
        self.assertNotIn(made["token"].encode(), gateway.stored())
        self.assertNotIn(made["token"].rsplit("_", 1)[1].encode(), gateway.stored())
        gateway.json("key", "revoke", "anna", made["id"])
        self.assertTrue(gateway.json("key", "list", "anna")["items"][0]["revoked"])
        for arguments, error in ((("revoke", "anna", made["id"]), "key.not-found"),
                                 (("add", "nobody"), "user.not-found"), (("list", "nobody"), "user.not-found"),
                                 (("add", "anna", "--role", "owner"), "member.role-unknown")):
            code, out, said = gateway.run("key", *arguments)
            self.assertEqual((code, out), (1, ""), arguments)
            self.assertIn(error, said)
        for arguments in ((), ("add",), ("revoke", "anna"), ("list",), ("fly", "anna")):
            self.assertEqual(gateway.run("key", *arguments)[0], 2, arguments)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit("usage: test-gateway.py PATH/TO/gcse-gateway")
    BINARY = sys.argv.pop(1)
    unittest.main(verbosity=2)
