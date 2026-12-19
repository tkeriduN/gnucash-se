// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd
//
// What every report has: the page, its header and footer, the typeface and
// the heading of the report. Design: docs/design/15-pdf-and-mail.md,
// section 4.
//
// A template reads its data with `json(sys.inputs.data)`: the name of a file
// beside the templates. The data is
//
//   language   "sv" or "en"
//   made       when the PDF was asked for, as text
//   program    the name and version of the server
//   company    name, organisation_number
//   report     what the API answers for the report
//   options    what was asked of the PDF beyond the report itself
//
// Nothing of the data is ever evaluated: it is shown as text.

#let texts-of(language) = {
  let all = json("texts.json")
  all.at(if language in all { language } else { "en" })
}

// Figures that stand under each other: every digit the same width.
#let figures(body) = text(number-width: "tabular", body)

// A date or a time, with digits of the same width. The hyphens between
// them are set as in running text: as figures they would stand apart.
#let day(value) = {
  value.split("-").map(part => text(number-width: "tabular", part)).join("-")
}

#let ink = luma(10%)
#let quiet = luma(35%)
#let rule = 0.6pt + luma(45%)
#let faint = 0.3pt + luma(75%)

// The frame of a report: `title` is its name, `period` what it covers and
// `notes` short lines under the heading.
#let report(data, title: "", period: "", notes: (), body) = {
  let t = texts-of(data.language)
  let company = data.company
  let number = company.at("organisation_number", default: "")
  set document(title: title + ", " + company.name, author: company.name)
  set text(
    // Inter, and for what it lacks the typefaces that Typst carries. Last
    // Resort has a sign for every character there is, so that a text in a
    // script that none of them knows is shown as that, and the report is
    // made all the same.
    font: ("Inter", "DejaVu Sans Mono", "Libertinus Serif", "Last Resort High-Efficiency"),
    size: 8.5pt,
    fill: ink,
    lang: data.language,
    hyphenate: false,
  )
  set par(leading: 0.55em)
  set page(
    paper: "a4",
    margin: (top: 24mm, bottom: 20mm, left: 18mm, right: 18mm),
    header: {
      set text(size: 7.5pt, fill: quiet)
      grid(
        columns: (1fr, auto),
        column-gutter: 8mm,
        align: (left, right),
        [#company.name#if number != "" [ · #number]],
        [#title#if period != "" [ · #period]],
      )
      v(-5pt)
      line(length: 100%, stroke: faint)
    },
    footer: context {
      set text(size: 7.5pt, fill: quiet)
      grid(
        columns: (1fr, auto),
        column-gutter: 8mm,
        align: (left, right),
        [#t.made #data.made · #data.program],
        [#t.page #counter(page).display("1") #t.of #counter(page).final().first()],
      )
    },
  )
  show heading.where(level: 1): it => block(below: 7pt, text(size: 15pt, weight: 650, it.body))
  show heading.where(level: 2): it => block(above: 12pt, below: 5pt, text(size: 10pt, weight: 650, it.body))
  heading(level: 1, title)
  block(below: 12pt, {
    set text(fill: quiet)
    ((if period != "" { (t.period + " " + period,) } else { () }) + notes).join(" · ")
  })
  body
}
