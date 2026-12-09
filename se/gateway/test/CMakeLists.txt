# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# The tests of the gateway. Only Python's standard library is needed.

find_package (Python3 COMPONENTS Interpreter)
if (Python3_Interpreter_FOUND)
  # The gateway is the program that the network reaches. That it has none of
  # the engine in it is a property to keep, and is checked on what was built.
  add_test (NAME test-gcse-gateway-links
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-links.py
            $<TARGET_FILE:gcse-gateway>)
  set_tests_properties (test-gcse-gateway-links PROPERTIES
    ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
    SKIP_RETURN_CODE 77
    TIMEOUT 600)
endif()
