# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# gcse-core: the command layer. The only code that calls the accounting
# engine; everything above it sees gcse-core.hpp alone.
# Design: docs/design/07-command-layer.md.

# document-files keeps the files of the supporting documents, sie reads SIE
# files and sie-import plans what they become here, and vat has the rules of
# the VAT return; none of them knows anything of the engine.
add_library (gcse-core STATIC gcse-core.cpp gcse-core.hpp
  document-files.cpp document-files.hpp sie.cpp sie.hpp
  sie-import.cpp sie-import.hpp vat.cpp vat.hpp)
set_target_properties (gcse-core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories (gcse-core
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
  PRIVATE
    ${CMAKE_SOURCE_DIR}/libgnucash/se
    ${CMAKE_SOURCE_DIR}/libgnucash/engine
    ${CMAKE_SOURCE_DIR}/libgnucash/core-utils
    ${CMAKE_BINARY_DIR}/common # for config.h
    ${CMAKE_SOURCE_DIR}/common # for platform.h
)
# gnc-backend-xml-utils has the reader of account templates.
target_link_libraries (gcse-core PRIVATE
  gnc-engine gnc-core-utils gnc-backend-xml-utils PkgConfig::GLIB2)

add_subdirectory (test)
