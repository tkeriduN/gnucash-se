# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# Build defaults for GnuCash SE.
#
# Included from the top-level CMakeLists.txt before its own option() block.
# An option that is already defined keeps its value, so the defaults set here
# win over the ones inherited from GnuCash, and a value given on the command
# line (-D WITH_GNUCASH=ON) still wins over both.

# GnuCash SE is a server with a web client. The GTK program in gnucash/ is
# kept in the tree, identical to upstream, but is not built.
option (WITH_GNUCASH "Build the GTK program too (GnuCash SE itself only needs the engine)" OFF)

# The server and its tools are developed on Linux first. The engine is still
# built and tested on macOS and Windows; the server follows there with the
# step for local use.
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
  option (WITH_SE_SERVER "Build the GnuCash SE server and its tools" ON)
else()
  option (WITH_SE_SERVER "Build the GnuCash SE server and its tools" OFF)
endif()

# A package of GnuCash SE (docs/design/23-local-mode-and-packages.md, section
# 4): configure with -DGCSE_PACKAGE=ON -DCMAKE_INSTALL_PREFIX=/opt/gnucash-se
# -DCMAKE_INSTALL_SYSCONFDIR=/opt/gnucash-se/etc (below /opt CMake would put
# it in /etc/opt, and the engine then stops finding its files from where the
# program is),
# build, and run "cpack -G DEB" in the build directory. What the package
# holds is said in se/packaging/CMakeLists.txt; what it is called and what it
# needs is said here, because CPack reads its variables where the top-level
# CMakeLists.txt includes it.
option (GCSE_PACKAGE "What is installed is a package of GnuCash SE" OFF)
if (GCSE_PACKAGE)
  set (GCSE_PACKAGE_REVISION "1" CACHE STRING
    "The revision of the package, after the version of the program")
  set (CPACK_PACKAGE_NAME "gnucash-se")
  set (CPACK_PACKAGE_VENDOR "GnuCash SE")
  set (CPACK_PACKAGE_CONTACT
    "Isak Adamssvärd <7006826+tkeriduN@users.noreply.github.com>")
  set (CPACK_PACKAGE_DESCRIPTION_SUMMARY
    "Bookkeeping for Swedish companies: a server with a web client")
  set (CPACK_PACKAGE_DESCRIPTION
"GnuCash SE (Server Edition) keeps the books of Swedish limited companies and
sole traders: vouchers with fixed locks and unbroken numbering, VAT, invoices,
bank statements, SIE files and reports as PDF. It is used in a browser.
.
On one's own computer it is started from the menu and asks for no sign-in.
For several users it is run as a service (gcse-gateway.service, which is
installed but not enabled) behind a proxy with TLS.
.
Everything is installed in /opt/gnucash-se, apart from the menu entry, the
unit of the service and links to the programs in /usr/bin. It is built on
the engine of GnuCash and is not GnuCash: the two can be installed side by
side.")
  set (CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/tkeriduN/gnucash-se")
  set (CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/se/LICENSES/AGPL-3.0-or-later.txt")
  # Absolute places outside the prefix (the menu entry, the unit) are part of
  # the package.
  set (CPACK_SET_DESTDIR ON)
  set (CPACK_STRIP_FILES ON)
  set (CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
  set (CPACK_DEBIAN_PACKAGE_RELEASE "${GCSE_PACKAGE_REVISION}")
  set (CPACK_DEBIAN_PACKAGE_SECTION "misc")
  set (CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
  # The libraries that the programs are linked with, as the system's tools
  # find them; the engine's own are in the build tree until they are packed.
  set (CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
  set (CPACK_DEBIAN_PACKAGE_SHLIBDEPS_PRIVATE_DIRS
    "${CMAKE_BINARY_DIR}/lib;${CMAKE_BINARY_DIR}/lib/gnucash")
  # What is loaded while it runs, and no tool sees: the driver of the SQLite
  # books. PostgreSQL, the program that opens the browser and the Swedish
  # locale are for those who use them.
  set (CPACK_DEBIAN_PACKAGE_DEPENDS "libdbd-sqlite3")
  set (CPACK_DEBIAN_PACKAGE_RECOMMENDS "xdg-utils, language-pack-sv")
  set (CPACK_DEBIAN_PACKAGE_SUGGESTS "libdbd-pgsql, postgresql, caddy | nginx")
  set (CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
    "${CMAKE_SOURCE_DIR}/se/packaging/postinst;${CMAKE_SOURCE_DIR}/se/packaging/prerm")
  set (CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
endif()
