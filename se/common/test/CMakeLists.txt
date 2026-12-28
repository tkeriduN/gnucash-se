# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd

set (test_gcse_common_INCLUDES
  ${CMAKE_SOURCE_DIR}/se/common
  ${CMAKE_BINARY_DIR}/common # for config.h
)
set (test_gcse_common_LIBS gcse-common gcse-json gtest ${ZLIB_LDFLAGS})

# What the book host and the gateway share, by calling it. The transport is
# tested where it is used, against a server over its sockets, and here for
# what is large or slow. What reads the files of other programs (zip and
# XML) has a file of its own in the same program.
gnc_add_test (test-gcse-common
  "test-gcse-common.cpp;test-gcse-files.cpp;zip-maker.hpp"
  test_gcse_common_INCLUDES test_gcse_common_LIBS)
target_compile_definitions (test-gcse-common PRIVATE BOOST_JSON_NO_LIB)
