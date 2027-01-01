# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# gcse-gateway: the program in front of the book hosts. It knows who the
# users are and which companies they may reach, starts a book host for each
# company and passes the requests on. It links nothing of the engine.
# Design: docs/design/11-gateway.md.
#
# It needs libsodium (passwords, random numbers), SQLite (its own database),
# libpq (to make a company's database in PostgreSQL) and libcurl (to hand
# e-mail to an SMTP server). Where one of them
# is missing the gateway is left out, so that the workflows inherited from
# GnuCash, which do not install them, are as they were. GnuCash SE's own
# workflow sets GCSE_REQUIRE_GATEWAY, and there a missing library is an error.

option (GCSE_REQUIRE_GATEWAY "Fail if gcse-gateway cannot be built." OFF)

find_package (PkgConfig REQUIRED)
pkg_check_modules (GCSE_SODIUM IMPORTED_TARGET libsodium)
pkg_check_modules (GCSE_SQLITE IMPORTED_TARGET sqlite3)
pkg_check_modules (GCSE_PQ IMPORTED_TARGET libpq)
pkg_check_modules (GCSE_CURL IMPORTED_TARGET libcurl)
# OpenSSL's libcrypto: HMAC-SHA-1 for the one-time codes of the second
# factor, which libsodium does not have, and RSA and ECDSA for the tokens
# of sign-in services (docs/design/22-sign-in.md).
pkg_check_modules (GCSE_CRYPTO IMPORTED_TARGET libcrypto)

set (gcse_gateway_missing "")
foreach (library SODIUM SQLITE PQ CURL CRYPTO)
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

# gcse-gateway-core: everything but the program itself, so that it can be
# tested by calling it.
add_library (gcse-gateway-core STATIC
  admin.cpp
  backup.cpp
  commands.cpp
  companies.cpp
  config.cpp
  database.cpp
  front.cpp
  https.cpp
  logins.cpp
  mail.cpp
  mailing.cpp
  oidc.cpp
  proxy-trust.cpp
  secrets.cpp
  serve.cpp
  sign-in.cpp
  store.cpp
  supervisor.cpp
  totp.cpp
  two-factor.cpp
  upstream.cpp
  admin.hpp
  backup.hpp
  commands.hpp
  companies.hpp
  config.hpp
  front.hpp
  https.hpp
  logins.hpp
  mail.hpp
  mailing.hpp
  oidc.hpp
  proxy-trust.hpp
  secrets.hpp
  sign-in.hpp
  store-thread.hpp
  store.hpp
  supervisor.hpp
  totp.hpp
  two-factor.hpp
  upstream.hpp
)
set_target_properties (gcse-gateway-core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories (gcse-gateway-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions (gcse-gateway-core PRIVATE
  GCSE_VERSION="${PROJECT_VERSION}"
  # Until GnuCash SE is installed anywhere, the description of the API is
  # read from the source tree; openapi-file in the settings says otherwise.
  GCSE_OPENAPI_FILE="${CMAKE_SOURCE_DIR}/se/api/openapi.yaml"
  BOOST_JSON_NO_LIB # Boost.JSON is compiled in gcse-json, from its headers.
  BOOST_ASIO_NO_DEPRECATED
)
target_link_libraries (gcse-gateway-core PUBLIC
  gcse-common gcse-json
  PkgConfig::GCSE_SODIUM PkgConfig::GCSE_SQLITE PkgConfig::GCSE_PQ PkgConfig::GCSE_CURL
  PkgConfig::GCSE_CRYPTO
  ${Boost_PROGRAM_OPTIONS_LIBRARY} Threads::Threads)

add_executable (gcse-gateway main.cpp)
target_compile_definitions (gcse-gateway PRIVATE
  GCSE_VERSION="${PROJECT_VERSION}"
)
target_link_libraries (gcse-gateway PRIVATE gcse-gateway-core)
add_dependencies (check gcse-gateway)

# gcse-desktop: what a person starts on their own machine. It has none of
# the gateway in it: it starts the gateway and opens a browser.
add_executable (gcse-desktop desktop.cpp)
target_compile_definitions (gcse-desktop PRIVATE
  GCSE_VERSION="${PROJECT_VERSION}"
  BOOST_JSON_NO_LIB
)
target_link_libraries (gcse-desktop PRIVATE gcse-json)
add_dependencies (check gcse-desktop)

add_subdirectory (test)
