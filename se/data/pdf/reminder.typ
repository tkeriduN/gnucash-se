// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd
//
// That an invoice has not been paid, and what there is to pay now. The data:
//
//   language          of the invoice
//   company_currency
//   reminder          what the API answers for it
//   invoice           likewise
//   buyer, seller     as they were when the reminder was made
//   earlier           the reminders before this one
//   qr                the code to pay with, as SVG, or empty

#import "base.typ": texts-of, figures, day, quiet, rule, faint
#import "format.typ": amount
#import "letter.typ": get, lines-of, small, letter, facts-and-address, how-to-pay

#let data = json(sys.inputs.data)
#let t = texts-of(data.language).reminder
#let r = data.reminder
#let i = data.invoice
#let currency = r.currency
#let money(value) = figures(amount(value, data.language))
#let title = t.reminder + if r.ordinal > 1 { " " + str(r.ordinal) } else { "" }

#show: letter.with(
  language: data.language,
  title: title + ", " + t.invoice + " " + r.number,
  heading: title,
  under: [#t.of-invoice #r.number],
  seller: data.seller,
)

#let facts = ((t.date, day(r.date)), (t.invoice, r.number), (t.invoice-date, day(i.date)), (t.due, day(i.due)))
#if get(i, "reference") != "" { facts.push((t.reference, i.reference)) }
#if get(data.buyer, "number") != "" { facts.push((t.customer-number, data.buyer.number)) }
#if get(i, "your_reference") != "" { facts.push((t.your-reference, i.your_reference)) }
#facts-and-address(facts, data.buyer, data.seller, data.language)

#v(8mm)
#block(below: 5mm, if get(r, "text") != "" {
  lines-of(r.text).join(linebreak())
} else {
  t.standing
})

// What there is to pay.
#let rows = ()
#let row(name, value) = if value != "" { (name, money(value)) } else { () }
#{
  let whole = i.worked_out.amounts.total
  let part = if whole != r.open { [ #small[(#t.of #money(whole))]] }
  rows += ([#t.open #r.number#part], money(r.open))
}
#if get(r, "interest") != "" {
  let last = r.periods.last()
  rows += ([#t.interest #day(r.periods.first().from) – #day(last.to)], money(r.interest))
}
#{ rows += row(t.fee, get(r, "fee")) }
#{ rows += row(t.earlier-fees, get(r, "earlier_fees")) }
#{ rows += row(t.compensation, get(r, "compensation")) }
#{ rows += row(t.earlier-compensation, get(r, "earlier_compensation")) }
#if get(r, "fees_paid") != "" { rows += (t.fees-paid, money("-" + r.fees_paid)) }
#let head(body) = text(weight: 600, body)
#block(breakable: false, width: 100%, table(
  columns: (1fr, 34mm),
  align: (left, right),
  stroke: none,
  inset: (x: 4pt, y: 4pt),
  table.header(head(t.what), head(t.amount), table.hline(stroke: rule)),
  ..rows,
  table.hline(stroke: rule),
  text(size: 11pt, weight: 650)[#t.to-pay #currency],
  text(size: 11pt, weight: 650, money(r.total)),
))

#how-to-pay(
  language: data.language,
  seller: data.seller,
  abroad: currency != data.company_currency or not ("", "SE").contains(get(data.buyer.address, "country")),
  amount: [#money(r.total) #currency],
  due: r.due,
  reference: if get(i, "reference") != "" { i.reference } else { r.number },
  qr: data.qr,
)

// How the interest was reckoned, and what has been sent before.
#if r.periods.len() > 0 {
  block(above: 7mm, breakable: false, width: 100%, {
    set text(size: 8pt)
    table(
      columns: (1fr, auto, auto, auto, auto),
      align: (left, right, right, right, right),
      stroke: none,
      inset: (x: 4pt, y: 3pt),
      table.header(
        head(t.interest-days), head(t.days), head(t.unpaid), head(t.rate), head(t.amount),
        table.hline(stroke: faint),
      ),
      ..r.periods.map(one => (
        [#day(one.from) – #day(one.to)],
        figures(str(one.days)),
        money(one.amount),
        figures(amount(one.rate, data.language) + " %"),
        money(one.interest),
      )).flatten(),
      ..if get(r, "interest_paid") != "" {
        (table.cell(colspan: 4, t.interest-paid), money("-" + r.interest_paid))
      },
    )
  })
}
#if data.earlier.len() > 0 {
  block(above: 5mm, small[#t.earlier #data.earlier.map(one => day(one.date)).join(", ").])
}
#block(above: 5mm, small(t.crossed))
