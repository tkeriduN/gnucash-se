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

#import "base.typ": texts-of, figures, day, ink, quiet, rule, faint
#import "format.typ": amount

#let data = json(sys.inputs.data)
#let t = texts-of(data.language).invoice
#let countries = json("countries.json")
#let i = data.invoice
#let seller = i.seller
#let buyer = i.buyer
#let sums = i.worked_out.amounts
#let currency = i.worked_out.currency
#let foreign = currency != data.company_currency
#let draft = i.state == "draft"
#let credit = i.at("credit", default: false)
#let with-vat = i.at("prices_with_vat", default: false)

#let get(of, key) = of.at(key, default: "")
#let money(value) = figures(amount(value, data.language))
// A price of one: with at least two decimals, and more if it has them.
#let price(value) = {
  let parts = value.split(".")
  let decimals = if parts.len() > 1 { parts.at(1) } else { "" }
  while decimals.len() < 2 { decimals += "0" }
  money(parts.at(0) + "." + decimals)
}
#let lines-of(value) = value.split("\n")
#let small(body) = text(size: 7.5pt, fill: quiet, body)

// The address as on an envelope; the country only when it is another one
// than where the letter is sent from.
#let address-of(address, home: "") = {
  let country = get(address, "country")
  let here = if home == "" { "SE" } else { home }
  lines-of(get(address, "street"))
  ((get(address, "postal_code") + " " + get(address, "city")).trim(),)
  if country != "" and country != here {
    let names = countries.at(country, default: none)
    (upper(if names == none { country } else { names.at(data.language) }),)
  }
}

#let kind = if credit { t.credit-note } else { t.invoice }
#let title = kind + if get(i, "number") != "" { " " + i.number } else { "" }

#set document(title: title + ", " + seller.name, author: seller.name)
#set text(
  font: ("Inter", "DejaVu Sans Mono", "Libertinus Serif", "Last Resort High-Efficiency"),
  size: 9pt,
  fill: ink,
  lang: data.language,
  hyphenate: false,
)
#set par(leading: 0.55em)

// What the company says of itself, at the foot of every page.
#let foot = {
  let own = address-of(seller.address, home: "-").filter(line => line != "")
  let numbers = ()
  if get(seller, "organisation_number") != "" { numbers.push(t.organisation-number + " " + seller.organisation_number) }
  if get(seller, "vat_number") != "" { numbers.push(t.vat-number + " " + seller.vat_number) }
  if get(seller, "seat") != "" { numbers.push(t.seat + " " + seller.seat) }
  if seller.at("f_tax", default: false) { numbers.push(t.f-tax) }
  let reach = (get(seller, "phone"), get(seller, "email"), get(seller, "website")).filter(line => line != "")
  set text(size: 7.5pt, fill: quiet)
  line(length: 100%, stroke: faint)
  v(-3pt)
  grid(
    columns: (1fr, 1fr, 1fr),
    column-gutter: 6mm,
    (seller.name, ..own).join(linebreak()),
    reach.join(linebreak()),
    numbers.join(linebreak()),
  )
}

#set page(
  paper: "a4",
  margin: (top: 15mm, bottom: 34mm, left: 18mm, right: 18mm),
  footer-descent: 8mm,
  footer: context {
    foot
    v(-1pt)
    align(right, text(size: 7.5pt, fill: quiet)[#t.page #counter(page).display("1") #t.of #counter(page).final().first()])
  },
  background: if draft {
    rotate(-50deg, text(size: 110pt, weight: 700, fill: luma(92%), upper(t.draft)))
  },
)
#show heading: it => text(size: 17pt, weight: 650, it.body)

// The top: who it is from and what it is.
#block(height: 24mm, width: 100%, grid(
  columns: (1fr, auto),
  column-gutter: 8mm,
  align: (left + top, right + top),
  if "picture" in sys.inputs {
    image(sys.inputs.picture, height: 18mm, width: 80mm, fit: "contain", alt: seller.name)
  } else {
    text(size: 14pt, weight: 650, seller.name)
  },
  {
    heading(level: 1, if draft { t.draft + ": " + lower(kind) } else { title })
    if credit and data.credits != "" {
      linebreak()
      small[#t.credits #data.credits#if data.credits_date != "" [ #t.of-date #day(data.credits_date)]]
    }
  },
))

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

#grid(
  columns: (1fr, 78mm),
  column-gutter: 8mm,
  grid(
    columns: (auto, 1fr),
    column-gutter: 5mm,
    row-gutter: 5pt,
    ..facts.map(((name, value)) => (text(fill: quiet, name), value)).flatten(),
  ),
  block(inset: (top: 6mm), {
    set text(size: 10pt)
    (get(buyer, "name"), ..address-of(buyer.address, home: get(seller.address, "country")))
      .filter(line => line != "")
      .join(linebreak())
  }),
)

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
#let total-label = if credit { t.credited } else { t.to-pay }
#block(breakable: false, width: 100%, align(right, {
  table(
    columns: (auto, 34mm),
    align: (left, right),
    stroke: none,
    inset: (x: 4pt, y: 3pt),
    ..total-rows,
    table.hline(stroke: rule),
    text(size: 11pt, weight: 650)[#total-label #currency],
    text(size: 11pt, weight: 650, money(sums.total)),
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

// How to pay it, with the code beside the amount.
#let pay = seller.at("pay_to", default: (:))
#if not credit {
  let ways = ()
  let way(name, value) = if value != "" { (text(fill: quiet, name), figures(value)) } else { () }
  // A bankgiro takes kronor from within Sweden.
  let abroad = foreign or not ("", "SE").contains(get(buyer.address, "country"))
  if not abroad or get(pay, "iban") == "" {
    ways += way(t.bankgiro, get(pay, "bankgiro"))
    ways += way(t.plusgiro, get(pay, "plusgiro"))
  }
  ways += way("IBAN", get(pay, "iban"))
  ways += way("BIC", get(pay, "bic"))
  ways += way(t.reference, get(i, "reference"))
  block(above: 7mm, breakable: false, width: 100%, stroke: faint, radius: 3pt, inset: 4mm, grid(
    columns: (1fr, auto),
    column-gutter: 6mm,
    align: (left + horizon, right + horizon),
    grid(
      columns: (auto, 1fr),
      column-gutter: 6mm,
      row-gutter: 6pt,
      text(fill: quiet, t.to-pay), text(weight: 650)[#money(sums.total) #currency],
      text(fill: quiet, t.at-latest), text(weight: 650, day(i.worked_out.due)),
      ..ways,
    ),
    if data.qr != "" {
      image(bytes(data.qr), format: "svg", width: 30mm, alt: t.qr)
    },
  ))
}

#if get(seller, "text") != "" {
  block(above: 6mm, small(lines-of(seller.text).join(linebreak())))
}
