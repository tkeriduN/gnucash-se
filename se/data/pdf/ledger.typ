// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd
//
// The general ledger: for each account its opening balance, its entries in
// the period with the balance after each, and its closing balance. The same
// template sets one account alone.

#import "base.typ": report, texts-of, figures, day, rule, faint, quiet
#import "format.typ": amount, period

#let data = json(sys.inputs.data)
#let t = texts-of(data.language)
#let r = data.report
#let options = data.at("options", default: (:))
#let money(value) = figures(amount(value, data.language))

// One account is the report itself; several are under "accounts".
#let sections = if "accounts" in r { r.accounts } else { (r,) }

#show: report.with(
  data,
  title: t.ledger,
  period: period(r.from, r.to),
  notes: (
    if options.at("posted_only", default: true) { t.posted-only } else { t.with-drafts },
  ) + if "currency" in r { (t.amounts-in + " " + r.currency,) } else { () },
)

#if sections.len() == 0 {
  text(fill: quiet, t.no-entries)
}

#for section in sections {
  heading(level: 2)[#figures(section.account.number)#h(6pt)#section.account.name]
  table(
    // The same widths for every account, so that the columns stand under
    // each other down the page.
    columns: (19mm, 20mm, 1fr, 22mm, 23mm, 23mm, 25mm),
    align: (left, left, left, left, right, right, right),
    stroke: none,
    inset: (x: 5pt, y: 2.6pt),
    table.header(
      ..(t.date, t.voucher, t.text, t.counter-accounts, t.debit, t.credit, t.balance).map(title => text(
        weight: 600,
        title,
      )),
      table.hline(stroke: rule),
    ),
    table.cell(colspan: 6, text(fill: quiet, t.opening)),
    money(section.opening),
    ..section
      .lines
      .map(line => {
        let credit = line.amount.starts-with("-")
        (
          day(line.date),
          if line.posted { line.at("voucher", default: "") } else { text(fill: quiet, t.unposted) },
          line.text,
          text(fill: quiet, figures(line.counter_accounts.join(", "))),
          if credit { [] } else { money(line.amount) },
          if credit { money(line.amount.slice(1)) } else { [] },
          money(line.balance),
        )
      })
      .flatten(),
    table.hline(stroke: faint),
    table.cell(colspan: 4, text(weight: 600, t.period-sums)),
    text(weight: 600, money(section.debit)),
    text(weight: 600, money(section.credit)),
    [],
    table.cell(colspan: 6, text(weight: 600, t.closing)),
    text(weight: 600, money(section.closing)),
  )
}
