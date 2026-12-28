// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd
//
// The bank's balance of an account and that of the books on a day, and what
// explains the difference: the lines of the statements that are not in the
// books, and the vouchers that are not on the statements.

#import "base.typ": report, texts-of, figures, day, rule, faint, quiet
#import "format.typ": amount, counted, is-zero

#let data = json(sys.inputs.data)
#let t = texts-of(data.language)
#let r = data.report
#let b = t.bank-reconciliation
#let money(value) = figures(amount(value, data.language))
#let said(name) = r.at(name, default: "")
// What is taken away from the difference is shown the other way.
#let other-way(value) = if is-zero(value) { value } else if value.starts-with("-") { value.slice(1) } else { "-" + value }
#let strong(body) = text(weight: 600, body)

#show: report.with(
  data,
  title: b.title,
  period: r.date,
  notes: (
    r.name,
    (said("account_number") + " " + said("account_name")).trim(),
    t.amounts-in + " " + r.currency,
  ).filter(note => note != ""),
)

#let sums = (
  ([#b.in-books #day(r.date)], money(r.book_balance)),
)
#if said("bank_balance") != "" {
  sums = (
    ([#b.at-bank #day(said("bank_date"))], money(r.bank_balance)),
    ..sums,
    (strong(b.difference), strong(money(r.difference))),
  )
}
#table(
  columns: (1fr, auto),
  align: (left, right),
  stroke: none,
  inset: (x: 5pt, y: 3pt),
  ..sums.flatten(),
)

#if said("bank_balance") == "" [
  #text(fill: quiet, b.no-bank)
] else {
  heading(level: 2, b.explained)
  let rows = (
    ([#b.before-first #day(said("first_date"))], money(said("opening_difference"))),
    (
      [#b.books-only (#counted(r.book_only_count, t.vouchers-one, t.vouchers-count))],
      money(r.book_only_sum),
    ),
    (
      [#b.bank-only (#counted(r.bank_only_count, b.lines-one, b.lines-count))],
      money(other-way(r.bank_only_sum)),
    ),
  )
  if said("unread") != "" {
    rows.push((b.unread, money(other-way(r.unread))))
  }
  table(
    columns: (1fr, auto),
    align: (left, right),
    stroke: none,
    inset: (x: 5pt, y: 3pt),
    ..rows.flatten(),
    table.hline(stroke: faint),
    strong(b.unexplained), strong(money(said("unexplained"))),
  )
}

#if r.bank_only.len() > 0 {
  heading(level: 2, b.bank-only)
  table(
    columns: (auto, 1fr, auto, auto),
    align: (left, left, left, right),
    stroke: none,
    inset: (x: 5pt, y: 2.8pt),
    table.header(
      ..(t.date, t.text, b.state, b.amount).map(title => strong(title)),
      table.hline(stroke: rule),
    ),
    ..r.bank_only.map(item => (
      day(item.date),
      item.at("text", default: ""),
      b.states.at(item.at("state", default: "todo"), default: ""),
      money(item.amount),
    )).flatten(),
    table.hline(stroke: faint),
    table.cell(colspan: 3, strong[#t.sum · #counted(r.bank_only_count, b.lines-one, b.lines-count)]),
    strong(money(r.bank_only_sum)),
  )
}

#if r.book_only.len() > 0 {
  heading(level: 2, b.books-only)
  table(
    columns: (auto, auto, 1fr, auto, auto),
    align: (left, left, left, left, right),
    stroke: none,
    inset: (x: 5pt, y: 2.8pt),
    table.header(
      ..(t.date, t.voucher, t.text, b.state, b.amount).map(title => strong(title)),
      table.hline(stroke: rule),
    ),
    ..r.book_only.map(item => (
      day(item.date),
      figures(item.at("voucher_label", default: "")),
      item.at("text", default: ""),
      if item.later { b.states.at-bank-later } else { [] },
      money(item.amount),
    )).flatten(),
    table.hline(stroke: faint),
    table.cell(colspan: 4, strong[#t.sum · #counted(r.book_only_count, t.vouchers-one, t.vouchers-count)]),
    strong(money(r.book_only_sum)),
  )
}
