// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd
//
// Amounts and periods as text. An amount comes from the server as a string
// ("-1234.50") and is set from its characters; it is never made a
// floating-point number, which could not hold every amount.

// "-1234.50" as "−1 234,50" in Swedish and "−1,234.50" otherwise. The
// space between the groups does not break, and the minus is a real one.
#let amount(value, language) = {
  if value == none or value == "" {
    return ""
  }
  let negative = value.starts-with("-")
  let digits = if negative { value.slice(1) } else { value }
  let parts = digits.split(".")
  let whole = parts.at(0)
  let groups = ()
  while whole.len() > 3 {
    groups.insert(0, whole.slice(whole.len() - 3))
    whole = whole.slice(0, whole.len() - 3)
  }
  groups.insert(0, whole)
  let swedish = language == "sv"
  let text = groups.join(if swedish { "\u{a0}" } else { "," })
  if parts.len() > 1 {
    text += (if swedish { "," } else { "." }) + parts.at(1)
  }
  if negative { "\u{2212}" + text } else { text }
}

// True if the amount is nothing but zeros.
#let is-zero(value) = {
  value == none or value.replace("-", "").replace(".", "").replace("0", "") == ""
}

// Two dates as a period; one date alone if they are the same or the first
// is missing (a balance is of a day).
#let period(from, to) = {
  if from == none or from == "" or from == to { to } else { from + " – " + to }
}

// "2026-03-02T10:11:12Z" as "2026-03-02 10:11".
// A number of things: "1 voucher", "3 vouchers".
#let counted(number, one, many) = str(number) + " " + if number == 1 { one } else { many }

#let moment(value) = {
  if value.len() >= 16 { value.slice(0, 10) + " " + value.slice(11, 16) } else { value }
}
