# Design 21 – Real time (step 13)

Status: the server part is built (branch `feat/change-stream-actors`); the web client is planned here and
built in the branch after it. What has been built is under "As built" in each section, and where that differs
from the plan above it, "As built" is what holds. Builds on [design 08](08-book-host-and-api.md) (the event
stream, section 2.5), [design 11](11-gateway.md) (how the gateway passes the stream on) and
[design 09](09-web-client.md).

## 1. What the step builds

Two people who work in the same company at the same time see each other's work as it is done.

- **What is shown is kept current.** When someone else enters a voucher, changes an account or reads in a
  bank statement, the lists, balances and the overview follow without the page being loaded again.
- **Presence.** One sees who else has the company open, and who has the same voucher, invoice or setting open
  to change it.
- **A collision is shown before it happens.** When someone else changes what one is editing, one is told at
  once, with who and what. When a save is refused, the difference between one's own version and the other one
  is shown, and one chooses.

Not in the step: editing the same voucher together, character by character; chat; notifications outside the
web client.

The book host already has what the first point needs: `GET …/events` sends a `change` event for every
command that changed something, with the resources it changed ([design 08](08-book-host-and-api.md) 2.5).
The web client does not listen to it. What is missing on the server is **who** made a change, **which window**
it came from, and **who is here**.

## 2. Who made a change

| What | How |
|---|---|
| The user | The `change` event carries `by`: the user name that the command was carried out as. It is the same name that the processing history signs the command with |
| The window | A window of a client makes up a name for itself (8 to 64 letters, digits, `-` and `_`) and sends it in `X-GCSE-Client` with its requests. The `change` event of a command that came with one carries it as `client` |

```
event: change
id: 5f0c2a9d41b7e3aa-118
data: {"resources":["vouchers","vouchers/8c1…"],"by":"anna","client":"k3JvQ2pXc1Fh"}
```

A window uses the two to know its own changes: an event with its own user **and** its own window name is one
it made itself, and it has the answer already. The name of a window is no secret and no credential. Everyone
who listens sees the names of the others, and anyone can send any name; that is why a window only takes an
event for its own when the user is its own as well. Somebody else who sends my window's name gets their own
`by` on the event, and my window reads again as for any other change.

A header that is not a name for a window is refused with 400 `request.invalid` before anything is done. The
gateway passes the header on; it is the one `X-GCSE-` header besides `X-GCSE-CSRF` that a caller may send.

What a command changes after its answer is made (the PDF of an invoice that is kept, for one) is told with
the same user and window.

## 3. Who is here

Presence is **in the memory of the book host and nowhere else**. It is not entered in the books, not in the
processing history and not in a log, and it is gone when the book host stops.

- A window is **here while it listens**. It opens the stream with its name, `GET …/events?client=NAME`
  (a browser's `EventSource` cannot send a header, so the name is in the address), and is among those who are
  here until the stream is closed. A stream without a name listens without being here: that is what
  `gcse events` and other programs do.
- A window **says where it is** with `PUT …/presence/{client}` and `{"resource": "vouchers/ID",
  "editing": true}`. The resource is named as in the `change` events. The server does not look at what it
  names: it is a word that the windows hold against what they show themselves. Empty means nowhere in
  particular.
- **Everyone who listens is told**, in a `presence` event with everyone who is here, every time someone comes,
  goes or moves. A new listener is told at once when anyone is here.

```
event: presence
data: {"present":[{"client":"k3JvQ2pXc1Fh","user":"anna","name":"Anna Berg","resource":"vouchers/8c1…","editing":true},
                  {"client":"Zm9vYmFyYmF6","user":"bob","name":"Bob Ek"}]}
```

Choices, and why:

| Choice | Why |
|---|---|
| Everyone in every event, not who came and who went | There are at most a few hundred windows, and an event that says everything cannot be misread by one who missed the event before it. A window that connects again knows who is here from the first event it gets |
| No `id` on the event | The position of a listener in the journal of changes is not moved by it. Presence is not kept for one who was away: the next event says how it is now |
| A window is known by user **and** name | One user cannot say where another user's window is, whatever name they send: `PUT` for a window that the caller has no stream for is 404 `presence.not-found` |
| A window with two streams is one window | One that lost its stream and opened another may have both for a moment. It is gone when the last of them is closed |
| The request is answered on the network thread | It needs no engine, and is not kept waiting by a long command (an import of a year's vouchers) |
| What the user is called comes from the gateway | The book host knows a user name and a role. The gateway adds `X-GCSE-User-Name` (percent-encoded, since a header is not for every character); a book host on its own has no names and shows the user name |
| Permission `events.read` | Everyone with a role in the company may listen already, and sees the signatures of the others in the history. Nobody outside the company is told anything: the stream is the company's |

What leaves a trace: nothing. What a listener can learn that they could not before: that a colleague has the
company open right now, and which voucher or invoice they are looking at. Both are for people who share the
books of one company; the roles that may not read a kind of resource still see its identity in `resource`
(as they do in `change` events today), never its contents.

**Limits.** A book host took 64 streams and the gateway 60 for one company, which twenty users with three
windows each would fill. The book host now takes 256 (of 512 connections), the gateway 240 for one company;
a browser session still has at most 16.

### As built (`feat/change-stream-actors`)

- `ChangeJournal::Entry` has `by` and `client`; `App::run()` fills them in from the caller, and
  `Response::changed_by`/`changed_client` carry them to what is done after the answer.
- `Presence` (`se/server/gcse-http.hpp`, `app.cpp`): `arrive`, `leave`, `place`, `all`, `on_change`; a mutex,
  any thread. `Server::Impl` (`server.cpp`) keeps the window of each listener, tells the presence when a
  stream opens and closes, and sends the event to all who listen when it changes.
- `setPresence` is answered in `App::prepare()`. Operations: **184**.
- The gateway (`front.cpp`) lets `X-GCSE-Client` through in both directions of the check, and names the user
  to the book host with `X-GCSE-User-Name`.
- `gcse events` prints whose change it was, and a line for who is here.
- Tests: `test-gcse-http` (the journal, the name of a window, the presence, what the user is called),
  `test-gcse-server` (the events on the wire, windows that come, move and go), `test-gcse-gateway-proxy` (two
  users through the gateway, names with other letters, another company), the contract test.

## 4. The web client

One module, `src/lib/live/`, holds the stream. Nothing else in the client opens one.

- **One stream for each window and company**, opened when a company is, closed when it is left. The window
  makes up its name once (`crypto.getRandomValues`, kept in `sessionStorage` so that loading the page again is
  the same window) and sends it with every request through the one middleware of `src/lib/api/client.ts`.
- **Pages say what they show.** A page or a component subscribes to resources by name (`vouchers`,
  `vouchers/ID`, `accounts`, `lock`, …) with a function that reads them again. The module calls it when a
  `change` names one of them, **collected**: everything that comes within a short moment (150 ms) is one
  reading, and a reading that is under way is not started twice.
- **Own changes are not read again by the stream.** The component that made the change has the answer. Other
  components of the same window that show the same resource are told, since they do not.
- **`reset`**, and a stream that comes back and cannot continue from where it was, reads everything that is
  subscribed to again.
- **The connection is shown**: a small mark in the frame of the company, with a text for screen readers, in
  three states: live, connecting again, and not live (the server refused, as when too many listen). The page
  works without the stream, as it does today.
- **Reconnection** is the browser's own (`EventSource` sends `Last-Event-ID`); when the server ended the
  stream for good (the session is over, the role was taken away) the module stops and the usual handling of
  401 and 404 takes over at the next request.

**Presence in the client**

- The frame of the company shows who else is here: initials in a row, names in a list for the keyboard and
  for screen readers. One's own other windows are not shown as somebody else.
- A page that shows one resource says so (`vouchers/ID`), and that it is being edited when a form for it is
  open. The page shows who else has it open, and says so plainly when somebody else is editing it.
- A hidden window (another tab in front for more than a minute) says that it is nowhere.

**Collisions**

| When | What is shown |
|---|---|
| Somebody else changes what the form was opened with | A notice in the form at once: who, and that saving will be refused; with the choice to read in their version (one's own changes are shown beside it first) or to go on and decide at the save |
| A save is refused with 412 | The other version is fetched and the differences are listed field by field: theirs, mine. Two choices: take theirs, or put mine on top of theirs (the save is sent again with the new version). Nothing is sent again without the choice |
| What was open has been removed | The form says so and offers to keep what was written as a new one, where that makes sense (a voucher that was not posted), or to leave |

The voucher form (`voucher-editor.svelte`) gets this handling; today it shows a general error. The forms that
already handle 412 (accounts, templates, settings, invoices, customers, suppliers) get the same component, so
that a collision looks the same everywhere.

### As built (`feat/web-live`)

**The module** is `src/lib/live/`: `events.ts` (what an event says, whose a change is, who is here, and
`Readings`, which collects changes into readings; no browser in it, so that it is tested as it is),
`live.svelte.ts` (the one stream, `follow()`, `followPaged()` and `here()` for pages) and `places.ts` (what a
resource that a window is at is called). The frame of the company opens the stream when the company is ready
and closes it when the company is left.

- **The name of the window is made anew every time the page is loaded**, not kept in `sessionStorage`: a tab
  that is duplicated copies the storage, and two windows with one name would take each other's changes for
  their own. Loading the page again is then a new window, which costs nothing: presence follows the stream.
- **A change is the window's own only when both the window and the user are its own.** The name of a window is
  a header that anybody can send.
- **What reads again.** Every page that shows what is in the books subscribes: the lists, the reports, the
  overview, posting, the fiscal years, VAT, the tax form, the bank and the registers. The company itself (lock
  date, settings) is read again by the frame, quietly: a failure there changes nothing that is shown. Wizards
  that work on a plan with a version of its own (the SIE import, the change of chart edition, the reading of a
  bank statement) do not subscribe; the server refuses a plan that is no longer what would be done.
- **A list of which more than the first page is shown is not read again by itself**, since that would take the
  reader back to the top. It says that it has changed (`list-changed.svelte`, which stays in sight while the
  list is scrolled) and is read again when the reader asks.
- **The state of the connection** has four values that are shown: connecting, live, connecting again, and not
  live. When the server refuses the stream the module asks again by itself, after 5 seconds and then twice as
  long each time up to two minutes; `EventSource` does not do that for a refusal.
- **A stream that the module opened anew** (after a refusal) cannot say where the last one was, so everything
  that is subscribed to is read again, as after `reset`.

**Presence** is `live-status.svelte` in the frame (a mark for the connection, the initials of up to three
others, and a menu with everybody's name, what they are at and a link there) and `presence-note.svelte` on the
pages that show one thing: a voucher, a customer invoice, a supplier invoice, the company's settings and the
invoice settings. One's own other window is said as that, not as somebody else.

**Collisions**, as built, differ from the table above in when the differences are shown:

| When | What happens |
|---|---|
| Somebody else saves the voucher, and nothing has been changed here | Their version is shown, with a notice of who changed it |
| Somebody else saves it, and something has been changed here | At once, not first at the save: `voucher-collision.svelte` lists the parts that differ (date, series, text, VAT period, and the lines as one part, since half of one's lines with half of another's would not balance), what is saved now and what is here. Two choices, neither of which saves: use what is saved, or put one's own changes on top (their version, with the parts that were changed here as they are here) |
| A save is refused with 412 | The same comparison (`onconflict` of `voucher-editor.svelte`). When only the documents of the voucher had changed, the save is sent again by itself, once |
| The voucher is removed | The form stays with what was written, and offers to save it as a new voucher or to leave |
| The voucher is posted | It is shown as it stands, with a notice of who posted it; what was written is lost, since a posted voucher is corrected, not changed |

What was changed "here" is what differs from what the form was opened with, which the page keeps
(`src/lib/vouchers/collision.ts`: `collision()`, `onTop()`).

**The other forms** did not get the voucher's comparison, which the plan above said they would:

- **The company's settings** keep what was changed here on top of what somebody else saved, field by field,
  and say so. Without that, a form that is read again when the company is would either lose what was typed or
  send the other's fields back as they were.
- **A draft of an invoice, a supplier invoice that is being entered or corrected, and the invoice settings**
  say that somebody else has saved (`changed-elsewhere.svelte`) and offer to read it again; what is written
  stays until then, and a save meets the 412 that these forms handled already. The invoice settings are read
  again by themselves when nothing has been changed in the form. A comparison part by part for them is not
  built: their parts are many and depend on each other (lines, VAT, house work), and the voucher is where two
  people most often meet.
- Accounts, templates, customers, suppliers and articles are changed in dialogs that are open for a short
  while; they keep their handling of 412, and the list behind them is read again.

## 5. What is measured

Twenty users, each with an open stream, entering vouchers at the pace of the load test of
[design 05](05-server-architecture.md) section 7: the queue wait stays under 100 ms at the 95th
percentile, with the events sent to everyone.

**Measured 2027-01-01** (`util/se/k1-measure --scenarios "S1 S5"`, optimised build, through the gateway, on
the server that the program is built on; two minutes for each row). S1 is the twenty users of design 05
with a pause of two seconds on average. S5 is the same users, each with the stream of a window open, and
every window reads the list of vouchers again when somebody else has changed a voucher: the worst that
the web client does, since it is as if all twenty had the list in front of them all the time.

| Books | Storage | Queue wait p95, S1 | Queue wait p95, S5 | Whole answer p95, S5 | Requests a second, S1 → S5 |
|---|---|---|---|---|---|
| 10,000 vouchers | PostgreSQL | 0.8 ms | 31 ms | 44 ms | 9.8 → 46 |
| 10,000 vouchers | SQLite | 5.3 ms | 34 ms | 47 ms | 9.8 → 46 |
| 50,000 vouchers | PostgreSQL | 1.4 ms | 36 ms | 49 ms | 9.8 → 46 |
| 50,000 vouchers | SQLite | 9.1 ms | 63 ms | 74 ms | 9.8 → 46 |

- **The limit holds** in every row, with the largest books in SQLite the nearest to it. What the streams
  cost is the reading again: about 4,650 readings of the list in two minutes, 37 a second, each of them 3 to
  5 ms in the engine. The events themselves cost nothing that can be seen.
- Every window was told of every change by the others (245 to 247 each), and none fell behind.
- The memory of the book host is what it was without the streams (116 and 465 MB with PostgreSQL, 125 and
  536 MB with SQLite).
- A page that shows something dearer than the list of vouchers (a trial balance is 25 to 30 ms in the
  engine at 50,000 vouchers) reads it again once for what came within 150 ms, not once
  for each event. Twenty windows on the trial balance while twenty users enter vouchers was not measured.

## 6. Checked

- The journal says whose change it was, and from which window; a name that is none is refused.
- Presence: a window comes, moves, has two streams, and goes; another user cannot move it; nothing of it is in
  the books or the history.
- Through the gateway: two users, what they are called, a company that the caller has no role in.
- In two browsers (Playwright): what one does is seen by the other, presence comes and goes, a collision is
  shown before the save and at it, and a stream that was cut comes back without losing a change.
