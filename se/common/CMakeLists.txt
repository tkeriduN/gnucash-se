# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# What the programs of GnuCash SE share. Nothing here knows of the engine:
# the gateway is built from it too (docs/design/11-gateway.md).

add_library (gcse-json STATIC json.cpp)
set_target_properties (gcse-json PROPERTIES POSITION_INDEPENDENT_CODE ON)
# Boost's own code is not held to this project's warnings.
target_compile_options (gcse-json PRIVATE -w)
# Boost.JSON writes and reads numbers with Boost.Charconv, and from Boost
# 1.93 that part is not in its headers: whatever has gcse-json has to be
# linked with the library.
target_link_libraries (gcse-json PUBLIC Boost::charconv)

# gcse-common: a request and an answer, the roles, secrets, the log, the
# start of another program, the files of the web client, QR codes and the
# transport (HTTP/1.1 with Boost.Beast over TCP on the loopback and over a
# Unix socket).
find_package (Threads REQUIRED)
add_library (gcse-common STATIC
  http-message.cpp
  log.cpp
  process.cpp
  qr.cpp
  roles.cpp
  secret.cpp
  static.cpp
  transport.cpp
  xml.cpp
  zip.cpp
  http-message.hpp
  log.hpp
  process.hpp
  qr.hpp
  roles.hpp
  secret.hpp
  static.hpp
  transport.hpp
  xml.hpp
  zip.hpp
  # Nayuki's QR code generator (MIT), for qr.cpp.
  ${CMAKE_SOURCE_DIR}/se/third-party/qrcodegen/qrcodegen.cpp
)
set_target_properties (gcse-common PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories (gcse-common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions (gcse-common PRIVATE
  BOOST_JSON_NO_LIB # Boost.JSON is compiled in gcse-json, from its headers.
  BOOST_ASIO_NO_DEPRECATED
)
# libxml2 and zlib for what is read of other programs' files (xml.hpp,
# zip.hpp); the build asks for both already, for the engine.
target_include_directories (gcse-common PRIVATE
  ${LIBXML2_INCLUDE_DIRS} ${ZLIB_INCLUDE_DIRS} ${CMAKE_SOURCE_DIR}/se/third-party)
target_link_libraries (gcse-common PUBLIC gcse-json Threads::Threads
  PRIVATE ${LIBXML2_LDFLAGS} ${ZLIB_LDFLAGS})

add_subdirectory (test)
