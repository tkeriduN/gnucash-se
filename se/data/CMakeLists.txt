# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# The data files of GnuCash SE: which charts of accounts a company can start
# from, and (from step 5b) the layouts of the reports. They are read by the
# book host when it starts, from share/gnucash/se.
# Design: docs/design/10-rapporter-och-bokslut.md.

set (se_DATA charts.json)

install (FILES ${se_DATA} DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash/se)
foreach (data_file ${se_DATA})
  configure_file (${data_file} ${DATADIR_BUILD}/gnucash/se/${data_file} COPYONLY)
endforeach()
