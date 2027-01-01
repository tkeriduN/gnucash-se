// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2027 Isak Adamssvärd
//
// The system documentation of a company: sections of blocks, each a text, a
// heading, a table of texts or a note in the company's own words. The
// template knows the blocks and nothing of what they say, so that a version
// that was kept years ago is set as it was. Design:
// docs/design/25-system-documentation.md.

#import "base.typ": report, texts-of, rule, faint, quiet

#let data = json(sys.inputs.data)
#let t = texts-of(data.language)
#let s = t.system-documentation
#let r = data.report
#let kept = r.at("kept", default: none)
// A version that was kept is of the company as it was called then.
#let frame = data + (company: r.at("company", default: data.company))

#show: report.with(
  frame,
  title: r.title,
  notes: r.at("about", default: ()).map(one => one.label + " " + one.value) + (
    if kept != none {
      (
        s.version + " " + str(kept.number) + ", " + s.kept + " " + kept.at("kept_local", default: "") + if kept.at("kept_by", default: "") != "" { " " + t.by + " " + kept.kept_by },
      )
    } else {
      (s.as-now,)
    }
  ),
)

// How wide a column is: as its longest text, within bounds, so that a
// table of any shape fits the page and its long texts wrap.
#let widths(part) = {
  let count = part.columns.len()
  range(count).map(index => {
    let longest = part.columns.at(index).len()
    for row in part.rows {
      if index < row.len() {
        longest = calc.max(longest, row.at(index).len())
      }
    }
    calc.min(calc.max(longest, 4), 48) * 1fr
  })
}

#let own = r.at("own", default: "")

#for section in r.sections {
  heading(level: 2, section.title)
  if section.at("basis", default: "") != "" {
    block(below: 6pt, text(size: 7.5pt, fill: quiet, section.basis))
  }
  for part in section.blocks {
    let kind = part.at("type", default: "")
    if kind == "text" {
      block(below: 6pt, part.text)
    } else if kind == "heading" {
      block(above: 10pt, below: 4pt, text(weight: 650, part.text))
    } else if kind == "table" {
      let count = part.columns.len()
      let small = count > 3
      set text(size: if small { 7.5pt } else { 8.5pt })
      if part.at("title", default: "") != "" {
        block(above: 9pt, below: 3pt, text(size: 8.5pt, weight: 650, part.title))
      }
      table(
        columns: widths(part),
        align: left,
        stroke: none,
        inset: (x: 4pt, y: 2.6pt),
        table.header(
          ..part.columns.map(column => text(weight: 600, column)),
          table.hline(stroke: rule),
        ),
        ..part.rows.map(row => range(count).map(index => if index < row.len() { row.at(index) } else { "" })).flatten(),
        table.hline(stroke: faint),
      )
    } else if kind == "note" {
      block(
        above: 9pt,
        below: 7pt,
        width: 100%,
        stroke: (left: 1.5pt + luma(60%)),
        inset: (left: 8pt, y: 2pt),
        {
          text(weight: 650, part.title)
          if own != "" {
            linebreak()
            text(size: 7.5pt, fill: quiet, own)
          }
          parbreak()
          if part.at("text", default: "") == "" {
            text(fill: quiet, part.at("empty", default: ""))
          } else {
            for line in part.text.split("\n") {
              line
              linebreak()
            }
          }
        },
      )
    }
  }
}
