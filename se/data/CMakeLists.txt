# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# The data files of GnuCash SE: which charts of accounts a company can start
# from, the layouts of the balance report and the result report, and the boxes
# of the VAT return for the accounts of a chart. They are read by the book host
# when it starts, from share/gnucash/se.
# Design: docs/design/10-reports-and-closing.md and docs/design/13-vat.md.

set (se_DATA charts.json)
set (se_LAYOUTS report-layouts/bas-2026.json report-layouts/by-type.json)
set (se_VAT vat/bas-2026.json)

install (FILES ${se_DATA} DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash/se)
install (FILES ${se_LAYOUTS}
  DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash/se/report-layouts)
install (FILES ${se_VAT} DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash/se/vat)
foreach (data_file ${se_DATA} ${se_LAYOUTS} ${se_VAT})
  configure_file (${data_file} ${DATADIR_BUILD}/gnucash/se/${data_file} COPYONLY)
endforeach()

# The boxes are held against the charts of accounts that name them.
find_package (Python3 COMPONENTS Interpreter)
if (Python3_Interpreter_FOUND)
  add_test (NAME test-gcse-vat-data
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/check-vat.py
            ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/data/accounts)
endif()
