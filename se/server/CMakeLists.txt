# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# The book host: one company's books over HTTP.
# Design: docs/design/08-book-host-and-api.md.

# gcse-http: everything but the sockets. A request in, a response out;
# tested by calling it. What it shares with the gateway is in gcse-common.
add_library (gcse-http STATIC
  app.cpp
  bank-routes.cpp
  catalog.cpp
  chart-edition-routes.cpp
  invoicing-routes.cpp
  json-io.cpp
  pdf.cpp
  routes.cpp
  session.cpp
  system-documentation.cpp
  tax-form-routes.cpp
  catalog.hpp
  gcse-http.hpp
  json-io.hpp
  pdf.hpp
  routes.hpp
  session.hpp
)
set_target_properties (gcse-http PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories (gcse-http PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions (gcse-http PRIVATE
  GCSE_VERSION="${PROJECT_VERSION}"
  BOOST_JSON_NO_LIB # Boost.JSON is compiled in gcse-json, from its headers.
)
target_link_libraries (gcse-http PUBLIC gcse-core gcse-common gcse-json)

# gcse-server: the threads and the program. The transport is the one in
# gcse-common.
find_package (Threads REQUIRED)
add_executable (gcse-server main.cpp server.cpp server.hpp)
target_compile_definitions (gcse-server PRIVATE
  GCSE_VERSION="${PROJECT_VERSION}"
  # Until GnuCash SE is installed anywhere, the description of the API is
  # read from the source tree; --openapi says otherwise.
  GCSE_OPENAPI_FILE="${CMAKE_SOURCE_DIR}/se/api/openapi.yaml"
  BOOST_JSON_NO_LIB
  BOOST_ASIO_NO_DEPRECATED
)
target_link_libraries (gcse-server PRIVATE
  gcse-http gcse-core gcse-common gcse-json gnc-engine PkgConfig::GLIB2
  ${Boost_PROGRAM_OPTIONS_LIBRARY} Threads::Threads)
add_dependencies (check gcse-server)

add_subdirectory (test)
