// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd
//
// The balance report and the result report: the rows of the company's
// layout with one amount for each column.

#import "base.typ": report, texts-of, figures, rule, faint, quiet
#import "format.typ": amount, is-zero, period

#let data = json(sys.inputs.data)
#let t = texts-of(data.language)
#let r = data.report
#let with-accounts = data.at("options", default: (:)).at("accounts", default: true)

#show: report.with(
  data,
  title: if r.report == "balance" { t.balance-report } else { t.result-report },
  period: period(r.from, r.to),
  notes: (
    if r.posted_only { t.posted-only } else { t.with-drafts },
    t.amounts-in + " " + r.currency,
  ),
)

#let columns = r.columns
#let rows = r.rows.filter(row => with-accounts or row.kind != "account")

#let difference = r.at("difference", default: ())
#if difference.any(value => not is-zero(value)) {
  block(
    width: 100%,
    inset: 8pt,
    stroke: rule,
    below: 12pt,
    [#t.unbalanced #difference.filter(value => not is-zero(value)).map(value => amount(value, data.language)).join(", ").],
  )
}

#table(
  columns: (1fr,) + (auto,) * columns.len(),
  align: (left + bottom,) + (right + bottom,) * columns.len(),
  stroke: none,
  inset: (x: 5pt, y: 3.2pt),
  table.header(
    text(weight: 600, t.item),
    ..columns.map(column => {
      text(weight: 600, t.columns.at(column.id, default: column.id))
      linebreak()
      text(size: 7pt, fill: quiet, period(column.at("from", default: ""), column.to))
    }),
    table.hline(stroke: rule),
  ),
  ..rows
    .map(row => {
      let strong = row.kind == "heading" or row.kind == "total"
      let weight = if strong { 600 } else { 400 }
      let label = if row.kind == "account" {
        [#row.at("number", default: "")#h(6pt)#row.label]
      } else {
        [#row.label]
      }
      let cells = (
        table.cell(inset: (left: 5pt + row.level * 9pt), text(weight: weight, label)),
        ..row.amounts.map(value => figures(text(weight: weight, amount(value, data.language)))),
      )
      if row.kind == "total" {
        (table.hline(stroke: faint), ..cells)
      } else {
        cells
      }
    })
    .flatten(),
)
