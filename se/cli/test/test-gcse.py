#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""gcse, the command line client, against a running book host.

    test-gcse.py PATH/TO/gcse PATH/TO/gcse-server PATH/TO/openapi.yaml

What gcse writes, what it ends with, and that what it writes with --json
is the server's answer as the description of the API has it (checked
where PyYAML and jsonschema are at hand).
"""

import json
import os
import subprocess
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "server", "test"))
from bookhost import BookHost  # noqa: E402

try:
    import yaml
    from jsonschema import Draft202012Validator
except ImportError:
    if os.environ.get("GCSE_REQUIRE_CONTRACT"):
        raise
    yaml = None

GCSE = SERVER = DESCRIPTION = None


class Cli(unittest.TestCase):
    listen = "127.0.0.1:0"
    arguments = ()

    def setUp(self):
        self.host = BookHost(SERVER)
        self.addCleanup(self.host.close)
        self.host.create()
        self.host.start(*self.arguments, listen=self.listen_address())
        self.environment = {
            name: value for name, value in os.environ.items() if not name.startswith("GCSE_") or name == "GCSE_REQUIRE_CONTRACT"
        }
        self.environment.pop("XDG_RUNTIME_DIR", None)
        self.environment["GCSE_CONNECTION_FILE"] = self.host.connection_file

    def listen_address(self):
        return self.listen

    def gcse(self, *arguments, stdin=None, environment=None):
        """Run gcse; (code, standard out, standard error)."""
        done = subprocess.run(
            [GCSE, *arguments],
            env=self.environment if environment is None else environment,
            input=stdin,
            capture_output=True,
            text=True,
            timeout=120,
            stdin=subprocess.DEVNULL if stdin is None else None,
        )
        return done.returncode, done.stdout, done.stderr

    def ok(self, *arguments, **more):
        code, out, error = self.gcse(*arguments, **more)
        self.assertEqual(code, 0, f"{arguments}: {error}")
        self.assertEqual(error, "", arguments)
        return out

    def json(self, schema, *arguments, **more):
        """Run with --json; the answer, held against the schema of that name."""
        value = json.loads(self.ok("--json", *arguments, **more))
        if yaml and schema:
            with open(DESCRIPTION, encoding="utf-8") as file:
                document = yaml.safe_load(file)
            whole = {"components": document["components"], "$ref": f"#/components/schemas/{schema}"}
            errors = [error.message for error in Draft202012Validator(whole).iter_errors(value)]
            self.assertEqual(errors, [], arguments)
        return value

    def add_accounts(self):
        for number, name, kind in (
            ("1930", "Företagskonto", "bank"),
            ("2099", "Årets resultat", "equity"),
            ("3001", "Försäljning", "income"),
            ("5010", "Lokalhyra", "expense"),
            ("8999", "Årets resultat", "expense"),
        ):
            self.ok("account", "add", "--number", number, "--name", name, "--type", kind)


class TheRegisters(Cli):
    def test_customers_articles_and_what_is_on_every_invoice(self):
        self.add_accounts()
        made = self.json("Customer", "customer", "add", "Kund AB", "address.city=Lund", "person=no", "payment_days=10")
        self.assertEqual((made["number"], made["address"]["city"], made["payment_days"]), ("1", "Lund", 10))
        self.assertIn("Kund AB", self.ok("customer", "list", "--text", "kund"))
        self.json("CustomerPage", "customer", "list", "--all", "--limit", "1")
        changed = self.ok("customer", "set", "1", "address.city=Malmö", "payment_days=")
        self.assertIn("Malmö", changed)
        self.assertNotIn("payment_days", changed)
        self.assertIn("Kund AB", self.ok("customer", "show", made["id"]))
        code, _, error = self.gcse("customer", "set", "1", "vat=nowhere")
        self.assertEqual((code, "request.invalid" in error), (1, True), error)
        self.assertEqual(self.gcse("customer", "show", "17")[0], 1)
        self.assertEqual(self.gcse("customer", "set", "1", "person=perhaps")[0], 2)
        self.assertIn("removed", self.ok("customer", "rm", "1"))

        self.json("Supplier", "supplier", "add", "Hyresvärden", "account=5010", "pay_to.bankgiro=991-2346")
        self.assertIn("5010 Lokalhyra", self.ok("supplier", "show", "1"))
        self.json("Article", "article", "add", "Timme", "price=950.50", "unit=tim")
        self.assertIn("950.50", self.ok("article", "list"))

        settings = self.json("InvoiceSettings", "invoicing", "set", "seat=Lund", "f_tax=yes",
                             "accounts.receivable=1930", "invoice_numbers.format=F{nr:4}")
        self.assertEqual((settings["seat"], settings["f_tax"]), ("Lund", True))
        shown = self.ok("invoicing", "show")
        self.assertIn("1930 Företagskonto", shown)
        self.assertIn("F{nr:4}", shown)
        self.assertNotIn("receivable", self.ok("invoicing", "set", "accounts.receivable="))
        self.assertIn("25", self.ok("invoicing", "rules"))
        self.assertEqual(self.gcse("invoicing", "logo", __file__)[0], 1)
        picture = os.path.join(self.host.directory, "logo.png")
        with open(picture, "wb") as file:
            file.write(b"\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR\x00\x00\x00\x40\x00\x00\x00\x20" + b"\x00" * 20)
        self.assertIn("changed", self.ok("invoicing", "logo", picture))
        self.assertIn("removed", self.ok("invoicing", "logo", "--remove"))

    def test_an_invoice_from_a_supplier(self):
        self.add_accounts()
        for number, name, kind in (("2440", "Leverantörsskulder", "payable"), ("2641", "Ingående moms", "asset")):
            self.ok("account", "add", "--name", name, "--number", number, "--type", kind)
        self.ok("supplier", "add", "Hyresvärden AB", "number=7", "pay_to.bankgiro=991-2346")
        file = os.path.join(self.host.directory, "hyra.pdf")
        with open(file, "wb") as written:
            written.write(b"%PDF-1.7 hyra")
        self.ok("document", "add", file)
        wanted = ("supplier-invoice", "add", "7", "number=A-17", "date=2026-03-01", "total=1250", "line", "text=Hyra",
                  "account=5010", "vat=25")
        self.assertIn("1000.00", self.ok(*wanted, "--check"))
        self.assertIn("number-missing", self.ok("supplier-invoice", "add", "7", "--check"))
        self.assertEqual(self.gcse("supplier-invoice", "add", "7")[0], 1)
        made = self.json("SupplierInvoice", *wanted, "document=1")
        self.assertEqual((made["serial"], made["open"]), (1, "1250.00"))
        self.assertIn("A-17", self.ok("supplier-invoice", "show", "1"))
        self.assertIn("supplier-invoice A-17", self.ok("voucher", "show", made["voucher"]))
        self.assertIn("2500.00", self.ok("supplier-invoice", "replace", "1", "total=2500"))
        self.assertIn("88", self.ok("supplier-invoice", "existing", "7", "number=88", "date=2025-12-01", "total=500"))
        listed = self.ok("supplier-invoice", "list", "--open", "--overdue=no", "--by-due", "--supplier", "7", "--all",
                         "--limit", "1")
        self.assertLess(listed.index("88"), listed.index("A-17"))

        self.assertIn("1500.00", self.ok("payment", "add", "1:1000", "--suppliers", "date=2026-03-20", "--check"))
        paid = self.json("Payment", "payment", "add", "1:1000", "--suppliers", "date=2026-03-20")
        self.assertEqual((paid["supplier"], paid["amount"]), (True, "1000.00"))
        self.assertIn("A-17", self.ok("payment", "list", "--suppliers", "--invoice", "1", "--supplier", "7"))
        self.assertIn("1500.00", self.ok("report", "payables", "--date", "2026-05-01", "--supplier", "7"))
        self.assertIn("Accounts payable", self.ok("report", "payables"))
        self.assertIn("foreign-services", self.ok("invoicing", "rules"))
        self.assertEqual(self.gcse("supplier-invoice", "rm", "1", "--yes")[0], 5)
        self.assertEqual(self.gcse("supplier-invoice", "rm", "2")[0], 2)
        self.assertIn("taken away", self.ok("supplier-invoice", "rm", "2", "--yes"))
        self.assertEqual(self.gcse("supplier-invoice", "show", "2")[0], 1)

    def test_an_invoice_is_written_issued_and_credited(self):
        self.add_accounts()
        for number, name, kind in (("1510", "Kundfordringar", "receivable"), ("2611", "Utgående moms 25 %", "liability")):
            self.ok("account", "add", "--name", name, "--number", number, "--type", kind)
        self.ok("company", "set", "--organisation-number", "556000-0175")
        self.ok("invoicing", "set", "seat=Lund", "address.street=Gatan 1", "address.city=Lund",
                "vat_number=SE556000017501", "invoice_numbers.format=F{nr:3}")
        self.ok("customer", "add", "Kund AB", "number=7", "address.street=Vägen 2", "address.city=Malmö")
        self.ok("article", "add", "Timme", "number=T", "price=1000", "unit=tim", "kind=service")
        draft = self.json("Invoice", "invoice", "add", "7", "date=2026-03-02", "our_reference=Anna",
                          "line", "article=T", "quantity=1.5", "line", "text=Resa", "quantity=1", "price=100",
                          "line", "text=Tack!")
        self.assertEqual(draft["worked_out"]["amounts"]["total"], "2000.00", draft)
        self.assertEqual((draft["lines"][0]["text"], draft["lines"][0]["vat"]), ("Timme", "25"))
        shown = self.ok("invoice", "set", draft["id"], "line", "quantity=1", "price=80")
        self.assertIn("invoice.text-missing", shown)
        self.assertEqual(self.gcse("invoice", "issue", draft["id"], "--yes")[0], 1)
        self.ok("invoice", "set", draft["id"], "line", "article=T", "quantity=2")
        self.assertEqual(self.gcse("invoice", "issue", draft["id"])[0], 2)
        issued = self.json("Invoice", "invoice", "issue", draft["id"], "--yes")
        self.assertEqual(issued["number"], "F001")
        self.assertIn("2500.00 SEK", self.ok("invoice", "show", "F001"))
        self.assertIn("invoice F001", self.ok("voucher", "show", issued["voucher"]))
        if self.host.get("/api/v1/server").json["pdf"]:
            file = os.path.join(self.host.directory, "F001.pdf")
            self.ok("invoice", "pdf", "F001", "--output", file)
            with open(file, "rb") as written:
                self.assertTrue(written.read(5), b"%PDF-")
        note = self.json("Invoice", "invoice", "credit", "F001")
        self.ok("invoice", "set", note["id"], "date=2026-03-03", "line", "credits=1", "quantity=1")
        self.assertIn("F002", self.ok("invoice", "issue", note["id"], "--yes"))
        self.assertIn("4711", self.ok("invoice", "existing", "7", "number=4711", "date=2025-12-01", "total=500"))
        listed = self.json("InvoicePage", "invoice", "list", "--customer", "7", "--state", "issued")
        self.assertEqual([one["number"] for one in listed["items"]], ["F002", "F001", "4711"])
        self.assertIn("credit", self.ok("invoice", "list", "--from", "2026-03-01", "--all", "--limit", "1"))
        self.assertIn("removed", self.ok("invoice", "rm", "4711"))

        self.assertIn("250.00", self.ok("payment", "add", "F001:1000", "amount=1000", "date=2026-03-20", "--check"))
        paid = self.json("Payment", "payment", "add", "F001:1000", "date=2026-03-20", "account=1930", "note=Bank")
        self.assertIn("250.00", self.ok("invoice", "show", "F001"))
        self.assertIn("F001", self.ok("payment", "show", paid["id"]))
        self.assertIn("payment", self.ok("voucher", "show", paid["voucher"]))
        self.assertEqual(self.json("InvoicePage", "invoice", "list", "--open", "--overdue=no")["items"][0]["open"],
                         "250.00")
        listed = self.ok("payment", "list", "--invoice", "F001", "--customer", "7", "--from", "2026-03-01", "--all")
        self.assertIn("offset", listed)
        self.assertIn("250.00", self.ok("report", "receivables", "--date", "2026-05-01", "--customer", "7"))
        self.assertIn("difference", self.ok("report", "receivables"))
        self.assertIn("Services", self.ok("report", "eu-sales", "2026-01-01", "2026-12-31"))
        self.assertEqual(self.gcse("payment", "undo", paid["id"])[0], 2)
        self.assertIn("taken away", self.ok("payment", "undo", paid["id"], "--yes"))
        self.assertEqual(self.gcse("invoice", "rm", "F001")[0], 5)

        self.assertIn("2026-03-02", self.ok("invoice", "sent", "F001", "date=2026-03-02"))
        self.assertIn("To pay", self.ok("reminder", "add", "F001", "date=2026-05-01", "--check"))
        plain = self.json("ReminderWorkedOut", "reminder", "add", "F001", "date=2026-05-01", "interest=no", "--check")
        self.assertEqual(plain["total"], "1250.00")
        asked = self.json("ReminderWorkedOut", "reminder", "add", "F001", "date=2026-05-01", "interest=no",
                          "compensation=yes", "--check")
        self.assertEqual((asked["compensation"], asked["total"]), ("450.00", "1700.00"))
        self.assertIn("Compensation", self.ok("reminder", "add", "F001", "date=2026-05-01", "compensation=yes",
                                              "--check"))
        self.assertEqual(self.gcse("reminder", "add", "F001", "compensation=perhaps", "--check")[0], 2)
        reminder = self.json("Reminder", "reminder", "add", "F001", "date=2026-05-01", "fee=60", "text=Hej")
        self.assertIn("1250.00", self.ok("reminder", "show", reminder["id"]))
        shown = self.ok("invoice", "show", "F001")
        self.assertIn("post", shown)
        self.assertIn(reminder["id"], shown)
        self.assertEqual(self.gcse("reminder", "pdf", reminder["id"])[0], 2)
        self.assertIn("taken away", self.ok("reminder", "rm", reminder["id"]))
        self.ok("invoicing", "set", "late_interest=agreed", "late_interest_rate=12", "reminder_days=5",
                "reference_rates.2027-01-01=3", "late_compensation=yes")
        self.assertIs(self.json("InvoiceSettings", "invoicing", "show")["late_compensation"], True)
        self.assertIn("2027-01-01", self.ok("invoicing", "show"))
        self.house_work()
        self.cash_method()
        self.assertEqual(self.gcse("invoice", "show", "F009")[0], 1)

    def cash_method(self):
        """A year with it: what is not paid is entered when the year ends."""
        self.assertEqual(self.gcse("invoicing", "set", "methods.2025-02-01=cash")[0], 1)
        self.assertIn("2025-01-01", self.ok("invoicing", "set", "methods.2026-01-01=invoice",
                                            "methods.2025-01-01=cash"))
        draft = self.json("Invoice", "invoice", "add", "7", "date=2025-12-10", "line", "article=T", "quantity=1")
        issued = self.json("Invoice", "invoice", "issue", draft["id"], "--yes")
        self.assertIn("none until it is paid", self.ok("invoice", "show", issued["number"]))
        self.assertIn("Not in the books until it is paid: 1250.00",
                      self.ok("report", "receivables", "--date", "2025-12-31"))
        self.assertIn("2025-12-31 are not entered", self.ok("lock", "plan", "2025-12-31"))
        self.assertIn(issued["number"], self.ok("cash-closing", "show"))
        self.assertIn("customers", self.ok("cash-closing", "add", "2025-12-31"))
        self.assertEqual(self.gcse("cash-closing", "add", "2025-12-31")[0], 5)
        made = self.json("CashClosingPlan", "cash-closing", "show", "2025-12-31")["made"][0]
        self.assertEqual(self.gcse("cash-closing", "rm", "2025-12-31", "x")[0], 1)
        self.assertIn("taken back", self.ok("cash-closing", "rm", "2025-12-31", made["id"]))
        self.assertEqual(self.json("CashClosings", "cash-closing", "add")["closings"][0]["total"], "1250.00")

    def house_work(self):
        """RUT, from the invoice to what the tax agency paid."""
        self.ok("account", "add", "--number", "1513", "--name", "Delad faktura", "--type", "receivable")
        self.ok("customer", "add", "Anna Berg", "number=77", "person=yes", "organisation_number=811218-9876",
                "address.city=Lund")
        draft = self.json("Invoice", "invoice", "add", "77", "date=2026-05-04", "house_work.kind=rut",
                          "buyer", "name=Anna Berg", "personal_number=811218-9876",
                          "buyer", "name=Bo", "personal_number=640823-3234", "amount=100",
                          "line", "text=Städning", "quantity=4", "unit=tim", "price=400", "vat=25",
                          "cost=labour", "work=STADNING")
        self.assertEqual(draft["worked_out"]["hindrances"], [], draft)
        issued = self.json("Invoice", "invoice", "issue", draft["id"], "--yes")
        shown = self.ok("invoice", "show", issued["number"])
        self.assertIn("1000.00 SEK", shown)
        self.ok("payment", "add", issued["number"], "date=2026-05-20")
        self.assertIn("1000.00", self.ok("house-work", "list"))
        self.assertEqual(self.gcse("house-work", "claim", "rut", "2026", issued["number"] + ":me")[0], 2)
        claim = self.json("HouseWorkClaim", "house-work", "claim", "rut", "2026",
                          issued["number"] + ":subcontractor,staffing", "--name", "Maj")
        self.assertTrue(claim["cases"][0]["subcontractor"] and claim["cases"][1]["staffing"], claim)
        self.assertIn("Maj", self.ok("house-work", "claims"))
        self.ok("house-work", "rm", claim["id"])
        claim = self.json("HouseWorkClaim", "house-work", "claim", "rut", "2026")
        self.assertIn("640823-3234", self.ok("house-work", "show", claim["id"]))
        self.assertIn("<p:TypAvBegaran>RUT</p:TypAvBegaran>",
                      self.ok("house-work", "file", claim["id"], "--output", "-"))
        self.ok("payment", "add", "type=claim", "claim=" + claim["id"], issued["number"] + ":900", "date=2026-06-01")
        self.assertIn("900.00", self.ok("house-work", "show", claim["id"]))
        self.assertIn("100.00", self.ok("invoice", "show", issued["number"]))



class TheDocuments(Cli):
    def file(self, name, content):
        path = os.path.join(self.host.directory, name)
        with open(path, "wb") as file:
            file.write(content)
        return path

    def test_documents_from_the_inbox_to_a_posted_voucher(self):
        self.add_accounts()
        receipt = self.file("kvitto å.pdf", b"%PDF-1 kvitto")
        other = self.file("annat.txt", "Anteckning\n".encode())
        added = self.ok("document", "add", receipt, other, "--note", "Från Beta")
        self.assertIn("Document 1 added: kvitto å.pdf.", added)
        self.assertIn("Document 2 added: annat.txt.", added)
        self.assertIn("same file is there already", self.ok("document", "add", receipt, "--name", "igen.pdf"))
        listed = self.json("DocumentPage", "document", "list", "--inbox")
        self.assertEqual([one["name"] for one in listed["items"]], ["kvitto å.pdf", "annat.txt", "igen.pdf"])
        self.assertIn("inbox", self.ok("document", "list", "--text", "kvitto"))
        shown = self.ok("document", "show", "1")
        self.assertIn("application/pdf", shown)
        self.assertIn("Vouchers: none", shown)
        self.assertIn("Document 3 deleted.", self.ok("document", "rm", "3"))
        self.assertEqual(self.gcse("document", "show", "3")[0], 1)
        self.assertEqual(self.json("Document", "document", "set", "2", "--name", "not.txt")["name"], "not.txt")

        # The file as it was; nothing that is there is written over.
        back = os.path.join(self.host.directory, "tillbaka.pdf")
        self.ok("document", "get", "1", "--output", back)
        with open(back, "rb") as file:
            self.assertEqual(file.read(), b"%PDF-1 kvitto")
        self.assertEqual(self.gcse("document", "get", "2", "--output", back)[0], 2)
        self.assertEqual(self.ok("document", "get", "2", "--output", "-"), "Anteckning\n")

        voucher = self.json("Voucher", "voucher", "add", "--date", "2025-01-15", "--text", "Hyra",
                            "5010:100", "1930:-100")["id"]
        self.ok("document", "link", "1", voucher)
        self.assertIn("Documents: kvitto å.pdf", self.ok("voucher", "show", voucher))
        self.ok("document", "unlink", "1", voucher)
        self.ok("document", "link", "1", voucher)
        bill = self.file("bilaga.pdf", b"%PDF-1 bilaga")
        self.ok("document", "add", bill, "--voucher", voucher)
        self.ok("lock", "run", "2025-01-31", "--yes")
        code, _, error = self.gcse("document", "unlink", "1", voucher)
        self.assertEqual(code, 5)
        self.assertIn("document.posted", error)
        self.ok("document", "strike", "1", voucher, "--reason", "Annan månad")
        self.assertIn("kvitto å.pdf (struck out: Annan månad), bilaga.pdf", self.ok("voucher", "show", voucher))
        self.assertIn("A 1 (struck out: Annan månad)", self.ok("document", "show", "1"))
        self.assertIn("3 files read, 0 faults.", self.ok("document", "check"))
        self.assertEqual(self.gcse("document", "add", "/nowhere/at/all")[0], 2)


class TheSie(Cli):
    def file(self, name, *lines):
        path = os.path.join(self.host.directory, name)
        with open(path, "wb") as file:
            file.write("\r\n".join(lines + ("",)).encode("cp437"))
        return path

    def test_a_company_moves_in_and_vouchers_follow(self):
        books = self.file(
            "bok.se", "#FLAGGA 0", '#PROGRAM "Gamla programmet" 3', "#SIETYP 4", '#FNAMN "Testbolaget AB"',
            "#RAR 0 20250101 20251231", "#KONTO 1930 Bank", '#KONTO 2440 "Leverantörsskulder"', "#KONTO 5010 Hyra",
            "#IB 0 1930 100", "#DIM 1 Avdelning", "#OBJEKT 1 N Norr",
            "#VER V 1 20250115 Hyra 20250116 eva", "{", "#TRANS 5010 {1 N} 50", "#TRANS 1930 {} -50", "}",
            "#VER V 2 20250201 Dubblett", "{", "}", "#VER V 3 20250215 Hyra", "{", "#TRANS 5010 {} 50", "#TRANS 1930 {} -50", "}")
        code, out, _ = self.gcse("sie", "check", books)
        self.assertEqual(code, 0, out)
        for part in ("Gamla programmet 3", "cp437", "books", "2025-01-01 to 2025-12-31", "sie.opening-not-balanced"):
            self.assertIn(part, out)
        # The file has no closing balances to compare with; that is what is said first.
        self.assertRegex(out, r"\AClosing balances: +are not in the file\n")
        ends = self.file("slut.se", "#FLAGGA 0", "#SIETYP 4", "#RAR 0 20250101 20251231", "#KONTO 1930 Bank",
                         "#KONTO 2081 Aktiekapital", "#KONTO 5020 El", "#SRU 5020 7411/7510",
                         "#IB 0 1930 100", "#IB 0 2081 -100", "#UB 0 1930 90", "#UB 0 2081 -100",
                         "#VER A 1 20250115 Hyra", "{", "#TRANS 1930 {} -10", "#TRANS 2081 {} 10",
                         "#BTRANS 1930 {} -9", "}")
        code, out, _ = self.gcse("sie", "check", ends)
        self.assertEqual(code, 0, out)
        self.assertRegex(out, r"\AClosing balances: +1 of 2 accounts differ from the file\n")
        self.assertRegex(out, r"2081 +-100.00 +-90.00")
        self.assertIn("1 of them hidden", out)
        self.assertIn("0 rows added and 1 removed", out)
        # What has to be confirmed is not confirmed by --yes.
        self.assertEqual(self.gcse("sie", "import", books)[0], 2)
        code, _, error = self.gcse("sie", "import", books, "--yes")
        self.assertEqual(code, 1)
        self.assertIn("--confirmed", error)
        self.assertEqual(self.json("SieImportList", "sie", "list"), {"items": []})
        made = self.json("SieImport", "sie", "import", books, "--yes", "--confirmed", "--series", "V:A",
                         "--difference-account", "2091", "--lock-date", "2025-01-31")
        self.assertEqual((made["vouchers"], made["series"]), (2, "A 1-3"))
        self.assertIn("bok.se", self.ok("sie", "list"))
        vouchers = {one["voucher"]: one["id"] for one in self.json("VoucherPage", "voucher", "list")["items"]}
        shown = self.ok("voucher", "show", vouchers["A 1"])
        self.assertIn("V 1, import 1 from Gamla programmet 3, entered there 2025-01-16 by eva", shown)
        self.assertIn("1 N Norr", shown)
        self.assertRegex(self.ok("voucher", "list"), r"2025-02-01 +A 2 +voided +Dubblett")
        self.assertIn("voided before it was imported", self.ok("voucher", "show", vouchers["A 2"]))
        self.assertIn("2025-01-31", self.ok("lock", "status"))
        self.assertIn("The books are in order.", self.ok("verify"))

        pay = self.file("lön.si", "#FLAGGA 0", "#SIETYP 4", '#VER L 1 20250125 "Löner"', "{", "#TRANS 5010 {} 10",
                        "#TRANS 1930 {} -10", "}")
        code, out, _ = self.gcse("sie", "check", pay)
        self.assertEqual(code, 1)
        self.assertIn("sie.date-in-posted-period", out)
        self.assertIn("Import 2 made", self.ok("sie", "import", pay, "--redate", "--yes"))
        self.assertEqual(self.gcse("sie", "check", pay, "--series", "L")[0], 2)
        self.assertEqual(self.gcse("sie", "check", self.file("x.txt", "Hej"))[0], 1)

        # Out again: the books of the year as a file, which says what the one that was read in said.
        told = self.ok("sie", "export", "2025")
        self.assertRegex(told, r"\ASIE type 4 of 2025-01-01 to 2025-12-31: \d+ accounts, \d+ vouchers\.\n")
        self.assertIn("1 of them voided, without rows.", told)
        self.assertIn("1 preliminary left out.", told)
        self.assertIn("The fiscal year is not closed", told)
        less = self.json("SieExport", "sie", "export", "2025-06-01", "--type", "2")
        self.assertEqual((less["type"], less["vouchers"], less["file_name"]), (2, 0, "Testbolaget AB 2025 SIE2.se"))
        where = os.path.join(self.host.directory, "ut.se")
        self.assertIn(f"Written to {where}.", self.ok("sie", "export", "2025", "--preliminary", "--output", where))
        with open(where, "rb") as file:
            written = file.read().decode("cp437")
        for part in ('#FLAGGA 0\r\n#KSUMMA\r\n#PROGRAM "GnuCash SE" ', "\r\n#SIETYP 4\r\n", "\r\n#KONTO 5010 \"Hyra\"\r\n",
                     '\r\n#DIM 1 "Avdelning"\r\n', '\r\n#OBJEKT 1 "N" "Norr"\r\n',
                     '\r\n#VER A 1 20250115 "Hyra" 20250116 "eva"\r\n{\r\n', '#TRANS 5010 {1 "N"} 50.00',
                     '\r\n#VER A 2 20250201 "Dubblett"', "Löner", "\r\n#KSUMMA "):
            self.assertIn(part, written)
        # An account that the file that was read in had and nothing is on stays out: it is hidden here.
        self.assertNotIn("#KONTO 2440 ", written)
        # The file is one that can be checked here as well, and nothing that is there is written over.
        self.assertIn("GnuCash SE", self.gcse("sie", "check", where)[1])
        self.assertEqual(self.gcse("sie", "export", "2025", "--output", where)[0], 2)
        self.assertNotEqual(self.gcse("sie", "export", "1899")[0], 0)
        self.assertNotEqual(self.gcse("sie", "export", "2025", "--type", "9")[0], 0)
        self.assertEqual(self.gcse("sie", "export")[0], 2)


class TheBank(Cli):
    def file(self, name, content):
        path = os.path.join(self.host.directory, name)
        with open(path, "wb") as file:
            file.write(content.encode())
        return path

    def test_a_statement_is_looked_at_and_read_in(self):
        self.add_accounts()
        self.assertEqual(self.json("BankAccountList", "bank", "list"), {"items": []})
        made = self.json("BankAccount", "bank", "add", "Företagskonto", "1930", "bank=Nordea",
                         "number=SE45 5000 0000 0583 9825 7466")
        self.assertEqual((made["account_number"], made["bank"]), ("1930", "Nordea"))
        self.assertRegex(self.ok("bank", "list"), r"1930 +Företagskonto +Nordea +SE45 5000 0000 0583 9825 7466 +0 +0")
        # It is known by the number of its account, by its name and by its id.
        for reference in ("1930", "Företagskonto", made["id"]):
            self.assertIn("1930 Företagskonto", self.ok("bank", "show", reference))
        self.assertEqual(self.gcse("bank", "show", "1940")[0], 1)
        self.assertEqual(self.json("BankAccount", "bank", "set", "1930", "name=Kontot", "bank=")["name"], "Kontot")
        self.assertNotIn("Nordea", self.ok("bank", "show", "1930"))

        may = self.file("maj.csv", "Datum;Text;Belopp;Saldo\n2026-05-04;Hyra maj;-8 000,00;42 000,00\n"
                                   "2026-05-06;Kund AB faktura 12;12 500,00;54 500,00\n")
        code, out, _ = self.gcse("bank", "check", "1930", may)
        self.assertEqual(code, 0, out)
        for part in ("2026-05-04 to 2026-05-06", "2 in the file, 2 new, 0 here already", "50000.00", "54500.00"):
            self.assertIn(part, out)
        self.assertRegex(out, r"2026-05-04 +-8000.00 +42000.00 +Hyra maj")
        self.assertEqual(self.gcse("bank", "import", "1930", may)[0], 2)  # Nobody to ask.
        self.assertIn("Statement 1 made: 2 lines read in.", self.ok("bank", "import", "1930", may, "--yes"))
        # The same file again has nothing new.
        code, out, _ = self.gcse("bank", "check", "1930", may)
        self.assertEqual(code, 1)
        self.assertIn("bank.nothing-new", out)
        code, _, error = self.gcse("bank", "import", "1930", may, "--yes")
        self.assertEqual(code, 1)
        self.assertIn("cannot be read in", error)

        # Rows without headings: the table is shown with the numbers of its
        # columns, and --yes alone does not confirm what was told from them.
        rows = self.file("rader.txt", "Swish;2026-05-11;2026-05-11;250,00;54 750,00\n"
                                      "Swish;2026-05-11;2026-05-11;250,00;55 000,00\n")
        code, out, _ = self.gcse("bank", "check", "1930", rows)
        self.assertEqual(code, 0, out)
        self.assertIn("bank.layout-guessed", out)
        self.assertRegex(out, r"Row +1 +2 +3 +4 +5")
        code, _, error = self.gcse("bank", "import", "1930", rows, "--yes")
        self.assertEqual(code, 1)
        self.assertIn("--confirmed", error)
        columns = "date=2 text=1 amount=4 balance=5"
        self.assertNotIn("bank.layout-guessed", self.ok("bank", "check", "1930", rows, "--layout", columns))
        second = self.json("BankStatement", "bank", "import", "1930", rows, "--layout", columns, "--yes")
        self.assertEqual((second["number"], second["lines"]), (2, 2))
        self.assertEqual(self.gcse("bank", "check", "1930", rows, "--layout", "date=two")[0], 2)
        self.assertEqual(self.gcse("bank", "check", "1930", rows, "--layout", "colour=2")[0], 2)

        self.assertRegex(self.ok("bank", "statements"), r"2 +\S+ +rader.txt +2026-05-11 +2026-05-11 +2 +55000.00")
        self.assertEqual(len(self.json("BankStatementPage", "bank", "statements", "--bank-account", "1930",
                                       "--limit", "1")["items"]), 1)
        lines = self.ok("bank", "lines")
        self.assertRegex(lines, r"2026-05-06 +12500.00 +54500.00 +Kund AB faktura 12 +todo")
        self.assertEqual(lines.count("Swish"), 2)
        of_first = self.json("BankLinePage", "bank", "lines", "--statement", "1", "--bank-account", "1930",
                             "--from", "2026-05-05", "--to", "2026-05-31", "--state", "todo", "--text", "kund")
        self.assertEqual([line["amount"] for line in of_first["items"]], ["12500.00"])
        newest = self.ok("bank", "lines", "--newest", "--limit", "1")
        self.assertIn("Swish", newest)
        self.assertIn("(There are more; --all shows every one.)", newest)
        self.assertEqual(self.gcse("bank", "lines", "--statement", "7")[0], 1)

        # The file is among the documents; an account with statements stays.
        self.assertIn("maj.csv", self.ok("document", "list"))
        self.assertEqual(self.gcse("bank", "rm", "1930")[0], 5)
        self.ok("account", "add", "--number", "1920", "--name", "Plusgiro", "--type", "bank")
        self.ok("bank", "add", "Plusgirot", "1920")
        self.assertIn("The bank account Plusgirot is removed.", self.ok("bank", "rm", "Plusgirot"))
        self.assertIn("The books are in order.", self.ok("verify"))

    def test_lines_are_said_to_be_something_in_the_books(self):
        self.add_accounts()
        self.ok("account", "add", "--number", "1510", "--name", "Kundfordringar", "--type", "receivable")
        self.ok("bank", "add", "Företagskonto", "1930")
        self.ok("bank", "import", "1930", "--yes", self.file(
            "maj.csv", "Datum;Text;Belopp;Saldo\n2026-05-04;Hyra Fastighets AB;-8 000,00;42 000,00\n"
                       "2026-05-06;Kortköp Biltema;-99,00;41 901,00\n2026-05-11;Swish;250,00;42 151,00\n"
                       "2026-05-12;Kund AB 4711;500,00;42 651,00\n"
                       "2026-06-04;Hyra Fastighets AB;-8 000,00;34 651,00\n"))
        self.assertRegex(self.ok("bank", "lines"), r"1-2 +2026-05-06 +-99.00 +41901.00 +Kortköp Biltema +todo")
        self.assertIn("Nothing is suggested.", self.ok("bank", "suggest", "1-1"))
        self.assertEqual(self.gcse("bank", "accept", "1-1")[0], 1)

        # A voucher that is there is suggested for the line that it is.
        rent = self.json("Voucher", "voucher", "add", "--date", "2026-05-05", "--text", "Hyra maj",
                         "5010:8000", "1930:-8000")
        self.assertRegex(self.ok("bank", "lines", "--suggest", "--state", "todo"),
                         r"1-1 +2026-05-04 .* todo +voucher 2026-05-05 Hyra maj \(certain\)")
        shown = self.ok("bank", "suggest", "1-1")
        self.assertRegex(shown, r"Left to do: +-8000.00")
        self.assertRegex(shown, r"1 +voucher +voucher 2026-05-05 Hyra maj")
        self.assertEqual(self.gcse("bank", "accept", "1-1", "2")[0], 1)
        self.assertEqual(self.gcse("bank", "accept", "1-1", "none")[0], 2)
        done = self.ok("bank", "accept", "1-1")
        self.assertIn("It is the voucher " + rent["id"] + " of 2026-05-05.", done)
        self.assertRegex(self.ok("bank", "suggest", "1-1"), r"State: +done\n\n.*\n[0-9a-f]{32} +voucher +-8000.00")

        # The rent of the month after is suggested as that of this month was
        # entered, with the text of its own line.
        june = self.json("BankLine", "bank", "suggest", "1-5")
        self.assertEqual([(each["kind"], each["times"]) for each in june["suggestions"]], [("history", 1)], june)
        self.assertRegex(self.ok("bank", "lines", "--suggest", "--from", "2026-06-01"),
                         r"1-5 .* as 1 of 1 before: Hyra Fastighets AB")
        entered = self.json("BankMatch", "bank", "accept", "1-5")
        self.assertEqual((entered["how"], entered["voucher_date"]), ("entered", "2026-06-04"), entered)
        self.assertRegex(self.ok("voucher", "show", entered["voucher"]), r"5010 +Lokalhyra +8000.00")

        # Nothing is to be entered for a line, and somebody says why.
        self.assertEqual(self.gcse("bank", "strike", "1-2")[0], 2)
        self.assertIn("Struck out: Privat", self.ok("bank", "strike", "1-2", "--reason", "Privat"))
        self.assertEqual(self.gcse("bank", "strike", "1-2", "--reason", "Igen")[0], 5)

        # Lines are said to be a voucher, and that is taken back.
        sale = self.json("Voucher", "voucher", "add", "--date", "2026-05-20", "--text", "Swish", "1930:250",
                         "3001:-250")
        self.assertEqual(self.gcse("bank", "match", "1-3")[0], 2)
        self.assertEqual(self.gcse("bank", "match", "1-3:100", "--voucher", sale["id"])[0], 1)  # 100 is not 250.
        ticked = self.json("BankMatch", "bank", "match", "1-3", "--voucher", sale["id"])
        self.assertEqual(ticked["voucher"], sale["id"])
        self.assertRegex(self.ok("voucher", "show", sale["id"]), r"Bank lines: +1-3\n")
        self.assertEqual(self.gcse("voucher", "rm", sale["id"])[0], 5)
        self.assertIn(f"Taken back. The voucher {sale['id']} is as it was.", self.ok("bank", "undo", "1-3"))
        code, _, error = self.gcse("bank", "undo", "1-3")
        self.assertEqual(code, 1)
        self.assertIn("Nothing has been done with the line.", error)
        self.ok("bank", "match", "1-3", "--voucher", sale["id"])
        self.ok("bank", "undo", self.json("BankLine", "bank", "suggest", "1-3")["matches"][0]["id"])
        self.ok("voucher", "rm", sale["id"])

        # A payment of an invoice is entered for a line.
        self.ok("customer", "add", "Kund AB", "number=7")
        self.ok("invoice", "existing", "7", "number=4711", "date=2026-04-01", "total=500")
        self.assertRegex(self.ok("bank", "lines", "--suggest", "--text", "4711"), r"invoice 4711 Kund AB")
        paid = self.ok("bank", "pay", "1-4", "4711", "note=Ur kontoutdraget")
        self.assertRegex(paid, r"Payment [0-9a-f]{32} entered, the voucher [0-9a-f]{32} of 2026-05-12\.")
        self.assertEqual(self.json("InvoicePage", "invoice", "list", "--customer", "7")["items"][0]["open"], "0.00")
        self.assertEqual(self.gcse("bank", "pay", "1-4", "4711")[0], 5)
        self.assertEqual(self.gcse("bank", "undo", "9-1")[0], 1)
        self.assertEqual(self.gcse("bank", "undo", "none")[0], 1)

        # The bank and the books on a day.
        told = self.ok("bank", "reconcile", "1930", "--date", "2026-06-30")
        self.assertRegex(told, r"At the bank: +34651.00 \(2026-06-04\)")
        self.assertRegex(told, r"Not explained: +0.00")
        self.assertRegex(told, r"At the bank and not in the books:\n.*\n2026-05-06 +-99.00 +Kortköp Biltema +struck\n"
                               r"2026-05-11 +250.00 +Swish +todo")
        early = self.json("BankReconciliation", "bank", "reconcile", "1930", "--date", "2026-05-04")
        self.assertEqual([each["state"] for each in early["bank_only"]], ["later"], early)
        where = os.path.join(self.host.directory, "bank.pdf")
        code, _, error = self.gcse("bank", "reconcile", "1930", "--pdf", "--output", where)
        if self.host.get("/api/v1/server").json["pdf"]:
            self.assertEqual(code, 0, error)
            with open(where, "rb") as written:
                self.assertEqual(written.read(5), b"%PDF-")
        else:
            self.assertEqual(code, 6)
        self.assertEqual(self.gcse("bank", "reconcile", "1930", "--date", "soon")[0], 1)
        self.assertEqual(self.ok("verify").count("issue"), 0)


class TheVat(Cli):
    def test_vat_from_the_boxes_to_the_file(self):
        self.add_accounts()
        for number, name, kind in (("2611", "Utgående moms 25 %", "liability"), ("2641", "Ingående moms", "asset"),
                                   ("2650", "Momsredovisning", "liability"), ("3740", "Öresutjämning", "income")):
            self.ok("account", "add", "--number", number, "--name", name, "--type", kind)
        self.assertIn("There are no VAT periods", self.ok("vat", "periods"))
        suggested = self.ok("vat", "suggest")
        self.assertIn("2611", suggested)
        self.assertEqual(self.gcse("vat", "suggest", "--accept")[0], 2)
        self.assertIn("1 accounts changed.", self.ok("vat", "suggest", "--accept", "2611"))
        self.ok("vat", "suggest", "--accept", "--all")
        self.assertIn("suggest.", self.ok("vat", "suggest"))
        shown = self.json("Account", "account", "set", "3001", "--reporting-code", "7410")
        self.assertEqual((shown["vat_box"], shown["reporting_code"]), ("05", "7410"))
        self.assertRegex(self.ok("account", "show", "3001"), r"Reporting code: +7410")
        company = self.json("Company", "company", "set", "--vat-period", "quarter", "--vat-start", "2026-01-01",
                            "--organisation-number", "556111-1111", "--vat-settlement-account", "2650")
        self.assertEqual(company["vat_period"], "quarter")

        self.ok("voucher", "add", "--date", "2026-01-10", "--text", "Faktura", "1930:1250.50", "3001:-1000.40",
                "2611:-250.10")
        self.ok("voucher", "add", "--date", "2026-03-10", "--text", "Hyra", "5010:400", "2641:100", "1930:-500")
        self.assertIn("202603", self.ok("vat", "periods"))
        report = self.ok("vat", "report", "202603")
        self.assertIn("1000.40", report)
        self.assertIn("(preliminary, 2)", report)
        self.assertNotIn("filing", self.json("VatReport", "vat", "report", "202603", "--posted"))
        draft = self.ok("vat", "file", "202603", "--output", "-")
        self.assertIn("<Period>202603</Period>", draft)
        self.assertIn("<MomsBetala>150</MomsBetala>", draft)
        # Nobody to ask, and --yes was not given.
        self.assertEqual(self.gcse("vat", "return", "202603")[0], 2)
        made = self.ok("vat", "return", "202603", "--yes")
        self.assertIn("Return 1 made; 3 vouchers posted.", made)
        self.assertIn("signed at Skatteverket", made)
        where = os.path.join(self.host.directory, "moms.xml")
        self.ok("vat", "file", "202603", "--return", "1", "--output", where)
        with open(where, encoding="iso-8859-1") as file:
            self.assertEqual(file.read(), draft)
        code, _, error = self.gcse("vat", "return", "202603", "--yes")
        self.assertEqual(code, 5)
        self.assertIn("vat.unchanged", error)
        self.assertEqual(self.gcse("vat", "report", "209912")[0], 1)
        # What is found later belongs to the period all the same.
        late = self.json("Voucher", "voucher", "add", "--date", "2026-04-02", "--vat-period", "202603",
                         "1930:125", "3001:-100", "2611:-25")
        self.assertEqual(late["vat_period"], "202603")
        self.assertRegex(self.ok("voucher", "show", late["id"]), r"VAT period: +202603")
        self.assertIn("changed", self.ok("vat", "periods"))


class TheTaxForms(Cli):
    def test_the_rows_of_a_year_and_their_files(self):
        self.add_accounts()
        self.ok("company", "set", "--organisation-number", "556000-0175")
        self.ok("invoicing", "set", "address.street=Storgatan 1", "address.postal_code=111 22",
                "address.city=Stockholm")
        self.assertIn("no fiscal years", self.ok("sru", "years"))
        self.ok("year", "add", "2025-01-01", "2025-12-31")
        self.ok("voucher", "add", "--date", "2025-03-01", "--text", "Faktura", "1930:1000.50", "3001:-1000.50")
        self.ok("voucher", "add", "--date", "2025-04-01", "--text", "Hyra", "5010:400.25", "1930:-400.25")

        # The codes that the numbers of the accounts suggest.
        suggested = self.ok("sru", "suggest")
        self.assertRegex(suggested, r"1930 +Företagskonto +7281")
        self.assertRegex(suggested, r"8999 +Årets resultat +7450/7550")
        self.assertEqual(self.gcse("sru", "suggest", "--accept")[0], 2)
        self.assertIn("1 accounts changed.", self.ok("sru", "suggest", "--accept", "1930"))
        self.assertIn("4 accounts changed.", self.ok("sru", "suggest", "--accept", "--all"))
        self.assertIn("suggest.", self.ok("sru", "suggest"))
        self.assertIn("nothing to accept", self.ok("sru", "suggest", "--accept", "--all"))

        # The rows, which cannot be filed before the year is posted.
        shown = self.ok("sru", "show", "2025")
        self.assertIn("INK2R 2025P4, 2025-01-01 to 2025-12-31, open", shown)
        self.assertRegex(shown, r"7281 +2\.26 .* 600\b")
        self.assertRegex(shown, r"1930 Företagskonto +600\.25")
        self.assertRegex(shown, r"7513 +\S+ +- .* 400\b")
        self.assertIn("Stops: ", shown)
        self.assertIn("sru.year-not-posted", shown)
        code, _, error = self.gcse("sru", "make", "2025", "--yes")
        self.assertEqual(code, 5)
        self.assertIn("sru.stopped", error)
        self.ok("lock", "run", "2025-12-31", "--yes")
        rows = self.json("SruStatement", "sru", "show", "2025")
        self.assertEqual((rows["state"], rows["stopped"], rows["result"]), ("open", False, "600.25"))
        self.assertEqual(self.gcse("sru", "show", "2031")[0], 1)

        # Nobody to ask, and --yes was not given.
        self.assertEqual(self.gcse("sru", "make", "2025")[0], 2)
        made = self.ok("sru", "make", "2025", "--yes")
        self.assertIn("Files 1 made.", made)
        self.assertIn("uploaded at Skatteverket", made)
        self.assertRegex(self.ok("sru", "years"), r"2025 +2025-01-01 +2025-12-31 +INK2R 2025P4 +filed")
        code, _, error = self.gcse("sru", "make", "2025", "--yes")
        self.assertEqual(code, 5)
        self.assertIn("sru.unchanged", error)

        # The two files, with the names that Skatteverket asks for.
        where = os.path.join(self.host.directory, "sru")
        os.mkdir(where)
        self.ok("sru", "files", "1", "--output", where)
        with open(os.path.join(where, "BLANKETTER.SRU"), encoding="iso-8859-1", newline="") as file:
            blocks = file.read()
        self.assertTrue(blocks.startswith("#BLANKETT INK2R-2025P4\r\n#IDENTITET 165560000175 "), blocks)
        self.assertIn("\r\n#UPPGIFT 7281 600\r\n", blocks)
        with open(os.path.join(where, "INFO.SRU"), encoding="iso-8859-1", newline="") as file:
            self.assertIn("\r\n#ORGNR 165560000175\r\n", file.read())
        # They are for this user alone, and what is there is not written over.
        for name in ("INFO.SRU", "BLANKETTER.SRU"):
            self.assertEqual(os.stat(os.path.join(where, name)).st_mode & 0o777, 0o600)
        self.assertEqual(self.gcse("sru", "files", "1", "--output", where)[0], 2)
        # Both or none.
        os.remove(os.path.join(where, "INFO.SRU"))
        self.assertEqual(self.gcse("sru", "files", "1", "--output", where)[0], 2)
        self.assertFalse(os.path.exists(os.path.join(where, "INFO.SRU")))
        self.assertEqual(self.gcse("sru", "files", "2", "--output", where)[0], 1)
        self.assertEqual(self.gcse("sru", "files", "1")[0], 2)

        paper = os.path.join(self.host.directory, "sru.pdf")
        code, _, error = self.gcse("sru", "show", "2025", "--pdf", "--output", paper)
        if self.host.get("/api/v1/server").json["pdf"]:
            self.assertEqual(code, 0, error)
            with open(paper, "rb") as written:
                self.assertEqual(written.read(5), b"%PDF-")
        else:
            self.assertEqual(code, 6)
        self.assertEqual(self.ok("verify").count("issue"), 0)


class TheSystemDocumentation(Cli):
    def test_the_system_documentation_is_shown_noted_and_kept(self):
        self.add_accounts()
        shown = self.ok("documentation", "show")
        # The chart of accounts is in it, and the program that keeps the books.
        self.assertRegex(shown, r"1930 +Företagskonto")
        self.assertIn("GnuCash SE", shown)
        self.assertRegex(shown, r"(?m)^1\. \S")
        self.assertRegex(shown, r"(?m)^11\. \S")
        self.assertIn("No version has been kept.", shown)
        self.assertIn("No version", self.ok("documentation", "versions"))
        self.assertEqual(self.gcse("documentation", "show", "1")[0], 1)
        whole = self.json("SystemDocumentation", "documentation", "show")
        self.assertTrue(whole["changed"])
        self.assertEqual(len(whole["document"]["sections"]), 11)

        # The company's own words.
        self.assertIn("Nothing is written there.", self.ok("documentation", "note", "archive"))
        self.assertIn("written", self.ok("documentation", "note", "archive", "Kopior i kassaskåpet."))
        self.assertIn("written", self.ok("documentation", "note", "other-systems", "--stdin",
                                         stdin="Lönerna görs i ett annat program.\nDe bokförs varje månad.\n"))
        self.assertEqual(self.ok("documentation", "note", "archive"), "Kopior i kassaskåpet.\n")
        self.assertEqual(self.ok("documentation", "note", "other-systems"),
                         "Lönerna görs i ett annat program.\nDe bokförs varje månad.\n")
        noted = self.ok("documentation", "show")
        self.assertIn("Kopior i kassaskåpet.", noted)
        self.assertIn("De bokförs varje månad.", noted)
        # Names that there are not, and words that a note cannot hold.
        self.assertEqual(self.gcse("documentation", "note", "backups", "x")[0], 2)
        self.assertEqual(self.gcse("documentation", "note")[0], 2)
        self.assertEqual(self.gcse("documentation", "note", "other", "a", "b")[0], 2)
        code, _, error = self.gcse("documentation", "note", "other", "a" * 4001)
        self.assertEqual(code, 1)
        self.assertIn("system-documentation.note-too-long", error)

        # A version is kept, and is not kept again while nothing has changed.
        self.assertEqual(self.ok("documentation", "keep"), "Kept as version 1.\n")
        code, _, error = self.gcse("documentation", "keep")
        self.assertEqual(code, 5)
        self.assertIn("system-documentation.unchanged", error)
        self.assertRegex(self.ok("documentation", "versions"), r"(?m)^ +1 +\S+ +\S+ +request ")
        self.assertIn("It is what was kept as version 1, kept ", self.ok("documentation", "show"))

        # The books change; the version says what it said.
        self.ok("account", "add", "--number", "6570", "--name", "Bankkostnader", "--type", "expense")
        now = self.ok("documentation", "show")
        self.assertIn("Bankkostnader", now)
        self.assertIn("It has changed since version 1, ", now)
        first = self.ok("documentation", "show", "1")
        self.assertNotIn("Bankkostnader", first)
        self.assertIn("Kopior i kassaskåpet.", first)
        self.assertRegex(first, r"This is version 1, kept \S+ by \S+ on request\.")
        kept = self.json("SystemDocumentationKept", "documentation", "show", "1")
        self.assertEqual((kept["number"], kept["reason"]), (1, "request"))
        self.assertEqual(self.ok("documentation", "keep"), "Kept as version 2.\n")
        versions = self.json("", "documentation", "versions")["items"]
        self.assertEqual([version["number"] for version in versions], [2, 1])

        # Posting keeps a version only when none has been kept; the closing
        # of a year keeps what has changed since.
        self.ok("year", "add", "2025-01-01", "2025-12-31")
        self.ok("voucher", "add", "--date", "2025-03-01", "--text", "Hyra", "5010:400", "1930:-400")
        self.ok("lock", "run", "2025-03-31", "--yes")
        versions = self.json("", "documentation", "versions")["items"]
        self.assertEqual([(version["number"], version["reason"]) for version in versions],
                         [(2, "request"), (1, "request")])
        self.ok("account", "add", "--number", "6990", "--name", "Övriga kostnader", "--type", "expense")
        self.ok("year", "close", "2025", "--yes")
        versions = self.json("", "documentation", "versions")["items"]
        self.assertEqual([(version["number"], version["reason"]) for version in versions][0],
                         (3, "year-closed"))

        paper = os.path.join(self.host.directory, "documentation.pdf")
        for arguments in (("documentation", "show"), ("documentation", "show", "1")):
            if os.path.exists(paper):
                os.remove(paper)
            code, _, error = self.gcse(*arguments, "--pdf", "--output", paper)
            if self.host.get("/api/v1/server").json["pdf"]:
                self.assertEqual(code, 0, error)
                with open(paper, "rb") as written:
                    self.assertEqual(written.read(5), b"%PDF-")
            else:
                self.assertEqual(code, 6)
        self.assertEqual(self.gcse("documentation", "show", "--output", paper)[0], 2)
        self.assertEqual(self.gcse("documentation", "keep", "now")[0], 2)
        self.assertEqual(self.ok("verify").count("issue"), 0)


class TheBooks(Cli):
    def test_a_year_of_bookkeeping(self):
        # The server and the company.
        info = self.ok("server", "info")
        self.assertIn("GnuCash SE", info)
        self.assertIn("AGPL-3.0-or-later", info)
        self.assertIn("State:   ok", info)
        self.assertIn("Testbolaget AB", self.ok("company", "show"))
        company = self.json("Company", "company", "set", "--name", "Kommandobolaget AB", "--deferral", "quarter")
        self.assertEqual(company["name"], "Kommandobolaget AB")
        self.assertEqual(self.json("Company", "company", "show")["deferral"], "quarter")
        self.assertEqual(company["legal_form"], "limited-company")
        self.assertRegex(self.ok("company", "show"), r"Legal form:\s+limited-company")
        self.assertEqual(self.json("Company", "company", "set", "--legal-form", "sole-trader")["legal_form"],
                         "sole-trader")
        self.assertEqual(self.json("Company", "company", "set", "--legal-form", "limited-company")["legal_form"],
                         "limited-company")

        self.assertIn("Series B added.", self.ok("series", "add", "B", "--description", "Bank", "--continuous"))
        series = self.json("SeriesList", "series", "list")
        self.assertEqual([one["code"] for one in series["items"]], ["A", "B"])
        self.assertIn("continuous", self.ok("series", "list"))

        # The chart of accounts, by number.
        self.add_accounts()
        heading = self.json("Account", "account", "add", "--number", "19", "--name", "Kassa och bank",
                            "--type", "asset", "--placeholder")
        self.assertTrue(heading["placeholder"])
        euro = self.json("Account", "account", "add", "--number", "1940", "--name", "Eurokonto", "--type", "bank",
                         "--currency", "EUR", "--parent", "19")
        self.assertEqual(euro["parent"], heading["id"])
        listing = self.ok("account", "list")
        self.assertIn("1930    Företagskonto   bank", listing)
        self.assertIn("heading", listing)
        self.assertLess(listing.index("1930"), listing.index("5010"))
        shown = self.ok("account", "show", "1940")
        self.assertIn("Under:    19 Kassa och bank", shown)
        changed = self.json("Account", "account", "set", "1940", "--name", "Valutakonto", "--hidden=yes")
        self.assertEqual((changed["name"], changed["hidden"]), ("Valutakonto", True))
        self.assertFalse(self.json("Account", "account", "set", "1940", "--hidden=no")["hidden"])
        self.ok("account", "add", "--number", "1999", "--name", "Tillfälligt", "--type", "asset")
        self.assertIn("Account 1999 removed.", self.ok("account", "rm", "1999"))
        self.assertEqual(len(self.json("AccountList", "account", "list")["items"]), 7)

        # Vouchers.
        made = self.ok("voucher", "add", "--date", "2025-01-15", "--text", "Hyra januari",
                       "5010:12000", "1930:-12000")
        self.assertIn("Voucher: not posted", made)
        self.assertIn("5010     Lokalhyra      12000.00", made)
        first = self.json("Voucher", "voucher", "add", "--date", "2025-01-20", "--text", "Försäljning",
                          "--series", "B", "1930:2500,50", "3001:-2500,50")
        self.assertEqual(first["lines"][0]["amount"], "2500.50")
        foreign = self.json("Voucher", "voucher", "add", "--date", "2025-01-25", "--text", "Växling",
                            "1940:1150@100", "1930:-1150")
        self.assertEqual(foreign["lines"][0]["foreign_amount"], "100.00")
        whole = {"date": "2025-02-10", "text": "Från fil",
                 "lines": [{"account": first["lines"][0]["account"], "amount": "10.00"},
                           {"account": first["lines"][1]["account"], "amount": "-10.00"}]}
        draft = self.json("Voucher", "voucher", "add", "--stdin", stdin=json.dumps(whole))
        self.assertEqual(draft["text"], "Från fil")

        # Changed and removed from the version that is there: gcse
        # reads it and names it itself.
        replaced = self.json("Voucher", "voucher", "set", draft["id"], "--date", "2025-02-11",
                             "--text", "Ändrad", "5010:20", "1930:-20")
        self.assertEqual((replaced["date"], replaced["id"]), ("2025-02-11", draft["id"]))
        self.assertIn("Ändrad", self.ok("voucher", "show", draft["id"]))
        self.assertIn("Voucher removed.", self.ok("voucher", "rm", draft["id"]))

        listing = self.ok("voucher", "list")
        self.assertEqual(len(listing.splitlines()), 4)
        self.assertIn("2025-01-15  -        12000.00  Hyra januari", listing)
        self.assertEqual(len(self.json("VoucherPage", "voucher", "list", "--account", "3001")["items"]), 1)
        self.assertEqual(len(self.json("VoucherPage", "voucher", "list", "--from", "2025-01-16",
                                       "--to", "2025-01-31", "--posted=no")["items"]), 2)
        paged = self.ok("voucher", "list", "--limit", "2")
        self.assertIn("There are more", paged)
        self.assertEqual(len(self.ok("voucher", "list", "--limit", "2", "--all").splitlines()), 4)

        # Posting: shown, asked about, done.
        self.assertIn("nothing is posted", self.ok("lock", "status"))
        plan = self.ok("lock", "plan", "2025-01-31")
        self.assertIn("Through 2025-01-31: 3 vouchers to post.", plan)
        self.assertEqual(self.json("LockPlan", "lock", "plan", "2025-01-31")["total"], 3)
        code, out, error = self.gcse("lock", "run", "2025-01-31")
        self.assertEqual(code, 2)
        self.assertIn("--yes", error)
        code, out, error = self.gcse("lock", "run", "2025-01-31", stdin="n\n")
        self.assertEqual(code, 2)  # Not a terminal: nobody to ask.
        self.assertIn("3 vouchers posted through 2025-01-31.", self.ok("lock", "run", "2025-01-31", "--yes"))
        self.assertEqual(self.json("LockStatus", "lock", "status")["lock_date"], "2025-01-31")
        self.assertIn("A 1", self.ok("voucher", "list", "--posted"))

        # What is posted is corrected.
        posted = self.json("VoucherPage", "voucher", "list", "--series", "A", "--posted")["items"][0]
        code, out, error = self.gcse("voucher", "rm", posted["id"])
        self.assertEqual(code, 5)
        self.assertIn("voucher.posted", error)
        corrected = self.ok("voucher", "correct", posted["id"], "--date", "2025-02-01",
                            "--reason", "Fel belopp", "--replace")
        self.assertIn("Reason:   Fel belopp", corrected)
        self.assertIn("A copy to put right:", corrected)
        other = self.json("VoucherPage", "voucher", "list", "--series", "B", "--posted")["items"][0]
        correction = self.json("Correction", "voucher", "correct", other["id"], "--date", "2025-02-01",
                               "--reason", "Fel dag")
        self.assertEqual(correction["correction"]["corrects"], other["id"])

        # The fiscal year.
        self.assertIn("Fiscal year 2025 (2025-01-01 to 2025-12-31) added.",
                      self.ok("year", "add", "2025-01-01", "2025-12-31"))
        result = self.json("Voucher", "year", "result", "2025", "--result-account", "8999",
                           "--equity-account", "2099")
        self.assertEqual(result["date"], "2025-12-31")
        code, _, error = self.gcse("year", "close", "2025")
        self.assertEqual(code, 2)
        self.assertIn("Fiscal year 2025 closed", self.ok("year", "close", "2025", "--yes"))
        years = self.ok("year", "list")
        self.assertIn("2025  2025-01-01  2025-12-31  closed", years)
        self.assertTrue(self.json("FiscalYearList", "year", "list")["items"])

        # The history, the check and the reports.
        history = self.ok("history", "--limit", "3")
        self.assertIn("There is more", history)
        self.assertEqual(len(history.splitlines()), 5)
        self.assertGreater(len(self.ok("history", "--all").splitlines()), 10)
        self.assertEqual(len(self.json("HistoryPage", "history", "--limit", "2")["items"]), 2)
        self.assertEqual(self.ok("verify"), "The books are in order.\n")
        self.assertEqual(self.json("VerifyResult", "verify"), {"issues": []})
        balance = self.ok("report", "trial-balance", "2025-01-01", "2025-12-31")
        self.assertIn("Trial balance 2025-01-01 to 2025-12-31, SEK", balance)
        self.assertIn("1930", balance)
        self.json("TrialBalance", "report", "trial-balance", "2025-01-01", "2025-12-31")
        ledger = self.ok("report", "ledger", "1930", "2025-01-01", "2025-12-31")
        self.assertIn("1930 Företagskonto, 2025-01-01 to 2025-12-31", ledger)
        self.assertIn("Opening balance", ledger)
        self.assertIn("Closing balance", ledger)
        self.json("Ledger", "report", "ledger", "1930", "2025-01-01", "2025-12-31")
        year = ("2025-01-01", "2025-12-31")
        general = self.ok("report", "general-ledger", *year)
        self.assertIn("General ledger 2025-01-01 to 2025-12-31, SEK", general)
        self.assertIn("\n1930 Företagskonto\n", general)
        self.assertIn("\n5010 Lokalhyra\n", general)
        self.assertEqual(general.count("Opening balance"), general.count("Closing balance"))
        self.assertTrue(self.json("GeneralLedger", "report", "general-ledger", *year, "--posted")["accounts"])
        statement = self.ok("report", "balance", *year)
        self.assertIn("Balance report 2025-01-01 to 2025-12-31, SEK", statement)
        self.assertRegex(statement, r"\n +Opening +Period +Closing\n")
        self.assertRegex(statement, r"\n *1930 Företagskonto +")
        self.assertIn("Closing the year before", self.ok("report", "balance", *year, "--compare"))
        self.assertEqual(self.json("Report", "report", "balance", *year, "--layout", "by-type")["layout"], "by-type")
        result = self.ok("report", "result", *year)
        self.assertIn("Result report 2025-01-01 to 2025-12-31, SEK", result)
        self.assertRegex(result, r"\n +Period +Year\n")
        self.assertTrue(self.json("Report", "report", "result", *year, "--posted")["posted_only"])
        journal = self.ok("report", "journal")
        self.assertRegex(journal, r"^Entered +Date +Voucher +Amount +Text +Id\n")
        self.assertEqual(len(journal.splitlines()), 1 + len(self.json("VoucherPage", "report", "journal")["items"]))
        self.assertEqual(len(self.ok("report", "journal", "--to", "2024-12-31").splitlines()), 1)
        self.assertTrue(all(one["posted"] for one in self.json("VoucherPage", "report", "journal", "--posted")["items"]))

    def test_the_reports_as_pdf(self):
        self.add_accounts()
        self.ok("voucher", "add", "--date", "2026-01-15", "--text", "Hyra", "5010:12000", "1930:-12000")
        made = self.host.get("/api/v1/server").json["pdf"]
        if not made and os.environ.get("GCSE_REQUIRE_PDF"):
            self.fail("the server makes no PDFs, and here it has to (GCSE_REQUIRE_PDF)")
        year = ("2026-01-01", "2026-12-31")
        reports = (
            ("report", "balance", *year),
            ("report", "result", *year, "--compare"),
            ("report", "trial-balance", *year, "--posted"),
            ("report", "ledger", "1930", *year),
            ("report", "general-ledger", *year),
            ("report", "journal", "--from", "2026-01-01"),
            ("voucher", "list", "--series", "A"),
        )
        for number, report in enumerate(reports):
            where = os.path.join(self.host.directory, f"report-{number}.pdf")
            code, out, error = self.gcse(*report, "--pdf", "--output", where, "--language", "en")
            if not made:
                # The server's own words, and nothing is written.
                self.assertEqual(code, 6, report)
                self.assertIn("pdf.unavailable", error)
                self.assertFalse(os.path.exists(where))
                continue
            self.assertEqual((code, out, error), (0, f"Written to {where}.\n", ""), report)
            with open(where, "rb") as file:
                self.assertEqual(file.read(8), b"%PDF-1.7", report)
            # Nothing that is there is written over.
            self.assertEqual(self.gcse(*report, "--pdf", "--output", where)[0], 2, report)
        if made:
            # To standard out, as it is.
            done = subprocess.run([GCSE, "report", "trial-balance", *year, "--pdf", "--output", "-"],
                                  env=self.environment, capture_output=True, timeout=120, stdin=subprocess.DEVNULL)
            self.assertEqual((done.returncode, done.stdout[:5], done.stderr), (0, b"%PDF-", b""))
        # What the server refuses is said as for anything else.
        code, _, error = self.gcse("voucher", "list", "--limit", "5", "--pdf", "--output", "-")
        self.assertEqual(code, 1)
        self.assertIn("request.invalid, limit", error)
        # Wrong use: nothing is sent.
        for arguments in (
            ("report", "balance", *year, "--pdf"),
            ("report", "balance", *year, "--output", "x.pdf"),
            ("report", "balance", *year, "--language", "en"),
            ("report", "journal", "--pdf", "--output", "x.pdf", "--json"),
            ("report", "journal", "2026-01-01"),
            ("report", "general-ledger", "2026-01-01"),
        ):
            code, out, error = self.gcse(*arguments)
            self.assertEqual((code, out), (2, ""), arguments)
            self.assertTrue(error.startswith("gcse: "), arguments)

    def test_a_chart_of_accounts_from_a_template(self):
        listing = self.ok("chart", "list")
        self.assertRegex(listing, r"bas-2026-ab-k2 +BAS 2026")
        self.assertEqual([one["id"] for one in self.json("ChartTemplateList", "chart", "list")["items"]],
                         ["bas-2026-ab-k2", "bas-2026-ef", "bas-2026", "bas-2019-k2", "bas-2019-k1"])
        code, _, error = self.gcse("chart", "load", "bas-1976")
        self.assertEqual(code, 1)
        self.assertIn("chart.template-unknown", error)
        self.assertEqual(self.gcse("chart", "load")[0], 2)
        # The whole of BAS has one number twice: it is read once, and said.
        loaded = self.ok("chart", "load", "bas-2026")
        self.assertIn("1353 accounts read from bas-2026.", loaded)
        self.assertIn("Not read, as their numbers were already used: 2087.", loaded)
        self.assertEqual(len(self.json("AccountList", "account", "list")["items"]), 1353)
        self.assertIn("1930", self.ok("account", "show", "1930"))
        # A company that has accounts keeps them.
        code, _, error = self.gcse("chart", "load", "bas-2026-ef")
        self.assertEqual(code, 5)
        self.assertIn("chart.not-empty", error)
        self.ok("voucher", "add", "--date", "2026-01-15", "--text", "Hyra", "5010:12000", "1930:-12000")

    def test_the_chart_is_changed_to_another_edition(self):
        self.ok("chart", "load", "bas-2019-k2")
        self.ok("voucher", "add", "--date", "2026-03-01", "--text", "Kortfordran", "1580:250", "1930:-250")
        self.ok("voucher", "add", "--date", "2026-04-01", "--text", "Arvode", "6410:100", "1930:-100")
        # What it would do: nothing is changed by looking.
        self.assertEqual(self.gcse("chart", "plan")[0], 2)
        self.assertEqual(self.gcse("chart", "plan", "bas-2026-ab-k2")[0], 2)
        code, _, error = self.gcse("chart", "plan", "bas-2026-ab-k2", "--from", "2027-03-01")
        self.assertEqual(code, 1)
        self.assertIn("chart-edition.day-invalid", error)
        code, _, error = self.gcse("chart", "plan", "bas-2019-k1", "--from", "2027-01-01")
        self.assertEqual(code, 1)
        self.assertIn("chart.template-unknown", error)
        shown = self.ok("chart", "plan", "bas-2026-ab-k2", "--from", "2027-01-01")
        self.assertIn("The chart of accounts bas-2026-ab-k2 from 2027-01-01.", shown)
        self.assertIn("No longer in the chart:", shown)
        self.assertRegex(shown, r"1580 .* kept +250\.00 +1686")
        self.assertRegex(shown, r"6410 .* kept +7240")
        plan = self.json("ChartEditionPlan", "chart", "plan", "bas-2026-ab-k2", "--from", "2027-01-01")
        self.assertTrue(plan["from_known"])
        accounts = len(self.json("AccountList", "account", "list")["items"])

        # Nobody to ask, and no --yes: nothing is done.
        self.assertEqual(self.gcse("chart", "change", "bas-2026-ab-k2", "--from", "2027-01-01")[0], 2)
        # A choice that the plan does not have.
        code, _, error = self.gcse("chart", "change", "bas-2026-ab-k2", "--from", "2027-01-01", "--yes", "1580=7240")
        self.assertEqual(code, 1)
        self.assertIn("chart-edition.replacement-invalid", error)
        self.assertEqual(len(self.json("AccountList", "account", "list")["items"]), accounts)

        # With what the server suggests and is certain of, one name, and one replacement said.
        done = self.ok("chart", "change", "bas-2026-ab-k2", "--from", "2027-01-01", "--yes", "--suggested",
                       "1930", "6410=7240")
        self.assertRegex(done, r"The chart of accounts is bas-2026-ab-k2 from 2027-01-01: \d+ accounts added, ")
        self.assertIn(" hidden, 2 marked as no longer in the chart and 0 in it again.", done)
        self.assertIn("Balances were moved by a voucher on that day.", done)
        self.assertEqual(len(self.json("AccountList", "account", "list")["items"]), accounts + len(plan["added"]))
        company = self.json("Company", "company", "show")
        self.assertEqual(company["chart_editions"], [{"from": "2027-01-01", "chart_template": "bas-2026-ab-k2"}])
        # Done once.
        code, _, error = self.gcse("chart", "change", "bas-2026-ab-k2", "--from", "2027-01-01", "--yes")
        self.assertEqual(code, 5)
        self.assertIn("chart-edition.day-before-edition", error)

    def test_voucher_templates(self):
        self.add_accounts()
        made = self.ok("template", "add", "Hyra", "--text", "Lokalhyra", "5010:100%", "1930:=")
        self.assertIn("Name: Hyra", made)
        self.assertIn("Text: Lokalhyra", made)
        self.assertRegex(made, r"5010 +Lokalhyra +100%")
        self.assertRegex(made, r"1930 +Företagskonto +=")
        vat = self.json("VoucherTemplate", "template", "add", "Inköp 25 %", "--series", "A",
                        "1930:-100%", "5010:12,5%", "3001:-250", "8999:=")
        self.assertEqual([(line["share"], line.get("side"), line.get("value")) for line in vat["lines"]],
                         [("percent", "credit", "100"), ("percent", "debit", "12.5"),
                          ("amount", "credit", "250.00"), ("rest", None, None)])
        listing = self.ok("template", "list")
        self.assertRegex(listing, r"Hyra +5010:100% 1930:=")
        self.assertRegex(listing, r"Inköp 25 % +A +1930:-100% 5010:12.5% 3001:-250.00 8999:=")
        self.assertLess(listing.index("Hyra"), listing.index("Inköp"))
        self.assertEqual(len(self.json("VoucherTemplateList", "template", "list")["items"]), 2)
        self.assertIn("Series: A", self.ok("template", "show", "Inköp 25 %"))
        self.assertEqual(self.json("VoucherTemplate", "template", "show", vat["id"])["name"], "Inköp 25 %")
        whole = {"name": "Från fil", "lines": [{"account": vat["lines"][0]["account"], "share": "rest"},
                                               {"account": vat["lines"][1]["account"], "share": "amount",
                                                "side": "debit", "value": "10"}]}
        self.assertEqual(self.json("VoucherTemplate", "template", "add", "--stdin", stdin=json.dumps(whole))["name"],
                         "Från fil")

        # Wrong use, refused by the server, and what the books do not allow.
        for arguments in (("template", "add"), ("template", "add", "Fel"), ("template", "add", "Fel", "5010"),
                          ("template", "show"), ("template", "rm", "Hyra", "Fel")):
            self.assertEqual(self.gcse(*arguments)[0], 2, arguments)
        code, _, error = self.gcse("template", "add", "Fel", "5010:100%", "1930:-50%")
        self.assertEqual(code, 1)
        self.assertIn("(template.rest-line, lines)", error)
        code, _, error = self.gcse("template", "add", "HYRA", "5010:100%", "1930:=")
        self.assertEqual(code, 5)
        self.assertIn("template.name-taken", error)
        code, _, error = self.gcse("account", "rm", "5010")
        self.assertEqual(code, 5)
        self.assertIn("account.in-template", error)
        code, _, error = self.gcse("template", "show", "Saknas")
        self.assertEqual(code, 1)
        self.assertIn("There is no template Saknas.", error)

        self.assertIn("Template Hyra removed.", self.ok("template", "rm", "Hyra"))
        self.assertEqual(len(self.json("VoucherTemplateList", "template", "list")["items"]), 2)
        self.assertIn("template", self.gcse("--help")[1])

    def test_refusals_and_how_it_ends(self):
        self.add_accounts()
        # Wrong use: nothing is sent.
        for arguments in (
            (),
            ("fly",),
            ("voucher",),
            ("voucher", "fly"),
            ("account", "add", "--name", "X"),
            ("account", "show"),
            ("account", "show", "1930", "1940"),
            ("account", "set", "1930"),
            ("account", "set", "1930", "--hidden=maybe"),
            ("voucher", "add", "--date", "2026-01-15"),
            ("voucher", "add", "--date", "2026-01-15", "5010"),
            ("voucher", "add", "5010:1", "1930:-1"),
            ("voucher", "correct", "x", "--date", "2026-01-15"),
            ("report", "ledger", "1930"),
            ("company", "set"),
            ("--unknown", "company", "show"),
        ):
            code, out, error = self.gcse(*arguments)
            self.assertEqual(code, 2, arguments)
            self.assertEqual(out, "", arguments)
            self.assertTrue(error.startswith("gcse: "), arguments)
        self.assertEqual(self.gcse("--help")[0], 0)
        self.assertIn("voucher add", self.gcse("--help")[1])
        self.assertIn("gcse (GnuCash SE)", self.gcse("--version")[1])

        # Refused by the server: its own words, its code, and the field.
        code, out, error = self.gcse("voucher", "add", "--date", "2026-02-30", "5010:1", "1930:-1")
        self.assertEqual(code, 1)
        self.assertIn("(date.invalid, date)", error)
        code, out, error = self.gcse("voucher", "add", "--date", "2026-01-15", "5010:1", "1930:-2")
        self.assertEqual(code, 1)
        self.assertIn("voucher.unbalanced", error)
        code, out, error = self.gcse("voucher", "add", "--date", "2026-01-15", "5010:1", "4711:-1")
        self.assertEqual(code, 1)
        self.assertIn("There is no account 4711.", error)
        code, out, error = self.gcse("voucher", "show", "none")
        self.assertEqual(code, 1)
        self.assertIn("voucher.not-found", error)
        code, out, error = self.gcse("series", "add", "A")
        self.assertEqual(code, 5)
        self.assertIn("series.exists", error)
        # With --json the refusal is the server's answer too.
        code, out, error = self.gcse("--json", "series", "add", "A")
        self.assertEqual(code, 5)
        self.assertEqual(error, "")
        problem = json.loads(out)
        self.assertEqual((problem["status"], problem["code"]), (409, "series.exists"))
        code, out, error = self.gcse("--company", "another", "account", "list")
        self.assertEqual(code, 1)
        self.assertIn("company.not-found", error)

    def test_finding_the_server(self):
        token = self.host.token
        bare = {name: value for name, value in self.environment.items() if not name.startswith("GCSE_")}
        # Nothing says where the server is.
        code, _, error = self.gcse("company", "show", environment=bare)
        self.assertEqual(code, 2)
        self.assertIn("Which server?", error)
        # A flag, the environment, and the usual place.
        self.assertIn("Testbolaget", self.ok("--connection-file", self.host.connection_file, "company", "show",
                                             environment=bare))
        self.assertIn("Testbolaget", self.ok("company", "show",
                                             environment={**bare, "GCSE_SERVER": self.host.url, "GCSE_TOKEN": token}))
        runtime = os.path.join(self.host.directory, "runtime")
        os.makedirs(os.path.join(runtime, "gcse"))
        os.symlink(self.host.connection_file, os.path.join(runtime, "gcse", "connection.json"))
        self.assertIn("Testbolaget", self.ok("company", "show", environment={**bare, "XDG_RUNTIME_DIR": runtime}))
        self.assertIn("Testbolaget", self.ok("--company", self.host.company, "company", "show"))

        # Without the token, or with a wrong one: not logged in.
        code, _, error = self.gcse("--server", self.host.url, "company", "show", environment=bare)
        self.assertEqual(code, 4)
        self.assertIn("auth.required", error)
        code, _, error = self.gcse("company", "show",
                                   environment={**bare, "GCSE_SERVER": self.host.url, "GCSE_TOKEN": "0" * 64})
        self.assertEqual(code, 4)
        # The token never appears in what gcse writes.
        self.assertNotIn(token, self.ok("server", "info") + self.ok("--json", "server", "info"))

        # A server that is not there, and one on another machine.
        code, _, error = self.gcse("--server", "http://127.0.0.1:1", "company", "show", environment=bare)
        self.assertEqual(code, 3)
        self.assertIn("No contact with the server", error)
        code, _, error = self.gcse("--connection-file", "/nonexistent/connection.json", "company", "show")
        self.assertEqual(code, 3)
        for address in ("http://example.com:8080", "127.0.0.1:8080"):
            code, _, error = self.gcse("--server", address, "company", "show", environment=bare)
            self.assertEqual(code, 2, address)
        # With https the server is looked for, and is not there; a gcse that
        # was built without TLS says that it cannot.
        code, _, error = self.gcse("--server", "https://127.0.0.1:1", "company", "show", environment=bare)
        if "without TLS" in error:
            self.assertEqual(code, 2)
        else:
            self.assertEqual(code, 3)
            self.assertIn("No contact with the server", error)

    def test_open(self):
        # Without a web client to open, the server says so.
        code, _, error = self.gcse("open", "--print")
        self.assertEqual(code, 1)
        self.assertIn("session.unavailable", error)

        self.assertEqual(self.host.stop(), 0)
        self.host.make_web_root()
        self.host.start()
        # No screen here: the address is written, with how long it is good.
        code, out, error = self.gcse("open")
        self.assertEqual(code, 0, error)
        self.assertRegex(out, rf"^{self.host.url}/#code=[0-9a-f]{{64}}\n$")
        self.assertIn("300 seconds", error)
        # It logs a browser in, once.
        one_time = out.strip().split("#code=")[1]
        headers = {"Origin": self.host.url}
        made = self.host.request("POST", "/api/v1/session", body={"code": one_time}, headers=headers, login=False)
        self.assertEqual(made.status, 201, made)
        again = self.host.request("POST", "/api/v1/session", body={"code": one_time}, headers=headers, login=False)
        self.assertEqual(again.status, 401)
        opened = self.json("SessionCode", "open")
        self.assertEqual(opened["expires_in"], 300)
        self.assertEqual(self.gcse("open", "extra")[0], 2)

    def test_one_who_may_only_read(self):
        self.assertEqual(self.host.stop(), 0)
        self.host.start("--role", "reader")
        self.assertIn("Testbolaget", self.ok("company", "show"))
        code, _, error = self.gcse("account", "add", "--name", "Kassa", "--type", "cash")
        self.assertEqual(code, 4)
        self.assertIn("auth.forbidden", error)

    def test_events(self):
        self.add_accounts()
        listener = subprocess.Popen(
            [GCSE, "--json", "events", "--count", "2"],
            env=self.environment, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
        )
        try:
            # It listens once the server has one more stream; until
            # then a change could pass unheard, so wait for it to connect.
            import time
            for _ in range(100):
                if '"path":"' + self.host.base + '/events"' in self.host.read_log():
                    break
                time.sleep(0.05)
            self.ok("voucher", "add", "--date", "2026-01-15", "5010:1", "1930:-1")
            self.ok("series", "add", "C")
            out, error = listener.communicate(timeout=30)
        finally:
            listener.kill()
        self.assertEqual(listener.returncode, 0, error)
        events = [json.loads(line) for line in out.splitlines()]
        self.assertEqual(events[0], {"event": "change", "data": {"resources": ["vouchers"], "by": "local"}})
        self.assertEqual(events[1]["data"]["resources"], ["series", "history"])


class OverTheUnixSocket(Cli):
    arguments = ("--trust-headers",)

    def listen_address(self):
        return "unix:" + os.path.join(self.host.directory, "host.sock")

    def test_the_caller_says_who_it_is(self):
        server = "unix:" + self.host.socket_path
        self.environment.pop("GCSE_CONNECTION_FILE")
        self.assertIn("Testbolaget", self.ok("--server", server, "company", "show"))
        self.ok("--server", server, "--user", "anna", "--role", "accountant",
                "account", "add", "--number", "1910", "--name", "Kassa", "--type", "cash")
        history = self.ok("--server", server, "history", "--all")
        self.assertIn("anna", history)
        code, _, error = self.gcse("--server", server, "--role", "reader",
                                   "account", "add", "--name", "Bank", "--type", "bank")
        self.assertEqual(code, 4)
        code, _, error = self.gcse("--server", server, "--role", "root", "company", "show")
        self.assertEqual(code, 4)
        code, _, error = self.gcse("--server", "unix:/nonexistent/host.sock", "company", "show")
        self.assertEqual(code, 3)


if __name__ == "__main__":
    if len(sys.argv) < 4:
        print(__doc__, file=sys.stderr)
        sys.exit(2)
    GCSE, SERVER, DESCRIPTION = (os.path.abspath(sys.argv.pop(1)) for _ in range(3))
    unittest.main(verbosity=2)
