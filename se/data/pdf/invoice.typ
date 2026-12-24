// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd
//
// An invoice or a credit note, or the draft of one. It goes to the customer
// and has a page of its own instead of that of the reports. What the law asks
// for on it is in docs/design/16-invoices.md, section 5.
//
//   language          of the invoice
//   program           the name and version of the server
//   company_currency
//   invoice           what the API answers for it; a draft with its buyer
//                     and seller as well
//   credits           the number of the invoice that is credited, if any
//   credits_date
//   qr                the code to pay with, as SVG, or empty

#import "base.typ": texts-of, figures, day, quiet, rule, faint
#import "format.typ": amount
#import "letter.typ": get, lines-of, small, letter, facts-and-address, how-to-pay, late-payment

#let data = json(sys.inputs.data)
#let t = texts-of(data.language).invoice
#let i = data.invoice
#let seller = i.seller
#let buyer = i.buyer
#let sums = i.worked_out.amounts
#let currency = i.worked_out.currency
#let foreign = currency != data.company_currency
#let draft = i.state == "draft"
#let credit = i.at("credit", default: false)
#let with-vat = i.at("prices_with_vat", default: false)

#let money(value) = figures(amount(value, data.language))
// A price of one: with at least two decimals, and more if it has them.
#let price(value) = {
  let parts = value.split(".")
  let decimals = if parts.len() > 1 { parts.at(1) } else { "" }
  while decimals.len() < 2 { decimals += "0" }
  money(parts.at(0) + "." + decimals)
}

#let kind = if credit { t.credit-note } else { t.invoice }
#let title = kind + if get(i, "number") != "" { " " + i.number } else { "" }

#show: letter.with(
  language: data.language,
  title: title,
  heading: if draft { t.draft + ": " + lower(kind) } else { title },
  under: if credit and data.credits != "" [#t.credits #data.credits#if data.credits_date != "" [ #t.of-date #day(data.credits_date)]],
  mark: if draft { upper(t.draft) } else { "" },
  seller: seller,
)

// The facts to the left, and to the right where it is sent, where the window
// of an envelope is.
#let facts = ()
#let fact(name, value) = if value != "" and value != none { ((name, value),) } else { () }
#{ facts += fact(t.number, get(i, "number")) }
#{ facts += fact(t.date, day(i.worked_out.date)) }
#if get(i, "delivered_from") != "" {
  facts += fact(t.delivered, [#day(i.delivered_from) – #day(if get(i, "delivered") != "" { i.delivered } else { i.worked_out.date })])
} else if get(i, "delivered") != "" {
  facts += fact(t.delivered, day(i.delivered))
}
#if not credit {
  facts += fact(t.due, day(i.worked_out.due))
  facts += fact(t.reference, get(i, "reference"))
}
#{ facts += fact(t.customer-number, get(buyer, "number")) }
// The number of a private person is nobody else's business.
#if not buyer.at("person", default: false) {
  facts += fact(t.your-number, get(buyer, "organisation_number"))
}
#{ facts += fact(t.your-vat-number, get(buyer, "vat_number")) }
#{ facts += fact(t.your-reference, get(i, "your_reference")) }
#{ facts += fact(t.our-reference, get(i, "our_reference")) }
#{ facts += fact(t.order, get(i, "order")) }

#facts-and-address(facts, buyer, seller, data.language)

#v(8mm)
#if get(i, "text") != "" {
  block(below: 5mm, lines-of(i.text).join(linebreak()))
}

// The lines.
#let lines = i.at("lines", default: ())
#let discounts = lines.any(line => get(line, "discount") != "")
#let rate-of(code) = {
  let found = sums.at("vat", default: ()).find(one => one.code == code)
  if found == none { "" } else { str(found.at("rate", default: 0)) + " %" }
}
#let columns = 6 + if discounts { 1 } else { 0 }
#let described(line) = {
  let parts = lines-of(get(line, "text"))
  parts.first()
  if parts.len() > 1 {
    linebreak()
    small(parts.slice(1).join(linebreak()))
  }
}
#let rows = lines.enumerate().map(((at, line)) => {
  let total = sums.lines.at(at, default: "")
  if total == "" {
    return (table.cell(colspan: columns, described(line)),)
  }
  (
    described(line),
    figures(amount(get(line, "quantity"), data.language)),
    get(line, "unit"),
    if get(line, "price") != "" { price(line.price) } else { [] },
    ..if discounts { (figures(if get(line, "discount") != "" { amount(line.discount, data.language) + " %" }),) },
    figures(rate-of(get(line, "vat"))),
    money(total),
  )
})
#let head(body) = text(weight: 600, body)
#table(
  columns: (1fr, auto, auto, auto) + if discounts { (auto,) } else { () } + (auto, auto),
  align: (at, row) => if at == 0 or at == 2 { left } else { right },
  stroke: none,
  inset: (x: 4pt, y: 4pt),
  table.header(
    head(t.description),
    head(t.quantity),
    head(t.unit),
    head(if with-vat { t.price-with-vat } else { t.price }),
    ..if discounts { (head(t.discount),) },
    head(t.vat),
    head(if with-vat { t.amount-with-vat } else { t.amount }),
    table.hline(stroke: rule),
  ),
  ..rows.flatten(),
  table.hline(stroke: faint),
)

// What it comes to.
#let total-rows = ()
#{ total-rows += (t.net, money(sums.net)) }
#for one in sums.at("vat", default: ()) {
  if one.at("rate", default: 0) != 0 {
    total-rows += (
      [#t.vat #one.rate % #t.vat-on #money(one.net)],
      money(one.vat),
    )
  }
}
#if get(sums, "rounding") != "" {
  total-rows += (t.rounding, money(sums.rounding))
}
// With ROT or RUT the customer pays a part of it, and the tax agency the rest.
#let work = sums.at("house_work", default: none)
#let house-work = i.at("house_work", default: none)
#let rot = house-work != none and house-work.kind == "rot"
#let total-label = if credit { t.credited } else { t.to-pay }
#let to-pay = if work == none { sums.total } else { work.to_pay }
#if work != none {
  total-rows += (
    table.hline(stroke: faint),
    if with-vat { t.total } else { t.total-with-vat },
    money(sums.total),
    [#if rot { t.rot } else { t.rut } (#(work.percent) % #t.of-labour)],
    money("-" + work.deduction),
  )
}
#block(breakable: false, width: 100%, align(right, {
  table(
    columns: (auto, 34mm),
    align: (left, right),
    stroke: none,
    inset: (x: 4pt, y: 3pt),
    ..total-rows,
    table.hline(stroke: rule),
    text(size: 11pt, weight: 650)[#total-label #currency],
    text(size: 11pt, weight: 650, money(to-pay)),
    // The VAT in the currency of the company is asked for by the law.
    ..if foreign and get(sums, "vat_value") != "" {
      (
        small[#t.vat-in #data.company_currency#if get(i, "rate") != "" [ (#t.rate #amount(i.rate, data.language))]],
        small(money(sums.vat_value)),
      )
    },
  )
}))

#for one in sums.at("vat", default: ()) {
  if get(one, "note") != "" { block(above: 3mm, one.note) }
}

// What the tax agency asks for on such an invoice: the work and how long it
// took, what it cost, where it was and who gets the reduction.
#if work != none {
  let works = work.at("works", default: ())
  let buyers = house-work.at("buyers", default: ())
  let shares = work.at("shares", default: ())
  block(above: 7mm, breakable: false, width: 100%, {
    text(weight: 600, if rot { t.about-rot } else { t.about-rut })
    v(-1mm)
    table(
      columns: (1fr, auto, 28mm, 28mm),
      align: (at, row) => if at == 0 { left } else { right },
      stroke: none,
      inset: (x: 4pt, y: 3pt),
      table.header(
        head(t.kind-of-work),
        head(if credit { [] } else { t.hours }),
        head(t.labour),
        head(t.material),
        table.hline(stroke: faint),
      ),
      ..works
        .map(one => (
          one.title,
          if get(one, "hours") != "" { figures(amount(one.hours, data.language)) } else { [] },
          money(one.labour),
          money(one.material),
        ))
        .flatten(),
      table.hline(stroke: faint),
    )
    let facts = ()
    if work.other != "0.00" { facts += (t.other-cost, money(work.other)) }
    if get(house-work, "property") != "" { facts += (t.property, house-work.property) }
    if get(house-work, "association") != "" {
      facts += (t.association, house-work.association, t.apartment, get(house-work, "apartment"))
    }
    for (at, one) in buyers.enumerate() {
      facts += (
        if at == 0 { t.reduction-for } else { [] },
        [#one.name, #figures(one.personal_number)#if at < shares.len() [: #money(shares.at(at)) #currency]],
      )
    }
    block(inset: (x: 4pt), grid(
      columns: (auto, 1fr),
      column-gutter: 6mm,
      row-gutter: 5pt,
      ..facts.enumerate().map(((at, one)) => if calc.even(at) { text(fill: quiet, one) } else { one }),
    ))
    if not credit { block(above: 3mm, inset: (x: 4pt), small(t.preliminary)) }
  })
}

#if not credit {
  block(breakable: false, width: 100%, {
    how-to-pay(
      language: data.language,
      seller: seller,
      // A bankgiro takes kronor from within Sweden.
      abroad: foreign or not ("", "SE").contains(get(buyer.address, "country")),
      amount: [#money(to-pay) #currency],
      due: i.worked_out.due,
      reference: get(i, "reference"),
      qr: data.qr,
    )
    late-payment(seller, currency, data, business: not buyer.at("person", default: false))
  })
}

#if get(seller, "text") != "" {
  block(above: 6mm, small(lines-of(seller.text).join(linebreak())))
}
