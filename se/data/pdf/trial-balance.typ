// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd
//
// The trial balance: every account with its opening balance, its debits and
// credits in the period and its closing balance.

#import "base.typ": report, texts-of, figures, rule, faint, quiet
#import "format.typ": amount, counted, period

#let data = json(sys.inputs.data)
#let t = texts-of(data.language)
#let r = data.report
#let options = data.at("options", default: (:))
#let money(value) = figures(amount(value, data.language))

#show: report.with(
  data,
  title: t.trial-balance,
  period: period(r.from, r.to),
  notes: (
    if options.at("posted_only", default: true) { t.posted-only } else { t.with-drafts },
    t.amounts-in + " " + r.currency,
  ),
)

#table(
  columns: (auto, 1fr, auto, auto, auto, auto),
  align: (left, left, right, right, right, right),
  stroke: none,
  inset: (x: 5pt, y: 3pt),
  table.header(
    ..(t.account, t.name, t.opening, t.debit, t.credit, t.closing).map(title => text(weight: 600, title)),
    table.hline(stroke: rule),
  ),
  ..r.rows
    .map(row => (
      figures(row.number),
      row.name,
      money(row.opening),
      money(row.debit),
      money(row.credit),
      money(row.closing),
    ))
    .flatten(),
  table.hline(stroke: faint),
  table.cell(colspan: 2, text(weight: 600)[#t.sum · #counted(r.rows.len(), t.accounts-one, t.accounts-count)]),
  [],
  text(weight: 600, money(r.debit)),
  text(weight: 600, money(r.credit)),
  [],
)
