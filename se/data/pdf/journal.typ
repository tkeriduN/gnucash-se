// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd
//
// Vouchers with their lines: the journal, when they are in the order they
// were entered, and otherwise the list of vouchers as it was asked for.

#import "base.typ": report, texts-of, figures, day, rule, faint, quiet
#import "format.typ": amount, counted, moment, period

#let data = json(sys.inputs.data)
#let t = texts-of(data.language)
#let options = data.at("options", default: (:))
#let vouchers = data.report.items
#let money(value) = figures(amount(value, data.language))
#let by-entry = options.at("order", default: "date") == "entered"

// What the list was narrowed to, so that nobody takes it for all the
// vouchers of the period.
#let filters = options.at("filters", default: (:))
#let selection = {
  let said = ()
  for (key, word) in (
    ("series", t.filter-series),
    ("account", t.filter-account),
    ("voucher", t.filter-voucher),
    ("amount", t.filter-amount),
  ) {
    if filters.at(key, default: "") != "" {
      said.push(word + " " + filters.at(key))
    }
  }
  if filters.at("text", default: "") != "" {
    said.push(t.filter-text + " “" + filters.text + "”")
  }
  if "documents" in filters {
    said.push(if filters.documents { t.filter-with-documents } else { t.filter-without-documents })
  }
  if said.len() > 0 { (t.selection + ": " + said.join(", "),) } else { () }
}

#show: report.with(
  data,
  title: if by-entry { t.journal } else { t.voucher-list },
  period: period(options.at("from", default: ""), options.at("to", default: "")),
  notes: (
    if options.at("posted_only", default: false) { t.posted-only } else { t.with-drafts },
    counted(vouchers.len(), t.vouchers-one, t.vouchers-count),
  ) + selection,
)

// When it was entered: in the time of the company if the server gave that.
#let entered(voucher) = voucher.at("entered_local", default: moment(voucher.entered_at))

// What a voucher has to do with another: the one it corrects, with the
// reason and who made the correction, the one that corrects it, and the one
// it replaces. The number of the other is there if the server gave it.
#let relations(voucher) = {
  let said = ()
  for (key, word) in (("corrects", t.corrects), ("corrected_by", t.corrected-by), ("replaces", t.replaces)) {
    if voucher.at(key, default: "") != "" {
      let other = voucher.at(key + "_voucher", default: "")
      said.push(if other != "" { word + " " + other } else { word + " " + t.another-voucher })
    }
  }
  if said.len() == 0 {
    return ()
  }
  let reason = voucher.at("reason", default: "")
  let signature = voucher.at("signature", default: "")
  let line = said.join(" · ")
  if reason != "" {
    line += ": " + reason
  }
  if signature != "" {
    line += " (" + signature + ")"
  }
  (table.cell(colspan: 5, text(size: 7.5pt, fill: quiet, line)),)
}

// One that was voided before it came here has no lines: it says so instead.
#let voided(voucher) = {
  if not voucher.at("voided", default: false) {
    return ()
  }
  let program = voucher.at("origin", default: (:)).at("program", default: "")
  let line = if program == "" { t.voided } else { t.voided-in + " " + program }
  (table.cell(colspan: 5, text(size: 7.5pt, fill: quiet, line)),)
}

#if vouchers.len() == 0 {
  text(fill: quiet, t.no-vouchers)
} else {
  table(
    columns: (auto, 1.1fr, 1fr, auto, auto),
    align: (left, left, left, right, right),
    stroke: none,
    inset: (x: 5pt, y: 2.6pt),
    table.header(
      ..(t.account, t.name, t.text, t.debit, t.credit).map(title => text(weight: 600, title)),
      table.hline(stroke: rule),
    ),
    ..vouchers
      .map(voucher => {
        let number = if voucher.posted { voucher.at("voucher", default: "") } else { t.unposted }
        (
          table.hline(stroke: faint),
          table.cell(colspan: 3, inset: (top: 5pt))[
            #text(weight: 600)[#number#h(8pt)#day(voucher.date)#h(8pt)#voucher.text]
          ],
          table.cell(colspan: 2, inset: (top: 5pt), text(size: 7pt, fill: quiet)[
            #t.entered #day(entered(voucher))
          ]),
          ..relations(voucher),
          ..voided(voucher),
          ..voucher
            .lines
            .map(line => {
              let credit = line.amount.starts-with("-")
              let objects = line
                .at("objects", default: ())
                .map(object => object.dimension + ":" + object.code)
                .join(", ")
              let words = (line.at("text", default: ""), objects).filter(word => word != none and word != "")
              (
                figures(line.account_number),
                line.account_name,
                text(fill: quiet, words.join(" · ")),
                if credit { [] } else { money(line.amount) },
                if credit { money(line.amount.slice(1)) } else { [] },
              )
            })
            .flatten(),
        )
      })
      .flatten(),
  )
}
