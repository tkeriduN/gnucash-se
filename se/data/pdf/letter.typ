// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd
//
// What goes from the company to somebody else, an invoice or a reminder: the
// page, with the company at the top and at the foot, the address where the
// window of an envelope is, and how to pay.

#import "base.typ": texts-of, figures, day, ink, quiet, faint
#import "format.typ": amount as written

#let countries = json("countries.json")
#let get(of, key) = of.at(key, default: "")
#let lines-of(value) = value.split("\n")
#let small(body) = text(size: 7.5pt, fill: quiet, body)

// The address as on an envelope; the country only when it is another one
// than where the letter is sent from.
#let address-of(address, language, home: "") = {
  let country = get(address, "country")
  let here = if home == "" { "SE" } else { home }
  lines-of(get(address, "street"))
  ((get(address, "postal_code") + " " + get(address, "city")).trim(),)
  if country != "" and country != here {
    let names = countries.at(country, default: none)
    (upper(if names == none { country } else { names.at(language) }),)
  }
}

// What the company says of itself, at the foot of every page.
#let foot(seller, language) = {
  let t = texts-of(language).invoice
  let own = address-of(seller.address, language, home: "-").filter(line => line != "")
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

// `title` is that of the document, `heading` the one on the paper with
// `under` in small below it, and `mark` a word across every page.
#let letter(language: "", title: "", heading: "", under: none, mark: "", seller: (:), body) = {
  let t = texts-of(language).invoice
  let top = heading
  let heading = std.heading
  set document(title: title + ", " + seller.name, author: seller.name)
  set text(
    font: ("Inter", "DejaVu Sans Mono", "Libertinus Serif", "Last Resort High-Efficiency"),
    size: 9pt,
    fill: ink,
    lang: language,
    hyphenate: false,
  )
  set par(leading: 0.55em)
  set page(
    paper: "a4",
    margin: (top: 15mm, bottom: 34mm, left: 18mm, right: 18mm),
    footer-descent: 8mm,
    footer: context {
      foot(seller, language)
      v(-1pt)
      align(right, text(size: 7.5pt, fill: quiet)[#t.page #counter(page).display("1") #t.of #counter(page).final().first()])
    },
    background: if mark != "" {
      rotate(-50deg, text(size: 110pt, weight: 700, fill: luma(92%), mark))
    },
  )
  show heading: it => text(size: 17pt, weight: 650, it.body)

  // The top: who it is from and what it is.
  block(height: 24mm, width: 100%, grid(
    columns: (1fr, auto),
    column-gutter: 8mm,
    align: (left + std.top, right + std.top),
    if "picture" in sys.inputs {
      image(sys.inputs.picture, height: 18mm, width: 80mm, fit: "contain", alt: seller.name)
    } else {
      text(size: 14pt, weight: 650, seller.name)
    },
    {
      heading(level: 1, top)
      if under != none {
        linebreak()
        small(under)
      }
    },
  ))
  body
}

// The facts to the left, as (name, value), and to the right where it is sent,
// where the window of an envelope is.
#let facts-and-address(facts, buyer, seller, language) = grid(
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
    (get(buyer, "name"), ..address-of(buyer.address, language, home: get(seller.address, "country")))
      .filter(line => line != "")
      .join(linebreak())
  }),
)

// How to pay it, with the code beside the amount.
#let how-to-pay(language: "", seller: (:), abroad: false, amount: [], due: "", reference: "", qr: "") = {
  let t = texts-of(language).invoice
  let pay = seller.at("pay_to", default: (:))
  let ways = ()
  let way(name, value) = if value != "" { (text(fill: quiet, name), figures(value)) } else { () }
  if not abroad or get(pay, "iban") == "" {
    ways += way(t.bankgiro, get(pay, "bankgiro"))
    ways += way(t.plusgiro, get(pay, "plusgiro"))
  }
  ways += way("IBAN", get(pay, "iban"))
  ways += way("BIC", get(pay, "bic"))
  ways += way(t.reference, reference)
  block(above: 7mm, breakable: false, width: 100%, stroke: faint, radius: 3pt, inset: 4mm, grid(
    columns: (1fr, auto),
    column-gutter: 6mm,
    align: (left + horizon, right + horizon),
    grid(
      columns: (auto, 1fr),
      column-gutter: 6mm,
      row-gutter: 6pt,
      text(fill: quiet, t.to-pay), text(weight: 650, amount),
      text(fill: quiet, t.at-latest), text(weight: 650, day(due)),
      ..ways,
    ),
    if qr != "" {
      image(bytes(qr), format: "svg", width: 30mm, alt: t.qr)
    },
  ))
}

// What it costs to pay too late, if the company says anything of it.
#let late-payment(seller, currency, data, business: true) = {
  let t = texts-of(data.language).invoice
  let said = ()
  let how = get(seller, "late_interest")
  if how == "law" { said.push(t.interest-by-law) }
  if how == "agreed" {
    said.push(t.interest-agreed.replace("%1", written(seller.late_interest_rate, data.language)))
  }
  // The law gives the compensation between businesses, in kronor, and no
  // fee for a reminder is owed besides it.
  if get(seller, "late_compensation") != "" and business and currency == "SEK" {
    said.push(t.compensation-by-law.replace("%1", written(seller.late_compensation, data.language) + " " + currency))
  } else if get(seller, "reminder_fee") != "" and currency == data.company_currency {
    said.push(t.fee-agreed.replace("%1", written(seller.reminder_fee, data.language) + " " + currency))
  }
  if said.len() > 0 { block(above: 4mm, small(said.join(" "))) }
}
