# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# What is installed of GnuCash SE, and what a package of it holds. Design:
# docs/design/23-local-mode-and-packages.md, section 4.
#
# The programs find what came with them from where they are themselves
# (gcse::installed in se/common/process.cpp), so the places below are named
# there too:
#
#   bin/                          gcse, gcse-server, gcse-gateway, gcse-desktop
#   share/gnucash-se/web          the web client
#   share/gnucash-se/api          the description of the API
#   libexec/gnucash-se/typst      Typst, in a package
#   share/gnucash/se              charts, layouts, templates (se/data)

# The gateway, and the program that starts it on one's own computer, are left
# out where a library that they need is missing (se/gateway/CMakeLists.txt).
foreach (program gcse gcse-server gcse-gateway gcse-desktop)
  if (TARGET ${program})
    install (TARGETS ${program} RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  endif()
endforeach()

install (FILES ${CMAKE_SOURCE_DIR}/se/api/openapi.yaml
  DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash-se/api)

install (FILES
    ${CMAKE_SOURCE_DIR}/se/gateway/examples/gateway.conf
    ${CMAKE_SOURCE_DIR}/se/gateway/examples/Caddyfile
  DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/gnucash-se/examples)
install (FILES
    ${CMAKE_SOURCE_DIR}/se/README.md
    ${CMAKE_SOURCE_DIR}/docs/operations.md
  DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/gnucash-se)
install (DIRECTORY ${CMAKE_SOURCE_DIR}/se/LICENSES
  DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/gnucash-se)
install (FILES ${CMAKE_SOURCE_DIR}/LICENSE
  DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/gnucash-se
  RENAME LICENSE.engine)

# The web client is built by itself (npm run build in se/web). What is there
# when the programs are installed goes with them; a package refuses to be
# made without it.
set (GCSE_WEB_BUILD "${CMAKE_SOURCE_DIR}/se/web/build" CACHE PATH
  "The built web client, installed with the programs")
install (DIRECTORY "${GCSE_WEB_BUILD}/"
  DESTINATION ${CMAKE_INSTALL_DATADIR}/gnucash-se/web
  OPTIONAL)

if (NOT GCSE_PACKAGE)
  return ()
endif()

# --- A package ---------------------------------------------------------------
#
# Everything is below the prefix (/opt/gnucash-se), where nothing of the
# distribution's own GnuCash is; outside it are only the entry of the menu,
# its icon, two links in /usr/bin and the unit of the service.

if (NOT TARGET gcse-gateway OR NOT TARGET gcse-desktop)
  message (FATAL_ERROR
    "A package holds the gateway: configure with -DGCSE_REQUIRE_GATEWAY=ON, "
    "which says what is missing.")
endif()

if (NOT CMAKE_INSTALL_PREFIX STREQUAL "/opt/gnucash-se")
  message (FATAL_ERROR
    "A package is installed in /opt/gnucash-se: configure with "
    "-DCMAKE_INSTALL_PREFIX=/opt/gnucash-se (the menu entry and the unit of "
    "the service name that place).")
endif()

install (CODE "
  if (NOT EXISTS \"${GCSE_WEB_BUILD}/index.html\")
    message (FATAL_ERROR \"The web client is not built in ${GCSE_WEB_BUILD}: run 'npm ci && npm run build' in se/web, or say where it is with -DGCSE_WEB_BUILD=DIR.\")
  endif ()")

# Typst makes the PDFs. It is one program that needs nothing of the system,
# and no distribution has it as a package, so it comes with ours, with its
# licence and notices (util/se/get-typst DIR NOTICES fetches all three).
set (GCSE_TYPST "" CACHE FILEPATH "The Typst program that a package holds")
set (GCSE_TYPST_NOTICES "" CACHE PATH "The directory with LICENSE and NOTICE of that Typst")
if (NOT GCSE_TYPST OR NOT EXISTS "${GCSE_TYPST}")
  message (FATAL_ERROR
    "A package holds Typst: -DGCSE_TYPST=FILE (util/se/get-typst fetches it).")
endif()
if (NOT EXISTS "${GCSE_TYPST_NOTICES}/LICENSE" OR NOT EXISTS "${GCSE_TYPST_NOTICES}/NOTICE")
  message (FATAL_ERROR
    "A package that holds Typst holds its licence too: -DGCSE_TYPST_NOTICES=DIR "
    "with LICENSE and NOTICE (util/se/get-typst DIR NOTICES fetches them).")
endif()
install (PROGRAMS "${GCSE_TYPST}"
  DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/gnucash-se
  RENAME typst)
install (FILES "${GCSE_TYPST_NOTICES}/LICENSE" "${GCSE_TYPST_NOTICES}/NOTICE"
  DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/gnucash-se/typst)

install (FILES gcse-gateway.service
  DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/gnucash-se/examples
  RENAME gcse-gateway.service.packaged)

# Outside the prefix.
install (FILES gnucash-se.desktop DESTINATION /usr/share/applications)
install (FILES ${CMAKE_SOURCE_DIR}/se/web/static/favicon.svg
  DESTINATION /usr/share/icons/hicolor/scalable/apps
  RENAME gnucash-se.svg)
install (FILES gcse-gateway.service DESTINATION /usr/lib/systemd/system)
install (FILES gnucash-se.sysusers
  DESTINATION /usr/lib/sysusers.d
  RENAME gnucash-se.conf)
install (CODE "
  file (MAKE_DIRECTORY \"\$ENV{DESTDIR}/usr/bin\")
  foreach (program gcse gcse-desktop gcse-gateway)
    file (CREATE_LINK \"${CMAKE_INSTALL_FULL_BINDIR}/\${program}\"
          \"\$ENV{DESTDIR}/usr/bin/\${program}\" SYMBOLIC)
  endforeach ()")
