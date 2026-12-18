// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd
//
// Vouchers with their lines: the journal, when they are in the order they
// were entered, and otherwise the list of vouchers as it was asked for.

#import "base.typ": report, texts-of, figures, day, rule, faint, quiet
#import "format.typ": amount, moment, period

#let data = json(sys.inputs.data)
#let t = texts-of(data.language)
#let options = data.at("options", default: (:))
#let vouchers = data.report.items
#let money(value) = figures(amount(value, data.language))
#let by-entry = options.at("order", default: "date") == "entered"

#show: report.with(
  data,
  title: if by-entry { t.journal } else { t.voucher-list },
  period: period(options.at("from", default: ""), options.at("to", default: "")),
  notes: (
    if options.at("posted_only", default: false) { t.posted-only } else { t.with-drafts },
    str(vouchers.len()) + " " + t.vouchers-count,
  ),
)

// When it was entered: in the time of the company if the server gave that.
#let entered(voucher) = voucher.at("entered_local", default: moment(voucher.entered_at))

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
        let signature = voucher.at("signature", default: "")
        (
          table.hline(stroke: faint),
          table.cell(colspan: 3, inset: (top: 5pt))[
            #text(weight: 600)[#number#h(8pt)#day(voucher.date)#h(8pt)#voucher.text]
          ],
          table.cell(colspan: 2, inset: (top: 5pt), text(size: 7pt, fill: quiet)[
            #t.entered #day(entered(voucher))#if signature != "" [ #t.by #signature]
          ]),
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
