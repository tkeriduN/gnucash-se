// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd
//
// The VAT report of a period: the boxes of the return with what is in the
// books and what is declared, the accounts behind each box, what there is to
// look over, and when the period was reported.

#import "base.typ": report, texts-of, figures, day, rule, faint, quiet
#import "format.typ": amount, moment, period

#let data = json(sys.inputs.data)
#let t = texts-of(data.language)
#let r = data.report
#let options = data.at("options", default: (:))
#let with-accounts = options.at("accounts", default: true)
#let money(value) = figures(amount(value, data.language))

#show: report.with(
  data,
  title: t.vat-report + " " + r.period.key,
  period: period(r.period.start, r.period.end),
  notes: (
    if r.posted_only { t.posted-only } else { t.with-drafts },
    t.amounts-in + " " + r.currency,
  ),
)

#let returns = r.period.at("returns", default: ())
#block(below: 10pt, {
  if returns.len() == 0 {
    text(fill: quiet, t.not-reported)
    if r.period.at("due", default: "") != "" [ #text(fill: quiet)[#t.due #day(r.period.due).]]
  } else {
    for made in returns {
      [#t.reported #day(made.at("made_local", default: moment(made.made_at)))#if made.at("made_by", default: "") != "" [ #t.by #made.made_by]#if made.at("voucher", default: "") != "" [ · #made.voucher] (#t.return #made.number)]
      linebreak()
    }
  }
})

// The boxes in the order of the form, each section under its heading.
#let rows = ()
#let section = none
#for box in r.boxes {
  if box.section != section {
    section = box.section
    rows.push(table.cell(colspan: 4, inset: (top: 8pt), text(weight: 600, t.sections.at(section, default: section))))
  }
  rows += (
    figures(box.number),
    box.title,
    money(box.amount),
    text(weight: 600, money(box.declared)),
  )
  if with-accounts {
    for account in box.accounts {
      rows += (
        [],
        table.cell(inset: (left: 14pt), text(size: 7.5pt, fill: quiet)[#figures(account.number)#h(5pt)#account.name]),
        text(size: 7.5pt, fill: quiet, money(account.amount)),
        [],
      )
    }
  }
}

#table(
  columns: (auto, 1fr, auto, auto),
  align: (left, left, right, right),
  stroke: none,
  inset: (x: 5pt, y: 2.8pt),
  table.header(
    text(weight: 600, t.box),
    [],
    text(weight: 600, t.in-books),
    {
      text(weight: 600, t.declared)
      linebreak()
      text(size: 7pt, fill: quiet, t.whole-kronor)
    },
    table.hline(stroke: rule),
  ),
  ..rows,
)

#let remarks = r.at("remarks", default: ())
#if remarks.len() > 0 {
  heading(level: 2, t.remarks)
  for remark in remarks {
    block(below: 6pt)[
      #if remark.stops [#text(weight: 600)[#t.stops:] ]#remark.text#if remark.at("count", default: 0) > 0 [ #t.count: #remark.count.]
      #if remark.accounts.len() > 0 {
        linebreak()
        text(size: 7.5pt, fill: quiet, remark.accounts.map(account => account.number + " " + account.name).join(", "))
      }
    ]
  }
}
