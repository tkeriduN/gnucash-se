# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# gcse-gateway: the program in front of the book hosts. It knows who the
# users are and which companies they may reach, starts a book host for each
# company and passes the requests on. It links nothing of the engine.
# Design: docs/design/11-gateway.md.
#
# It needs libsodium (passwords, random numbers), SQLite (its own database)
# and libpq (to make a company's database in PostgreSQL). Where one of them
# is missing the gateway is left out, so that the workflows inherited from
# GnuCash, which do not install them, are as they were. GnuCash SE's own
# workflow sets GCSE_REQUIRE_GATEWAY, and there a missing library is an error.

option (GCSE_REQUIRE_GATEWAY "Fail if gcse-gateway cannot be built." OFF)

find_package (PkgConfig REQUIRED)
pkg_check_modules (GCSE_SODIUM IMPORTED_TARGET libsodium)
pkg_check_modules (GCSE_SQLITE IMPORTED_TARGET sqlite3)
pkg_check_modules (GCSE_PQ IMPORTED_TARGET libpq)

set (gcse_gateway_missing "")
foreach (library SODIUM SQLITE PQ)
  if (NOT GCSE_${library}_FOUND)
    list (APPEND gcse_gateway_missing ${library})
  endif()
endforeach()
if (gcse_gateway_missing)
  if (GCSE_REQUIRE_GATEWAY)
    message (FATAL_ERROR
      "gcse-gateway is required (GCSE_REQUIRE_GATEWAY) but these were not found: ${gcse_gateway_missing}")
  endif()
  message (STATUS "gcse-gateway is not built; not found: ${gcse_gateway_missing}")
  return ()
endif()

find_package (Threads REQUIRED)
add_executable (gcse-gateway main.cpp)
target_compile_definitions (gcse-gateway PRIVATE
  GCSE_VERSION="${PROJECT_VERSION}"
)
target_link_libraries (gcse-gateway PRIVATE
  PkgConfig::GCSE_SODIUM PkgConfig::GCSE_SQLITE PkgConfig::GCSE_PQ
  ${Boost_PROGRAM_OPTIONS_LIBRARY} Threads::Threads)
add_dependencies (check gcse-gateway)

add_subdirectory (test)
