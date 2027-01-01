# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# gcse: the command line client. It speaks the API of a book host and
# links nothing of the engine. Design: docs/design/08-book-host-and-api.md.

find_package (Threads REQUIRED)
add_executable (gcse gcse.cpp)
target_compile_definitions (gcse PRIVATE
  GCSE_VERSION="${PROJECT_VERSION}"
  BOOST_JSON_NO_LIB # Boost.JSON is compiled in gcse-json, from its headers.
  BOOST_ASIO_NO_DEPRECATED
)
target_link_libraries (gcse PRIVATE
  gcse-json ${Boost_PROGRAM_OPTIONS_LIBRARY} Threads::Threads)

# TLS, to reach a server on the network (docs/design/22-sign-in.md, section
# 5). Where OpenSSL is not installed, as in the workflows inherited from
# GnuCash, gcse is built without it and reaches a server on its own machine,
# as before. GnuCash SE's own workflow sets GCSE_REQUIRE_GATEWAY, and there a
# missing library is an error.
find_package (PkgConfig)
if (PkgConfig_FOUND)
  pkg_check_modules (GCSE_OPENSSL IMPORTED_TARGET openssl)
endif()
if (GCSE_OPENSSL_FOUND)
  target_compile_definitions (gcse PRIVATE GCSE_WITH_TLS)
  target_link_libraries (gcse PRIVATE PkgConfig::GCSE_OPENSSL)
elseif (GCSE_REQUIRE_GATEWAY)
  message (FATAL_ERROR
    "gcse with TLS is required (GCSE_REQUIRE_GATEWAY) but OpenSSL was not found")
else()
  message (STATUS "gcse is built without TLS; OpenSSL was not found")
endif()
add_dependencies (check gcse)

# gcse against a running book host. Only Python's standard library; where
# PyYAML and jsonschema are at hand, what --json writes is held against the
# description of the API as well.
find_package (Python3 COMPONENTS Interpreter)
if (WITH_SQL AND Python3_Interpreter_FOUND)
  add_test (NAME test-gcse-cli
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/test-gcse.py
            $<TARGET_FILE:gcse> $<TARGET_FILE:gcse-server>
            ${CMAKE_SOURCE_DIR}/se/api/openapi.yaml)
  set_tests_properties (test-gcse-cli PROPERTIES
    ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
    TIMEOUT 600)
endif()
