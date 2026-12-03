# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# The book host: one company's books over HTTP.
# Design: docs/design/08-bokvard-och-api.md.

# gcse-http: everything but the sockets. A request in, a response out;
# tested by calling it.
add_library (gcse-http STATIC
  app.cpp
  json-io.cpp
  gcse-http.hpp
  json-io.hpp
)
set_target_properties (gcse-http PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories (gcse-http PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions (gcse-http PRIVATE
  GCSE_VERSION="${PROJECT_VERSION}"
  BOOST_JSON_NO_LIB # Boost.JSON is compiled in gcse-json, from its headers.
)
target_link_libraries (gcse-http PUBLIC gcse-core gcse-json)

add_subdirectory (test)
