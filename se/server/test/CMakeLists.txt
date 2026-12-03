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
    GCSE_OPENAPI_FILE="${CMAKE_SOURCE_DIR}/se/api/openapi.yaml")
endif()
