# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# The data files of GnuCash SE: which charts of accounts a company can start
# from, the layouts of the balance report and the result report, the boxes of
# the VAT return for the accounts of a chart, what invoices are posted on, the
# reference rates for interest, the rates of ROT and RUT, and the fields of
# the tax forms with the accounts that belong to them. They are read by the
# book host when it starts, from share/gnucash/se. In pdf/ are the templates
# that Typst sets the reports with, and the typeface of the PDFs. In
# system-documentation/ are the texts of the system documentation that the
# program writes for a company.
# Design: docs/design/10-reports-and-closing.md, docs/design/13-vat.md,
# docs/design/15-pdf-and-mail.md, docs/design/18-sru.md and
# docs/design/25-system-documentation.md.

set (se_DATA charts.json house-work.json reference-rates.json)
set (se_LAYOUTS report-layouts/bas-2026.json report-layouts/by-type.json)
set (se_VAT vat/bas-2026.json)
set (se_INVOICING invoicing/bas-2026.json)
# The tables of transactions that the internet banks give: design 17.
set (se_BANK bank/formats.json)
# The fields of INK2R and NE from a period on, and which field an account of
# a chart belongs to: design 18.
set (se_SRU sru/bas-2026-ink2r.json sru/bas-2026-ne.json)
set (se_SRU_FORMS sru/forms/ink2r-2026p4.json sru/forms/ne-2026p4.json)
# What is suggested for the accounts that a newer chart does not have, from
# one chart to another: design 19.
set (se_REPLACEMENTS charts/replacements/bas-2019-k1--bas-2026-ef.json
  charts/replacements/bas-2019-k2--bas-2026-ab-k2.json)
# What the program says of itself in a company's system documentation:
# design 25.
set (se_DOCUMENTATION system-documentation/texts.json)
# The names of the countries are those of the CLDR (Unicode License v3).
set (se_PDF pdf/base.typ pdf/countries.json pdf/format.typ pdf/invoice.typ
  pdf/bank-reconciliation.typ pdf/journal.typ pdf/ledger.typ pdf/letter.typ pdf/open-items.typ pdf/reminder.typ pdf/sru.typ pdf/statement.typ pdf/system-documentation.typ pdf/texts.json pdf/trial-balance.typ pdf/vat.typ)
# Inter 4.1, as its makers publish it (github.com/rsms/inter), and Last Resort
# 18.000 of the Unicode Consortium (github.com/unicode-org/last-resort-font),
# which has a sign for every character that Inter lacks. Both are under the
# SIL Open Font License; each has its copy beside it.
set (se_PDF_FONTS pdf/fonts/InterVariable.ttf pdf/fonts/OFL.txt
  pdf/fonts/LastResortHE-Regular.ttf pdf/fonts/LastResort-OFL.txt)

install (FILES ${se_DATA} DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash/se)
install (FILES ${se_LAYOUTS}
  DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash/se/report-layouts)
install (FILES ${se_VAT} DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash/se/vat)
install (FILES ${se_INVOICING}
  DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash/se/invoicing)
install (FILES ${se_BANK} DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash/se/bank)
install (FILES ${se_SRU} DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash/se/sru)
install (FILES ${se_SRU_FORMS}
  DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash/se/sru/forms)
install (FILES ${se_REPLACEMENTS}
  DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash/se/charts/replacements)
install (FILES ${se_DOCUMENTATION}
  DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash/se/system-documentation)
install (FILES ${se_PDF} DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash/se/pdf)
install (FILES ${se_PDF_FONTS}
  DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash/se/pdf/fonts)
foreach (data_file ${se_DATA} ${se_LAYOUTS} ${se_VAT} ${se_INVOICING}
    ${se_BANK} ${se_SRU} ${se_SRU_FORMS} ${se_REPLACEMENTS}
    ${se_DOCUMENTATION} ${se_PDF} ${se_PDF_FONTS})
  configure_file (${data_file} ${DATADIR_BUILD}/gnucash/se/${data_file} COPYONLY)
endforeach()

# The boxes are held against the charts of accounts that name them.
find_package (Python3 COMPONENTS Interpreter)
if (Python3_Interpreter_FOUND)
  add_test (NAME test-gcse-vat-data
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/check-vat.py
            ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/data/accounts)
  # The tables from account to field are held against the forms and the
  # charts.
  add_test (NAME test-gcse-sru-data
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/check-sru.py
            ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/data/accounts)
  # What the charts are said to have, and what replaces what between two of
  # them, are held against the templates.
  add_test (NAME test-gcse-chart-data
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/check-charts.py
            ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/data/accounts)
  # The texts of the system documentation say the same in both languages.
  add_test (NAME test-gcse-system-documentation-data
    COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test/check-system-documentation.py
            ${CMAKE_CURRENT_SOURCE_DIR})
endif()
