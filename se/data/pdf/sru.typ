// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd
//
// The rows of a fiscal year in the tax form: every field that is not empty
// with what is in the books and what is filed, the accounts behind each
// field, what there is to look over, and the files that were made.

#import "base.typ": report, texts-of, figures, day, rule, faint, quiet
#import "format.typ": amount, moment, period

#let data = json(sys.inputs.data)
#let t = texts-of(data.language)
#let s = t.sru
#let r = data.report
#let options = data.at("options", default: (:))
#let with-accounts = options.at("accounts", default: true)
#let money(value) = figures(amount(value, data.language))
#let form = r.at("form", default: "")
#let fields-of = r.at("fields_of", default: "")

#show: report.with(
  data,
  title: s.title + if form != "" { " " + form },
  period: period(r.start, r.end),
  notes: (
    s.taxation-period + " " + r.period,
    if fields-of != "" and fields-of != r.period { s.fields-of + " " + fields-of },
    t.amounts-in + " " + r.currency,
  ).filter(note => note != none),
)

#let filings = r.at("filings", default: ())
#block(below: 10pt, {
  if filings.len() == 0 {
    text(fill: quiet, s.not-made)
  } else {
    for made in filings {
      [#s.made #day(made.at("made_local", default: moment(made.made_at)))#if made.at("made_by", default: "") != "" [ #t.by #made.made_by] (#s.number #made.number)]
      linebreak()
    }
  }
})

// The fields in the order of the form, each part under its heading. A field
// that nothing is in is left out, as it is in the file.
#let rows = ()
#let part = none
#for row in r.rows {
  if row.amount == 0 and row.accounts.len() == 0 {
    continue
  }
  if row.part != part {
    part = row.part
    rows.push(table.cell(colspan: 5, inset: (top: 8pt), text(weight: 600, s.parts.at(part, default: part))))
  }
  let sign = row.at("sign", default: "")
  rows += (
    figures(row.code),
    figures(row.row),
    [#if sign != "" [(#if sign == "-" [\u{2212}] else [#sign]) ]#row.title],
    money(row.exact),
    text(weight: 600, money(str(row.amount))),
  )
  if with-accounts {
    for account in row.accounts {
      rows += (
        [],
        [],
        table.cell(inset: (left: 14pt), text(size: 7.5pt, fill: quiet)[#figures(account.number)#h(5pt)#account.name]),
        text(size: 7.5pt, fill: quiet, money(account.amount)),
        [],
      )
    }
    if row.at("result_added", default: "") != "" {
      rows += (
        [],
        [],
        table.cell(inset: (left: 14pt), text(size: 7.5pt, fill: quiet, s.result-added)),
        text(size: 7.5pt, fill: quiet, money(row.result_added)),
        [],
      )
    }
  }
}

#if rows.len() > 0 {
  table(
    columns: (auto, auto, 1fr, auto, auto),
    align: (left, left, left, right, right),
    stroke: none,
    inset: (x: 5pt, y: 2.8pt),
    table.header(
      text(weight: 600, s.field),
      text(weight: 600, s.row),
      [],
      text(weight: 600, t.in-books),
      {
        text(weight: 600, s.filed)
        linebreak()
        text(size: 7pt, fill: quiet, t.whole-kronor)
      },
      table.hline(stroke: rule),
    ),
    ..rows,
  )
}

#let findings = r.at("findings", default: ())
#if findings.len() > 0 {
  heading(level: 2, t.remarks)
  for finding in findings {
    let named = finding.accounts + finding.fields
    block(below: 6pt)[
      #if finding.stops [#text(weight: 600)[#s.stops:] ]#finding.text
      #if named.len() > 0 {
        linebreak()
        text(size: 7.5pt, fill: quiet, named.join(", "))
      }
    ]
  }
}
