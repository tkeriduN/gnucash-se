# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd

set (test_gcse_http_INCLUDES
  ${CMAKE_SOURCE_DIR}/se/server
  ${CMAKE_SOURCE_DIR}/se/core
  ${CMAKE_BINARY_DIR}/common # for config.h
)
set (test_gcse_http_LIBS gcse-http gcse-core gcse-json gnc-engine PkgConfig::GLIB2 gtest)

# The book host without its sockets, against a company in SQLite.
if (WITH_SQL)
  gnc_add_test (test-gcse-http test-gcse-http.cpp
    test_gcse_http_INCLUDES test_gcse_http_LIBS)
  target_compile_definitions (test-gcse-http PRIVATE
    GCSE_OPENAPI_FILE="${CMAKE_SOURCE_DIR}/se/api/openapi.yaml"
    GCSE_PDF_TEMPLATES="${CMAKE_SOURCE_DIR}/se/data/pdf")
endif()

# Making a PDF: Typst is run on the templates. The tests that need Typst
# are skipped where it is not installed, unless GCSE_REQUIRE_PDF is set.
set (test_gcse_pdf_INCLUDES ${CMAKE_SOURCE_DIR}/se/server ${CMAKE_SOURCE_DIR}/se/common)
set (test_gcse_pdf_LIBS gcse-http gcse-common gcse-json gtest)
gnc_add_test (test-gcse-pdf test-gcse-pdf.cpp
  test_gcse_pdf_INCLUDES test_gcse_pdf_LIBS)
target_compile_definitions (test-gcse-pdf PRIVATE
  GCSE_PDF_TEMPLATES="${CMAKE_SOURCE_DIR}/se/data/pdf"
  BOOST_JSON_NO_LIB)

# The server as a process: started, called over its sockets and stopped.
# Only Python's standard library.
find_package (Python3 COMPONENTS Interpreter)
if (WITH_SQL AND Python3_Interpreter_FOUND)
  add_test (NAME test-gcse-server
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-server.py
            $<TARGET_FILE:gcse-server>)
  # The environment that gnc_add_test() gives the engine's tests.
  set_tests_properties (test-gcse-server PROPERTIES
    ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
    TIMEOUT 600)

  # The server against the description of its API. Skipped where PyYAML or
  # jsonschema is missing, as test-gcse-openapi is.
  add_test (NAME test-gcse-contract
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-contract.py
            $<TARGET_FILE:gcse-server> ${CMAKE_SOURCE_DIR}/se/api/openapi.yaml)
  set_tests_properties (test-gcse-contract PROPERTIES
    ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
    SKIP_RETURN_CODE 77
    TIMEOUT 600)
endif()
