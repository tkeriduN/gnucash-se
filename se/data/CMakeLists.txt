# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# The data files of GnuCash SE: which charts of accounts a company can start
# from, and the layouts of the balance report and the result report. They are read by the
# book host when it starts, from share/gnucash/se.
# Design: docs/design/10-rapporter-och-bokslut.md.

set (se_DATA charts.json)
set (se_LAYOUTS report-layouts/bas-2026.json report-layouts/by-type.json)

install (FILES ${se_DATA} DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash/se)
install (FILES ${se_LAYOUTS}
  DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash/se/report-layouts)
foreach (data_file ${se_DATA} ${se_LAYOUTS})
  configure_file (${data_file} ${DATADIR_BUILD}/gnucash/se/${data_file} COPYONLY)
endforeach()
