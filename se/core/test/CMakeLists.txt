# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd

set (test_gcse_core_INCLUDES
  ${CMAKE_SOURCE_DIR}/se/core
  ${CMAKE_SOURCE_DIR}/libgnucash/se
  ${CMAKE_SOURCE_DIR}/libgnucash/engine
  ${CMAKE_BINARY_DIR}/common # for config.h
  ${CMAKE_SOURCE_DIR}/common # for platform.h
)
set (test_gcse_core_LIBS gcse-core gnc-engine PkgConfig::GLIB2 gtest)

# The tests go through gcse::Company, against books in SQLite and XML. One of
# them also changes the books with the engine, to see that it is found out.
if (WITH_SQL)
  gnc_add_test (test-gcse-core
    "test-gcse-core.cpp;test-gcse-tax-forms.cpp;test-gcse-chart-editions.cpp;test-gcse-chart-change.cpp;test-gcse-system-documentation.cpp;core-fixture.hpp"
    test_gcse_core_INCLUDES test_gcse_core_LIBS)
  # The fields of the tax forms are read where they are kept.
  target_compile_definitions (test-gcse-core PRIVATE
    GCSE_DATA_SOURCE_DIR="${CMAKE_SOURCE_DIR}/se/data")
  # The invoicing has a program of its own: see core-fixture.hpp for what
  # the two share.
  gnc_add_test (test-gcse-invoicing
    "test-gcse-invoicing.cpp;test-gcse-payments.cpp;test-gcse-claims.cpp;test-gcse-reminders.cpp;test-gcse-supplier-invoices.cpp;test-gcse-cash-method.cpp;core-fixture.hpp;invoicing-fixture.hpp"
    test_gcse_core_INCLUDES test_gcse_core_LIBS)
  # The accounts at banks and their statements, in books.
  gnc_add_test (test-gcse-bank
    "test-gcse-bank.cpp;test-gcse-bank-matching.cpp;core-fixture.hpp;invoicing-fixture.hpp"
    test_gcse_core_INCLUDES test_gcse_core_LIBS)
  target_compile_definitions (test-gcse-bank PRIVATE
    GCSE_DATA_SOURCE_DIR="${CMAKE_SOURCE_DIR}/se/data")
endif()

# The rules of the VAT return, the reader of SIE files and what they become
# here, without the engine.
set (test_gcse_rules_LIBS gcse-core gtest)
gnc_add_test (test-gcse-vat test-gcse-vat.cpp
  test_gcse_core_INCLUDES test_gcse_rules_LIBS)
gnc_add_test (test-gcse-sie test-gcse-sie.cpp
  test_gcse_core_INCLUDES test_gcse_rules_LIBS)
gnc_add_test (test-gcse-sie-import test-gcse-sie-import.cpp
  test_gcse_core_INCLUDES test_gcse_rules_LIBS)
# What a bank gives of an account: tables as text, workbooks and ISO 20022.
# The workbooks are made in the test, with the zip writer of se/common/test.
set (test_gcse_bank_INCLUDES ${test_gcse_core_INCLUDES}
  ${CMAKE_SOURCE_DIR}/se/common/test ${ZLIB_INCLUDE_DIRS})
set (test_gcse_bank_LIBS gcse-core gtest ${ZLIB_LDFLAGS})
gnc_add_test (test-gcse-bank-statement test-gcse-bank-statement.cpp
  test_gcse_bank_INCLUDES test_gcse_bank_LIBS)
target_compile_definitions (test-gcse-bank-statement PRIVATE
  GCSE_DATA_SOURCE_DIR="${CMAKE_SOURCE_DIR}/se/data")
# What a statement becomes for an account that has statements already.
gnc_add_test (test-gcse-bank-import test-gcse-bank-import.cpp
  test_gcse_core_INCLUDES test_gcse_rules_LIBS)
# What a line of a statement could be in the books, without the engine.
gnc_add_test (test-gcse-bank-match test-gcse-bank-match.cpp
  test_gcse_core_INCLUDES test_gcse_rules_LIBS)
# Numbers, references and amounts of invoices, without the engine.
gnc_add_test (test-gcse-invoice-rules test-gcse-invoice-rules.cpp
  test_gcse_core_INCLUDES test_gcse_rules_LIBS)
# What ROT and RUT come to, and the file for the tax agency.
gnc_add_test (test-gcse-house-work test-gcse-house-work.cpp
  test_gcse_core_INCLUDES test_gcse_rules_LIBS)
# The editions of a company's chart of accounts, by day, and the plan of a
# change to another edition.
gnc_add_test (test-gcse-chart-edition
  "test-gcse-chart-roles.cpp;test-gcse-chart-edition.cpp"
  test_gcse_core_INCLUDES test_gcse_rules_LIBS)
# The rows of a tax form from the accounts of a year, and the files for the
# tax agency.
gnc_add_test (test-gcse-sru test-gcse-sru.cpp
  test_gcse_core_INCLUDES test_gcse_rules_LIBS)
target_compile_definitions (test-gcse-sru PRIVATE
  GCSE_DATA_SOURCE_DIR="${CMAKE_SOURCE_DIR}/se/data")
# It reads the codes of findings in the sources.
target_compile_definitions (test-gcse-sie-import PRIVATE
  GCSE_CORE_SOURCE_DIR="${CMAKE_SOURCE_DIR}/se/core")

# Small account templates for the tests, where the engine looks for
# templates in the build tree. They are not installed.
foreach (chart chart-test.gnucash-xea chart-bad.gnucash-xea
    chart-edition-old.gnucash-xea chart-edition-new.gnucash-xea)
  configure_file (data/${chart}
    ${DATADIR_BUILD}/gnucash/accounts/se-test/${chart} COPYONLY)
endforeach()
