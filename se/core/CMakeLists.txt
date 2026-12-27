# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# gcse-core: the command layer. The only code that calls the accounting
# engine; everything above it sees gcse-core.hpp alone.
# Design: docs/design/07-command-layer.md.

# The invoicing (docs/design/16-invoices.md) is in files of its own, which
# reach the books through books.hpp; house-work, invoice-math, late-interest, number-format,
# payment-qr and payment-reference know nothing of the engine. document-files
# keeps the files of the supporting documents, sie reads SIE files and
# sie-import plans what they become here, and vat has the rules of the VAT
# return; none of them knows anything of the engine. chart-roles has the
# accounts of a chart that have a part to play and the editions of a
# company's chart, and chart-edition plans the change to another edition
# (docs/design/19-chart-editions.md), also without it.
add_library (gcse-core STATIC gcse-core.cpp gcse-core.hpp books.hpp
  chart-roles.cpp chart-roles.hpp chart-edition.cpp chart-edition.hpp
  cash-fields.hpp cash-method.cpp cash-types.hpp
  claim-fields.hpp claim-types.hpp claims.cpp house-work.cpp house-work.hpp
  invoicing.cpp invoicing.hpp invoicing-impl.hpp invoice-fields.hpp
  invoice-types.hpp invoice-math.cpp invoice-math.hpp invoices.cpp
  json-fields.hpp late-interest.cpp late-interest.hpp number-format.cpp number-format.hpp
  payment-reference.cpp payment-reference.hpp payment-qr.cpp payment-qr.hpp
  payment-fields.hpp payment-types.hpp payments.cpp
  reminder-fields.hpp reminder-types.hpp reminders.cpp
  supplier-invoice-fields.hpp supplier-invoice-types.hpp supplier-invoices.cpp
  ${CMAKE_SOURCE_DIR}/se/third-party/qrcodegen/qrcodegen.cpp
  bank.cpp bank.hpp bank-impl.hpp bank-fields.hpp bank-types.hpp
  bank-import.cpp bank-import.hpp bank-statement.cpp bank-statement.hpp
  bank-match.cpp bank-match.hpp bank-matching.cpp
  document-files.cpp document-files.hpp sie.cpp sie.hpp
  sie-import.cpp sie-import.hpp sru.cpp sru.hpp
  tax-form-fields.hpp vat.cpp vat.hpp)
set_target_properties (gcse-core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories (gcse-core
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
  PRIVATE
    ${CMAKE_SOURCE_DIR}/se/third-party
    ${CMAKE_SOURCE_DIR}/libgnucash/se
    ${CMAKE_SOURCE_DIR}/libgnucash/engine
    ${CMAKE_SOURCE_DIR}/libgnucash/core-utils
    ${CMAKE_BINARY_DIR}/common # for config.h
    ${CMAKE_SOURCE_DIR}/common # for platform.h
)
# gnc-backend-xml-utils has the reader of account templates.
target_compile_definitions (gcse-core PRIVATE
  BOOST_JSON_NO_LIB # Boost.JSON is compiled in gcse-json, from its headers.
)
# gcse-common has the readers of zip archives and of XML, for what a bank
# gives of an account.
target_link_libraries (gcse-core PUBLIC gcse-json PRIVATE gcse-common
  gnc-engine gnc-core-utils gnc-backend-xml-utils PkgConfig::GLIB2)

add_subdirectory (test)
