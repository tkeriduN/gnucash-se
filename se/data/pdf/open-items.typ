// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd
//
// The open invoices of a day: by customer or supplier, by how long they are overdue, and
// held against the accounts that they are posted on.

#import "base.typ": report, texts-of, figures, day, rule, faint, quiet
#import "format.typ": amount, counted, is-zero

#let data = json(sys.inputs.data)
#let t = texts-of(data.language)
#let r = data.report
#let o = t.open-items
#let kind = data.options.kind // "receivables", "payables"
#let money(value) = figures(amount(value, data.language))
#let ages = o.ages

#show: report.with(
  data,
  title: o.titles.at(kind),
  period: r.date,
  notes: (t.amounts-in + " " + r.currency,),
)

#let count = r.parties.map(party => party.items.len()).sum(default: 0)

#if count == 0 [
  #o.none
] else {
  heading(level: 2, o.by-age)
  table(
    columns: (1fr,) + (auto,) * (ages.len() + 1),
    align: (left,) + (right,) * (ages.len() + 1),
    stroke: none,
    inset: (x: 5pt, y: 3pt),
    table.header(
      text(weight: 600, o.parties.at(kind)),
      ..ages.map(title => text(weight: 600, title)),
      text(weight: 600, t.sum),
      table.hline(stroke: rule),
    ),
    ..r.parties
      .map(party => (
        [#figures(party.number)#h(5pt)#party.name],
        ..party.ages.map(value => if is-zero(value) { [] } else { money(value) }),
        money(party.value),
      ))
      .flatten(),
    table.hline(stroke: faint),
    text(weight: 600, t.sum),
    ..r.ages.map(value => text(weight: 600, money(value))),
    text(weight: 600, money(r.total)),
  )

  heading(level: 2, o.items)
  let rows = ()
  for party in r.parties {
    rows.push(table.cell(
      colspan: 7,
      inset: (top: 8pt),
      text(weight: 600)[#figures(party.number)#h(5pt)#party.name],
    ))
    for item in party.items {
      rows += (
        [#item.number#if item.credit [ (#o.credit)]],
        day(item.date),
        if item.at("due", default: "") != "" { day(item.due) } else { [] },
        if item.overdue > 0 { figures(str(item.overdue)) } else { [] },
        [#money(item.total)#if item.currency != r.currency [ #item.currency]],
        [#money(item.open)#if item.currency != r.currency [ #item.currency]],
        money(item.value),
      )
    }
  }
  table(
    columns: (1fr, auto, auto, auto, auto, auto, auto),
    align: (left, left, left, right, right, right, right),
    stroke: none,
    inset: (x: 5pt, y: 2.8pt),
    table.header(
      ..(o.number, t.date, o.due, o.days, o.total, o.open, o.value).map(title => text(weight: 600, title)),
      table.hline(stroke: rule),
    ),
    ..rows,
    table.hline(stroke: faint),
    table.cell(colspan: 6, text(weight: 600)[#t.sum · #counted(count, o.invoices-one, o.invoices-count)]),
    text(weight: 600, money(r.total)),
  )
}

#if r.accounts.len() > 0 {
  heading(level: 2, o.held-against)
  table(
    columns: (auto, 1fr, auto),
    align: (left, left, right),
    stroke: none,
    inset: (x: 5pt, y: 3pt),
    table.header(
      ..(t.account, t.name, t.balance).map(title => text(weight: 600, title)),
      table.hline(stroke: rule),
    ),
    ..r.accounts.map(account => (figures(account.number), account.name, money(account.balance))).flatten(),
    table.hline(stroke: faint),
    table.cell(colspan: 2, o.open-invoices),
    money(r.total),
    table.cell(colspan: 2, text(weight: 600, o.difference)),
    text(weight: 600, money(r.difference)),
  )
}
