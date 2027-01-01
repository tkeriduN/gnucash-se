// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file gcse.cpp
 *  @brief gcse, the command line client of GnuCash SE. Everything it
 *  does, it does through the API of a book host; it knows nothing of
 *  the engine. Design: docs/design/08-book-host-and-api.md, section 5.
 */

#include <boost/asio/connect.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/local/stream_protocol.hpp>
#ifdef GCSE_WITH_TLS
#include <boost/asio/ssl.hpp>
#endif
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/json.hpp>
#include <boost/program_options.hpp>

#include <fcntl.h>
#include <spawn.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace bhttp = boost::beast::http;
namespace json = boost::json;
namespace po = boost::program_options;

namespace
{

/* How the process ends. */
enum Exit
{
    exit_ok = 0,
    exit_refused = 1,    /* The server said no: what was asked is wrong. */
    exit_usage = 2,
    exit_no_contact = 3,
    exit_not_allowed = 4, /* Not logged in, or not allowed to. */
    exit_conflict = 5,    /* The state of the books does not allow it. */
    exit_server = 6,
};

const char* usage_text {
    "gcse, the command line client of GnuCash SE.\n"
    "\n"
    "  gcse [--server ADDRESS] [--connection-file FILE] [--company ID] [--json]\n"
    "       NOUN VERB ...\n"
    "\n"
    "  login ADDRESS [--name NAME] [--ca-file FILE]\n"
    "  logout [ADDRESS]\n"
    "  server info\n"
    "  open [--print]\n"
    "  company show\n"
    "  company set [--name NAME] [--organisation-number NUMBER]\n"
    "              [--default-series CODE] [--deferral month|quarter]\n"
    "              [--legal-form limited-company|sole-trader]\n"
    "              [--vat-period none|month|quarter|year] [--vat-start DATE]\n"
    "              [--vat-above-40-million=yes|no]\n"
    "              [--vat-settlement-account ACCOUNT]\n"
    "              [--vat-rounding-account ACCOUNT]\n"
    "  series list\n"
    "  series add CODE [--description TEXT] [--continuous]\n"
    "  chart list\n"
    "  chart load ID\n"
    "  chart plan ID --from DATE\n"
    "  chart change ID --from DATE [--all-names] [--suggested] [--hide-own]\n"
    "               [ACCOUNT ...] [GONE=INSTEAD ...]\n"
    "  account list\n"
    "  account show ACCOUNT\n"
    "  account add --name NAME --type TYPE [--number NUMBER] [--currency CODE]\n"
    "              [--parent ACCOUNT] [--description TEXT] [--placeholder]\n"
    "              [--vat-box BOX] [--reporting-code CODE]\n"
    "  account set ACCOUNT [--name NAME] [--number NUMBER] [--type TYPE]\n"
    "              [--parent ACCOUNT] [--description TEXT]\n"
    "              [--placeholder=yes|no] [--hidden=yes|no]\n"
    "              [--vat-box BOX] [--reporting-code CODE]\n"
    "  account rm ACCOUNT\n"
    "  voucher list [--from DATE] [--to DATE] [--series CODE] [--posted=yes|no]\n"
    "               [--account ACCOUNT] [--limit N] [--all]\n"
    "  voucher show ID\n"
    "  voucher add --date DATE [--text TEXT] [--series CODE] [--vat-period PERIOD]\n"
    "              ACCOUNT:AMOUNT ...\n"
    "  voucher add --stdin            (a whole voucher as JSON on standard in)\n"
    "  voucher set ID --date DATE [--text TEXT] [--series CODE]\n"
    "              [--vat-period PERIOD] ACCOUNT:AMOUNT ...\n"
    "  voucher rm ID\n"
    "  voucher correct ID --date DATE --reason TEXT [--replace]\n"
    "                  [--vat-period PERIOD]\n"
    "  template list\n"
    "  template show TEMPLATE\n"
    "  template add NAME [--text TEXT] [--series CODE] ACCOUNT:SHARE ...\n"
    "  template add --stdin           (a whole template as JSON on standard in)\n"
    "  template rm TEMPLATE\n"
    "  document add FILE ... [--voucher ID] [--name NAME] [--note TEXT]\n"
    "  document list [--inbox] [--text TEXT] [--limit N] [--all]\n"
    "  document show DOCUMENT\n"
    "  document get DOCUMENT --output FILE   (- for standard out)\n"
    "  document set DOCUMENT [--name NAME] [--note TEXT]\n"
    "  document link DOCUMENT VOUCHER\n"
    "  document unlink DOCUMENT VOUCHER\n"
    "  document strike DOCUMENT VOUCHER --reason TEXT\n"
    "  document rm DOCUMENT\n"
    "  document check\n"
    "  lock status\n"
    "  lock plan DATE\n"
    "  lock run DATE [--yes]\n"
    "  year list\n"
    "  year add START END\n"
    "  year result KEY --result-account ACCOUNT --equity-account ACCOUNT\n"
    "                  [--text TEXT]\n"
    "  year close KEY [--yes]\n"
    "  history [--limit N] [--all]\n"
    "  verify\n"
    "  report balance FROM TO [--posted] [--compare] [--layout ID]\n"
    "  report result FROM TO [--posted] [--compare] [--layout ID]\n"
    "  report trial-balance FROM TO [--posted]\n"
    "  report ledger ACCOUNT FROM TO [--posted]\n"
    "  report general-ledger FROM TO [--posted]\n"
    "  report journal [--from DATE] [--to DATE] [--posted]\n"
    "  report receivables [--date DATE] [--customer CUSTOMER]\n"
    "  report payables [--date DATE] [--supplier SUPPLIER]\n"
    "  report eu-sales FROM TO\n"
    "  vat periods\n"
    "  vat report PERIOD [--posted]\n"
    "  vat file PERIOD --output FILE [--return N]   (- for standard out)\n"
    "  vat return PERIOD [--without-transfer] [--yes]\n"
    "  vat suggest [--accept ACCOUNT ... | --accept --all]\n"
    "  sru years\n"
    "  sru show YEAR [--pdf --output FILE [--language sv|en]]\n"
    "  sru suggest [--accept ACCOUNT ... | --accept --all]\n"
    "  sru make YEAR [--yes]\n"
    "  sru files FILING --output DIRECTORY\n"
    "  documentation show [VERSION] [--pdf --output FILE [--language sv|en]]\n"
    "  documentation versions\n"
    "  documentation keep\n"
    "  documentation note bookkeeping|archive|other-systems|other [TEXT | --stdin]\n"
    "  sie check FILE [CHOICE ...]\n"
    "  sie import FILE [CHOICE ...] [--confirmed] [--yes]\n"
    "  sie list\n"
    "  sie export YEAR [--type 1|2|3|4] [--preliminary] [--output FILE]\n"
    "  bank list\n"
    "  bank show BANK-ACCOUNT\n"
    "  bank add NAME ACCOUNT [bank=NAME] [number=NUMBER]\n"
    "  bank set BANK-ACCOUNT FIELD=VALUE ...\n"
    "  bank rm BANK-ACCOUNT\n"
    "  bank check BANK-ACCOUNT FILE [--layout COLUMNS]\n"
    "  bank import BANK-ACCOUNT FILE [--layout COLUMNS] [--confirmed] [--yes]\n"
    "  bank statements [--bank-account BANK-ACCOUNT] [--limit N] [--all]\n"
    "  bank lines [--bank-account BANK-ACCOUNT] [--statement N] [--from DATE]\n"
    "             [--to DATE] [--state todo|done|struck] [--text TEXT] [--newest]\n"
    "             [--suggest] [--limit N] [--all]\n"
    "  bank suggest LINE\n"
    "  bank accept LINE [NUMBER]\n"
    "  bank match LINE[:AMOUNT] ... --voucher ID\n"
    "  bank pay LINE[:AMOUNT] INVOICE[:AMOUNT] ... [--suppliers] [FIELD=VALUE ...]\n"
    "  bank strike LINE --reason TEXT\n"
    "  bank undo LINE|MATCH\n"
    "  bank reconcile BANK-ACCOUNT [--date DATE]\n"
    "                 [--pdf --output FILE [--language sv|en]]\n"
    "  customer list [--text TEXT] [--hidden] [--limit N] [--all]\n"
    "  customer show CUSTOMER\n"
    "  customer add NAME [FIELD=VALUE ...]\n"
    "  customer set CUSTOMER FIELD=VALUE ...\n"
    "  customer rm CUSTOMER\n"
    "  supplier list|show|add|set|rm  (as for a customer)\n"
    "  article list|show|add|set|rm   (as for a customer)\n"
    "  invoice list [--text TEXT] [--state draft|issued] [--customer CUSTOMER]\n"
    "               [--from DATE] [--to DATE] [--open] [--overdue] [--limit N]\n"
    "               [--all]\n"
    "  invoice show INVOICE\n"
    "  invoice add CUSTOMER [FIELD=VALUE ...] [line FIELD=VALUE ...] ...\n"
    "  invoice set INVOICE [FIELD=VALUE ...] [line FIELD=VALUE ...] ...\n"
    "  invoice rm INVOICE\n"
    "  invoice issue INVOICE [--yes]\n"
    "  invoice pdf INVOICE --output FILE\n"
    "  invoice credit INVOICE\n"
    "  invoice existing CUSTOMER FIELD=VALUE ...\n"
    "  invoice sent INVOICE [way=post|mail|other] [date=DATE]\n"
    "  reminder add INVOICE [FIELD=VALUE ...] [--check]\n"
    "  reminder show ID\n"
    "  reminder pdf ID --output FILE\n"
    "  reminder rm ID\n"
    "  house-work list\n"
    "  house-work claims\n"
    "  house-work claim rot|rut YEAR [INVOICE[:subcontractor,staffing] ...]\n"
    "                 [--name NAME]\n"
    "  house-work show ID\n"
    "  house-work file ID --output FILE\n"
    "  house-work rm ID\n"
    "  cash-closing show [DATE]\n"
    "  cash-closing add [DATE]\n"
    "  cash-closing rm DATE ID\n"
    "  supplier-invoice list [--text TEXT] [--supplier SUPPLIER] [--from DATE]\n"
    "                 [--to DATE] [--open] [--overdue] [--by-due] [--limit N]\n"
    "                 [--all]\n"
    "  supplier-invoice show SERIAL\n"
    "  supplier-invoice add SUPPLIER [FIELD=VALUE ...] [document=DOCUMENT ...]\n"
    "                 [line FIELD=VALUE ...] ... [--check]\n"
    "  supplier-invoice replace SERIAL [FIELD=VALUE ...] [line ...] ...\n"
    "  supplier-invoice rm SERIAL [--date DATE] [--reason TEXT] [--yes]\n"
    "  supplier-invoice existing SUPPLIER FIELD=VALUE ...\n"
    "  payment list [--customer CUSTOMER | --supplier SUPPLIER | --suppliers]\n"
    "               [--invoice INVOICE] [--from DATE] [--to DATE] [--limit N]\n"
    "               [--all]\n"
    "  payment show ID\n"
    "  payment add INVOICE[:AMOUNT] ... [FIELD=VALUE ...] [--suppliers]\n"
    "              [--check]\n"
    "  payment undo ID [--date DATE] [--reason TEXT] [--yes]\n"
    "  invoicing show\n"
    "  invoicing set FIELD=VALUE ...\n"
    "  invoicing logo FILE | invoicing logo --remove\n"
    "  invoicing rules\n"
    "  mail show [--server-account]\n"
    "  mail set --host HOST --from-address ADDRESS [--port N]\n"
    "           [--security starttls|tls] [--username NAME]\n"
    "           [--password-stdin | --no-password] [--from-name NAME]\n"
    "           [--reply-to ADDRESS] [--signature TEXT] [--server-account]\n"
    "  mail rm [--server-account]\n"
    "  mail test ADDRESS [--server-account]\n"
    "  mail send --to ADDRESS[,ADDRESS...] --subject TEXT [--text TEXT]\n"
    "            [REPORT ...]\n"
    "  mail list [--limit N] [--all] [--server-account]\n"
    "  organisation list | accept ORGANISATION | leave ORGANISATION\n"
    "  events [--count N]\n"
    "\n"
    "An ACCOUNT is an account's number or its id. An amount is positive for\n"
    "debit and negative for credit: 5010:12000 1930:-12000. On an account in\n"
    "another currency the amount there follows an @: 1940:1150@100.\n"
    "\n"
    "A TEMPLATE is a voucher template's name or its id. A SHARE says where a\n"
    "line of a template gets its amount: a number is a fixed amount, a number\n"
    "and % that many percent of the amount the template is used with, and =\n"
    "what the other lines leave: 1930:-100% 2640:20% 5010:=. Exactly one line\n"
    "takes the rest.\n"
    "\n"
    "A DOCUMENT is a supporting document's number or its id; a VOUCHER is a\n"
    "voucher's id.\n"
    "\n"
    "A PERIOD is the year and the last month of a VAT period: 202603. A BOX is\n"
    "the number of a box of the VAT return, or empty for none. The file that\n"
    "\"vat file\" writes is uploaded and signed at Skatteverket; without\n"
    "--return it is a draft. On a voucher, --vat-period says that it belongs to\n"
    "a period that has been reported and not to that of its date.\n"
    "\n"
    "\"sru\" is the rows of a fiscal year in the tax form: INK2R for a limited\n"
    "company, the balance sheet and the income statement of NE for a sole\n"
    "trader. A YEAR is the key of a fiscal year, as \"year list\" has it. \"sru\n"
    "make\" makes INFO.SRU and BLANKETTER.SRU of the rows and keeps them; \"sru\n"
    "files\" writes them to a directory, to be uploaded at Skatteverket, where\n"
    "the rest of the tax return is filled in and signed.\n"
    "\n"
    "A report, \"vat report\" and \"voucher list\" are written as a PDF with\n"
    "--pdf --output FILE [--language sv|en], and then in the language of the\n"
    "company when none is named. The file is the whole report, so --limit does\n"
    "not go with it. --compare sets the year before beside the period.\n"
    "\n"
    "\"mail\" sees to the company's mail account and sends with it; with\n"
    "--server-account, to the server's, which invitations are sent with. The\n"
    "password of an account is read from standard in with --password-stdin;\n"
    "without it or --no-password, the one that is set stays. A REPORT that is\n"
    "attached is its address below the company, as the API has it:\n"
    "/reports/balance?from=2026-01-01&to=2026-12-31; it is sent as a PDF.\n"
    "\n"
    "\"sie import\" reads a SIE file of type 1 to 4 in, after showing what it\n"
    "would do: a company's books, or vouchers from another system. A CHOICE is\n"
    "--kind books|vouchers, --encoding cp437|utf-8|windows-1252,\n"
    "--series A:V,B:W (the series here for each in the file),\n"
    "--difference-account NUMBER, --lock-date DATE or --redate. --confirmed says\n"
    "that what has to be confirmed is right, which --yes alone does not.\n"
    "\n"
    "\"sie export\" writes the books of a fiscal year as a SIE file: of type 4\n"
    "(with the vouchers) unless --type says 1 (balances of the year), 2 (of the\n"
    "months too) or 3 (and of objects). YEAR is the key of a fiscal year, or a\n"
    "day in one. Without --output it only says what the file would hold.\n"
    "--preliminary takes the vouchers that are not posted too.\n"
    "\n"
    "\"bank import\" reads the lines of a statement in that are not there\n"
    "already, after showing what it would do: a CSV file, rows copied out of\n"
    "the internet bank, a workbook (xlsx) or ISO 20022 (camt). Nothing is\n"
    "entered in the books by it. A BANK-ACCOUNT is the number of its account\n"
    "in the books, its name or its id. COLUMNS say which column of a table is\n"
    "which, counted from 1, when the file does not: \"date=1 text=2+3\n"
    "amount=4 balance=5\", and header_row, first_row, value_date, counterparty,\n"
    "reference, bank_id, paid_in, paid_out, currency, account, clearing,\n"
    "decimal=, date_order=ymd|dmy|mdy and negate=yes.\n"
    "\n"
    "A LINE of a statement is the number of the statement, a dash and the\n"
    "line's place in it, as \"bank lines\" shows it: 2-14. \"bank suggest\"\n"
    "says what a line could be in the books, the likeliest first, and \"bank\n"
    "accept\" does the first of that, or the one with the NUMBER. \"bank match\"\n"
    "says that lines are a voucher that is there, \"bank pay\" enters a payment\n"
    "of invoices for a line (FIELD is charge, interest, fee or note), and\n"
    "\"bank strike\" that nothing is to be entered for it. An AMOUNT is a part\n"
    "of a line, with its sign. \"bank undo\" takes back what was done with a\n"
    "line; a voucher or a payment that was entered stays in the books.\n"
    "\n"
    "A CUSTOMER, a SUPPLIER and an ARTICLE are a number or an id. A FIELD is\n"
    "named as in the API, with a dot for what is inside another:\n"
    "address.city=Lund, pay_to.bankgiro=991-2346, person=yes, account=3001.\n"
    "A VALUE that is empty takes away what was there. The reference rate of a\n"
    "half year is reference_rates.2027-01-01=2. The cash method, from the first\n"
    "day of a fiscal year on, is methods.2027-01-01=cash (or =invoice).\n"
    "\n"
    "An INVOICE is a number, or the id that a draft has. Each \"line\" begins\n"
    "a line of the invoice: line article=7 quantity=3 line text=Frakt\n"
    "quantity=1 price=49. What is not said of it is as the article has it, and\n"
    "the VAT is that of the customer. With \"set\" the lines that are given\n"
    "take the place of all there were. \"invoice credit\" makes a draft of a\n"
    "credit note, which is then changed and issued as an invoice is.\n"
    "\n"
    "\"reminder add\" asks for an invoice again that was not paid in time. The\n"
    "fields are date, due, fee (empty for none), interest=yes|no,\n"
    "compensation=yes|no (what the law gives of a business that pays late) and\n"
    "text; what is not said is as the invoice and the settings have it. With\n"
    "--check it is only worked out. \"invoice show\" has the reminders, and \"invoice sent\"\n"
    "says that an invoice was sent, or with reminder=ID that a reminder was.\n"
    "\n"
    "An invoice with ROT or RUT has house_work.kind=rot, house_work.property\n"
    "(or house_work.association and house_work.apartment), and lines with cost\n"
    "(labour or material), work (a code of \"invoicing rules\") and hours. Each\n"
    "\"buyer\" begins one who gets a tax reduction: buyer name=Bo\n"
    "personal_number=640823-3234 amount=1000; without any it is the customer.\n"
    "\"house-work claim\" asks the tax agency for what the customers have paid\n"
    "their part of in a year, of all invoices or of those that are named, and\n"
    "\"house-work file\" writes the file for its e-service. What it decides is\n"
    "\"payment add type=claim claim=ID\", with INVOICE:AMOUNT for one that was\n"
    "not paid in full.\n"
    "\n"
    "With the cash method an invoice is in the books when it is paid. What is\n"
    "not paid at the end of the fiscal year is entered then: \"cash-closing\n"
    "show\" tells what it would be, for the year that DATE is in or the first\n"
    "that has something left, \"add\" enters it, and \"rm\" takes it back while\n"
    "its voucher is preliminary.\n"
    "\n"
    "A SERIAL is the number that an invoice from a supplier has here, or its\n"
    "id. The fields are number, date, total and what else there is; a line has\n"
    "account, vat (a code of \"invoicing rules\"), text, amount and vat_amount.\n"
    "One line without an amount takes what is left of the total:\n"
    "supplier-invoice add 7 number=A-17 date=2026-03-01 total=1250 line\n"
    "account=5010 vat=25. With --check it is only worked out. \"replace\" enters\n"
    "one again while its voucher is preliminary, and \"rm\" takes one away, or\n"
    "takes it back with a correcting voucher if it is posted.\n"
    "\n"
    "\"payment add\" settles invoices of one customer, or with --suppliers of\n"
    "one supplier and then an INVOICE is a SERIAL: all that is open of\n"
    "each, or the AMOUNT. The fields are date, amount (what was paid), account,\n"
    "charge, interest, fee, note and account_amount; type=offset sets a credit note\n"
    "off against an invoice, type=loss writes off what will not be paid, and\n"
    "type=linked voucher=ID goes with a voucher that is there already. With\n"
    "--check what it comes to is shown, and nothing is entered. \"payment undo\"\n"
    "takes one away, or takes it back with a correcting voucher if it is\n"
    "posted.\n"
    "\n"
    "The server is found through --server (https://HOST, http://127.0.0.1:PORT\n"
    "or unix:PATH) or --connection-file, then the environment variables\n"
    "GCSE_SERVER and GCSE_CONNECTION_FILE, then\n"
    "$XDG_RUNTIME_DIR/gcse/connection.json, then the server that \"gcse login\"\n"
    "last signed in to. The token is read from the connection file or from\n"
    "GCSE_TOKEN, else it is the one that \"gcse login\" got for the server. On a\n"
    "Unix socket of a book host that trusts its callers, --user and --role say\n"
    "who is calling.\n"
    "\n"
    "\"gcse login https://HOST\" signs in to a server on the network: it shows a\n"
    "short code and an address, and waits. Open the address in a browser where\n"
    "you are signed in, type the code, and say yes. What gcse gets is kept in\n"
    "$XDG_CONFIG_HOME/gnucash-se/gcse-sessions.json (~/.config if that is not\n"
    "set), readable by you alone; it ends after thirty days without use, and\n"
    "under My account in the web client. \"gcse logout\" ends it on the server\n"
    "and forgets it here. Over the network only https is taken, and the\n"
    "server's certificate is checked against the system's authorities, or\n"
    "against --ca-file (GCSE_CA_FILE).\n"
    "\n"
    "On a server with several organisations, what is asked is in the one\n"
    "that your account belongs to, or in the one that --organisation\n"
    "(GCSE_ORGANISATION) names by its short name; a company says by itself\n"
    "which it belongs to. \"organisation list\" shows the ones that you are in\n"
    "and the ones that have asked you in; \"accept\" says yes to one, and\n"
    "\"leave\" says no, or leaves it.\n"
    "\n"
    "\"gcse open\" opens the web client in a browser, logged in: it asks the\n"
    "server for a one-time code and opens the address with it. With --print,\n"
    "or where there is no screen, the address is written instead; it is good\n"
    "once, for five minutes.\n"
    "\n"
    "With --json the server's answers are written as they came.\n"
    "\n"
    "It ends with 0, or: 1 refused, 2 wrong use, 3 no contact with the server,\n"
    "4 not logged in or not allowed, 5 the state of the books does not allow\n"
    "it, 6 the server failed.\n"};

/* Something that ends the program: a message and the code to end with. */
struct Failure
{
    int code;
    std::string message;
};

[[noreturn]] void
wrong_use (const std::string& what)
{
    throw Failure {exit_usage, what + " (gcse --help shows how.)"};
}

/* --- The connection --------------------------------------------------- */

struct Target
{
    bool unix_socket = false;
    bool tls = false;
    std::string path;  /* The socket. */
    std::string host;
    std::string port;
    std::string token;
    std::string user;  /* For a Unix socket that trusts its callers. */
    std::string role;
    /* The authorities that the server's certificate is checked against,
     * if not the system's. */
    std::string ca_file;
    /* The organisation that what is asked is in, when it is not the one
     * that the caller's account belongs to: its short name or its id. */
    std::string organisation;

    /* The address as it is written, in one form: what a session that is
     * kept is kept under. */
    std::string address () const
    {
        if (unix_socket)
            return "unix:" + path;
        if (tls)
            return "https://" + host + (port == "443" ? "" : ":" + port);
        return "http://" + host + ":" + port;
    }
};

struct Reply
{
    int status = 0;
    std::map<std::string, std::string> headers; /* Names in lower case. */
    std::string body;
    json::value json;

    bool ok () const { return status >= 200 && status < 300; }
    std::string header (const std::string& name) const
    {
        auto found {headers.find (name)};
        return found == headers.end () ? "" : found->second;
    }
};

/* "https://HOST[:PORT]", "http://127.0.0.1:PORT" or "unix:PATH". Without
 * TLS the token goes over the connection as it is, so only this machine is
 * taken then. */
Target
parse_server (const std::string& address)
{
    Target target;
    const std::string unix_prefix {"unix:"};
    const std::string http_prefix {"http://"};
    const std::string https_prefix {"https://"};
    if (address.rfind (unix_prefix, 0) == 0)
    {
        target.unix_socket = true;
        target.path = address.substr (unix_prefix.size ());
        if (target.path.empty ())
            wrong_use ("The address of the server names no socket.");
        return target;
    }
    target.tls = address.rfind (https_prefix, 0) == 0;
    if (!target.tls && address.rfind (http_prefix, 0) != 0)
        wrong_use ("The address of the server is https://HOST, "
                   "http://127.0.0.1:PORT or unix:PATH.");
    auto rest {address.substr (target.tls ? https_prefix.size () : http_prefix.size ())};
    if (!rest.empty () && rest.back () == '/')
        rest.pop_back ();
    auto colon {rest.rfind (':')};
    target.host = rest.substr (0, colon);
    target.port = colon == std::string::npos ? (target.tls ? "443" : "80")
                                             : rest.substr (colon + 1);
    std::transform (target.host.begin (), target.host.end (), target.host.begin (),
                    [] (unsigned char c) { return std::tolower (c); });
    /* A name or an address of digits and dots, and nothing that would
     * be a path, a user or anything else of an address. */
    if (target.host.empty () ||
        target.host.find_first_not_of ("abcdefghijklmnopqrstuvwxyz0123456789.-") !=
            std::string::npos)
        wrong_use ("The address of the server names no host that can be read.");
    if (!target.tls && target.host != "127.0.0.1" && target.host != "localhost")
        throw Failure {exit_usage,
                       "Without https only a server on this machine is taken: the "
                       "token would cross the network unprotected."};
    if (target.port.empty () || target.port.size () > 5 ||
        target.port.find_first_not_of ("0123456789") != std::string::npos)
        wrong_use ("The address of the server has no port.");
#ifndef GCSE_WITH_TLS
    if (target.tls)
        throw Failure {exit_usage,
                       "This gcse was built without TLS and reaches only a server "
                       "on this machine."};
#endif
    return target;
}

/* --- The sessions that "gcse login" got -------------------------------- */

/* What is kept of them: a file that its owner alone reads, with the token
 * for each server by the server's address, and which server was signed in
 * to last. */
class Kept
{
public:
    static std::string file ()
    {
        std::string base;
        if (auto given {std::getenv ("XDG_CONFIG_HOME")}; given && *given == '/')
            base = given;
        else if (auto home {std::getenv ("HOME")}; home && *home == '/')
            base = std::string {home} + "/.config";
        return base.empty () ? "" : base + "/gnucash-se/gcse-sessions.json";
    }

    /* Read what is kept; nothing if there is no file, or it is one that
     * others than its owner can read or write: what is in it could then
     * be anyone's, and is not used. */
    Kept ()
    {
        auto path {file ()};
        if (path.empty ())
            return;
        int descriptor {::open (path.c_str (), O_RDONLY | O_CLOEXEC | O_NOFOLLOW)};
        if (descriptor < 0)
            return;
        struct stat about {};
        std::string content;
        bool good {::fstat (descriptor, &about) == 0 && S_ISREG (about.st_mode) &&
                   about.st_uid == ::geteuid () && (about.st_mode & 077) == 0 &&
                   about.st_size <= 1024 * 1024};
        if (good)
        {
            char buffer[4096];
            for (ssize_t got; (got = ::read (descriptor, buffer, sizeof buffer)) > 0;)
                content.append (buffer, static_cast<size_t> (got));
        }
        else
            std::cerr << "gcse: " << path << " is not a file that you alone can read "
                         "and write; it is not used.\n";
        ::close (descriptor);
        std::error_code failure;
        auto parsed = json::parse (content, failure);
        if (!failure && parsed.is_object ())
            m_content = parsed.as_object ();
    }

    /* The address of the server that was signed in to last; "" if none. */
    std::string last () const
    {
        auto found {m_content.if_contains ("default")};
        return found && found->is_string () ? std::string {found->as_string ()} : "";
    }

    /* What is kept for the server at this address; null if nothing. */
    const json::value* of (const std::string& address) const
    {
        auto servers {m_content.if_contains ("servers")};
        if (!servers || !servers->is_object ())
            return nullptr;
        auto found {servers->as_object ().if_contains (address)};
        return found && found->is_object () ? found : nullptr;
    }

    void keep (const std::string& address, json::object session)
    {
        if (!m_content["servers"].is_object ())
            m_content["servers"] = json::object {};
        m_content["servers"].as_object ()[address] = std::move (session);
        m_content["default"] = address;
        write ();
    }

    void forget (const std::string& address)
    {
        if (auto servers {m_content.if_contains ("servers")};
            servers && servers->is_object ())
            servers->as_object ().erase (address);
        if (last () == address)
            m_content.erase ("default");
        write ();
    }

private:
    /* Written beside the file and moved into its place, so that there is
     * never half a file, and never one that others can read: the mode is
     * set on the file itself, whatever the directory would give it. */
    void write () const
    {
        auto path {file ()};
        if (path.empty ())
            throw Failure {exit_refused,
                           "Neither XDG_CONFIG_HOME nor HOME says where the "
                           "session could be kept."};
        auto directory {path.substr (0, path.rfind ('/'))};
        auto above {directory.substr (0, directory.rfind ('/'))};
        ::mkdir (above.c_str (), 0700);
        ::mkdir (directory.c_str (), 0700);
        auto beside {path + "." + std::to_string (::getpid ())};
        ::unlink (beside.c_str ());
        int descriptor {::open (beside.c_str (),
                                O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW,
                                0600)};
        auto content {json::serialize (m_content) + "\n"};
        bool written {descriptor >= 0 && ::fchmod (descriptor, 0600) == 0 &&
                      ::write (descriptor, content.data (), content.size ()) ==
                          static_cast<ssize_t> (content.size ()) &&
                      ::fsync (descriptor) == 0};
        if (descriptor >= 0)
            ::close (descriptor);
        if (!written || ::rename (beside.c_str (), path.c_str ()) != 0)
        {
            ::unlink (beside.c_str ());
            throw Failure {exit_refused, "The session could not be kept in " + path + "."};
        }
    }

    json::object m_content;
};

std::string
random_key ()
{
    unsigned char bytes[16];
    if (::getrandom (bytes, sizeof bytes, 0) != static_cast<ssize_t> (sizeof bytes))
        throw Failure {exit_refused, "The system gave no random numbers."};
    std::string key;
    char pair[3];
    for (auto byte : bytes)
    {
        std::snprintf (pair, sizeof pair, "%02x", byte);
        key += pair;
    }
    return key;
}

using Headers = std::vector<std::pair<std::string, std::string>>;

class Client
{
public:
    explicit Client (Target target) : m_target {std::move (target)} {}

    /* One request on a connection of its own. */
    Reply request (const std::string& method, const std::string& path,
                   const std::string& body = "", const Headers& headers = {})
    {
        auto message {make (method, path, body, headers)};
        bool repeatable {method == "GET" ||
                         std::any_of (headers.begin (), headers.end (),
                                      [] (const auto& header)
                                      { return header.first == "Idempotency-Key"; })};
        /* An answer that was lost on the way: what only reads, or names
         * its key, can be asked again without anything being done twice. */
        for (int attempt = 0;; ++attempt)
        {
            bool sent = false;
            try
            {
                return m_target.unix_socket
                           ? exchange<asio::local::stream_protocol> (message, sent)
                           : m_target.tls ? exchange_tls (message, sent)
                                          : exchange<asio::ip::tcp> (message, sent);
            }
            catch (const beast::system_error& error)
            {
                if (sent && repeatable && attempt == 0)
                    continue;
                throw Failure {exit_no_contact,
                               "No contact with the server (" + where () + "): " +
                                   error.code ().message ()};
            }
        }
    }

    /* The stream of events: @a block is called with each block of lines
     * until it says false or the server closes. */
    Reply stream (const std::string& path,
                  const std::function<bool (const std::string&)>& block)
    {
        try
        {
            return m_target.unix_socket
                       ? listen<asio::local::stream_protocol> (path, block)
                       : m_target.tls ? listen_tls (path, block)
                                      : listen<asio::ip::tcp> (path, block);
        }
        catch (const beast::system_error& error)
        {
            throw Failure {exit_no_contact,
                           "No contact with the server (" + where () + "): " +
                               error.code ().message ()};
        }
    }

    std::string where () const { return m_target.address (); }
    const Target& target () const { return m_target; }

private:
    bhttp::request<bhttp::string_body> make (const std::string& method,
                                              const std::string& path,
                                              const std::string& body,
                                              const Headers& headers) const
    {
        bhttp::request<bhttp::string_body> message;
        message.method_string (method);
        message.target (path);
        message.version (11);
        message.set (bhttp::field::host,
                     m_target.unix_socket ? "localhost"
                     : m_target.tls && m_target.port == "443"
                         ? m_target.host
                         : m_target.host + ":" + m_target.port);
        message.set (bhttp::field::user_agent, "gcse");
        message.set (bhttp::field::connection, "close");
        if (!m_target.token.empty ())
            message.set (bhttp::field::authorization, "Bearer " + m_target.token);
        else if (m_target.unix_socket)
        {
            message.set ("X-GCSE-User", m_target.user);
            message.set ("X-GCSE-Role", m_target.role);
        }
        if (!m_target.organisation.empty ())
            message.set ("X-GCSE-Organisation", m_target.organisation);
        for (const auto& [name, value] : headers)
            message.set (name, value);
        if (!body.empty ())
        {
            if (!message.count (bhttp::field::content_type))
                message.set (bhttp::field::content_type, "application/json");
            message.body () = body;
            message.prepare_payload ();
        }
        return message;
    }

    template <typename Protocol>
    void connect (beast::basic_stream<Protocol>& stream)
    {
        stream.expires_after (std::chrono::seconds {30});
        if constexpr (std::is_same_v<Protocol, asio::ip::tcp>)
        {
            asio::ip::tcp::resolver resolver {m_context};
            stream.connect (resolver.resolve (m_target.host, m_target.port));
        }
        else
            stream.connect (asio::local::stream_protocol::endpoint {m_target.path});
    }

    template <typename Protocol>
    Reply exchange (const bhttp::request<bhttp::string_body>& message, bool& sent)
    {
        beast::basic_stream<Protocol> stream {m_context};
        connect (stream);
        return converse (stream, message, sent);
    }

    template <typename Protocol>
    Reply listen (const std::string& path,
                  const std::function<bool (const std::string&)>& block)
    {
        beast::basic_stream<Protocol> stream {m_context};
        connect (stream);
        return follow (stream, path, block);
    }

#ifdef GCSE_WITH_TLS
    using Secured = asio::ssl::stream<beast::tcp_stream>;

    /* TLS 1.2 or later, with a certificate that an authority of the
     * system's (or of --ca-file) has signed for the name that was asked
     * for. There is no way to ask for less. */
    asio::ssl::context authorities () const
    {
        asio::ssl::context tls {asio::ssl::context::tls_client};
        tls.set_options (asio::ssl::context::default_workarounds |
                         asio::ssl::context::no_sslv2 | asio::ssl::context::no_sslv3 |
                         asio::ssl::context::no_tlsv1 | asio::ssl::context::no_tlsv1_1);
        if (m_target.ca_file.empty ())
            tls.set_default_verify_paths ();
        else
            tls.load_verify_file (m_target.ca_file);
        tls.set_verify_mode (asio::ssl::verify_peer);
        return tls;
    }

    void connect (Secured& stream)
    {
        /* The name is told to the server, so that it can show the
         * certificate for it; an address of digits is no name. */
        if (m_target.host.find_first_not_of ("0123456789.") != std::string::npos &&
            !::SSL_ctrl (stream.native_handle (), SSL_CTRL_SET_TLSEXT_HOSTNAME,
                         TLSEXT_NAMETYPE_host_name,
                         const_cast<char*> (m_target.host.c_str ())))
            throw beast::system_error {beast::error_code {
                static_cast<int> (::ERR_get_error ()),
                asio::error::get_ssl_category ()}};
        stream.set_verify_callback (asio::ssl::host_name_verification {m_target.host});
        auto& below {beast::get_lowest_layer (stream)};
        below.expires_after (std::chrono::seconds {30});
        asio::ip::tcp::resolver resolver {m_context};
        below.connect (resolver.resolve (m_target.host, m_target.port));
        stream.handshake (asio::ssl::stream_base::client);
    }

    Reply exchange_tls (const bhttp::request<bhttp::string_body>& message, bool& sent)
    {
        auto tls {authorities ()};
        Secured stream {m_context, tls};
        connect (stream);
        return converse (stream, message, sent);
    }

    Reply listen_tls (const std::string& path,
                      const std::function<bool (const std::string&)>& block)
    {
        auto tls {authorities ()};
        Secured stream {m_context, tls};
        connect (stream);
        return follow (stream, path, block);
    }
#else
    [[noreturn]] Reply exchange_tls (const bhttp::request<bhttp::string_body>&, bool&)
    {
        throw Failure {exit_usage, "This gcse was built without TLS."};
    }

    [[noreturn]] Reply listen_tls (const std::string&,
                                   const std::function<bool (const std::string&)>&)
    {
        throw Failure {exit_usage, "This gcse was built without TLS."};
    }
#endif

    /* One request and its answer on a stream that is connected. */
    template <typename Stream>
    Reply converse (Stream& stream, const bhttp::request<bhttp::string_body>& message,
                    bool& sent)
    {
        /* A check of the books or a large lock takes its time. */
        /* A company's books that are read in take minutes, if not more. */
        beast::get_lowest_layer (stream).expires_after (std::chrono::minutes {30});
        bhttp::write (stream, message);
        sent = true;
        beast::flat_buffer buffer;
        bhttp::response_parser<bhttp::string_body> parser;
        parser.body_limit (256 * 1024 * 1024);
        bhttp::read (stream, buffer, parser);
        return reply (parser.get ());
    }

    template <typename Stream>
    Reply follow (Stream& stream, const std::string& path,
                  const std::function<bool (const std::string&)>& block)
    {
        auto message {make ("GET", path, "", {{"Accept", "text/event-stream"}})};
        bhttp::write (stream, message);
        beast::flat_buffer buffer;
        bhttp::response_parser<bhttp::string_body> parser;
        parser.body_limit (boost::none);
        bhttp::read_header (stream, buffer, parser);
        if (parser.get ().result_int () != 200)
        {
            bhttp::read (stream, buffer, parser);
            return reply (parser.get ());
        }
        /* The stream goes on for as long as someone listens. */
        beast::get_lowest_layer (stream).expires_never ();
        std::string pending;
        beast::error_code failure;
        while (!parser.is_done ())
        {
            bhttp::read_some (stream, buffer, parser, failure);
            if (failure)
                break;
            pending += parser.get ().body ();
            parser.get ().body ().clear ();
            for (auto end {pending.find ("\n\n")}; end != std::string::npos;
                 end = pending.find ("\n\n"))
            {
                auto lines {pending.substr (0, end)};
                pending.erase (0, end + 2);
                if (!block (lines))
                {
                    Reply done;
                    done.status = 200;
                    return done;
                }
            }
        }
        Reply ended;
        ended.status = 200;
        return ended;
    }

    static Reply reply (const bhttp::response<bhttp::string_body>& message)
    {
        Reply reply;
        reply.status = static_cast<int> (message.result_int ());
        for (const auto& field : message)
        {
            std::string name {field.name_string ()};
            std::transform (name.begin (), name.end (), name.begin (),
                            [] (unsigned char c) { return std::tolower (c); });
            reply.headers[name] = std::string {field.value ()};
        }
        reply.body = message.body ();
        if (reply.header ("content-type").find ("json") != std::string::npos)
        {
            std::error_code failure;
            reply.json = json::parse (reply.body, failure);
        }
        return reply;
    }

    Target m_target;
    asio::io_context m_context;
};

/* --- Output ----------------------------------------------------------- */

/* A field of an object as text; "" if it is not there. */
std::string
text (const json::value& value, const char* name)
{
    if (!value.is_object ())
        return "";
    auto found {value.as_object ().if_contains (name)};
    if (!found)
        return "";
    if (found->is_string ())
        return std::string {found->as_string ()};
    if (found->is_bool ())
        return found->as_bool () ? "yes" : "no";
    return json::serialize (*found);
}

const json::array&
list (const json::value& value, const char* name)
{
    static const json::array none;
    if (!value.is_object ())
        return none;
    auto found {value.as_object ().if_contains (name)};
    return found && found->is_array () ? found->as_array () : none;
}

/* "1 voucher", "3 vouchers". */
std::string
vouchers (const std::string& count)
{
    return count + (count == "1" ? " voucher" : " vouchers");
}

/* How many places the text takes on a line: its characters, not its bytes. */
/* What the server or a file said, for a terminal. Control characters could
 * move the cursor or change what has been written, so each is a "?": the
 * ones below the space, delete, and U+0080 to U+009F as they are in UTF-8.
 * A new line and a tab are a space. */
std::string
shown (std::string value)
{
    for (size_t i = 0; i < value.size (); ++i)
    {
        auto c {static_cast<unsigned char> (value[i])};
        if (c == '\n' || c == '\t')
            value[i] = ' ';
        else if (c < 0x20 || c == 0x7f)
            value[i] = '?';
        else if (c == 0xc2 && i + 1 < value.size () &&
                 static_cast<unsigned char> (value[i + 1]) >= 0x80 &&
                 static_cast<unsigned char> (value[i + 1]) < 0xa0)
            value.replace (i, 2, "?");
    }
    return value;
}

/* The same for a text of several lines. */
std::string
shown_lines (const std::string& value)
{
    std::string text;
    for (size_t from = 0;;)
    {
        auto to {value.find ('\n', from)};
        text += shown (value.substr (from, to == std::string::npos
                                              ? to : to - from));
        if (to == std::string::npos)
            return text;
        text += '\n';
        from = to + 1;
    }
}

size_t
width (const std::string& value)
{
    return static_cast<size_t> (
        std::count_if (value.begin (), value.end (),
                       [] (unsigned char c) { return (c & 0xC0) != 0x80; }));
}

/* Rows in columns. A column whose name ends in ">" is set to the right. */
void
table (std::vector<std::string> names, std::vector<std::vector<std::string>> rows)
{
    for (auto& row : rows)
        for (auto& cell : row)
            cell = shown (std::move (cell));
    /* The names of the columns can be the server's words too. */
    for (auto& name : names)
        name = shown (std::move (name));
    std::vector<bool> right (names.size ());
    std::vector<size_t> widths (names.size ());
    for (size_t i = 0; i < names.size (); ++i)
    {
        if (!names[i].empty () && names[i].back () == '>')
        {
            right[i] = true;
            names[i].pop_back ();
        }
        widths[i] = width (names[i]);
    }
    for (const auto& row : rows)
        for (size_t i = 0; i < row.size () && i < widths.size (); ++i)
            widths[i] = std::max (widths[i], width (row[i]));
    auto print {[&] (const std::vector<std::string>& row)
                {
                    std::string line;
                    for (size_t i = 0; i < names.size (); ++i)
                    {
                        auto cell {i < row.size () ? row[i] : std::string {}};
                        std::string padding (widths[i] - width (cell), ' ');
                        line += right[i] ? padding + cell : cell + padding;
                        if (i + 1 < names.size ())
                            line += "  ";
                    }
                    line.erase (line.find_last_not_of (' ') + 1);
                    std::cout << line << "\n";
                }};
    print (names);
    for (const auto& row : rows)
        print (row);
}

void
pairs (std::vector<std::pair<std::string, std::string>> fields)
{
    for (auto& field : fields)
    {
        field.first = shown (std::move (field.first));
        field.second = shown_lines (field.second);
    }
    size_t longest = 0;
    for (const auto& [name, value] : fields)
        if (!value.empty ())
            longest = std::max (longest, width (name));
    for (const auto& [name, value] : fields)
        if (!value.empty ())
            std::cout << name << ":" << std::string (longest - width (name) + 1, ' ')
                      << value << "\n";
}

/* --- The program ------------------------------------------------------ */

/* The registers that invoices are made from. */
enum class Register
{
    Customers,
    Suppliers,
    Articles,
};

constexpr const char*
path_of (Register which)
{
    return which == Register::Customers   ? "/customers"
           : which == Register::Suppliers ? "/suppliers"
                                          : "/articles";
}

constexpr const char*
name_of (Register which)
{
    return which == Register::Customers   ? "customer"
           : which == Register::Suppliers ? "supplier"
                                          : "article";
}

class Program
{
public:
    Program (const po::variables_map& given, std::vector<std::string> words)
        : m_given {given}, m_words {std::move (words)},
          m_json {given.count ("json") > 0}, m_client {find_server ()}
    {
    }

    int run ()
    {
        auto noun {word (0, "what to work with")};
        using Command = int (Program::*) ();
        const std::map<std::string, Command> commands {
            {"server info", &Program::server_info},
            {"company show", &Program::company_show},
            {"company set", &Program::company_set},
            {"series list", &Program::series_list},
            {"series add", &Program::series_add},
            {"chart list", &Program::chart_list},
            {"chart load", &Program::chart_load},
            {"chart plan", &Program::chart_plan},
            {"chart change", &Program::chart_change},
            {"account list", &Program::account_list},
            {"account show", &Program::account_show},
            {"account add", &Program::account_add},
            {"account set", &Program::account_set},
            {"account rm", &Program::account_rm},
            {"voucher list", &Program::voucher_list},
            {"voucher show", &Program::voucher_show},
            {"voucher add", &Program::voucher_add},
            {"voucher set", &Program::voucher_set},
            {"voucher rm", &Program::voucher_rm},
            {"voucher correct", &Program::voucher_correct},
            {"template list", &Program::template_list},
            {"template show", &Program::template_show},
            {"template add", &Program::template_add},
            {"template rm", &Program::template_rm},
            {"document add", &Program::document_add},
            {"document list", &Program::document_list},
            {"document show", &Program::document_show},
            {"document get", &Program::document_get},
            {"document set", &Program::document_set},
            {"document link", &Program::document_link},
            {"document unlink", &Program::document_unlink},
            {"document strike", &Program::document_strike},
            {"document rm", &Program::document_rm},
            {"document check", &Program::document_check},
            {"lock status", &Program::lock_status},
            {"lock plan", &Program::lock_plan},
            {"lock run", &Program::lock_run},
            {"year list", &Program::year_list},
            {"year add", &Program::year_add},
            {"year result", &Program::year_result},
            {"year close", &Program::year_close},
            {"report trial-balance", &Program::report_trial_balance},
            {"report ledger", &Program::report_ledger},
            {"report general-ledger", &Program::report_general_ledger},
            {"report balance", &Program::report_balance},
            {"report result", &Program::report_result},
            {"report journal", &Program::report_journal},
            {"report receivables", &Program::report_receivables},
            {"report payables", &Program::report_payables},
            {"report eu-sales", &Program::report_eu_sales},
            {"vat periods", &Program::vat_periods},
            {"vat report", &Program::vat_report},
            {"vat file", &Program::vat_file},
            {"vat return", &Program::vat_return},
            {"vat suggest", &Program::vat_suggest},
            {"sru years", &Program::sru_years},
            {"sru show", &Program::sru_show},
            {"sru suggest", &Program::sru_suggest},
            {"sru make", &Program::sru_make},
            {"sru files", &Program::sru_files},
            {"documentation show", &Program::documentation_show},
            {"documentation versions", &Program::documentation_versions},
            {"documentation keep", &Program::documentation_keep},
            {"documentation note", &Program::documentation_note},
            {"sie check", &Program::sie_check},
            {"sie import", &Program::sie_import},
            {"sie list", &Program::sie_list},
            {"sie export", &Program::sie_export},
            {"bank list", &Program::bank_list},
            {"bank show", &Program::bank_show},
            {"bank add", &Program::bank_add},
            {"bank set", &Program::bank_set},
            {"bank rm", &Program::bank_rm},
            {"bank check", &Program::bank_check},
            {"bank import", &Program::bank_import},
            {"bank statements", &Program::bank_statements},
            {"bank lines", &Program::bank_lines},
            {"bank suggest", &Program::bank_suggest},
            {"bank accept", &Program::bank_accept},
            {"bank match", &Program::bank_match},
            {"bank pay", &Program::bank_pay},
            {"bank strike", &Program::bank_strike},
            {"bank undo", &Program::bank_undo},
            {"bank reconcile", &Program::bank_reconcile},
            {"customer list", &Program::register_list<Register::Customers>},
            {"customer show", &Program::register_show<Register::Customers>},
            {"customer add", &Program::register_add<Register::Customers>},
            {"customer set", &Program::register_set<Register::Customers>},
            {"customer rm", &Program::register_rm<Register::Customers>},
            {"supplier list", &Program::register_list<Register::Suppliers>},
            {"supplier show", &Program::register_show<Register::Suppliers>},
            {"supplier add", &Program::register_add<Register::Suppliers>},
            {"supplier set", &Program::register_set<Register::Suppliers>},
            {"supplier rm", &Program::register_rm<Register::Suppliers>},
            {"article list", &Program::register_list<Register::Articles>},
            {"article show", &Program::register_show<Register::Articles>},
            {"article add", &Program::register_add<Register::Articles>},
            {"article set", &Program::register_set<Register::Articles>},
            {"article rm", &Program::register_rm<Register::Articles>},
            {"invoice list", &Program::invoice_list},
            {"invoice show", &Program::invoice_show},
            {"invoice add", &Program::invoice_add},
            {"invoice set", &Program::invoice_set},
            {"invoice rm", &Program::invoice_rm},
            {"invoice issue", &Program::invoice_issue},
            {"invoice pdf", &Program::invoice_pdf},
            {"invoice credit", &Program::invoice_credit},
            {"invoice existing", &Program::invoice_existing},
            {"invoice sent", &Program::invoice_sent},
            {"reminder add", &Program::reminder_add},
            {"reminder show", &Program::reminder_show},
            {"reminder pdf", &Program::reminder_pdf},
            {"reminder rm", &Program::reminder_rm},
            {"house-work list", &Program::house_work_list},
            {"house-work claims", &Program::house_work_claims},
            {"house-work claim", &Program::house_work_claim},
            {"house-work show", &Program::house_work_show},
            {"house-work file", &Program::house_work_file},
            {"house-work rm", &Program::house_work_rm},
            {"cash-closing show", &Program::cash_closing_show},
            {"cash-closing add", &Program::cash_closing_add},
            {"cash-closing rm", &Program::cash_closing_rm},
            {"supplier-invoice list", &Program::bill_list},
            {"supplier-invoice show", &Program::bill_show},
            {"supplier-invoice add", &Program::bill_add},
            {"supplier-invoice replace", &Program::bill_replace},
            {"supplier-invoice rm", &Program::bill_rm},
            {"supplier-invoice existing", &Program::bill_existing},
            {"payment list", &Program::payment_list},
            {"payment show", &Program::payment_show},
            {"payment add", &Program::payment_add},
            {"payment undo", &Program::payment_undo},
            {"invoicing show", &Program::invoicing_show},
            {"invoicing set", &Program::invoicing_set},
            {"invoicing logo", &Program::invoicing_logo},
            {"invoicing rules", &Program::invoicing_rules},
            {"mail show", &Program::mail_show},
            {"mail set", &Program::mail_set},
            {"mail rm", &Program::mail_rm},
            {"mail test", &Program::mail_test},
            {"mail send", &Program::mail_send},
            {"mail list", &Program::mail_list},
            {"organisation list", &Program::organisation_list},
            {"organisation accept", &Program::organisation_accept},
            {"organisation leave", &Program::organisation_leave},
        };
        const std::map<std::string, Command> single {
            {"login", &Program::login},
            {"logout", &Program::logout},
            {"open", &Program::open},
            {"history", &Program::history},
            {"verify", &Program::verify},
            {"events", &Program::events},
        };
        if (auto found {single.find (noun)}; found != single.end ())
        {
            m_first = 1;
            return (this->*found->second) ();
        }
        auto verb {word (1, "what to do with the " + noun)};
        auto found {commands.find (noun + " " + verb)};
        if (found == commands.end ())
            wrong_use ("There is no command \"" + noun + " " + verb + "\".");
        m_first = 2;
        return (this->*found->second) ();
    }

private:
    /* --- Finding the server and the company --- */

    Target find_server ()
    {
        auto environment {[] (const char* name) -> std::string
                          {
                              auto value {std::getenv (name)};
                              return value ? value : "";
                          }};
        std::string server {option ("server")};
        std::string file {option ("connection-file")};
        /* Signing in and out name their server themselves, and come with
         * nothing that says who it is. */
        bool signs {!m_words.empty () &&
                    (m_words[0] == "login" || m_words[0] == "logout")};
        bool signs_in {signs && m_words[0] == "login"};
        if (signs)
        {
            if (!server.empty () || !file.empty ())
                wrong_use ("The server is named after \"" + m_words[0] + "\", not "
                           "with --server or --connection-file.");
            if (m_words.size () > 1)
                server = m_words[1];
            else if (signs_in)
                wrong_use ("Which server? \"gcse login https://HOST\".");
        }
        else if (server.empty () && file.empty ())
        {
            server = environment ("GCSE_SERVER");
            file = environment ("GCSE_CONNECTION_FILE");
        }
        if (!signs && server.empty () && file.empty ())
            if (auto runtime {environment ("XDG_RUNTIME_DIR")}; !runtime.empty ())
                if (auto usual {runtime + "/gcse/connection.json"};
                    ::access (usual.c_str (), R_OK) == 0)
                    file = usual;
        std::string token {signs ? std::string {} : environment ("GCSE_TOKEN")};
        /* The server that was signed in to last, when nothing else says
         * which. */
        if (server.empty () && file.empty ())
            server = m_kept.last ();
        if (server.empty ())
        {
            if (file.empty ())
                throw Failure {exit_usage,
                               signs ? "No server is signed in to."
                                     : "Which server? Give --server or "
                                       "--connection-file, or sign in with \"gcse "
                                       "login\" (gcse --help shows how)."};
            std::ifstream in {file};
            std::stringstream content;
            content << in.rdbuf ();
            std::error_code failure;
            auto connection = json::parse (content.str (), failure);
            if (!in || failure || text (connection, "url").empty ())
                throw Failure {exit_no_contact,
                               "The connection file " + file + " cannot be read; "
                               "is the server running?"};
            server = text (connection, "url");
            if (auto given {text (connection, "token")}; !given.empty ())
                token = given;
        }
        auto target {parse_server (server)};
        target.ca_file = option ("ca-file");
        if (target.ca_file.empty ())
            target.ca_file = environment ("GCSE_CA_FILE");
        /* What "gcse login" got for this server, unless something else
         * says who it is. Signing in begins with nothing. */
        if (auto kept {m_kept.of (target.address ())}; kept && !signs_in)
        {
            if (token.empty ())
            {
                token = text (*kept, "token");
                m_signed_in = !token.empty ();
            }
            if (target.ca_file.empty ())
                target.ca_file = text (*kept, "ca_file");
        }
        target.token = token;
        /* Which organisation, for one who is in several: what is named is
         * a short name or an id, and nothing else goes into a header. */
        if (!signs)
        {
            target.organisation = option ("organisation");
            if (target.organisation.empty ())
                target.organisation = environment ("GCSE_ORGANISATION");
            if (target.organisation.size () > 64 ||
                target.organisation.find_first_not_of (
                    "abcdefghijklmnopqrstuvwxyz0123456789-") != std::string::npos)
                wrong_use ("An organisation is named by its short name (a-z, 0-9 "
                           "and -) or its id.");
        }
        target.user = option ("user");
        if (target.user.empty ())
            target.user = environment ("USER");
        if (target.user.empty ())
            target.user = "local";
        target.role = option ("role");
        if (target.role.empty ())
            target.role = "administrator";
        return target;
    }

    /* The path of the company: the one named, or the only one there is. */
    const std::string& base ()
    {
        if (!m_base.empty ())
            return m_base;
        auto company {option ("company")};
        if (company.empty ())
            if (auto named {std::getenv ("GCSE_COMPANY")})
                company = named;
        if (company.empty ())
        {
            auto all {call ("GET", "/api/v1/companies")};
            const auto& items {list (all.json, "items")};
            if (items.size () != 1)
                throw Failure {exit_usage,
                               "The server has several companies; say which with "
                               "--company."};
            company = text (items[0], "id");
        }
        m_base = "/api/v1/companies/" + company;
        return m_base;
    }

    /* --- Calling --- */

    /* A call that must succeed: a refusal ends the program with the
     * server's own words. */
    Reply call (const std::string& method, const std::string& path,
                const json::value& body = nullptr, const Headers& headers = {})
    {
        return taken (m_client.request (
            method, path, body.is_null () ? "" : json::serialize (body), headers));
    }

    Reply taken (Reply reply)
    {
        if (reply.ok () || reply.status == 304)
            return reply;
        refuse (reply);
    }

    [[noreturn]] void refuse (const Reply& reply)
    {
        int code {reply.status == 401 || reply.status == 403   ? exit_not_allowed
                  : reply.status == 409 || reply.status == 412 ? exit_conflict
                  : reply.status >= 500                        ? exit_server
                                                               : exit_refused};
        /* What "gcse login" got does not last for ever: how to get it
         * again is said, also beside an answer that is passed on as it
         * came. */
        std::string again;
        if (reply.status == 401 && m_signed_in)
            again = "The session that \"gcse login\" got is over; sign in again "
                    "with \"gcse login " + m_client.where () + "\".";
        if (m_json && !reply.body.empty ())
        {
            std::cout << reply.body << "\n";
            throw Failure {code, again};
        }
        auto detail {text (reply.json, "detail")};
        auto problem {text (reply.json, "code")};
        auto field {text (reply.json, "field")};
        std::string message {detail.empty () ? "The server answered " +
                                                   std::to_string (reply.status) + "."
                                             : detail};
        if (!problem.empty ())
            message += " (" + problem + (field.empty () ? "" : ", " + field) + ")";
        if (!again.empty ())
            message += " " + again;
        throw Failure {code, message};
    }

    /* With --json the answer as it came; true if that was done. */
    bool raw (const Reply& reply) const
    {
        if (m_json)
            std::cout << reply.body << "\n";
        return m_json;
    }

    /* --- Arguments --- */

    std::string option (const char* name) const
    {
        return m_given.count (name) ? m_given[name].as<std::string> () : "";
    }

    bool has (const char* name) const { return m_given.count (name) > 0; }

    std::string need (const char* name) const
    {
        if (!has (name))
            wrong_use (std::string {"--"} + name + " is needed.");
        return option (name);
    }

    /* "yes" or "no" as true or false. */
    bool yes_no (const char* name) const
    {
        auto value {option (name)};
        if (value == "yes" || value == "true")
            return true;
        if (value == "no" || value == "false")
            return false;
        wrong_use (std::string {"--"} + name + " is yes or no.");
    }

    std::string word (size_t index, const std::string& what) const
    {
        if (index >= m_words.size ())
            wrong_use ("It is not said " + what + ".");
        return m_words[index];
    }

    /* The words after the command. */
    std::string argument (size_t index, const std::string& what) const
    {
        return word (m_first + index, what);
    }

    size_t arguments () const
    {
        return m_words.size () > m_first ? m_words.size () - m_first : 0;
    }

    void no_more (size_t expected) const
    {
        if (arguments () > expected)
            wrong_use ("\"" + m_words[m_first + expected] + "\" is one word too many.");
    }

    /* --- Accounts by number --- */

    const json::array& accounts ()
    {
        if (!m_accounts)
            m_accounts = call ("GET", base () + "/accounts").json;
        return list (*m_accounts, "items");
    }

    /* The id of the account with this number, or with this id. */
    std::string account_id (const std::string& reference)
    {
        for (const auto& account : accounts ())
            if (text (account, "number") == reference)
                return text (account, "id");
        for (const auto& account : accounts ())
            if (text (account, "id") == reference)
                return reference;
        throw Failure {exit_refused, "There is no account " + reference + "."};
    }

    /* --- The commands --- */

    int server_info ()
    {
        no_more (0);
        auto info {call ("GET", "/api/v1/server")};
        auto health {call ("GET", "/api/v1/health")};
        if (m_json)
        {
            json::object both {{"server", info.json}, {"health", health.json}};
            std::cout << json::serialize (both) << "\n";
            return exit_ok;
        }
        pairs ({{"Program", text (info.json, "name") + " " + text (info.json, "version")},
                {"License", text (info.json, "license")},
                {"Source", text (info.json, "source")},
                {"Address", m_client.where ()},
                {"State", text (health.json, "status")}});
        return exit_ok;
    }

    /* The web client, logged in: a one-time code from the server, in an
     * address that a browser exchanges for a session. */
    /* What this program calls itself to the user who is asked to let it
     * in: plain characters, and no more than the server takes. */
    std::string own_name () const
    {
        auto name {option ("name")};
        if (name.empty ())
        {
            char host[256] {};
            name = ::gethostname (host, sizeof host - 1) == 0 && host[0]
                       ? std::string {"gcse on "} + host
                       : std::string {"gcse"};
        }
        for (auto& c : name)
            if (static_cast<unsigned char> (c) < ' ' ||
                static_cast<unsigned char> (c) > '~')
                c = '?';
        return name.substr (0, 64);
    }

    /* Sign in to a server with a code that the user types in a browser
     * where they are signed in (design 22, section 5). */
    int login ()
    {
        no_more (1);
        const auto address {m_client.where ()};
        auto codes {call ("POST", "/api/v1/device-codes",
                          json::object {{"name", own_name ()}})};
        auto device_code {text (codes.json, "device_code")};
        auto user_code {text (codes.json, "user_code")};
        auto where {text (codes.json, "verification_uri")};
        auto number {[&codes] (const char* name, int64_t otherwise)
                     {
                         auto found {codes.json.is_object ()
                                         ? codes.json.as_object ().if_contains (name)
                                         : nullptr};
                         return found && found->is_int64 () ? found->as_int64 ()
                                                             : otherwise;
                     }};
        auto life {std::clamp<int64_t> (number ("expires_in", 600), 1, 3600)};
        auto interval {std::clamp<int64_t> (number ("interval", 5), 1, 60)};
        if (device_code.empty () || user_code.empty ())
            throw Failure {exit_server, "The server gave no code to sign in with."};
        if (m_json)
            std::cout << json::serialize (json::object {
                             {"user_code", user_code},
                             {"verification_uri", where},
                             {"expires_in", life}})
                      << std::endl;
        else
            std::cout << "Open\n\n    " << shown (where)
                      << "\n\nin a browser where you are signed in, and type the "
                         "code\n\n    "
                      << shown (user_code)
                      << "\n\nWaiting for your answer there (the code is good for "
                      << life / 60 << " minutes) ..." << std::endl;
        using Steady = std::chrono::steady_clock;
        auto until {Steady::now () + std::chrono::seconds {life}};
        while (Steady::now () < until)
        {
            auto asked {m_client.request ("POST", "/api/v1/device-codes/token",
                                          json::serialize (json::object {
                                              {"device_code", device_code}}))};
            if (asked.status == 429)
                /* Asked too often: more slowly from now. */
                interval = std::min<int64_t> (interval + 5, 60);
            else if (asked.status == 403)
                throw Failure {exit_not_allowed, "The answer was no: not signed in."};
            else if (asked.status == 404)
                break;
            else if (!asked.ok ())
                refuse (asked);
            else if (text (asked.json, "status") == "approved")
            {
                auto token {text (asked.json, "token")};
                auto user {text (asked.json, "user")};
                if (token.empty ())
                    throw Failure {exit_server, "The server gave no token."};
                json::object session {{"token", token}, {"user", user}};
                if (auto expires {text (asked.json, "expires_at")}; !expires.empty ())
                    session["expires_at"] = expires;
                if (!m_client.target ().ca_file.empty ())
                    session["ca_file"] = m_client.target ().ca_file;
                m_kept.keep (address, std::move (session));
                if (m_json)
                    std::cout << json::serialize (json::object {
                                     {"status", "approved"},
                                     {"user", user},
                                     {"server", address}})
                              << "\n";
                else
                    std::cout << "Signed in to " << address << " as " << shown (user)
                              << ".\n";
                return exit_ok;
            }
            std::this_thread::sleep_for (std::chrono::seconds {interval});
        }
        throw Failure {exit_refused,
                       "Nobody answered in time: not signed in. Try again."};
    }

    /* End the session that "gcse login" got, on the server and here. What
     * is kept here is forgotten whether or not the server could be told. */
    int logout ()
    {
        no_more (1);
        const auto address {m_client.where ()};
        if (!m_kept.of (address))
            throw Failure {exit_refused, "Not signed in to " + address + "."};
        std::optional<Failure> untold;
        try
        {
            auto ended {m_client.request ("DELETE", "/api/v1/session")};
            if (!ended.ok () && ended.status != 401)
                untold = Failure {exit_server,
                                  "The server answered " +
                                      std::to_string (ended.status) + "."};
        }
        catch (const Failure& failure)
        {
            untold = failure;
        }
        m_kept.forget (address);
        if (untold)
            throw Failure {untold->code,
                           untold->message +
                               " The session is forgotten here, but the server was "
                               "not told: end it under My account in the web "
                               "client."};
        if (m_json)
            std::cout << json::serialize (json::object {{"status", "signed-out"},
                                                         {"server", address}})
                      << "\n";
        else
            std::cout << "Signed out of " << address << ".\n";
        return exit_ok;
    }

    int open ()
    {
        no_more (0);
        bool screen {std::getenv ("DISPLAY") || std::getenv ("WAYLAND_DISPLAY")};
        bool print {has ("print") || m_json || !screen};
        /* An address that is read and typed takes longer to use than one
         * that a browser is handed. */
        auto made {call ("POST", "/api/v1/session/codes",
                         json::object {{"expires_in", print ? 300 : 60}})};
        if (m_json)
        {
            std::cout << made.body << "\n";
            return exit_ok;
        }
        auto url {text (made.json, "url")};
        if (!print)
        {
            const char* argv[] {"xdg-open", url.c_str (), nullptr};
            pid_t child = 0;
            int status = 0;
            if (::posix_spawnp (&child, "xdg-open", nullptr, nullptr,
                                const_cast<char**> (argv), environ) == 0 &&
                ::waitpid (child, &status, 0) == child && WIFEXITED (status) &&
                WEXITSTATUS (status) == 0)
            {
                std::cout << "The web client is opened in the browser.\n";
                return exit_ok;
            }
        }
        std::cout << url << "\n";
        std::cerr << "Open the address in a browser on this machine within "
                  << text (made.json, "expires_in")
                  << " seconds; it logs in once.\n";
        return exit_ok;
    }

    void show_company (const json::value& company)
    {
        pairs ({{"Company", text (company, "name")},
                {"Organisation number", text (company, "organisation_number")},
                {"Legal form", text (company, "legal_form")},
                {"Id", text (company, "id")},
                {"Currency", text (company, "currency")},
                {"Language", text (company, "language")},
                {"Fiscal year starts", text (company, "fiscal_year_start")},
                {"Default series", text (company, "default_series")},
                {"Posting may wait", text (company, "deferral")},
                {"Posted through", text (company, "lock_date")},
                {"VAT reported by", text (company, "vat_period")},
                {"VAT reported from", text (company, "vat_start")}});
    }

    int company_show ()
    {
        no_more (0);
        auto company {call ("GET", base ())};
        if (!raw (company))
            show_company (company.json);
        return exit_ok;
    }

    int company_set ()
    {
        no_more (0);
        json::object change;
        for (auto [name, field] :
             {std::pair {"name", "name"},
              std::pair {"organisation-number", "organisation_number"},
              std::pair {"default-series", "default_series"},
              std::pair {"deferral", "deferral"},
              std::pair {"legal-form", "legal_form"},
              std::pair {"vat-period", "vat_period"},
              std::pair {"vat-start", "vat_start"}})
            if (has (name))
                change[field] = option (name);
        if (has ("vat-above-40-million"))
            change["vat_above_40_million"] = yes_no ("vat-above-40-million");
        for (auto [name, field] :
             {std::pair {"vat-settlement-account", "vat_settlement_account"},
              std::pair {"vat-rounding-account", "vat_rounding_account"}})
            if (has (name))
                change[field] = option (name).empty () ? std::string {}
                                                       : account_id (option (name));
        if (change.empty ())
            wrong_use ("Nothing to change is given.");
        auto current {call ("GET", base ())};
        auto changed {call ("PATCH", base (), change,
                            {{"If-Match", current.header ("etag")}})};
        if (!raw (changed))
            show_company (changed.json);
        return exit_ok;
    }

    int series_list ()
    {
        no_more (0);
        auto all {call ("GET", base () + "/series")};
        if (raw (all))
            return exit_ok;
        std::vector<std::vector<std::string>> rows;
        for (const auto& series : list (all.json, "items"))
            rows.push_back ({text (series, "code"), text (series, "period_type"),
                             text (series, "is_default") == "yes" ? "default" : "",
                             text (series, "description")});
        table ({"Code", "Numbered", "", "Description"}, rows);
        return exit_ok;
    }

    int series_add ()
    {
        json::object series {{"code", argument (0, "the code of the series")}};
        no_more (1);
        if (has ("description"))
            series["description"] = option ("description");
        if (has ("continuous"))
            series["period_type"] = "continuous";
        auto made {call ("POST", base () + "/series", series,
                         {{"Idempotency-Key", random_key ()}})};
        if (!raw (made))
            std::cout << "Series " << text (made.json, "code") << " added.\n";
        return exit_ok;
    }

    int account_list ()
    {
        no_more (0);
        auto all {call ("GET", base () + "/accounts")};
        if (raw (all))
            return exit_ok;
        std::vector<std::vector<std::string>> rows;
        for (const auto& account : list (all.json, "items"))
        {
            std::string notes;
            if (text (account, "placeholder") == "yes")
                notes += "heading ";
            if (text (account, "hidden") == "yes")
                notes += "hidden ";
            rows.push_back ({text (account, "number"), text (account, "name"),
                             text (account, "type"), text (account, "currency"),
                             notes});
        }
        std::sort (rows.begin (), rows.end ());
        table ({"Number", "Name", "Type", "Currency", ""}, rows);
        return exit_ok;
    }

    /* The charts of accounts that a company can start from. */
    int chart_list ()
    {
        no_more (0);
        auto all {call ("GET", "/api/v1/chart-templates")};
        if (raw (all))
            return exit_ok;
        std::vector<std::vector<std::string>> rows;
        for (const auto& chart : list (all.json, "items"))
            rows.push_back ({text (chart, "id"), text (chart, "title"),
                             text (chart, "begin_with")});
        table ({"Id", "Chart of accounts", "To begin with"}, rows);
        return exit_ok;
    }

    /* What a change of the chart to another edition would do. */
    Reply chart_edition_plan (const std::string& id)
    {
        return call ("GET", base () + "/chart-edition?template=" + encoded (id) +
                                "&from=" + encoded (need ("from")));
    }

    void show_chart_edition_plan (const json::value& plan)
    {
        std::cout << "The chart of accounts " << text (plan, "template")
                  << " from " << text (plan, "from") << ".\n";
        if (text (plan, "from_known") != "yes")
            std::cout << "The server does not know the chart that the company "
                         "has now, so no account is said to be gone.\n";
        std::cout << list (plan, "added").size () << " accounts are added, "
                  << list (plan, "places").size () << " moved.\n";
        std::vector<std::vector<std::string>> rows;
        for (const auto& one : list (plan, "names"))
            rows.push_back ({text (one, "key"), text (one, "old_name"),
                             text (one, "new_name")});
        if (!rows.empty ())
        {
            std::cout << "\nOther names in the chart:\n";
            table ({"Account", "Name now", "Name in the chart"}, rows);
        }
        rows.clear ();
        for (const auto& one : list (plan, "types"))
            rows.push_back ({text (one, "key"), text (one, "old_type"),
                             text (one, "new_type"),
                             text (one, "changed") == "yes" ? "" : "kept"});
        if (!rows.empty ())
        {
            std::cout << "\nOther types in the chart:\n";
            table ({"Account", "Type now", "Type in the chart", ""}, rows);
        }
        rows.clear ();
        for (const auto& one : list (plan, "gone"))
        {
            if (text (one, "heading") == "yes")
                continue;
            std::string instead;
            if (auto suggested {one.as_object ().if_contains ("suggested")})
                instead = text (*suggested, "by") +
                    (text (*suggested, "look") == "yes" ? " (look)" : "");
            rows.push_back ({text (one, "key"), text (one, "name"),
                             text (one, "used") == "yes" ? "kept" : "hidden",
                             text (one, "balance"), instead});
        }
        if (!rows.empty ())
        {
            std::cout << "\nNo longer in the chart:\n";
            table ({"Account", "Name", "", "Balance>", "Suggested instead"}, rows);
        }
        rows.clear ();
        for (const auto& one : list (plan, "back"))
            rows.push_back ({text (one, "key"), text (one, "name")});
        if (!rows.empty ())
        {
            std::cout << "\nIn the chart again:\n";
            table ({"Account", "Name"}, rows);
        }
        size_t own = 0, own_unused = 0;
        for (const auto& one : list (plan, "own"))
            if (text (one, "heading") != "yes")
            {
                ++own;
                if (text (one, "used") != "yes")
                    ++own_unused;
            }
        if (own > 0)
            std::cout << "\n" << own << " accounts are the company's own, "
                      << own_unused << " of them without vouchers.\n";
        rows.clear ();
        for (const auto& one : list (plan, "look"))
            rows.push_back ({text (one, "kind"), text (one, "name").empty ()
                                                     ? text (one, "id")
                                                     : text (one, "name"),
                             text (one, "account")});
        if (!rows.empty ())
        {
            std::cout << "\nTo look at afterwards, as they name accounts that "
                         "are no longer in the chart:\n";
            table ({"What", "Which", "Account"}, rows);
        }
    }

    int chart_plan ()
    {
        auto id {argument (0, "which chart of accounts")};
        no_more (1);
        auto plan {chart_edition_plan (id)};
        if (!raw (plan))
            show_chart_edition_plan (plan.json);
        return exit_ok;
    }

    /* The words after the chart are the accounts that get their new names,
     * and GONE=INSTEAD for an account that takes the place of another. */
    int chart_change ()
    {
        auto id {argument (0, "which chart of accounts")};
        auto plan {chart_edition_plan (id)};
        json::array names, replacements;
        std::set<std::string> replaced;
        for (size_t i = 1; i < arguments (); ++i)
        {
            auto word {argument (i, "")};
            auto equals {word.find ('=')};
            if (equals == std::string::npos)
            {
                names.emplace_back (word);
                continue;
            }
            replaced.insert (word.substr (0, equals));
            replacements.push_back (json::object {
                {"account", word.substr (0, equals)},
                {"by", word.substr (equals + 1)}});
        }
        /* What the server suggests and is certain of, where nothing else
         * was said. */
        if (has ("suggested"))
            for (const auto& one : list (plan.json, "gone"))
                if (auto suggested {one.as_object ().if_contains ("suggested")};
                    suggested && text (*suggested, "look") != "yes" &&
                    text (one, "used") == "yes" &&
                    replaced.insert (text (one, "key")).second)
                    replacements.push_back (json::object {
                        {"account", text (one, "key")},
                        {"by", text (*suggested, "by")}});
        if (!m_json)
            show_chart_edition_plan (plan.json);
        confirm ("Change the chart of accounts?");
        json::object request {{"template", id},
                              {"from", need ("from")},
                              {"plan_etag", text (plan.json, "etag")},
                              {"all_names", has ("all-names")},
                              {"hide_own_unused", has ("hide-own")},
                              {"names", std::move (names)},
                              {"replacements", std::move (replacements)}};
        auto done {call ("POST", base () + "/chart-edition", request,
                         {{"Idempotency-Key", random_key ()}})};
        m_accounts.reset ();
        if (raw (done))
            return exit_ok;
        std::cout << "\nThe chart of accounts is " << text (done.json, "template")
                  << " from " << text (done.json, "from") << ": "
                  << text (done.json, "added") << " accounts added, "
                  << text (done.json, "renamed") << " given other names, "
                  << text (done.json, "moved") << " moved, "
                  << text (done.json, "retyped") << " given another type, "
                  << text (done.json, "hidden") << " hidden, "
                  << text (done.json, "left")
                  << " marked as no longer in the chart and "
                  << text (done.json, "back") << " in it again.\n";
        if (auto voucher {text (done.json, "voucher")}; !voucher.empty ())
            std::cout << "Balances were moved by a voucher on that day.\n";
        return exit_ok;
    }

    int chart_load ()
    {
        auto id {argument (0, "which chart of accounts")};
        no_more (1);
        json::object wanted {{"template", id}};
        auto loaded {call ("POST", base () + "/chart", wanted,
                           {{"Idempotency-Key", random_key ()}})};
        m_accounts.reset ();
        if (raw (loaded))
            return exit_ok;
        std::cout << text (loaded.json, "accounts") << " accounts read from "
                  << text (loaded.json, "template") << ".\n";
        std::string skipped;
        for (const auto& number : list (loaded.json, "skipped"))
            skipped += (skipped.empty () ? "" : ", ") +
                std::string {number.as_string ()};
        if (!skipped.empty ())
            std::cout << "Not read, as their numbers were already used: "
                      << skipped << ".\n";
        return exit_ok;
    }

    void show_account (const json::value& account)
    {
        std::string parent;
        if (auto id {text (account, "parent")}; !id.empty ())
            for (const auto& other : accounts ())
                if (text (other, "id") == id)
                    parent = text (other, "number") + " " + text (other, "name");
        pairs ({{"Number", text (account, "number")},
                {"Name", text (account, "name")},
                {"Type", text (account, "type")},
                {"Currency", text (account, "currency")},
                {"Under", parent},
                {"Description", text (account, "description")},
                {"Heading", text (account, "placeholder")},
                {"Hidden", text (account, "hidden")},
                {"VAT box", text (account, "vat_box")},
                {"Reporting code", text (account, "reporting_code")},
                {"Id", text (account, "id")}});
    }

    int account_show ()
    {
        auto id {account_id (argument (0, "which account"))};
        no_more (1);
        auto account {call ("GET", base () + "/accounts/" + id)};
        if (!raw (account))
            show_account (account.json);
        return exit_ok;
    }

    void put_codes (json::object& account) const
    {
        if (has ("vat-box"))
            account["vat_box"] = option ("vat-box");
        if (has ("reporting-code"))
            account["reporting_code"] = option ("reporting-code");
    }

    int account_add ()
    {
        no_more (0);
        json::object account {{"name", need ("name")}, {"type", need ("type")}};
        for (auto name : {"number", "currency", "description"})
            if (has (name))
                account[name] = option (name);
        if (has ("parent"))
            account["parent"] = account_id (option ("parent"));
        put_codes (account);
        if (has ("placeholder"))
            account["placeholder"] = yes_no ("placeholder");
        auto made {call ("POST", base () + "/accounts", account,
                         {{"Idempotency-Key", random_key ()}})};
        if (!raw (made))
            show_account (made.json);
        return exit_ok;
    }

    int account_set ()
    {
        auto id {account_id (argument (0, "which account"))};
        no_more (1);
        json::object change;
        for (auto name : {"number", "name", "type", "description"})
            if (has (name))
                change[name] = option (name);
        if (has ("parent"))
            change["parent"] = account_id (option ("parent"));
        put_codes (change);
        for (auto name : {"placeholder", "hidden"})
            if (has (name))
                change[name] = yes_no (name);
        if (change.empty ())
            wrong_use ("Nothing to change is given.");
        auto current {call ("GET", base () + "/accounts/" + id)};
        auto changed {call ("PATCH", base () + "/accounts/" + id, change,
                            {{"If-Match", current.header ("etag")}})};
        m_accounts.reset ();
        if (!raw (changed))
            show_account (changed.json);
        return exit_ok;
    }

    int account_rm ()
    {
        auto reference {argument (0, "which account")};
        auto id {account_id (reference)};
        no_more (1);
        auto current {call ("GET", base () + "/accounts/" + id)};
        call ("DELETE", base () + "/accounts/" + id, nullptr,
              {{"If-Match", current.header ("etag")}});
        if (!m_json)
            std::cout << "Account " << reference << " removed.\n";
        return exit_ok;
    }

    /* What a voucher comes to: the sum of its debits. */
    static std::string voucher_sum (const json::value& voucher)
    {
        /* The amounts are text, to be added as text: in units of a
         * millionth, which is as fine as the API goes. */
        long long sum = 0;
        for (const auto& line : list (voucher, "lines"))
        {
            auto amount {text (line, "amount")};
            if (amount.empty () || amount.front () == '-')
                continue;
            auto point {amount.find ('.')};
            auto whole {amount.substr (0, point)};
            auto fraction {point == std::string::npos ? "" : amount.substr (point + 1)};
            fraction.resize (6, '0');
            sum += std::stoll (whole) * 1000000 + std::stoll (fraction);
        }
        char result[64];
        std::snprintf (result, sizeof result, "%lld.%02lld", sum / 1000000,
                       sum % 1000000 / 10000);
        return result;
    }

    int voucher_list ()
    {
        no_more (0);
        std::string query;
        auto add {[&query] (const std::string& name, const std::string& value)
                  { query += (query.empty () ? "?" : "&") + name + "=" + value; }};
        for (auto name : {"from", "to", "series"})
            if (has (name))
                add (name, option (name));
        if (has ("posted"))
            add ("posted", yes_no ("posted") ? "true" : "false");
        if (has ("account"))
            add ("account", account_id (option ("account")));
        if (has ("limit"))
            add ("limit", option ("limit"));
        if (auto written {as_pdf (base () + "/vouchers" + query)})
            return *written;
        std::vector<std::vector<std::string>> rows;
        std::string after;
        while (true)
        {
            auto page {call ("GET", base () + "/vouchers" + query +
                                        (after.empty () ? ""
                                                        : (query.empty () ? "?" : "&") +
                                                              std::string {"after="} +
                                                              after))};
            raw (page);
            for (const auto& voucher : list (page.json, "items"))
                rows.push_back ({text (voucher, "date"),
                                 text (voucher, "voucher").empty ()
                                     ? "-"
                                     : text (voucher, "voucher"),
                                 is_voided (voucher) ? "voided"
                                                     : voucher_sum (voucher),
                                 text (voucher, "text"), text (voucher, "id")});
            after = text (page.json, "next");
            if (after.empty () || !has ("all"))
                break;
        }
        if (m_json)
            return exit_ok;
        table ({"Date", "Voucher", "Amount>", "Text", "Id"}, rows);
        if (!after.empty ())
            std::cout << "(There are more; --all shows every one.)\n";
        return exit_ok;
    }

    /* The names of the documents on a voucher, on one line. */
    static std::string documents_on (const json::value& voucher)
    {
        std::string names;
        if (auto documents {voucher.as_object ().if_contains ("documents")})
            for (const auto& document : documents->as_array ())
                names += (names.empty () ? "" : ", ") + text (document, "name") +
                    (document.as_object ().at ("struck").as_bool ()
                         ? " (struck out: " + text (document, "reason") + ")"
                         : "");
        return names;
    }

    /* Where an imported voucher was before, on one line. */
    static std::string origin_of (const json::value& voucher)
    {
        auto origin {voucher.as_object ().if_contains ("origin")};
        if (!origin)
            return "";
        auto line {text (*origin, "voucher") + ", import " + text (*origin, "import")};
        if (!text (*origin, "program").empty ())
            line += " from " + text (*origin, "program");
        if (!text (*origin, "entered").empty ())
            line += ", entered there " + text (*origin, "entered");
        if (!text (*origin, "signature").empty ())
            line += " by " + text (*origin, "signature");
        return line;
    }

    /* What a line is about: "1 N Norr, 6 P1". */
    static std::string objects_on (const json::value& line)
    {
        std::string all;
        if (auto objects {line.as_object ().if_contains ("objects")})
            for (const auto& one : objects->as_array ())
                all += (all.empty () ? "" : ", ") + text (one, "dimension") + " " +
                    text (one, "code") +
                    (text (one, "name").empty () ? "" : " " + text (one, "name"));
        return all;
    }

    static bool is_voided (const json::value& voucher)
    {
        return voucher.at ("voided").as_bool ();
    }

    void show_voucher (const json::value& voucher)
    {
        pairs ({{"Voucher", text (voucher, "voucher").empty ()
                                ? "not posted"
                                : text (voucher, "voucher")},
                {"Date", text (voucher, "date")},
                {"Text", text (voucher, "text")},
                {"Series", text (voucher, "series")},
                {"Entered", text (voucher, "entered_at")},
                {"Made for", voucher.as_object ().contains ("of")
                                 ? text (voucher.as_object ().at ("of"), "kind") +
                                     " " + text (voucher.as_object ().at ("of"), "number")
                                 : ""},
                {"Corrects", text (voucher, "corrects")},
                {"Corrected by", text (voucher, "corrected_by")},
                {"Replaces", text (voucher, "replaces")},
                {"Signed", text (voucher, "signature")},
                {"Reason", text (voucher, "reason")},
                {"VAT period", text (voucher, "vat_period")},
                {"Moves the VAT of", text (voucher, "vat_transfer")},
                {"Imported", origin_of (voucher)},
                {"Documents", documents_on (voucher)},
                {"Bank lines", bank_lines_on (voucher)},
                {"Id", text (voucher, "id")}});
        if (is_voided (voucher))
        {
            std::cout << "\nThe voucher was voided before it was imported.\n";
            return;
        }
        std::vector<std::vector<std::string>> rows;
        bool any_objects {false};
        for (const auto& line : list (voucher, "lines"))
        {
            auto amount {text (line, "amount")};
            bool credit {!amount.empty () && amount.front () == '-'};
            rows.push_back ({text (line, "account_number"),
                             text (line, "account_name"),
                             credit ? "" : amount, credit ? amount.substr (1) : "",
                             text (line, "foreign_amount"), text (line, "text")});
            any_objects |= !objects_on (line).empty ();
        }
        std::vector<std::string> head {"Account", "Name", "Debit>", "Credit>",
                                       "Foreign>", "Text"};
        if (any_objects)
        {
            head.push_back ("Objects");
            size_t row {0};
            for (const auto& line : list (voucher, "lines"))
                rows[row++].push_back (objects_on (line));
        }
        std::cout << "\n";
        table (head, rows);
    }

    int voucher_show ()
    {
        auto voucher {call ("GET", base () + "/vouchers/" +
                                       argument (0, "which voucher"))};
        no_more (1);
        if (!raw (voucher))
            show_voucher (voucher.json);
        return exit_ok;
    }

    /* The voucher that the command line describes, from the word
     * @a first on: ACCOUNT:AMOUNT[@FOREIGN] for each line. */
    json::value described_voucher (size_t first)
    {
        if (has ("stdin"))
        {
            no_more (first);
            std::stringstream content;
            content << std::cin.rdbuf ();
            std::error_code failure;
            auto voucher = json::parse (content.str (), failure);
            if (failure)
                wrong_use ("What came on standard in is not JSON.");
            return voucher;
        }
        json::object voucher {{"date", need ("date")}};
        if (has ("text"))
            voucher["text"] = option ("text");
        if (has ("series"))
            voucher["series"] = option ("series");
        if (has ("vat-period"))
            voucher["vat_period"] = option ("vat-period");
        json::array lines;
        for (size_t i = first; i < arguments (); ++i)
        {
            auto spec {argument (i, "")};
            auto colon {spec.find (':')};
            if (colon == std::string::npos || colon == 0 || colon + 1 == spec.size ())
                wrong_use ("\"" + spec + "\" is not a line: ACCOUNT:AMOUNT is "
                           "expected.");
            auto amount {spec.substr (colon + 1)};
            std::replace (amount.begin (), amount.end (), ',', '.');
            json::object line {{"account", account_id (spec.substr (0, colon))}};
            if (auto at {amount.find ('@')}; at != std::string::npos)
            {
                line["foreign_amount"] = amount.substr (at + 1);
                amount.erase (at);
            }
            line["amount"] = amount;
            lines.push_back (std::move (line));
        }
        if (lines.empty ())
            wrong_use ("The voucher has no lines: ACCOUNT:AMOUNT for each.");
        voucher["lines"] = std::move (lines);
        return voucher;
    }

    int voucher_add ()
    {
        auto voucher {described_voucher (0)};
        auto made {call ("POST", base () + "/vouchers", voucher,
                         {{"Idempotency-Key", random_key ()}})};
        if (!raw (made))
            show_voucher (made.json);
        return exit_ok;
    }

    int voucher_set ()
    {
        auto id {argument (0, "which voucher")};
        auto voucher {described_voucher (1)};
        auto current {call ("GET", base () + "/vouchers/" + id)};
        auto changed {call ("PUT", base () + "/vouchers/" + id, voucher,
                            {{"If-Match", current.header ("etag")}})};
        if (!raw (changed))
            show_voucher (changed.json);
        return exit_ok;
    }

    int voucher_rm ()
    {
        auto id {argument (0, "which voucher")};
        no_more (1);
        auto current {call ("GET", base () + "/vouchers/" + id)};
        call ("DELETE", base () + "/vouchers/" + id, nullptr,
              {{"If-Match", current.header ("etag")}});
        if (!m_json)
            std::cout << "Voucher removed.\n";
        return exit_ok;
    }

    int voucher_correct ()
    {
        auto id {argument (0, "which voucher")};
        no_more (1);
        json::object request {{"date", need ("date")}, {"reason", need ("reason")}};
        if (has ("replace"))
            request["with_replacement"] = true;
        if (has ("vat-period"))
            request["vat_period"] = option ("vat-period");
        auto made {call ("POST", base () + "/vouchers/" + id + "/correction",
                         request, {{"Idempotency-Key", random_key ()}})};
        if (raw (made))
            return exit_ok;
        show_voucher (made.json.as_object ().at ("correction"));
        if (auto replacement {made.json.as_object ().if_contains ("replacement")})
        {
            std::cout << "\nA copy to put right:\n";
            show_voucher (*replacement);
        }
        return exit_ok;
    }

    /* How a line of a template gets its amount, as it is written on the
     * command line. */
    static std::string share_of (const json::value& line)
    {
        auto share {text (line, "share")};
        if (share == "rest")
            return "=";
        std::string written {text (line, "side") == "credit" ? "-" : ""};
        written += text (line, "value");
        return share == "percent" ? written + "%" : written;
    }

    /* The id of the template with this name, or with this id. */
    std::string template_id (const std::string& reference)
    {
        auto all {call ("GET", base () + "/voucher-templates")};
        for (const auto& one : list (all.json, "items"))
            if (text (one, "name") == reference)
                return text (one, "id");
        for (const auto& one : list (all.json, "items"))
            if (text (one, "id") == reference)
                return reference;
        throw Failure {exit_refused, "There is no template " + reference + "."};
    }

    void show_template (const json::value& made)
    {
        pairs ({{"Name", text (made, "name")},
                {"Text", text (made, "text")},
                {"Series", text (made, "series")},
                {"Id", text (made, "id")}});
        std::cout << "\n";
        std::vector<std::vector<std::string>> rows;
        for (const auto& line : list (made, "lines"))
            rows.push_back ({text (line, "account_number"),
                             text (line, "account_name"), share_of (line),
                             text (line, "text")});
        table ({"Account", "Name", "Share", "Text"}, rows);
    }

    int template_list ()
    {
        no_more (0);
        auto all {call ("GET", base () + "/voucher-templates")};
        if (raw (all))
            return exit_ok;
        std::vector<std::vector<std::string>> rows;
        for (const auto& one : list (all.json, "items"))
        {
            std::string lines;
            for (const auto& line : list (one, "lines"))
                lines += (lines.empty () ? "" : " ") +
                    text (line, "account_number") + ":" + share_of (line);
            rows.push_back ({text (one, "name"), text (one, "series"), lines});
        }
        table ({"Name", "Series", "Lines"}, rows);
        return exit_ok;
    }

    int template_show ()
    {
        auto id {template_id (argument (0, "which template"))};
        no_more (1);
        auto made {call ("GET", base () + "/voucher-templates/" + id)};
        if (!raw (made))
            show_template (made.json);
        return exit_ok;
    }

    int template_add ()
    {
        json::value wanted;
        if (has ("stdin"))
        {
            no_more (0);
            std::stringstream content;
            content << std::cin.rdbuf ();
            std::error_code failure;
            wanted = json::parse (content.str (), failure);
            if (failure)
                wrong_use ("What came on standard in is not JSON.");
        }
        else
        {
            json::object made {{"name", argument (0, "what to call the template")}};
            if (has ("text"))
                made["text"] = option ("text");
            if (has ("series"))
                made["series"] = option ("series");
            json::array lines;
            for (size_t i = 1; i < arguments (); ++i)
            {
                auto spec {argument (i, "")};
                auto colon {spec.find (':')};
                if (colon == std::string::npos || colon == 0 ||
                    colon + 1 == spec.size ())
                    wrong_use ("\"" + spec + "\" is not a line: ACCOUNT:SHARE is "
                               "expected.");
                json::object line {
                    {"account", account_id (spec.substr (0, colon))}};
                auto share {spec.substr (colon + 1)};
                std::replace (share.begin (), share.end (), ',', '.');
                if (share == "=")
                    line["share"] = "rest";
                else
                {
                    line["side"] = share.front () == '-' ? "credit" : "debit";
                    if (share.front () == '-' || share.front () == '+')
                        share.erase (0, 1);
                    line["share"] = !share.empty () && share.back () == '%'
                        ? "percent" : "amount";
                    if (!share.empty () && share.back () == '%')
                        share.pop_back ();
                    line["value"] = share;
                }
                lines.push_back (std::move (line));
            }
            if (lines.empty ())
                wrong_use ("The template has no lines: ACCOUNT:SHARE for each.");
            made["lines"] = std::move (lines);
            wanted = std::move (made);
        }
        auto made {call ("POST", base () + "/voucher-templates", wanted,
                         {{"Idempotency-Key", random_key ()}})};
        if (!raw (made))
            show_template (made.json);
        return exit_ok;
    }

    int template_rm ()
    {
        auto reference {argument (0, "which template")};
        auto id {template_id (reference)};
        no_more (1);
        auto current {call ("GET", base () + "/voucher-templates/" + id)};
        call ("DELETE", base () + "/voucher-templates/" + id, nullptr,
              {{"If-Match", current.header ("etag")}});
        if (!m_json)
            std::cout << "Template " << reference << " removed.\n";
        return exit_ok;
    }

    /* --- Supporting documents --- */

    static std::string encoded (const std::string& value)
    {
        std::string result;
        for (unsigned char c : value)
            if (std::isalnum (c) || c == '-' || c == '_' || c == '.' || c == '~')
                result += static_cast<char> (c);
            else
            {
                char hex[4];
                std::snprintf (hex, sizeof hex, "%%%02X", c);
                result += hex;
            }
        return result;
    }

    /* The path of the document with this number, or with this id. */
    std::string document_path (const std::string& reference)
    {
        auto path {base () + "/documents"};
        if (reference.size () > 12 ||
            reference.find_first_not_of ("0123456789") != std::string::npos)
            return path + "/" + encoded (reference);
        /* The list goes on from the number before it. */
        auto number {std::stoll (reference)};
        auto page {call ("GET", path + "?limit=1" +
                                    (number > 1 ? "&after=" +
                                                      std::to_string (number - 1)
                                                : ""))};
        for (const auto& document : list (page.json, "items"))
            if (text (document, "number") == std::to_string (number))
                return path + "/" + text (document, "id");
        throw Failure {exit_refused, "There is no document " + reference + "."};
    }

    static std::string size_of (const json::value& document)
    {
        auto bytes {document.as_object ().at ("size").to_number<double> ()};
        char shown[32];
        std::snprintf (shown, sizeof shown, bytes < 1e6 ? "%.0f kB" : "%.1f MB",
                       bytes < 1e6 ? std::max (bytes / 1e3, 1.0) : bytes / 1e6);
        return shown;
    }

    void show_document (const json::value& document)
    {
        std::string vouchers;
        for (const auto& voucher : list (document, "vouchers"))
        {
            auto number {text (voucher, "voucher")};
            vouchers += (vouchers.empty () ? "" : ", ") +
                (number.empty () ? text (voucher, "date") + " " +
                                       text (voucher, "text") + " (not posted)"
                                 : number);
            if (voucher.as_object ().at ("struck").as_bool ())
                vouchers += " (struck out: " + text (voucher, "reason") + ")";
        }
        pairs ({{"Number", text (document, "number")},
                {"Name", text (document, "name")},
                {"Kind", text (document, "kind")},
                {"Size", size_of (document)},
                {"Note", text (document, "note")},
                {"Added", text (document, "added_at") + " " +
                              text (document, "added_by")},
                {"Vouchers", vouchers.empty () ? "none" : vouchers},
                {"SHA-256", text (document, "sha256")},
                {"Id", text (document, "id")}});
    }

    static std::string content_of (const std::string& file)
    {
        std::ifstream in {file, std::ios::binary};
        std::stringstream content;
        content << in.rdbuf ();
        if (!in || content.str ().empty ())
            throw Failure {exit_usage, file + " cannot be read, or is empty."};
        return content.str ();
    }

    int document_add ()
    {
        argument (0, "which file");
        if (has ("name") && arguments () > 1)
            wrong_use ("--name is for one file.");
        for (size_t i = 0; i < arguments (); ++i)
        {
            auto file {argument (i, "which file")};
            auto content {content_of (file)};
            auto name {has ("name") ? option ("name")
                                    : file.substr (file.rfind ('/') + 1)};
            auto path {base () + "/documents?name=" + encoded (name)};
            for (auto more : {"note", "voucher"})
                if (has (more))
                    path += std::string {"&"} + more + "=" + encoded (option (more));
            auto made {taken (m_client.request (
                "POST", path, content,
                {{"Content-Type", "application/octet-stream"},
                 {"Idempotency-Key", random_key ()}}))};
            if (raw (made))
                continue;
            std::cout << "Document " << text (made.json, "number") << " added: "
                      << text (made.json, "name") << ".\n";
            if (made.json.as_object ().contains ("same_file"))
                std::cout << "(The same file is there already.)\n";
        }
        return exit_ok;
    }

    int document_list ()
    {
        no_more (0);
        std::string query {"?order=asc"};
        if (has ("inbox"))
            query += "&inbox=true";
        for (auto name : {"text", "limit"})
            if (has (name))
                query += std::string {"&"} + name + "=" + encoded (option (name));
        std::vector<std::vector<std::string>> rows;
        std::string after;
        do
        {
            auto page {call ("GET", base () + "/documents" + query +
                                        (after.empty () ? "" : "&after=" + after))};
            raw (page);
            for (const auto& document : list (page.json, "items"))
            {
                const auto& vouchers {list (document, "vouchers")};
                rows.push_back ({text (document, "number"), text (document, "name"),
                                 size_of (document),
                                 vouchers.empty () ? "inbox"
                                     : vouchers.size () > 1
                                         ? std::to_string (vouchers.size ()) + " vouchers"
                                     : text (vouchers[0], "voucher").empty ()
                                         ? "not posted"
                                         : text (vouchers[0], "voucher"),
                                 text (document, "note")});
            }
            after = text (page.json, "next");
        } while (!after.empty () && has ("all"));
        if (m_json)
            return exit_ok;
        table ({"No>", "Name", "Size>", "Voucher", "Note"}, rows);
        if (!after.empty ())
            std::cout << "(There are more; --all shows every one.)\n";
        return exit_ok;
    }

    int document_show ()
    {
        auto document {call ("GET", document_path (argument (0, "which document")))};
        no_more (1);
        if (!raw (document))
            show_document (document.json);
        return exit_ok;
    }

    int document_get ()
    {
        auto path {document_path (argument (0, "which document"))};
        no_more (1);
        auto where {need ("output")};
        return write_out (call ("GET", path + "/content?download=true").body, where);
    }

    /* A file that the server gave, to where it was asked for. It is for
     * this user: what is in it is out of the books, and whoever wants
     * others on the machine to read it says so afterwards. */
    int write_out (const std::string& content, const std::string& where) const
    {
        if (where == "-")
        {
            std::cout << content;
            return exit_ok;
        }
        /* Nothing that is there is written over. */
        auto file {::open (where.c_str (),
                           O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600)};
        auto out {file < 0 ? nullptr : ::fdopen (file, "wb")};
        if (!out)
            throw Failure {exit_usage, where + " is there already, or cannot be "
                                               "written."};
        bool written {std::fwrite (content.data (), 1, content.size (), out) ==
                      content.size ()};
        written = std::fclose (out) == 0 && written;
        if (!written)
            throw Failure {exit_usage, where + " could not be written."};
        if (!m_json)
            std::cout << "Written to " << where << ".\n";
        return exit_ok;
    }

    int document_set ()
    {
        auto path {document_path (argument (0, "which document"))};
        no_more (1);
        json::object change;
        for (auto name : {"name", "note"})
            if (has (name))
                change[name] = option (name);
        if (change.empty ())
            wrong_use ("--name or --note is needed.");
        auto current {call ("GET", path)};
        auto changed {call ("PATCH", path, change,
                            {{"If-Match", current.header ("etag")}})};
        if (!raw (changed))
            show_document (changed.json);
        return exit_ok;
    }

    /* Something about a document on a voucher: both have to be said. */
    int document_on_voucher (const std::string& method, const std::string& what,
                             const json::value& body, const std::string& done)
    {
        auto document {document_path (argument (0, "which document"))};
        auto voucher {argument (1, "which voucher")};
        no_more (2);
        auto reply {call (method,
                          base () + "/vouchers/" + encoded (voucher) + "/documents/" +
                              document.substr (document.rfind ('/') + 1) + what,
                          body)};
        if (!raw (reply))
            std::cout << "Document " << argument (0, "") << " " << done << ".\n";
        return exit_ok;
    }

    int document_link ()
    {
        return document_on_voucher ("PUT", "", nullptr, "put on the voucher");
    }

    int document_unlink ()
    {
        return document_on_voucher ("DELETE", "", nullptr, "taken off the voucher");
    }

    int document_strike ()
    {
        return document_on_voucher ("POST", "/strike",
                                    json::object {{"reason", need ("reason")}},
                                    "struck out on the voucher");
    }

    int document_rm ()
    {
        auto path {document_path (argument (0, "which document"))};
        no_more (1);
        auto current {call ("GET", path)};
        call ("DELETE", path, nullptr, {{"If-Match", current.header ("etag")}});
        if (!m_json)
            std::cout << "Document " << text (current.json, "number") << " deleted.\n";
        return exit_ok;
    }

    int document_check ()
    {
        no_more (0);
        auto found {call ("POST", base () + "/documents/check")};
        const auto& faults {list (found.json, "faults")};
        if (!raw (found))
        {
            std::cout << text (found.json, "files") << " files read, "
                      << faults.size () << " faults.\n";
            for (const auto& fault : faults)
                std::cout << text (fault, "document") << ": " << text (fault, "fault")
                          << "\n";
            if (auto unknown {text (found.json, "unknown")}; unknown != "0")
                std::cout << unknown << " files belong to no document.\n";
        }
        return faults.empty () ? exit_ok : exit_refused;
    }

    int lock_status ()
    {
        no_more (0);
        auto status {call ("GET", base () + "/lock")};
        if (raw (status))
            return exit_ok;
        auto posted {text (status.json, "lock_date")};
        const auto& overdue {status.json.as_object ().at ("overdue")};
        pairs ({{"Posted through", posted.empty () ? "nothing is posted" : posted},
                {"Overdue, cash", text (overdue, "cash")},
                {"Overdue, other", text (overdue, "other")},
                {"Oldest overdue", text (overdue, "oldest")}});
        return exit_ok;
    }

    void show_plan (const json::value& plan)
    {
        std::cout << "Through " << text (plan, "date") << ": "
                  << vouchers (text (plan, "total")) << " to post.\n";
        std::vector<std::vector<std::string>> rows;
        for (const auto& group : list (plan, "groups"))
            rows.push_back ({text (group, "series"), text (group, "period"),
                             text (group, "count"), text (group, "first_number")});
        if (!rows.empty ())
            table ({"Series", "Period", "Vouchers>", "First number>"}, rows);
        for (const auto& end : list (plan, "cash_closings"))
            std::cout << "The invoices that were not paid on " << end.as_string ().c_str ()
                      << " are not entered. After this it is too late: see "
                         "\"cash-closing show\".\n";
    }

    int lock_plan ()
    {
        auto date {argument (0, "through which date")};
        no_more (1);
        auto plan {call ("GET", base () + "/lock/plan?date=" + date)};
        if (!raw (plan))
            show_plan (plan.json);
        return exit_ok;
    }

    /* Posting cannot be undone: asked for once more, unless --yes. */
    void confirm (const std::string& question)
    {
        if (has ("yes"))
            return;
        if (!::isatty (STDIN_FILENO))
            throw Failure {exit_usage,
                           "This cannot be undone, and there is nobody to ask: "
                           "give --yes to go ahead."};
        std::cerr << question << " This cannot be undone. [y/N] ";
        std::string answer;
        std::getline (std::cin, answer);
        if (answer != "y" && answer != "Y" && answer != "yes")
            throw Failure {exit_refused, "Nothing was done."};
    }

    int lock_run ()
    {
        auto date {argument (0, "through which date")};
        no_more (1);
        auto plan {call ("GET", base () + "/lock/plan?date=" + date)};
        if (!m_json)
            show_plan (plan.json);
        confirm ("Post " + vouchers (text (plan.json, "total")) + " through " + date +
                 "?");
        /* The plan that was shown is the plan that is carried out: if
         * something came in between, the server says so and posts nothing. */
        auto done {call ("POST", base () + "/lock",
                         json::object {{"date", date},
                                       {"plan_etag", text (plan.json, "etag")}})};
        if (!raw (done))
            std::cout << vouchers (text (done.json, "posted")) << " posted through "
                      << text (done.json, "date") << ".\n";
        return exit_ok;
    }

    int year_list ()
    {
        no_more (0);
        auto years {call ("GET", base () + "/fiscal-years")};
        if (raw (years))
            return exit_ok;
        std::vector<std::vector<std::string>> rows;
        for (const auto& year : list (years.json, "items"))
            rows.push_back ({text (year, "key"), text (year, "start"),
                             text (year, "end"),
                             text (year, "closed") == "yes"
                                 ? "closed" + (text (year, "closed_by").empty ()
                                                   ? std::string {}
                                                   : " by " + text (year, "closed_by"))
                                 : text (year, "stored") == "yes" ? "open"
                                                                  : "not defined"});
        table ({"Year", "From", "To", ""}, rows);
        return exit_ok;
    }

    int year_add ()
    {
        json::object year {{"start", argument (0, "the first day of the year")},
                           {"end", argument (1, "the last day of the year")}};
        no_more (2);
        auto made {call ("POST", base () + "/fiscal-years", year,
                         {{"Idempotency-Key", random_key ()}})};
        if (!raw (made))
            std::cout << "Fiscal year " << text (made.json, "key") << " ("
                      << text (made.json, "start") << " to "
                      << text (made.json, "end") << ") added.\n";
        return exit_ok;
    }

    int year_result ()
    {
        auto key {argument (0, "which fiscal year")};
        no_more (1);
        json::object request {
            {"result_account", account_id (need ("result-account"))},
            {"equity_account", account_id (need ("equity-account"))},
            {"text", has ("text") ? option ("text") : "Årets resultat"}};
        auto made {call ("POST", base () + "/fiscal-years/" + key + "/result-voucher",
                         request, {{"Idempotency-Key", random_key ()}})};
        if (!raw (made))
            show_voucher (made.json);
        return exit_ok;
    }

    int year_close ()
    {
        auto key {argument (0, "which fiscal year")};
        no_more (1);
        std::string end;
        for (const auto& year : list (call ("GET", base () + "/fiscal-years").json,
                                      "items"))
            if (text (year, "key") == key)
                end = text (year, "end");
        if (end.empty ())
            throw Failure {exit_refused, "There is no fiscal year " + key + "."};
        auto plan {call ("GET", base () + "/lock/plan?date=" + end)};
        if (!m_json)
            show_plan (plan.json);
        confirm ("Close the fiscal year " + key + "?");
        auto done {call ("POST", base () + "/fiscal-years/" + key + "/close")};
        if (!raw (done))
            std::cout << "Fiscal year " << key << " closed; "
                      << vouchers (text (done.json, "posted")) << " posted.\n";
        return exit_ok;
    }

    int history ()
    {
        no_more (0);
        std::vector<std::vector<std::string>> rows;
        std::string after;
        std::string limit {has ("limit") ? "limit=" + option ("limit") : ""};
        while (true)
        {
            std::string query {limit};
            if (!after.empty ())
                query += (query.empty () ? "" : "&") + std::string {"after="} + after;
            auto page {call ("GET", base () + "/history" +
                                        (query.empty () ? "" : "?" + query))};
            raw (page);
            for (const auto& event : list (page.json, "items"))
                rows.push_back ({text (event, "number"), text (event, "at"),
                                 text (event, "signature"), text (event, "type"),
                                 text (event, "text")});
            after = text (page.json, "next");
            if (after.empty () || !has ("all"))
                break;
        }
        if (m_json)
            return exit_ok;
        table ({"No>", "When", "By", "What", "Text"}, rows);
        if (!after.empty ())
            std::cout << "(There is more; --all shows everything.)\n";
        return exit_ok;
    }

    int verify ()
    {
        no_more (0);
        auto result {call ("POST", base () + "/verify")};
        const auto& issues {list (result.json, "issues")};
        if (raw (result))
            return issues.empty () ? exit_ok : exit_conflict;
        if (issues.empty ())
        {
            std::cout << "The books are in order.\n";
            return exit_ok;
        }
        std::vector<std::vector<std::string>> rows;
        for (const auto& issue : issues)
            rows.push_back ({text (issue, "code"), text (issue, "series"),
                             text (issue, "period"), text (issue, "number"),
                             text (issue, "voucher")});
        table ({"Finding", "Series", "Period", "Number>", "Voucher"}, rows);
        return exit_conflict;
    }

    /* --- Reports --- */

    /* What narrows a report, as the end of its address: "from" and "to"
     * when they are given, and --posted. */
    std::string report_query (const std::string& from, const std::string& to)
    {
        std::string query;
        auto add {[&query] (const std::string& name, const std::string& value)
                  { query += (query.empty () ? "?" : "&") + name + "=" + value; }};
        if (!from.empty ())
            add ("from", encoded (from));
        if (!to.empty ())
            add ("to", encoded (to));
        if (has ("posted"))
            add ("posted", yes_no ("posted") ? "true" : "false");
        return query;
    }

    /* With --pdf the report is written to a file, and that is all that is
     * done: the result when it was, and nothing when the report is to be
     * shown here. */
    std::optional<int> as_pdf (const std::string& address)
    {
        if (!has ("pdf"))
        {
            if (has ("language"))
                wrong_use ("--language goes with --pdf.");
            if (has ("output"))
                wrong_use ("--output goes with --pdf.");
            return std::nullopt;
        }
        if (m_json)
            wrong_use ("--json and --pdf are not given together.");
        auto where {need ("output")};
        auto asked {address + (address.find ('?') == std::string::npos ? "?" : "&") +
                    "format=pdf"};
        if (has ("language"))
            asked += "&language=" + encoded (option ("language"));
        return write_out (call ("GET", asked).body, where);
    }

    int report_trial_balance ()
    {
        auto from {argument (0, "from which date")};
        auto to {argument (1, "to which date")};
        no_more (2);
        auto address {base () + "/reports/trial-balance" + report_query (from, to)};
        if (auto written {as_pdf (address)})
            return *written;
        auto report {call ("GET", address)};
        if (raw (report))
            return exit_ok;
        std::vector<std::vector<std::string>> rows;
        for (const auto& row : list (report.json, "rows"))
            rows.push_back ({text (row, "number"), text (row, "name"),
                             text (row, "opening"), text (row, "debit"),
                             text (row, "credit"), text (row, "closing")});
        rows.push_back ({"", "", "", text (report.json, "debit"),
                         text (report.json, "credit"), ""});
        std::cout << "Trial balance " << text (report.json, "from") << " to "
                  << text (report.json, "to") << ", "
                  << text (report.json, "currency") << "\n\n";
        table ({"Account", "Name", "Opening>", "Debit>", "Credit>", "Closing>"}, rows);
        return exit_ok;
    }

    /* The lines of an account of the ledger, as rows. */
    static void ledger_rows (const json::value& lines,
                             std::vector<std::vector<std::string>>& rows)
    {
        for (const auto& line : lines.as_array ())
            rows.push_back ({text (line, "date"),
                             text (line, "voucher").empty () ? "-"
                                                             : text (line, "voucher"),
                             text (line, "text"), text (line, "amount"),
                             text (line, "balance")});
    }

    int report_ledger ()
    {
        auto account {account_id (argument (0, "which account"))};
        auto from {argument (1, "from which date")};
        auto to {argument (2, "to which date")};
        no_more (3);
        auto address {base () + "/reports/ledger" + report_query (from, to) +
                      "&account=" + encoded (account)};
        if (auto written {as_pdf (address)})
            return *written;
        std::vector<std::vector<std::string>> rows;
        std::string after;
        json::value first;
        while (true)
        {
            auto page {call ("GET",
                             address + (after.empty () ? "" : "&after=" + after))};
            raw (page);
            if (first.is_null ())
                first = page.json;
            ledger_rows (page.json.as_object ().at ("lines"), rows);
            after = text (page.json, "next");
            if (after.empty ())
                break;
        }
        if (m_json)
            return exit_ok;
        const auto& described {first.as_object ().at ("account")};
        std::cout << text (described, "number") << " " << text (described, "name")
                  << ", " << text (first, "from") << " to " << text (first, "to")
                  << "\n\n";
        rows.insert (rows.begin (), {"", "", "Opening balance", "", text (first, "opening")});
        rows.push_back ({"", "", "Closing balance", "", text (first, "closing")});
        table ({"Date", "Voucher", "Text", "Amount>", "Balance>"}, rows);
        return exit_ok;
    }

    /* The whole ledger. An account whose lines did not fit on a page of the
     * answer goes on on the next one, and is one account here. */
    int report_general_ledger ()
    {
        auto from {argument (0, "from which date")};
        auto to {argument (1, "to which date")};
        no_more (2);
        auto address {base () + "/reports/general-ledger" + report_query (from, to)};
        if (auto written {as_pdf (address)})
            return *written;
        struct Section
        {
            std::string id;
            std::string title;
            std::string opening;
            std::string closing;
            std::vector<std::vector<std::string>> rows;
        };
        std::vector<Section> sections;
        std::string after;
        json::value first;
        while (true)
        {
            auto page {call ("GET",
                             address + (after.empty () ? "" : "&after=" + after))};
            raw (page);
            if (first.is_null ())
                first = page.json;
            for (const auto& part : list (page.json, "accounts"))
            {
                const auto& account {part.as_object ().at ("account")};
                if (sections.empty () || sections.back ().id != text (account, "id"))
                    sections.push_back ({text (account, "id"),
                                         text (account, "number") + " " +
                                             text (account, "name"),
                                         text (part, "opening"),
                                         text (part, "closing"),
                                         {}});
                ledger_rows (part.as_object ().at ("lines"), sections.back ().rows);
            }
            after = text (page.json, "next");
            if (after.empty ())
                break;
        }
        if (m_json)
            return exit_ok;
        std::cout << "General ledger " << text (first, "from") << " to "
                  << text (first, "to") << ", " << text (first, "currency") << "\n";
        for (auto& section : sections)
        {
            std::cout << "\n" << section.title << "\n";
            section.rows.insert (section.rows.begin (),
                                 {"", "", "Opening balance", "", section.opening});
            section.rows.push_back ({"", "", "Closing balance", "", section.closing});
            table ({"Date", "Voucher", "Text", "Amount>", "Balance>"}, section.rows);
        }
        return exit_ok;
    }

    /* The balance report or the result report. */
    int statement (const char* which, const char* title)
    {
        auto from {argument (0, "from which date")};
        auto to {argument (1, "to which date")};
        no_more (2);
        auto address {base () + "/reports/" + which + report_query (from, to)};
        if (has ("compare"))
            address += "&compare=previous-year";
        if (has ("layout"))
            address += "&layout=" + encoded (option ("layout"));
        if (auto written {as_pdf (address)})
            return *written;
        auto report {call ("GET", address)};
        if (raw (report))
            return exit_ok;
        static const std::map<std::string, std::string> headings {
            {"opening", "Opening"},
            {"period", "Period"},
            {"closing", "Closing"},
            {"previous-closing", "Closing the year before"},
            {"year", "Year"},
            {"previous-period", "Period the year before"},
            {"previous-year", "Year before"},
        };
        std::vector<std::string> names {""};
        for (const auto& column : list (report.json, "columns"))
        {
            auto found {headings.find (text (column, "id"))};
            names.push_back (
                (found == headings.end () ? text (column, "id") : found->second) + ">");
        }
        std::vector<std::vector<std::string>> rows;
        for (const auto& row : list (report.json, "rows"))
        {
            auto level {row.as_object ().at ("level").to_number<size_t> ()};
            auto number {text (row, "number")};
            std::vector<std::string> cells {std::string (2 * level, ' ') +
                                            (number.empty () ? "" : number + " ") +
                                            text (row, "label")};
            for (const auto& amount : list (row, "amounts"))
                cells.push_back (std::string {amount.as_string ()});
            rows.push_back (std::move (cells));
        }
        std::cout << title << " " << text (report.json, "from") << " to "
                  << text (report.json, "to") << ", "
                  << text (report.json, "currency") << "\n\n";
        table (names, rows);
        return exit_ok;
    }

    int report_balance () { return statement ("balance", "Balance report"); }
    int report_result () { return statement ("result", "Result report"); }

    /* The vouchers in the order that they were entered, whatever their
     * dates. */
    int report_journal ()
    {
        no_more (0);
        auto query {report_query (option ("from"), option ("to"))};
        auto address {base () + "/vouchers" + query + (query.empty () ? "?" : "&") +
                      "sort=entered"};
        if (auto written {as_pdf (address)})
            return *written;
        std::vector<std::vector<std::string>> rows;
        std::string after;
        while (true)
        {
            auto page {call ("GET",
                             address + (after.empty () ? "" : "&after=" + after))};
            raw (page);
            for (const auto& voucher : list (page.json, "items"))
                rows.push_back ({text (voucher, "entered_at"), text (voucher, "date"),
                                 text (voucher, "voucher").empty ()
                                     ? "-"
                                     : text (voucher, "voucher"),
                                 is_voided (voucher) ? "voided"
                                                     : voucher_sum (voucher),
                                 text (voucher, "text"), text (voucher, "id")});
            after = text (page.json, "next");
            if (after.empty ())
                break;
        }
        if (m_json)
            return exit_ok;
        table ({"Entered", "Date", "Voucher", "Amount>", "Text", "Id"}, rows);
        return exit_ok;
    }

    int vat_periods ()
    {
        no_more (0);
        auto periods {call ("GET", base () + "/vat/periods")};
        if (raw (periods))
            return exit_ok;
        std::vector<std::vector<std::string>> rows;
        for (const auto& period : list (periods.json, "items"))
        {
            auto returns {list (period, "returns").size ()};
            rows.push_back ({text (period, "key"), text (period, "start"),
                             text (period, "end"), text (period, "due"),
                             text (period, "to_pay"),
                             text (period, "state") +
                                 (returns > 1 ? " " + std::to_string (returns) +
                                                    " times" : std::string {}) +
                                 (text (period, "ended") == "yes" ? ""
                                                                  : ", not ended")});
        }
        if (rows.empty ())
            std::cout << "There are no VAT periods: \"gcse company set "
                         "--vat-period\" says how VAT is reported.\n";
        else
            table ({"Period", "From", "To", "Due", "To pay>", ""}, rows);
        return exit_ok;
    }

    std::string vat_path (size_t place = 0) const
    {
        return "/vat/periods/" + encoded (argument (place, "which VAT period"));
    }

    void show_vat_report (const json::value& report)
    {
        const auto& period {report.as_object ().at ("period")};
        std::cout << "VAT " << text (period, "start") << " to "
                  << text (period, "end") << ", " << text (report, "currency")
                  << (text (report, "posted_only") == "yes" ? ", posted only" : "")
                  << "\n\n";
        std::vector<std::vector<std::string>> rows;
        for (const auto& box : list (report, "boxes"))
        {
            const auto& accounts {list (box, "accounts")};
            if (accounts.empty () && text (box, "declared") == "0" &&
                text (box, "number") != "49")
                continue;
            rows.push_back ({text (box, "number"), text (box, "title"),
                             text (box, "amount"), text (box, "declared")});
            for (const auto& account : accounts)
                rows.push_back ({"", "  " + text (account, "number") + " " +
                                         text (account, "name"),
                                 text (account, "amount"), ""});
        }
        table ({"Box", "", "Amount>", "Declared>"}, rows);
        for (const auto& remark : list (report, "remarks"))
        {
            std::cout << "\n" << (text (remark, "stops") == "yes" ? "Stops: " : "Note: ")
                      << text (remark, "text") << " (" << text (remark, "code");
            if (auto count {text (remark, "count")}; !count.empty ())
                std::cout << ", " << count;
            std::cout << ")\n";
            for (const auto& account : list (remark, "accounts"))
                std::cout << "  " << text (account, "number") << " "
                          << text (account, "name") << " "
                          << text (account, "amount") << "\n";
        }
    }

    int vat_report ()
    {
        auto path {vat_path ()};
        no_more (1);
        bool posted {has ("posted") && yes_no ("posted")};
        auto address {base () + path + (posted ? "?posted=true" : "")};
        if (auto written {as_pdf (address)})
            return *written;
        auto report {call ("GET", address)};
        if (!raw (report))
            show_vat_report (report.json);
        return exit_ok;
    }

    int vat_file ()
    {
        auto path {vat_path () + "/file"};
        no_more (1);
        auto where {need ("output")};
        if (has ("return"))
            path += "?return=" + encoded (option ("return"));
        return write_out (call ("GET", base () + path).body, where);
    }

    int vat_return ()
    {
        auto path {vat_path ()};
        no_more (1);
        bool without {has ("without-transfer")};
        auto report {call ("GET", base () + path)};
        const auto& filing {report.json.as_object ().at ("filing")};
        auto to_post {text (filing, "to_post")};
        if (!m_json)
        {
            show_vat_report (report.json);
            std::cout << "\n" << vouchers (to_post) << " to post.\n";
            std::vector<std::vector<std::string>> rows;
            for (const auto& line : list (filing, "transfer"))
                rows.push_back ({text (line, "number"), text (line, "name"),
                                 text (line, "amount")});
            if (!rows.empty () && !without)
            {
                std::cout << "The VAT is moved " << text (filing, "transfer_date")
                          << ":\n";
                table ({"Account", "Name", "Amount>"}, rows);
            }
        }
        /* Nobody is asked about what cannot be done; but the server is, and
         * it is the one that says so. */
        bool stops {std::any_of (list (report.json, "remarks").begin (),
                                 list (report.json, "remarks").end (),
                                 [] (const json::value& remark)
                                 { return text (remark, "stops") == "yes"; })};
        if (list (filing, "hindrances").empty () && !stops)
            confirm ("Report the period and post everything through its last day?");
        json::object request {{"plan_etag", text (filing, "etag")}};
        if (without)
            request["without_transfer"] = true;
        auto done {call ("POST", base () + path + "/returns", request,
                         {{"Idempotency-Key", random_key ()}})};
        if (raw (done))
            return exit_ok;
        const auto& made {done.json.as_object ().at ("return")};
        auto number {text (made, "number")};
        std::cout << "\nReturn " << number << " made; "
                  << vouchers (text (done.json, "posted")) << " posted.\n"
                  << "It is filed when the file has been uploaded and signed at "
                     "Skatteverket:\n  gcse vat file "
                  << argument (0, "") << " --return " << number
                  << " --output FILE\n";
        return exit_ok;
    }

    /* --- Tax forms --- */

    std::string sru_year_path (size_t place = 0) const
    {
        return "/sru/years/" + encoded (argument (place, "which fiscal year"));
    }

    int sru_years ()
    {
        no_more (0);
        auto years {call ("GET", base () + "/sru/years")};
        if (raw (years))
            return exit_ok;
        auto legal_form {text (years.json, "legal_form")};
        if (legal_form.empty ())
        {
            std::cout << "Nobody has said what kind of company it is: \"gcse "
                         "company set --legal-form\".";
            if (auto suggested {text (years.json, "suggested_legal_form")};
                !suggested.empty ())
                std::cout << " Its number and its chart of accounts point to "
                          << suggested << ".";
            std::cout << "\n";
        }
        std::vector<std::vector<std::string>> rows;
        for (const auto& year : list (years.json, "items"))
        {
            auto filings {text (year, "filings")};
            rows.push_back ({text (year, "year"), text (year, "start"),
                             text (year, "end"),
                             text (year, "form") + " " + text (year, "period"),
                             text (year, "state") +
                                 (filings == "0" || filings == "1"
                                      ? std::string {}
                                      : " " + filings + " times"),
                             text (year, "filed_at")});
        }
        if (rows.empty ())
            std::cout << "The company has no fiscal years.\n";
        else
            table ({"Year", "From", "To", "Form", "State", "Files made"}, rows);
        return exit_ok;
    }

    void show_sru_statement (const json::value& rows)
    {
        std::cout << text (rows, "form") << " " << text (rows, "period") << ", "
                  << text (rows, "start") << " to " << text (rows, "end") << ", "
                  << text (rows, "state") << "\n\n";
        std::vector<std::vector<std::string>> lines;
        for (const auto& row : list (rows, "rows"))
        {
            const auto& accounts {list (row, "accounts")};
            if (accounts.empty () && text (row, "amount") == "0")
                continue;
            lines.push_back ({text (row, "code"), text (row, "row"),
                              text (row, "sign"), text (row, "title"),
                              text (row, "amount"), ""});
            for (const auto& account : accounts)
                lines.push_back ({"", "", "", "  " + text (account, "number") +
                                                  " " + text (account, "name"),
                                  "", text (account, "amount")});
            if (auto added {text (row, "result_added")}; !added.empty ())
                lines.push_back ({"", "", "", "  (the result of the year)", "",
                                  added});
        }
        if (!lines.empty ())
            table ({"Field", "Row", "", "", "Kronor>", "Accounts>"}, lines);
        for (const auto& finding : list (rows, "findings"))
        {
            std::cout << "\n" << (text (finding, "stops") == "yes" ? "Stops: "
                                                                   : "Note: ")
                      << text (finding, "text") << " (" << text (finding, "id");
            if (auto amount {text (finding, "amount")}; !amount.empty ())
                std::cout << ", " << amount;
            std::cout << ")\n";
            std::string named;
            for (const char* which : {"accounts", "fields"})
                for (const auto& one : list (finding, which))
                    if (one.is_string ())
                        named += " " + std::string {one.as_string ().data (),
                                                    one.as_string ().size ()};
            if (!named.empty ())
                std::cout << " " << named << "\n";
        }
        for (const auto& filing : list (rows, "filings"))
            std::cout << "\nFiles " << text (filing, "number") << " made "
                      << text (filing, "made_at") << " by "
                      << text (filing, "made_by") << ".\n";
    }

    int sru_show ()
    {
        auto address {base () + sru_year_path ()};
        no_more (1);
        if (auto written {as_pdf (address)})
            return *written;
        auto rows {call ("GET", address)};
        if (!raw (rows))
            show_sru_statement (rows.json);
        return exit_ok;
    }

    int sru_suggest ()
    {
        auto found {call ("GET", base () + "/sru/suggestions")};
        const auto& items {list (found.json, "items")};
        if (!has ("accept"))
        {
            no_more (0);
            if (raw (found))
                return exit_ok;
            std::vector<std::vector<std::string>> rows;
            for (const auto& item : items)
                rows.push_back ({text (item, "number"), text (item, "name"),
                                 text (item, "current"), text (item, "suggested"),
                                 text (item, "review")});
            if (rows.empty ())
                std::cout << "The accounts have the reporting codes that their "
                             "numbers suggest.\n";
            else
                table ({"Account", "Name", "Code", "Suggested", "To look at"}, rows);
            return exit_ok;
        }
        if (has ("all") == (arguments () > 0))
            wrong_use ("--accept takes the accounts, or --all.");
        json::array chosen;
        if (has ("all"))
            for (const auto& item : items)
                chosen.emplace_back (text (item, "account"));
        for (size_t i = 0; i < arguments (); ++i)
            chosen.emplace_back (account_id (argument (i, "")));
        if (chosen.empty ())
        {
            if (!m_json)
                std::cout << "There is nothing to accept.\n";
            return exit_ok;
        }
        auto done {call ("POST", base () + "/sru/suggestions",
                         json::object {{"accounts", std::move (chosen)},
                                       {"etag", text (found.json, "etag")}})};
        if (!raw (done))
            std::cout << text (done.json, "changed") << " accounts changed.\n";
        return exit_ok;
    }

    int sru_make ()
    {
        auto path {base () + sru_year_path ()};
        no_more (1);
        auto rows {call ("GET", path)};
        if (!m_json)
            show_sru_statement (rows.json);
        /* Nobody is asked about what cannot be done; but the server is, and
         * it is the one that says so. */
        if (text (rows.json, "stopped") != "yes" &&
            text (rows.json, "state") != "filed")
            confirm ("Make the files of these rows?");
        /* The rows that were shown are the rows that the files are made of. */
        auto done {call ("POST", path + "/filings",
                         json::object {
                             {"statement_etag", text (rows.json, "etag")}},
                         {{"Idempotency-Key", random_key ()}})};
        if (raw (done))
            return exit_ok;
        auto number {text (done.json, "number")};
        std::cout << "\nFiles " << number << " made. They are filed when they "
                     "have been uploaded at Skatteverket:\n  gcse sru files "
                  << number << " --output DIRECTORY\n";
        return exit_ok;
    }

    int sru_files ()
    {
        auto path {base () + "/sru/filings/" +
                   encoded (argument (0, "which filing"))};
        no_more (1);
        auto where {need ("output")};
        /* Both are fetched before either is written: Skatteverket takes the
         * two together, with these names. */
        auto info {call ("GET", path + "/files/INFO.SRU").body};
        auto forms {call ("GET", path + "/files/BLANKETTER.SRU").body};
        /* Both or none; and they can hold the personal identity number of
         * the owner, so that they are for this user alone. */
        for (auto name : {"/INFO.SRU", "/BLANKETTER.SRU"})
            if (::access ((where + name).c_str (), F_OK) == 0)
                throw Failure {exit_usage, where + name + " is there already."};
        write_out (info, where + "/INFO.SRU");
        return write_out (forms, where + "/BLANKETTER.SRU");
    }

    /* --- The system documentation --- */

    /* When and why a version was kept, in a line. */
    static std::string kept_as (const json::value& version)
    {
        auto reason {text (version, "reason")};
        /* A version that was kept is read out of the books, and books can
         * come from somewhere else. */
        return "version " + shown (text (version, "number")) + ", kept " +
               shown (text (version, "kept_at")) + " by " +
               shown (text (version, "kept_by")) +
               (reason == "posting"
                    ? " when vouchers were posted"
                    : reason == "year-closed" ? " when a fiscal year was closed"
                                              : " on request");
    }

    /* The document as text: its sections with their tables, and the
     * company's own words where they are. */
    void show_documentation (const json::value& document)
    {
        std::cout << shown (text (document, "title")) << "\n";
        std::vector<std::pair<std::string, std::string>> about;
        for (const auto& one : list (document, "about"))
            about.emplace_back (text (one, "label"), text (one, "value"));
        pairs (std::move (about));
        size_t number {0};
        for (const auto& section : list (document, "sections"))
        {
            auto title {std::to_string (++number) + ". " +
                        shown (text (section, "title"))};
            std::cout << "\n" << title << "\n" << std::string (width (title), '=')
                      << "\n";
            if (auto basis {text (section, "basis")}; !basis.empty ())
                std::cout << "(" << shown (basis) << ")\n";
            for (const auto& block : list (section, "blocks"))
            {
                auto type {text (block, "type")};
                std::cout << "\n";
                if (type == "text")
                    std::cout << shown_lines (text (block, "text")) << "\n";
                else if (type == "heading")
                {
                    auto heading {shown (text (block, "text"))};
                    std::cout << heading << "\n"
                              << std::string (width (heading), '-') << "\n";
                }
                else if (type == "table")
                {
                    if (auto name {text (block, "title")}; !name.empty ())
                        std::cout << shown (name) << ":\n";
                    std::vector<std::string> columns;
                    for (const auto& column : list (block, "columns"))
                        columns.push_back (column.is_string ()
                                               ? std::string {column.as_string ()}
                                               : std::string {});
                    std::vector<std::vector<std::string>> rows;
                    for (const auto& row : list (block, "rows"))
                    {
                        std::vector<std::string> cells;
                        if (row.is_array ())
                            for (const auto& cell : row.as_array ())
                                cells.push_back (cell.is_string ()
                                                     ? std::string {cell.as_string ()}
                                                     : std::string {});
                        cells.resize (columns.size ());
                        rows.push_back (std::move (cells));
                    }
                    /* A name that ends in ">" would set its column to the
                     * right: none of these are amounts. */
                    for (auto& column : columns)
                        if (!column.empty () && column.back () == '>')
                            column += ' ';
                    if (!columns.empty ())
                        table (std::move (columns), std::move (rows));
                }
                else if (type == "note")
                {
                    auto words {text (block, "text")};
                    std::cout << shown (text (block, "title")) << " ("
                              << shown (text (block, "name")) << "):\n"
                              << shown_lines (words.empty () ? text (block, "empty")
                                                             : words)
                              << "\n";
                }
            }
        }
    }

    int documentation_show ()
    {
        auto address {base () + "/system-documentation"};
        bool version {arguments () > 0};
        if (version)
            address += "/versions/" + encoded (argument (0, "which version"));
        no_more (1);
        if (auto written {as_pdf (address)})
            return *written;
        auto found {call ("GET", address)};
        if (raw (found))
            return exit_ok;
        const auto* document {found.json.is_object ()
                                  ? found.json.as_object ().if_contains ("document")
                                  : nullptr};
        const auto* kept {found.json.is_object ()
                              ? found.json.as_object ().if_contains ("kept")
                              : nullptr};
        if (!document)
            throw Failure {exit_server, "The server did not say what the system "
                                        "documentation is."};
        show_documentation (*document);
        std::cout << "\n";
        if (version)
            std::cout << "This is " << kept_as (found.json) << ".\n";
        else if (!kept)
            std::cout << "No version has been kept. One is kept when vouchers "
                         "are posted, or with \"gcse documentation keep\".\n";
        else
            std::cout << (text (found.json, "changed") == "yes"
                              ? "It has changed since "
                              : "It is what was kept as ")
                      << kept_as (*kept) << ".\n";
        return exit_ok;
    }

    int documentation_versions ()
    {
        no_more (0);
        auto versions {call ("GET", base () + "/system-documentation/versions")};
        if (raw (versions))
            return exit_ok;
        std::vector<std::vector<std::string>> rows;
        for (const auto& version : list (versions.json, "items"))
            rows.push_back ({text (version, "number"), text (version, "kept_at"),
                             text (version, "kept_by"), text (version, "reason"),
                             text (version, "program"), text (version, "rules"),
                             text (version, "fingerprint").substr (0, 12)});
        if (rows.empty ())
            std::cout << "No version of the system documentation has been kept.\n";
        else
            table ({"Version>", "Kept", "By", "Why", "Program", "Rules",
                    "Fingerprint"}, rows);
        return exit_ok;
    }

    int documentation_keep ()
    {
        no_more (0);
        /* What is kept is what the server says the document is now. */
        auto now {call ("GET", base () + "/system-documentation")};
        auto kept {call ("POST", base () + "/system-documentation/versions",
                         json::object {{"fingerprint", text (now.json, "fingerprint")}},
                         {{"Idempotency-Key", random_key ()}})};
        if (!raw (kept))
            std::cout << "Kept as version " << text (kept.json, "number") << ".\n";
        return exit_ok;
    }

    int documentation_note ()
    {
        static const std::map<std::string, const char*> names {
            {"bookkeeping", "bookkeeping"},
            {"archive", "archive"},
            {"other-systems", "other_systems"},
            {"other", "other"}};
        auto name {names.find (argument (0, "which note"))};
        if (name == names.end ())
            wrong_use ("The notes are bookkeeping, archive, other-systems and "
                       "other.");
        auto now {call ("GET", base () + "/system-documentation")};
        const auto* notes {now.json.is_object ()
                               ? now.json.as_object ().if_contains ("notes")
                               : nullptr};
        if (!notes || !notes->is_object ())
            throw Failure {exit_server, "The server did not say what the notes "
                                        "are."};
        if (!has ("stdin") && arguments () == 1)
        {
            /* Nothing to write: what is written is shown. */
            if (m_json)
                std::cout << json::serialize (*notes) << "\n";
            else if (auto words {text (*notes, name->second)}; words.empty ())
                std::cout << "Nothing is written there.\n";
            else
                std::cout << shown_lines (words) << "\n";
            return exit_ok;
        }
        std::string words;
        if (has ("stdin"))
        {
            no_more (1);
            std::stringstream content;
            content << std::cin.rdbuf ();
            words = content.str ();
            /* The line break that ends what was typed is not part of it. */
            while (!words.empty () && (words.back () == '\n' || words.back () == '\r'))
                words.pop_back ();
        }
        else
        {
            words = argument (1, "what the note says");
            no_more (2);
        }
        json::object wanted;
        for (const auto& [told, sent] : names)
            wanted[sent] = told == name->first ? words : text (*notes, sent);
        auto done {call ("PUT", base () + "/system-documentation/notes",
                         std::move (wanted),
                         {{"If-Match", "\"" + text (*notes, "etag") + "\""}})};
        if (!raw (done))
            std::cout << (words.empty () ? "The note is empty now.\n"
                                         : "The note is written.\n");
        return exit_ok;
    }

    /* --- SIE --- */

    /* The choices on the command line, as the address has them. */
    std::string sie_choices () const
    {
        std::string query {"?redate="};
        query += has ("redate") ? "true" : "false";
        for (const auto& [name, sent_as] : std::map<const char*, const char*> {
                 {"kind", "kind"},
                 {"encoding", "encoding"},
                 {"difference-account", "difference_account"},
                 {"lock-date", "lock_date"}})
            if (has (name))
                query += std::string {"&"} + sent_as + "=" + encoded (option (name));
        if (has ("series"))
        {
            json::object series;
            std::stringstream all {option ("series")};
            for (std::string one; std::getline (all, one, ',');)
            {
                auto colon {one.rfind (':')};
                if (colon == std::string::npos || colon + 1 == one.size ())
                    wrong_use ("--series is FILE:HERE for each series, with a "
                               "comma between them.");
                series[one.substr (0, colon)] = one.substr (colon + 1);
            }
            query += "&series=" + encoded (json::serialize (series));
        }
        return query;
    }

    Reply check_sie (const std::string& content)
    {
        return taken (m_client.request (
            "POST", base () + "/sie/check" + sie_choices (), content,
            {{"Content-Type", "application/octet-stream"}}));
    }

    void show_sie (const json::value& check)
    {
        std::string years;
        for (const auto& year : list (check, "years"))
            years += (years.empty () ? "" : ", ") + text (year, "start") + " to " +
                text (year, "end");
        auto accounts {text (check, "accounts") + " in the file, " +
                       text (check, "new_accounts") + " new"};
        if (text (check, "hidden_accounts") != "0")
            accounts += ", " + text (check, "hidden_accounts") +
                " of them hidden: nothing in the file is on them";
        auto made {text (check, "vouchers")};
        if (text (check, "balance_vouchers") != "0")
            made += " and " + text (check, "balance_vouchers") + " from balances";
        auto field {[&check] (const char* name)
                    {
                        auto found {check.is_object ()
                                    ? check.as_object ().if_contains (name)
                                    : nullptr};
                        return found ? *found : json::value {};
                    }};
        json::value done = field ("reconciliation");
        auto closing {text (done, "closing")};
        std::string balances {
            closing == "agrees" ? "agree with the file (" + text (done, "compared") +
                                      " accounts)"
            : closing == "differs" ? text (done, "differing") + " of " +
                                         text (done, "compared") +
                                         " accounts differ from the file"
            : closing == "from-balances" ? "are made from those of the file"
            : closing == "not-in-file" ? "are not in the file" : ""};
        auto opening {text (done, "opening")};
        std::string opened {
            opening == "agrees" ? "agree with the books here"
            : opening == "differs" ? text (done, "opening_differing") +
                                         " accounts differ from the books here"
            : opening == "from-file" ? "are those of the file"
            : opening == "not-in-file" ? "are not in the file" : ""};
        pairs ({{"Closing balances", balances}, {"Opening balances", opened}});
        std::vector<std::vector<std::string>> differing;
        for (const auto& one : list (done, "differences"))
            differing.push_back ({text (one, "account"), text (one, "in_file"),
                                  text (one, "here")});
        if (!differing.empty ())
            table ({"Account", "In the file>", "Its vouchers>"}, differing);
        std::cout << "\n";
        json::value changed = field ("changed_rows");
        std::string changes;
        if (text (changed, "added") != "0" || text (changed, "removed") != "0")
            changes = text (changed, "added") + " rows added and " +
                text (changed, "removed") + " removed in the other program";
        std::string unread;
        for (const auto& one : list (check, "not_read"))
            unread += (unread.empty () ? "" : ", ") +
                (text (one, "what") == "record" ? text (one, "record")
                                                : text (one, "what")) +
                " (" + text (one, "count") + ")";
        pairs ({{"Company", text (check, "company")},
                {"Organisation number", text (check, "organisation_number")},
                {"Program", text (check, "program") + " " +
                                text (check, "program_version")},
                {"Written", text (check, "written")},
                {"Character set", text (check, "encoding")},
                {"Read as", text (check, "kind")},
                {"Fiscal years", years},
                {"Accounts", accounts},
                {"Vouchers", made},
                {"Not in balance", text (check, "difference")},
                {"That goes on", text (check, "difference").empty ()
                                     ? "" : text (check, "difference_account")},
                {"Posted through", text (check, "lock_date")},
                {"Changed there", changes},
                {"Not read in", unread}});
        std::vector<std::vector<std::string>> rows;
        for (const auto& one : list (check, "series"))
            rows.push_back ({text (one, "in_file"), text (one, "code"),
                             text (one, "vouchers"), text (one, "first"),
                             text (one, "last"), text (one, "gaps"),
                             text (one, "voided")});
        if (!rows.empty ())
        {
            std::cout << "\n";
            table ({"Series", "Here", "Vouchers>", "First>", "Last>", "Not there",
                    "Voided"}, rows);
        }
        rows.clear ();
        for (const auto& one : list (check, "findings"))
            rows.push_back ({text (one, "weight"), text (one, "code"),
                             text (one, "line"), text (one, "detail")});
        if (!rows.empty ())
        {
            std::cout << "\n";
            table ({"", "What", "Line>", "About"}, rows);
            if (text (check, "more_findings") != "0")
                std::cout << "(And " << text (check, "more_findings") << " more.)\n";
        }
        rows.clear ();
        for (const auto& one : list (check, "finding_counts"))
            rows.push_back ({text (one, "weight"), text (one, "code"),
                             text (one, "effect"), text (one, "count")});
        if (!rows.empty ())
        {
            std::cout << "\n";
            table ({"", "What", "Changes", "How many>"}, rows);
        }
    }

    int sie_check ()
    {
        auto content {content_of (argument (0, "which file"))};
        no_more (1);
        auto check {check_sie (content)};
        if (!raw (check))
            show_sie (check.json);
        return check.json.as_object ().at ("stopped").as_bool () ? exit_refused
                                                                 : exit_ok;
    }

    int sie_import ()
    {
        auto file {argument (0, "which file")};
        no_more (1);
        auto content {content_of (file)};
        auto check {check_sie (content)};
        if (!m_json)
        {
            show_sie (check.json);
            std::cout << "\n";
        }
        const auto& found {check.json.as_object ()};
        if (found.at ("stopped").as_bool ())
            throw Failure {exit_refused, "It cannot be imported as it is."};
        bool to_confirm {found.at ("to_confirm").as_bool ()};
        if (to_confirm && !has ("confirmed") && has ("yes"))
            throw Failure {exit_refused,
                           "There is something to confirm: look at it, and give "
                           "--confirmed if it is right."};
        confirm (to_confirm ? "Is what has to be confirmed right, and is the file to "
                              "be imported?"
                            : "Import the file?");
        auto made {taken (m_client.request (
            "POST",
            base () + "/sie/imports" + sie_choices () + "&name=" +
                encoded (file.substr (file.rfind ('/') + 1)) + "&plan_etag=" +
                encoded (text (check.json, "etag")) +
                (to_confirm ? "&confirmed=true" : ""),
            content,
            {{"Content-Type", "application/octet-stream"},
             {"Idempotency-Key", random_key ()}}))};
        if (raw (made))
            return exit_ok;
        std::cout << "Import " << text (made.json, "number") << " made: "
                  << vouchers (text (made.json, "vouchers")) << " read in, "
                  << text (made.json, "accounts") << " accounts made.\n";
        return exit_ok;
    }

    int sie_list ()
    {
        no_more (0);
        auto all {call ("GET", base () + "/sie/imports")};
        if (raw (all))
            return exit_ok;
        std::vector<std::vector<std::string>> rows;
        for (const auto& one : list (all.json, "items"))
            rows.push_back ({text (one, "number"), text (one, "imported_at"),
                             text (one, "file_name"), text (one, "kind"),
                             text (one, "vouchers"), text (one, "series")});
        table ({"No>", "Imported", "File", "Read as", "Vouchers>", "Series"}, rows);
        return exit_ok;
    }

    /* The books of a year as a SIE file: what it would hold, and with
     * --output the file itself. */
    int sie_export ()
    {
        auto query {"?year=" + encoded (argument (0, "which fiscal year"))};
        no_more (1);
        if (has ("type"))
            query += "&type=" + encoded (option ("type"));
        if (has ("preliminary"))
            query += "&preliminary=true";
        auto where {has ("output") ? option ("output") : std::string {}};
        auto told {call ("GET", base () + "/sie/export" + query)};
        /* The file alone on standard out, if that is where it goes. */
        if (where != "-" && !raw (told))
        {
            auto year {told.json.as_object ().at ("year")};
            std::cout << "SIE type " << text (told.json, "type") << " of "
                      << text (year, "start") << " to " << text (year, "end")
                      << ": " << text (told.json, "accounts") << " accounts";
            if (text (told.json, "type") == "4")
                std::cout << ", " << vouchers (text (told.json, "vouchers"));
            std::cout << ".\n";
            if (text (told.json, "voided") != "0")
                std::cout << text (told.json, "voided")
                          << " of them voided, without rows.\n";
            if (text (told.json, "preliminary") != "0")
                std::cout << text (told.json, "preliminary")
                          << (text (told.json, "posted_only") == "yes"
                                  ? " preliminary left out.\n"
                                  : " preliminary, without numbers.\n");
            if (text (told.json, "replaced") != "0")
                std::cout << text (told.json, "replaced")
                          << " characters that the files have no place for are "
                             "written as \"?\".\n";
            for (const auto& remark : list (told.json, "remarks"))
            {
                auto code {text (remark, "code")};
                if (code == "sie-export.opening-not-zero")
                    std::cout << "The opening balances come to "
                              << shown (text (remark, "detail"))
                              << ": the result of an earlier year has not been "
                                 "moved.\n";
                else if (code == "sie-export.year-open")
                    std::cout << "The fiscal year is not closed: the file is of "
                                 "the books as they are now.\n";
                else
                    std::cout << shown (code) << " " << shown (text (remark, "detail"))
                              << "\n";
            }
        }
        if (where.empty ())
            return exit_ok;
        return write_out (call ("GET", base () + "/sie/export/file" + query).body,
                          where);
    }

    /* --- Bank --- */

    /* The account at a bank that is this account of the books, or has this
     * name or this id. */
    std::string bank_account_id (const std::string& reference)
    {
        auto all {call ("GET", base () + "/bank-accounts")};
        for (auto by : {"account_number", "name", "id"})
            for (const auto& one : list (all.json, "items"))
                if (text (one, by) == reference)
                    return text (one, "id");
        throw Failure {exit_refused, "There is no bank account " + reference + "."};
    }

    /* The statement with this number, or with this id. */
    std::string bank_statement_id (const std::string& reference)
    {
        if (reference.size () == 32 &&
            reference.find_first_not_of ("0123456789abcdef") == std::string::npos)
            return reference;
        std::string after;
        do
        {
            auto page {call ("GET", base () + "/bank-statements?limit=1000" +
                                        (after.empty () ? "" : "&after=" + after))};
            for (const auto& one : list (page.json, "items"))
                if (text (one, "number") == reference)
                    return text (one, "id");
            after = text (page.json, "next");
        } while (!after.empty ());
        throw Failure {exit_refused, "There is no statement " + reference + "."};
    }

    /* --layout "date=1 text=2+3 amount=4": which column is which, as the
     * address has it. */
    std::string bank_layout () const
    {
        if (!has ("layout"))
            return "";
        static const std::set<std::string> columns {
            "header_row", "first_row", "date", "value_date", "counterparty",
            "reference", "bank_id", "amount", "paid_in", "paid_out", "balance",
            "currency", "account", "clearing"};
        auto number {[] (const std::string& name, const std::string& value)
                     {
                         int64_t read {0};
                         auto end {value.data () + value.size ()};
                         if (auto done {std::from_chars (value.data (), end, read)};
                             done.ec != std::errc {} || done.ptr != end)
                             wrong_use (name + " in --layout is a number.");
                         return read;
                     }};
        json::object layout;
        std::stringstream all {option ("layout")};
        for (std::string one; all >> one;)
        {
            auto equals {one.find ('=')};
            if (equals == std::string::npos || equals == 0)
                wrong_use ("--layout is NAME=VALUE for each column, with a blank "
                           "between them: date=1 text=2+3 amount=4.");
            auto name {one.substr (0, equals)};
            auto value {one.substr (equals + 1)};
            if (columns.count (name))
                layout[name] = number (name, value);
            else if (name == "text")
            {
                json::array parts;
                std::stringstream each {value};
                for (std::string part; std::getline (each, part, '+');)
                    parts.push_back (number (name, part));
                layout[name] = std::move (parts);
            }
            else if (name == "decimal" || name == "date_order")
                layout[name] = value;
            else if (name == "negate" && (value == "yes" || value == "no"))
                layout[name] = value == "yes";
            else
                wrong_use ("\"" + one + "\" is not known in --layout.");
        }
        return "layout=" + encoded (json::serialize (layout));
    }

    Reply check_bank (const std::string& account, const std::string& content)
    {
        auto layout {bank_layout ()};
        return taken (m_client.request (
            "POST",
            base () + "/bank-accounts/" + account + "/statement-check" +
                (layout.empty () ? "" : "?" + layout),
            content, {{"Content-Type", "application/octet-stream"}}));
    }

    static std::string bank_lines_of (const json::value& from, const char* name,
                                      std::vector<std::vector<std::string>>& rows)
    {
        for (const auto& one : list (from, name))
            rows.push_back ({text (one, "date"), text (one, "amount"),
                             text (one, "balance"), text (one, "text"),
                             text (one, "counterparty"), text (one, "reference"),
                             text (one, "state")});
        return text (from, "next");
    }

    void show_bank (const json::value& check)
    {
        auto format {text (check, "format")};
        pairs ({{"Kind", text (check, "kind") +
                             (format.empty () ? "" : " (" + format + ")")},
                {"Bank", text (check, "bank")},
                {"Character set", text (check, "encoding")},
                {"Account in the file", text (check, "account")},
                {"Period", text (check, "from").empty ()
                               ? "" : text (check, "from") + " to " + text (check, "to")},
                {"Balance before", text (check, "opening")},
                {"Balance after", text (check, "closing")},
                {"Lines", text (check, "lines") + " in the file, " +
                              text (check, "new_lines") + " new, " +
                              text (check, "known_lines") + " here already"},
                {"In", text (check, "money_in")},
                {"Out", text (check, "money_out")}});
        std::vector<std::vector<std::string>> rows;
        bank_lines_of (check, "first_lines", rows);
        for (auto& row : rows)
            row.pop_back ();
        if (!rows.empty ())
        {
            std::cout << "\n";
            table ({"Day", "Amount>", "Balance>", "Text", "Counterparty", "Reference"},
                   rows);
        }
        /* The table as it is in the file, with the numbers of its columns,
         * when somebody has to say which is which. */
        bool unclear {false};
        for (const auto& one : list (check, "findings"))
            unclear = unclear || text (one, "code") == "bank.layout-unknown" ||
                text (one, "code") == "bank.layout-guessed";
        if (unclear && !list (check, "preview").empty ())
        {
            size_t width {0};
            for (const auto& row : list (check, "preview"))
                width = std::max (width, row.as_array ().size ());
            std::vector<std::string> heading {"Row>"};
            for (size_t column {1}; column <= width; ++column)
                heading.push_back (std::to_string (column));
            rows.clear ();
            const auto& numbers {list (check, "preview_rows")};
            for (size_t i {0}; i < list (check, "preview").size (); ++i)
            {
                std::vector<std::string> row {
                    i < numbers.size () ? json::serialize (numbers[i]) : ""};
                for (const auto& cell : list (check, "preview")[i].as_array ())
                    row.push_back (std::string {cell.as_string ()});
                row.resize (width + 1);
                rows.push_back (std::move (row));
            }
            std::cout << "\n";
            table (heading, rows);
        }
        rows.clear ();
        for (const auto& one : list (check, "findings"))
            rows.push_back ({text (one, "weight"), text (one, "code"),
                             text (one, "row") == "0" ? "" : text (one, "row"),
                             text (one, "detail")});
        if (!rows.empty ())
        {
            std::cout << "\n";
            table ({"", "What", "Row>", "About"}, rows);
            if (text (check, "more_findings") != "0")
                std::cout << "(And " << text (check, "more_findings") << " more.)\n";
        }
    }

    int bank_list ()
    {
        no_more (0);
        auto all {call ("GET", base () + "/bank-accounts")};
        if (raw (all))
            return exit_ok;
        std::vector<std::vector<std::string>> rows;
        for (const auto& one : list (all.json, "items"))
            rows.push_back ({text (one, "account_number"), text (one, "name"),
                             text (one, "bank"), text (one, "number"),
                             text (one, "statements"), text (one, "lines"),
                             text (one, "last_date"), text (one, "last_balance"),
                             text (one, "hidden") == "yes" ? "hidden" : ""});
        table ({"Account", "Name", "Bank", "Number", "Statements>", "Lines>",
                "Through", "Balance>", ""}, rows);
        return exit_ok;
    }

    int bank_show ()
    {
        auto id {bank_account_id (argument (0, "which bank account"))};
        no_more (1);
        auto one {call ("GET", base () + "/bank-accounts/" + id)};
        if (!raw (one))
            show_fields (one.json);
        return exit_ok;
    }

    int bank_add ()
    {
        json::object wanted {
            {"name", argument (0, "what the bank account is called")},
            {"account", account_id (argument (1, "which account of the books"))}};
        for (size_t i = 2; i < arguments (); ++i)
            set_field (wanted, argument (i, ""));
        auto made {call ("POST", base () + "/bank-accounts", wanted,
                         {{"Idempotency-Key", random_key ()}})};
        if (!raw (made))
            show_fields (made.json);
        return exit_ok;
    }

    int bank_set ()
    {
        auto path {base () + "/bank-accounts/" +
                   bank_account_id (argument (0, "which bank account"))};
        argument (1, "what to change");
        auto current {call ("GET", path)};
        json::object wanted;
        for (auto name : {"name", "account", "bank", "number", "hidden"})
            if (auto had {current.json.as_object ().if_contains (name)})
                wanted[name] = *had;
        for (size_t i = 1; i < arguments (); ++i)
            set_field (wanted, argument (i, ""));
        auto changed {call ("PUT", path, wanted,
                            {{"If-Match", current.header ("etag")}})};
        if (!raw (changed))
            show_fields (changed.json);
        return exit_ok;
    }

    int bank_rm ()
    {
        auto reference {argument (0, "which bank account")};
        no_more (1);
        auto path {base () + "/bank-accounts/" + bank_account_id (reference)};
        auto current {call ("GET", path)};
        call ("DELETE", path, nullptr, {{"If-Match", current.header ("etag")}});
        if (!m_json)
            std::cout << "The bank account " << reference << " is removed.\n";
        return exit_ok;
    }

    int bank_check ()
    {
        auto account {bank_account_id (argument (0, "which bank account"))};
        auto content {content_of (argument (1, "which file"))};
        no_more (2);
        auto check {check_bank (account, content)};
        if (!raw (check))
            show_bank (check.json);
        return check.json.as_object ().at ("stopped").as_bool () ? exit_refused
                                                                 : exit_ok;
    }

    int bank_import ()
    {
        auto account {bank_account_id (argument (0, "which bank account"))};
        auto file {argument (1, "which file")};
        no_more (2);
        auto content {content_of (file)};
        auto check {check_bank (account, content)};
        if (!m_json)
        {
            show_bank (check.json);
            std::cout << "\n";
        }
        const auto& found {check.json.as_object ()};
        if (found.at ("stopped").as_bool ())
            throw Failure {exit_refused, "It cannot be read in as it is."};
        bool to_confirm {found.at ("to_confirm").as_bool ()};
        if (to_confirm && !has ("confirmed") && has ("yes"))
            throw Failure {exit_refused,
                           "There is something to confirm: look at it, and give "
                           "--confirmed if it is right."};
        confirm (to_confirm ? "Is what has to be confirmed right, and are the lines "
                              "to be read in?"
                            : "Read the lines in?");
        auto layout {bank_layout ()};
        auto made {taken (m_client.request (
            "POST",
            base () + "/bank-accounts/" + account + "/statements?name=" +
                encoded (file.substr (file.rfind ('/') + 1)) + "&plan_etag=" +
                encoded (text (check.json, "etag")) +
                (to_confirm ? "&confirmed=true" : "") +
                (layout.empty () ? "" : "&" + layout),
            content,
            {{"Content-Type", "application/octet-stream"},
             {"Idempotency-Key", random_key ()}}))};
        if (raw (made))
            return exit_ok;
        std::cout << "Statement " << text (made.json, "number") << " made: "
                  << text (made.json, "lines") << " lines read in.\n";
        return exit_ok;
    }

    int bank_statements ()
    {
        no_more (0);
        std::string query {"?limit=" + (has ("limit") ? encoded (option ("limit"))
                                                     : std::string {"100"})};
        if (has ("bank-account"))
            query += "&bank_account=" + bank_account_id (option ("bank-account"));
        std::vector<std::vector<std::string>> rows;
        std::string after;
        do
        {
            auto page {call ("GET", base () + "/bank-statements" + query +
                                        (after.empty () ? "" : "&after=" + after))};
            raw (page);
            for (const auto& one : list (page.json, "items"))
                rows.push_back ({text (one, "number"), text (one, "made_at"),
                                 text (one, "file_name"), text (one, "from"),
                                 text (one, "to"), text (one, "lines"),
                                 text (one, "closing")});
            after = text (page.json, "next");
        } while (!after.empty () && has ("all"));
        if (m_json)
            return exit_ok;
        table ({"No>", "Read in", "File", "From", "To", "Lines>", "Balance after>"},
               rows);
        if (!after.empty ())
            std::cout << "(There are more; --all shows every one.)\n";
        return exit_ok;
    }

    int bank_lines ()
    {
        no_more (0);
        std::string query {"?limit=" + (has ("limit") ? encoded (option ("limit"))
                                                     : std::string {"100"})};
        if (has ("bank-account"))
            query += "&bank_account=" + bank_account_id (option ("bank-account"));
        if (has ("statement"))
            query += "&statement=" + bank_statement_id (option ("statement"));
        for (auto name : {"from", "to", "state", "text"})
            if (has (name))
                query += std::string {"&"} + name + "=" + encoded (option (name));
        if (has ("newest"))
            query += "&order=desc";
        if (has ("suggest"))
            query += "&suggestions=true";
        std::vector<std::vector<std::string>> rows;
        std::string after;
        do
        {
            auto page {call ("GET", base () + "/bank-lines" + query +
                                        (after.empty () ? "" : "&after=" + after))};
            raw (page);
            if (!m_json)
                for (const auto& one : list (page.json, "items"))
                {
                    rows.push_back ({bank_line_name (one), text (one, "date"),
                                     text (one, "amount"), text (one, "balance"),
                                     text (one, "text"), text (one, "counterparty"),
                                     text (one, "reference"), text (one, "state")});
                    if (!has ("suggest"))
                        continue;
                    const auto& suggested {list (one, "suggestions")};
                    rows.back ().push_back (
                        suggested.empty () ? "" : bank_suggested (suggested[0]));
                }
            after = text (page.json, "next");
        } while (!after.empty () && has ("all"));
        if (m_json)
            return exit_ok;
        std::vector<std::string> heading {"Line", "Day", "Amount>", "Balance>",
                                          "Text", "Counterparty", "Reference",
                                          "State"};
        if (has ("suggest"))
            heading.push_back ("Suggested");
        table (heading, rows);
        if (!after.empty ())
            std::cout << "(There are more; --all shows every one.)\n";
        return exit_ok;
    }

    /* What a line is called here: the number of its statement and its place
     * in it. */
    std::string bank_line_name (const json::value& line)
    {
        return bank_line_called (text (line, "statement"), text (line, "number"),
                                 text (line, "id"));
    }

    /* The lines of statements that a voucher is. */
    std::string bank_lines_on (const json::value& voucher)
    {
        std::string all;
        for (const auto& one : list (voucher, "bank_lines"))
        {
            std::string id {one.as_string ()};
            auto dash {id.rfind ('-')};
            all += (all.empty () ? "" : ", ") +
                (dash == std::string::npos
                     ? id : bank_line_called (id.substr (0, dash),
                                              id.substr (dash + 1), id));
        }
        return all;
    }

    std::string bank_line_called (const std::string& statement,
                                  const std::string& number, const std::string& id)
    {
        if (m_statement_numbers.empty ())
        {
            std::string after;
            do
            {
                auto page {call ("GET", base () + "/bank-statements?limit=1000" +
                                            (after.empty () ? "" : "&after=" + after))};
                for (const auto& one : list (page.json, "items"))
                    m_statement_numbers[text (one, "id")] = text (one, "number");
                after = text (page.json, "next");
            } while (!after.empty ());
        }
        auto found {m_statement_numbers.find (statement)};
        return found == m_statement_numbers.end () ? id
                                                   : found->second + "-" + number;
    }

    /* The id of the line that is called so, or has this id. */
    std::string bank_line_id (const std::string& reference)
    {
        auto dash {reference.rfind ('-')};
        if (dash == std::string::npos || dash == 0 || dash + 1 == reference.size ())
            wrong_use ("A line is the number of its statement, a dash and its "
                       "place there: 2-14.");
        return bank_statement_id (reference.substr (0, dash)) +
            reference.substr (dash);
    }

    /* "2-14:-250.00": a line, or a part of one. */
    json::object bank_line_part (const std::string& word)
    {
        auto colon {word.find (':')};
        json::object part {{"line", bank_line_id (word.substr (0, colon))}};
        if (colon != std::string::npos)
            part["amount"] = word.substr (colon + 1);
        return part;
    }

    /* A suggestion in a few words. */
    static std::string bank_suggested (const json::value& suggestion)
    {
        auto kind {text (suggestion, "kind")};
        std::string told;
        if (kind == "voucher")
        {
            auto label {text (suggestion, "voucher_label")};
            told = "voucher " + (label.empty () ? text (suggestion, "voucher_date")
                                                : label) +
                " " + text (suggestion, "voucher_text");
        }
        else if (kind == "invoice" || kind == "supplier-invoice")
        {
            told = kind == "invoice" ? "invoice" : "supplier invoice";
            const char* between {" "};
            for (const auto& one : list (suggestion, "invoices"))
            {
                told += between + text (one, "number") + " " + text (one, "name");
                between = ", ";
            }
        }
        else if (kind == "transfer")
            told = "transfer, " + text (suggestion, "other_bank_account");
        else
        {
            told = "as " + text (suggestion, "times") + " of " +
                text (suggestion, "of") + " before";
            if (auto match {suggestion.as_object ().if_contains ("match")})
                if (auto entry {match->as_object ().if_contains ("entry")})
                    told += ": " + text (*entry, "text");
        }
        return told + (text (suggestion, "certain") == "yes" ? " (certain)" : "");
    }

    void show_bank_match (const json::value& match)
    {
        auto how {text (match, "how")};
        auto label {text (match, "voucher_label")};
        auto voucher {(label.empty () ? "the voucher " + text (match, "voucher")
                                      : "voucher " + label) +
                      " of " + text (match, "voucher_date")};
        if (how == "struck")
            std::cout << "Struck out: " << text (match, "reason") << "\n";
        else if (how == "payment")
            std::cout << "Payment " << text (match, "payment") << " entered, "
                      << voucher << ".\n";
        else if (how == "entered")
            std::cout << "Entered as " << voucher << ".\n";
        else
            std::cout << "It is " << voucher << ".\n";
        std::cout << "Match " << text (match, "id") << ".\n";
    }

    int send_bank_match (const json::value& wanted)
    {
        auto made {call ("POST", base () + "/bank-matches", wanted,
                         {{"Idempotency-Key", random_key ()}})};
        if (!raw (made))
            show_bank_match (made.json);
        return exit_ok;
    }

    int bank_suggest ()
    {
        auto id {bank_line_id (argument (0, "which line"))};
        no_more (1);
        auto line {call ("GET", base () + "/bank-lines/" + id)};
        if (raw (line))
            return exit_ok;
        pairs ({{"Day", text (line.json, "date")},
                {"Amount", text (line.json, "amount")},
                {"Text", text (line.json, "text")},
                {"Counterparty", text (line.json, "counterparty")},
                {"Reference", text (line.json, "reference")},
                {"State", text (line.json, "state")},
                {"Left to do", text (line.json, "left")}});
        std::vector<std::vector<std::string>> rows;
        for (const auto& one : list (line.json, "matches"))
            rows.push_back ({text (one, "id"), text (one, "how"),
                             text (one, "amount"),
                             text (one, "voucher_label").empty ()
                                 ? text (one, "voucher_date")
                                 : text (one, "voucher_label"),
                             text (one, "reason")});
        if (!rows.empty ())
        {
            std::cout << "\n";
            table ({"Match", "How", "Amount>", "Voucher", "Reason"}, rows);
        }
        rows.clear ();
        for (const auto& one : list (line.json, "suggestions"))
            rows.push_back ({std::to_string (rows.size () + 1), text (one, "kind"),
                             bank_suggested (one)});
        std::cout << "\n";
        if (rows.empty ())
            std::cout << "Nothing is suggested.\n";
        else
            table ({"No>", "Kind", "Suggested"}, rows);
        return exit_ok;
    }

    int bank_accept ()
    {
        auto id {bank_line_id (argument (0, "which line"))};
        size_t number {1};
        if (arguments () > 1)
        {
            auto word {argument (1, "")};
            auto end {word.data () + word.size ()};
            if (auto read {std::from_chars (word.data (), end, number)};
                read.ec != std::errc {} || read.ptr != end || number == 0)
                wrong_use ("The NUMBER is that of a suggestion, from 1.");
        }
        no_more (2);
        auto line {call ("GET", base () + "/bank-lines/" + id)};
        const auto& suggestions {list (line.json, "suggestions")};
        if (number > suggestions.size ())
            throw Failure {exit_refused,
                           suggestions.empty ()
                               ? "Nothing is suggested for the line."
                               : "There are " + std::to_string (suggestions.size ()) +
                                     " suggestions for the line."};
        return send_bank_match (suggestions[number - 1].as_object ().at ("match"));
    }

    int bank_match ()
    {
        argument (0, "which line");
        json::array lines;
        for (size_t i = 0; i < arguments (); ++i)
            lines.push_back (bank_line_part (argument (i, "")));
        return send_bank_match (json::object {
            {"how", "voucher"}, {"lines", std::move (lines)},
            {"voucher", need ("voucher")}});
    }

    int bank_pay ()
    {
        json::array lines {bank_line_part (argument (0, "which line"))};
        argument (1, "which invoice");
        json::object settles;
        json::array parts;
        for (size_t i = 1; i < arguments (); ++i)
        {
            auto word {argument (i, "")};
            if (word.find ('=') != std::string::npos)
            {
                set_field (settles, word);
                continue;
            }
            auto colon {word.rfind (':')};
            auto which {word.substr (0, colon)};
            json::object part {{"invoice", has ("suppliers") ? bill_id (which)
                                                             : invoice_id (which)}};
            if (colon != std::string::npos)
                part["amount"] = word.substr (colon + 1);
            parts.push_back (std::move (part));
        }
        settles["parts"] = std::move (parts);
        return send_bank_match (json::object {
            {"how", "payment"}, {"lines", std::move (lines)},
            {"settles", std::move (settles)}});
    }

    int bank_strike ()
    {
        json::array lines {json::object {
            {"line", bank_line_id (argument (0, "which line"))}}};
        no_more (1);
        return send_bank_match (json::object {
            {"how", "struck"}, {"lines", std::move (lines)},
            {"reason", need ("reason")}});
    }

    int bank_undo ()
    {
        auto reference {argument (0, "which line or match")};
        no_more (1);
        std::string id {reference};
        if (reference.find ('-') != std::string::npos)
        {
            auto line {call ("GET", base () + "/bank-lines/" +
                                        bank_line_id (reference))};
            const auto& matches {list (line.json, "matches")};
            if (matches.empty ())
                throw Failure {exit_refused, "Nothing has been done with the line."};
            if (matches.size () > 1)
            {
                std::string all;
                for (const auto& one : matches)
                    all += " " + text (one, "id");
                throw Failure {exit_refused,
                               "Several things have been done with the line. Name "
                               "one of the matches:" + all};
            }
            id = text (matches[0], "id");
        }
        auto path {base () + "/bank-matches/" + encoded (id)};
        auto current {call ("GET", path)};
        call ("DELETE", path, nullptr, {{"If-Match", current.header ("etag")}});
        if (m_json)
            return exit_ok;
        std::cout << "Taken back.";
        if (!text (current.json, "payment").empty ())
            std::cout << " The payment " << text (current.json, "payment")
                      << " is as it was.";
        else if (!text (current.json, "voucher").empty ())
            std::cout << " The voucher " << text (current.json, "voucher")
                      << " is as it was.";
        std::cout << "\n";
        return exit_ok;
    }

    int bank_reconcile ()
    {
        auto path {base () + "/bank-accounts/" +
                   bank_account_id (argument (0, "which bank account")) +
                   "/reconciliation"};
        no_more (1);
        if (has ("date"))
            path += "?date=" + encoded (option ("date"));
        if (auto done {as_pdf (path)})
            return *done;
        auto told {call ("GET", path)};
        if (raw (told))
            return exit_ok;
        const auto& all {told.json};
        auto at_bank {text (all, "bank_balance")};
        pairs ({{"Bank account", text (all, "name") + " (" +
                                     text (all, "account_number") + ")"},
                {"Day", text (all, "date")},
                {"In the books", text (all, "book_balance")},
                {"At the bank", at_bank.empty ()
                                    ? "" : at_bank + " (" + text (all, "bank_date") + ")"},
                {"Difference", text (all, "difference")},
                {"Before the first line", text (all, "opening_difference")},
                {"In the books only", at_bank.empty () ? "" : text (all, "book_only_sum")},
                {"At the bank only", at_bank.empty () ? "" : text (all, "bank_only_sum")},
                {"Not read in", text (all, "unread")},
                {"Not explained", text (all, "unexplained")}});
        std::vector<std::vector<std::string>> rows;
        for (const auto& one : list (all, "bank_only"))
            rows.push_back ({text (one, "date"), text (one, "amount"),
                             text (one, "text"), text (one, "state")});
        if (!rows.empty ())
        {
            std::cout << "\nAt the bank and not in the books:\n";
            table ({"Day", "Amount>", "Text", "State"}, rows);
        }
        rows.clear ();
        for (const auto& one : list (all, "book_only"))
            rows.push_back ({text (one, "date"), text (one, "amount"),
                             text (one, "voucher_label"), text (one, "text"),
                             text (one, "later") == "yes" ? "at the bank later" : ""});
        if (!rows.empty ())
        {
            std::cout << "\nIn the books and not at the bank:\n";
            table ({"Day", "Amount>", "Voucher", "Text", ""}, rows);
        }
        return exit_ok;
    }

    /* --- Customers, suppliers, articles and the settings of invoices --- */

    /* What holds from a day on, such as the reference rate; without a value it
     * is taken away. The list is by the day. */
    static void set_from (json::object& object, const std::string& of,
                          const std::string& member, const std::string& from,
                          const std::string& value)
    {
        std::map<std::string, json::value> all;
        if (auto had {object.if_contains (of)}; had && had->is_array ())
            for (const auto& one : had->as_array ())
                all[text (one, "from")] = one;
        if (value.empty ())
            all.erase (from);
        else
            all[from] = json::object {{"from", from}, {member, value}};
        json::array list;
        for (auto& [day, one] : all)
            list.push_back (std::move (one));
        object[of] = std::move (list);
    }

    /* A field of the API from "NAME=VALUE", put into the object that is
     * going to be sent; a dot goes into an object inside it. */
    void set_field (json::object& into, const std::string& spec)
    {
        auto equals {spec.find ('=')};
        if (equals == std::string::npos || equals == 0)
            wrong_use ("\"" + spec + "\" is not a field: FIELD=VALUE is expected.");
        auto name {spec.substr (0, equals)};
        auto value {spec.substr (equals + 1)};
        auto object {&into};
        bool of_accounts {false};
        for (auto dot {name.find ('.')}; dot != std::string::npos;
             dot = name.find ('.'))
        {
            auto outer {name.substr (0, dot)};
            if (outer == "reference_rates")
                return set_from (*object, outer, "rate", name.substr (dot + 1), value);
            if (outer == "methods")
                return set_from (*object, outer, "method", name.substr (dot + 1), value);
            of_accounts = outer == "accounts";
            auto& inner = (*object)[outer];
            if (!inner.is_object ())
                inner = json::object {};
            object = &inner.as_object ();
            name.erase (0, dot + 1);
        }
        static const std::set<std::string> truths {
            "person", "hidden", "f_tax", "round_total", "credit", "prices_with_vat",
            "late_compensation", "compensation"};
        static const std::set<std::string> numbers {"payment_days", "first",
                                                    "reminder_days"};
        if (truths.count (name))
        {
            if (value != "yes" && value != "no")
                wrong_use (name + " is yes or no.");
            (*object)[name] = value == "yes";
        }
        else if (value.empty () && (numbers.count (name) || of_accounts))
            object->erase (name);
        else if (numbers.count (name))
        {
            int64_t number {0};
            auto end {value.data () + value.size ()};
            if (auto read {std::from_chars (value.data (), end, number)};
                read.ec != std::errc {} || read.ptr != end)
                wrong_use (name + " is a number.");
            (*object)[name] = number;
        }
        else
            (*object)[name] = (name == "account" || of_accounts) && !value.empty ()
                ? account_id (value) : value;
    }

    /* The object without what the server says of it: what may be sent back. */
    static json::object sent_back (const json::value& answer)
    {
        json::object object {answer.as_object ()};
        for (auto name : {"id", "etag", "in_use", "remarks", "logo", "numbers_begun"})
            object.erase (name);
        return object;
    }

    /* An object as lines, with a dot for what is inside another; what is
     * empty is left out. */
    void show_fields (const json::value& value, const std::string& before,
                      std::vector<std::pair<std::string, std::string>>& lines)
    {
        for (const auto& [key, one] : value.as_object ())
        {
            std::string name {before + std::string {key}};
            if (one.is_object ())
                show_fields (one, name + ".", lines);
            else if (one.is_array ())
            {
                std::string all;
                for (const auto& item : one.as_array ())
                    all += (all.empty () ? "" : ", ") +
                        (item.is_string () ? std::string {item.as_string ()}
                                           : json::serialize (item));
                lines.emplace_back (name, all);
            }
            else if (key == "etag")
                continue;
            else
            {
                auto shown {text (value, std::string {key}.c_str ())};
                /* An account is told by its number. */
                if (!shown.empty () && (key == "account" || before == "accounts."))
                    for (const auto& account : accounts ())
                        if (text (account, "id") == shown)
                            shown = text (account, "number") + " " +
                                text (account, "name");
                lines.emplace_back (name, shown);
            }
        }
    }

    void show_fields (const json::value& value)
    {
        std::vector<std::pair<std::string, std::string>> lines;
        show_fields (value, "", lines);
        pairs (lines);
    }

    /* The one with this number, or with this id. */
    std::string register_id (Register which, const std::string& reference)
    {
        std::string after;
        bool is_id {false};
        do
        {
            auto page {call ("GET", base () + path_of (which) +
                                        "?hidden=true&limit=1000&text=" +
                                        encoded (reference) +
                                        (after.empty () ? "" : "&after=" + after))};
            for (const auto& one : list (page.json, "items"))
                if (text (one, "number") == reference)
                    return text (one, "id");
            after = text (page.json, "next");
        } while (!after.empty ());
        is_id = reference.size () == 32 &&
            reference.find_first_not_of ("0123456789abcdef") == std::string::npos;
        if (is_id)
            return reference;
        throw Failure {exit_refused, std::string {"There is no "} +
                                         name_of (which) + " " + reference + "."};
    }

    template <Register which> int register_list ()
    {
        no_more (0);
        std::string query {has ("hidden") && yes_no ("hidden") ? "?hidden=true"
                                                               : "?hidden=false"};
        for (auto name : {"text", "limit"})
            if (has (name))
                query += std::string {"&"} + name + "=" + encoded (option (name));
        std::vector<std::vector<std::string>> rows;
        std::string after;
        do
        {
            auto page {call ("GET", base () + path_of (which) + query +
                                        (after.empty () ? "" : "&after=" + after))};
            raw (page);
            for (const auto& one : list (page.json, "items"))
                if (which == Register::Articles)
                    rows.push_back ({text (one, "number"), text (one, "name"),
                                     text (one, "price"), text (one, "unit"),
                                     text (one, "vat")});
                else
                    rows.push_back ({text (one, "number"), text (one, "name"),
                                     text (one, "organisation_number"),
                                     text (one, "email")});
            after = text (page.json, "next");
        } while (!after.empty () && has ("all"));
        if (m_json)
            return exit_ok;
        if (which == Register::Articles)
            table ({"Number", "Name", "Price>", "Unit", "VAT"}, rows);
        else
            table ({"Number", "Name", "Organisation number", "E-mail"}, rows);
        if (!after.empty ())
            std::cout << "(There are more; --all shows every one.)\n";
        return exit_ok;
    }

    template <Register which> int register_show ()
    {
        auto id {register_id (which, argument (0, std::string {"which "} +
                                                      name_of (which)))};
        no_more (1);
        auto one {call ("GET", base () + path_of (which) + "/" + id)};
        if (!raw (one))
            show_fields (one.json);
        return exit_ok;
    }

    template <Register which> int register_add ()
    {
        json::object wanted {
            {"name", argument (0, std::string {"what the "} + name_of (which) +
                                      " is called")}};
        for (size_t i = 1; i < arguments (); ++i)
            set_field (wanted, argument (i, ""));
        auto made {call ("POST", base () + path_of (which), wanted,
                         {{"Idempotency-Key", random_key ()}})};
        if (!raw (made))
            show_fields (made.json);
        return exit_ok;
    }

    template <Register which> int register_set ()
    {
        auto path {base () + path_of (which) + "/" +
                   register_id (which, argument (0, std::string {"which "} +
                                                        name_of (which)))};
        argument (1, "what to change");
        auto current {call ("GET", path)};
        auto wanted {sent_back (current.json)};
        for (size_t i = 1; i < arguments (); ++i)
            set_field (wanted, argument (i, ""));
        auto changed {call ("PUT", path, wanted,
                            {{"If-Match", current.header ("etag")}})};
        if (!raw (changed))
            show_fields (changed.json);
        return exit_ok;
    }

    template <Register which> int register_rm ()
    {
        auto reference {argument (0, std::string {"which "} + name_of (which))};
        no_more (1);
        auto path {base () + path_of (which) + "/" + register_id (which, reference)};
        auto current {call ("GET", path)};
        call ("DELETE", path, nullptr, {{"If-Match", current.header ("etag")}});
        if (!m_json)
            std::cout << "The " << name_of (which) << " " << reference
                      << " is removed.\n";
        return exit_ok;
    }

    /* --- Customer invoices --- */

    /* The one with this number, or with this id. */
    std::string invoice_id (const std::string& reference)
    {
        if (reference.size () == 32 &&
            reference.find_first_not_of ("0123456789abcdef") == std::string::npos)
            return reference;
        std::string after;
        do
        {
            auto page {call ("GET", base () + "/invoices?state=issued&limit=1000&text=" +
                                        encoded (reference) +
                                        (after.empty () ? "" : "&after=" + after))};
            for (const auto& one : list (page.json, "items"))
                if (text (one, "number") == reference)
                    return text (one, "id");
            after = text (page.json, "next");
        } while (!after.empty ());
        throw Failure {exit_refused, "There is no invoice " + reference + "."};
    }

    std::string invoice_path (const std::string& reference)
    {
        return base () + "/invoices/" + invoice_id (reference);
    }

    /* The code of a sale to such a customer: that of the article if both are
     * in the country, and otherwise the one that is for what is sold. */
    std::string vat_for (const json::value& customer, const json::value& article)
    {
        auto taxed {text (customer, "vat")};
        auto own {article.is_object () ? text (article, "vat") : ""};
        if (taxed.empty () || taxed == "domestic")
            return own.empty () ? "25" : own;
        auto kind {article.is_object () ? text (article, "kind") : "service"};
        auto rules {call ("GET", base () + "/invoice-rules")};
        for (const auto& sale : list (rules.json, "sales"))
            if (text (sale, "taxed") == taxed &&
                (text (sale, "kind").empty () || text (sale, "kind") == kind))
                return text (sale, "code");
        return "";
    }

    /* What stands from this word on: fields of the invoice, and after each
     * "line" the fields of one, and after each "buyer" those of one who gets a
     * tax reduction. */
    void set_invoice (json::object& wanted, size_t from)
    {
        json::array lines, buyers;
        json::value customer;
        auto begins {[&] (size_t i)
                     { return argument (i, "") == "line" || argument (i, "") == "buyer"; }};
        for (size_t i = from; i < arguments ();)
        {
            if (argument (i, "") == "buyer")
            {
                json::object buyer;
                for (++i; i < arguments () && !begins (i); ++i)
                    set_field (buyer, argument (i, ""));
                buyers.push_back (std::move (buyer));
                continue;
            }
            if (argument (i, "") != "line")
            {
                set_field (wanted, argument (i++, ""));
                continue;
            }
            json::object line;
            json::value article;
            for (++i; i < arguments () && !begins (i); ++i)
            {
                auto spec {argument (i, "")};
                if (spec.starts_with ("credits="))
                    line["credits"] = std::atoi (spec.c_str () + 8);
                else if (spec.starts_with ("article="))
                {
                    auto id {register_id (Register::Articles, spec.substr (8))};
                    article = call ("GET", base () + "/articles/" + id).json;
                    line["article"] = id;
                }
                else
                    set_field (line, spec);
            }
            if (article.is_object ())
            {
                auto take {[&] (const char* name, const std::string& value)
                           {
                               if (!line.contains (name) && !value.empty ())
                                   line[name] = value;
                           }};
                auto more {text (article, "text")};
                take ("text", text (article, "name") +
                                  (more.empty () ? "" : "\n" + more));
                for (auto name : {"unit", "price", "account"})
                    take (name, text (article, name));
            }
            if (line.contains ("quantity") && !line.contains ("vat") &&
                !line.contains ("credits"))
            {
                if (!customer.is_object ())
                    customer = call ("GET", base () + "/customers/" +
                                                text (wanted, "customer")).json;
                line["vat"] = vat_for (customer, article);
            }
            lines.push_back (std::move (line));
        }
        if (!lines.empty ())
            wanted["lines"] = std::move (lines);
        if (buyers.empty ())
            return;
        auto& house_work = wanted["house_work"];
        if (!house_work.is_object ())
            house_work = json::object {};
        house_work.as_object ()["buyers"] = std::move (buyers);
    }

    void show_invoice (const json::value& invoice)
    {
        const auto& worked {invoice.as_object ().at ("worked_out")};
        const auto& amounts {worked.as_object ().at ("amounts")};
        bool credit {text (invoice, "credit") == "yes"};
        auto currency {text (worked, "currency")};
        auto name {invoice.as_object ().contains ("buyer")
                       ? text (invoice.as_object ().at ("buyer"), "name") : ""};
        if (name.empty () && !text (invoice, "customer").empty ())
            name = text (call ("GET", base () + "/customers/" +
                                          text (invoice, "customer")).json, "name");
        pairs ({{credit ? "Credit note" : "Invoice",
                 text (invoice, "number").empty () ? "a draft" : text (invoice, "number")},
                {"Id", text (invoice, "id")},
                {"Customer", name},
                {"Date", text (worked, "date")},
                {"Due", text (worked, "due")},
                {"Reference", text (invoice, "reference")},
                {"Voucher", voucher_of (invoice)}});
        std::vector<std::vector<std::string>> rows;
        const auto& sums {list (amounts, "lines")};
        size_t number {0};
        for (const auto& line : list (invoice, "lines"))
        {
            auto sum {number < sums.size () ? std::string {sums[number].as_string ()} : ""};
            rows.push_back ({std::to_string (++number), text (line, "text"),
                             text (line, "quantity"), text (line, "unit"),
                             text (line, "price"), text (line, "vat"), sum});
        }
        if (!rows.empty ())
        {
            std::cout << "\n";
            table ({"Line>", "Text", "Quantity>", "", "Price>", "VAT", "Amount>"}, rows);
        }
        std::cout << "\n";
        std::vector<std::pair<std::string, std::string>> all {
            {"Net", text (amounts, "net")}};
        for (const auto& one : list (amounts, "vat"))
            all.emplace_back (text (one, "title"), text (one, "vat"));
        all.emplace_back ("Rounding", text (amounts, "rounding"));
        all.emplace_back ("Total", text (amounts, "total") + " " + currency);
        if (auto work {amounts.as_object ().if_contains ("house_work")})
        {
            all.emplace_back ("ROT/RUT deduction",
                              text (*work, "deduction") + " " + currency);
            all.emplace_back ("To pay", text (*work, "to_pay") + " " + currency);
        }
        if (auto open {text (invoice, "open")}; !open.empty ())
            all.emplace_back ("Open", open + " " + currency);
        pairs (all);
        rows.clear ();
        for (const auto& one : list (invoice, "settled"))
            rows.push_back ({text (one, "date"), text (one, "type"),
                             text (one, "amount"), text (one, "id")});
        if (!rows.empty ())
        {
            std::cout << "\n";
            table ({"Date", "Settled by", "Amount>", "Payment"}, rows);
        }
        rows.clear ();
        for (const auto& one : list (invoice, "deliveries"))
        {
            std::string to;
            if (one.as_object ().contains ("to"))
                for (const auto& address : list (one, "to"))
                    to += (to.empty () ? "" : ", ") + std::string {address.as_string ()};
            rows.push_back ({text (one, "date"), text (one, "way"), to,
                             text (one, "reminder")});
        }
        if (!rows.empty ())
        {
            std::cout << "\n";
            table ({"Date", "Sent by", "To", "Reminder"}, rows);
        }
        rows.clear ();
        for (const auto& one : list (invoice, "reminders"))
            rows.push_back ({text (one, "date"), text (one, "ordinal"),
                             text (one, "total"), text (one, "due"), text (one, "id")});
        if (!rows.empty ())
        {
            std::cout << "\n";
            table ({"Date", "Reminder>", "To pay>", "Due", "Id"}, rows);
        }
        rows.clear ();
        for (const auto& one : list (worked, "hindrances"))
            rows.push_back ({text (one, "code"), text (one, "field"),
                             text (one, "detail")});
        if (!rows.empty () && text (invoice, "state") == "draft")
        {
            std::cout << "\nIt cannot be issued yet:\n";
            table ({"What", "Where", "About"}, rows);
        }
    }

    int invoice_list ()
    {
        no_more (0);
        std::string query {"?limit=" + (has ("limit") ? encoded (option ("limit"))
                                                      : std::string {"100"})};
        for (auto name : {"text", "state", "from", "to"})
            if (has (name))
                query += std::string {"&"} + name + "=" + encoded (option (name));
        for (auto name : {"open", "overdue"})
            if (has (name) && yes_no (name))
                query += std::string {"&"} + name + "=true";
        if (has ("customer"))
            query += "&customer=" + register_id (Register::Customers, option ("customer"));
        std::vector<std::vector<std::string>> rows;
        std::string after;
        do
        {
            auto page {call ("GET", base () + "/invoices" + query +
                                        (after.empty () ? "" : "&after=" + after))};
            raw (page);
            for (const auto& one : list (page.json, "items"))
                rows.push_back ({text (one, "state") == "draft" ? text (one, "id")
                                                                : text (one, "number"),
                                 text (one, "state") == "draft" ? "draft"
                                 : text (one, "credit") == "yes" ? "credit" : "",
                                 text (one, "name"), text (one, "date"),
                                 text (one, "due"), text (one, "total"),
                                 text (one, "open"), text (one, "currency")});
            after = text (page.json, "next");
        } while (!after.empty () && has ("all"));
        if (m_json)
            return exit_ok;
        table ({"Number", "", "Customer", "Date", "Due", "Total>", "Open>", ""}, rows);
        if (!after.empty ())
            std::cout << "(There are more; --all shows every one.)\n";
        return exit_ok;
    }

    /* The voucher of an invoice, or that there is none yet. */
    static std::string voucher_of (const json::value& invoice)
    {
        if (auto label {text (invoice, "voucher_label")}; !label.empty ())
            return label;
        if (auto id {text (invoice, "voucher")}; !id.empty ())
            return id;
        const auto& worked {invoice.as_object ().at ("worked_out")};
        return text (worked, "cash") == "yes" ? "none until it is paid" : "";
    }

    int told_invoice (const Reply& answer)
    {
        if (!raw (answer))
            show_invoice (answer.json);
        return exit_ok;
    }

    int invoice_show ()
    {
        auto path {invoice_path (argument (0, "which invoice"))};
        no_more (1);
        return told_invoice (call ("GET", path));
    }

    int invoice_add ()
    {
        json::object wanted {{"customer", register_id (Register::Customers,
                                                       argument (0, "which customer"))}};
        set_invoice (wanted, 1);
        return told_invoice (call ("POST", base () + "/invoices", wanted,
                                   {{"Idempotency-Key", random_key ()}}));
    }

    int invoice_set ()
    {
        auto path {invoice_path (argument (0, "which invoice"))};
        argument (1, "what to change");
        auto current {call ("GET", path)};
        json::object wanted {current.json.as_object ()};
        for (auto name : {"id", "state", "existing", "number", "reference",
                          "worked_out", "buyer", "seller", "voucher",
                          "voucher_label", "issued_at", "issued_by",
                          "credit_notes", "settled", "deliveries", "reminders",
                          "house_work_status", "etag"})
            wanted.erase (name);
        set_invoice (wanted, 1);
        return told_invoice (call ("PUT", path, wanted,
                                   {{"If-Match", current.header ("etag")}}));
    }

    int invoice_rm ()
    {
        auto path {invoice_path (argument (0, "which invoice"))};
        no_more (1);
        auto current {call ("GET", path)};
        call ("DELETE", path, nullptr, {{"If-Match", current.header ("etag")}});
        if (!m_json)
            std::cout << "The " << (text (current.json, "existing") == "yes"
                                        ? "invoice" : "draft") << " is removed.\n";
        return exit_ok;
    }

    int invoice_issue ()
    {
        auto path {invoice_path (argument (0, "which invoice"))};
        no_more (1);
        auto current {call ("GET", path)};
        if (!m_json && !has ("yes"))
        {
            show_invoice (current.json);
            std::cout << "\n";
        }
        confirm ("Issue it?");
        return told_invoice (call ("POST", path + "/issue", nullptr,
                                   {{"If-Match", current.header ("etag")}}));
    }

    int invoice_pdf ()
    {
        auto path {invoice_path (argument (0, "which invoice"))};
        no_more (1);
        auto where {need ("output")};
        return write_out (call ("GET", path + "/pdf?download=true").body, where);
    }

    int invoice_credit ()
    {
        auto path {invoice_path (argument (0, "which invoice"))};
        no_more (1);
        return told_invoice (call ("POST", path + "/credit-note", nullptr,
                                   {{"Idempotency-Key", random_key ()}}));
    }

    int invoice_existing ()
    {
        json::object wanted {{"customer", register_id (Register::Customers,
                                                       argument (0, "which customer"))}};
        for (size_t i = 1; i < arguments (); ++i)
            set_field (wanted, argument (i, ""));
        return told_invoice (call ("POST", base () + "/existing-invoices", wanted,
                                   {{"Idempotency-Key", random_key ()}}));
    }

    int invoice_sent ()
    {
        auto path {invoice_path (argument (0, "which invoice"))};
        json::object wanted {{"way", "post"}};
        for (size_t i = 1; i < arguments (); ++i)
            set_field (wanted, argument (i, ""));
        auto made {call ("POST", path + "/deliveries", wanted,
                         {{"Idempotency-Key", random_key ()}})};
        if (!raw (made))
            std::cout << "It was sent " << text (made.json, "date") << ".\n";
        return exit_ok;
    }

    /* --- Reminders --- */

    int told_reminder (const Reply& answer)
    {
        if (raw (answer))
            return exit_ok;
        const auto& reminder {answer.json};
        auto currency {" " + text (reminder, "currency")};
        auto sum {[&] (const char* name)
                  {
                      auto value {text (reminder, name)};
                      return value.empty () ? value : value + currency;
                  }};
        pairs ({{"Reminder", text (reminder, "ordinal")},
                {"Id", text (reminder, "id")},
                {"Invoice", text (reminder, "number")},
                {"Date", text (reminder, "date")},
                {"Due", text (reminder, "due")},
                {"Open", sum ("open")},
                {"Interest", sum ("interest")},
                {"Fee", sum ("fee")},
                {"Earlier fees", sum ("earlier_fees")},
                {"Compensation", sum ("compensation")},
                {"Earlier compensation", sum ("earlier_compensation")},
                {"Fees paid", sum ("fees_paid")},
                {"To pay", sum ("total")},
                {"Sent", text (reminder, "sent")}});
        std::vector<std::vector<std::string>> rows;
        for (const auto& one : list (reminder, "periods"))
            rows.push_back ({text (one, "from"), text (one, "to"), text (one, "days"),
                             text (one, "amount"), text (one, "rate"),
                             text (one, "interest")});
        if (!rows.empty ())
        {
            std::cout << "\n";
            table ({"From", "To", "Days>", "Unpaid>", "Percent>", "Interest>"}, rows);
        }
        for (const auto& remark : list (reminder, "remarks"))
            std::cout << "\nNote: " << std::string {remark.as_string ()} << "\n";
        return exit_ok;
    }

    int reminder_add ()
    {
        auto path {invoice_path (argument (0, "which invoice"))};
        json::object wanted;
        for (size_t i = 1; i < arguments (); ++i)
        {
            auto field {argument (i, "")};
            /* Of a payment it is an amount, and here whether there is any. */
            if (field == "interest=yes" || field == "interest=no")
                wanted["interest"] = field == "interest=yes";
            else
                set_field (wanted, field);
        }
        return told_reminder (
            has ("check") ? call ("POST", path + "/reminder-calculation", wanted)
                          : call ("POST", path + "/reminders", wanted,
                                  {{"Idempotency-Key", random_key ()}}));
    }

    std::string reminder_path ()
    {
        auto path {base () + "/reminders/" + encoded (argument (0, "which reminder"))};
        no_more (1);
        return path;
    }

    int reminder_show () { return told_reminder (call ("GET", reminder_path ())); }

    int reminder_pdf ()
    {
        auto path {reminder_path ()};
        auto where {need ("output")};
        return write_out (call ("GET", path + "/pdf?download=true").body, where);
    }

    int reminder_rm ()
    {
        auto path {reminder_path ()};
        auto current {call ("GET", path)};
        call ("DELETE", path, nullptr, {{"If-Match", current.header ("etag")}});
        if (!m_json)
            std::cout << "The reminder is taken away.\n";
        return exit_ok;
    }

    /* --- ROT and RUT --- */

    int house_work_list ()
    {
        no_more (0);
        auto found {call ("GET", base () + "/house-work")};
        if (raw (found))
            return exit_ok;
        std::vector<std::vector<std::string>> rows;
        for (const auto& one : list (found.json, "invoices"))
            rows.push_back ({text (one, "kind"), text (one, "year"),
                             text (one, "number"), text (one, "name"),
                             text (one, "paid_on"), text (one, "buyers"),
                             text (one, "amount")});
        table ({"Kind", "Year", "Invoice", "Customer", "Paid", "Buyers>", "Amount>"},
               rows);
        return exit_ok;
    }

    int house_work_claims ()
    {
        no_more (0);
        auto found {call ("GET", base () + "/house-work/claims")};
        if (raw (found))
            return exit_ok;
        std::vector<std::vector<std::string>> rows;
        for (const auto& one : list (found.json, "claims"))
            rows.push_back ({text (one, "name"), text (one, "kind"), text (one, "year"),
                             text (one, "buyers"), text (one, "amount"),
                             text (one, "received"), text (one, "id")});
        table ({"Name", "Kind", "Year", "Buyers>", "Amount>", "Paid>", "Id"}, rows);
        return exit_ok;
    }

    int told_claim (const Reply& answer)
    {
        if (raw (answer))
            return exit_ok;
        const auto& claim {answer.json};
        pairs ({{"Request", text (claim, "name")},
                {"Id", text (claim, "id")},
                {"Kind", text (claim, "kind")},
                {"Year", text (claim, "year")},
                {"Amount", text (claim, "amount")},
                {"Paid", text (claim, "received")},
                {"Payment", text (claim, "payment")}});
        std::vector<std::vector<std::string>> rows;
        for (const auto& one : list (claim, "cases"))
            rows.push_back ({text (one, "number"), text (one, "name"),
                             text (one, "personal_number"), text (one, "paid_on"),
                             text (one, "labour"), text (one, "paid"),
                             text (one, "amount")});
        std::cout << "\n";
        table ({"Invoice", "Buyer", "Number", "Paid on", "Labour>", "Paid>", "Amount>"},
               rows);
        return exit_ok;
    }

    int house_work_claim ()
    {
        auto kind {argument (0, "rot or rut")};
        auto year {argument (1, "for which year")};
        json::object wanted {{"kind", kind}, {"year", std::atoi (year.c_str ())}};
        if (has ("name"))
            wanted["name"] = option ("name");
        json::array invoices;
        for (size_t i = 2; i < arguments (); ++i)
        {
            auto word {argument (i, "")};
            auto colon {word.rfind (':')};
            json::object one {{"invoice", invoice_id (word.substr (0, colon))}};
            for (auto more {colon == std::string::npos ? "" : word.substr (colon + 1)};
                 !more.empty ();)
            {
                auto comma {more.find (',')};
                auto who {more.substr (0, comma)};
                if (who != "subcontractor" && who != "staffing")
                    throw Failure {exit_usage, "After the invoice it is subcontractor, "
                                               "staffing or both, and not " + who + "."};
                one[who] = true;
                more = comma == std::string::npos ? "" : more.substr (comma + 1);
            }
            invoices.push_back (std::move (one));
        }
        if (invoices.empty ())
            for (const auto& one :
                 list (call ("GET", base () + "/house-work").json, "invoices"))
                if (text (one, "kind") == kind && text (one, "year") == year)
                    invoices.push_back (json::object {{"invoice", text (one, "invoice")}});
        wanted["invoices"] = std::move (invoices);
        return told_claim (call ("POST", base () + "/house-work/claims", wanted,
                                 {{"Idempotency-Key", random_key ()}}));
    }

    std::string claim_path ()
    {
        auto path {base () + "/house-work/claims/" +
                   encoded (argument (0, "which request"))};
        no_more (1);
        return path;
    }

    int house_work_show () { return told_claim (call ("GET", claim_path ())); }

    int house_work_file ()
    {
        auto path {claim_path ()};
        auto where {need ("output")};
        return write_out (call ("GET", path + "/file").body, where);
    }

    int house_work_rm ()
    {
        auto path {claim_path ()};
        auto current {call ("GET", path)};
        call ("DELETE", path, nullptr, {{"If-Match", current.header ("etag")}});
        if (!m_json)
            std::cout << "The request is taken away.\n";
        return exit_ok;
    }

    /* --- The end of a year with the cash method --- */

    std::string closing_path (size_t at)
    {
        auto path {base () + "/cash-closing"};
        return arguments () > at ? path + "?date=" + encoded (argument (at, "")) : path;
    }

    void show_closing (const json::value& plan)
    {
        std::cout << "At the end of the year, " << text (plan, "date") << ".\n";
        if (text (plan, "cash") != "yes")
            std::cout << "The company does not have the cash method that year.\n";
        if (text (plan, "posted") == "yes")
            std::cout << "The day is posted, and nothing can be entered on it.\n";
        for (auto side : {"customers", "suppliers"})
        {
            const auto& found {plan.as_object ().at (side)};
            std::vector<std::vector<std::string>> rows;
            for (const auto& one : list (found, "invoices"))
                rows.push_back ({text (one, "number"), text (one, "name"),
                                 text (one, "date"),
                                 text (one, "open") + " " + text (one, "currency"),
                                 text (one, "value")});
            if (rows.empty ())
                continue;
            std::cout << (side == std::string {"customers"}
                              ? "\nNot paid by customers, and not entered:\n\n"
                              : "\nNot paid to suppliers, and not entered:\n\n");
            rows.push_back ({"", "", "", "", text (found, "total")});
            table ({"Number", "Name", "Date", "Open>", "Amount>"}, rows);
        }
        std::vector<std::vector<std::string>> rows;
        for (const auto& one : list (plan, "made"))
            rows.push_back ({text (one, "of"), text (one, "invoices"),
                             text (one, "total"),
                             text (one, "voucher_label").empty ()
                                 ? text (one, "voucher") : text (one, "voucher_label"),
                             text (one, "id")});
        if (!rows.empty ())
        {
            std::cout << "\nEntered:\n\n";
            table ({"Of", "Invoices>", "Amount>", "Voucher", "Id"}, rows);
        }
    }

    int cash_closing_show ()
    {
        no_more (1);
        auto plan {call ("GET", closing_path (0))};
        if (!raw (plan))
            show_closing (plan.json);
        return exit_ok;
    }

    int cash_closing_add ()
    {
        no_more (1);
        auto plan {call ("GET", closing_path (0))};
        auto date {text (plan.json, "date")};
        auto made {call ("POST", base () + "/cash-closing",
                         json::object {{"date", date},
                                       {"etag", text (plan.json, "etag")}},
                         {{"Idempotency-Key", random_key ()}})};
        if (!raw (made))
            show_closing (call ("GET", base () + "/cash-closing?date=" +
                                           encoded (date)).json);
        return exit_ok;
    }

    int cash_closing_rm ()
    {
        auto plan {call ("GET", closing_path (0))};
        auto id {argument (1, "which one")};
        no_more (2);
        for (const auto& one : list (plan.json, "made"))
            if (text (one, "id") == id)
            {
                call ("DELETE", base () + "/cash-closing/" + encoded (id), nullptr,
                      {{"If-Match", "\"" + text (one, "etag") + "\""}});
                if (!m_json)
                    std::cout << "It is taken back.\n";
                return exit_ok;
            }
        throw Failure {exit_refused, "There is no such one that year."};
    }

    /* --- Invoices from suppliers --- */

    /* The one with this number here, or with this id. */
    std::string bill_id (const std::string& reference)
    {
        if (reference.size () == 32 &&
            reference.find_first_not_of ("0123456789abcdef") == std::string::npos)
            return reference;
        std::string after;
        do
        {
            auto page {call ("GET", base () + "/supplier-invoices?limit=1000&text=" +
                                        encoded (reference) +
                                        (after.empty () ? "" : "&after=" + after))};
            for (const auto& one : list (page.json, "items"))
                if (text (one, "serial") == reference)
                    return text (one, "id");
            after = text (page.json, "next");
        } while (!after.empty ());
        throw Failure {exit_refused, "There is no invoice " + reference +
                                         " from a supplier."};
    }

    std::string bill_path (const std::string& reference)
    {
        return base () + "/supplier-invoices/" + bill_id (reference);
    }

    void set_bill (json::object& wanted, size_t from)
    {
        json::array lines, documents;
        for (size_t i = from; i < arguments ();)
        {
            auto word {argument (i++, "")};
            if (word.starts_with ("document="))
            {
                auto path {document_path (word.substr (9))};
                documents.emplace_back (path.substr (path.rfind ('/') + 1));
            }
            else if (word != "line")
                set_field (wanted, word);
            else
            {
                json::object line;
                for (; i < arguments () && argument (i, "") != "line" &&
                       !argument (i, "").starts_with ("document="); ++i)
                    set_field (line, argument (i, ""));
                lines.push_back (std::move (line));
            }
        }
        if (!lines.empty ())
            wanted["lines"] = std::move (lines);
        if (!documents.empty ())
            wanted["documents"] = std::move (documents);
    }

    /* What it comes to: of one that has been entered or that would be. */
    void show_bill_sums (const json::value& bill, const json::value& worked)
    {
        const auto& amounts {worked.as_object ().at ("amounts")};
        const auto& sums {list (amounts, "lines")};
        std::vector<std::vector<std::string>> rows;
        size_t number {0};
        for (const auto& line : list (bill, "lines"))
        {
            if (number >= sums.size ())
                break;
            const auto& sum {sums[number++]};
            rows.push_back ({std::to_string (number), text (line, "text"),
                             text (line, "vat"), text (sum, "net"), text (sum, "vat")});
        }
        if (!rows.empty ())
        {
            table ({"Line>", "Text", "Code", "Net>", "VAT>"}, rows);
            std::cout << "\n";
        }
        pairs ({{"Net", text (amounts, "net")},
                {"VAT", text (amounts, "vat")},
                {"Rounding", text (amounts, "rounding")},
                {"Total", text (amounts, "total") + " " + text (worked, "currency")},
                {"In the books", text (amounts, "total_value")}});
        rows.clear ();
        for (const auto& line : list (worked, "posting"))
            rows.push_back ({text (line, "number"), text (line, "name"),
                             text (line, "amount")});
        if (!rows.empty ())
        {
            std::cout << "\n";
            table ({"Account", "Name", "Amount>"}, rows);
        }
        rows.clear ();
        for (const auto& one : list (worked, "hindrances"))
            rows.push_back ({text (one, "code"), text (one, "field"),
                             text (one, "detail")});
        for (const auto& one : list (worked, "remarks"))
            rows.push_back ({std::string {one.as_string ()}, "", "(a remark)"});
        if (!rows.empty ())
        {
            std::cout << "\n";
            table ({"What", "Where", "About"}, rows);
        }
    }

    int told_bill (const Reply& answer)
    {
        if (raw (answer))
            return exit_ok;
        const auto& bill {answer.json};
        auto currency {text (bill, "currency")};
        pairs ({{text (bill, "credit") == "yes" ? "Credit note" : "Invoice",
                 text (bill, "number")},
                {"Serial", text (bill, "serial")},
                {"Id", text (bill, "id")},
                {"Supplier", text (bill, "name")},
                {"Date", text (bill, "date")},
                {"Due", text (bill, "due")},
                {"Reference", text (bill, "reference")},
                {"Voucher", voucher_of (bill)},
                {"Taken back", text (bill, "voided") == "yes" ? "yes" : ""},
                {"Paid in a new way", text (bill, "pay_to_changed") == "yes"
                                          ? "yes, since it was entered" : ""},
                {"Open", text (bill, "open") + " " + currency}});
        std::cout << "\n";
        show_bill_sums (bill, bill.as_object ().at ("worked_out"));
        std::vector<std::vector<std::string>> rows;
        for (const auto& one : list (bill, "settled"))
            rows.push_back ({text (one, "date"), text (one, "type"),
                             text (one, "amount"), text (one, "id")});
        if (!rows.empty ())
        {
            std::cout << "\n";
            table ({"Date", "Settled by", "Amount>", "Payment"}, rows);
        }
        return exit_ok;
    }

    int bill_list ()
    {
        no_more (0);
        std::string query {"?limit=" + (has ("limit") ? encoded (option ("limit"))
                                                      : std::string {"100"})};
        for (auto name : {"text", "from", "to"})
            if (has (name))
                query += std::string {"&"} + name + "=" + encoded (option (name));
        for (auto name : {"open", "overdue"})
            if (has (name) && yes_no (name))
                query += std::string {"&"} + name + "=true";
        if (has ("by-due"))
            query += "&order=due";
        if (has ("supplier"))
            query += "&supplier=" + register_id (Register::Suppliers, option ("supplier"));
        std::vector<std::vector<std::string>> rows;
        std::string after;
        do
        {
            auto page {call ("GET", base () + "/supplier-invoices" + query +
                                        (after.empty () ? "" : "&after=" + after))};
            raw (page);
            for (const auto& one : list (page.json, "items"))
                rows.push_back ({text (one, "serial"), text (one, "number"),
                                 text (one, "voided") == "yes" ? "taken back"
                                 : text (one, "credit") == "yes" ? "credit" : "",
                                 text (one, "name"), text (one, "date"),
                                 text (one, "due"), text (one, "total"),
                                 text (one, "open"), text (one, "currency")});
            after = text (page.json, "next");
        } while (!after.empty () && has ("all"));
        if (m_json)
            return exit_ok;
        table ({"Serial>", "Number", "", "Supplier", "Date", "Due", "Total>", "Open>",
                ""}, rows);
        if (!after.empty ())
            std::cout << "(There are more; --all shows every one.)\n";
        return exit_ok;
    }

    int bill_show ()
    {
        auto path {bill_path (argument (0, "which invoice"))};
        no_more (1);
        return told_bill (call ("GET", path));
    }

    int bill_add ()
    {
        json::object wanted {{"supplier", register_id (Register::Suppliers,
                                                       argument (0, "which supplier"))}};
        set_bill (wanted, 1);
        if (!has ("check"))
            return told_bill (call ("POST", base () + "/supplier-invoices", wanted,
                                    {{"Idempotency-Key", random_key ()}}));
        wanted.erase ("documents");
        auto worked {call ("POST", base () + "/supplier-invoice-calculation", wanted)};
        if (!raw (worked))
            show_bill_sums (wanted, worked.json);
        return exit_ok;
    }

    int bill_replace ()
    {
        auto path {bill_path (argument (0, "which invoice"))};
        argument (1, "what to change");
        auto current {call ("GET", path)};
        json::object wanted {current.json.as_object ()};
        for (auto name : {"id", "serial", "existing", "voided", "name", "pay_to",
                          "pay_to_changed", "worked_out", "documents", "voucher", "voucher_label",
                          "made_at", "made_by", "credit_notes", "open", "open_value", "settled",
                          "etag"})
            wanted.erase (name);
        set_bill (wanted, 1);
        return told_bill (call ("POST", path + "/replacement", wanted,
                                {{"If-Match", current.header ("etag")}}));
    }

    int bill_rm ()
    {
        auto path {bill_path (argument (0, "which invoice"))};
        no_more (1);
        auto current {call ("GET", path)};
        json::object wanted;
        for (auto name : {"date", "reason"})
            if (has (name))
                wanted[name] = option (name);
        confirm ("Take it back?");
        auto left {call ("POST", path + "/withdrawal", wanted,
                         {{"If-Match", current.header ("etag")}})};
        if (raw (left))
            return exit_ok;
        std::cout << (left.json.as_object ().contains ("supplier_invoice")
                          ? "The invoice is taken back, with a correcting voucher.\n"
                          : "The invoice is taken away.\n");
        return exit_ok;
    }

    int bill_existing ()
    {
        json::object wanted {{"supplier", register_id (Register::Suppliers,
                                                       argument (0, "which supplier"))}};
        for (size_t i = 1; i < arguments (); ++i)
            set_field (wanted, argument (i, ""));
        return told_bill (call ("POST", base () + "/existing-supplier-invoices", wanted,
                                {{"Idempotency-Key", random_key ()}}));
    }

    /* --- Payments --- */

    void show_payment (const json::value& payment)
    {
        pairs ({{"Payment", text (payment, "id")},
                {"Type", text (payment, "type")},
                {"Date", text (payment, "date")},
                {text (payment, "supplier") == "yes" ? "Supplier" : "Customer",
                 text (payment, "name")},
                {"Amount", text (payment, "amount")},
                {"Charge", text (payment, "charge")},
                {"Interest", text (payment, "interest")},
                {"Fee", text (payment, "fee")},
                {"Rounding", text (payment, "rounding")},
                {"Exchange", text (payment, "exchange")},
                {"Note", text (payment, "note")},
                {"Voucher", text (payment, "voucher_label").empty ()
                                ? text (payment, "voucher")
                                : text (payment, "voucher_label")},
                {"Takes back", text (payment, "undoes")},
                {"Taken back by", text (payment, "undone_by")}});
        std::cout << "\n";
        std::vector<std::vector<std::string>> rows;
        bool open {false};
        for (const auto& part : list (payment, "parts"))
        {
            open = open || !text (part, "open").empty ();
            rows.push_back ({text (part, "number"),
                             text (part, "credit") == "yes" ? "credit" : "",
                             text (part, "amount"), text (part, "currency"),
                             text (part, "open")});
        }
        table ({"Invoice", "", "Settled>", "", open ? "Left>" : ""}, rows);
        rows.clear ();
        for (const auto& line : list (payment, "lines"))
            rows.push_back ({text (line, "number"), text (line, "name"),
                             text (line, "amount")});
        if (!rows.empty ())
        {
            std::cout << "\n";
            table ({"Account", "Name", "Amount>"}, rows);
        }
    }

    int payment_list ()
    {
        no_more (0);
        std::string query {"?limit=" + (has ("limit") ? encoded (option ("limit"))
                                                      : std::string {"100"})};
        for (auto name : {"from", "to"})
            if (has (name))
                query += std::string {"&"} + name + "=" + encoded (option (name));
        if (has ("customer"))
            query += "&customer=" + register_id (Register::Customers, option ("customer"));
        if (has ("supplier"))
            query += "&supplier=" + register_id (Register::Suppliers, option ("supplier"));
        if (has ("suppliers"))
            query += "&of=suppliers";
        if (has ("invoice"))
            query += "&invoice=" + (has ("suppliers") || has ("supplier")
                                        ? bill_id (option ("invoice"))
                                        : invoice_id (option ("invoice")));
        std::vector<std::vector<std::string>> rows;
        std::string after;
        do
        {
            auto page {call ("GET", base () + "/payments" + query +
                                        (after.empty () ? "" : "&after=" + after))};
            raw (page);
            for (const auto& one : list (page.json, "items"))
            {
                std::string numbers;
                for (const auto& part : list (one, "parts"))
                    numbers += (numbers.empty () ? "" : ", ") + text (part, "number");
                rows.push_back ({text (one, "date"), text (one, "type"),
                                 text (one, "name"), numbers, text (one, "amount"),
                                 text (one, "voucher_label"), text (one, "id")});
            }
            after = text (page.json, "next");
        } while (!after.empty () && has ("all"));
        if (m_json)
            return exit_ok;
        table ({"Date", "Type", "Name", "Invoices", "Amount>", "Voucher", "Id"},
               rows);
        if (!after.empty ())
            std::cout << "(There are more; --all shows every one.)\n";
        return exit_ok;
    }

    int payment_show ()
    {
        auto payment {call ("GET", base () + "/payments/" +
                                       encoded (argument (0, "which payment")))};
        no_more (1);
        if (!raw (payment))
            show_payment (payment.json);
        return exit_ok;
    }

    int payment_add ()
    {
        json::object wanted;
        json::array parts;
        argument (0, "which invoice");
        for (size_t i = 0; i < arguments (); ++i)
        {
            auto word {argument (i, "")};
            if (word.find ('=') != std::string::npos)
            {
                set_field (wanted, word);
                continue;
            }
            auto colon {word.rfind (':')};
            auto which {word.substr (0, colon)};
            json::object part {{"invoice", has ("suppliers") ? bill_id (which)
                                                             : invoice_id (which)}};
            if (colon != std::string::npos)
                part["amount"] = word.substr (colon + 1);
            parts.push_back (std::move (part));
        }
        wanted["parts"] = std::move (parts);
        auto made {has ("check")
                       ? call ("POST", base () + "/payment-calculation", wanted)
                       : call ("POST", base () + "/payments", wanted,
                               {{"Idempotency-Key", random_key ()}})};
        if (!raw (made))
            show_payment (made.json);
        return exit_ok;
    }

    int payment_undo ()
    {
        auto path {base () + "/payments/" + encoded (argument (0, "which payment"))};
        no_more (1);
        auto current {call ("GET", path)};
        json::object wanted;
        for (auto name : {"date", "reason"})
            if (has (name))
                wanted[name] = option (name);
        confirm ("Take it back?");
        auto undone {call ("POST", path + "/undo", wanted,
                           {{"If-Match", current.header ("etag")}})};
        if (raw (undone))
            return exit_ok;
        if (undone.json.as_object ().contains ("payment"))
            show_payment (undone.json.as_object ().at ("payment"));
        else
            std::cout << "The payment is taken away.\n";
        return exit_ok;
    }

    int report_receivables () { return report_open_items (Register::Customers); }
    int report_payables () { return report_open_items (Register::Suppliers); }

    int report_open_items (Register of)
    {
        no_more (0);
        bool owed {of == Register::Customers};
        auto address {base () + (owed ? "/reports/receivables" : "/reports/payables")};
        std::string query;
        if (has ("date"))
            query += "&date=" + encoded (option ("date"));
        if (auto one {owed ? "customer" : "supplier"}; has (one))
            query += std::string {"&"} + one + "=" + register_id (of, option (one));
        if (!query.empty ())
            address += "?" + query.substr (1);
        if (auto written {as_pdf (address)})
            return *written;
        auto report {call ("GET", address)};
        if (raw (report))
            return exit_ok;
        std::cout << (owed ? "Accounts receivable " : "Accounts payable ") << text (report.json, "date") << ", "
                  << text (report.json, "currency") << "\n\n";
        std::vector<std::vector<std::string>> rows;
        auto ages {[] (std::vector<std::string> row, const json::value& of,
                       const char* sum)
                   {
                       for (const auto& age : list (of, "ages"))
                           row.emplace_back (age.as_string ());
                       row.push_back (text (of, sum));
                       return row;
                   }};
        for (const auto& party : list (report.json, "parties"))
            rows.push_back (ages ({text (party, "number"), text (party, "name")}, party,
                                  "value"));
        rows.push_back (ages ({"", ""}, report.json, "total"));
        table ({owed ? "Customer" : "Supplier", "Name", "Not due>", "1-30>", "31-60>", "61-90>", "Over 90>",
                "Total>"}, rows);
        if (auto difference {text (report.json, "difference")}; !difference.empty ())
        {
            if (auto apart {text (report.json, "not_in_books")}; !apart.empty ())
                std::cout << "\nNot in the books until it is paid: " << apart << ".";
            std::cout << "\nThe accounts have " << text (report.json, "ledger")
                      << "; the difference is " << difference << ".\n";
        }
        return exit_ok;
    }

    int report_eu_sales ()
    {
        auto from {argument (0, "from which date")};
        auto to {argument (1, "to which date")};
        no_more (2);
        auto report {call ("GET", base () + "/reports/eu-sales?from=" + encoded (from) +
                                      "&to=" + encoded (to))};
        if (raw (report))
            return exit_ok;
        std::vector<std::vector<std::string>> rows;
        for (const auto& one : list (report.json, "buyers"))
            rows.push_back ({text (one, "vat_number"), text (one, "name"),
                             text (one, "goods"), text (one, "services")});
        rows.push_back ({"", "", text (report.json, "goods"),
                         text (report.json, "services")});
        table ({"VAT number", "Name", "Goods>", "Services>"}, rows);
        return exit_ok;
    }

    int invoicing_show ()
    {
        no_more (0);
        auto settings {call ("GET", base () + "/invoice-settings")};
        if (!raw (settings))
            show_fields (settings.json);
        return exit_ok;
    }

    int invoicing_set ()
    {
        argument (0, "what to change");
        auto path {base () + "/invoice-settings"};
        auto current {call ("GET", path)};
        auto wanted {sent_back (current.json)};
        for (size_t i = 0; i < arguments (); ++i)
            set_field (wanted, argument (i, ""));
        auto changed {call ("PUT", path, wanted,
                            {{"If-Match", current.header ("etag")}})};
        if (!raw (changed))
            show_fields (changed.json);
        return exit_ok;
    }

    int invoicing_logo ()
    {
        auto path {base () + "/invoice-settings/logo"};
        if (has ("remove"))
        {
            no_more (0);
            auto changed {call ("DELETE", path)};
            if (!raw (changed))
                std::cout << "The logotype is removed.\n";
            return exit_ok;
        }
        auto content {content_of (argument (0, "which picture"))};
        no_more (1);
        auto changed {taken (m_client.request (
            "PUT", path, content, {{"Content-Type", "application/octet-stream"}}))};
        if (!raw (changed))
            std::cout << "The logotype is changed.\n";
        return exit_ok;
    }

    int invoicing_rules ()
    {
        no_more (0);
        auto rules {call ("GET", base () + "/invoice-rules")};
        if (raw (rules))
            return exit_ok;
        std::vector<std::vector<std::string>> rows;
        for (const auto& one : list (rules.json, "sales"))
            rows.push_back ({text (one, "code"), text (one, "title"),
                             text (one, "rate") + " %", text (one, "taxed")});
        table ({"Code", "VAT", "Rate>", "For"}, rows);
        std::cout << "\n";
        rows.clear ();
        for (const auto& one : list (rules.json, "purchases"))
            rows.push_back ({text (one, "code"), text (one, "title"),
                             text (one, "rate") + " %", text (one, "taxed")});
        table ({"Code", "VAT of purchases", "Rate>", "From"}, rows);
        std::cout << "\n";
        rows.clear ();
        for (const auto& one : list (rules.json, "house_works"))
            rows.push_back ({text (one, "code"), text (one, "title"),
                             text (one, "kind")});
        table ({"Code", "Work at home", "Kind"}, rows);
        std::cout << "\n";
        rows.clear ();
        for (const auto& one : list (rules.json, "accounts"))
            rows.push_back ({text (one, "key"), text (one, "title"),
                             text (one, "number"),
                             text (one, "account").empty ()
                                 ? (text (one, "optional") == "yes" ? "none" : "missing")
                                 : text (one, "chosen") == "yes" ? "chosen" : ""});
        table ({"Key", "Used for", "Account", ""}, rows);
        return exit_ok;
    }

    /* --- Mail --- */

    /* The account that is meant: the company's, or the server's. */
    std::string mail_account_path ()
    {
        return has ("server-account") ? std::string {"/api/v1/mail-account"}
                                      : base () + "/mail-account";
    }

    void show_mail (const json::value& sent)
    {
        std::string to;
        for (const auto& address : list (sent, "to"))
            to += (to.empty () ? "" : ", ") + std::string {address.as_string ()};
        std::string attached;
        for (const auto& one : list (sent, "attachments"))
            attached += (attached.empty () ? "" : ", ") + text (one, "name");
        pairs ({{"Sent", text (sent, "at")},
                {"To", to},
                {"Subject", text (sent, "subject")},
                {"Attached", attached},
                {"Message-ID", text (sent, "message_id")}});
    }

    int mail_show ()
    {
        no_more (0);
        auto account {call ("GET", mail_account_path ())};
        if (raw (account))
            return exit_ok;
        const auto& found {account.json};
        pairs ({{"Server", text (found, "host") + ":" + text (found, "port") + " (" +
                               text (found, "security") + ")"},
                {"Account", text (found, "username")},
                {"Password", text (found, "password_set") == "yes" ? "set" : "none"},
                {"From", text (found, "from_name").empty ()
                             ? text (found, "from_address")
                             : text (found, "from_name") + " <" +
                                   text (found, "from_address") + ">"},
                {"Reply to", text (found, "reply_to")},
                {"Signature", text (found, "signature")},
                {"Set", text (found, "updated_at") + " by " + text (found, "updated_by")}});
        return exit_ok;
    }

    int mail_set ()
    {
        no_more (0);
        json::object account {{"host", need ("host")}, {"from_address", need ("from-address")}};
        if (has ("port"))
        {
            int port {0};
            const auto given {option ("port")};
            auto [end, failure] {std::from_chars (given.data (), given.data () + given.size (),
                                                  port)};
            if (failure != std::errc {} || end != given.data () + given.size ())
                wrong_use ("--port is a number.");
            account["port"] = port;
        }
        for (const auto& [name, member] :
             std::vector<std::pair<const char*, const char*>> {{"security", "security"},
                                                               {"username", "username"},
                                                               {"from-name", "from_name"},
                                                               {"reply-to", "reply_to"},
                                                               {"signature", "signature"}})
            if (has (name))
                account[member] = option (name);
        if (has ("password-stdin") && has ("no-password"))
            wrong_use ("--password-stdin or --no-password, not both.");
        if (has ("no-password"))
            account["password"] = "";
        if (has ("password-stdin"))
        {
            std::string password;
            std::getline (std::cin, password);
            if (!password.empty () && password.back () == '\r')
                password.pop_back ();
            if (password.empty ())
                wrong_use ("No password came on standard in.");
            account["password"] = password;
        }
        auto set {call ("PUT", mail_account_path (), account)};
        if (!raw (set))
            std::cout << "The mail account is set; \"gcse mail test ADDRESS\" tries it.\n";
        return exit_ok;
    }

    int mail_rm ()
    {
        no_more (0);
        call ("DELETE", mail_account_path ());
        if (!m_json)
            std::cout << "The mail account is taken away.\n";
        return exit_ok;
    }

    /* The organisations that the caller is in, and the ones that have
     * asked them in. */
    int organisation_list ()
    {
        no_more (0);
        auto all {call ("GET", "/api/v1/account/organisations")};
        if (raw (all))
            return exit_ok;
        std::vector<std::vector<std::string>> rows;
        for (const auto& one : list (all.json, "items"))
        {
            std::string how {text (one, "pending") == "yes"
                                 ? "asked in by " + text (one, "asked_by")
                                 : text (one, "home") == "yes" ? "home" : "guest"};
            if (text (one, "administrator") == "yes" && text (one, "pending") != "yes")
                how += ", administrator";
            if (text (one, "suspended") == "yes")
                how += ", shut";
            rows.push_back ({text (one, "short_name"), text (one, "name"), how});
        }
        table ({"Short name", "Name", "As"}, rows);
        return exit_ok;
    }

    int organisation_accept ()
    {
        auto which {argument (0, "which organisation")};
        no_more (1);
        call ("POST", "/api/v1/account/organisations/" + encoded (which));
        if (!m_json)
            std::cout << "You are a member of " << shown (which) << ".\n";
        return exit_ok;
    }

    /* Say no to one that asked, or leave one. */
    int organisation_leave ()
    {
        auto which {argument (0, "which organisation")};
        no_more (1);
        call ("DELETE", "/api/v1/account/organisations/" + encoded (which));
        if (!m_json)
            std::cout << "You are no member of " << shown (which) << ".\n";
        return exit_ok;
    }

    int mail_test ()
    {
        auto to {argument (0, "the address to send the test to")};
        no_more (1);
        auto sent {call ("POST", mail_account_path () + "/test", json::object {{"to", to}})};
        if (!raw (sent))
        {
            std::cout << "The mail server took the test message.\n";
            show_mail (sent.json);
        }
        return exit_ok;
    }

    int mail_send ()
    {
        if (has ("server-account"))
            wrong_use ("A message is sent with the company's account.");
        json::array to;
        auto addresses {need ("to")};
        for (size_t at = 0; at <= addresses.size ();)
        {
            auto comma {addresses.find (',', at)};
            if (comma == std::string::npos)
                comma = addresses.size ();
            auto address {addresses.substr (at, comma - at)};
            while (!address.empty () && address.front () == ' ')
                address.erase (0, 1);
            while (!address.empty () && address.back () == ' ')
                address.pop_back ();
            if (!address.empty ())
                to.emplace_back (address);
            at = comma + 1;
        }
        json::object message {{"to", std::move (to)}, {"subject", need ("subject")}};
        if (has ("text"))
            message["text"] = option ("text");
        json::array attachments;
        for (size_t i = 0; i < arguments (); ++i)
        {
            auto report {argument (i, "")};
            if (report.find ("format=") == std::string::npos)
                report += std::string {report.find ('?') == std::string::npos ? "?" : "&"} +
                    "format=pdf";
            attachments.emplace_back (report);
        }
        if (!attachments.empty ())
            message["attachments"] = std::move (attachments);
        auto sent {call ("POST", base () + "/mail", message,
                         {{"Idempotency-Key", random_key ()}})};
        if (!raw (sent))
        {
            std::cout << "The mail server took the message.\n";
            show_mail (sent.json);
        }
        return exit_ok;
    }

    int mail_list ()
    {
        no_more (0);
        auto path {has ("server-account") ? std::string {"/api/v1/mail"} : base () + "/mail"};
        std::vector<std::vector<std::string>> rows;
        std::string after;
        std::string limit {has ("limit") ? "limit=" + option ("limit") : ""};
        while (true)
        {
            std::string query {limit};
            if (!after.empty ())
                query += (query.empty () ? "" : "&") + std::string {"after="} + after;
            auto page {call ("GET", path + (query.empty () ? "" : "?" + query))};
            raw (page);
            for (const auto& sent : list (page.json, "items"))
            {
                std::string to;
                for (const auto& address : list (sent, "to"))
                    to += (to.empty () ? "" : ", ") + std::string {address.as_string ()};
                rows.push_back ({text (sent, "at"), text (sent, "sender"), to,
                                 text (sent, "subject"),
                                 text (sent, "sent") == "yes" ? "sent" : text (sent, "code")});
            }
            after = text (page.json, "next");
            if (after.empty () || !has ("all"))
                break;
        }
        if (m_json)
            return exit_ok;
        table ({"When", "By", "To", "Subject", "How it went"}, rows);
        if (!after.empty ())
            std::cout << "(There is more; --all shows everything.)\n";
        return exit_ok;
    }

    int vat_suggest ()
    {
        auto found {call ("GET", base () + "/vat/suggestions")};
        const auto& items {list (found.json, "items")};
        if (!has ("accept"))
        {
            no_more (0);
            if (raw (found))
                return exit_ok;
            std::vector<std::vector<std::string>> rows;
            for (const auto& item : items)
                rows.push_back ({text (item, "number"), text (item, "name"),
                                 text (item, "current"), text (item, "suggested")});
            if (rows.empty ())
                std::cout << "The accounts have the boxes that their numbers "
                             "suggest.\n";
            else
                table ({"Account", "Name", "Box", "Suggested"}, rows);
            return exit_ok;
        }
        if (has ("all") == (arguments () > 0))
            wrong_use ("--accept takes the accounts, or --all.");
        json::array chosen;
        if (has ("all"))
            for (const auto& item : items)
                chosen.emplace_back (text (item, "account"));
        for (size_t i = 0; i < arguments (); ++i)
            chosen.emplace_back (account_id (argument (i, "")));
        if (chosen.empty ())
        {
            if (!m_json)
                std::cout << "There is nothing to accept.\n";
            return exit_ok;
        }
        auto done {call ("POST", base () + "/vat/suggestions",
                         json::object {{"accounts", std::move (chosen)},
                                       {"etag", text (found.json, "etag")}})};
        if (!raw (done))
            std::cout << text (done.json, "changed") << " accounts changed.\n";
        return exit_ok;
    }

    int events ()
    {
        no_more (0);
        long remaining {has ("count") ? std::stol (option ("count")) : -1};
        auto reply {m_client.stream (
            base () + "/events",
            [&] (const std::string& block)
            {
                std::string event, data;
                std::istringstream lines {block};
                std::string line;
                while (std::getline (lines, line))
                {
                    if (line.rfind ("event:", 0) == 0)
                        event = line.substr (line.find_first_not_of (' ', 6));
                    else if (line.rfind ("data:", 0) == 0)
                        data = line.substr (line.find_first_not_of (' ', 5));
                }
                if (event.empty ())
                    return true; /* A heartbeat, or where the stream starts. */
                if (m_json)
                    std::cout << json::serialize (json::object {
                                     {"event", event},
                                     {"data", json::parse (data)}})
                              << std::endl;
                else if (event == "change")
                {
                    std::string resources;
                    for (const auto& resource :
                         list (json::parse (data), "resources"))
                        resources += " " + std::string {resource.as_string ()};
                    /* And whose command it was. */
                    auto by {text (json::parse (data), "by")};
                    std::cout << "changed:" << resources
                              << (by.empty () ? "" : " (" + shown (by) + ")")
                              << std::endl;
                }
                else if (event == "presence")
                {
                    /* Who has the company open, and what they are at. */
                    std::string who;
                    for (const auto& one : list (json::parse (data), "present"))
                    {
                        auto name {text (one, "name")};
                        auto resource {text (one, "resource")};
                        who += (who.empty () ? " " : ", ") +
                            shown (name.empty () ? text (one, "user") : name);
                        if (!resource.empty ())
                            who += " (" + shown (resource) +
                                (text (one, "editing") == "yes" ? ", editing" : "") +
                                ")";
                    }
                    std::cout << "present:" << (who.empty () ? " nobody" : who)
                              << std::endl;
                }
                else
                    std::cout << event << std::endl;
                return remaining < 0 || --remaining > 0;
            })};
        if (!reply.ok ())
            refuse (reply);
        return exit_ok;
    }

    const po::variables_map& m_given;
    std::vector<std::string> m_words;
    bool m_json;
    Kept m_kept;
    /* The token is the one that "gcse login" got. */
    bool m_signed_in = false;
    std::map<std::string, std::string> m_statement_numbers; ///< By id.
    Client m_client;
    std::string m_base;
    size_t m_first = 0;
    std::optional<json::value> m_accounts;
};

} // namespace

int
main (int argc, char** argv)
{
    po::options_description options;
    auto value {[] { return po::value<std::string> (); }};
    options.add_options ()
        ("help,h", "")("version", "")("json", "")("yes,y", "")
        ("server", value (), "")("connection-file", value (), "")
        ("ca-file", value (), "")("organisation", value (), "")
        ("company", value (), "")("user", value (), "")("role", value (), "")
        ("name", value (), "")("number", value (), "")("type", value (), "")
        ("currency", value (), "")("parent", value (), "")
        ("description", value (), "")("organisation-number", value (), "")
        ("default-series", value (), "")("deferral", value (), "")
        ("placeholder", value ()->implicit_value ("yes"), "")
        ("hidden", value ()->implicit_value ("yes"), "")
        ("posted", value ()->implicit_value ("yes"), "")
        ("date", value (), "")("text", value (), "")("series", value (), "")
        ("state", value (), "")("customer", value (), "")("invoice", value (), "")
        ("supplier", value (), "")("suppliers", "")("by-due", "")
        ("open", value ()->implicit_value ("yes"), "")
        ("overdue", value ()->implicit_value ("yes"), "")("check", "")
        ("from", value (), "")("to", value (), "")("account", value (), "")
        ("limit", value (), "")("all", "")("stdin", "")("reason", value (), "")
        ("note", value (), "")("output", value (), "")("voucher", value (), "")("inbox", "")
        ("replace", "")("continuous", "")("print", "")("result-account", value (), "")
        ("equity-account", value (), "")("count", value (), "")
        ("vat-box", value (), "")("reporting-code", value (), "")
        ("vat-period", value (), "")("vat-start", value (), "")
        ("vat-above-40-million", value ()->implicit_value ("yes"), "")
        ("vat-settlement-account", value (), "")
        ("vat-rounding-account", value (), "")("return", value (), "")
        ("legal-form", value (), "")
        ("without-transfer", "")("accept", "")
        ("all-names", "")("suggested", "")("hide-own", "")
        ("kind", value (), "")("encoding", value (), "")
        ("difference-account", value (), "")("lock-date", value (), "")
        ("redate", "")("confirmed", "")("remove", "")("preliminary", "")
        ("bank-account", value (), "")("statement", value (), "")("newest", "")
        ("suggest", "")
        ("pdf", "")("language", value (), "")("compare", "")("layout", value (), "")
        ("server-account", "")("host", value (), "")("port", value (), "")
        ("security", value (), "")("username", value (), "")("password-stdin", "")
        ("no-password", "")("from-name", value (), "")("from-address", value (), "")
        ("reply-to", value (), "")("signature", value (), "")("subject", value (), "")
        ("words", po::value<std::vector<std::string>> (), "");
    po::positional_options_description positional;
    positional.add ("words", -1);
    po::variables_map given;
    try
    {
        po::store (po::command_line_parser (argc, argv)
                       .options (options)
                       .positional (positional)
                       .run (),
                   given);
        po::notify (given);
    }
    catch (const po::error& error)
    {
        std::cerr << "gcse: " << error.what () << " (gcse --help shows how.)\n";
        return exit_usage;
    }
    if (given.count ("help"))
    {
        std::cout << usage_text;
        return exit_ok;
    }
    if (given.count ("version"))
    {
        std::cout << "gcse (GnuCash SE) " << GCSE_VERSION << "\n";
        return exit_ok;
    }
    try
    {
        std::vector<std::string> words;
        if (given.count ("words"))
            words = given["words"].as<std::vector<std::string>> ();
        if (words.empty ())
            wrong_use ("No command is given.");
        Program program {given, std::move (words)};
        return program.run ();
    }
    catch (const Failure& failure)
    {
        if (!failure.message.empty ())
            std::cerr << "gcse: " << shown_lines (failure.message) << "\n";
        return failure.code;
    }
    catch (const std::exception& error)
    {
        std::cerr << "gcse: " << error.what () << "\n";
        return exit_refused;
    }
}
